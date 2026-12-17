#pragma once
#include <aiverselib/BehaviorData.h>
#include <aiverselib/BehaviorEcs.h>
#include <aiverselib/BehaviorCaptureEcs.h>
#include <functional>

namespace aiverse::lib {

// Explicit setup helper for a project-owned simulation. Install the existing
// observations/SOCIETY stages first and the other AI decision channels after
// this helper. Loading/validating a graph does not enable any system.
inline void installAiAuthoredRuntime(Simulation& sim,AiAuthoredPlanning authored,
                                     bool authorizeCapture=false,
                                     SystemAccess beforeAccess={},
                                     std::function<void(Simulation&)> beforePlanning={}) {
    // Validate before altering registration state; preserve canonical order
    // and the same identity for equivalent file/CLI authored documents.
    authored=readAiPlanning(writeAiPlanning(authored));
    if (authored.capture && !authorizeCapture)
        throw std::invalid_argument("AI training capture requires explicit project owner authorization");
    const auto& read=static_cast<const World&>(sim.world());
    if (read.resourceConst<AiPlanningSchedule>() || read.resourceConst<AiSharedBudget>() ||
        read.resourceConst<AiTrainingCapture>())
        throw std::invalid_argument("AI runtime already installed");
    registerAiPlanningComponents(sim);
    if (authored.sharedBudget)
        installAiSharedBudget(sim,"ai.shared-budget",*authored.sharedBudget);
    if (authored.capture)
        installAiTrainingCapture(sim,std::move(authored.capture->labels),authored.capture->capacity);
    if(beforePlanning) sim.addSystem(SystemAccess::named("ai.before-plan").include(beforeAccess).stage("ai.observation"),
                                     std::move(beforePlanning));
    addAiPlanningSystem(sim,"ai.plan",std::move(authored.definitions),
                        authored.tickCredits,authored.desiredPeriod);
}

} // namespace aiverse::lib
