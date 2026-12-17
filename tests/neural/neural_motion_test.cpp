// SYNAPSE N5: neural locomotion provider on the shared procedural humanoid (engine/render/ProceduralHumanoid.h).
//
// The model (tests/neural/fixtures/humanoid_locomotion.onnx + .onnx.json) was trained on 7 looping in-place gaits
// (0.8 .. 3.6 m/s). The test generates motion at 2.0 m/s, a speed it never saw, and compares it with the gait the
// procedural generator authors for that speed (phase-aligned mean joint angle error). It also checks root path
// following, provider registration and error reporting.
// Regenerate the fixture:
//   neural_motion_test tests/neural/fixtures --record locomotion.synds   (writes the sidecar next to the fixtures)
//   python3 tools/neural/train_policy.py locomotion.synds --out tests/neural/fixtures/humanoid_locomotion.onnx
//       --hidden 96,96 --epochs 400   (same command as the line above)
#include "engine/animation/director/NeuralLocomotionProvider.h"
#include "engine/render/ProceduralHumanoid.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <stdexcept>

// Host tests do not link the platform runtime, matching the Motion Director tests.
namespace aiverse::platform { bool readContentFile(const std::string&, std::string&) { return false; } }

using namespace aiverse;
using namespace aiverse::neural;
namespace ad = aiverse::animation::director;

static void check(bool ok, const std::string& why) {
    if (!ok) throw std::runtime_error(why);
}

static LocomotionSpec specFor(const render::Model& m, const render::humanoid::HumanoidBones& b) {
    LocomotionSpec s;
    const int single[] = {b.hips, b.spine, b.chest, b.upperChest, b.neck, b.head};
    for (int n : single) s.joints.push_back(m.nodes[size_t(n)].name);
    for (int k = 0; k < 2; ++k) {
        const int limb[] = {b.thigh[k], b.shin[k], b.foot[k], b.toe[k], b.clavicle[k], b.upperArm[k], b.foreArm[k], b.hand[k]};
        for (int n : limb) s.joints.push_back(m.nodes[size_t(n)].name);
    }
    s.translationJoints = {m.nodes[size_t(b.hips)].name};
    s.speedScale = 4.f;
    return s;
}

static float angle(render::quat a, render::quat c) {
    return 2.f * std::acos(std::min(1.f, std::abs(render::dot(render::qnormalize(a), render::qnormalize(c)))));
}

// Mean joint angle error of `clip` (frames over `seconds`) against looping `ref`, best phase offset.
static float alignedError(const render::Model& m, const std::vector<int>& joints, const render::AnimClip& clip, float seconds,
                          const render::AnimClip& ref) {
    render::Pose bind, a, c;
    render::bindPose(m, bind);
    float best = 1e9f;
    for (int off = 0; off < 100; ++off) {
        float sum = 0;
        int n = 0;
        for (float t = 0; t <= seconds; t += 1.f / 30.f) {
            a = bind; c = bind;
            render::sampleClip(clip, t, a, 1.f);
            render::sampleClip(ref, std::fmod(float(off) / 100.f * ref.duration + t, ref.duration), c, 1.f);
            for (int j : joints) { sum += angle(a[size_t(j)].r, c[size_t(j)].r); ++n; }
        }
        best = std::min(best, sum / float(n));
    }
    return best;
}

int main(int argc, char** argv) {
    try {
        const std::string dir = argc > 1 ? argv[1] : "tests/neural/fixtures";
        render::humanoid::HumanoidBones b;
        render::Model train = render::humanoid::makeHumanoid(&b);
        const size_t first = train.clips.size();
        render::humanoid::addGaitVariants(train, b, 7);
        const LocomotionSpec spec = specFor(train, b);
        std::vector<render::AnimClip> inPlace;
        std::vector<LocomotionClip> clips;
        for (size_t i = first; i < train.clips.size(); ++i) inPlace.push_back(render::humanoid::stripRootMotion(train.clips[i], b.root, train.clips[i].name));
        for (size_t i = 0; i < inPlace.size(); ++i) clips.push_back({&inPlace[i], .8f + 2.8f * float(i) / 6.f});
        NeuralDataset data;
        std::string err;
        check(locomotionDataset(train, clips, spec, 240, data, err), err);
        check(data.rows() == 7 * 240 && data.observationSize() == 3 && data.actionSize() == spec.outputs(), "dataset shape");
        if (argc > 3 && std::string(argv[2]) == "--record") {
            check(data.save(argv[3], err), err);
            std::ofstream(dir + "/humanoid_locomotion.onnx.json") << spec.toJson() << "\n";
            std::cout << "wrote " << data.rows() << " rows, " << spec.outputs() << " outputs\n";
            return 0;
        }

        ad::MotionProviderRegistry registry;
        registerNeuralMotionProviders(registry, [&](const std::string& p) { return dir + "/" + p; });
        auto provider = registry.find("neural.locomotion");
        const auto providers = registry.list();
        check(provider && providers.size() == 1 && providers[0].id == "neural.locomotion" &&
              providers[0].capabilities.rootPath, "provider registered");

        // Reference gait at 2.0 m/s (not in the training set) from the same procedural generator.
        render::humanoid::HumanoidBones rb;
        render::Model refModel = render::humanoid::makeHumanoid(&rb);
        const size_t refFirst = refModel.clips.size();
        render::humanoid::addGaitVariants(refModel, rb, 8);   // Gait03 of 8: 0.8 + 2.8 * 3/7 = 2.0 m/s
        const render::AnimClip ref = render::humanoid::stripRootMotion(refModel.clips[refFirst + 3], rb.root, "ref");
        std::vector<int> joints;
        for (const auto& n : spec.joints)
            for (size_t i = 0; i < train.nodes.size(); ++i) if (train.nodes[i].name == n) joints.push_back(int(i));

        ad::MotionSequence s;
        s.name = "neural-2ms"; s.duration = 3; s.fps = 30;
        s.provider = "neural.locomotion";
        s.providerParams.set("model", Json::string("humanoid_locomotion.onnx"));
        s.providerParams.set("speed", Json::number(2.0, 3));
        ad::MotionRequest req; req.sequence = &s; req.skeleton = &train;
        ad::MotionResult r = provider(req, nullptr);
        check(r.ok, "generate: " + r.error);
        const float netErr = alignedError(train, joints, r.clip, s.duration, ref);
        const float nearErr = alignedError(train, joints, inPlace[3], 3.f, ref);   // nearest training gait (2.2 m/s)
        const float walkErr = alignedError(train, joints, inPlace[0], 3.f, ref);   // slowest gait (0.8 m/s)
        std::printf("2.0 m/s vs authored gait: network %.4f rad, nearest trained gait (2.2 m/s) %.4f rad, 0.8 m/s gait %.4f rad\n",
                    netErr, nearErr, walkErr);
        check(netErr < 0.05f, "network gait too far from the authored 2.0 m/s gait");
        check(netErr < walkErr * 0.25f, "network does not adapt to speed");

        // Root path: 6 m in 3 s, the root follows the path and the gait speed comes from it.
        ad::MotionSequence p = s;
        p.providerParams.erase("speed");
        p.root.enabled = true;
        p.root.path.interpolation = ad::PathInterpolation::Linear;
        p.root.path.points = {{0, 0, 0}, {0, 0, 3}, {3, 0, 3}};
        p.root.path.build();
        p.root.timing = {{0, 0}, {3, 6}};
        req.sequence = &p;
        ad::MotionResult rp = provider(req, nullptr);
        check(rp.ok, "generate with root path: " + rp.error);
        render::Pose pose;
        render::bindPose(train, pose);
        render::sampleClip(rp.clip, 2.f, pose, 1.f);   // 4 m along: 1 m along the second segment
        const render::float3 at = pose[size_t(b.root)].t;
        std::printf("root at 2 s: (%.3f, %.3f), expected (1.000, 3.000)\n", at.x, at.z);
        check(std::abs(at.x - 1.f) < 0.02f && std::abs(at.z - 3.f) < 0.02f, "root does not follow the path");
        const float pathErr = alignedError(train, joints, rp.clip, 3.f, ref);
        std::printf("root path at 2.0 m/s: %.4f rad\n", pathErr);
        check(pathErr < 0.06f, "gait from the root path speed too far from the authored gait");

        // Errors are reported, never silent.
        ad::MotionSequence bad = s;
        bad.providerParams.set("model", Json::string("missing.onnx"));
        req.sequence = &bad;
        check(!provider(req, nullptr).ok, "missing model accepted");
        std::cout << "SYNAPSE neural motion test PASS\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "SYNAPSE neural motion test FAIL: " << e.what() << "\n";
        return 1;
    }
}
