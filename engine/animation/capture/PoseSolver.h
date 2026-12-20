#pragma once
// MIMIC (video mocap) — solving bone rotations of any humanoid rig from a cleaned world capture track.
//
// The solver writes straight onto the target rig, so retargeting is part of the solve: every humanoid role is posed
// by aligning a frame built from the rig's bind pose with the same frame built from the captured joints.
//   * pelvis: hip line + pelvis→neck;  chest: shoulder line + pelvis→neck;  head: ear line + head→nose;
//     spine and neck: halfway between their neighbours.
//   * limbs: bone direction + bend-plane normal (hinge of elbow / knee). A straight limb has no plane; its normal
//     then comes from the parent frame (the bind convention of that limb), blended in by the bend amount.
//   * hands and feet: wrist→hand / ankle→toe direction with the limb normal; kept on the forearm / shin when the
//     format has no such points (COCO 17).
// Roles absent from the rig are skipped; bones without roles follow their bind local rotation. Role names are the
// HumanoidProfile names ("Hips", "LeftUpperArm", ...); the engine does not include libraries/, hosts plug role
// suggestion in through `suggestRoles` (as director::MotionRequest does).
//
// Per frame the solve is independent (frame-parallel), GPU twin: GpuCapture.h poseSolve (tolerance).
#include "CaptureSkeleton.h"
#include "../director/ClipBake.h"
#include "../../render/Animation.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <optional>
#include <utility>
#include <string>

namespace aiverse::animation::capture {

using render::quat;

enum class RootMotion : uint8_t {
    Full,       // hips follow the captured pelvis (horizontal from the first frame, height scaled)
    InPlace,    // horizontal motion removed; height kept
    None,       // hips stay at the bind position
};

struct PoseSolveSettings {
    RootMotion rootMotion = RootMotion::Full;
    float minConfidence = 0.3f;
    // Captured lengths are scaled to the rig by the ratio of leg lengths (hip→ankle); 0 = automatic.
    float scale = 0;
    float fps = 0;                   // bake rate; 0 = track fps
    std::string clipName = "capture";
};

struct PoseSolveResult {
    bool ok = false;
    std::string error;
    render::AnimClip clip;
    std::vector<render::Pose> poses;   // one local pose per frame
    std::vector<std::string> missingRoles;
    float scale = 1;
};

namespace solve_detail {

inline quat conj(quat q) { return {-q.x, -q.y, -q.z, q.w}; }

// Rotation whose columns are (x, y, z) of an orthonormal right-handed frame.
inline quat quatFromBasis(float3 x, float3 y, float3 z) {
    const float m00 = x.x, m11 = y.y, m22 = z.z, tr = m00 + m11 + m22;
    quat q;
    if (tr > 0) {
        const float s = std::sqrt(tr + 1.f) * 2.f;
        q = {(y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, 0.25f * s};
    } else if (m00 > m11 && m00 > m22) {
        const float s = std::sqrt(1.f + m00 - m11 - m22) * 2.f;
        q = {0.25f * s, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s};
    } else if (m11 > m22) {
        const float s = std::sqrt(1.f + m11 - m00 - m22) * 2.f;
        q = {(y.x + x.y) / s, 0.25f * s, (z.y + y.z) / s, (z.x - x.z) / s};
    } else {
        const float s = std::sqrt(1.f + m22 - m00 - m11) * 2.f;
        q = {(z.x + x.z) / s, (z.y + y.z) / s, 0.25f * s, (x.y - y.x) / s};
    }
    return render::qnormalize(q);
}

// Frame with primary axis `a` exactly and secondary `b` orthogonalised; returns {a, b', a x b'}.
inline std::optional<quat> frameOf(float3 a, float3 b) {
    const float la = render::length(a);
    if (la < 1e-6f) return std::nullopt;
    a = a * (1.f / la);
    b = b - a * render::dot(a, b);
    const float lb = render::length(b);
    if (lb < 1e-6f) return std::nullopt;
    b = b * (1.f / lb);
    return quatFromBasis(a, b, render::cross(a, b));
}

// Body frame: x = subject's left, z = forward, y = up (columns), from a left-pointing line and an up direction.
inline std::optional<quat> bodyFrame(float3 left, float3 up) {
    const float ll = render::length(left);
    if (ll < 1e-6f) return std::nullopt;
    left = left * (1.f / ll);
    up = up - left * render::dot(left, up);
    const float lu = render::length(up);
    if (lu < 1e-6f) return std::nullopt;
    up = up * (1.f / lu);
    return quatFromBasis(left, up, render::cross(left, up));
}

inline float3 positionOf(const render::mat4& m) { return {m.at(0, 3), m.at(1, 3), m.at(2, 3)}; }

} // namespace solve_detail

// Role indices used by the solver; names match HumanoidProfile.
enum class SolveRole : uint8_t {
    Hips, Spine, Chest, UpperChest, Neck, Head,
    LeftShoulder, LeftUpperArm, LeftLowerArm, LeftHand,
    RightShoulder, RightUpperArm, RightLowerArm, RightHand,
    LeftUpperLeg, LeftLowerLeg, LeftFoot, LeftToes,
    RightUpperLeg, RightLowerLeg, RightFoot, RightToes,
    Count
};
inline constexpr std::array<const char*, size_t(SolveRole::Count)> kSolveRoleNames = {
    "Hips", "Spine", "Chest", "UpperChest", "Neck", "Head",
    "LeftShoulder", "LeftUpperArm", "LeftLowerArm", "LeftHand",
    "RightShoulder", "RightUpperArm", "RightLowerArm", "RightHand",
    "LeftUpperLeg", "LeftLowerLeg", "LeftFoot", "LeftToes",
    "RightUpperLeg", "RightLowerLeg", "RightFoot", "RightToes",
};

// The rig, its roles and bind-pose frames, prepared once per solve.
struct RigBinding {
    const render::Model* model = nullptr;
    std::array<int, size_t(SolveRole::Count)> node{};
    render::Pose bind;
    std::vector<render::mat4> bindWorld;
    std::vector<quat> bindWorldRot;
    std::vector<int> order;            // parents before children
    quat pelvisFrame, chestFrame;      // bind body frames
    float legLength = 0;               // hip→ankle, bind
    int at(SolveRole r) const { return node[size_t(r)]; }
    float3 bindPos(SolveRole r) const { return solve_detail::positionOf(bindWorld[size_t(at(r))]); }
};

// Resolves roles (role name → node name or path) and the bind frames. Needs Hips, both upper legs and both upper arms.
inline std::optional<RigBinding> bindRig(const render::Model& m, const std::map<std::string, std::string>& roles,
                                         std::string* error = nullptr, std::vector<std::string>* missing = nullptr) {
    using namespace solve_detail;
    RigBinding b;
    b.model = &m;
    auto findNode = [&](const std::string& ref) {
        for (size_t i = 0; i < m.nodes.size(); ++i) if (m.nodes[i].name == ref) return int(i);
        // hierarchy path "root/hips/spine": match on the last segment and verify the chain
        const size_t slash = ref.rfind('/');
        if (slash == std::string::npos) return -1;
        for (size_t i = 0; i < m.nodes.size(); ++i) {
            if (m.nodes[i].name != ref.substr(slash + 1)) continue;
            std::string path; int n = int(i);
            for (size_t guard = 0; n >= 0 && guard <= m.nodes.size(); ++guard) {
                path = path.empty() ? m.nodes[size_t(n)].name : m.nodes[size_t(n)].name + "/" + path;
                n = m.nodes[size_t(n)].parent;
            }
            if (path == ref) return int(i);
        }
        return -1;
    };
    for (size_t r = 0; r < size_t(SolveRole::Count); ++r) {
        auto it = roles.find(kSolveRoleNames[r]);
        b.node[r] = it == roles.end() ? -1 : findNode(it->second);
        if (b.node[r] < 0 && missing) missing->push_back(kSolveRoleNames[r]);
    }
    for (SolveRole r : {SolveRole::Hips, SolveRole::LeftUpperLeg, SolveRole::RightUpperLeg, SolveRole::LeftUpperArm, SolveRole::RightUpperArm}) {
        if (b.at(r) < 0) { if (error) *error = std::string("rig has no '") + kSolveRoleNames[size_t(r)] + "' role"; return std::nullopt; }
    }
    render::bindPose(m, b.bind);
    render::worldMatrices(m, b.bind, b.bindWorld);
    b.bindWorldRot.resize(m.nodes.size());
    for (size_t i = 0; i < m.nodes.size(); ++i) b.bindWorldRot[i] = render::rotationOf(b.bindWorld[i]);
    // Topological order (glTF does not promise parents first).
    std::vector<uint8_t> done(m.nodes.size(), 0);
    for (size_t pass = 0; pass <= m.nodes.size() && b.order.size() < m.nodes.size(); ++pass)
        for (size_t i = 0; i < m.nodes.size(); ++i) {
            if (done[i]) continue;
            const int p = m.nodes[i].parent;
            if (p < 0 || done[size_t(p)]) { done[i] = 1; b.order.push_back(int(i)); }
        }
    const float3 hipL = b.bindPos(SolveRole::LeftUpperLeg), hipR = b.bindPos(SolveRole::RightUpperLeg);
    const float3 shL = b.bindPos(SolveRole::LeftUpperArm), shR = b.bindPos(SolveRole::RightUpperArm);
    const float3 pelvis = (hipL + hipR) * 0.5f, neck = (shL + shR) * 0.5f;
    auto pf = bodyFrame(hipL - hipR, neck - pelvis), cf = bodyFrame(shL - shR, neck - pelvis);
    if (!pf || !cf) { if (error) *error = "degenerate bind pose (hips or shoulders coincide)"; return std::nullopt; }
    b.pelvisFrame = *pf; b.chestFrame = *cf;
    for (int s = 0; s < 2; ++s) {
        const SolveRole up = s ? SolveRole::RightUpperLeg : SolveRole::LeftUpperLeg;
        const SolveRole lo = s ? SolveRole::RightLowerLeg : SolveRole::LeftLowerLeg;
        const SolveRole ft = s ? SolveRole::RightFoot : SolveRole::LeftFoot;
        if (b.at(lo) >= 0 && b.at(ft) >= 0)
            b.legLength += 0.5f * (render::length(b.bindPos(lo) - b.bindPos(up)) + render::length(b.bindPos(ft) - b.bindPos(lo)));
    }
    return b;
}

// Solves one captured frame onto the rig. `origin` is the captured pelvis of the first frame (root motion).
inline render::Pose solveFrame(const RigBinding& b, const CaptureFrame& f, float scale, float3 origin,
                               const PoseSolveSettings& s = {}) {
    using namespace solve_detail;
    using J = CaptureJoint;
    using R = SolveRole;
    const render::Model& m = *b.model;
    auto ok = [&](J j) { return f.confidence[size_t(j)] >= s.minConfidence; };
    auto P = [&](J j) { return f.position[size_t(j)]; };

    // World rotations decided by the capture (absent: follow the parent).
    std::vector<std::optional<quat>> solved(m.nodes.size());
    auto setDelta = [&](R r, quat delta) { if (b.at(r) >= 0) solved[size_t(b.at(r))] = render::qnormalize(delta * b.bindWorldRot[size_t(b.at(r))]); };

    std::optional<quat> pelvisDelta, chestDelta, headDelta;
    if (ok(J::LeftHip) && ok(J::RightHip) && ok(J::Neck) && ok(J::Pelvis))
        if (auto fr = bodyFrame(P(J::LeftHip) - P(J::RightHip), P(J::Neck) - P(J::Pelvis))) pelvisDelta = *fr * conj(b.pelvisFrame);
    if (ok(J::LeftShoulder) && ok(J::RightShoulder) && ok(J::Neck) && ok(J::Pelvis))
        if (auto fr = bodyFrame(P(J::LeftShoulder) - P(J::RightShoulder), P(J::Neck) - P(J::Pelvis))) chestDelta = *fr * conj(b.chestFrame);
    if (ok(J::LeftEar) && ok(J::RightEar) && ok(J::Nose) && ok(J::Head)) {
        // Head frame: ear line (left) and up = left x forward; the bind head is assumed to face like the chest.
        const float3 left = P(J::LeftEar) - P(J::RightEar), fwd = P(J::Nose) - P(J::Head);
        if (auto fr = bodyFrame(left, render::cross(fwd, left))) headDelta = *fr * conj(b.chestFrame);
    }
    if (!chestDelta) chestDelta = pelvisDelta;
    if (!headDelta) headDelta = chestDelta;
    if (pelvisDelta) {
        setDelta(R::Hips, *pelvisDelta);
        setDelta(R::Spine, render::slerp(*pelvisDelta, *chestDelta, 0.5f));
        const bool hasUpper = b.at(R::UpperChest) >= 0;
        setDelta(R::Chest, hasUpper ? render::slerp(*pelvisDelta, *chestDelta, 0.8f) : *chestDelta);
        setDelta(R::UpperChest, *chestDelta);
        setDelta(R::Neck, render::slerp(*chestDelta, *headDelta, 0.5f));
        setDelta(R::Head, *headDelta);
    }

    // Limbs. Hinge normal convention (any bind pose): elbows flex forward, n = dUpper x forward; knees flex
    // backward, n = dUpper x -forward. Forward is the body frame's z (chest for arms, pelvis for legs).
    struct Limb { R up, lo, end, tip; J a, b, c, d; bool arm; };
    const Limb limbs[4] = {
        {R::LeftUpperArm, R::LeftLowerArm, R::LeftHand, R::Count, J::LeftShoulder, J::LeftElbow, J::LeftWrist, J::LeftHand, true},
        {R::RightUpperArm, R::RightLowerArm, R::RightHand, R::Count, J::RightShoulder, J::RightElbow, J::RightWrist, J::RightHand, true},
        {R::LeftUpperLeg, R::LeftLowerLeg, R::LeftFoot, R::LeftToes, J::LeftHip, J::LeftKnee, J::LeftAnkle, J::LeftToe, false},
        {R::RightUpperLeg, R::RightLowerLeg, R::RightFoot, R::RightToes, J::RightHip, J::RightKnee, J::RightAnkle, J::RightToe, false},
    };
    for (const Limb& L : limbs) {
        if (b.at(L.up) < 0 || b.at(L.lo) < 0 || b.at(L.end) < 0) continue;
        if (!ok(L.a) || !ok(L.b) || !ok(L.c)) continue;
        const quat bindBody = L.arm ? b.chestFrame : b.pelvisFrame;
        const quat delta = (L.arm ? chestDelta : pelvisDelta).value_or(quat{});
        const float sgn = L.arm ? 1.f : -1.f;
        const float3 fwdB = bindBody.rotate({0, 0, 1}) * sgn, fwdC = (delta * bindBody).rotate({0, 0, 1}) * sgn;
        const float3 dUb = b.bindPos(L.lo) - b.bindPos(L.up), dLb = b.bindPos(L.end) - b.bindPos(L.lo);
        const float3 dU = P(L.b) - P(L.a), dL = P(L.c) - P(L.b);
        // Bind normal: the bind limb's own plane when clearly bent, otherwise the convention.
        float3 nB = render::cross(dUb, dLb);
        const float bendB = render::length(nB) / std::max(1e-6f, render::length(dUb) * render::length(dLb));
        if (bendB <= 0.25f) nB = render::cross(dUb, fwdB);
        nB = render::normalize(nB);
        // Straight-limb fallback: the convention on the current limb, or the bind normal carried by the body when
        // the limb points along forward.
        const float3 conv = render::cross(dU, fwdC);
        const float wConv = std::clamp((render::length(conv) / std::max(1e-6f, render::length(dU)) - 0.2f) / 0.3f, 0.f, 1.f);
        const float3 nFallback = render::normalize(render::normalize(conv) * wConv + delta.rotate(nB) * (1.f - wConv));
        float3 nCap = render::cross(dU, dL);
        const float bend = render::length(nCap) / std::max(1e-6f, render::length(dU) * render::length(dL));   // sin of the bend
        const float wPlane = std::clamp((bend - 0.05f) / 0.2f, 0.f, 1.f);
        const float3 n = render::normalize(nFallback * (1.f - wPlane) + render::normalize(nCap) * wPlane);
        auto align = [&](R r, float3 dCap, float3 dBind, float3 nCapUse, float3 nBindUse) {
            auto fc = frameOf(dCap, nCapUse), fb = frameOf(dBind, nBindUse);
            if (fc && fb) setDelta(r, *fc * conj(*fb));
        };
        align(L.up, dU, dUb, n, nB);
        align(L.lo, dL, dLb, n, nB);
        // Hand / foot from the tip point when the format has it.
        const bool hasTip = ok(L.d) && (L.arm || ok(L.c));
        if (hasTip) {
            float3 dTb{};
            if (L.arm) {
                // Bind hand direction: continue the forearm (rigs rarely place a "hand end" node).
                dTb = dLb;
            } else if (b.at(L.tip) >= 0) {
                dTb = b.bindPos(L.tip) - b.bindPos(L.end);
            }
            if (render::length(dTb) > 1e-6f) align(L.end, P(L.d) - P(L.c), dTb, n, nB);
        }
    }

    // Local rotations in topological order; unsolved bones keep their bind local rotation.
    render::Pose pose = b.bind;
    std::vector<quat> world(m.nodes.size());
    for (int i : b.order) {
        const int p = m.nodes[size_t(i)].parent;
        const quat parentWorld = p >= 0 ? world[size_t(p)] : quat{};
        if (solved[size_t(i)]) {
            world[size_t(i)] = *solved[size_t(i)];
            pose[size_t(i)].r = render::qnormalize(conj(parentWorld) * world[size_t(i)]);
        } else {
            world[size_t(i)] = render::qnormalize(parentWorld * pose[size_t(i)].r);
        }
    }

    // Hips translation (root motion), expressed in the hips' parent space.
    const int hips = b.at(R::Hips);
    if (s.rootMotion != RootMotion::None && ok(J::Pelvis)) {
        const float3 bindHips = b.bindPos(R::Hips);
        float3 d = (P(J::Pelvis) - origin) * scale;
        if (s.rootMotion == RootMotion::InPlace) d.x = d.z = 0;
        const float3 targetWorld = bindHips + d;
        const int p = m.nodes[size_t(hips)].parent;
        if (p < 0) pose[size_t(hips)].t = targetWorld;
        else {
            // parent world of the posed parent chain (above the hips nothing is animated by the solver: bind)
            const render::mat4& pw = b.bindWorld[size_t(p)];
            const quat pr = b.bindWorldRot[size_t(p)];
            const float3 local = conj(pr).rotate(targetWorld - positionOf(pw));
            const float3 sc{render::length(float3{pw.at(0, 0), pw.at(1, 0), pw.at(2, 0)}),
                            render::length(float3{pw.at(0, 1), pw.at(1, 1), pw.at(2, 1)}),
                            render::length(float3{pw.at(0, 2), pw.at(1, 2), pw.at(2, 2)})};
            pose[size_t(hips)].t = {local.x / std::max(sc.x, 1e-6f), local.y / std::max(sc.y, 1e-6f), local.z / std::max(sc.z, 1e-6f)};
        }
    }
    return pose;
}

// Captured hip→ankle length (median over frames) for automatic scaling.
inline float captureLegLength(const CaptureTrack& t, float minConfidence = 0.3f) {
    using J = CaptureJoint;
    std::vector<float> v;
    for (const auto& f : t.frames)
        for (int s = 0; s < 2; ++s) {
            const J h = s ? J::RightHip : J::LeftHip, k = s ? J::RightKnee : J::LeftKnee, a = s ? J::RightAnkle : J::LeftAnkle;
            if (f.confidence[size_t(h)] < minConfidence || f.confidence[size_t(k)] < minConfidence || f.confidence[size_t(a)] < minConfidence) continue;
            v.push_back(render::length(f.position[size_t(k)] - f.position[size_t(h)]) + render::length(f.position[size_t(a)] - f.position[size_t(k)]));
        }
    if (v.empty()) return 0;
    std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(v.size() / 2), v.end());
    return v[v.size() / 2];
}

// Run optional, rig-dependent work after body solving and before the single clip bake.
namespace solve_detail {
template <class PostSolve>
inline PoseSolveResult solveAndBake(const CaptureTrack& t, const render::Model& rig, std::map<std::string, std::string> roles,
                                   const PoseSolveSettings& s,
                                   const std::function<std::map<std::string, std::string>(const render::Model&)>& suggestRoles,
                                   PostSolve postSolve) {
    PoseSolveResult r;
    if (t.space != CaptureSpace::World) { r.error = "pose solving needs a world-space track (lift image tracks to 3D first)"; return r; }
    if (t.frames.empty()) { r.error = "track has no frames"; return r; }
    if (roles.empty() && suggestRoles) { try { roles = suggestRoles(rig); } catch (const std::exception&) {} }
    std::string err;
    auto b = bindRig(rig, roles, &err, &r.missingRoles);
    if (!b) { r.error = err; return r; }
    const float capLeg = captureLegLength(t, s.minConfidence);
    r.scale = s.scale > 0 ? s.scale : (capLeg > 1e-4f && b->legLength > 1e-4f ? b->legLength / capLeg : 1.f);
    float3 origin{};
    for (const auto& f : t.frames) if (f.confidence[size_t(CaptureJoint::Pelvis)] >= s.minConfidence) { origin = f.position[size_t(CaptureJoint::Pelvis)]; break; }
    r.poses.reserve(t.frames.size());
    for (const auto& f : t.frames) r.poses.push_back(solveFrame(*b, f, r.scale, origin, s));
    postSolve(*b, r.poses);
    const float fps = s.fps > 0 ? s.fps : std::max(t.fps, 1.f);
    const float duration = float(double(t.frames.size() - 1) / fps);
    r.clip = director::posesToClip(s.clipName, duration, fps, rig, b->bind, r.poses);
    r.ok = true;
    return r;
}

} // namespace solve_detail

// Solves a whole track and bakes it into a clip on the rig.
inline PoseSolveResult solveTrack(const CaptureTrack& t, const render::Model& rig, std::map<std::string, std::string> roles,
                                  const PoseSolveSettings& s = {},
                                  const std::function<std::map<std::string, std::string>(const render::Model&)>& suggestRoles = {}) {
    return solve_detail::solveAndBake(t, rig, std::move(roles), s, suggestRoles,
                                     [](const RigBinding&, std::vector<render::Pose>&) {});
}

} // namespace aiverse::animation::capture
