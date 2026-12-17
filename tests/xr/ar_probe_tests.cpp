// AIVERSE XR stage X8b: the AR device probe on a recorded session (tracking report, one anchor on the first plane
// the camera looks at, summary lines) and its report when there is no backend.
#include "engine/xr/ArNativeBackend.h"
#include "engine/xr/ArProbe.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <vector>

namespace ax = aiverse::xr;
#define CHECK(x) do { if (!(x)) { std::cerr << "AR probe failed line " << __LINE__ << ": " #x "\n"; std::abort(); } } while (false)
static bool has(const std::vector<std::string>& log, const std::string& s) {
    for (const auto& l : log) if (l.find(s) != std::string::npos) return true;
    return false;
}

int main() {
    // A phone looking 45° down at a 4 m floor 1.2 m below, then a wall appears.
    ax::ArRecorder rec;
    const float s = std::sin(-0.39269908f), c = std::cos(-0.39269908f);   // half of −45° about X
    ax::ArFrame f;
    f.time = 0; f.tracking = ax::ArTracking::Limited; f.camera = {{0, 0, 0}, {s, 0, 0, c}, true};
    rec.add(f);
    f.time = 0.5; f.tracking = ax::ArTracking::Tracking;
    ax::ArPlaneState floor;
    floor.id = 1; floor.pose = {{0, -1.2f, -1.0f}, {0, 0, 0, 1}, true}; floor.extentX = floor.extentZ = 4;
    floor.polygon = {{-2, 2}, {2, 2}, {2, -2}, {-2, -2}};
    f.planes = {floor};
    f.light.valid = true; f.light.intensity = 0.9f;
    rec.add(f);
    f.time = 3.0;
    ax::ArPlaneState wall = floor;
    wall.id = 2; wall.kind = ax::ArPlaneKind::Vertical; wall.pose = {{0, 0, -3}, {0.70710678f, 0, 0, 0.70710678f}, true};
    f.planes = {floor, wall};
    rec.add(f);

    std::vector<std::string> log;
    ax::ArProbe probe(ax::recordedAr(rec.json()), [&](const std::string& l) { log.push_back(l); });
    CHECK(probe.started());
    CHECK(has(log, "backend=recorded started"));
    for (int i = 0; i < 300; ++i) probe.frame(1.0 / 60.0);   // 5 s
    CHECK(has(log, "AR probe: tracking tracking"));
    CHECK(probe.anchor() != 0);
    CHECK(has(log, "on plane 1 at 1.70 m"));          // 1.2 m down at 45°: 1.2·√2
    CHECK(has(log, "planes=2 (h=1 v=1) seen=2 anchors=1 light=0.90"));
    CHECK(probe.planesSeen() == 2);
    const std::string sum = probe.summary();
    CHECK(sum.find("tracking=tracking") != std::string::npos && sum.find("camera=(0.00,0.00,0.00)") != std::string::npos);

    // No device backend on a desktop build: one line with the reason, then nothing.
    std::string why;
    auto none = ax::makeNativeArBackend(&why);
    std::vector<std::string> log2;
    ax::ArProbe empty(std::move(none), [&](const std::string& l) { log2.push_back(l); }, why);
    CHECK(!empty.started());
    empty.frame(1.0);
    CHECK(log2.size() == 1 && log2[0].find("AR probe: no backend: this build has no native AR backend") == 0);

    // A backend waiting for the camera permission: the probe retries once a second and reports each new reason.
    auto waiting = std::make_unique<ax::ArBackend>();
    waiting->label = "waiting";
    waiting->startError = "waiting for camera permission";
    auto* w = waiting.get();
    std::vector<std::string> log3;
    ax::ArProbe retry(std::move(waiting), [&](const std::string& l) { log3.push_back(l); });
    CHECK(!retry.started() && log3.size() == 1 && log3[0] == "AR probe: backend=waiting failed to start: waiting for camera permission");
    for (int i = 0; i < 90; ++i) retry.frame(1.0 / 60.0);
    CHECK(!retry.started() && log3.size() == 1);
    w->startError.clear();
    retry.frame(0.1);
    CHECK(!retry.started());
    for (int i = 0; i < 36; ++i) retry.frame(1.0 / 60.0);
    CHECK(retry.started());
    CHECK(log3.size() >= 2 && log3[1] == "AR probe: backend=waiting started");   // the repeated reason is not logged twice

    // X8f: fov and depth in the summary (a recorded session with fov, a backend with a depth map).
    ax::ArRecorder rec2;
    f.time = 0;
    f.fov = {-0.5f, 0.5f, -0.75f, 0.75f, true};
    rec2.add(f);
    auto depthBackend = ax::recordedAr(rec2.json());
    auto& depth = depthBackend->depth.emplace();
    depth.width = depth.height = 2;
    depth.metres = {0, 1.25f, 0.8f, 3.0f};
    std::vector<std::string> log4;
    ax::ArProbe withDepth(std::move(depthBackend), [&](const std::string& l) { log4.push_back(l); });
    CHECK(withDepth.started());
    withDepth.frame(0.1);
    const std::string sum4 = withDepth.summary();
    CHECK(sum4.find("fov=(-0.50,0.50,-0.75,0.75)") != std::string::npos);
    CHECK(sum4.find("depth=2x2 known=75% nearest=0.80 m") != std::string::npos);
    CHECK(probe.summary().find("depth=none") != std::string::npos);

    std::cout << "AR probe passed\n";
    return 0;
}
