#include "engine/game/NativeSystem.h"
#include "Workshop.h"
#include "engine/core/Graphs.h"
#include <aiverselib/Behavior.h>
#include <aiverselib/Logistics.h>
#include <array>
#include <stdexcept>
#include <aiverselib/gameplay/Configured.h>
#include <aiverselib/gameplay/Tutorial.h>
#include <aiverselib/gameplay/NativeCommands.h>

bool libraryBotConsumerExample(aiverse::game::NativeState&);
bool libraryActionBotsConsumerExample(aiverse::game::NativeState&,const aiverse::Json&,const aiverse::Json&);
bool libraryEncounterConsumerExample(aiverse::game::NativeState&);

namespace {
using namespace aiverse;
using namespace aiverse::lib::gameplay;
struct LibraryDemo {
    struct State {
        // Immutable output from the other startup examples. This is only a compatibility
        // image for v8. The tick never reads, unpacks or mutates these fields.
        std::shared_ptr<const game::NativeState> constants;
        AbilityConfig ability;
        AbilityState cast;
        TutorialState tutorial;
        workshop_demo::Workshop workshop;
        int64_t castsFinished = 0, phase = 0;
    };
    static SystemAccess tickAccess() { return SystemAccess{}.hasOrderedEffects(); }
    static void setup(Simulation&, State& v, const Json& config) {
        game::NativeState state;
        auto document=config;
        if(document.size()==0) document=aiverse::Json::parse("{\"schemaVersion\":1}");
        auto parsed=readGameplaySettings(document);
        if(!parsed.value)throw std::runtime_error("library_demo: "+parsed.errors.front());
        const auto& options=*parsed.value;
        workshop_demo::initialize(v.workshop);
        auto story=aiverse::Json::parse(R"({"nodes":[{"id":1,"textKey":"demo.story","choices":[{"id":1,"textKey":"demo.finish","next":0}]}]})");
        if(!libraryBotConsumerExample(state)||!libraryActionBotsConsumerExample(state,document,story))throw std::runtime_error("action bots initialization failed");
        if(!libraryEncounterConsumerExample(state))throw std::runtime_error("boss encounter initialization failed");
        state.values["cast_ticks"]=options.abilities.castTicks;
        state.values["cooldown_ticks"]=options.abilities.cooldownTicks;
        v.ability.target = TargetKind::None;
        v.ability.castTicks = options.abilities.castTicks;
        v.ability.cooldownTicks = options.abilities.cooldownTicks;
        const auto paths=aiverse::lib::bfs({{1},{2},{}},0);
        state.values["route_length"]=static_cast<std::int64_t>(paths->distance[2]);
        auto& stock=state.arrays["stock"]; stock={10,5};
        const std::array recipe{aiverse::lib::Ingredient{0,3},aiverse::lib::Ingredient{1,2}};
        state.values["recipe_paid"]=aiverse::lib::consume(stock,recipe) ? 1 : 0;
        v.constants = std::make_shared<const game::NativeState>(std::move(state));
    }
    static void writeProgress(game::NativeState& out, const State& v) {
        workshop_demo::write(out,v.workshop);
        out.values["ready_tick"] = v.cast.readyTick;
        out.values["finish_tick"] = v.cast.finishTick;
        out.values["casting"] = v.cast.casting;
        out.values["casts_finished"] = v.castsFinished;
        out.values["tutorial_step"] = v.tutorial.step;
        out.values["tutorial_progress"] = v.tutorial.progress;
        out.values["tutorial_complete"] = v.tutorial.complete;
        out.values["phase"] = v.phase;
    }
    static game::NativeState encode(const State& v) {
        game::NativeState out = *v.constants;
        writeProgress(out,v);
        return out;
    }
    static void hashEncoded(const State& v, Hasher& hash) {
        // GPU-TWIN: exempt — sorted archive fields. SIMD: exempt — serial hash dependency.
        // Preserve the v8 map order without copying the immutable library fixtures each tick.
        game::NativeState progress;
        writeProgress(progress,v);
        auto merge = [&](const auto& fixed, const auto& changing, auto emit) {
            hash.u32(uint32_t(fixed.size() + changing.size()));
            auto i = fixed.begin(), j = changing.begin();
            while (i != fixed.end() || j != changing.end()) {
                const auto& entry = (j == changing.end() || (i != fixed.end() && i->first < j->first)) ? *i++ : *j++;
                hash.str(entry.first);
                emit(entry.second);
            }
        };
        merge(v.constants->values,progress.values,[&](int64_t n) { hash.i64(n); });
        merge(v.constants->arrays,progress.arrays,[&](const auto& row) {
            hash.u32(uint32_t(row.size()));
            for (auto n : row) hash.i64(n);
        });
    }
    static bool decode(const game::NativeState& in, State& v) {
        if (!workshop_demo::read(in,v.workshop)) return false;
        auto get = [&](const char* key) {
            const auto it = in.values.find(key);
            return it == in.values.end() ? int64_t(-1) : it->second;
        };
        v.cast = {get("ready_tick"),get("finish_tick"),get("casting") != 0};
        v.tutorial = {get("tutorial_step"),get("tutorial_progress"),get("tutorial_complete") != 0};
        v.castsFinished = get("casts_finished");
        v.phase = get("phase");
        return v.cast.readyTick >= 0 && v.cast.finishTick >= 0 && v.tutorial.step == 0 &&
            v.tutorial.progress >= 0 && v.tutorial.progress < 8 && v.castsFinished >= 0 &&
            v.castsFinished <= UINT32_MAX && (v.phase == 0 || v.phase == 1);
    }
    static void tick(Simulation& sim, State& v) {
        if (!workshop_demo::step(sim,v.workshop)) return;
        const std::array steps{TutorialStep{0,1,8,-1,0,true,{}}};
        if (completeAbility(v.cast,sim.tick())) {
            ++v.castsFinished;
            tutorialEvent(steps,v.tutorial,1);
        }
        if (!v.cast.casting) beginAbility(v.ability,v.cast,{TargetKind::None,0,0,true,true},sim.tick());
        if (sim.tick() % sim.tickRate() != 0) return;
        constexpr std::array transitions{lib::Transition{0,1,1},lib::Transition{1,1,0}};
        lib::transition(v.phase,transitions,1);
    }
};
}
std::unique_ptr<aiverse::game::NativeModule> createLibraryDemo() {
    return aiverse::game::NativeSystem::encoded<LibraryDemo>();
}
