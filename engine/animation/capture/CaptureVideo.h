#pragma once
// MIMIC (video mocap) — running a pose estimator over a video (REEL VideoFrameReader). Needs the aiverse_video target.
//
// Output: an image-space CaptureTrack (display pixels, Y up after toCaptureFrame, image size = display size, fps from
// the video), the estimator keypoints per frame, and the face / hand tracks when the estimator gives them (RTMW whole body).
// Then: cleanTrack → liftTrack (2D formats) → processFeet → solveTrack, or import a 3D sidecar file instead.
#include "FaceCapture.h"
#include "PoseEstimator.h"
#include "engine/video/VideoFrameReader.h"
#include <functional>

namespace aiverse::animation::capture {

struct VideoCaptureSettings {
    int64_t startUs = 0;
    int64_t endUs = -1;          // -1 = to the end
    int stride = 1;              // estimate every n-th picture
    int maxFrames = 0;           // 0 = no limit
    // Called after every estimated picture with (done, total estimate); return false to stop.
    std::function<bool(int, int)> progress;
};

struct VideoCaptureResult {
    bool ok = false;
    std::string error;
    CaptureTrack track;                              // image space
    std::vector<LandmarkFrame> keypoints;            // estimator output per kept frame (empty points = nobody)
    FaceTrack face;                                  // 68-point face channels when the estimator gives faces
    std::vector<std::array<HandPose, 2>> hands;      // per frame when the estimator gives hands, else empty
    int pictures = 0, people = 0;                    // pictures estimated, pictures with a person
    std::string backend;                             // estimator name / video decoder
    std::vector<int64_t> videoPtsUs;                 // exact presentation times of kept pictures in the source movie
};

inline VideoCaptureResult captureFromVideo(video::VideoFrameReader& reader, PoseEstimator& est, const VideoCaptureSettings& s = {}) {
    VideoCaptureResult r;
    if (!reader.isOpen() || !reader.videoTrack()) { r.error = "video is not open or has no picture track"; return r; }
    if (s.startUs < 0 || (s.endUs != -1 && s.endUs < s.startUs) || s.stride < 1 || s.maxFrames < 0) {
        r.error = "invalid video range, stride or frame limit";
        return r;
    }
    const int rotation = reader.videoTrack()->rotation;
    if (s.startUs > 0 && !reader.seek(s.startUs)) { r.error = "seek failed"; return r; }
    est.next = {};
    r.backend = std::string(est.backend) + " / " + std::string(reader.videoBackend());
    const int64_t duration = reader.durationUs();
    const int total = duration > 0 ? int((std::min(duration, s.endUs >= 0 ? s.endUs : duration) - s.startUs) / 33333 / std::max(1, s.stride)) + 1 : 0;
    std::vector<std::vector<float3>> faces;
    std::vector<float> faceTimes;
    video::VideoFrame frame;
    int index = 0;
    int64_t firstPts = -1, lastPts = 0;
    bool anyFace = false, anyHands = false;
    while (reader.next(frame, true)) {
        if (s.endUs >= 0 && frame.ptsUs > s.endUs) break;
        if (frame.ptsUs < s.startUs) continue;
        if (index++ % std::max(1, s.stride) != 0) continue;
        if (frame.layout != video::PixelLayout::Rgba8 && !frame.makeRgba()) { r.error = "picture conversion failed"; return r; }
        ImageView img{frame.rgba.data(), frame.width, frame.height, rotation, frame.ptsUs};
        if (r.track.imageWidth == 0) { r.track.imageWidth = img.displayWidth(); r.track.imageHeight = img.displayHeight(); }
        EstimateResult e;
        std::string err;
        if (!estimatePose(est, img, e, &err)) { r.error = err; return r; }
        ++r.pictures;
        if (firstPts < 0) firstPts = frame.ptsUs;
        lastPts = frame.ptsUs;
        e.body.time = float(double(frame.ptsUs - s.startUs) * 1e-6);
        CaptureFrame cf = e.person ? toCaptureFrame(est.set, e.body, CaptureSpace::Image, r.track.imageHeight)
                                   : CaptureFrame{};
        cf.time = e.body.time;
        if (e.person) ++r.people;
        r.track.frames.push_back(cf);
        r.videoPtsUs.push_back(frame.ptsUs);
        r.keypoints.push_back(e.body);
        if (!e.face68.empty()) anyFace = true;
        if (e.hasHands) anyHands = true;
        faces.push_back(e.face68); faceTimes.push_back(e.body.time);
        r.hands.push_back(e.hands);
        if (s.maxFrames > 0 && r.pictures >= s.maxFrames) break;
        if (s.progress && !s.progress(r.pictures, total)) break;
    }
    if (r.pictures == 0) { r.error = reader.videoBackend().empty() ? "no decodable pictures" : "no pictures in the range"; return r; }
    r.track.space = CaptureSpace::Image;
    r.track.source = est.set.id;
    r.track.fps = r.pictures > 1 ? float(double(r.pictures - 1) * 1e6 / double(std::max<int64_t>(1, lastPts - firstPts))) : 30.f;
    if (anyFace) r.face = faceFromLandmarks68(faces, faceTimes, r.track.fps);
    if (!anyHands) r.hands.clear();
    r.ok = true;
    return r;
}

} // namespace aiverse::animation::capture
