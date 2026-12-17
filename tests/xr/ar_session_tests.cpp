#include "../PresentationAccess.h"
// AIVERSE XR stage X7: phone AR core — record a synthetic session (floor grows, a wall appears, a plane is merged
// away), play it back through ArRecording, check change reports, plane filtering, hit tests against
// outlines, anchors (create on a hit, refine, survive plane removal, destroy), light estimate, the ECS mirror
// (plane/anchor entities, attached entities following their anchor) and the triangulation.
#include "engine/xr/ArSession.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>

namespace ax = aiverse::xr;
using aiverse::Entity;
#define CHECK(x) do { if (!(x)) { std::cerr << "AR session failed line " << __LINE__ << ": " #x "\n"; std::abort(); } } while (false)
static bool near(double a, double b, double eps = 1e-3) { return std::abs(a - b) <= eps; }
static bool has(const std::vector<std::uint64_t>& v, std::uint64_t id) { return std::find(v.begin(), v.end(), id) != v.end(); }

static ax::ArPlaneState floorPlane(float size) {
    ax::ArPlaneState p;
    p.id = 1;
    p.kind = ax::ArPlaneKind::HorizontalUp;
    p.pose = {{0, -1.2f, -1.0f}, {0, 0, 0, 1}, true};
    p.extentX = p.extentZ = size;
    const float h = size * 0.5f;
    p.polygon = {{-h, h}, {h, h}, {h, -h}, {-h, -h}};  // counter-clockwise seen from +Y
    return p;
}

int main() {
    // ---- Record ----
    ax::ArRecorder rec;
    {
        ax::ArFrame f;
        f.time = 0; f.tracking = ax::ArTracking::Limited; f.camera = {{0, 0, 0}, {0, 0, 0, 1}, true};
        rec.add(f);
        f.time = 0.5; f.tracking = ax::ArTracking::Tracking;
        f.planes = {floorPlane(1.0f)};
        f.light.valid = true; f.light.intensity = 0.8f; f.light.colour[0] = 1.1f;
        rec.add(f);
        f.time = 1.0;
        f.planes = {floorPlane(2.0f)};
        ax::ArPlaneState wall;  // vertical: local +Y (normal) rotated to +Z, facing the camera at the origin
        wall.id = 2; wall.kind = ax::ArPlaneKind::Vertical;
        wall.pose = {{0, 0, -3}, {0.70710678f, 0, 0, 0.70710678f}, true};
        wall.extentX = 2; wall.extentZ = 2;
        f.planes.push_back(wall);
        ax::ArPlaneState small = floorPlane(0.3f); small.id = 3; small.pose.position.x = 0.5f;
        f.planes.push_back(small);
        rec.add(f);
        f.time = 1.5;
        f.planes[2].subsumedBy = 1;
        rec.add(f);
        f.time = 2.0;
        f.planes = {f.planes[1]};  // floor lost, wall stays, small merged away
        rec.add(f);
    }
    CHECK(rec.size() == 5);
    const std::string json = rec.json();
    CHECK(json.find("aiverse-ar-recording") != std::string::npos);

    // ---- Play back ----
    auto backend = ax::recordedAr(json);
    CHECK(backend->recording->frameCount() == 5 && near(backend->recording->length(), 2.0));
    ax::ArSession session(std::move(backend));
    CHECK(session.start());
    aiverse::World world;
    ax::ArSceneSync sync;

    auto ch = session.update(0.1);
    CHECK(ch.trackingChanged && session.tracking() == ax::ArTracking::Limited && session.planes().empty());
    sync.apply(world, session, ch);
    ch = session.update(0.6);
    CHECK(ch.planesAdded == std::vector<std::uint64_t>{1} && session.light().valid && near(session.light().intensity, 0.8));
    sync.apply(world, session, ch);
    const Entity floorE = sync.planeEntity(1);
    CHECK(world.alive(floorE) && world.get<ax::ArPlane>(floorE).extentX == 1.0f);
    CHECK(near(world.get<aiverse::Transform>(floorE).pos.y.toDouble(), -1.2, 1e-4));
    CHECK(session.update(0.7).empty());  // same frame again: nothing changed

    // Hit test straight down over the floor centre.
    auto hits = session.hitTest({0, 0, -1}, {0, -1, 0});
    CHECK(hits.size() == 1 && hits[0].plane == 1 && near(hits[0].distance, 1.2) && near(hits[0].pose.position.y, -1.2));
    CHECK(session.hitTest({1.0f, 0, -1}, {0, -1, 0}).empty());     // outside the 1 m outline
    CHECK(session.hitTest({0, -2, -1}, {0, 1, 0}).empty());       // from below: horizontal planes are one-sided

    // Anchor on the floor hit, and an entity attached to it 10 cm above, turned a quarter.
    const auto anchorId = session.createAnchor(hits[0]);
    CHECK(anchorId != 0 && session.anchor(anchorId) && session.anchor(anchorId)->plane == 1);
    const Entity cube = world.create();
    world.add<ax::ArAttached>(cube) = {anchorId, {0, 0.1f, 0}, 0.25f};

    ch = session.update(1.1);
    CHECK(has(ch.planesUpdated, 1) && has(ch.planesAdded, 2) && has(ch.planesAdded, 3) && ch.anchorsRemoved.empty());
    aiverse::WorldAccessAudit audit;
    world.setAccessAudit(&audit);
    sync.apply(world, session, ch);
    world.setAccessAudit(nullptr);
    CHECK(exactPresentationAccess(ax::arSceneSyncAccess(), audit));
    CHECK(world.get<ax::ArPlane>(floorE).extentX == 2.0f && world.alive(sync.planeEntity(2)) && world.alive(sync.anchorEntity(anchorId)));
    const auto& ct = world.get<aiverse::Transform>(cube);
    CHECK(near(ct.pos.y.toDouble(), -1.1, 1e-4) && near(ct.pos.z.toDouble(), -1.0, 1e-4) && ct.yaw == aiverse::Real::fromRatio(1, 4));
    // Now 1.0 m off-centre hits the 2 m floor; the wall answers a forward ray from either side.
    CHECK(session.hitTest({0.9f, 0, -1}, {0, -1, 0}).size() == 1);
    hits = session.hitTest({0, 0, 0}, {0, 0, -1});
    CHECK(hits.size() == 1 && hits[0].plane == 2 && near(hits[0].distance, 3));
    CHECK(session.hitTest({0, 0, -6}, {0, 0, 1}).size() == 1);
    // The small floor patch overlaps the floor: nearest first.
    hits = session.hitTest({0.5f, 0, -1}, {0, -1, 0});
    CHECK(hits.size() == 2);

    // Subsumed planes stop answering hit tests.
    ch = session.update(1.6);
    CHECK(has(ch.planesUpdated, 3));
    sync.apply(world, session, ch);
    CHECK(session.hitTest({0.5f, 0, -1}, {0, -1, 0}).size() == 1);

    // Floor and patch removed; the anchor (and its entity) stays like on ARCore/ARKit.
    ch = session.update(2.5);
    CHECK(has(ch.planesRemoved, 1) && has(ch.planesRemoved, 3) && ch.anchorsRemoved.empty());
    sync.apply(world, session, ch);
    CHECK(!world.alive(floorE) && sync.planeEntity(1) == aiverse::kNullEntity && world.alive(sync.anchorEntity(anchorId)));
    CHECK(session.hitTest({0, 0, -1}, {0, -1, 0}).empty());

    // Destroying the anchor removes it on the next frame report.
    const Entity anchorE = sync.anchorEntity(anchorId);
    session.destroyAnchor(anchorId);
    ch = session.update(2.6);
    CHECK(!session.anchor(anchorId) && has(ch.anchorsRemoved, anchorId));
    sync.apply(world, session, ch);
    CHECK(!world.alive(anchorE) && sync.anchorEntity(anchorId) == aiverse::kNullEntity);

    // Plane filtering by config.
    ax::ArSession horizontalOnly(ax::recordedAr(json));
    ax::ArSessionConfig cfg; cfg.planesVertical = false;
    CHECK(horizontalOnly.start(cfg));
    horizontalOnly.update(1.2);
    CHECK(horizontalOnly.planes().size() == 2 && !horizontalOnly.plane(2));

    // Looping playback and foreign data.
    ax::ArSession looping(ax::recordedAr(json, true));
    CHECK(looping.start());
    looping.update(2.6);  // 2.6 mod 2.0 = 0.6
    CHECK(looping.planes().size() == 1 && looping.plane(1));
    ax::ArSession foreign(ax::recordedAr("{\"format\":\"other\"}"));
    CHECK(!foreign.start());

    // Recording round trip keeps planes, outline and light.
    const auto round = ax::arFrameFromJson(ax::arFrameToJson(ax::arFrameFromJson(aiverse::Json::parse(json)["frames"][2])));
    CHECK(round.planes.size() == 3 && round.planes[0].polygon.size() == 4 && near(round.planes[0].polygon[1].x, 1.0) && round.light.valid);

    // Triangulation: fan over the outline, extent quad without one.
    const auto tri = ax::arTriangulatePlane(floorPlane(1.0f));
    CHECK(tri == (std::vector<std::uint32_t>{0, 1, 2, 0, 2, 3}));
    ax::ArPlaneState bare; bare.extentX = 1; bare.extentZ = 1;
    CHECK(ax::arTriangulatePlane(bare).size() == 6 && ax::arPlaneContains(bare, {0.4f, -0.4f}) && !ax::arPlaneContains(bare, {0.6f, 0}));
    std::cout << "AR session: record, playback, changes, filtering, hit tests, anchors, light, ECS mirror, attached entities, triangulation passed\n";
    return 0;
}
