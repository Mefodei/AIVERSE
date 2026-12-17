// LivePatch Stage 41: add / set / remove any registered persistent ECS component of one entity at the paused
// barrier (engine/sim/PersistentEcs.h, engine/sim/LiveEdit.h ops 5..7, engine/livepatch/ObjectPatch.h).
// CPU only. Covers: wire round trip and canonical decoding, slot read model (widths, Fixed raw, containers),
// add with default / slots / hex, partial slot edits, shape change through hex, refusals (present/absent, unknown
// schema, non-canonical value, slot range, load validator, stale entity) with the World unchanged, exact
// rollback through the LivePatch Session, replay of the recorded commands and save/load round trip.
#include "engine/livepatch/ObjectPatch.h"
#include <iostream>
#include <string>

using namespace aiverse;
using namespace aiverse::livepatch;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::cerr << "FAIL: " << what << '\n'; ++failures; }
}

struct Glow {
    bool on = true;
    Real power{Real::fromInt(1)};
    uint16_t hue = 30;
    std::vector<int32_t> marks;
    friend void io(Archive& a, Glow& g) { using aiverse::io; io(a, g.on); io(a, g.power); io(a, g.hue); io(a, g.marks); }
};
struct Drift {
    Real v{};
    friend void io(Archive& a, Drift& d) { using aiverse::io; io(a, d.v); }
};

// Module knows nothing of live edits: it only registers the persistent component and a validator, and reads Glow
// every tick so that an added component changes the simulation from then on.
class GlowModule final {
public:
    std::string name() const { return "glow"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        World& w = sim.world();
        for (int i = 0; i < 3; ++i) {
            const Entity e = w.create();
            w.add<Drift>(e, Drift{});
            if (i == 0) w.add<Glow>(e, Glow{});
        }
        sim.registerPersistentComponent<Glow>("test.glow", 1);
        sim.registerPersistentComponent<Drift>("test.drift", 1);
        sim.addPersistentLoadValidator("glow.power", [](const World& world, std::string& why) {
            bool ok = true;
            world.eachExistingConst<Glow>([&](Entity, const Glow& g) { if (g.power > Real::fromInt(100)) ok = false; });
            if (!ok) why = "power above 100";
            return ok;
        });
        sim.addSystem("glow.drift", [](Simulation& s) {
            s.world().each<Drift>([&](Entity e, Drift& d) {
                const Glow* g = s.world().tryGetConst<Glow>(e);
                d.v = d.v + (g && g->on ? g->power : Real::fromRatio(1, 8));
            });
        });
    }
    void applyCommand(Simulation&, const Command& c) { if (c.type == kLiveEditCommand) ++leaked; }
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    int leaked = 0;
};
}

namespace {
std::unique_ptr<Simulation> glow() {
    auto sim = std::make_unique<Simulation>(SimConfig{11, 20, 0, true}, std::make_unique<GlowModule>());
    sim->setup(Json::object(), Json::parse(R"({"players":[{"name":"a"}]})"));
    return sim;
}
std::vector<uint8_t> bytes(const std::string& s) { return {s.begin(), s.end()}; }
struct Allow final : Verifier {
    bool verify(const Envelope&, std::span<const uint8_t>) noexcept override { return true; }
};

void wireTests() {
    LiveEdit e;
    e.op = LiveEditOp::SetComponent; e.entity = {2, 1}; e.component = "test.glow"; e.bytes = std::string("\x01\x02\x03", 3);
    const Command c = encodeLiveEdit(e);
    LiveEdit d;
    check(c.type == kLiveEditCommand && decodeLiveEdit(c, d) && d == e, "set-component round trip");
    ByteWriter w; writeCommand(w, c);
    ByteReader r(w.buf.data(), w.buf.size());
    const Command back = readCommand(r);
    check(r.ok() && back == c && decodeLiveEdit(back, d) && d == e, "set-component replay wire");
    Command bad = c; bad.args.back() |= int64_t(1) << 40;
    check(!decodeLiveEdit(bad, d), "non-canonical value padding refused");
    bad = c; bad.args.push_back(0);
    check(!decodeLiveEdit(bad, d), "trailing words refused");
    bad = c; bad.target = kNullEntity;
    check(!decodeLiveEdit(bad, d), "component op needs an entity");
    LiveEdit rm; rm.op = LiveEditOp::RemoveComponent; rm.entity = {2, 1}; rm.component = "test.glow";
    check(decodeLiveEdit(encodeLiveEdit(rm), d) && d == rm, "remove-component round trip");
    LiveEdit rmBytes = rm; rmBytes.bytes = "x";
    check(encodeLiveEdit(rmBytes).type == 0, "remove-component carries no value");
    LiveEdit add; add.op = LiveEditOp::AddComponent; add.entity = {0, 0}; add.component = "test.glow";
    check(decodeLiveEdit(encodeLiveEdit(add), d) && d == add, "add default round trip");
    LiveEdit big = add; big.bytes.assign(kLiveEditMaxComponentBytes + 1, 'a');
    check(encodeLiveEdit(big).type == 0, "value cap");
    LiveEdit oldSet; oldSet.op = LiveEditOp::SetField; oldSet.entity = {1, 0}; oldSet.component = "A"; oldSet.field = "b";
    oldSet.value = {1}; oldSet.bytes = "x";
    check(encodeLiveEdit(oldSet).type == 0, "field ops carry no bytes");
}

void slotTests() {
    auto s = glow();
    const Entity lit{1, 0}, plain{2, 0};   // entity 0 is the player seat (ECS-only E1.1)
    const Json values = objectComponentValues(*s, lit);
    const Json& g = values["test.glow"];
    // on (1) + power (8) + hue (2) + marks count (4) = 4 slots.
    check(g["widths"].size() == 4 && g["widths"][0].integer() == 1 && g["widths"][1].integer() == 8 &&
          g["widths"][2].integer() == 2 && g["widths"][3].integer() == 4, "slot widths");
    check(g["slots"][1].integer() == int64_t(Real::fromInt(1).bits()) && g["slots"][2].integer() == 30, "slot values (Fixed raw)");
    check(objectComponentValues(*s, plain)["test.glow"].isNull(), "absent component not listed");
    const Json schema = objectPatchSchema(*s);
    bool listed = false;
    for (const auto& id : schema["components"].items()) listed = listed || id.str() == "test.glow";
    check(listed, "schema lists addable components");

    std::string why;
    auto parsed = parseObjectPatch(*s, entityAddress(lit), bytes(R"({"ops":[{"op":"set-component","component":"test.glow","slots":{"2":200}}]})"), &why);
    check(parsed && parsed->size() == 1 && (*parsed)[0].op == LiveEditOp::SetComponent, "partial slots parse");
    check(!parseObjectPatch(*s, entityAddress(lit), bytes(R"({"ops":[{"op":"set-component","component":"test.glow","slots":{"2":70000}}]})"), &why),
          "slot range");
    check(!parseObjectPatch(*s, entityAddress(lit), bytes(R"({"ops":[{"op":"set-component","component":"test.glow","slots":{"9":1}}]})"), &why),
          "slot index");
    check(!parseObjectPatch(*s, entityAddress(lit), bytes(R"({"ops":[{"op":"set-component","component":"test.glow","slots":{"2":1.5}}]})"), &why),
          "slot decimals refused");
    check(!parseObjectPatch(*s, entityAddress(lit), bytes(R"({"ops":[{"op":"add-component","component":"test.glow"}]})"), &why),
          "add refused when present");
    check(!parseObjectPatch(*s, entityAddress(plain), bytes(R"({"ops":[{"op":"remove-component","component":"test.glow"}]})"), &why),
          "remove refused when absent");
    check(!parseObjectPatch(*s, entityAddress(plain), bytes(R"({"ops":[{"op":"add-component","component":"test.nope"}]})"), &why) &&
          why == "unknown persistent component", "unknown schema");
    check(!parseObjectPatch(*s, "world", bytes(R"({"ops":[{"op":"add-component","component":"test.glow"}]})"), &why),
          "component ops need an entity target");

    // Direct application: refusals leave the World and the command log unchanged.
    const uint64_t h0 = s->checksum();
    const size_t n0 = s->executedCommands().size();
    LiveEdit e; e.op = LiveEditOp::SetComponent; e.entity = lit; e.component = "test.glow";
    PersistentEcsRegistry::ComponentValue v;
    s->persistentEcs().componentValue(s->world(), "test.glow", lit, v);
    e.bytes = v.bytes; e.bytes[0] = 2;   // bool 2 decodes as true and re-encodes as 1
    check(s->applyLiveEdit(e) == LiveEditResult::Refused && s->liveEditWhy().find("canonical") != std::string::npos,
          "non-canonical value refused");
    e.bytes = v.bytes; e.bytes.pop_back();
    check(s->applyLiveEdit(e) == LiveEditResult::Refused, "truncated value refused");
    std::string hot;
    check(packComponentSlots(v.widths, std::vector<int64_t>{1, int64_t(Real::fromInt(500).bits()), 30, 0}, hot), "pack slots");
    e.bytes = hot;
    check(s->applyLiveEdit(e) == LiveEditResult::Refused && s->liveEditWhy().find("power above 100") != std::string::npos,
          "load validator refuses");
    LiveEdit stale = e; stale.entity = {1, 7};
    check(s->applyLiveEdit(stale) == LiveEditResult::StaleEntity, "stale entity");
    check(s->checksum() == h0 && s->executedCommands().size() == n0, "refusals unchanged");

    // Shape change through hex: marks gets two entries.
    std::string grown = v.bytes.substr(0, v.bytes.size() - 4);
    for (uint8_t b : {2, 0, 0, 0, 7, 0, 0, 0, 0xf9, 0xff, 0xff, 0xff}) grown.push_back(char(b));
    const std::string hexOp = R"({"ops":[{"op":"set-component","component":"test.glow","hex":")" + componentHex(grown) + R"("}]})";
    parsed = parseObjectPatch(*s, entityAddress(lit), bytes(hexOp), &why);
    check(parsed.has_value(), "hex parses");
    check(parsed && s->applyLiveEdit((*parsed)[0]) == LiveEditResult::Ok, "hex applies");
    const Glow* after = s->world().tryGetConst<Glow>(lit);
    check(after && after->marks.size() == 2 && after->marks[0] == 7 && after->marks[1] == -7, "container grew");
    check(objectComponentValues(*s, lit)["test.glow"]["slots"].size() == 6, "slot list follows the new shape");
}

void sessionTests() {
    auto c = glow();
    for (int i = 0; i < 4; ++i) c->step();
    const Entity lit{1, 0}, plain{2, 0}, other{3, 0};   // entity 0 is the player seat
    ObjectPatchAdapter adapter({c.get(), [] { return true; }});
    const Scope scope{std::string(40, 'a'), std::string(64, 'b'), std::string(32, 'c'), 3};
    Barrier barrier{scope, c->tick(), true, true, true};
    Session session;
    check(session.open(barrier) == Result::Ok, "session open");
    Allow allow;
    // Slot values of a Real field are its bits(): Q16 raw in the deterministic mode, the double's bits in float.
    const auto slot = [](int v) { return std::to_string(int64_t(Real::fromInt(v).bits())); };
    const auto addPayload = bytes(R"({"ops":[{"op":"add-component","component":"test.glow","value":[1,)" + slot(5) + R"(,90,0]}]})");
    Envelope env{scope, std::string(32, '1'), std::string(64, '2'), 0, c->tick(), Kind::Object, entityAddress(plain)};
    const uint64_t before = c->checksum();
    const size_t execBefore = c->executedCommands().size();
    check(session.stage(barrier, env, addPayload, allow, adapter) == Result::Ok, "stage add");
    check(session.preview(barrier, env.patchId) == Result::Ok, "preview add");
    const Glow* added = c->world().tryGetConst<Glow>(plain);
    check(added && added->power == Real::fromInt(5) && added->hue == 90, "component added with slot values");
    check(c->checksum() != before && c->executedCommands().size() == execBefore + 1, "add recorded, hash changed");
    check(session.rollback(barrier, env.patchId) == Result::Ok, "rollback add");
    check(!c->world().has<Glow>(plain) && c->checksum() == before && c->executedCommands().size() == execBefore,
          "rollback exact");

    // One patch: add (default) on another entity is a separate patch; here set lit + remove-component.
    Envelope env2 = env; env2.patchId = std::string(32, '3'); env2.baseRevision = session.revision();
    env2.target = entityAddress(lit);
    const auto litPayload = bytes(R"({"ops":[{"op":"set-component","component":"test.glow","slots":{"1":)" + slot(2) + R"(}},)"
                                  R"({"op":"remove-component","component":"test.drift"}]})");
    check(session.stage(barrier, env2, litPayload, allow, adapter) == Result::Ok, "stage set+remove");
    check(session.preview(barrier, env2.patchId) == Result::Ok, "preview set+remove");
    check(c->world().get<Glow>(lit).power == Real::fromInt(2) && !c->world().has<Drift>(lit), "set and remove applied");
    check(session.accept(barrier, env2.patchId) == Result::Ok, "accept");
    Envelope env3 = env; env3.patchId = std::string(32, '4'); env3.baseRevision = session.revision();
    env3.target = entityAddress(other);
    check(session.stage(barrier, env3, bytes(R"({"ops":[{"op":"add-component","component":"test.glow"}]})"), allow, adapter) ==
              Result::Ok && session.preview(barrier, env3.patchId) == Result::Ok &&
              session.accept(barrier, env3.patchId) == Result::Ok, "add default accepted");
    check(c->world().has<Glow>(other) && c->world().get<Glow>(other).hue == 30, "default value installed");
    for (int i = 0; i < 6; ++i) c->step();

    // Replay: a fresh peer given only the recorded live edit commands reproduces the state.
    auto d = glow();
    for (const auto& cmd : c->executedCommands()) if (cmd.type == kLiveEditCommand) d->inject(cmd);
    for (int i = 0; i < 10; ++i) d->step();
    check(d->checksum() == c->checksum(), "replay reproduces the post-edit state");
    check(d->module().as<GlowModule>().leaked == 0, "edit never reaches the module");
    check(d->world().get<Drift>(plain).v == c->world().get<Drift>(plain).v, "replayed drift matches");

    // Save/load round trip keeps the edited components.
    SimSnapshot snap;
    c->saveState(snap);
    auto e = glow();
    e->loadState(snap);
    check(e->checksum() == c->checksum() && e->world().has<Glow>(other) && !e->world().has<Drift>(lit),
          "save/load keeps component edits");
}
} // namespace

int main() {
    wireTests();
    slotTests();
    sessionTests();
    if (failures) { std::cerr << failures << " failure(s)\n"; return 1; }
    std::cout << "livepatch component patch: ok\n";
    return 0;
}
