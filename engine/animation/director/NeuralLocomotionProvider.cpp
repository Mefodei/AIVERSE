// SYNAPSE N5: neural locomotion provider. The network runs in NeuralSession (CPU reference / GPU twin of
// NeuralOps.h); this file is sampling, phase integration and clip assembly (per frame control code, presentation data),
// outside the GPU twin rule.
#include "engine/animation/director/NeuralLocomotionProvider.h"

#include "ClipBake.h"
#include "engine/data/Json.h"
#include "engine/neural/OnnxReader.h"

#include <cmath>
#include <fstream>
#include <sstream>

namespace aiverse::neural {
namespace ad = animation::director;

static constexpr float kTwoPi = 6.28318530717958647692f;

std::string LocomotionSpec::toJson() const {
    Json j = Json::object();
    Json a = Json::array(), t = Json::array();
    for (const auto& n : joints) a.push(Json::string(n));
    for (const auto& n : translationJoints) t.push(Json::string(n));
    j.set("joints", a);
    j.set("translationJoints", t);
    j.set("speedScale", Json::number(double(speedScale), 6));
    return j.dump();
}

bool LocomotionSpec::fromJson(const std::string& text, LocomotionSpec& out, std::string& error) {
    try {
        const Json j = Json::parse(text);
        out = {};
        for (const Json& n : j["joints"].items()) out.joints.push_back(n.str());
        for (const Json& n : j["translationJoints"].items()) out.translationJoints.push_back(n.str());
        out.speedScale = float(j["speedScale"].toDouble(4.0));
        if (out.joints.empty() || out.speedScale <= 0) { error = "sidecar needs joints and a positive speedScale"; return false; }
        return true;
    } catch (const std::exception& e) {
        error = std::string("sidecar: ") + e.what();
        return false;
    }
}

static int findNode(const render::Model& m, const std::string& name) {
    for (size_t i = 0; i < m.nodes.size(); ++i)
        if (m.nodes[i].name == name) return int(i);
    return -1;
}

static bool resolveSpec(const render::Model& m, const LocomotionSpec& spec, std::vector<int>& rot, std::vector<int>& tr,
                        std::string& error) {
    rot.clear();
    tr.clear();
    for (const auto& n : spec.joints) {
        rot.push_back(findNode(m, n));
        if (rot.back() < 0) { error = "joint '" + n + "' not found in the skeleton"; return false; }
    }
    for (const auto& n : spec.translationJoints) {
        tr.push_back(findNode(m, n));
        if (tr.back() < 0) { error = "translation joint '" + n + "' not found in the skeleton"; return false; }
    }
    return true;
}

bool locomotionDataset(const render::Model& m, const std::vector<LocomotionClip>& clips, const LocomotionSpec& spec,
                       uint32_t samples, NeuralDataset& out, std::string& error) {
    std::vector<int> rot, tr;
    if (!resolveSpec(m, spec, rot, tr, error)) return false;
    render::Pose bind, pose;
    render::bindPose(m, bind);
    std::vector<float> obs(3), act(spec.outputs());
    uint32_t episode = 0;
    for (const LocomotionClip& c : clips) {
        if (!c.clip || c.clip->duration <= 0) { error = "clip without duration"; return false; }
        for (uint32_t k = 0; k < samples; ++k) {
            const float phase = float(k) / float(samples);
            pose = bind;
            render::sampleClip(*c.clip, phase * c.clip->duration, pose, 1.f);
            obs = {c.speed / spec.speedScale, std::sin(kTwoPi * phase), std::cos(kTwoPi * phase)};
            size_t o = 0;
            for (int n : rot) {
                render::quat q = render::qnormalize(pose[size_t(n)].r);
                if (render::dot(q, bind[size_t(n)].r) < 0) q = {-q.x, -q.y, -q.z, -q.w};   // one hemisphere
                act[o++] = q.x; act[o++] = q.y; act[o++] = q.z; act[o++] = q.w;
            }
            for (int n : tr) {
                act[o++] = pose[size_t(n)].t.x; act[o++] = pose[size_t(n)].t.y; act[o++] = pose[size_t(n)].t.z;
            }
            act[o] = 1.f / c.clip->duration;   // cycles per second
            if (!out.add(k, uint32_t(episode), episode, 0.f, obs, act)) { error = "dataset row size mismatch"; return false; }
        }
        ++episode;
    }
    return true;
}

static ad::ProviderInfo locomotionInfo() {
    ad::ProviderInfo i;
    i.id = "neural.locomotion";
    i.name = "Neural locomotion (SYNAPSE)";
    i.version = "1";
    i.capabilities.rootPath = true;
    i.capabilities.deterministic = true;
    return i;
}

static bool readText(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::stringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

static ad::MotionResult generateLocomotion(const std::function<std::string(const std::string&)>& resolve,
                                           const ad::MotionRequest& request, ad::MotionProgress* progress) {
    ad::MotionResult r;
    if (!request.sequence || !request.skeleton) { r.error = "request needs a sequence and a skeleton"; return r; }
    const ad::MotionSequence& s = *request.sequence;
    const render::Model& m = *request.skeleton;
    const size_t frames = s.frameCount();
    if (frames < 2) { r.error = "sequence needs a positive duration and fps"; return r; }
    const std::string modelPath = s.providerParams.getStr("model");
    if (modelPath.empty()) { r.error = "providerParams.model: path of the locomotion model is missing"; return r; }
    const std::string file = resolve ? resolve(modelPath) : modelPath;

    std::string error, sidecar;
    LocomotionSpec spec;
    if (!readText(file + ".json", sidecar) || !LocomotionSpec::fromJson(sidecar, spec, error)) {
        r.error = "providerParams.model: " + (error.empty() ? std::string("sidecar .onnx.json not found") : error);
        return r;
    }
    std::vector<int> rot, tr;
    if (!resolveSpec(m, spec, rot, tr, error)) { r.error = error; return r; }
    NeuralModel graph;
    if (!loadOnnxFile(file, graph, error)) { r.error = "providerParams.model: " + error; return r; }
    if (graph.inputs.size() != 1 || graph.outputs.empty()) { r.error = "locomotion model needs one input and one output"; return r; }
    SessionOptions opt;
    opt.inputShapes.push_back({graph.inputs[0].name, Shape{1, 3}});
    NeuralSession session;
    if (!session.create(graph, opt, error)) { r.error = "locomotion model: " + error; return r; }
    const Shape* outShape = session.outputShape(graph.outputs[0].name);
    if (!outShape || elementCount(*outShape) != spec.outputs()) {
        r.error = "locomotion model output size does not match its sidecar (" + std::to_string(spec.outputs()) + " values)";
        return r;
    }

    int rootBone = -1;
    if (const std::string name = s.providerParams.getStr("rootBone"); !name.empty()) {
        rootBone = findNode(m, name);
        if (rootBone < 0) { r.error = "providerParams.rootBone: bone '" + name + "' not found"; return r; }
    } else {
        for (size_t i = 0; i < m.nodes.size(); ++i)
            if (m.nodes[i].parent < 0) { rootBone = int(i); break; }
    }
    const float fixedSpeed = float(s.providerParams["speed"].toDouble(0.0));
    float phase = float(s.providerParams["phase"].toDouble(0.0));
    const float dt = 1.f / s.fps;

    render::Pose bind, pose;
    render::bindPose(m, bind);
    std::vector<render::Pose> out(frames);
    std::span<float> in = session.input(graph.inputs[0].name);
    for (size_t f = 0; f < frames; ++f) {
        if (progress && progress->cancelled()) { r.cancelled = true; r.error = "cancelled"; return r; }
        const float t = s.frameTime(f);
        float speed = fixedSpeed;
        if (s.root.enabled && s.root.path.built()) {
            const float a = std::max(0.f, t - dt * .5f), b = std::min(s.duration, t + dt * .5f);
            speed = b > a ? (ad::rootDistanceAt(s.root, s.duration, b) - ad::rootDistanceAt(s.root, s.duration, a)) / (b - a) : 0.f;
        }
        in[0] = speed / spec.speedScale;
        in[1] = std::sin(kTwoPi * phase);
        in[2] = std::cos(kTwoPi * phase);
        if (!session.run()) { r.error = "locomotion model: " + session.lastError(); return r; }
        std::span<const float> y = session.output(graph.outputs[0].name);
        pose = bind;
        size_t o = 0;
        for (int n : rot) { pose[size_t(n)].r = render::qnormalize({y[o], y[o + 1], y[o + 2], y[o + 3]}); o += 4; }
        for (int n : tr) { pose[size_t(n)].t = {y[o], y[o + 1], y[o + 2]}; o += 3; }
        const float rate = std::max(0.f, y[o]);
        if (s.root.enabled && rootBone >= 0) {
            const ad::RootSample root = ad::sampleRoot(s, t);
            auto& rp = pose[size_t(rootBone)];
            const auto& rb = bind[size_t(rootBone)];
            rp.t = {rb.t.x + root.position.x, rp.t.y + root.position.y, rb.t.z + root.position.z};
            rp.r = render::qnormalize(render::quat::axisAngle({0, 1, 0}, root.yaw) * rp.r);
        }
        out[f] = pose;
        phase += rate * dt;
        phase -= std::floor(phase);
        if (progress) progress->set(float(f + 1) / float(frames));
    }
    r.clip = ad::posesToClip(s.name, s.duration, s.fps, m, bind, out);
    r.notifies = s.notifies;
    r.ok = true;
    return r;
}

void registerNeuralMotionProviders(ad::MotionProviderRegistry& registry,
                                   std::function<std::string(const std::string&)> resolve) {
    registry.add(locomotionInfo(), [resolve = std::move(resolve)](const ad::MotionRequest& request, ad::MotionProgress* progress) {
        return generateLocomotion(resolve, request, progress);
    });
}

} // namespace aiverse::neural
