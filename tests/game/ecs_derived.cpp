// E5.4. Exercise transient observer and harvesting rows across generation and restore boundaries.
#include "engine/game/GameCore.h"
#include "engine/world/nereid/NereidSphereDrift.h"
#include "tests/AlwaysCheck.h"
#include <cstdio>

using namespace aiverse;
using namespace aiverse::game;
namespace nw = aiverse::lib::nereid;

namespace {
void checkAudit(const Simulation& s) {
    for (const auto& v : s.accessViolations())
        std::fprintf(stderr, "%s %s\n", v.system.c_str(), v.typeName().c_str());
    AIVERSE_TEST_CHECK(s.accessViolations().empty());
}

void checkContinuation(Simulation& s, Simulation& peer) {
    SimSnapshot snap;
    s.saveState(snap);
    const auto bytes = s.serialize();
    AIVERSE_TEST_CHECK(!bytes.empty() && peer.deserialize(bytes) && s.checksum() == peer.checksum());
    for (int i = 0; i < 12; ++i) {
        s.step();
        peer.step();
        AIVERSE_TEST_CHECK(s.checksum() == peer.checksum());
    }
    const auto end = s.checksum();
    s.loadState(snap);
    for (int i = 0; i < 12; ++i) s.step();
    AIVERSE_TEST_CHECK(s.checksum() == end && s.serialize() == peer.serialize());
    checkAudit(s);
    checkAudit(peer);
}

void flat(bool cow) {
    const auto rules = Json::parse(R"({
        "matchStats":true,"victory":{"mode":"survive","seconds":120},"resources":{"gold":{"kind":"stock"}},
        "fogOfWar":{"mode":"full","lineOfSight":true},
        "types":{"worker":{"health":{"max":100},"sight":6,"move":{"speed":3},
                           "gather":{"gold":{"carry":10,"time":10}}},
                 "mine":{"resourceNode":{"resource":"gold","amount":1000,"maxGatherers":1},
                         "invulnerable":true,"vision":{"blocks":3}}}
    })");
    auto map = Json::parse(R"({"size":[24,8],"players":[{"team":1},{"team":2}],
        "entities":[{"type":"worker","owner":1,"pos":[5,4]},{"type":"worker","owner":1,"pos":[7,4]},
                    {"type":"mine","pos":[6,4]},{"type":"worker","owner":2,"pos":[20,4]}]})");
    Json rows = Json::array();
    for (int i = 0; i < 8; ++i) rows.push(Json::string(std::string(24, '.')));
    map.member("terrain").set("rows", std::move(rows));
    Simulation s(SimConfig{}, std::make_unique<GameCore>()), peer(SimConfig{}, std::make_unique<GameCore>());
    s.setup(rules, map);
    peer.setup(rules, map);
    s.setAccessAudit(true);
    peer.setAccessAudit(true);
    auto& w = s.world();
    w.enableCowSnapshots(cow);
    for (const char* name : {"fields", "capture", "creep", "movement", "matchstats", "construction", "neutrals", "orders"}) {
        size_t i = 0;
        while (i < s.systemCount() && s.systemName(i) != name) ++i;
        AIVERSE_TEST_CHECK(i < s.systemCount() && s.systemDeclared(i));
        const auto& access = s.systemAccess(i);
        AIVERSE_TEST_CHECK(SystemAccess::contains(access.resourceReads, accessId<RulesConfig>()));
        AIVERSE_TEST_CHECK(SystemAccess::contains(access.resourceWrites, accessId<GameState>()));
        if (s.systemName(i) == "matchstats") {
            AIVERSE_TEST_CHECK(access.structural && SystemAccess::contains(access.writes, accessId<ModePointStats>()));
            AIVERSE_TEST_CHECK(SystemAccess::contains(access.resourceReads, accessId<ModesConfig>()));
        }
    }
    const auto placed = mapPlaced(w);
    const auto node = placed.at(2);
    Order order;
    order.type = OrderType::Gather;
    order.target = node;
    order.state = 1;
    for (Entity worker : {placed.at(0), placed.at(1)}) w.get<Orders>(worker).queue = {order};

    // A queued order for a dead generation must not fill the live node.
    const auto stale = w.create();
    order.state = 2;
    ++order.target.gen;
    w.add<Orders>(stale).queue = {order};
    s.step();
    w.destroy(stale);
    const auto harvesting = [&](Entity e) {
        const auto& q = w.get<Orders>(e).queue;
        return !q.empty() && q.front().state == 2 && q.front().target == node;
    };
    AIVERSE_TEST_CHECK(harvesting(placed[0]) != harvesting(placed[1]));
    AIVERSE_TEST_CHECK(coreScratch(w).gatherCount.hasEntity(node));
    AIVERSE_TEST_CHECK(coreScratch(w).gatherCount.get(node.index) == 1);

    // Recycle a real observer and move the occluder across the tile boundary.
    AIVERSE_TEST_CHECK(w.resourceConst<GameState>()->visionToken != 0);
    const auto old = placed[3];
    const auto unit = w.get<Unit>(old);
    const auto owner = w.get<Owner>(old);
    const auto tr = w.get<Transform>(old);
    w.destroy(old);
    const auto replacement = w.create();
    AIVERSE_TEST_CHECK(replacement.index == old.index && replacement != old);
    w.add<Unit>(replacement, unit);
    w.add<Owner>(replacement, owner);
    w.add<Transform>(replacement, tr);
    w.get<Transform>(node).pos = tr.pos;
    for (int i = 0; i < 6; ++i) s.step();
    AIVERSE_TEST_CHECK(w.resourceConst<GameState>()->visionToken != 0);

    auto& core = s.module().as<GameCore>();
    AIVERSE_TEST_CHECK(core.gatherersAt(s, node) == 1);
    const auto bytes = s.serialize();
    auto& scratch = coreScratch(w);
    scratch.noteGatherer(order.target);
    AIVERSE_TEST_CHECK(!scratch.gatherCount.hasEntity(node) && scratch.gatherCount.hasEntity(order.target));
    AIVERSE_TEST_CHECK(s.serialize() == bytes);

    // Query before stepping. Loading another order queue for the very same
    // tick must invalidate a count computed for the previous world.
    AIVERSE_TEST_CHECK(s.deserialize(bytes) && core.gatherersAt(s, node) == 1);
    w.get<Orders>(placed[0]).queue.clear();
    w.get<Orders>(placed[1]).queue.clear();
    const auto idle = s.serialize();
    AIVERSE_TEST_CHECK(s.deserialize(idle) && core.gatherersAt(s, node) == 0);
    AIVERSE_TEST_CHECK(s.deserialize(bytes) && core.gatherersAt(s, node) == 1);
    checkContinuation(s, peer);
}

void planet(bool heightfield) {
    auto rules = Json::parse(R"({"victory":{"mode":"survive","seconds":300},
        "fogOfWar":{"mode":"full","lineOfSight":true},
        "types":{"boat":{"health":{"max":100},"sight":8,"move":{"speed":3,"layer":"naval"}}}})");
    if (heightfield) rules.set("terrain", Json::parse(R"({"model":"heightfield"})"));
    auto map = Json::parse(R"({
        "world":{"start":"terra","bodies":[{"id":"terra","kind":"planet","radius":64,"faceSize":32,
                  "seaLevel":4,"nereid":{"current":5,"drift":true}}]},
        "players":[{"start":{"body":"terra","face":0,"x":8,"y":8}},{"start":{"body":"terra","face":2,"x":8,"y":8}}],
        "entities":[{"type":"boat","owner":1,"at":{"body":"terra","face":4,"x":31,"y":16}}]
    })");
    auto& body = map.member("world").member("bodies").at(0);
    if (heightfield) {
        body.member("nereid").set("conserveVolume", Json::fromBool(true));
    } else {
        // Shell worlds use authored naval cells. Conserved seas derive them from terrain.
        Json rows = Json::array(), face = Json::object(), faces = Json::array();
        for (int i = 0; i < 32; ++i) rows.push(Json::string(std::string(32, '~')));
        face.set("rows", std::move(rows));
        for (int i = 0; i < 6; ++i) faces.push(face);
        body.member("terrain").set("faces", std::move(faces));
    }
    Simulation s(SimConfig{}, std::make_unique<GameCore>()), peer(SimConfig{}, std::make_unique<GameCore>());
    s.setup(rules, map);
    peer.setup(rules, map);
    s.setAccessAudit(true);
    s.setAccessDiscovery(true);
    peer.setAccessAudit(true);
    auto& w = s.world();
    w.enableCowSnapshots(true);
    const Entity boat = mapPlaced(w).at(0);
    const auto start = w.get<Transform>(boat).pos;
    w.add<nw::WaterDrifterComponent>(boat); // must move once even with both components
    const auto debris = w.create();
    w.add<Transform>(debris, Transform{start, start, {}});
    w.add<nw::WaterDrifterComponent>(debris);
    s.step();
    const auto pos = w.get<Transform>(boat).pos;
    const auto& g = w.resourceConst<GameState>()->grid;
    const auto cell = g.cellOf(start);
    AIVERSE_TEST_CHECK(cell >= 0 && g.passable(cell % g.w, cell / g.w, kLayerNaval));
    AIVERSE_TEST_CHECK(pos != start && pos == w.get<Transform>(debris).pos);
    const std::string name = "nereid.sphere.drift";
    const auto& observed = s.discoveredAccess().at(name);
    AIVERSE_TEST_CHECK(observed.declared && observed.runs == 1 && !observed.structural);
    AIVERSE_TEST_CHECK(observed.writes == std::vector<AccessId>{accessId<Transform>()});
    AIVERSE_TEST_CHECK(observed.resourceWrites.empty());
    size_t i = 0;
    while (i < s.systemCount() && s.systemName(i) != name) ++i;
    AIVERSE_TEST_CHECK(i < s.systemCount() && s.systemDeclared(i));
    const auto& access = s.systemAccess(i);
    AIVERSE_TEST_CHECK(!access.structural && access.writes == observed.writes && access.resourceWrites.empty());
    for (auto id : observed.reads) AIVERSE_TEST_CHECK(access.mayRead(id));
    for (auto id : observed.resourceReads) AIVERSE_TEST_CHECK(SystemAccess::contains(access.resourceReads, id));
    for (auto id : {accessId<Mobile>(), accessId<Unit>(), accessId<nw::WaterDrifterComponent>(),
                    accessId<nw::WaterSphereComponent>(), accessId<nw::WaterSphereWavesComponent>()})
        AIVERSE_TEST_CHECK(access.mayRead(id));
    for (auto id : {accessId<GameState>(), accessId<RulesConfig>()})
        AIVERSE_TEST_CHECK(SystemAccess::contains(access.resourceReads, id));
    checkContinuation(s, peer);
    AIVERSE_TEST_CHECK(w.resourceConst<GameState>()->visionToken != 0);
}
} // namespace

int main() {
    flat(false);
    flat(true);
    planet(false);
    planet(true);
    std::puts("ecs_derived: gather limit, generation reuse, flat/sphere vision, drift access, snapshot and disk resume OK");
}
