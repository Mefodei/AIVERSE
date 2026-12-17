// Fog memory demo (docs/fog-of-war.md): a scripted tour that shows the engine's fog memory. The scout looks at the
// fort and comes home; while nobody of player 1 watches, the fort's tower falls. Player 1 still sees the tower and
// the barracks as ghosts. Then two grunts attack the barracks ghost (they walk to where it was seen and attack it
// for real once it is in sight) and two attack the tower ghost (they find it gone and the order ends).
// Project C++ module (docs/native-modules.md); the engine owns memory and orders, this only issues commands.
#include "engine/game/GameCore.h"
#include "engine/game/NativeSystem.h"
#include <memory>
#include <stdexcept>
#include <string>

namespace {
using namespace aiverse;
using namespace aiverse::game;

struct FogTour {
    struct State {
        int64_t barracks = 0, enemy = 2, grunt = 0, player = 1, scout = 0, tower = 0;
        int64_t step = 0, towerGen = 0, towerIndex = -1;
    };
    static void fields(auto& v, auto emit) {
        emit("barracks", v.barracks);
        emit("enemy", v.enemy);
        emit("grunt", v.grunt);
        emit("player", v.player);
        emit("scout", v.scout);
        emit("step", v.step, 0, 4);
        emit("tower", v.tower);
        emit("towerGen", v.towerGen, 0, UINT32_MAX);
        emit("towerIndex", v.towerIndex, -1, UINT32_MAX);
    }
    static SystemAccess tickAccess() { return nativeOpsAccess(NativeOps::Match | NativeOps::Units | NativeOps::World); }
    static void setup(Simulation& sim, State& v, const Json& config) {
        const auto& game = sim.module().as<const GameCore>();
        auto type = [&](const char* id) {
            const int t = game.rules().findType(id);
            if (t < 0) throw std::runtime_error(std::string("native module 'fogtour': unknown type ") + id);
            return int64_t(t);
        };
        v.player = config.getInt("player", 1);
        v.enemy = config.getInt("enemy", 2);
        v.scout = type("scout");
        v.grunt = type("grunt");
        v.barracks = type("barracks");
        v.tower = type("tower");
        v.step = 0;
        v.towerIndex = -1; v.towerGen = 0;
    }
    static void tick(Simulation& sim, State& v) {
        auto& game = sim.module().as<GameCore>();
        const auto me = uint8_t(v.player), foe = uint8_t(v.enemy);
        const int64_t t = int64_t(sim.tick()) / int64_t(sim.tickRate());   // whole seconds
        const int64_t step = v.step;
        const auto scouts = game.unitsOf(sim, me, int(v.scout));
        const auto grunts = game.unitsOf(sim, me, int(v.grunt));
        if (step == 0) {
            game.postMessage(sim, me, "The scout looks at the fort, then comes home.");
            if (!scouts.empty()) order(game, sim, me, kCmdMove, {scouts[0]}, kNullEntity, 33, 9);
            v.step = 1;
        } else if (step == 1 && t >= 7) {
            if (!scouts.empty()) order(game, sim, me, kCmdMove, {scouts[0]}, kNullEntity, 9, 21);
            v.step = 2;
        } else if (step == 2 && t >= 13) {   // the tower falls while player 1 does not see it
            const auto towers = game.unitsOf(sim, foe, int(v.tower));
            if (!towers.empty()) {
                v.towerIndex = int64_t(towers[0].index); v.towerGen = int64_t(towers[0].gen);
                game.dealDamage(sim, towers[0], Real::fromInt(1000000), 0, kNullEntity, 0);
            }
            game.postMessage(sim, me, "Out of sight, the fort's tower fell. You still see its ghost.");
            v.step = 3;
        } else if (step == 3 && t >= 17 && grunts.size() >= 4) {
            const auto barracks = game.unitsOf(sim, foe, int(v.barracks));
            const Entity tower{uint32_t(v.towerIndex), uint32_t(v.towerGen)};
            game.postMessage(sim, me, "Two grunts attack the barracks ghost, two the tower ghost.");
            if (!barracks.empty()) order(game, sim, me, kCmdAttack, {grunts[0], grunts[1]}, barracks[0], 34, 6);
            if (tower.index != UINT32_MAX) order(game, sim, me, kCmdAttack, {grunts[2], grunts[3]}, tower, 36, 12);
            v.step = 4;
        }
    }
private:
    static void order(GameCore& game, Simulation& sim, uint8_t player, uint16_t type, std::vector<Entity> units, Entity target, int x, int z) {
        Command c;
        c.tick = sim.tick(); c.player = player; c.type = type; c.units = std::move(units); c.target = target;
        c.point = Vec3{Real::fromInt(x), Real{}, Real::fromInt(z)};
        game.applyCommand(sim, c);
    }
};
} // namespace

std::unique_ptr<aiverse::game::NativeModule> createFogTour() { return NativeSystem::ported<FogTour>(); }
