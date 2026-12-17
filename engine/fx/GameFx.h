// Visual effects for the generic unit module: turns simulation events into particle effects from
// the game's `fx/fx.json`. Presentation only — reads the sim and never writes into it (events are
// copied out by a read-only system at the end of each tick, exactly like GameAudio).
//
//   "events":    { "died": "explosion", "died.structure": "explosion_big", "died.air": "air_burst",
//                  "hit": "spark", "trail": "smoke_trail", "damaged": { "effect": "fire", "below": 0.4 } },
//   "types":     { "tank": { "died": { "effect": "explosion_big", "scale": 1.3 },
//                            "weapons": { "cannon": { "attack": "muzzle_big", "hit": "boom", "trail": "shell" } } } },
//   "weapons":   { "bow": { "hit": "arrow_hit", "trail": "arrow_trail" } },   // by weapon id, any type
//   "abilities": { "heal": "heal_glow" }                                      // by ability id
//
// A binding is an effect name (fx/<name>.json), null (none), or
//   { "effect": "name", "height": 0.8, "scale": 1.2, "teamColor": true, "below": 0.5, "upright": true, "clear": true }
// height: metres above the ground (air units also get the flying height); teamColor: tint with the
// owner's colour; below: "damaged" plays while hp is under this fraction (default 0.5); upright: play along
// +Y instead of the attack direction (explosions); clear: a trail disappears with its projectile (default:
// it stops emitting and its particles fade out).
// Lookup: type entry -> weapon/ability by id -> "events.<cue>.<structure|air|unit>" -> "events.<cue>".
// Cues: attack, hit, miss, died, spawned, ready, buildPlaced, buildDone, gathered, captured, levelUp,
// ability, upgraded, sold, regionClaimed, wave, trail (projectiles), damaged (looping on hurt objects).
#pragma once
#include "engine/core/SceneRows.h"
#include <array>
#include <functional>
#include <memory>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>
#include "ParticleSystem.h"
#include "../sim/Simulation.h"

namespace aiverse::game {
struct Rules;

struct SceneObject;
struct ViewEffect;

enum class FxCue : uint8_t {
    Attack, Hit, Miss, Died, Spawned, Ready, BuildPlaced, BuildDone, Gathered, Captured, LevelUp,
    Ability, Upgraded, Sold, RegionClaimed, Wave, Trail, Damaged, ChainJump, Count
};
const char* fxCueName(FxCue c);

class GameFx {
public:
    struct Binding {
        int effect = -1;
        float height = 0, scale = 1, below = 0.5f;
        bool teamColor = false;
        bool upright = false;   // plays along +Y whatever the event direction (Unity AlignExplosionToWorldUp)
        bool clear = false;     // trail: its particles vanish with the projectile instead of fading out
        bool beam = false;
        float lifetime = .2f;
        uint32_t beamColor = 0xffffe6b4;
        std::string node;
        fx::float3 offset{};
        bool inheritRotation=false, inheritScale=false, targetNode=false;
        bool set = false;   // given in fx.json (an explicit null switches a fallback off)
        bool valid() const { return effect >= 0; }
    };

    // `bank` = parsed fx/fx.json; effects are loaded into `ps` through its file reader. A missing or
    // broken effect is a warning (that cue stays without effect); a malformed bank returns false.
    bool init(fx::ParticleSystem& ps, const Rules& rules, const Json& bank, std::string* error = nullptr);
    const std::vector<std::string>& warnings() const { return warnings_; }

    // Ground height for effect positions (GameView::heightAt) and team colours (GameView::playerColor).
    void setHeightFn(std::function<float(float x, float z)> fn) { height_ = std::move(fn); }
    using NodeFn = std::function<bool(Entity,const std::string&,render::mat4&)>;
    void setNodeFn(NodeFn fn) { node_=std::move(fn); }
    void setProjectilePointFn(std::function<bool(Entity,fx::float3&)> fn) { projectilePoint_=std::move(fn); }
    void setAttackOriginFn(std::function<bool(Entity,fx::float3&,fx::float3&)> fn) { attackOrigin_=std::move(fn); }
    void setPlayerColorFn(std::function<fx::float4(int player)> fn) { playerColor_ = std::move(fn); }
    // Curved worlds (planets), optional; unset = flat behaviour. place(simPos, lift, out, up): where an effect
    // `lift` above the ground under a simulation position plays (particle space) and the local up there;
    // false = not shown (e.g. another body than the one the camera looks at). Scene objects with
    // SceneObject::body >= 0 are body-local: bodyToSim maps them back to simulation positions.
    using PlaceFn = std::function<bool(fx::float3 sim, float lift, fx::float3& out, fx::float3& up)>;
    void setPlaceFn(PlaceFn fn) { place_ = std::move(fn); }

    // Start/stop following a match. `viewer` = local player (0 = spectator: sees everything).
    void attach(Simulation& sim, uint8_t viewer);
    void detach();   // also stops attached effects

    // Once per frame after the simulation advanced and the scene was built: plays effects for the
    // events since the last call, keeps projectile trails and "damaged" loops on their objects. With an attack
    // origin (setAttackOriginFn: the shooter's muzzle) the attack effect plays there and a projectile's trail starts
    // there, then glides onto the simulated path across the ground within ~0.3 s (dt: frame time) and keeps the
    // muzzle's height, like GameView draws the projectile.
    void update(Simulation& sim, const std::vector<SceneObject>* scene, float dt = 1.0f / 60);

    struct ChainLink {
        fx::float3 from, to;
        float elapsed, lifetime, scale;
        uint32_t color;
        bool beam;
        fx::FxHandle particles;
    };
    const std::vector<ChainLink>& chainLinks() const { return chains_; }
    void updateViewAnchors(const std::vector<ViewEffect>& effects);

    int64_t skippedCombatEvents() const { return skippedCombatEvents_; }
    int played() const { return played_; }
    int rejected() const { return rejected_; }   // curved worlds: events the place function did not show

    static constexpr float kAirHeight = 2.4f;   // GameView draws flyers this high

private:
    struct TypeFx {
        std::array<Binding, size_t(FxCue::Count)> cue;
        struct W { Binding attack, hit, trail, end; };
        std::vector<W> weapons;
        std::vector<Binding> abilities;
    };
    struct Collector;
    struct Attached { fx::FxHandle h; uint32_t frame; bool clear = false; fx::float3 offset{}; };

    Binding resolve(const Json& v, const std::string& where);
    const Binding& lookup(int type, FxCue c) const;
    const Binding& trailFor(int type, int weapon = -1) const;
    bool nodePlacement(const Binding& b, Entity entity, fx::float3& pos, fx::float3& dir, float& scale) const;
    bool playAt(const Binding& b, const Vec3& pos, int type, fx::float3 dir, int owner, Entity anchor=kNullEntity);
    void handle(Simulation& sim, const SimEvent& ev);

    fx::ParticleSystem* ps_ = nullptr;
    const Rules* rules_ = nullptr;
    std::array<Binding, size_t(FxCue::Count)> global_{};
    std::array<std::array<Binding, 3>, size_t(FxCue::Count)> category_{};   // structure / air / unit
    std::vector<TypeFx> types_;
    std::unordered_map<int, Binding> chainBindings_;
    std::vector<ChainLink> chains_;
    std::vector<Binding> statusBindings_;
    view::SceneSlotRows<Attached,uint16_t> statusLoops_;
    std::vector<std::string> warnings_;
    std::shared_ptr<Collector> collector_;
    std::function<float(float, float)> height_;
    std::function<bool(Entity,fx::float3&)> projectilePoint_;
    std::function<bool(Entity,fx::float3&,fx::float3&)> attackOrigin_;
    std::function<fx::float4(int)> playerColor_;
    PlaceFn place_;
    NodeFn node_;
    view::SceneRows<Attached> trails_, damaged_;
    view::SceneRows<uint8_t> lastWeapon_;   // shooter -> the weapon it fired last (its "hit" effect)
    struct ViewAnchor {
        std::string effect;
        fx::FxHandle handle;
        bool seen = false;
    };
    view::SceneSlotRows<ViewAnchor,size_t> viewAnchors_;
    uint32_t frame_ = 0;
    uint8_t viewer_ = 0;
    int combatLimit_ = 48;
    int64_t skippedCombatEvents_ = 0;
    int played_ = 0, rejected_ = 0;
};

} // namespace aiverse::game
