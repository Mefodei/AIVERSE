#include "engine/view/game/GameView.h"
#include "engine/game/GameCore.h"
#include "tests/AlwaysCheck.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <unordered_map>

using namespace aiverse;

namespace {
struct NativeBodies {
    using Body = game::NativeModule::Body;
    static void setup(game::GameCore&, Simulation&, game::NativeState&, const Json&) {}
    static void sceneBodies(game::GameCore&, Simulation&, const game::NativeState&, std::vector<Body>& bodies) {
        for (int x : {3, 5}) {
            Body b;
            b.pos.x = Real::fromInt(x);
            bodies.push_back(b);
        }
    }
};

void sequentialAppend() {
    struct Value {
        int n;
        explicit Value(int v) : n(v) {}
        Value(const Value& other) : n(other.n) {
            if (n < 0) throw std::runtime_error("throwing copy");
        }
        Value& operator=(const Value&) = default;
    };
    Pool<Value> pool;
    const Entity first{0, 7}, next{1, 21};
    pool.appendSequential(first, Value(42));
    const auto rejects = [&](Entity e) {
        try { pool.appendSequential(e, Value(41)); }
        catch (const std::logic_error&) { return true; }
        return false;
    };
    AIVERSE_TEST_CHECK(rejects(first) && rejects(kNullEntity) && rejects(Entity{2, 0}));
    pool.setPaged(true);
    AIVERSE_TEST_CHECK(rejects(next));
    pool.setPaged(false);
    bool threw = false;
    try { pool.appendSequential(next, Value(-1)); }
    catch (const std::runtime_error&) { threw = true; }
    AIVERSE_TEST_CHECK(threw && pool.size() == 1 && pool.hasEntity(first) && !pool.hasEntity(next));
    pool.appendSequential(next, pool.dataAt(0));
    AIVERSE_TEST_CHECK(pool.hasEntity(next) && pool.get(1).n == 42);
    pool.remove(first.index);
    AIVERSE_TEST_CHECK(rejects(next) && pool.hasEntity(next) && !pool.hasEntity(first));
    pool.clear();
    pool.appendSequential(first, Value(7));
    AIVERSE_TEST_CHECK(pool.hasEntity(first) && pool.size() == 1 && pool.get(0).n == 7);
}

void presentationEntities() {
    std::vector<game::NativeDefinition> defs{{"bodies", 1, []() -> std::unique_ptr<game::NativeModule> {
        return game::NativeModule::bind<NativeBodies>();
    }}};
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>(std::move(defs)));
    sim.setup(Json::parse(R"({"types":{"pawn":{"move":{"speed":1}}},"nativeModules":[{"id":"bodies"}],
        "victory":{"mode":"survive","seconds":600}})"),
        Json::parse(R"({"size":[8,8],"players":[{},{}],"entities":[{"type":"pawn","owner":1,"pos":[1,1]}]})"));
    const auto source = sim.world().pool<game::Unit>().entityAt(0);
    const auto saved = sim.serialize();
    const auto checksum = sim.checksum();
    game::GameScene scene;
    game::sceneFromSim(sim, scene, 0.5f, 0);
    auto& rows = scene.objects;
    AIVERSE_TEST_CHECK(rows.size() == 3 && rows[0].entity == source);
    AIVERSE_TEST_CHECK(!rows[1].entity.valid() && !rows[2].entity.valid());
    AIVERSE_TEST_CHECK(rows[1].pos.x == 3 && rows[2].pos.x == 5);
    const auto old = rows.entityAt(1);
    game::sceneFromSim(sim, scene, 0.5f, 0);
    AIVERSE_TEST_CHECK(rows.size() == 3 && rows.entityAt(1).index == old.index);
    AIVERSE_TEST_CHECK(rows.entityAt(1).gen != old.gen && !rows.find(old));
    AIVERSE_TEST_CHECK(rows[0].entity == source && scene.visibleObject(source) == &rows[0]);
    AIVERSE_TEST_CHECK(!saved.empty() && sim.serialize() == saved && sim.checksum() == checksum);

    game::SceneObject preview;
    preview.persistentKey = 17;
    preview.heldWeapon = "preview weapon with a non-inline name";
    rows.push_back(preview);
    rows.push_back(preview);
    rows.push_back(rows[0]);
    game::SceneObject remembered;
    remembered.remembered = true;
    remembered.entity = Entity{source.index, source.gen + 1};
    rows.push_back(std::move(remembered));
    AIVERSE_TEST_CHECK(!rows[3].entity.valid() && rows[4].persistentKey == 17);
    AIVERSE_TEST_CHECK(rows[5].entity == source && rows[6].entity.gen == source.gen + 1);
    AIVERSE_TEST_CHECK(!rows.find(kNullEntity));
    size_t i = 0;
    for (auto& row : rows) {
        const auto local = rows.entityAt(i);
        AIVERSE_TEST_CHECK(local.valid() && local.index == i && rows.find(local) == &row);
        AIVERSE_TEST_CHECK(&rows.values()[i] == &row && &row == &rows[i]);
        ++i;
    }
    AIVERSE_TEST_CHECK(i == 7);
    using Events = game::EventObjects;
    const Events first(rows, Events::Duplicate::First), last(rows, Events::Duplicate::Last);
    AIVERSE_TEST_CHECK(first.find(source.packed()) == &rows[0] && last.find(source.packed()) == &rows[5]);
    AIVERSE_TEST_CHECK(first.find(rows[6].entity.packed()) == &rows[6]);
    const Entity handle = rows.entityAt(3);
    auto copy = scene;
    copy.objects[3].heldWeapon.clear();
    AIVERSE_TEST_CHECK(copy.objects.find(handle) == &copy.objects[3] && rows[3].heldWeapon == preview.heldWeapon);
    auto moved = std::move(copy);
    AIVERSE_TEST_CHECK(copy.objects.empty() && moved.objects.find(handle) == &moved.objects[3]);
    copy.objects = {preview, preview, preview, preview};
    AIVERSE_TEST_CHECK(!copy.objects.find(handle));
    copy = scene;
    moved = std::move(copy);
    AIVERSE_TEST_CHECK(moved.objects[3].heldWeapon == preview.heldWeapon && copy.objects.empty());
    moved.objects.clear();
    AIVERSE_TEST_CHECK(!moved.objects.find(handle) && rows.find(handle) == &rows[3]);
    std::puts("scene_history: native, preview, duplicate, generation, simulation isolation and snapshot checks passed");
}

void frameBenchmark() {
    constexpr uint32_t count = 8192;
    std::array<long long, 9> legacy{}, current{};
    const auto fill = [](auto& rows, uint32_t tick) {
        rows.clear();
        for (uint32_t i = 0; i < count; ++i) {
            game::SceneObject o;
            if (i % 5) o.entity = Entity{i, tick};
            o.pos.x = float(i + tick);
            rows.push_back(std::move(o));
        }
    };
    const auto run = [&](auto& rows, long long& us) {
        fill(rows, 0);
        const auto* address = &rows.front();
        uint64_t sum = 0;
        const auto start = std::chrono::steady_clock::now();
        for (uint32_t tick = 1; tick <= 64; ++tick) {
            fill(rows, tick);
            for (const auto& o : rows) sum += uint64_t(o.pos.x) + o.entity.gen;
            AIVERSE_TEST_CHECK(&rows.front() == address && rows.size() == count);
        }
        us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
        return sum;
    };
    for (size_t pair = 0; pair < legacy.size(); ++pair) {
        std::vector<game::SceneObject> vector;
        view::SceneComponents<game::SceneObject> components;
        uint64_t a = 0, b = 0;
        for (int pass = 0; pass < 2; ++pass) {
            if ((pair + pass) % 2) a = run(vector, legacy[pair]);
            else b = run(components, current[pair]);
        }
        AIVERSE_TEST_CHECK(a == b && b != 0);
    }
    std::sort(legacy.begin(), legacy.end());
    std::sort(current.begin(), current.end());
    std::printf("scene_objects 8192 rows x 64 refills, 9 pairs, median us vector=%lld components=%lld\n",
                legacy[4], current[4]);
}

void sparseLifetime() {
    Pool<view::SceneSample<int>> rows;
    Pool<view::SceneSample<view::VehicleBodyPose>> vehicles;
    uint64_t revision = 0;
    uint32_t frame = 0;
    const Entity e{7, 0}, replacement{7, 1};
    view::beginSceneHistory(1, revision, frame, rows, vehicles);
    const auto& first = view::sampleScene(rows, e, 8, 1, frame);
    AIVERSE_TEST_CHECK(first.prev == 8 && first.cur == 8);
    const auto& next = view::sampleScene(rows, e, 9, 2, frame);
    AIVERSE_TEST_CHECK(next.prev == 8 && next.cur == 9);
    const auto& again = view::sampleScene(rows, e, 11, 2, frame);
    AIVERSE_TEST_CHECK(again.prev == 8 && again.cur == 9);
    const auto& snapped = view::sampleScene(rows, e, 12, 3, frame, true);
    AIVERSE_TEST_CHECK(snapped.prev == 12 && snapped.cur == 12);
    const auto& reused = view::sampleScene(rows, replacement, 71, 3, frame);
    AIVERSE_TEST_CHECK(rows.size() == 1 && reused.prev == 71 && !rows.hasEntity(e));
    AIVERSE_TEST_CHECK(rows.hasEntity(replacement) && rows.entityAt(0) == replacement);
    view::VehicleBodyPose pose{};
    pose.pitch = 0.25f;
    view::sampleScene(vehicles, replacement, pose, 3, frame);
    pose.pitch = 0.75f;
    const auto& turn = view::sampleScene(vehicles, replacement, pose, 4, frame);
    AIVERSE_TEST_CHECK(turn.prev.pitch == 0.25f && turn.cur.pitch == 0.75f);
    frame = 255;
    view::beginSceneHistory(1, revision, frame, rows, vehicles);
    AIVERSE_TEST_CHECK(rows.size() == 1 && vehicles.size() == 1);
    view::sampleScene(rows, Entity{2, 1}, 22, 8, frame);
    view::sampleScene(rows, Entity{5, 1}, 55, 8, frame);
    frame = 511;
    view::beginSceneHistory(1, revision, frame, rows, vehicles);
    AIVERSE_TEST_CHECK(rows.size() == 2 && vehicles.size() == 0 && !rows.hasEntity(replacement));
    AIVERSE_TEST_CHECK(rows.get(2).cur == 22 && rows.get(5).cur == 55);
    view::sampleScene(vehicles, replacement, pose, 9, frame);
    view::beginSceneHistory(2, revision, frame, rows, vehicles);
    AIVERSE_TEST_CHECK(rows.size() == 0 && vehicles.size() == 0);
}

void sceneRollback(bool cow) {
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>());
    sim.setup(Json::parse(R"({"victory":{"mode":"survive","seconds":600},"types":{"pawn":{"move":{"speed":1}}}})"),
              Json::parse(R"({"size":[8,8],"players":[{},{}],"entities":[{"type":"pawn","owner":1,"pos":[1,1]}]})"));
    auto& w = sim.world();
    w.enableCowSnapshots(cow);
    const Entity e = w.pool<game::Unit>().entityAt(0);
    w.get<game::Unit>(e).facing = Vec3{1_fx, {}, {}};
    game::GameScene scene;
    const auto saved = sim.serialize();
    AIVERSE_TEST_CHECK(!saved.empty());
    const auto hash = sim.checksum();
    SimSnapshot snap;
    sim.saveState(snap);
    game::sceneFromSim(sim, scene, 0.5f, 0);
    AIVERSE_TEST_CHECK(scene.facingTracks.hasEntity(e) && scene.objects.front().entity == e);
    AIVERSE_TEST_CHECK(sim.checksum() == hash && sim.serialize() == saved);
    sim.step();
    w.get<Transform>(e).prevPos.x -= 1_fx;
    w.get<game::Unit>(e).facing = Vec3{1_fx, {}, 1_fx};
    game::sceneFromSim(sim, scene, 0.5f, 0);
    const auto facing = scene.objects.front().facing;
    AIVERSE_TEST_CHECK(std::abs(facing.x - 0.8944272f) < 1e-6f && std::abs(facing.z - 0.4472136f) < 1e-6f);
    sim.loadState(snap);
    game::sceneFromSim(sim, scene, 0.5f, 0);
    AIVERSE_TEST_CHECK(scene.facingTracks.get(e.index).prev.z == 0 && sim.checksum() == hash);
    w.get<game::Unit>(e).facing = Vec3{{}, {}, 1_fx};
    SimSnapshot fork;
    sim.saveState(fork);
    sim.loadState(fork);
    game::sceneFromSim(sim, scene, 0.5f, 0);
    AIVERSE_TEST_CHECK(scene.facingTracks.get(e.index).cur.z == 1);
    AIVERSE_TEST_CHECK(sim.deserialize(saved));
    game::sceneFromSim(sim, scene, 0.5f, 0);
    AIVERSE_TEST_CHECK(scene.objects.front().facing.x == 1 && scene.facingTracks.get(e.index).cur.z == 0 && sim.serialize() == saved);
}

// Compare the former map and the ECS pool in the same process, with identical input.
void benchmark() {
    constexpr uint32_t n = 8192;
    std::array<long long, 9> oldTimes{}, newTimes{};
    using Sample = game::GameScene::FacingTrack;
    for (size_t pair = 0; pair < oldTimes.size(); ++pair) {
        uint64_t oldSum = 0, newSum = 0;
        for (int pass = 0; pass < 2; ++pass) {
            const bool pool = (pair + pass) % 2;
            std::unordered_map<uint64_t, Sample> legacy;
            Pool<Sample> rows;
            const auto start = std::chrono::steady_clock::now();
            for (uint32_t tick = 0; tick < 64; ++tick) {
                for (uint32_t i = 0; i < n; ++i) {
                    const Entity e{(i * 73 + tick) % n, 2};
                    const render::float3 f{float(tick), 0, float(e.index)};
                    if (pool) {
                        const auto& row = view::sampleScene(rows, e, f, tick, tick);
                        newSum += uint64_t(row.prev.x + row.cur.z);
                    } else {
                        auto [it, fresh] = legacy.try_emplace(e.packed());
                        auto& row = it->second;
                        if (fresh) row.prev = row.cur = f;
                        else if (row.tick != tick) { row.prev = row.cur; row.cur = f; }
                        row.tick = row.seen = tick;
                        oldSum += uint64_t(row.prev.x + row.cur.z);
                    }
                }
            }
            const auto elapsed = std::chrono::steady_clock::now() - start;
            (pool ? newTimes : oldTimes)[pair] = std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count();
        }
        AIVERSE_TEST_CHECK(oldSum == newSum && newSum != 0);
    }
    std::sort(oldTimes.begin(), oldTimes.end());
    std::sort(newTimes.begin(), newTimes.end());
    std::printf("scene_history 8192 entities x 64 ticks, 9 pairs, median us map=%lld pool=%lld\n", oldTimes[4], newTimes[4]);
}
} // namespace

int aiverseMain(int, char**) {
    sequentialAppend();
    presentationEntities();
    frameBenchmark();
    sparseLifetime();
    sceneRollback(false);
    sceneRollback(true);
    benchmark();
    std::puts("scene_history: generation, expiry, pose, deep/COW rollback and archive parity passed");
    return 0;
}
