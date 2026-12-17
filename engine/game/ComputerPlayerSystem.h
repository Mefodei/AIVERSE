#pragma once
#include "ComputerPlayer.h"

namespace aiverse::game {

// A single invocation borrows the seat component. Never keep this across
// structural changes, a snapshot boundary or an asynchronous job.
struct ComputerPlayerSystem {
    uint8_t player_;
    ComputerPlayerState& memory;
    using StuckBuild = ComputerPlayerState::StuckBuild;

    void updateBuiltin(Simulation& sim, GameCore& module);
    void economy(Simulation& sim, GameCore& m);
    void military(Simulation& sim, GameCore& m);
    void garrisonPlay(Simulation& sim, GameCore& m);
    void special(Simulation& sim, GameCore& m);   // deploy, sidebar placement, claims, auto-build, upgrades, research
    void dungeon(Simulation& sim, GameCore& m);   // mark digs toward objectives, paint rooms
    void settlers(Simulation& sim, GameCore& m);  // roads to buildings, production chains
    void mech(Simulation& sim, GameCore& m);      // agent-mech (MechAI.cpp): retreat the wounded, man bunkers, ...
    void mechEconomy(Simulation& sim, GameCore& m);   // market, trade carts, hero items, merges
    void originals(Simulation& sim, GameCore& m); // ComputerPlayerOriginals.cpp: hero skills, crews, garrison upgrades
    void fidelity(Simulation& sim, GameCore& m);  // ComputerPlayerFidelity.cpp: concrete slabs, traps
    // agent-ai-terrain (ComputerPlayerTactics.cpp): terrain-aware army control, build spots, stuck builders, planets
    void tactics(Simulation& sim, GameCore& m, std::vector<Entity>& idleArmy, std::vector<Entity>& army, bool defend);
    void applyRulesConfig(Simulation& sim, GameCore& m);
    void ensureTerrain(Simulation& sim, GameCore& m);
    bool findSpot(Simulation& sim, GameCore& m, uint16_t type, Vec3 near, int radius, Vec3& out, bool defensive);
    void watchBuilders(Simulation& sim, GameCore& m);
    bool buildTowers(Simulation& sim, GameCore& m);
    int pickUnit(Simulation& sim, GameCore& m, const std::vector<uint16_t>& opts);
    static Real structureDps(const Rules& R, const UnitType& u, const UnitType& s);
    int materialProducer(Simulation& sim, GameCore& m, const std::vector<int>& count, int mode);
    bool waitForArmyProducer(Simulation& sim, GameCore& m, const std::vector<int>& count, int workers);
    struct SiegeGoal { int kind = 0, index = -1; };   // 1: build structure type, 2: research tech
    SiegeGoal siegeGoal(Simulation& sim, GameCore& m, const std::vector<int>& count);
    bool planetOps(Simulation& sim, GameCore& m, std::vector<Entity>& idleArmy);
    void refreshBases(Simulation& sim, GameCore& m);
    bool expand(Simulation& sim, GameCore& m, const std::vector<int>& count);   // a dropoff at the next resource when the near ones are gone
    bool build(Simulation& sim, GameCore& m, uint16_t type, int depth = 0, const Vec3* at = nullptr);
    bool train(Simulation& sim, GameCore& m, uint16_t type); // from any idle producer
    void send(Simulation& sim, Command c);
    bool mechTurnAI(Simulation& sim, GameCore& m);
    void markNoSpot(Simulation& sim, uint16_t type);
    bool noSpot(Simulation& sim, uint16_t type) const;
};

} // namespace aiverse::game
