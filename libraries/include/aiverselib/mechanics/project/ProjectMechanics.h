#pragma once
#include "engine/game/GameCore.h"
#include "engine/game/NativeSystem.h"
#include "engine/mechanics/MechanicDocument.h"
#include "PhysicsBindings.h"
#include "RulesBindings.h"
#include "TimeBindings.h"
#include "ProjectActions.h"
#include "TimeActions.h"
#include "PhysicsActions.h"
#include "RulesActions.h"
#include "ProjectView.h"

namespace aiverse::lib::mechanics::authoring {

// GPU-TWIN: exempt — load-time document decoding and ECS schema registration.
// SIMD: exempt — sparse component properties, no per-tick evaluation here.
// Resolve the entire document before any installer writes to the world.
// An omitted field inherits its declared default. Unrelated map data stays with its owner.
inline std::vector<Binding> readBindings(const World& world,const Json& map,
                                         std::span<const Entity> placed) {
    std::vector<Binding> bindings;
    const auto& entities=map["entities"].items();
    for (size_t i=0;i<entities.size();++i) {
        const auto& components=entities[i]["components"];
        if (components.isNull()) continue;
        if (!components.isObject())
            throw std::invalid_argument("Invalid components at entity "+std::to_string(i));
        for (auto group : groups) for (const auto& spec : group) {
            if (!components.has(spec.id)) continue;
            if (i>=placed.size() || !world.alive(placed[i]))
                throw std::invalid_argument(std::string(spec.title)+" requires a live entity at index "+std::to_string(i));
            bindings.push_back({placed[i],&spec,readConfig(spec,components[spec.id])});
        }
    }
    return bindings;
}

struct ProjectMechanics {
    static void setup(Simulation& sim,const Json& config) {
        if (!config.isObject() || config.size())
            throw std::invalid_argument("Configure project_mechanics on map entities");
        const auto& host=game::hostOf(sim);
        const auto bindings=readBindings(sim.world(),host.matchMap(),game::mapPlaced(sim.world()));
        if (bindings.empty()) return;
        installTime(sim,bindings);
        installPhysics(sim,bindings);
        installRules(sim,bindings);
        bool time=false, physics=false, rules=false;
        for (const auto& def : game::scriptCommands(sim.world())) {
            if (def.native!="project_mechanics") continue;
            switch (actionGroup(def.id)) {
            case ActionGroup::Time: time=true; break;
            case ActionGroup::Physics: physics=true; break;
            case ActionGroup::Rules: rules=true; break;
            case ActionGroup::None: throw std::invalid_argument("Unknown mechanics command group: "+def.id);
            }
        }
        if (!time && !physics && !rules) return;
        installActionCursors(sim);
        if (time) installTimeActions(sim,bindings);
        if (physics) installPhysicsActions(sim,bindings);
        if (rules) installRulesActions(sim,bindings);
    }
    static void viewerBodies(const game::GameCore& host, const World& world, uint8_t viewer,
                             std::vector<game::NativeModule::Body>& out) {
        projectViewerBodies(host, world, viewer, out);
    }
    static SystemAccess commandAccess() {
        return actionAccess().include(timeActionAccess())
            .include(physicsActionAccess()).include(rulesActionAccess());
    }
    static bool scriptCommand(Simulation& sim,const game::ScriptCommandDef& def,const Command& cmd) {
        switch (actionGroup(def.id)) {
        case ActionGroup::Time: return runProjectAction(sim,def,cmd,timeAction);
        case ActionGroup::Physics: return runProjectAction(sim,def,cmd,physicsAction);
        case ActionGroup::Rules: return runProjectAction(sim,def,cmd,rulesAction);
        default: return false;
        }
    }
};
inline std::unique_ptr<game::NativeModule> createProjectMechanics() {
    return game::NativeSystem::installer<ProjectMechanics>();
}
} // namespace aiverse::lib::mechanics::authoring
