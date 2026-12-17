// AIVERSE XR · tool helpers for MCP ops and Studio (roadmap xr-ar, stage X10b): summaries and hit tests of recorded
// AR sessions, and the reference XR bindings as JSON. Pure functions over text and data, no device, no files: the
// editor op layer (apps/editor/core/XrOps.cpp) resolves paths inside the game folder and calls these.
//
// GPU-TWIN: exempt — tool-time inspection of small recordings; I/O code.
#pragma once

#include "engine/platform/EnhancedInputConfig.h"
#include "engine/platform/EnhancedInputPresets.h"
#include "engine/xr/ArSession.h"
#include "engine/xr/XrGrab.h"
#include "engine/xr/XrRig.h"
#include "engine/xr/XrTeleport.h"
#include "engine/xr/XrWorldUi.h"

#include <stdexcept>
#include <string>

namespace aiverse::xr {

inline const char* arPlaneKindName(ArPlaneKind k) {
    switch (k) {
    case ArPlaneKind::HorizontalUp: return "floor";
    case ArPlaneKind::HorizontalDown: return "ceiling";
    case ArPlaneKind::Vertical: return "wall";
    }
    return "floor";
}

// Summary of a recording: frame count, length, tracking over time, planes seen (largest extent per id), light.
// Throws std::runtime_error for text that is not an AIVERSE AR recording.
inline Json arRecordingInfo(const std::string& text) {
    ArRecording playback(text);
    if (playback.frameCount() == 0) throw std::runtime_error("not an AIVERSE AR recording (format aiverse-ar-recording v1) or no frames");
    std::map<std::uint64_t, std::pair<ArPlaneKind, float>> planes;
    double trackedSeconds = 0, prevT = 0;
    bool prevTracked = false, light = false;
    for (const auto& f : playback.frames()) {
        if (prevTracked) trackedSeconds += f.time - prevT;
        prevTracked = f.tracking == ArTracking::Tracking;
        prevT = f.time;
        light = light || f.light.valid;
        for (const auto& p : f.planes) {
            auto& e = planes[p.id];
            e.first = p.kind;
            e.second = std::max(e.second, p.extentX * p.extentZ);
        }
    }
    Json r = Json::object();
    r.set("frames", Json::number(int64_t(playback.frameCount())));
    r.set("seconds", Json::number(playback.length(), 3));
    r.set("trackedSeconds", Json::number(trackedSeconds, 3));
    r.set("light", Json::fromBool(light));
    Json list = Json::array();
    int counts[3] = {0, 0, 0};
    for (const auto& [id, e] : planes) {
        Json p = Json::object();
        p.set("id", Json::number(int64_t(id)));
        p.set("kind", Json::string(arPlaneKindName(e.first)));
        p.set("maxArea", Json::number(double(e.second), 3));
        list.push(std::move(p));
        counts[int(e.first)]++;
    }
    r.set("planes", std::move(list));
    r.set("summary", Json::string(std::to_string(playback.frameCount()) + " frames, " + std::to_string(planes.size()) + " planes (" +
                                  std::to_string(counts[0]) + " floor, " + std::to_string(counts[2]) + " wall, " +
                                  std::to_string(counts[1]) + " ceiling)"));
    return r;
}

// Hit test a ray against the planes the recording has at `time` (as a game placing an object would).
inline Json arRecordingHit(const std::string& text, double time, XrVec3 origin, XrVec3 direction) {
    ArSession session(recordedAr(text));
    if (!session.start()) throw std::runtime_error("not an AIVERSE AR recording (format aiverse-ar-recording v1) or no frames");
    session.update(time);
    const float n = std::sqrt(direction.x * direction.x + direction.y * direction.y + direction.z * direction.z);
    if (!(n > 1e-6f)) throw std::runtime_error("direction must be a non-zero vector");
    direction = {direction.x / n, direction.y / n, direction.z / n};
    const auto hits = session.hitTest(origin, direction);
    Json r = Json::object();
    r.set("time", Json::number(session.time(), 3));
    r.set("planes", Json::number(int64_t(session.planes().size())));
    Json list = Json::array();
    for (const auto& h : hits) {
        Json j = Json::object();
        j.set("plane", Json::number(int64_t(h.plane)));
        j.set("kind", Json::string(arPlaneKindName(h.kind)));
        j.set("distance", Json::number(double(h.distance), 4));
        Json pt = Json::array();
        for (float v : {h.pose.position.x, h.pose.position.y, h.pose.position.z}) pt.push(Json::number(double(v), 4));
        j.set("point", std::move(pt));
        list.push(std::move(j));
    }
    r.set("hits", std::move(list));
    r.set("summary", Json::string(hits.empty() ? "no plane hit" : std::string("hit ") + arPlaneKindName(hits[0].kind) + " " +
                                  std::to_string(hits[0].plane)));
    return r;
}

// The reference XR bindings (contexts XR.Locomotion / XR.Interaction / XR.UI) in InputFlow JSON form.
inline Json xrReferenceBindings() {
    return platform::enhanced_config::writeAsset(platform::enhanced_presets::xrReference());
}

// ---- Inspector rows (X10c) --------------------------------------------------------------------------------
// Field values of the XR components as the Studio entity inspector shows them (numbers in metres, seconds, turns).
// Field kinds: "number", "integer", "boolean", "text", "vec3". Studio registers one extension per component with
// these ids (apps/editor/core/XrOps.cpp); keep ids and kinds in step with xrInspectorFields().
struct XrInspectorField { const char* id; const char* title; const char* kind; };

inline const std::vector<XrInspectorField>& xrInspectorFields(const std::string& component) {
    static const std::vector<XrInspectorField> rig = {{"moveSpeed", "Move speed (m/s)", "number"},
        {"turnMode", "Turn mode", "text"}, {"snapTurn", "Snap turn (turns)", "number"},
        {"smoothTurnSpeed", "Smooth turn (turns/s)", "number"}, {"localUser", "Local user", "integer"}};
    static const std::vector<XrInspectorField> grabbable = {{"nearDistance", "Near grab distance (m)", "number"},
        {"allowRemote", "Remote grab", "boolean"}, {"remoteDistance", "Remote grab range (m)", "number"},
        {"twoHanded", "Two-handed", "boolean"}, {"maxHoldDistance", "Max hold distance (m)", "number"},
        {"maxThrowSpeed", "Max throw speed (m/s)", "number"}, {"maxThrowSpin", "Max throw spin (rad/s)", "number"}};
    static const std::vector<XrInspectorField> held = {{"hands", "Held by", "text"},
        {"targetPosition", "Hold target", "vec3"}};
    static const std::vector<XrInspectorField> teleporter = {{"maxDistance", "Max jump (m)", "number"},
        {"cooldownSeconds", "Cooldown (s)", "number"}, {"cooldownLeft", "Cooldown left (s)", "number"}};
    static const std::vector<XrInspectorField> panel = {{"document", "Document", "text"},
        {"width", "Width (m)", "number"}, {"height", "Height (m)", "number"}, {"pitch", "Pitch (turns)", "number"},
        {"pixelWidth", "Pixels wide", "integer"}, {"pixelHeight", "Pixels high", "integer"},
        {"density", "Density (px/pt)", "number"}, {"ray", "Laser input", "boolean"}, {"poke", "Finger input", "boolean"}};
    static const std::vector<XrInspectorField> attached = {{"anchor", "Anchor ID", "text"},
        {"offset", "Anchor offset (m)", "vec3"}, {"yawOffsetTurns", "Yaw offset (turns)", "number"}};
    static const std::vector<XrInspectorField> none;
    if (component == "XrRig") return rig;
    if (component == "XrGrabbable") return grabbable;
    if (component == "XrHeld") return held;
    if (component == "XrTeleporter") return teleporter;
    if (component == "XrWorldPanel") return panel;
    if (component == "ArAttached") return attached;
    return none;
}

namespace detail {
inline Json inspectNum(Real v) { return Json::number(double(v.toDouble()), 3); }
} // namespace detail

inline Json xrInspect(const ArAttached& attachment) {
    Json j = Json::object();
    // Anchor IDs are opaque uint64 values. Preserve every bit across WebView JSON.
    j.set("anchor", Json::string(std::to_string(attachment.anchor)));
    Json offset = Json::array();
    for (float v : {attachment.offset.x, attachment.offset.y, attachment.offset.z})
        offset.push(Json::number(double(v), 5));
    j.set("offset", std::move(offset));
    j.set("yawOffsetTurns", Json::number(double(attachment.yawOffsetTurns), 5));
    return j;
}
inline Json xrInspect(const XrRig& r) {
    Json j = Json::object();
    j.set("moveSpeed", detail::inspectNum(r.moveSpeed));
    j.set("turnMode", Json::string(r.turnMode == XrTurnMode::Snap ? "snap" : r.turnMode == XrTurnMode::Smooth ? "smooth" : "off"));
    j.set("snapTurn", detail::inspectNum(r.snapTurn));
    j.set("smoothTurnSpeed", detail::inspectNum(r.smoothTurnSpeed));
    j.set("localUser", Json::number(int64_t(r.localUser)));
    return j;
}
inline Json xrInspect(const XrGrabbable& g) {
    Json j = Json::object();
    j.set("nearDistance", detail::inspectNum(g.nearDistance));
    j.set("allowRemote", Json::fromBool(g.allowRemote));
    j.set("remoteDistance", detail::inspectNum(g.remoteDistance));
    j.set("twoHanded", Json::fromBool(g.twoHanded));
    j.set("maxHoldDistance", detail::inspectNum(g.maxHoldDistance));
    j.set("maxThrowSpeed", detail::inspectNum(g.maxThrowSpeed));
    j.set("maxThrowSpin", detail::inspectNum(g.maxThrowSpin));
    return j;
}
inline Json xrInspect(const XrHeld& h) {
    Json j = Json::object();
    const char* by = h.hands == 3 ? "both hands" : h.hands == 1 ? "left hand" : h.hands == 2 ? "right hand" : "none";
    j.set("hands", Json::string(by));
    Json p = Json::array();
    p.push(detail::inspectNum(h.targetPosition.x)); p.push(detail::inspectNum(h.targetPosition.y)); p.push(detail::inspectNum(h.targetPosition.z));
    j.set("targetPosition", p);
    return j;
}
inline Json xrInspect(const XrTeleporter& t) {
    Json j = Json::object();
    j.set("maxDistance", detail::inspectNum(t.maxDistance));
    j.set("cooldownSeconds", detail::inspectNum(t.cooldownSeconds));
    j.set("cooldownLeft", detail::inspectNum(t.cooldownLeft));
    return j;
}
inline Json xrInspect(const XrWorldPanel& p) {
    Json j = Json::object();
    j.set("document", Json::string(p.document));
    j.set("width", detail::inspectNum(p.width));
    j.set("height", detail::inspectNum(p.height));
    j.set("pitch", detail::inspectNum(p.pitch));
    j.set("pixelWidth", Json::number(int64_t(p.pixelWidth)));
    j.set("pixelHeight", Json::number(int64_t(p.pixelHeight)));
    j.set("density", detail::inspectNum(p.density));
    j.set("ray", Json::fromBool(p.ray));
    j.set("poke", Json::fromBool(p.poke));
    return j;
}

} // namespace aiverse::xr
