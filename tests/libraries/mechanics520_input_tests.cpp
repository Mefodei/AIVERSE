#include "apps/client/ScriptCommandInput.h"
#include <aiverselib/mechanics/project/ProjectMechanics.h>
#include "tests/AlwaysCheck.h"
#include <iostream>
#include <set>

namespace {
using namespace aiverse;
using client::ClientInputRouting;
using platform::Event;
using platform::EventType;
using platform::Key;
namespace cards = client::cards;
namespace ei = client::ei;
namespace ma = lib::mechanics::authoring;

Event key(Key code, bool down = true) {
    Event e;
    e.key = code;
    e.type = down ? EventType::KeyDown : EventType::KeyUp;
    return e;
}

Event pointer(EventType type, int button = 0) {
    Event e;
    e.type = type;
    e.button = button;
    e.touchId = 932;
    e.x = 420;
    e.y = 240;
    return e;
}

bool confirm(ClientInputRouting& route, const Event& event, bool allowed = true) {
    return route.confirmCard(route.onEvent(event, allowed), event.type);
}

void checkCapture() {
    ClientInputRouting route;
    route.bindCardTouch();
    const Event start = pointer(EventType::TouchBegin);
    const Event end = pointer(EventType::TouchEnd);
    AIVERSE_TEST_CHECK(!confirm(route, start, false) && !confirm(route, end));
    AIVERSE_TEST_CHECK(!confirm(route, start) && !confirm(route, end, false));
    AIVERSE_TEST_CHECK(!confirm(route, start));
    auto other = end;
    ++other.touchId;
    AIVERSE_TEST_CHECK(!confirm(route, other));
    AIVERSE_TEST_CHECK(route.cancelCard(EventType::TouchCancel));
    AIVERSE_TEST_CHECK(!confirm(route, pointer(EventType::TouchCancel)) && !confirm(route, end));
    AIVERSE_TEST_CHECK(!confirm(route, start));
    AIVERSE_TEST_CHECK(route.cancelCard(EventType::FocusLost) && !route.focused());
    AIVERSE_TEST_CHECK(!confirm(route, pointer(EventType::MouseDown)));
    route.onEvent(pointer(EventType::MouseUp), true);
    AIVERSE_TEST_CHECK(!route.cancelCard(EventType::FocusGained) && route.focused());
    AIVERSE_TEST_CHECK(!confirm(route, end));
    AIVERSE_TEST_CHECK(!confirm(route, start) && confirm(route, end) && !confirm(route, end));
    AIVERSE_TEST_CHECK(!confirm(route, pointer(EventType::MouseDown), false));
    route.onEvent(pointer(EventType::MouseUp), true);
    AIVERSE_TEST_CHECK(!confirm(route, pointer(EventType::MouseDown, 1)));
    route.onEvent(pointer(EventType::MouseUp, 1), true);
    AIVERSE_TEST_CHECK(route.system().rebind("Units.Pointer", 1, {ei::Device::MouseButton, 3}));
    AIVERSE_TEST_CHECK(!confirm(route, pointer(EventType::MouseDown)));
    route.onEvent(pointer(EventType::MouseUp), true);
    AIVERSE_TEST_CHECK(confirm(route, pointer(EventType::MouseDown, 3)));
    route.onEvent(pointer(EventType::MouseUp, 3), true);
    AIVERSE_TEST_CHECK(!confirm(route, start) && confirm(route, end));
}

// Run the unchanged Workshop from the HUD callback boundary with touch picks.
// A second run adds keyboard defaults to an in-memory copy and uses mouse picks.
// Geometry is supplied at the groundAt/pick boundary, without opening a window.
void play(const std::string& project, bool keyboard) {
    Json rules = Json::parseFile(project + "/rules.json");
    if (keyboard) {
        auto commands = rules["commands"];
        int n = 0;
        for (const auto& [id, value] : rules["commands"].members()) {
            auto def = value;
            def.set("hotkey", Json::string(platform::keyName(Key(int(Key::A) + n++))));
            commands.set(id, def);
        }
        rules.set("commands", commands);
    }
    std::vector<game::NativeDefinition> modules{{"project_mechanics", 1, ma::createProjectMechanics}};
    auto sim = std::make_unique<Simulation>(SimConfig{41, 20, 0, true},
                                           std::make_unique<game::GameCore>(std::move(modules)));
    sim->setup(rules, Json::parseFile(project + "/maps/workshop.json"));
    sim->setAccessAudit(true);
    sim->step();
    auto& w = sim->world();
    const auto placed = game::mapPlaced(w);
    const auto runner = placed.at(0), witness = placed.at(1), stand = placed.at(2);
    const auto panel = placed.at(3), enemy = placed.at(4), gate = placed.at(5);
    const auto& defs = game::scriptCommands(w);
    AIVERSE_TEST_CHECK(defs.size() == 19);
    ClientInputRouting route;
    cards::bindDefaults(route, defs);
    const auto& gameRules = sim->module().as<game::GameCore>().rules();
    std::vector<Entity> selection{stand};
    const cards::Selection live{w, gameRules, 1, selection};
    const auto engage = game::scriptCommandIndex(defs, "polaris_engage");
    const auto move = game::scriptCommandIndex(defs, "chronos_move");
    AIVERSE_TEST_CHECK(engage >= 0 && move >= 0);
    const auto pending = selection;
    AIVERSE_TEST_CHECK(live.stillTargeting(engage, pending));
    AIVERSE_TEST_CHECK(!live.stillTargeting(-1, pending));
    AIVERSE_TEST_CHECK(!live.stillTargeting(int(defs.size()), pending));
    AIVERSE_TEST_CHECK(!live.stillTargeting(game::scriptCommandIndex(defs,"polaris_release"), pending));
    auto& owner = w.get<Owner>(stand);
    owner.player = 2;
    AIVERSE_TEST_CHECK(!live.stillTargeting(engage, pending));
    owner.player = 1;
    selection = {runner};
    const auto recorded = selection;
    AIVERSE_TEST_CHECK(live.stillTargeting(move, recorded));
    selection = {witness};
    AIVERSE_TEST_CHECK(!live.stillTargeting(move, recorded));
    selection = {runner,witness};
    AIVERSE_TEST_CHECK(!live.stillTargeting(move, recorded));
    selection.clear();
    AIVERSE_TEST_CHECK(!live.stillTargeting(move, recorded));
    selection = pending;
    AIVERSE_TEST_CHECK(!live.plan(engage, enemy, {}, false));
    AIVERSE_TEST_CHECK(!live.plan(engage, kNullEntity, {}, false));
    selection = {runner};
    AIVERSE_TEST_CHECK(!live.plan(engage, runner, {}, false));
    AIVERSE_TEST_CHECK(!live.plan(move, kNullEntity, {}, false));
    selection = {enemy};
    AIVERSE_TEST_CHECK(!live.fits(defs[move]));
    if (keyboard) {
        selection = {stand};
        const auto* context = route.system().context("Units.CommandCards");
        AIVERSE_TEST_CHECK(context && context->mappings.size() == defs.size());
        const auto mapping = std::find_if(context->mappings.begin(), context->mappings.end(),
            [&](const auto& binding) { return binding.action == cards::action(defs[engage]); });
        AIVERSE_TEST_CHECK(mapping != context->mappings.end());
        AIVERSE_TEST_CHECK(route.system().rebind(context->name, mapping->id, {ei::Device::Keyboard, int(Key::Z)}));
        cards::bindDefaults(route, defs);
        const auto previous = platform::keyFromName(defs[engage].hotkey);
        AIVERSE_TEST_CHECK(live.shortcut(route.onEvent(key(previous), true), "") < 0);
        route.onEvent(key(previous, false), true);
        AIVERSE_TEST_CHECK(live.shortcut(route.onEvent(key(Key::Z), false), "") < 0);
        route.onEvent(key(Key::Z, false), true);
        // The script card gets first refusal. Its default must not consume
        // a generic or a competing HUD slot when the card is off-page.
        const auto slot = route.cardSlot(Key::Z);
        route.bindCardDefault(slot, {ei::Device::Keyboard, int(Key::Z)}, ei::Trigger::pressed());
        const auto shared = route.onEvent(key(Key::Z), true);
        AIVERSE_TEST_CHECK(route.fired(shared, slot) && live.shortcut(shared, "") == engage);
        AIVERSE_TEST_CHECK(live.shortcut(shared, "another-page") < 0);
        route.suppressKey(Key::Z);
        route.onEvent(key(Key::Z, false), true);
        route.system().deactivateContext("Units.CommandCards");
        route.bindCardTouch();
        AIVERSE_TEST_CHECK(live.shortcut(route.onEvent(key(Key::Z), true), "") < 0);
        route.onEvent(key(Key::Z, false), true);
        AIVERSE_TEST_CHECK(route.system().activateContext("Units.CommandCards", 90));
        AIVERSE_TEST_CHECK(route.system().rebind("Units.Pointer", 1, {ei::Device::MouseButton, 3}));
    }

    std::set<std::string> seen;
    uint32_t sequence = 0;
    auto send = [&](const std::string& id, Entity source, Entity target = kNullEntity) {
        selection = {source};
        const int index = game::scriptCommandIndex(defs, id);
        AIVERSE_TEST_CHECK(index >= 0 && live.fits(defs[index]));
        const auto& def = defs[index];
        if (keyboard) {
            const Key hotkey = index == engage ? Key::Z : platform::keyFromName(def.hotkey);
            const auto actions = route.onEvent(key(hotkey), true);
            AIVERSE_TEST_CHECK(live.shortcut(actions, "unrelated") < 0);
            AIVERSE_TEST_CHECK(live.shortcut(actions, "") == index);
            AIVERSE_TEST_CHECK(live.shortcut(route.onEvent(key(hotkey), true), "") < 0);
            route.onEvent(key(hotkey, false), true);
        }
        if (def.pick >= 0) {
            route.bindCardTouch();
            if (keyboard) {
                AIVERSE_TEST_CHECK(confirm(route, pointer(EventType::MouseDown, 3)));
                route.onEvent(pointer(EventType::MouseUp, 3), true);
            } else {
                AIVERSE_TEST_CHECK(!confirm(route, pointer(EventType::TouchBegin)));
                AIVERSE_TEST_CHECK(confirm(route, pointer(EventType::TouchEnd)));
            }
        }
        auto cmd = live.plan(index, target, {5_fx, {}, 4_fx}, index == move);
        AIVERSE_TEST_CHECK(cmd && cmd->units == selection && cmd->type == game::kCmdScript);
        if (target.valid()) AIVERSE_TEST_CHECK(cmd->args == std::vector<int64_t>{int64_t(target.packed())});
        if (index == move) AIVERSE_TEST_CHECK((cmd->args == std::vector<int64_t>{q16(5_fx), q16(4_fx)}));
        if (id == "resonance_drive") AIVERSE_TEST_CHECK(cmd->args == std::vector<int64_t>{160});
        cmd->seq = ++sequence;
        cmd->tick = sim->tick();
        sim->submit(*cmd);
        sim->step();
        const auto& receipt = w.get<ma::ActionCursor>(sim->playerEntity(1));
        if (receipt.sequence != sequence) std::cerr << "Unexpected rejection of " << id << "\n";
        AIVERSE_TEST_CHECK(receipt.accepted && receipt.sequence == sequence && receipt.tick == cmd->tick);
        seen.insert(id);
    };
    send("nexus_pulse", runner);
    send("oath_equip", runner);
    send("forensics_interview", runner, witness);
    send("glyph_learn", runner, gate);
    send("glyph_toggle", runner, gate);
    send("polaris_engage", stand, runner);
    for (int i = 0; i < 3; ++i) sim->step();
    AIVERSE_TEST_CHECK(w.get<ma::MagnetGrip>(stand).target == runner && w.get<Transform>(runner).pos.z > 4_fx);
    send("polaris_release", stand);
    send("resonance_drive", stand);
    send("umbra_pin", stand, runner);
    AIVERSE_TEST_CHECK(w.get<ma::ShadowHold>(stand).target == runner);
    sim->step();
    AIVERSE_TEST_CHECK(w.get<ma::ResonanceDrive>(stand).rises == 1);
    send("umbra_release", stand);
    send("resonance_stop", stand);
    send("chronos_move", runner);
    send("palimpsest_break", panel);
    send("parallax_far", panel);
    send("fold_toggle", panel);
    send("fold_toggle", panel);
    send("fold_cross", witness, panel);
    while (sim->tick() < 30) sim->step();
    send("chronos_echo", runner);
    send("palimpsest_restore", panel);
    send("parallax_near", panel);
    AIVERSE_TEST_CHECK(seen.size() == defs.size() && sim->accessViolations().empty());
    selection = {stand};
    w.get<game::Unit>(runner).hp = Real{};
    AIVERSE_TEST_CHECK(!live.plan(engage, runner, {}, false));
    w.destroy(stand);
    AIVERSE_TEST_CHECK(!live.fits(defs[engage]));
}
} // namespace

int main(int argc, char** argv) {
    AIVERSE_TEST_CHECK(argc == 2);
    checkCapture();
    play(argv[1], false);
    play(argv[1], true);
    std::cout << "PASS Workshop 19 cards x 2, keyboard and mouse rebinding, touch, focus, selection and targets\n";
}
