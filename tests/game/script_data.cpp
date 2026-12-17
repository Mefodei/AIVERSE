#include "engine/game/GameCore.h"
#include "engine/core/ApiVersion.h"
#include "engine/game/Script.h"
#include "engine/game/ScriptInternal.h"
#include "tests/AlwaysCheck.h"
#include <cstdio>
#include <type_traits>

using namespace aiverse;

namespace {
static_assert(!std::is_polymorphic_v<game::ScriptEngine>);
static_assert(std::is_same_v<decltype(game::hostOf(std::declval<Simulation&>())), game::GameCore&>);
std::unique_ptr<Simulation> match(bool cow) {
    const std::string project = std::string(AIVERSE_TEMPLATES_DIR) + "/skirmish";
    Json rules = Json::parseFile(project + "/rules.json");
    rules.set("scripts", Json::parse(R"(["scripts/test.lua"])"));
    Json sources = Json::object();
    sources.set("scripts/test.lua", Json::string(R"(
        function direct_veto(player, arg)
            return player ~= 1 or arg ~= "blocked"
        end
        function pending()
            state.changes = (state.changes or 0) + 1
            game.data(game.units{owner = 1}[1]).stale = state.changes
        end
        function later(h)
            game.data(h).timer = true
        end
        function on_tick(t)
            local slots = game.players()
            assert(slots[1] == 1 and slots[2] == 2)
            for _, p in ipairs(slots) do
                local info = game.player(p)
                assert(info.slot == p and info.alive == game.player_alive(p) and info.team == game.team(p))
            end
            assert(game.player(257) == nil and not game.player_alive(257))
            assert(game.player(-255) == nil and not game.player_alive(0))
            assert(game.player(255) == nil and game.player(4294967297) == nil)
            local h = game.units{owner = 1}[1]
            assert(game.has_data(h, "count") == (t > 0))
            if t == 0 then game.after(0, "later", h) end
            if t == 3 then
                game.clear_data(h)
                assert(not game.has_data(h, "count"))
            end
            local d = game.data(h)
            d.count = (d.count or 0) + 1
            d.flag = false
            assert(game.has_data(h, "flag") and game.count{has = "flag"} == 1)
            state.steps = (state.steps or 0) + 1
        end
    )"));
    rules.set("$scriptSources", sources);
    auto s = std::make_unique<Simulation>(SimConfig{}, std::make_unique<game::GameCore>());
    s->setup(rules, Json::parseFile(project + "/maps/valley.json"));
    auto& core = game::hostOf(*s);
    AIVERSE_TEST_CHECK(&core.state(*s) == s->world().resource<game::GameState>());
    auto* vm = core.scripts();
    AIVERSE_TEST_CHECK(vm && vm->hasFunction("direct_veto"));
    AIVERSE_TEST_CHECK(!vm->allowNamed(*s, "direct_veto", 1, "blocked"));
    AIVERSE_TEST_CHECK(vm->allowNamed(*s, "direct_veto", 2, "blocked"));
    AIVERSE_TEST_CHECK(vm->allowNamed(*s, "absent_veto", 1, "blocked"));
    s->world().enableCowSnapshots(cow);
    unsigned publications = 0;
    for (size_t i = 0; i < s->systemCount(); ++i) {
        if (s->systemName(i) != "scripts.flush") continue;
        ++publications;
        AIVERSE_TEST_CHECK(i > 0 && s->systemName(i - 1) == "scripts");
    }
    AIVERSE_TEST_CHECK(publications == 1);
    s->addSystem(SystemAccess::named("test.scriptReader").read<game::ScriptData, PlayerInfo>()
                 .readResource<PlayerRoster, game::ScriptStore>(), [](Simulation& sim) {
        const World& world = sim.world();
        AIVERSE_TEST_CHECK(game::script::blobHasKey(world.resourceConst<game::ScriptStore>()->state, "steps"));
        const PlayerInfo* first = game::playerInfoAt(world, 1);
        AIVERSE_TEST_CHECK(first && first->slot == 1 && first == world.tryGetConst<PlayerInfo>(sim.playerEntity(1)));
        AIVERSE_TEST_CHECK(!game::playerInfoAt(world, 257) && !game::playerInfoAt(world, -255));
        AIVERSE_TEST_CHECK(world.countExisting<game::ScriptData>() == 1);
        world.eachExistingConst<game::ScriptData>([&](Entity e, const game::ScriptData&) {
            AIVERSE_TEST_CHECK(game::hasScriptDataKey(world, e, "count"));
            AIVERSE_TEST_CHECK(game::hasScriptDataKey(world, e, "flag"));
            AIVERSE_TEST_CHECK(!game::hasScriptDataKey(world, e, "missing"));
            AIVERSE_TEST_CHECK(game::hasScriptDataKey(world, e, "timer") == (sim.tick() == 1 || sim.tick() == 2));
        });
    });
    s->setAccessAudit(true);
    return s;
}

uint64_t published(Simulation& s) {
    AIVERSE_TEST_CHECK(s.world().count<game::ScriptData>() == 1);
    const auto& d = s.world().pool<game::ScriptData>().dataAt(0);
    AIVERSE_TEST_CHECK(!d.blob.empty());
    Hasher h;
    h.bytes(d.blob.data(), d.blob.size());
    AIVERSE_TEST_CHECK(d.hash == h.value());
    return d.hash;
}

void playerReads() {
    World world;
    AIVERSE_TEST_CHECK(!game::playerInfoAt(world, 1) && world.poolCount() == 0);
    const Entity seat = world.create();
    world.setResource<PlayerRoster>().bySlot.push_back(seat);
    AIVERSE_TEST_CHECK(!game::playerInfoAt(world, 1) && world.poolCount() == 0);
    auto& p = world.add<PlayerInfo>(seat);
    p.slot = 1;
    p.team = 7;
    p.alive = false;
    const auto* found = game::playerInfoAt(world, 1);
    AIVERSE_TEST_CHECK(found && found->team == 7 && !found->alive);
    AIVERSE_TEST_CHECK(!game::playerInfoAt(world, 0) && !game::playerInfoAt(world, 2));
    AIVERSE_TEST_CHECK(!game::playerInfoAt(world, 255) && !game::playerInfoAt(world, INT64_MAX));
    world.destroyLater(seat);
    world.flush();
    const Entity replacement = world.create();
    AIVERSE_TEST_CHECK(replacement.index == seat.index);
    world.add<PlayerInfo>(replacement).slot = 1;
    AIVERSE_TEST_CHECK(!game::playerInfoAt(world, 1));
}

void sameTick(bool cow) {
    auto s = match(cow);
    s->step();
    auto* scripts = s->module().as<game::GameCore>().scripts();
    auto invoke = [&] { scripts->callAction(*s, "pending", Json::object(), 1, kNullEntity, {}, ""); };
    invoke();
    SimSnapshot snap;
    s->saveState(snap);
    const auto once = s->serialize();
    invoke();
    const auto twice = s->serialize();
    AIVERSE_TEST_CHECK(!once.empty() && !twice.empty() && once != twice);
    s->loadState(snap);
    invoke();
    AIVERSE_TEST_CHECK(s->serialize() == twice);
    s->loadState(snap);
    invoke();
    auto bad = once;
    bad.back() ^= 1;
    AIVERSE_TEST_CHECK(!s->deserialize(bad) && s->serialize() == twice);
    s->loadState(snap);
    invoke();
    s->loadState(snap);  // discard a dirty table before any observation
    AIVERSE_TEST_CHECK(s->serialize() == once && scripts->errorCount() == 0);
}

void replay(bool cow) {
    auto a = match(cow);
    a->step();
    World scratch;
    const auto old = scratch.create();
    AIVERSE_TEST_CHECK(!game::hasScriptDataKey(scratch, old, "count") && scratch.poolCount() == 0);
    scratch.destroyLater(old);
    scratch.flush();
    const auto next = scratch.create();
    AIVERSE_TEST_CHECK(old.index == next.index);
    scratch.add<game::ScriptData>(next, a->world().pool<game::ScriptData>().dataAt(0));
    AIVERSE_TEST_CHECK(!game::hasScriptDataKey(scratch, old, "count"));
    AIVERSE_TEST_CHECK(game::hasScriptDataKey(scratch, next, "count"));
    AIVERSE_TEST_CHECK(!game::hasScriptDataKey(scratch, next, nullptr));
    const auto first = published(*a); // No checksum, snapshot, save or view read yet.
    SimSnapshot snap;
    a->saveState(snap);
    const auto bytes = a->serialize();
    AIVERSE_TEST_CHECK(!bytes.empty());
    std::vector<uint64_t> checks;
    for (int i = 1; i <= 8; ++i) {
        a->step();
        const auto value = published(*a);
        if (i == 1) AIVERSE_TEST_CHECK(value != first);
        if (i == 3) AIVERSE_TEST_CHECK(value == first); // cleared and re-created
        checks.push_back(a->checksum());
    }
    const auto finalBytes = a->serialize();
    a->loadState(snap);
    AIVERSE_TEST_CHECK(published(*a) == first);
    auto b = match(cow);
    b->step();
    b->step();
    // Force real, unobserved VM changes outside the tick, even with scripts.flush enabled.
    auto* scripts = b->module().as<game::GameCore>().scripts();
    scripts->callAction(*b, "pending", Json::object(), 1, kNullEntity, {}, "");
    AIVERSE_TEST_CHECK(scripts->errorCount() == 0);
    std::string error;
    AIVERSE_TEST_CHECK(b->deserialize(bytes, &error));
    AIVERSE_TEST_CHECK(published(*b) == first);
    auto rejected = match(cow);
    rejected->step();
    std::string corrupt = bytes;
    corrupt.back() ^= 1;
    AIVERSE_TEST_CHECK(!rejected->deserialize(corrupt, &error));
    for (auto expected : checks) {
        rejected->step();
        AIVERSE_TEST_CHECK(rejected->checksum() == expected);
        a->step();
        b->step();
        AIVERSE_TEST_CHECK(published(*a) == published(*b));
        AIVERSE_TEST_CHECK(a->checksum() == expected && b->checksum() == expected);
    }
    for (auto* s : {a.get(), b.get(), rejected.get()}) {
        AIVERSE_TEST_CHECK(s->serialize() == finalBytes);
        AIVERSE_TEST_CHECK(s->module().as<game::GameCore>().scripts()->errorCount() == 0);
        AIVERSE_TEST_CHECK(s->accessViolations().empty());
    }
}
std::unique_ptr<Simulation> scheduledMatch(bool cow) {
    auto rules = Json::parse(R"({"victory":{"mode":"survive","seconds":600},"movement":{"avoidance":"none"},
        "types":{"pawn":{"move":{"speed":1,"radius":1}}},"scripts":["scripts/schedule.lua"]})");
    Json sources = Json::object();
    sources.set("scripts/schedule.lua", Json::string(R"(
        function fire(n)
            state.order = state.order * 10 + n
            if n == 1 then game.after(0, "fire", 3) end
        end
        function on_start()
            state.order = 0
            state.entries = 0
            state.exits = 0
            state.h = game.units{owner = 1}[1]
            game.after(0, "fire", 1)
            game.after(0, "fire", 2)
        end
        on_area("square", "enter", function(e)
            assert(e.unit == state.h)
            state.entries = state.entries + 1
        end)
        on_area("square", "leave", function(e)
            assert(e.unit == state.h)
            state.exits = state.exits + 1
        end)
        function on_tick(t)
            if t == 1 then assert(state.order == 12) end
            if t == 2 then assert(state.order == 123) end
            if t == 4 then assert(game.set_position(state.h, 4, 4)) end
            if t == 9 then assert(game.set_position(state.h, 1, 1)) end
            if t == 11 then assert(state.entries == 2 and state.exits == 1) end
        end
    )"));
    rules.set("$scriptSources", sources);
    auto map = Json::parse(R"({"size":[8,8],"players":[{},{}],"areas":{"square":[0,0,3,3]},
        "entities":[{"type":"pawn","owner":1,"pos":[1,1]},{"type":"pawn","owner":2,"pos":[6,6]}]})");
    auto s = std::make_unique<Simulation>(SimConfig{}, std::make_unique<game::GameCore>());
    s->setup(rules, map);
    s->world().enableCowSnapshots(cow);
    s->setAccessAudit(true);
    return s;
}

void scheduleReplay(bool cow) {
    auto live = scheduledMatch(cow);
    live->step();
    const auto seat = live->playerEntity(1);
    const World& world = live->world();
    AIVERSE_TEST_CHECK(world.countExisting<game::ScriptTimers>() == 1);
    AIVERSE_TEST_CHECK(world.countExisting<game::ScriptAreaMembership>() == 1);
    const auto* timers = world.tryGetConst<game::ScriptTimers>(seat);
    const auto* areas = world.tryGetConst<game::ScriptAreaMembership>(seat);
    AIVERSE_TEST_CHECK(timers && timers->nextSeq == 2 && timers->pending.size() == 2);
    AIVERSE_TEST_CHECK(areas && areas->inside.size() == 4 && areas->inside[0].size() == 1);
    AIVERSE_TEST_CHECK(areas->inside[0] == areas->inside[1]);
    SimSnapshot snap;
    live->saveState(snap);
    const auto bytes = live->serialize();
    AIVERSE_TEST_CHECK(!bytes.empty());

    std::vector<uint64_t> expected;
    for (int i = 1; i < 12; ++i) {
        live->step();
        expected.push_back(live->checksum());
    }
    const auto finalBytes = live->serialize();
    AIVERSE_TEST_CHECK(!finalBytes.empty());
    live->loadState(snap);
    auto disk = scheduledMatch(cow);
    std::string error;
    AIVERSE_TEST_CHECK(disk->deserialize(bytes, &error));
    for (auto hash : expected) {
        live->step();
        disk->step();
        AIVERSE_TEST_CHECK(live->checksum() == hash && disk->checksum() == hash);
    }
    for (auto* s : {live.get(), disk.get()}) {
        AIVERSE_TEST_CHECK(s->serialize() == finalBytes);
        AIVERSE_TEST_CHECK(s->module().as<game::GameCore>().scripts()->errorCount() == 0);
        AIVERSE_TEST_CHECK(s->accessViolations().empty());
    }

    // Valid checksum but impossible order or handler shape. Reject without changing the running match.
    live->loadState(snap);
    auto& queue = live->world().get<game::ScriptTimers>(seat).pending;
    std::swap(queue[0], queue[1]);
    const auto reversed = live->serialize();
    AIVERSE_TEST_CHECK(!reversed.empty() && !disk->deserialize(reversed, &error));
    AIVERSE_TEST_CHECK(disk->serialize() == finalBytes);
    live->loadState(snap);
    live->world().get<game::ScriptAreaMembership>(seat).inside.pop_back();
    const auto missing = live->serialize();
    AIVERSE_TEST_CHECK(!missing.empty() && !disk->deserialize(missing, &error));
    AIVERSE_TEST_CHECK(disk->serialize() == finalBytes);
}

void queryBindings() {
    const auto api = game::scriptApiReference();
    AIVERSE_TEST_CHECK(api.getStr("apiVersion") == kApiVersionString);
    unsigned found = 0;
    for (const auto& query : api["queries"].items())
        if (query.getStr("signature") == "game.api_version()") ++found;
    AIVERSE_TEST_CHECK(found == 1);
    // No GameCore pointer in either VM. Exercise the public query paths independently
    // of the engine-owned simulation VM and compare the serialized match afterwards.
    const auto rules = Json::parse(R"({"types":{"pawn":{"move":{"speed":1}}},
        "resources":{"gold":{"kind":"stock","start":17}},
        "statuses":{"slow":{"duration":1}},
        "commands":{"check":{"cooldown":2}},
        "playerAbilities":[{"id":"test","cooldown":3,"cost":{"gold":5}}]})");
    const auto map = Json::parse(R"({"size":[8,8],"players":[{"team":2},{"team":2},{"team":3}],
        "areas":{"square":[0,0,3,3]},
        "entities":[{"type":"pawn","owner":1,"pos":[1,1]},{"type":"pawn","owner":3,"pos":[6,6]}]})");
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>());
    sim.setup(rules, map);
    const World& world = sim.world();
    AIVERSE_TEST_CHECK(!game::hostileSides(world, 1, 2) && game::hostileSides(world, 1, 3));
    AIVERSE_TEST_CHECK(!game::hostileSides(world, 0, 255) && !game::hostileSides(world, 255, 255));
    AIVERSE_TEST_CHECK(game::hostileSides(world, 255, 1) && game::hostileSides(world, 1, 255));
    AIVERSE_TEST_CHECK(game::scriptCommandIndex(game::scriptCommands(world), "check") == 0);
    AIVERSE_TEST_CHECK(!game::abilityAvailable(world, 0, 0, 0) && !game::abilityAvailable(world, 0, 1, -1));
    AIVERSE_TEST_CHECK(game::abilityDefinition(world, 1, 0).id == "test");
    for (Entity seat : world.resourceConst<PlayerRoster>()->bySlot)
        sim.world().add<game::ScriptCooldowns>(seat).ready.resize(1);
    auto& ready = sim.world().get<game::ScriptCooldowns>(sim.playerEntity(1)).ready;
    ready[0] = sim.tickRate() * 2;
    AIVERSE_TEST_CHECK(game::scriptCommandCooldown(world, 0, sim.tickRate(), 1, 0) == Real::fromInt(2));
    AIVERSE_TEST_CHECK(game::scriptCommandCooldown(world, ready[0], sim.tickRate(), 1, 0) == Real{});
    const auto bytes = sim.serialize();
    AIVERSE_TEST_CHECK(!bytes.empty());
    for (auto mode : {game::script::Mode::View, game::script::Mode::Sim}) {
        game::script::Vm vm;
        vm.sim = &sim;
        AIVERSE_TEST_CHECK(vm.open(mode, 16u << 20));
        game::script::openGameApi(vm);
        const int base = lua_gettop(vm.L);
        AIVERSE_TEST_CHECK(luaL_dostring(vm.L, "return game.api_version()") == LUA_OK);
        AIVERSE_TEST_CHECK(lua_gettop(vm.L) == base + 1 && lua_type(vm.L, -1) == LUA_TSTRING);
        AIVERSE_TEST_CHECK(std::string(lua_tostring(vm.L, -1)) == kApiVersionString);
        lua_pop(vm.L, 1);
        const char* queries = R"(
            assert(game.tick() == 0 and game.tick_rate() > 0 and game.time() ~= nil and game.seed() ~= nil)
            assert(#game.players() == 3 and game.player(1).alive and game.player_alive(1))
            assert(game.team(1) == 2 and not game.hostile(1,2) and game.hostile(1,3))
            assert(game.hostile(255,1) and not game.hostile(0,255) and not game.hostile(255,255))
            assert(not pcall(game.hostile, 257, 3) and not pcall(game.team, 257))
            assert(game.resources(1).gold == game.resource(1, "gold"))
            local h = game.units{owner=1, type="pawn", area="square"}[1]
            assert(h and game.count{x=1,z=1,radius=2} == 1 and game.nearest(1,1) == h)
            assert(game.unit(h).owner == game.owner(h) and game.alive(h))
            assert(game.type_of(h) == "pawn" and game.type_info("pawn").id == game.types()[1])
            local hp, cap = game.hp(h)
            assert(hp == game.unit(h).hp and cap == game.stat(h, "maxHp"))
            assert(not game.has_status(h, "slow") and not game.has_data(h, "none"))
            assert(type(game.data(h)) == "table" and game.pos(h) ~= nil)
            assert(game.map_size() == 8 and game.passable(1,1) and not game.passable(-1,-1))
            assert(game.level(1,1) == 0 and game.height(1,1) ~= nil and game.area("square").x ~= nil)
            assert(game.var("missing") ~= nil and #game.orders(h) == 0 and game.idle(h))
            assert(game.current_order(h) == nil and game.target(h) == nil and game.order_target(h) == nil)
            game.facing(h) game.velocity(h) game.energy(h) game.path(h) game.log("queries")
            assert(game.commands()[1].id == "check" and game.command_cooldown(1,"check") == fx(2))
            assert(game.player_abilities(1)[1].id == "test")
            game.modes()
            assert(game.screen() == nil and game.on_screen(1,1))
            assert(not game.can_send(h,h) and game.route_length(h,h) == nil)
            game.territory_count(1) game.territory_at(1,1) game.frontier(1)
            assert(game.traffic_light(1,1) == nil and game.traffic_kind(h) == nil)
            assert(#game.traffic_incidents() == 0 and game.traffic_clock() == nil)
            assert(game.traffic_gang() == nil and game.traffic_citizen(h) == nil)
        )";
        const int result = luaL_dostring(vm.L, queries);
        if (result != LUA_OK) std::fprintf(stderr, "query error: %s\n", lua_tostring(vm.L, -1));
        AIVERSE_TEST_CHECK(result == LUA_OK && !vm.module);
        AIVERSE_TEST_CHECK(sim.serialize() == bytes);
    }
    std::puts("queries: shared public API version, simulation and view VM without a module pointer, equal archives passed");
}

void seatlessSchedule() {
    Json rules = Json::parse(R"({"types":{"pawn":{"move":{"speed":1}}},"scripts":["scripts/no_players.lua"]})");
    Json src = Json::object();
    src.set("scripts/no_players.lua", Json::string(R"(
        function done() state.fired = true end
        function on_start() game.after(0, "done") end
        function on_tick(t) if t == 1 then assert(state.fired) end end
    )"));
    rules.set("$scriptSources", src);
    Simulation s(SimConfig{}, std::make_unique<game::GameCore>());
    s.setup(rules, Json::parse(R"({"size":[8,8],"players":[]})"));
    s.setAccessAudit(true);
    s.step();
    AIVERSE_TEST_CHECK(!s.playerEntity(1).valid());
    const auto* timers = s.world().resourceConst<game::ScriptTimers>();
    AIVERSE_TEST_CHECK(timers && timers->pending.size() == 1);
    const auto bytes = s.serialize();
    s.step();
    const auto expected = s.checksum();
    AIVERSE_TEST_CHECK(!bytes.empty() && s.deserialize(bytes));
    s.step();
    AIVERSE_TEST_CHECK(s.checksum() == expected && s.accessViolations().empty());
    AIVERSE_TEST_CHECK(s.module().as<game::GameCore>().scripts()->errorCount() == 0);
}
} // namespace

int main() {
    queryBindings();
    auto paused = match(false);
    paused->world().resource<game::GameState>()->trig.vars["gameplay_scale"] = Real{};
    paused->step();
    const auto before = paused->world().resourceConst<game::ScriptStore>()->state;
    const auto first = published(*paused);
    paused->checksum();
    AIVERSE_TEST_CHECK(before == paused->world().resourceConst<game::ScriptStore>()->state);
    paused->step();
    AIVERSE_TEST_CHECK(before != paused->world().resourceConst<game::ScriptStore>()->state);
    AIVERSE_TEST_CHECK(first != published(*paused) && paused->accessViolations().empty());
    std::puts("scripts.flush: global and entity writes during gameplay pause passed");
    playerReads();
    std::puts("players: const seat lookup, defeated player, invalid slots and recycled handles passed");
    sameTick(false);
    sameTick(true);
    std::puts("same-tick rollback: cached, dirty and rejected-load callbacks passed");
    replay(false);
    replay(true);
    scheduleReplay(false);
    scheduleReplay(true);
    seatlessSchedule();
    std::puts("schedule: equal-tick FIFO, nested timer, area transitions, seatless, rollback and archive checks passed");
    std::puts("script_data: native/Lua key parity, recycled handles, tick visibility, access audit, deep/COW rollback and save continuation passed");
}
