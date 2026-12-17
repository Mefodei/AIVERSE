#pragma once
#include "engine/sim/Simulation.h"
#include <stdexcept>

namespace aiverse::test {
// Include const reads and structural edits as well as Simulation's mutable access checks.
// These host fixtures also contain their own setup/observation callbacks.
inline void auditedLibraryStep(Simulation& sim) {
    sim.setAccessAudit(true);
    sim.setAccessDiscovery(true);
    sim.step();
    if (!sim.accessViolations().empty()) {
        const auto& v = sim.accessViolations().front();
        throw std::runtime_error(v.system + " undeclared write " + v.typeName());
    }
    size_t checked = 0;
    for (size_t i = 0; i < sim.systemCount(); ++i) {
        if (!sim.systemDeclared(i)) continue;
        const auto& a = sim.systemAccess(i);
        const auto it = sim.discoveredAccess().find(a.name);
        if (it == sim.discoveredAccess().end()) continue;
        const auto& actual = it->second;
        if (a.stageName.empty() || !actual.declared || !actual.runs)
            throw std::runtime_error(a.name + " missing declaration or stage");
        auto require = [&](bool ok, AccessId id) {
            if (!ok) throw std::runtime_error(a.name + " missing access to " + AccessTypeNames::name(id));
        };
        for (auto id : actual.reads) require(a.mayRead(id), id);
        for (auto id : actual.writes) require(a.mayWrite(id), id);
        for (auto id : actual.resourceReads)
            require(a.mayWriteResource(id) || SystemAccess::contains(a.resourceReads, id), id);
        for (auto id : actual.resourceWrites) require(a.mayWriteResource(id), id);
        if (actual.structural && !a.structural) throw std::runtime_error(a.name + " missing structural access");
        ++checked;
    }
    if (!checked) throw std::runtime_error("No declared systems ran");
}
} // namespace aiverse::test
