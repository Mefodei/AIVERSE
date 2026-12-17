// LIQUA -> NEREID hand-over: a dam break runs into a NEREID lake that covers the far end of the container; the
// particles below the lake surface leave the solver, their volume is counted, nothing remains inside the lake and
// a save/load mid-run continues with identical checksums.
#include "tests/RuntimeAccess.h"
#include "engine/fluid/LiquaInstall.h"
#include "engine/fluid/LiquaFlood.h"
#include "engine/fluid/LiquaNereid.h"
#include "engine/world/nereid/NereidWaterSystems.h"
#include <cmath>
#include <chrono>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string>

using namespace aiverse;
using namespace aiverse::fluid;

static void check(bool ok, const std::string& why) { if (!ok) throw std::runtime_error(why); }

struct Host final {
    Entity volume, lake, link;
    std::string name() const { return "liqua-nereid-test"; }
    void setup(Simulation& s, const Json&, const Json&) {
        install(s);
        lib::nereid::registerNereidWaterPersistence(s);
        installNereidHandover(s);
        World& w = s.world();
        volume = w.create();
        LiquaVolume vol;
        LiquaParams p;
        p.boxHi = {Real::fromInt(1), Real::fromRatio(6, 10), Real::fromRatio(4, 10)};
        check(vol.solver.configure(p), "configure");
        vol.solver.fillBox({}, {Real::fromRatio(3, 10), Real::fromRatio(4, 10), Real::fromRatio(4, 10)});
        w.add<LiquaVolume>(volume, std::move(vol));
        lake = w.create();
        lib::nereid::WaterBodyComponent b;
        b.kind = lib::nereid::WaterKind::Lake;
        b.footprint = lib::nereid::WaterFootprint::Box;
        b.center = {Real::fromRatio(85, 100), Real{}, Real::fromRatio(2, 10)};
        b.halfExtents = {Real::fromRatio(15, 100), Real::fromRatio(3, 10)};
        b.surfaceY = Real::fromRatio(15, 100);
        b.bottomY = Real::fromInt(-1);
        w.add<lib::nereid::WaterBodyComponent>(lake, b);
        link = w.create();
        LiquaNereidLink l;
        l.volume = volume;
        l.water = lake;
        w.add<LiquaNereidLink>(link, l);
    }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    bool serializeState(Simulation&, Archive& a) { return a.ok(); }
};

static std::unique_ptr<Simulation> make() {
    auto s = std::make_unique<Simulation>(SimConfig{}, std::make_unique<Host>());
    s->setup(Json::object(), Json::object());
    return s;
}

namespace nw = aiverse::lib::nereid;
struct FloodHost final {
    Entity volume, lake, link;
    std::string name() const { return "liqua-flood-test"; }
    void setup(Simulation& s, const Json&, const Json&) {
        install(s);
        nw::registerNereidWaterPersistence(s);
        nw::registerNereidFloodPersistence(s);
        installLiquaFlood(s);
        nw::addNereidFloodRoutingSystem(s, "nereid.route", 50);
        auto& w = s.world();
        volume = w.create();
        LiquaVolume vol;
        LiquaParams p;
        p.gravity = {};
        p.boxHi = {Real::fromInt(1), Real::fromInt(1), Real::fromInt(1)};
        check(vol.solver.configure(p), "flood configure");
        for (int i = 0; i < 7; ++i)
            check(vol.solver.addParticle({Real::fromRatio(5 + (i % 3)*7,100), Real::fromRatio(1,10),
                                          Real::fromRatio(5 + (i / 3)*7,100)}), "seed flood");
        w.add<LiquaVolume>(volume, std::move(vol));
        lake = w.create();
        nw::WaterBodyComponent water;
        water.footprint = nw::WaterFootprint::Infinite;
        water.bottomY = Real::fromInt(-1);
        w.add<nw::WaterBodyComponent>(lake, water);
        nw::WaterFloodResource grid;
        grid.gridCm = 25;
        grid.cells = {{0,0,0}, {1,0,0}};
        grid.ports = {{0,0,nw::WaterFloodPortKind::Inflow,1,lake},
                      {1,0,nw::WaterFloodPortKind::Outflow,1}};
        w.setResource<nw::WaterFloodResource>(std::move(grid));
        link = w.create();
        LiquaFloodLink l;
        l.volume = volume;
        l.lipCm = 50;
        l.maxIntake = 3;
        w.add<LiquaFloodLink>(link,l);
    }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    bool serializeState(Simulation&, Archive& a) { return a.ok(); }
};

static void floodExchangeTest() {
    auto makeFlood = [] {
        auto sim = std::make_unique<Simulation>(SimConfig{}, std::make_unique<FloodHost>());
        sim->setup(Json::object(), Json::object());
        return sim;
    };
    auto sim = makeFlood();
    auto& host = sim->module().as<FloodHost>();
    auto& w = sim->world();
    auto balance = [&] {
        auto* grid = w.resourceConst<nw::WaterFloodResource>();
        uint64_t columns = grid->externalVolumeCm;
        for (auto& cell : grid->cells) columns += cell.volumeCm;
        return columns * 625000 + w.get<LiquaFloodLink>(host.link).carryMm3 +
               w.get<LiquaVolume>(host.volume).solver.size()*125000;
    };
    const auto initial = balance();
    sim->step();
    check(balance() == initial && w.get<LiquaFloodLink>(host.link).carryMm3 == 375000, "sub-column carry");
    auto copy = makeFlood();
    std::string err;
    check(copy->deserialize(sim->serialize(), &err), "flood readback");
    sim->step();
    copy->step();
    check(sim->checksum() == copy->checksum() && balance() == initial, "loaded intake checksum");
    check(w.resourceConst<nw::WaterFloodResource>()->cells[0].volumeCm == 1, "port received one cm");
    for (auto* state : {sim.get(),copy.get()}) {
        auto& link = state->world().get<LiquaFloodLink>(host.link);
        auto* field = state->world().resource<nw::WaterFloodResource>();
        field->cells[0].groundCm = 10;
        link.release = true;
        link.x = 1;
    }
    for (int i = 0; i < 8; ++i) {
        sim->step();
        copy->step();
        check(sim->checksum() == copy->checksum() && balance() == initial, "flood release conservation");
    }
    auto& solver = w.get<LiquaVolume>(host.volume).solver;
    check(solver.size() == 7, "all seven particles returned");
    auto& link = w.get<LiquaFloodLink>(host.link);
    auto& grid = *w.resource<nw::WaterFloodResource>();
    check(!exchangeLiquaFlood(solver,link,grid), "empty store emitted");
    link.x = -1;
    grid.externalVolumeCm = 1;
    check(!exchangeLiquaFlood(solver,link,grid) && grid.externalVolumeCm == 1, "unknown port spent water");
    std::puts("LIQUA flood PASS: transfer, routing, return, save and replay");
}

// Exercise the entire NEREID cell budget. A dam at x=64 blocks the
// front until the obstruction is lifted. Particle carry is counted too.
static void fullFloodGrid() {
    auto sim = std::make_unique<Simulation>(SimConfig{},std::make_unique<FloodHost>());
    sim->setup(Json::object(),Json::object());
    auto& host = sim->module().as<FloodHost>();
    auto& w = sim->world();
    auto& grid = *w.resource<nw::WaterFloodResource>();
    auto& link = w.get<LiquaFloodLink>(host.link);
    auto& solver = w.get<LiquaVolume>(host.volume).solver;
    grid.cells.clear();
    grid.ports.resize(1);
    for (int x=0;x<128;++x)
        for (int z=0;z<128;++z)
            grid.cells.push_back({x,z,0,x<64 ? 16u : 0u,x<64 ? host.lake : kNullEntity});
    nw::validateNereidFlood(grid);
    const auto balance = [&] {
        uint64_t columns = grid.externalVolumeCm;
        for (const auto& cell : grid.cells) columns+=cell.volumeCm;
        return columns*625000 + link.carryMm3 + solver.size()*125000;
    };
    const auto initial = balance();
    link.maxIntake=7;
    // A truncated GPU mask must take the exact CPU path.
    check(exchangeLiquaFlood(solver,link,grid,[](const auto&,auto,auto,auto& flags) {
        flags.assign(1,0); return true;
    })==7 && balance()==initial,"full grid intake");
    const auto closed = nw::stepNereidFlood(grid,0,50,{},[](Entity,int64_t x,int64_t,int32_t) {
        return x==64*25 ? 0u : 1000u;
    });
    check(!closed.movedCm && closed.suppliedCm==1 && balance()==initial,"closed flood barrier");
    const auto start = std::chrono::steady_clock::now();
    uint64_t moved=0;
    for (int tick=1;tick<=8;++tick) {
        const auto flow = nw::stepNereidFlood(grid,tick,50);
        check(flow.totalBeforeCm==flow.totalAfterCm,"routing ledger");
        moved+=flow.movedCm;
    }
    const double ms = std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()/8;
    check(moved && grid.cells[64*128].volumeCm && balance()==initial,"reopened flood barrier");
    std::printf("LIQUA flood: %zu cells, %llu column cm moved, %.4f ms/step (8), conserved\n",
                grid.cells.size(),static_cast<unsigned long long>(moved),ms);
}

int main() {
    try {
        fullFloodGrid();
        floodExchangeTest();
        auto sim = make();
        aiverse::runtime_test::traceAccess(*sim);
        auto& host = sim->module().as<Host>();
        World& w = sim->world();
        const size_t start = w.get<LiquaVolume>(host.volume).solver.size();
        for (int t = 0; t < 60; ++t) sim->step();
        aiverse::runtime_test::checkAccess(*sim, {"liqua.step", "liqua.nereid"});
        const auto& l = w.get<LiquaNereidLink>(host.link);
        const auto& vol = w.get<LiquaVolume>(host.volume);
        const auto& lakeBody = w.get<lib::nereid::WaterBodyComponent>(host.lake);
        check(l.handed > 0, "nothing handed over");
        check(vol.solver.size() + l.handed == start, "particle count does not balance");
        for (size_t i = 0; i < vol.solver.size(); ++i)
            check(!liquaInsideWater(lakeBody, vol.solver.worldPosition(i)), "particle left inside the lake");
        const double litres = l.handedVolume.toDouble() * 1000.0;
        std::printf("liqua->nereid: %u of %zu particles handed over after 60 ticks (%.2f L)\n", l.handed, start, litres);
        check(std::abs(litres - double(l.handed) * 0.125) < 0.01, "handed volume");

        const std::string save = sim->serialize();
        auto copy = make();
        std::string err;
        check(copy->deserialize(save, &err), "load: " + err);
        for (int t = 0; t < 20; ++t) {
            sim->step();
            copy->step();
            check(sim->checksum() == copy->checksum(), "checksum diverged after load at tick " + std::to_string(t));
        }
        check(w.get<LiquaNereidLink>(host.link).handed == copy->world().get<LiquaNereidLink>(host.link).handed, "handed count after load");
        std::printf("liqua->nereid PASS: hand-over, volume balance, save/load continuity (%u handed after 80 ticks)\n",
                    w.get<LiquaNereidLink>(host.link).handed);
        return 0;
    } catch (const std::exception& e) {
        std::printf("FAIL %s\n", e.what());
        return 1;
    }
}
