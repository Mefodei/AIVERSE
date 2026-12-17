// Motion Director stage G7: external provider adapter (protocol aiverse.motion/1), clip JSON round trip and the
// host audit that measures any provider's clip against the sequence constraints.
#include "engine/animation/director/ExternalMotionProvider.h"
#include "engine/animation/director/StubMotionProvider.h"
#include "engine/render/ProceduralHumanoid.h"
#include <aiverselib/animation/HumanoidProfile.h>
#include <cmath>
#include <cstdio>

// Host tests do not link the platform runtime, matching animation_generic_retarget.
namespace aiverse::platform { bool readContentFile(const std::string&, std::string&) { return false; } }

using namespace aiverse;
using namespace aiverse::animation::director;
using render::float3;

static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "motion_director_external: FAIL %s\n", what); ++failures; }
}
static float3 pos(const render::mat4& m) { return {m.at(0, 3), m.at(1, 3), m.at(2, 3)}; }

struct Rig {
    render::Model model;
    render::humanoid::HumanoidBones bones;
    Rig() { model = render::humanoid::makeHumanoid(&bones); }
};

static MotionRequest request(const Rig& rig, const MotionSequence& s) {
    MotionRequest req; req.sequence = &s; req.skeleton = &rig.model;
    req.suggestRoles = [](const render::Model& m) {
        std::map<std::string, std::string> out;
        for (const auto& [role, path] : aiverse::lib::animation::suggestHumanoidRoles(m)) out[aiverse::lib::animation::roleName(role)] = path;
        return out;
    };
    return req;
}

static MotionSequence reachSequence(const Rig& rig) {
    render::Pose p; render::bindPose(rig.model, p);
    std::vector<render::mat4> w; render::worldMatrices(rig.model, p, w);
    MotionSequence s;
    s.name = "reach"; s.duration = 2; s.fps = 30;
    s.provider = "acme.motion";
    s.root.enabled = true;
    s.root.path.interpolation = PathInterpolation::Linear;
    s.root.path.points = {{0, 0, 0}, {0, 0, 1}};
    s.root.path.build();
    s.root.timing = {{0, 0}, {2, 1}};
    EffectorTrack reach;
    reach.id = "reach"; reach.role = "RightHand"; reach.fade = 0.4f;
    reach.keys = {{1, pos(w[size_t(rig.bones.hand[1])]) + float3{0, 0.3f, 0.6f}, {}, 1, false}};
    s.effectors = {reach};
    s.providerParams.set("style", Json::string("calm"));
    return s;
}

static void manifests() {
    ExternalProviderManifest m;
    std::string error;
    check(parseExternalProviderManifest(Json::parse(R"({"id":"acme.motion","name":"Acme","command":["python3","provider.py"],
        "capabilities":{"prompts":true,"effectors":true},"timeoutSeconds":5000})"), m, error), error.c_str());
    check(m.info.capabilities.prompts && m.info.capabilities.remote && !m.info.capabilities.keyPoses, "manifest capabilities, always remote");
    check(m.command.size() == 2 && m.timeoutSeconds == 3600, "manifest command and clamped timeout");
    check(!parseExternalProviderManifest(Json::parse(R"({"id":"director.fake","command":["x"]})"), m, error), "reserved id prefix rejected");
    check(!parseExternalProviderManifest(Json::parse(R"({"id":"Bad Id","command":["x"]})"), m, error), "bad id rejected");
    check(!parseExternalProviderManifest(Json::parse(R"({"id":"acme.motion","command":[]})"), m, error), "empty command rejected");
}

static void roundTrip(const Rig& rig) {
    MotionSequence s = reachSequence(rig);
    s.provider = "director.stub";
    auto req = request(rig, s);
    MotionResult r = generateMotion(req);
    check(r.ok, r.error.c_str());
    render::AnimClip back;
    std::string error;
    check(clipFromAuthoringJson(clipToAuthoringJson(r.clip, rig.model, "reach"), rig.model, s.duration, back, error), error.c_str());
    bool same = back.channels.size() == r.clip.channels.size();
    for (size_t c = 0; same && c < back.channels.size(); ++c) {
        const auto &a = back.channels[c], &b = r.clip.channels[c];
        same = a.node == b.node && a.path == b.path && a.times.size() == b.times.size() && a.values.size() == b.values.size();
        for (size_t i = 0; same && i < a.values.size(); ++i) same = std::abs(a.values[i] - b.values[i]) <= 1e-6f;
    }
    check(same, "authoring clip JSON round trip");
    check(!clipFromAuthoringJson(Json::parse(R"({"channels":[{"node":"nope","path":"rotation","times":[0],"values":[[0,0,0,1]]}]})"),
                                 rig.model, 2, back, error), "unknown node rejected");
    check(!clipFromAuthoringJson(Json::parse(R"({"channels":[{"node":"head","path":"rotation","times":[0,0],"values":[[0,0,0,1],[0,0,0,1]]}]})"),
                                 rig.model, 2, back, error), "non-increasing times rejected");
    check(!clipFromAuthoringJson(Json::parse(R"({"channels":[{"node":"head","path":"rotation","times":[0],"values":[[0,0,1]]}]})"),
                                 rig.model, 2, back, error), "wrong value size rejected");
}

static void adapter(const Rig& rig) {
    const MotionSequence s = reachSequence(rig);
    ExternalProviderManifest manifest;
    manifest.info.id = "acme.motion"; manifest.info.name = "Acme"; manifest.command = {"acme"};
    std::string seen;
    // A well-behaved process: answers with the stub's motion for the same sequence.
    auto good = [&](const ExternalProviderManifest&, const std::string& text, std::string& reply, std::string&, MotionProgress*) {
        seen = text;
        const Json j = Json::parse(text);
        MotionSequence local = parseSequence(j["sequence"]);
        local.provider = "director.stub";
        auto req = request(rig, local);
        MotionResult r = generateMotion(req);
        Json out = Json::object();
        out.set("ok", Json::fromBool(r.ok));
        out.set("clip", clipToAuthoringJson(r.clip, rig.model, "reach"));
        reply = out.dump(-1);
        return true;
    };
    MotionProviderRegistry registry;
    registerExternalMotionProvider(registry, manifest, good);
    auto req = request(rig, s);
    MotionResult r = generateMotion(req, nullptr, registry);
    check(r.ok, r.error.c_str());
    const Json sent = Json::parse(seen);
    check(sent.getStr("protocol") == kExternalMotionProtocol && sent.getStr("provider") == "acme.motion", "request protocol and provider");
    check(sent["skeleton"]["nodes"].size() == rig.model.nodes.size() && sent["roles"].getStr("RightHand").size() > 0, "request skeleton and roles");
    check(sent["params"].getStr("style") == "calm" && sent["sequence"]["effectors"].size() == 1, "request params and sequence");
    check(r.constraints.empty(), "adapter does not invent constraints");
    check(StubMotionProvider{}.audit(req, r), "audit resolves the request");
    const ConstraintReport* reach = nullptr;
    for (const auto& c : r.constraints) if (c.kind == "effector" && c.id == "reach") reach = &c;
    check(reach && reach->met && r.maxRootError < 1e-3f, "audit: good provider meets the target and the path");

    // A lazy process: returns an empty clip (bind pose). The audit reports the missed target and root path.
    auto lazy = [](const ExternalProviderManifest&, const std::string&, std::string& reply, std::string&, MotionProgress*) {
        reply = R"({"ok":true,"clip":{"id":"x","channels":[]}})"; return true;
    };
    MotionProviderRegistry lazyRegistry;
    registerExternalMotionProvider(lazyRegistry, manifest, lazy);
    MotionResult l = generateMotion(req, nullptr, lazyRegistry);
    check(l.ok && StubMotionProvider{}.audit(req, l), "lazy provider audited");
    bool missed = false;
    for (const auto& c : l.constraints) if (c.kind == "effector" && c.id == "reach") missed = !c.met;
    check(missed && l.maxRootError > 0.5f, "audit: missed target and root path are reported");

    auto fails = [](const ExternalProviderManifest&, const std::string&, std::string& reply, std::string&, MotionProgress*) {
        reply = R"({"ok":false,"error":"model not loaded"})"; return true;
    };
    auto garbage = [](const ExternalProviderManifest&, const std::string&, std::string& reply, std::string&, MotionProgress*) {
        reply = "not json"; return true;
    };
    auto dies = [](const ExternalProviderManifest&, const std::string&, std::string&, std::string& error, MotionProgress*) {
        error = "command exited with status 1"; return false;
    };
    for (auto [runner, what, needle] : {std::tuple{external_motion::Runner(fails), "provider error passed through", "model not loaded"},
                                        std::tuple{external_motion::Runner(garbage), "invalid JSON reported", "invalid JSON"},
                                        std::tuple{external_motion::Runner(dies), "process failure reported", "status 1"}}) {
        MotionProviderRegistry reg;
        registerExternalMotionProvider(reg, manifest, runner);
        MotionResult e = generateMotion(req, nullptr, reg);
        check(!e.ok && e.error.find(needle) != std::string::npos, what);
    }
}

int main() {
    registerBuiltinMotionProviders();
    Rig rig;
    manifests();
    roundTrip(rig);
    adapter(rig);
    if (failures) return 1;
    std::printf("motion_director_external: OK\n");
    return 0;
}
