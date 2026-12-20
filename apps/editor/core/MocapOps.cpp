// Video mocap (MIMIC) editor operations (release 4.2.0, built only with AIVERSE_VIDEO_MOCAP).
//
// Captures live in <project>/mocap/<name>.landmarks.json (native "aiverse.landmarks", parseLandmarkJson reads it
// back) with an optional <name>.face.json (52 channels). Every operation reads and writes project-relative paths
// only. Clips are written into an authoring model through the existing modeling_edit transaction (revisions, undo,
// Studio refresh), and can be added to a Motion Director sequence as a reference clip.
//
// External estimators (MediaPipe sidecar tools/mocap/mediapipe_landmarks.py, OpenPose, RTMPose dumps) are run by the
// user; their files come in through mocap_import. No operation starts a process.
#include "MocapOps.h"
#include "MapCollab.h"     // base64Decode
#include "PrismaOps.h"     // encodePngRgba
#include "BrandingOps.h"   // base64Encode
#include "engine/animation/capture/CaptureVideo.h"
#include "engine/animation/capture/FaceJson.h"
#include "engine/animation/capture/FingerSolver.h"
#include "engine/animation/capture/FootContacts.h"
#include "engine/animation/capture/LandmarkJson.h"
#include "engine/animation/capture/LiveCapture.h"
#include "engine/animation/capture/Lifting.h"
#include "engine/animation/capture/NeuralPoseEstimator.h"
#include "engine/animation/capture/PoseSolver.h"
#include "engine/animation/capture/TrackCleanup.h"
#include "engine/animation/director/ClipBake.h"
#include "libraries/include/aiverselib/animation/HumanoidProfile.h"
#include <aiverselib/modeling/Modeling.h>
#include "engine/animation/capture/PoseImage.h"
#include "engine/render/Model.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <thread>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>

namespace aiverse::editor {
namespace {
namespace fs = std::filesystem;
namespace cap = animation::capture;
namespace md = animation::director;
using modeling::require;

constexpr uintmax_t kMaxInputBytes = 256ull * 1024 * 1024;   // keypoint files
constexpr int kMaxFramesPerGet = 600;

void checkName(const std::string& name) {
    require(!name.empty() && name.size() <= 64 &&
                name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == std::string::npos,
            "name must contain 1..64 letters, digits, _ or -");
}
fs::path projectRoot(const Workspace& ws) {
    require(!ws.project.dir.empty(), "open a project first");
    return fs::weakly_canonical(fs::path(ws.project.dir));
}
// A project-relative input file (video, keypoints, model); refuses paths that leave the project.
fs::path projectFile(const Workspace& ws, const std::string& rel, const char* what) {
    require(!rel.empty(), std::string(what) + " path is required");
    require(fs::path(rel).is_relative(), std::string(what) + " path must be relative to the project");
    const auto root = projectRoot(ws);
    const auto p = fs::weakly_canonical(root / rel);
    const auto r = p.lexically_relative(root);
    require(!r.empty() && *r.begin() != "..", std::string(what) + " path escapes the project");
    require(fs::is_regular_file(p), std::string(what) + " not found: " + rel);
    return p;
}
fs::path capturePath(const Workspace& ws, const std::string& name, const char* suffix = ".landmarks.json") {
    checkName(name);
    return projectRoot(ws) / "mocap" / (name + suffix);
}
std::mutex& fileMutex() { static std::mutex m; return m; }

void writeJson(const fs::path& p, const Json& j) {
    fs::create_directories(p.parent_path());
    auto tmp = p;
    tmp += ".writing";
    {
        std::ofstream f(tmp, std::ios::binary);
        const auto bytes = j.dump(-1);
        f.write(bytes.data(), std::streamsize(bytes.size()));
        require(bool(f), "failed to write capture");
    }
    fs::rename(tmp, p);
}
std::string readText(const fs::path& p) {
    require(fs::file_size(p) <= kMaxInputBytes, "file is larger than 256 MiB");
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// Live picture estimation (webcam preview in Studio): one estimator per session id so the crop keeps tracking the person
// between calls. At most kMaxLiveSessions; the oldest is dropped.
constexpr size_t kMaxLiveSessions = 4;
constexpr size_t kMaxPictureBytes = 8u * 1024 * 1024;
struct LiveSession { std::string key; std::unique_ptr<cap::PoseEstimator> estimator; uint64_t used = 0; };
std::mutex& liveMutex() { static std::mutex m; return m; }
std::vector<LiveSession>& liveSessions() { static std::vector<LiveSession> v; return v; }

// GPU-TWIN: exempt — validate file operation arguments and convert units before opening a model.
int64_t videoTimeUs(const Json& p, const char* field, int64_t fallback) {
    if (!p.has(field)) return fallback;
    const double seconds = p[field].toDouble(-1);
    require(std::isfinite(seconds) && seconds >= 0 && seconds * 1e6 < double(std::numeric_limits<int64_t>::max()),
            std::string(field) + " must be a non-negative time in seconds");
    return std::llround(seconds * 1e6);
}
int videoCount(const Json& p, const char* field, int minimum) {
    if (!p.has(field)) return minimum;
    const double n = p[field].toDouble(-1);
    require(n >= minimum && n <= std::numeric_limits<int>::max() && std::floor(n) == n,
            std::string(field) + " must be an integer >= " + std::to_string(minimum));
    return int(n);
}

struct Capture {
    cap::CaptureTrack track;
    Json meta = Json::object();
    std::optional<cap::FaceTrack> face;
    Json videoPtsUs; // separate from summary metadata so mocap_get only returns timestamps for the requested page
};
Capture loadCapture(const Workspace& ws, const std::string& name) {
    const auto p = capturePath(ws, name);
    require(fs::is_regular_file(p), "capture '" + name + "' not found");
    const Json doc = Json::parse(readText(p));
    auto r = cap::parseLandmarkJson(doc);
    require(r.ok, "capture '" + name + "': " + r.error);
    Capture c;
    c.track = std::move(r.track);
    if (doc["mimic"].isObject()) c.meta = doc["mimic"];
    if (doc["videoPtsUs"].isArray() && doc["videoPtsUs"].size() == c.track.frames.size())
        c.videoPtsUs = doc["videoPtsUs"];
    const auto fp = capturePath(ws, name, ".face.json");
    if (fs::is_regular_file(fp)) {
        auto f = cap::parseFaceJson(readText(fp), c.track.fps);
        if (f.ok) c.face = std::move(f.track);
    }
    return c;
}
void saveCapture(const Workspace& ws, const std::string& name, const Capture& c) {
    Json doc = cap::toJson(c.track);
    doc.set("mimic", c.meta);
    if (c.videoPtsUs.isArray() && c.videoPtsUs.size() == c.track.frames.size()) doc.set("videoPtsUs", c.videoPtsUs);
    writeJson(capturePath(ws, name), doc);
    const auto fp = capturePath(ws, name, ".face.json");
    if (c.face) writeJson(fp, cap::toJson(*c.face));
    else { std::error_code ec; fs::remove(fp, ec); }
}

Json num(double v) { return Json::number(v, 6); }
Json summary(const std::string& name, const Capture& c) {
    Json r = Json::object(), joints = Json::object();
    r.set("name", Json::string(name));
    r.set("space", Json::string(c.track.space == cap::CaptureSpace::Image ? "image" : "world"));
    r.set("frames", Json::number(int64_t(c.track.frames.size())));
    r.set("fps", num(c.track.fps));
    r.set("duration", num(c.track.duration()));
    r.set("source", Json::string(c.track.source));
    if (c.track.imageWidth) {
        Json im = Json::array(); im.push(Json::number(int64_t(c.track.imageWidth))); im.push(Json::number(int64_t(c.track.imageHeight)));
        r.set("image", im);
    }
    for (size_t j = 0; j < cap::kCaptureJointCount; ++j) {
        size_t present = 0;
        for (const auto& f : c.track.frames) present += f.confidence[j] >= 0.3f;
        if (present) joints.set(cap::kCaptureJointNames[j], num(double(present) / double(std::max<size_t>(1, c.track.frames.size()))));
    }
    r.set("coverage", joints);
    r.set("face", Json::fromBool(c.face.has_value()));
    if (!c.track.hands.empty())
        r.set("handSpace", Json::string(c.track.handSpace == cap::CaptureSpace::Image ? "image" : "world"));
    r.set("meta", c.meta);
    return r;
}
void appendStep(Capture& c, const std::string& step) {
    Json steps = c.meta["steps"].isArray() ? c.meta["steps"] : Json::array();
    steps.push(Json::string(step));
    c.meta.set("steps", steps);
}

// Authoring model through the existing operations (same as Motion Director).
struct LoadedModel { int64_t revision = 0; std::unique_ptr<render::Model> model; };
LoadedModel loadModel(Workspace& ws, const std::string& name) {
    Json p = Json::object();
    p.set("name", Json::string(name));
    Json r = ws.call("rig_get", p, "editor");
    require(!r.has("error"), "model '" + name + "': " + r.getStr("error"));
    LoadedModel out;
    out.revision = r.getInt("revision");
    out.model = modeling::build(r["document"]).model;
    require(out.model && !out.model->nodes.empty(), "model '" + name + "' has no skeleton nodes");
    return out;
}
std::map<std::string, std::string> humanoidRoles(const render::Model& m) {
    std::map<std::string, std::string> out;
    for (const auto& [role, path] : lib::animation::suggestHumanoidRoles(m)) out[lib::animation::roleName(role)] = path;
    return out;
}
void ensureEstimators() {
    static std::once_flag once;
    std::call_once(once, [] { cap::registerNeuralPoseEstimator(); });
}

} // namespace

void registerMocapOps(Workspace& ws) {
    auto schema = [](const char* text) { return Json::parse(text); };

    ws.registerOp({"mocap_estimators", "List pose estimator backends, neural presets and keypoint formats for video mocap.",
        schema(R"({"type":"object","properties":{}})"),
        [](const Json&) {
            ensureEstimators();
            Json r = Json::object(), list = Json::array(), presets = Json::array(), sets = Json::array();
            for (const auto& e : cap::poseEstimatorRegistry()) {
                Json o = Json::object();
                o.set("name", Json::string(e.name));
                o.set("description", Json::string(e.description));
                list.push(o);
            }
            for (const char* p : {"rtmpose-coco17", "rtmpose-halpe26", "rtmw-wholebody133", "vitpose-coco17"}) presets.push(Json::string(p));
            for (const auto& s : cap::landmarkSets()) {
                Json o = Json::object();
                o.set("id", Json::string(s.id));
                o.set("name", Json::string(s.name));
                o.set("points", Json::number(int64_t(s.pointCount)));
                sets.push(o);
            }
            r.set("estimators", list);
            r.set("presets", presets);
            r.set("landmarkSets", sets);
            r.set("sidecar", Json::string("tools/mocap/mediapipe_landmarks.py writes a file for mocap_import"));
            return r;
        }});

    ws.registerOp({"mocap_list", "List captures (mocap/*.landmarks.json) in the open project.",
        schema(R"({"type":"object","properties":{}})"),
        [&ws](const Json&) {
            std::vector<std::string> found;
            std::error_code ec;
            const std::string suffix = ".landmarks.json";
            for (auto& e : fs::directory_iterator(projectRoot(ws) / "mocap", ec)) {
                const auto file = e.path().filename().string();
                if (e.is_regular_file() && file.size() > suffix.size() && file.ends_with(suffix)) found.push_back(file.substr(0, file.size() - suffix.size()));
            }
            std::sort(found.begin(), found.end());
            Json names = Json::array();
            for (const auto& n : found) names.push(Json::string(n));
            Json r = Json::object();
            r.set("captures", names);
            return r;
        }});

    ws.registerOp({"mocap_import", "Import keypoints an external estimator produced (MediaPipe JSON, raw sets from the sidecar, OpenPose, "
        "native) as a capture, from a project file or an inline document (Studio webcam recording); optional face blendshape file. "
        "Refuses overwrite unless replace.",
        schema(R"({"type":"object","properties":{"name":{"type":"string"},"file":{"type":"string"},"face":{"type":"string"},"fps":{"type":"number"},"space":{"type":"string","enum":["world","image"]},"imageWidth":{"type":"integer"},"imageHeight":{"type":"integer"},"replace":{"type":"boolean"},"document":{"type":"object"}},"required":["name"]})"),
        [&ws](const Json& p) {
            std::lock_guard lock(fileMutex());
            const std::string name = p.getStr("name");
            require(p.getBool("replace") || !fs::exists(capturePath(ws, name)), "capture already exists (pass replace)");
            cap::LandmarkImportOptions o;
            if (p["fps"].isNumber()) o.fps = float(p["fps"].toDouble());
            if (p.has("space")) o.space = p.getStr("space") == "image" ? cap::CaptureSpace::Image : cap::CaptureSpace::World;
            o.imageWidth = int(p.getInt("imageWidth", 0));
            o.imageHeight = int(p.getInt("imageHeight", 0));
            const bool inlineDoc = p["document"].isObject();
            require(inlineDoc || p.has("file"), "pass file (project-relative keypoint file) or document");
            const std::string file = inlineDoc ? std::string("(document)") : p.getStr("file");
            auto r = inlineDoc ? cap::parseLandmarkJson(p["document"], o)
                               : cap::parseLandmarkJson(readText(projectFile(ws, file, "keypoint file")), o);
            require(r.ok, r.error);
            require(!r.track.frames.empty(), "keypoint file has no frames");
            if (r.track.space == cap::CaptureSpace::Image && o.imageWidth) { r.track.imageWidth = o.imageWidth; r.track.imageHeight = o.imageHeight; }
            Capture c;
            c.track = std::move(r.track);
            c.meta.set("origin", Json::string("import"));
            c.meta.set("file", Json::string(file));
            c.meta.set("detected", Json::string(r.detected));
            if (p.has("face")) {
                auto f = cap::parseFaceJson(readText(projectFile(ws, p.getStr("face"), "face file")), c.track.fps);
                require(f.ok, f.error);
                c.face = std::move(f.track);
            }
            saveCapture(ws, name, c);
            Json out = Json::object();
            out.set("capture", summary(name, c));
            out.set("detected", Json::string(r.detected));
            out.set("summary", Json::string("Video mocap: imported '" + file + "' as capture '" + name + "' (" + r.detected + ")"));
            return out;
        }});

    ws.registerOp({"mocap_estimate", "Estimate keypoints from a project video with an in-engine estimator (default neural: an ONNX pose model "
        "of the project through SYNAPSE; options model, preset, set, decoder, ...). Start and end are inclusive seconds. Stride selects every n-th picture. Writes an image-space capture (+ face and hand observations for whole-body models).",
        schema(R"({"type":"object","properties":{"name":{"type":"string"},"video":{"type":"string"},"estimator":{"type":"string"},"options":{"type":"object"},"start":{"type":"number"},"end":{"type":"number"},"stride":{"type":"integer"},"maxFrames":{"type":"integer"},"replace":{"type":"boolean"}},"required":["name","video"]})"),
        [&ws](const Json& p) {
            ensureEstimators();
            const std::string name = p.getStr("name");
            {
                std::lock_guard lock(fileMutex());
                require(p.getBool("replace") || !fs::exists(capturePath(ws, name)), "capture already exists (pass replace)");
            }
            cap::VideoCaptureSettings vs;
            vs.startUs = videoTimeUs(p, "start", 0);
            vs.endUs = videoTimeUs(p, "end", -1);
            require(vs.endUs == -1 || vs.endUs >= vs.startUs, "end must not precede start");
            vs.stride = videoCount(p, "stride", 1);
            vs.maxFrames = videoCount(p, "maxFrames", 0);
            cap::EstimatorOptions opts;
            if (p["options"].isObject()) for (const auto& [k, v] : p["options"].members()) opts[k] = v.isString() ? v.str() : v.dump(-1);
            if (opts.count("model")) opts["model"] = projectFile(ws, opts["model"], "pose model").string();
            const std::string video = p.getStr("video");
            const auto videoPath = projectFile(ws, video, "video");
            std::string err;
            auto est = cap::createPoseEstimator(p.getStr("estimator", "neural"), opts, &err);
            require(est != nullptr, err);
            video::VideoFrameReader reader;
            require(reader.open(videoPath.string(), &err), "video: " + err);
            auto r = cap::captureFromVideo(reader, *est, vs);
            require(r.ok, r.error);
            Capture c;
            c.track = std::move(r.track);
            if (!r.hands.empty()) {
                c.track.hands = std::move(r.hands);
                c.track.handSpace = cap::CaptureSpace::Image;
                for (auto& frame : c.track.hands) cap::flipHandRows(frame, c.track.imageHeight);
            }
            c.meta.set("origin", Json::string("estimate"));
            c.meta.set("video", Json::string(video));
            c.meta.set("start", num(double(vs.startUs) * 1e-6));
            if (vs.endUs >= 0) c.meta.set("end", num(double(vs.endUs) * 1e-6));
            c.meta.set("stride", Json::number(int64_t(vs.stride)));
            c.meta.set("maxFrames", Json::number(int64_t(vs.maxFrames)));
            c.videoPtsUs = Json::array();
            for (int64_t pts : r.videoPtsUs) c.videoPtsUs.push(Json::number(pts));
            c.meta.set("estimator", Json::string(r.backend));
            if (!r.face.frames.empty()) c.face = std::move(r.face);
            std::lock_guard lock(fileMutex());
            saveCapture(ws, name, c);
            Json out = Json::object();
            out.set("capture", summary(name, c));
            out.set("pictures", Json::number(int64_t(r.pictures)));
            out.set("people", Json::number(int64_t(r.people)));
            out.set("summary", Json::string("Video mocap: " + std::to_string(r.people) + " of " + std::to_string(r.pictures) +
                                            " pictures of '" + video + "' have a person (capture '" + name + "')"));
            return out;
        }});

    ws.registerOp({"mocap_record_camera", "Record a capture live from a camera (REEL CameraCapture) through an in-engine estimator: "
        "device from camera_list (empty = the first camera) or \"file:<video relative to the game>\" to replay a clip as a live "
        "camera; records for `seconds` (at most 60) and writes an image-space capture, like mocap_estimate. The camera is closed afterwards.",
        schema(R"({"type":"object","properties":{"name":{"type":"string"},"device":{"type":"string"},"seconds":{"type":"number"},"width":{"type":"integer"},"height":{"type":"integer"},"fps":{"type":"integer"},"rotation":{"type":"integer","enum":[0,90,180,270]},"estimator":{"type":"string"},"options":{"type":"object"},"replace":{"type":"boolean"}},"required":["name"]})"),
        [&ws](const Json& p) {
            ensureEstimators();
            const std::string name = p.getStr("name");
            {
                std::lock_guard lock(fileMutex());
                require(p.getBool("replace") || !fs::exists(capturePath(ws, name)), "capture already exists (pass replace)");
            }
            const double seconds = p["seconds"].isNumber() ? p["seconds"].toDouble() : 5.0;
            require(seconds > 0 && seconds <= 60, "seconds must be in (0, 60]");
            cap::EstimatorOptions opts;
            if (p["options"].isObject()) for (const auto& [k, v] : p["options"].members()) opts[k] = v.isString() ? v.str() : v.dump(-1);
            if (opts.count("model")) opts["model"] = projectFile(ws, opts["model"], "pose model").string();
            std::string err;
            auto est = cap::createPoseEstimator(p.getStr("estimator", "neural"), opts, &err);
            require(est != nullptr, err);
            video::CameraConfig cfg;
            const std::string device = p.getStr("device");
            cfg.device = device.rfind("file:", 0) == 0 ? "file:" + projectFile(ws, device.substr(5), "camera clip").string() : device;
            cfg.width = int(p.getInt("width", 1280)); cfg.height = int(p.getInt("height", 720)); cfg.fps = int(p.getInt("fps", 30));
            cfg.loop = false;
            video::CameraCapture cam;
            require(cam.open(cfg, &err), "camera: " + err);
            cap::LiveMocapSettings ls;
            ls.rotation = int(p.getInt("rotation", 0));
            cap::LiveMocap live(*est, ls);
            live.startRecording();
            using clock = std::chrono::steady_clock;
            const auto begin = clock::now();
            auto firstPicture = clock::time_point{};
            while (true) {
                const auto now = clock::now();
                if (firstPicture != clock::time_point{} && now - firstPicture >= std::chrono::duration<double>(seconds)) break;
                if (now - begin >= std::chrono::duration<double>(seconds + 10.0)) break;   // camera stalled
                std::string e2;
                if (cap::pumpCamera(cam, live, &e2)) {
                    if (firstPicture == clock::time_point{}) firstPicture = now;
                } else {
                    require(e2.empty(), "camera: " + e2);
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                }
            }
            const std::string backend = std::string(cam.backend());
            const int delivered = int(cam.framesDelivered());
            cam.close();
            require(live.pictures() > 0, "the camera delivered no pictures");
            Capture c;
            c.track = live.stopRecording();
            c.meta.set("origin", Json::string("camera"));
            c.meta.set("device", Json::string(device.empty() ? backend : device));
            c.meta.set("estimator", Json::string(std::string(est->backend) + " / camera " + backend));
            std::lock_guard lock(fileMutex());
            saveCapture(ws, name, c);
            Json out = Json::object();
            out.set("capture", summary(name, c));
            out.set("pictures", Json::number(int64_t(live.pictures())));
            out.set("people", Json::number(int64_t(live.people())));
            out.set("cameraFrames", Json::number(int64_t(delivered)));
            out.set("summary", Json::string("Video mocap: recorded " + std::to_string(live.pictures()) + " pictures from the camera (" +
                                            std::to_string(live.people()) + " with a person) into capture '" + name + "'"));
            return out;
        }});

    ws.registerOp({"mocap_frame", "Decode one picture of a project video at a time (display orientation, scaled to maxSize) as a PNG data URL, "
        "for keypoint overlays.",
        schema(R"({"type":"object","properties":{"video":{"type":"string"},"time":{"type":"number"},"maxSize":{"type":"integer"}},"required":["video"]})"),
        [&ws](const Json& p) {
            const auto path = projectFile(ws, p.getStr("video"), "video");
            const int maxSize = int(std::clamp<int64_t>(p.getInt("maxSize", 640), 16, 1920));
            video::VideoFrameReader reader;
            std::string err;
            require(reader.open(path.string(), &err), "video: " + err);
            require(reader.videoTrack() != nullptr, "video has no picture track");
            const int64_t us = videoTimeUs(p, "time", 0);
            if (us > 0) require(reader.seek(us), "seek failed: " + reader.error());
            video::VideoFrame frame;
            bool got = false;
            while (reader.next(frame, true)) {   // first picture that covers `time`
                got = true;
                if (frame.ptsUs + std::max<int64_t>(frame.durationUs, 1) > us) break;
            }
            require(got, "no picture at that time: " + reader.error());
            require(frame.layout == video::PixelLayout::Rgba8 || frame.makeRgba(), "picture conversion failed");
            const cap::ImageView img{frame.rgba.data(), frame.width, frame.height, reader.videoTrack()->rotation, frame.ptsUs};
            const int dw = img.displayWidth(), dh = img.displayHeight();
            const float k = std::min(1.f, float(maxSize) / float(std::max(dw, dh)));
            const int w = std::max(1, int(std::lround(dw * k))), h = std::max(1, int(std::lround(dh * k)));
            std::vector<uint8_t> rgba(size_t(w) * size_t(h) * 4);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                    for (int c = 0; c < 3; ++c)
                        rgba[(size_t(y) * size_t(w) + size_t(x)) * 4 + size_t(c)] =
                            uint8_t(std::clamp(cap::sampleDisplay(img, (x + 0.5f) / k - 0.5f, (y + 0.5f) / k - 0.5f, c), 0.f, 255.f) + 0.5f);
            for (size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 255;
            Json r = Json::object();
            r.set("image", Json::string("data:image/png;base64," + base64Encode(encodePngRgba(w, h, rgba))));
            r.set("width", Json::number(int64_t(w)));
            r.set("height", Json::number(int64_t(h)));
            r.set("sourceWidth", Json::number(int64_t(dw)));
            r.set("sourceHeight", Json::number(int64_t(dh)));
            r.set("time", num(double(frame.ptsUs) * 1e-6));
            r.set("duration", num(double(reader.durationUs()) * 1e-6));
            return r;
        }});

    ws.registerOp({"mocap_estimate_picture", "Estimate one picture (PNG or JPEG, base64 or data URL), e.g. a webcam frame from Studio. A session id "
        "keeps the estimator and its person tracking between calls. Returns the 26 capture joints in picture pixels (rows top-down) "
        "with confidence; nothing is written.",
        schema(R"({"type":"object","properties":{"image":{"type":"string"},"estimator":{"type":"string"},"options":{"type":"object"},"session":{"type":"string"},"reset":{"type":"boolean"}},"required":["image"]})"),
        [&ws](const Json& p) {
            ensureEstimators();
            std::string text = p.getStr("image");
            if (const auto comma = text.find(','); text.rfind("data:", 0) == 0 && comma != std::string::npos) text.erase(0, comma + 1);
            require(text.size() <= kMaxPictureBytes * 4 / 3 + 4, "picture is larger than 8 MiB");
            std::vector<uint8_t> bytes;
            require(base64Decode(text, bytes), "picture is not valid base64");
            render::Image picture;
            require(render::decodeImage(std::string(bytes.begin(), bytes.end()), picture) && picture.width > 0 && picture.height > 0 &&
                        picture.rgba.size() == size_t(picture.width) * size_t(picture.height) * 4,
                    "picture is not a PNG or JPEG");
            cap::EstimatorOptions opts;
            if (p["options"].isObject()) for (const auto& [k, v] : p["options"].members()) opts[k] = v.isString() ? v.str() : v.dump(-1);
            if (opts.count("model")) opts["model"] = projectFile(ws, opts["model"], "pose model").string();
            const std::string backend = p.getStr("estimator", "neural");
            std::string key = p.getStr("session", "default") + "\n" + backend;
            for (const auto& [k, v] : opts) key += "\n" + k + "=" + v;
            std::lock_guard lock(liveMutex());
            static uint64_t clock = 0;
            auto& sessions = liveSessions();
            auto it = std::find_if(sessions.begin(), sessions.end(), [&](const LiveSession& l) { return l.key == key; });
            if (it == sessions.end()) {
                std::string err;
                auto est = cap::createPoseEstimator(backend, opts, &err);
                require(est != nullptr, err);
                if (sessions.size() >= kMaxLiveSessions)
                    sessions.erase(std::min_element(sessions.begin(), sessions.end(), [](const LiveSession& a, const LiveSession& b) { return a.used < b.used; }));
                sessions.push_back({key, std::move(est), 0});
                it = sessions.end() - 1;
            }
            it->used = ++clock;
            if (p.getBool("reset")) it->estimator->next = {};
            std::vector<uint32_t> pixels(size_t(picture.width) * size_t(picture.height));
            std::memcpy(pixels.data(), picture.rgba.data(), picture.rgba.size());
            const cap::ImageView img{pixels.data(), picture.width, picture.height, 0, 0};
            cap::EstimateResult e;
            std::string err;
            require(cap::estimatePose(*it->estimator, img, e, &err), err);
            Json r = Json::object(), pts = Json::array();
            r.set("person", Json::fromBool(e.person));
            r.set("width", Json::number(int64_t(picture.width)));
            r.set("height", Json::number(int64_t(picture.height)));
            r.set("backend", Json::string(std::string(it->estimator->backend)));
            r.set("set", Json::string(it->estimator->set.id));
            if (e.person) {
                cap::LandmarkBasis keep;
                keep.flipY = false;
                const cap::CaptureFrame f = cap::toCaptureFrame(it->estimator->set, e.body, cap::CaptureSpace::Image, picture.height, keep);
                for (size_t j = 0; j < cap::kCaptureJointCount; ++j) {
                    Json q = Json::array();
                    q.push(num(f.position[j].x)); q.push(num(f.position[j].y)); q.push(Json::number(double(f.confidence[j]), 3));
                    pts.push(q);
                }
                Json marks = Json::array();
                for (size_t i = 0; i < e.body.points.size(); ++i) {
                    Json q = Json::array();
                    q.push(num(e.body.points[i].x)); q.push(num(e.body.points[i].y));
                    q.push(Json::number(i < e.body.confidence.size() ? double(e.body.confidence[i]) : 0.0, 3));
                    marks.push(q);
                }
                r.set("landmarks", marks);
            }
            r.set("points", pts);
            return r;
        }});

    ws.registerOp({"mocap_get", "Read a capture: summary (space, frames, fps, joint coverage, steps) and optionally frames [from, from+count) "
        "for overlays (joints, positions, confidence, videoTime in source seconds and face channels when present). "
        "includeHands adds two sets of 21 xyzw points (w = confidence, left then right) in handSpace.",
        schema(R"({"type":"object","properties":{"name":{"type":"string"},"from":{"type":"integer"},"count":{"type":"integer"},"includeHands":{"type":"boolean"},"contacts":{"type":"boolean"}},"required":["name"]})"),
        [&ws](const Json& p) {
            const std::string name = p.getStr("name");
            const Capture c = loadCapture(ws, name);
            Json r = summary(name, c);
            if (p.getBool("contacts") && c.track.space == cap::CaptureSpace::World && !c.track.frames.empty()) {
                // Planted flags per frame as "0"/"1" strings (compact for the Studio contacts lane).
                const bool hip = (c.meta.getStr("detected") == "mediapipe" || c.meta.getStr("detected") == "landmarks") &&
                                 c.meta["steps"].dump(-1).find("lift") == std::string::npos;
                const bool processed = c.meta["steps"].isArray() && c.meta["steps"].dump(-1).find("feet") != std::string::npos;
                const auto fc = hip && !processed ? cap::detectContactsHipCentred(c.track) : cap::detectContacts(c.track);
                Json o = Json::object();
                for (int side = 0; side < 2; ++side) {
                    std::string bits;
                    for (uint8_t b : fc.side(side)) bits += b ? '1' : '0';
                    o.set(side ? "right" : "left", Json::string(bits));
                }
                r.set("contacts", o);
            }
            const int64_t count = std::min<int64_t>(p.getInt("count", 0), kMaxFramesPerGet);
            if (count > 0) {
                const size_t from = size_t(std::max<int64_t>(0, p.getInt("from", 0)));
                Json joints = Json::array(), frames = Json::array();
                for (const char* n : cap::kCaptureJointNames) joints.push(Json::string(n));
                for (size_t i = from; i < c.track.frames.size() && i < from + size_t(count); ++i) {
                    const auto& f = c.track.frames[i];
                    Json o = Json::object(), pos = Json::array(), conf = Json::array();
                    for (size_t j = 0; j < cap::kCaptureJointCount; ++j) {
                        pos.push(Json::number(double(f.position[j].x), 4)); pos.push(Json::number(double(f.position[j].y), 4)); pos.push(Json::number(double(f.position[j].z), 4));
                        conf.push(Json::number(double(f.confidence[j]), 3));
                    }
                    o.set("t", num(f.time));
                    if (c.videoPtsUs[i].isNumber()) o.set("videoTime", num(c.videoPtsUs[i].toDouble() * 1e-6));
                    o.set("p", pos);
                    o.set("c", conf);
                    if (p.getBool("includeHands") && i < c.track.hands.size())
                        o.set("hands", cap::handFrameJson(c.track.hands[i]));
                    if (c.face && i < c.face->frames.size()) {
                        Json v = Json::array();
                        for (float x : c.face->frames[i].value) v.push(Json::number(double(x), 3));
                        o.set("face", v);
                    }
                    frames.push(o);
                }
                r.set("joints", joints);
                r.set("parents", [] { Json a = Json::array(); for (auto v : cap::kCaptureJointParent) a.push(Json::number(int64_t(v))); return a; }());
                r.set("from", Json::number(int64_t(from)));
                r.set("frameData", frames);
            }
            return r;
        }});

    ws.registerOp({"mocap_process", "Clean a capture (outliers, gaps, LOESS or live One Euro, bone lengths), lift 2D image tracks to 3D, then ground, "
        "foot contacts, root path (hipCentred) and foot lock. Writes `out` (default: replaces the capture). Returns per-step reports.",
        schema(R"({"type":"object","properties":{"name":{"type":"string"},"out":{"type":"string"},"clean":{"type":"object"},"lift":{"type":"object"},"feet":{"type":"object"},"skipClean":{"type":"boolean"},"skipLift":{"type":"boolean"},"skipFeet":{"type":"boolean"}},"required":["name"]})"),
        [&ws](const Json& p) {
            std::lock_guard lock(fileMutex());
            const std::string name = p.getStr("name"), out = p.getStr("out", name);
            checkName(out);
            Capture c = loadCapture(ws, name);
            Json r = Json::object();
            if (!p.getBool("skipClean")) {
                cap::CleanupSettings cs;
                const Json& o = p["clean"];
                if (o.isObject()) {
                    cs.causal = o.getBool("live", false);
                    if (o["window"].isNumber()) cs.windowSeconds = float(o["window"].toDouble());
                    if (o["minConfidence"].isNumber()) cs.minConfidence = float(o["minConfidence"].toDouble());
                    if (o["maxGapFrames"].isNumber()) cs.maxGapFrames = int(o["maxGapFrames"].toDouble());
                    cs.normalizeBones = o.getBool("normalizeBones", true);
                }
                require(cs.windowSeconds > 0 && cs.windowSeconds <= 2, "clean.window must be in (0, 2] seconds");
                const auto rep = cap::cleanTrack(c.track, cs);
                Json o2 = Json::object();
                o2.set("rejected", Json::number(int64_t(rep.rejected)));
                o2.set("filled", Json::number(int64_t(rep.filled)));
                o2.set("missing", Json::number(int64_t(rep.missing)));
                o2.set("jitterBefore", num(rep.jitterBefore));
                o2.set("jitterAfter", num(rep.jitterAfter));
                r.set("clean", o2);
                appendStep(c, cs.causal ? "clean(live)" : "clean");
            }
            if (!p.getBool("skipLift") && c.track.space == cap::CaptureSpace::Image) {
                cap::LiftSettings ls;
                const Json& o = p["lift"];
                if (o.isObject()) {
                    if (o["subjectHeight"].isNumber()) ls.subjectHeight = float(o["subjectHeight"].toDouble());
                    if (o["verticalFov"].isNumber()) ls.verticalFovDegrees = float(o["verticalFov"].toDouble());
                    if (o["focalPixels"].isNumber()) ls.focalPixels = float(o["focalPixels"].toDouble());
                }
                require(ls.subjectHeight > 0.3f && ls.subjectHeight < 3.f, "lift.subjectHeight must be in (0.3, 3) metres");
                const auto rep = cap::liftTrack(c.track, ls);
                require(rep.ok, "lift: " + rep.error);
                Json o2 = Json::object();
                o2.set("focalPixels", num(rep.focalPixels));
                o2.set("meanDepth", num(rep.meanDepth));
                o2.set("mirrored", Json::fromBool(rep.yawMirrored != 0));
                r.set("lift", o2);
                appendStep(c, "lift");
            }
            if (!p.getBool("skipFeet") && c.track.space == cap::CaptureSpace::World) {
                cap::FootSettings fs2;
                const Json& o = p["feet"];
                // World landmarks from MediaPipe-style files are hip-centred; a track lifted from 2D carries its own root.
                const bool lifted = c.meta["steps"].isArray() && c.meta["steps"].dump(-1).find("lift") != std::string::npos;
                const bool hipDefault = !lifted && (c.meta.getStr("detected") == "mediapipe" || c.meta.getStr("detected") == "landmarks");
                fs2.hipCentred = o.isObject() ? o.getBool("hipCentred", hipDefault) : hipDefault;
                if (o.isObject()) {
                    fs2.lock = o.getBool("lock", true);
                    fs2.alignGround = o.getBool("alignGround", true);
                }
                const auto rep = cap::processFeet(c.track, fs2);
                Json o2 = Json::object(), n = Json::array();
                for (float v : {rep.ground.normal.x, rep.ground.normal.y, rep.ground.normal.z}) n.push(num(v));
                o2.set("groundOk", Json::fromBool(rep.ground.ok));
                o2.set("groundNormal", n);
                o2.set("hipCentred", Json::fromBool(fs2.hipCentred));
                o2.set("contactSegments", Json::number(int64_t(rep.contactSegments)));
                o2.set("slideBefore", num(rep.slideBefore));
                o2.set("slideAfter", num(rep.slideAfter));
                o2.set("penetration", num(rep.penetrationAfter));
                o2.set("lockKept", Json::fromBool(fs2.lock && !rep.lockReverted));
                r.set("feet", o2);
                appendStep(c, fs2.hipCentred ? "feet(hip-centred)" : "feet");
            }
            if (c.face) cap::smoothFace(*c.face);
            saveCapture(ws, out, c);
            r.set("capture", summary(out, c));
            r.set("summary", Json::string("Video mocap: processed '" + name + "' into '" + out + "'"));
            return r;
        }});

    ws.registerOp({"mocap_solve", "Solve a world-space capture onto an authoring model's humanoid skeleton (roles suggested or given) and write the "
        "clip into the model (modeling_edit). Requires expectedModelRevision unless dryRun. Set fingers=false to skip hand landmarks. Optional Motion Director sequence: the clip is added "
        "as a reference clip (needs expectedSequenceRevision).",
        schema(R"({"type":"object","properties":{"name":{"type":"string"},"model":{"type":"string"},"expectedModelRevision":{"type":"integer"},"clip":{"type":"string"},"rootMotion":{"type":"string","enum":["full","inPlace","none"]},"scale":{"type":"number"},"fps":{"type":"number"},"roles":{"type":"object"},"dryRun":{"type":"boolean"},"fingers":{"type":"boolean"},"sequence":{"type":"string"},"expectedSequenceRevision":{"type":"integer"}},"required":["name","model"]})"),
        [&ws](const Json& p) {
            const std::string name = p.getStr("name"), modelName = p.getStr("model");
            const Capture c = loadCapture(ws, name);
            require(c.track.space == cap::CaptureSpace::World, "capture is 2D: run mocap_process (lift) first");
            auto model = loadModel(ws, modelName);
            const bool dryRun = p.getBool("dryRun");
            if (!dryRun)
                require(p["expectedModelRevision"].isNumber() && p["expectedModelRevision"].integer(-1) == model.revision,
                        "model revision conflict: get the model and retry with expectedModelRevision");
            cap::PoseSolveSettings s;
            const std::string root = p.getStr("rootMotion", "full");
            s.rootMotion = root == "none" ? cap::RootMotion::None : (root == "inPlace" ? cap::RootMotion::InPlace : cap::RootMotion::Full);
            if (p["scale"].isNumber()) s.scale = float(p["scale"].toDouble());
            if (p["fps"].isNumber()) s.fps = float(p["fps"].toDouble());
            require(s.fps >= 0 && s.fps <= 240, "fps must be in [0, 240]");
            std::string id = p.getStr("clip", name);
            checkName(id);
            s.clipName = id;
            std::map<std::string, std::string> roles;
            if (p["roles"].isObject()) for (const auto& [role, bone] : p["roles"].members()) roles[role] = bone.str();
            const bool fingers = p.getBool("fingers", true) && !c.track.hands.empty();
            auto result = fingers ? cap::solveTrackWithFingers(c.track, *model.model, roles, s, humanoidRoles)
                                  : cap::solveTrack(c.track, *model.model, roles, s, humanoidRoles);
            require(result.ok, result.error);
            require(md::clipKeyCount(result.clip) > 0,
                    "nothing to solve: no frame has joints that drive the rig (the body needs the pelvis or the arms; check coverage with mocap_get)");
            const Json clip = md::clipToAuthoringJson(result.clip, *model.model, id);
            Json r = Json::object(), missing = Json::array();
            for (const auto& m : result.missingRoles) missing.push(Json::string(m));
            r.set("ok", Json::fromBool(true));
            r.set("clip", Json::string(id));
            r.set("frames", Json::number(int64_t(result.poses.size())));
            r.set("keys", Json::number(int64_t(md::clipKeyCount(result.clip))));
            r.set("scale", num(result.scale));
            r.set("missingRoles", missing);
            if (dryRun) { r.set("dryRun", Json::fromBool(true)); r.set("value", clip); return r; }
            Json cmd = Json::object(), cmds = Json::array(), ep = Json::object();
            cmd.set("op", Json::string("put"));
            cmd.set("collection", Json::string("clips"));
            cmd.set("id", Json::string(id));
            cmd.set("value", clip);
            cmds.push(cmd);
            ep.set("name", Json::string(modelName));
            ep.set("expectedRevision", Json::number(model.revision));
            ep.set("commands", cmds);
            const Json edited = ws.call("modeling_edit", ep, "editor");
            require(!edited.has("error"), edited.getStr("error"));
            r.set("modelRevision", edited["revision"]);
            if (p.has("sequence")) {
                require(p["expectedSequenceRevision"].isNumber(), "pass expectedSequenceRevision to add the clip to a sequence");
                Json gp = Json::object();
                gp.set("name", Json::string(p.getStr("sequence")));
                const Json seq = ws.call("motion_get", gp, "editor");
                require(!seq.has("error"), "sequence: " + seq.getStr("error") + " (Motion Director operations need AIVERSE_MOTION_DIRECTOR)");
                Json doc = seq["document"];
                Json clips = doc["clips"].isArray() ? doc["clips"] : Json::array();
                Json ref = Json::object();
                ref.set("clip", Json::string(id));
                ref.set("start", Json::number(0.0, 6));
                ref.set("weight", Json::number(1.0, 6));
                ref.set("loop", Json::fromBool(false));
                clips.push(ref);
                doc.set("clips", clips);
                Json sp = Json::object();
                sp.set("name", Json::string(p.getStr("sequence")));
                sp.set("expectedRevision", p["expectedSequenceRevision"]);
                sp.set("document", doc);
                const Json set = ws.call("motion_set", sp, "editor");
                require(!set.has("error"), "sequence: " + set.getStr("error"));
                r.set("sequenceRevision", set["revision"]);
            }
            r.set("summary", Json::string("Video mocap: clip '" + id + "' (" + std::to_string(result.poses.size()) + " frames) written to model '" + modelName + "'"));
            return r;
        }});
}

} // namespace aiverse::editor
