#pragma once
// MIMIC (video mocap) — reading keypoints that an external estimator already produced, and the native track file.
//
// GPU-TWIN: exempt — file parsing and serialisation (I/O, control).
//
// Accepted inputs (auto-detected by parseLandmarkJson):
//   * native "aiverse.landmarks" (canonical joints, written by toJson):
//       {"format":"aiverse.landmarks","version":1,"space":"world","fps":30,"source":"blazepose33",
//        "joints":["pelvis",...],"frames":[{"t":0,"p":[x,y,z,...],"c":[...]}]}
//   * raw sets: {"format":"landmarks","set":"blazepose33","space":"world"|"image","fps":30,
//        "image":[w,h],"unit":"m"|"mm","frames":[{"t":0,"points":[[x,y,z,c],...]}]}
//   * MediaPipe Pose dumps: an array of frames, each {"t"?, "landmarks":[{"x","y","z","visibility"}]} or a bare
//     array of those objects; "worldLandmarks" is preferred over "landmarks" when both exist.
//   * OpenPose: an array of per-frame {"people":[{"pose_keypoints_2d":[x,y,c,...]}]} (BODY_25 or COCO 18 → BODY_25
//     only), first person.
#include "LandmarkSets.h"
#include "../../data/Json.h"
#include <cmath>
#include <optional>

namespace aiverse::animation::capture {

struct LandmarkImportOptions {
    float fps = 30;                  // used when the file has no timestamps
    std::optional<CaptureSpace> space; // override detection
    LandmarkBasis basis{};
    int imageWidth = 0, imageHeight = 0; // MediaPipe normalised image landmarks are scaled by these when set
};

struct LandmarkImportResult {
    bool ok = false;
    std::string error;
    std::string detected;            // "aiverse", "landmarks", "mediapipe", "openpose"
    CaptureTrack track;
};

namespace landmark_json_detail {
inline float num(const Json& j, float def = 0) { return j.isNumber() ? float(j.toDouble(def)) : def; }
inline Json n(float v) { return Json::number(double(v), 5); }
inline float frameTime(const Json& f, size_t i, float fps) {
    for (const char* k : {"t", "time", "timestamp"}) if (f[k].isNumber()) return num(f[k]);
    if (f["timestamp_ms"].isNumber()) return num(f["timestamp_ms"]) * 0.001f;
    return float(i) / (fps > 0 ? fps : 30.f);
}
inline const Json* mediapipePoints(const Json& f) {
    if (f.isArray()) return &f;
    for (const char* k : {"worldLandmarks", "world_landmarks", "pose_world_landmarks", "landmarks", "pose_landmarks"})
        if (f[k].isArray()) return &f[k];
    return nullptr;
}
} // namespace landmark_json_detail

// Optional v1 extension. Keep confidence and the observation space separate
// from lifted body joints. GPU-TWIN: exempt — JSON I/O. SIMD: exempt — JSON I/O.
inline Json handFrameJson(const HandFrame& frame) {
    Json result = Json::array();
    for (const auto& hand : frame) {
        Json points = Json::array();
        for (size_t i = 0; i < kHandPoints; ++i) {
            const auto& p = hand.point[i];
            for (float v : {p.x, p.y, p.z, hand.confidence[i]})
                points.push(Json::number(double(v), 8));
        }
        result.push(points);
    }
    return result;
}

inline bool readHandFrame(const Json& data, HandFrame& frame) {
    if (!data.isArray() || data.size() != frame.size()) return false;
    for (size_t side = 0; side < frame.size(); ++side) {
        const Json& a = data[side];
        if (!a.isArray() || a.size() != 4 * kHandPoints) return false;
        for (const auto& v : a.items())
            if (!v.isNumber() || !std::isfinite(float(v.toDouble()))) return false;
        for (size_t k = 0; k < kHandPoints; ++k) {
            const size_t j = 4 * k;
            frame[side].point[k] = {float(a[j].toDouble()), float(a[j + 1].toDouble()), float(a[j + 2].toDouble())};
            const float score = float(a[j + 3].toDouble());
            if (score < 0 || score > 1) return false;
            frame[side].confidence[k] = score;
        }
    }
    return true;
}

inline LandmarkImportResult parseLandmarkJson(const Json& doc, const LandmarkImportOptions& opt = {}) {
    using namespace landmark_json_detail;
    LandmarkImportResult r;
    CaptureTrack& t = r.track;
    t.fps = opt.fps;
    const std::string format = doc.isObject() ? doc["format"].str() : std::string();

    if (format == "aiverse.landmarks") {
        r.detected = "aiverse";
        t.space = doc["space"].str() == "image" ? CaptureSpace::Image : CaptureSpace::World;
        t.fps = num(doc["fps"], opt.fps);
        t.source = doc["source"].str();
        if (doc["image"].isArray() && doc["image"].size() == 2) { t.imageWidth = int(num(doc["image"][size_t(0)])); t.imageHeight = int(num(doc["image"][size_t(1)])); }
        if (doc.has("hands")) {
            const std::string space = doc.getStr("handSpace");
            if ((space != "world" && space != "image") || !doc["hands"].isArray() ||
                doc["hands"].size() != doc["frames"].size()) {
                r.error = "invalid hand space or hand frame count";
                return r;
            }
            t.handSpace = space == "image" ? CaptureSpace::Image : CaptureSpace::World;
            for (const auto& frame : doc["hands"].items()) {
                if (!readHandFrame(frame, t.hands.emplace_back())) {
                    r.error = "expected two sets of 21 finite hand points with confidence in [0,1]";
                    return r;
                }
            }
        }
        std::vector<int> slot;
        for (const Json& name : doc["joints"].items()) slot.push_back(findCaptureJoint(name.str()));
        size_t i = 0;
        for (const Json& f : doc["frames"].items()) {
            CaptureFrame cf;
            cf.time = frameTime(f, i++, t.fps);
            const Json& p = f["p"]; const Json& c = f["c"];
            for (size_t k = 0; k < slot.size(); ++k) {
                if (slot[k] < 0 || p.size() < 3 * (k + 1)) continue;
                cf.position[size_t(slot[k])] = {num(p[3 * k]), num(p[3 * k + 1]), num(p[3 * k + 2])};
                cf.confidence[size_t(slot[k])] = k < c.size() ? num(c[k]) : 1.f;
            }
            t.frames.push_back(cf);
        }
        r.ok = !t.frames.empty();
        if (!r.ok) r.error = "no frames";
        return r;
    }

    auto finishRaw = [&](const LandmarkSet& set, CaptureSpace space, const std::vector<LandmarkFrame>& raw,
                         const LandmarkBasis& basis) {
        t.space = opt.space.value_or(space);
        t.source = set.id;
        if (opt.imageWidth) t.imageWidth = opt.imageWidth;
        if (opt.imageHeight) t.imageHeight = opt.imageHeight;
        for (const auto& f : raw) {
            t.frames.push_back(toCaptureFrame(set, f, t.space, t.imageHeight, basis));
            if (set.id == "wholebody133") {
                t.handSpace = t.space;
                t.hands.push_back(handsFromWholeBody(f.points, f.confidence, t.space, t.imageHeight,
                                                     basis.flipY, basis.flipZ, basis.scale));
            }
        }
        r.ok = !t.frames.empty();
        if (!r.ok) r.error = "no frames";
    };

    if (format == "landmarks") {
        r.detected = "landmarks";
        const LandmarkSet* set = findLandmarkSet(doc["set"].str());
        if (!set) { r.error = "unknown landmark set '" + doc["set"].str() + "'"; return r; }
        const CaptureSpace space = doc["space"].str() == "image" ? CaptureSpace::Image : CaptureSpace::World;
        t.fps = num(doc["fps"], opt.fps);
        if (doc["image"].isArray() && doc["image"].size() == 2) { t.imageWidth = int(num(doc["image"][size_t(0)])); t.imageHeight = int(num(doc["image"][size_t(1)])); }
        LandmarkImportOptions o = opt;
        if (doc["unit"].str() == "mm") o.basis.scale = 0.001f;
        std::vector<LandmarkFrame> raw;
        size_t i = 0;
        for (const Json& f : doc["frames"].items()) {
            LandmarkFrame lf;
            lf.time = frameTime(f, i++, t.fps);
            for (const Json& p : f["points"].items()) {
                // A missing hand observation must never become a confident point at the origin.
                if (set->id == "wholebody133" && lf.points.size() >= 91 && lf.points.size() < 133) {
                    if (p.isNull() || (p.isArray() && p.size() == 0)) {
                        lf.points.push_back({});
                        lf.confidence.push_back(0);
                        continue;
                    }
                    if (!p.isArray() || p.size() < 2 || p.size() > 4) {
                        r.error = "expected hand point [x,y,z,confidence]";
                        return r;
                    }
                    for (const auto& value : p.items())
                        if (!value.isNumber() || !std::isfinite(float(value.toDouble()))) {
                            r.error = "invalid hand point";
                            return r;
                        }
                    if (p.size() == 4 && (num(p[size_t(3)]) < 0 || num(p[size_t(3)]) > 1)) {
                        r.error = "hand confidence outside [0,1]";
                        return r;
                    }
                }
                lf.points.push_back({num(p[size_t(0)]), num(p[size_t(1)]), p.size() > 2 ? num(p[size_t(2)]) : 0.f});
                lf.confidence.push_back(p.size() > 3 ? num(p[size_t(3)]) : 1.f);
            }
            raw.push_back(std::move(lf));
        }
        finishRaw(*set, space, raw, o.basis);
        return r;
    }

    const Json* frames = doc.isArray() ? &doc : (doc.isObject() && doc["frames"].isArray() ? &doc["frames"] : nullptr);
    if (!frames || frames->size() == 0) { r.error = "unrecognised landmark file"; return r; }
    const Json& first = (*frames)[size_t(0)];

    if (first.isObject() && first["people"].isArray()) {
        r.detected = "openpose";
        std::vector<LandmarkFrame> raw;
        size_t i = 0;
        for (const Json& f : frames->items()) {
            LandmarkFrame lf;
            lf.time = frameTime(f, i++, t.fps);
            const Json& kp = f["people"].size() ? f["people"][size_t(0)]["pose_keypoints_2d"] : Json();
            for (size_t k = 0; k + 2 < kp.size(); k += 3) {
                lf.points.push_back({num(kp[k]), num(kp[k + 1]), 0.f});
                lf.confidence.push_back(num(kp[k + 2]));
            }
            raw.push_back(std::move(lf));
        }
        finishRaw(openPoseBody25(), CaptureSpace::Image, raw, opt.basis);
        return r;
    }

    const Json* pts = mediapipePoints(first);
    if (pts && pts->size() && (*pts)[size_t(0)].isObject() && (*pts)[size_t(0)]["x"].isNumber()) {
        r.detected = "mediapipe";
        const bool world = first.isObject() && (first["worldLandmarks"].isArray() || first["world_landmarks"].isArray() ||
                                                first["pose_world_landmarks"].isArray());
        const bool normalised = !world && opt.imageWidth > 0 && opt.imageHeight > 0;
        std::vector<LandmarkFrame> raw;
        size_t i = 0;
        for (const Json& f : frames->items()) {
            LandmarkFrame lf;
            lf.time = frameTime(f, i++, t.fps);
            if (const Json* ps = mediapipePoints(f)) {
                for (const Json& p : ps->items()) {
                    float3 v{num(p["x"]), num(p["y"]), num(p["z"])};
                    if (normalised) v = {v.x * float(opt.imageWidth), v.y * float(opt.imageHeight), v.z * float(opt.imageWidth)};
                    lf.points.push_back(v);
                    lf.confidence.push_back(p["visibility"].isNumber() ? num(p["visibility"]) : (p["presence"].isNumber() ? num(p["presence"]) : 1.f));
                }
            }
            raw.push_back(std::move(lf));
        }
        finishRaw(blazePose33(), world ? CaptureSpace::World : CaptureSpace::Image, raw, opt.basis);
        return r;
    }
    r.error = "unrecognised landmark file";
    return r;
}

inline LandmarkImportResult parseLandmarkJson(const std::string& text, const LandmarkImportOptions& opt = {}) {
    try { return parseLandmarkJson(Json::parse(text), opt); }
    catch (const std::exception& e) { LandmarkImportResult r; r.error = std::string("invalid JSON: ") + e.what(); return r; }
}

inline Json toJson(const CaptureTrack& t) {
    using landmark_json_detail::n;
    Json j = Json::object();
    j.set("format", Json::string("aiverse.landmarks"));
    j.set("version", Json::number(int64_t(1)));
    j.set("space", Json::string(t.space == CaptureSpace::Image ? "image" : "world"));
    j.set("fps", n(t.fps));
    j.set("source", Json::string(t.source));
    if (t.imageWidth || t.imageHeight) {
        Json im = Json::array(); im.push(Json::number(int64_t(t.imageWidth))); im.push(Json::number(int64_t(t.imageHeight)));
        j.set("image", im);
    }
    Json names = Json::array();
    for (const char* name : kCaptureJointNames) names.push(Json::string(name));
    j.set("joints", names);
    Json frames = Json::array();
    for (const auto& f : t.frames) {
        Json fj = Json::object();
        fj.set("t", n(f.time));
        Json p = Json::array(), c = Json::array();
        for (size_t k = 0; k < kCaptureJointCount; ++k) {
            p.push(n(f.position[k].x)); p.push(n(f.position[k].y)); p.push(n(f.position[k].z));
            c.push(Json::number(double(f.confidence[k]), 3));
        }
        fj.set("p", p); fj.set("c", c);
        frames.push(fj);
    }
    j.set("frames", frames);
    if (!t.hands.empty()) {
        Json hands = Json::array();
        for (const auto& h : t.hands) hands.push(handFrameJson(h));
        j.set("hands", hands);
        j.set("handSpace", Json::string(t.handSpace == CaptureSpace::Image ? "image" : "world"));
    }
    return j;
}

} // namespace aiverse::animation::capture
