#include "Lab.h"
#include <aiverselib/mechanics/PhysicalCommon.h>
#include <aiverselib/mechanics/portals-rewind/Palimpsest.h>
#include <cmath>

namespace lab {
namespace {
using namespace lib::mechanics;
struct Bridge {
    world::SpatialWorld space{};
    nav::NavLink link{4, {0_fx, 4_fx, 1_fx}, {6_fx, 4_fx, 1_fx}};
    uint64_t generation{};
    int64_t claim{};
    bool restored{};
};
StructurePiece deck() {
    StructurePiece part;
    part.id = 3;
    part.box = {{Real::fromRatio(-1,2), 3_fx, {}}, {Real::fromRatio(13,2), 4_fx, 2_fx}};
    return part;
}
StructureConfig rules() {
    StructureConfig config;
    config.debrisLifetime = UINT32_MAX;
    return config;
}
void setup(Simulation& sim) {
    auto& w = sim.world();
    const auto id = w.create();
    auto& bridge = w.add<Bridge>(id);
    auto& state = w.add<StructureState>(id);
    for (int i = 0; i < 2; ++i) {
        StructurePiece pier;
        pier.id = i + 1;
        pier.anchored = true;
        const auto x = i ? 6_fx : -1_fx;
        pier.box = {{x, {}, {}}, {x + 1_fx, 3_fx, 2_fx}};
        addPiece(state, pier);
        bridge.space.add({uint32_t(pier.id), pier.box});
    }
    addPiece(state, deck());
    bridge.space.add({3, deck().box});
    bridge.generation = bridge.space.colliderGeneration(3);
    w.add<PalimpsestHistory>(id, PalimpsestHistory{id, 3, 3600}).record(w, id, 0);
    sim.setCommandAccess(SystemAccess::named("lab.bridge").write<Bridge, StructureState>()
        .read<PalimpsestHistory>().hasOrderedEffects());
    sim.addSystem(SystemAccess::named("lab.debris").write<StructureState>().stage("motion"),
        [](Simulation& current) {
            current.world().eachExisting<StructureState>([&](Entity, StructureState& state) {
                const auto tick = current.tick() + 1;
                if (!state.debris.empty() && state.lastTick < tick)
                    (void)stepStructure(rules(), state, tick, current.dt(), {});
            });
        });
}
void act(Simulation& sim, int action) {
    auto& w = sim.world();
    w.eachExisting<Bridge>([&](Entity id, Bridge& bridge) {
        auto& state = w.get<StructureState>(id);
        if (!action) {
            if (!bridge.link.enabled || bridge.space.colliderGeneration(3) != bridge.generation) return;
            StructureDamage hit{1, {3_fx, Real::fromRatio(7,2), 1_fx},
                                Real::fromRatio(1,4), 200, {}};
            auto staged = state;
            const auto report = stepStructure(rules(), staged, sim.tick()+1,
                                              sim.dt(), std::span(&hit, 1));
            if (!report || report->spawned.size() != 1 ||
                !bridge.space.removeIfGeneration(3, bridge.generation)) return;
            state = std::move(staged);
            bridge.claim = report->spawned.front().id;
            bridge.link.enabled = false;
            bridge.restored = false;
            return;
        }
        const PalimpsestRequest request{id, 0, 3, bridge.claim, bridge.space.mutationVersion()};
        const auto result = confirmPalimpsestRestore<WorldCollision>(w, bridge.space, request,
            deck(), rules(), 3, bridge.link, [](const World& world, Entity owner, const DebrisBody& b) {
                const auto* part = world.tryGetConst<Bridge>(owner);
                return part && part->claim == b.id;
            });
        if (result.allowed()) {
            bridge.generation = bridge.space.colliderGeneration(3);
            bridge.claim = 0;
            bridge.restored = true;
        }
    });
}
std::string status(const World& world, bool ru) {
    Text text{"Мост цел. Снимок сохранён", "Bridge intact. Snapshot saved"};
    world.eachExistingConst<Bridge>([&](Entity, const Bridge& bridge) {
        if (!bridge.link.enabled) text = {"Пролёт упал. Маршрут закрыт", "Deck collapsed. Route closed"};
        if (bridge.restored) text = {"Пролёт восстановлен. Путь открыт", "Deck restored. Route open"};
    });
    return text.get(ru);
}
void draw(const World& world, Canvas& c) {
    world.eachExistingConst<Bridge>([&](Entity id, const Bridge& bridge) {
        const auto* state = world.tryGetConst<StructureState>(id);
        const bool intact = bridge.link.enabled;
        const auto accent = intact ? mint : coral;
        c.box(0,296,800,104,0x103659);
        for (int i = 0; i < 24; ++i) {
            const float x = float(std::fmod(113*i+36*c.seconds,850.)-50);
            c.box(x,303+(i*29)%90,20+i%6*7,3,i%4 ? 0x215781 : 0x488ba6,2);
        }
        for (int side : {0, 1}) {
            float x = side ? 590 : 130;
            c.box(x+9,138,80,209,0x071325,7);
            c.box(x,130,80,200,0x324d6b,6);
            c.box(x,132,13,195,0x547494,4);
            for (float y : {190.f, 245.f, 300.f}) c.box(x,y,80,6,0x203750);
            c.box(x-7,146,94,32,0x7994ad,5);
            c.box(x-7,170,94,8,0x152840,3);
            c.box(side ? 627 : 0,104,173,66,0x3e5770);
            c.box(side ? 627 : 0,104,173,8,0x95b5ce);
            c.disc(x+40,64,17,0x182b44);
            c.ring(x+40,64,13,accent,4);
            c.disc(x+40,64,6,accent);
        }
        float top = 104;
        if (!intact && !state->debris.empty())
            top += 54.f * float((3_fx - state->debris.begin()->second.box.min.y).toDouble());
        c.box(183,top+9,440,48,0x0b1c2b,5);
        c.box(180,top,440,48,intact ? 0x197c72 : 0x733e42,5);
        c.box(180,top,440,8,accent,3);
        for (int i=0; i<10; ++i) {
            const float x=180+44*i;
            c.line(x+3,top+43,x+22,top+12,accent,4);
            c.line(x+22,top+12,x+41,top+43,accent,4);
            c.disc(x+22,top+12,4,white);
        }
        if (!intact) {
            for (int x=190;x<605;x+=30) c.box(x,107,17,5,0x62859a,2);
            c.line(385,117,415,147,coral,6);
            c.line(415,117,385,147,coral,6);
        }
        c.label(400,60,intact ? c.tr("Путь открыт","Route open") : c.tr("Обрыв","Route blocked"),accent,30);
        c.box(266,337,268,44,ink,12);
        c.label(400,359,c.tr("Снимок сохранён","Snapshot saved"),white,24);
    });
}
} // namespace
const Exhibit palimpsest{"palimpsest", {"История моста","Bridge history"},
    {"Обрушьте пролёт и верните его из снимка. Течение реки не повернёт вспять.",
     "Drop the deck and restore it from a snapshot. The river keeps flowing."},
    {"Обрушить мост","Break bridge"},{"Вернуть пролёт","Restore deck"},setup,act,status,draw};
} // namespace lab
