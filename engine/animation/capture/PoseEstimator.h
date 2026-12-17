#pragma once
// MIMIC (video mocap) — pose estimators: pictures in, keypoints out.
//
// An estimator turns one picture into raw keypoints of its landmark set (LandmarkSets.h), plus optional 68-point face
// and 21-point hands. Backends register by name:
//   "neural"  on-device network through SYNAPSE (NeuralPoseEstimator.h: RTMPose / RTMW SimCC, HRNet / ViTPose
//             heatmaps; the model file is the project's own, nothing is downloaded);
//   hosts and plugins add their own (a platform tracker, a cloud service, a test double).
// Estimators that run outside the engine (MediaPipe in Python, OpenPose) are not backends: they write a keypoint file
// that parseLandmarkJson (LandmarkJson.h) imports; tools/mocap/mediapipe_landmarks.py is the reference sidecar.
// captureFromVideo (CaptureVideo.h) drives an estimator over a REEL video and returns an image-space CaptureTrack.
#include "FingerSolver.h"
#include "LandmarkSets.h"
#include "PoseImage.h"
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aiverse::animation::capture {

struct EstimateResult {
    bool person = false;                 // false: nobody found (points empty)
    LandmarkFrame body;                  // display pixels, rows top-down; time = picture time in seconds
    CropBox box;                         // crop used for this picture
    std::vector<float3> face68;          // empty when the backend has no face
    std::array<HandPose, 2> hands{};     // confidence 0 when absent
    bool hasHands = false;
};

// Host-only input state. Each stream has its own tracking history and inference buffers.
// SIMD: exempt — backend lookup and session lifetime.
// GPU-TWIN: exempt — backend lookup and session lifetime.
using EstimatorOptions = std::map<std::string, std::string>;
struct NeuralPoseResources;
struct PoseEstimator {
    std::string backend;
    LandmarkSet set;
    CropBox next;
    EstimatorOptions options;
    std::shared_ptr<NeuralPoseResources> neural;

    PoseEstimator() = default;
    PoseEstimator(const PoseEstimator&) = delete;
    PoseEstimator& operator=(const PoseEstimator&) = delete;
    PoseEstimator(PoseEstimator&&) = default;
    PoseEstimator& operator=(PoseEstimator&&) = default;
};

using EstimateFrame = bool (*)(PoseEstimator&, const ImageView&, EstimateResult&, std::string*);
using EstimatorSetup = bool (*)(PoseEstimator&, const EstimatorOptions&, std::string*);

struct EstimatorInfo {
    std::string name, description;
    EstimatorSetup setup;
    EstimateFrame estimate;
};

inline std::vector<EstimatorInfo>& poseEstimatorRegistry() {
    static std::vector<EstimatorInfo> r;
    return r;
}

// Startup-only registration. An active stream must never switch kernels under its existing state.
inline bool registerPoseEstimator(std::string name, std::string description, EstimatorSetup setup, EstimateFrame estimate) {
    if (name.empty() || !setup || !estimate) return false;
    auto& r = poseEstimatorRegistry();
    for (const auto& e : r)
        if (e.name == name) return e.setup == setup && e.estimate == estimate;
    r.push_back({std::move(name), std::move(description), setup, estimate});
    return true;
}

inline bool estimatePose(PoseEstimator& state, const ImageView& image, EstimateResult& out, std::string* error) {
    out = {};
    for (const auto& e : poseEstimatorRegistry())
        if (e.name == state.backend) return e.estimate(state, image, out, error);
    if (error) *error = "pose estimator not open";
    return false;
}

inline std::unique_ptr<PoseEstimator> createPoseEstimator(std::string_view name, const EstimatorOptions& options, std::string* error) {
    for (const auto& e : poseEstimatorRegistry())
        if (e.name == name) {
            auto state = std::make_unique<PoseEstimator>();
            state->backend = name;
            state->options = options;
            if (!e.setup(*state, options, error)) return nullptr;
            return state;
        }
    if (error) {
        *error = "unknown pose estimator '" + std::string(name) + "'; registered:";
        for (const auto& e : poseEstimatorRegistry()) *error += " " + e.name;
    }
    return nullptr;
}

} // namespace aiverse::animation::capture
