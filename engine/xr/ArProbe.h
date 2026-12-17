#pragma once
// AIVERSE XR · AR device probe (roadmap xr-ar, stage X8b): checks a phone's AR backend end to end without a game.
//
// Runs an ArSession on any backend (the device's own from makeNativeArBackend, or a recorded one in tests), places
// one anchor where the camera's view ray first hits a detected plane, and reports a summary line every `interval`
// seconds through a sink: backend, tracking, planes (horizontal/vertical), anchors, light, camera position. The
// game client starts it in builds with CMake AIVERSE_AR_PROBE=ON (apps/client/ClientArProbe.cpp); the log goes to
// the device console (Xcode / `xcrun devicectl ... --console`, Android logcat tag aiverse-ar).
//
// GPU-TWIN: exempt — diagnostics: one ray against a handful of planes every frame.
#include "engine/xr/ArSession.h"

#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>

namespace aiverse::xr {

class ArProbe {
public:
    using Sink = std::function<void(const std::string&)>;

    ArProbe(std::unique_ptr<ArBackend> backend, Sink sink, std::string why = {}, double interval = 2.0)
        : sink_(std::move(sink)), interval_(interval) {
        if (!backend) { report("AR probe: no backend: " + (why.empty() ? std::string("unknown") : why)); return; }
        name_ = backend->label;
        session_ = std::make_unique<ArSession>(std::move(backend));
        tryStart();
    }

    bool started() const { return started_; }
    std::uint64_t anchor() const { return anchor_; }
    int planesSeen() const { return planesSeen_; }
    const ArSession* session() const { return session_.get(); }

    void frame(double dt) {
        if (!session_) return;
        time_ += dt;
        if (!started_) {   // e.g. waiting for the camera permission: retry once a second for a minute
            if (time_ - lastTry_ >= 1.0 && time_ < 60.0) { lastTry_ = time_; tryStart(); }
            return;
        }
        const ArChanges ch = session_->update(time_);
        planesSeen_ += int(ch.planesAdded.size());
        if (ch.trackingChanged) report(std::string("AR probe: tracking ") + trackingName(session_->tracking()));
        if (!anchor_ && session_->tracking() == ArTracking::Tracking && !session_->planes().empty()) {
            const XrPose& cam = session_->camera();
            const auto dir = lib::gameplay::enhanced::xrRotate(cam.orientation, {0, 0, -1});
            const auto hits = session_->hitTest(cam.position, dir);
            if (!hits.empty() && (anchor_ = session_->createAnchor(hits.front())))
                report("AR probe: anchor " + std::to_string(anchor_) + " on plane " + std::to_string(hits.front().plane) +
                       " at " + fmt(hits.front().distance) + " m");
        }
        if (time_ - lastReport_ >= interval_) { lastReport_ = time_; report(summary()); }
    }

    std::string summary() const {
        if (!session_) return "AR probe: no session";
        int h = 0, v = 0;
        for (const auto& [id, p] : session_->planes()) (p.kind == ArPlaneKind::Vertical ? v : h)++;
        const XrPose& c = session_->camera();
        const ArLightEstimate& l = session_->light();
        return std::string("AR probe: backend=") + name_ + " tracking=" + trackingName(session_->tracking()) +
               " planes=" + std::to_string(h + v) + " (h=" + std::to_string(h) + " v=" + std::to_string(v) + ")" +
               " seen=" + std::to_string(planesSeen_) + " anchors=" + std::to_string(session_->anchors().size()) +
               " light=" + (l.valid ? fmt(l.intensity) : std::string("none")) + " camera=(" + fmt(c.position.x) + "," +
               fmt(c.position.y) + "," + fmt(c.position.z) + ")" + fovAndDepth();
    }

    static const char* trackingName(ArTracking t) {
        return t == ArTracking::Tracking ? "tracking" : t == ArTracking::Limited ? "limited" : "none";
    }

private:
    void tryStart() {
        ArSessionConfig config;
        config.depth = true;   // only reported in the summary; the client draws occlusion only when a game asks
        started_ = session_->start(config);
        const std::string err = started_ ? std::string() : session_->backend()->startError;
        if (started_ || err != lastError_)
            report(std::string("AR probe: backend=") + name_ + (started_ ? " started" : " failed to start") +
                   (err.empty() ? std::string() : ": " + err));
        lastError_ = err;
    }
    // X8f: the camera frustum and the real-world depth (asked for at start; LiDAR / ARCore Depth API phones only).
    std::string fovAndDepth() const {
        std::string out;
        if (const ArFov& f = session_->fov(); f.valid)
            out += " fov=(" + fmt(f.left) + "," + fmt(f.right) + "," + fmt(f.down) + "," + fmt(f.up) + ")";
        ArDepthImage d;
        if (session_->depthImage(d)) {
            float nearest = 0;
            int known = 0;
            for (float m : d.metres) if (m > 0 && std::isfinite(m)) { ++known; if (!nearest || m < nearest) nearest = m; }
            out += " depth=" + std::to_string(d.width) + "x" + std::to_string(d.height) + " known=" +
                   std::to_string(d.metres.empty() ? 0 : int(100.0 * known / double(d.metres.size()))) + "% nearest=" + fmt(nearest) + " m";
        } else {
            out += " depth=none";
        }
        return out;
    }
    static std::string fmt(double v) { char b[32]; std::snprintf(b, sizeof b, "%.2f", v); return b; }
    void report(const std::string& s) { if (sink_) sink_(s); }

    Sink sink_;
    double interval_ = 2.0, time_ = 0, lastReport_ = 0, lastTry_ = 0;
    std::string lastError_ = "-";
    std::string name_;
    std::unique_ptr<ArSession> session_;
    bool started_ = false;
    std::uint64_t anchor_ = 0;
    int planesSeen_ = 0;
};

} // namespace aiverse::xr
