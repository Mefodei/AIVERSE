#pragma once
#include "engine/physics/Scene.h"
#include "engine/render/Model.h"
#include "engine/sim/Simulation.h"

namespace aiverse::game {
// Derived host resource. Never serialize native handles or use them in lockstep.
struct DeformationMeshes {
    std::shared_ptr<physics::Scene> scene;
    size_t rebuilds=0;
    std::string error;
    physics::BodyHandle body(Entity entity) const;
    struct State;
    std::shared_ptr<State> state;
};

// External scene owners call once after Scene::step, before saves or presentation.
void publishDeformationMotion(Simulation&);

// Call after GameCore setup, before the first tick. Supply the existing scene
// for hosts which already step physics. Only the default offline scene is stepped here.
bool installDeformationMeshes(Simulation&,const render::FileReader&,
                              std::shared_ptr<physics::Scene> existing={});
} // namespace aiverse::game
