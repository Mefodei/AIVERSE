#pragma once
// Unified polymorphic target interface for the Schism showcase range.
// Allows SpasBallistics, SpasDemoHud, RangeTargetSpawner, and SpasSmokeRunner
// to handle VIVID Humanoids, Combat Mechs, 8-Legged Spiders, and Destructible
// Glass/Wall props uniformly without archetype-specific branching.

#include "SpasArmoryTypes.h"
#include "VividEnemyTypes.h"
#include "engine/render/Renderer3D.h"
#include <aiverselib/mechanics/anatomy/Anatomy.h>
#include <cstddef>
#include <cstdint>
#include <string>

namespace aiverse::demo::anatomy_fps {

enum class RangeTargetKind : int {
    HumanoidVivid = 0,
    CombatMech = 1,
    SpiderArachnid = 2,
    GlassPaneProp = 3,
    ConcreteWallProp = 4,
    Count = 5
};

inline constexpr int kRangeTargetKindCount = static_cast<int>(RangeTargetKind::Count);

inline const char* rangeTargetKindLabel(RangeTargetKind kind) noexcept {
    switch (kind) {
        case RangeTargetKind::HumanoidVivid:    return "Humanoid (VIVID)";
        case RangeTargetKind::CombatMech:       return "Combat Mech";
        case RangeTargetKind::SpiderArachnid:   return "8-Legged Spider";
        case RangeTargetKind::GlassPaneProp:    return "Tempered Glass Pane";
        case RangeTargetKind::ConcreteWallProp: return "Destructible Concrete Wall";
        case RangeTargetKind::Count:            break;
    }
    return "Humanoid (VIVID)";
}

inline const char* rangeTargetKindCliName(RangeTargetKind kind) noexcept {
    switch (kind) {
        case RangeTargetKind::HumanoidVivid:    return "humanoid";
        case RangeTargetKind::CombatMech:       return "mech";
        case RangeTargetKind::SpiderArachnid:   return "spider";
        case RangeTargetKind::GlassPaneProp:    return "glass";
        case RangeTargetKind::ConcreteWallProp: return "wall";
        case RangeTargetKind::Count:            break;
    }
    return "humanoid";
}

struct RangeTargetHudStatus {
    RangeTargetKind kind = RangeTargetKind::HumanoidVivid;
    std::string displayName;
    std::string stateTag = "ALIVE";
    std::size_t woundOrShardCount = 0;
    int32_t locomotionMilli = 1000;
    int32_t supportActive = 0;
    int32_t supportTotal = 0;
    int32_t gripLMilli = 1000;
    int32_t gripRMilli = 1000;
    bool isSkinned = false;
    bool hasMocap = false;
    bool isRagdoll = false;
    bool isDead = false;
    bool isProp = false;
};

struct RangePlaneSliceResult {
    bool hit = false;
    bool sliced = false;
    int shardsCreated = 0;
    int zonesSevered = 0;
    render::float3 impactWorld{};
    std::string summary;
};

class IRangeTarget {
public:
    virtual ~IRangeTarget() = default;

    virtual RangeTargetKind targetKind() const noexcept = 0;
    virtual uint64_t targetId() const noexcept = 0;
    virtual render::float3 worldPos() const noexcept = 0;
    virtual render::mat4 bodyFrameMatrix() const noexcept = 0;
    virtual render::mat4 inverseBodyFrameMatrix() const noexcept = 0;

    render::float3 worldPointFromBodyLocal(render::float3 localPt) const noexcept {
        return bodyFrameMatrix().transformPoint(localPt);
    }

    render::float3 bodyLocalPointFromWorld(render::float3 worldPt) const noexcept {
        return inverseBodyFrameMatrix().transformPoint(worldPt);
    }

    // Anatomy-driven targets return non-null profile & body state; pure mesh-fracture props may return null.
    virtual const lib::mechanics::AnatomyProfileDef* anatomyProfile() const noexcept = 0;
    virtual const lib::mechanics::AnatomyProfileDef* cachedPosedProfile() const noexcept = 0;
    virtual lib::mechanics::AnatomyBodyState* anatomyState() noexcept = 0;
    virtual const lib::mechanics::AnatomyBodyState* anatomyState() const noexcept = 0;

    virtual bool isObliterated() const noexcept = 0;
    virtual bool isDead() const noexcept = 0;
    virtual bool isRagdollActive() const noexcept = 0;
    virtual RangeTargetHudStatus hudStatus() const = 0;
    virtual render::float3 animatedZoneCenterWorld(int64_t zoneId) const = 0;

    // Arbitrary-plane Schism slice (supported by glass/wall props, mech/spider limbs, and organic targets).
    virtual RangePlaneSliceResult applyPlaneSlice(const SlicerPlaneQuery& query,
                                                  gfx::Device& device,
                                                  Random& visualRng) {
        (void)query;
        (void)device;
        (void)visualRng;
        return {};
    }

    virtual void resetTarget(uint64_t seed, gfx::Device* device) = 0;
    virtual void drawHitboxes(render::Renderer3D& renderer) const = 0;
    virtual void shutdownGpu(gfx::Device& device) = 0;
};

} // namespace aiverse::demo::anatomy_fps
