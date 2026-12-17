#pragma once
#include "Audio.h"
#include "engine/core/ECS.h"
#include "engine/core/Fixed.h"

namespace aiverse::audio {

// Detached presentation component. Only the mixer owns a playback voice.
struct AudioEmitter {
    VoiceId voice = kNoVoice;
    SoundId sound = kNoSound;
    Vec3 position{};
    bool seen = false;
};

// SIMD: exempt — voice lifetime operations call the mixer in event order.
// GPU-TWIN: exempt — presentation handles and host playback commands.
inline void refreshEmitter(Pool<AudioEmitter>& rows, AudioEngine& mixer, Entity entity,
                           SoundId sound, Vec3 position) {
    const float x = float(position.x.toDouble()), y = float(position.y.toDouble()), z = float(position.z.toDouble());
    if (auto* old = rows.tryGet(entity.index)) {
        if (rows.hasEntity(entity) && old->sound == sound && mixer.voiceState(old->voice).playing) {
            if (old->position != position) {
                mixer.setVoicePosition(old->voice, x, y, z);
                old->position = position;
            }
            old->seen = true;
            return;
        }
        // Detached pools cannot infer retirement when a simulation slot is reused.
        mixer.stop(old->voice, 0.15f);
        rows.remove(entity.index);
    }
    PlayParams params;
    params.positional = true;
    params.x = x;
    params.y = y;
    params.z = z;
    params.loop = 1;
    const auto voice = mixer.play(sound, params);
    if (voice != kNoVoice) rows.emplace(entity, voice, sound, position, true);
}

inline void finishEmitters(Pool<AudioEmitter>& rows, AudioEngine& mixer) {
    for (size_t i = 0; i < rows.size();) {
        auto& row = rows.dataAt(i);
        if (row.seen) {
            row.seen = false;
            ++i;
        } else {
            mixer.stop(row.voice, 0.15f);
            rows.remove(rows.entityAt(i).index);
        }
    }
}

} // namespace aiverse::audio
