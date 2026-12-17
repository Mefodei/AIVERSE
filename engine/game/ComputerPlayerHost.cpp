// Stable controller host and archive; independent of the built-in AI policy.
#include "ComputerPlayerSystem.h"
#include "ComputerPlayerTerrain.h"
#include "../core/Archive.h"
#include "../sim/LocalInputHistory.h"

namespace aiverse::game {
bool applyAIPreset(AIConfig& c, const std::string& p) {
    if (p == "easy") { c.thinkTicks = 30; c.workersPerBase = 10; c.firstAttackArmy = 12; c.aggression = Real::fromRatio(3, 4); }
    else if (p == "hard") { c.thinkTicks = 5; c.workersPerBase = 18; c.firstAttackArmy = 6; c.maxAttackArmy = 24; }
    else if (p == "rush") { c.thinkTicks = 6; c.firstAttackArmy = 4; c.armyGrowth = 2; c.aggression = Real::fromRatio(3, 2); }
    else if (p == "defender") { c.firstAttackArmy = 14; c.maxAttackArmy = 24; c.towers = 3; c.aggression = Real::fromRatio(3, 4); }
    else if (p == "economist") { c.workersPerBase = 22; c.firstAttackArmy = 16; c.maxAttackArmy = 28; }
    else if (p != "normal") return false;
    return true;
}

namespace {
void carryInputs(const World& source, World& prediction) {
    prediction.pool<ComputerPlayerState>().clear();
    source.eachExistingConst<ComputerPlayerState>([&](Entity seat, const ComputerPlayerState& state) {
        if (prediction.has<PlayerInfo>(seat)) prediction.add<ComputerPlayerState>(seat, state);
    });
    prediction.setResource<LocalInputHistory>(LocalInputHistory{carryInputs});
}

ComputerPlayerState& install(World& world, Entity seat, ComputerPlayerState state) {
    if (!world.resourceConst<LocalInputHistory>())
        world.setResource<LocalInputHistory>(LocalInputHistory{carryInputs});
    return world.add<ComputerPlayerState>(seat, std::move(state));
}

void stateIo(Archive& a, uint8_t player, ComputerPlayerState& memory, const AIControllerKind* expected) {
    uint32_t version = 4;
    io(a, version);
    if (version < 1 || version > 4) { a.fail(); return; }
    uint64_t rs = memory.rng.state(), ri = memory.rng.inc();
    io(a, rs); io(a, ri);
    if (!a.writing()) memory.rng.restore(rs, ri);
    uint8_t storedPlayer = player;
    io(a, storedPlayer);
    if (!a.ok() || storedPlayer != player || ri != (uint64_t(player) * 2 + 1)) { a.fail(); return; }
    io(a, memory.next); io(a, memory.wave); io(a, memory.lastBuildTick); io(a, memory.lastTechTick); io(a, memory.saveForWorkers);
    io(a, memory.lastDungeonTick); io(a, memory.lastSkillTick); io(a, memory.savingFor); io(a, memory.savingUntil); io(a, memory.lastSettlersTick);
    io(a, memory.lastMechTick); io(a, memory.turnActed);
    io(a, memory.rallyTick); io(a, memory.lastSiteTick); io(a, memory.allInTick); io(a, memory.spotRetryTick); io(a, memory.expandTick); io(a, memory.rebalanceTick); io(a, memory.raided); io(a, memory.hadStructure);
    io(a, memory.home); io(a, memory.enemyHome); io(a, memory.hasHome); io(a, memory.hasEnemy); io(a, memory.homeCell); io(a, memory.enemyCell);
    io(a, memory.mainRoute); io(a, memory.altRoute); io(a, memory.routeTick); io(a, memory.routeEnemyCell); io(a, memory.rally); io(a, memory.hasRally);
    io(a, memory.chokeCell); io(a, memory.watchCell); io(a, memory.wave_units); io(a, memory.scouts); io(a, memory.waypoints);
    uint64_t wp = memory.wp; io(a, wp); if (!a.writing()) memory.wp = size_t(wp);
    io(a, memory.wpTick); io(a, memory.waveTick); io(a, memory.holdUntil); io(a, memory.waveStart); io(a, memory.waveEnemyStructs); io(a, memory.waveTarget);
    io(a, memory.escalation); io(a, memory.failedWaves); io(a, memory.lastKillTick); io(a, memory.lastEscalateTick); io(a, memory.scoutTick); io(a, memory.enemyStructsSeen);
    uint32_t n = a.count(memory.buildWatch.size(), 8);
    if (!a.writing()) memory.buildWatch.assign(n, ComputerPlayerState::StuckBuild{});
    for (uint32_t i = 0; i < n && a.ok(); ++i) { io(a, memory.buildWatch[i].entity); io(a, memory.buildWatch[i].since); io(a, memory.buildWatch[i].point); io(a, memory.buildWatch[i].progress); }
    io(a, memory.waveCentre); io(a, memory.waveMoveTick);
    io(a, memory.badSpots); io(a, memory.invaders); io(a, memory.invadeBody); io(a, memory.invasions); io(a, memory.invadeTick); io(a, memory.enemyOffBody);
    if (version >= 2) {   // the terrain analysis' walkable mask from match start (neutral blockers may be gone by now)
        // A freshly restored bot may be saved again before its terrain cache is rebuilt.
        std::vector<uint8_t> pass = a.writing() ? (memory.terr ? memory.terr->pass : memory.savedPass) : std::vector<uint8_t>{};
        io(a, pass);
        if (!a.writing()) { memory.savedPass = std::move(pass); memory.terr.reset(); }
    }
    if (version >= 3) io(a, memory.noSpot);
    if (version >= 4) {   // controller of a registered kind (rules ai.controller)
        bool has = memory.ctl.has_value();
        io(a, has);
        if (has) {
            std::string kind = a.writing() ? memory.ctlKind : std::string();
            io(a, kind);   // the controller kind's name: a save restores into the same kind
            if (!a.ok() || !expected || expected->name != kind) { a.fail(); return; }
            if (!a.writing()) {
                memory.ctl = expected->create(player, 0);
                memory.ctlKind = kind;
            }
            if (!expected->archive(a, memory.ctl, player)) a.fail();
        } else if (!a.writing()) memory.ctl.reset();
    }
}
} // namespace

void ComputerPlayer::update(Simulation& sim) const {
    auto* m = sim.module().getIf<GameCore>();
    if (!m || m->systems() || m->rules().scriptedAI) return;
    const Entity seat = sim.playerEntity(player_);
    if (!seat.valid()) return;
    auto& w = sim.world();
    const auto* previous = w.tryGetConst<ComputerPlayerState>(seat);
    const auto* kind = m->aiKind();
    // Query before borrowing mutable storage to avoid detaching COW pages
    // between decisions. Registered controllers maintain their own clock.
    if (!kind && previous && sim.tick() < previous->next) return;
    auto& state = previous ? w.get<ComputerPlayerState>(seat)
                           : install(w, seat, ComputerPlayerState(player_, seed_, cfg_));
    if (kind) {
        if (!state.ctl.has_value()) {
            state.ctl = kind->create(player_, state.rng.state());
            state.ctlKind = kind->name;
        }
        kind->update(sim, state.ctl);
        return;
    }
    ComputerPlayerSystem{player_, state}.updateBuiltin(sim, *m);
}

std::string ComputerPlayer::saveState(const Simulation& sim) const {
    std::string out;
    Archive a(&out);
    const auto* memory = sim.world().tryGetConst<ComputerPlayerState>(sim.playerEntity(player_));
    // Archive writes through non-const references. Snapshot a single value
    // so even third-party controller writers cannot change the live seat.
    auto copy = memory ? *memory : ComputerPlayerState(player_, seed_, cfg_);
    const auto* m = sim.module().getIf<const GameCore>();
    stateIo(a, player_, copy, m ? m->aiKind() : nullptr);
    return a.ok() ? out : std::string{};
}

bool ComputerPlayer::loadState(Simulation& sim, const std::string& bytes) const {
    auto* m = sim.module().getIf<GameCore>();
    const Entity seat = sim.playerEntity(player_);
    if (!m || !seat.valid()) return false;
    ComputerPlayerState candidate(player_, seed_, cfg_);
    Archive a(bytes);
    stateIo(a, player_, candidate, m->aiKind());
    if (!a.ok() || a.remaining()) return false;
    if (!m->systems() && !m->rules().scriptedAI)
        install(sim.world(), seat, std::move(candidate));
    return true;
}

void ComputerPlayer::release(Simulation& sim) const {
    sim.world().remove<ComputerPlayerState>(sim.playerEntity(player_));
}

} // namespace aiverse::game
