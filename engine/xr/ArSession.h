// AIVERSE XR · phone AR core (roadmap xr-ar, stage X7).
//
// One AR model for every platform, filled by a backend:
//  * ArBackend — ARCore (Android), ARKit (iOS), WebXR immersive-ar (web) in X8/X9, and ArRecording here:
//    a recorded session (JSON) played back by time, so AR games are developed and tested on a desktop or in CI
//    without a phone. ArRecorder writes the same format from any live backend.
//  * ArSession — keeps the tracked state (camera pose, planes, anchors, light estimate), reports what changed each
//    frame, answers hit tests against the detected planes itself (identical on every backend and in playback) and
//    manages anchors.
//  * ArSceneSync — mirrors planes and anchors into ECS as entities (Transform + ArPlane / ArAnchor components) and
//    moves entities attached to an anchor (ArAttached) with it. AR state is device-local presentation: it lives in
//    the client's scene world, never in the authoritative simulation; games send their own commands from it.
// Coordinates: AIVERSE right-handed, +Y up, metres; the AR world origin is where tracking started. A plane's pose
// puts its local +Y along the plane normal; its polygon lies in the local XZ plane.
//
// GPU-TWIN: exempt — tens of planes with ≤ 64-vertex convex outlines, updated a few times per second; control code.
#pragma once

#include "engine/core/ECS.h"
#include "engine/sim/SystemAccess.h"
#include "engine/core/Fixed.h"
#include "engine/data/Json.h"
#include "engine/platform/input/InputFlowCore.h"
#include "engine/sim/CommonComponents.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::xr {

using lib::gameplay::enhanced::XrPose;
using lib::gameplay::enhanced::XrQuat;
using lib::gameplay::enhanced::XrVec3;

enum class ArTracking : std::uint8_t { NotTracking, Limited, Tracking };
enum class ArPlaneKind : std::uint8_t { HorizontalUp, HorizontalDown, Vertical };

struct ArVec2 { float x = 0, z = 0; bool operator==(const ArVec2&) const = default; };

struct ArPlaneState {
    std::uint64_t id = 0;
    ArPlaneKind kind = ArPlaneKind::HorizontalUp;
    XrPose pose{};                  // centre; local +Y = normal
    float extentX = 0, extentZ = 0; // bounding rectangle in local XZ, metres
    std::vector<ArVec2> polygon;    // convex outline in local XZ, counter-clockwise seen from +Y (may be empty)
    ArTracking tracking = ArTracking::Tracking;
    std::uint64_t subsumedBy = 0;   // merged into another plane (backend reports both until removal)
};

struct ArAnchorState {
    std::uint64_t id = 0;
    XrPose pose{};
    ArTracking tracking = ArTracking::Tracking;
    std::uint64_t plane = 0;        // attached to a plane when created from a plane hit
};

struct ArLightEstimate {
    bool valid = false;
    float intensity = 1;            // relative ambient intensity, 1 = neutral
    float colour[3] = {1, 1, 1};    // colour correction, linear
    XrVec3 mainDirection{0, -1, 0}; // towards where the light goes
};

// The device camera's view frustum for the current display orientation and aspect: ray slopes in camera space
// (x right, y up, looking down -Z), left/down negative. Give them to render::Camera::setFrustumTangents with the
// camera pose so the 3D scene lines up with the camera picture (and with depth occlusion, X8f).
struct ArFov {
    float left = -1, right = 1, down = -1, up = 1;
    bool valid = false;
};

// One frame from a backend: the full current state of everything it tracks.
struct ArFrame {
    double time = 0;
    ArTracking tracking = ArTracking::NotTracking;
    XrPose camera{};
    ArFov fov{};                    // view frustum of the camera (ARCore/ARKit projection; recordings may carry it)
    std::vector<ArPlaneState> planes;
    std::vector<ArAnchorState> anchors;   // backend-owned anchor poses (refined by tracking)
    ArLightEstimate light{};
};

// Affine map of normalized 2D coordinates (0..1, origin top-left): out = (a·u + c·v + tx, b·u + d·v + ty), the
// CGAffineTransform layout. ArCameraImage::viewToImage maps a point of the game view to the camera image.
struct ArUv { float u = 0, v = 0; };
struct ArUvTransform {
    float a = 1, b = 0, c = 0, d = 1, tx = 0, ty = 0;
    ArUv apply(float u, float v) const { return {a * u + c * v + tx, b * u + d * v + ty}; }
};

// The camera picture of the current frame for the AR background (engine/xr/ArCameraBackground.h): full-range
// YCbCr 4:2:0, luma `width`×`height` and interleaved Cb,Cr at half size, rows tightly packed, row 0 = top.
struct ArCameraImage {
    int width = 0, height = 0;
    std::vector<std::uint8_t> luma;     // width × height
    std::vector<std::uint8_t> chroma;   // (width/2) × (height/2) × 2: Cb, Cr
    ArUvTransform viewToImage{};        // game view (normalized) -> image (normalized), display orientation included
    double time = 0;
    bool valid() const {
        return width > 1 && height > 1 && luma.size() == std::size_t(width) * height &&
               chroma.size() == std::size_t(width / 2) * (height / 2) * 2;
    }
};

// Distance of the real world for depth occlusion (X8f): metres along the camera's view axis (view-space depth,
// not ray length), row 0 = top; 0 = unknown. ARKit sceneDepth (LiDAR) and ARCore Depth API (16-bit millimetres).
// `confidence` (optional, same size): 0 low, 1 medium, 2 high (ARKit ARConfidenceLevel; ARCore has none here).
struct ArDepthImage {
    int width = 0, height = 0;
    std::vector<float> metres;
    std::vector<std::uint8_t> confidence;
    ArUvTransform viewToDepth{};        // game view (normalized) -> depth image (normalized)
    double time = 0;
    bool valid() const {
        return width > 0 && height > 0 && metres.size() == std::size_t(width) * height &&
               (confidence.empty() || confidence.size() == metres.size());
    }
};

struct ArSessionConfig {
    bool planesHorizontal = true, planesVertical = true;
    bool lightEstimate = true;
    bool depth = false;             // depth occlusion (render stage), when the device supports it
};

inline ArFrame arFrameFromJson(const Json&);

// Immutable timeline shared by the tools and the playback system.
class ArRecording {
public:
    // Throws JsonError on malformed text; returns an empty playback for a foreign format.
    explicit ArRecording(const std::string& recordingJson, bool loop = false) : loop_(loop) {
        const Json root = Json::parse(recordingJson);
        if (root["format"].str() != "aiverse-ar-recording" || root.getInt("version") != 1) return;
        for (const auto& fj : root["frames"].items()) frames_.push_back(arFrameFromJson(fj));
        std::stable_sort(frames_.begin(), frames_.end(), [](const ArFrame& a, const ArFrame& b) { return a.time < b.time; });
    }
    const std::vector<ArFrame>& frames() const { return frames_; }
    std::size_t frameCount() const { return frames_.size(); }
    double length() const { return frames_.empty() ? 0.0 : frames_.back().time; }
    bool loop() const { return loop_; }
private:
    std::vector<ArFrame> frames_;
    bool loop_;
};

// Platform IO is statically linked. The SDK state never enters the World.
// SIMD: exempt — frame selection, SDK IO and anchor bookkeeping.
struct ArNativeState;
#if defined(AIVERSE_ARKIT) || defined(AIVERSE_ARCORE)
bool startNativeAr(ArNativeState&, const ArSessionConfig&, std::string&);
void stopNativeAr(ArNativeState&);
bool pollNativeAr(ArNativeState&, double, ArFrame&);
bool nativeArImages(ArNativeState&, ArCameraImage*, ArDepthImage*);
std::uint64_t createNativeAnchor(ArNativeState&, const XrPose&, std::uint64_t);
void destroyNativeAnchor(ArNativeState&, std::uint64_t);
#endif

// Host input queue. A stream defaults to WebXR, or has a recording or a native SDK handle.
struct ArBackend {
    std::string label = "webxr";
    std::string startError;
    std::optional<ArRecording> recording;
    std::shared_ptr<ArNativeState> native;
    std::optional<ArFrame> pending;
    std::optional<ArDepthImage> depth;
    std::map<std::uint64_t, ArAnchorState> anchors;
    std::vector<std::uint64_t> requests;
    std::uint64_t next = 1;
};

inline std::unique_ptr<ArBackend> recordedAr(const std::string& text, bool loop = false) {
    auto source = std::make_unique<ArBackend>();
    source->label = "recorded";
    source->recording.emplace(text, loop);
    return source;
}

inline bool pollAr(ArBackend& source, double time, ArFrame& out) {
#if defined(AIVERSE_ARKIT) || defined(AIVERSE_ARCORE)
    if (source.native) return pollNativeAr(*source.native, time, out);
#endif
    if (source.recording) {
        const auto& recording = *source.recording;
        const double length = recording.length();
        if (recording.loop() && length > 0 && time > length) time = std::fmod(time, length);
        const ArFrame* frame = nullptr;
        for (const auto& f : recording.frames()) {
            if (!(f.time <= time + 1e-9)) break;
            frame = &f;
        }
        if (!frame) return false;
        out = *frame;
    } else {
        if (!source.pending) return false;
        out = std::move(*source.pending);
        source.pending.reset();
    }
    for (const auto& [id, anchor] : source.anchors) out.anchors.push_back(anchor);
    return true;
}

// ---- Plane geometry ---------------------------------------------------------------------------------------
namespace ar_detail {
inline XrVec3 sub(XrVec3 a, XrVec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline float dot(XrVec3 a, XrVec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline XrQuat conj(XrQuat q) { return {-q.x, -q.y, -q.z, q.w}; }
} // namespace ar_detail

inline XrVec3 arPlaneNormal(const ArPlaneState& p) { return lib::gameplay::enhanced::xrRotate(p.pose.orientation, {0, 1, 0}); }

// Is a local XZ point inside the plane's outline (or its extent rectangle when there is no outline)?
inline bool arPlaneContains(const ArPlaneState& p, ArVec2 q) {
    if (p.polygon.size() < 3) return std::abs(q.x) <= p.extentX * 0.5f && std::abs(q.z) <= p.extentZ * 0.5f;
    // Convex, counter-clockwise seen from +Y (x right, z towards the viewer): every edge has the point on its left.
    for (std::size_t i = 0, n = p.polygon.size(); i < n; ++i) {
        const ArVec2 a = p.polygon[i], b = p.polygon[(i + 1) % n];
        const float cross = (b.x - a.x) * (q.z - a.z) - (b.z - a.z) * (q.x - a.x);
        if (cross > 1e-6f) return false;
    }
    return true;
}

// Triangle fan over the convex outline (indices into polygon) for plane meshes and occlusion; extent quad if none.
inline std::vector<std::uint32_t> arTriangulatePlane(const ArPlaneState& p) {
    std::vector<std::uint32_t> idx;
    const std::size_t n = p.polygon.size() >= 3 ? std::min<std::size_t>(p.polygon.size(), 64) : 4;
    for (std::uint32_t i = 1; i + 1 < n; ++i) { idx.push_back(0); idx.push_back(i); idx.push_back(i + 1); }
    return idx;
}

struct ArHit {
    std::uint64_t plane = 0;
    ArPlaneKind kind = ArPlaneKind::HorizontalUp;
    float distance = 0;
    XrPose pose{};   // on the plane, oriented like the plane (local +Y = normal)
};

// ---- Session --------------------------------------------------------------------------------------------
struct ArChanges {
    std::vector<std::uint64_t> planesAdded, planesUpdated, planesRemoved;
    std::vector<std::uint64_t> anchorsUpdated, anchorsRemoved;
    bool trackingChanged = false;
    bool empty() const {
        return planesAdded.empty() && planesUpdated.empty() && planesRemoved.empty() && anchorsUpdated.empty() &&
               anchorsRemoved.empty() && !trackingChanged;
    }
};

class ArSession {
public:
    explicit ArSession(std::unique_ptr<ArBackend> backend) : backend_(std::move(backend)) {}
    ~ArSession() { stop(); }

    bool start(const ArSessionConfig& config = {}) {
        if (!backend_ || running_) return running_;
        config_ = config;
#if defined(AIVERSE_ARKIT) || defined(AIVERSE_ARCORE)
        if (backend_->native)
            return running_ = startNativeAr(*backend_->native, config, backend_->startError);
#endif
        running_ = backend_->startError.empty() && (!backend_->recording || backend_->recording->frameCount());
        return running_;
    }
    void stop() {
#if defined(AIVERSE_ARKIT) || defined(AIVERSE_ARCORE)
        if (running_ && backend_->native) stopNativeAr(*backend_->native);
#endif
        running_ = false;
    }
    bool running() const { return running_; }

    // Once per frame. Returns what changed since the previous frame.
    ArChanges update(double time) {
        ArChanges ch;
        if (!running_) return ch;
        ch.anchorsRemoved = std::move(destroyedAnchors_);
        destroyedAnchors_.clear();
        ArFrame f;
        if (!pollAr(*backend_, time, f)) return ch;
        if (f.tracking != frame_.tracking) ch.trackingChanged = true;
        std::map<std::uint64_t, ArPlaneState> planes;
        for (auto& p : f.planes) {
            if (!wanted(p.kind)) continue;
            const auto it = planes_.find(p.id);
            if (it == planes_.end()) ch.planesAdded.push_back(p.id);
            else if (changed(it->second, p)) ch.planesUpdated.push_back(p.id);
            planes.emplace(p.id, std::move(p));
        }
        for (const auto& [id, p] : planes_) if (!planes.contains(id)) ch.planesRemoved.push_back(id);
        planes_ = std::move(planes);
        for (const auto& a : f.anchors) {
            auto it = anchors_.find(a.id);
            if (it == anchors_.end()) continue;  // not ours (or destroyed meanwhile)
            if (!samePose(it->second.pose, a.pose) || it->second.tracking != a.tracking) {
                it->second.pose = a.pose;
                it->second.tracking = a.tracking;
                ch.anchorsUpdated.push_back(a.id);
            }
        }
        // An anchor on a removed plane stays (ARCore/ARKit keep it); one the backend no longer reports is lost.
        for (auto it = anchors_.begin(); it != anchors_.end();) {
            const bool reported = std::any_of(f.anchors.begin(), f.anchors.end(), [&](const ArAnchorState& a) { return a.id == it->first; });
            if (!reported && !pendingAnchors_.contains(it->first)) { ch.anchorsRemoved.push_back(it->first); it = anchors_.erase(it); }
            else ++it;
        }
        pendingAnchors_.clear();
        f.planes.clear();
        frame_ = std::move(f);
        return ch;
    }

    // Hit test a world ray against the detected planes (front side for horizontal, both sides for vertical).
    std::vector<ArHit> hitTest(XrVec3 origin, XrVec3 dir, float maxDistance = 20.0f) const {
        std::vector<ArHit> hits;
        for (const auto& [id, p] : planes_) {
            if (p.subsumedBy || p.tracking != ArTracking::Tracking) continue;
            const XrVec3 n = arPlaneNormal(p);
            const float denom = ar_detail::dot(dir, n);
            if (std::abs(denom) < 1e-6f || (p.kind != ArPlaneKind::Vertical && denom > 0)) continue;
            const float t = ar_detail::dot(ar_detail::sub(p.pose.position, origin), n) / denom;
            if (!(t >= 0) || t > maxDistance) continue;
            const XrVec3 w{origin.x + dir.x * t, origin.y + dir.y * t, origin.z + dir.z * t};
            const XrVec3 l = lib::gameplay::enhanced::xrRotate(ar_detail::conj(p.pose.orientation), ar_detail::sub(w, p.pose.position));
            if (!arPlaneContains(p, {l.x, l.z})) continue;
            hits.push_back({id, p.kind, t, {w, p.pose.orientation, true}});
        }
        std::sort(hits.begin(), hits.end(), [](const ArHit& a, const ArHit& b) { return a.distance < b.distance; });
        return hits;
    }

    std::uint64_t createAnchor(const XrPose& pose, std::uint64_t plane = 0) {
        if (!running_ || !pose.valid) return 0;
        std::uint64_t id;
#if defined(AIVERSE_ARKIT) || defined(AIVERSE_ARCORE)
        if (backend_->native) id = createNativeAnchor(*backend_->native, pose, plane);
        else
#endif
        {
            id = backend_->next++;
            backend_->anchors[id] = {id, pose, ArTracking::Tracking, plane};
            if (!backend_->recording) backend_->requests.push_back(id);
        }
        if (id) { anchors_[id] = {id, pose, ArTracking::Tracking, plane}; pendingAnchors_.insert(id); }
        return id;
    }
    std::uint64_t createAnchor(const ArHit& hit) { return createAnchor(hit.pose, hit.plane); }
    void destroyAnchor(std::uint64_t id) {
        if (!anchors_.erase(id) || !backend_) return;
#if defined(AIVERSE_ARKIT) || defined(AIVERSE_ARCORE)
        if (backend_->native) destroyNativeAnchor(*backend_->native, id);
#endif
        backend_->anchors.erase(id);
        std::erase(backend_->requests, id);
        destroyedAnchors_.push_back(id);
    }

    ArTracking tracking() const { return frame_.tracking; }
    const XrPose& camera() const { return frame_.camera; }
    const ArLightEstimate& light() const { return frame_.light; }
    double time() const { return frame_.time; }
    const std::map<std::uint64_t, ArPlaneState>& planes() const { return planes_; }
    const std::map<std::uint64_t, ArAnchorState>& anchors() const { return anchors_; }
    const ArPlaneState* plane(std::uint64_t id) const { auto it = planes_.find(id); return it == planes_.end() ? nullptr : &it->second; }
    const ArAnchorState* anchor(std::uint64_t id) const { auto it = anchors_.find(id); return it == anchors_.end() ? nullptr : &it->second; }
    ArBackend* backend() const { return backend_.get(); }
    // The camera picture of the last frame (see ArCameraImage); false without one.
    bool cameraImage(ArCameraImage& out) {
#if defined(AIVERSE_ARKIT) || defined(AIVERSE_ARCORE)
        if (running_ && backend_->native) return nativeArImages(*backend_->native, &out, nullptr);
#endif
        (void)out;
        return false;
    }
    // The real-world depth of the last frame (see ArDepthImage); false without one.
    bool depthImage(ArDepthImage& out) {
        if (!running_ || !config_.depth) return false;
#if defined(AIVERSE_ARKIT) || defined(AIVERSE_ARCORE)
        if (backend_->native) return nativeArImages(*backend_->native, nullptr, &out);
#endif
        if (!backend_->depth || !backend_->depth->valid()) return false;
        out = *backend_->depth;
        return true;
    }
    // The camera's view frustum of the last frame (invalid until a backend reports it).
    const ArFov& fov() const { return frame_.fov; }

private:
    bool wanted(ArPlaneKind k) const { return k == ArPlaneKind::Vertical ? config_.planesVertical : config_.planesHorizontal; }
    static bool samePose(const XrPose& a, const XrPose& b) {
        return a.valid == b.valid && a.position.x == b.position.x && a.position.y == b.position.y && a.position.z == b.position.z &&
               a.orientation.x == b.orientation.x && a.orientation.y == b.orientation.y && a.orientation.z == b.orientation.z &&
               a.orientation.w == b.orientation.w;
    }
    static bool changed(const ArPlaneState& a, const ArPlaneState& b) {
        return !samePose(a.pose, b.pose) || a.extentX != b.extentX || a.extentZ != b.extentZ || a.polygon != b.polygon ||
               a.tracking != b.tracking || a.subsumedBy != b.subsumedBy;
    }

    std::unique_ptr<ArBackend> backend_;
    ArSessionConfig config_{};
    bool running_ = false;
    ArFrame frame_{};
    std::map<std::uint64_t, ArPlaneState> planes_;
    std::map<std::uint64_t, ArAnchorState> anchors_;
    std::set<std::uint64_t> pendingAnchors_;
    std::vector<std::uint64_t> destroyedAnchors_;  // reported as removed on the next update
};

// ---- Recording format (JSON) ------------------------------------------------------------------------------
// {"format":"aiverse-ar-recording","version":1,"frames":[{"t":0.0,"tracking":2,"camera":[px,py,pz,qx,qy,qz,qw],
//   "fov":[left,right,down,up] (optional),
//   "planes":[{"id":1,"kind":0,"pose":[...7],"extent":[x,z],"polygon":[x,z,x,z,...],"tracking":2,"subsumedBy":0}],
//   "light":[intensity,r,g,b,dx,dy,dz]}]}
namespace ar_detail {
inline Json poseJson(const XrPose& p) {
    Json a = Json::array();
    for (float v : {p.position.x, p.position.y, p.position.z, p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w})
        a.push(Json::number(double(v), 5));
    return a;
}
inline XrPose jsonPose(const Json& a) {
    if (a.size() != 7) return {};
    auto f = [&](std::size_t i) { return float(a[i].toDouble()); };
    return {{f(0), f(1), f(2)}, {f(3), f(4), f(5), f(6)}, true};
}
inline ArTracking tracking(int64_t v) { return v >= 0 && v <= 2 ? ArTracking(v) : ArTracking::NotTracking; }
} // namespace ar_detail

inline Json arFrameToJson(const ArFrame& f) {
    using namespace ar_detail;
    Json j = Json::object();
    j.set("t", Json::number(f.time, 4));
    j.set("tracking", Json::number(int64_t(f.tracking)));
    j.set("camera", poseJson(f.camera));
    if (f.fov.valid) {
        Json v = Json::array();
        for (float t : {f.fov.left, f.fov.right, f.fov.down, f.fov.up}) v.push(Json::number(double(t), 5));
        j.set("fov", std::move(v));
    }
    Json planes = Json::array();
    for (const auto& p : f.planes) {
        Json pj = Json::object();
        pj.set("id", Json::number(int64_t(p.id)));
        pj.set("kind", Json::number(int64_t(p.kind)));
        pj.set("pose", poseJson(p.pose));
        Json ext = Json::array(); ext.push(Json::number(double(p.extentX), 4)); ext.push(Json::number(double(p.extentZ), 4));
        pj.set("extent", std::move(ext));
        Json poly = Json::array();
        for (const auto& v : p.polygon) { poly.push(Json::number(double(v.x), 4)); poly.push(Json::number(double(v.z), 4)); }
        pj.set("polygon", std::move(poly));
        pj.set("tracking", Json::number(int64_t(p.tracking)));
        pj.set("subsumedBy", Json::number(int64_t(p.subsumedBy)));
        planes.push(std::move(pj));
    }
    j.set("planes", std::move(planes));
    if (f.light.valid) {
        Json l = Json::array();
        for (float v : {f.light.intensity, f.light.colour[0], f.light.colour[1], f.light.colour[2], f.light.mainDirection.x,
                        f.light.mainDirection.y, f.light.mainDirection.z})
            l.push(Json::number(double(v), 4));
        j.set("light", std::move(l));
    }
    return j;
}

inline ArFrame arFrameFromJson(const Json& j) {
    using namespace ar_detail;
    ArFrame f;
    f.time = j["t"].toDouble();
    f.tracking = tracking(j.getInt("tracking"));
    f.camera = jsonPose(j["camera"]);
    if (const auto& v = j["fov"]; v.size() == 4) {
        f.fov = {float(v[0].toDouble()), float(v[1].toDouble()), float(v[2].toDouble()), float(v[3].toDouble()), true};
        if (!(f.fov.left < 0 && f.fov.right > 0 && f.fov.down < 0 && f.fov.up > 0)) f.fov = {};
    }
    for (const auto& pj : j["planes"].items()) {
        ArPlaneState p;
        p.id = std::uint64_t(pj.getInt("id"));
        const auto k = pj.getInt("kind");
        p.kind = k >= 0 && k <= 2 ? ArPlaneKind(k) : ArPlaneKind::HorizontalUp;
        p.pose = jsonPose(pj["pose"]);
        if (pj["extent"].size() == 2) { p.extentX = float(pj["extent"][0].toDouble()); p.extentZ = float(pj["extent"][1].toDouble()); }
        const auto& poly = pj["polygon"];
        for (std::size_t i = 0; i + 1 < poly.size() && p.polygon.size() < 64; i += 2)
            p.polygon.push_back({float(poly[i].toDouble()), float(poly[i + 1].toDouble())});
        p.tracking = tracking(pj.getInt("tracking", 2));
        p.subsumedBy = std::uint64_t(pj.getInt("subsumedBy"));
        if (p.id) f.planes.push_back(std::move(p));
    }
    const auto& l = j["light"];
    if (l.size() == 7) {
        f.light.valid = true;
        f.light.intensity = float(l[0].toDouble());
        for (int i = 0; i < 3; ++i) f.light.colour[i] = float(l[std::size_t(1 + i)].toDouble());
        f.light.mainDirection = {float(l[4].toDouble()), float(l[5].toDouble()), float(l[6].toDouble())};
    }
    return f;
}

// Records frames from any live session for later playback (anchors are app state and are not recorded).
class ArRecorder {
public:
    void add(const ArFrame& f) { frames_.push_back(arFrameToJson(f)); }
    std::size_t size() const { return frames_.size(); }
    std::string json() const {
        Json root = Json::object();
        root.set("format", Json::string("aiverse-ar-recording"));
        root.set("version", Json::number(int64_t(1)));
        Json frames = Json::array();
        for (const auto& f : frames_) frames.push(f);
        root.set("frames", std::move(frames));
        return root.dump(0);
    }
private:
    std::vector<Json> frames_;
};

// ---- ECS mirror -------------------------------------------------------------------------------------------
// Client scene components (not simulation state; not persisted: AR tracking restarts every session).
struct ArPlane {
    std::uint64_t id = 0;
    ArPlaneKind kind = ArPlaneKind::HorizontalUp;
    float extentX = 0, extentZ = 0;
    XrQuat orientation{};
};
struct ArAnchor {
    std::uint64_t id = 0;
    XrQuat orientation{};
    ArTracking tracking = ArTracking::Tracking;
};
// A game entity that follows an anchor: Transform = anchor position + offset rotated by the anchor's yaw.
struct ArAttached {
    std::uint64_t anchor = 0;
    XrVec3 offset{};
    float yawOffsetTurns = 0;
};

inline SystemAccess arSceneSyncAccess() {
    return SystemAccess::named("xr.ar.scene").read<ArAttached>().write<Transform, ArPlane, ArAnchor>().changesStructure();
}

class ArSceneSync {
public:
    // Apply this frame's changes: create, update and destroy plane/anchor entities, move attached entities.
    void apply(World& world, const ArSession& session, const ArChanges& changes) {
        for (auto id : changes.planesRemoved) destroy(world, planes_, id);
        for (auto id : changes.anchorsRemoved) destroy(world, anchors_, id);
        for (auto id : changes.planesAdded) planes_[id] = world.create();
        for (const auto& [id, p] : session.planes()) {
            const auto it = planes_.find(id);
            if (it == planes_.end() || !world.alive(it->second)) continue;
            const bool fresh = std::find(changes.planesAdded.begin(), changes.planesAdded.end(), id) != changes.planesAdded.end();
            const bool upd = std::find(changes.planesUpdated.begin(), changes.planesUpdated.end(), id) != changes.planesUpdated.end();
            if (!fresh && !upd) continue;
            setTransform(world, it->second, p.pose);
            auto& c = world.has<ArPlane>(it->second) ? world.get<ArPlane>(it->second) : world.add<ArPlane>(it->second);
            c = {id, p.kind, p.extentX, p.extentZ, p.pose.orientation};
        }
        for (const auto& [id, a] : session.anchors()) {
            auto it = anchors_.find(id);
            if (it == anchors_.end() || !world.alive(it->second)) it = anchors_.insert_or_assign(id, world.create()).first;
            setTransform(world, it->second, a.pose);
            auto& c = world.has<ArAnchor>(it->second) ? world.get<ArAnchor>(it->second) : world.add<ArAnchor>(it->second);
            c = {id, a.pose.orientation, a.tracking};
        }
        const auto* attachments = world.readPool<ArAttached>();
        if (!attachments) return;
        for (std::size_t i = 0; i < attachments->size(); ++i) {
            const Entity e = attachments->entityAt(i);
            if (!world.alive(e)) continue;
            const auto& at = attachments->dataAt(i);
            const auto* a = session.anchor(at.anchor);
            if (!a || !a->pose.valid) continue;
            const XrVec3 o = lib::gameplay::enhanced::xrRotate(a->pose.orientation, at.offset);
            auto& t = world.has<Transform>(e) ? world.get<Transform>(e) : world.add<Transform>(e);
            const Vec3 pos = vec(a->pose.position.x + o.x, a->pose.position.y + o.y, a->pose.position.z + o.z);
            t.prevPos = t.pos;
            t.pos = pos;
            t.yaw = turns(yawOf(a->pose.orientation) + at.yawOffsetTurns);
        }
    }
    Entity planeEntity(std::uint64_t id) const { auto it = planes_.find(id); return it == planes_.end() ? kNullEntity : it->second; }
    Entity anchorEntity(std::uint64_t id) const { auto it = anchors_.find(id); return it == anchors_.end() ? kNullEntity : it->second; }

    static float yawOf(const XrQuat& q) {
        // Heading of the local −Z axis on the floor, in turns, positive = left (matches Transform::yaw).
        const XrVec3 f = lib::gameplay::enhanced::xrRotate(q, {0, 0, -1});
        return float(std::atan2(-f.x, -f.z) / 6.283185307179586);
    }

private:
    static Real real(float v) { return Real::fromRatio(std::llround(double(v) * 65536.0), 65536); }
    static Vec3 vec(float x, float y, float z) { return {real(x), real(y), real(z)}; }
    static Real turns(float t) {
        t -= std::floor(t);
        return Real::fromRatio(std::llround(double(t) * 65536.0) % 65536, 65536);
    }
    static void setTransform(World& world, Entity e, const XrPose& p) {
        auto& t = world.has<Transform>(e) ? world.get<Transform>(e) : world.add<Transform>(e);
        t.prevPos = t.pos;
        t.pos = vec(p.position.x, p.position.y, p.position.z);
        t.yaw = turns(yawOf(p.orientation));
    }
    static void destroy(World& world, std::map<std::uint64_t, Entity>& m, std::uint64_t id) {
        if (auto it = m.find(id); it != m.end()) {
            if (world.alive(it->second)) world.destroy(it->second);
            m.erase(it);
        }
    }
    std::map<std::uint64_t, Entity> planes_, anchors_;
};

} // namespace aiverse::xr
