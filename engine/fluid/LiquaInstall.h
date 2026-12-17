#pragma once
// Registers the LIQUA components with the persistent ECS registry and adds the "liqua.step" system.
// Call once in the authoritative Simulation::setup phase, before the registry seals.
#include "LiquaEcs.h"
#include "engine/sim/Simulation.h"

namespace aiverse::fluid {

// `substep` (optional) is asked once per tick for the substep runner (empty: every substep on the CPU); a host with
// a compute device returns one that runs the GPU twin (GameCore: LiquaGpuStep.h). Results do not depend on it.
inline void install(Simulation& sim, std::function<LiquaSubstep()> substep = {}) {
    sim.registerPersistentComponent<LiquaVolume>("liqua.volume", 5);
    sim.registerPersistentComponentMigration<LiquaVolume>("liqua.volume", 4, [](Archive& a, LiquaVolume& v) { ioLiquaVolumeV4(a, v); });
    sim.registerPersistentComponentMigration<LiquaVolume>("liqua.volume", 3, [](Archive& a, LiquaVolume& v) { ioLiquaVolumeV3(a, v); });
    sim.registerPersistentComponentMigration<LiquaVolume>("liqua.volume", 1, [](Archive& a, LiquaVolume& v) { ioLiquaVolumeV1(a, v); });
    sim.registerPersistentComponentMigration<LiquaVolume>("liqua.volume", 2, [](Archive& a, LiquaVolume& v) { ioLiquaVolumeV2(a, v); });
    sim.registerPersistentComponent<LiquaEmitterLink>("liqua.emitter", 1);
    sim.registerPersistentComponent<LiquaDrainLink>("liqua.drain", 1);
    sim.registerPersistentComponent<LiquaBodyLink>("liqua.body", 1);
    sim.registerPersistentComponent<LiquaLook>("liqua.look", 3);
    sim.registerPersistentComponentMigration<LiquaLook>("liqua.look", 2, ioLiquaLookV2);
    sim.registerPersistentComponentMigration<LiquaLook>("liqua.look", 1, [](Archive& a, LiquaLook& l) { ioLiquaLookV1(a, l); });
    sim.addSystem(SystemAccess::named("liqua.step")
        .read<WorldTransform>().write<LiquaVolume, LiquaBodyLink, LiquaEmitterLink, LiquaDrainLink>(), [substep = std::move(substep), work = FlipWork<Real>{}](Simulation& s) mutable {
        stepVolumes(s.world(), substep ? substep() : LiquaSubstep{}, &work);
    });
}

} // namespace aiverse::fluid
