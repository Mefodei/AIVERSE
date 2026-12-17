#include "engine/fluid/LiquaLatticeEcs.h"
#include "tests/AlwaysCheck.h"
#include <cmath>
#include <chrono>
#include <cstdio>
#include <memory>

using namespace aiverse;
using namespace aiverse::fluid;

template<class S>
static S mass(const BasicLiquaLattice<S>& g) {
    S total{};
    for (size_t i = 0; i < g.cells.size(); ++i)
        if (!g.solid[i]) total += latticeMoments(g.cells[i]).density;
    return total;
}

template<class S>
static void reference() {
    BasicLiquaLattice<S> g;
    std::vector<LatticeCell<S>> work;
    AIVERSE_TEST_CHECK(!latticeInit(g, {7, 0, 4}));
    AIVERSE_TEST_CHECK(!latticeInit(g, {65536, 65536, 1}));
    AIVERSE_TEST_CHECK(!latticeInit(g, {1,1,1}, S{}));
    AIVERSE_TEST_CHECK(!latticeStep(g,work));
    AIVERSE_TEST_CHECK(latticeInit(g,{9,7,3},S::fromRatio(4,5)));
    AIVERSE_TEST_CHECK(!latticeStep(g,g.cells));
    for (unsigned i = 4; i < g.cells.size(); i += 9) g.solid[i] = 1; // partition at x=4
    AIVERSE_TEST_CHECK(!latticeSeed(g,4,S::fromInt(1)));
    AIVERSE_TEST_CHECK(!latticeSeed(g,0,S::fromInt(1),{S::fromInt(1),{}, {}}));
    const auto rest = g.cells;
    AIVERSE_TEST_CHECK(latticeStep(g,work));
    constexpr bool exact = std::is_same_v<S,Fixed>;
    if constexpr (exact) AIVERSE_TEST_CHECK(g.cells == rest);
    const auto high = S::fromRatio(11,10);
    AIVERSE_TEST_CHECK(latticeSeed(g,93,high,{S::fromRatio(1,20),{}, {}}));
    AIVERSE_TEST_CHECK(!latticeSeedSmoke(g,4,S::fromInt(1)) && !latticeSeedSmoke(g,93,S::fromInt(2)));
    AIVERSE_TEST_CHECK(latticeSeedSmoke(g,92,S::fromInt(1)));
    AIVERSE_TEST_CHECK(!latticeStep(g,work,&g.smoke));
    const S initial = mass(g);
    AIVERSE_TEST_CHECK(latticeStep(g,work));
    AIVERSE_TEST_CHECK(latticeMoments(g.cells[93]).momentum.x < S{}); // reflected by the partition
    for (int tick = 0; tick < 96; ++tick) {
        AIVERSE_TEST_CHECK(latticeStep(g,work));
        S smoke{};
        for (size_t j=0; j<g.smoke.size(); ++j) {
            AIVERSE_TEST_CHECK(g.smoke[j]>=S{} && (j%9<4 || g.smoke[j]==S{}));
            smoke += g.smoke[j];
        }
        AIVERSE_TEST_CHECK(g.smoke[93]>S{} && std::abs(smoke.toDouble()-1.0)<1e-10);
        const auto diff = mass(g)-initial;
        if constexpr (exact) AIVERSE_TEST_CHECK(diff == S{});
        else AIVERSE_TEST_CHECK(std::abs(diff.toDouble()) < 1e-10);
        for (size_t i = 0; i < g.cells.size(); ++i) {
            for (S f : g.cells[i]) AIVERSE_TEST_CHECK(f >= S{});
            if (i%9 < 4) continue;
            const auto m = latticeMoments(g.cells[i]);
            AIVERSE_TEST_CHECK(std::abs(m.density.toDouble()-1.0) < 1e-10);
            AIVERSE_TEST_CHECK(m.momentum.lengthSq().toDouble() < 1e-12);
        }
    }
    std::printf("D3Q19 %s: 97 steps, mass %.12f -> %.12f, partition sealed\n",
                exact ? "Fixed" : "FloatReal", initial.toDouble(), mass(g).toDouble());
}

struct Host final {
    Entity id;
    std::string name() const { return "lattice"; }
    void setup(Simulation& s, const Json&, const Json&) {
        installLattice(s, [](const LiquaLattice&, auto& out) {
            out.clear();
            return false; // no device available
        });
        LiquaLattice g;
        AIVERSE_TEST_CHECK(latticeInit(g,{5,3,2}));
        g.solid[1] = 1;
        AIVERSE_TEST_CHECK(latticeSeed(g,3,Real::fromRatio(12,10)));
        AIVERSE_TEST_CHECK(latticeSeedSmoke(g,3,Real::fromInt(1)));
        id = s.world().create();
        s.world().add<LiquaLattice>(id,std::move(g));
        s.world().create(); // missing component
    }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    bool serializeState(Simulation&, Archive& a) { return a.ok(); }
};

template<class S> static void largeSmokeBox() {
    BasicLiquaLattice<S> g;
    std::vector<LatticeCell<S>> cells;
    std::vector<S> smoke;
    AIVERSE_TEST_CHECK(latticeInit(g,{32,16,16}));
    for (size_t i=16;i<g.cells.size();i+=32) g.solid[i]=1;
    const auto source = 15+32*(8+16*8);
    AIVERSE_TEST_CHECK(latticeSeed(g,source,S::fromInt(1),{S::fromRatio(1,20),{}, {}}));
    AIVERSE_TEST_CHECK(latticeSeedSmoke(g,source,S::fromInt(1)));
    const auto initial = mass(g);
    AIVERSE_TEST_CHECK(latticeStep(g,cells,&smoke));
    const auto start = std::chrono::steady_clock::now();
    for (int i=0;i<8;++i) AIVERSE_TEST_CHECK(latticeStep(g,cells,&smoke));
    const double ms = std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()/8;
    S tracer{};
    for (size_t i=0;i<g.smoke.size();++i) {
        AIVERSE_TEST_CHECK(g.smoke[i]>=S{} && (i%32<16 || g.smoke[i]==S{}));
        tracer+=g.smoke[i];
    }
    const double eps = std::is_same_v<S,Fixed> ? 0.0 : 1e-8;
    AIVERSE_TEST_CHECK(std::abs(tracer.toDouble()-1)<=eps && std::abs((mass(g)-initial).toDouble())<=eps);
    const auto bytes = (cells.size()+g.cells.size())*sizeof(LatticeCell<S>) +
                       (smoke.size()+g.smoke.size())*sizeof(S) + g.solid.size()*sizeof(uint32_t);
    std::printf("LIQUA smoke %s: 8192 cells, %zu payload bytes, %.4f ms/step (8), sealed\n",
                std::is_same_v<S,Fixed> ? "fixed" : "float",bytes,ms);
}

int main() {
    largeSmokeBox<Fixed>();
    largeSmokeBox<FloatReal>();
    reference<Fixed>();
    reference<FloatReal>();
    Simulation a(SimConfig{}, std::make_unique<Host>()), b(SimConfig{}, std::make_unique<Host>());
    for (auto* s : {&a,&b}) {
        s->setup(Json::object(),Json::object());
        s->setAccessAudit(true);
    }
    const auto id = a.module().as<Host>().id;
    const auto old = a.world().get<LiquaLattice>(id).cells;
    a.step();
    AIVERSE_TEST_CHECK(a.world().get<LiquaLattice>(id).cells != old);
    SimSnapshot snap;
    a.saveState(snap);
    const auto bytes = a.serialize();
    AIVERSE_TEST_CHECK(b.deserialize(bytes));
    AIVERSE_TEST_CHECK(a.checksum() == b.checksum());
    for (int t = 0; t < 12; ++t) {
        a.step(); b.step();
        AIVERSE_TEST_CHECK(a.checksum() == b.checksum());
    }
    a.loadState(snap);
    for (int t = 0; t < 12; ++t) a.step();
    AIVERSE_TEST_CHECK(a.checksum() == b.checksum());
    AIVERSE_TEST_CHECK(a.accessViolations().empty() && b.accessViolations().empty());
    std::string corrupt;
    Archive write(&corrupt);
    auto grid = a.world().get<LiquaLattice>(id);
    AIVERSE_TEST_CHECK(!grid.smoke.empty());
    std::string legacy;
    Archive writer(&legacy);
    ioLatticeV1(writer,grid);
    auto migrated = grid;
    Archive load(legacy);
    ioLatticeV1(load,migrated);
    AIVERSE_TEST_CHECK(load.ok() && migrated.smoke.empty() && migrated.cells == grid.cells);
    write(grid);
    AIVERSE_TEST_CHECK(write.ok());
    corrupt.pop_back();
    Archive read(corrupt);
    read(grid);
    AIVERSE_TEST_CHECK(!read.ok());
    std::puts("liqua lattice ECS: smoke conservation, sealed wall, migration, access audit, save/load, rollback, truncation PASS");
}
