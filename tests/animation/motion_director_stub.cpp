// Motion Director stage G2: provider interface, registry and the built-in "director.stub" provider on the shared
// procedural humanoid (engine/render/ProceduralHumanoid.h).
#include "engine/animation/director/StubMotionProvider.h"
#include "engine/render/ProceduralHumanoid.h"
#include <aiverselib/animation/HumanoidProfile.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>

// Host tests do not link the platform runtime, matching animation_generic_retarget.
namespace aiverse::platform { bool readContentFile(const std::string&, std::string&) { return false; } }

using namespace aiverse;
using namespace aiverse::animation::director;
using render::float3;
using render::quat;

static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "motion_director_stub: FAIL %s\n", what); ++failures; }
}
static bool near(float a, float b, float eps = 1e-3f) { return std::abs(a - b) <= eps; }
static float3 pos(const render::mat4& m) { return {m.at(0, 3), m.at(1, 3), m.at(2, 3)}; }

struct Rig {
    render::Model model;
    render::humanoid::HumanoidBones bones;
    Rig() { model = render::humanoid::makeHumanoid(&bones); }
    std::vector<render::mat4> sample(const render::AnimClip& clip, float t) const {
        render::Pose p; render::bindPose(model, p); render::sampleClip(clip, t, p, 1.f);
        std::vector<render::mat4> w; render::worldMatrices(model, p, w); return w;
    }
    std::vector<render::mat4> bindWorld() const {
        render::Pose p; render::bindPose(model, p);
        std::vector<render::mat4> w; render::worldMatrices(model, p, w); return w;
    }
};

static const ConstraintReport* find(const MotionResult& r, const char* kind, const char* id) {
    for (const auto& c : r.constraints) if (c.kind == kind && c.id == id) return &c;
    return nullptr;
}

static MotionResult run(const Rig& rig, const MotionSequence& s, MotionProgress* progress = nullptr) {
    MotionRequest req; req.sequence = &s; req.skeleton = &rig.model;
    req.suggestRoles = [](const render::Model& m) {   // host-provided, as the editor ops do
        std::map<std::string, std::string> out;
        for (const auto& [role, path] : aiverse::lib::animation::suggestHumanoidRoles(m)) out[aiverse::lib::animation::roleName(role)] = path;
        return out;
    };
    return generateMotion(req, progress);
}

static void registry() {
    auto list = MotionProviderRegistry::global().list();
    check(list.size() == 1 && list[0].id == "director.stub", "built-in registry holds the stub provider");
    check(list[0].capabilities.effectors && list[0].capabilities.rootPath && !list[0].capabilities.prompts, "stub capabilities");
    MotionProviderRegistry local;
    check(local.add(StubMotionProvider::info(), StubMotionProvider::generate) && !local.add(StubMotionProvider::info(), StubMotionProvider::generate), "duplicate id rejected");
    auto info = StubMotionProvider::info();
    info.id = "test.once";
    check(!local.add(info, {}), "empty operation rejected");
    check(local.add(info, [&](const MotionRequest&, MotionProgress*) {
        MotionResult result;
        result.ok = local.remove(info.id);
        return result;
    }), "register a one-shot operation");
    auto once = local.find(info.id);
    check(once && once({}, nullptr).ok && !local.find(info.id), "dispatch releases registry lock");
    check(local.remove("director.stub") && !local.find("director.stub"), "provider removal");
}

static void walkAlongPath(const Rig& rig) {
    MotionSequence s;
    s.name = "walk-path"; s.duration = 4; s.fps = 30;
    s.root.enabled = true;
    s.root.path.interpolation = PathInterpolation::Linear;
    s.root.path.points = {{0, 0, 0}, {0, 0, 2}, {2, 0, 2}};
    s.root.path.build();
    s.root.timing = {{0, 0}, {4, 4}};                     // 1 m/s
    s.clips = {{"Walk_IP", 0, 0, 1, 1, true}};
    s.providerParams.member("referenceSpeed").set("Walk_IP", Json::number(1.2, 6));
    MotionProgress progress;
    MotionResult r = run(rig, s, &progress);
    check(r.ok, r.error.c_str());
    check(near(progress.fraction(), 1), "progress reaches 1");
    check(r.maxRootError < 1e-4f, "root follows the path exactly");
    check(near(r.clip.duration, 4) && !r.clip.channels.empty(), "clip produced");
    auto w = rig.sample(r.clip, 3.f);                      // 3 m along: 1 m along the second segment
    const float3 root = pos(w[size_t(rig.bones.root)]);
    check(near(root.x, 1, 2e-3f) && near(root.z, 2, 2e-3f), "baked root position at 3 s");
    // Facing along +X on the second segment: the root's forward (+Z) maps to +X.
    const float3 fwd = render::rotationOf(w[size_t(rig.bones.root)]).rotate({0, 0, 1});
    check(near(fwd.x, 1, 1e-2f), "root faces along the path");
    // Walk cycle plays: the feet are not frozen in the bind pose.
    auto a = rig.sample(r.clip, 1.f), b = rig.sample(r.clip, 1.4f);
    const float3 la = pos(a[size_t(rig.bones.foot[0])]) - pos(a[size_t(rig.bones.root)]);
    const float3 lb = pos(b[size_t(rig.bones.foot[0])]) - pos(b[size_t(rig.bones.root)]);
    check(render::length(la - lb) > 0.05f, "reference walk clip animates the legs");

    MotionResult again = run(rig, s);
    bool same = again.clip.channels.size() == r.clip.channels.size();
    for (size_t i = 0; same && i < r.clip.channels.size(); ++i) same = again.clip.channels[i].values == r.clip.channels[i].values;
    check(same, "stub provider is deterministic");
}

static void reachAndPoses(const Rig& rig) {
    const auto bind = rig.bindWorld();
    const float3 hand = pos(bind[size_t(rig.bones.hand[1])]);
    MotionSequence s;
    s.name = "reach"; s.duration = 2; s.fps = 30;
    EffectorTrack reach;
    reach.id = "reach"; reach.role = "RightHand"; reach.fade = 0.4f;
    const quat palm = quat::axisAngle({1, 0, 0}, -1.2f);
    reach.keys = {{1, hand + float3{0, 0.3f, 0.3f}, palm, 1, false}};
    EffectorTrack plant;                                   // left foot, root space, held on the ground
    plant.id = "plant"; plant.bone = "footL"; plant.space = EffectorSpace::Root; plant.fade = 0;
    const float3 foot = pos(bind[size_t(rig.bones.foot[0])]);
    plant.keys = {{0, foot + float3{0, 0.05f, 0.15f}, {}, 1, true}, {2, foot + float3{0, 0.05f, 0.15f}, {}, 1, false}};
    EffectorTrack pelvis;                                  // crouch: pelvis down 0.15 m at 1.5 s
    pelvis.id = "crouch"; pelvis.role = "Hips"; pelvis.fade = 0.5f;
    pelvis.keys = {{1.5f, pos(bind[size_t(rig.bones.hips)]) + float3{0, -0.15f, 0}, {}, 1, false}};
    s.effectors = {reach, plant, pelvis};
    KeyPose look; look.id = "look"; look.time = 0.5f; look.hold = 0.2f;
    look.bones = {{"head", quat::axisAngle({0, 1, 0}, 0.6f), {}}};
    KeyPose back; back.id = "back"; back.time = 1.7f;
    back.bones = {{"head", quat{}, {}}};
    s.keyPoses = {look, back};
    MotionResult r = run(rig, s);
    check(r.ok, r.error.c_str());
    const ConstraintReport* hit = find(r, "effector", "reach");
    check(hit && hit->met, "hand reaches the target at its key");
    const ConstraintReport* foot0 = find(r, "effector", "plant");
    check(foot0 && foot0->met, "planted foot meets its root-space target");
    const ConstraintReport* crouch = find(r, "effector", "crouch");
    check(crouch && crouch->met, "pelvis effector moves the hips");
    const ConstraintReport* lk = find(r, "keyPose", "look");
    check(lk && lk->met, "head key pose met");
    check(r.maxEffectorError <= StubMotionProvider::kEffectorTolerance, "all effector keys within tolerance");

    auto w = rig.sample(r.clip, 1.f);
    const quat handRot = render::rotationOf(w[size_t(rig.bones.hand[1])]);
    check(std::abs(render::dot(handRot, palm)) > 0.999f, "hand end rotation applied");
    // Foot held during the crouch (contact key holds until the next key at 2 s).
    auto c = rig.sample(r.clip, 1.5f);
    check(render::length(pos(c[size_t(rig.bones.foot[0])]) - (foot + float3{0, 0.05f, 0.15f})) < 0.01f, "foot stays planted while the pelvis drops");
    check(pos(c[size_t(rig.bones.hips)]).y < pos(bind[size_t(rig.bones.hips)]).y - 0.1f, "pelvis lowered");
    // Between key poses the head turns part way (eased blend).
    render::Pose mid; render::bindPose(rig.model, mid); render::sampleClip(r.clip, 1.2f, mid, 1.f);
    const float yaw = 2.f * std::asin(std::clamp(mid[size_t(rig.bones.head)].r.y, -1.f, 1.f));
    check(yaw > 0.05f && yaw < 0.55f, "head blends between key poses");
}

static void errorsAndCancel(const Rig& rig) {
    MotionSequence s; s.duration = 1; s.fps = 30;
    EffectorTrack bad; bad.id = "x"; bad.bone = "tail"; bad.keys = {{0.5f, {}, {}, 1, false}};
    s.effectors = {bad};
    MotionResult r = run(rig, s);
    check(!r.ok && r.error.find("not found") != std::string::npos, "unknown bone is an error");
    s.effectors.clear();
    s.clips = {{"Dance", 0, 0, 1, 1, true}};
    check(!run(rig, s).ok, "unknown reference clip is an error");
    s.clips.clear();
    s.provider = "nvidia.kimodo";
    r = run(rig, s);
    check(!r.ok && r.error.find("unknown motion provider") != std::string::npos, "unknown provider reported");
    s.provider = "director.stub";
    s.duration = 0;
    check(!run(rig, s).ok, "invalid sequence rejected before the provider runs");
    s.duration = 1;
    EffectorTrack far; far.id = "far"; far.role = "LeftHand"; far.keys = {{0.5f, {0, 1.5f, 5}, {}, 1, false}};
    s.effectors = {far};
    r = run(rig, s);
    const ConstraintReport* miss = find(r, "effector", "far");
    check(r.ok && miss && !miss->met && miss->error > 3, "unreachable target is reported as missed, not hidden");
    s.effectors.clear();
    MotionProgress cancel; cancel.cancel();
    r = run(rig, s, &cancel);
    check(!r.ok && r.cancelled, "cancellation honoured");
}

int main() {
    registerBuiltinMotionProviders();
    Rig rig;
    registry();
    walkAlongPath(rig);
    reachAndPoses(rig);
    errorsAndCancel(rig);
    if (failures) { std::fprintf(stderr, "motion_director_stub: %d failure(s)\n", failures); return 1; }
    std::printf("motion_director_stub: OK\n");
    return 0;
}
