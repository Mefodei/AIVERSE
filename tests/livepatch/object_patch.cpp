// LivePatch Stage 31: object edits as a recorded player-0 system command (engine/sim/LiveEdit.h,
// engine/livepatch/ObjectPatch.h). CPU only. Covers: wire encoding, registration rules, immediate apply at the
// paused boundary, refusals (stale generation, unknown field, value bounds, hosted, busy tick, player commands,
// setup not complete), exact rollback through the LivePatch Session, replay of the recorded command stream
// reproducing the post-edit hash, save/load round trip, and the real GameCore writers on a template game.
#include "engine/livepatch/ObjectPatch.h"
#include "apps/studio-native/StudioMarkupObjectTransaction.h"
#include "engine/livepatch/StudioObjectAuthority.h"
#include "engine/game/GameCore.h"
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

struct Score { Real value{}; };

// Minimal deterministic module: entities with Transform + Score drift each tick; a field writer for Score.value
// and Transform.pos, spawn and remove handlers. Proves the simulation path knows no component.
class ToyModule final {
public:
    std::string name() const { return "toy"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        World& w = sim.world();
        for (int i = 0; i < 3; ++i) {
            const Entity e = w.create();
            w.add<Transform>(e, Transform{{Real::fromInt(i), {}, {}}, {}, {}});
            w.add<Score>(e, Score{Real::fromInt(10 * i)});
        }
        sim.addSystem("toy.drift", [](Simulation& s) {
            s.world().each<Transform, Score>([&](Entity, Transform& t, Score& sc) {
                t.pos.x = t.pos.x + Real::fromRatio(1, 4);
                sc.value = sc.value + t.pos.x + Real::fromInt(int64_t(s.rng().next() % 3));
            });
        });
        check(sim.registerLiveEditField({"Score", "value", "Score", LiveEditValue::Fixed,
            [](Simulation& s, Entity e, std::span<const int64_t> v) {
                auto* sc = s.world().tryGet<Score>(e);
                if (!sc || v[0] < 0) return false;
                sc->value = fromQ16(v[0]);
                return true;
            }}), "register Score.value");
        check(sim.registerLiveEditField({"Transform", "pos", "Position", LiveEditValue::Vec3,
            [](Simulation& s, Entity e, std::span<const int64_t> v) {
                auto* t = s.world().tryGet<Transform>(e);
                if (!t) return false;
                t->pos = {fromQ16(v[0]), fromQ16(v[1]), fromQ16(v[2])};
                t->prevPos = t->pos;
                return true;
            }}), "register Transform.pos");
        check(!sim.registerLiveEditField({"Score", "value", "dup", LiveEditValue::Fixed,
            [](Simulation&, Entity, std::span<const int64_t>) { return true; }}), "duplicate field refused");
        check(!sim.registerLiveEditField({"bad name", "x", "", LiveEditValue::Fixed,
            [](Simulation&, Entity, std::span<const int64_t>) { return true; }}), "invalid name refused");
        check(sim.registerLiveEditSpawn([](Simulation& s, const std::string& type, uint8_t, Vec3 p) {
            if (type != "crate") return kNullEntity;
            const Entity e = s.world().create();
            s.world().add<Transform>(e, Transform{p, p, {}});
            s.world().add<Score>(e, Score{});
            s.emit({7, 0, e});   // must be dropped: edits never emit events
            return e;
        }), "register spawn");
        check(sim.registerLiveEditRemove([](Simulation& s, Entity e) {
            if (!s.world().has<Score>(e)) return false;
            s.world().destroyLater(e);
            return true;
        }), "register remove");
    }
    void applyCommand(Simulation&, const Command& c) { if (c.type == kLiveEditCommand) ++leaked; }
    void hashState(Simulation& sim, Hasher& h) {
        sim.world().each<Transform, Score>([&](Entity e, Transform& t, Score& sc) {
            h.u32(e.index); h.u32(e.gen); h.v3(t.pos); h.fx(sc.value);
        });
    }
    int result(Simulation&) { return 0; }
    int leaked = 0;
};

std::unique_ptr<Simulation> toy() {
    auto sim = std::make_unique<Simulation>(SimConfig{7, 20, 0, true}, std::make_unique<ToyModule>());
    sim->setup(Json::object(), Json::parse(R"({"players":[{"name":"a"}]})"));
    return sim;
}

std::vector<uint8_t> bytes(const std::string& s) { return {s.begin(), s.end()}; }

struct Allow final : Verifier {
    bool verify(const Envelope&, std::span<const uint8_t>) noexcept override { return true; }
};

void wireTests() {
    LiveEdit e;
    e.op = LiveEditOp::SetField; e.entity = {3, 9}; e.component = "Transform"; e.field = "pos";
    e.value = {1, -2, kQ16One * 5};
    const Command c = encodeLiveEdit(e);
    check(c.type == kLiveEditCommand && c.player == 0, "encode type/player");
    LiveEdit d;
    check(decodeLiveEdit(c, d) && d == e, "decode round trip");
    ByteWriter w; writeCommand(w, c);
    ByteReader r(w.buf.data(), w.buf.size());
    const Command back = readCommand(r);
    check(r.ok() && back == c && decodeLiveEdit(back, d) && d == e, "replay wire round trip");
    Command bad = c; bad.player = 1;
    check(!decodeLiveEdit(bad, d), "player command refused");
    bad = c; bad.args.back() = 0; bad.args.push_back(1); bad.args.push_back(2);
    check(!decodeLiveEdit(bad, d), "oversized value refused");
    bad = c; bad.args[5] |= int64_t(1) << 40;   // "Transformpos" is 12 bytes: byte 13 of the names is padding
    LiveEdit garbled;
    check(!decodeLiveEdit(bad, garbled), "non-canonical name padding refused");
    bad = c; bad.args[4] ^= int64_t(1) << 1;    // flips a bit of 'T'
    check(decodeLiveEdit(bad, garbled) && garbled.component != e.component, "name words are bound");
    LiveEdit rm; rm.op = LiveEditOp::Remove; rm.entity = {2, 0};
    check(encodeLiveEdit(rm).type == kLiveEditCommand && decodeLiveEdit(encodeLiveEdit(rm), d) && d == rm, "remove round trip");
    LiveEdit rmNamed = rm; rmNamed.component = "Unit";
    check(encodeLiveEdit(rmNamed).type == 0, "remove carries no names");
    LiveEdit spawn; spawn.op = LiveEditOp::Spawn; spawn.component = "crate"; spawn.value = {1};
    spawn.point = {Real::fromInt(4), {}, Real::fromInt(2)};
    check(decodeLiveEdit(encodeLiveEdit(spawn), d) && d == spawn, "spawn round trip");
    LiveEdit noName = e; noName.component = "../x";
    check(encodeLiveEdit(noName).type == 0, "path-like name refused");
    check(parseEntityAddress("entity:12:3") == Entity{12, 3}, "address");
    check(!parseEntityAddress("entity:012:3") && !parseEntityAddress("entity:1") &&
          !parseEntityAddress("entity:4294967295:1") && !parseEntityAddress("entity:1:2:3"), "bad addresses");
}

void toyTests() {
    auto a = toy();
    auto b = toy();
    for (int i = 0; i < 5; ++i) { a->step(); b->step(); }
    check(a->checksum() == b->checksum(), "peers equal before edit");
    const Entity target{1, 0};
    check(a->world().alive(target), "toy entity alive");

    // Refusals leave everything unchanged.
    const uint64_t h0 = a->checksum();
    const size_t n0 = a->executedCommands().size();
    LiveEdit e; e.op = LiveEditOp::SetField; e.entity = target; e.component = "Score"; e.field = "value";
    e.value = {-1};
    check(a->applyLiveEdit(e) == LiveEditResult::Refused, "writer refusal");
    LiveEdit stale = e; stale.entity = {1, 5}; stale.value = {1};
    check(a->applyLiveEdit(stale) == LiveEditResult::StaleEntity, "stale generation");
    LiveEdit unknown = e; unknown.field = "nope"; unknown.value = {1};
    check(a->applyLiveEdit(unknown) == LiveEditResult::UnknownField, "unknown field");
    LiveEdit arity = e; arity.value = {1, 2};
    check(a->applyLiveEdit(arity) == LiveEditResult::Malformed, "arity");
    Command system; system.player = 0; system.type = 0x1234; system.tick = a->tick();
    a->inject(system);
    LiveEdit ok = e; ok.value = {q16(Real::fromInt(77))};
    check(a->applyLiveEdit(ok) == LiveEditResult::Busy, "pending player-0 command at this tick refuses");
    b->inject(system);
    check(a->checksum() == h0 && a->executedCommands().size() == n0, "refusals unchanged");
    {
        auto hosted = toy();
        hosted->setCommandSink([](Command&&) { return 0u; });
        check(hosted->applyLiveEdit(ok) == LiveEditResult::Hosted, "hosted refused");
    }

    // Live edit through the LivePatch Session at the paused barrier, then rollback restores exactly.
    auto c = toy();
    for (int i = 0; i < 5; ++i) c->step();
    bool editable = true;
    ObjectPatchAdapter adapter({c.get(), [&] { return editable; }});
    const Scope scope{std::string(40, 'a'), std::string(64, 'b'), std::string(32, 'c'), 3};
    Barrier barrier{scope, c->tick(), true, true, true};
    Session session;
    check(session.open(barrier) == Result::Ok, "session open");
    Allow allow;
    const auto payload = bytes(R"({"ops":[{"op":"set","component":"Score","field":"value","value":12.5},)"
                               R"({"op":"set","component":"Transform","field":"pos","value":[1,2,3.25]}]})");
    Envelope env{scope, std::string(32, '1'), std::string(64, '2'), 0, c->tick(), Kind::Object, entityAddress(target)};
    const uint64_t before = c->checksum();
    const size_t execBefore = c->executedCommands().size();
    check(session.stage(barrier, env, payload, allow, adapter) == Result::Ok, "stage object patch");
    check(c->checksum() == before, "staging does not mutate");
    check(session.preview(barrier, env.patchId) == Result::Ok, "preview applies");
    const uint64_t edited = c->checksum();
    check(edited != before, "edit changes the hash");
    check(adapter.last() && adapter.last()->expectedChecksum() == edited, "expected post-edit checksum");
    check(c->executedCommands().size() == execBefore + 2, "two edits recorded");
    check(c->executedCommands().back().tick == c->tick() && c->executedCommands().back().player == 0,
          "recorded at the current tick as player 0");
    check(c->world().get<Score>(target).value == Real::fromRatio(25, 2), "field written");
    check(session.rollback(barrier, env.patchId) == Result::Ok, "rollback");
    check(c->checksum() == before && c->executedCommands().size() == execBefore, "rollback exact");

    // Accept path + replay: peer d receives only the recorded edit commands and reproduces the hash.
    Envelope env2 = env; env2.patchId = std::string(32, '3'); env2.baseRevision = session.revision();
    check(session.stage(barrier, env2, payload, allow, adapter) == Result::Ok, "stage again");
    check(session.preview(barrier, env2.patchId) == Result::Ok, "preview again");
    check(session.accept(barrier, env2.patchId) == Result::Ok, "accept");
    for (int i = 0; i < 6; ++i) c->step();
    auto d = toy();
    for (const auto& cmd : c->executedCommands()) if (cmd.type == kLiveEditCommand) d->inject(cmd);
    for (int i = 0; i < 11; ++i) d->step();
    check(d->checksum() == c->checksum(), "replay of the command stream reproduces the post-edit state");
    check(d->module().as<ToyModule>().leaked == 0, "edit never reaches the module");

    // Spawn on the world target; events dropped; remove; refused after a remove in the same patch.
    auto s = toy();
    s->step();
    ObjectPatchAdapter spawnAdapter({s.get(), [] { return true; }});
    Session ss;
    Barrier sb{scope, s->tick(), true, true, true};
    check(ss.open(sb) == Result::Ok, "spawn session");
    Envelope se{scope, std::string(32, '4'), std::string(64, '2'), 0, s->tick(), Kind::Object, "world"};
    const auto sp = bytes(R"({"ops":[{"op":"spawn","type":"crate","owner":1,"point":[4,0,2]}]})");
    const auto eventsBefore = s->events().size();
    check(ss.stage(sb, se, sp, allow, spawnAdapter) == Result::Ok && ss.preview(sb, se.patchId) == Result::Ok,
          "spawn preview");
    check(spawnAdapter.last()->spawned().size() == 1 && s->world().alive(spawnAdapter.last()->spawned()[0]),
          "spawned entity");
    check(s->events().size() == eventsBefore, "edit events dropped");
    check(ss.rollback(sb, se.patchId) == Result::Ok, "spawn rollback");
    std::string why;
    check(!parseObjectPatch(*s, "world", bytes(R"({"ops":[{"op":"spawn","type":"crate","owner":9,"point":[0,0,0]}]})"), &why),
          "owner bound");
    check(!parseObjectPatch(*s, entityAddress(target), bytes(R"({"ops":[{"op":"remove"},{"op":"remove"}]})"), &why),
          "no op after remove");
    check(!parseObjectPatch(*s, "world", bytes(R"({"ops":[{"op":"set","component":"Score","field":"value","value":1}]})"), &why),
          "set needs an entity");
    check(!parseObjectPatch(*s, entityAddress(target), bytes(R"({"ops":[{"op":"set","component":"Score","field":"value","value":1e3}]})"), &why),
          "exponent numbers refused");
    check(parseObjectPatch(*s, entityAddress(target), bytes(R"({"ops":[{"op":"remove"}]})"), &why).has_value(), "remove parses");
    {
        const size_t n = s->executedCommands().size();
        LiveEdit rm; rm.op = LiveEditOp::Remove; rm.entity = target;
        check(s->applyLiveEdit(rm) == LiveEditResult::Ok && !s->world().alive(target) &&
              s->executedCommands().size() == n + 1, "toy remove applies and is recorded");
        check(s->applyLiveEdit(rm) == LiveEditResult::StaleEntity, "removed entity is stale");
    }

    // Host refusal: playback / non-editable host refuses preparation and publication.
    editable = false;
    Envelope env3 = env; env3.patchId = std::string(32, '5'); env3.baseRevision = session.revision();
    check(session.stage(barrier, env3, payload, allow, adapter) == Result::PrepareFailed, "non-editable host refuses");
}

void studioObjectOwnerTests() {
    using namespace aiverse::studio;
    auto sim=toy();
    for(int i=0;i<5;++i)sim->step();
    const auto tick=sim->tick();
    const auto before=StudioMarkupStateStamp{sim->checksum(),sim->executedCommands().size()};
    const auto beforeCommands=sim->executedCommands();
    const auto beforeScore=sim->world().get<Score>(Entity{1,0}).value;
    StudioObjectAuthority authority;
    check(authority.acquire(sim.get(),tick,true),"Studio local owner acquired");
    ObjectPatchAdapter adapter({sim.get(),[&]{return authority.permits(sim.get(),sim->tick(),!sim->hasCommandSink());},{}});
    const Scope scope{std::string(40,'a'),std::string(64,'b'),std::string(32,'c'),7};
    const Barrier barrier{scope,tick,true,true,true};
    const markup::FrameKey original{7,1,16,16},edited{7,2,16,16},restored{7,3,16,16};
    StudioMarkupInspectorGate gate(original);
    const Entity target{1,0};
    check(gate.offer(target.packed(),1,false,true),"Studio marked entity");
    const auto ref=std::to_string(target.packed());
    const std::string payload=R"({"ops":[{"op":"set","component":"Score","field":"value","value":77}]})";
    const StudioMarkupObjectTransaction::ReadState read=[&]{return std::optional(StudioMarkupStateStamp{sim->checksum(),sim->executedCommands().size()});};
    StudioMarkupObjectTransaction tx;
    check(tx.open(barrier,original)==Result::Ok,"Studio transaction opens");
    check(tx.stage(barrier,original,gate,ref,payload,adapter,read)==Result::Ok,"real Object owner stages");
    const std::string patchId(tx.patchId());
    check(read()==before,"stage unchanged");
    check(tx.preview(barrier,patchId,original,read)==Result::Ok,"real Object owner previews");
    check(sim->world().get<Score>(target).value==Real::fromInt(77),"actual ECS field updated");
    check(sim->executedCommands().size()==before.executedCommands+1,"one real logged command");
    check(tx.accept(barrier,patchId,edited,read)==Result::WrongPhase,"no acceptance without image");
    StudioMarkupObjectTransaction::PresentationReceipt previewReceipt;
    check(tx.presentationVerified(barrier,edited,read,previewReceipt)==Result::Ok,"test presentation receipt");
    check(tx.rollback(barrier,patchId,read)==Result::Ok,"real owner rolls back");
    check(read()==before&&sim->executedCommands()==beforeCommands&&
          sim->world().get<Score>(target).value==beforeScore,"real snapshot and command log restored");
    check(!tx.resumeAllowed(),"await restored frame");
    check(tx.verifiedReadback(barrier,previewReceipt,edited,read)==Result::StaleRevision,"late preview rejected");
    StudioMarkupObjectTransaction::PresentationReceipt rollbackReceipt;
    check(tx.presentationVerified(barrier,restored,read,rollbackReceipt)==Result::Ok&&
          tx.verifiedReadback(barrier,rollbackReceipt,restored,read)==Result::Ok,"restored receipt");
    check(tx.close(barrier)==Result::Ok&&authority.release(sim.get(),tick,tx.resumeAllowed()),"release after resolution");

    // A second transaction retains the real command only after a newer
    // presentation receipt. The peer replay must reproduce the accepted edit.
    check(authority.acquire(sim.get(),tick,true),"reacquire local owner");
    StudioMarkupInspectorGate afterRollback(restored);
    check(afterRollback.offer(target.packed(),1,false,true),"restored marked entity");
    const markup::FrameKey acceptedFrame{7,4,16,16};
    check(tx.open(barrier,restored)==Result::Ok,"accepted transaction opens");
    check(tx.stage(barrier,restored,afterRollback,ref,payload,adapter,read)==Result::Ok,"accepted transaction stages");
    const std::string acceptedId(tx.patchId());
    check(tx.preview(barrier,acceptedId,restored,read)==Result::Ok,"accepted transaction previews");
    StudioMarkupObjectTransaction::PresentationReceipt acceptedReceipt;
    check(tx.presentationVerified(barrier,acceptedFrame,read,acceptedReceipt)==Result::Ok&&
          tx.verifiedReadback(barrier,acceptedReceipt,acceptedFrame,read)==Result::Ok,"accepted presentation receipt");
    check(tx.accept(barrier,acceptedId,acceptedFrame,read)==Result::Ok,"real owner accepted");
    check(tx.close(barrier)==Result::Ok&&authority.release(sim.get(),tick,tx.resumeAllowed()),"accepted owner released");
    check(sim->executedCommands().size()==before.executedCommands+1,"accepted log retained");
    auto peer=toy();
    for(const auto& cmd:sim->executedCommands())if(cmd.type==kLiveEditCommand)peer->inject(cmd);
    for(int i=0;i<6;++i)sim->step();
    for(int i=0;i<11;++i)peer->step();
    check(peer->checksum()==sim->checksum(),"accepted Studio edit replay parity");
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
    check(a->liveEditField("Transform", "pos") && a->liveEditField("Unit", "hp") && a->liveEditCanSpawn() &&
          a->liveEditCanRemove(), "GameCore registers built-in writers");
    auto& core = a->module().as<game::GameCore>();
    Entity unit = kNullEntity, structure = kNullEntity;
    a->world().each<game::Unit>([&](Entity e, game::Unit&) {
        if (a->world().has<game::Footprint>(e)) { if (!structure.valid()) structure = e; }
        else if (!unit.valid()) unit = e;
    });
    const uint64_t h0 = a->checksum();
    if (structure.valid()) {
        LiveEdit move; move.entity = structure; move.component = "Transform"; move.field = "pos";
        move.value = {kQ16One, 0, kQ16One};
        check(a->applyLiveEdit(move) == LiveEditResult::Refused, "structures refuse position edits");
    }
    Entity hpTarget = unit.valid() ? unit : structure;
    check(hpTarget.valid(), "template has units");
    if (!hpTarget.valid()) return;
    LiveEdit over; over.entity = hpTarget; over.component = "Unit"; over.field = "hp";
    over.value = {q16(core.stat(*a, hpTarget, game::Stat::MaxHp)) + 1};
    check(a->applyLiveEdit(over) == LiveEditResult::Refused, "hp above MaxHp refused");
    check(a->checksum() == h0, "refusals unchanged (GameCore)");
    LiveEdit hp = over; hp.value = {kQ16One};
    check(a->applyLiveEdit(hp) == LiveEditResult::Ok, "hp edit");
    {
        // Readers (MARKUP inspector): the written value reads back; readers never change the hash.
        const uint64_t before = a->checksum();
        const Json values = livepatch::objectFieldValues(*a, hpTarget);
        check(values["Unit"]["hp"].fx() == fromQ16(kQ16One) && values["Transform"]["pos"].size() == 3,
              "objectFieldValues reads the current values");
        check(livepatch::objectFieldValues(*a, Entity{}).members().empty(), "null entity: no values");
        check(a->checksum() == before, "reading is side-effect free");
        bool readable = true;
        const Json schema = livepatch::objectPatchSchema(*a);   // a temporary in the range-for would die before the loop
        for (const auto& f : schema["fields"].items()) readable = readable && f.getBool("readable");
        check(readable, "GameCore fields are readable");
    }
    {
        // Stage 40: Owner.player and Unit.type through their gameplay owners (setUnitOwner / transformUnit).
        LiveEdit own; own.entity = hpTarget; own.component = "Owner"; own.field = "player";
        const uint8_t was = a->world().get<aiverse::Owner>(hpTarget).player;
        own.value = {was == 1 ? 2 : 1};
        check(a->applyLiveEdit(own) == LiveEditResult::Ok && a->world().get<aiverse::Owner>(hpTarget).player == uint8_t(own.value[0]),
              "Owner.player edit");
        own.value = {255};
        check(a->applyLiveEdit(own) == LiveEditResult::Refused, "unknown player slot refused");
        own.value = {was};
        check(a->applyLiveEdit(own) == LiveEditResult::Ok, "Owner.player back");
        LiveEdit type; type.entity = hpTarget; type.component = "Unit"; type.field = "type";
        const uint16_t current = a->world().get<game::Unit>(hpTarget).type;
        int other = -1;
        for (size_t i = 0; i < core.rules().types.size(); ++i)
            if (i != current && core.rules().types[i].structure == core.rules().types[current].structure) { other = int(i); break; }
        if (other >= 0) {
            type.value = {other};
            check(a->applyLiveEdit(type) == LiveEditResult::Ok && a->world().get<game::Unit>(hpTarget).type == other, "Unit.type edit");
            type.value = {current};
            check(a->applyLiveEdit(type) == LiveEditResult::Ok, "Unit.type back");
        }
        type.value = {int64_t(core.rules().types.size())};
        check(a->applyLiveEdit(type) == LiveEditResult::Refused, "unknown type index refused");
    }
    LiveEdit spawn; spawn.op = LiveEditOp::Spawn; spawn.component = core.rules().types[0].id; spawn.value = {0};
    spawn.point = a->world().get<Transform>(hpTarget).pos;
    Entity made;
    const auto sr = a->applyLiveEdit(spawn, &made);
    check(sr == LiveEditResult::Ok && a->world().alive(made), "spawn through GameCore::spawn");
    LiveEdit unknownType = spawn; unknownType.component = "no-such-type";
    check(a->applyLiveEdit(unknownType) == LiveEditResult::Refused, "unknown type refused");
    LiveEdit remove; remove.op = LiveEditOp::Remove; remove.entity = made;
    check(a->applyLiveEdit(remove) == LiveEditResult::Ok, "GameCore silent remove");
    check(a->applyLiveEdit(remove) == LiveEditResult::Refused, "already removed (hp 0) refused");
    check(a->checksum() != h0, "GameCore edit changes the hash");
    {
        const std::string saved = a->serialize();
        auto loaded = make();
        std::string err;
        check(!saved.empty() && loaded->deserialize(saved, &err) && loaded->checksum() == a->checksum(),
              "save state with recorded edits loads with the same checksum");
    }
    for (int i = 0; i < 12; ++i) a->step();
    for (const auto& cmd : a->executedCommands()) if (cmd.type == kLiveEditCommand) b->inject(cmd);
    for (int i = 0; i < 12; ++i) b->step();
    check(a->checksum() == b->checksum(), "GameCore replay with recorded edits matches");
}
} // namespace

int main() {
    wireTests();
    toyTests();
    studioObjectOwnerTests();
    gameCoreTests();
    if (failures) { std::cerr << failures << " object patch check(s) failed\n"; return 1; }
    std::cout << "livepatch_object: ok\n";
    return 0;
}
