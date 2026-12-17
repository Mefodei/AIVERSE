// SHATTER D6: shard geometry (exact convex pieces of runtime splits, interior faces, UVs, debris poses).
#include "engine/destruction/Shards.h"
#include "tests/AlwaysCheck.h"
#include <iostream>
#include <memory>

using namespace aiverse;
namespace ds = aiverse::destruction;

static bool near(double a, double b, double eps) { return std::abs(a - b) <= eps; }

static void geometry() {
    // A box cut by Voronoi cells: volumes add up, every cell has interior faces, the exterior area is the box's.
    const auto box = ds::boxShape(ds::ShardVec{0, 0, 0}, ds::ShardVec{2, 1, 0.5});
    AIVERSE_TEST_CHECK(near(ds::shapeVolume(box), 1.0, 1e-12));
    std::vector<ds::ShardVec> sites;
    std::uint64_t s = 7;
    for (int i = 0; i < 12; ++i) {
        const auto a = ds::splitMix(s), b = ds::splitMix(s), c = ds::splitMix(s);
        sites.push_back({double(a % 2000) / 1000, double(b % 1000) / 1000, double(c % 500) / 1000});
    }
    sites.push_back(sites[3]);  // duplicate: the lower index owns the cell
    const auto cells = ds::voronoiShards(box, sites);
    AIVERSE_TEST_CHECK(cells.size() == sites.size() && !cells.back().valid());
    double volume = 0, outside = 0;
    for (const auto& c : cells) {
        if (!c.valid()) continue;
        volume += ds::shapeVolume(c);
        bool inner = false;
        for (const auto& f : c.faces) inner = inner || f.interior;
        AIVERSE_TEST_CHECK(inner);
        const auto m = ds::shardMesh(c, 0.5);
        AIVERSE_TEST_CHECK(!m.interior.empty() && m.positions.size() / 3 == m.uvs.size() / 2 && m.normals.size() == m.positions.size());
        for (std::size_t t = 0; t + 2 < m.exterior.size(); t += 3) {
            auto P = [&](std::uint32_t k) { return ds::ShardVec{m.positions[k * 3], m.positions[k * 3 + 1], m.positions[k * 3 + 2]}; };
            const auto a = P(m.exterior[t]), b = P(m.exterior[t + 1]), c3 = P(m.exterior[t + 2]);
            const auto n = ds::shard_detail::cross(ds::shard_detail::sub(b, a), ds::shard_detail::sub(c3, a));
            outside += ds::shard_detail::length(n) / 2;
            const ds::ShardVec fn{m.normals[m.exterior[t] * 3], m.normals[m.exterior[t] * 3 + 1], m.normals[m.exterior[t] * 3 + 2]};
            AIVERSE_TEST_CHECK(ds::shard_detail::dot(n, fn) >= -1e-9);  // counter-clockwise seen from outside
        }
    }
    AIVERSE_TEST_CHECK(near(volume, 1.0, 1e-6));
    AIVERSE_TEST_CHECK(near(outside, 2 * (2 * 1 + 2 * 0.5 + 1 * 0.5), 1e-4));
    // A convex mesh (a tetrahedron) gives back its own planes.
    const std::vector<float> pos{0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1};
    const std::vector<std::uint32_t> idx{0, 2, 1, 0, 1, 3, 0, 3, 2, 1, 2, 3};
    const auto tet = ds::shapeFromMesh(pos, idx);
    AIVERSE_TEST_CHECK(tet.faces.size() == 4 && near(ds::shapeVolume(tet), 1.0 / 6, 1e-9));
}

namespace {
struct Host final {
    Entity owner = kNullEntity, column = kNullEntity, base = kNullEntity;
    std::string name() const { return "destruction-shards-host"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        ds::install(sim);
        auto& w = sim.world();
        owner = ds::createDestructible(w);
        ds::RuntimeFracture f;
        f.pieces = 10;
        f.grid = 12;
        f.maxLevel = 1;
        w.add<ds::RuntimeFracture>(owner, f);
        auto b = [](int x0, int y0, int x1, int y1) {
            return world::Bounds{{Real::fromInt(x0), Real::fromInt(y0), Real{}}, {Real::fromInt(x1), Real::fromInt(y1), Real::fromInt(1)}};
        };
        base = ds::addChunk(w, owner, {kNullEntity, 1000, 0, true, b(0, 0, 2, 1), 1});
        column = ds::addChunk(w, owner, {kNullEntity, 50, 0, false, b(0, 1, 2, 3), 1});
        ds::addBond(w, base, column, 1000);
    }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    bool serializeState(Simulation&, Archive& ar) { return ar.ok(); }
};
}  // namespace

static void inWorld() {
    auto sim = std::make_unique<Simulation>(SimConfig{1, 20, 0, false}, std::make_unique<Host>());
    sim->setup(Json::object(), Json::object());
    auto& h = sim->module().as<Host>();
    auto& w = sim->world();
    AIVERSE_TEST_CHECK(ds::applyDamage(w, {1, h.column, 100}));
    sim->step();
    AIVERSE_TEST_CHECK(w.has<ds::SplitRecord>(h.column));
    ds::ShardShapes shapes;
    std::vector<Entity> pieces;
    w.eachExistingConst<ds::SplitPiece>([&](Entity e, const ds::SplitPiece& p) {
        if (p.parent == h.column) pieces.push_back(e);
    });
    AIVERSE_TEST_CHECK(pieces.size() >= 2);
    double volume = 0;
    for (const Entity e : pieces) {
        const auto& s = shapes.shape(w, e);
        AIVERSE_TEST_CHECK(s.valid());
        volume += ds::shapeVolume(s);
        // The exact piece lies inside its sampled box grown by one sample (the box is the cells' sample bounds).
        const auto box = w.tryGetConst<ds::Chunk>(e)->box;
        const double cell = 2.0 / 12;
        for (const auto& f : s.faces)
            for (const auto& p : f.loop)
                AIVERSE_TEST_CHECK(p[0] >= box.min.x.toDouble() - cell && p[0] <= box.max.x.toDouble() + cell &&
                                   p[1] >= box.min.y.toDouble() - cell && p[1] <= box.max.y.toDouble() + cell);
    }
    AIVERSE_TEST_CHECK(near(volume, 4.0, 1e-6));  // the cells tile the 2 x 2 x 1 column
    // Not debris: identity pose.
    const auto pose = ds::chunkPose(w, pieces[0]);
    AIVERSE_TEST_CHECK(pose.apply({1, 2, 3}) == (ds::ShardVec{1, 2, 3}));
}

int main() {
    geometry();
    inWorld();
    std::cout << "PASS SHATTER D6: convex shards of runtime splits, interior faces, UVs, mesh planes, poses\n";
    return 0;
}
