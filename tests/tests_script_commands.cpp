// aiverse_tests part 5: script commands, map clicks and the tests that followed them up to
// linear UI blending (registered after part 4, see tests/UnitTests.h).
#define AIVERSE_TEST_PART 5
#include "UnitTests.h"
#include "engine/view/VisibilityField.h"
#include "engine/render/NativeMeshBatch.h"
#include "engine/render/FramePublicationEpoch.h"
#include "engine/view/CameraModelSnapshot.h"
#include "engine/render/OwnerPrepareCommit.h"
#include "engine/ui/UiLua.h"
#include "../engine/roads/RoadNet.h"
#include "engine/audio/AudioScriptSound.h"
#include "engine/view/game/GameTerrainSurface.h"
#include "engine/render/TextureCodec.h"
#include "engine/gfx/Gfx.h"
#include "engine/view/game/GameLights.h"
#include "engine/view/game/GameOverlayData.h"
#include "engine/view/game/GameView.h"
#include "../engine/roads/RoadView.h"
#include "engine/view/game/GameShoreView.h"
#include "apps/editor/core/Workspace.h"
#include "engine/game/Script.h"
#include "engine/game/ScriptInternal.h"
#include "engine/view/game/GameViewScript.h"
#include "engine/view/game/GameTerrainDetail.h"
#include <aiverselib/modeling/Modeling.h>
#include "engine/view/game/GameWater.h"
#include "engine/view/game/GameGroundFx.h"
#include "engine/view/game/GameOverlays.h"
#include "engine/view/game/GameTerrainRender.h"
#include "engine/view/game/GameTerrainSamplerBudget.h"
using namespace aiverse::render;   // as from this point of the former single tests.cpp
#include "UnitTestsFiles.h"
#include "UnitTestsAudio.h"
#include "UnitTestsRender.h"
#include "UnitTestsRules.h"


// ---- G1: script commands (rules "commands" -> kCmdScript -> on_command)
static const char* kCmdRules = R"J({
  "rally": {"label": "Rally", "hotkey": "R", "targets": ["footman"], "cost": {"gold": 50}, "cooldown": 2,
            "args": [{"name": "where", "type": "point"}, {"name": "power", "type": "int", "min": 1, "max": 3, "default": 1},
                     {"name": "mode", "type": "enum", "values": ["calm", "angry"], "default": "angry"}]},
  "refuse": {"cost": {"gold": 10}},
  "spin": {"fn": "cmd_spin"}
})J";
static const char* kCmdScript = R"(
    function on_command(player, id, args)
      if id == "refuse" then return false end
      game.add_var("n_" .. id, 1)
      game.set_var("last_player", player)
      game.set_var("power", args.power)
      game.set_var("units", #args.units)
      game.set_var("angry", args.mode == "angry" and 1 or 0)
      game.set_var("wx", args.where.x)
      for _, h in ipairs(args.units) do game.order(h, "move", args.where.x, args.where.z) end
    end
    function cmd_spin(player) while true do end end
)";
static std::unique_ptr<Simulation> cmdSim() {
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    rules.set("commands", Json::parse(kCmdRules));
    rules.set("scripts", Json::parse(R"(["scripts/c.lua"])"));
    Json src = Json::object(); src.set("scripts/c.lua", Json::string(kCmdScript));
    rules.set("$scriptSources", src);
    auto sim = std::make_unique<Simulation>(SimConfig{}, std::make_unique<game::GameCore>());
    sim->setup(rules, Json::parseFile(kSkirmish + "/maps/valley.json"));
    return sim;
}
TEST(script_g1_commands) {
    auto a = cmdSim();
    auto& m = mod(*a);
    auto* se = m.scripts();
    CHECK(se->commands().size() == 3 && se->commands()[0].id == "rally" && se->findCommand("spin") == 2);   // sorted by id
    CHECK(se->commands()[0].pick == 0 && se->commands()[0].args[2].def == 1);
    Entity hall = findType(*a, "townhall", 1);
    const Vec3 hp = a->world().get<Transform>(hall).pos;
    Entity f1 = m.spawn(*a, uint16_t(m.rules().findType("footman")), 1, hp + Vec3{Real::fromInt(3), Real{}, Real{}});
    Entity enemy = m.spawn(*a, uint16_t(m.rules().findType("footman")), 2, hp + Vec3{Real::fromInt(5), Real{}, Real{}});
    auto rally = [&](uint8_t p, std::vector<Entity> units, int64_t power, int64_t mode = 1) {
        Command c; c.player = p; c.type = game::kCmdScript; c.param = 0; c.units = std::move(units);
        c.args = {q16((hp.x + Real::fromInt(6))), q16(hp.z), power, mode};
        a->submit(c);
    };
    auto& vars = game::triggerState(a->world()).vars;
    const Real g0 = gold(*a, 1);
    rally(1, {f1, enemy, hall}, 2);                       // the enemy unit and the hall are dropped
    for (int i = 0; i < 3; ++i) a->step();
    CHECK(vars["n_rally"] == Real::fromInt(1) && vars["power"] == Real::fromInt(2) && vars["units"] == Real::fromInt(1));
    CHECK(vars["angry"] == Real::fromInt(1) && vars["last_player"] == Real::fromInt(1) && vars["wx"] == hp.x + Real::fromInt(6));
    CHECK(gold(*a, 1) == g0 - Real::fromInt(50));
    CHECK(se->commandCooldown(*a, 1, 0) > Real{});
    rally(1, {f1}, 2);                                    // cooldown (2 s)
    for (int i = 0; i < 3; ++i) a->step();
    CHECK(vars["n_rally"] == Real::fromInt(1));
    for (int i = 0; i < 50; ++i) a->step();
    rally(1, {f1}, 9);                                    // out of range
    rally(1, {enemy}, 1);                                 // no own footman: refused
    { Command c; c.player = 1; c.type = game::kCmdScript; c.param = 0; c.units = {f1}; c.args = {1, 2}; a->submit(c); }   // arg count
    { Command c; c.player = 1; c.type = game::kCmdScript; c.param = 7; a->submit(c); }                                  // unknown index
    for (int i = 0; i < 3; ++i) a->step();
    CHECK(vars["n_rally"] == Real::fromInt(1));
    rally(1, {f1}, 3, 0);
    for (int i = 0; i < 3; ++i) a->step();
    CHECK(vars["n_rally"] == Real::fromInt(2) && vars["power"] == Real::fromInt(3) && vars["angry"] == Real{});
    CHECK(a->world().get<game::Orders>(f1).queue.size() == 1);
    const Real g1 = gold(*a, 1);
    { Command c; c.player = 1; c.type = game::kCmdScript; c.param = se->findCommand("refuse"); a->submit(c); }
    // player 2 burns its own budget in the same tick: player 1's command still runs
    { Command c; c.player = 2; c.type = game::kCmdScript; c.param = se->findCommand("spin"); a->submit(c); }
    for (int i = 0; i < 52; ++i) a->step();
    rally(1, {f1}, 1);
    { Command c; c.player = 2; c.type = game::kCmdScript; c.param = se->findCommand("spin"); a->submit(c); }
    for (int i = 0; i < 3; ++i) a->step();
    CHECK(gold(*a, 1) == g1 - Real::fromInt(50));       // refuse: nothing paid; rally paid
    CHECK(vars["n_rally"] == Real::fromInt(3) && vars["n_refuse"] == Real{});
    CHECK(scriptLogHas(*a, "instruction budget exceeded"));
    // wire format: args survive replay / network encoding
    Command c; c.player = 1; c.type = game::kCmdScript; c.param = 0; c.units = {f1}; c.args = {-5, 1 << 20, 3, 0};
    ByteWriter bw; writeCommand(bw, c);
    ByteReader br(bw.buf.data(), bw.buf.size());
    Command back = readCommand(br);
    CHECK(back == c);
    Command plain; plain.type = game::kCmdStop; ByteWriter bw2; writeCommand(bw2, plain);
    ByteReader br2(bw2.buf.data(), bw2.buf.size());
    CHECK(readCommand(br2) == plain && bw2.buf.size() + 8 + 4 + 32 == bw.buf.size());
    // determinism with commands, rollback and the cooldown table
    auto b = cmdSim();
    auto c2 = cmdSim();
    for (auto* s : {b.get(), c2.get()}) {
        Entity h = findType(*s, "townhall", 1);
        Entity f = mod(*s).spawn(*s, uint16_t(mod(*s).rules().findType("footman")), 1, s->world().get<Transform>(h).pos + Vec3{Real::fromInt(3), Real{}, Real{}});
        Command k; k.player = 1; k.type = game::kCmdScript; k.param = 0; k.units = {f};
        k.args = {q16((hp.x + Real::fromInt(6))), q16(hp.z), 2, 1};
        s->submit(k);
    }
    for (int i = 0; i < 10; ++i) { b->step(); c2->step(); }
    CHECK(b->checksum() == c2->checksum());
    std::string bytes = b->serialize(), err;
    auto d = cmdSim();
    CHECK(d->deserialize(bytes, &err) && d->checksum() == b->checksum());
    CHECK(mod(*d).scripts()->commandCooldown(*d, 1, 0) > Real{});
}

TEST(script_g1_view_send) {   // view.send encodes by name; the simulation runs it like a card click
    auto sim = cmdSim();
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    rules.set("commands", Json::parse(kCmdRules));
    rules.set("viewScripts", Json::parse(R"(["scripts/view/v.lua"])"));
    rules.set("$scriptSources", Json::parse(R"J({"scripts/view/v.lua":
        "local sent = false\nview.on_frame(function() if sent then return end sent = true\nlocal f = game.units{owner = 1, type = 'footman'}[1]\nlocal h = game.units{owner = 1, type = 'townhall'}[1]\nlocal x, z = game.pos(h)\nview.send('rally', {where = {x = x + 2, z = z}, power = 3, mode = 'calm', units = {f}}) end)"})J"));
    Json map = Json::parseFile(kSkirmish + "/maps/valley.json");
    Entity hall = findType(*sim, "townhall", 1);
    mod(*sim).spawn(*sim, uint16_t(mod(*sim).rules().findType("footman")), 1, sim->world().get<Transform>(hall).pos + Vec3{Real::fromInt(3), Real{}, Real{}});
    game::ViewScripts vs;
    CHECK(vs.load(*sim, rules, map, 1));
    vs.update(*sim, 0.016f);
    auto cmds = vs.takeCommands();
    CHECK(cmds.size() == 1 && cmds[0].type == game::kCmdScript && cmds[0].args.size() == 4 && cmds[0].args[2] == 3 && cmds[0].args[3] == 0);
    for (auto& e : vs.log()) if (e.error) std::printf("  view log: %s\n", e.text.c_str());
    for (auto& c : cmds) { c.player = 1; sim->submit(c); }
    for (int i = 0; i < 3; ++i) sim->step();
    CHECK(game::triggerState(sim->world()).vars["n_rally"] == Real::fromInt(1));
}


// Native extensions share the same snapshot/save/replay path as Lua and RTS state.
namespace {
struct NativeProbe {
    static aiverse::SystemAccess tickAccess() { return game::nativeOpsAccess(game::NativeOps::None); }   // tick: own state and rng
    static void setup(game::GameCore&, Simulation&, game::NativeState& s, const Json& cfg) {
        s.values["value"] = cfg.getInt("initial", 2);
        s.arrays["history"] = {7, 9};
    }
    static void tick(game::GameCore&, Simulation& sim, game::NativeState& s) {
        s.values["value"] += sim.rng().next() % 7;
        s.arrays["history"].push_back(sim.tick());
    }
    static void command(game::GameCore&, Simulation&, game::NativeState& s, const Command& c) {
        if (c.param < 0 || c.param > 10) return;
        s.values["commands"] += c.param;
    }
};
std::unique_ptr<game::NativeModule> nativeProbe() { return game::NativeModule::bind<NativeProbe>(); }
// openLua: a pure Lua library of the module, visible to the scripts from their first line
struct NativeLuaProbe {
    static void setup(game::GameCore&, Simulation&, game::NativeState&, const Json&) {}
    static void openLua(lua_State* L) {
        static const luaL_Reg fns[] = {{"twice", [](lua_State* S) -> int {
            if (!lua_isinteger(S, 1)) return luaL_error(S, "twice: integer expected");
            lua_pushinteger(S, lua_tointeger(S, 1) * 2); return 1; }}, {nullptr, nullptr}};
        luaL_newlib(L, fns);
        lua_setglobal(L, "probe_native");
    }
};
std::unique_ptr<game::NativeModule> nativeLuaProbe() { return game::NativeModule::bind<NativeLuaProbe>(); }
std::unique_ptr<Simulation> nativeSim(const std::string& list, uint32_t version = 1, bool lua = true) {
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    rules.set("nativeModules", Json::parse(list));
    if (lua) {
        rules.set("scripts", Json::parse(R"(["test.lua"])"));
        rules.set("$scriptSources", Json::parse(R"json({"test.lua":"every(1, function() state.n = (state.n or 0) + 1 end)"})json"));
    }
    std::vector<game::NativeDefinition> defs{{"probe", version, nativeProbe}, {"other", 1, nativeProbe}};
    auto sim = std::make_unique<Simulation>(SimConfig{}, std::make_unique<game::GameCore>(std::move(defs)));
    sim->setup(rules, Json::parseFile(kSkirmish + "/maps/valley.json"));
    return sim;
}
const char* kNativeProbe = R"([{"id":"probe","command":32768,"config":{"initial":5}}])";
}
TEST(native_modules_rollback_save_lua_commands) {
    auto a = nativeSim(kNativeProbe), b = nativeSim(kNativeProbe);
    Command c; c.tick = 1; c.type = 32768; c.player = 1; c.param = 3; c.seq = 1;
    a->inject(c); b->inject(c);
    c.player = 0; c.seq = 2; a->inject(c); b->inject(c); // invalid player
    c.player = 1; c.param = -1; c.seq = 3; a->inject(c); b->inject(c); // invalid payload
    c.param = 8; c.type = 32769; c.seq = 4; a->inject(c); b->inject(c); // unassigned command
    SimSnapshot before; a->saveState(before);
    for (int i = 0; i < 30; ++i) { a->step(); b->step(); CHECK(a->checksum() == b->checksum()); }
    CHECK(a->world().resource<game::NativeStore>()->modules[0].values.at("commands") == 3);
    CHECK(mod(*a).scripts()->hasUserScripts() && mod(*a).scripts()->errorCount() == 0);
    const auto expected = a->checksum();
    auto replay = nativeSim(kNativeProbe);
    for (const auto& executed : a->executedCommands()) replay->inject(executed);
    for (int i = 0; i < 30; ++i) replay->step();
    CHECK(replay->checksum() == expected);
    const auto saved = a->serialize(); CHECK(!saved.empty());
    a->loadState(before);
    for (int i = 0; i < 30; ++i) a->step();
    CHECK(a->checksum() == expected);
    auto restored = nativeSim(kNativeProbe);
    std::string err;
    CHECK(restored->deserialize(saved, &err)); CHECK(restored->checksum() == expected);
    for (int i = 0; i < 25; ++i) { restored->step(); a->step(); CHECK(restored->checksum() == a->checksum()); }
    auto different = nativeSim(kNativeProbe, 2);
    CHECK(!different->deserialize(saved, &err));
    auto config = nativeSim(R"([{"id":"probe","command":32768,"config":{"initial":6}}])");
    CHECK(!config->deserialize(saved, &err));
    auto plain = nativeSim("[]"); CHECK(!plain->deserialize(saved, &err));
    auto damaged = nativeSim(kNativeProbe); CHECK(!damaged->deserialize(saved.substr(0, saved.size() / 2), &err));
}
TEST(native_modules_lua_functions) {
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    rules.set("scripts", Json::parse(R"(["test.lua"])"));
    rules.set("$scriptSources", Json::parse(R"json({"test.lua":"local twice = probe_native.twice\nassert(twice(21) == 42 and not pcall(twice, 'x'))\nevery(1, function() state.n = twice(state.n or 1) end)"})json"));
    auto make = [&](const char* list) {
        rules.set("nativeModules", Json::parse(list));
        std::vector<game::NativeDefinition> defs{{"luaprobe", 1, nativeLuaProbe}, {"probe", 1, nativeProbe}};
        auto sim = std::make_unique<Simulation>(SimConfig{}, std::make_unique<game::GameCore>(std::move(defs)));
        sim->setup(rules, Json::parseFile(kSkirmish + "/maps/valley.json"));
        return sim;
    };
    auto a = make(R"([{"id":"luaprobe"}])"), b = make(R"([{"id":"luaprobe"}])");
    for (int i = 0; i < 5; ++i) { a->step(); b->step(); }
    CHECK(mod(*a).scripts()->errorCount() == 0 && a->checksum() == b->checksum());
    auto none = make(R"([{"id":"probe"}])");   // compiled but not listed: no library
    CHECK(mod(*none).scripts()->errorCount() > 0);
}
TEST(native_modules_validation_and_isolation) {
    for (const auto* bad : {"{}", R"([{}])", R"([{"id":"missing"}])", R"([{"id":"probe"},{"id":"probe"}])",
         R"([{"id":"probe","config":[]}])", R"([{"id":"probe","command":12}])",
         R"([{"id":"probe","command":32768.5}])", R"([{"id":"probe","command":65536}])",
         R"([{"id":"probe","command":32768},{"id":"other","command":32768}])"}) {
        bool failed = false;
        try { auto s = nativeSim(bad); } catch (const std::runtime_error&) { failed = true; }
        CHECK(failed);
    }
    auto a = nativeSim(R"([{"id":"probe"},{"id":"other","config":{"initial":8}}])");
    auto& states = a->world().resource<game::NativeStore>()->modules;
    CHECK(states.size() == 2 && states[0].values.at("value") == 2 && states[1].values.at("value") == 8);
    auto hash = a->checksum(); states[1].arrays["history"].push_back(100); CHECK(hash != a->checksum());
    auto empty = nativeSim("[]", 1, false);
    auto plain = makeSim(kSkirmish, "maps/valley.json", 1);
    CHECK(empty->checksum() == plain->checksum());
    CHECK(empty->serialize() == plain->serialize());
    CHECK(!empty->world().resource<game::NativeStore>());
}

TEST(script_g2_view_ui) {   // view scripts drive the script UI: ui.set / open / close / on, view.state(), UI send
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    rules.set("commands", Json::parse(kCmdRules));
    rules.set("scripts", Json::parse(R"(["scripts/c.lua"])"));
    rules.set("viewScripts", Json::parse(R"(["scripts/view/v.lua"])"));
    Json src = Json::object();
    src.set("scripts/c.lua", Json::string(std::string(kCmdScript) + "\nfunction on_start() state.score = {[1] = 7}; state.name = 'x' end\n"));
    src.set("scripts/view/v.lua", Json::string(R"(
        ui.open("war", {title = "War"})
        local clicks = 0
        ui.on("hide", function(args) clicks = clicks + 1; ui.close("war"); ui.set("arg", args[1]) end)
        view.on_frame(function(dt)
          local s = view.state()
          ui.set("score", (s.score or {})[1] or -1)
          ui.set("half", 0.5)
          ui.set("list", {1, 2, {a = "b"}})
          ui.set("clicks", clicks)
        end)
    )"));
    rules.set("$scriptSources", src);
    Json map = Json::parseFile(kSkirmish + "/maps/valley.json");
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>());
    sim.setup(rules, map);
    sim.step(); sim.step();
    const uint64_t c0 = sim.checksum();
    game::ViewScripts vs;
    CHECK(vs.load(sim, rules, map, 1));
    vs.update(sim, 0.016f);
    {   // view.state() flushed the simulation's `state` early: outcomes and checksums are unchanged
        Simulation ref(SimConfig{}, std::make_unique<game::GameCore>());
        ref.setup(rules, map);
        ref.step(); ref.step();
        CHECK(ref.checksum() == sim.checksum() && c0 == sim.checksum());
    }
    auto rq = vs.takeUiRequests();
    CHECK(rq.size() == 5 && rq[0].kind == game::UiRequest::Open && rq[0].key == "war" && rq[0].value.getStr("title") == "War");
    std::map<std::string, Json> vals;
    for (auto& r : rq) if (r.kind == game::UiRequest::Set) vals[r.key] = r.value;
    CHECK(vals["score"].integer() == 7 && vals["half"].toDouble() == 0.5 && vals["list"].size() == 3 && vals["list"][2].getStr("a") == "b");
    vs.update(sim, 0.016f);
    CHECK(vs.takeUiRequests().empty());                   // unchanged values are not resent
    vs.uiEvent(sim, "hide", Json::parse("[42]"));
    vs.update(sim, 0.016f);
    rq = vs.takeUiRequests();
    CHECK(rq.size() == 3 && rq[0].kind == game::UiRequest::Close);
    for (auto& r : rq) if (r.kind == game::UiRequest::Set) vals[r.key] = r.value;
    CHECK(vals["arg"].integer() == 42 && vals["clicks"].integer() == 1);
    // a UI button sends a script command (args by name, points as {x, z})
    Entity hall = findType(sim, "townhall", 1);
    Entity f = mod(sim).spawn(sim, uint16_t(mod(sim).rules().findType("footman")), 1, sim.world().get<Transform>(hall).pos + Vec3{Real::fromInt(3), Real{}, Real{}});
    const Vec3 hp = sim.world().get<Transform>(hall).pos;
    Json a = Json::object();
    Json where = Json::object(); where.set("x", Json::number(hp.x + Real::fromInt(2))); where.set("z", Json::number(hp.z));
    a.set("where", where); a.set("mode", Json::string("calm"));
    Json units = Json::array(); units.push(Json::number(int64_t(f.packed()))); a.set("units", units);
    CHECK(vs.send(sim, "rally", a));
    CHECK(!vs.send(sim, "nope", a));
    auto cmds = vs.takeCommands();
    CHECK(cmds.size() == 1 && cmds[0].args.size() == 4 && cmds[0].args[3] == 0 && cmds[0].units.size() == 1);
    for (auto& c : cmds) { c.player = 1; sim.submit(c); }
    for (int i = 0; i < 3; ++i) sim.step();
    CHECK(game::triggerState(sim.world()).vars["n_rally"] == Real::fromInt(1));
    int errs = 0;
    for (auto& e : vs.log()) if (e.error && e.text.find("nope") == std::string::npos) { ++errs; std::printf("  view log: %s\n", e.text.c_str()); }
    CHECK(errs == 0);
}

TEST(script_g12_events_and_hooks) {   // every GameEvent in Lua; before_damage / before_command / can_train / can_build / can_cast
    const char* src = R"(
        state.ev = {}
        on("gathered", function(e) state.ev.gathered = (state.ev.gathered or 0) + 1; state.res = e.resource end)
        on("train_started", function(e) state.ev.train = (state.ev.train or 0) + 1; state.tt = e.unit_type end)
        on("attack", function(e) state.ev.attack = (state.ev.attack or 0) + 1 end)
        function before_damage(e)
          state.hits = (state.hits or 0) + 1
          if game.type_of(e.unit) == "townhall" then return 0 end      -- halls take no damage
          return e.amount * 2
        end
        function before_command(player, c)
          if c.type == "stop" and player == 2 then return false, "no stopping" end
        end
        function can_train(player, type, producer)
          if type == "footman" and player == 1 then return false, "footmen are banned" end
        end
        function can_build(player, type, x, z, builder) if type == "farm" then return false end end
        function can_cast() return true end
    )";
    auto sim = scriptSim({{"scripts/h.lua", src}});
    auto& m = mod(*sim);
    auto* se = m.scripts();
    using SE = game::ScriptEngine;
    CHECK(se->hooks() == (SE::kHookDamage | SE::kHookCommand | SE::kHookBuild | SE::kHookTrain | SE::kHookCast));
    World& w = sim->world();
    Entity hall = findType(*sim, "townhall", 1);
    Entity f = m.spawn(*sim, uint16_t(m.rules().findType("footman")), 1, w.get<Transform>(hall).pos + Vec3{Real::fromInt(3), Real{}, Real{}});
    sim->step();
    const Real hp0 = w.get<game::Unit>(f).hp, hall0 = w.get<game::Unit>(hall).hp;
    m.dealDamage(*sim, f, Real::fromInt(5), 0, kNullEntity, 2);
    m.dealDamage(*sim, hall, Real::fromInt(50), 0, kNullEntity, 2);
    CHECK(hp0 - w.get<game::Unit>(f).hp == Real::fromInt(6));    // 5 - armor 2, doubled
    CHECK(w.get<game::Unit>(hall).hp == hall0);
    // can_train: footmen refused for player 1 with a message; peasants fine
    auto queued = [&]() { auto* p = w.tryGet<game::Production>(hall); return p ? p->queue.size() : size_t(0); };
    Command tr; tr.player = 1; tr.type = game::kCmdTrain; tr.units = {hall}; tr.param = m.rules().findType("peasant");
    sim->submit(tr);
    for (int i = 0; i < 6; ++i) sim->step();
    const size_t q1 = queued();
    CHECK(q1 >= 1);
    // before_command veto for player 2's stop: their unit keeps its order
    Entity e2 = m.spawn(*sim, uint16_t(m.rules().findType("footman")), 2, w.get<Transform>(hall).pos + Vec3{Real::fromInt(8), Real{}, Real{}});
    sim->step();
    Command mv; mv.player = 2; mv.type = game::kCmdMove; mv.units = {e2}; mv.point = w.get<Transform>(e2).pos + Vec3{Real::fromInt(6), Real{}, Real{}};
    sim->submit(mv);
    for (int i = 0; i < 6; ++i) sim->step();
    Command st; st.player = 2; st.type = game::kCmdStop; st.units = {e2};
    sim->submit(st);
    for (int i = 0; i < 6; ++i) sim->step();
    CHECK(!w.get<game::Orders>(e2).queue.empty());
    auto& msgs = game::triggerState(sim->world()).messages;
    CHECK(std::find(msgs.begin(), msgs.end(), "no stopping") != msgs.end());
    // can_build: farms refused at order time
    Entity peasant;
    w.each<game::Unit, Owner>([&](Entity e, game::Unit& u, Owner& o) { if (o.player == 1 && m.rules().types[u.type].id == "peasant" && !peasant.valid()) peasant = e; });
    if (peasant.valid()) {
        Command b; b.player = 1; b.type = game::kCmdBuild; b.units = {peasant}; b.param = m.rules().findType("farm");
        b.point = w.get<Transform>(hall).pos + Vec3{Real::fromInt(6), Real{}, Real::fromInt(6)};
        sim->submit(b);
        for (int i = 0; i < 6; ++i) sim->step();
        auto* o = w.tryGet<game::Orders>(peasant);
        CHECK(!o || o->queue.empty() || o->queue.front().type != game::OrderType::Build);
    }
    // the footman train is refused with its reason
    Command tf = tr; tf.param = m.rules().findType("footman");
    Entity rax = m.spawn(*sim, uint16_t(m.rules().findType("barracks")), 1, w.get<Transform>(hall).pos + Vec3{Real::fromInt(-8), Real{}, Real{}});
    tf.units = {rax};
    sim->submit(tf);
    for (int i = 0; i < 6; ++i) sim->step();
    CHECK(!w.tryGet<game::Production>(rax) || w.get<game::Production>(rax).queue.empty());
    CHECK(std::find(msgs.begin(), msgs.end(), "footmen are banned") != msgs.end());
    {   // peasants go mining: "gathered" events
        Entity mine;
        w.each<game::Unit>([&](Entity e, game::Unit& u) { if (!mine.valid() && m.rules().types[u.type].id == "goldmine") mine = e; });
        Command g; g.player = 1; g.type = game::kCmdGather; g.target = mine;
        w.each<game::Unit, Owner>([&](Entity e, game::Unit& u, Owner& o) { if (o.player == 1 && m.rules().types[u.type].id == "peasant") g.units.push_back(e); });
        CHECK(mine.valid() && !g.units.empty());
        sim->submit(g);
    }
    for (int i = 0; i < 1200; ++i) sim->step();
    sim->checksum();
    const std::string& stb = w.resource<game::ScriptStore>()->state;
    CHECK(game::script::blobHasKey(stb, "res") && game::script::blobHasKey(stb, "tt") && game::script::blobHasKey(stb, "hits"));
    for (auto& e : se->log()) if (e.error) std::printf("  log: %s\n", e.text.c_str());
    CHECK(se->errorCount() == 0);
    // games without hooks: no hook bits (zero cost)
    auto plain = scriptSim({{"scripts/p.lua", "on('tick', function() end)"}});
    CHECK(mod(*plain).scripts()->hooks() == 0);
}


// ---- script commands: rules "mapClick" (a plain map click / tap sends the game's tap command; OpenWar port)
TEST(script_command_map_click) {
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    rules.set("commands", Json::parse(R"J({
      "tap":  {"mapClick": true, "args": [{"name": "at", "type": "point"}]},
      "bad":  {"mapClick": true, "args": [{"name": "n", "type": "int"}]},
      "sel":  {"mapClick": true, "targets": ["footman"], "args": [{"name": "at", "type": "point"}]}})J"));
    rules.set("scripts", Json::parse(R"(["scripts/c.lua"])"));
    Json src = Json::object();
    src.set("scripts/c.lua", Json::string("function on_command(p, id, a) if id == 'tap' then game.set_var('tap_x', a.at.x) end end"));
    rules.set("$scriptSources", src);
    auto sim = std::make_unique<Simulation>(SimConfig{}, std::make_unique<game::GameCore>());
    sim->setup(rules, Json::parseFile(kSkirmish + "/maps/valley.json"));
    auto* se = mod(*sim).scripts();
    CHECK(se != nullptr);
    if (!se) return;
    const auto& cs = se->commands();
    const int tap = game::mapClickCommand(cs);
    CHECK(tap >= 0 && cs[size_t(tap)].id == "tap");
    for (const auto& d : cs) if (d.id != "tap") CHECK(!d.mapClick);   // no point / needs a selection: refused at load
    // the host sends it like any script command: point as raw fx x, z
    Command c; c.type = game::kCmdScript; c.player = 1; c.param = tap;
    c.args = {q16(Real::fromInt(7)), q16(Real::fromInt(9))};
    sim->submit(c);
    for (int i = 0; i < 3; ++i) sim->step();
    CHECK(game::triggerState(sim->world()).vars["tap_x"] == Real::fromInt(7));
}

// OpenWar presentation hooks (agent-openwar): game.json "playerColors", flat lighting, view camera API
TEST(view_selection_request_is_local_and_bounded) {
    Json rules = Json::parse(R"({"types":{"scout":{"health":{"max":10}}},"viewScripts":["scripts/view/select.lua"]})");
    Json sources = Json::object();
    sources.set("scripts/view/select.lua", Json::string(R"LUA(
view.on_frame(function()
 local e = game.units{owner=1,type='scout'}[1]
 view.select({e})
 view.select_add(e)
 assert(#view.selection() == 1)
end)
)LUA"));
    rules.set("$scriptSources", sources);
    Json map = Json::parse(flatMap(8,8,R"(,"entities":[{"type":"scout","owner":1,"pos":[3,3]}])"));
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>()); sim.setup(rules, map);
    Entity scout;
    sim.world().each<game::Unit>([&](Entity e, game::Unit&) { scout = e; });
    game::ViewScripts view; CHECK(view.load(sim, rules, map, 1));
    view.setSelection({}); view.update(sim, .016f);
    std::vector<Entity> requested;
    CHECK(view.takeSelectionRequest(requested));
    CHECK(requested.size() == 1 && requested[0] == scout);
    CHECK(!view.takeSelectionRequest(requested));
}

TEST(openwar_player_colors_flat_lighting_view_camera) {
    // playerColors: hex / 0..1 / 0..255 entries, null keeps the default, errors are reported, reset on reload
    const render::float4 def1 = game::overlayPlayerColor(1);
    CHECK(game::configurePlayerColors(Json::parse(R"(["#787878", [239, 101, 88], null, [0.5, 0.25, 1]])")).empty());
    CHECK(std::abs(game::overlayPlayerColor(0).x - 120.0f / 255) < 1e-4f && std::abs(game::overlayPlayerColor(1).y - 101.0f / 255) < 1e-4f);
    CHECK(game::overlayPlayerColor(2).x == game::overlayPlayerColor(2).x && std::abs(game::overlayPlayerColor(3).z - 1) < 1e-4f);
    CHECK(!game::configurePlayerColors(Json::parse(R"(["nope"])")).empty());
    CHECK(game::configurePlayerColors(Json{}).empty() && game::overlayPlayerColor(1).x == def1.x);
    // lighting: day palette override, fog density, tonemap switch (map wins over game)
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    const game::Rules r = game::loadRules(rules);
    {
        game::GameLights L; L.init(r);
        L.configure(Json::parse(R"({"day": {"sun": [1, 1, 1], "sky": [1, 1, 1], "ground": [1, 1, 1], "sunK": 0}, "fogDensity": 0, "tonemap": false})"), Json{}, Json{});
        render::Lighting l; L.updateSky(l, 0);
        CHECK(l.sunIntensity == 0 && l.skyColor.x == 1 && l.groundColor.z == 1 && l.fogDensity == 0 && !l.tonemap);
        L.configure(Json::parse(R"({"tonemap": false})"), Json::parse(R"({"tonemap": true})"), Json{});
        render::Lighting l2; L.updateSky(l2, 0); CHECK(l2.tonemap);
    }
    { game::GameLights L; L.init(r); render::Lighting l; L.updateSky(l, 0); CHECK(l.tonemap && l.fogDensity == render::Lighting{}.fogDensity); }
    // view.camera() / view.set_camera{}: read the host camera, request a partial change, reject bad values
    rules.set("viewScripts", Json::parse(R"(["scripts/view/cam.lua"])"));
    Json sources = Json::object(); sources.set("scripts/view/cam.lua", Json::string(R"LUA(
view.on_frame(function()
 local c = view.camera()
 assert(c.width == 720 and c.height == 1280 and c.ortho and c.zoom == 40 and c.pitch == 34)
 view.set_camera{x = c.x + 1, zoom = 71}
 view.set_camera{yaw = 180}
 assert(not pcall(view.set_camera, {zoom = -1}))
end)
)LUA")); rules.set("$scriptSources", sources);
    Json map = Json::parseFile(kSkirmish + "/maps/valley.json");
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>()); sim.setup(rules, map);
    game::ViewScripts view; CHECK(view.load(sim, rules, map, 1));
    game::ViewCamera vc; vc.x = 10; vc.z = 20; vc.zoom = 40; vc.pitch = 34; vc.width = 720; vc.height = 1280; vc.ortho = true;
    view.setCamera(vc); view.update(sim, .016f);
    game::ViewCameraRequest cr{};
    CHECK(view.takeCameraRequest(cr));
    CHECK(cr.x == 11 && cr.zoom == 71 && cr.yaw == 180 && std::isnan(cr.z) && std::isnan(cr.pitch));
    CHECK(!view.takeCameraRequest(cr));
    for (auto& e : view.log()) std::printf("  view log: %s\n", e.text.c_str());
    // categorical cell layer: cells / density / palette / border options, set_cells length check, view-only
    Json rules2 = Json::parseFile(kSkirmish + "/rules.json");
    rules2.set("viewScripts", Json::parse(R"(["scripts/view/cells.lua"])"));
    Json src2 = Json::object(); src2.set("scripts/view/cells.lua", Json::string(R"LUA(
local layer = view.paint_layer{bounds = {0, 0, 4, 2}, cells = {width = 4, height = 2}, density = 3, borderWidth = .55, borderColor = {1, 1, 1}, outside = 255}
layer:set_cells(string.char(1, 1, 2, 2, 9, 9, 255, 255))
layer:set_palette{[1] = {1, 0, 0}, [255] = {0, .5, 1}}
assert(not pcall(layer.set_cells, layer, "abc"))
assert(not pcall(view.paint_layer, {bounds = {0, 0, 4, 2}, cells = {width = 0, height = 2}}))
assert(not pcall(view.paint_layer, {bounds = {0, 0, 4, 2}, cells = {width = 4, height = 2}, density = 5}))
)LUA")); rules2.set("$scriptSources", src2);
    Simulation sim2(SimConfig{}, std::make_unique<game::GameCore>()); sim2.setup(rules2, map);
    const auto before = sim2.checksum();
    game::ViewScripts v2; CHECK(v2.load(sim2, rules2, map, 1));
    for (auto& e : v2.log()) std::printf("  cells log: %s\n", e.text.c_str());
    CHECK(v2.log().empty());
    auto& layers = v2.paintLayers()->layers; CHECK(layers.size() == 1);
    if (!layers.empty()) {
        const auto& l = layers.begin()->second;
        CHECK(l.categorical && l.cellsW == 4 && l.cellsH == 2 && l.density == 3 && l.cells.size() == 8 && l.cells[4] == 9 && l.cells[7] == 255);
        CHECK(l.palette[4] == 255 && l.palette[5] == 0 && l.palette[255 * 4 + 1] == 128 && std::abs(l.borderWidth - .55f) < 1e-5f && l.outside == 255);
    }
    CHECK(sim2.checksum() == before);
}

TEST(view_to_screen_and_draw_canvas) {
    // view.to_screen projects with the host camera (and follows view.set_camera at once); view.draw collects
    // screen-space triangle batches per image / layer, validates its input and never touches the simulation
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    rules.set("viewScripts", Json::parse(R"(["scripts/view/canvas.lua"])"));
    Json sources = Json::object(); sources.set("scripts/view/canvas.lua", Json::string(R"LUA(
view.on_frame(function()
 local x, y, on = view.to_screen(10, 20)
 assert(on and math.abs(x - 360) < .01 and math.abs(y - 640) < .01, x .. ' ' .. y)
 local _, y2 = view.to_screen(10, 21)                -- one cell to the south is lower on the screen
 assert(y2 > y)
 local _, _, off = view.to_screen(1000, 20)
 assert(not off)
 view.set_camera{x = 11}
 local x3 = view.to_screen(10, 20)                   -- the request applies to later projections of this frame
 assert(x3 < 360)
 view.draw({0, 0, 0xff0000ff, 10, 0, 0xff0000ff, 0, 10, 0xff0000ff})
 view.draw({0, 0, 0x00ff00ff, 10, 0, 0x00ff00ff, 0, 10, 0x00ff00ff})          -- merged into the batch above
 view.draw({0, 0, 0, 0, -1, 1, 0, 1, 0, -1, 0, 1, 0, 1, -1}, {image = 'ui/x.png', layer = -2})
 assert(not pcall(view.draw, {1, 2, 3, 4}))
 assert(not pcall(view.draw, {0, 0, 1, 0 / 0, 0, 1, 0, 0, 1}))
 view.notice('ran')
end)
)LUA")); rules.set("$scriptSources", sources);
    Json map = Json::parseFile(kSkirmish + "/maps/valley.json");
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>()); sim.setup(rules, map);
    const auto before = sim.checksum();
    game::ViewScripts view; CHECK(view.load(sim, rules, map, 1));
    game::ViewCamera vc; vc.x = 10; vc.z = 20; vc.zoom = 40; vc.pitch = 34; vc.width = 720; vc.height = 1280; vc.ortho = true;
    vc.view.target = {10, 0, 20}; vc.view.pitch = 34 / 57.29578f; vc.view.ortho = true; vc.view.distance = 40;
    vc.screenW = 720; vc.screenH = 1280;
    view.setCamera(vc); view.update(sim, .016f);
    for (auto& e : view.log()) std::printf("  view log: %s\n", e.text.c_str());
    CHECK(view.log().empty());
    auto draws = view.takeDraws();
    CHECK(view.takeRequests().size() == 1);
    CHECK(draws.size() == 2);
    if (draws.size() == 2) {
        CHECK(draws[0].image.empty() && draws[0].layer == 0 && draws[0].verts.size() == 6 && draws[0].verts[3].rgba == 0x00ff00ffu);
        CHECK(draws[1].image == "ui/x.png" && draws[1].layer == -2 && draws[1].verts.size() == 3 && draws[1].verts[1].u == 1 && draws[1].verts[2].rgba == 0xffffffffu);
    }
    CHECK(view.takeDraws().empty());
    view.setCamera(vc); view.update(sim, .016f); CHECK(view.takeDraws().size() == 2);   // one frame's batches, not accumulated
    CHECK(sim.checksum() == before);
}

TEST(view_draw_transform) {
    // view.draw{transform = {xx, xy, yx, yy, ox, oy}}: the batch's points mapped affinely on the host side, the same
    // binary64 sum as written in Lua (a cached batch drawn under a moving camera gives the same vertices)
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    rules.set("viewScripts", Json::parse(R"(["scripts/view/tf.lua"])"));
    Json sources = Json::object(); sources.set("scripts/view/tf.lua", Json::string(R"LUA(
view.on_frame(function()
 local t = {0.1, 0.37, 1.3, -0.29, 123.456, 77.7}
 local pts = {0.3, 7.77, 1e-3, 5.5, 3.25, 9.123456789}
 view.draw({pts[1], pts[2], 1, pts[3], pts[4], 2, pts[5], pts[6], 3}, {transform = t, layer = 1})
 local v = {}
 for i = 1, 5, 2 do local x, y = pts[i], pts[i + 1]; v[#v + 1] = t[5] + x * t[1] + y * t[3]; v[#v + 1] = t[6] + x * t[2] + y * t[4]; v[#v + 1] = 0 end
 view.draw(v, {layer = 2})
 assert(not pcall(view.draw, {0, 0, 1, 0, 0, 1, 0, 0, 1}, {transform = {1, 0, 0, 1}}))
end)
)LUA")); rules.set("$scriptSources", sources);
    Json map = Json::parseFile(kSkirmish + "/maps/valley.json");
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>()); sim.setup(rules, map);
    game::ViewScripts view; CHECK(view.load(sim, rules, map, 1));
    view.update(sim, .016f);
    for (auto& e : view.log()) std::printf("  view log: %s\n", e.text.c_str());
    CHECK(view.log().empty());
    auto draws = view.takeDraws();
    CHECK(draws.size() == 2);
    if (draws.size() == 2 && draws[0].verts.size() == 3 && draws[1].verts.size() == 3)
        for (int i = 0; i < 3; ++i) CHECK(draws[0].verts[size_t(i)].x == draws[1].verts[size_t(i)].x && draws[0].verts[size_t(i)].y == draws[1].verts[size_t(i)].y);
}

TEST(view_handler_budget_per_call) {
    // every view handler call has its own instruction budget: a heavy handler no longer starves the ones after it; a call
    // over budget is aborted and skipped (logged) without disabling the handler, which is disabled only after 10 calls
    // in a row over budget (an endless loop) or on an error; ViewScripts::profile reports the cost per handler
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    rules.set("viewScripts", Json::parse(R"(["scripts/view/budget.lua"])"));
    Json sources = Json::object(); sources.set("scripts/view/budget.lua", Json::string(R"LUA(
local frame = 0
local function burn(n) local x = 0; for i = 1, n do x = x + i end; return x end
view.on_frame(function() frame = frame + 1; burn(2000000) end)                                  -- ~4M instructions
view.on_frame(function() burn(2000000); view.notice('second') end)                             -- runs too
view.on_frame(function() if frame == 2 then while true do end end; view.notice('spike') end)   -- one spike
view.on_frame(function() while true do end end)                                                -- endless
view.on_frame(function() if frame == 3 then error('bug') end; view.notice('fails') end)
)LUA")); rules.set("$scriptSources", sources);
    Json map = Json::parseFile(kSkirmish + "/maps/valley.json");
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>()); sim.setup(rules, map);
    const auto before = sim.checksum();
    game::ViewScripts view; CHECK(view.load(sim, rules, map, 1));
    auto count = [](const std::vector<game::ViewRequest>& r, const char* t) { int n = 0; for (auto& q : r) n += q.text == t; return n; };
    for (int f = 1; f <= 12; ++f) {
        view.update(sim, .016f);
        auto r = view.takeRequests();
        CHECK(count(r, "second") == 1);
        CHECK(count(r, "spike") == (f == 2 ? 0 : 1));
        CHECK(count(r, "fails") == (f < 3 ? 1 : 0));
    }
    int skipped = 0, disabled = 0;
    for (auto& e : view.log()) { skipped += e.text.find("[view handler skipped once]") != std::string::npos; disabled += e.text.find("[view handler disabled") != std::string::npos; }
    CHECK(skipped == 1 + 9);   // the spike once, the endless loop nine times before it is disabled
    CHECK(disabled == 2);      // the endless loop (10 in a row) and the error
    const game::ViewScriptProfile p = view.profile();
    CHECK(p.frames == 12 && p.handlers.size() == 5 && p.budget == 5000000);
    if (p.handlers.size() == 5) {
        CHECK(p.handlers[0].calls == 12 && !p.handlers[0].disabled && p.handlers[0].max > 3900000 && p.handlers[0].max < 5000000);
        CHECK(p.handlers[2].overruns == 1 && !p.handlers[2].disabled && p.handlers[2].calls == 12);
        CHECK(p.handlers[3].disabled && p.handlers[3].calls == 10 && p.handlers[3].overruns == 10);
        CHECK(p.handlers[4].disabled && p.handlers[4].calls == 3 && p.handlers[4].overruns == 0);
        CHECK(p.handlers[0].name.find("budget.lua:4") != std::string::npos);
    }
    CHECK(p.frameMax > 7000000);
    CHECK(sim.checksum() == before);
}

TEST(view_visual_position_follows_presented_unit) {
    Json rules = Json::parse(R"({"types":{"scout":{"health":{"max":10}}},"viewScripts":["scripts/view/follow.lua"]})");
    Json sources = Json::object();
    sources.set("scripts/view/follow.lua", Json::string(R"LUA(
view.on_frame(function()
 local hero = view.selection()[1]
 local x,z,y = view.visual_position(hero)
 if not x then return end
 local sx,sz = game.pos(hero)
 assert(fx.num(sx) == 5 and fx.num(sz) == 3)
 view.set_camera{x=x,z=z,zoom=10+y}
end)
)LUA"));
    rules.set("$scriptSources", sources);
    Json map = Json::parse(flatMap(8,8,R"(,"entities":[{"type":"scout","owner":1,"pos":[3,3]}])"));
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>()); sim.setup(rules, map);
    Entity scout;
    sim.world().each<game::Unit>([&](Entity e, game::Unit&) { scout = e; });
    CHECK(scout.valid());
    if (!scout.valid()) return;
    auto& t = sim.world().get<Transform>(scout);
    t.prevPos = t.pos;
    t.pos.x = Real::fromInt(5);
    const auto before = sim.checksum();
    game::GameScene scene;
    game::ViewScripts view; CHECK(view.load(sim, rules, map, 1));
    view.setSelection({scout});
    game::ViewCameraRequest cr{};
    auto frame = [&] { view.update(sim, 1.f / 60); return view.takeCameraRequest(cr); };
    CHECK(!frame());
    view.setVisualPositionReader([&](uint64_t key, render::float3& p) {
        const auto* o = scene.visibleObject(Entity::fromPacked(key));
        if (!o) return false;
        p = o->pos;
        return true;
    });
    for (float alpha : {0.f, .25f, .5f, .75f, 1.f}) {
        game::sceneFromSim(sim, scene, alpha, 0);
        CHECK(frame() && cr.x == 3 + 2 * alpha && cr.z == 3);
    }
    CHECK(!scene.visibleObject({scout.index, scout.gen + 1}));
    CHECK(!scene.visibleObject({}));
    CHECK(scene.objects.size() == 1);
    if (scene.objects.size() != 1) return;
    auto& object = scene.objects.front();
    object.pos = {5.25f, 2.f, 3.5f}; // final local prediction offset
    CHECK(frame() && cr.x == 5.25f && cr.z == 3.5f && cr.zoom == 12);
    object.visible = false; CHECK(!frame());
    object.visible = true; object.remembered = true; CHECK(!frame());
    object.remembered = false; object.blip = true; CHECK(!frame());
    object.blip = false; view.setVisualPositionReader({}); CHECK(!frame());
    CHECK(sim.checksum() == before);
}

TEST(view_match_script_lifetime) {
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    rules.set("viewScripts", Json::parse(R"(["scripts/view/match.lua"])"));
    Json sources = Json::object();
    sources.set("scripts/view/match.lua", Json::string(R"LUA(
ui.on("match_action", function() return true end)
view.on_frame(function()
    view.notice(tostring(view.player()))
    ui.set("match_slot", view.player())
end)
)LUA"));
    rules.set("$scriptSources", sources);
    Json map = Json::parseFile(kSkirmish + "/maps/valley.json");
    game::ViewScripts view;
    for (uint8_t slot : {2, 0}) {
        Simulation sim(SimConfig{}, std::make_unique<game::GameCore>());
        sim.setup(rules, map);
        const auto before = sim.checksum();
        CHECK(view.load(sim, rules, map, slot));
        view.attach(sim);
        CHECK(view.hasUiHandler("match_action"));
        view.update(sim, .016f);
        const auto requests = view.takeRequests();
        CHECK(requests.size() == 1 && requests[0].text == std::to_string(slot));
        CHECK(!view.takeUiRequests().empty());
        view.update(sim, .016f);
        CHECK(view.log().empty());
        view.clear();
        CHECK(!view.active() && !view.hasUiHandler("match_action"));
        CHECK(view.takeRequests().empty() && view.takeUiRequests().empty());
        CHECK(sim.checksum() == before);
    }
}

TEST(view_screen_host_state) {
    // view.screen() reports the host's screen over the match (setScreen): "playing" by default, "paused", "over";
    // reading it never touches the simulation
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    rules.set("viewScripts", Json::parse(R"(["scripts/view/screen.lua"])"));
    Json sources = Json::object(); sources.set("scripts/view/screen.lua", Json::string(R"LUA(
view.on_frame(function() view.notice(view.screen()) end)
)LUA")); rules.set("$scriptSources", sources);
    Json map = Json::parseFile(kSkirmish + "/maps/valley.json");
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>()); sim.setup(rules, map);
    const auto before = sim.checksum();
    game::ViewScripts view; CHECK(view.load(sim, rules, map, 1));
    auto noticed = [&](const char* want) {
        view.update(sim, .016f);
        auto r = view.takeRequests();
        CHECK(r.size() == 1 && r[0].text == want);
    };
    noticed("playing");
    view.setScreen("paused"); noticed("paused");
    view.setScreen("over"); noticed("over");
    view.setScreen(""); noticed("playing");
    for (auto& e : view.log()) std::printf("  view log: %s\n", e.text.c_str());
    CHECK(view.log().empty());
    CHECK(sim.checksum() == before);
}

TEST(view_script_ui_call) {
    // view.ui_call(name, ...): a synchronous call into another Lua state (the client's UI Lua) with copied values; without
    // a host (headless) or for a missing function it returns false and a message
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    rules.set("viewScripts", Json::parse(R"(["scripts/view/uc.lua"])"));
    Json sources = Json::object(); sources.set("scripts/view/uc.lua", Json::string(R"LUA(
view.on_frame(function()
 local ok, a, b, c = view.ui_call('mix.play', 'Click', {gain = .5, list = {1, 2, 3}, f = print}, 7)
 local bad, msg = view.ui_call('mix.missing')
 view.notice(tostring(ok) .. ' ' .. tostring(a) .. ' ' .. tostring(b) .. ' ' .. tostring(c) .. ' ' .. tostring(bad) .. ' ' .. tostring(msg))
end)
)LUA")); rules.set("$scriptSources", sources);
    Json map = Json::parseFile(kSkirmish + "/maps/valley.json");
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>()); sim.setup(rules, map);
    game::ViewScripts view; CHECK(view.load(sim, rules, map, 1));
    view.update(sim, .016f);
    auto r = view.takeRequests();
    CHECK(r.size() == 1 && r[0].text == "false no UI Lua state nil nil false no UI Lua state");
    lua_State* U = luaL_newstate(); luaL_openlibs(U);
    CHECK(luaL_dostring(U, R"(mix = {n = 0}
function mix.play(id, o, k) mix.n = mix.n + 1; return id .. ':' .. o.gain .. ':' .. #o.list .. ':' .. tostring(o.f), k * 2, mix.n end)") == LUA_OK);
    view.setUiCall([U](lua_State* L) { return ui::luaCallAcross(L, U); });
    view.update(sim, .016f);
    r = view.takeRequests();
    CHECK(r.size() == 1 && r[0].text == "true Click:0.5:3:nil 14 1 false ui_call: no function mix.missing");
    view.update(sim, .016f);
    lua_getglobal(U, "mix"); lua_getfield(U, -1, "n"); CHECK(lua_tointeger(U, -1) == 2); lua_pop(U, 2);
    CHECK(lua_gettop(U) == 0);
    lua_close(U);
}

TEST(view_script_sound_table) {
    // the `sound` table of view scripts: without a host every call is a harmless no-op (headless); with the client's
    // AudioScriptSound it returns voice handles and their state; never touches the simulation
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    rules.set("viewScripts", Json::parse(R"(["scripts/view/snd.lua"])"));
    Json sources = Json::object(); sources.set("scripts/view/snd.lua", Json::string(R"LUA(
local h
view.on_frame(function()
 if not h then
  h = sound.play('tone', {gain = .5, pan = -.3, pitch = 1.1, variant = 1})
  if h then sound.set(h, {gain = .4}) end
  view.notice(tostring(h ~= nil) .. ' ' .. sound.variants('tone') .. ' ' .. string.format('%.2f', sound.length('tone', 1)))
 else
  local playing, t, paused = sound.state(h)
  view.notice(tostring(playing) .. ' ' .. tostring(paused) .. ' ' .. tostring(t >= 0))
  sound.pause(h, true); sound.seek(h, .2); sound.stop(h, .01)
 end
 sound.music_gain(.5); sound.trace('x')
 assert(type(sound.settings().music) == 'number' and sound.current_music() == nil)
end)
)LUA")); rules.set("$scriptSources", sources);
    Json map = Json::parseFile(kSkirmish + "/maps/valley.json");
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>()); sim.setup(rules, map);
    const auto before = sim.checksum();
    game::ViewScripts view; CHECK(view.load(sim, rules, map, 1));
    view.update(sim, .016f);
    auto r = view.takeRequests();
    CHECK(r.size() == 1 && r[0].text == "false 0 0.00");                // no host
    auto a = offlineAudio();
    CHECK(loadBank(*a, R"({"sounds":{"tone":{"file":"s/a.wav","bus":"ui"}}})", nullptr, {{"s/a.wav", makeWav(48000, 1, 1.0f, 440)}}));
    game::AudioScriptSound host(*a);
    game::ViewScripts view2; CHECK(view2.load(sim, rules, map, 1));
    view2.setSound(&host);
    view2.update(sim, .016f);
    r = view2.takeRequests();
    CHECK(r.size() == 1 && r[0].text == "true 1 1.00");
    renderRms(*a, 0.05f);
    view2.update(sim, .016f);
    r = view2.takeRequests();
    CHECK(r.size() == 1 && r[0].text == "true false true");
    CHECK(a->musicGain() == 0.5f);
    for (auto& e : view.log()) std::printf("  view log: %s\n", e.text.c_str());
    for (auto& e : view2.log()) std::printf("  view log: %s\n", e.text.c_str());
    CHECK(view.log().empty() && view2.log().empty());
    CHECK(sim.checksum() == before);
}

TEST(view_draw_ground_world_triangles) {
    // view.draw_ground collects world-space triangle batches (x, y, z, rgba; with an image x, y, z, u, v, rgba) per
    // image / layer for one frame, validates its input and never touches the simulation
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    rules.set("viewScripts", Json::parse(R"(["scripts/view/ground_marks.lua"])"));
    Json sources = Json::object(); sources.set("scripts/view/ground_marks.lua", Json::string(R"LUA(
view.on_frame(function()
 view.draw_ground({0, .05, 0, 0xff000080, 1, .05, 0, 0xff000080, 0, .05, 1, 0xff000080})
 view.draw_ground({2, .05, 2, 0x00ff00ff, 3, .05, 2, 0x00ff00ff, 2, .05, 3, 0x00ff00ff})   -- same batch
 view.draw_ground({0, 0, 0, 0, 0, -1, 1, 0, 0, 1, 0, -1, 0, 0, 1, 0, 1, -1}, {image = 'ui/x.png', layer = -3})
 assert(not pcall(view.draw_ground, {1, 2, 3}))                             -- not whole triangles
 assert(not pcall(view.draw_ground, {0, 0, 1 / 0, 1, 0, 0, 0, 1, 0, 0, 0, 1}))  -- non-finite
 assert(not pcall(view.draw_ground, 5))
end)
)LUA")); rules.set("$scriptSources", sources);
    Json map = Json::parseFile(kSkirmish + "/maps/valley.json");
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>()); sim.setup(rules, map);
    const auto before = sim.checksum();
    game::ViewScripts view; CHECK(view.load(sim, rules, map, 1));
    view.update(sim, .016f);
    for (auto& e : view.log()) std::printf("  view log: %s\n", e.text.c_str());
    CHECK(view.log().empty());
    auto g = view.takeGroundDraws();
    CHECK(g.size() == 2);
    if (g.size() == 2) {
        CHECK(g[0].image.empty() && g[0].layer == 0 && g[0].verts.size() == 6 && g[0].verts[0].rgba == 0xff000080u && g[0].verts[2].z == 1);
        CHECK(g[0].verts[3].x == 2 && g[0].verts[3].y == .05f && g[0].verts[3].rgba == 0x00ff00ffu);
        CHECK(g[1].image == "ui/x.png" && g[1].layer == -3 && g[1].verts.size() == 3 && g[1].verts[1].u == 1 && g[1].verts[2].v == 1);
    }
    CHECK(view.takeDraws().empty());   // the screen canvas is separate
    CHECK(view.takeGroundDraws().empty());
    view.update(sim, .016f); CHECK(view.takeGroundDraws().size() == 2);   // one frame's batches, not accumulated
    CHECK(sim.checksum() == before);
}

TEST(view_control_button_requests) {
    // view.control_button(id, shown) queues show / hide requests for the host's touch buttons in call order
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    rules.set("viewScripts", Json::parse(R"(["scripts/view/buttons.lua"])"));
    Json sources = Json::object(); sources.set("scripts/view/buttons.lua", Json::string(R"LUA(
view.on_frame(function()
 view.control_button("swat", true)
 view.control_button("call", false)
 assert(not pcall(view.control_button, 5, true))
end)
)LUA")); rules.set("$scriptSources", sources);
    Json map = Json::parseFile(kSkirmish + "/maps/valley.json");
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>()); sim.setup(rules, map);
    const auto before = sim.checksum();
    game::ViewScripts view; CHECK(view.load(sim, rules, map, 1));
    view.update(sim, .016f);
    for (auto& e : view.log()) std::printf("  view log: %s\n", e.text.c_str());
    CHECK(view.log().empty());
    auto b = view.takeControlButtons();
    CHECK(b.size() == 2 && b[0].first == "swat" && b[0].second && b[1].first == "call" && !b[1].second);
    CHECK(view.takeControlButtons().empty());
    CHECK(sim.checksum() == before);
}

TEST(view_ground_shadow_option) {
    // a type's "groundShadow" (OpenWar footprint sprites): image, size, offset, colour, lift, flips; invalid -> none
    auto s = game::GameView::parseGroundShadow(Json::parse(R"({"image": "ui/shadows/Tank.png", "size": [2, 3], "offset": [0, -0.5],
        "color": [0, 0, 0, 0.55], "lift": 0.04, "flip": [true, false]})"));
    CHECK(s.image == "ui/shadows/Tank.png" && s.w == 2 && s.d == 3 && s.ox == 0 && s.oz == -.5f && std::fabs(s.lift - .04f) < 1e-6f);
    CHECK(s.rgba == 0x0000008cu && s.flipU && !s.flipV);
    auto d = game::GameView::parseGroundShadow(Json::parse(R"({"image": "a.png", "size": [1.5]})"));
    CHECK(d.image == "a.png" && d.w == 1.5f && d.d == 1.5f && d.rgba == 0x0000008cu && std::fabs(d.lift - .05f) < 1e-6f);
    CHECK(game::GameView::parseGroundShadow(Json::parse(R"({"image": "a.png", "size": [0, 1]})")).image.empty());
    CHECK(game::GameView::parseGroundShadow(Json::parse(R"({"size": [1, 1]})")).image.empty());
    CHECK(game::GameView::parseGroundShadow(Json()).image.empty());
}


TEST(view_entity_parent_frames) {
    using namespace game;using namespace render;
    EntityHierarchy h;
    CHECK(h.set(2,{1,{2,0,0},0}));CHECK(h.set(3,{2,{0,1,0},0}));
    CHECK(!h.set(1,{3,{},0}));CHECK(!h.set(2,{2,{},0}));
    std::map<uint64_t,mat4> bases{{1,mat4::translate({10,2,4})*mat4::rotateY(1.570796326f)},{2,mat4::translate({999,0,0})},{3,mat4::identity()}};
    auto frames=h.resolve(bases,{});CHECK(frames.size()==3);
    auto child=frames.at(2).transformPoint({0,0,0});auto nested=frames.at(3).transformPoint({0,0,0});
    CHECK(std::fabs(child.x-10)<1e-5f&&std::fabs(child.z-2)<1e-5f&&std::fabs(nested.y-3)<1e-5f);
    for(int i=0;i<120;++i){bases[1]=mat4::translate({float(i)*.01f,0,0})*mat4::rotateZ(float(i)*.001f);auto f=h.resolve(bases,{});auto expected=bases[1]*mat4::translate({2,0,0})*mat4::translate({0,1,0});CHECK(length(f.at(3).transformPoint({0,0,0})-expected.transformPoint({0,0,0}))<1e-5f);}
    bases.erase(1);CHECK(h.resolve(bases,{}).empty());
    h.parents.erase(2);CHECK(h.resolve(bases,{}).count(3)==1);
}

TEST(view_entity_parent_api) {
    auto rules=Json::parseFile(kSkirmish+"/rules.json"),map=Json::parseFile(kSkirmish+"/maps/valley.json");
    rules.set("viewScripts",Json::parse("[\"parent.lua\"]"));Json sources=Json::object();
    sources.set("parent.lua",Json::string(R"LUA(
local hs=game.units{player=1}
view.entity_parent(hs[2],hs[1],{x=1,y=.5,z=0,yaw=90})
view.entity_parent(hs[3],hs[2],{x=.2})
assert(not pcall(view.entity_parent,hs[1],hs[3]))
assert(not pcall(view.entity_parent,hs[2],hs[2]))
assert(not pcall(view.entity_parent,hs[2],hs[1],{x=0/0}))
view.entity_parent(hs[3],nil)
)LUA"));rules.set("$scriptSources",sources);
    Simulation sim({},std::make_unique<game::GameCore>());sim.setup(rules,map);auto hash=sim.checksum();
    game::ViewScripts view;CHECK(view.load(sim,rules,map,1));CHECK(view.log().empty());CHECK(view.entityFx()->hierarchy.parents.size()==1);CHECK(sim.checksum()==hash);
}

TEST(view_entity_fx_script_api) {
    // view.entity_fx: per-entity scale / opacity / colour overrides of the view (EntityFx.h): set, read back, ease
    // over frame time, clear, validate (a failed call changes nothing), dropped some seconds after the entity is gone;
    // presentation only (the simulation's checksum never changes)
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    rules.set("viewScripts", Json::parse(R"(["scripts/view/fx.lua"])"));
    Json src = Json::object(); src.set("scripts/view/fx.lua", Json::string(R"LUA(
local hs = game.units{player = 1}
local a, b = hs[1], hs[2]
view.entity_fx(a, {scale = .25, opacity = .5, tint = {1, .5, .5}, team_mix = {1, 1, 1, .6}, team_glow = .35, shadow = .5})
local v = view.entity_fx(a)
assert(v and v.scale[1] == .25 and v.scale[3] == .25 and v.opacity == .5 and v.tint[2] == .5 and math.abs(v.team_mix[4] - .6) < 1e-6)
assert(math.abs(v.team_glow - .35) < 1e-6, 'glow '..v.team_glow); assert(v.shadow == .5, 'sh '..v.shadow); assert(v.shadow_scale[1] == .25, 'ss '..v.shadow_scale[1])    -- the shadow follows the scale
view.entity_fx(a, {scale = 1, time = 1, ease = 'linear'})          -- eases from .25 over 1 s of frame time
assert(view.entity_fx(a).scale[1] == .25 and view.entity_fx(a).opacity == .5)
view.entity_fx(b, {scale = {1, 2, 3}, shadow_scale = 1, lift = -.25})
assert(view.entity_fx(b).scale[2] == 2 and view.entity_fx(b).shadow_scale[2] == 1 and view.entity_fx(b).lift == -.25)
assert(view.entity_fx(b).corpse_age == nil); view.entity_fx(b, {corpse_age = .5}); assert(view.entity_fx(b).corpse_age == .5)
view.entity_fx(b, {corpse_age = false}); assert(view.entity_fx(b).corpse_age == nil)
assert(not pcall(view.entity_fx, b, {opacity = 0 / 0}))
assert(not pcall(view.entity_fx, b, {scale = {1, 2}}))
assert(not pcall(view.entity_fx, b, {ease = 'bounce'}))
assert(not pcall(view.entity_fx, b, {time = -1}))
assert(not pcall(view.entity_fx, 'x', {}))
assert(view.entity_fx(b).scale[2] == 2)                              -- failed calls changed nothing
assert(view.entity_fx(hs[3]) == nil)
view.entity_fx(hs[3], {opacity = 0}); view.entity_fx(hs[3], nil); assert(view.entity_fx(hs[3]) == nil)
FX = {a = a, b = b}
view.on_frame(function() last = view.entity_fx(a) end)
)LUA")); rules.set("$scriptSources", src);
    Json map = Json::parseFile(kSkirmish + "/maps/valley.json");
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>()); sim.setup(rules, map);
    const auto before = sim.checksum();
    game::ViewScripts view; CHECK(view.load(sim, rules, map, 1));
    for (auto& e : view.log()) std::printf("  fx log: %s\n", e.text.c_str());
    CHECK(view.log().empty());
    auto fx = view.entityFx();
    CHECK(fx && fx->entries.size() == 2);
    std::vector<Entity> mine;
    sim.world().each<game::Unit, Owner>([&](Entity e, game::Unit&, Owner& o) { if (o.player == 1) mine.push_back(e); });
    std::sort(mine.begin(), mine.end(), [](Entity x, Entity y) { return x.index < y.index; });
    CHECK(mine.size() >= 3);
    if (mine.size() < 3 || !fx) return;
    game::EntityFxValues v;
    using V = game::EntityFxValues;
    CHECK(fx->lookup(mine[0].packed(), v) && v.scale(0) == .25f);
    view.update(sim, .5f);                                               // half way
    CHECK(fx->lookup(mine[0].packed(), v) && std::fabs(v.scale(0) - .625f) < 1e-5f && v.opacity() == .5f);
    CHECK(std::fabs(v.v[V::kShadowScale + 2] - .625f) < 1e-5f);
    view.update(sim, .75f);
    CHECK(fx->lookup(mine[0].packed(), v) && v.scale(1) == 1);
    Entity second;
    for (const auto& [k, en] : fx->entries) if (en.to.scale(2) == 3) second = Entity::fromPacked(k);
    CHECK(second.valid() && fx->lookup(second.packed(), v) && v.scale(2) == 3 && v.v[V::kShadowScale + 1] == 1);
    if (!second.valid()) return;
    mine[1] = second;
    // the entity leaves the simulation: its values stay for a corpse, then go
    sim.world().get<game::Unit>(mine[1]).hp = Real{};
    sim.world().get<game::Unit>(mine[1]).flags |= game::kUnitSilent;
    for (int i = 0; i < 3; ++i) sim.step();
    const auto afterKill = sim.checksum();
    view.update(sim, 1.0f);
    CHECK(!sim.world().alive(mine[1]) && fx->lookup(mine[1].packed(), v));
    for (int i = 0; i < 12; ++i) view.update(sim, 1.0f);
    CHECK(!fx->lookup(mine[1].packed(), v) && fx->lookup(mine[0].packed(), v));
    CHECK(sim.checksum() == afterKill);
    CHECK(view.log().empty());
    // a reload starts a new store
    CHECK(view.load(sim, rules, map, 1)); CHECK(view.entityFx() != fx);
    (void)before;
}

#include "engine/platform/Platform.h"
// aiverse_tests builds the 3D renderer without a platform layer (CMakeLists: view.entity_fx draw tests): no touch, no content files
namespace aiverse::platform {
bool isTouchDevice() { return false; }
bool readContentFile(const std::string&, std::string&) { return false; }
} // namespace aiverse::platform
#include "UnitTestsRender.h"

#include "UnitTestsRender.h"

TEST(rts_view_commits_visual_epoch_only_after_primary_and_invalidates_on_map_edit) {
    fogfaulttest::Device dev;
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    game::GameView view;
    game::Rules rules=skirmishRules();
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    CHECK(view.init(dev,rules,missing));
    game::MapGrid grid;
    grid.init(4,4);
    for(auto& flags:grid.flags)flags=game::kCellGround;
    game::GameScene scene;
    render::Camera camera;
    camera.target={2,0,2};
    camera.distance=18;
    camera.pitch=1.0f;
    CHECK(!view.publishedVisualFrame().ready());
    renderer.beginScene(camera,320,240);
    view.draw(renderer,scene,1.25,nullptr,grid);
    const auto first=view.publishedVisualFrame();
    CHECK(first.ready() && first.id!=0);
    CHECK(view.visualFrameReadyFor(grid,1.25));
    CHECK(!view.visualFrameReadyFor(grid,1.26));
    renderer.render(gfx::PassDesc{});
    // Map mutation invalidates the previously prepared multi-camera snapshot.
    view.setTerrainMaterial(Json(),grid.w,grid.h);
    CHECK(!view.publishedVisualFrame().ready());
    CHECK(!view.visualFrameReadyFor(grid,1.25));
    renderer.beginScene(camera,320,240);
    view.draw(renderer,scene,2.5,nullptr,grid);
    CHECK(view.visualFrameReadyFor(grid,2.5));
    CHECK(view.publishedVisualFrame().id>first.id);
    renderer.render(gfx::PassDesc{});
    view.shutdown(dev);
    renderer.shutdown();
    CHECK(!view.publishedVisualFrame().ready());
}

TEST(lens_late_overlay_failure_rolls_back_animation_frame_and_clears_packets) {
    struct Device final : fogfaulttest::Device {
        bool failOverlays=false;
        gfx::BufferHandle createBuffer(const gfx::BufferDesc& d) override {
            if(failOverlays && d.label && std::string(d.label)=="overlays")
                throw std::runtime_error("injected late overlay allocation failure");
            return fogfaulttest::Device::createBuffer(d);
        }
    } dev;
    render::Renderer3D renderer;CHECK(renderer.init(dev));
    game::GameView view;game::Rules rules=skirmishRules();
    CHECK(view.init(dev,rules,[](const std::string&,std::string&){return false;}));
    view.overlays().init(rules,Json::parse(R"([{"id":"fault-ring","anchor":"selected","shape":{"type":"ring","radius":1},"style":{"onTop":true,"thickness":0.1}}])"),Json(),"");
    game::MapGrid grid;grid.init(4,4);
    grid.corner.assign(25,0);
    std::vector<uint8_t> initialVisibility(16,2);
    for(auto& f:grid.flags)f=game::kCellGround;
    view.buildTerrain(dev,grid);
    render::Camera camera;camera.target={2,0,2};camera.distance=18;camera.pitch=1;
    render::CameraModelSnapshot snapshot;
    view.setCameraPreparedCapture(&snapshot);
    game::GameScene scene;
    renderer.beginScene(camera,320,240);
    view.draw(renderer,scene,1,&initialVisibility,grid);
    const auto first=view.publishedVisualFrame();CHECK(first.ready());
    renderer.render(gfx::PassDesc{});
    game::SceneObject object;object.entity={1,1};object.pos={2,0,2};
    object.visible=true;object.selected=true;object.hp=1;object.build=1;
    scene.objects.push_back(object);scene.tick=1;
    renderer.beginScene(camera,320,240);
    dev.failOverlays=true;bool failed=false;
    {
        render::CameraModelSnapshot::CaptureGuard capture(snapshot,renderer);
        try {view.draw(renderer,scene,1.1,&initialVisibility,grid);}
        catch(const std::runtime_error&){failed=true;}
    }
    CHECK(failed);
    CHECK(!view.publishedVisualFrame().ready());
    CHECK(snapshot.size()==0 && snapshot.geometryCount()==0 && snapshot.preparedCount()==0);
    dev.failOverlays=false;
    renderer.beginScene(camera,320,240);
    view.draw(renderer,scene,1.1,&initialVisibility,grid);
    CHECK(view.publishedVisualFrame().ready());
    CHECK(view.publishedVisualFrame().sourceFrame==first.sourceFrame+1);
    renderer.render(gfx::PassDesc{});
    // A topology prewarm must also remain private through late Overlay failure.
    game::MapGrid replacement;replacement.init(6,5);
    for(auto& f:replacement.flags)f=game::kCellGround;
    replacement.corner.assign(size_t(7*6),32);
    std::vector<uint8_t> visibility(30,2);
    renderer.beginScene(camera,320,240);
    CHECK(view.prepareTerrainAtomicFrame(dev,replacement,renderer,scene,1.2,&visibility));
    CHECK(view.surfacePresentationMapReady(grid));
    dev.failOverlays=true;failed=false;
    try {view.draw(renderer,scene,1.2,&visibility,replacement);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(view.surfacePresentationMapReady(grid));
    CHECK(!view.surfacePresentationMapReady(replacement));
    CHECK(std::fabs(view.heightAt(grid,2,2))<1e-4f);
    dev.failOverlays=false;
    renderer.beginScene(camera,320,240);
    CHECK(view.prepareTerrainAtomicFrame(dev,replacement,renderer,scene,1.2,&visibility));
    view.draw(renderer,scene,1.2,&visibility,replacement);
    CHECK(view.surfacePresentationMapReady(replacement));
    CHECK(std::fabs(view.heightAt(replacement,2,2)-2.f)<1e-4f);
    CHECK(view.publishedVisualFrame().sourceFrame==first.sourceFrame+2);
    renderer.render(gfx::PassDesc{});
    view.setCameraPreparedCapture(nullptr);view.shutdown(dev);renderer.shutdown();
}

TEST(frame_publication_epoch_requires_every_owner_before_secondary_camera) {
    using Epoch=render::FramePublicationEpoch;
    Epoch epoch;
    constexpr uint32_t required=Epoch::Terrain|Epoch::Ground|
        Epoch::Fog|Epoch::Animation|Epoch::Sprites;
    auto ticket=epoch.begin(required,17,64,32,12.5);
    CHECK(epoch.active());
    CHECK(!epoch.published().ready());
    ticket.mark(Epoch::Terrain|Epoch::Ground);
    CHECK(!epoch.readyFor(64,32,12.5));
    ticket.mark(Epoch::Fog|Epoch::Animation|Epoch::Sprites);
    CHECK(ticket.finish());
    const auto published=epoch.published();
    CHECK(!epoch.active() && published.ready());
    CHECK(published.sourceFrame==17);
    CHECK(published.completed==required && published.required==required);
    CHECK(epoch.readyFor(64,32,12.5));
    CHECK(!epoch.readyFor(65,32,12.5));
    CHECK(!epoch.readyFor(64,32,12.6));
}

TEST(frame_publication_epoch_aborts_late_owner_failure_and_never_replays_previous) {
    using Epoch=render::FramePublicationEpoch;
    Epoch epoch;
    constexpr uint32_t required=Epoch::Geometry|Epoch::Terrain|Epoch::Fog;
    {
        auto previous=epoch.begin(required,100,8,8,1.0);
        previous.mark(required);
        CHECK(previous.finish());
    }
    const uint64_t old=epoch.published().id;
    CHECK(old!=0);
    try {
        auto candidate=epoch.begin(required,101,8,8,2.0);
        candidate.mark(Epoch::Geometry|Epoch::Terrain);
        CHECK(!epoch.published().ready());
        throw std::runtime_error("late Fog upload failed");
    } catch(const std::runtime_error&) {}
    CHECK(!epoch.active());
    CHECK(!epoch.published().ready());
    CHECK(!epoch.readyFor(8,8,1.0));
    CHECK(!epoch.readyFor(8,8,2.0));
    {
        auto recovered=epoch.begin(required,102,8,8,3.0);
        recovered.mark(required);
        CHECK(recovered.finish());
    }
    CHECK(epoch.published().ready());
    CHECK(epoch.published().id>old);
    CHECK(epoch.readyFor(8,8,3.0));
    epoch.invalidate();
    CHECK(!epoch.published().ready());
}

TEST(frame_publication_epoch_rejects_incomplete_and_nested_publications) {
    using Epoch=render::FramePublicationEpoch;
    Epoch epoch;
    {
        auto ticket=epoch.begin(Epoch::Terrain|Epoch::Shores,7,4,4,0.0);
        ticket.mark(Epoch::Terrain);
        bool nested=false;
        try {(void)epoch.begin(Epoch::Fog,8,4,4,0.0);}
        catch(const std::logic_error&){nested=true;}
        CHECK(nested);
        CHECK(!ticket.finish());
        CHECK(!epoch.active() && !epoch.published().ready());
    }
    {
        auto ticket=epoch.begin(Epoch::Terrain,9,4,4,0.0);
        bool forbidden=false;
        try {ticket.mark(Epoch::Ground);}
        catch(const std::logic_error&){forbidden=true;}
        CHECK(forbidden);
        CHECK(!epoch.published().ready());
    }
    {
        auto ticket=epoch.begin(Epoch::Geometry,10,4,4,0.0);
        auto moved=std::move(ticket);
        moved.mark(Epoch::Geometry);
        CHECK(moved.finish());
    }
    CHECK(epoch.published().ready());
}

TEST(native_mesh_batch_second_upload_failure_preserves_all_published_handles) {
    fogfaulttest::Device dev;
    render::NativePresentationRetirement retirement;
    render::MeshBuilder builder;
    builder.quad({0,0,0},{1,0,0},{1,0,1},{0,0,1});
    render::Mesh first=builder.upload(dev);
    render::Mesh second=builder.upload(dev);
    const auto firstId=first.vb.id, secondId=second.vb.id;
    const auto destroyedBefore=dev.destroyedBuffers;
    bool failed=false;
    {
        render::NativeMeshBatch batch(dev,retirement);
        batch.stage(first,builder);
        CHECK(first.vb.id==firstId && second.vb.id==secondId);
        CHECK(batch.stagedMeshes()==1);
        CHECK(batch.stagedBytes()>0);
        // Late index allocation failure after a complete first replacement.
        dev.failBuffer=dev.bufferAttempts+2;
        try {batch.stage(second,builder);}
        catch(const std::runtime_error&){failed=true;}
        CHECK(failed);
        CHECK(first.vb.id==firstId && second.vb.id==secondId);
        CHECK(retirement.pending()==0);
        dev.failBuffer=0;
    }
    // Private first pair + failed second VB, no published retirement.
    CHECK(dev.destroyedBuffers==destroyedBefore+3);
    CHECK(retirement.pending()==0);
    dev.destroyBuffer(first.vb);dev.destroyBuffer(first.ib);
    dev.destroyBuffer(second.vb);dev.destroyBuffer(second.ib);
}

TEST(native_mesh_batch_success_retires_old_buffers_only_on_publish) {
    fogfaulttest::Device dev;
    render::NativePresentationRetirement retirement;
    render::MeshBuilder builder;
    builder.quad({0,0,0},{1,0,0},{1,0,1},{0,0,1});
    render::Mesh first=builder.upload(dev);
    render::Mesh second=builder.upload(dev);
    const auto oldFirst=first.vb.id, oldSecond=second.vb.id;
    const auto destroyedBefore=dev.destroyedBuffers;
    {
        render::NativeMeshBatch batch(dev,retirement);
        batch.stage(first,builder);
        batch.stage(second,builder);
        CHECK(batch.stagedMeshes()==2);
        CHECK(retirement.pending()==0);
        CHECK(first.vb.id==oldFirst && second.vb.id==oldSecond);
        batch.publish();
        CHECK(first.vb.id!=oldFirst && second.vb.id!=oldSecond);
        CHECK(retirement.pending()==4);
        CHECK(dev.destroyedBuffers==destroyedBefore);
    }
    CHECK(retirement.pending()==4);
    CHECK(retirement.completeForShutdown(dev));
    CHECK(retirement.pending()==0);
    CHECK(dev.destroyedBuffers==destroyedBefore+4);
    dev.destroyBuffer(first.vb);dev.destroyBuffer(first.ib);
    dev.destroyBuffer(second.vb);dev.destroyBuffer(second.ib);
}

TEST(native_mesh_batch_same_target_replacement_is_coalesced) {
    fogfaulttest::Device dev;
    render::NativePresentationRetirement retirement;
    render::MeshBuilder builder;
    builder.quad({0,0,0},{1,0,0},{1,0,1},{0,0,1});
    render::Mesh mesh=builder.upload(dev);
    const auto original=mesh.vb.id;
    const auto destroyedBefore=dev.destroyedBuffers;
    {
        render::NativeMeshBatch batch(dev,retirement);
        batch.stage(mesh,builder);
        batch.stage(mesh,builder);
        CHECK(batch.stagedMeshes()==1);
        CHECK(dev.destroyedBuffers==destroyedBefore+2);
        CHECK(mesh.vb.id==original && retirement.pending()==0);
        batch.publish();
    }
    CHECK(mesh.vb.id!=original && retirement.pending()==2);
    CHECK(retirement.completeForShutdown(dev));
    dev.destroyBuffer(mesh.vb);dev.destroyBuffer(mesh.ib);
}

TEST(lens_stage47_groundfx_late_owner_rejection_preserves_published_frame) {
    fogfaulttest::Device dev;
    game::Rules rules=skirmishRules();
    rules.territory.enabled=false;
    rules.diggables.clear();
    rules.rooms.clear();
    rules.roadNetwork.enabled=true;
    rules.foundation.enabled=false;
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    game::GameView view;
    CHECK(view.init(dev,rules,missing));
    game::GameGroundFx fx;
    fx.init(dev,rules,missing,"");
    game::MapGrid grid;grid.init(65,4);
    for(auto& flag:grid.flags)flag=game::kCellGround;
    grid.flags[size_t(grid.index(1,1))]|=game::kCellRoad;
    grid.flags[size_t(grid.index(40,1))]|=game::kCellRoad;
    game::GameScene scene;
    render::Camera cam;cam.target={32,0,2};
    cam.distance=150;cam.pitch=1.1f;
    renderer.beginScene(cam,1280,720);
    fx.draw(renderer,scene,0.0,nullptr,grid,view);
    renderer.render(gfx::PassDesc{});
    CHECK(fx.pendingMeshGpuRetirements()==0);
    grid.flags[size_t(grid.index(2,1))]|=game::kCellRoad;
    grid.flags[size_t(grid.index(41,1))]|=game::kCellRoad;
    const auto previousDeletes=dev.destroyedBuffers;
    const auto previousRetire=fx.pendingMeshGpuRetirements();
    renderer.beginScene(cam,1280,720);
    struct GroundParticipant final: render::OwnerPrepareCommit::Participant {
        game::GameGroundFx& owner;
        render::Renderer3D& renderer;
        const game::GameScene& scene;
        const game::MapGrid& grid;
        const game::GameView& view;
        std::shared_ptr<game::GameGroundFx::PreparedFrame> pending;
        GroundParticipant(game::GameGroundFx& f,render::Renderer3D& r,
                          const game::GameScene& s,const game::MapGrid& g,
                          const game::GameView& v)
            :owner(f),renderer(r),scene(s),grid(g),view(v){}
        void prepare() override {
            pending=owner.prepareFrame(renderer,scene,1.0,nullptr,grid,view);
        }
        void commit() noexcept override {owner.commitFrame(std::move(pending));}
        void rollback() noexcept override {pending.reset();}
    } ground(fx,renderer,scene,grid,view);
    struct LateParticipant final: render::OwnerPrepareCommit::Participant {
        bool fail=true;
        void prepare() override {
            if(fail)throw std::runtime_error("fog failed late");
        }
        void commit() noexcept override {}
        void rollback() noexcept override {}
    } late;
    bool failed=false;
    {
        render::OwnerPrepareCommit tx;
        tx.add(ground);tx.add(late);
        try {tx.prepareAll();}
        catch(const std::runtime_error&){failed=true;}
    }
    CHECK(failed);
    CHECK(fx.pendingMeshGpuRetirements()==previousRetire);
    CHECK(dev.destroyedBuffers>=previousDeletes+4); // discarded private meshes
    CHECK(!ground.pending);
    late.fail=false;
    {
        render::OwnerPrepareCommit tx;
        tx.add(ground);tx.add(late);
        tx.prepareAll();
        CHECK(tx.publish());
    }
    CHECK(fx.pendingMeshGpuRetirements()>=previousRetire+4);
    renderer.beginScene(cam,1280,720);
    fx.drawPrepared(renderer,scene,1.1,nullptr,grid,view);
    renderer.render(gfx::PassDesc{});
    fx.shutdown(dev);
    view.shutdown(dev);
    renderer.shutdown();
}

TEST(lens_stage47_groundfx_resize_candidate_discard_keeps_old_gpu_meshes) {
    fogfaulttest::Device dev;
    game::Rules rules=skirmishRules();
    rules.territory.enabled=false;
    rules.diggables.clear();
    rules.rooms.clear();
    rules.roadNetwork.enabled=true;
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    game::GameView view;CHECK(view.init(dev,rules,missing));
    game::GameGroundFx fx;fx.init(dev,rules,missing,"");
    game::MapGrid old;old.init(65,4);
    for(auto& flag:old.flags)flag=game::kCellGround;
    old.flags[size_t(old.index(1,1))]|=game::kCellRoad;
    game::GameScene scene;
    render::Camera cam;cam.target={24,0,2};
    cam.distance=150;cam.pitch=1.1f;
    renderer.beginScene(cam,1280,720);
    fx.draw(renderer,scene,0.0,nullptr,old,view);
    renderer.render(gfx::PassDesc{});
    game::MapGrid replacement;replacement.init(33,4);
    for(auto& flag:replacement.flags)flag=game::kCellGround;
    replacement.flags[size_t(replacement.index(3,1))]|=game::kCellRoad;
    renderer.beginScene(cam,1280,720);
    const auto pendingBefore=fx.pendingMeshGpuRetirements();
    {
        auto abandoned=fx.prepareFrame(renderer,scene,1.0,nullptr,replacement,view);
        CHECK(abandoned!=nullptr);
        CHECK(fx.pendingMeshGpuRetirements()==pendingBefore);
    }
    CHECK(fx.pendingMeshGpuRetirements()==pendingBefore);
    auto next=fx.prepareFrame(renderer,scene,1.1,nullptr,replacement,view);
    CHECK(next!=nullptr);
    fx.commitFrame(std::move(next));
    CHECK(fx.pendingMeshGpuRetirements()>=pendingBefore+2);
    renderer.beginScene(cam,1280,720);
    fx.drawPrepared(renderer,scene,1.1,nullptr,replacement,view);
    renderer.render(gfx::PassDesc{});
    fx.shutdown(dev);
    view.shutdown(dev);
    renderer.shutdown();
}

TEST(lens_stage47_groundfx_draw_prepared_never_allocates_material_textures) {
    fogfaulttest::Device dev;
    game::Rules rules=skirmishRules();
    rules.territory.enabled=false;
    rules.diggables.clear();
    rules.rooms.clear();
    rules.roadNetwork.enabled=true;
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    game::GameView view;CHECK(view.init(dev,rules,missing));
    game::GameGroundFx fx;fx.init(dev,rules,missing,"");
    game::MapGrid grid;grid.init(6,5);
    for(auto& flag:grid.flags)flag=game::kCellGround;
    grid.flags[size_t(grid.index(2,2))]|=game::kCellRoad;
    game::GameScene scene;
    render::Camera cam;cam.target={3,0,2};
    cam.distance=50;cam.pitch=1.0f;
    renderer.beginScene(cam,800,600);
    const auto afterKit=dev.textureAttempts;
    auto staged=fx.prepareFrame(renderer,scene,1.0,nullptr,grid,view);
    CHECK(staged!=nullptr);
    CHECK(dev.textureAttempts==afterKit);
    fx.commitFrame(std::move(staged));
    fx.drawPrepared(renderer,scene,1.0,nullptr,grid,view);
    CHECK(dev.textureAttempts==afterKit); // neither prepare nor draw can allocate textures
    renderer.render(gfx::PassDesc{});
    fx.shutdown(dev);view.shutdown(dev);renderer.shutdown();
}

TEST(groundfx_visible_road_chunks_commit_together_or_rollback_on_late_upload_failure) {
    fogfaulttest::Device dev;
    game::Rules rules=skirmishRules();
    rules.territory.enabled=false;
    rules.diggables.clear();
    rules.rooms.clear();
    rules.roadNetwork.enabled=true;
    rules.foundation.enabled=false;
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    game::GameView view;
    CHECK(view.init(dev,rules,missing));
    game::GameGroundFx fx;
    fx.init(dev,rules,missing,"");
    game::MapGrid grid;
    grid.init(65,4);
    for(auto& flag:grid.flags)flag=game::kCellGround;
    grid.flags[size_t(grid.index(1,1))] |= game::kCellRoad;
    grid.flags[size_t(grid.index(40,1))] |= game::kCellRoad;
    game::GameScene scene;
    scene.viewer=0;
    render::Camera cam;
    cam.target={32,0,2};
    cam.distance=150;
    cam.pitch=1.1f;
    renderer.beginScene(cam,1280,720);
    fx.draw(renderer,scene,0.0,nullptr,grid,view);
    renderer.render(gfx::PassDesc{});
    CHECK(fx.pendingMeshGpuRetirements()==0);

    grid.flags[size_t(grid.index(2,1))] |= game::kCellRoad;
    grid.flags[size_t(grid.index(41,1))] |= game::kCellRoad;
    const auto destroyedBefore=dev.destroyedBuffers;
    renderer.beginScene(cam,1280,720);
    dev.failBuffer=dev.bufferAttempts+4; // second GPU mesh index, after first replacement pair
    bool failed=false;
    try {fx.draw(renderer,scene,1.0,nullptr,grid,view);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(fx.pendingMeshGpuRetirements()==0); // neither published road has been retired
    CHECK(dev.destroyedBuffers==destroyedBefore+3);
    dev.failBuffer=0;
    renderer.beginScene(cam,1280,720);
    fx.draw(renderer,scene,1.1,nullptr,grid,view);
    CHECK(fx.pendingMeshGpuRetirements()>=4);
    renderer.render(gfx::PassDesc{});
    fx.shutdown(dev);
    view.shutdown(dev);
    renderer.shutdown();
}

TEST(texture_cache_swap_transfers_gpu_owner_without_invalidating_handles) {
    fogfaulttest::Device dev;
    render::TextureCache first,second;
    first.init(dev);
    second.init(dev);
    const std::vector<uint32_t> pixels(4,0xffffffffu);
    const auto one=first.addGenerated("first-generated",2,2,pixels,false);
    const auto two=second.addGenerated("second-generated",2,2,pixels,false);
    CHECK(one.valid() && two.valid() && one.tex.id!=two.tex.id);
    first.swap(second);
    CHECK(first.addGenerated("second-generated",2,2,pixels,false).tex.id==two.tex.id);
    CHECK(second.addGenerated("first-generated",2,2,pixels,false).tex.id==one.tex.id);
    CHECK(dev.destroyedTextures==0);
    first.shutdown();
    second.shutdown();
    CHECK(dev.destroyedTextures==2);
}

TEST(road_view_staged_rebuild_preserves_old_gpu_and_wheel_surface_on_failure) {
    fogfaulttest::Device dev;
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    roads::RoadView roads;
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    roads.init(dev,Json(),missing);
    CHECK(!roads.types().empty());
    int asphalt=0;
    for(size_t i=0;i<roads.types().size();++i)
        if(roads.types()[i].surface==roads::RoadSurface::Asphalt &&
           roads.types()[i].drivable()) {asphalt=int(i);break;}
    roads::RoadNetwork network;
    roads::RoadNode a,b;
    a.id=1;b.id=2;
    a.p={Real::fromInt(4),Real::fromInt(6)};
    b.p={Real::fromInt(92),Real::fromInt(6)};
    network.nodes={a,b};
    roads::RoadEdge edge;
    edge.id=1;edge.a=1;edge.b=2;
    edge.typeIndex=asphalt;
    edge.type=roads.types()[size_t(asphalt)].id;
    network.edges.push_back(edge);
    roads.setNetwork(network);
    render::Camera cam;
    cam.target={48,0,6};
    cam.distance=160;
    cam.pitch=1.0f;
    const auto height=[](float,float){return 0.0f;};
    renderer.beginScene(cam,1200,800);
    roads.draw(renderer,height);
    CHECK(!roads.needsRebuild());
    CHECK(roads.batchStats().uploadedChunks>0);
    renderer.render(gfx::PassDesc{});
    const size_t oldChunks=roads.batchStats().uploadedChunks;
    const uint64_t oldGeneration=roads.surfaceGeneration();
    const size_t oldRetirements=roads.pendingGpuRetirements();
    const float oldSurface=roads.surfaceAt(48,6,0);

    network.nodes[1].p.x=Real::fromInt(100);
    roads.setNetwork(network);
    dev.failBuffer=dev.bufferAttempts+2; // staged decal/mesh upload
    bool failed=false;
    const size_t destroyedBefore=dev.destroyedBuffers;
    renderer.beginScene(cam,1200,800);
    try {roads.draw(renderer,height);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(roads.needsRebuild());
    CHECK(roads.batchStats().uploadedChunks==oldChunks);
    CHECK(roads.surfaceGeneration()==oldGeneration);
    CHECK(roads.pendingGpuRetirements()==oldRetirements);
    CHECK(roads.surfaceAt(48,6,0)==oldSurface);
    CHECK(dev.destroyedBuffers>destroyedBefore);
    dev.failBuffer=0;

    renderer.beginScene(cam,1200,800);
    roads.draw(renderer,height);
    CHECK(!roads.needsRebuild());
    CHECK(roads.surfaceGeneration()==oldGeneration+1);
    CHECK(roads.pendingGpuRetirements()>oldRetirements);
    renderer.render(gfx::PassDesc{});
    roads.shutdown(dev);
    renderer.shutdown();
    CHECK(roads.pendingGpuRetirements()==0);
}

TEST(road_view_weather_upload_failure_keeps_previous_generation) {
    fogfaulttest::Device dev;
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    roads::RoadView roads;
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    roads.init(dev,Json(),missing);
    CHECK(!roads.types().empty());
    int asphalt=0;
    for(size_t i=0;i<roads.types().size();++i)
        if(roads.types()[i].surface==roads::RoadSurface::Asphalt &&
           roads.types()[i].drivable()) {asphalt=int(i);break;}
    roads::RoadNetwork network;
    roads::RoadNode a,b;
    a.id=1;b.id=2;
    a.p={Real::fromInt(4),Real::fromInt(6)};
    b.p={Real::fromInt(55),Real::fromInt(6)};
    network.nodes={a,b};
    roads::RoadEdge edge;
    edge.id=1;edge.a=1;edge.b=2;
    edge.typeIndex=asphalt;edge.type=roads.types()[size_t(asphalt)].id;
    network.edges.push_back(edge);
    roads.setNetwork(network);
    render::Camera cam;
    cam.target={30,0,6};cam.distance=100;cam.pitch=1.0f;
    const auto height=[](float,float){return 0.0f;};
    renderer.beginScene(cam,800,600);
    roads.draw(renderer,height);
    renderer.render(gfx::PassDesc{});
    const auto pending=roads.pendingGpuRetirements();
    const auto generation=roads.surfaceGeneration();
    roads.setWeather(0.75f,0.85f);
    dev.failBuffer=dev.bufferAttempts+1;
    bool failed=false;
    renderer.beginScene(cam,800,600);
    try {roads.draw(renderer,height);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed); // wet film is uploaded before modifying its live handle
    CHECK(roads.pendingGpuRetirements()==pending);
    CHECK(roads.surfaceGeneration()==generation);
    dev.failBuffer=0;
    renderer.beginScene(cam,800,600);
    roads.draw(renderer,height);
    CHECK(roads.surfaceGeneration()==generation);
    renderer.render(gfx::PassDesc{});
    roads.shutdown(dev);
    renderer.shutdown();
}

namespace {
roads::RoadNetwork oneAsphaltRoad(const roads::RoadView& roads) {
    int asphalt=0;
    for(size_t i=0;i<roads.types().size();++i)
        if(roads.types()[i].surface==roads::RoadSurface::Asphalt &&
           roads.types()[i].drivable()) {asphalt=int(i);break;}
    roads::RoadNetwork network;
    roads::RoadNode a,b;
    a.id=1;b.id=2;
    a.p={Real::fromInt(4),Real::fromInt(6)};
    b.p={Real::fromInt(40),Real::fromInt(6)};
    network.nodes={a,b};
    roads::RoadEdge edge;
    edge.id=1;edge.a=1;edge.b=2;
    edge.typeIndex=asphalt;edge.type=roads.types()[size_t(asphalt)].id;
    network.edges.push_back(edge);
    return network;
}
} // namespace

TEST(road_view_partial_gpu_kit_retains_ownership_until_idle_recovery) {
    fogfaulttest::Device dev;
    roads::RoadView roads;
    roads.init(dev,Json(),{});
    roads.setNetwork(oneAsphaltRoad(roads));
    // The first successful generated kit texture must remain owned when
    // the following GPU texture allocation fails.
    dev.failTexture=dev.textureAttempts+2;
    bool failed=false;
    try {(void)roads.prepareRebuild(dev,[](float,float){return 0.0f;});}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(roads.ownsGpuResources());
    CHECK(dev.destroyedTextures==0);
    dev.idleAllowed=false;
    bool idleRefused=false;
    try {roads.shutdown(dev);}
    catch(const std::runtime_error&){idleRefused=true;}
    CHECK(idleRefused);
    CHECK(roads.ownsGpuResources());
    CHECK(dev.destroyedTextures==0);
    dev.idleAllowed=true;
    roads.shutdown(dev);
    CHECK(!roads.ownsGpuResources());
    CHECK(dev.destroyedTextures>=1);
}

TEST(shore_view_partial_gpu_kit_retains_ownership_until_idle_recovery) {
    fogfaulttest::Device dev;
    game::GameShoreView shores;
    shores.init(dev,Json(),{});
    shores.setMap(Json::parse(R"JSON({"waterNetwork":{"bodies":[{
        "id":1,"kind":"sea","side":"south","shore":[[4,12],[92,12]],
        "shores":[{"side":1,"from":0,"to":1000,"type":"embankment"}]}]}})JSON"));
    dev.failTexture=dev.textureAttempts+2;
    bool failed=false;
    try {(void)shores.prepareRebuild(dev,[](float,float){return 0.0f;},0.0f,100,48);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(shores.ownsGpuResources());
    CHECK(dev.destroyedTextures==0);
    dev.idleAllowed=false;
    bool idleRefused=false;
    try {shores.shutdown(dev);}
    catch(const std::runtime_error&){idleRefused=true;}
    CHECK(idleRefused);
    CHECK(shores.ownsGpuResources());
    CHECK(dev.destroyedTextures==0);
    dev.idleAllowed=true;
    shores.shutdown(dev);
    CHECK(!shores.ownsGpuResources());
    CHECK(dev.destroyedTextures>=1);
}

TEST(road_and_shore_kits_are_generated_only_for_a_network) {
    fogfaulttest::Device dev;
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    const auto flat=[](float,float){return 0.0f;};
    roads::RoadView roads;
    game::GameShoreView shores;
    const size_t before=dev.textureAttempts;
    roads.init(dev,Json(),missing);
    shores.init(dev,Json(),missing);
    // A map without roadNetwork / waterNetwork through the frame prepare path.
    const Json bare=Json::parse(R"({"name":"bare"})");
    roads.setMap(bare);
    shores.setMap(bare);
    roads.commitRebuild(roads.prepareRebuild(dev,flat,true));
    shores.commitRebuild(shores.prepareRebuild(dev,flat,0.0f,100,48,true));
    CHECK(dev.textureAttempts==before);
    CHECK(roads.ownedGpuMemoryStats().textures==0);
    CHECK(shores.ownedGpuMemoryStats().textures==0);

    // A road network: the kit exists before its first candidate is drawn.
    roads.setNetwork(oneAsphaltRoad(roads));
    auto road=roads.prepareRebuild(dev,flat);
    CHECK(road!=nullptr);
    const size_t afterRoads=dev.textureAttempts;
    CHECK(afterRoads>before);
    CHECK(roads.ownedGpuMemoryStats().textures>0);
    roads.commitRebuild(std::move(road));
    CHECK(roads.batchStats().uploadedChunks>0);
    // A later rebuild reuses the kit.
    roads.invalidateGround();
    roads.commitRebuild(roads.prepareRebuild(dev,flat));
    const size_t roadKitTextures=roads.ownedGpuMemoryStats().textures;
    CHECK(shores.ownedGpuMemoryStats().textures==0);

    // A water network: same for the shore kit.
    shores.setMap(Json::parse(R"JSON({"waterNetwork":{"bodies":[{
        "id":1,"kind":"sea","side":"south","shore":[[4,12],[92,12]],
        "shores":[{"side":1,"from":0,"to":1000,"type":"embankment"}]}]}})JSON"));
    CHECK(shores.active());
    auto shore=shores.prepareRebuild(dev,flat,0.0f,100,48);
    CHECK(shore!=nullptr);
    CHECK(dev.textureAttempts>afterRoads);
    CHECK(shores.ownedGpuMemoryStats().textures>0);
    shores.commitRebuild(std::move(shore));
    CHECK(roads.ownedGpuMemoryStats().textures==roadKitTextures);

    const size_t destroyedBefore=dev.destroyedTextures;
    roads.shutdown(dev);
    shores.shutdown(dev);
    CHECK(dev.destroyedTextures>destroyedBefore);
    CHECK(roads.pendingGpuRetirements()==0);
    CHECK(shores.pendingGpuRetirements()==0);
}

TEST(road_kit_is_generated_for_a_ghost_without_a_network) {
    // The road tool's ghost (RoadView::Ghost) draws with the kit on a map
    // that has no roadNetwork yet: the frame prepare path must build it.
    fogfaulttest::Device dev;
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    const auto flat=[](float,float){return 0.0f;};
    roads::RoadView roads;
    roads.init(dev,Json(),missing);
    roads.setMap(Json::parse(R"({"name":"bare"})"));
    roads.commitRebuild(roads.prepareRebuild(dev,flat,true));
    CHECK(roads.ownedGpuMemoryStats().textures==0);
    roads::RoadView::Ghost ghost;
    ghost.on=true;
    ghost.net=oneAsphaltRoad(roads);
    roads.setGhost(ghost);
    auto candidate=roads.prepareRebuild(dev,flat);
    CHECK(candidate!=nullptr);
    CHECK(roads.ownedGpuMemoryStats().textures>0);
    roads.commitRebuild(std::move(candidate));
    roads.shutdown(dev);
    CHECK(roads.pendingGpuRetirements()==0);
}

TEST(road_and_shore_staged_reload_preserves_cpu_runtime_settings) {
    roads::RoadView roads,stagedRoads;
    game::GameShoreView shores,stagedShores;
    roads.setWeather(0.7f,0.35f);
    const Json map=Json::parse(R"({"roadNetwork":{"replaces":["city_road"]},
        "waterNetwork":{}})");
    roads.setMap(map);
    shores.setMap(map);
    // Manually supplied networks are not backed by a serialized netJson_.
    // Their topology must survive a staged view copy as well.
    roads::RoadNetwork manual;
    manual.nodes.emplace_back();
    manual.edges.emplace_back();
    roads.setNetwork(manual);
    stagedRoads.inheritRuntimeStateForReload(roads);
    stagedShores.inheritRuntimeStateForReload(shores);
    CHECK(stagedRoads.wet()==roads.wet());
    CHECK(stagedRoads.puddles()==roads.puddles());
    CHECK(stagedRoads.network().edges.size()==1);
    CHECK(stagedRoads.network().edges.size()==roads.network().edges.size());
    CHECK(stagedShores.active()==shores.active());
}

TEST(overlays_gpu_init_is_atomic_and_retryable) {
    fogfaulttest::Device dev;
    game::Rules rules=skirmishRules();
    game::GameOverlays overlays;
    overlays.init(rules,Json(),Json(),"");
    dev.failShader=1;
    bool failed=false;
    try {overlays.initGpu(dev);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(!overlays.gpuReady());
    CHECK(dev.destroyedShaders==0);

    dev.failShader=0;
    dev.failPipeline=dev.pipelineAttempts+3;
    failed=false;
    try {overlays.initGpu(dev);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(!overlays.gpuReady());
    CHECK(dev.destroyedPipelines==2);
    CHECK(dev.destroyedShaders==1);
    dev.failPipeline=0;

    dev.failTexture=dev.textureAttempts+1;
    failed=false;
    try {overlays.initGpu(dev);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(!overlays.gpuReady());
    CHECK(dev.destroyedPipelines==6);
    CHECK(dev.destroyedShaders==2);
    dev.failTexture=0;

    overlays.initGpu(dev);
    CHECK(overlays.gpuReady());
    const auto priorShadersDestroyed=dev.destroyedShaders;
    const auto priorPipelinesDestroyed=dev.destroyedPipelines;
    const auto priorTexturesDestroyed=dev.destroyedTextures;

    dev.idleAllowed=false;
    failed=false;
    try {overlays.initGpu(dev);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(overlays.gpuReady()); // previous published pipelines still valid
    CHECK(dev.destroyedShaders==priorShadersDestroyed+1);
    CHECK(dev.destroyedPipelines==priorPipelinesDestroyed+4);
    CHECK(dev.destroyedTextures==priorTexturesDestroyed+1);
    CHECK(!overlays.shutdownAfterGpuIdle(dev));
    CHECK(overlays.gpuReady());

    fogfaulttest::Device foreign;
    bool wrongDevice=false;
    try {overlays.initGpu(foreign);}
    catch(const std::logic_error&){wrongDevice=true;}
    CHECK(wrongDevice);
    CHECK(!foreign.shaderAttempts);
    wrongDevice=false;
    try {(void)overlays.shutdownAfterGpuIdle(foreign);}
    catch(const std::logic_error&){wrongDevice=true;}
    CHECK(wrongDevice);
    CHECK(foreign.idleRequests==0);

    dev.idleAllowed=true;
    overlays.initGpu(dev);
    CHECK(overlays.gpuReady());
    CHECK(dev.destroyedShaders==priorShadersDestroyed+2);
    CHECK(dev.destroyedPipelines==priorPipelinesDestroyed+8);
    CHECK(dev.destroyedTextures==priorTexturesDestroyed+2);
    CHECK(overlays.shutdownAfterGpuIdle(dev));
    CHECK(!overlays.gpuReady());
    CHECK(overlays.shutdownAfterGpuIdle(dev));
}

TEST(mesh_builder_upload_releases_unpublished_vertex_buffer_on_index_failure) {
    fogfaulttest::Device dev;
    render::MeshBuilder b;
    b.quad({0,0,0},{1,0,0},{1,0,1},{0,0,1});
    const auto before=dev.destroyedBuffers;
    dev.failBuffer=dev.bufferAttempts+2;
    bool failed=false;
    try {(void)b.upload(dev);}
    catch(const std::runtime_error&) {failed=true;}
    CHECK(failed);
    CHECK(dev.destroyedBuffers==before+1);
    dev.failBuffer=0;
    const auto mesh=b.upload(dev);
    CHECK(mesh.vb.valid() && mesh.ib.valid());
    CHECK(mesh.indexCount==6);
    dev.destroyBuffer(mesh.vb);
    dev.destroyBuffer(mesh.ib);
}

TEST(terrain_map_water_authored_level_is_atomic_and_clears_on_switch) {
    fogfaulttest::Device dev;
    game::Rules rules=skirmishRules();
    game::TerrainRenderer terrain;
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    terrain.init(dev,rules,missing,"");
    game::MapGrid grid;
    grid.init(4,4);
    for(auto& f:grid.flags)f=game::kCellGround;
    const auto map=Json::parse(R"({"terrainWaterSource":"nereidWater","nereidWater":{"surfaces":[
        {"id":1,"kind":"lake","shape":"box","center":[2,0,2],"halfExtents":[2,2],
         "surfaceY":1.25,"bottomY":-0.5}]}})");
    terrain.setMapWater(map);
    CHECK(terrain.build(dev,grid,false));
    auto published=terrain.nereidWaterManifest();
    CHECK(published && (*published)["nereidWater"]["surfaces"][size_t(0)]["surfaceY"].toDouble()==1.25);
    auto stale=terrain.prepareMap(dev,grid,false);
    const auto stagedRevision=terrain.stateRevision();
    terrain.setMapWater(Json::object());
    // A water change invalidates the staged candidate. commitMap is a no-throw
    // cohort commit that terminates on a stale candidate by contract, so the
    // staleness is observed through the checked query instead.
    CHECK(terrain.stateRevision()!=stagedRevision);
    bool staleRejected=false;
    try {(void)terrain.preparedSurfaceAt(stale,grid,1.f,1.f);}
    catch(const std::logic_error&) {staleRejected=true;}
    CHECK(staleRejected);
    CHECK(terrain.nereidWaterManifest()==published);
    CHECK(terrain.build(dev,grid,false));
    CHECK(!terrain.nereidWaterManifest());
    terrain.setMapWater(map);
    auto next=terrain.prepareMap(dev,grid,false);
    CHECK(next && terrain.commitMap(next));
    CHECK(terrain.nereidWaterManifest()!=nullptr);
    stale.reset();
    terrain.shutdown(dev);
}

TEST(terrain_chunk_rebuild_preserves_old_gpu_mesh_on_index_failure) {
    fogfaulttest::Device dev;
    game::Rules rules=skirmishRules();
    game::TerrainRenderer terrain;
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    terrain.init(dev,rules,missing,"");
    game::MapGrid grid;
    grid.init(4,4);
    for(auto& flag:grid.flags)flag=game::kCellGround;
    CHECK(terrain.build(dev,grid,false));
    CHECK(terrain.built());
    CHECK(terrain.pendingMeshGpuRetirements()==0);
    const auto initialChunks=terrain.stats().chunks;
    const auto destroyedBefore=dev.destroyedBuffers;

    // Changes in static material/rock geometry trigger a chunk rebuild.
    grid.flags[0] |= game::kCellRock;
    dev.failBuffer=dev.bufferAttempts+2;
    bool failed=false;
    try {(void)terrain.build(dev,grid,false);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(terrain.built());
    CHECK(terrain.stats().chunks==initialChunks);
    CHECK(terrain.pendingMeshGpuRetirements()==0);
    CHECK(dev.destroyedBuffers==destroyedBefore+1);

    dev.failBuffer=0;
    CHECK(terrain.build(dev,grid,false)); // unchanged old hash must retry
    CHECK(terrain.stats().rebuilt>=1);
    CHECK(terrain.pendingMeshGpuRetirements()>=2);
    terrain.shutdown(dev);
    CHECK(terrain.pendingMeshGpuRetirements()==0);
}

TEST(lens_stage47b_terrain_external_map_candidate_rolls_back_late_owner_failure) {
    fogfaulttest::Device dev;
    game::Rules rules=skirmishRules();
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    game::TerrainRenderer terrain;
    terrain.init(dev,rules,missing,"");
    game::MapGrid old;
    old.init(4,4);
    for(auto& f:old.flags)f=game::kCellGround;
    CHECK(terrain.build(dev,old,false));
    CHECK(terrain.canPrepareMap());
    CHECK(terrain.mapMatches(4,4));
    const auto oldChunks=terrain.stats().chunks;
    const auto oldRetired=terrain.pendingMeshGpuRetirements();
    game::MapGrid replacement;
    replacement.init(65,4);
    for(auto& f:replacement.flags)f=game::kCellGround;
    replacement.flags[0]=game::kCellWater;
    struct TerrainParticipant final:render::OwnerPrepareCommit::Participant {
        game::TerrainRenderer& terrain;
        fogfaulttest::Device& dev;
        const game::MapGrid& grid;
        std::shared_ptr<game::TerrainRenderer::PreparedMap> pending;
        TerrainParticipant(game::TerrainRenderer& t,fogfaulttest::Device& d,
                           const game::MapGrid& g):terrain(t),dev(d),grid(g){}
        void prepare() override {pending=terrain.prepareMap(dev,grid,false);}
        void commit() noexcept override {(void)terrain.commitMap(std::move(pending));}
        void rollback() noexcept override {pending.reset();}
    } terrainPart(terrain,dev,replacement);
    struct FailingParticipant final:render::OwnerPrepareCommit::Participant {
        bool fail=true;
        void prepare() override {
            if(fail)throw std::runtime_error("late fog upload fault");
        }
        void commit() noexcept override {}
        void rollback() noexcept override {}
    } fogPart;
    const auto oldDeletes=dev.destroyedBuffers;
    bool refused=false;
    {
        render::OwnerPrepareCommit tx;
        tx.add(terrainPart);tx.add(fogPart);
        try{tx.prepareAll();}catch(const std::runtime_error&){refused=true;}
    }
    CHECK(refused);
    CHECK(!terrainPart.pending);
    CHECK(terrain.mapMatches(4,4));
    CHECK(terrain.stats().chunks==oldChunks);
    CHECK(terrain.pendingMeshGpuRetirements()==oldRetired);
    CHECK(dev.destroyedBuffers>oldDeletes);
    fogPart.fail=false;
    dev.idleAllowed=false;
    {
        render::OwnerPrepareCommit tx;
        tx.add(terrainPart);tx.add(fogPart);
        tx.prepareAll();
        CHECK(terrain.mapMatches(4,4));
        CHECK(tx.publish());
    }
    CHECK(terrain.mapMatches(65,4));
    CHECK(terrain.stats().chunks==3);
    CHECK(terrain.pendingMeshGpuRetirements()>=oldRetired+4);
    dev.idleAllowed=true;
    terrain.shutdown(dev);
}

TEST(lens_stage47b_terrain_external_detail_candidate_keeps_published_surface) {
    fogfaulttest::Device dev;
    game::Rules rules=skirmishRules();
    const render::FileReader smooth=[](const std::string& path,std::string& out) {
        if(path!="game.json")return false;
        out=R"({"terrain":{"style":"smooth","detailLook":{"scale":2}}})";
        return true;
    };
    game::TerrainRenderer terrain;
    terrain.init(dev,rules,smooth,"");
    game::MapGrid old;
    old.init(4,4);
    for(auto& f:old.flags)f=game::kCellGround;
    CHECK(terrain.build(dev,old,false));
    CHECK(terrain.detailActive());
    const auto prior=terrain.surfaceAt(old,1.5f,1.5f);
    const auto oldRetire=terrain.pendingMeshGpuRetirements();
    game::MapGrid replacement;
    replacement.init(8,4);
    for(auto& f:replacement.flags)f=game::kCellGround;
    replacement.level[size_t(replacement.index(2,2))]=2;
    const auto deleted=dev.destroyedBuffers;
    {
        auto staged=terrain.prepareMap(dev,replacement,false);
        CHECK(staged!=nullptr);
        CHECK(terrain.mapMatches(4,4));
        CHECK(terrain.detailActive());
        CHECK(terrain.surfaceAt(old,1.5f,1.5f)==prior);
        CHECK(terrain.pendingMeshGpuRetirements()==oldRetire);
    }
    CHECK(dev.destroyedBuffers>deleted);
    auto staged=terrain.prepareMap(dev,replacement,false);
    CHECK(staged!=nullptr);
    CHECK(terrain.commitMap(staged));
    CHECK(terrain.mapMatches(8,4));
    CHECK(terrain.detailActive());
    CHECK(terrain.detail()!=nullptr);
    CHECK(!terrain.commitMap(std::move(staged)));
    CHECK(terrain.pendingMeshGpuRetirements()>oldRetire);
    terrain.shutdown(dev);
}

TEST(terrain_full_map_stages_all_chunks_apron_and_water_before_publish) {
    fogfaulttest::Device dev;
    game::Rules rules=skirmishRules();
    game::TerrainRenderer terrain;
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    terrain.init(dev,rules,missing,"");
    game::MapGrid previous;
    previous.init(4,4);
    for(auto& flag:previous.flags)flag=game::kCellGround;
    CHECK(terrain.build(dev,previous,false));
    CHECK(terrain.stats().chunks==1);
    CHECK(terrain.pendingMeshGpuRetirements()==0);

    game::MapGrid replacement;
    replacement.init(65,4); // three chunks; the second can fail late
    for(auto& flag:replacement.flags)flag=game::kCellGround;
    replacement.flags[0]=game::kCellWater; // sheet is uploaded after the apron
    auto beforeDestroyed=dev.destroyedBuffers;
    dev.failBuffer=dev.bufferAttempts+4; // second chunk index buffer
    bool failed=false;
    try {(void)terrain.build(dev,replacement,false);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(terrain.built());
    CHECK(terrain.stats().chunks==1);
    CHECK(terrain.pendingMeshGpuRetirements()==0);
    CHECK(dev.destroyedBuffers==beforeDestroyed+3); // staged first pair + partial second
    dev.failBuffer=0;
    CHECK(!terrain.build(dev,previous,false)); // original map/hash still active

    beforeDestroyed=dev.destroyedBuffers;
    dev.failBuffer=dev.bufferAttempts+10; // all 3 chunk pairs, apron pair, water IB
    failed=false;
    try {(void)terrain.build(dev,replacement,false);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(terrain.built());
    CHECK(terrain.stats().chunks==1);
    CHECK(terrain.pendingMeshGpuRetirements()==0);
    CHECK(dev.destroyedBuffers==beforeDestroyed+9);
    dev.failBuffer=0;

    CHECK(terrain.build(dev,replacement,false));
    CHECK(terrain.stats().chunks==3);
    CHECK(terrain.pendingMeshGpuRetirements()>=4); // old chunk and apron held until GPU completion
    terrain.shutdown(dev);
    CHECK(terrain.pendingMeshGpuRetirements()==0);
}

TEST(terrain_full_map_texture_allocation_and_upload_failure_preserve_old_frame) {
    fogfaulttest::Device dev;
    game::Rules rules=skirmishRules();
    game::TerrainRenderer terrain;
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    terrain.init(dev,rules,missing,"");
    game::MapGrid previous;
    previous.init(4,4);
    for(auto& flag:previous.flags)flag=game::kCellGround;
    CHECK(terrain.build(dev,previous,false));
    CHECK(terrain.pendingMeshGpuRetirements()==0);
    game::MapGrid next;
    next.init(65,4); // three chunks + apron, eight private buffers
    for(auto& flag:next.flags)flag=game::kCellGround;

    size_t oldTextures=dev.destroyedTextures;
    size_t oldBuffers=dev.destroyedBuffers;
    dev.failTexture=dev.textureAttempts+3; // after allocating two staging textures
    bool failed=false;
    try {(void)terrain.build(dev,next,false);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(terrain.built() && terrain.stats().chunks==1);
    CHECK(terrain.pendingMeshGpuRetirements()==0);
    CHECK(dev.destroyedTextures==oldTextures+2);
    CHECK(dev.destroyedBuffers==oldBuffers+8);
    dev.failTexture=0;
    CHECK(!terrain.build(dev,previous,false)); // old map still owns its textures and hash

    oldTextures=dev.destroyedTextures;
    oldBuffers=dev.destroyedBuffers;
    dev.failTextureUpdate=dev.textureUpdates+2; // staged cell upload succeeds, splat fails
    failed=false;
    try {(void)terrain.build(dev,next,false);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(terrain.built() && terrain.stats().chunks==1);
    CHECK(terrain.pendingMeshGpuRetirements()==0);
    CHECK(dev.destroyedTextures==oldTextures+4);
    CHECK(dev.destroyedBuffers==oldBuffers+8);
    dev.failTextureUpdate=0;

    CHECK(terrain.build(dev,next,false));
    CHECK(terrain.stats().chunks==3);
    CHECK(terrain.pendingMeshGpuRetirements()>=8); // old 4 textures + old chunk/apron buffers
    terrain.shutdown(dev);
    CHECK(terrain.pendingMeshGpuRetirements()==0);
}

TEST(terrain_detail_stage_rolls_back_late_lod_and_normal_splat_failures) {
    fogfaulttest::Device dev;
    game::TerrainRenderer terrain;
    game::Rules rules=skirmishRules();
    const render::FileReader smooth=[](const std::string& path,std::string& out) {
        if(path!="game.json")return false;
        out=R"({"terrain":{"style":"smooth","detailLook":{"scale":2}}})";
        return true;
    };
    terrain.init(dev,rules,smooth,"");
    game::MapGrid previous;
    previous.init(4,4);
    for(auto& flag:previous.flags)flag=game::kCellGround;
    CHECK(terrain.build(dev,previous,false));
    CHECK(terrain.built() && terrain.detailActive());
    CHECK(terrain.detail()!=nullptr);
    CHECK(terrain.stats().chunks==1);
    CHECK(terrain.pendingMeshGpuRetirements()==0);
    const float publishedHeight=terrain.surfaceAt(previous,1.5f,1.5f);

    game::MapGrid next;
    next.init(65,4); // 3 detail chunks, one coarse LOD per chunk
    for(auto& flag:next.flags)flag=game::kCellGround;
    auto oldTextureDeletes=dev.destroyedTextures;
    dev.failTexture=dev.textureAttempts+6; // after 4 cell and 1 detail-normal textures
    bool failed=false;
    try {(void)terrain.build(dev,next,false);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(terrain.built() && terrain.detailActive());
    CHECK(terrain.stats().chunks==1);
    CHECK(terrain.pendingMeshGpuRetirements()==0);
    CHECK(dev.destroyedTextures==oldTextureDeletes+5);
    CHECK(std::fabs(terrain.surfaceAt(previous,1.5f,1.5f)-publishedHeight)<1e-5f);
    dev.failTexture=0;
    CHECK(!terrain.build(dev,previous,false)); // unchanged source remains published

    oldTextureDeletes=dev.destroyedTextures;
    dev.failTextureUpdate=dev.textureUpdates+4; // fail detail splat update
    failed=false;
    try {(void)terrain.build(dev,next,false);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(terrain.stats().chunks==1);
    CHECK(terrain.pendingMeshGpuRetirements()==0);
    CHECK(dev.destroyedTextures==oldTextureDeletes+6);
    dev.failTextureUpdate=0;

    const auto oldBufferDeletes=dev.destroyedBuffers;
    dev.failBuffer=dev.bufferAttempts+8; // apron 2; third coarse LOD index fails
    failed=false;
    try {(void)terrain.build(dev,next,false);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(terrain.stats().chunks==1);
    CHECK(terrain.pendingMeshGpuRetirements()==0);
    CHECK(dev.destroyedBuffers==oldBufferDeletes+7);
    dev.failBuffer=0;
    CHECK(terrain.build(dev,next,false));
    CHECK(terrain.detailActive() && terrain.stats().chunks==3);
    CHECK(terrain.pendingMeshGpuRetirements()>=10);

    // A same-size editor cell change is now staged too, not published chunk
    // by chunk. The previous detail height must survive a late upload fault.
    const float nextHeight=terrain.surfaceAt(next,0.5f,0.5f);
    game::MapGrid edited=next;
    edited.level[0]=1;
    const auto pending=terrain.pendingMeshGpuRetirements();
    dev.failTextureUpdate=dev.textureUpdates+4;
    failed=false;
    try {(void)terrain.build(dev,edited,false);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(terrain.stats().chunks==3);
    CHECK(terrain.pendingMeshGpuRetirements()==pending);
    CHECK(std::fabs(terrain.surfaceAt(next,0.5f,0.5f)-nextHeight)<1e-5f);
    dev.failTextureUpdate=0;
    CHECK(terrain.build(dev,edited,false));
    CHECK(terrain.detailActive());
    terrain.shutdown(dev);
    CHECK(terrain.pendingMeshGpuRetirements()==0);
}

TEST(terrain_detail_incremental_rebuild_only_uploads_dirty_chunk_and_rolls_back) {
    fogfaulttest::Device dev;
    game::TerrainRenderer terrain;
    game::Rules rules=skirmishRules();
    const render::FileReader smooth=[](const std::string& path,std::string& out) {
        if(path!="game.json")return false;
        out=R"({"terrain":{"style":"smooth","detailLook":{"scale":2}}})";
        return true;
    };
    terrain.init(dev,rules,smooth,"");
    game::MapGrid grid;
    grid.init(65,4); // three 32-cell chunks
    for(auto& flag:grid.flags)flag=game::kCellGround;
    CHECK(terrain.build(dev,grid,false));
    CHECK(terrain.detailActive());
    CHECK(terrain.stats().chunks==3);
    const auto buffersBefore=dev.bufferAttempts;
    const auto retiredBefore=terrain.pendingMeshGpuRetirements();
    const float heightBefore=terrain.surfaceAt(grid,1.5f,1.5f);

    grid.flags[1] |= game::kCellRock; // far from chunk 1/2 boundaries
    const auto deletedBefore=dev.destroyedBuffers;
    dev.failBuffer=dev.bufferAttempts+2; // fail the dirty coarse LOD index
    bool failed=false;
    try {(void)terrain.build(dev,grid,false);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(terrain.stats().chunks==3);
    CHECK(terrain.pendingMeshGpuRetirements()==retiredBefore);
    CHECK(dev.destroyedBuffers==deletedBefore+1); // new unpublished VB
    dev.failBuffer=0;

    const auto successfulStart=dev.bufferAttempts;
    CHECK(terrain.build(dev,grid,false));
    CHECK(terrain.stats().chunks==3);
    CHECK(terrain.stats().rebuilt==1);
    CHECK(dev.bufferAttempts==successfulStart+2); // one VB/IB, not 3 chunks
    CHECK(terrain.pendingMeshGpuRetirements()>retiredBefore);
    const auto afterEdit=dev.bufferAttempts;
    CHECK(!terrain.build(dev,grid,false)); // no redundant coarse rebuild
    CHECK(dev.bufferAttempts==afterEdit);
    CHECK(std::isfinite(heightBefore));
    CHECK(dev.bufferAttempts-buffersBefore<12); // two attempts (fault) + two successful
    terrain.shutdown(dev);
    CHECK(terrain.pendingMeshGpuRetirements()==0);
}

TEST(terrain_detail_incremental_explicit_splat_edit_keeps_all_chunk_buffers) {
    fogfaulttest::Device dev;
    game::TerrainRenderer terrain;
    game::Rules rules=skirmishRules();
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    terrain.init(dev,rules,missing,"");
    game::MapGrid grid;
    grid.init(65,4);
    for(auto& flag:grid.flags)flag=game::kCellGround;
    game::terrain::DetailSurface surface;
    surface.init(65,4,2);
    std::vector<uint8_t> splat(surface.hgt.size()*4,0);
    for(size_t i=0;i<surface.hgt.size();++i)splat[i*4]=255;
    terrain.setDetail(&surface,&splat);
    CHECK(terrain.build(dev,grid,false));
    CHECK(terrain.detailActive());
    const auto beforeBuffer=dev.bufferAttempts;
    const auto beforeRetired=terrain.pendingMeshGpuRetirements();
    const auto h=terrain.surfaceAt(grid,1.5f,1.5f);
    const size_t sample=size_t(3*surface.sw()+5);
    splat[sample*4]=0;
    splat[sample*4+1]=255;
    terrain.setDetail(&surface,&splat);

    dev.failTextureUpdate=dev.textureUpdates+4;
    bool failed=false;
    try {(void)terrain.build(dev,grid,false);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(terrain.pendingMeshGpuRetirements()==beforeRetired);
    CHECK(dev.bufferAttempts==beforeBuffer);
    dev.failTextureUpdate=0;
    CHECK(terrain.build(dev,grid,false));
    CHECK(terrain.stats().rebuilt==0);
    CHECK(dev.bufferAttempts==beforeBuffer); // splat only: preserve all LODs
    CHECK(std::fabs(terrain.surfaceAt(grid,1.5f,1.5f)-h)<1e-5f);
    CHECK(terrain.pendingMeshGpuRetirements()>beforeRetired);
    terrain.shutdown(dev);
    CHECK(terrain.pendingMeshGpuRetirements()==0);
}

TEST(terrain_gpu_kit_staging_recovers_from_allocation_and_idle_failure) {
    fogfaulttest::Device dev;
    game::Rules rules=skirmishRules();
    game::TerrainRenderer terrain;
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    dev.failTexture=2;
    bool failed=false;
    try {terrain.init(dev,rules,missing,"");}
    catch(const std::runtime_error&) {failed=true;}
    CHECK(failed);
    CHECK(!terrain.ownsGpuResources());
    CHECK(dev.destroyedTextures==1); // unpublished first fallback
    dev.failTexture=0;
    terrain.init(dev,rules,missing,"");
    CHECK(terrain.ownsGpuResources());

    const size_t previousDestroyed=dev.destroyedTextures;
    dev.idleAllowed=false;
    failed=false;
    try {terrain.init(dev,rules,missing,"");}
    catch(const std::runtime_error&) {failed=true;}
    CHECK(failed);
    CHECK(terrain.ownsGpuResources());
    CHECK(dev.destroyedTextures==previousDestroyed+3); // only staging kit
    CHECK(!terrain.shutdownAfterGpuIdle(dev));
    CHECK(terrain.ownsGpuResources());

    fogfaulttest::Device foreign;
    bool wrongDevice=false;
    try {terrain.init(foreign,rules,missing,"");}
    catch(const std::logic_error&) {wrongDevice=true;}
    CHECK(wrongDevice);
    CHECK(!foreign.textureAttempts);

    dev.idleAllowed=true;
    terrain.init(dev,rules,missing,"");
    CHECK(terrain.ownsGpuResources());
    CHECK(terrain.shutdownAfterGpuIdle(dev));
    CHECK(!terrain.ownsGpuResources());
}

TEST(groundfx_gpu_kit_staging_recovers_from_pipeline_texture_idle_failure) {
    fogfaulttest::Device dev;
    game::Rules rules=skirmishRules();
    game::GameGroundFx fx;
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    dev.failPipeline=1;
    bool failed=false;
    try {fx.init(dev,rules,missing,"");}
    catch(const std::runtime_error&) {failed=true;}
    CHECK(failed);
    CHECK(!fx.ownsGpuResources());
    CHECK(dev.destroyedShaders==1);
    dev.failPipeline=0;

    dev.failTexture=dev.textureAttempts+1;
    failed=false;
    try {fx.init(dev,rules,missing,"");}
    catch(const std::runtime_error&) {failed=true;}
    CHECK(failed);
    CHECK(!fx.ownsGpuResources());
    dev.failTexture=0;

    fx.init(dev,rules,missing,"");
    CHECK(fx.ownsGpuResources());
    const bool publishedTerritory=fx.territoryOn();
    const size_t previousShaders=dev.destroyedShaders;
    const size_t previousPipes=dev.destroyedPipelines;
    const size_t previousTextures=dev.destroyedTextures;
    dev.idleAllowed=false;
    failed=false;
    try {fx.init(dev,rules,missing,"");}
    catch(const std::runtime_error&) {failed=true;}
    CHECK(failed);
    CHECK(fx.ownsGpuResources());  // old kit still published
    CHECK(fx.territoryOn()==publishedTerritory);
    CHECK(dev.destroyedShaders==previousShaders+1);
    CHECK(dev.destroyedPipelines==previousPipes+1);
    CHECK(dev.destroyedTextures==previousTextures+3); // white + 2 generated kit textures
    CHECK(!fx.shutdownAfterGpuIdle(dev));
    CHECK(fx.ownsGpuResources());
    fogfaulttest::Device foreign;
    bool wrongDevice=false;
    try {fx.init(foreign,rules,missing,"");}
    catch(const std::logic_error&) {wrongDevice=true;}
    CHECK(wrongDevice);
    CHECK(foreign.shaderAttempts==0);

    dev.idleAllowed=true;
    fx.init(dev,rules,missing,"");
    CHECK(fx.ownsGpuResources());
    CHECK(fx.shutdownAfterGpuIdle(dev));
    CHECK(!fx.ownsGpuResources());
}

TEST(lens_road_prepared_weather_only_preserves_wheel_surface_generation) {
    fogfaulttest::Device dev;
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    roads::RoadView roads;
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    roads.init(dev,Json(),missing);
    roads::RoadNetwork network;
    roads::RoadNode a,b;
    a.id=1;b.id=2;
    a.p={Real::fromInt(4),Real::fromInt(6)};
    b.p={Real::fromInt(55),Real::fromInt(6)};
    network.nodes={a,b};
    roads::RoadEdge edge;
    edge.id=1;edge.a=1;edge.b=2;
    int asphalt=0;
    for(size_t i=0;i<roads.types().size();++i)
        if(roads.types()[i].surface==roads::RoadSurface::Asphalt &&
           roads.types()[i].drivable()) {asphalt=int(i);break;}
    edge.typeIndex=asphalt;edge.type=roads.types()[size_t(asphalt)].id;
    network.edges={edge};
    roads.setNetwork(network);
    render::Camera camera;
    camera.target={30,0,6};camera.distance=110;camera.pitch=1.0f;
    const std::function<float(float,float)> height=[](float,float){return 0.0f;};
    renderer.beginScene(camera,800,600);
    roads.draw(renderer,height);
    renderer.render(gfx::PassDesc{});
    const auto generation=roads.surfaceGeneration();
    const auto oldHeight=roads.surfaceAt(30,6,0.0f);
    const size_t oldChunks=roads.batchStats().uploadedChunks;
    const size_t oldRetire=roads.pendingGpuRetirements();
    roads.setWeather(0.75f,0.85f);
    CHECK(roads.needsVisualPreparation());
    {
        auto candidate=roads.prepareRebuild(dev,height);
        CHECK(candidate!=nullptr);
        CHECK(roads.surfaceGeneration()==generation);
        CHECK(roads.pendingGpuRetirements()==oldRetire);
        // Discarding a prepared weather candidate must not retire old film.
    }
    CHECK(roads.needsVisualPreparation());
    CHECK(roads.surfaceGeneration()==generation);
    auto candidate=roads.prepareRebuild(dev,height);
    CHECK(candidate!=nullptr);
    roads.commitRebuild(candidate);
    CHECK(!roads.needsVisualPreparation());
    CHECK(roads.surfaceGeneration()==generation);
    CHECK(roads.batchStats().uploadedChunks==oldChunks);
    CHECK(roads.surfaceAt(30,6,0.0f)==oldHeight);
    const auto publishedRetire=roads.pendingGpuRetirements();
    roads.commitRebuild(std::move(candidate)); // no duplicate retirement
    CHECK(roads.pendingGpuRetirements()==publishedRetire);
    roads.shutdown(dev);
    renderer.shutdown();
}

TEST(lens_road_shore_fog_cohort_late_fog_failure_preserves_all_published_owners) {
    fogfaulttest::Device dev;
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    roads::RoadView roads;
    game::GameShoreView shores;
    view::VisibilityField fog;
    roads.init(dev,Json(),missing);
    shores.init(dev,Json(),missing);
    CHECK(fog.init(dev));
    const std::function<float(float,float)> height=[](float,float){return 0.0f;};
    fog.build(dev,100,48,height);

    roads::RoadNetwork network;
    roads::RoadNode a,b;
    a.id=1;b.id=2;
    a.p={Real::fromInt(4),Real::fromInt(6)};
    b.p={Real::fromInt(92),Real::fromInt(6)};
    network.nodes={a,b};
    roads::RoadEdge e;
    e.id=1;e.a=1;e.b=2;
    int asphalt=0;
    for(size_t i=0;i<roads.types().size();++i)
        if(roads.types()[i].surface==roads::RoadSurface::Asphalt &&
           roads.types()[i].drivable()) {asphalt=int(i);break;}
    e.typeIndex=asphalt;e.type=roads.types()[size_t(asphalt)].id;
    network.edges={e};
    roads.setNetwork(network);
    const Json shoreMap=Json::parse(R"JSON({
      "waterNetwork":{"bodies":[{"id":1,"kind":"sea","side":"south",
        "shore":[[4,12],[92,12]],
        "shores":[{"side":1,"from":0,"to":1000,"type":"embankment"}]}]}
    })JSON");
    shores.setMap(shoreMap);
    render::Camera camera;
    camera.target={48,0,8};camera.distance=150;camera.pitch=1.0f;
    renderer.beginScene(camera,1200,800);
    roads.draw(renderer,height);
    shores.draw(renderer,height,0.0f,100,48);
    renderer.render(gfx::PassDesc{});
    const std::vector<uint8_t> visible(size_t(100*48),2);
    CHECK(fog.update(visible,100,48,1.0));
    const auto oldFog=fog.texture().id;
    const uint64_t oldRoadGeneration=roads.surfaceGeneration();
    const auto oldRoadRetired=roads.pendingGpuRetirements();
    const auto oldShoreRetired=shores.pendingGpuRetirements();
    const auto oldFogRetired=fog.pendingGpuRetirements();
    const auto oldWheelHeight=roads.surfaceAt(48,6,0);

    network.nodes[1].p.x=Real::fromInt(98);
    roads.setNetwork(network);
    shores.invalidateGround();
    const std::vector<uint8_t> changedVision(size_t(100*48),0);
    struct RoadPart final: render::OwnerPrepareCommit::Participant {
        roads::RoadView& road;gfx::Device& dev;
        const std::function<float(float,float)>& ground;
        std::shared_ptr<roads::RoadView::PreparedRebuild> pending;
        RoadPart(roads::RoadView& r,gfx::Device& d,
                 const std::function<float(float,float)>& h)
            :road(r),dev(d),ground(h){}
        void prepare() override {pending=road.prepareRebuild(dev,ground);}
        void commit() noexcept override {road.commitRebuild(std::move(pending));}
        void rollback() noexcept override {pending.reset();}
    } roadPart(roads,dev,height);
    struct ShorePart final: render::OwnerPrepareCommit::Participant {
        game::GameShoreView& shore;gfx::Device& dev;
        const std::function<float(float,float)>& ground;
        std::shared_ptr<game::GameShoreView::PreparedRebuild> pending;
        ShorePart(game::GameShoreView& s,gfx::Device& d,
                  const std::function<float(float,float)>& h)
            :shore(s),dev(d),ground(h){}
        void prepare() override {
            pending=shore.prepareRebuild(dev,ground,0.0f,100,48);
        }
        void commit() noexcept override {shore.commitRebuild(std::move(pending));}
        void rollback() noexcept override {pending.reset();}
    } shorePart(shores,dev,height);
    struct FogPart final: render::OwnerPrepareCommit::Participant {
        view::VisibilityField& fog;fogfaulttest::Device& dev;
        const std::vector<uint8_t>& vision;
        std::unique_ptr<view::VisibilityField::PreparedUpdate> pending;
        bool fail=false;
        FogPart(view::VisibilityField& f,fogfaulttest::Device& d,
                const std::vector<uint8_t>& v):fog(f),dev(d),vision(v){}
        void prepare() override {
            if(fail)dev.failTextureUpdate=dev.textureUpdates+1;
            pending=fog.prepareUpdate(vision,100,48,2.0);
            dev.failTextureUpdate=0;
        }
        void commit() noexcept override {
            if(pending) {
                try {(void)fog.commitPreparedUpdate(std::move(pending));}
                catch(...) {std::terminate();}
            }
        }
        void rollback() noexcept override {
            dev.failTextureUpdate=0;
            pending.reset();
        }
    } fogPart(fog,dev,changedVision);
    fogPart.fail=true;
    const auto beforeCleanup=dev.destroyedBuffers;
    bool failed=false;
    {
        render::OwnerPrepareCommit transaction;
        transaction.add(roadPart);
        transaction.add(shorePart);
        transaction.add(fogPart);
        try {transaction.prepareAll();}
        catch(const std::runtime_error&){failed=true;}
        CHECK(failed);
        CHECK(!transaction.publish());
    }
    CHECK(dev.destroyedBuffers>beforeCleanup);
    CHECK(roads.needsRebuild() && shores.needsVisualPreparation(0.0f,100,48));
    CHECK(roads.surfaceGeneration()==oldRoadGeneration);
    CHECK(roads.surfaceAt(48,6,0)==oldWheelHeight);
    CHECK(roads.pendingGpuRetirements()==oldRoadRetired);
    CHECK(shores.pendingGpuRetirements()==oldShoreRetired);
    CHECK(fog.pendingGpuRetirements()==oldFogRetired);
    CHECK(fog.texture().id==oldFog);
    fogPart.fail=false;
    {
        render::OwnerPrepareCommit transaction;
        transaction.add(roadPart);
        transaction.add(shorePart);
        transaction.add(fogPart);
        transaction.prepareAll();
        CHECK(roads.surfaceGeneration()==oldRoadGeneration);
        CHECK(fog.texture().id==oldFog);
        CHECK(transaction.publish());
    }
    CHECK(roads.surfaceGeneration()==oldRoadGeneration+1);
    CHECK(!roads.needsRebuild() && !shores.needsVisualPreparation(0.0f,100,48));
    CHECK(roads.pendingGpuRetirements()>oldRoadRetired);
    CHECK(shores.pendingGpuRetirements()>oldShoreRetired);
    CHECK(fog.pendingGpuRetirements()>oldFogRetired);
    CHECK(fog.texture().id!=oldFog);
    roads.shutdown(dev);
    shores.shutdown(dev);
    CHECK(fog.shutdownAfterGpuIdle());
    renderer.shutdown();
}

TEST(owner_prepare_commit_rolls_back_earlier_gpu_owners_on_late_prepare_failure) {
    struct Participant final : render::OwnerPrepareCommit::Participant {
        int& published;
        int nextValue;
        bool fail=false;
        bool prepared=false;
        int committed=0,rolledBack=0;
        Participant(int& value,int next,bool error=false)
            :published(value),nextValue(next),fail(error){}
        void prepare() override {
            prepared=true;
            if(fail)throw std::runtime_error("late GPU owner failed");
        }
        void commit() noexcept override {
            if(prepared) {published=nextValue; ++committed; prepared=false;}
        }
        void rollback() noexcept override {
            if(prepared) {prepared=false; ++rolledBack;}
        }
    };
    int geometry=10,visibility=20,shores=30;
    Participant a(geometry,11),b(visibility,21),c(shores,31,true);
    bool failed=false;
    {
        render::OwnerPrepareCommit transaction;
        transaction.add(a);transaction.add(b);transaction.add(c);
        CHECK(transaction.participantCount()==3);
        try {transaction.prepareAll();}
        catch(const std::runtime_error&){failed=true;}
        CHECK(failed);
        CHECK(!transaction.publish());
        CHECK(!transaction.published());
    }
    CHECK(geometry==10 && visibility==20 && shores==30);
    CHECK(a.committed==0 && b.committed==0 && c.committed==0);
    CHECK(a.rolledBack==1 && b.rolledBack==1 && c.rolledBack==1);
    c.fail=false;
    {
        render::OwnerPrepareCommit transaction;
        transaction.add(a);transaction.add(b);transaction.add(c);
        transaction.prepareAll();
        CHECK(transaction.prepared());
        CHECK(geometry==10 && visibility==20 && shores==30);
        CHECK(transaction.publish());
        CHECK(transaction.published());
    }
    CHECK(geometry==11 && visibility==21 && shores==31);
    CHECK(a.committed==1 && b.committed==1 && c.committed==1);
}

TEST(lens_stage48b3b2_resized_map_prewarms_all_five_owners) {
    fogfaulttest::Device dev;
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    game::Rules rules=skirmishRules();
    const render::FileReader missing=[](const std::string&,std::string&){
        return false;
    };
    game::GameView view;
    CHECK(view.init(dev,rules,missing));
    game::MapGrid oldMap;oldMap.init(6,5);
    for(auto& flag:oldMap.flags)flag=game::kCellGround;
    view.buildTerrain(dev,oldMap);
    game::GameScene scene;
    render::Camera camera;
    camera.target={4,0,3};camera.distance=25;camera.pitch=1.0f;
    std::vector<uint8_t> oldVisibility(
        size_t(oldMap.w)*size_t(oldMap.h),2);
    renderer.beginScene(camera,640,480);
    view.draw(renderer,scene,1.0,&oldVisibility,oldMap);
    renderer.render(gfx::PassDesc{});

    game::MapGrid replacement;replacement.init(10,7);
    for(auto& flag:replacement.flags)flag=game::kCellGround;
    replacement.corner.assign(
        size_t(replacement.w+1)*size_t(replacement.h+1),32);
    std::vector<uint8_t> vision(
        size_t(replacement.w)*size_t(replacement.h),2);
    renderer.beginScene(camera,640,480);
    CHECK(view.prepareTerrainAtomicFrame(
        dev,replacement,renderer,scene,2.0,&vision));
    CHECK(!view.surfacePresentationMapReady(replacement));
    CHECK(view.surfacePresentationMapReady(oldMap));
    renderer.beginScene(camera,640,480);
    view.draw(renderer,scene,2.0,&vision,replacement);
    CHECK(view.surfacePresentationMapReady(replacement));
    CHECK(std::fabs(view.heightAt(replacement,3.5f,2.5f)-
                    2.0f)<1e-4f);
    CHECK(view.visualFrameReadyFor(replacement,2.0));
    renderer.render(gfx::PassDesc{});
    view.shutdown(dev);
    renderer.shutdown();
}

TEST(lens_stage48b3b2_unpublished_map_lease_consumes_with_primary) {
    fogfaulttest::Device dev;
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    game::Rules rules=skirmishRules();
    const render::FileReader missing=[](const std::string&,std::string&){
        return false;
    };
    game::GameView view;
    CHECK(view.init(dev,rules,missing));
    game::MapGrid grid;grid.init(8,6);
    for(auto& flag:grid.flags)flag=game::kCellGround|game::kCellRoad;
    view.buildTerrain(dev,grid);
    game::GameScene scene;
    const std::vector<uint8_t> vision(size_t(grid.w)*size_t(grid.h),2);
    render::Camera camera;
    camera.target={4,0,3};camera.distance=25;camera.pitch=1.0f;
    renderer.beginScene(camera,640,480);
    view.draw(renderer,scene,1.0,&vision,grid);
    renderer.render(gfx::PassDesc{});

    const float previousHeight=view.heightAt(grid,4.5f,3.5f);
    const uint64_t previousRoad=view.roads().surfaceGeneration();
    grid.corner.assign(size_t(grid.w+1)*size_t(grid.h+1),16);
    renderer.beginScene(camera,640,480);
    CHECK(view.prepareTerrainAtomicFrame(
        dev,grid,renderer,scene,2.0,&vision));
    const auto staged=view.surfacePrewarmStats();
    CHECK(staged.staged>=1);
    CHECK(std::fabs(view.heightAt(grid,4.5f,3.5f)-
                    previousHeight)<1e-5f);
    CHECK(view.roads().surfaceGeneration()==previousRoad);
    CHECK(!view.visualFrameReadyFor(grid,1.0));
    CHECK(!view.visualFrameReadyFor(grid,2.0));
    // Ordinary LENS prewarm must reuse the pending topology owner instead
    // of preparing the old geometry for a second time.
    CHECK(view.prepareMapFrame(renderer,scene,2.0,&vision,grid));
    CHECK(view.surfacePrewarmStats().staged==staged.staged);
    renderer.beginScene(camera,640,480);
    view.draw(renderer,scene,2.0,&vision,grid);
    const auto published=view.surfacePrewarmStats();
    CHECK(published.consumed==staged.consumed+1);
    CHECK(published.discarded==staged.discarded);
    CHECK(std::fabs(view.heightAt(grid,4.5f,3.5f)-1.0f)<1e-4f);
    CHECK(view.roads().surfaceGeneration()==previousRoad+1);
    CHECK(view.visualFrameReadyFor(grid,2.0));
    renderer.render(gfx::PassDesc{});
    view.shutdown(dev);
    renderer.shutdown();
}

TEST(lens_stage48b3b2_stale_map_lease_discards_and_rebuilds) {
    fogfaulttest::Device dev;
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    game::Rules rules=skirmishRules();
    const render::FileReader missing=[](const std::string&,std::string&){
        return false;
    };
    game::GameView view;
    CHECK(view.init(dev,rules,missing));
    game::MapGrid grid;grid.init(8,6);
    for(auto& flag:grid.flags)flag=game::kCellGround;
    view.buildTerrain(dev,grid);
    game::GameScene scene;
    const std::vector<uint8_t> visible(size_t(grid.w)*size_t(grid.h),2);
    render::Camera camera;
    camera.target={4,0,3};camera.distance=25;camera.pitch=1.0f;
    renderer.beginScene(camera,640,480);
    view.draw(renderer,scene,1.0,&visible,grid);
    renderer.render(gfx::PassDesc{});
    const uint64_t beforeRoad=view.roads().surfaceGeneration();
    grid.corner.assign(size_t(grid.w+1)*size_t(grid.h+1),16);
    renderer.beginScene(camera,640,480);
    CHECK(view.prepareTerrainAtomicFrame(
        dev,grid,renderer,scene,2.0,&visible));
    const auto before=view.surfacePrewarmStats();
    grid.corner[0]=32;  // same pointer, stale topology candidate
    renderer.beginScene(camera,640,480);
    CHECK(!view.prepareMapFrame(renderer,scene,2.0,&visible,grid));
    renderer.beginScene(camera,640,480);
    view.draw(renderer,scene,2.0,&visible,grid);
    const auto after=view.surfacePrewarmStats();
    CHECK(after.discarded==before.discarded+1);
    CHECK(after.consumed==before.consumed);
    CHECK(view.roads().surfaceGeneration()==beforeRoad+1);
    CHECK(std::fabs(view.heightAt(grid,4.5f,3.5f)-1.0f)<1e-4f);
    CHECK(view.visualFrameReadyFor(grid,2.0));
    renderer.render(gfx::PassDesc{});
    view.shutdown(dev);
    renderer.shutdown();
}

TEST(lens_stage48b3b2_failed_prewarm_preserves_live_map) {
    fogfaulttest::Device dev;
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    game::Rules rules=skirmishRules();
    const render::FileReader missing=[](const std::string&,std::string&){
        return false;
    };
    game::GameView view;
    CHECK(view.init(dev,rules,missing));
    game::MapGrid grid;grid.init(8,6);
    for(auto& flag:grid.flags)flag=game::kCellGround;
    view.buildTerrain(dev,grid);
    const float oldHeight=view.heightAt(grid,3.5f,3.5f);
    const auto oldRoad=view.roads().surfaceGeneration();
    const auto oldRetirement=view.pendingModelRetirements();
    grid.corner.assign(size_t(grid.w+1)*size_t(grid.h+1),16);
    game::GameScene scene;
    const std::vector<uint8_t> visible(size_t(grid.w)*size_t(grid.h),2);
    render::Camera camera;
    camera.target={4,0,3};camera.distance=25;camera.pitch=1.0f;
    renderer.beginScene(camera,640,480);
    dev.failBuffer=dev.bufferAttempts+1;
    bool failed=false;
    try {(void)view.prepareTerrainAtomicFrame(
        dev,grid,renderer,scene,2.0,&visible);}
    catch(const std::runtime_error&){failed=true;}
    dev.failBuffer=0;
    CHECK(failed);
    CHECK(std::fabs(view.heightAt(grid,3.5f,3.5f)-
                    oldHeight)<1e-4f);
    CHECK(view.roads().surfaceGeneration()==oldRoad);
    CHECK(view.pendingModelRetirements()==oldRetirement);
    CHECK(!view.visualFrameReadyFor(grid,2.0));
    renderer.beginScene(camera,640,480);
    CHECK(view.prepareTerrainAtomicFrame(
        dev,grid,renderer,scene,2.0,&visible));
    renderer.beginScene(camera,640,480);
    view.draw(renderer,scene,2.0,&visible,grid);
    CHECK(std::fabs(view.heightAt(grid,3.5f,3.5f)-1.0f)<1e-4f);
    CHECK(view.visualFrameReadyFor(grid,2.0));
    renderer.render(gfx::PassDesc{});
    view.shutdown(dev);
    renderer.shutdown();
}

TEST(lens_stage48b3b1_scene_groundfx_uses_unpublished_terrain_and_rolls_back) {
    struct InspectingDevice final : fogfaulttest::Device {
        bool inspecting=false,failGround=false,sawGround=false;
        game::GameScene* mutateScene=nullptr;
        gfx::BufferHandle createBuffer(const gfx::BufferDesc& desc) override {
            if(inspecting && desc.type==gfx::BufferType::Vertex &&
               desc.data && desc.size>=3*sizeof(render::MeshVertex) &&
               desc.size%sizeof(render::MeshVertex)==0) {
                const auto* raw=static_cast<const uint8_t*>(desc.data);
                for(size_t off=0;off<desc.size;off+=sizeof(render::MeshVertex)) {
                    render::MeshVertex vertex{};
                    std::memcpy(&vertex,raw+off,sizeof vertex);
                    if(std::isfinite(vertex.pos.x) &&
                       std::isfinite(vertex.pos.y) &&
                       std::isfinite(vertex.pos.z) &&
                       vertex.pos.x>0.0f && vertex.pos.x<8.0f &&
                       vertex.pos.z>0.0f && vertex.pos.z<6.0f &&
                       vertex.pos.y>1.9f && vertex.pos.y<2.3f) {
                        sawGround=true;
                        if(mutateScene) {
                            mutateScene->viewer=uint8_t(mutateScene->viewer+1);
                            mutateScene=nullptr;
                        }
                        if(failGround)return {};
                        break;
                    }
                }
            }
            return fogfaulttest::Device::createBuffer(desc);
        }
    };
    InspectingDevice dev;
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    game::Rules rules=skirmishRules();
    const render::FileReader missing=[](const std::string&,std::string&){
        return false;
    };
    game::GameView view;
    CHECK(view.init(dev,rules,missing));
    game::MapGrid grid;grid.init(8,6);
    for(auto& flag:grid.flags)
        flag=game::kCellGround|game::kCellRoad;
    view.buildTerrain(dev,grid);
    game::GameScene scene;
    const std::vector<uint8_t> visible(size_t(grid.w)*size_t(grid.h),2);
    render::Camera camera;
    camera.target={4,0,3};camera.distance=25;camera.pitch=1.0f;
    renderer.beginScene(camera,640,480);
    view.draw(renderer,scene,1.0,&visible,grid);
    renderer.render(gfx::PassDesc{});
    const float beforeHeight=view.heightAt(grid,4.5f,3.5f);
    const auto oldRoads=view.roads().surfaceGeneration();
    const auto oldRetirements=view.pendingModelRetirements();
    CHECK(std::fabs(beforeHeight)<1e-4f);

    // The live GPU Terrain still represents height zero. GroundFX can
    // only generate vertices near Y=2 from the PRIVATE staged terrain.
    grid.corner.assign(size_t(grid.w+1)*size_t(grid.h+1),32);
    renderer.beginScene(camera,640,480);
    dev.inspecting=true;
    dev.failGround=true;
    bool rejected=false;
    try {
        view.buildTerrainAtomicScene(dev,grid,renderer,scene,2.0,&visible);
    }catch(const std::runtime_error&){rejected=true;}
    dev.inspecting=false;
    CHECK(dev.sawGround && rejected);
    CHECK(std::fabs(view.heightAt(grid,4.5f,3.5f)-
                    beforeHeight)<1e-4f);
    CHECK(view.roads().surfaceGeneration()==oldRoads);
    CHECK(view.pendingModelRetirements()==oldRetirements);

    // Camera-visible scene input changed during private GPU staging:
    // even a successful set of uploads is not publishable as one scene.
    dev.sawGround=false;dev.failGround=false;dev.inspecting=true;
    dev.mutateScene=&scene;
    bool rejectedScene=false;
    try {
        view.buildTerrainAtomicScene(dev,grid,renderer,scene,2.0,&visible);
    }catch(const std::runtime_error&){rejectedScene=true;}
    dev.inspecting=false;
    CHECK(dev.sawGround && rejectedScene);
    CHECK(std::fabs(view.heightAt(grid,4.5f,3.5f)-
                    beforeHeight)<1e-4f);
    CHECK(view.roads().surfaceGeneration()==oldRoads);
    CHECK(view.pendingModelRetirements()==oldRetirements);

    // Retry on the updated, now-stable scene without a device-wide idle.
    dev.sawGround=false;dev.failGround=false;dev.inspecting=true;
    dev.idleAllowed=false;
    view.buildTerrainAtomicScene(dev,grid,renderer,scene,2.0,&visible);
    dev.inspecting=false;
    CHECK(dev.sawGround);
    CHECK(view.surfacePresentationMapReady(grid));
    CHECK(std::fabs(view.heightAt(grid,4.5f,3.5f)-2.0f)<1e-4f);
    CHECK(view.roads().surfaceGeneration()==oldRoads+1);
    CHECK(!view.publishedVisualFrame().ready());
    renderer.beginScene(camera,640,480);
    view.draw(renderer,scene,2.0,&visible,grid);
    CHECK(view.visualFrameReadyFor(grid,2.0));
    renderer.render(gfx::PassDesc{});
    dev.idleAllowed=true;
    view.shutdown(dev);
    renderer.shutdown();
}

TEST(lens_stage48b3b0_topology_discards_mid_prepare_editor_mutation) {
    // Simulate a same-pointer editor brush edit from an RHI callback while
    // the first unpublished Terrain buffer is being prepared.
    struct MutatingDevice final : fogfaulttest::Device {
        game::MapGrid* edit=nullptr;
        size_t mutateAtBuffer=0;
        bool mutated=false;
        gfx::BufferHandle createBuffer(const gfx::BufferDesc& desc) override {
            if(edit && !mutated && bufferAttempts+1==mutateAtBuffer) {
                edit->corner[0]=32;
                mutated=true;
            }
            return fogfaulttest::Device::createBuffer(desc);
        }
    };
    MutatingDevice dev;
    game::Rules rules=skirmishRules();
    const render::FileReader missing=[](const std::string&,std::string&) {
        return false;
    };
    game::GameView view;
    CHECK(view.init(dev,rules,missing));
    game::MapGrid grid;grid.init(8,6);
    for(auto& flag:grid.flags)flag=game::kCellGround;
    view.buildTerrain(dev,grid);
    const float publishedHeight=view.heightAt(grid,2.5f,2.5f);
    const uint64_t roadGeneration=view.roads().surfaceGeneration();
    const size_t pendingBefore=view.pendingModelRetirements();
    // An atomic candidate starts with an all-one-unit edited surface.
    grid.corner.assign(size_t(grid.w+1)*size_t(grid.h+1),16);
    dev.edit=&grid;
    dev.mutateAtBuffer=dev.bufferAttempts+1;
    bool rejected=false;
    try {view.buildTerrainAtomic(dev,grid);}
    catch(const std::runtime_error& e) {
        rejected=std::string(e.what()).find(
            "map source changed during topology preparation")!=
                std::string::npos;
    }
    CHECK(dev.mutated);
    CHECK(rejected);
    CHECK(std::fabs(view.heightAt(grid,2.5f,2.5f)-
                    publishedHeight)<1e-5f);
    CHECK(view.roads().surfaceGeneration()==roadGeneration);
    CHECK(view.pendingModelRetirements()==pendingBefore);
    // Retry against the now-stable source: all owners can publish together.
    dev.edit=nullptr;
    view.buildTerrainAtomic(dev,grid);
    CHECK(view.surfacePresentationMapReady(grid));
    CHECK(std::fabs(view.heightAt(grid,2.5f,2.5f)-1.0f)<1e-5f);
    CHECK(view.roads().surfaceGeneration()==roadGeneration+1);
    view.shutdown(dev);
}

TEST(lens_stage48b3a1_unbuilt_terrain_uses_rules_level_height) {
    fogfaulttest::Device dev;
    game::Rules rules=skirmishRules();
    rules.levelHeight=Real::fromInt(4);
    const render::FileReader missing=[](const std::string&,std::string&){
        return false;
    };
    game::GameView view;
    CHECK(view.init(dev,rules,missing));
    game::MapGrid grid;grid.init(3,3);
    for(auto& flag:grid.flags)flag=game::kCellGround;
    grid.level[size_t(grid.index(1,1))]=1;
    // Before TerrainRenderer's first build there is no immutable mesh
    // source snapshot. The public height query still follows Rules.
    CHECK(std::fabs(view.heightAt(grid,1.5f,1.5f)-4.0f)<1e-4f);
    view.shutdown(dev);
}

TEST(lens_stage48b3a_same_size_fog_sheet_keeps_explored_r8_history) {
    fogfaulttest::Device dev;
    view::VisibilityField fog;
    CHECK(fog.init(dev));
    const std::function<float(float,float)> flat=[](float,float){return 0.0f;};
    const std::function<float(float,float)> sculpt=[](float,float){return 2.0f;};
    fog.build(dev,8,6,flat);
    const std::vector<uint8_t> seen(size_t(8*6),2);
    CHECK(fog.update(seen,8,6,1.0));
    const auto previousTexture=fog.texture().id;
    const auto previousField=fog.field();
    const auto previousRetired=fog.pendingGpuRetirements();
    dev.failBuffer=dev.bufferAttempts+2; // private Fog Sheet index upload
    bool failed=false;
    try {(void)fog.prepareSheet(dev,8,6,sculpt);}
    catch(const std::runtime_error&){failed=true;}
    dev.failBuffer=0;
    CHECK(failed);
    CHECK(fog.texture().id==previousTexture);
    CHECK(fog.field()==previousField);
    CHECK(fog.pendingGpuRetirements()==previousRetired);
    auto pending=fog.prepareSheet(dev,8,6,sculpt);
    CHECK(pending!=nullptr);
    dev.idleAllowed=false; // sheet commit must not require full GPU idle
    CHECK(fog.commitPreparedSheet(std::move(pending)));
    CHECK(fog.sheetMatches(8,6));
    CHECK(fog.texture().id==previousTexture);
    CHECK(fog.field()==previousField);
    CHECK(fog.pendingGpuRetirements()==previousRetired+2);
    dev.idleAllowed=true;
    CHECK(fog.shutdownAfterGpuIdle());
}

TEST(lens_stage48b3a_opt_in_atomic_sculpt_keeps_sync_editor_contract) {
    fogfaulttest::Device dev;
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    game::Rules rules=skirmishRules();
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    game::GameView view;
    CHECK(view.init(dev,rules,missing));
    game::MapGrid grid;grid.init(12,9);
    for(auto& f:grid.flags)f=game::kCellGround;
    view.buildTerrain(dev,grid);
    game::GameScene scene;
    const std::vector<uint8_t> visible(size_t(grid.w)*size_t(grid.h),2);
    render::Camera camera;
    camera.target={6,0,4};camera.distance=35;camera.pitch=1.0f;
    renderer.beginScene(camera,640,480);
    view.draw(renderer,scene,1.0,&visible,grid);
    CHECK(view.visualFrameReadyFor(grid,1.0));
    renderer.render(gfx::PassDesc{});
    const uint64_t oldRoadGeneration=view.roads().surfaceGeneration();
    const float previousHeight=view.heightAt(grid,3.5f,2.5f);
    CHECK(std::fabs(previousHeight)<1e-4f);

    grid.corner.assign(size_t(grid.w+1)*size_t(grid.h+1),32);
    dev.failBuffer=dev.bufferAttempts+1; // initial private terrain VB
    bool rejected=false;
    try {view.buildTerrainAtomic(dev,grid);}
    catch(const std::runtime_error&){rejected=true;}
    dev.failBuffer=0;
    CHECK(rejected);
    CHECK(std::fabs(view.heightAt(grid,3.5f,2.5f)-previousHeight)<1e-4f);
    CHECK(view.roads().surfaceGeneration()==oldRoadGeneration);
    CHECK(!view.publishedVisualFrame().ready());

    dev.idleAllowed=false; // GPU idle is not part of the 5-owner commit
    view.buildTerrainAtomic(dev,grid);
    CHECK(view.surfacePresentationMapReady(grid));
    CHECK(std::fabs(view.heightAt(grid,3.5f,2.5f)-2.0f)<1e-4f);
    CHECK(view.roads().surfaceGeneration()==oldRoadGeneration+1);
    renderer.beginScene(camera,640,480);
    view.draw(renderer,scene,2.0,&visible,grid);
    CHECK(view.visualFrameReadyFor(grid,2.0));
    renderer.render(gfx::PassDesc{});
    dev.idleAllowed=true;
    view.shutdown(dev);
    renderer.shutdown();
}

TEST(lens_stage48b3a_atomic_same_size_map_before_first_camera_uses_r8_baseline) {
    fogfaulttest::Device dev;
    game::Rules rules=skirmishRules();
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    game::GameView view;
    CHECK(view.init(dev,rules,missing));
    game::MapGrid grid;grid.init(4,4);
    for(auto& f:grid.flags)f=game::kCellGround;
    view.buildTerrain(dev,grid);
    // No primary frame yet; the Fog sheet and R8 may still be absent.
    grid.corner.assign(size_t(grid.w+1)*size_t(grid.h+1),16);
    view.buildTerrainAtomic(dev,grid);
    CHECK(view.surfacePresentationMapReady(grid));
    CHECK(std::fabs(view.heightAt(grid,1.5f,1.5f)-1.0f)<1e-4f);
    view.shutdown(dev);
}

TEST(lens_stage48b2b_unpublished_scene_lease_is_consumed_once) {
    fogfaulttest::Device dev;
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    game::Rules rules=skirmishRules();
    const render::FileReader missing=[](const std::string&,std::string&){
        return false;
    };
    game::GameView view;
    CHECK(view.init(dev,rules,missing));
    game::MapGrid grid;grid.init(12,9);
    for(auto& f:grid.flags)f=game::kCellGround;
    grid.corner.assign(size_t(grid.w+1)*size_t(grid.h+1),0);
    view.buildTerrain(dev,grid);
    game::GameScene scene;
    std::vector<uint8_t> visible(size_t(grid.w)*size_t(grid.h),2);
    render::Camera camera;
    camera.target={6,0,4};camera.distance=35;camera.pitch=1.0f;
    renderer.beginScene(camera,640,480);
    const auto previous=view.surfacePrewarmStats();
    const auto retired=view.terrainRenderer().pendingMeshGpuRetirements();
    CHECK(view.prepareMapFrame(renderer,scene,1.0,&visible,grid));
    const auto staged=view.surfacePrewarmStats();
    CHECK(staged.staged==previous.staged+1);
    CHECK(staged.consumed==previous.consumed);
    CHECK(staged.discarded==previous.discarded);
    // The private Fog and Terrain candidates have NOT retired old GPU
    // generations; no secondary camera may consume the unfinished frame.
    CHECK(view.terrainRenderer().pendingMeshGpuRetirements()==retired);
    CHECK(!view.publishedVisualFrame().ready());
    renderer.beginScene(camera,640,480);
    view.draw(renderer,scene,1.0,&visible,grid);
    const auto consumed=view.surfacePrewarmStats();
    CHECK(consumed.staged==staged.staged);
    CHECK(consumed.consumed==staged.consumed+1);
    CHECK(consumed.discarded==staged.discarded);
    CHECK(view.visualFrameReadyFor(grid,1.0));
    renderer.render(gfx::PassDesc{});
    view.shutdown(dev);
    renderer.shutdown();
}

TEST(lens_immediate_surface_publication_avoids_retained_source_snapshots) {
    fogfaulttest::Device dev;
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    auto rules=skirmishRules();
    game::GameView view;
    CHECK(view.init(dev,rules,[](const std::string&,std::string&){return false;}));
    game::MapGrid grid;grid.init(12,9);
    for(auto& f:grid.flags)f=game::kCellGround;
    view.buildTerrain(dev,grid);
    game::GameScene scene;std::vector<uint8_t> vision(size_t(grid.w)*grid.h,2);
    render::Camera camera;camera.target={6,0,4};camera.distance=35;camera.pitch=1.f;
    for(int frame=1;frame<=3;++frame) {
        renderer.beginScene(camera,640,480);
        view.draw(renderer,scene,double(frame),&vision,grid);
        CHECK(view.visualFrameReadyFor(grid,double(frame)));
        CHECK(view.surfacePrewarmStats().sourceSnapshots==0);
        renderer.render(gfx::PassDesc{});
    }
    renderer.beginScene(camera,640,480);
    CHECK(view.prepareMapFrame(renderer,scene,4.,&vision,grid));
    auto staged=view.surfacePrewarmStats();
    CHECK(staged.sourceSnapshots==1);
    // Cross-call validation must still reject a same-pointer byte mutation.
    grid.creep[0]=1;
    renderer.beginScene(camera,640,480);
    view.draw(renderer,scene,4.,&vision,grid);
    auto current=view.surfacePrewarmStats();
    CHECK(current.discarded==staged.discarded+1);
    CHECK(current.consumed==staged.consumed);
    CHECK(current.sourceSnapshots==staged.sourceSnapshots);
    CHECK(view.visualFrameReadyFor(grid,4.));
    renderer.render(gfx::PassDesc{});
    view.shutdown(dev);renderer.shutdown();
}

TEST(lens_stage48b2b_stale_visibility_map_or_camera_discards_private_lease) {
    fogfaulttest::Device dev;
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    game::Rules rules=skirmishRules();
    const render::FileReader missing=[](const std::string&,std::string&){
        return false;
    };
    game::GameView view;
    CHECK(view.init(dev,rules,missing));
    game::MapGrid grid;grid.init(12,9);
    for(auto& f:grid.flags)f=game::kCellGround;
    view.buildTerrain(dev,grid);
    game::GameScene scene;
    std::vector<uint8_t> vision(size_t(grid.w)*size_t(grid.h),0);
    render::Camera camera;
    camera.target={6,0,4};camera.distance=35;camera.pitch=1.0f;
    renderer.beginScene(camera,640,480);
    CHECK(view.prepareMapFrame(renderer,scene,1.0,&vision,grid));
    const auto first=view.surfacePrewarmStats();
    vision[0]=2; // same pointer, mutated bytes: stale lease forbidden
    renderer.beginScene(camera,640,480);
    view.draw(renderer,scene,1.0,&vision,grid);
    const auto afterVisibility=view.surfacePrewarmStats();
    CHECK(afterVisibility.discarded==first.discarded+1);
    CHECK(afterVisibility.consumed==first.consumed);
    CHECK(view.visualFrameReadyFor(grid,1.0));
    renderer.render(gfx::PassDesc{});

    renderer.beginScene(camera,640,480);
    CHECK(view.prepareMapFrame(renderer,scene,2.0,&vision,grid));
    const auto beforeMap=view.surfacePrewarmStats();
    grid.creep[0]=1; // valid dynamic data mutation, no buildTerrain call
    renderer.beginScene(camera,640,480);
    view.draw(renderer,scene,2.0,&vision,grid);
    const auto afterMap=view.surfacePrewarmStats();
    CHECK(afterMap.discarded==beforeMap.discarded+1);
    CHECK(afterMap.consumed==beforeMap.consumed);
    CHECK(view.visualFrameReadyFor(grid,2.0));
    renderer.render(gfx::PassDesc{});

    renderer.beginScene(camera,640,480);
    CHECK(view.prepareMapFrame(renderer,scene,3.0,&vision,grid));
    const auto beforeCamera=view.surfacePrewarmStats();
    camera.distance=41; // changed camera frustum / visible Detail LODs
    renderer.beginScene(camera,640,480);
    view.draw(renderer,scene,3.0,&vision,grid);
    const auto afterCamera=view.surfacePrewarmStats();
    CHECK(afterCamera.discarded==beforeCamera.discarded+1);
    CHECK(afterCamera.consumed==beforeCamera.consumed);
    renderer.render(gfx::PassDesc{});
    view.shutdown(dev);
    renderer.shutdown();
}

TEST(lens_stage48b2a_scene_prewarm_invalidates_secondary_epoch_until_primary) {
    fogfaulttest::Device dev;
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    game::Rules rules=skirmishRules();
    game::GameView view;
    CHECK(view.init(dev,rules,missing));
    game::MapGrid grid;grid.init(12,9);
    for(auto& f:grid.flags)f=game::kCellGround;
    view.buildTerrain(dev,grid);
    game::GameScene scene;
    const std::vector<uint8_t> visible(size_t(grid.w)*size_t(grid.h),2);
    render::Camera camera;
    camera.target={6,0,4};camera.distance=35;camera.pitch=1.0f;
    renderer.beginScene(camera,640,480);
    view.draw(renderer,scene,1.0,&visible,grid);
    CHECK(view.publishedVisualFrame().ready());
    const uint64_t prior=view.publishedVisualFrame().id;
    renderer.render(gfx::PassDesc{});

    renderer.beginScene(camera,640,480);
    CHECK(view.prepareMapFrame(renderer,scene,2.0,&visible,grid));
    CHECK(!view.publishedVisualFrame().ready());
    CHECK(!view.visualFrameReadyFor(grid,1.0));
    CHECK(!view.visualFrameReadyFor(grid,2.0));
    CHECK(view.surfacePresentationMapReady(grid));

    // A prewarm does not submit a scene or authorize secondary captures.
    // Only the full primary draw finishes and publishes the frame epoch.
    renderer.beginScene(camera,640,480);
    view.draw(renderer,scene,2.0,&visible,grid);
    CHECK(view.visualFrameReadyFor(grid,2.0));
    CHECK(view.publishedVisualFrame().id>prior);
    renderer.render(gfx::PassDesc{});
    view.shutdown(dev);
    renderer.shutdown();
}

TEST(lens_stage48b2a_late_fog_failure_rolls_back_scene_prewarm) {
    fogfaulttest::Device dev;
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    game::Rules rules=skirmishRules();
    game::GameView view;
    CHECK(view.init(dev,rules,missing));
    game::MapGrid grid;grid.init(12,9);
    for(auto& f:grid.flags)f=game::kCellGround;
    view.buildTerrain(dev,grid);
    game::GameScene scene;
    std::vector<uint8_t> unseen(size_t(grid.w)*size_t(grid.h),0);
    std::vector<uint8_t> visible(size_t(grid.w)*size_t(grid.h),2);
    render::Camera camera;
    camera.target={6,0,4};camera.distance=35;camera.pitch=1.0f;
    renderer.beginScene(camera,640,480);
    view.draw(renderer,scene,1.0,&unseen,grid);
    renderer.render(gfx::PassDesc{});

    const auto oldRetire=view.pendingModelRetirements();
    const auto oldTerrainRetire=view.terrainRenderer().pendingMeshGpuRetirements();
    const uint64_t oldRoadGeneration=view.roads().surfaceGeneration();
    dev.failTexture=dev.textureAttempts+1; // late R8 Fog candidate allocation
    bool rejected=false;
    renderer.beginScene(camera,640,480);
    try {
        (void)view.prepareMapFrame(renderer,scene,2.0,&visible,grid);
    }catch(const std::runtime_error&){rejected=true;}
    dev.failTexture=0;
    CHECK(rejected);
    CHECK(!view.publishedVisualFrame().ready());
    CHECK(view.roads().surfaceGeneration()==oldRoadGeneration);
    CHECK(view.pendingModelRetirements()==oldRetire);
    CHECK(view.terrainRenderer().pendingMeshGpuRetirements()==oldTerrainRetire);

    // Retrying the same scene after a private GPU failure must work, with
    // no publication of a secondary-camera epoch until primary draw.
    renderer.beginScene(camera,640,480);
    CHECK(view.prepareMapFrame(renderer,scene,2.0,&visible,grid));
    CHECK(!view.publishedVisualFrame().ready());
    renderer.beginScene(camera,640,480);
    view.draw(renderer,scene,2.0,&visible,grid);
    CHECK(view.visualFrameReadyFor(grid,2.0));
    renderer.render(gfx::PassDesc{});
    view.shutdown(dev);
    renderer.shutdown();
}

TEST(lens_stage48b1_fog_gpu_failure_rolls_back_entire_topology_cohort) {
    fogfaulttest::Device dev;
    game::Rules rules=skirmishRules();
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    game::TerrainRenderer terrain;
    roads::RoadView roads;
    game::GameShoreView shores;
    game::GameGroundFx groundFx;
    view::VisibilityField fog;
    terrain.init(dev,rules,missing,"");
    roads.init(dev,Json(),missing);
    shores.init(dev,Json(),missing);
    groundFx.init(dev,rules,missing,"");
    CHECK(fog.init(dev));
    game::MapGrid oldMap;oldMap.init(8,6);
    for(auto& f:oldMap.flags)f=game::kCellGround;
    CHECK(terrain.build(dev,oldMap,false));
    auto initialGround=groundFx.prepareMapReset(oldMap);
    CHECK(initialGround!=nullptr);
    groundFx.commitFrame(std::move(initialGround));
    CHECK(groundFx.mapMatches(oldMap.w,oldMap.h));
    const std::function<float(float,float)> flat=[](float,float){return 0.0f;};
    fog.build(dev,oldMap.w,oldMap.h,flat);
    const auto fogTexture=fog.texture();
    const auto roadGeneration=roads.surfaceGeneration();
    const auto terrainRetired=terrain.pendingMeshGpuRetirements();
    const auto roadsRetired=roads.pendingGpuRetirements();
    const auto shoresRetired=shores.pendingGpuRetirements();
    const auto groundRetired=groundFx.pendingMeshGpuRetirements();
    const auto fogRetired=fog.pendingGpuRetirements();

    game::MapGrid next;next.init(12,9);
    for(auto& f:next.flags)f=game::kCellGround;
    next.corner.assign(size_t(next.w+1)*size_t(next.h+1),32);
    const std::vector<uint8_t> unexplored(size_t(next.w)*size_t(next.h),0);
    std::shared_ptr<game::TerrainRenderer::PreparedMap> mapPending;
    std::shared_ptr<roads::RoadView::PreparedRebuild> roadPending;
    std::shared_ptr<game::GameShoreView::PreparedRebuild> shorePending;
    std::shared_ptr<game::GameGroundFx::PreparedFrame> groundPending;
    std::unique_ptr<view::VisibilityField::PreparedSheet> sheetPending;
    std::unique_ptr<view::VisibilityField::PreparedUpdate> fieldPending;
    const std::function<float(float,float)> nextHeight=
        [&](float x,float z){
            return terrain.preparedSurfaceAt(mapPending,next,x,z);
        };
    struct Part final:render::OwnerPrepareCommit::Participant {
        std::function<void()> onPrepare,onCommit,onRollback;
        Part(std::function<void()> p,std::function<void()> c,
             std::function<void()> r)
            :onPrepare(std::move(p)),onCommit(std::move(c)),
             onRollback(std::move(r)){}
        void prepare() override {onPrepare();}
        void commit() noexcept override {onCommit();}
        void rollback() noexcept override {onRollback();}
    };
    Part terrainPart(
        [&]{mapPending=terrain.prepareMap(dev,next,false);},
        [&]{(void)terrain.commitMap(std::move(mapPending));},
        [&]{mapPending.reset();});
    Part roadPart(
        [&]{roadPending=roads.prepareRebuild(dev,nextHeight,true);},
        [&]{roads.commitRebuild(std::move(roadPending));},
        [&]{roadPending.reset();});
    Part shorePart(
        [&]{shorePending=shores.prepareRebuild(
            dev,nextHeight,0.0f,next.w,next.h,true);},
        [&]{shores.commitRebuild(std::move(shorePending));},
        [&]{shorePending.reset();});
    Part groundPart(
        [&]{groundPending=groundFx.prepareMapReset(next);},
        [&]{groundFx.commitFrame(std::move(groundPending));},
        [&]{groundPending.reset();});
    bool injectFogUpload=true;
    Part fogPart(
        [&]{
            sheetPending=fog.prepareSheet(dev,next.w,next.h,nextHeight);
            CHECK(sheetPending!=nullptr);
            if(injectFogUpload)
                dev.failTexture=dev.textureAttempts+1;
            try {
                fieldPending=fog.prepareUpdate(
                    unexplored,next.w,next.h,0.0,sheetPending.get());
            }catch(...) {
                dev.failTexture=0;
                throw;
            }
            dev.failTexture=0;
            CHECK(fieldPending!=nullptr);
        },
        [&]{(void)fog.commitPreparedFrame(
            std::move(sheetPending),std::move(fieldPending));},
        [&]{
            dev.failTexture=0;
            fieldPending.reset();
            sheetPending.reset();
        });
    bool failed=false;
    {
        render::OwnerPrepareCommit tx;
        tx.add(terrainPart);tx.add(roadPart);tx.add(shorePart);
        tx.add(groundPart);tx.add(fogPart);
        try {tx.prepareAll();}
        catch(const std::runtime_error&){failed=true;}
        CHECK(!tx.publish());
    }
    CHECK(failed);
    CHECK(!mapPending && !roadPending && !shorePending &&
          !groundPending && !sheetPending && !fieldPending);
    CHECK(terrain.mapMatches(oldMap.w,oldMap.h));
    CHECK(groundFx.mapMatches(oldMap.w,oldMap.h));
    CHECK(fog.sheetMatches(oldMap.w,oldMap.h));
    CHECK(fog.texture().id==fogTexture.id);
    CHECK(roads.surfaceGeneration()==roadGeneration);
    CHECK(terrain.pendingMeshGpuRetirements()==terrainRetired);
    CHECK(roads.pendingGpuRetirements()==roadsRetired);
    CHECK(shores.pendingGpuRetirements()==shoresRetired);
    CHECK(groundFx.pendingMeshGpuRetirements()==groundRetired);
    CHECK(fog.pendingGpuRetirements()==fogRetired);

    injectFogUpload=false;
    dev.idleAllowed=false;
    {
        render::OwnerPrepareCommit tx;
        tx.add(terrainPart);tx.add(roadPart);tx.add(shorePart);
        tx.add(groundPart);tx.add(fogPart);
        tx.prepareAll();
        CHECK(std::fabs(nextHeight(2,2)-2.0f)<1e-4f);
        CHECK(tx.publish());
    }
    CHECK(terrain.mapMatches(next.w,next.h));
    CHECK(groundFx.mapMatches(next.w,next.h));
    CHECK(fog.sheetMatches(next.w,next.h));
    CHECK(fog.texture().valid() && fog.texture().id!=fogTexture.id);
    CHECK(fog.field().size()==unexplored.size());
    CHECK(roads.surfaceGeneration()==roadGeneration+1);
    dev.idleAllowed=true;
    CHECK(fog.shutdownAfterGpuIdle());
    groundFx.shutdown(dev);
    shores.shutdown(dev);
    roads.shutdown(dev);
    terrain.shutdown(dev);
}

TEST(lens_stage48b1_editor_map_build_prepares_fog_and_groundfx_before_camera) {
    fogfaulttest::Device dev;
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    game::Rules rules=skirmishRules();
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    game::GameView view;
    CHECK(view.init(dev,rules,missing));
    game::MapGrid oldMap;oldMap.init(6,4);
    for(auto& f:oldMap.flags)f=game::kCellGround;
    view.buildTerrain(dev,oldMap);
    game::MapGrid next;next.init(12,9);
    for(auto& f:next.flags)f=game::kCellGround;
    next.corner.assign(size_t(next.w+1)*size_t(next.h+1),16);
    view.buildTerrain(dev,next); // no scene, camera, or vision required
    CHECK(view.surfacePresentationMapReady(next));
    CHECK(!view.publishedVisualFrame().ready()); // old RT frames invalidated
    const std::vector<uint8_t> visible(size_t(next.w)*size_t(next.h),2);
    game::GameScene scene;
    render::Camera camera;
    camera.target={6,0,4};camera.distance=35;camera.pitch=1.0f;
    renderer.beginScene(camera,640,480);
    view.draw(renderer,scene,2.0,&visible,next);
    CHECK(view.publishedVisualFrame().ready());
    CHECK(view.visualFrameReadyFor(next,2.0));
    renderer.render(gfx::PassDesc{});
    view.shutdown(dev);
    renderer.shutdown();
}

TEST(lens_stage48a_topology_cohort_stages_new_height_and_rolls_back_late_failure) {
    fogfaulttest::Device dev;
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    game::Rules rules=skirmishRules();
    game::TerrainRenderer terrain;
    roads::RoadView roads;
    game::GameShoreView shores;
    terrain.init(dev,rules,missing,"");
    roads.init(dev,Json(),missing);
    shores.init(dev,Json(),missing);
    game::MapGrid oldMap;oldMap.init(48,16);
    for(auto& f:oldMap.flags)f=game::kCellGround;
    CHECK(terrain.build(dev,oldMap,false));
    roads::RoadNetwork net;
    roads::RoadNode a,b;
    a.id=1;b.id=2;
    a.p={Real::fromInt(4),Real::fromInt(6)};
    b.p={Real::fromInt(42),Real::fromInt(6)};
    net.nodes={a,b};
    roads::RoadEdge edge;
    edge.id=1;edge.a=1;edge.b=2;
    int asphalt=0;
    for(size_t i=0;i<roads.types().size();++i)
        if(roads.types()[i].surface==roads::RoadSurface::Asphalt &&
           roads.types()[i].drivable()){asphalt=int(i);break;}
    edge.typeIndex=asphalt;edge.type=roads.types()[size_t(asphalt)].id;
    net.edges={edge};
    roads.setNetwork(net);
    const std::function<float(float,float)> level=[](float,float){return 0.0f;};
    roads.commitRebuild(roads.prepareRebuild(dev,level));
    const auto roadGeneration=roads.surfaceGeneration();
    const auto wheelHeight=roads.surfaceAt(18,6,0.0f);
    const auto terrainRetired=terrain.pendingMeshGpuRetirements();
    const auto roadRetired=roads.pendingGpuRetirements();
    const auto shoreRetired=shores.pendingGpuRetirements();

    game::MapGrid next;next.init(72,20);
    for(auto& f:next.flags)f=game::kCellGround;
    next.corner.assign(size_t(next.w+1)*size_t(next.h+1),32);
    std::shared_ptr<game::TerrainRenderer::PreparedMap> mapPending;
    std::shared_ptr<roads::RoadView::PreparedRebuild> roadPending;
    std::shared_ptr<game::GameShoreView::PreparedRebuild> shorePending;
    const std::function<float(float,float)> nextGround=
        [&](float x,float z){return terrain.preparedSurfaceAt(mapPending,next,x,z);};
    struct Part final:render::OwnerPrepareCommit::Participant {
        std::function<void()> stage,accept,discard;
        Part(std::function<void()> a,std::function<void()> b,
             std::function<void()> c)
            :stage(std::move(a)),accept(std::move(b)),discard(std::move(c)){}
        void prepare() override {stage();}
        void commit() noexcept override {accept();}
        void rollback() noexcept override {discard();}
    };
    Part mapPart(
        [&]{mapPending=terrain.prepareMap(dev,next,false);},
        [&]{(void)terrain.commitMap(std::move(mapPending));},
        [&]{mapPending.reset();});
    Part roadPart(
        [&]{roadPending=roads.prepareRebuild(dev,nextGround,true);},
        [&]{roads.commitRebuild(std::move(roadPending));},
        [&]{roadPending.reset();});
    Part shorePart(
        [&]{shorePending=shores.prepareRebuild(dev,nextGround,0.0f,72,20,true);},
        [&]{shores.commitRebuild(std::move(shorePending));},
        [&]{shorePending.reset();});
    bool failLast=true;
    Part last(
        [&]{if(failLast)throw std::runtime_error("late owner rejected");},
        []{},[]{});
    bool refused=false;
    {
        render::OwnerPrepareCommit tx;
        tx.add(mapPart);tx.add(roadPart);tx.add(shorePart);tx.add(last);
        try {tx.prepareAll();}catch(const std::runtime_error&){refused=true;}
    }
    CHECK(refused);
    CHECK(!mapPending && !roadPending && !shorePending);
    CHECK(terrain.mapMatches(48,16));
    CHECK(roads.surfaceGeneration()==roadGeneration);
    CHECK(roads.surfaceAt(18,6,0.0f)==wheelHeight);
    CHECK(terrain.pendingMeshGpuRetirements()==terrainRetired);
    CHECK(roads.pendingGpuRetirements()==roadRetired);
    CHECK(shores.pendingGpuRetirements()==shoreRetired);
    failLast=false;
    dev.idleAllowed=false;
    {
        render::OwnerPrepareCommit tx;
        tx.add(mapPart);tx.add(roadPart);tx.add(shorePart);tx.add(last);
        tx.prepareAll();
        CHECK(std::fabs(nextGround(18,6)-2.0f)<0.0001f);
        CHECK(terrain.mapMatches(48,16));
        CHECK(tx.publish());
    }
    CHECK(terrain.mapMatches(72,20));
    CHECK(std::fabs(terrain.surfaceAt(next,18,6)-2.0f)<0.0001f);
    CHECK(roads.surfaceGeneration()==roadGeneration+1);
    CHECK(terrain.pendingMeshGpuRetirements()>terrainRetired);
    CHECK(roads.pendingGpuRetirements()>roadRetired);
    dev.idleAllowed=true;
    shores.shutdown(dev);
    roads.shutdown(dev);
    terrain.shutdown(dev);
    renderer.shutdown();
}

TEST(lens_stage48a_rts_view_build_terrain_publishes_new_topology_cohort) {
    fogfaulttest::Device dev;
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    game::Rules rules=skirmishRules();
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    game::GameView view;
    CHECK(view.init(dev,rules,missing));
    game::MapGrid previous;previous.init(8,6);
    for(auto& f:previous.flags)f=game::kCellGround;
    view.buildTerrain(dev,previous);
    const auto oldGeneration=view.roads().surfaceGeneration();
    game::MapGrid next;next.init(12,9);
    for(auto& f:next.flags)f=game::kCellGround;
    next.corner.assign(size_t(next.w+1)*size_t(next.h+1),16);
    view.buildTerrain(dev,next);
    CHECK(view.terrainRenderer().mapMatches(12,9));
    CHECK(view.roads().surfaceGeneration()==oldGeneration+1);
    CHECK(std::fabs(view.heightAt(next,2.0f,2.0f)-1.0f)<0.0001f);
    view.shutdown(dev);
    renderer.shutdown();
}

TEST(lens_stage47b3c_trace_height_failure_does_not_publish_or_retire) {
    fogfaulttest::Device dev;
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    renderer.setShadowQuality(render::ShadowQuality::High);
    renderer.setTraceEnabled(true);
    game::TerrainRenderer terrain;
    game::Rules rules=skirmishRules();
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    terrain.init(dev,rules,missing,"");
    game::MapGrid grid;grid.init(4,4);
    for(auto& f:grid.flags)f=game::kCellGround;
    grid.corner.resize(size_t(grid.w+1)*size_t(grid.h+1),0);
    CHECK(terrain.build(dev,grid,false));
    render::Camera camera;
    camera.target={2,0,2};camera.distance=25;camera.pitch=1.0f;
    renderer.beginScene(camera,640,480);
    // The AIVERSE_TRACE=off override is supported; the test exercises
    // traced RHI when the selected backend/environment enables it.
    if(renderer.traceActive()) {
        const auto before=terrain.heightField().tex;
        const auto pending=terrain.pendingMeshGpuRetirements();
        dev.failTexture=dev.textureAttempts+1;
        bool rejected=false;
        try {
            (void)terrain.prepareFrameVisible(renderer,grid,nullptr,nullptr);
        }catch(const std::runtime_error&){rejected=true;}
        dev.failTexture=0;
        CHECK(rejected);
        CHECK(terrain.heightField().tex.id==before.id);
        CHECK(terrain.pendingMeshGpuRetirements()==pending);
        // The temporary shader/pipeline and any staged COW images must
        // be cleaned by the candidate after the late height allocation fails.
        auto ready=terrain.prepareFrameVisible(renderer,grid,nullptr,nullptr);
        CHECK(ready!=nullptr);
        terrain.commitFrame(std::move(ready));
        CHECK(terrain.heightField().tex.valid());
        const auto shaderAttempts=dev.shaderAttempts;
        const auto pipelineAttempts=dev.pipelineAttempts;
        const auto textureAttempts=dev.textureAttempts;
        const auto bufferAttempts=dev.bufferAttempts;
        terrain.draw(renderer,grid,nullptr,false);
        CHECK(dev.shaderAttempts==shaderAttempts);
        CHECK(dev.pipelineAttempts==pipelineAttempts);
        CHECK(dev.textureAttempts==textureAttempts);
        CHECK(dev.bufferAttempts==bufferAttempts);
    } else {
        auto ready=terrain.prepareFrameVisible(renderer,grid,nullptr,nullptr);
        CHECK(ready!=nullptr);
        terrain.commitFrame(std::move(ready));
        terrain.draw(renderer,grid,nullptr,false);
    }
    renderer.render(gfx::PassDesc{});
    terrain.shutdown(dev);
    renderer.shutdown();
}

TEST(lens_stage47b3b_primary_pipeline_is_staged_before_draw) {
    fogfaulttest::Device dev;
    game::Rules rules=skirmishRules();
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    game::TerrainRenderer terrain;
    terrain.init(dev,rules,missing,"");
    game::MapGrid grid;grid.init(4,4);
    for(auto& f:grid.flags)f=game::kCellGround;
    CHECK(terrain.build(dev,grid,false));
    render::Renderer3D renderer;CHECK(renderer.init(dev));
    render::Camera camera;
    camera.target={2,0,2};camera.distance=25;camera.pitch=1.0f;
    renderer.beginScene(camera,640,480);
    const auto oldShaders=dev.shaderAttempts;
    const auto oldPipelines=dev.pipelineAttempts;
    {
        auto discarded=terrain.prepareFrameVisible(renderer,grid,nullptr,nullptr);
        CHECK(discarded!=nullptr);
        CHECK(dev.shaderAttempts>=oldShaders);
        CHECK(dev.pipelineAttempts>=oldPipelines);
    }
    auto prepared=terrain.prepareFrameVisible(renderer,grid,nullptr,nullptr);
    CHECK(prepared!=nullptr);
    terrain.commitFrame(std::move(prepared));
    const auto shadersAtDraw=dev.shaderAttempts;
    const auto pipelinesAtDraw=dev.pipelineAttempts;
    renderer.beginScene(camera,640,480);
    terrain.draw(renderer,grid,nullptr,false);
    CHECK(dev.shaderAttempts==shadersAtDraw);
    CHECK(dev.pipelineAttempts==pipelinesAtDraw);
    renderer.render(gfx::PassDesc{});
    terrain.shutdown(dev);renderer.shutdown();
}

// GLES3 rejects the higher staged terrain tiers. A compile log means the source is wrong for this device:
// the tier is not rebuilt every frame. An empty log (lost context, allocation) stays retryable.
TEST(terrain_gles_sampler_budget) {
    using game::terrainGlesSamplerTier;
    CHECK(terrainGlesSamplerTier(2,16,false)==1);
    CHECK(terrainGlesSamplerTier(2,16,true)==1);
    CHECK(terrainGlesSamplerTier(2,25,false)==2);
    CHECK(terrainGlesSamplerTier(2,25,true)==1);
    CHECK(terrainGlesSamplerTier(2,32,true)==2);
    CHECK(terrainGlesSamplerTier(1,16,true)==1);
    CHECK(terrainGlesSamplerTier(0,16,false)==0);
    CHECK(terrainGlesSamplerTier(2,0,false)==2);
}

TEST(terrain_staged_compile_rejection_with_log_is_not_rebuilt_each_frame) {
    struct Device : fogfaulttest::Device {
        std::string error;
        size_t rejected=0;
        gfx::ShaderHandle createShader(const gfx::ShaderDesc& d) override {
            const std::string label=d.label?d.label:"";
            if(label=="terrain staged pipeline" &&
               std::string(d.glslFragment).find("#define TERRAIN_TIER 0\n")==std::string::npos) {
                ++rejected;
                return {};
            }
            return fogfaulttest::Device::createShader(d);
        }
        const std::string& lastError() const override {return error;}
    };
    for(const bool withLog:{true,false}) {
        Device dev;
        dev.error=withLog?"fragment shader: ERROR: 0:1: 'patch' : Illegal use of reserved word":
                          "fragment shader: ";
        CHECK(dev.info().backend==gfx::Backend::GLES3);
        game::Rules rules=skirmishRules();
        const render::FileReader missing=[](const std::string&,std::string&){return false;};
        game::TerrainRenderer terrain;
        terrain.init(dev,rules,missing,"");
        game::MapGrid grid;grid.init(4,4);
        for(auto& f:grid.flags)f=game::kCellGround;
        CHECK(terrain.build(dev,grid,false));
        render::Renderer3D renderer;CHECK(renderer.init(dev));
        render::Camera camera;
        camera.target={2,0,2};camera.distance=25;camera.pitch=1.0f;
        renderer.beginScene(camera,640,480);
        auto first=terrain.prepareFrameVisible(renderer,grid,nullptr,nullptr);
        CHECK(first!=nullptr);
        CHECK(dev.rejected>0); // the test needs a higher tier than 0
        terrain.commitFrame(std::move(first));
        const size_t afterFirst=dev.rejected;
        auto second=terrain.prepareFrameVisible(renderer,grid,nullptr,nullptr);
        CHECK(second!=nullptr);
        terrain.commitFrame(std::move(second));
        CHECK(withLog?dev.rejected==afterFirst:dev.rejected>afterFirst);
        terrain.shutdown(dev);renderer.shutdown();
    }
}

TEST(lens_stage47b3a_detail_lod_candidate_rollback_and_submission_only_draw) {
    fogfaulttest::Device dev;
    game::Rules rules=skirmishRules();
    const render::FileReader smooth=[](const std::string& path,std::string& out) {
        if(path!="game.json")return false;
        out=R"({"terrain":{"style":"smooth","detailLook":{"scale":2}}})";
        return true;
    };
    game::TerrainRenderer terrain;
    terrain.init(dev,rules,smooth,"");
    game::MapGrid grid;grid.init(8,8);
    for(auto& f:grid.flags)f=game::kCellGround;
    CHECK(terrain.build(dev,grid,false));
    CHECK(terrain.detailActive());
    render::Renderer3D renderer;CHECK(renderer.init(dev));
    render::Camera camera;
    camera.target={4,0,4};camera.distance=14;camera.pitch=1.05f;
    renderer.beginScene(camera,1024,720);
    const auto before=dev.bufferAttempts;
    const auto deleted=dev.destroyedBuffers;
    const auto retired=terrain.pendingMeshGpuRetirements();
    {
        auto dropped=terrain.prepareFrameVisible(renderer,grid,nullptr,nullptr);
        CHECK(dropped!=nullptr);
        CHECK(dev.bufferAttempts>before);
        CHECK(terrain.pendingMeshGpuRetirements()==retired);
    }
    CHECK(dev.destroyedBuffers>deleted);
    auto pending=terrain.prepareFrameVisible(renderer,grid,nullptr,nullptr);
    CHECK(pending!=nullptr);
    const auto beforeDraw=dev.bufferAttempts;
    terrain.commitFrame(pending);
    renderer.beginScene(camera,1024,720);
    terrain.draw(renderer,grid,nullptr,false);
    CHECK(dev.bufferAttempts==beforeDraw); // no primary fine-LOD uploads
    renderer.render(gfx::PassDesc{});
    terrain.commitFrame(std::move(pending));
    terrain.shutdown(dev);renderer.shutdown();
}

TEST(lens_stage47b2_terrain_dynamic_vision_late_owner_rollback_and_retry) {
    fogfaulttest::Device dev;
    game::Rules rules=skirmishRules();
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    game::TerrainRenderer terrain;
    terrain.init(dev,rules,missing,"");
    game::MapGrid grid;grid.init(8,6);
    for(auto& f:grid.flags)f=game::kCellGround;
    grid.corner.resize(size_t(grid.w+1)*size_t(grid.h+1),0);
    CHECK(terrain.build(dev,grid,false));
    CHECK(terrain.shaderFog());
    const size_t previousRetire=terrain.pendingMeshGpuRetirements();
    const size_t previousDeletes=dev.destroyedTextures;
    const std::vector<uint8_t> visible(size_t(grid.w*grid.h),2);
    std::vector<uint8_t> blurred(visible.size(),192);
    grid.fieldRes[0]=1;
    grid.fieldAmt[0]=Real::fromInt(30);
    struct GroundOwner final: render::OwnerPrepareCommit::Participant {
        game::TerrainRenderer& owner;
        const game::MapGrid& grid;
        const std::vector<uint8_t>& vision;
        const std::vector<uint8_t>& filtered;
        std::shared_ptr<game::TerrainRenderer::PreparedFrame> pending;
        GroundOwner(game::TerrainRenderer& o,const game::MapGrid& g,
                    const std::vector<uint8_t>& v,
                    const std::vector<uint8_t>& f)
            :owner(o),grid(g),vision(v),filtered(f){}
        void prepare() override {
            pending=owner.prepareFrame(grid,&vision,&filtered);
            CHECK(pending!=nullptr);
        }
        void commit() noexcept override {owner.commitFrame(std::move(pending));}
        void rollback() noexcept override {pending.reset();}
    } terrainOwner(terrain,grid,visible,blurred);
    struct LastOwner final: render::OwnerPrepareCommit::Participant {
        bool fail=true;
        void prepare() override {
            if(fail)throw std::runtime_error("late owner failed");
        }
        void commit() noexcept override {}
        void rollback() noexcept override {}
    } last;
    bool failed=false;
    {
        render::OwnerPrepareCommit tx;
        tx.add(terrainOwner);tx.add(last);
        try {tx.prepareAll();}
        catch(const std::runtime_error&){failed=true;}
    }
    CHECK(failed);
    CHECK(!terrainOwner.pending);
    CHECK(terrain.pendingMeshGpuRetirements()==previousRetire);
    CHECK(dev.destroyedTextures==previousDeletes+2); // discarded dynamic + R8
    last.fail=false;
    dev.idleAllowed=false;
    {
        render::OwnerPrepareCommit tx;
        tx.add(terrainOwner);tx.add(last);
        tx.prepareAll();
        CHECK(tx.publish());
    }
    CHECK(terrain.pendingMeshGpuRetirements()==previousRetire+2);
    dev.idleAllowed=true;
    terrain.shutdown(dev);
}

TEST(lens_stage47b2_terrain_unchanged_frame_skips_gpu_texture_allocations) {
    fogfaulttest::Device dev;
    game::Rules rules=skirmishRules();
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    game::TerrainRenderer terrain;
    terrain.init(dev,rules,missing,"");
    game::MapGrid grid;grid.init(4,4);
    for(auto& f:grid.flags)f=game::kCellGround;
    grid.corner.resize(size_t(grid.w+1)*size_t(grid.h+1),0);
    CHECK(terrain.build(dev,grid,false));
    const std::vector<uint8_t> vision(size_t(grid.w*grid.h),0);
    auto first=terrain.prepareFrame(grid,&vision);
    CHECK(first!=nullptr);
    terrain.commitFrame(std::move(first));
    const size_t textures=dev.textureAttempts;
    const size_t previous=terrain.pendingMeshGpuRetirements();
    auto unchanged=terrain.prepareFrame(grid,&vision);
    CHECK(unchanged!=nullptr);
    CHECK(dev.textureAttempts==textures);
    terrain.commitFrame(std::move(unchanged));
    CHECK(terrain.pendingMeshGpuRetirements()==previous);
    terrain.shutdown(dev);
}

TEST(lens_stage46_sheet_and_visibility_late_cohort_failure_rollback) {
    fogfaulttest::Device dev;
    view::VisibilityField fog;
    CHECK(fog.init(dev));
    const std::function<float(float,float)> ground=[](float,float){return 0.0f;};
    fog.build(dev,4,4,ground);
    const auto oldTexture=fog.texture();
    const auto oldField=fog.field();
    const size_t oldRetired=fog.pendingGpuRetirements();
    const size_t deletedBuffers=dev.destroyedBuffers;
    const size_t deletedTextures=dev.destroyedTextures;
    auto look=fog.look();
    look.height+=2.0f;
    fog.setLook(look);
    const std::vector<uint8_t> visible(16,2);
    struct FogOwner final: render::OwnerPrepareCommit::Participant {
        view::VisibilityField& fog;
        fogfaulttest::Device& dev;
        const std::function<float(float,float)>& height;
        const std::vector<uint8_t>& vision;
        std::unique_ptr<view::VisibilityField::PreparedSheet> sheet;
        std::unique_ptr<view::VisibilityField::PreparedUpdate> field;
        FogOwner(view::VisibilityField& f,fogfaulttest::Device& d,
                 const std::function<float(float,float)>& h,
                 const std::vector<uint8_t>& v)
            :fog(f),dev(d),height(h),vision(v){}
        void prepare() override {
            sheet=fog.prepareSheet(dev,4,4,height);
            CHECK(sheet!=nullptr);
            field=fog.prepareUpdate(vision,4,4,2.0,sheet.get());
            CHECK(field!=nullptr);
        }
        void commit() noexcept override {
            (void)fog.commitPreparedFrame(std::move(sheet),std::move(field));
        }
        void rollback() noexcept override {field.reset();sheet.reset();}
    } owner(fog,dev,ground,visible);
    struct LastOwner final: render::OwnerPrepareCommit::Participant {
        bool fail=true;
        void prepare() override {
            if(fail)throw std::runtime_error("late owner rejected");
        }
        void commit() noexcept override {}
        void rollback() noexcept override {}
    } last;
    bool rejected=false;
    {
        render::OwnerPrepareCommit tx;
        tx.add(owner);tx.add(last);
        try {tx.prepareAll();}
        catch(const std::runtime_error&){rejected=true;}
    }
    CHECK(rejected);
    CHECK(fog.texture().id==oldTexture.id);
    CHECK(fog.field()==oldField);
    CHECK(fog.sheetMatches(4,4));
    CHECK(fog.pendingGpuRetirements()==oldRetired);
    CHECK(dev.destroyedBuffers==deletedBuffers+2);
    CHECK(dev.destroyedTextures==deletedTextures+1);
    last.fail=false;
    dev.idleAllowed=false;
    {
        render::OwnerPrepareCommit tx;
        tx.add(owner);tx.add(last);
        tx.prepareAll();
        CHECK(tx.publish());
    }
    CHECK(fog.texture().valid() && fog.texture().id!=oldTexture.id);
    CHECK(fog.pendingGpuRetirements()==oldRetired+3);
    CHECK(fog.field().size()==16);
    dev.idleAllowed=true;
    CHECK(fog.shutdownAfterGpuIdle());
}

TEST(lens_stage46_sheet_resize_prepares_matching_gpu_field_without_gpu_idle) {
    fogfaulttest::Device dev;
    view::VisibilityField fog;
    CHECK(fog.init(dev));
    const std::function<float(float,float)> ground=[](float,float){return 1.0f;};
    fog.build(dev,3,2,ground);
    const auto oldTex=fog.texture();
    const auto oldField=fog.field();
    const auto oldPending=fog.pendingGpuRetirements();
    const std::vector<uint8_t> vision(35,2);
    dev.idleAllowed=false;
    {
        auto sheet=fog.prepareSheet(dev,7,5,ground);
        CHECK(sheet!=nullptr);
        auto field=fog.prepareUpdate(vision,7,5,1.0,sheet.get());
        CHECK(field && field->changed());
        CHECK(field->field().size()==35);
        CHECK(fog.sheetMatches(3,2));
        CHECK(fog.field()==oldField);
        CHECK(fog.texture().id==oldTex.id);
        CHECK(fog.pendingGpuRetirements()==oldPending);
        CHECK(fog.commitPreparedFrame(std::move(sheet),std::move(field)));
    }
    CHECK(fog.sheetMatches(7,5));
    CHECK(fog.field().size()==35);
    CHECK(fog.texture().valid() && fog.texture().id!=oldTex.id);
    CHECK(fog.pendingGpuRetirements()==oldPending+3);
    dev.idleAllowed=true;
    CHECK(fog.shutdownAfterGpuIdle());
}

TEST(visibility_field_prepared_gpu_upload_never_mutates_live_on_failure_or_discard) {
    fogfaulttest::Device dev;
    view::VisibilityField fog;
    CHECK(fog.init(dev));
    const auto height=[](float,float){return 0.0f;};
    fog.build(dev,2,2,height);
    const auto old=fog.texture();
    const auto previousField=fog.field();
    const auto destroyed=dev.destroyedTextures;
    {
        auto candidate=fog.prepareUpdate(std::vector<uint8_t>{2,2,2,2},2,2,1.0);
        CHECK(candidate && candidate->changed());
        CHECK(candidate->field().size()==4);
        CHECK(fog.texture().id==old.id);
        CHECK(fog.field()==previousField);
        CHECK(fog.pendingGpuRetirements()==0);
    }
    CHECK(dev.destroyedTextures==destroyed+1); // discarded unpublished texture
    CHECK(fog.texture().id==old.id);
    dev.failTextureUpdate=dev.textureUpdates+1;
    bool failed=false;
    try {(void)fog.prepareUpdate(std::vector<uint8_t>{2,2,2,2},2,2,1.0);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(fog.texture().id==old.id);
    CHECK(fog.field()==previousField);
    CHECK(fog.pendingGpuRetirements()==0);
    CHECK(dev.destroyedTextures==destroyed+2);
    dev.failTextureUpdate=0;
    auto candidate=fog.prepareUpdate(std::vector<uint8_t>{2,2,2,2},2,2,1.0);
    CHECK(candidate && candidate->changed());
    CHECK(fog.commitPreparedUpdate(std::move(candidate)));
    CHECK(fog.texture().valid() && fog.texture().id!=old.id);
    CHECK(fog.pendingGpuRetirements()==1);
    CHECK(fog.field().size()==4);
    CHECK(fog.shutdownAfterGpuIdle());
    CHECK(fog.pendingGpuRetirements()==0);
}

TEST(visibility_field_late_coordinator_failure_discards_private_gpu_texture) {
    fogfaulttest::Device dev;
    view::VisibilityField fog;
    CHECK(fog.init(dev));
    fog.build(dev,2,2,[](float,float){return 0.0f;});
    const auto old=fog.texture();
    const auto textureDeletes=dev.destroyedTextures;
    struct FogCandidate final : render::OwnerPrepareCommit::Participant {
        view::VisibilityField& owner;
        std::unique_ptr<view::VisibilityField::PreparedUpdate> staged;
        bool committed=false;
        explicit FogCandidate(view::VisibilityField& fog):owner(fog){}
        void prepare() override {
            staged=owner.prepareUpdate(std::vector<uint8_t>{2,2,2,2},2,2,3.0);
            if(!staged)throw std::runtime_error("no fog candidate");
        }
        void commit() noexcept override {
            // Successful owner-local staging on the same render thread
            // guarantees this prepared resource has not been superseded.
            if(staged) {
                try {(void)owner.commitPreparedUpdate(std::move(staged));committed=true;}
                catch(...) {std::terminate();}
            }
        }
        void rollback() noexcept override {staged.reset();}
    } fogOwner(fog);
    struct LastOwner final : render::OwnerPrepareCommit::Participant {
        bool fail=true,prepared=false;
        void prepare() override {
            prepared=true;
            if(fail)throw std::runtime_error("late scene owner failed");
        }
        void commit() noexcept override {prepared=false;}
        void rollback() noexcept override {prepared=false;}
    } last;
    bool failed=false;
    {
        render::OwnerPrepareCommit transaction;
        transaction.add(fogOwner);transaction.add(last);
        try {transaction.prepareAll();}
        catch(const std::runtime_error&){failed=true;}
        CHECK(failed);
    }
    CHECK(fog.texture().id==old.id);
    CHECK(!fogOwner.committed);
    CHECK(fog.pendingGpuRetirements()==0);
    CHECK(dev.destroyedTextures==textureDeletes+1);
    last.fail=false;
    {
        render::OwnerPrepareCommit transaction;
        transaction.add(fogOwner);transaction.add(last);
        transaction.prepareAll();
        CHECK(fog.texture().id==old.id);
        CHECK(transaction.publish());
    }
    CHECK(fogOwner.committed);
    CHECK(fog.texture().id!=old.id);
    CHECK(fog.pendingGpuRetirements()==1);
    CHECK(fog.shutdownAfterGpuIdle());
}

TEST(shoreline_staged_rebuild_preserves_published_banks_on_gpu_failure) {
    fogfaulttest::Device dev;
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    game::GameShoreView shore;
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    shore.init(dev,Json(),missing);
    const Json map=Json::parse(R"JSON({
      "waterNetwork":{"bodies":[{
        "id":1,"kind":"sea","side":"south",
        "shore":[[4,12],[92,12]],
        "shores":[{"side":1,"from":0,"to":1000,"type":"embankment"}]
      }]}
    })JSON");
    shore.setMap(map);
    CHECK(shore.active());
    render::Camera camera;
    camera.target={48,0,12};camera.distance=150;camera.pitch=1.0f;
    auto ground=[](float,float){return 0.0f;};
    renderer.beginScene(camera,1024,720);
    const auto beforeInitial=dev.bufferAttempts;
    shore.draw(renderer,ground,0.0f,100,48);
    CHECK(dev.bufferAttempts>beforeInitial);
    renderer.render(gfx::PassDesc{});
    CHECK(shore.pendingGpuRetirements()==0);
    const auto deletedBefore=dev.destroyedBuffers;

    shore.invalidateGround();
    dev.failBuffer=dev.bufferAttempts+2; // candidate index buffer
    bool failed=false;
    renderer.beginScene(camera,1024,720);
    try {shore.draw(renderer,ground,0.0f,100,48);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(shore.active());
    CHECK(shore.pendingGpuRetirements()==0);
    CHECK(dev.destroyedBuffers>deletedBefore);
    dev.failBuffer=0;

    renderer.beginScene(camera,1024,720);
    shore.draw(renderer,ground,0.0f,100,48);
    CHECK(shore.pendingGpuRetirements()>0); // old bank models retired only after success
    renderer.render(gfx::PassDesc{});
    shore.shutdown(dev);
    renderer.shutdown();
    CHECK(shore.pendingGpuRetirements()==0);
}

TEST(visibility_field_rejects_stale_prepared_generation_and_skips_noop_upload) {
    fogfaulttest::Device dev;
    view::VisibilityField fog;
    CHECK(fog.init(dev));
    fog.build(dev,3,2,[](float,float){return 0.0f;});
    const std::vector<uint8_t> visible(6,2);
    auto stale=fog.prepareUpdate(visible,3,2,1.0);
    CHECK(stale && stale->changed());
    CHECK(fog.update(visible,3,2,1.0));
    const auto published=fog.texture();
    const auto beforeRetirement=fog.pendingGpuRetirements();
    const auto beforeAllocations=dev.textureAttempts;
    const auto beforeUploads=dev.textureUpdates;
    bool rejected=false;
    try {(void)fog.commitPreparedUpdate(std::move(stale));}
    catch(const std::logic_error&){rejected=true;}
    CHECK(rejected);
    CHECK(fog.texture().id==published.id);
    CHECK(fog.pendingGpuRetirements()==beforeRetirement);
    CHECK(!fog.update(visible,3,2,1.1));
    CHECK(dev.textureAttempts==beforeAllocations);
    CHECK(dev.textureUpdates==beforeUploads);
    fog.shutdown();
}

TEST(visibility_field_gpu_init_failure_is_retryable) {
    fogfaulttest::Device dev;
    view::VisibilityField fog;
    dev.failShader=1;
    CHECK(!fog.init(dev));
    CHECK(!fog.ready());
    CHECK(dev.destroyedShaders==0);
    dev.failShader=0;
    dev.failPipeline=1;
    CHECK(!fog.init(dev));
    CHECK(!fog.ready());
    CHECK(dev.destroyedShaders==1); // unpublished shader was cleaned
    dev.failPipeline=0;
    CHECK(fog.init(dev));
    CHECK(fog.ready());
    CHECK(fog.init(dev)); // idempotent on the same device
    fogfaulttest::Device foreign;
    bool wrongDevice=false;
    try {(void)fog.init(foreign);}
    catch(const std::logic_error&){wrongDevice=true;}
    CHECK(wrongDevice);
    CHECK(fog.shutdownAfterGpuIdle());
    CHECK(!fog.ready());
}

TEST(visibility_field_gpu_build_rolls_back_buffers_texture_and_idle_refusal) {
    fogfaulttest::Device dev;
    view::VisibilityField fog;
    CHECK(fog.init(dev));
    const auto height=[](float,float){return 0.0f;};
    fog.build(dev,2,2,height);
    const auto initialTexture=fog.texture();
    CHECK(initialTexture.valid());
    CHECK(fog.update(std::vector<uint8_t>{2,2,2,2},2,2,0.0));
    const auto previousTexture=fog.texture();
    CHECK(previousTexture.valid() && previousTexture.id!=initialTexture.id);
    CHECK(fog.pendingGpuRetirements()==1);
    const auto originalField=fog.field();
    CHECK(dev.destroyedBuffers==0);
    CHECK(dev.destroyedTextures==0);

    // A created VB must be destroyed when the following index allocation
    // fails. Earlier published fog remains usable.
    dev.failBuffer=dev.bufferAttempts+2;
    bool failed=false;
    try {fog.build(dev,3,3,height);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(fog.texture().id==previousTexture.id);
    CHECK(fog.field()==originalField);
    CHECK(fog.ready());
    CHECK(dev.destroyedBuffers==1); // only unpublished replacement VB
    CHECK(dev.destroyedTextures==0);
    dev.failBuffer=0;

    // A new texture allocation failure must not destroy the published VB/IB
    // or change the visibility dimensions.
    dev.failTexture=dev.textureAttempts+1;
    failed=false;
    try {fog.build(dev,3,3,height);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(fog.texture().id==previousTexture.id);
    CHECK(fog.field()==originalField);
    CHECK(dev.destroyedBuffers==3); // two more unpublished buffers
    CHECK(dev.destroyedTextures==0);
    dev.failTexture=0;

    // Old GPU draws may still own previously published buffers/texture.
    // Rejected idle must leave all published handles untouched.
    dev.idleAllowed=false;
    failed=false;
    try {fog.build(dev,3,3,height);}
    catch(const std::runtime_error&){failed=true;}
    CHECK(failed);
    CHECK(dev.idleRequests>0);
    CHECK(dev.destroyedBuffers==5); // staged VB + IB after idle refusal
    CHECK(dev.destroyedTextures==1); // unpublished candidate only
    CHECK(fog.texture().id==previousTexture.id);
    CHECK(fog.field()==originalField);
    CHECK(!fog.shutdownAfterGpuIdle());
    CHECK(fog.ready());

    dev.idleAllowed=true;
    fog.build(dev,3,3,height);
    CHECK(fog.texture().valid());
    CHECK(fog.texture().id!=previousTexture.id);
    CHECK(fog.field().size()==9);
    CHECK(dev.destroyedBuffers==7); // published old pair safely retired
    CHECK(dev.destroyedTextures==2); // old texture safely retired
    CHECK(fog.shutdownAfterGpuIdle());
    CHECK(!fog.ready());
}

TEST(view_reload_checks_gpu_idle_before_mutating_overlay_and_fog_state) {
    struct Device : entityfxtest::RecordingDevice {
        bool idleAllowed=true;
        unsigned idleRequests=0;
        bool waitForResourceIdle() override {
            ++idleRequests;
            return idleAllowed;
        }
    } dev,foreign;
    game::Rules rules=skirmishRules();
    game::GameView view;
    const render::FileReader noAssets=[](const std::string&,std::string&){return false;};
    CHECK(view.init(dev,rules,noAssets));
    const auto overlaysBefore=view.overlays().set().defs.size();
    const auto fogStyleBefore=view.fogLook().style;
    dev.idleAllowed=false;
    bool refused=false;
    try {(void)view.init(dev,rules,noAssets);}
    catch(const std::runtime_error&){refused=true;}
    CHECK(refused);
    CHECK(dev.idleRequests>0);
    CHECK(view.overlays().set().defs.size()==overlaysBefore);
    CHECK(view.fogLook().style==fogStyleBefore);
    bool foreignRejected=false;
    try {(void)view.init(foreign,rules,noAssets);}
    catch(const std::logic_error&){foreignRejected=true;}
    CHECK(foreignRejected);
    CHECK(foreign.idleRequests==0);
    dev.idleAllowed=true;
    view.shutdown(dev);
}

TEST(selection_outline_mask_pipeline_preserves_scene_depth) {
    using namespace entityfxtest;
    RecordingDevice dev;
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    bool foundMask = false;
    for (const auto& pipeline : dev.pipes) {
        if (!pipeline.label ||
            std::string(pipeline.label) != "selection primitive mask depth read-only")
            continue;
        foundMask = true;
        CHECK(pipeline.depthTest);
        CHECK(!pipeline.depthWrite);
        CHECK(!pipeline.depthOnly);
        CHECK(pipeline.colorWrite);
        CHECK(pipeline.colorFormat == gfx::PixelFormat::RGBA8);
    }
    CHECK(foundMask);
    renderer.shutdown();
}

TEST(view_hidden_unit_flag) {
    // kUnitHidden: a game module keeps the unit in the world (its components, the checksum) but GameView leaves it out
    // of the scene; clearing the flag shows it again, the state round-trips unchanged
    Json rules = Json::parseFile(kSkirmish + "/rules.json"), map = Json::parseFile(kSkirmish + "/maps/valley.json");
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>()); sim.setup(rules, map);
    Entity unit;
    sim.world().each<game::Unit>([&](Entity e, game::Unit&) { if (!unit.valid()) unit = e; });
    CHECK(unit.valid());
    auto drawn = [&] {
        game::GameScene scene; game::sceneFromSim(sim, scene, 1, 0);
        for (const auto& o : scene.objects) if (o.entity == unit) return true;
        return false;
    };
    CHECK(drawn());
    const auto shown = sim.checksum();
    sim.world().get<game::Unit>(unit).flags |= game::kUnitHidden;
    CHECK(!drawn());
    CHECK(sim.world().alive(unit));
    CHECK(sim.checksum() != shown);
    sim.world().get<game::Unit>(unit).flags &= uint16_t(~game::kUnitHidden);
    CHECK(drawn());
    CHECK(sim.checksum() == shown);
}

TEST(view_entity_fx_renders_scaled_translucent) {
    // GameView applies view.entity_fx: the model matrix is scaled about the object's ground point, opacity < 1 moves
    // the object to the blended pass (back to front, still writing depth: kDrawFadeDepth) with tint.w = opacity, the team glow lands in
    // the instance block (draw.w), opacity 0 draws nothing; objects without values are drawn exactly as before
    using namespace entityfxtest;
    Json rules = Json::parseFile(kSkirmish + "/rules.json"), map = Json::parseFile(kSkirmish + "/maps/valley.json");
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>()); sim.setup(rules, map);
    const game::Rules& R = mod(sim).rules();
    RecordingDevice dev;
    render::Renderer3D r3d; CHECK(r3d.init(dev));
    game::GameView view; CHECK(view.init(dev, R, [](const std::string&, std::string&) { return false; }));
    game::GameScene scene; game::sceneFromSim(sim, scene, 1, 0);
    // one unit alone in the scene, looked at from above
    game::SceneObject unit;
    for (auto& o : scene.objects) if (!o.isProjectile && !R.types[o.type].structure) { unit = o; break; }
    CHECK(unit.entity.valid());
    scene.objects = {unit};
    render::Camera cam; cam.target = unit.pos; cam.distance = 12; cam.pitch = 1.0f;
    auto frame = [&](double t) {
        dev.draws.clear();
        r3d.beginScene(cam, 640, 480);
        view.draw(r3d, scene, t, nullptr, mod(sim).state(sim).grid);
        r3d.render(aiverse::gfx::PassDesc{});
        std::vector<RecordingDevice::Draw> out = dev.draws;
        return out;
    };
    const auto plain = frame(0), plain2 = frame(0.016);
    CHECK(!plain.empty());
    if (plain.empty()) return;
    for (auto& d : plain) CHECK(!d.blend && d.inst.size() >= 32 && d.inst[19] == 1 && d.inst[27] == 0);
    auto fx = std::make_shared<game::EntityFxStore>();
    game::EntityFxEntry e; using V = game::EntityFxValues;
    for (int a = 0; a < 3; ++a) e.to.v[V::kScale + a] = .5f;
    e.to.v[V::kOpacity] = .4f; e.to.v[V::kTeamGlow] = .5f;
    e.from = e.to;
    fx->entries[unit.entity.packed()] = e;
    scene.entityFx = fx;
    const auto faded = frame(0.016);   // same time: no animation step between the two frames
    CHECK(faded.size() == plain2.size());
    if (faded.size() != plain2.size()) return;
    // column lengths of the model matrices halve, offsets from the pivot halve (the blended pass is ordered back to
    // front, so totals over all draws are compared)
    auto totals = [&](const std::vector<RecordingDevice::Draw>& ds, float& cols, float& off) {
        cols = 0; off = 0;
        for (auto& d : ds)
            for (uint32_t k = 0; k < d.instances; ++k) {
                const float* m = d.inst.data() + size_t(k) * 32;
                for (int c = 0; c < 3; ++c) cols += std::sqrt(m[c * 4] * m[c * 4] + m[c * 4 + 1] * m[c * 4 + 1] + m[c * 4 + 2] * m[c * 4 + 2]);
                off += std::fabs(m[12] - unit.pos.x) + std::fabs(m[14] - unit.pos.z);
            }
    };
    for (auto& f : faded) CHECK(f.blend && f.depthWrite && std::fabs(f.inst[19] - .4f) < 1e-6f && std::fabs(f.inst[27] - .25f) < 1e-6f);
    float cf, of, cp, op;
    totals(faded, cf, of); totals(plain2, cp, op);
    CHECK(cp > 0 && std::fabs(cf - cp * .5f) < 1e-3f * cp);
    CHECK(std::fabs(of - op * .5f) < 1e-3f * std::max(1.0f, op));
    fx->entries[unit.entity.packed()].to.v[V::kOpacity] = 0; fx->entries[unit.entity.packed()].from.v[V::kOpacity] = 0;
    CHECK(frame(0.048).empty());
    scene.entityFx.reset();
    const auto back = frame(0.064);
    CHECK(back.size() == plain.size());
    for (size_t i = 0; i < back.size() && i < plain2.size(); ++i) CHECK(!back[i].blend && back[i].inst[19] == 1);
    // corpse_age: the object leaves the scene without a death event and stays as a corpse at the script's age
    game::EntityFxEntry c; c.to.v[V::kCorpseAge] = .2f; c.from = c.to;
    fx->entries.clear(); fx->entries[unit.entity.packed()] = c; scene.entityFx = fx;
    CHECK(!frame(0.080).empty());
    scene.objects.clear();
    CHECK(!frame(0.096).empty() && !frame(0.112).empty() && !frame(1.5).empty());   // held at .2 s while the entry says so
    fx->entries[unit.entity.packed()].to.v[V::kCorpseAge] = 99; fx->entries[unit.entity.packed()].from = fx->entries[unit.entity.packed()].to;
    CHECK(frame(1.516).empty());                                                     // past the type's "corpse": gone
    view.shutdown(dev); r3d.shutdown();
}

TEST(view_transparent_model_option) {
    // "transparent" (view, or per material): Unity's transparent queue with ZWrite Off. Every primitive is drawn in the
    // blended pass even at full opacity, without depth write (sorted back to front one by one), casts no shadow, and its
    // depth is written afterwards with the colour mask off (ground layers drawn later stay under it); default unchanged
    using namespace entityfxtest;
    Json rules = Json::parseFile(kSkirmish + "/rules.json"), map = Json::parseFile(kSkirmish + "/maps/valley.json");
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>()); sim.setup(rules, map);
    game::SceneObject unit;
    game::GameScene scene; game::sceneFromSim(sim, scene, 1, 0);
    const game::Rules& R0 = mod(sim).rules();
    for (auto& o : scene.objects) if (!o.isProjectile && !R0.types[o.type].structure) { unit = o; break; }
    CHECK(unit.entity.valid());
    if (!unit.entity.valid()) return;
    scene.objects = {unit};
    auto run = [&](const char* key, const char* json) {
        game::Rules R = R0;
        if (key) R.types[unit.type].view.set(key, Json::parse(json));
        RecordingDevice dev;
        render::Renderer3D r3d; CHECK(r3d.init(dev));
        r3d.setShadowQuality(render::ShadowQuality::Low);
        game::GameView view; CHECK(view.init(dev, R, [](const std::string&, std::string&) { return false; }));
        render::Camera cam; cam.target = unit.pos; cam.distance = 12; cam.pitch = 1.0f; cam.ortho = true;
        r3d.beginScene(cam, 640, 480);
        view.draw(r3d, scene, 0, nullptr, mod(sim).state(sim).grid);
        r3d.render(aiverse::gfx::PassDesc{});
        std::vector<RecordingDevice::Draw> out = dev.draws;
        view.shutdown(dev); r3d.shutdown();
        return out;
    };
    const auto plain = run(nullptr, "");
    CHECK(!plain.empty());
    for (auto& d : plain) CHECK(!d.blend && d.depthWrite && d.colorWrite);
    for (auto [key, json] : {std::pair{"transparent", "true"}, std::pair{"materials", R"({"*": {"transparent": true}})"}}) {
        const auto t = run(key, json);
        uint32_t colour = 0, depth = 0, plainN = 0;
        bool depthLast = true, seenDepth = false;
        for (auto& d : plain) plainN += d.instances;
        for (auto& d : t) {
            if (d.colorWrite) {
                CHECK(d.blend && !d.depthWrite && d.inst[19] == 1);   // opaque tint, blended pipeline, no depth write
                colour += d.instances;
                if (seenDepth) depthLast = false;
            } else {
                CHECK(!d.blend && d.depthWrite);
                depth += d.instances; seenDepth = true;
            }
        }
        CHECK(colour == plainN && depth == plainN && depthLast);
    }
}

TEST(view_entity_fx_ground_shadow) {
    // the type's footprint image follows view.entity_fx: size by shadow_scale (default: the model's scale), alpha by
    // opacity * shadow; a corpse keeps its image while it fades
    using namespace entityfxtest;
    Json rules = Json::parseFile(kSkirmish + "/rules.json"), map = Json::parseFile(kSkirmish + "/maps/valley.json");
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>()); sim.setup(rules, map);
    game::Rules R = mod(sim).rules();
    game::SceneObject unit;
    game::GameScene scene; game::sceneFromSim(sim, scene, 1, 0);
    for (auto& o : scene.objects) if (!o.isProjectile && !R.types[o.type].structure) { unit = o; break; }
    CHECK(unit.entity.valid());
    if (!unit.entity.valid()) return;
    R.types[unit.type].view.set("groundShadow", Json::parse(R"({"image": "ui/shadows/x.png", "size": [2, 4], "color": [0, 0, 0, 0.5]})"));
    RecordingDevice dev;
    render::Renderer3D r3d; CHECK(r3d.init(dev));
    game::GameView view; CHECK(view.init(dev, R, [](const std::string&, std::string&) { return false; }));
    scene.objects = {unit};
    render::Camera cam; cam.target = unit.pos; cam.distance = 12; cam.pitch = 1.0f;
    auto quad = [&](double t) {
        r3d.beginScene(cam, 640, 480);
        view.draw(r3d, scene, t, nullptr, mod(sim).state(sim).grid);
        r3d.render(aiverse::gfx::PassDesc{});
        const auto& b = view.groundShadows();
        return b.empty() || b[0].verts.size() != 6 ? std::vector<game::ViewGroundVertex>{} : b[0].verts;
    };
    auto span = [](const std::vector<game::ViewGroundVertex>& q) {
        float x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
        for (auto& v : q) { x0 = std::min(x0, v.x); x1 = std::max(x1, v.x); z0 = std::min(z0, v.z); z1 = std::max(z1, v.z); }
        return std::sqrt((x1 - x0) * (x1 - x0) + (z1 - z0) * (z1 - z0));
    };
    const auto plain = quad(0);
    CHECK(plain.size() == 6 && (plain[0].rgba & 0xff) == 0x80);
    if (plain.size() != 6) return;
    auto fx = std::make_shared<game::EntityFxStore>();
    game::EntityFxEntry e; using V = game::EntityFxValues;
    for (int a = 0; a < 3; ++a) e.to.v[V::kScale + a] = .25f;
    e.to.v[V::kOpacity] = .5f; e.from = e.to;
    fx->entries[unit.entity.packed()] = e;
    scene.entityFx = fx;
    const auto small = quad(.016);
    CHECK(small.size() == 6 && std::fabs(span(small) - span(plain) * .25f) < 1e-3f && (small[0].rgba & 0xff) == 0x40);
    fx->entries[unit.entity.packed()].shadowScaleOwn = true;   // shadow_scale = 1: full size while the model is small
    const auto own = quad(.032);
    CHECK(own.size() == 6 && std::fabs(span(own) - span(plain)) < 1e-3f);
    view.shutdown(dev); r3d.shutdown();
}

TEST(view_corpse_fade_option) {
    // "corpseFade": seconds a corpse fades out at the end of "corpse" (default .6); 0 = drawn whole until removed
    // (OpenWar riflemen: ArmyInfantryVisual keeps the dying model opaque for DeathDuration)
    using game::GameView;
    CHECK(GameView::corpseAlpha(.7f, .6f, 0) == 1 && std::fabs(GameView::corpseAlpha(.7f, .6f, .4f) - .5f) < 1e-5f && GameView::corpseAlpha(.7f, .6f, .7f) == 0);
    CHECK(GameView::corpseAlpha(.7f, 0, 0) == 1 && GameView::corpseAlpha(.7f, 0, .69f) == 1);
}
TEST(view_paint_layer_ground_options) {
    // categorical ground surface (OpenWar ArmyMapWorld meadow / coast): options land in the layer, bad ones fail, view-only
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    rules.set("viewScripts", Json::parse(R"(["scripts/view/ground.lua"])"));
    Json src = Json::object(); src.set("scripts/view/ground.lua", Json::string(R"LUA(
local layer = view.paint_layer{bounds = {0, 0, 4, 2}, cells = {width = 4, height = 2}, density = 3, outside = 255,
 ground = {scale = 8, strength = .23, flipHeight = 2, relief = 2, team = {1, 8}, context = {200, 254}, linear = true,
  coast = {sea = 255, drop = -1, beach = {.98, .94, .73}, foam = {.9, .99, .97}}}}
layer:set_cells(string.char(1, 1, 2, 255, 9, 9, 255, 255))
assert(not pcall(view.paint_layer, {bounds = {0, 0, 4, 2}, cells = {width = 4, height = 2}, ground = {scale = 0}}))
assert(not pcall(view.paint_layer, {bounds = {0, 0, 4, 2}, cells = {width = 4, height = 2}, ground = {relief = 3}}))
assert(not pcall(view.paint_layer, {bounds = {0, 0, 4, 2}, cells = {width = 4, height = 2}, ground = {team = {9, 1}}}))
assert(not pcall(view.paint_layer, {bounds = {0, 0, 4, 2}, cells = {width = 4, height = 2}, ground = {coast = {sea = 300}}}))
-- an overlay raster: id 0 transparent, opacity animated (OpenWar capture flashes)
local flash = view.paint_layer{bounds = {0, 0, 4, 2}, cells = {width = 4, height = 2}, transparent = 0, borderWidth = 0, opacity = 1}
flash:set_opacity(.25)
assert(not pcall(view.paint_layer, {bounds = {0, 0, 4, 2}, cells = {width = 4, height = 2}, transparent = 256}))
)LUA")); rules.set("$scriptSources", src);
    Json map = Json::parseFile(kSkirmish + "/maps/valley.json");
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>()); sim.setup(rules, map);
    const auto before = sim.checksum();
    game::ViewScripts v; CHECK(v.load(sim, rules, map, 1));
    for (auto& e : v.log()) std::printf("  ground log: %s\n", e.text.c_str());
    CHECK(v.log().empty());
    auto& layers = v.paintLayers()->layers; CHECK(layers.size() == 2);
    if (layers.size() == 2) {
        const auto& f = std::next(layers.begin())->second;
        CHECK(f.categorical && f.transparent == 0 && std::abs(f.opacity - .25f) < 1e-6f && !f.ground);
    }
    if (!layers.empty()) {
        const auto& l = layers.begin()->second;
        CHECK(l.ground && l.coast && l.groundLinear && l.groundScale == 8 && std::abs(l.groundStrength - .23f) < 1e-6f && l.flipHeight == 2);
        CHECK(l.teamMin == 1 && l.teamMax == 8 && l.contextMin == 200 && l.contextMax == 254 && l.seaId == 255 && l.coastDrop == -1);
        CHECK(std::abs(l.beach[2] - .73f) < 1e-6f && std::abs(l.foam[1] - .99f) < 1e-6f && std::abs(l.shallow[0] - .28f) < 1e-6f);   // shallow: default
        CHECK(l.transparent == -1 && l.groundRelief == 2);
    }
    CHECK(sim.checksum() == before);
}

TEST(view_script_log_callback) {
    // ViewScripts::onLog sees every new log line (game.log and errors) as it is written: hosts print view logs
    // with it (client: AIVERSE_SCRIPT_LOG), the stored log() is unchanged
    Json rules = Json::parseFile(kSkirmish + "/rules.json");
    rules.set("viewScripts", Json::parse(R"(["scripts/view/logger.lua"])"));
    Json sources = Json::object(); sources.set("scripts/view/logger.lua", Json::string(R"LUA(
view.on_frame(function() game.log('frame line'); error('boom') end)
)LUA")); rules.set("$scriptSources", sources);
    Json map = Json::parseFile(kSkirmish + "/maps/valley.json");
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>()); sim.setup(rules, map);
    game::ViewScripts view; std::vector<game::ScriptLogEntry> seen;
    view.onLog = [&](const game::ScriptLogEntry& e) { seen.push_back(e); };
    CHECK(view.load(sim, rules, map, 1));
    view.update(sim, .016f);
    CHECK(seen.size() == view.log().size() && seen.size() >= 2);
    if (seen.size() >= 2) {
        CHECK(!seen[0].error && seen[0].text == "frame line");
        CHECK(seen[1].error && seen[1].text.find("boom") != std::string::npos);
    }
}

#ifdef AIVERSE_TESTS_EDITOR_CORE
TEST(project_import_mcp_bridge) {
    // the bridge runs tools/importers/port/aiverse_port.py: needs Python (not in Wine on CI)
#if defined(_WIN32)
    const bool python = std::system("python --version >NUL 2>&1") == 0;   // PortOps.cpp runs "python" on Windows
#else
    const bool python = havePython();
#endif
    if (!python) { std::printf("  (python not found: project import bridge skipped)\n"); return; }
    aiverse::editor::Workspace ws;
    ws.engineDir = AIVERSE_SOURCE_DIR;
    Json p = Json::object();
    p.set("path", Json::string(std::string(AIVERSE_SOURCE_DIR) + "/tests/data/port/unity"));
    Json scan = ws.call("port_scan", p);
    CHECK(scan.getBool("ok"));
    CHECK(scan.getStr("engine") == "unity");
    CHECK(scan["scenes"].size() == 1);
    p.set("path", Json::string(std::string(AIVERSE_SOURCE_DIR) + "/tests/data/port/missing"));
    Json missing = ws.call("port_scan", p);
    CHECK(!missing.getBool("ok", true));
    CHECK(missing.has("error"));
}
#endif

#ifdef AIVERSE_TESTS_EDITOR_CORE
#include "apps/editor/core/NativeBuild.h"
// Per-project editor build with the project's C++ modules (NativeBuild.h): missing modules, the cmake
// line / build dir, the build dir never in the engine repo, up-to-date check, the switch decision.
TEST(native_editor_build_helpers) {
    namespace fs = std::filesystem;
    using namespace aiverse::editor;
    // missing modules against what the binary has
    Json rules = Json::parse(R"({"nativeModules": [{"id": "income", "config": {}}, {"id": "openwar"}, {"id": "income"}]})");
    CHECK((requiredNativeModules(rules) == std::vector<std::string>{"income", "openwar"}));
    CHECK((missingNativeModules(rules, {"income"}) == std::vector<std::string>{"openwar"}));
    CHECK(missingNativeModules(rules, {"openwar", "income"}).empty());
    CHECK(missingNativeModules(Json::parse("{}"), {}).empty());
    const auto compiled = compiledNativeIds();
    CHECK(compiled.size() == game::compiledNativeModules().size());

    // plan: build dir, configure + build arguments
    NativeBuildPlan p = planNativeBuild("/eng", "/games/My Game", "linux", "/usr/bin/cmake", "/usr/bin/ninja", false, 3);
    // paths come out in the native form (fs::path::lexically_normal: '\' on Windows): compare as paths
    CHECK(fs::path(p.buildDir) == fs::path("/games/My Game/Builds/.temp/editor-linux"));
    CHECK(fs::path(nativeBuildDir("/games/x", "macos")) == fs::path("/games/x/Builds/.temp/editor-macos"));
    auto has = [](const std::vector<std::string>& v, const std::string& a) { return std::find(v.begin(), v.end(), a) != v.end(); };
    CHECK(has(p.configureArgs, "-DAIVERSE_CONTENT_DIR=/games/My Game") && has(p.configureArgs, "-DCMAKE_BUILD_TYPE=Release"));
    CHECK(has(p.configureArgs, "-G") && has(p.configureArgs, "-DCMAKE_MAKE_PROGRAM=/usr/bin/ninja") && has(p.configureArgs, "-DAIVERSE_NATIVE_DIR="));
    CHECK(has(p.configureArgs, "-DAIVERSE_BUILD_EDITOR=OFF") && has(p.configureArgs, "-DAIVERSE_BUILD_STUDIO_HTML5=ON") && has(p.buildArgs, "aiverse_studio") && has(p.buildArgs, "aiverse_headless") && has(p.buildArgs, "3"));
    // the client too (the project's modules reach "launch client"), without a content copy inside the project
    CHECK(has(p.buildArgs, "aiverse_client") && has(p.configureArgs, "-DAIVERSE_CLIENT_BUNDLE_CONTENT=OFF") && has(p.configureArgs, "-DAIVERSE_BUILD_CLIENT=ON"));
    CHECK(fs::path(p.clientBinary) == fs::path("/games/My Game/Builds/.temp/editor-linux/AiverseGame"));
    CHECK(fs::path(p.editorBinary) == fs::path("/games/My Game/Builds/.temp/editor-linux/apps/studio-native/AiverseStudio") && p.launchTarget == p.editorBinary);
    const std::string cmd = nativeBuildCommand(p);
    CHECK(cmd.rfind("'/usr/bin/cmake' '-S' '/eng' '-B' '" + p.buildDir + "'", 0) == 0);
    CHECK(cmd.find(" 2>&1 && '/usr/bin/cmake' '--build' ") != std::string::npos);
    CHECK(!has(planNativeBuild("/eng", "/g", "linux", "cmake", "/usr/bin/ninja", true, 0).configureArgs, "-G"));   // keeps the cached generator
    NativeBuildPlan mac = planNativeBuild("/eng", "/g", "macos", "/opt/homebrew/bin/cmake", "", false, 0);
    CHECK(fs::path(mac.launchTarget) == fs::path("/g/Builds/.temp/editor-macos/apps/studio-native/AiverseStudioHTML5.app") &&
          fs::path(mac.editorBinary) == fs::path("/g/Builds/.temp/editor-macos/apps/studio-native/AiverseStudioHTML5.app/Contents/MacOS/AiverseStudioHTML5"));
    CHECK(fs::path(mac.clientBinary) == fs::path("/g/Builds/.temp/editor-macos/AiverseGame.app/Contents/MacOS/AiverseGame"));
    CHECK(!has(mac.buildArgs, "--parallel") && !has(mac.configureArgs, "-G"));
    CHECK(has(mac.buildArgs, "aiverse_studio") && has(mac.configureArgs, "-DAIVERSE_BUILD_EDITOR=OFF"));
    CHECK(fs::path(planNativeBuild("/eng", "/g", "windows", "cmake", "", false, 0).editorBinary) == fs::path("/g/Builds/.temp/editor-windows/apps/studio-native/Release/AiverseStudio.exe"));
    CHECK(nativeRestartCommand("macos", "/g/B/AiverseStudioHTML5.app", "/g/My Game") ==
          "open -n '/g/B/AiverseStudioHTML5.app' --args --project '/g/My Game'");
    CHECK(nativeRestartCommand("linux", "/g/AiverseStudio", "/g/My Game") ==
          "( '/g/AiverseStudio' --project '/g/My Game' >/dev/null 2>&1 & )");
    CHECK(isProjectBuildExe("/g/Builds/.temp/editor-linux/aiverse_editor") && isProjectBuildExe("/g/Builds/editor-linux/aiverse_editor") && isProjectBuildExe("/g/Builds/.temp/editor-macos/AiverseEditor.app/Contents/MacOS/AiverseEditor"));
    CHECK(!isProjectBuildExe("/eng/build/lin/aiverse_editor") && !isProjectBuildExe("/Applications/AiverseEditor.app/Contents/MacOS/AiverseEditor"));

    // the build dir never lands in the engine repository
    const std::string eng = AIVERSE_SOURCE_DIR;
    CHECK(nativeBuildDirProblem(eng, "/somewhere/else/Builds/editor-linux").empty());
    CHECK(nativeBuildDirProblem(eng, nativeBuildDir(eng + "/templates/skirmish", "linux")).empty());
    CHECK(nativeBuildDirProblem(eng, nativeBuildDir(eng + "/games/sub/proj", "linux")).empty());
    CHECK(!nativeBuildDirProblem(eng, eng + "/build/lin").empty());
    CHECK(!nativeBuildDirProblem(eng, eng + "/templates/skirmish/out").empty());
    CHECK(!nativeBuildDirProblem(eng, eng).empty());
    // and git agrees (.gitignore "Builds/" at any depth); skipped without git
#if defined(_WIN32)
    const std::string gitProbe = "git -C \"" + eng + "\" rev-parse --is-inside-work-tree >NUL 2>&1";
#else
    const std::string gitProbe = "git -C '" + eng + "' rev-parse --is-inside-work-tree >/dev/null 2>&1";
#endif
    if (std::system(gitProbe.c_str()) == 0) {
        CHECK(nativeBuildGitProblem(nativeBuildDir(eng + "/templates/skirmish", "linux")).empty());
        CHECK(nativeBuildGitProblem(nativeBuildDir(eng + "/templates/new_game/deeper", "macos")).empty());
        CHECK(!nativeBuildGitProblem(eng + "/templates/skirmish/out").empty());
    }

    // up to date: newer than native/ sources and the engine binary; registry lists the modules
    const fs::path root = fs::temp_directory_path() / "aiverse_native_editor_test";
    fs::remove_all(root);
    fs::create_directories(root / "proj" / "native");
    fs::create_directories(root / "proj" / "Builds" / ".temp" / "editor-linux" / "gen");
    for (const std::string host : {"macos", "windows"}) {
        const fs::path cache = fs::path(nativeBuildDir((root / "proj").string(), host)) / "CMakeCache.txt";
        fs::create_directories(cache.parent_path());
        std::ofstream(cache) << "CMAKE_GENERATOR:INTERNAL=Ninja Multi-Config\n";
        auto cached = planNativeBuild(eng, (root / "proj").string(), host, "cmake", "ninja", true, 1);
        CHECK(fs::path(cached.launchTarget).parent_path().filename() == "Release");
        std::ofstream(cache) << "CMAKE_GENERATOR:INTERNAL=Unix Makefiles\n";
        cached = planNativeBuild(eng, (root / "proj").string(), host, "cmake", "", true, 1);
        CHECK(fs::path(cached.launchTarget).parent_path().filename() == "studio-native");
    }
    auto touch = [](const fs::path& f, int ageSec) {
        std::ofstream(f) << "x";
        fs::last_write_time(f, fs::file_time_type::clock::now() - std::chrono::seconds(ageSec));
    };
    const fs::path bin = root / "proj" / "Builds" / ".temp" / "editor-linux" / "aiverse_editor", engine = root / "engine_exe";
    const std::string proj = (root / "proj").string(), bd = nativeBuildDir(proj, "linux");
    std::string why;
    CHECK(!nativeBuildUpToDate(bin.string(), proj, engine.string(), &why) && !why.empty());   // no build
    touch(root / "proj" / "native" / "Income.cpp", 300);
    touch(engine, 200);
    touch(bin, 100);
    CHECK(nativeBuildUpToDate(bin.string(), proj, engine.string(), &why) && why.empty());
    std::ofstream(fs::path(bd) / "gen" / "NativeRegistry.cpp") << "#include \"x\"\n    result.push_back({\"income\", 1u, &::createIncomeModule});\n";
    CHECK((nativeBuildModules(bd) == std::vector<std::string>{"income"}));
    CHECK(nativeBuildHasModules(bd, {"income"}) && !nativeBuildHasModules(bd, {"income", "openwar"}, &why) && why.find("openwar") != std::string::npos);
    std::ofstream(fs::path(bd) / "gen" / "NativeRegistry.cpp") << "    {\"income\", 1u, &::createIncomeModule},\n";
    CHECK(nativeBuildHasModules(bd, {"income"}));
    touch(root / "proj" / "native" / "Income.cpp", 10);    // sources edited after the build
    CHECK(!nativeBuildUpToDate(bin.string(), proj, engine.string(), &why) && why.find("Income.cpp") != std::string::npos);
    touch(root / "proj" / "native" / "Income.cpp", 300);
    touch(engine, 5);                                       // engine rebuilt after it
    CHECK(!nativeBuildUpToDate(bin.string(), proj, engine.string(), &why));
    fs::remove_all(root);

    // switch decision: modules present / up-to-date build / stale or no build / started by a switch
    CHECK(nativeOpenAction(false, true, false) == NativeOpenAction::None);
    CHECK(nativeOpenAction(false, false, true) == NativeOpenAction::None);
    CHECK(nativeOpenAction(true, true, false) == NativeOpenAction::Switch);
    CHECK(nativeOpenAction(true, false, false) == NativeOpenAction::Offer);   // stale or not built
    CHECK(nativeOpenAction(true, true, true) == NativeOpenAction::Offer);     // already the switched-to editor: no loop
}
#endif


// ---- linear UI blending (ui-linear): sRGB curves, linear premultiplication of images, game.json key
#include "engine/ui/UiColor.h"
TEST(ui_linear_blend_colour_space) {
    using namespace aiverse::ui;
    CHECK(srgbToLinear(0.0f) == 0.0f && std::fabs(srgbToLinear(1.0f) - 1.0f) < 1e-6f);
    CHECK(std::fabs(srgbToLinear(0.5f) - 0.214041f) < 1e-5f);
    bool roundTrip = true;   // every 8-bit code survives decode + encode (the composite relies on it)
    for (int i = 0; i < 256; ++i) roundTrip = roundTrip && linearToSrgb8(srgbToLinear(float(i) / 255.0f)) == i;
    CHECK(roundTrip);
    CHECK(linearToSrgb8(0.5f) == 188);   // 50% black over white in linear light (gamma blending gives 128)
    // images: rgb' = enc(dec(rgb) * a); opaque texels untouched, transparent ones zeroed
    uint8_t px[4 * 4] = {200, 100, 50, 255, 255, 255, 255, 0, 255, 255, 255, 128, 90, 180, 30, 40};
    premultiplyLinearSrgb8(px, 4);
    CHECK(px[0] == 200 && px[1] == 100 && px[2] == 50 && px[3] == 255);
    CHECK(px[4] == 0 && px[5] == 0 && px[6] == 0 && px[7] == 0);
    CHECK(px[8] == linearToSrgb8(128.0f / 255.0f) && px[11] == 128);
    bool exact = true;   // table lookup == direct formula, over a grid of colours and alphas
    for (int a = 1; a < 255; a += 7)
        for (int c = 0; c < 256; c += 3) {
            uint8_t p[4] = {uint8_t(c), uint8_t(c), uint8_t(c), uint8_t(a)};
            premultiplyLinearSrgb8(p, 1);
            const int want = linearToSrgb8(srgbToLinear(float(c) / 255.0f) * float(a) / 255.0f);
            exact = exact && std::abs(int(p[0]) - want) <= 1 && p[3] == a;   // 1: float ties at a code boundary
        }
    CHECK(exact);
    std::string err;
    CHECK(parseUiBlend(aiverse::Json::parse("{}"), &err) == UiBlend::Srgb && err.empty());
    CHECK(parseUiBlend(aiverse::Json::parse(R"({"ui": {"blend": "linear"}})"), &err) == UiBlend::Linear && err.empty());
    CHECK(parseUiBlend(aiverse::Json::parse(R"({"ui": {"blend": "srgb"}})"), &err) == UiBlend::Srgb && err.empty());
    CHECK(parseUiBlend(aiverse::Json::parse(R"({"ui": {"blend": "gamma2"}})"), &err) == UiBlend::Srgb && err.find("gamma2") != std::string::npos);
}
