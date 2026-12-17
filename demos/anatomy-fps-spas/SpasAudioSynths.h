#pragma once
// Self-contained 44.1 kHz procedural PCM sound synthesizers for the Schism Showcase Range.
// Produces weapon gunfire, mechanical reloads, plasma slicer arcs, glass/concrete fracture,
// mech hydraulic snaps, spider chitin crunches, organic trauma/gibs, blasts, and footsteps.

#include "engine/audio/Audio.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct SpasAudioSynths final {
    static constexpr int kSampleRate = 44100;
    static constexpr float kTwoPi = 6.28318530718f;

    static float nextNoise(uint32_t& rng) noexcept {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return static_cast<float>(rng & 0xFFFFu) / 32767.5f - 1.0f;
    }

    static std::shared_ptr<audio::Clip> finalizeClip(const std::vector<float>& buf) {
        auto clip = std::make_shared<audio::Clip>();
        clip->channels = 1;
        clip->sampleRate = kSampleRate;
        clip->pcm.resize(buf.size());
        for (std::size_t i = 0; i < buf.size(); ++i) {
            clip->pcm[i] = static_cast<int16_t>(std::clamp(std::tanh(buf[i]), -1.0f, 1.0f) * 32000.0f);
        }
        clip->rms = audio::measureRms(*clip);
        return clip;
    }

    static std::shared_ptr<audio::Clip> synthCarbine(uint32_t seed) {
        std::vector<float> buf(static_cast<std::size_t>(0.34f * float(kSampleRate)), 0.0f);
        uint32_t rng = seed;
        float lp = 0.0f, hp = 0.0f, phase = 0.0f;
        for (std::size_t i = 0; i < buf.size(); ++i) {
            const float t = float(i) / float(kSampleRate), w = nextNoise(rng);
            lp += 0.32f * (w - lp);
            hp += 0.55f * (w - hp);
            phase += (95.0f + 240.0f * std::exp(-t * 68.0f)) / float(kSampleRate);
            const float bolt = (t > 0.014f && t < 0.048f)
                ? std::sin(kTwoPi * 3100.0f * t) * std::exp(-(t - 0.014f) * 130.0f) * 0.28f : 0.0f;
            buf[i] = (w - hp) * std::exp(-t * 115.0f) * 1.15f +
                     std::sin(kTwoPi * phase) * std::exp(-t * 36.0f) * 0.65f +
                     lp * std::exp(-t * 14.5f) * 0.65f + bolt;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthShotgun(bool isSlug, uint32_t seed) {
        std::vector<float> buf(static_cast<std::size_t>((isSlug ? 0.56f : 0.62f) * float(kSampleRate)), 0.0f);
        uint32_t rng = seed;
        float lp1 = 0.0f, lp2 = 0.0f, phase = 0.0f;
        for (std::size_t i = 0; i < buf.size(); ++i) {
            const float t = float(i) / float(kSampleRate), w = nextNoise(rng);
            phase += (34.0f + ((isSlug ? 165.0f : 135.0f) - 34.0f) * std::exp(-t * 28.0f)) / float(kSampleRate);
            lp1 += 0.24f * (w - lp1);
            lp2 += 0.065f * (w - lp2);
            const float bolt = (t > 0.004f && t < 0.025f)
                ? std::sin(kTwoPi * 2400.0f * t) * std::exp(-(t - 0.004f) * 160.0f) * 0.18f : 0.0f;
            buf[i] = w * std::exp(-t * (isSlug ? 75.0f : 58.0f)) * 0.85f +
                     std::sin(kTwoPi * phase) * std::exp(-t * 14.0f) * 0.95f +
                     lp1 * std::exp(-t * 9.5f) * 1.15f + lp2 * std::exp(-t * 4.4f) * 0.45f + bolt;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthSlicerCut(uint32_t seed) {
        std::vector<float> buf(static_cast<std::size_t>(0.36f * float(kSampleRate)), 0.0f);
        uint32_t rng = seed;
        float p1 = 0.0f, p2 = 0.0f;
        for (std::size_t i = 0; i < buf.size(); ++i) {
            const float t = float(i) / float(kSampleRate);
            const float env = std::sin(std::min(1.0f, t / 0.03f) * 1.5707963f) * std::exp(-t * 9.5f);
            p1 += (420.0f + 1350.0f * std::exp(-t * 16.0f)) / float(kSampleRate);
            p2 += (180.0f + 420.0f * std::exp(-t * 10.0f)) / float(kSampleRate);
            buf[i] = (std::sin(kTwoPi * p1) * 0.55f + std::sin(kTwoPi * p2) * 0.45f) * env +
                     nextNoise(rng) * std::exp(-t * 28.0f) * 0.55f;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthSlicerRotate(uint32_t seed) {
        std::vector<float> buf(static_cast<std::size_t>(0.075f * float(kSampleRate)), 0.0f);
        uint32_t rng = seed;
        for (std::size_t i = 0; i < buf.size(); ++i) {
            const float t = float(i) / float(kSampleRate);
            buf[i] = std::sin(kTwoPi * (1450.0f + 900.0f * t * 10.0f) * t) * std::exp(-t * 62.0f) * 0.52f +
                     nextNoise(rng) * std::exp(-t * 150.0f) * 0.25f;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthPumpRack(uint32_t seed) {
        std::vector<float> buf(static_cast<std::size_t>(0.28f * float(kSampleRate)), 0.0f);
        uint32_t rng = seed;
        float hp = 0.0f;
        for (std::size_t i = 0; i < buf.size(); ++i) {
            const float t = float(i) / float(kSampleRate), w = nextNoise(rng);
            hp += 0.35f * (w - hp);
            const float bright = w - hp;
            const float c1 = (t >= 0.005f && t < 0.095f)
                ? std::exp(-(t - 0.005f) * 42.0f) * (bright * 0.55f + std::sin(kTwoPi * 1650.0f * t) * 0.22f) : 0.0f;
            const float c2 = (t >= 0.135f && t < 0.255f)
                ? std::exp(-(t - 0.135f) * 38.0f) * (bright * 0.65f + std::sin(kTwoPi * 2150.0f * t) * 0.26f) : 0.0f;
            buf[i] = c1 + c2;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthReloadShell(uint32_t seed) {
        std::vector<float> buf(static_cast<std::size_t>(0.14f * float(kSampleRate)), 0.0f);
        uint32_t rng = seed;
        float lp = 0.0f;
        for (std::size_t i = 0; i < buf.size(); ++i) {
            const float t = float(i) / float(kSampleRate), w = nextNoise(rng);
            lp += 0.22f * (w - lp);
            const float latch = (t > 0.055f) ? std::exp(-(t - 0.055f) * 60.0f) * std::sin(kTwoPi * 2450.0f * t) * 0.35f : 0.0f;
            buf[i] = std::exp(-t * 48.0f) * (std::sin(kTwoPi * 1180.0f * t) * 0.35f + (w - lp) * 0.4f) + latch;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthMagReload(uint32_t seed) {
        std::vector<float> buf(static_cast<std::size_t>(0.34f * float(kSampleRate)), 0.0f);
        uint32_t rng = seed;
        for (std::size_t i = 0; i < buf.size(); ++i) {
            const float t = float(i) / float(kSampleRate), w = nextNoise(rng);
            const float seat = (t < 0.12f) ? std::exp(-t * 48.0f) * (std::sin(kTwoPi * 760.0f * t) * 0.50f + w * 0.35f) : 0.0f;
            const float slap = (t >= 0.16f) ? std::exp(-(t - 0.16f) * 52.0f) * (std::sin(kTwoPi * 1950.0f * t) * 0.48f + w * 0.45f) : 0.0f;
            buf[i] = seat + slap;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthPinPull(uint32_t seed) {
        std::vector<float> buf(static_cast<std::size_t>(0.16f * float(kSampleRate)), 0.0f);
        uint32_t rng = seed;
        for (std::size_t i = 0; i < buf.size(); ++i) {
            const float t = float(i) / float(kSampleRate);
            buf[i] = std::sin(kTwoPi * 4250.0f * t) * std::exp(-t * 34.0f) * 0.38f +
                     std::sin(kTwoPi * 6120.0f * t) * std::exp(-t * 42.0f) * 0.26f +
                     nextNoise(rng) * std::exp(-t * 70.0f) * 0.32f;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthDryFire(uint32_t seed) {
        std::vector<float> buf(static_cast<std::size_t>(0.06f * float(kSampleRate)), 0.0f);
        uint32_t rng = seed;
        for (std::size_t i = 0; i < buf.size(); ++i) {
            const float t = float(i) / float(kSampleRate);
            buf[i] = std::exp(-t * 140.0f) * (std::sin(kTwoPi * 2900.0f * t) * 0.45f + nextNoise(rng) * 0.35f);
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthFleshHit(uint32_t seed) {
        std::vector<float> buf(static_cast<std::size_t>(0.18f * float(kSampleRate)), 0.0f);
        uint32_t rng = seed;
        float lp = 0.0f, phase = 0.0f;
        for (std::size_t i = 0; i < buf.size(); ++i) {
            const float t = float(i) / float(kSampleRate), w = nextNoise(rng);
            lp += 0.12f * (w - lp);
            phase += (65.0f + 140.0f * std::exp(-t * 42.0f)) / float(kSampleRate);
            buf[i] = std::sin(kTwoPi * phase) * std::exp(-t * 28.0f) * 0.72f + lp * std::exp(-t * 22.0f) * 0.85f;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthMetalImpact(uint32_t seed, bool armor) {
        std::vector<float> buf(static_cast<std::size_t>((armor ? 0.22f : 0.28f) * float(kSampleRate)), 0.0f);
        uint32_t rng = seed;
        float phase = 0.0f;
        for (std::size_t i = 0; i < buf.size(); ++i) {
            const float t = float(i) / float(kSampleRate), w = nextNoise(rng);
            const float f1 = armor ? 1280.0f : (2400.0f - 1100.0f * std::min(1.0f, t * 4.0f));
            phase += f1 / float(kSampleRate);
            buf[i] = std::sin(kTwoPi * phase) * std::exp(-t * 16.0f) * 0.45f +
                     std::sin(kTwoPi * (f1 * 1.47f) * t) * std::exp(-t * 22.0f) * 0.28f +
                     w * std::exp(-t * 90.0f) * 0.45f;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthBoneCrack(uint32_t seed) {
        std::vector<float> buf(static_cast<std::size_t>(0.20f * float(kSampleRate)), 0.0f);
        uint32_t rng = seed;
        float lp = 0.0f;
        for (std::size_t i = 0; i < buf.size(); ++i) {
            const float t = float(i) / float(kSampleRate), w = nextNoise(rng);
            lp += 0.30f * (w - lp);
            const float bp = lp - 0.5f * w;
            const float s1 = std::exp(-t * 68.0f) * (bp * 1.35f + std::sin(kTwoPi * 920.0f * t) * 0.3f);
            const float s2 = (t > 0.032f) ? std::exp(-(t - 0.032f) * 55.0f) * (bp * 1.15f + std::sin(kTwoPi * 710.0f * t) * 0.25f) : 0.0f;
            buf[i] = s1 + s2;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthDismember(uint32_t seed, bool isGib) {
        std::vector<float> buf(static_cast<std::size_t>((isGib ? 0.44f : 0.36f) * float(kSampleRate)), 0.0f);
        uint32_t rng = seed;
        float lp = 0.0f, lpSlow = 0.0f, phase = 0.0f;
        for (std::size_t i = 0; i < buf.size(); ++i) {
            const float t = float(i) / float(kSampleRate), w = nextNoise(rng);
            lp += 0.22f * (w - lp);
            lpSlow += 0.055f * (w - lpSlow);
            phase += (55.0f + (isGib ? 175.0f : 120.0f) * std::exp(-t * 24.0f)) / float(kSampleRate);
            const float tear = (lp - lpSlow) * std::exp(-t * 11.0f) * (1.0f + 0.5f * std::sin(kTwoPi * 42.0f * t));
            buf[i] = std::sin(kTwoPi * phase) * std::exp(-t * 14.0f) * (isGib ? 1.1f : 0.8f) +
                     tear * 0.9f + lpSlow * std::exp(-t * 7.0f) * (isGib ? 1.2f : 0.9f);
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthLimbThud(uint32_t seed) {
        std::vector<float> buf(static_cast<std::size_t>(0.22f * float(kSampleRate)), 0.0f);
        uint32_t rng = seed;
        float lp = 0.0f, phase = 0.0f;
        for (std::size_t i = 0; i < buf.size(); ++i) {
            const float t = float(i) / float(kSampleRate), w = nextNoise(rng);
            lp += 0.09f * (w - lp);
            phase += (48.0f + 95.0f * std::exp(-t * 34.0f)) / float(kSampleRate);
            buf[i] = std::sin(kTwoPi * phase) * std::exp(-t * 20.0f) * 0.85f + lp * std::exp(-t * 24.0f) * 0.55f;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthGlassShatter(uint32_t seed) {
        std::vector<float> buf(static_cast<std::size_t>(0.62f * float(kSampleRate)), 0.0f);
        uint32_t rng = seed;
        static constexpr float kModes[7] = {2420.0f, 3190.0f, 4110.0f, 5280.0f, 6430.0f, 7610.0f, 8920.0f};
        for (std::size_t i = 0; i < buf.size(); ++i) {
            const float t = float(i) / float(kSampleRate), w = nextNoise(rng);
            float chime = 0.0f;
            for (int m = 0; m < 7; ++m) {
                const float delay = float(m) * 0.018f;
                if (t >= delay) {
                    const float lt = t - delay;
                    chime += std::sin(kTwoPi * kModes[m] * lt) * std::exp(-lt * (12.0f + float(m) * 2.2f)) * 0.24f;
                }
            }
            const float tinkle = (t > 0.08f) ? (w * std::sin(kTwoPi * 5800.0f * t) * std::exp(-(t - 0.08f) * 8.0f) * 0.22f) : 0.0f;
            buf[i] = w * std::exp(-t * 48.0f) * 0.72f + chime + tinkle;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthConcreteFracture(uint32_t seed) {
        std::vector<float> buf(static_cast<std::size_t>(0.55f * float(kSampleRate)), 0.0f);
        uint32_t rng = seed;
        float lp1 = 0.0f, lp2 = 0.0f, phase = 0.0f;
        for (std::size_t i = 0; i < buf.size(); ++i) {
            const float t = float(i) / float(kSampleRate), w = nextNoise(rng);
            lp1 += 0.18f * (w - lp1);
            lp2 += 0.04f * (w - lp2);
            phase += (42.0f + 120.0f * std::exp(-t * 26.0f)) / float(kSampleRate);
            buf[i] = std::sin(kTwoPi * phase) * std::exp(-t * 14.0f) * 0.85f +
                     (lp1 - lp2) * std::exp(-t * 9.5f) * 1.15f + lp2 * std::exp(-t * 5.0f) * 0.75f;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthMechHydraulicSnap(uint32_t seed) {
        std::vector<float> buf(static_cast<std::size_t>(0.48f * float(kSampleRate)), 0.0f);
        uint32_t rng = seed;
        float hp = 0.0f;
        for (std::size_t i = 0; i < buf.size(); ++i) {
            const float t = float(i) / float(kSampleRate), w = nextNoise(rng);
            hp += 0.25f * (w - hp);
            buf[i] = std::sin(kTwoPi * 460.0f * t) * std::exp(-t * 14.0f) * 0.65f +
                     std::sin(kTwoPi * 1190.0f * t) * std::exp(-t * 22.0f) * 0.42f +
                     (w - hp) * std::exp(-t * 7.5f) * 0.65f;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthChitinCrack(uint32_t seed) {
        std::vector<float> buf(static_cast<std::size_t>(0.24f * float(kSampleRate)), 0.0f);
        uint32_t rng = seed;
        float lp = 0.0f;
        for (std::size_t i = 0; i < buf.size(); ++i) {
            const float t = float(i) / float(kSampleRate), w = nextNoise(rng);
            lp += 0.28f * (w - lp);
            const float snap = std::exp(-t * 75.0f) * (std::sin(kTwoPi * 1550.0f * t) * 0.55f + (w - lp) * 1.05f);
            const float pop = (t > 0.028f) ? std::exp(-(t - 0.028f) * 42.0f) * (std::sin(kTwoPi * 880.0f * t) * 0.42f + lp * 0.70f) : 0.0f;
            buf[i] = snap + pop;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthExplosion(uint32_t seed) {
        std::vector<float> buf(static_cast<std::size_t>(1.25f * float(kSampleRate)), 0.0f);
        uint32_t rng = seed;
        float lp1 = 0.0f, lp2 = 0.0f, phase = 0.0f;
        for (std::size_t i = 0; i < buf.size(); ++i) {
            const float t = float(i) / float(kSampleRate), w = nextNoise(rng);
            lp1 += 0.14f * (w - lp1);
            lp2 += 0.035f * (w - lp2);
            phase += (28.0f + 95.0f * std::exp(-t * 10.0f)) / float(kSampleRate);
            buf[i] = std::sin(kTwoPi * phase) * std::exp(-t * 4.5f) * 1.15f +
                     lp1 * std::exp(-t * 5.2f) * 1.10f + lp2 * std::exp(-t * 2.2f) * 0.90f;
        }
        return finalizeClip(buf);
    }

    static std::shared_ptr<audio::Clip> synthFootstep(uint32_t seed) {
        std::vector<float> buf(static_cast<std::size_t>(0.09f * float(kSampleRate)), 0.0f);
        uint32_t rng = seed;
        float lp = 0.0f;
        for (std::size_t i = 0; i < buf.size(); ++i) {
            const float t = float(i) / float(kSampleRate), w = nextNoise(rng);
            lp += 0.10f * (w - lp);
            buf[i] = lp * std::exp(-t * 36.0f) * 0.95f + std::sin(kTwoPi * 72.0f * t) * std::exp(-t * 45.0f) * 0.35f;
        }
        return finalizeClip(buf);
    }
};

} // namespace aiverse::demo::anatomy_fps
