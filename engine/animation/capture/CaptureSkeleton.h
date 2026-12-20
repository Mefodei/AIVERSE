#pragma once
// MIMIC (video mocap) — canonical capture joints.
//
// Every keypoint format (BlazePose, COCO, Halpe, COCO-WholeBody/RTMW, OpenPose) is converted to this one joint list
// before cleanup, solving and retargeting, so the later stages never depend on the estimator. Positions are in engine
// space: metres, Y up, right-handed, +Z toward the camera for world tracks. Presentation data only (float); the
// simulation never reads it.
#include "../../render/Math3D.h"
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace aiverse::animation::capture {

using render::float3;

enum class CaptureJoint : uint8_t {
    Pelvis, Neck, Head,
    LeftHip, LeftKnee, LeftAnkle, LeftHeel, LeftToe,
    RightHip, RightKnee, RightAnkle, RightHeel, RightToe,
    LeftShoulder, LeftElbow, LeftWrist, LeftHand,
    RightShoulder, RightElbow, RightWrist, RightHand,
    Nose, LeftEye, RightEye, LeftEar, RightEar,
    Count
};
inline constexpr size_t kCaptureJointCount = size_t(CaptureJoint::Count);

inline constexpr std::array<const char*, kCaptureJointCount> kCaptureJointNames = {
    "pelvis", "neck", "head",
    "leftHip", "leftKnee", "leftAnkle", "leftHeel", "leftToe",
    "rightHip", "rightKnee", "rightAnkle", "rightHeel", "rightToe",
    "leftShoulder", "leftElbow", "leftWrist", "leftHand",
    "rightShoulder", "rightElbow", "rightWrist", "rightHand",
    "nose", "leftEye", "rightEye", "leftEar", "rightEar",
};

// Parent used for bone lengths and normalisation; -1 for the root. Parents always come before children.
inline constexpr std::array<int8_t, kCaptureJointCount> kCaptureJointParent = {
    -1, 0, 1,
    0, 3, 4, 5, 5,
    0, 8, 9, 10, 10,
    1, 13, 14, 15,
    1, 17, 18, 19,
    2, 2, 2, 2, 2,
};

inline const char* captureJointName(CaptureJoint j) { return kCaptureJointNames[size_t(j)]; }
inline int captureJointParent(size_t j) { return kCaptureJointParent[j]; }
inline int findCaptureJoint(std::string_view name) {
    for (size_t i = 0; i < kCaptureJointCount; ++i) if (name == kCaptureJointNames[i]) return int(i);
    return -1;
}

// One frame of canonical joints. confidence 0 means absent (the estimator did not see it or the format lacks it).
struct CaptureFrame {
    float time = 0;
    std::array<float3, kCaptureJointCount> position{};
    std::array<float, kCaptureJointCount> confidence{};
    std::array<uint8_t, kCaptureJointCount> flags{};   // CaptureFlag bits, set by cleanup
};
enum CaptureFlag : uint8_t { CaptureFilled = 1, CaptureRejected = 2 };

enum class CaptureSpace : uint8_t {
    World,   // metres in engine space (3D estimators: MediaPipe world landmarks, RTMW3D)
    Image,   // x, y in pixels with Y up (converted from image rows), z relative depth or 0 (2D estimators)
};

inline constexpr size_t kHandPoints = 21;
struct HandPose {
    std::array<float3, kHandPoints> point{};
    std::array<float, kHandPoints> confidence{};
    bool present(float minConfidence = 0.3f) const {
        for (float c : confidence) if (c < minConfidence) return false;
        return true;
    }
};

// Hands of one COCO-WholeBody / RTMW raw frame (points 91-111 left, 112-132 right), in the same basis conversion as
// the body (LandmarkSets.h toCaptureFrame).
inline std::array<HandPose, 2> handsFromWholeBody(const std::vector<float3>& points, const std::vector<float>& confidence,
                                                  CaptureSpace space, int imageHeight = 0, bool flipY = true, bool flipZ = true, float scale = 1) {
    std::array<HandPose, 2> h{};
    for (int s = 0; s < 2; ++s)
        for (size_t k = 0; k < kHandPoints; ++k) {
            const size_t i = (s ? 112 : 91) + k;
            if (i >= points.size()) continue;
            float3 p = points[i];
            if (space == CaptureSpace::Image) p.y = flipY ? float(imageHeight) - p.y : p.y;
            else p = float3{p.x * scale, (flipY ? -p.y : p.y) * scale, (flipZ ? -p.z : p.z) * scale};
            h[size_t(s)].point[k] = p;
            h[size_t(s)].confidence[k] = i < confidence.size() ? confidence[i] : 1.f;
        }
    return h;
}

using HandFrame = std::array<HandPose, 2>; // subject's left, then right

// Estimators return display rows. The hand frame used by solveFingers is Y up.
// GPU-TWIN: exempt — input coordinate convention. SIMD: exempt — fixed size I/O.
inline void flipHandRows(HandFrame& hands, int height) {
    for (auto& side : hands)
        for (auto& p : side.point) p.y = float(height) - p.y;
}

struct CaptureTrack {
    CaptureSpace space = CaptureSpace::World;
    float fps = 30;
    int imageWidth = 0, imageHeight = 0;
    std::string source;              // landmark set id the track came from
    std::vector<CaptureFrame> frames;
    // Optional, indexed exactly like frames. Body lifting never invents depth for fingers.
    std::vector<HandFrame> hands;
    CaptureSpace handSpace = CaptureSpace::World;
    float duration() const { return frames.empty() ? 0.f : frames.back().time - frames.front().time; }
};

} // namespace aiverse::animation::capture
