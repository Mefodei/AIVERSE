#include <aiverselib/mechanics/project/TimeBindings.h>
#include "tests/AlwaysCheck.h"
#include <iostream>

using namespace aiverse;
using namespace aiverse::lib::mechanics;
using namespace aiverse::lib::mechanics::authoring;

namespace {
struct Entities { Entity source, other, upper; };
struct Module {
    Entities& ids;
    bool enabled, defaults;
    std::string name() const { return "time-map"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        auto& world = sim.world();
        ids = {world.create(), world.create(), world.create()};
        const Spec foreign{"TimeTrial", "Other", "Foreign spec", {}};
        std::vector<Binding> bindings{{ids.other, &foreign, Json::object()},
                                      {ids.other, nullptr, Json::object()},
                                      {Entity{}, &timeSpecs[0], Json::object()}};
        const auto initial = sim.persistentSchemas().size();
        installTime(sim, bindings);
        AIVERSE_TEST_CHECK(sim.persistentSchemas().size() == initial);
        if (!enabled) return;
        const char* configs[] = {
            R"({"player":1,"maxDoubles":1})",
            R"({"historyTicks":2,"health":125,"armor":5})",
            R"({"maxDepthM":8,"maxScalePercent":200,"keepDensity":0})",
            R"({"halfWidthCm":125,"halfHeightCm":210,"exitOffsetM":12,"open":1})"
        };
        for (size_t i = 0; i < std::size(timeSpecs); ++i) {
            bindings.push_back({ids.source, &timeSpecs[i], defaults ? Json::object() : Json::parse(configs[i])});
            Json low = Json::object(), high = Json::object();
            for (const Field& field : timeSpecs[i].fields) {
                AIVERSE_TEST_CHECK(field.low <= field.initial && field.initial <= field.high);
                low.member(field.key) = Json::number(int64_t(field.low));
                high.member(field.key) = Json::number(int64_t(field.high));
            }
            bindings.push_back({ids.other, &timeSpecs[i], low});
            bindings.push_back({ids.upper, &timeSpecs[i], high});
        }
        // The same owner may be installed by more than one project batch.
        const std::span<const Binding> batch(bindings);
        installTime(sim, batch.first(5));
        AIVERSE_TEST_CHECK(sim.persistentSchemas().size() == initial+3);
        installTime(sim, batch.subspan(5));
        installTime(sim, bindings);
        AIVERSE_TEST_CHECK(sim.persistentSchemas().size() == initial+8);
    }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    bool serializeState(Simulation&, Archive& ar) { return ar.ok(); }
    int result(Simulation&) { return 0; }
};
void setup(Simulation& sim) {
    sim.setup(Json::object(), Json::parse(R"({"players":[{"controller":"human"},{"controller":"empty"}]})"));
}
constexpr uint16_t spawn = 45113;
constexpr auto allowed = [](const World&, Entity, uint8_t player) { return player == 1; };
constexpr auto denied = [](const World&, Entity, uint8_t) { return false; };

void record(Simulation& sim, const Entities& ids) {
    auto& w = sim.world();
    AIVERSE_TEST_CHECK(w.countExisting<ChronosClip>() == 0);
    AIVERSE_TEST_CHECK(w.get<ChronosSource>(ids.upper).maxDoubles == 8);
    const auto allowAny = [](const World&, Entity, uint8_t){ return true; };
    AIVERSE_TEST_CHECK(!beginProjectChronos(sim, ids.upper, 8, allowAny));
    AIVERSE_TEST_CHECK(!beginProjectChronos(sim, ids.source, 2, allowAny));
    sim.player(1)->controller = SeatController::Empty;
    AIVERSE_TEST_CHECK(!beginProjectChronos(sim, ids.source, 1, allowAny));
    sim.player(1)->controller = SeatController::Human;
    AIVERSE_TEST_CHECK(!beginProjectChronos(sim, ids.source, 1, denied));
    AIVERSE_TEST_CHECK(beginProjectChronos(sim, ids.source, 1, allowed));
    Command cmd;
    cmd.player = 1;
    cmd.type = 45110;
    cmd.units = {ids.source};
    cmd.target = ids.source;
    for (int step=0; step<2; ++step) {
        cmd.tick = sim.tick();
        cmd.param = step+3;
        AIVERSE_TEST_CHECK(captureChronosAction(sim,cmd));
        sim.step();
    }
}
Entity spawnDouble(Simulation& sim, const Entities& ids) {
    const Command request = chronosSpawnRequest(spawn, 1, ids.source, sim.tick(), 1);
    sim.player(1)->alive = false;
    AIVERSE_TEST_CHECK(!confirmProjectChronos(sim,request,spawn,allowed).valid());
    sim.player(1)->alive = true;
    AIVERSE_TEST_CHECK(!confirmProjectChronos(sim,request,spawn,denied).valid());
    const Entity actor = confirmProjectChronos(sim,request,spawn,allowed);
    AIVERSE_TEST_CHECK(actor.valid());
    const Command rival = chronosSpawnRequest(spawn, 1, ids.source, sim.tick(), 2);
    AIVERSE_TEST_CHECK(!confirmProjectChronos(sim,rival,spawn,allowed).valid());
    auto first = stepChronos(sim.world().get<ChronosClip>(actor),sim.world(),sim.tick());
    AIVERSE_TEST_CHECK(first.proposal && first.proposal->param == 3 && first.proposal->target == actor);
    return actor;
}

void damage(Simulation& sim, Entity e) {
    auto& w = sim.world();
    auto& structure = w.get<StructureState>(e);
    auto& past = w.get<PalimpsestHistory>(e);
    AIVERSE_TEST_CHECK(past.at(w,e,1,0)->health == 125);
    StructureDamage hit{1, {}, 1_fx, 30, {}};
    const auto report = stepStructure({},structure,sim.tick(),sim.dt(),std::span(&hit,1));
    AIVERSE_TEST_CHECK(report && structure.pieces.at(1).health == 100);
    AIVERSE_TEST_CHECK(past.record(w,e,sim.tick()) && !past.at(w,e,1,0));
}
void place(World& w, Entity e) {
    // The physical owner supplies the free object and live spatial identities.
    world::SpatialWorld space;
    CarryableDef prop;
    prop.id = 7;
    prop.collider = 11;
    prop.half = {1_fx, Real::fromRatio(1,2), Real::fromRatio(1,2)};
    const CarryObjectPose current{prop.id, {{},1_fx,4_fx}};
    w.add<CarryableDef>(e, prop);
    w.add<CarryObjectPose>(e, current);
    AIVERSE_TEST_CHECK(space.add({prop.collider, physBox(current.position,prop.half)}));
    AIVERSE_TEST_CHECK(space.add({2,{{-5_fx,-1_fx,6_fx},{5_fx,{},10_fx}}}));
    ParallaxView view;
    view.eye.y = 1_fx;
    nav::NavLink link{29};
    ParallaxRequest request{e,space.colliderGeneration(prop.collider),2,space.colliderGeneration(2),9_fx};
    auto apply = [&] {
        return confirmProjectParallax(w,space,request,view,view,link,[](const World&, Entity){ return true; });
    };
    AIVERSE_TEST_CHECK(apply().reason == ParallaxRefusal::InvalidProposal);
    request.depth = 8_fx;
    const auto result = apply();
    AIVERSE_TEST_CHECK(result.placement && result.placement->scale == 2_fx);
    AIVERSE_TEST_CHECK(w.get<CarryableDef>(e).mass == prop.mass);
    AIVERSE_TEST_CHECK(w.get<CarryObjectPose>(e).position.z == 8_fx);
}
void transit(World& w, const Entities& ids) {
    const auto& gates = w.get<FoldPair>(ids.source).gates;
    AIVERSE_TEST_CHECK(!mapFoldPoint(w.get<FoldPair>(ids.other).gates,1,{}));
    AIVERSE_TEST_CHECK(mapFoldPoint(w.get<FoldPair>(ids.upper).gates,1,{50_fx,50_fx,{}}));
    AIVERSE_TEST_CHECK(gates.at(1).halfHeight == Real::fromRatio(210,100));
    AIVERSE_TEST_CHECK(!mapFoldPoint(gates,1,{Real::fromRatio(126,100),{}, {}}));
    auto& budget = w.add<FoldBudget>(ids.other);
    const auto path = foldRay(gates,1,{{{}, {},1_fx},{{},{},-2_fx}},2,budget);
    AIVERSE_TEST_CHECK(path && path->end.x == 14_fx && budget.used == 1);
    w.get<FoldPair>(ids.source).gates.at(2).open = false;
}
} // namespace

int main() {
    SimConfig cfg;
    cfg.inputDelayTicks = 0;
    Entities unused{}, ids{}, restoredIds{};
    Simulation empty(cfg, std::make_unique<Module>(Module{unused,false,false}));
    setup(empty);
    AIVERSE_TEST_CHECK(empty.world().countExisting<ChronosSource>() == 0);
    Simulation sim(cfg, std::make_unique<Module>(Module{ids,true,false}));
    setup(sim);
    record(sim,ids);
    const auto actor = spawnDouble(sim,ids);
    damage(sim,ids.source);
    transit(sim.world(),ids);
    sim.step();
    const auto bytes = sim.serialize();
    Simulation loaded(cfg,std::make_unique<Module>(Module{restoredIds,true,true}));
    setup(loaded);
    AIVERSE_TEST_CHECK(!bytes.empty() && loaded.deserialize(bytes) && loaded.serialize() == bytes);
    AIVERSE_TEST_CHECK(loaded.checksum() == sim.checksum());
    auto& w = loaded.world();
    AIVERSE_TEST_CHECK(w.get<ChronosAdmission>(ids.source).accepted == 1);
    AIVERSE_TEST_CHECK(w.get<ChronosSource>(ids.source).maxDoubles == 1);
    auto second = stepChronos(w.get<ChronosClip>(actor),w,loaded.tick());
    AIVERSE_TEST_CHECK(second.proposal && second.proposal->param == 4 && second.proposal->target == actor);
    auto& history = w.get<PalimpsestHistory>(ids.source);
    AIVERSE_TEST_CHECK(history.at(w,ids.source,1,2)->health == 100);
    AIVERSE_TEST_CHECK(w.get<StructureState>(ids.source).pieces.at(1).armor == 5);
    AIVERSE_TEST_CHECK(history.record(w,ids.source,3) && history.at(w,ids.source,1,2));
    loaded.step();
    AIVERSE_TEST_CHECK(history.record(w,ids.source,4) && !history.at(w,ids.source,1,2));
    AIVERSE_TEST_CHECK(w.get<FoldBudget>(ids.other).used == 1);
    auto& gates = w.get<FoldPair>(ids.source).gates;
    AIVERSE_TEST_CHECK(!mapFoldPoint(gates,1,{}));
    gates.at(2).open = true;
    AIVERSE_TEST_CHECK(mapFoldPoint(gates,1,{})->world.x == 12_fx);
    AIVERSE_TEST_CHECK(w.get<ParallaxPolicy>(ids.source).limits.maxScale == 2_fx);
    AIVERSE_TEST_CHECK(w.get<ParallaxPolicy>(ids.upper).limits.maxScale == 10_fx);
    place(w,ids.source);
    std::cout << "Time bindings: filtered schemas, rights, replay, history, placement, gates and byte restore passed\n";
}
