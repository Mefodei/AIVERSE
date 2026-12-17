#pragma once
// Read-only AnimationEnvironment adapter wrapping SofArenaLevel::solids() and the
// asphalt floor slab (y = 0) with stable surface IDs for native SurfaceLocomotion,
// plus spider leg-chain discovery & support-zone binding helpers.

#include "SofArenaLevel.h"
#include "engine/render/AnimationContacts.h"
#include <aiverselib/mechanics/anatomy/Anatomy.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct SpiderLegBinding {
    int legIndex = 0;
    int hipNode = -1;
    int kneeNode = -1;
    int footNode = -1;
    std::string enabledParam;
    std::vector<int64_t> zoneIds;
};

namespace detail {

inline constexpr uint64_t kArenaFloorSurfaceId = 1u;
inline constexpr uint64_t kArenaFirstSolidSurfaceId = 2u;

inline bool raycastArenaFloor(render::float3 start,
                              render::float3 delta,
                              float& bestFrac,
                              render::IKHit& best) noexcept {
    if (std::abs(delta.y) <= 1e-6f || delta.y >= 0.0f) return false;
    const float t = -start.y / delta.y;
    if (t < 0.0f || t > 1.0f) return false;
    bestFrac = t;
    best = {start + delta * t, {0.0f, 1.0f, 0.0f}, 0.0f, kArenaFloorSurfaceId};
    return true;
}

inline bool raycastArenaSurfaces(const SofArenaLevel* level,
                                 render::float3 start,
                                 render::float3 end,
                                 render::IKHit& outHit) noexcept {
    const render::float3 delta = end - start;
    const float segLen = render::length(delta);
    if (segLen < 1e-6f) return false;

    float bestFrac = 2.0f;
    render::IKHit best{};
    bool found = raycastArenaFloor(start, delta, bestFrac, best);

    if (level != nullptr) {
        const auto& solids = level->solids();
        const render::mat4 ident = render::mat4::identity();
        for (std::size_t i = 0; i < solids.size(); ++i) {
            render::IKHit h{};
            if (!render::ikRayBox(start, end, solids[i].minPt, solids[i].maxPt, ident, h)) continue;
            const float frac = render::length(h.point - start) / segLen;
            if (!found || frac < bestFrac) {
                bestFrac = frac;
                best = h;
                best.surface = kArenaFirstSolidSurfaceId + static_cast<uint64_t>(i);
                found = true;
            }
        }
    }
    if (found) outHit = best;
    return found;
}

inline bool sphereContactArenaSurfaces(const SofArenaLevel* level,
                                       render::float3 center,
                                       float radius,
                                       render::IKHit& outHit) noexcept {
    render::IKHit best{};
    bool found = render::ikSpherePlane(center, radius, {0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, best);
    if (found) best.surface = kArenaFloorSurfaceId;

    if (level != nullptr) {
        const auto& solids = level->solids();
        for (std::size_t i = 0; i < solids.size(); ++i) {
            render::IKHit h{};
            if (!render::ikSphereBox(center, radius, solids[i].minPt, solids[i].maxPt, h)) continue;
            if (!found || h.depth > best.depth) {
                h.surface = kArenaFirstSolidSurfaceId + static_cast<uint64_t>(i);
                best = h;
                found = true;
            }
        }
    }
    if (found) outHit = best;
    return found;
}

inline bool resolveArenaSurfaceTransform(const SofArenaLevel* level,
                                         uint64_t surfaceId,
                                         render::mat4& frame) noexcept {
    if (surfaceId == kArenaFloorSurfaceId) {
        frame = render::mat4::identity();
        return true;
    }
    if (level != nullptr && surfaceId >= kArenaFirstSolidSurfaceId &&
        (surfaceId - kArenaFirstSolidSurfaceId) < level->solids().size()) {
        frame = render::mat4::identity();
        return true;
    }
    return false;
}

inline void tryRegisterSpiderLegChain(const render::Model& model,
                                      int hip,
                                      int knee,
                                      int foot,
                                      std::vector<SpiderLegBinding>& out) {
    if (hip < 0 || knee < 0 || foot < 0) return;
    if (model.nodes[static_cast<std::size_t>(knee)].parent != hip ||
        model.nodes[static_cast<std::size_t>(foot)].parent != knee) {
        return;
    }
    for (const auto& e : out) {
        if (e.hipNode == hip || e.kneeNode == knee || e.footNode == foot) return;
    }
    SpiderLegBinding b;
    b.legIndex = static_cast<int>(out.size());
    b.hipNode = hip;
    b.kneeNode = knee;
    b.footNode = foot;
    b.enabledParam = "leg" + std::to_string(b.legIndex) + "_alive";
    out.push_back(std::move(b));
}

inline void discoverNamedSpiderLegs(const render::Model& model,
                                    int maxLegs,
                                    std::vector<SpiderLegBinding>& out) {
    for (int i = 0; i < maxLegs; ++i) {
        const std::string idx = std::to_string(i);
        tryRegisterSpiderLegChain(model, model.findNode("hip" + idx),
                                  model.findNode("knee" + idx), model.findNode("foot" + idx), out);
    }
    if (!out.empty()) return;
    static constexpr const char* kSuffixes[8] = {"_l1", "_l2", "_l3", "_l4", "_r1", "_r2", "_r3", "_r4"};
    for (const char* suf : kSuffixes) {
        tryRegisterSpiderLegChain(model, model.findNode(std::string("hip") + suf),
                                  model.findNode(std::string("knee") + suf),
                                  model.findNode(std::string("foot") + suf), out);
    }
}

inline void discoverFallbackSpiderLegs(const render::Model& model,
                                       const std::string& bodyBone,
                                       std::vector<SpiderLegBinding>& out) {
    const int bodyIdx = model.findNode(bodyBone);
    if (bodyIdx < 0 || static_cast<std::size_t>(bodyIdx) >= model.nodes.size()) return;
    for (int hip : model.nodes[static_cast<std::size_t>(bodyIdx)].children) {
        if (hip < 0 || static_cast<std::size_t>(hip) >= model.nodes.size()) continue;
        const auto& hipKids = model.nodes[static_cast<std::size_t>(hip)].children;
        if (hipKids.empty()) continue;
        const int knee = hipKids.front();
        if (knee < 0 || static_cast<std::size_t>(knee) >= model.nodes.size()) continue;
        const auto& kneeKids = model.nodes[static_cast<std::size_t>(knee)].children;
        if (!kneeKids.empty()) {
            tryRegisterSpiderLegChain(model, hip, knee, kneeKids.front(), out);
        }
    }
}

inline std::vector<int64_t> collectAnatomySupportZones(const lib::mechanics::AnatomyProfileDef& profile) {
    std::vector<int64_t> zones;
    for (const auto& [zid, def] : profile.zones) {
        if (lib::mechanics::isLocomotionSupportRole(def.supportRole)) zones.push_back(zid);
    }
    if (!zones.empty() || profile.rules.crawlSlotId <= 0) return zones;
    for (const auto& [zid, def] : profile.zones) {
        for (const auto& c : def.capabilities) {
            if (c.slotId == profile.rules.crawlSlotId) {
                zones.push_back(zid);
                break;
            }
        }
    }
    return zones;
}

inline void bindSupportZonesToSpiderLegs(const render::Model& model,
                                         const lib::mechanics::AnatomyProfileDef& profile,
                                         const std::vector<int64_t>& supportZones,
                                         std::vector<SpiderLegBinding>& legs) {
    using namespace render;
    Pose bind;
    bindPose(model, bind);
    std::vector<mat4> bindW;
    worldMatrices(model, bind, bindW);
    auto bindPos = [&](int nodeIdx) -> float3 {
        const mat4& m = bindW[static_cast<std::size_t>(nodeIdx)];
        return {m.m[12], m.m[13], m.m[14]};
    };
    for (int64_t zid : supportZones) {
        const Vec3 zc = lib::mechanics::AnatomyWoundHelper::localShapeCenter(profile.zones.at(zid));
        const float3 zonePos{
            static_cast<float>(zc.x.toDouble()),
            static_cast<float>(zc.y.toDouble()),
            static_cast<float>(zc.z.toDouble())
        };
        int bestLeg = -1;
        float bestDistSq = std::numeric_limits<float>::max();
        for (std::size_t li = 0; li < legs.size(); ++li) {
            const float3 mid = (bindPos(legs[li].hipNode) + bindPos(legs[li].kneeNode) +
                                bindPos(legs[li].footNode)) * (1.0f / 3.0f);
            const float dSq = dot(mid - zonePos, mid - zonePos);
            if (dSq < bestDistSq) {
                bestDistSq = dSq;
                bestLeg = static_cast<int>(li);
            }
        }
        if (bestLeg >= 0) legs[static_cast<std::size_t>(bestLeg)].zoneIds.push_back(zid);
    }
}

} // namespace detail

// Read-only AnimationEnvironment wrapping SofArenaLevel::solids() + asphalt floor (y = 0)
// with stable surface IDs (1 = floor, 2 + i = solid box i) for SurfaceLocomotion.
inline std::shared_ptr<render::AnimationEnvironment> makeArenaLocomotionEnvironment(
    const SofArenaLevel* level,
    const render::mat4& modelToWorld = render::mat4::identity()) {
    auto env = std::make_shared<render::AnimationEnvironment>();
    env->modelToWorld = modelToWorld;
    env->raycast = [level](render::float3 start, render::float3 end, render::IKHit& outHit) {
        return detail::raycastArenaSurfaces(level, start, end, outHit);
    };
    env->sphereContact = [level](render::float3 center, float radius, render::IKHit& outHit) {
        return detail::sphereContactArenaSurfaces(level, center, radius, outHit);
    };
    env->surfaceTransform = [level](uint64_t surfaceId, render::mat4& frame) {
        return detail::resolveArenaSurfaceTransform(level, surfaceId, frame);
    };
    return env;
}

inline std::vector<SpiderLegBinding> discoverSpiderLegBindings(
    const render::Model& model,
    const lib::mechanics::AnatomyProfileDef& profile,
    const std::string& bodyBone,
    int maxLegs = 16) {
    std::vector<SpiderLegBinding> legs;
    detail::discoverNamedSpiderLegs(model, maxLegs, legs);
    if (legs.empty()) detail::discoverFallbackSpiderLegs(model, bodyBone, legs);
    if (legs.empty()) return legs;
    const std::vector<int64_t> supportZones = detail::collectAnatomySupportZones(profile);
    if (!supportZones.empty()) detail::bindSupportZonesToSpiderLegs(model, profile, supportZones, legs);
    return legs;
}

} // namespace aiverse::demo::anatomy_fps
