#pragma once
// Self-contained procedural 3D audio bank built on AIVERSE's canonical AudioEngine (miniaudio/WASAPI).
// Registers 23 spatial/2D sound entries and installs 44.1 kHz PCM clips from SpasAudioSynths.

#include "SpasAudioSynths.h"
#include "engine/data/Json.h"
#include "engine/render/Math3D.h"
#include <algorithm>
#include <string>
#include <string_view>

namespace aiverse::demo::anatomy_fps {

class SpasAudioSystem final {
public:
    bool init(bool headlessSmoke) {
        audio::AudioConfig cfg;
        cfg.openDevice = !headlessSmoke;
        cfg.maxVoices = 32;
        cfg.reverb = true;
        engine_.init(cfg);

        static constexpr const char* kBankJson = R"({
          "spatial": {
            "minDistance": 2.5,
            "maxDistance": 42.0,
            "rolloff": 1.0,
            "reverb": { "size": 0.45, "damping": 0.52, "wet": 0.24, "near": 0.06, "far": 0.48 }
          },
          "sounds": {
            "shot_carbine":       {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.88, "pitch": [0.96, 1.05], "maxInstances": 8},
            "shot_buckshot":      {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.95, "pitch": [0.95, 1.05], "maxInstances": 6},
            "shot_slug":          {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.98, "pitch": [0.96, 1.04], "maxInstances": 6},
            "slicer_cut":         {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.82, "pitch": [0.95, 1.06], "maxInstances": 4},
            "slicer_rotate":      {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.48, "pitch": [0.96, 1.06], "maxInstances": 4},
            "pump_rack":          {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.65, "pitch": [0.96, 1.05], "maxInstances": 2},
            "reload_shell":       {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.60, "pitch": [0.94, 1.08], "maxInstances": 4},
            "mag_reload":         {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.72, "pitch": [0.96, 1.05], "maxInstances": 2},
            "pin_pull":           {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.62, "pitch": [0.95, 1.05], "maxInstances": 2},
            "dry_fire":           {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.55, "pitch": [0.95, 1.05], "maxInstances": 2},
            "flesh_hit":          {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.80, "pitch": [0.88, 1.14], "maxInstances": 8, "cooldown": 0.03},
            "armor_hit":          {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.85, "pitch": [0.90, 1.12], "maxInstances": 6, "cooldown": 0.03},
            "bone_crack":         {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.92, "pitch": [0.92, 1.10], "maxInstances": 4},
            "dismember":          {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.96, "pitch": [0.90, 1.10], "maxInstances": 6},
            "gib_splat":          {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 1.00, "pitch": [0.86, 1.12], "maxInstances": 6},
            "limb_thud":          {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.72, "pitch": [0.85, 1.18], "maxInstances": 8, "cooldown": 0.04},
            "ricochet":           {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.65, "pitch": [0.88, 1.16], "maxInstances": 8, "cooldown": 0.03},
            "glass_shatter":      {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.94, "pitch": [0.92, 1.10], "maxInstances": 6},
            "concrete_fracture":  {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.92, "pitch": [0.90, 1.10], "maxInstances": 6},
            "mech_hydraulic_snap":{"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.95, "pitch": [0.92, 1.08], "maxInstances": 6},
            "chitin_crack":       {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 0.88, "pitch": [0.88, 1.14], "maxInstances": 6},
            "blast_boom":         {"synth": {"wave": "noise", "duration": 0.05}, "spatial": true,  "volume": 1.00, "pitch": [0.94, 1.06], "maxInstances": 4},
            "footstep":           {"synth": {"wave": "noise", "duration": 0.05}, "spatial": false, "volume": 0.34, "pitch": [0.90, 1.12], "maxInstances": 3}
          }
        })";

        std::string err;
        if (!engine_.loadBank(Json::parse(kBankJson), {}, &err)) return false;

        installProceduralClips();
        engine_.setMasterVolume(masterVolume_);
        ready_ = true;
        return true;
    }

    void shutdown() {
        engine_.shutdown();
        ready_ = false;
    }

    void update(double dt,
                const render::float3& listenerPos,
                const render::float3& listenerForward,
                const render::float3& listenerUp) {
        if (!ready_) return;
        audio::ListenerPose pose;
        pose.pos[0] = listenerPos.x; pose.pos[1] = listenerPos.y; pose.pos[2] = listenerPos.z;
        pose.forward[0] = listenerForward.x; pose.forward[1] = listenerForward.y; pose.forward[2] = listenerForward.z;
        pose.up[0] = listenerUp.x; pose.up[1] = listenerUp.y; pose.up[2] = listenerUp.z;
        engine_.setListener(pose);
        engine_.update(dt);
    }

    void play2D(std::string_view name, float volume = 1.0f, float pitch = 1.0f) {
        if (!ready_) return;
        audio::PlayParams p;
        p.volume = volume;
        p.pitch = pitch;
        p.positional = false;
        (void)engine_.play(name, p);
    }

    void play3D(std::string_view name, const render::float3& pos, float volume = 1.0f, float pitch = 1.0f) {
        if (!ready_) return;
        audio::PlayParams p;
        p.volume = volume;
        p.pitch = pitch;
        p.positional = true;
        p.x = pos.x; p.y = pos.y; p.z = pos.z;
        (void)engine_.play(name, p);
    }

    void setMasterVolume(float v) {
        masterVolume_ = std::clamp(v, 0.0f, 1.0f);
        engine_.setMasterVolume(masterVolume_);
    }

    float masterVolume() const noexcept { return masterVolume_; }
    void setMuted(bool m) { muted_ = m; engine_.setMuted(m); }
    bool muted() const noexcept { return muted_; }
    bool deviceOpen() const noexcept { return engine_.deviceOpen(); }

private:
    void installClip(std::string_view name, std::shared_ptr<audio::Clip> clip) {
        const audio::SoundId id = engine_.find(name);
        if (id != audio::kNoSound && clip) {
            (void)engine_.replaceSoundClips(id, {std::move(clip)});
        }
    }

    void installProceduralClips() {
        using S = SpasAudioSynths;
        installClip("shot_carbine",        S::synthCarbine(151u));
        installClip("shot_buckshot",       S::synthShotgun(false, 101u));
        installClip("shot_slug",           S::synthShotgun(true,  202u));
        installClip("slicer_cut",          S::synthSlicerCut(253u));
        installClip("slicer_rotate",       S::synthSlicerRotate(269u));
        installClip("pump_rack",           S::synthPumpRack(303u));
        installClip("reload_shell",        S::synthReloadShell(404u));
        installClip("mag_reload",          S::synthMagReload(457u));
        installClip("pin_pull",            S::synthPinPull(487u));
        installClip("dry_fire",            S::synthDryFire(505u));
        installClip("flesh_hit",           S::synthFleshHit(606u));
        installClip("armor_hit",           S::synthMetalImpact(707u, true));
        installClip("bone_crack",          S::synthBoneCrack(808u));
        installClip("dismember",           S::synthDismember(909u, false));
        installClip("gib_splat",           S::synthDismember(1010u, true));
        installClip("limb_thud",           S::synthLimbThud(1111u));
        installClip("ricochet",            S::synthMetalImpact(1212u, false));
        installClip("glass_shatter",       S::synthGlassShatter(1249u));
        installClip("concrete_fracture",   S::synthConcreteFracture(1277u));
        installClip("mech_hydraulic_snap", S::synthMechHydraulicSnap(1291u));
        installClip("chitin_crack",        S::synthChitinCrack(1301u));
        installClip("blast_boom",          S::synthExplosion(1313u));
        installClip("footstep",            S::synthFootstep(1414u));
    }

    audio::AudioEngine engine_;
    bool ready_ = false;
    float masterVolume_ = 0.85f;
    bool muted_ = false;
};

} // namespace aiverse::demo::anatomy_fps
