#pragma once
// Stage 4: Live world integration between ARCHON BridgeGenerator, NEREID water
// (WaterFlowObstructionComponent for river piers & cutwaters, WaterBuoyancyComponent
// for floating pontoons), TerraWeave terrain probes, and RoadNetwork drawbridges.
// Pure engine-layer ECS adapter (no GPU, Studio, or game module dependencies).
#include "engine/roads/RoadNet.h"
#include "engine/toolkit/BridgeGenerator.h"
#include "engine/world/nereid/NereidBuoyancySystems.h"
#include "engine/world/nereid/NereidFlowObstacles.h"
#include "engine/world/nereid/NereidWaterSystems.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <vector>

namespace aiverse::building {

struct BridgeNereidBinding {
    uint64_t bridgeId = 0;
    std::vector<Entity> pierObstacleEntities;
    std::vector<Entity> pontoonEntities;
};

namespace bridgeWorldDetail {
inline Real toFx(float m) {
    return Real::fromRatio(int64_t(std::llround(double(m) * 1000.0)), 1000);
}
// Rotates a local bridge point (x along [0..L], z along [0..W]) by yaw quarter-turns + worldOrigin.
inline Vec3 bridgePointToWorld(float x, float y, float z, float L, float W, Vec3 worldOrigin, uint32_t yaw) {
    float wx = x, wz = z;
    switch (yaw & 3u) {
        case 1: wx = W - z; wz = x; break;
        case 2: wx = L - x; wz = W - z; break;
        case 3: wx = z; wz = L - x; break;
        default: break;
    }
    return {worldOrigin.x + toFx(wx), worldOrigin.y + toFx(y), worldOrigin.z + toFx(wz)};
}
} // namespace bridgeWorldDetail

// Spawns deterministic NEREID ECS water entities for a generated bridge:
//  - Every pier intersecting water receives a WaterFlowObstructionComponent so
//    sampleWater() deflects river currents around pier shafts & hydrodynamic cutwaters.
//  - Every floating pontoon receives WaterProbeComponent + WaterContactComponent +
//    WaterBuoyancyComponent + WaterVelocityInputComponent + WaterForceComponent.
inline BridgeNereidBinding attachBridgeToNereid(
    World& world, Entity waterBody, const aiverse::lib::systems::GeneratedBridge& bridge,
    Vec3 worldOrigin, uint64_t bridgeId, uint32_t yaw = 0) {
    using namespace aiverse::lib::nereid;
    BridgeNereidBinding binding;
    binding.bridgeId = bridgeId ? bridgeId : 1ull;
    if (!bridge) return binding;

    const float L = bridge.structure.constructionSize.width;
    const float W = bridge.structure.constructionSize.depth;

    if (waterBody.valid() && world.alive(waterBody)) {
        for (size_t i = 0; i < bridge.piers.size(); ++i) {
            const auto& pier = bridge.piers[i];
            if (!pier.inWater) continue;
            const Vec3 pos = bridgeWorldDetail::bridgePointToWorld(
                pier.x, 0.f, pier.z, L, W, worldOrigin, yaw);
            const Entity e = world.create();
            WaterFlowObstructionComponent obs;
            obs.waterBody = waterBody;
            obs.center = {pos.x, pos.z};
            obs.radius = bridgeWorldDetail::toFx(std::clamp(std::max(pier.width, pier.length * 0.5f), 0.35f, 30.f));
            obs.bottomY = worldOrigin.y + bridgeWorldDetail::toFx(pier.bottomY);
            obs.topY = worldOrigin.y + bridgeWorldDetail::toFx(pier.topY);
            if (obs.topY <= obs.bottomY) obs.topY = obs.bottomY + 1_fx;
            obs.permeabilityPermille = 50u;                        // solid masonry/concrete pier
            obs.deflectionPermille = pier.hasCutwater ? 850u : 600u; // pointed cutwaters cleanly split current
            obs.sourceKey = (binding.bridgeId << 16) | (uint64_t(i) + 1ull);
            obs.enabled = true;
            world.add<WaterFlowObstructionComponent>(e, obs);
            binding.pierObstacleEntities.push_back(e);
        }
    }

    for (size_t i = 0; i < bridge.pontoons.size(); ++i) {
        const auto& pt = bridge.pontoons[i];
        const Vec3 pos = bridgeWorldDetail::bridgePointToWorld(
            pt.x, pt.y - pt.draft * 0.5f, pt.z, L, W, worldOrigin, yaw);
        const Entity e = world.create();
        world.add<WaterProbeComponent>(e, WaterProbeComponent{pos});
        world.add<WaterContactComponent>(e, WaterContactComponent{});
        WaterBuoyancyComponent buoy;
        buoy.buoyancyAcceleration = bridgeWorldDetail::toFx(std::clamp(pt.buoyancyAccel, 1.f, 100.f));
        buoy.linearDrag = Real::fromRatio(5, 2); // moored pontoon damping in river current
        buoy.immersionHeight = bridgeWorldDetail::toFx(std::clamp(pt.immersionHeight, 0.25f, 10.f));
        buoy.enabled = true;
        world.add<WaterBuoyancyComponent>(e, buoy);
        world.add<WaterVelocityInputComponent>(e, WaterVelocityInputComponent{});
        world.add<WaterForceComponent>(e, WaterForceComponent{});
        binding.pontoonEntities.push_back(e);
    }

    return binding;
}

inline void detachBridgeFromNereid(World& world, BridgeNereidBinding& binding) {
    for (Entity e : binding.pierObstacleEntities)
        if (world.alive(e)) world.destroy(e);
    for (Entity e : binding.pontoonEntities)
        if (world.alive(e)) world.destroy(e);
    binding.pierObstacleEntities.clear();
    binding.pontoonEntities.clear();
}

// Queries live NEREID water and TerraWeave terrain elevation along [bankA, bankB]
// to construct a physically grounded BridgeSpec ready for generateBridge().
struct RiverBridgePlacement {
    aiverse::lib::systems::BridgeSpec spec;
    Vec3 worldOrigin{};
    Entity waterBody = kNullEntity;
    float riverbedMinY = 0.f;
    float waterSurfaceY = 0.f;
    bool overWater = false;
};

inline RiverBridgePlacement buildBridgeSpecFromWaterAndTerrain(
    const World& world, Vec3 bankA, Vec3 bankB,
    aiverse::lib::systems::BridgeScheme scheme,
    aiverse::lib::systems::BridgeMaterialSystem material,
    float widthM, float clearanceAboveWaterM,
    const std::function<float(float, float)>& terrainHeightAt) {
    using namespace aiverse::lib::nereid;
    RiverBridgePlacement out;
    const float ax = float(bankA.x.toDouble()), az = float(bankA.z.toDouble());
    const float bx = float(bankB.x.toDouble()), bz = float(bankB.z.toDouble());
    const float len = std::max(12.f, std::hypot(bx - ax, bz - az));

    const float bankAY = terrainHeightAt ? terrainHeightAt(ax, az) : float(bankA.y.toDouble());
    const float bankBY = terrainHeightAt ? terrainHeightAt(bx, bz) : float(bankB.y.toDouble());
    float minBed = std::min(bankAY, bankBY);
    float maxWaterY = -1e9f;
    Entity waterEntity = kNullEntity;

    constexpr int kSamples = 16;
    for (int i = 0; i <= kSamples; ++i) {
        const float t = float(i) / float(kSamples);
        const float sx = ax + (bx - ax) * t;
        const float sz = az + (bz - az) * t;
        if (terrainHeightAt) minBed = std::min(minBed, terrainHeightAt(sx, sz));
        const WaterSample ws = sampleWater(world, {bridgeWorldDetail::toFx(sx), bridgeWorldDetail::toFx(minBed), bridgeWorldDetail::toFx(sz)});
        if (ws.found) {
            const float sy = float(ws.surfaceY.toDouble());
            if (sy > maxWaterY) { maxWaterY = sy; waterEntity = ws.body; }
            minBed = std::min(minBed, float(ws.bottomY.toDouble()));
        }
    }

    out.waterBody = waterEntity;
    out.overWater = waterEntity.valid();
    out.riverbedMinY = minBed;
    out.waterSurfaceY = out.overWater ? maxWaterY : minBed;
    out.worldOrigin = {bankA.x, bridgeWorldDetail::toFx(minBed), bankA.z};

    const float desiredDeckY = std::max(std::max(bankAY, bankBY),
        out.overWater ? (out.waterSurfaceY + std::max(2.2f, clearanceAboveWaterM)) : (minBed + 4.0f));
    out.spec.scheme = scheme;
    out.spec.material = material;
    out.spec.length = std::clamp(len, 12.f, 320.f);
    out.spec.width = std::clamp(widthM, 4.f, 36.f);
    out.spec.deckHeight = std::clamp(desiredDeckY - minBed, 2.5f, 45.f);
    out.spec.waterLevel = out.overWater ? std::max(0.1f, out.waterSurfaceY - minBed) : 0.f;
    out.spec.footingDepth = 2.0f;
    return out;
}

// Updates a movable drawbridge edge in a RoadNetwork and returns whether vehicles may cross.
inline bool setRoadDrawbridgeOpen(aiverse::roads::RoadNetwork& net, int32_t edgeId, Real openFraction) {
    const int idx = net.edgeIndex(edgeId);
    if (idx < 0) return false;
    auto& br = net.edges[size_t(idx)].bridge;
    br.openFraction = fxClamp(openFraction, Real{}, Real::fromInt(1));
    return br.passable();
}

} // namespace aiverse::building
