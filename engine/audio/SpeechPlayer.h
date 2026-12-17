// Speech lines through the audio engine (VOCE, engine/audio/speech): named voices from audio.json, a cache of
// synthesized lines, playback through a bank sound (bus, 3D, limits, ducking) and the line state for lips and
// subtitles. Presentation only: the simulation never waits for or reads speech.
//
//   audio.json:
//   "speech": {
//     "sound": "speech",                    // bank sound the lines play through (built-in "speech": voice bus,
//                                           // 8 at once, ducks music by 40 %); a voice may name its own
//     "cache": 64,                          // synthesized lines kept for replays
//     "voices": {
//       "narrator": {"preset": "female", "rate": 0.95},
//       "guard":    {"preset": "male", "pitch": 98, "seed": 7, "vary": true},   // vary: per-character offsets
//       "drone":    {"preset": "robot", "sound": "radio"}
//     }
//   }
//
// Voice keys: preset, pitch, pitchRange, formantScale, rate, breathiness, roughness, tilt, volume, whisper, robot,
// seed, vary, sound, lang ("ru" | "en" | "auto"), baked, neural, speaker.
//
// "baked": "speech/irina" — lines recorded or generated ahead of time by an external voice (VOCE S6, tools/speech/
// bake_lines.py with a provider such as Piper or a cloud TTS): the file <baked>/<bakedLineKey(text)>.wav is played
// when it exists; lips and word times come from the engine's own plan of the text, stretched onto the voiced part of
// the recording. Lines without a file are synthesized with the voice's formant settings (warning once per voice).
//
// "neural": "voices/ru-irinia-medium.onnx" — a Piper / VITS voice rendered on the device (VOCE S6b, SYNAPSE; the
// config <model>.json sits next to it; "speaker" picks a voice of a multi-speaker model; a Kokoro model also needs
// "style": "voices/sveta.bin", its voice's style pack). Rendering takes about as
// long as the line itself on a desktop CPU, so it runs off the game thread (setNeural, NeuralSpeechBackend.h): a
// speaker's line starts when its audio is ready, a queued line is rendered while the one before it plays, and
// prepare() renders ahead (dialogue). Lips and word times come from the model's own per-phoneme durations. Without a
// backend (a build without SYNAPSE) or when the model cannot be read the voice falls back to formant synthesis
// (warning once per voice). "rate" and "volume" apply; the formant settings do not.
#pragma once
#include "Audio.h"
#include "speech/Speech.h"

#include <array>
#include <functional>
#include "engine/core/ECS.h"
#include <map>
#include <set>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aiverse {
class Json;
}

namespace aiverse::audio {

struct SpeechVoiceDef {
    std::string name;
    speech::Voice voice;
    speech::Lang lang = speech::Lang::Auto;
    bool vary = false;            // offset pitch / formants / rate per character seed
    std::string sound;            // bank sound used for playback ("" = the speech section's sound)
    std::string baked;            // content folder of pre-rendered lines ("" = always synthesize)
    std::string neural;           // content path of a Piper / VITS model rendered on the device ("" = none)
    int speaker = 0;              // speaker of a multi-speaker neural model
    std::string style;            // Kokoro: content path of the voice's style pack (voices/<name>.bin)
};

// One neural line to render (SpeechPlayer -> backend).
struct NeuralLineRequest {
    std::string model;            // content path of the .onnx (config: model + ".json")
    std::string text;
    speech::Voice voice;
    speech::Lang lang = speech::Lang::Auto;
    int speaker = 0;
    std::string style;            // Kokoro style pack (content path), "" for Piper
};
// Renders neural voices (implemented by aiverse_speech_neural, engine/audio/NeuralSpeechBackend.h, so the audio
// library does not link SYNAPSE). submit / take run lines off the calling thread; render() blocks (Studio, tools).
class SpeechNeuralBackend {
public:
    virtual ~SpeechNeuralBackend() = default;
    virtual uint64_t submit(NeuralLineRequest request) = 0;   // ticket, 0 = refused
    // True once the ticket finished (then forgotten): out holds the line, or error says why it failed.
    virtual bool take(uint64_t ticket, speech::SpeechAudio& out, std::string& error) = 0;
    virtual bool render(const NeuralLineRequest& request, speech::SpeechAudio& out, std::string& error) = 0;
};

// File name (without folder and extension) of a baked line: 16 hex digits of FNV-1a 64 over the text with leading /
// trailing whitespace removed and inner whitespace runs collapsed to one space (tools/speech/bake_lines.py matches).
std::string bakedLineKey(std::string_view text);
// Stretches planned speech onto a recording, piece by piece: the span from the first to the last non-silent phone
// maps onto the voiced part of `clip` (first / last 10 ms window above 3 % of the peak), and the plan's pauses (silent
// phones of 40 ms or more between words) map onto the recording's longest quiet runs (80 ms or more) when it has
// enough of them. Viseme keys, phones and words move along.
void alignToClip(speech::Utterance& u, std::vector<speech::VisemeKey>& keys, const Clip& clip);

// One synthesized line, shared by the cache and every voice that plays it.
struct SpeechLine {
    std::shared_ptr<const Clip> clip;
    speech::Utterance utterance;
    std::vector<speech::VisemeKey> visemes;
    std::string text;
    float seconds() const { return utterance.seconds; }
};

// What a playing line is doing now (one audio period behind, like voiceState).
struct SpeechState {
    bool playing = false;
    float time = 0;               // seconds into the line
    int word = -1;                // index into line->utterance.words, -1 between words
    std::array<float, speech::kVisemes> visemes{};   // mouth blend weights (vivid::Viseme order)
    std::shared_ptr<const SpeechLine> line;
};

// A line for a speaking character (dialogue, barks, LLM replies): one line at a time per speaker, the rest queued.
struct SpeakOrder {
    uint64_t speaker = 0;        // any stable id (entity, NPC id); 0 = anonymous (never queued, plays at once)
    std::string voice, text;
    std::string label;           // name shown in subtitles ("" = none)
    PlayParams params;           // position, gain (clip is ignored)
    uint32_t seed = 0;           // character seed for "vary" voices (0 = speaker id)
    int priority = 0;            // a higher-priority order goes before queued lower ones
    bool interrupt = false;      // stop the speaker's current line and drop its queue
};
// One subtitle line: a speaker's line that is playing now.
struct SpeechCaption {
    uint64_t speaker = 0;
    VoiceId voice = kNoVoice;
    std::string label, text;
    int word = -1;                       // index of the word being spoken, -1 between words
    uint32_t wordBegin = 0, wordEnd = 0; // its byte range in text
    float time = 0, seconds = 0;
};

class SpeechPlayer {
public:
    explicit SpeechPlayer(AudioEngine& engine) : engine_(engine) {}
    // Reads the bank's "speech" section (absent = no named voices; "default" still works). False with a readable
    // message on malformed data.
    bool load(const Json& bank, std::string* error = nullptr);
    // Reads baked lines ("baked" voices); the game client passes platform::readContentFile.
    void setReader(std::function<bool(const std::string& path, std::string& out)> reader) { reader_ = std::move(reader); }
    size_t bakedHits() const { return bakedHits_; }
    // Renders "neural" voices (null = they fall back to formant synthesis).
    void setNeural(std::shared_ptr<SpeechNeuralBackend> backend) { neural_ = std::move(backend); }
    bool hasNeural() const { return neural_ != nullptr; }
    bool usesNeural() const;   // some voice names a "neural" model
    void clear();
    // Adds or replaces a voice (Studio, scripts).
    void defineVoice(SpeechVoiceDef def);
    const SpeechVoiceDef* voice(std::string_view name) const;
    std::vector<std::string> voiceNames() const;

    // Synthesized line (cached by voice, character seed and text). Unknown voice: the "default" male voice.
    // A neural voice renders here on the calling thread (blocks); playback paths use prepare() instead.
    std::shared_ptr<const SpeechLine> line(std::string_view voice, std::string_view text, uint32_t characterSeed = 0);
    // True when the line can play now; otherwise starts rendering it (neural voices) and returns false.
    bool prepare(std::string_view voice, std::string_view text, uint32_t characterSeed = 0);
    size_t rendering() const { return pending_.size(); }   // neural lines being rendered
    // Plays a line; p.clip is ignored. kNoVoice when nothing plays (no mixer, no playback sound, empty text) and while
    // a neural line renders (it then plays once ready, from update()).
    VoiceId say(std::string_view voice, std::string_view text, const PlayParams& p = {}, uint32_t characterSeed = 0);
    SpeechState state(VoiceId v) const;
    void stop(VoiceId v, float fade = 0.05f) { engine_.stop(v, fade); }
    // Forget finished lines and start the next queued line of every speaker whose line ended (once per frame).
    void update();

    // Speaking characters: queue a line (starts now when the speaker is silent). Returns the voice when it started now.
    VoiceId speak(SpeakOrder order);
    VoiceId speakerVoice(uint64_t speaker) const;          // the line playing for a speaker (lips), kNoVoice when silent
    size_t queued(uint64_t speaker) const;                 // lines waiting (a line being rendered counts)
    void moveSpeaker(uint64_t speaker, float x, float y, float z);   // follows a moving character (current and queued lines)
    void silence(uint64_t speaker, float fade = 0.1f);     // stops the line and drops the queue
    std::vector<SpeechCaption> captions() const;           // playing speaker lines, oldest first

    size_t cached() const { return cache_.size(); }
    size_t cacheHits() const { return hits_; }
    size_t cacheMisses() const { return misses_; }
    const std::vector<std::string>& warnings() const { return warnings_; }

private:
    std::function<bool(const std::string&, std::string&)> reader_;
    size_t bakedHits_ = 0;
    std::set<std::string> warnedBaked_;
    std::shared_ptr<SpeechLine> bakedLine(const SpeechVoiceDef& def, const speech::Voice& v, std::string_view text);
    using LineHash = uint64_t;   // FNV of voice settings + text (a cache key, not an entity)
    struct LineKey { SpeechVoiceDef def; speech::Voice voice; LineHash key = 0; };
    LineKey lineKey(std::string_view voice, std::string_view text, uint32_t characterSeed) const;
    std::shared_ptr<const SpeechLine> cachedLine(uint64_t key);
    void remember(uint64_t key, std::shared_ptr<const SpeechLine> line);
    std::shared_ptr<const SpeechLine> neuralLine(const LineKey& k, speech::SpeechAudio&& audio, std::string_view text);
    std::shared_ptr<const SpeechLine> formantLine(const LineKey& k, std::string_view text);
    void warnNeural(const SpeechVoiceDef& def, const std::string& why);
    VoiceId play(std::string_view voice, std::shared_ptr<const SpeechLine> line, const PlayParams& p);
    std::shared_ptr<SpeechNeuralBackend> neural_;
    struct Pending { uint64_t ticket = 0; LineKey key; std::string text; };
    std::unordered_map<LineHash, Pending> pending_;
    // Neural lines sent through say() / anonymous speak(): played once rendered.
    struct Waiting { uint64_t key = 0; std::string voice, text; PlayParams params; uint32_t seed = 0; };
    std::vector<Waiting> waiting_;
    std::unordered_map<LineHash, std::shared_ptr<const SpeechLine>> rendered_;   // finished, someone still waits
    std::set<std::string> warnedNeural_;
    AudioEngine& engine_;
    std::map<std::string, SpeechVoiceDef, std::less<>> voices_;
    std::string sound_ = "speech";
    size_t cacheMax_ = 64, hits_ = 0, misses_ = 0;
    // Ordered by synthesis hash, independent of speaker identity. Each
    // asset has one entry and hits only advance its recency stamp.
    struct CachedLine {
        LineHash hash;
        uint64_t used;
        std::shared_ptr<const SpeechLine> line;
    };
    std::vector<CachedLine> cache_;
    uint64_t cacheClock_ = 0;
    CachedLine* lookup(LineHash key);
    std::unordered_map<VoiceId, std::shared_ptr<const SpeechLine>> playing_;
    struct Speaker {
        uint64_t id = 0;
        VoiceId current = kNoVoice;
        std::string label;
        uint64_t started = 0;
        std::vector<SpeakOrder> queue;
        std::vector<SpeakOrder> rendering;   // the next line, waiting for its neural audio (0 or 1 entries)
    };
    // Stable external IDs can use all 64 bits, including different
    // generations sharing an index. Only handles live in the sorted join.
    World speechWorld_;
    std::vector<Entity> speakerOrder_;
    size_t speakerSlot(uint64_t id) const;
    Entity speakerEntity(uint64_t id) const;
    uint64_t starts_ = 0;
    VoiceId start(Speaker& s, SpeakOrder& o);
    std::vector<std::string> warnings_;
};

// Parses one voice object (keys above) on top of `out`. Empty string when valid, else the error.
std::string parseSpeechVoice(const Json& j, SpeechVoiceDef& out);

} // namespace aiverse::audio
