#include "engine/audio/GameAudio.h"
#include "engine/data/Json.h"
#include "tests/AlwaysCheck.h"
#include <iostream>

namespace {
using namespace aiverse;

struct Events final {
    std::string name() const { return "audio-events"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        sim.addSystem(SystemAccess::named("events.emit").stage("events").hasOrderedEffects(),
            [](Simulation& s) { s.emit({1}); });
    }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
};

void collection() {
    Simulation sim({}, std::make_unique<Events>());
    sim.setAccessAudit(true);
    sim.setup(Json::object(), Json::object());
    game::GameAudio sink;
    sink.attach(sim, 0);
    AIVERSE_TEST_CHECK(sim.systemCount() == 2 && sim.declaredSystemCount() == 2);
    const auto& access = sim.systemAccess(1);
    AIVERSE_TEST_CHECK(access.name == "audio.collect" && access.orderedSideEffects && !access.structural);
    AIVERSE_TEST_CHECK(access.reads.empty() && access.writes.empty());
    AIVERSE_TEST_CHECK(access.resourceReads.empty() && access.resourceWrites.empty());
    SimSnapshot snap;
    sim.saveState(snap);
    sim.step();
    const auto checksum = sim.checksum();
    sim.step();
    AIVERSE_TEST_CHECK(sink.pendingEvents() == 2);
    sim.loadState(snap);
    AIVERSE_TEST_CHECK(sink.pendingEvents() == 0);
    sim.step();
    AIVERSE_TEST_CHECK(sink.pendingEvents() == 1 && sim.checksum() == checksum);
    sink.detach();
    sim.step();
    AIVERSE_TEST_CHECK(sink.pendingEvents() == 0 && sim.accessViolations().empty());
}

void emitters() {
    using namespace audio;
    AudioEngine mixer;
    AudioConfig config;
    config.openDevice = false;
    mixer.init(config);
    AIVERSE_TEST_CHECK(mixer.running() && !mixer.deviceOpen());
    const Json bank = Json::parse(R"({"sounds":{"construction":{"synth":{"wave":"sine","freq":220,"duration":0.2}}}})");
    AIVERSE_TEST_CHECK(mixer.loadBank(bank, nullptr));
    auto sound = mixer.find("construction");
    std::vector<float> samples(2 * mixer.sampleRate());
    auto render = [&] { mixer.render(samples.data(), mixer.sampleRate()); };
    World world;
    Pool<AudioEmitter> rows;
    const Entity first = world.create();
    const Entity other = world.create();
    refreshEmitter(rows, mixer, first, sound, {});
    refreshEmitter(rows, mixer, other, sound, {});
    finishEmitters(rows, mixer);
    render();
    const auto voice = rows.get(first.index).voice;
    const auto independent = rows.get(other.index).voice;
    AIVERSE_TEST_CHECK(mixer.voiceState(voice).playing && mixer.voiceState(independent).playing);
    refreshEmitter(rows, mixer, first, sound, {1_fx, {}, {}});
    AIVERSE_TEST_CHECK(rows.get(first.index).voice == voice && rows.get(first.index).position.x == 1_fx);
    world.destroy(first);
    const Entity replacement = world.create();
    AIVERSE_TEST_CHECK(first.index == replacement.index && first != replacement);
    refreshEmitter(rows, mixer, replacement, sound, {});
    finishEmitters(rows, mixer);
    render();
    AIVERSE_TEST_CHECK(rows.size() == 1 && rows.hasEntity(replacement) && !rows.hasEntity(first));
    const auto next = rows.get(replacement.index).voice;
    AIVERSE_TEST_CHECK(next != voice && mixer.voiceState(next).playing);
    AIVERSE_TEST_CHECK(!mixer.voiceState(voice).playing && !mixer.voiceState(independent).playing);
    finishEmitters(rows, mixer);
    render();
    AIVERSE_TEST_CHECK(!rows.size() && !mixer.voiceState(next).playing);
}
} // namespace

int main() {
    collection();
    emitters();
    std::cout << "Audio collector access, rewind and emitter lifetime passed offline\n";
}
