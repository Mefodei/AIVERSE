// AIVERSE XR · WebXR frame protocol (roadmap xr-ar, stage X9a).
//
// The web host (engine/platform/web/webxr.js) packs every XRFrame into one Float32Array: head pose, up to two
// input sources (xr-standard gamepad, grip/aim poses, select state, 25 WebXR hand joints) and, in immersive-ar
// sessions, detected planes and the light estimate. decodeWebXrFrame() turns that buffer into the engine's own
// XrFrame (for XrInput, so InputFlow bindings are the same as on OpenXR) and ArFrame (for ArSession through
// ArBackend). JS only captures and forwards; there is no action logic on the web side.
//
// Layout (all float32; version 1). Offsets are in kWebXr* constants and mirrored in webxr.js:
//   header  [magic, version, time s, mode (1 vr, 2 ar), headValid, head pose ×7, sourceCount]
//   source  [handedness (0 none, 1 left, 2 right), rayMode (0 gaze, 1 tracked-pointer, 2 screen, 3 transient),
//            flags (1 grip, 2 aim, 4 gamepad, 8 hand, 16 selecting, 32 squeezing), grip ×7, aim ×7,
//            buttonCount, 8 × (value, pressed, touched), axisCount, 4 axes, 25 × (pose ×7, radius)]
//   ar      [tracking (0..2), lightValid, intensity, r, g, b, dirX, dirY, dirZ, planeCount,
//            planes: id, orientation (0 horizontal, 1 vertical), pose ×7, vertexCount, vertexCount × (x, z)]
// Poses are [px, py, pz, qx, qy, qz, qw] in the session's local-floor reference space (AIVERSE axes: +Y up, −Z
// forward, metres — the same convention as WebXR).
//
// GPU-TWIN: exempt — decoding of one small buffer per frame; I/O code.
#pragma once

#include "engine/platform/input/XrInput.h"
#include "engine/xr/ArSession.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <map>
#include <span>
#include <utility>

namespace aiverse::xr {

inline constexpr float kWebXrMagic = 22610.0f;  // "XR"
inline constexpr int kWebXrVersion = 1;
inline constexpr int kWebXrHeader = 13;
inline constexpr int kWebXrMaxButtons = 8, kWebXrMaxAxes = 4, kWebXrJoints = 25;
inline constexpr int kWebXrSource = 3 + 7 + 7 + 1 + kWebXrMaxButtons * 3 + 1 + kWebXrMaxAxes + kWebXrJoints * 8;  // 247
inline constexpr int kWebXrArHeader = 10;
inline constexpr int kWebXrMaxPlaneVertices = 64;

enum class WebXrMode : std::uint8_t { None, Vr, Ar };

struct WebXrDecoded {
    WebXrMode mode = WebXrMode::None;
    bool hasAr = false;
    // Screen / transient sources (phone AR taps): world ray and select state, in source order.
    struct ScreenPointer { lib::gameplay::enhanced::XrPose ray{}; bool selecting = false; };
    std::vector<ScreenPointer> screen;
};

namespace webxr_detail {
struct Reader {
    std::span<const float> d;
    std::size_t at = 0;
    bool ok = true;
    float f() {
        if (at >= d.size()) { ok = false; return 0; }
        const float v = d[at++];
        return std::isfinite(v) ? v : 0.0f;
    }
    int i(int lo, int hi) {
        const float v = f();
        const int n = int(std::lround(v));
        if (n < lo || n > hi) ok = false;
        return std::clamp(n, lo, hi);
    }
    lib::gameplay::enhanced::XrPose pose(bool valid) {
        lib::gameplay::enhanced::XrPose p;
        p.position = {f(), f(), f()};
        p.orientation = {f(), f(), f(), f()};
        const float n = std::sqrt(p.orientation.x * p.orientation.x + p.orientation.y * p.orientation.y +
                                  p.orientation.z * p.orientation.z + p.orientation.w * p.orientation.w);
        if (n > 1e-6f) p.orientation = {p.orientation.x / n, p.orientation.y / n, p.orientation.z / n, p.orientation.w / n};
        else p.orientation = {0, 0, 0, 1};
        p.valid = valid && n > 1e-6f;
        return p;
    }
    void skip(std::size_t n) { at += n; if (at > d.size()) ok = false; }
};
} // namespace webxr_detail

// Decode one packed frame. Fills `xr` (head, controllers, hands) and, when the buffer carries an AR block and
// `ar` is given, `ar` (tracking, camera = head, planes, light). Returns false on a malformed buffer (outputs are
// then untouched apart from partial fields; callers should drop the frame).
inline bool decodeWebXrFrame(std::span<const float> data, lib::gameplay::enhanced::XrFrame& xr, ArFrame* ar = nullptr,
                             WebXrDecoded* info = nullptr) {
    namespace fl = lib::gameplay::enhanced;
    webxr_detail::Reader r{data};
    if (r.f() != kWebXrMagic || r.i(1, 1000) != kWebXrVersion) return false;
    WebXrDecoded meta;
    xr = {};
    xr.time = r.f();
    meta.mode = WebXrMode(r.i(0, 2));
    const bool headValid = r.f() != 0;
    xr.head = r.pose(headValid);
    const int sources = r.i(0, 8);
    if (!r.ok) return false;
    bool used[2] = {false, false};
    for (int s = 0; s < sources; ++s) {
        const std::size_t start = r.at;
        const int handed = r.i(0, 2), rayMode = r.i(0, 3), flags = r.i(0, 63);
        const auto grip = r.pose(flags & 1), aim = r.pose(flags & 2);
        const bool gamepad = flags & 4, hand = flags & 8, selecting = flags & 16, squeezing = flags & 32;
        const int nb = r.i(0, kWebXrMaxButtons);
        float bv[kWebXrMaxButtons] = {}, bp[kWebXrMaxButtons] = {}, bt[kWebXrMaxButtons] = {};
        for (int b = 0; b < kWebXrMaxButtons; ++b) { bv[b] = r.f(); bp[b] = r.f(); bt[b] = r.f(); }
        const int na = r.i(0, kWebXrMaxAxes);
        float ax[kWebXrMaxAxes] = {};
        for (int a = 0; a < kWebXrMaxAxes; ++a) ax[a] = r.f();
        if (!r.ok) return false;
        if (rayMode >= 2 || handed == 0) {
            // Phone screen taps, transient pointers and gaze: rays for UI/AR hit tests, not hands.
            meta.screen.push_back({aim, selecting});
            r.at = start + std::size_t(kWebXrSource);
            if (r.at > data.size()) return false;
            continue;
        }
        const int h = handed - 1;
        if (used[h]) { r.skip(std::size_t(kWebXrJoints * 8)); continue; }
        used[h] = true;
        if (hand) {
            auto& sk = xr.hands[std::size_t(h)];
            sk.tracked = true;
            for (int j = 0; j < kWebXrJoints; ++j) {
                auto& joint = sk.joints[std::size_t(j + 1)];  // WebXR has no palm: OpenXR order shifted by one
                joint.pose = r.pose(true);
                joint.radius = r.f();
                sk.tracked = sk.tracked && joint.pose.valid;
            }
            // Palm: between the middle metacarpal and proximal joints, oriented like the metacarpal (OpenXR palm).
            const auto& mm = sk[fl::XrHandJoint::MiddleMetacarpal].pose;
            const auto& mp = sk[fl::XrHandJoint::MiddleProximal].pose;
            sk[fl::XrHandJoint::Palm].pose = {{(mm.position.x + mp.position.x) * 0.5f, (mm.position.y + mp.position.y) * 0.5f,
                                               (mm.position.z + mp.position.z) * 0.5f}, mm.orientation, mm.valid && mp.valid};
            sk[fl::XrHandJoint::Palm].radius = sk[fl::XrHandJoint::MiddleMetacarpal].radius;
        } else {
            r.skip(std::size_t(kWebXrJoints * 8));
        }
        if (!r.ok) return false;
        // A hand-tracked source has no controller: XrInput derives pinch/grab from the skeleton.
        if (hand && !gamepad) continue;
        auto& c = xr.controllers[std::size_t(h)];
        c.active = true;
        c.grip = grip;
        c.aim = aim;
        c.profile = "webxr";
        // xr-standard mapping: 0 trigger, 1 squeeze, 2 touchpad, 3 thumbstick, 4 A/X, 5 B/Y; axes 0-1 touchpad, 2-3 stick.
        const auto btn = [&](int i) { return i < nb ? std::max(bv[i], bp[i]) : 0.0f; };
        const auto touched = [&](int i) { return i < nb ? bt[i] : 0.0f; };
        if (gamepad) {
            c.button(fl::XrButton::Trigger) = btn(0);
            c.axis(fl::XrAxis::Trigger) = nb > 0 ? bv[0] : 0.0f;
            c.button(fl::XrButton::Grip) = btn(1);
            c.axis(fl::XrAxis::Grip) = nb > 1 ? bv[1] : 0.0f;
            c.button(fl::XrButton::Trackpad) = btn(2);
            c.button(fl::XrButton::Thumbstick) = btn(3);
            c.button(fl::XrButton::Primary) = btn(4);
            c.button(fl::XrButton::Secondary) = btn(5);
            c.button(fl::XrButton::TriggerTouch) = touched(0);
            c.button(fl::XrButton::ThumbstickTouch) = touched(3);
            c.button(fl::XrButton::PrimaryTouch) = touched(4);
            c.button(fl::XrButton::SecondaryTouch) = touched(5);
            if (na > 1) { c.axis(fl::XrAxis::TrackpadX) = ax[0]; c.axis(fl::XrAxis::TrackpadY) = -ax[1]; }
            if (na > 3) { c.axis(fl::XrAxis::ThumbstickX) = ax[2]; c.axis(fl::XrAxis::ThumbstickY) = -ax[3]; }  // gamepad +Y is down
        } else {
            // Gamepad-less pointer (e.g. a simple clicker): select / squeeze events only.
            c.button(fl::XrButton::Trigger) = c.axis(fl::XrAxis::Trigger) = selecting ? 1.0f : 0.0f;
            c.button(fl::XrButton::Grip) = c.axis(fl::XrAxis::Grip) = squeezing ? 1.0f : 0.0f;
        }
    }
    if (r.at < data.size() && meta.mode == WebXrMode::Ar) {
        meta.hasAr = true;
        ArFrame f;
        f.time = xr.time;
        f.camera = xr.head;
        f.tracking = ArTracking(r.i(0, 2));
        f.light.valid = r.f() != 0;
        f.light.intensity = r.f();
        for (float& c : f.light.colour) c = r.f();
        f.light.mainDirection = {r.f(), r.f(), r.f()};
        const int planes = r.i(0, 4096);
        if (!r.ok) return false;
        for (int p = 0; p < planes; ++p) {
            ArPlaneState ps;
            ps.id = std::uint64_t(std::max(0.0f, r.f()));
            const bool vertical = r.i(0, 1) == 1;
            ps.pose = r.pose(true);
            const int n = r.i(0, 4096);
            float minX = 0, maxX = 0, minZ = 0, maxZ = 0;
            for (int v = 0; v < n; ++v) {
                const float x = r.f(), z = r.f();
                if (int(ps.polygon.size()) < kWebXrMaxPlaneVertices) ps.polygon.push_back({x, z});
                minX = v ? std::min(minX, x) : x; maxX = v ? std::max(maxX, x) : x;
                minZ = v ? std::min(minZ, z) : z; maxZ = v ? std::max(maxZ, z) : z;
            }
            if (!r.ok) return false;
            ps.extentX = maxX - minX;
            ps.extentZ = maxZ - minZ;
            // WebXR polygons are in plane space with +Y as the normal; winding is not specified: make it CCW seen
            // from +Y (looking down, −Z up the screen), which is a negative x·z shoelace sum.
            float area = 0;
            for (std::size_t v = 0, m = ps.polygon.size(); v < m; ++v) {
                const auto a = ps.polygon[v], b = ps.polygon[(v + 1) % m];
                area += a.x * b.z - b.x * a.z;
            }
            if (area > 0) std::reverse(ps.polygon.begin(), ps.polygon.end());
            const auto n3 = fl::xrRotate(ps.pose.orientation, {0, 1, 0});
            ps.kind = vertical ? ArPlaneKind::Vertical : n3.y >= 0 ? ArPlaneKind::HorizontalUp : ArPlaneKind::HorizontalDown;
            if (ps.id) f.planes.push_back(std::move(ps));
        }
        if (ar) *ar = std::move(f);
    }
    if (info) *info = std::move(meta);
    return r.ok;
}

// ---- Views (stereo rendering) --------------------------------------------------------------------------------
// Per view the host packs 27 floats: viewport x, y, width, height (layer framebuffer pixels, origin bottom-left),
// the column-major projectionMatrix (16) and the view pose (7, eye-to-world in the reference space).
inline constexpr int kWebXrViewFloats = 27;

struct WebXrView {
    int x = 0, y = 0, width = 0, height = 0;
    lib::gameplay::enhanced::XrPose pose{};
    float leftTan = -1, rightTan = 1, downTan = -1, upTan = 1;  // ray slopes, as render::CameraXrEye expects
};

// Frustum tangents of a perspective projection (column-major, OpenGL clip space as WebXR uses).
inline bool webXrTangents(const float* m, float& left, float& right, float& down, float& up) {
    if (!(std::abs(m[0]) > 1e-6f) || !(std::abs(m[5]) > 1e-6f) || m[11] != -1.0f) return false;
    left = (m[8] - 1.0f) / m[0];
    right = (m[8] + 1.0f) / m[0];
    down = (m[9] - 1.0f) / m[5];
    up = (m[9] + 1.0f) / m[5];
    return std::isfinite(left) && std::isfinite(right) && std::isfinite(down) && std::isfinite(up) && left < right && down < up;
}

inline std::vector<WebXrView> decodeWebXrViews(std::span<const float> data) {
    std::vector<WebXrView> views;
    if (data.size() % std::size_t(kWebXrViewFloats) != 0 || data.size() > std::size_t(kWebXrViewFloats * 4)) return views;
    for (std::size_t at = 0; at < data.size(); at += std::size_t(kWebXrViewFloats)) {
        const float* v = data.data() + at;
        WebXrView view;
        view.x = int(v[0]); view.y = int(v[1]); view.width = int(v[2]); view.height = int(v[3]);
        if (view.width <= 0 || view.height <= 0 || !webXrTangents(v + 4, view.leftTan, view.rightTan, view.downTan, view.upTan)) return {};
        webxr_detail::Reader r{std::span<const float>(v + 20, 7)};
        view.pose = r.pose(true);
        views.push_back(view);
    }
    return views;
}

// The host consumes the anchor requests once, then refines known poses.
inline std::vector<std::uint64_t> takeAnchorRequests(ArBackend& source) {
    return std::exchange(source.requests, {});
}
inline void pushAnchorPose(ArBackend& source, std::uint64_t id, const XrPose& pose, ArTracking tracking) {
    if (auto it = source.anchors.find(id); it != source.anchors.end()) {
        it->second.pose = pose;
        it->second.tracking = tracking;
    }
}

} // namespace aiverse::xr
