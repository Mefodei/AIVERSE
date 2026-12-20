// MIMIC (video mocap) stage C7: pose estimators. The "neural" backend runs real ONNX graphs through SYNAPSE; the
// graphs are built here so the expected keypoints are known exactly: a SimCC model (RTMPose layout: ReduceMax over
// rows / columns of a picture whose colour channels carry one blob per keypoint) and a heatmap model (ViTPose layout:
// 4x4 average pooling). Checked: crop tensor, both decoders, tracking crop, display rotation, the option / registry
// path, and an end-to-end run over a Motion-JPEG MP4 written and read by REEL.
#include "engine/animation/capture/CaptureVideo.h"
#include "engine/animation/capture/LandmarkJson.h"
#include "engine/animation/capture/LiveCapture.h"
#include "engine/animation/capture/NeuralPoseEstimator.h"
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <chrono>
#include <thread>

namespace aiverse::platform { bool readContentFile(const std::string&, std::string&) { return false; } }

using namespace aiverse;
using namespace aiverse::animation::capture;
using render::float3;
using J = CaptureJoint;

static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "video_mocap_estimate: FAIL %s\n", what); ++failures; }
}

// Three keypoints (pelvis, neck, head) as a test landmark set.
static LandmarkSet test3() {
    LandmarkSet s{"test3", "test (3)", 3, {}};
    landmark_detail::put(s, J::Pelvis, {0});
    landmark_detail::put(s, J::Neck, {1});
    landmark_detail::put(s, J::Head, {2});
    return s;
}

// Display picture: keypoint k is a Gaussian blob in colour channel k % 3.
static std::vector<uint32_t> blobs(int w, int h, const std::vector<float3>& at, float sigma = 5.f) {
    std::vector<uint32_t> img(size_t(w) * size_t(h), 0xff000000u);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint32_t px = 0xff000000u;
            for (size_t k = 0; k < at.size() && k < 3; ++k) {
                const float dx = float(x) - at[k].x, dy = float(y) - at[k].y;
                const float v = 255.f * std::exp(-(dx * dx + dy * dy) / (2 * sigma * sigma));
                px |= uint32_t(std::lround(std::min(255.f, v))) << (8 * k);
            }
            img[size_t(y) * size_t(w) + size_t(x)] = px;
        }
    return img;
}

// SimCC graph: [optional 1x1 conv to K channels] then ReduceMax over rows (simcc_x) and columns (simcc_y).
static neural::NeuralModel simccModel(int K) {
    neural::NeuralModel m;
    m.opset = 17;
    m.inputs.push_back({"input", neural::DType::Float, {1, 3, 256, 192}, {}});
    m.outputs.push_back({"simcc_x", neural::DType::Float, {1, K, 192}, {}});
    m.outputs.push_back({"simcc_y", neural::DType::Float, {1, K, 256}, {}});
    std::string feat = "input";
    if (K != 3) {
        neural::TensorData w; w.name = "w"; w.shape = {K, 3, 1, 1};
        for (int k = 0; k < K; ++k) for (int c = 0; c < 3; ++c) w.floats.push_back(c == k % 3 ? 1.f : 0.f);
        m.initializers.push_back(w);
        neural::Node conv; conv.opType = "Conv"; conv.inputs = {"input", "w"}; conv.outputs = {"feat"};
        m.nodes.push_back(conv);
        feat = "feat";
    }
    auto reduce = [&](int64_t axis, const char* out) {
        neural::Node n; n.opType = "ReduceMax"; n.inputs = {feat}; n.outputs = {out};
        neural::Attribute a; a.name = "axes"; a.kind = neural::Attribute::Kind::Ints; a.ints = {axis}; n.attributes.push_back(a);
        neural::Attribute kd; kd.name = "keepdims"; kd.kind = neural::Attribute::Kind::Int; kd.i = 0; n.attributes.push_back(kd);
        m.nodes.push_back(n);
    };
    reduce(2, "simcc_x");
    reduce(3, "simcc_y");
    return m;
}

static neural::NeuralModel heatmapModel() {
    neural::NeuralModel m;
    m.opset = 17;
    m.inputs.push_back({"input", neural::DType::Float, {1, 3, 256, 192}, {}});
    m.outputs.push_back({"heatmaps", neural::DType::Float, {1, 3, 64, 48}, {}});
    neural::Node n; n.opType = "AveragePool"; n.inputs = {"input"}; n.outputs = {"heatmaps"};
    neural::Attribute k; k.name = "kernel_shape"; k.kind = neural::Attribute::Kind::Ints; k.ints = {4, 4}; n.attributes.push_back(k);
    neural::Attribute s; s.name = "strides"; s.kind = neural::Attribute::Kind::Ints; s.ints = {4, 4}; n.attributes.push_back(s);
    m.nodes.push_back(n);
    return m;
}

static NeuralPoseSettings unitSettings(PoseDecoder d) {
    NeuralPoseSettings s;
    s.set = test3();
    s.decoder = d;
    s.simccRatio = 1;
    s.tensor.mean = {0, 0, 0};
    s.tensor.stdev = {255, 255, 255};   // tensor in 0..1, so peaks are scores
    s.minTrackPoints = 3;
    s.minScore = 0.3f;
    return s;
}

static float worstError(const EstimateResult& e, const std::vector<float3>& truth) {
    float worst = 0;
    for (size_t k = 0; k < truth.size(); ++k) {
        if (k >= e.body.points.size()) return 1e9f;
        worst = std::max(worst, std::hypot(e.body.points[k].x - truth[k].x, e.body.points[k].y - truth[k].y));
    }
    return worst;
}

int main(int argc, char** argv) {
    registerNeuralPoseEstimator();
    // Optional real-weight regression with the two 18-frame, silent Mixkit test excerpts.
    // Reuse a single network and verify that captureFromVideo resets tracking at each cut.
    if (argc == 5 && std::string(argv[1]) == "--halpe26-pair") {
        std::string error;
        auto state = createPoseEstimator("neural", {{"model", argv[2]}, {"preset", "rtmpose-halpe26"}}, &error);
        if (!state || state->set.pointCount != 26) return 1;
        for (int i = 3; i < 5; ++i) {
            video::VideoFrameReader reader;
            if (!reader.open(argv[i], &error)) return 1;
            const auto result = captureFromVideo(reader, *state);
            std::printf("Halpe26 test %d: %d / %d detections\n", i - 2, result.people, result.pictures);
            if (!result.ok || result.pictures != 18 || result.people != 18 ||
                result.videoPtsUs.size() != 18 || result.keypoints.size() != 18 ||
                result.track.imageWidth != 768 || result.track.imageHeight != 432) return 1;
            for (std::size_t k = 0; k < result.keypoints.size(); ++k) {
                if (result.keypoints[k].points.size() != 26 ||
                    (k && result.videoPtsUs[k] <= result.videoPtsUs[k-1])) return 1;
            }
        }
        return 0;
    }
    // --write-model <path>: the 17-keypoint SimCC test graph (options: preset rtmpose-coco17, simcc_ratio 1, mean 0,0,0,
    // std 255,255,255) for tests/animation/video_mocap_ops.py, which drives mocap_record_camera with it.
    if (argc == 3 && (std::string(argv[1]) == "--write-model" || std::string(argv[1]) == "--write-wholebody")) {
        const auto bytes = neural::saveOnnx(simccModel(std::string(argv[1]) == "--write-wholebody" ? 133 : 17));
        std::ofstream(argv[2], std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        return 0;
    }
    const int W = 640, H = 480;
    const std::vector<float3> truth = {{300.4f, 330.2f, 0}, {310.7f, 180.6f, 0}, {305.1f, 120.3f, 0}};
    const auto pic = blobs(W, H, truth);
    const ImageView view{pic.data(), W, H, 0, 0};

    // Crop tensor reference: tensor pixel centres sample the display picture bilinearly.
    {
        TensorSpec t; t.width = 192; t.height = 256; t.mean = {0, 0, 0}; t.stdev = {1, 1, 1};
        const CropBox box = fullFrameBox(view, t);
        check(std::abs(box.w - 640.f) < 1e-3f && std::abs(box.h - 640.f / 0.75f) < 1e-2f, "full-frame box fits the tensor aspect");
        std::vector<float> tensor(size_t(3 * t.width * t.height));
        cropToTensor(view, box, t, tensor.data());
        const float u = 90, v = 128;
        const float xd = tensorToDisplayX(box, t, u), yd = tensorToDisplayY(box, t, v);
        check(std::abs(tensor[size_t(v) * 192 + size_t(u)] - sampleDisplay(view, xd, yd, 0)) < 1e-4f, "crop tensor R plane = bilinear sample");
        t.bgr = true;
        cropToTensor(view, box, t, tensor.data());
        check(std::abs(tensor[size_t(2 * 256 * 192) + size_t(v) * 192 + size_t(u)] - sampleDisplay(view, xd, yd, 0)) < 1e-4f, "BGR puts red in plane 2");
    }

    float simccFull = 0, simccTracked = 0, heatFull = 0, heatTracked = 0, rotated = 0;
    // SimCC (RTMPose layout): whole picture, then the tracked crop.
    {
        PoseEstimator est;
        std::string err;
        check(openNeuralPose(est, simccModel(3), unitSettings(PoseDecoder::SimCC), &err), "open SimCC model");
        if (!err.empty()) std::fprintf(stderr, "  %s\n", err.c_str());
        EstimateResult e;
        check(estimatePose(est, view, e, &err) && e.person, "SimCC estimate finds the person");
        simccFull = worstError(e, truth);
        check(simccFull < 2.5f, "SimCC whole picture within 2.5 px");
        const CropBox first = e.box;
        check(estimatePose(est, view, e, &err) && e.person, "SimCC tracked estimate");
        check(e.box.w < first.w * 0.6f, "second frame uses the tracked (smaller) crop");
        simccTracked = worstError(e, truth);
        check(simccTracked < 1.f, "SimCC tracked crop within 1 px");
        // Nobody in the picture: no person, tracking falls back to the whole picture.
        const std::vector<uint32_t> empty(size_t(W) * size_t(H), 0xff000000u);
        check(estimatePose(est, {empty.data(), W, H, 0, 0}, e, &err) && !e.person && e.body.points.empty(), "empty picture: no person");
        check(estimatePose(est, view, e, &err) && e.person && std::abs(e.box.w - first.w) < 1e-3f, "lost person: back to the whole picture");

        // The stored picture is rotated (phone video with a display matrix): same display keypoints.
        std::vector<uint32_t> stored(size_t(W) * size_t(H));
        ImageView rot{stored.data(), H, W, 90, 0};   // stored 480 x 640, displayed 640 x 480
        for (int yd = 0; yd < H; ++yd)
            for (int xd = 0; xd < W; ++xd) {
                float xs, ys;
                displayToStored(rot, float(xd), float(yd), xs, ys);
                stored[size_t(ys) * size_t(H) + size_t(xs)] = pic[size_t(yd) * size_t(W) + size_t(xd)];
            }
        est.next = {};
        check(rot.displayWidth() == W && rot.displayHeight() == H, "rotated display size");
        check(estimatePose(est, rot, e, &err) && e.person, "rotated picture estimate");
        rotated = worstError(e, truth);
        check(rotated < 2.5f, "rotated picture: display keypoints within 2.5 px");
    }
    // Heatmaps (ViTPose layout, stride 4).
    {
        PoseEstimator est;
        std::string err;
        NeuralPoseSettings hs = unitSettings(PoseDecoder::Heatmap);
        hs.minScore = 0.05f;   // a 4x4 average of a small blob peaks low; real heatmap models peak near 1
        check(openNeuralPose(est, heatmapModel(), hs, &err), "open heatmap model");
        if (!err.empty()) std::fprintf(stderr, "  %s\n", err.c_str());
        EstimateResult e;
        check(estimatePose(est, view, e, &err) && e.person, "heatmap estimate finds the person");
        heatFull = worstError(e, truth);
        check(heatFull < 5.f, "heatmap whole picture within 5 px (13 px heatmap cells)");
        check(estimatePose(est, view, e, &err) && e.person, "heatmap tracked estimate");
        heatTracked = worstError(e, truth);
        check(heatTracked < 1.5f, "heatmap tracked crop within 1.5 px");
    }
    // Options and registry: the model file, COCO 17 through a 1x1 conv (K = 17), errors.
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "aiverse_mimic_estimate";
    std::filesystem::create_directories(dir);
    const std::string modelPath = (dir / "simcc17.onnx").string();
    {
        const auto bytes = neural::saveOnnx(simccModel(17));
        std::ofstream(modelPath, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        registerNeuralPoseEstimator();
        check(poseEstimatorRegistry().size() == 1, "idempotent neural registration");
        check(!registerPoseEstimator("neural", "duplicate",
            [](PoseEstimator&, const EstimatorOptions&, std::string*) { return false; }, estimateNeuralPose),
            "reject conflicting startup registration");
        std::string err;
        check(!createPoseEstimator("nope", {}, &err) && err.find("neural") != std::string::npos, "unknown estimator lists the registered ones");
        check(!createPoseEstimator("neural", {{"preset", "rtmpose-coco17"}}, &err) && err.find("model") != std::string::npos, "missing model refused");
        check(!createPoseEstimator("neural", {{"model", modelPath}, {"set", "wholebody133"}, {"simcc_ratio", "1"}}, &err) &&
              err.find("133") != std::string::npos, "too few keypoints for the set refused");
        auto e = createPoseEstimator("neural", {{"model", modelPath}, {"preset", "rtmpose-coco17"}, {"simcc_ratio", "1"}, {"mean", "0,0,0"}, {"std", "255,255,255"}}, &err);
        check(e != nullptr, "neural estimator from options");
        if (!e) std::fprintf(stderr, "  %s\n", err.c_str());
        if (e) {
            EstimateResult r;
            check(e->set.id == "coco17" && estimatePose(*e, view, r, &err) && r.body.points.size() == 17, "COCO 17 keypoints");
            // keypoint 5 (left shoulder) shares channel 2 → blob 2
            if (r.body.points.size() == 17) check(std::hypot(r.body.points[5].x - truth[2].x, r.body.points[5].y - truth[2].y) < 2.5f, "COCO keypoint from its channel");
        }
    }
    // End to end over a Motion-JPEG MP4 (REEL writer + reader): moving blobs, image-space track.
    float videoErr = 0;
    {
        const int frames = 20, fps = 30;
        video::MemorySink sink;
        video::MovieWriter mw;
        std::string err;
        auto enc = video::createVideoEncoder(video::Codec::Mjpeg, &err);
        check(enc != nullptr && mw.begin(sink, video::MovieWriter::Brand::Mp4), "MJPEG writer");
        video::VideoEncoderConfig vc; vc.width = W; vc.height = H; vc.fpsNum = fps; vc.quality = 95;
        check(enc && enc->begin(vc), "encoder begin");
        const uint32_t track = mw.addVideoTrack({video::Codec::Mjpeg, uint16_t(W), uint16_t(H), uint32_t(fps), {}, 0});
        std::vector<std::vector<float3>> moving;
        for (int i = 0; i < frames && enc; ++i) {
            std::vector<float3> at = truth;
            for (auto& p : at) p.x += 6.f * float(i);
            moving.push_back(at);
            video::VideoFrame f; f.width = W; f.height = H; f.rgba = blobs(W, H, at); f.ptsUs = int64_t(i) * 1000000 / fps;
            std::vector<video::EncodedSample> es;
            check(enc->encode(f, es) && es.size() == 1 && mw.writeSample(track, es[0].data, i, 1, true), "encode frame");
        }
        check(mw.finish(), "MP4 finish");
        video::VideoFrameReader reader;
        check(reader.open(std::make_unique<video::MemorySource>(sink.bytes), &err), "REEL opens the clip");
        PoseEstimator est;
        check(openNeuralPose(est, simccModel(3), unitSettings(PoseDecoder::SimCC), &err), "open SimCC for video");
        int calls = 0;
        VideoCaptureSettings vs;
        vs.progress = [&](int, int) { ++calls; return true; };
        VideoCaptureResult r = captureFromVideo(reader, est, vs);
        check(r.ok && r.pictures == frames && r.people == frames && calls == frames, "every picture estimated");
        if (!r.ok) std::fprintf(stderr, "  %s\n", r.error.c_str());
        check(r.track.space == CaptureSpace::Image && r.track.imageWidth == W && r.track.imageHeight == H && std::abs(r.track.fps - 30.f) < 0.5f,
              "image track size and rate");
        for (size_t i = 0; i < r.track.frames.size() && i < moving.size(); ++i) {
            const auto& f = r.track.frames[i];
            const float3 p = f.position[size_t(J::Pelvis)];
            videoErr = std::max(videoErr, std::hypot(p.x - moving[i][0].x, (float(H) - p.y) - moving[i][0].y));
            check(f.confidence[size_t(J::Pelvis)] > 0.3f && f.confidence[size_t(J::LeftHip)] == 0.f, "only the set's joints present");
        }
        check(videoErr < 2.5f, "video keypoints within 2.5 px after JPEG");
        check(r.face.frames.empty() && r.hands.empty(), "no face / hands from a body-only set");
        check(r.videoPtsUs.size() == size_t(frames) && r.videoPtsUs.front() == 0, "source presentation timestamps");
        VideoCaptureSettings cut;
        cut.startUs = 81000; cut.endUs = 300000; cut.stride = 2;
        auto sample = captureFromVideo(reader, est, cut);
        check(sample.ok && sample.pictures == 4 && sample.videoPtsUs.size() == 4 &&
              sample.videoPtsUs.front() == 100000 && sample.videoPtsUs.back() == 300000 &&
              std::abs(sample.track.frames.front().time - 0.019f) < 1e-6f, "trim keeps source time separate from capture time");
        cut.stride = 0;
        check(!captureFromVideo(reader, est, cut).ok, "invalid stride refused");
        if (argc == 2 && std::string(argv[1]) == "--files-only") {
            std::printf("video_mocap_estimate files only: MJPEG %.2f px, trim %d pictures, errors %d\n",
                        double(videoErr), sample.pictures, failures);
            std::error_code ec;
            std::filesystem::remove(modelPath, ec);
            std::filesystem::remove(dir, ec);
            return failures == 0 ? 0 : 1;
        }
        // Live: the same clip as a REEL file camera (real-time playback, newest picture only).
        std::filesystem::create_directories(dir);
        const auto clip = dir / "live.mp4";
        std::ofstream(clip, std::ios::binary).write(reinterpret_cast<const char*>(sink.bytes.data()), std::streamsize(sink.bytes.size()));
        video::CameraCapture cam;
        check(cam.open({.device = "file:" + clip.string(), .width = W, .height = H, .fps = fps}, &err), "file camera opens");
        if (!cam.isOpen()) std::fprintf(stderr, "  %s\n", err.c_str());
        LiveMocap live(est);
        live.startRecording();
        for (int spin = 0; spin < 400 && live.pictures() < 8; ++spin) {
            std::string e2;
            if (!pumpCamera(cam, live, &e2)) {
                check(e2.empty(), "camera pump without errors");
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        }
        check(live.pictures() >= 8 && live.people() == live.pictures(), "live pictures with a person");
        check(live.imageWidth() == W && live.imageHeight() == H, "live picture size");
        if (live.hasPerson()) {
            // The newest picture is one of the clip's: the pelvis sits on one of the 20 blob positions (6 px apart).
            const float3 p = live.current().position[size_t(J::Pelvis)];
            float best = 1e9f;
            for (const auto& m : moving) best = std::min(best, std::hypot(p.x - m[0].x, (float(H) - p.y) - m[0].y));
            check(best < 6.f, "live pelvis on the clip path");
        }
        const CaptureTrack rec = live.stopRecording();
        check(rec.space == CaptureSpace::Image && rec.frames.size() == size_t(live.pictures()) && rec.imageHeight == H &&
              rec.source == "test3", "recorded live track");
        cam.close();
    }
    // Live smoothing (deterministic: pictures pushed directly). A still subject with 3 px jitter: One Euro output
    // jitters less than the raw estimates; recording keeps the raw ones and starts where it was started.
    {
        PoseEstimator est;
        std::string err;
        check(openNeuralPose(est, simccModel(3), unitSettings(PoseDecoder::SimCC), &err), "open SimCC for live");
        LiveMocap live(est);
        uint64_t seed = 7;
        auto noise = [&] { seed = seed * 6364136223846793005ull + 1442695040888963407ull; return (float((seed >> 40) & 0xFFFF) / 65535.f - 0.5f) * 6.f; };
        std::vector<float> rawX, outX;
        for (int i = 0; i < 40; ++i) {
            if (i == 10) live.startRecording();
            std::vector<float3> at = truth;
            const float n = noise();
            for (auto& p : at) p.x += n;
            video::VideoFrame f; f.width = W; f.height = H; f.rgba = blobs(W, H, at); f.ptsUs = int64_t(i) * 33333;
            check(live.push(f, &err), "live push");
            rawX.push_back(truth[0].x + n);
            outX.push_back(live.current().position[size_t(J::Pelvis)].x);
        }
        auto jitter = [](const std::vector<float>& v) { double s = 0; for (size_t i = 2; i < v.size(); ++i) s += std::abs(v[i] - 2 * v[i - 1] + v[i - 2]); return s / double(v.size() - 2); };
        const double jr = jitter(rawX), jo = jitter(outX);
        std::printf("video_mocap_estimate: live jitter raw %.2f px -> smoothed %.2f px\n", jr, jo);
        check(jo < 0.6 * jr, "live One Euro reduces jitter");
        const CaptureTrack rec = live.stopRecording();
        check(rec.frames.size() == 30 && std::abs(rec.frames.front().time) < 1e-4f && std::abs(rec.fps - 30.f) < 0.5f, "recording from its start");
        float recErr = 0;
        for (size_t i = 0; i < rec.frames.size(); ++i) recErr = std::max(recErr, std::abs(rec.frames[i].position[size_t(J::Pelvis)].x - rawX[i + 10]));
        check(recErr < 2.5f, "recording keeps the raw estimates");
    }
    std::filesystem::remove_all(dir);
    // The sidecar contract (tools/mocap/mediapipe_landmarks.py writes this shape): raw BlazePose 33 in world metres,
    // frames without a person carry no points.
    {
        std::string pts;
        for (int i = 0; i < 33; ++i) pts += std::string(i ? "," : "") + "[" + std::to_string(0.01 * i) + "," + std::to_string(-0.02 * i) + "," + std::to_string(0.003 * i) + ",0.9]";
        const std::string doc = R"({"format":"landmarks","set":"blazepose33","space":"world","fps":30.0,"image":[640,480],)"
                                R"("source":"mediapipe-pose-landmarker","frames":[{"t":0.0,"points":[)" + pts + R"(]},{"t":0.033333,"points":[]},)"
                                R"({"t":0.066667,"points":[)" + pts + "]}]}";
        const LandmarkImportResult r = parseLandmarkJson(doc);
        check(r.ok && r.detected == "landmarks" && r.track.frames.size() == 3 && r.track.space == CaptureSpace::World, "sidecar file imports");
        if (r.ok && r.track.frames.size() == 3) {
            check(r.track.frames[1].confidence[size_t(J::Pelvis)] == 0.f, "frame without a person stays absent");
            const float3 p = r.track.frames[0].position[size_t(J::LeftHip)];   // BlazePose 23, Y and Z flipped
            check(std::abs(p.x - 0.23f) < 1e-4f && std::abs(p.y - 0.46f) < 1e-4f && std::abs(p.z + 0.069f) < 1e-4f, "sidecar basis (Y, Z flipped)");
        }
    }

    std::printf("video_mocap_estimate: SimCC whole %.2f px, tracked %.2f px, rotated %.2f px; heatmap whole %.2f px, tracked %.2f px; MJPEG video %.2f px\n",
                double(simccFull), double(simccTracked), double(rotated), double(heatFull), double(heatTracked), double(videoErr));
    if (failures) { std::fprintf(stderr, "video_mocap_estimate: %d failure(s)\n", failures); return 1; }
    std::printf("video_mocap_estimate: OK\n");
    return 0;
}
