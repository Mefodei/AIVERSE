#include "SpeechPlayer.h"
#include "../data/Json.h"

#include <algorithm>
#include <cmath>

namespace aiverse::audio {
namespace {

uint64_t fnv(uint64_t h, const void* data, size_t n) {
    auto* p = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 1099511628211ull; }
    return h;
}
uint64_t voiceKey(const speech::Voice& v, speech::Lang lang, uint64_t h) {
    const float f[] = {v.pitch, v.pitchRange, v.formantScale, v.rate, v.breathiness, v.roughness, v.tilt, v.volume};
    h = fnv(h, f, sizeof f);
    const uint32_t b[] = {v.whisper ? 1u : 0u, v.robot ? 1u : 0u, v.seed, uint32_t(lang)};
    return fnv(h, b, sizeof b);
}

} // namespace

std::string bakedLineKey(std::string_view text) {
    std::string norm;
    bool space = false;
    for (char c : text) {
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') { space = !norm.empty(); continue; }
        if (space) norm += ' ';
        space = false;
        norm += c;
    }
    const uint64_t h = fnv(1469598103934665603ull, norm.data(), norm.size());
    static const char* hex = "0123456789abcdef";
    std::string out(16, '0');
    for (int i = 0; i < 16; ++i) out[size_t(i)] = hex[(h >> (60 - 4 * i)) & 15];
    return out;
}

void alignToClip(speech::Utterance& u, std::vector<speech::VisemeKey>& keys, const Clip& clip) {
    const size_t frames = clip.frames();
    if (!frames || clip.sampleRate <= 0) return;
    const int ch = std::max(1, clip.channels);
    const size_t win = std::max<size_t>(1, size_t(clip.sampleRate) / 100);   // 10 ms windows
    int peak = 1;
    for (int16_t x : clip.pcm) peak = std::max(peak, std::abs(int(x)));
    const double thr = 0.03 * peak;
    const size_t windows = (frames + win - 1) / win;
    std::vector<char> loud(windows, 0);
    for (size_t w = 0; w < windows; ++w) {
        int e = 0;
        for (size_t f = w * win; f < std::min(frames, (w + 1) * win); ++f)
            for (int c = 0; c < ch; ++c) e = std::max(e, std::abs(int(clip.pcm[f * size_t(ch) + size_t(c)])));
        loud[w] = e > thr;
    }
    size_t a = 0, b = windows;
    while (a < windows && !loud[a]) ++a;
    while (b > a && !loud[b - 1]) --b;
    const float total = clip.seconds();
    const float sec = float(win) / float(clip.sampleRate);
    const float v0 = float(a) * sec, v1 = std::min(total, float(b) * sec);
    // Planned voiced span and its pauses (silence between words: commas, sentence ends).
    float p0 = -1, p1 = 0;
    for (const auto& ph : u.phones)
        if (ph.ph != speech::Ph::Sil) { if (p0 < 0) p0 = ph.start; p1 = ph.start + ph.duration; }
    std::vector<std::pair<float, float>> anchors;   // planned time -> recording time, increasing
    if (p0 < 0 || p1 <= p0 || v1 <= v0) {
        anchors = {{0.0f, 0.0f}, {std::max(u.seconds, 1e-3f), total}};
    } else {
        std::vector<std::pair<float, float>> planGaps;
        for (const auto& ph : u.phones)
            if (ph.ph == speech::Ph::Sil && ph.start > p0 && ph.start + ph.duration < p1 && ph.duration >= 0.04f)
                planGaps.push_back({ph.start, ph.start + ph.duration});
        // Quiet runs of 80 ms or more inside the recording's voiced span; the longest ones are the pauses.
        std::vector<std::pair<size_t, size_t>> recGaps;
        for (size_t w = a; w < b;) {
            if (loud[w]) { ++w; continue; }
            size_t e = w;
            while (e < b && !loud[e]) ++e;
            if (e - w >= 8) recGaps.push_back({w, e});
            w = e;
        }
        anchors.push_back({p0, v0});
        if (!planGaps.empty() && recGaps.size() >= planGaps.size()) {
            std::sort(recGaps.begin(), recGaps.end(), [](auto& x, auto& y) { return x.second - x.first > y.second - y.first; });
            recGaps.resize(planGaps.size());
            std::sort(recGaps.begin(), recGaps.end());
            for (size_t i = 0; i < planGaps.size(); ++i) {
                anchors.push_back({planGaps[i].first, float(recGaps[i].first) * sec});
                anchors.push_back({planGaps[i].second, float(recGaps[i].second) * sec});
            }
        }
        anchors.push_back({p1, v1});
        if (p0 > 0) anchors.insert(anchors.begin(), {0.0f, 0.0f});
        if (u.seconds > p1) anchors.push_back({u.seconds, total});
    }
    auto map = [&](float t) {
        if (t <= anchors.front().first) return std::clamp(anchors.front().second, 0.0f, total);
        for (size_t i = 1; i < anchors.size(); ++i) {
            const auto& [x0, y0] = anchors[i - 1];
            const auto& [x1, y1] = anchors[i];
            if (t <= x1) return std::clamp(x1 > x0 ? y0 + (t - x0) * (y1 - y0) / (x1 - x0) : y1, 0.0f, total);
        }
        return std::clamp(anchors.back().second, 0.0f, total);
    };
    for (auto& ph : u.phones) { const float e = map(ph.start + ph.duration); ph.start = map(ph.start); ph.duration = e - ph.start; }
    for (auto& w : u.words) { w.start = map(w.start); w.end = map(w.end); }
    for (auto& key : keys) key.time = map(key.time);
    u.seconds = total;
}

std::shared_ptr<SpeechLine> SpeechPlayer::bakedLine(const SpeechVoiceDef& def, const speech::Voice& v, std::string_view text) {
    if (def.baked.empty() || !reader_) return nullptr;
    std::string bytes, err;
    const std::string path = def.baked + "/" + bakedLineKey(text) + ".wav";
    if (!reader_(path, bytes)) {
        if (warnedBaked_.insert(def.name).second)
            warnings_.push_back("speech voice '" + def.name + "': no baked line " + path + " (synthesized instead; run tools/speech/bake_lines.py)");
        return nullptr;
    }
    auto clip = std::make_shared<Clip>();
    if (!decodeClip(bytes, *clip, err)) { warnings_.push_back("speech: " + path + ": " + err); return nullptr; }
    double e = 0;
    for (int16_t x : clip->pcm) e += double(x) * x;
    clip->rms = clip->pcm.empty() ? 0.f : float(std::sqrt(e / double(clip->pcm.size())) / 32768.0);
    speech::SpeakOptions o;
    o.lang = def.lang;
    auto ln = std::make_shared<SpeechLine>();
    ln->utterance = speech::plan(text, v, o);
    ln->visemes = speech::visemeKeys(ln->utterance);
    alignToClip(ln->utterance, ln->visemes, *clip);
    ln->clip = std::move(clip);
    ln->text = std::string(text);
    ++bakedHits_;
    return ln;
}

std::string parseSpeechVoice(const Json& j, SpeechVoiceDef& out) {
    if (!j.isObject()) return "must be an object";
    static const char* kKeys[] = {"preset", "pitch", "pitchRange", "formantScale", "rate", "breathiness", "roughness", "tilt",
                                  "volume", "whisper", "robot", "seed", "vary", "sound", "lang", "baked", "neural", "speaker", "style"};
    for (auto& [k, unused] : j.members())
        if (std::none_of(std::begin(kKeys), std::end(kKeys), [&](const char* x) { return k == x; })) return "unknown key '" + k + "'";
    if (j.has("preset") && !speech::voicePreset(j.getStr("preset"), out.voice)) return "unknown preset '" + j.getStr("preset") + "'";
    auto num = [&](const char* k, float& v) { if (j.has(k)) v = float(j[k].toDouble(v)); };
    num("pitch", out.voice.pitch); num("pitchRange", out.voice.pitchRange); num("formantScale", out.voice.formantScale);
    num("rate", out.voice.rate); num("breathiness", out.voice.breathiness); num("roughness", out.voice.roughness);
    num("tilt", out.voice.tilt); num("volume", out.voice.volume);
    out.voice.whisper = j.getBool("whisper", out.voice.whisper);
    out.voice.robot = j.getBool("robot", out.voice.robot);
    if (j.has("seed")) out.voice.seed = uint32_t(j.getInt("seed", out.voice.seed));
    out.vary = j.getBool("vary", out.vary);
    out.sound = j.getStr("sound", out.sound);
    out.baked = j.getStr("baked", out.baked);
    while (!out.baked.empty() && out.baked.back() == '/') out.baked.pop_back();
    out.neural = j.getStr("neural", out.neural);
    if (!out.neural.empty() && out.neural.size() < 5) return "\"neural\" must name a .onnx model";
    if (j.has("speaker")) out.speaker = int(std::clamp<int64_t>(j.getInt("speaker", 0), 0, 1 << 20));
    out.style = j.getStr("style", out.style);
    const std::string lang = j.getStr("lang", "auto");
    if (lang == "ru") out.lang = speech::Lang::Ru;
    else if (lang == "en") out.lang = speech::Lang::En;
    else if (lang == "auto") out.lang = speech::Lang::Auto;
    else return "unknown lang '" + lang + "' (ru, en, auto)";
    if (auto bad = speech::validate(out.voice); !bad.empty()) return "'" + bad + "' out of range";
    return {};
}

bool SpeechPlayer::load(const Json& bank, std::string* error) {
    clear();
    const Json& s = bank["speech"];
    if (s.isNull()) return true;
    auto fail = [&](const std::string& m) { if (error) *error = "audio: speech: " + m; return false; };
    if (!s.isObject()) return fail("must be an object");
    for (auto& [k, unused] : s.members())
        if (k != "sound" && k != "cache" && k != "voices") warnings_.push_back("speech: unknown key '" + k + "' (sound, cache, voices)");
    sound_ = s.getStr("sound", "speech");
    cacheMax_ = size_t(std::clamp<int64_t>(s.getInt("cache", 64), 0, 4096));
    if (engine_.find(sound_) == kNoSound) warnings_.push_back("speech: unknown sound '" + sound_ + "'");
    if (!s["voices"].isNull() && !s["voices"].isObject()) return fail("\"voices\" must be an object");
    for (auto& [name, j] : s["voices"].members()) {
        SpeechVoiceDef d;
        d.name = name;
        if (auto e = parseSpeechVoice(j, d); !e.empty()) return fail("voice '" + name + "': " + e);
        if (!d.sound.empty() && engine_.find(d.sound) == kNoSound) warnings_.push_back("speech voice '" + name + "': unknown sound '" + d.sound + "'");
        voices_[name] = std::move(d);
    }
    return true;
}

void SpeechPlayer::clear() {
    voices_.clear();
    sound_ = "speech";
    cacheMax_ = 64;
    cache_.clear();
    cacheClock_ = 0;
    playing_.clear();
    speakerOrder_.clear();
    speechWorld_.clear();
    warnings_.clear();
    warnedBaked_.clear();
    warnedNeural_.clear();
    pending_.clear();
    waiting_.clear();
    rendered_.clear();
}

bool SpeechPlayer::usesNeural() const {
    return std::any_of(voices_.begin(), voices_.end(), [](const auto& v) { return !v.second.neural.empty(); });
}

void SpeechPlayer::defineVoice(SpeechVoiceDef def) {
    std::string n = def.name;
    voices_[n] = std::move(def);
}
const SpeechVoiceDef* SpeechPlayer::voice(std::string_view name) const {
    auto it = voices_.find(name);
    return it == voices_.end() ? nullptr : &it->second;
}
std::vector<std::string> SpeechPlayer::voiceNames() const {
    std::vector<std::string> out;
    for (auto& [n, unused] : voices_) out.push_back(n);
    return out;
}

SpeechPlayer::LineKey SpeechPlayer::lineKey(std::string_view voiceName, std::string_view text, uint32_t characterSeed) const {
    LineKey k;
    if (const auto* d = voice(voiceName)) k.def = *d;
    k.voice = k.def.voice;
    if (k.def.vary && characterSeed) k.voice = speech::varied(k.voice, characterSeed);
    else if (characterSeed) k.voice.seed ^= characterSeed * 2654435761u;
    uint64_t h = voiceKey(k.voice, k.def.lang, 1469598103934665603ull);
    if (!k.def.neural.empty()) {
        h = fnv(h, k.def.neural.data(), k.def.neural.size());
        h = fnv(h, &k.def.speaker, sizeof k.def.speaker);
        if (!k.def.style.empty()) h = fnv(h, k.def.style.data(), k.def.style.size());
    }
    k.key = fnv(h, text.data(), text.size());
    return k;
}

// SIMD: exempt — bounded asset cache with serial recency updates.
// GPU-TWIN: exempt — host-only speech asset lifetime and queue control.
SpeechPlayer::CachedLine* SpeechPlayer::lookup(LineHash key) {
    auto it = std::lower_bound(cache_.begin(), cache_.end(), key,
        [](const CachedLine& entry, LineHash value) { return entry.hash < value; });
    return it != cache_.end() && it->hash == key ? &*it : nullptr;
}

std::shared_ptr<const SpeechLine> SpeechPlayer::cachedLine(uint64_t key) {
    auto* entry = lookup(key);
    if (!entry) return nullptr;
    ++hits_;
    entry->used = ++cacheClock_;
    return entry->line;
}

void SpeechPlayer::remember(uint64_t key, std::shared_ptr<const SpeechLine> ln) {
    if (cacheMax_ == 0) return;
    if (auto* entry = lookup(key)) {
        *entry = {key, ++cacheClock_, std::move(ln)};
        return;
    }
    if (cache_.size() == cacheMax_) {
        cache_.erase(std::min_element(cache_.begin(), cache_.end(),
            [](const CachedLine& a, const CachedLine& b) { return a.used < b.used; }));
    }
    const auto at = std::lower_bound(cache_.begin(), cache_.end(), key,
        [](const CachedLine& entry, LineHash value) { return entry.hash < value; });
    cache_.insert(at, CachedLine{key, ++cacheClock_, std::move(ln)});
}

std::shared_ptr<const SpeechLine> SpeechPlayer::formantLine(const LineKey& k, std::string_view text) {
    speech::SpeakOptions o;
    o.lang = k.def.lang;
    o.sampleRate = 22050;
    auto audio = speech::synthesize(text, k.voice, o);
    auto clip = std::make_shared<Clip>();
    clip->pcm = speech::toPcm16(audio.pcm);
    clip->channels = 1;
    clip->sampleRate = audio.sampleRate;
    double e = 0;
    for (float x : audio.pcm) e += double(x) * x;
    clip->rms = audio.pcm.empty() ? 0.f : float(std::sqrt(e / double(audio.pcm.size())));
    auto ln = std::make_shared<SpeechLine>();
    ln->clip = std::move(clip);
    ln->utterance = std::move(audio.utterance);
    ln->visemes = std::move(audio.visemes);
    ln->text = std::string(text);
    return ln;
}

std::shared_ptr<const SpeechLine> SpeechPlayer::neuralLine(const LineKey& k, speech::SpeechAudio&& audio, std::string_view text) {
    if (audio.pcm.empty()) return formantLine(k, text);
    auto clip = std::make_shared<Clip>();
    clip->pcm = speech::toPcm16(audio.pcm);
    clip->channels = 1;
    clip->sampleRate = audio.sampleRate;
    double e = 0;
    for (float x : audio.pcm) e += double(x) * x;
    clip->rms = float(std::sqrt(e / double(audio.pcm.size())));
    auto ln = std::make_shared<SpeechLine>();
    ln->clip = std::move(clip);
    ln->utterance = std::move(audio.utterance);
    ln->visemes = std::move(audio.visemes);
    ln->text = std::string(text);
    return ln;
}

void SpeechPlayer::warnNeural(const SpeechVoiceDef& def, const std::string& why) {
    if (warnedNeural_.insert(def.name).second)
        warnings_.push_back("speech voice '" + def.name + "': neural voice " + def.neural + ": " + why + " (formant synthesis instead)");
}

static NeuralLineRequest neuralRequest(const SpeechVoiceDef& def, const speech::Voice& v, std::string_view text) {
    NeuralLineRequest r;
    r.model = def.neural;
    r.text = std::string(text);
    r.voice = v;
    r.lang = def.lang;
    r.speaker = def.speaker;
    r.style = def.style;
    return r;
}

std::shared_ptr<const SpeechLine> SpeechPlayer::line(std::string_view voiceName, std::string_view text, uint32_t characterSeed) {
    const LineKey k = lineKey(voiceName, text, characterSeed);
    if (auto ln = cachedLine(k.key)) return ln;
    ++misses_;
    std::shared_ptr<const SpeechLine> ln;
    if (!k.def.neural.empty() && neural_ && !warnedNeural_.count(k.def.name)) {
        speech::SpeechAudio audio;
        std::string err;
        if (neural_->render(neuralRequest(k.def, k.voice, text), audio, err)) ln = neuralLine(k, std::move(audio), text);
        else warnNeural(k.def, err);
    } else if (!k.def.neural.empty() && !neural_) {
        warnNeural(k.def, "no neural backend in this build");
    }
    if (!ln) ln = bakedLine(k.def, k.voice, text);
    if (!ln) ln = formantLine(k, text);
    remember(k.key, ln);
    return ln;
}

bool SpeechPlayer::prepare(std::string_view voiceName, std::string_view text, uint32_t characterSeed) {
    if (text.empty()) return true;
    const LineKey k = lineKey(voiceName, text, characterSeed);
    if (k.def.neural.empty() || !neural_ || warnedNeural_.count(k.def.name) || lookup(k.key)) return true;
    if (pending_.count(k.key)) return false;
    const uint64_t ticket = neural_->submit(neuralRequest(k.def, k.voice, text));
    if (!ticket) { warnNeural(k.def, "refused by the backend"); return true; }
    pending_[k.key] = Pending{ticket, k, std::string(text)};
    return false;
}

VoiceId SpeechPlayer::play(std::string_view voiceName, std::shared_ptr<const SpeechLine> ln, const PlayParams& p) {
    if (!engine_.running() || !ln || !ln->clip || ln->clip->pcm.empty()) return kNoVoice;
    const auto* d = voice(voiceName);
    const std::string& soundName = d && !d->sound.empty() ? d->sound : sound_;
    const SoundId sid = engine_.find(soundName);
    if (sid == kNoSound) return kNoVoice;
    PlayParams pp = p;
    pp.clip = ln->clip;
    pp.variant = -1;
    const VoiceId v = engine_.play(sid, pp);
    if (v != kNoVoice) playing_[v] = std::move(ln);
    return v;
}

VoiceId SpeechPlayer::say(std::string_view voiceName, std::string_view text, const PlayParams& p, uint32_t characterSeed) {
    if (text.empty() || !engine_.running()) return kNoVoice;
    const auto* d = voice(voiceName);
    if (engine_.find(d && !d->sound.empty() ? d->sound : sound_) == kNoSound) return kNoVoice;
    if (!prepare(voiceName, text, characterSeed)) {
        waiting_.push_back(Waiting{lineKey(voiceName, text, characterSeed).key, std::string(voiceName), std::string(text), p, characterSeed});
        return kNoVoice;
    }
    return play(voiceName, line(voiceName, text, characterSeed), p);
}

SpeechState SpeechPlayer::state(VoiceId v) const {
    SpeechState s;
    auto it = playing_.find(v);
    if (it == playing_.end()) { s.visemes[0] = 1; return s; }
    s.line = it->second;
    const VoiceState vs = engine_.voiceState(v);
    s.playing = vs.playing;
    s.time = vs.playing ? vs.time : 0.f;
    const auto& words = s.line->utterance.words;
    for (size_t i = 0; i < words.size(); ++i)
        if (s.time >= words[i].start && s.time < words[i].end) { s.word = int(i); break; }
    if (s.playing) s.visemes = speech::sampleVisemes(s.line->visemes, s.time);
    else s.visemes[0] = 1;
    return s;
}

void SpeechPlayer::update() {
    // Neural lines that finished rendering go into the cache (a failed one falls back to formant synthesis).
    for (auto it = pending_.begin(); it != pending_.end();) {
        speech::SpeechAudio audio;
        std::string err;
        if (!neural_ || !neural_->take(it->second.ticket, audio, err)) {
            if (!neural_) it = pending_.erase(it);
            else ++it;
            continue;
        }
        const Pending& pd = it->second;
        std::shared_ptr<const SpeechLine> ln;
        if (err.empty() && !audio.pcm.empty()) ln = neuralLine(pd.key, std::move(audio), pd.text);
        else {
            warnNeural(pd.key.def, err.empty() ? "empty audio" : err);
            ln = formantLine(pd.key, pd.text);
        }
        remember(pd.key.key, ln);
        rendered_[pd.key.key] = ln;   // kept until the waiting line plays, even with a full cache
        it = pending_.erase(it);
    }
    for (auto it = waiting_.begin(); it != waiting_.end();) {
        if (pending_.count(it->key)) { ++it; continue; }
        auto r = rendered_.find(it->key);
        play(it->voice, r != rendered_.end() ? r->second : line(it->voice, it->text, it->seed), it->params);
        it = waiting_.erase(it);
    }
    for (auto it = playing_.begin(); it != playing_.end();) {
        const VoiceState vs = engine_.voiceState(it->first);
        if (!vs.playing) it = playing_.erase(it);
        else ++it;
    }
    // Compact the ordered handles after each step. Dense component
    // removal can move another row, so always resolve it from its handle.
    size_t kept = 0;
    for (Entity entity : speakerOrder_) {
        Speaker& s = speechWorld_.get<Speaker>(entity);
        if (s.current != kNoVoice && !playing_.count(s.current)) s.current = kNoVoice;
        if (s.current == kNoVoice && !s.rendering.empty()) {
            SpeakOrder o = std::move(s.rendering.front());
            s.rendering.clear();
            start(s, o);
        }
        while (s.current == kNoVoice && s.rendering.empty() && !s.queue.empty()) {
            SpeakOrder o = std::move(s.queue.front());
            s.queue.erase(s.queue.begin());
            start(s, o);
        }
        // Render the next queued line while this one plays.
        if (!s.queue.empty()) {
            const SpeakOrder& q = s.queue.front();
            prepare(q.voice, q.text, q.seed ? q.seed : uint32_t(s.id ^ (s.id >> 32)));
        }
        if (s.current == kNoVoice && s.queue.empty() && s.rendering.empty()) speechWorld_.destroy(entity);
        else speakerOrder_[kept++] = entity;
    }
    speakerOrder_.resize(kept);
    // Rendered lines nobody waits for any more live on in the cache only.
    for (auto it = rendered_.begin(); it != rendered_.end();) {
        bool wanted = std::any_of(waiting_.begin(), waiting_.end(), [&](const Waiting& w) { return w.key == it->first; });
        speechWorld_.eachExistingConst<Speaker>([&](Entity, const Speaker& s) {
            for (const auto& o : s.rendering)
                wanted |= lineKey(o.voice, o.text, o.seed ? o.seed : uint32_t(s.id ^ (s.id >> 32))).key == it->first;
        });
        if (wanted) ++it;
        else it = rendered_.erase(it);
    }
}

VoiceId SpeechPlayer::start(Speaker& s, SpeakOrder& o) {
    const uint32_t seed = o.seed ? o.seed : uint32_t(o.speaker ^ (o.speaker >> 32));
    if (!prepare(o.voice, o.text, seed)) {
        s.current = kNoVoice;
        s.rendering.clear();
        s.rendering.push_back(std::move(o));
        return kNoVoice;
    }
    const LineKey k = lineKey(o.voice, o.text, seed);
    auto r = rendered_.find(k.key);
    s.current = play(o.voice, r != rendered_.end() ? r->second : line(o.voice, o.text, seed), o.params);
    s.label = o.label;
    s.started = ++starts_;
    return s.current;
}

size_t SpeechPlayer::speakerSlot(uint64_t id) const {
    return size_t(std::lower_bound(speakerOrder_.begin(), speakerOrder_.end(), id,
        [&](Entity e, uint64_t key) { return speechWorld_.tryGetConst<Speaker>(e)->id < key; }) - speakerOrder_.begin());
}

Entity SpeechPlayer::speakerEntity(uint64_t id) const {
    const auto i = speakerSlot(id);
    if (i == speakerOrder_.size()) return kNullEntity;
    const auto e = speakerOrder_[i];
    return speechWorld_.tryGetConst<Speaker>(e)->id == id ? e : kNullEntity;
}

VoiceId SpeechPlayer::speak(SpeakOrder o) {
    if (o.text.empty()) return kNoVoice;
    if (o.speaker == 0) {
        const uint32_t seed = o.seed;
        return say(o.voice, o.text, o.params, seed);
    }
    const size_t i = speakerSlot(o.speaker);
    if (i == speakerOrder_.size() || speechWorld_.tryGetConst<Speaker>(speakerOrder_[i])->id != o.speaker) {
        const Entity entity = speechWorld_.create();
        speechWorld_.add<Speaker>(entity).id = o.speaker;
        speakerOrder_.insert(speakerOrder_.begin() + i, entity);
    }
    Speaker& s = speechWorld_.get<Speaker>(speakerOrder_[i]);
    if (o.interrupt) {
        if (s.current != kNoVoice) engine_.stop(s.current, 0.08f);
        playing_.erase(s.current);
        s.current = kNoVoice;
        s.queue.clear();
        s.rendering.clear();
    }
    if ((s.current != kNoVoice && playing_.count(s.current)) || !s.rendering.empty()) {
        auto at = std::find_if(s.queue.begin(), s.queue.end(), [&](const SpeakOrder& q) { return q.priority < o.priority; });
        s.queue.insert(at, std::move(o));
        return kNoVoice;
    }
    return start(s, o);
}

VoiceId SpeechPlayer::speakerVoice(uint64_t speaker) const {
    const auto* row = speechWorld_.tryGetConst<Speaker>(speakerEntity(speaker));
    return row && playing_.count(row->current) ? row->current : kNoVoice;
}
size_t SpeechPlayer::queued(uint64_t speaker) const {
    const auto* row = speechWorld_.tryGetConst<Speaker>(speakerEntity(speaker));
    return row ? row->queue.size() + row->rendering.size() : 0;
}
void SpeechPlayer::moveSpeaker(uint64_t speaker, float x, float y, float z) {
    auto* row = speechWorld_.tryGet<Speaker>(speakerEntity(speaker));
    if (!row) return;
    if (row->current != kNoVoice) engine_.setVoicePosition(row->current, x, y, z);
    for (auto& q : row->queue) { q.params.x = x; q.params.y = y; q.params.z = z; }
    for (auto& q : row->rendering) { q.params.x = x; q.params.y = y; q.params.z = z; }
}
void SpeechPlayer::silence(uint64_t speaker, float fade) {
    const size_t i = speakerSlot(speaker);
    if (i == speakerOrder_.size()) return;
    const Entity e = speakerOrder_[i];
    const auto* row = speechWorld_.tryGetConst<Speaker>(e);
    if (row->id != speaker) return;
    if (row->current != kNoVoice) {
        engine_.stop(row->current, fade);
        playing_.erase(row->current);
    }
    speechWorld_.destroy(e);
    speakerOrder_.erase(speakerOrder_.begin() + i);
}
std::vector<SpeechCaption> SpeechPlayer::captions() const {
    std::vector<std::pair<uint64_t, SpeechCaption>> list;
    speechWorld_.eachExistingConst<Speaker>([&](Entity, const Speaker& s) {
        if (s.current == kNoVoice) return;
        const SpeechState st = state(s.current);
        if (!st.line || !st.playing) return;
        SpeechCaption c;
        c.speaker = s.id; c.voice = s.current; c.label = s.label; c.text = st.line->text;
        c.word = st.word; c.time = st.time; c.seconds = st.line->seconds();
        if (st.word >= 0) { c.wordBegin = st.line->utterance.words[size_t(st.word)].byteBegin; c.wordEnd = st.line->utterance.words[size_t(st.word)].byteEnd; }
        list.push_back({s.started, std::move(c)});
    });
    std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<SpeechCaption> out;
    for (auto& [k, c] : list) out.push_back(std::move(c));
    return out;
}

} // namespace aiverse::audio
