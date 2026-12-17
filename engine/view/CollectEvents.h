// Output only. Simulation::events() is the ordered tick stream, not a World
// resource. Hold a weak reference so detaching before a tick stops collection.
#pragma once
#include "engine/sim/Simulation.h"
#include <memory>
#include <string>
#include <utility>

namespace aiverse::view {
template<class Queue>
void collectEvents(Simulation& sim, std::string name, std::weak_ptr<Queue> weak,
                   size_t stopAt = SIZE_MAX) {
    sim.addSystem(SystemAccess::named(std::move(name)).stage("presentation.collect").hasOrderedEffects(),
        [weak, stopAt](Simulation& s) {
            auto sink = weak.lock();
            if (!sink || !sink->enabled || sink->events.size() >= stopAt) return;
            const auto& events = s.events();
            sink->events.insert(sink->events.end(), events.begin(), events.end());
        });
}
} // namespace aiverse::view
