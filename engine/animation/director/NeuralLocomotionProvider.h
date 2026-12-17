// SYNAPSE N5: neural locomotion for Motion Director.
//
// Provider "neural.locomotion": a phase-conditioned network maps (speed, sin phase, cos phase) to local joint
// rotations, optional joint translations (hips bob) and the gait rate (cycles per second). The provider integrates
// the phase with the predicted rate, follows the sequence root path like the stub provider (position, facing) and
// returns a clip. Between the speeds it was trained on the network blends gaits smoothly; one model serves every
// skeleton that has the joints its sidecar names.
//
// Model files: `<name>.onnx` plus `<name>.onnx.json` sidecar
//   {"joints": [bone names], "translationJoints": [bone names], "speedScale": 4.0}
// Network input [batch, 3] = (speed / speedScale, sin 2*pi*phase, cos 2*pi*phase); output [batch, 4 J + 3 T + 1].
//
// Training data comes from clips: locomotionDataset() samples looping in-place clips with their speeds into a
// SYNDS1 dataset; tools/neural/train_policy.py fits the network (see tests/neural/neural_motion_test.cpp).
// Sequence params: providerParams.model (model path, resolved by the provider's resolver), .speed (m/s when the
// sequence has no root path), .rootBone (as in the stub provider), .phase (start phase, 0..1).
#pragma once
#include "MotionProvider.h"
#include "engine/neural/NeuralDataset.h"
#include "engine/neural/NeuralSession.h"

#include <functional>
#include <string>
#include <vector>

namespace aiverse::neural {

struct LocomotionSpec {
    std::vector<std::string> joints;              // rotation outputs, in order
    std::vector<std::string> translationJoints;   // translation outputs, in order
    float speedScale = 4.f;
    uint32_t outputs() const { return uint32_t(joints.size() * 4 + translationJoints.size() * 3 + 1); }
    std::string toJson() const;
    static bool fromJson(const std::string& text, LocomotionSpec& out, std::string& error);
};

struct LocomotionClip {
    const render::AnimClip* clip = nullptr;   // looping, in place (root motion removed)
    float speed = 0;                          // ground speed it was authored for, m/s
};

// Samples each clip `samples` times over one cycle (the clip duration) into rows (obs 3, act spec.outputs()).
bool locomotionDataset(const render::Model& skeleton, const std::vector<LocomotionClip>& clips, const LocomotionSpec& spec,
                       uint32_t samples, NeuralDataset& out, std::string& error);

// Resolve providerParams.model to a project path. Empty means identity.
void registerNeuralMotionProviders(animation::director::MotionProviderRegistry& registry,
                                   std::function<std::string(const std::string&)> resolve = {});

} // namespace aiverse::neural
