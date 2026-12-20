// Dynamic lights of the unit presentation: glowing types, projectiles, combat flashes, day/night.
//
// Per type (all optional, in the type's "view" block of rules.json):
//   "light":      { "color": [1, 0.6, 0.3], "radius": 4, "intensity": 1.5, "height": 1.2,
//                   "flicker": 0.2, "halo": 0.8, "whileBuilding": false }   constant light
//                   ("halo": world size of the glow sprite, false = none; default radius * 0.2)
//                 or an array of such lights (headlights + engine glow, ...). Spot lights:
//                   "type": "spot", "angle": 40 (cone, degrees), "softness": 0.35, "pitch": 35
//                   (degrees below the horizon), "yaw": 0 (degrees from the object's facing),
//                   "sweep": 45, "sweepSpeed": 25 (searchlight swing, degrees and degrees/s),
//                   "offset": [forward, side] (in the object's frame, e.g. headlights [0.5, ±0.2]),
//                   "beam": 0.45 (visible light shaft, 0 = none; default only for height >= 1.5).
//                 Behaviour (any light): "pattern": "steady" | "pulse" | "strobe" | "beacon" with
//                   "rate" (Hz; beacon spots rotate, beacon points blink); "electric": true dims and
//                   stutters when its owner lacks power, sputters when the object is badly damaged
//                   (default: spots are electric, fires are not); "nightOnly": true switches it on
//                   at dusk and off at dawn.
//                   Spot defaults: radius 9, intensity 2.2, height 1.5, white.
//   "attackLight":     { "color", "radius", "intensity", "time", "halo" }   muzzle flash
//   "projectileLight": { "color", "radius", "intensity", "halo" }           its projectiles
//   "hitLight":        { ... }                                              impact of its attacks
//   "deathLight":      { ... }                                              explosion when it dies
//   "abilityLights":   { "<ability id>": { "color", "radius", "intensity", "time", "halo" } | false }
//                      (default: colour from what the ability does — damage orange, heal green, ...)
//   "contactShadow":   0..1 strength of the soft ground shadow / AO under it, false = none
//                      (default: buildings always, units stronger when sun shadows are off/low)
//   "contactShape":    "box" | "round"  (default: round for 1x1 structures and resource nodes)
// A flash block may be `false` to switch the default off. Defaults: ranged weapons flash and
// their projectiles glow, splash weapons light the impact, every death flashes (structures big).
//
// Day/night: "lighting" block in game.json, overridden per map by the map's "lighting" block:
//   { "time": 0.5,        time of day at the start, 0..1 (0 midnight, 0.25 dawn, 0.5 noon, 0.75 dusk)
//     "dayLength": 600,   game seconds per full day (0 = the time of day stays)
//     "nightLevel": 1,    how dark the night gets, 0..1
//     "clouds": 0.5,      cloud shadow coverage 0..1 (0 = clear sky)
//     "cloudStrength": 0.45, "cloudScale": 1, "wind": [1.2, 0.5]   (world units / s)
//     "storm": 0,         0..1: overcast + lightning flashes (deterministic in game time)
//     "waterReflections": true,   planar reflections on water (High tier only)
//     "combatFlashes": true,      default attack / hit / death / ability flashes; set false when the
//                                 game's particle effects carry their own "light" modules (fx/*.json)
//     "preset": "desert" }   desert | snow | volcanic | overcast | cave (underground: permanent
//                         night, almost no ambient); sets palettes and defaults, fields still win
// Decorative lights (lanterns, lava, campfires) in the map's "lights" array:
//   [{ "x": 10, "z": 12, "height": 1, "color": [1, 0.6, 0.3], "radius": 4, "intensity": 1.5,
//      "flicker": 0.2, "halo": 0.8 }]   ("pos": [x, z] works too); shown once the cell is explored.
//   Spot fields as for types; "yaw" is absolute here (0 = +X, 90 = +Z).
//   "bake": "mixed" | "baked": the light baker (docs/lightbake.md) uses it; "baked" lights stop lighting in realtime.
// Without the block the scene keeps the renderer's default (noon) lighting.
// Testing: AIVERSE_TIME_OF_DAY=0..1 sets the start time, AIVERSE_NIGHT=0..1 forces a fixed night amount.
// At night emissive materials glow brighter (Renderer3D::lights.setNightGlow).
#pragma once
#include <cstdint>
#include "engine/core/ECS.h"
#include <string>
#include <vector>
#include "../../data/Json.h"
#include "../../render/Renderer3D.h"
#include "GameFlashLights.h"
#include "../../game/GameData.h"
#include "engine/nav/MapGrid.h"

namespace aiverse::game {

struct GameScene;
class GameView;

class GameLights {
public:
    void init(const Rules& rules);
    // Day/night settings: game.json "lighting", then the map's "lighting" (either may be null).
    void configure(const Json& gameLighting, const Json& mapLighting);
    // ... plus the map's decorative "lights" array.
    void configure(const Json& gameLighting, const Json& mapLighting, const Json& mapLights);
    void setNight(float n) { forcedNight_ = n; }          // < 0: follow the cycle
    // Editor preview: overrides time of day / clouds / storm until switched off.
    void setPreview(bool on, float timeOfDay, float clouds, float storm) { preview_ = on; previewTime_ = timeOfDay; previewClouds_ = clouds; previewStorm_ = storm; }
    // A constant light (an entry of a type's "light", or a map light): point or spot.
    struct Glow {
        render::float3 color{1, 0.62f, 0.32f};
        float radius = 4, intensity = 1.5f, height = 1, flicker = 0, halo = -1;
        bool whileBuilding = false, spot = false;
        float angle = 40, softness = 0.6f, pitch = 35, yaw = 0, sweep = 0, sweepSpeed = 25;
        float beam = 0.45f;            // spot: visible light shaft strength (0 = none)
        float forward = 0, side = 0;   // offset in the object's frame
        enum class Pattern : uint8_t { Steady, Pulse, Strobe, Beacon } pattern = Pattern::Steady;
        float rate = 1;                // pattern frequency (Hz)
        bool electric = false, nightOnly = false;
    };
    // Brightness factor 0..1 of a light from its pattern, power, damage and the time of day
    // (night = max(night, dusk)); deterministic in (t, phase).
    static float glowLevel(const Glow& g, float t, float phase, float hp, bool powered, float night);
    // "bake": "mixed" (realtime light, its bounce goes into the baked lightmap) | "baked" (only in the lightmap and
    // the light probes: its realtime light and halo are off while a bake is loaded). agent-lightbake
    struct Light : Glow { float x = 0, z = 0; uint8_t bake = 0; size_t sourceIndex = 0; };
    using MapLight = Light;
    static Glow parseGlow(const Json& j);
    // The renderer light of a Glow standing on `ground`, facing `yaw` (radians, 0 = +X) at time t
    // (flicker, sweep; `phase` desynchronises objects). Intensity before day/night scaling.
    static render::PointLight glowLight(const Glow& g, render::float3 ground, float yaw, float scale, float t, float phase);
    static std::vector<MapLight> parseMapLights(const Json& lights);
    static World parseLightWorld(const Json& lights, size_t limit = SIZE_MAX);
    const World* lightWorld() const { return mapLights_.get(); }
    std::vector<MapLight> mapLights() const; // compatibility export, never stored beside ECS
    float night() const { return night_; }
    float lightning() const { return lightning_; }   // current lightning flash 0..1
    float timeOfDay() const { return timeOfDay_; }
    // Adds this frame's lights to r.lights (call between beginScene and render).
    void draw(render::Renderer3D& r, const GameScene& s, double time, const std::vector<uint8_t>* vision, const MapGrid& grid, const GameView& view);

    struct Flash { bool on = false; render::float3 color; float radius = 0, intensity = 0, time = 0, halo = -1; };
    struct TypeLights {
        std::vector<Glow> glows;         // constant lights ("light": object or array)
        float contact = -1;          // < 0 automatic
        bool contactBox = false;
        Flash attack, projectile, hit, death;
        std::vector<Flash> abilities;    // by ability index of the type
    };
    const TypeLights& typeLights(uint16_t type) const { return types_[type]; }

    // Day/night + weather on the renderer's lighting (pure; called by draw()).
    void updateSky(render::Lighting& l, double seconds, float cycle = -1);   // cycle >= 0: the sim's day phase
    // Lightning brightness 0..1 at a game time for a storm strength (pure function of its inputs).
    static float lightningAt(double seconds, float storm);
    const std::string& preset() const { return preset_; }
    struct Palette { render::float3 sun{1, 1, 1}, sky, ground, fog; float sunK = -1; };   // sunK < 0: unset

private:
    void consumeEvents(const GameScene& s, double time, const std::vector<uint8_t>* vision, const MapGrid& grid, const GameView& view);
    void addContactShadows(render::Renderer3D& r, const GameScene& s, const MapGrid& grid, const GameView& view);

    const Rules* rules_ = nullptr;
    std::vector<TypeLights> types_;
    GameFlashLights active_;
    uint32_t lastTick_ = UINT32_MAX;
    // day/night
    bool cycle_ = false;                 // a lighting block or a test override is present
    float startTime_ = 0.5f, dayLength_ = 0, nightLevel_ = 1, forcedNight_ = -1;
    float clouds_ = 0, cloudStrength_ = 0.45f, cloudScale_ = 1, windX_ = 1.2f, windZ_ = 0.5f, storm_ = 0;
    bool sunDirSet_ = false;            // "sunDir": [x, y, z] towards the sun at noon (map > game)
    render::float3 sunDir_;
    float shadowSoftness_ = -1;         // "shadowSoftness": sun shadow penumbra radius (world), < 0 = renderer default
    float fogDensity_ = -1;             // "fogDensity": distance fog, < 0 = renderer default
    bool tonemap_ = true;               // "tonemap": false = lit shaders clamp (flat art), map > game
    bool srgbModels_ = false;           // "modelOutput": "srgb" = models encode with the sRGB curve, map > game
    // "skyDome": gradient sky behind the scene (render::Lighting::skyDome): true or {zenith, height, glow, glowStrength,
    // disc}; map > game per field. The zenith and glow follow day, dusk and night.
    struct SkyDome { bool on = false; render::float3 zenith{0.39f, 0.568f, 0.67f}; float height = 0.73f;
                     render::float3 glow{1.0f, 0.702f, 0.318f}; float glowK = 1.0f; bool disc = true; };
    SkyDome skyDome_;
    // "snowFog": [r, g, b] the air (fog, and with it the sky dome horizon) takes in winter, weighted by
    // "snowFogAmount" (0.6) x render::Lighting::snowCoat (terrain.cover "models"); unset = the air keeps its palette.
    bool snowFogSet_ = false; render::float3 snowFog_{0.68f, 0.79f, 0.91f}; float snowFogAmount_ = 0.6f;
    float lightning_ = 0;
    std::string preset_;
    bool waterRefl_ = true, combatFlashes_ = true;
    Palette day_, night_p_;
    bool preview_ = false;
    float previewTime_ = 0.5f, previewClouds_ = 0, previewStorm_ = 0;
    std::shared_ptr<const World> mapLights_;
    float night_ = 0, dusk_ = 0, timeOfDay_ = 0.5f;
    bool haveBase_ = false, touched_ = false;
    render::Lighting base_;

    // GameView::lights() exposes a stable object. Exchange its state in
    // place so a failed prepared frame neither reallocates nor rebinds it.
    friend void swap(GameLights& a, GameLights& b) noexcept {
        const auto exchange = []<class T>(T& lhs, T& rhs) noexcept {
            static_assert(std::is_nothrow_swappable_v<T>);
            using std::swap;
            swap(lhs, rhs);
        };
        exchange(a.rules_, b.rules_);
        exchange(a.types_, b.types_);
        exchange(a.active_, b.active_);
        exchange(a.lastTick_, b.lastTick_);
        exchange(a.cycle_, b.cycle_);
        exchange(a.startTime_, b.startTime_);
        exchange(a.dayLength_, b.dayLength_);
        exchange(a.nightLevel_, b.nightLevel_);
        exchange(a.forcedNight_, b.forcedNight_);
        exchange(a.clouds_, b.clouds_);
        exchange(a.cloudStrength_, b.cloudStrength_);
        exchange(a.cloudScale_, b.cloudScale_);
        exchange(a.windX_, b.windX_);
        exchange(a.windZ_, b.windZ_);
        exchange(a.storm_, b.storm_);
        exchange(a.sunDirSet_, b.sunDirSet_);
        exchange(a.sunDir_, b.sunDir_);
        exchange(a.shadowSoftness_, b.shadowSoftness_);
        exchange(a.fogDensity_, b.fogDensity_);
        exchange(a.tonemap_, b.tonemap_);
        exchange(a.srgbModels_, b.srgbModels_);
        exchange(a.skyDome_, b.skyDome_);
        exchange(a.snowFogSet_, b.snowFogSet_);
        exchange(a.snowFog_, b.snowFog_);
        exchange(a.snowFogAmount_, b.snowFogAmount_);
        exchange(a.lightning_, b.lightning_);
        exchange(a.preset_, b.preset_);
        exchange(a.waterRefl_, b.waterRefl_);
        exchange(a.combatFlashes_, b.combatFlashes_);
        exchange(a.day_, b.day_);
        exchange(a.night_p_, b.night_p_);
        exchange(a.preview_, b.preview_);
        exchange(a.previewTime_, b.previewTime_);
        exchange(a.previewClouds_, b.previewClouds_);
        exchange(a.previewStorm_, b.previewStorm_);
        exchange(a.mapLights_, b.mapLights_);
        exchange(a.night_, b.night_);
        exchange(a.dusk_, b.dusk_);
        exchange(a.timeOfDay_, b.timeOfDay_);
        exchange(a.haveBase_, b.haveBase_);
        exchange(a.touched_, b.touched_);
        exchange(a.base_, b.base_);
    }
};

} // namespace aiverse::game
