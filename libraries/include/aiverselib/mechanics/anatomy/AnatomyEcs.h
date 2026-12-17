#pragma once
// anatomy-damage: optional shared ECS adapter over Simulation/World.
// Registers persistent v1 component ("anatomy.body") and queue ("anatomy.queue"),
// drains ordered commands against generation-safe Entity handles, and publishes
// read-only per-tick results with zero legacy module coupling.

#include "Anatomy.h"
#include "engine/sim/Simulation.h"
#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace aiverse::lib::mechanics {

inline constexpr uint32_t kAnatomyEcsSchemaVersion = 1;
inline constexpr std::size_t kAnatomyEcsMaxQueued = 4096;

// Immutable host-registered catalog of anatomy profiles (not serialized per tick).
struct AnatomyProfileRegistry {
    std::map<int64_t, AnatomyProfileDef> profiles;

    bool registerProfile(AnatomyProfileDef profile) {
        if (!AnatomyProfileValidator::validate(profile)) {
            return false;
        }
        const int64_t id = profile.id;
        profiles[id] = std::move(profile);
        return true;
    }

    const AnatomyProfileDef* find(int64_t profileId) const noexcept {
        const auto it = profiles.find(profileId);
        return it == profiles.end() ? nullptr : &it->second;
    }
};

// Persistent authoritative per-entity anatomy state.
struct AnatomyBodyComponent {
    AnatomyBodyState state;

    bool operator==(const AnatomyBodyComponent&) const = default;
};

struct AnatomyQueuedHit {
    Entity target = kNullEntity;
    uint64_t sequence = 0;
    AnatomyHitInput hit{};
};

struct AnatomyQueuedRepair {
    Entity target = kNullEntity;
    uint64_t sequence = 0;
    AnatomyRepairCommand command{};
};

// Persistent authoritative command queue drained once per deterministic tick.
struct AnatomyCommandQueue {
    uint64_t nextSequence = 1;
    std::vector<AnatomyQueuedHit> hits;
    std::vector<AnatomyQueuedRepair> repairs;
};

// Derived per-tick read-only event projection (cleared at each anatomy step).
struct AnatomyTickEventLog {
    uint32_t tick = 0;
    std::map<uint64_t, AnatomyStepResult> byEntityPacked;
};

inline void io(Archive& a, AnatomyBodyComponent& c) {
    a(c.state);
}

inline void io(Archive& a, AnatomyHitInput& h) {
    a(h.zoneId, h.damageType, h.amount, h.localPoint, h.direction,
      h.cutNormal, h.impulseScaleMilli, h.traumaAmountMilli, h.caliberRadiusMilli);
}

inline void io(Archive& a, AnatomyRepairCommand& r) {
    a(r.kind, r.zoneId, r.layerIndex, r.amount);
}

inline void io(Archive& a, AnatomyQueuedHit& q) {
    a(q.target, q.sequence, q.hit);
}

inline void io(Archive& a, AnatomyQueuedRepair& q) {
    a(q.target, q.sequence, q.command);
}

inline void io(Archive& a, AnatomyCommandQueue& q) {
    a(q.nextSequence);
    if (!a.writing()) {
        uint32_t hitCount = 0;
        a(hitCount);
        if (hitCount > kAnatomyEcsMaxQueued) {
            a.fail();
            return;
        }
        q.hits.resize(hitCount);
        for (auto& item : q.hits) {
            a(item);
        }
        uint32_t repairCount = 0;
        a(repairCount);
        if (repairCount > kAnatomyEcsMaxQueued) {
            a.fail();
            return;
        }
        q.repairs.resize(repairCount);
        for (auto& item : q.repairs) {
            a(item);
        }
    } else {
        uint32_t hitCount = static_cast<uint32_t>(
            std::min<std::size_t>(q.hits.size(), kAnatomyEcsMaxQueued));
        a(hitCount);
        for (uint32_t i = 0; i < hitCount; ++i) {
            a(q.hits[i]);
        }
        uint32_t repairCount = static_cast<uint32_t>(
            std::min<std::size_t>(q.repairs.size(), kAnatomyEcsMaxQueued));
        a(repairCount);
        for (uint32_t i = 0; i < repairCount; ++i) {
            a(q.repairs[i]);
        }
    }
}

class AnatomyEcsSystem final {
public:
    static void registerPersistence(Simulation& sim) {
        sim.registerPersistentComponent<AnatomyBodyComponent>(
            "anatomy.body", kAnatomyEcsSchemaVersion);
        sim.registerPersistentResource<AnatomyCommandQueue>(
            "anatomy.queue", kAnatomyEcsSchemaVersion);
    }

    static bool enqueueHit(World& world, Entity target, const AnatomyHitInput& hit) {
        auto* queue = world.resource<AnatomyCommandQueue>();
        if (!queue || !world.alive(target) || queue->hits.size() >= kAnatomyEcsMaxQueued) {
            return false;
        }
        queue->hits.push_back({target, queue->nextSequence++, hit});
        return true;
    }

    static bool enqueueRepair(World& world, Entity target, const AnatomyRepairCommand& cmd) {
        auto* queue = world.resource<AnatomyCommandQueue>();
        if (!queue || !world.alive(target) || queue->repairs.size() >= kAnatomyEcsMaxQueued) {
            return false;
        }
        queue->repairs.push_back({target, queue->nextSequence++, cmd});
        return true;
    }

    template <class OnResult>
    static void addSystem(Simulation& sim, std::string name, OnResult&& onResult) {
        sim.addSystem(
            SystemAccess::named(std::move(name))
                .write<AnatomyBodyComponent>()
                .readResource<AnatomyProfileRegistry>()
                .writeResource<AnatomyCommandQueue>()
                .writeResource<AnatomyTickEventLog>()
                .hasOrderedEffects()
                .stage("combat"),
            [callback = std::forward<OnResult>(onResult)](Simulation& current) mutable {
                stepSimulationTick(current, callback);
            });
    }

private:
    struct EntityBatch {
        Entity entity = kNullEntity;
        std::vector<std::pair<uint64_t, AnatomyHitInput>> hits;
        std::vector<std::pair<uint64_t, AnatomyRepairCommand>> repairs;
    };

    static std::map<uint64_t, EntityBatch> collectEntityBatches(
        const World& world,
        std::vector<AnatomyQueuedHit>& drainedHits,
        std::vector<AnatomyQueuedRepair>& drainedRepairs) {
        std::map<uint64_t, EntityBatch> batches;
        for (const auto& item : drainedHits) {
            if (!world.alive(item.target)) {
                continue;
            }
            auto& b = batches[item.target.packed()];
            b.entity = item.target;
            b.hits.emplace_back(item.sequence, item.hit);
        }
        for (const auto& item : drainedRepairs) {
            if (!world.alive(item.target)) {
                continue;
            }
            auto& b = batches[item.target.packed()];
            b.entity = item.target;
            b.repairs.emplace_back(item.sequence, item.command);
        }
        return batches;
    }

    template <class Callback>
    static void stepSimulationTick(Simulation& current, Callback& callback) {
        World& world = current.world();
        const auto* registry = world.resourceConst<AnatomyProfileRegistry>();
        auto* queue = world.resource<AnatomyCommandQueue>();
        auto* log = world.resource<AnatomyTickEventLog>();
        if (!registry || !queue) {
            return;
        }

        const uint32_t tick = static_cast<uint32_t>(current.tick());
        if (log) {
            log->tick = tick;
            log->byEntityPacked.clear();
        }

        std::vector<AnatomyQueuedHit> drainedHits;
        std::vector<AnatomyQueuedRepair> drainedRepairs;
        drainedHits.swap(queue->hits);
        drainedRepairs.swap(queue->repairs);
        if (drainedHits.empty() && drainedRepairs.empty()) {
            return;
        }

        auto batches = collectEntityBatches(world, drainedHits, drainedRepairs);
        AnatomyDamagePipeline pipeline;
        for (auto& [packed, batch] : batches) {
            processEntityBatch(current, world, *registry, log, pipeline, packed, batch, callback);
        }
    }

    template <class Callback>
    static void processEntityBatch(Simulation& current,
                                   World& world,
                                   const AnatomyProfileRegistry& registry,
                                   AnatomyTickEventLog* log,
                                   const AnatomyDamagePipeline& pipeline,
                                   uint64_t packed,
                                   EntityBatch& batch,
                                   Callback& callback) {
        auto* comp = world.tryGet<AnatomyBodyComponent>(batch.entity);
        if (!comp) {
            return;
        }
        const auto* profile = registry.find(comp->state.profileId);
        if (!profile) {
            return;
        }

        std::sort(batch.hits.begin(), batch.hits.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
        std::sort(batch.repairs.begin(), batch.repairs.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });

        std::vector<AnatomyHitInput> orderedHits;
        orderedHits.reserve(batch.hits.size());
        for (const auto& pair : batch.hits) {
            orderedHits.push_back(pair.second);
        }
        std::vector<AnatomyRepairCommand> orderedRepairs;
        orderedRepairs.reserve(batch.repairs.size());
        for (const auto& pair : batch.repairs) {
            orderedRepairs.push_back(pair.second);
        }

        const auto res = pipeline.step(*profile, comp->state, static_cast<uint32_t>(current.tick()),
                                       orderedHits, orderedRepairs);
        if (!res) {
            return;
        }
        if (log) {
            log->byEntityPacked[packed] = *res;
        }
        callback(current, batch.entity, *res);
    }
};

} // namespace aiverse::lib::mechanics
