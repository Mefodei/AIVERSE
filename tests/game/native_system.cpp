// Real GameCore, typed and legacy factories in the same match.
#include "engine/game/GameCore.h"
#include "engine/game/NativeSystem.h"
#include "engine/game/NativeLua.h"
#include "tests/AlwaysCheck.h"
#include <cstdio>

std::unique_ptr<aiverse::game::NativeModule> createIdleRules();
std::unique_ptr<aiverse::game::NativeModule> createIncomeModule();
std::unique_ptr<aiverse::game::NativeModule> createTypedIncomeModule();

namespace {
using namespace aiverse;
namespace g = game;
static_assert(!std::is_polymorphic_v<g::NativeModule>);
static_assert(!std::is_polymorphic_v<g::NativeSystem>);

// The generated resource goal's version 1 only ever stored four constant fields.
struct OldGoal {
    static void setup(g::GameCore& host, Simulation& sim, g::NativeState& state, const Json&) {
        state.values = {{"player", 1}, {"resource", host.rules().findResource("gold")},
                        {"amount", q16(Real::fromInt(250))}, {"period", sim.tickRate()}};
    }
};
std::unique_ptr<g::NativeModule> oldGoal() { return g::NativeModule::bind<OldGoal>(); }

void legacySave() {
    auto make = [](g::NativeFactory factory) {
        std::vector<g::NativeDefinition> defs{{"idle_rules", 1, factory}};
        auto sim = std::make_unique<Simulation>(SimConfig{}, std::make_unique<g::GameCore>(std::move(defs)));
        sim->setup(Json::parse(R"({"types":{"pawn":{"move":{"speed":1}}},"resources":{"gold":{"kind":"stock","start":17}},
            "nativeModules":[{"id":"idle_rules"}],"victory":{"mode":"survive","seconds":600}})"),
            Json::parse(R"({"size":[8,8],"players":[{"team":1}]})"));
        sim->setAccessAudit(true);
        return sim;
    };
    auto old = make(oldGoal);
    auto current = make(createIdleRules);
    AIVERSE_TEST_CHECK(!current->world().resourceConst<g::NativeStore>());
    for (uint32_t t = 0; t <= old->tickRate(); ++t) {
        old->step();
        current->step();
        AIVERSE_TEST_CHECK(old->checksum() == current->checksum());
    }
    const auto bytes = old->serialize();
    AIVERSE_TEST_CHECK(!bytes.empty() && current->serialize() == bytes);
    AIVERSE_TEST_CHECK(current->deserialize(bytes) && old->deserialize(current->serialize()));
    old->world().resource<g::NativeStore>()->modules[0].values["amount"] = 1;
    const auto incompatible = old->serialize();
    AIVERSE_TEST_CHECK(!incompatible.empty() && !current->deserialize(incompatible));
    AIVERSE_TEST_CHECK(current->serialize() == bytes && current->accessViolations().empty());
    std::puts("native_system: v1 goal checksums, byte equality, bidirectional load and mismatched settings passed");
}

void incomeCompatibility() {
    auto make = [](g::NativeFactory factory) {
        std::vector<g::NativeDefinition> defs{{"income", 1, factory}};
        auto sim = std::make_unique<Simulation>(SimConfig{}, std::make_unique<g::GameCore>(std::move(defs)));
        sim->setup(Json::parse(R"({"types":{"pawn":{"move":{"speed":1}}},"resources":{"gold":{"kind":"stock","start":17}},
            "nativeModules":[{"id":"income","config":{"amount":2.5}}],"victory":{"mode":"survive","seconds":600}})"),
            // Victory eliminates an empty side before Income runs.
            Json::parse(R"({"size":[8,8],"players":[{"team":1}],"entities":[{"type":"pawn","owner":1,"pos":[1,1]}]})"));
        sim->setAccessAudit(true);
        return sim;
    };
    auto live = make(createIncomeModule);
    auto typed = make(createTypedIncomeModule);
    AIVERSE_TEST_CHECK(live->world().resourceConst<g::NativeStore>());
    AIVERSE_TEST_CHECK(!typed->world().resourceConst<g::NativeStore>());
    AIVERSE_TEST_CHECK(live->liveDataOwner("code:income") && !typed->liveDataOwner("code:income"));
    AIVERSE_TEST_CHECK(!typed->liveDataOwner("lua:income"));
    std::string why;
    const std::string hash(64, 'c');
    auto& owner = typed->module().as<g::GameCore>().native();
    AIVERSE_TEST_CHECK(!owner.offerCode("income", hash, createIncomeModule(), &why));
    AIVERSE_TEST_CHECK(why.find("typed ECS") != std::string::npos);
    auto& adapter = live->module().as<g::GameCore>().native();
    AIVERSE_TEST_CHECK(!adapter.offerCode("income", hash, createTypedIncomeModule(), &why));
    AIVERSE_TEST_CHECK(why.find("typed ECS") != std::string::npos);
    AIVERSE_TEST_CHECK(adapter.offerCode("income", hash, createIncomeModule(), &why));
    AIVERSE_TEST_CHECK(!g::makeLuaTwin(createTypedIncomeModule(), "income", "function tick(s) end", &why));
    AIVERSE_TEST_CHECK(why.find("typed ECS") != std::string::npos);
    const auto initial = g::sideEconomy(typed->world(), 1).stock.at(0);
    for (uint32_t t = 0; t <= typed->tickRate(); ++t) {
        live->step();
        typed->step();
        AIVERSE_TEST_CHECK(live->checksum() == typed->checksum());
        const Real expected = initial + (t == typed->tickRate() ? Real::fromInt(5) : Real::fromInt(5) / Real::fromInt(2));
        AIVERSE_TEST_CHECK(g::sideEconomy(typed->world(), 1).stock.at(0) == expected);
    }
    const auto bytes = live->serialize();
    AIVERSE_TEST_CHECK(!bytes.empty() && bytes == typed->serialize());
    AIVERSE_TEST_CHECK(typed->deserialize(bytes) && live->deserialize(typed->serialize()));
    live->world().resource<g::NativeStore>()->modules.at(0).values["resource"] = 9;
    const auto mismatch = live->serialize();
    AIVERSE_TEST_CHECK(!mismatch.empty() && !typed->deserialize(mismatch) && typed->serialize() == bytes);
    AIVERSE_TEST_CHECK(typed->accessViolations().empty() && live->accessViolations().empty());
    std::puts("native_system: income adapters, AVS5 and typed swap refusals passed");
}

struct OldCounter {
    static void setup(g::GameCore&, Simulation&, g::NativeState& state, const Json&) {
        state.values = {{"limit", 10}, {"ticks", 0}};
    }
    static void tick(g::GameCore&, Simulation&, g::NativeState& state) {
        ++state.values.at("ticks");
    }
};

struct Counter {
    struct State { int64_t limit = 10, ticks = 0; };
    static SystemAccess tickAccess() { return {}; }
    static void setup(Simulation&, State&, const Json&) {}
    static void tick(Simulation&, State& v) { ++v.ticks; }
    static void fields(auto& v, auto emit) {
        emit("limit", v.limit);
        emit("ticks", v.ticks, 0, v.limit);
    }
};

struct History {
    struct State { std::vector<int64_t> samples; };
    static SystemAccess tickAccess() { return {}; }
    static void setup(Simulation&, State&, const Json&) {}
    static void tick(Simulation& sim, State& s) { s.samples.push_back(sim.tick()); }
    static g::NativeState encode(const State& s) {
        g::NativeState out;
        out.arrays["samples"] = s.samples;
        return out;
    }
    static bool decode(const g::NativeState& in, State& s) {
        const auto it = in.arrays.find("samples");
        if (it == in.arrays.end() || it->second.size() > 10) return false;
        s.samples = it->second;
        return true;
    }
};

std::unique_ptr<Simulation> makeCounter(g::NativeFactory factory) {
    std::vector<g::NativeDefinition> defs{{"counter", 1, factory}};
    auto sim = std::make_unique<Simulation>(SimConfig{}, std::make_unique<g::GameCore>(std::move(defs)));
    sim->setup(Json::parse(R"({"types":{"pawn":{"move":{"speed":1}}},"nativeModules":[{"id":"counter"}],
        "victory":{"mode":"survive","seconds":600}})"),
        Json::parse(R"({"size":[8,8],"players":[{"team":1}]})"));
    sim->setAccessAudit(true);
    return sim;
}

void encodedArray() {
    auto legacy = makeCounter([]() -> std::unique_ptr<g::NativeModule> { return g::NativeModule::bind<OldCounter>(); });
    auto typed = makeCounter(g::NativeSystem::encoded<History>);
    for (int i = 0; i < 4; ++i) { legacy->step(); typed->step(); }
    auto& payload = legacy->world().resource<g::NativeStore>()->modules.at(0);
    payload.values.clear();
    payload.arrays["samples"] = {0, 1, 2, 3};
    const auto saved = legacy->serialize();
    AIVERSE_TEST_CHECK(!saved.empty() && saved == typed->serialize() && legacy->checksum() == typed->checksum());
    typed->step();
    AIVERSE_TEST_CHECK(typed->deserialize(saved) && typed->serialize() == saved);
    payload.arrays["extra"] = {};
    AIVERSE_TEST_CHECK(!typed->deserialize(legacy->serialize()) && typed->serialize() == saved);
    payload.arrays.erase("extra");
    payload.arrays["samples"].resize(11);
    AIVERSE_TEST_CHECK(!typed->deserialize(legacy->serialize()) && typed->serialize() == saved);
    std::puts("native_system: array compatibility, canonical projection and failed decoder isolation passed");
}

void portedScalar() {
    auto old = makeCounter([]() -> std::unique_ptr<g::NativeModule> { return g::NativeModule::bind<OldCounter>(); });
    auto typed = makeCounter(g::NativeSystem::ported<Counter>);
    AIVERSE_TEST_CHECK(!typed->world().resourceConst<g::NativeStore>());
    for (int i = 0; i < 4; ++i) {
        old->step();
        typed->step();
        AIVERSE_TEST_CHECK(typed->checksum() == old->checksum());
    }
    const auto bytes = old->serialize();
    AIVERSE_TEST_CHECK(!bytes.empty() && bytes == typed->serialize());
    typed->step();
    AIVERSE_TEST_CHECK(typed->deserialize(bytes));
    AIVERSE_TEST_CHECK(typed->world().resourceConst<Counter::State>()->ticks == 4);
    old->step();
    AIVERSE_TEST_CHECK(old->deserialize(typed->serialize()) && old->serialize() == bytes);
    auto reject = [&](auto corrupt) {
        auto& payload = old->world().resource<g::NativeStore>()->modules.at(0);
        const auto initial = payload;
        corrupt(payload);
        const auto bad = old->serialize();
        AIVERSE_TEST_CHECK(!bad.empty() && !typed->deserialize(bad));
        AIVERSE_TEST_CHECK(typed->serialize() == bytes);
        payload = initial;
    };
    reject([](auto& state) { state.values.erase("ticks"); });
    reject([](auto& state) { state.values["ticks"] = 11; });
    reject([](auto& state) { state.values["limit"] = 11; });
    reject([](auto& state) { state.values["unexpected"] = 1; });
    reject([](auto& state) { state.arrays["extra"] = {1}; });
    AIVERSE_TEST_CHECK(typed->accessViolations().empty());
    std::puts("native_system: mutable scalar v1 cross-load, identical bytes and five malformed payloads passed");
}

struct Ledger {
    int32_t ticks = 0, direct = 0, accepted = 0;
};
void io(Archive& ar, Ledger& ledger) { ar(ledger.ticks, ledger.direct, ledger.accepted); }

struct Accounting {
    using State = Ledger;
    static constexpr auto schema = "test.accounting";
    static constexpr uint32_t version = 1;
    static SystemAccess tickAccess() { return {}; }
    static SystemAccess commandAccess() { return {}; }
    static void setup(Simulation&, Ledger& value, const Json& config) {
        value.direct = int32_t(config.getInt("initial"));
    }
    static void tick(Simulation&, Ledger& value) { ++value.ticks; }
    static void command(Simulation&, Ledger& value, const Command& cmd) { value.direct += cmd.param; }
    static bool scriptCommand(Simulation&, Ledger& value, const g::ScriptCommandDef& def, const Command&) {
        if (def.id != "accept") return false;
        ++value.accepted;
        return true;
    }
    static bool validate(const World&, const Ledger& value, std::string& reason) {
        if (value.ticks >= 0) return true;
        reason = "negative tick count";
        return false;
    }
};

template<bool Writes = false>
struct Legacy {
    static SystemAccess tickAccess() {
        SystemAccess access;
        access.readResource<Ledger>();
        if constexpr (Writes) access.writeResource<Ledger>();
        return access;
    }
    static void setup(g::GameCore&, Simulation&, g::NativeState& value, const Json&) {
        value.values["seen"] = 0;
    }
    static void tick(g::GameCore&, Simulation& sim, g::NativeState& value) {
        value.values["seen"] = sim.world().resourceConst<Ledger>()->ticks;
    }
};
std::unique_ptr<g::NativeModule> legacy() { return g::NativeModule::bind<Legacy<>>(); }

std::unique_ptr<Simulation> match(bool cow, bool mixed, bool lua, uint32_t version = 1, bool zone = false) {
    auto rules = Json::parse(R"({"victory":{"mode":"survive","seconds":600},"movement":{"avoidance":"none"},
        "types":{"pawn":{"move":{"speed":1}}},"resources":{"gold":{"kind":"stock","start":17}},
        "commands":{"accept":{"native":"balance","cooldown":2,"cost":{"gold":3}},
                    "refuse":{"native":"balance","cooldown":2,"cost":{"gold":3}}}})");
    rules.set("nativeModules", Json::parse(mixed
        ? R"([{"id":"balance","command":32768,"config":{"initial":7}},{"id":"old"}])"
        : R"([{"id":"balance","command":32768,"config":{"initial":7}}])"));
    if (lua) {
        rules.set("scripts", Json::parse(R"(["scripts/test.lua"])"));
        rules.set("$scriptSources", Json::parse(R"lua({"scripts/test.lua":"function on_tick(t) state.tick=t end"})lua"));
    }
    std::vector<g::NativeDefinition> defs{{"balance", version, &g::NativeSystem::create<Accounting>}, {"old", 1, legacy}};
    auto sim = std::make_unique<Simulation>(SimConfig{}, std::make_unique<g::GameCore>(std::move(defs)));
    auto map = Json::parse(R"({"size":[8,8],"players":[{"team":1},{"team":2}],
        "entities":[{"type":"pawn","owner":1,"pos":[1,1]},{"type":"pawn","owner":2,"pos":[6,6]}]})");
    if (zone) map.set("areas", Json::parse(R"({"Start area":[1,1,6,6]})"));
    sim->setup(rules, map);
    sim->world().enableCowSnapshots(cow);
    sim->setAccessAudit(true);
    return sim;
}

const Ledger& ledger(const Simulation& sim) { return *sim.world().resourceConst<Ledger>(); }
void exercise(bool cow, bool mixed, bool lua, bool zone) {
    auto s = match(cow, mixed, lua, 1, zone);
    auto& host = s->module().as<g::GameCore>();
    const World& world = s->world();
    AIVERSE_TEST_CHECK(bool(world.resourceConst<g::NativeStore>()) == mixed);
    AIVERSE_TEST_CHECK(ledger(*s).direct == 7 && s->commandAccess()->mayWriteResource(accessId<Ledger>()));
    unsigned ticks = 0;
    for (size_t i = 0; i < s->systemCount(); ++i) if (s->systemName(i) == "native.balance") {
        ++ticks;
        AIVERSE_TEST_CHECK(s->systemAccess(i).mayWriteResource(accessId<Ledger>()));
        AIVERSE_TEST_CHECK(!s->systemAccess(i).mayWriteResource(accessId<g::NativeStore>()));
    }
    AIVERSE_TEST_CHECK(ticks == 1);
    const auto initial = s->serialize();
    AIVERSE_TEST_CHECK(initial.size() > 8 && (zone ? uint8_t(initial[4]) == 20 : uint8_t(initial[4]) < 19));
    const auto accept = host.scripts()->findCommand("accept");
    const auto refuse = host.scripts()->findCommand("refuse");
    AIVERSE_TEST_CHECK(accept >= 0 && refuse >= 0 && accept != refuse);
    auto inject = [&](uint32_t seq, uint8_t player, uint16_t type, int param) {
        Command c;
        c.tick = 1; c.player = player; c.seq = seq; c.type = type; c.param = param;
        s->inject(c);
    };
    inject(1, 1, 32768, 6);
    inject(2, 1, g::kCmdScript, refuse);
    inject(3, 1, g::kCmdScript, accept);
    inject(4, 1, g::kCmdScript, accept);
    s->step();
    AIVERSE_TEST_CHECK(s->player(1)->alive);
    s->step();
    AIVERSE_TEST_CHECK(ledger(*s).ticks == 2);
    AIVERSE_TEST_CHECK(ledger(*s).direct == 13);
    AIVERSE_TEST_CHECK(ledger(*s).accepted == 1);
    if (mixed) AIVERSE_TEST_CHECK(world.resourceConst<g::NativeStore>()->modules.at(1).values.at("seen") == 2);
    AIVERSE_TEST_CHECK(world.countExisting<g::ScriptCooldowns>() == 2);
    AIVERSE_TEST_CHECK(host.scripts()->commandCooldown(*s, 1, accept) > Real{});
    AIVERSE_TEST_CHECK(host.scripts()->commandCooldown(*s, 2, accept) == Real{});
    AIVERSE_TEST_CHECK(host.scripts()->commandCooldown(*s, 1, refuse) == Real{});
    AIVERSE_TEST_CHECK(g::sideEconomy(world, 1).stock.at(0) == Real::fromInt(14));
    const auto hash = s->checksum();
    auto& ready = s->world().get<g::ScriptCooldowns>(s->playerEntity(1)).ready[accept];
    ++ready;
    AIVERSE_TEST_CHECK(hash != s->checksum());
    --ready;
    const auto bytes = s->serialize();
    AIVERSE_TEST_CHECK(bytes.size() > 8 && (zone ? uint8_t(bytes[4]) == 20 : (uint8_t(bytes[4]) == 19) == !lua));
    std::string reason;
    auto loaded = match(cow, mixed, lua, 1, zone);
    AIVERSE_TEST_CHECK(loaded->deserialize(bytes, &reason));
    AIVERSE_TEST_CHECK(loaded->checksum() == hash && loaded->serialize() == bytes);
    AIVERSE_TEST_CHECK(loaded->world().countExisting<g::ScriptCooldowns>() == 2);
    auto incompatible = match(cow, mixed, lua, 2, zone);
    AIVERSE_TEST_CHECK(!incompatible->deserialize(bytes, &reason));
    const auto before = loaded->serialize();
    auto corrupt = bytes;
    corrupt.back() ^= 1;
    AIVERSE_TEST_CHECK(!loaded->deserialize(corrupt, &reason) && loaded->serialize() == before);
    s->world().resource<Ledger>()->ticks = -1;
    const auto invalid = s->serialize();
    AIVERSE_TEST_CHECK(!invalid.empty() && !loaded->deserialize(invalid, &reason));
    AIVERSE_TEST_CHECK(reason.find("negative tick count") != std::string::npos && loaded->serialize() == before);
    s->world().resource<Ledger>()->ticks = 2;
    SimSnapshot snap;
    s->saveState(snap);
    std::vector<uint64_t> expected;
    for (int i = 0; i < 10; ++i) {
        s->step();
        expected.push_back(s->checksum());
    }
    s->loadState(snap);
    AIVERSE_TEST_CHECK(s->checksum() == hash);
    for (auto next : expected) {
        s->step();
        loaded->step();
        AIVERSE_TEST_CHECK(s->checksum() == next && loaded->checksum() == next);
    }
    AIVERSE_TEST_CHECK(s->serialize() == loaded->serialize());
    AIVERSE_TEST_CHECK(s->accessViolations().empty() && loaded->accessViolations().empty());
    AIVERSE_TEST_CHECK(s->deserialize(initial, &reason));
    AIVERSE_TEST_CHECK(world.countExisting<g::ScriptCooldowns>() == 0 && s->serialize() == initial);
    AIVERSE_TEST_CHECK(!g::makeLuaTwin(g::NativeSystem::create<Accounting>(), "balance", "function tick(s) end", &reason));
    AIVERSE_TEST_CHECK(reason.find("typed ECS") != std::string::npos);
    if (mixed) {
        const auto before = s->checksum();
        const std::string hash(64, 'b');
        AIVERSE_TEST_CHECK(!host.native().offerCode("old", hash, g::NativeModule::bind<Legacy<true>>(), &reason));
        AIVERSE_TEST_CHECK(reason.find("tick access") != std::string::npos);
        AIVERSE_TEST_CHECK(host.native().offerCode("old", hash, legacy(), &reason));
        AIVERSE_TEST_CHECK(host.native().activeCode("old") == "static" && s->checksum() == before);
    }
    AIVERSE_TEST_CHECK(!host.native().offerCode("balance", std::string(64, 'a'), legacy(), &reason));
}
} // namespace

int main() {
    legacySave();
    incomeCompatibility();
    portedScalar();
    encodedArray();
    for (bool cow : {false, true})
        for (bool mixed : {false, true})
            for (bool lua : {false, true})
                for (bool zone : {false, true}) exercise(cow, mixed, lua, zone);
    std::puts("native_system: typed and mixed modules, direct and rules commands, v19, v20 and Lua saves, validator, deep/COW rewind passed");
}
