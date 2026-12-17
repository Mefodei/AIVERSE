// VOCE Stage S3: speech lines through the audio engine (engine/audio/SpeechPlayer.h): audio.json "speech" voices,
// the built-in "speech" sound, generated clips via PlayParams::clip, cache, line state for lips and subtitles.
#include "engine/audio/SpeechPlayer.h"
#include "engine/data/Json.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

using namespace aiverse;
using namespace aiverse::audio;

static int g_fail = 0, g_pass = 0;
#define CHECK(c) do { if (c) ++g_pass; else { ++g_fail; std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

static double renderRms(AudioEngine& a, float seconds) {
    std::vector<float> buf(size_t(48000 * seconds) * 2);
    a.render(buf.data(), int(buf.size() / 2));
    double e = 0;
    for (float x : buf) e += double(x) * x;
    return std::sqrt(e / double(buf.size()));
}

static void put32(std::string& s, uint32_t v) { for (int i = 0; i < 4; ++i) s += char((v >> (8 * i)) & 255); }
static void put16(std::string& s, uint16_t v) { s += char(v & 255); s += char(v >> 8); }
static std::string wav16(const std::vector<int16_t>& pcm, int rate) {
    std::string s = "RIFF";
    put32(s, uint32_t(36 + pcm.size() * 2)); s += "WAVEfmt ";
    put32(s, 16); put16(s, 1); put16(s, 1); put32(s, uint32_t(rate)); put32(s, uint32_t(rate * 2)); put16(s, 2); put16(s, 16);
    s += "data"; put32(s, uint32_t(pcm.size() * 2));
    for (int16_t x : pcm) put16(s, uint16_t(x));
    return s;
}

int main() {
    AudioEngine a;
    AudioConfig c;
    c.openDevice = false;
    c.sampleRate = 48000;
    a.init(c);
    CHECK(a.running());

    const Json bank = Json::parse(R"J({
        "sounds": {"beep": {"synth": {"wave": "sine", "freq": 440, "duration": 0.1}}},
        "speech": {"cache": 4, "voices": {
            "guard": {"preset": "male", "vary": true},
            "narrator": {"preset": "female", "rate": 0.9, "lang": "ru"},
            "radio": {"preset": "robot", "sound": "nope"}}}
    })J");
    std::string err;
    CHECK(a.loadBank(bank, nullptr, &err));
    CHECK(a.find("speech") != kNoSound);                       // built-in sound appears with a speech section
    CHECK(a.sound(a.find("speech"))->bus == Bus::Voice);
    CHECK(a.sound(a.find("speech"))->clips.empty());
    SpeechPlayer sp(a);
    CHECK(sp.load(bank, &err));
    CHECK(sp.voiceNames().size() == 3);
    CHECK(!sp.warnings().empty());                             // radio: unknown sound 'nope'
    CHECK(sp.voice("narrator") && sp.voice("narrator")->lang == speech::Lang::Ru);

    // malformed voices are readable errors
    {
        SpeechPlayer bad(a);
        CHECK(!bad.load(Json::parse(R"({"speech": {"voices": {"x": {"preset": "dragon"}}}})"), &err) && err.find("dragon") != std::string::npos);
        CHECK(!bad.load(Json::parse(R"({"speech": {"voices": {"x": {"pitch": 5}}}})"), &err) && err.find("pitch") != std::string::npos);
        CHECK(!bad.load(Json::parse(R"({"speech": {"voices": {"x": {"colour": 1}}}})"), &err) && err.find("colour") != std::string::npos);
    }
    // a bank without a speech section has no built-in sound (no change for existing games)
    {
        AudioEngine b;
        b.init(c);
        CHECK(b.loadBank(Json::parse(R"({"sounds": {}})"), nullptr, &err) && b.find("speech") == kNoSound);
    }

    // playback: a line plays on the voice bus, its state follows the mixer
    const VoiceId v = sp.say("guard", "Стой! Кто идёт?", {}, 42);
    CHECK(v != kNoVoice);
    const double loud = renderRms(a, 0.5f);
    CHECK(loud > 0.005);
    auto st = sp.state(v);
    CHECK(st.line && st.playing && st.time > 0.3f && st.time < 0.7f);
    float sum = 0;
    for (float w : st.visemes) sum += w;
    CHECK(std::abs(sum - 1) < 1e-3f);
    bool sawWord = false;
    for (int i = 0; i < 40 && sp.state(v).playing; ++i) { renderRms(a, 0.05f); sawWord |= sp.state(v).word >= 0; }
    CHECK(sawWord);
    renderRms(a, 2.0f);
    CHECK(!sp.state(v).playing);
    sp.update();
    CHECK(!sp.state(v).line);                                   // finished lines are forgotten

    // cache: same voice + seed + text reuses the line; another seed with "vary" is another voice
    auto l1 = sp.line("guard", "Привет", 1), l2 = sp.line("guard", "Привет", 1), l3 = sp.line("guard", "Привет", 2);
    CHECK(l1 == l2 && l1 != l3);
    CHECK(sp.cacheHits() >= 1);
    for (int i = 0; i < 6; ++i) sp.line("guard", "строка " + std::to_string(i));
    CHECK(sp.cached() == 4);
    // Touch the oldest remaining asset, then force eviction of its neighbour.
    const auto fresh = sp.line("guard", "строка 2");
    const auto older = sp.line("guard", "строка 3");
    sp.line("guard", "строка 4");
    sp.line("guard", "строка 5");
    CHECK(sp.line("guard", "строка 2") == fresh);
    sp.line("guard", "строка 6");
    CHECK(sp.line("guard", "строка 2") == fresh);
    CHECK(sp.line("guard", "строка 3") != older);
    // unknown voice falls back to the default voice; a voice with a missing sound plays nothing
    CHECK(sp.say("nobody", "Привет") != kNoVoice);
    CHECK(sp.say("radio", "Привет") == kNoVoice);
    CHECK(sp.say("guard", "") == kNoVoice);
    renderRms(a, 2.0f);

    // 3D: a line far away is quieter than one at the listener
    PlayParams near, far;
    near.positional = far.positional = true;
    far.x = 50;
    sp.say("narrator", "Тише", near);
    const double rn = renderRms(a, 0.6f);
    renderRms(a, 2.0f);
    sp.say("narrator", "Тише", far);
    const double rf = renderRms(a, 0.6f);
    std::printf("speech 3D: near %.4f, far %.4f\n", rn, rf);
    CHECK(rn > 2 * rf);

    // ordinary sounds still play their own files; PlayParams::clip overrides them
    renderRms(a, 2.0f);
    CHECK(a.play("beep") != kNoVoice);
    PlayParams withClip;
    withClip.clip = sp.line("guard", "А")->clip;
    CHECK(a.play("beep", withClip) != kNoVoice);
    renderRms(a, 1.0f);

    // speakers (S4): one line at a time per character, the rest queued by priority; captions follow the words
    {
        auto order = [](uint64_t who, const char* text, int prio = 0, bool cut = false) {
            SpeakOrder o; o.speaker = who; o.voice = "guard"; o.text = text; o.label = "Guard"; o.priority = prio; o.interrupt = cut;
            return o;
        };
        const VoiceId g1 = sp.speak(order(7, "Стой здесь."));
        CHECK(g1 != kNoVoice && sp.speakerVoice(7) == g1);
        CHECK(sp.speak(order(7, "Второе.")) == kNoVoice);          // queued behind the playing line
        CHECK(sp.speak(order(7, "Срочно!", 5)) == kNoVoice);       // higher priority goes first in the queue
        CHECK(sp.queued(7) == 2);
        const VoiceId o1 = sp.speak(order(9, "Я другой.")); // another speaker talks at the same time
        CHECK(o1 != kNoVoice && o1 != g1);
        renderRms(a, 0.3f);
        auto caps = sp.captions();
        CHECK(caps.size() == 2 && caps[0].speaker == 7 && caps[1].speaker == 9 && caps[0].label == "Guard");
        bool wordRange = false;
        for (int i = 0; i < 30 && !wordRange; ++i) {
            for (const auto& cp : sp.captions())
                if (cp.speaker == 7 && cp.word >= 0) wordRange = cp.wordEnd > cp.wordBegin && cp.wordEnd <= cp.text.size();
            if (!wordRange) renderRms(a, 0.05f);
        }
        CHECK(wordRange);
        for (int i = 0; i < 80 && sp.state(g1).playing; ++i) renderRms(a, 0.05f);
        sp.update();
        const VoiceId g2 = sp.speakerVoice(7);
        CHECK(g2 != kNoVoice && g2 != g1 && sp.state(g2).line && sp.state(g2).line->text == "Срочно!");
        CHECK(sp.queued(7) == 1);
        // interrupt drops the queue and starts at once; moveSpeaker follows a character; silence ends it
        const VoiceId g3 = sp.speak(order(7, "Тревога!", 0, true));
        CHECK(g3 != kNoVoice && sp.queued(7) == 0 && sp.speakerVoice(7) == g3);
        sp.moveSpeaker(7, 3, 0, 1);
        sp.silence(7);
        CHECK(sp.speakerVoice(7) == kNoVoice && sp.queued(7) == 0);
        // Speakers with the same low word coexist. Erasing a dense row
        // and reusing its slot must leave the other queue intact.
        const uint64_t high = (uint64_t(1) << 40) | 7;
        auto highVoice = sp.speak(order(high, "Семь."));
        CHECK(highVoice != kNoVoice);
        CHECK(sp.speak(order(high, "Дальше.")) == kNoVoice);
        CHECK(sp.speak(order(7, "Сейчас.")) != kNoVoice);
        sp.silence(7);
        CHECK(sp.queued(high) == 1 && sp.speakerVoice(high) == highVoice);
        CHECK(sp.speak(order(7, "Снова.")) != kNoVoice);
        sp.silence(high);
        CHECK(sp.speakerVoice(7) != kNoVoice && sp.queued(high) == 0);
        sp.silence(7);
        SpeakOrder anon = order(0, "Эй");                           // anonymous: plays now, never queued
        CHECK(sp.speak(anon) != kNoVoice && sp.speak(anon) != kNoVoice);
        CHECK(sp.speak(order(5, "")) == kNoVoice);
        renderRms(a, 3.0f);
        sp.update();
        CHECK(sp.captions().empty());
    }

    // S6 baked lines: an external voice's WAV (here VOCE output padded with silence) plays instead of synthesis;
    // lips follow the voiced span. The key matches tools/speech/bake_lines.py (python: line_key).
    {
        CHECK(bakedLineKey("  Привет,   мир \n") == "85b972c4f5ffa550");
        CHECK(bakedLineKey("Привет, мир") == bakedLineKey("Привет,\tмир"));
        speech::SpeakOptions so;
        so.sampleRate = 22050;
        auto src = speech::synthesize("Привет, мир", speech::Voice{}, so);
        std::vector<int16_t> pcm(size_t(0.5 * 22050), 0);
        auto body = speech::toPcm16(src.pcm);
        pcm.insert(pcm.end(), body.begin(), body.end());
        pcm.insert(pcm.end(), size_t(0.3 * 22050), 0);
        const std::string file = wav16(pcm, 22050);
        int reads = 0;
        SpeechPlayer sb(a);
        sb.setReader([&](const std::string& path, std::string& out) {
            ++reads;
            if (path != "speech/irina/" + bakedLineKey("Привет, мир") + ".wav") return false;
            out = file;
            return true;
        });
        CHECK(sb.load(Json::parse(R"({"speech": {"voices": {"irina": {"baked": "speech/irina/", "lang": "ru"}}}})"), &err));
        auto ln = sb.line("irina", "Привет, мир");
        CHECK(sb.bakedHits() == 1 && ln && ln->clip && ln->clip->pcm.size() == pcm.size());
        CHECK(ln && std::abs(ln->utterance.seconds - float(pcm.size()) / 22050.f) < 1e-3f);
        float firstVoiced = -1, lastVoiced = 0;
        for (const auto& ph : ln->utterance.phones)
            if (ph.ph != speech::Ph::Sil) { if (firstVoiced < 0) firstVoiced = ph.start; lastVoiced = ph.start + ph.duration; }
        CHECK(firstVoiced > 0.45f && firstVoiced < 0.62f);
        CHECK(lastVoiced < ln->utterance.seconds - 0.25f && lastVoiced > ln->utterance.seconds - 0.4f);
        bool keysInside = !ln->visemes.empty();
        for (const auto& k : ln->visemes) keysInside &= k.time >= 0 && k.time <= ln->utterance.seconds + 1e-3f;
        CHECK(keysInside);
        CHECK(ln->clip->rms > 0.01f && ln->clip->rms < 1.f);
        // A recording with a longer pause at the comma: the second word follows the recorded pause, not a uniform stretch.
        {
            float gapMid = -1;
            for (const auto& ph : src.utterance.phones)
                if (ph.ph == speech::Ph::Sil && ph.start > 0.05f && ph.duration >= 0.04f && gapMid < 0) gapMid = ph.start + ph.duration / 2;
            CHECK(gapMid > 0 && src.utterance.words.size() == 2);
            auto slow = body;
            slow.insert(slow.begin() + std::ptrdiff_t(gapMid * 22050), size_t(0.4 * 22050), 0);
            Clip rec;
            rec.pcm = slow;
            rec.sampleRate = 22050;
            speech::Utterance u = src.utterance;
            auto keys = src.visemes;
            alignToClip(u, keys, rec);
            const float want = src.utterance.words[1].start + 0.4f;
            CHECK(std::abs(u.words[1].start - want) < 0.05f);
            CHECK(std::abs(u.words[0].start - src.utterance.words[0].start) < 0.05f);
        }
        CHECK(sb.line("irina", "Привет, мир") == ln && reads == 1);        // cached: no second read
        auto syn = sb.line("irina", "Пока!");                              // no file: synthesized, one warning
        sb.line("irina", "Ещё строка");
        size_t warned = 0;
        for (auto& w : sb.warnings()) warned += w.find("no baked line") != std::string::npos;
        CHECK(syn && syn->clip && !syn->clip->pcm.empty() && sb.bakedHits() == 1 && warned == 1);
        const VoiceId bv = sb.say("irina", "Привет, мир");
        CHECK(bv != kNoVoice && renderRms(a, 0.8f) > 0.002);
        renderRms(a, 2.0f);
    }

    std::printf("speech audio tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
