#pragma once
// MIMIC (video mocap) — live capture from a camera (REEL CameraCapture) or any stream of pictures.
//
//   video::CameraCapture cam;  cam.open({.device = "", .width = 1280, .height = 720}, &err);
//   LiveMocap live(*estimator);              // estimator from createPoseEstimator("neural", {...})
//   each tick: pumpCamera(cam, live, &err);  // newest picture only, never blocks
//              if (live.hasPerson()) use(live.current());   // image-space joints, One Euro smoothed
//   live.startRecording(); ... CaptureTrack t = live.stopRecording();   // then the offline path: cleanTrack, liftTrack
//
// Live output is causal (One Euro, no look-ahead); a recorded track keeps the unsmoothed estimates so the offline
// LOESS cleanup runs on them later. Frames are presentation-side input: they never enter the deterministic simulation.
//
// GPU-TWIN: exempt — streaming control around one estimate per picture; the One Euro step is TrackCleanup's
// (animation.capture_one_euro, sequential by nature) and the estimator kernels have their own twins.
#include "CaptureVideo.h"
#include "TrackCleanup.h"
#include "engine/video/CameraCapture.h"

#include <optional>

namespace aiverse::animation::capture {

struct LiveMocapSettings {
    OneEuroSettings oneEuro{};
    bool smooth = true;
    float minConfidence = 0.3f;
    int rotation = 0;            // clockwise display rotation of the pictures (phone cameras), 0/90/180/270
    size_t maxRecordFrames = 0;  // 0 = no limit
};

class LiveMocap {
public:
    explicit LiveMocap(PoseEstimator& est, LiveMocapSettings s = {}) : est_(&est), s_(s) { reset(); }

    // Estimates one picture (RGBA or NV12; NV12 is converted in place). False only on an estimator error.
    bool push(video::VideoFrame& frame, std::string* error = nullptr) {
        if (frame.layout != video::PixelLayout::Rgba8 && !frame.makeRgba()) {
            if (error) *error = "picture conversion failed";
            return false;
        }
        ImageView img{frame.rgba.data(), frame.width, frame.height, s_.rotation, frame.ptsUs};
        if (width_ == 0) { width_ = img.displayWidth(); height_ = img.displayHeight(); }
        EstimateResult e;
        if (!estimatePose(*est_, img, e, error)) return false;
        if (firstPts_ < 0) firstPts_ = frame.ptsUs;
        const float t = float(double(frame.ptsUs - firstPts_) * 1e-6);
        e.body.time = t;
        CaptureFrame raw = e.person ? toCaptureFrame(est_->set, e.body, CaptureSpace::Image, height_) : CaptureFrame{};
        raw.time = t;
        person_ = e.person;
        ++pictures_;
        if (e.person) ++people_;
        current_ = raw;
        if (s_.smooth && e.person) {
            const float dt = lastT_ >= 0 && t > lastT_ ? t - lastT_ : 1.f / 30.f;
            const float speedScale = 1.7f / float(std::max(height_, 1));   // pixels -> metres, as for image tracks
            for (size_t j = 0; j < kCaptureJointCount; ++j) {
                if (raw.confidence[j] < s_.minConfidence) { filters_[j].init = false; continue; }
                current_.position[j] = oneEuroStep(filters_[j], raw.position[j], dt, s_.oneEuro, speedScale);
            }
        } else if (!e.person) {
            for (auto& f : filters_) f.init = false;
        }
        lastT_ = t;
        if (recording_ && (s_.maxRecordFrames == 0 || track_.frames.size() < s_.maxRecordFrames)) {
            if (track_.frames.empty()) recordStart_ = t;   // the recording starts at its first picture
            CaptureFrame rec = raw;
            rec.time = t - recordStart_;
            track_.frames.push_back(rec);
            if (e.hasHands || !track_.hands.empty()) {
                track_.hands.resize(track_.frames.size()); // also pad earlier missed detections
                track_.handSpace = CaptureSpace::Image;
                if (e.hasHands && e.person) {
                    track_.hands.back() = e.hands;
                    flipHandRows(track_.hands.back(), height_);
                }
            }
            lastRecordT_ = rec.time;
        }
        return true;
    }

    bool hasPerson() const { return person_; }
    const CaptureFrame& current() const { return current_; }   // image space, Y up, display pixels
    int imageWidth() const { return width_; }
    int imageHeight() const { return height_; }
    int pictures() const { return pictures_; }
    int people() const { return people_; }

    void startRecording() {
        track_ = {};
        recording_ = true;
        lastRecordT_ = 0;
    }
    bool recording() const { return recording_; }
    size_t recordedFrames() const { return track_.frames.size(); }
    // The recorded image-space track (unsmoothed estimates; run cleanTrack / liftTrack on it).
    CaptureTrack stopRecording() {
        recording_ = false;
        CaptureTrack t = std::move(track_);
        track_ = {};
        t.space = CaptureSpace::Image;
        t.imageWidth = width_;
        t.imageHeight = height_;
        t.source = est_->set.id;
        t.fps = t.frames.size() > 1 && lastRecordT_ > 0 ? float(double(t.frames.size() - 1) / double(lastRecordT_)) : 30.f;
        return t;
    }

    // A cut or a camera switch: forget tracking and filters (recording continues).
    void reset() {
        est_->next = {};
        for (auto& f : filters_) f = {};
        person_ = false;
        current_ = {};
        lastT_ = -1;
        firstPts_ = -1;
        width_ = height_ = 0;
    }

private:
    PoseEstimator* est_;
    LiveMocapSettings s_;
    std::array<OneEuroState, kCaptureJointCount> filters_{};
    CaptureFrame current_{};
    CaptureTrack track_;
    bool person_ = false, recording_ = false;
    float lastT_ = -1, recordStart_ = 0, lastRecordT_ = 0;
    int64_t firstPts_ = -1;
    int width_ = 0, height_ = 0, pictures_ = 0, people_ = 0;
};

// Feeds the camera's newest picture (if a new one arrived) to `live`. Returns true when a picture was estimated;
// false when nothing new arrived or on an error (then `error` is set and the camera's error() tells more).
inline bool pumpCamera(video::CameraCapture& cam, LiveMocap& live, std::string* error = nullptr) {
    video::VideoFrame f;
    if (!cam.latest(f)) {
        if (error && !cam.error().empty()) *error = cam.error();
        return false;
    }
    return live.push(f, error);
}

} // namespace aiverse::animation::capture
