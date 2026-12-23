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
void draw(const World& world, Set& s) {
    world.eachExistingConst<Bridge>([&](Entity id, const Bridge& bridge) {
        const auto* state = world.tryGetConst<StructureState>(id);
        const bool intact = bridge.link.enabled;
        const Paint accent{intact ? mint : coral, .6f};
        const Set::Place middle(s, Set::at({-3.75f, 0, -1.2f}, 0, 1.25f)); // the span is 6 m, piers at 0 and 6
        // The river never stops: neither damage nor the snapshot touches it.
        s.box({3, .02f, 1}, {5.6f, .12f, 9.f}, {0x3d86ad, .08f, 1, .9f});
        for (int i = 0; i < 26; ++i) {
            const float z = -3.3f + float(std::fmod(1.7 * i + s.seconds * (.9 + .05 * (i % 5)), 8.4)), x = .45f + .2f * float((i * 11) % 26);
            s.ellipsoid({x, .085f, z}, {.045f, .02f, .32f}, {0xd8f1ff, .25f});
        }
        for (float x : {-.35f, 6.35f}) for (int i = 0; i < 9; ++i) // stones of the banks
            s.ellipsoid({x + .12f * std::sin(float(i) * 7), .08f, -3.2f + float(i) * 1.02f}, {.32f, .22f, .42f}, i % 2 ? stone : slate);
        for (float side : {-1.f, 1.f}) {
            const float x = side < 0 ? -.5f : 6.5f;
            for (int i = 0; i < 6; ++i) s.box({x, .25f + .5f * float(i), 1}, {1.f - .02f * float(i % 2), .48f, 2.05f - .04f * float(i % 2)}, i % 2 ? stone : 0x7b7f8a);
            s.box({x + side * 1.6f, 3.5f, 1}, {4.2f, 1.f, 2.2f}, slate, 0, .08f); // road to the span
            s.box({x + side * 2.6f, 1.5f, 1}, {1.2f, 3.f, 1.6f}, 0x6b7280);
            for (float z : {.15f, 1.85f}) {
                s.rod({x + side * .6f, 4, z}, {x + side * .6f, 5.f, z}, .06f, ink);
                s.ball({x + side * .6f, 5.1f, z}, .16f, accent);
            }
        }
        const auto deck = [&](float top, bool ghost) {
            const Paint body{ghost ? mint : 0x2c9486u, ghost ? .3f : 0, ghost ? .16f : 1};
            s.box({3, top - .14f, 1}, {6.9f, .26f, 2.f}, body);
            if (ghost) return;
            for (float z : {.08f, 1.92f}) for (int i = 0; i < 8; ++i) {
                const float x = -.2f + .8f * float(i);
                s.rod({x, top - .95f, z}, {x + .4f, top - .2f, z}, .045f, steel);
                s.rod({x + .4f, top - .2f, z}, {x + .8f, top - .95f, z}, .045f, steel);
                s.rod({x + .4f, top, z}, {x + .4f, top + .5f, z}, .035f, steel);
            }
            for (float z : {.08f, 1.92f}) { s.rod({-.2f, top - .95f, z}, {6.2f, top - .95f, z}, .055f, steel); s.rod({-.2f, top + .5f, z}, {6.2f, top + .5f, z}, .045f, amber); }
        };
        float top = 4;
        if (!intact && !state->debris.empty()) top = 1 + num(state->debris.begin()->second.box.min.y);
        deck(intact ? 4.f : top, false);
        if (!intact) deck(4, true); // the snapshot
    });
}
} // namespace
const Exhibit palimpsest{"palimpsest", {"История моста","Bridge history"},
    {"Обрушьте пролёт и верните его из снимка. Течение реки не повернёт вспять.",
     "Drop the deck and restore it from a snapshot. The river keeps flowing."},
    {"Обрушить мост","Break bridge"},{"Вернуть пролёт","Restore deck"},setup,act,status,draw};
} // namespace lab
