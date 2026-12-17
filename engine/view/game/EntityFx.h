// Per-entity presentation overrides set by view scripts (view.entity_fx, docs/scripting.md § Entity scale and
// opacity): scale, opacity, colour multiply, team colour mix and glow, ground shadow opacity / size, lift, pitch / roll
// (the model's tilt on top of its facing). Presentation only:
// the simulation never reads them. The store lives with the view scripts (ViewScripts::entityFx) and is shared with
// GameView through GameScene::entityFx, like the paint layers. Values change at once or ease over a time in seconds of
// frame time (ViewScripts::update advances them before the frame's handlers run).
#pragma once
#include "EntityHierarchy.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <vector>
#include "../../render/AnimationGraph.h"

namespace aiverse::game {

// The drawn values. Defaults = no change.
struct EntityFxValues {
    enum : int { kScale = 0, kOpacity = 3, kTint = 4, kTeamMix = 7, kTeamGlow = 11, kShadow = 12, kShadowScale = 13, kLift = 16, kCorpseAge = 17, kPitch = 18, kRoll = 19, kKeepShadow = 20, kHitFlash = 21, kCount = 22 };
    float v[kCount] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 1, 1, 1, 1, 0, -1, 0, 0, 0, 1};   // corpse age -1: the view's own clock; pitch / roll in degrees
    float scale(int axis) const { return v[kScale + axis]; }
    float opacity() const { return v[kOpacity]; }
    bool identity() const { static const EntityFxValues d; for (int i = 0; i < kCount; ++i) if (v[i] != d.v[i]) return false; return true; }
};

struct EntityFxEntry {
    EntityFxValues from, to;       // easing from -> to over `time` seconds (time 0: `to` at once)
    float time = 0, age = 0;
    uint8_t ease = 0;              // 0 linear, 1 smoothstep
    bool shadowScaleOwn = false;   // false: the ground shadow follows `scale`
    float goneFor = -1;            // seconds since the entity left the simulation (-1: alive); dropped after kKeepDead
    static constexpr float kKeepDead = 10.0f;   // a corpse's death / fade can still use the values
    EntityFxValues current() const {
        if (time <= 0 || age >= time) return to;
        float t = std::clamp(age / time, 0.0f, 1.0f);
        if (ease == 1) t = t * t * (3 - 2 * t);
        EntityFxValues o;
        for (int i = 0; i < EntityFxValues::kCount; ++i) o.v[i] = from.v[i] + (to.v[i] - from.v[i]) * t;
        return o;
    }
};

struct AnimationDefinition {
    Json definition;
    render::AnimationTraits traits;
};
struct EntityAnimationEntry {
    std::shared_ptr<const AnimationDefinition> graph;
    std::string state, error;
    render::AnimationParameters parameters;
    render::AnimationContactReport contacts;
    render::SurfaceLocomotionReport locomotion;
    // Clip notifies of the entity's graph since the view script last read them (view.animation_notifies):
    // {node, name}, oldest first; the view keeps at most kNotifyKeep so an unread entity does not grow.
    struct Notify { std::string node, name; };
    std::vector<Notify> notifies;
    static constexpr size_t kNotifyKeep = 64;
    float goneFor = -1;
};

struct EntityFxStore {
    EntityHierarchy hierarchy;
    render::AnimationTraits animationTraits;
    std::map<std::string,std::shared_ptr<const AnimationDefinition>> animationDefinitions;
    view::SceneRows<EntityAnimationEntry> animations;
    view::SceneRows<EntityFxEntry> entries;
    // The values to draw for an entity (with the shadow scale resolved); false = none (draw unchanged).
    bool lookup(uint64_t entity, EntityFxValues& out) const {
        const auto* entry = entries.get(entity);
        if (!entry) return false;
        out = entry->current();
        if (!entry->shadowScaleOwn)
            for (int a = 0; a < 3; ++a) out.v[EntityFxValues::kShadowScale + a] = out.v[EntityFxValues::kScale + a];
        return true;
    }
    void advance(float dt) { entries.each([dt](EntityFxEntry& e) { e.age += dt; }); }
};

} // namespace aiverse::game
