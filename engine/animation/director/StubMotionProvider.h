#pragma once
// Motion Director built-in provider "director.stub": produces a clip that satisfies a sequence without a learned model.
//
// Per frame:
//   1. base pose — bind pose, then active reference clips (speed-matched to the root path when a reference speed is
//      known: AnimClip::rootSpeed or providerParams.referenceSpeed[clip]);
//   2. key poses — the two neighbouring key poses (bones or a sampled clip) are applied over the base and blended with
//      an eased weight; holds keep a pose;
//   3. root — the root bone follows the path (horizontal clip root motion is replaced by the path), yaw from facing;
//   4. effectors — pelvis/root targets translate the bone, limb targets use the engine two-bone IK
//      (render::solveTwoBoneIK, keeping the current bend plane), optional end rotation; contact keys hold position.
// Every key time is measured afterwards and reported in MotionResult::constraints.
//
// Prompts are ignored (capabilities.prompts = false). Deterministic for a given request.
// Split for the GPU twin: plan() resolves the request and samples every per-frame control value sequentially (clip
// phases, path distance, key-pose choice, effector targets); evaluateStubFrame() is the per-frame pose evaluation
// (steps 1-4), the CPU reference of the GPU twin in GpuMotionEval.h (check: Tolerance, presentation data).
#include "ClipBake.h"
#include "MotionProvider.h"
#include <cmath>
#include <optional>
#include <set>

namespace aiverse::animation::director {

namespace stub_detail {

inline render::quat conjugate(render::quat q) { return {-q.x, -q.y, -q.z, q.w}; }
inline render::float3 positionOf(const render::mat4& m) { return {m.at(0, 3), m.at(1, 3), m.at(2, 3)}; }
inline float angleBetween(render::quat a, render::quat b) {
    return 2.f * std::acos(std::clamp(std::abs(render::dot(render::qnormalize(a), render::qnormalize(b))), 0.f, 1.f));
}

// Resolves a bone by hierarchy path ("root/hips/spine"), plain node name, or humanoid role through `roles`.
class BoneResolver {
public:
    BoneResolver(const render::Model& m, std::map<std::string, std::string> roles,
                 const std::function<std::map<std::string, std::string>(const render::Model&)>& suggest = {})
        : model_(m), roles_(std::move(roles)) {
        if (roles_.empty() && suggest) {
            try { roles_ = suggest(m); } catch (const std::exception&) {}   // unnamed or cyclic hierarchies: no suggestions
        }
    }
    int find(const std::string& bone, const std::string& role = {}) const {
        if (!bone.empty()) {
            if (bone.find('/') != std::string::npos) {
                for (size_t i = 0; i < model_.nodes.size(); ++i) if (pathOf(int(i)) == bone) return int(i);
                return -1;
            }
            int hit = -1;
            for (size_t i = 0; i < model_.nodes.size(); ++i)
                if (model_.nodes[i].name == bone) { if (hit >= 0) return -2; hit = int(i); }   // -2: ambiguous
            if (hit == -1) if (auto it = roles_.find(bone); it != roles_.end() && it->second != bone) return find(it->second);
            return hit;
        }
        if (!role.empty()) {
            auto it = roles_.find(role);
            return it == roles_.end() ? -1 : find(it->second);
        }
        return -1;
    }
    std::string roleOf(int node) const {
        for (const auto& [role, path] : roles_) if (find(path) == node) return role;
        return {};
    }
private:
    // "root/hips/spine" for a node; empty for unnamed or cyclic hierarchies (same spelling as GenericRetarget bonePath).
    std::string pathOf(int node) const {
        std::string path;
        for (size_t visited = 0; node >= 0; ++visited) {
            if (size_t(node) >= model_.nodes.size() || visited > model_.nodes.size()) return {};
            const auto& n = model_.nodes[size_t(node)];
            if (n.name.empty()) return {};
            path = path.empty() ? n.name : n.name + "/" + path;
            node = n.parent;
        }
        return path;
    }
    const render::Model& model_;
    std::map<std::string, std::string> roles_;
};

struct ResolvedKeyPose { std::vector<std::pair<int, const KeyPoseBone*>> bones; const render::AnimClip* clip = nullptr; };
enum class EffectorMode : uint8_t { Translate, TwoBone, RotateOnly };
struct ResolvedEffector { const EffectorTrack* track = nullptr; int bone = -1, mid = -1, top = -1; EffectorMode mode = EffectorMode::RotateOnly; };

} // namespace stub_detail

// Per-frame evaluation input. Everything sequential lives here; frames are independent once the plan exists.
struct StubOverride { int node = -1; uint8_t mask = 0; render::NodePose value; };   // mask: 1 translation, 2 rotation, 4 scale
struct StubFrame {
    std::vector<float> clipTime, clipWeight;   // per reference clip; weight 0 = inactive this frame
    int keyA = -1, keyB = -1;                  // key poses to blend (-1: none)
    float alpha = 0;
    RootSample root;
    struct Target { float3 position{}; float weight = 0; bool rotate = false; quat rotation{}; };
    std::vector<Target> targets;               // per plan effector, world space; weight 0 = inactive this frame
};
struct StubPlan {
    const render::Model* model = nullptr;
    render::Pose bind;
    std::vector<const render::AnimClip*> clips;          // reference clips, per sequence clip
    std::vector<std::vector<StubOverride>> keyPoses;     // one entry per node: sampled source clip, then bone values
    std::vector<stub_detail::ResolvedEffector> effectors;   // evaluation order (pelvis / root translation first)
    int rootBone = -1;
    bool rootEnabled = false;
    std::vector<StubFrame> frames;
};

// Steps 1-4 of one frame: pose (local) and world matrices. CPU reference of GpuMotionEval.
inline void evaluateStubFrame(const StubPlan& plan, size_t f, render::Pose& pose, std::vector<render::mat4>& world) {
    using namespace stub_detail;
    const render::Model& m = *plan.model;
    const StubFrame& fr = plan.frames[f];
    pose = plan.bind;
    // 1. reference clips
    for (size_t c = 0; c < plan.clips.size(); ++c)
        if (fr.clipWeight[c] > 0) render::sampleClip(*plan.clips[c], fr.clipTime[c], pose, fr.clipWeight[c]);
    // 2. key poses
    if (fr.keyA >= 0) {
        auto apply = [&](int k, render::Pose& p) {
            for (const auto& o : plan.keyPoses[size_t(k)]) {
                auto& n = p[size_t(o.node)];
                if (o.mask & 1) n.t = o.value.t;
                if (o.mask & 2) n.r = o.value.r;
                if (o.mask & 4) n.s = o.value.s;
            }
        };
        render::Pose poseA = pose;
        apply(fr.keyA, poseA);
        if (fr.keyA == fr.keyB || fr.alpha <= 0) pose = poseA;
        else {
            render::Pose poseB = pose;
            apply(fr.keyB, poseB);
            for (size_t n = 0; n < pose.size(); ++n) {
                pose[n].t = render::lerp(poseA[n].t, poseB[n].t, fr.alpha);
                pose[n].r = render::slerp(poseA[n].r, poseB[n].r, fr.alpha);
                pose[n].s = render::lerp(poseA[n].s, poseB[n].s, fr.alpha);
            }
        }
    }
    // 3. root
    if (plan.rootEnabled && plan.rootBone >= 0) {
        auto& rp = pose[size_t(plan.rootBone)];
        const auto& rb = plan.bind[size_t(plan.rootBone)];
        rp.t = {rb.t.x + fr.root.position.x, rp.t.y + fr.root.position.y, rb.t.z + fr.root.position.z};
        rp.r = render::qnormalize(render::quat::axisAngle({0, 1, 0}, fr.root.yaw) * rp.r);
    }
    // 4. effectors
    render::worldMatrices(m, pose, world);
    for (size_t i = 0; i < plan.effectors.size(); ++i) {
        const ResolvedEffector& e = plan.effectors[i];
        const StubFrame::Target& tg = fr.targets[i];
        if (tg.weight <= 0) continue;
        const size_t b = size_t(e.bone);
        if (e.mode == EffectorMode::Translate) {
            const render::float3 delta = (tg.position - positionOf(world[b])) * tg.weight;
            const int parent = m.nodes[b].parent;
            const render::quat parentRot = parent >= 0 ? render::rotationOf(world[size_t(parent)]) : render::quat{};
            pose[b].t += conjugate(parentRot).rotate(delta);
            render::worldMatrices(m, pose, world);
        } else if (e.mode == EffectorMode::TwoBone) {
            const render::float3 pa = positionOf(world[size_t(e.top)]), pb = positionOf(world[size_t(e.mid)]),
                                 pc = positionOf(world[b]);
            const render::float3 pole = pb + (pb - (pa + pc) * 0.5f);   // keep the current bend plane
            render::solveTwoBoneIK(m, pose, world, e.top, e.mid, e.bone, tg.position, pole, tg.weight);
        }
        if (tg.rotate) {
            const int parent = m.nodes[b].parent;
            const render::quat parentRot = parent >= 0 ? render::rotationOf(world[size_t(parent)]) : render::quat{};
            pose[b].r = render::slerp(pose[b].r, render::qnormalize(conjugate(parentRot) * tg.rotation), tg.weight);
            render::worldMatrices(m, pose, world);
        }
    }
}

class StubMotionProvider final {
public:
    static constexpr float kEffectorTolerance = 0.01f;   // metres
    static constexpr float kKeyPoseTolerance = 0.02f;    // radians

    static ProviderInfo info() {
        ProviderInfo i;
        i.id = "director.stub"; i.name = "Interpolation + IK (built-in)"; i.version = "1";
        i.capabilities.rootPath = i.capabilities.keyPoses = i.capabilities.effectors = true;
        i.capabilities.referenceClips = i.capabilities.deterministic = true;
        return i;
    }

    static MotionResult generate(const MotionRequest& request, MotionProgress* progress = nullptr) {
        MotionResult r;
        StubPlan plan;
        std::vector<stub_detail::ResolvedKeyPose> keyPoses;
        if (!makePlan(request, plan, r, &keyPoses)) return r;
        const MotionSequence& s = *request.sequence;
        const render::Model& m = *request.skeleton;
        auto rootSpace = [](const RootSample& root, render::float3 local) {
            return root.position + render::quat::axisAngle({0, 1, 0}, root.yaw).rotate(local);
        };
        render::Pose pose;
        std::vector<render::mat4> world;
        std::vector<render::Pose> out(plan.frames.size());
        for (size_t f = 0; f < plan.frames.size(); ++f) {
            if (progress && progress->cancelled()) { r.cancelled = true; r.error = "cancelled"; return r; }
            evaluateStubFrame(plan, f, pose, world);
            measure(s, m, plan.effectors, keyPoses, plan.rootBone, plan.frames[f].root, world, pose, f, s.frameTime(f), rootSpace, r);
            out[f] = pose;
            if (progress) progress->set(float(f + 1) / float(plan.frames.size()));
        }
        r.clip = posesToClip(s.name, s.duration, s.fps, m, plan.bind, out);
        r.notifies = s.notifies;
        r.ok = true;
        return r;
    }

    // Resolves the request and samples every per-frame control value (sequential), without evaluating poses.
    // False with r.error / r.diagnostics set when something does not resolve.
    bool plan(const MotionRequest& request, StubPlan& out, MotionResult& r) const { return makePlan(request, out, r, nullptr); }

    // Measures any provider's clip against the request's constraints (effector keys, key poses, root path) with the
    // same tolerances as the stub: hosts call it for providers that report no constraints (neural, external), so a
    // missed target is never hidden. Replaces r.constraints and the max errors; false if the request does not resolve.
    bool audit(const MotionRequest& request, MotionResult& r) const {
        MotionResult scratch;
        StubPlan plan;
        std::vector<stub_detail::ResolvedKeyPose> keyPoses;
        if (!makePlan(request, plan, scratch, &keyPoses)) { r.diagnostics = scratch.diagnostics; return false; }
        const MotionSequence& s = *request.sequence;
        const render::Model& m = *request.skeleton;
        auto rootSpace = [](const RootSample& root, render::float3 local) {
            return root.position + render::quat::axisAngle({0, 1, 0}, root.yaw).rotate(local);
        };
        r.constraints.clear();
        r.maxEffectorError = r.maxKeyPoseError = r.maxRootError = 0;
        render::Pose pose;
        std::vector<render::mat4> world;
        for (size_t f = 0; f < plan.frames.size(); ++f) {
            pose = plan.bind;
            render::sampleClip(r.clip, s.frameTime(f), pose);
            render::worldMatrices(m, pose, world);
            measure(s, m, plan.effectors, keyPoses, plan.rootBone, plan.frames[f].root, world, pose, f, s.frameTime(f), rootSpace, r);
        }
        return true;
    }

private:
    static bool makePlan(const MotionRequest& request, StubPlan& plan, MotionResult& r,
                         std::vector<stub_detail::ResolvedKeyPose>* resolvedKeyPoses) {
        using namespace stub_detail;
        if (!request.sequence || !request.skeleton) { r.error = "request needs a sequence and a skeleton"; return false; }
        const MotionSequence& s = *request.sequence;
        const render::Model& m = *request.skeleton;
        if (m.nodes.empty() || m.order.size() != m.nodes.size()) { r.error = "skeleton has no nodes or no evaluation order"; return false; }
        const size_t frames = s.frameCount();
        if (frames < 2) { r.error = "sequence needs a positive duration and fps"; return false; }
        auto clipNamed = [&](const std::string& name) -> const render::AnimClip* {
            if (request.clip) return request.clip(name);
            for (const auto& c : m.clips) if (c.name == name) return &c;
            return nullptr;
        };
        BoneResolver bones(m, request.roles, request.suggestRoles);

        // Resolve everything up front; unresolved names are errors, never silent skips.
        auto fail = [&](std::string path, std::string message) {
            r.diagnostics.push_back({path, message});
            if (r.error.empty()) r.error = path + ": " + message;
        };
        std::vector<const render::AnimClip*> refClips;
        for (size_t i = 0; i < s.clips.size(); ++i) {
            refClips.push_back(clipNamed(s.clips[i].clip));
            if (!refClips.back()) fail("clips[" + std::to_string(i) + "].clip", "clip '" + s.clips[i].clip + "' not found");
        }
        std::vector<ResolvedKeyPose> keyPoses(s.keyPoses.size());
        for (size_t k = 0; k < s.keyPoses.size(); ++k) {
            const KeyPose& kp = s.keyPoses[k];
            if (!kp.sourceClip.empty()) {
                keyPoses[k].clip = clipNamed(kp.sourceClip);
                if (!keyPoses[k].clip) fail("keyPoses[" + std::to_string(k) + "].sourceClip", "clip '" + kp.sourceClip + "' not found");
            }
            for (size_t b = 0; b < kp.bones.size(); ++b) {
                const int node = bones.find(kp.bones[b].bone);
                if (node < 0) fail("keyPoses[" + std::to_string(k) + "].bones[" + std::to_string(b) + "].bone",
                                   node == -2 ? "bone name is ambiguous, use the hierarchy path" : "bone '" + kp.bones[b].bone + "' not found");
                else keyPoses[k].bones.push_back({node, &kp.bones[b]});
            }
        }
        int rootBone = -1;
        if (const std::string name = s.providerParams.getStr("rootBone"); !name.empty()) {
            rootBone = bones.find(name);
            if (rootBone < 0) fail("providerParams.rootBone", "bone '" + name + "' not found");
        } else {
            rootBone = bones.find({}, "Root");
            if (rootBone < 0) for (size_t i = 0; i < m.nodes.size(); ++i) if (m.nodes[i].parent < 0) { rootBone = int(i); break; }
        }
        std::vector<ResolvedEffector> effectors;
        for (size_t e = 0; e < s.effectors.size(); ++e) {
            const EffectorTrack& tr = s.effectors[e];
            ResolvedEffector re; re.track = &tr;
            re.bone = bones.find(tr.bone, tr.role);
            if (re.bone < 0) { fail("effectors[" + std::to_string(e) + "]", re.bone == -2 ? "bone name is ambiguous" : "bone or role not found"); continue; }
            const std::string role = tr.role.empty() ? bones.roleOf(re.bone) : tr.role;
            re.mid = m.nodes[size_t(re.bone)].parent;
            re.top = re.mid >= 0 ? m.nodes[size_t(re.mid)].parent : -1;
            if (re.bone == rootBone || role == "Hips" || role == "Root") re.mode = EffectorMode::Translate;
            else if (re.top >= 0) re.mode = EffectorMode::TwoBone;
            effectors.push_back(re);
        }
        if (!r.error.empty()) return false;
        // Pelvis first so limbs reach from where the pelvis ends up.
        std::stable_sort(effectors.begin(), effectors.end(), [](const ResolvedEffector& a, const ResolvedEffector& b) {
            return a.mode == EffectorMode::Translate && b.mode != EffectorMode::Translate;
        });

        plan = {};
        plan.model = &m;
        render::bindPose(m, plan.bind);
        plan.clips = refClips;
        plan.effectors = effectors;
        plan.rootBone = rootBone;
        plan.rootEnabled = s.root.enabled;
        // Key poses as per-node overrides: the source clip sampled over the bind pose (its channels), then bone values.
        plan.keyPoses.resize(s.keyPoses.size());
        for (size_t k = 0; k < s.keyPoses.size(); ++k) {
            std::vector<uint8_t> mask(m.nodes.size(), 0);
            render::Pose p = plan.bind;
            if (keyPoses[k].clip) {
                render::sampleClip(*keyPoses[k].clip, s.keyPoses[k].sourceTime, p, 1.f);
                for (const auto& c : keyPoses[k].clip->channels) {
                    if (c.node < 0 || size_t(c.node) >= m.nodes.size() || c.times.empty()) continue;
                    if (c.path == render::AnimChannel::Translation) mask[size_t(c.node)] |= 1;
                    else if (c.path == render::AnimChannel::Rotation) mask[size_t(c.node)] |= 2;
                    else if (c.path == render::AnimChannel::Scale) mask[size_t(c.node)] |= 4;
                }
            }
            for (const auto& [node, kb] : keyPoses[k].bones) {
                p[size_t(node)].r = render::qnormalize(kb->rotation);
                mask[size_t(node)] |= 2;
                if (kb->translation) { p[size_t(node)].t = *kb->translation; mask[size_t(node)] |= 1; }
            }
            for (size_t n = 0; n < m.nodes.size(); ++n)
                if (mask[n]) plan.keyPoses[k].push_back({int(n), mask[n], p[n]});
        }

        // Sequential control values per frame.
        std::vector<float> phase(s.clips.size(), 0.f);
        const float dt = 1.f / s.fps;
        float prevDistance = s.root.enabled ? rootDistanceAt(s.root, s.duration, 0.f) : 0.f;
        plan.frames.resize(frames);
        for (size_t f = 0; f < frames; ++f) {
            StubFrame& fr = plan.frames[f];
            const float t = s.frameTime(f);
            const float distance = s.root.enabled ? rootDistanceAt(s.root, s.duration, t) : 0.f;
            const float pathSpeed = f > 0 ? (distance - prevDistance) / dt : 0.f;
            prevDistance = distance;
            fr.clipTime.assign(s.clips.size(), 0.f);
            fr.clipWeight.assign(s.clips.size(), 0.f);
            for (size_t c = 0; c < s.clips.size(); ++c) {
                const ClipReference& ref = s.clips[c];
                const render::AnimClip& clip = *refClips[c];
                if (t + 1e-6f < ref.start) continue;
                float rate = ref.speed;
                const float refSpeed = clip.rootSpeed > 0 ? clip.rootSpeed
                                                          : float(s.providerParams["referenceSpeed"][ref.clip].toDouble(0));
                if (s.root.enabled && refSpeed > 0) rate *= pathSpeed / refSpeed;
                if (f > 0 && t - dt + 1e-6f >= ref.start) phase[c] += dt * rate;
                float ct = ref.offset + phase[c];
                if (clip.duration > 0) ct = ref.loop ? std::fmod(std::fmod(ct, clip.duration) + clip.duration, clip.duration)
                                                     : std::clamp(ct, 0.f, clip.duration);
                fr.clipTime[c] = ct;
                fr.clipWeight[c] = std::max(ref.weight, 0.f);
            }
            const KeyPoseBlend kb = keyPoseBlendAt(s, t);
            if (kb.a) {
                fr.keyA = int(kb.a - s.keyPoses.data());
                fr.keyB = int(kb.b - s.keyPoses.data());
                fr.alpha = kb.alpha;
            }
            fr.root = sampleRoot(s, t);
            const render::quat yaw = render::quat::axisAngle({0, 1, 0}, fr.root.yaw);
            fr.targets.resize(effectors.size());
            for (size_t e = 0; e < effectors.size(); ++e) {
                const EffectorTrack& tr = *effectors[e].track;
                const EffectorSample es = sampleEffector(tr, t);
                auto& tg = fr.targets[e];
                if (!es.active || es.weight <= 0) continue;
                const bool root = tr.space == EffectorSpace::Root;
                tg.weight = es.weight;
                tg.position = root ? fr.root.position + yaw.rotate(es.position) : es.position;
                if (es.rotation) { tg.rotate = true; tg.rotation = root ? yaw * *es.rotation : *es.rotation; }
            }
        }
        if (resolvedKeyPoses) *resolvedKeyPoses = std::move(keyPoses);
        return true;
    }

    template<class RootSpace>
    static void measure(const MotionSequence& s, const render::Model& m, const std::vector<stub_detail::ResolvedEffector>& effectors,
                        const std::vector<stub_detail::ResolvedKeyPose>& keyPoses, int rootBone, const RootSample& root,
                        const std::vector<render::mat4>& world, const render::Pose& pose, size_t frame, float t,
                        RootSpace rootSpace, MotionResult& r) {
        using namespace stub_detail;
        const float half = 0.5f / s.fps;
        auto atKey = [&](float keyTime) { return std::abs(keyTime - t) <= half && size_t(std::lround(double(keyTime) * s.fps)) == frame; };
        for (const auto& e : effectors) {
            for (const auto& k : e.track->keys) {
                if (!atKey(k.time) || k.weight < 0.999f) continue;
                const render::float3 target = e.track->space == EffectorSpace::Root ? rootSpace(root, k.position) : k.position;
                const float err = render::length(positionOf(world[size_t(e.bone)]) - target);
                r.constraints.push_back({"effector", e.track->id, k.time, err, err <= kEffectorTolerance});
                r.maxEffectorError = std::max(r.maxEffectorError, err);
            }
        }
        for (size_t k = 0; k < s.keyPoses.size(); ++k) {
            if (!atKey(s.keyPoses[k].time) || keyPoses[k].bones.empty()) continue;
            float err = 0;
            for (const auto& [node, kb] : keyPoses[k].bones)
                if (node != rootBone) err = std::max(err, angleBetween(pose[size_t(node)].r, kb->rotation));
            r.constraints.push_back({"keyPose", s.keyPoses[k].id, s.keyPoses[k].time, err, err <= kKeyPoseTolerance});
            r.maxKeyPoseError = std::max(r.maxKeyPoseError, err);
        }
        if (s.root.enabled && rootBone >= 0 && m.nodes[size_t(rootBone)].parent < 0) {
            const render::float3 p = positionOf(world[size_t(rootBone)]);
            const render::float3 bindT = m.nodes[size_t(rootBone)].t;
            const float err = std::hypot(p.x - (bindT.x + root.position.x), p.z - (bindT.z + root.position.z));
            r.maxRootError = std::max(r.maxRootError, err);
        }
    }
};

inline void registerBuiltinMotionProviders(MotionProviderRegistry& registry = MotionProviderRegistry::global()) {
    registry.add(StubMotionProvider::info(), StubMotionProvider::generate);
}

} // namespace aiverse::animation::director
