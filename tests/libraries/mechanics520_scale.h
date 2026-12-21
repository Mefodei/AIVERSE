#pragma once
#include <aiverselib/mechanics/project/ProjectMechanics.h>
#include "engine/sim/Replay.h"
#include "tests/AlwaysCheck.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <ctime>
#include <iostream>
#include <set>
#include <vector>

// The measurement harness owns no gameplay state. Each row submits actual Workshop
// commands into the same warmed GameCore world, restored before every repetition.
namespace workshop_scale {
using namespace aiverse;
namespace m = lib::mechanics;
namespace project = m::authoring;

enum class Action { Idle, Chronos, Nexus, Polaris, Palimpsest, Oath, Resonance,
                    Parallax, Forensics, Umbra, Glyph, Fold };
struct Row {
    Action action;
    const char* name;
};
constexpr Row rows[] = {
    {Action::Idle, "idle"}, {Action::Chronos, "chronos"}, {Action::Nexus, "nexus"},
    {Action::Polaris, "polaris"}, {Action::Palimpsest, "palimpsest"}, {Action::Oath, "oath"},
    {Action::Resonance, "resonance"}, {Action::Parallax, "parallax"},
    {Action::Forensics, "forensics"}, {Action::Umbra, "umbra"}, {Action::Glyph, "glyph"},
    {Action::Fold, "fold"}
};

inline Json tile(int64_t x, int64_t z) {
    auto point = Json::array();
    point.push(Json::number(x));
    point.push(Json::number(z));
    return point;
}

inline Json scaledMap(const Replay& rep, unsigned groups) {
    auto map = Json::parseFile(rep.mapPath);
    const auto original = map["entities"];
    AIVERSE_TEST_CHECK(original.size() == 6);
    auto entities = Json::array();
    // A fixed 8 x 4 field removes grid growth as a confounder.
    map.set("size", tile(192, 64));
    for (unsigned g = 0; g < groups; ++g) {
        for (auto item : original.items()) {
            const auto& pos = item["pos"];
            item.set("pos", tile(pos[0].integer() + (g % 8) * 24, pos[1].integer() + (g / 8) * 16));
            if (item["components"].has("Nexus"))
                item.member("components").member("Nexus").set("channel", Json::number(int64_t(g + 1)));
            entities.push(std::move(item));
        }
    }
    map.set("entities", std::move(entities));
    return map;
}

struct Group {
    Entity runner, witness, stand, panel, gate;
    Vec3 origin;
};

inline unsigned schedule(Simulation& sim, Action action, const std::vector<Group>& groups) {
    const auto& cards = game::scriptCommands(sim.world());
    unsigned count = 0;
    auto submit = [&](const char* id, Entity source, unsigned after = 0, std::vector<int64_t> args = {}) {
        const auto index = game::scriptCommandIndex(cards, id);
        AIVERSE_TEST_CHECK(index >= 0 && cards[index].native == "project_mechanics" && cards[index].card);
        Command cmd;
        cmd.player = 1;
        cmd.tick = sim.tick() + after;
        cmd.type = game::kCmdScript;
        cmd.param = index;
        cmd.units = {source};
        cmd.args = std::move(args);
        cmd.seq = ++count;
        AIVERSE_TEST_CHECK(sim.submit(std::move(cmd)) == sim.tick() + after);
    };
    for (auto& g : groups) {
        switch (action) {
        case Action::Idle: break;
        case Action::Chronos:
            submit("chronos_move", g.runner, 0, {q16(g.origin.x + 1_fx), q16(g.origin.z)});
            submit("chronos_echo", g.runner, 2);
            break;
        case Action::Nexus: submit("nexus_pulse", g.runner); break;
        case Action::Polaris: submit("polaris_engage", g.stand, 0, {int64_t(g.runner.packed())}); break;
        case Action::Palimpsest:
            submit("palimpsest_break", g.panel);
            submit("palimpsest_restore", g.panel, 2);
            break;
        case Action::Oath: submit("oath_equip", g.runner); break;
        case Action::Resonance: submit("resonance_drive", g.stand, 0, {160}); break;
        case Action::Parallax:
            submit("parallax_far", g.panel);
            submit("parallax_near", g.panel, 2);
            break;
        case Action::Forensics: submit("forensics_interview", g.runner, 0, {int64_t(g.witness.packed())}); break;
        case Action::Umbra: submit("umbra_pin", g.stand, 0, {int64_t(g.runner.packed())}); break;
        case Action::Glyph:
            submit("glyph_learn", g.runner, 0, {int64_t(g.gate.packed())});
            submit("glyph_toggle", g.runner, 2, {int64_t(g.gate.packed())});
            break;
        case Action::Fold: submit("fold_cross", g.witness, 0, {int64_t(g.panel.packed())}); break;
        }
    }
    return count;
}

inline void checkEffects(Simulation& sim, Action action, const std::vector<Group>& groups, bool second) {
    auto& w = sim.world();
    if (action == Action::Chronos && second) {
        std::set<uint64_t> echoSources;
        w.eachExistingConst<m::ChronosClip>([&](Entity e, const m::ChronosClip& clip) {
            if (clip.actor == e && w.has<project::TimeDouble>(e)) echoSources.insert(clip.source.packed());
        });
        for (auto& g : groups) AIVERSE_TEST_CHECK(echoSources.count(g.runner.packed()) == 1);
    }
    for (auto& g : groups) {
        const auto hp = w.get<game::Unit>(g.runner).hp;
        switch (action) {
        case Action::Idle: AIVERSE_TEST_CHECK(hp == 100_fx); break;
        case Action::Chronos:
            AIVERSE_TEST_CHECK(w.has<m::ChronosClip>(g.runner));
            if (second) AIVERSE_TEST_CHECK(w.get<Transform>(g.runner).pos.x > g.origin.x);
            break;
        case Action::Nexus:
            AIVERSE_TEST_CHECK(hp == 85_fx && w.get<game::Unit>(g.witness).hp == 95_fx);
            break;
        case Action::Polaris:
            AIVERSE_TEST_CHECK(w.get<project::MagnetGrip>(g.stand).target == g.runner);
            if (second) AIVERSE_TEST_CHECK(w.get<Transform>(g.runner).pos.z > g.origin.z);
            break;
        case Action::Palimpsest: {
            const auto& pieces = w.get<m::StructureState>(g.panel).pieces;
            AIVERSE_TEST_CHECK(second ? pieces.at(1).health == 80 : pieces.empty());
            break;
        }
        case Action::Oath: AIVERSE_TEST_CHECK(hp == 90_fx && !w.get<lib::systems::OathState>(g.runner).count); break;
        case Action::Resonance: {
            const auto& drive = w.get<project::ResonanceDrive>(g.stand);
            AIVERSE_TEST_CHECK(drive.level > 0_fx && (!second || drive.rises == 1));
            break;
        }
        case Action::Parallax:
            AIVERSE_TEST_CHECK(w.get<m::CarryableDef>(g.panel).half.x == (second ? 1_fx : 2_fx));
            break;
        case Action::Forensics: AIVERSE_TEST_CHECK(w.get<society::Person>(g.runner).knowledge == 6); break;
        case Action::Umbra:
            AIVERSE_TEST_CHECK(w.get<project::ShadowHold>(g.stand).target == g.runner);
            AIVERSE_TEST_CHECK(w.get<game::Buffs>(g.runner).stunUntil >= sim.tick());
            break;
        case Action::Glyph: AIVERSE_TEST_CHECK(w.get<game::BridgeLaid>(g.gate).laid == !second); break;
        case Action::Fold: AIVERSE_TEST_CHECK(w.get<Transform>(g.witness).pos.x > g.origin.x + 15_fx); break;
        }
    }
}

constexpr unsigned steps = 4;
constexpr unsigned repeats = 20;
using Clock = std::chrono::steady_clock;

struct Sample {
    std::array<uint64_t, steps * repeats> wall{};
    std::clock_t cpu = 0;
    unsigned commands = 0;
    uint64_t expected = 0;
    size_t saveBytes = 0, largestChunk = 0;
    uint64_t calls = 0, bytes = 0;
};

template<class MeasureAllocations>
void run(const Replay& rep, MeasureAllocations count) {
    const auto rules = Json::parseFile(rep.rulesPath);
    const auto tickNs = 1000000000ull / rep.tickRate;
    std::cout << "scale repeats=" << repeats << " steps=" << steps << " interval_ns=" << tickNs
              << " max_schema_bytes=" << PersistentEcsRegistry::kMaxPayload << '\n';
    for (unsigned n : {1u, 8u, 32u}) {
        std::vector<game::NativeDefinition> defs{{"project_mechanics", 1, project::createProjectMechanics}};
        auto owner = std::make_unique<Simulation>(SimConfig{rep.seed, rep.tickRate, rep.inputDelay, true},
                                                 std::make_unique<game::GameCore>(std::move(defs)));
        auto& sim = *owner;
        sim.setup(rules, scaledMap(rep, n));
        sim.world().enableCowSnapshots(false);
        sim.step();
        const auto& placed = game::mapPlaced(sim.world());
        AIVERSE_TEST_CHECK(placed.size() == 6 * n);
        std::vector<Group> groups;
        for (size_t i = 0; i < placed.size(); i += 6)
            groups.push_back({placed[i], placed[i+1], placed[i+2], placed[i+3], placed[i+5],
                              sim.world().get<Transform>(placed[i]).pos});
        for (size_t g = 0; g < n; ++g) {
            AIVERSE_TEST_CHECK(groups[g].origin.x == Real::fromInt(4 + (g % 8) * 24));
            AIVERSE_TEST_CHECK(groups[g].origin.z == Real::fromInt(4 + (g / 8) * 16));
        }
        SimSnapshot base;
        sim.saveState(base);
        std::array<Sample, std::size(rows)> samples{};
        for (size_t i = 0; i < samples.size(); ++i) {
            auto& out = samples[i];
            const auto action = rows[i].action;
            sim.loadState(base);
            sim.setAccessAudit(true);
            out.commands = schedule(sim, action, groups);
            for (unsigned t = 0; t < steps; ++t) {
                sim.step();
                AIVERSE_TEST_CHECK(sim.accessViolations().empty());
                // The magnet follows four movement steps. Sample the double before its short clip expires.
                const unsigned second = action == Action::Polaris ? 3 : 2;
                if (t == 0 || t == second) checkEffects(sim, action, groups, t == second);
            }
            sim.setAccessAudit(false);
            AIVERSE_TEST_CHECK(sim.executedCommands().size() == out.commands);
            out.expected = sim.checksum();
            // The archive limit applies to individual persistent chunks, not total
            // resident memory. Check both this bound and a real save/load round trip.
            for (const auto& schema : sim.persistentSchemas()) {
                PersistentEcsRegistry::LoadedHash::Chunk chunk;
                AIVERSE_TEST_CHECK(sim.capturePersistentSchema(schema.id, chunk));
                out.largestChunk = std::max(out.largestChunk, chunk.bytes.size());
            }
            AIVERSE_TEST_CHECK(out.largestChunk && out.largestChunk <= PersistentEcsRegistry::kMaxPayload);
            const auto saved = sim.serialize();
            out.saveBytes = saved.size();
            sim.loadState(base);
            AIVERSE_TEST_CHECK(!saved.empty() && sim.deserialize(saved) && sim.checksum() == out.expected);
            sim.loadState(base);
            schedule(sim, action, groups);
            auto requests = count(sim, steps);
            out.calls = requests.calls;
            out.bytes = requests.bytes;
            AIVERSE_TEST_CHECK(sim.checksum() == out.expected);
        }
        // Rotate the starting row. Exclude restore, submission and checksums from every timed window.
        for (unsigned r = 0; r < repeats; ++r) {
            for (size_t j = 0; j < samples.size(); ++j) {
                const auto i = (j + r) % samples.size();
                auto& out = samples[i];
                sim.loadState(base);
                schedule(sim, rows[i].action, groups);
                const auto begin = std::clock();
                for (unsigned t = 0; t < steps; ++t) {
                    const auto start = Clock::now();
                    sim.step();
                    out.wall[r * steps + t] = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
                }
                const auto end = std::clock();
                AIVERSE_TEST_CHECK(begin != std::clock_t(-1) && end >= begin);
                out.cpu += end - begin;
                AIVERSE_TEST_CHECK(sim.checksum() == out.expected);
            }
        }
        for (size_t i = 0; i < samples.size(); ++i) {
            auto& out = samples[i];
            std::sort(out.wall.begin(), out.wall.end());
            std::cout << "scale groups=" << n << " row=" << rows[i].name << " commands=" << out.commands
                      << " cpu_us_step=" << 1e6 * out.cpu / CLOCKS_PER_SEC / out.wall.size()
                      << " cpu_delta_us_step=" << 1e6 * (double(out.cpu) - double(samples[0].cpu)) / CLOCKS_PER_SEC / out.wall.size()
                      << " p95_ns=" << out.wall[(95 * out.wall.size()+99)/100 - 1]
                      << " max_ns=" << out.wall.back()
                      << " late=" << std::count_if(out.wall.begin(), out.wall.end(), [&](auto ns){return ns > tickNs;})
                      << " save_bytes=" << out.saveBytes << " largest_chunk=" << out.largestChunk;
#ifndef WORKSHOP_BENCH_TSAN
            std::cout << " new_calls=" << out.calls << " new_bytes=" << out.bytes;
#endif
            std::cout << '\n';
        }
    }
    std::cout << "PASS 36 scale cases, effects, access audit, persistent chunks, saves and replayed checksums\n";
}
} // namespace workshop_scale
