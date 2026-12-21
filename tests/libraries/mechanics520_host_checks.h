// Additional checks for the production registrar, included by mechanics520_actions_tests.cpp.
#pragma once

namespace {
template<class T>
const T& component(const World& w, Entity entity) {
    const auto* value = w.tryGetConst<T>(entity);
    AIVERSE_TEST_CHECK(value);
    return *value;
}

std::unique_ptr<Simulation> compiledWorkshop(const Replay& rep) {
    auto sim = std::make_unique<Simulation>(SimConfig{rep.seed, rep.tickRate, rep.inputDelay, true},
                                            std::make_unique<game::GameCore>());
    sim->setup(Json::parseFile(rep.rulesPath), Json::parseFile(rep.mapPath));
    sim->setAccessAudit(true);
    return sim;
}

// A sparse history has no new samples while its support is broken. The
// configured window still expires, whether or not a save intervened.
void checkRestoreWindow(const Replay& rep) {
    const auto map = Json::parseFile(rep.mapPath);
    const auto window = map["entities"].items().at(3)["components"]["Palimpsest"].getInt("historyTicks");
    AIVERSE_TEST_CHECK(window == 60);
    auto initial = compiledWorkshop(rep);
    const auto panel = game::mapPlaced(initial->world()).at(3);
    initial->step();
    const auto sample = initial->tick();
    initial->submit(card(*initial, "palimpsest_break", panel));
    initial->step();
    const auto claim = component<ma::TimeClaim>(initial->world(), panel);
    AIVERSE_TEST_CHECK(claim.sample == sample && claim.debris > 0);
    while (initial->tick() < sample + uint32_t(window) - 1) initial->step();
    audit(*initial);
    const auto bytes = initial->serialize();
    for (bool expired : {false, true}) {
        auto sim = compiledWorkshop(rep);
        AIVERSE_TEST_CHECK(sim->deserialize(bytes) && sim->checksum() == initial->checksum());
        if (expired) sim->step();
        const auto request = card(*sim, "palimpsest_restore", panel);
        sim->submit(request);
        sim->step();
        audit(*sim);
        const auto& w = sim->world();
        const auto& state = component<m::StructureState>(w, panel);
        const auto& cursor = component<ma::ActionCursor>(w, sim->playerEntity(1));
        if (expired) {
            AIVERSE_TEST_CHECK(cursor.tick == sample);
            AIVERSE_TEST_CHECK(state.pieces.empty() && state.debris.size() == 1);
            AIVERSE_TEST_CHECK(component<ma::TimeClaim>(w, panel).debris == claim.debris);
        } else {
            AIVERSE_TEST_CHECK(cursor.tick == request.tick);
            AIVERSE_TEST_CHECK(state.pieces.at(1).health == 80 && state.debris.empty());
            AIVERSE_TEST_CHECK(!w.has<ma::TimeClaim>(panel));
        }
    }
}

// Exercise effects that a successful receipt or an equal end hash cannot prove on its own.
void checkWorkshopEffects(const Replay& rep) {
    auto owner = compiledWorkshop(rep);
    auto& sim = *owner;
    const auto& w = sim.world();
    const auto ids = game::mapPlaced(w);
    const auto runner = ids.at(0), witness = ids.at(1), stand = ids.at(2), panel = ids.at(3), gate = ids.at(5);
    const auto seat = sim.playerEntity(1);
    auto step = [&](int count = 1) {
        while (count-- > 0) sim.step();
        audit(sim);
    };
    auto position = [&](Entity e) { return component<Transform>(w, e).pos; };
    auto target = [](Entity e) { return std::vector<int64_t>{int64_t(e.packed())}; };
    uint32_t sequence = 0;
    std::set<std::string> accepted;
    auto issue = [&](const char* id, Entity source, bool allowed, std::vector<int64_t> args = {}) {
        auto cmd = card(sim, id, source, std::move(args));
        cmd.seq = ++sequence;
        const auto before = component<ma::ActionCursor>(w, seat);
        sim.submit(cmd);
        step();
        const auto& after = component<ma::ActionCursor>(w, seat);
        if (allowed) {
            AIVERSE_TEST_CHECK(after.accepted && after.sequence == cmd.seq && after.tick == cmd.tick);
            accepted.insert(id);
        } else {
            AIVERSE_TEST_CHECK(after.tick == before.tick && after.sequence == before.sequence &&
                               after.accepted == before.accepted);
        }
    };
    step();
    auto blocked = [&] {
        const auto& f = component<game::Footprint>(w, gate);
        const auto& grid = w.resourceConst<game::GameState>()->grid;
        return grid.blocked.at(grid.index(f.x, f.y)) != 0;
    };
    issue("glyph_toggle", runner, false, target(gate));
    AIVERSE_TEST_CHECK(!blocked());
    issue("glyph_learn", runner, true, target(gate));
    issue("glyph_learn", runner, false, target(gate));
    issue("glyph_toggle", runner, true, target(gate));
    AIVERSE_TEST_CHECK(blocked());
    issue("glyph_toggle", runner, true, target(gate));
    AIVERSE_TEST_CHECK(!blocked());

    issue("forensics_interview", runner, true, target(witness));
    issue("forensics_interview", runner, false, target(witness));
    AIVERSE_TEST_CHECK(component<society::Person>(w, runner).knowledge == 6 &&
                       !component<society::Contact>(w, runner).enabled);
    issue("nexus_pulse", runner, true);
    AIVERSE_TEST_CHECK(component<game::Unit>(w, runner).hp == 85_fx && component<game::Unit>(w, witness).hp == 95_fx);
    AIVERSE_TEST_CHECK(lib::systems::oathRewardTags(component<lib::systems::OathState>(w, runner)) == 4);
    issue("oath_equip", runner, true);
    issue("oath_equip", runner, false);
    AIVERSE_TEST_CHECK(!lib::systems::oathRewardTags(component<lib::systems::OathState>(w, runner)));
    AIVERSE_TEST_CHECK(component<m::InventoryEquipment>(w, runner).slots.size() == 1);

    issue("fold_toggle", panel, true);
    issue("fold_cross", witness, false, target(panel));
    issue("fold_toggle", panel, true);
    issue("fold_cross", witness, true, target(panel));
    AIVERSE_TEST_CHECK(position(witness).x > 19_fx);
    issue("nexus_pulse", runner, false);
    AIVERSE_TEST_CHECK(component<game::Unit>(w, runner).hp == 75_fx && component<game::Unit>(w, witness).hp == 95_fx);
    issue("fold_cross", witness, true, target(panel));
    AIVERSE_TEST_CHECK(position(witness).x == 7_fx && position(witness).z == 7_fx);

    issue("palimpsest_break", panel, true);
    issue("palimpsest_break", panel, false);
    issue("palimpsest_restore", panel, true);
    issue("palimpsest_restore", panel, false);
    AIVERSE_TEST_CHECK(component<m::StructureState>(w, panel).debris.empty());
    const auto mass = component<m::CarryableDef>(w, panel).mass;
    issue("parallax_far", panel, true);
    issue("parallax_far", panel, false);
    AIVERSE_TEST_CHECK(component<m::CarryObjectPose>(w, panel).position.z == 8_fx);
    AIVERSE_TEST_CHECK(component<m::CarryableDef>(w, panel).mass == mass);
    issue("parallax_near", panel, true);
    AIVERSE_TEST_CHECK(component<m::CarryObjectPose>(w, panel).position.z == 4_fx);

    issue("polaris_engage", stand, true, target(runner));
    issue("umbra_pin", stand, false, target(runner));
    step(22);
    AIVERSE_TEST_CHECK(component<ma::MagnetGrip>(w, stand).held);
    const auto held = position(runner);
    issue("resonance_drive", stand, true, {100});
    step(4);
    AIVERSE_TEST_CHECK(!component<ma::ResonanceDrive>(w, stand).rises && position(runner) == held);
    issue("resonance_drive", stand, true, {160});
    step(4);
    AIVERSE_TEST_CHECK(component<ma::ResonanceDrive>(w, stand).rises == 1);
    AIVERSE_TEST_CHECK(component<m::polaris::Magnet>(w, stand).pole == m::polaris::Pole::South);
    AIVERSE_TEST_CHECK(position(runner).z < held.z);
    issue("polaris_release", stand, true);
    issue("resonance_stop", stand, true);
    AIVERSE_TEST_CHECK(!component<ma::MagnetGrip>(w, stand).target.valid());
    AIVERSE_TEST_CHECK(!component<ma::ResonanceDrive>(w, stand).player);

    issue("chronos_echo", runner, false);
    issue("umbra_pin", stand, true, target(runner));
    const auto pinned = position(runner);
    issue("chronos_move", runner, true, {q16(6_fx), q16(4_fx)});
    step(4);
    AIVERSE_TEST_CHECK(position(runner) == pinned);
    issue("umbra_release", stand, true);
    step(8);
    AIVERSE_TEST_CHECK(position(runner) != pinned);
    issue("chronos_echo", runner, true);
    Entity echo;
    w.eachExistingConst<ma::TimeDouble>([&](Entity e, const auto&) { echo = e; });
    AIVERSE_TEST_CHECK(w.alive(echo) && !w.has<game::Unit>(echo) && !w.has<Owner>(echo));
    const auto created = position(echo);
    step(2);
    AIVERSE_TEST_CHECK(position(echo) != created);
    step(20);
    AIVERSE_TEST_CHECK(!w.alive(echo));
    AIVERSE_TEST_CHECK(accepted.size() == 19 && accepted.size() == game::scriptCommands(w).size());
}

void checkCompiledHost(const Replay& rep, bool required) {
    const auto defs = game::compiledNativeModules();
    const auto found = std::find_if(defs.begin(), defs.end(), [](const auto& d) {
        return d.id == "project_mechanics";
    });
    if (found == defs.end()) {
        std::cout << "SKIP compiled Workshop host (project_mechanics is not linked)\n";
        AIVERSE_TEST_CHECK(!required);
        return;
    }
    AIVERSE_TEST_CHECK(found->version == 1 && found->create);
    auto sim = compiledWorkshop(rep);
    for (const auto& cmd : rep.commands) sim->submit(cmd);
    for (const auto& [tick, checksum] : rep.checksums) {
        sim->step();
        audit(*sim);
        AIVERSE_TEST_CHECK(sim->tick() == tick && sim->checksum() == checksum);
    }
    AIVERSE_TEST_CHECK(sim->executedCommands() == rep.commands);
    checkRestoreWindow(rep);
    checkWorkshopEffects(rep);
    std::cout << "PASS compiled GameCore registry, 19 cards, " << rep.checksums.size()
              << " matching ticks, restore window 59/60 after load\n";
}
} // namespace
