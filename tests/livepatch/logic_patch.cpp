// LivePatch Stage 33: live data reload as recorded player-0 chunk commands (engine/sim/LiveData.h,
// engine/livepatch/LogicPatch.h, engine/game/LiveRules.h). CPU only. Covers: chunk wire form (multi-chunk, replay
// byte form, tampering, interleaving), owner registration, immediate install at the paused boundary, refusals
// (hosted, busy tick, no command log, unknown target, owner refusal leaves state unchanged), exact rollback through
// loadState and the LivePatch Session, replay of the recorded stream and save-state load reproducing the
// post-reload checksum, and the real GameCore "rules" tuning owner on a template game.
#include "engine/livepatch/LogicPatch.h"
#include "engine/game/GameCore.h"
#include "engine/game/LiveRules.h"
#include "engine/data/JsonCompose.h"
#include <cstdlib>
#include <iostream>
#include <string>

using namespace aiverse;
using namespace aiverse::livepatch;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::cerr << "FAIL: " << what << '\n'; ++failures; }
}

struct Acc { Real value{}; };

// Toy module: one owner "toy.gain" (state: decimal gain that a system multiplies in every tick) and one owner
// "toy.blob" (state: any bytes; install keeps their length, used by the system) to exercise multi-chunk payloads.
class ToyModule final {
public:
    Real gain = Real::fromInt(1);
    std::size_t blob = 0;
    int liveInstalls = 0, restoreInstalls = 0, leaked = 0;
    std::string name() const { return "toy"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        const Entity e = sim.world().create();
        sim.world().add<Acc>(e, Acc{});
        sim.addSystem("toy.acc", [this](Simulation& s) {
            s.world().each<Acc>([&](Entity, Acc& a) {
                a.value = a.value + gain + Real::fromInt(int64_t(blob % 7)) + Real::fromInt(int64_t(s.rng().next() % 3));
            });
        });
        LiveDataOwner g;
        g.target = "toy.gain";
        g.title = "Gain";
        g.maxBytes = 64;
        g.save = [this](const Simulation&) { return std::to_string(q16(gain)); };
        g.fold = [](const Simulation&, const std::string&, std::string_view p, std::string& next, std::string* why) {
            try {
                const Json j = Json::parse(std::string(p));
                if (!j.isNumber() || j.fx() <= Real{}) { if (why) *why = "gain > 0"; return false; }
                next = std::to_string(q16(j.fx()));
                return true;
            } catch (...) { if (why) *why = "json"; return false; }
        };
        g.install = [this](Simulation&, const std::string& state, bool live) {
            gain = fromQ16(std::stoll(state));
            (live ? liveInstalls : restoreInstalls)++;
            return true;
        };
        check(sim.registerLiveData(g), "register toy.gain");
        check(!sim.registerLiveData(g), "duplicate target refused");
        LiveDataOwner bad = g;
        bad.target = "bad target";
        check(!sim.registerLiveData(bad), "invalid target refused");
        LiveDataOwner b;
        b.target = "toy.blob";
        b.maxBytes = 200000;
        b.save = [this](const Simulation&) { return std::string(blob, 'x'); };
        b.fold = [](const Simulation&, const std::string&, std::string_view p, std::string& next, std::string*) {
            next = std::string(p.size(), 'x');
            return true;
        };
        b.install = [this](Simulation&, const std::string& state, bool) { blob = state.size(); return true; };
        check(sim.registerLiveData(b), "register toy.blob");
    }
    void applyCommand(Simulation&, const Command& c) { if (c.type == kLiveEditCommand) ++leaked; }
    int result(Simulation&) { return 0; }
    void hashState(Simulation& sim, Hasher& h) {
        sim.world().each<Acc>([&](Entity e, Acc& a) { h.u32(e.index); h.fx(a.value); });
    }
    bool serializeState(Simulation& sim, Archive& a) {
        std::vector<int64_t> values;
        if (a.writing()) sim.world().each<Acc>([&](Entity, Acc& x) { values.push_back(q16(x.value)); });
        a(values);
        if (!a.writing()) {
            std::size_t i = 0;
            sim.world().each<Acc>([&](Entity, Acc& x) { if (i < values.size()) x.value = fromQ16(values[i++]); });
        }
        return true;
    }
};

std::unique_ptr<Simulation> toy(bool record = true) {
    auto sim = std::make_unique<Simulation>(SimConfig{7, 20, 0, record}, std::make_unique<ToyModule>());
    Json map = Json::object();
    Json players = Json::array();
    players.push(Json::object());
    map.set("players", std::move(players));
    sim->setup(Json::object(), map);
    return sim;
}
ToyModule& mod(Simulation& s) { return s.module().as<ToyModule>(); }
std::vector<uint8_t> bytes(std::string_view s) { return {s.begin(), s.end()}; }
struct Allow final : Verifier {
    bool verify(const Envelope&, std::span<const uint8_t>) noexcept override { return true; }
};

void wireTests() {
    std::string big(70000, '\0');
    for (std::size_t i = 0; i < big.size(); ++i) big[i] = char(i * 131 % 251);
    const auto cmds = encodeLiveData("toy.blob", big);
    check(cmds.size() == 3, "70000 bytes -> 3 chunks");
    LiveDataAssembler a;
    std::optional<LiveDataAssembler::Done> done;
    for (const auto& c : cmds) {
        ByteWriter w;
        writeCommand(w, c);
        ByteReader r(w.buf.data(), w.buf.size());
        const Command back = readCommand(r);
        check(r.ok() && back == c && back.args.size() <= 4096, "chunk survives the replay byte form");
        check(isLiveDataCommand(back), "chunk recognised");
        LiveEdit e;
        check(!decodeLiveEdit(back, e), "chunk is not an object edit");
        done = a.feed(back);
    }
    check(done && done->target == "toy.blob" && done->payload == big, "reassembled payload");
    auto tampered = cmds;
    tampered[1].args.back() ^= 0x0100;
    LiveDataAssembler t;
    std::optional<LiveDataAssembler::Done> d2;
    for (const auto& c : tampered) d2 = t.feed(c);
    check(!d2, "tampered chunk refused (hash)");
    LiveDataAssembler o;
    check(!o.feed(cmds[1]) && !o.feed(cmds[2]), "chunks without the first refused");
    check(encodeLiveData("toy.blob", "").empty() && encodeLiveData("bad name", "x").empty() &&
          encodeLiveData("t", std::string(kLiveDataMaxBytes + 1, 'a')).empty(), "encode bounds");
}

void toyTests() {
    auto c = toy();
    for (int i = 0; i < 5; ++i) c->step();
    const uint64_t h0 = c->checksum();
    const std::size_t e0 = c->executedCommands().size();
    std::string why;
    check(c->checkLiveData("toy.gain", "3") && !c->checkLiveData("toy.gain", "-1", &why) && !why.empty(),
          "pure check");
    check(!c->checkLiveData("nope", "1"), "unknown target");
    check(c->applyLiveData("toy.gain", "0") == LiveEditResult::Refused && c->checksum() == h0 &&
          c->executedCommands().size() == e0 && !c->liveDataChanged("toy.gain"), "owner refusal unchanged");
    check(c->applyLiveData("nope", "1") == LiveEditResult::UnknownField, "unknown target refused");
    SimSnapshot before;
    c->saveState(before);
    check(c->applyLiveData("toy.gain", "2.5") == LiveEditResult::Ok, "reload applies");
    check(mod(*c).gain == Real::fromRatio(5, 2) && mod(*c).liveInstalls == 1, "installed live");
    check(c->checksum() != h0 && c->liveDataChanged("toy.gain"), "reload changes the checksum");
    check(c->executedCommands().size() == e0 + 1 && c->executedCommands().back().tick == c->tick() &&
          c->executedCommands().back().player == 0, "recorded at the current tick as player 0");
    c->loadState(before);
    check(c->checksum() == h0 && mod(*c).gain == Real::fromInt(1) && !c->liveDataChanged("toy.gain") &&
          mod(*c).restoreInstalls == 1, "loadState restores the owner");

    // Busy tick and hosted sessions refuse.
    {
        auto busy = toy();
        Command p; p.player = 0; p.type = 1; p.tick = busy->tick();   // a player-0 command pending at its own tick
        busy->inject(p);
        check(busy->applyLiveData("toy.gain", "2") == LiveEditResult::Busy, "busy tick refused");
        auto nolog = toy(false);
        check(nolog->applyLiveData("toy.gain", "2") == LiveEditResult::NotReady, "no command log refused");
    }

    // Session: preview -> exact rollback -> accept; then replay and save-state load reproduce the hash.
    ToyModule& m = mod(*c);
    bool editable = true;
    std::vector<std::pair<uint64_t, std::string>> changes;
    LogicPatchAdapter adapter({c.get(), [&] { return editable; },
                               [&](uint64_t, uint64_t, const std::string& t) { changes.emplace_back(c->tick(), t); }});
    const Scope scope{std::string(40, 'a'), std::string(64, 'b'), std::string(32, 'c'), 1};
    Session session;
    Barrier barrier{scope, c->tick(), true, true, true};
    check(session.open(barrier) == Result::Ok, "open");
    Allow allow;
    Envelope env{scope, std::string(32, '1'), std::string(64, '2'), 0, c->tick(), Kind::Logic, "toy.gain"};
    check(adapter.supports(Kind::Logic, "toy.gain") && !adapter.supports(Kind::Logic, "nope") &&
          !adapter.supports(Kind::Object, "toy.gain"), "supports registered targets only");
    const auto bad = bytes("-2");
    check(session.stage(barrier, env, bad, allow, adapter) == Result::PrepareFailed, "invalid payload refused at staging");
    const auto payload = bytes("4");
    env.patchId = std::string(32, '6');
    check(session.stage(barrier, env, payload, allow, adapter) == Result::Ok, "stage");
    check(c->checksum() == h0, "staging does not mutate");
    check(session.preview(barrier, env.patchId) == Result::Ok && m.gain == Real::fromInt(4), "preview installs");
    check(adapter.last() && adapter.last()->expectedChecksum() == c->checksum(), "expected checksum");
    check(session.rollback(barrier, env.patchId) == Result::Ok, "rollback");
    check(c->checksum() == h0 && m.gain == Real::fromInt(1) && c->executedCommands().size() == e0, "rollback exact");
    Envelope env2 = env; env2.patchId = std::string(32, '3'); env2.baseRevision = session.revision();
    check(session.stage(barrier, env2, payload, allow, adapter) == Result::Ok &&
          session.preview(barrier, env2.patchId) == Result::Ok && session.accept(barrier, env2.patchId) == Result::Ok,
          "accept");
    check(changes.size() == 3 && changes.back().second == "toy.gain", "host told about every change");
    // A multi-chunk reload at a later tick.
    for (int i = 0; i < 3; ++i) c->step();
    check(c->applyLiveData("toy.blob", std::string(70003, 'q')) == LiveEditResult::Ok && m.blob == 70003,
          "multi-chunk reload");
    for (int i = 0; i < 6; ++i) c->step();

    auto d = toy();
    for (const auto& cmd : c->executedCommands()) d->inject(cmd);
    while (d->tick() < c->tick()) d->step();
    check(d->checksum() == c->checksum() && mod(*d).gain == Real::fromInt(4) && mod(*d).blob == 70003,
          "replay of the command stream reproduces the reloads");
    check(mod(*d).leaked == 0, "reload never reaches the module");

    const std::string saved = c->serialize();
    auto loaded = toy();
    std::string err;
    check(!saved.empty() && loaded->deserialize(saved, &err) && loaded->checksum() == c->checksum() &&
          mod(*loaded).gain == Real::fromInt(4) && mod(*loaded).blob == 70003, "save state reinstalls the reloads");
    check(mod(*loaded).liveInstalls == 0, "save load installs without migration");
    for (int i = 0; i < 4; ++i) { loaded->step(); c->step(); }
    check(loaded->checksum() == c->checksum(), "loaded game continues identically");

    // Setting the base value back is the base again (no checksum term).
    auto r = toy();
    for (int i = 0; i < 2; ++i) r->step();
    const uint64_t rh = r->checksum();
    check(r->applyLiveData("toy.gain", "2") == LiveEditResult::Ok && r->applyLiveData("toy.gain", "1") == LiveEditResult::Ok &&
          !r->liveDataChanged("toy.gain") && r->checksum() == rh, "back to base");

    editable = false;
    Envelope env3 = env; env3.patchId = std::string(32, '5'); env3.baseRevision = session.revision();
    check(session.stage(barrier, env3, payload, allow, adapter) == Result::PrepareFailed, "non-editable host refuses");
}

void gameCoreTests() {
    const std::string base = std::string(AIVERSE_TEMPLATES_DIR) + "/mushrooms/";
    Json rules, map;
    try {
        rules = readComposedJson(base + "rules.json", fileReader());
        map = Json::parseFile(base + "maps/duel.json");
    } catch (const std::exception& ex) {
        std::cerr << "FAIL: template game not available: " << ex.what() << '\n';
        ++failures;
        return;
    }
    auto make = [&] {
        auto sim = std::make_unique<Simulation>(SimConfig{91, 20, 0, true}, std::make_unique<game::GameCore>());
        sim->setup(rules, map);
        return sim;
    };
    auto a = make();
    auto b = make();
    for (int i = 0; i < 10; ++i) { a->step(); b->step(); }
    auto& core = a->module().as<game::GameCore>();
    check(a->liveDataOwner("rules") != nullptr, "GameCore registers the rules owner");
    const int unit = core.rules().findType("mushroom");
    int shooter = -1, structure = -1;
    for (std::size_t i = 0; i < core.rules().types.size(); ++i) {
        if (shooter < 0 && !core.rules().types[i].weapons.empty()) shooter = int(i);
        if (structure < 0 && core.rules().types[i].structure) structure = int(i);
    }
    check(unit >= 0 && shooter >= 0, "template has a mobile type and a shooter");
    if (unit < 0 || shooter < 0) return;
    const std::string shooterId = core.rules().types[size_t(shooter)].id;
    const Json schema = game::rulesTuningSchema(core.rules());
    check(schema["types"].size() == core.rules().types.size(), "tuning schema lists every type");

    const uint64_t h0 = a->checksum();
    std::string why;
    auto refuse = [&](const std::string& p, const char* what) {
        why.clear();
        check(!a->checkLiveData("rules", p, &why) && !why.empty(), what);
        check(a->applyLiveData("rules", p) == LiveEditResult::Refused, what);
    };
    refuse(R"({"set":[{"type":"mushroom","field":"name","value":1}]})", "non-tunable field refused");
    refuse(R"({"set":[{"type":"nope","field":"sight","value":1}]})", "unknown type refused");
    refuse(R"({"set":[{"type":"mushroom","field":"health.max","value":0}]})", "zero max hp refused");
    refuse(R"({"set":[{"type":"mushroom","field":"weapons.0.damage","value":1}]})", "missing weapon refused");
    if (structure >= 0)
        refuse(R"({"set":[{"type":")" + core.rules().types[size_t(structure)].id + R"(","field":"move.speed","value":3}]})",
               "immobile type refused");
    refuse(R"({"ops":[]})", "payload shape refused");
    check(a->checksum() == h0 && !a->liveDataChanged("rules"), "refusals unchanged");

    const auto& types = core.rules().types;
    const game::UnitType* typesBefore = types.data();
    const std::string tune = R"({"set":[{"type":"mushroom","field":"move.speed","value":3.5},)"
                             R"({"type":"mushroom","field":"sight","value":5},)"
                             R"({"type":")" + shooterId + R"(","field":"weapons.0.damage","value":3}]})";
    SimSnapshot snap;
    a->saveState(snap);
    check(a->applyLiveData("rules", tune, &why) == LiveEditResult::Ok, "rules tuning applies");
    if (!why.empty()) std::cerr << "  owner: " << why << '\n';
    check(types[size_t(unit)].speed == Real::fromRatio(7, 2) && types[size_t(unit)].sight == Real::fromInt(5) &&
          types[size_t(shooter)].weapons[0].damage == Real::fromInt(3), "tuned values live");
    check(types.data() == typesBefore, "rules are updated in place");
    check(a->checksum() != h0 && a->liveDataChanged("rules"), "tuning is part of the checksum");
    a->loadState(snap);
    check(a->checksum() == h0 && types[size_t(unit)].sight != Real::fromInt(5), "loadState restores the rules");
    check(a->applyLiveData("rules", tune) == LiveEditResult::Ok, "rules tuning applies again");
    for (int i = 0; i < 15; ++i) a->step();
    for (const auto& cmd : a->executedCommands()) if (cmd.type == kLiveEditCommand) b->inject(cmd);
    for (int i = 0; i < 15; ++i) b->step();
    check(a->checksum() == b->checksum() &&
          b->module().as<game::GameCore>().rules().types[size_t(unit)].speed == Real::fromRatio(7, 2),
          "GameCore replay with a recorded rules reload matches");
    const std::string saved = a->serialize();
    auto loaded = make();
    std::string err;
    check(!saved.empty() && loaded->deserialize(saved, &err) && loaded->checksum() == a->checksum() &&
          loaded->module().as<game::GameCore>().rules().types[size_t(shooter)].weapons[0].damage ==
              Real::fromInt(3),
          "save state with a rules reload loads with the tuned rules");
    if (!err.empty()) std::cerr << "  load: " << err << '\n';
}
} // namespace

int main() {
    wireTests();
    toyTests();
    gameCoreTests();
    if (failures) { std::cerr << failures << " logic patch check(s) failed\n"; return 1; }
    std::cout << "livepatch_logic: ok\n";
    return 0;
}
