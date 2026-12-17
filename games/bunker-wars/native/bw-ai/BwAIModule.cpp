// Native module entry of the Bunker Wars computer player. The module itself has no per-match state: linking it
// registers the AI controller kind "bw" (rules "ai": {"controller": "bw"}), see BwAI.cpp.
#include "engine/game/NativeSystem.h"

namespace {
struct BwAIModule {
    static void setup(aiverse::Simulation&, const aiverse::Json&) {}
};
}
std::unique_ptr<aiverse::game::NativeModule> createBwAIModule() {
    return aiverse::game::NativeSystem::installer<BwAIModule>();
}
