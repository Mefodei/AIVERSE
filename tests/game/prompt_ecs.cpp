// Compiles against Prompts.cpp and the simulation core. No Lua VM required.
#include "engine/game/Prompts.h"
#include "engine/game/GameState.h"
#include "engine/sim/Simulation.h"
#include "tests/AlwaysCheck.h"
#include <iostream>

namespace {
using namespace aiverse;
using namespace aiverse::game;

struct PromptFixture final {
    std::string name() const { return "prompt"; }
    void setup(Simulation& s, const Json& rules, const Json&) {
        s.world().setResource<SideRoster>(SideRoster{{kNullEntity, s.playerEntity(1), s.playerEntity(2)}});
        setupPrompts(s, rules);
        s.setCommandAccess(promptCommandAccess());
    }
    void applyCommand(Simulation& s, const Command& cmd) {
        if (auto call = consumePrompt(s, cmd)) {
            const auto& pick = promptStore(s)->picks.back();
            AIVERSE_TEST_CHECK(pick.player == cmd.player && pick.tick == s.tick());
            AIVERSE_TEST_CHECK(!sideOf<SidePrompt>(static_cast<const World&>(s.world()), 1).prompt.open());
            if (pick.option) {
                AIVERSE_TEST_CHECK(pick.player == 1 && pick.id == "first" && pick.option == 2);
                AIVERSE_TEST_CHECK(std::string(call->function) == "on_prompt" && call->argument == "first:2");
                // Emulate synchronous Lua opening the next prompt.
                AIVERSE_TEST_CHECK(showPrompt(s, 1, {"next", "", {}, {"ok"}}));
            } else {
                AIVERSE_TEST_CHECK(pick.id.empty());
                AIVERSE_TEST_CHECK(std::string(call->function) == "on_interact" && call->argument.empty());
            }
        }
    }
    void hashState(Simulation& s, Hasher& h) { hashPrompts(s, h); }
    bool serializeState(Simulation& s, Archive& a) { ioPrompts(s, a); return a.ok(); }
    int result(Simulation&) { return 0; }
};

void exercise(bool cow) {
    Simulation s({7,20,0,true}, std::make_unique<PromptFixture>());
    s.setup(Json::parse(R"({"prompts":true})"), Json::parse(R"({"players":[{},{}]})"));
    s.world().enableCowSnapshots(cow);
    s.setAccessAudit(true);
    s.setAccessDiscovery(true);
    auto send = [&](uint8_t player, int option) {
        Command c;
        c.player = player;
        c.type = kCmdPrompt;
        c.param = option;
        s.submit(c);
        s.step();
        AIVERSE_TEST_CHECK(s.accessViolations().empty());
    };
    Command interact;
    interact.type = kCmdPrompt;
    interact.param = kPromptInteract;
    interact.player = 2;
    s.submit(interact);
    send(1, kPromptInteract);
    const auto& picks = promptStore(s)->picks;
    AIVERSE_TEST_CHECK(picks.size() == 2 && picks[0].player == 1 && picks[1].player == 2);
    AIVERSE_TEST_CHECK(showPrompt(s, 1, {"first", "", {}, {"a", "b"}}));
    send(2, 0);
    send(1, kPromptInteract);
    send(1, 2);
    AIVERSE_TEST_CHECK(promptStore(s)->picks.empty() && promptOf(s, 1)->id == "first");
    SimSnapshot snap;
    s.saveState(snap);
    const auto bytes = s.serialize();
    AIVERSE_TEST_CHECK(!bytes.empty());
    send(1, 1);
    const auto expected = s.checksum();
    AIVERSE_TEST_CHECK(promptOf(s, 1)->id == "next");
    s.loadState(snap);
    AIVERSE_TEST_CHECK(promptOf(s, 1)->id == "first");
    send(1, 1);
    AIVERSE_TEST_CHECK(s.checksum() == expected);
    AIVERSE_TEST_CHECK(s.deserialize(bytes));
    send(1, 1);
    AIVERSE_TEST_CHECK(s.checksum() == expected);
    const auto& d = s.discoveredAccess().at("commands");
    AIVERSE_TEST_CHECK(d.declared && !d.structural && d.writes.size()==1 && d.resourceWrites.size()==1);
    AIVERSE_TEST_CHECK(d.writes.front()==accessId<SidePrompt>() && d.resourceWrites.front()==accessId<PromptStore>());
    AIVERSE_TEST_CHECK(d.resourceReads.size()==2);
    for (auto id : d.resourceReads) AIVERSE_TEST_CHECK(SystemAccess::contains(s.commandAccess()->resourceReads, id));
}
}
int main() {
    exercise(false);
    exercise(true);
    std::cout << "PASS prompt decisions, seat isolation, access audit, deep/COW rewind and save restore\n";
}
