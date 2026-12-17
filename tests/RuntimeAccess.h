#pragma once
#include "engine/sim/Simulation.h"
#include <initializer_list>
#include <stdexcept>
#include <string>

namespace aiverse::runtime_test {
inline void traceAccess(Simulation& sim) {
    sim.setAccessAudit(true);
    sim.setAccessDiscovery(true);
}

// Audit also checks mutable access on branch paths that ran before rollback.
// Discovery adds const reads, resource direction and structural operations.
inline void checkAccess(const Simulation& sim, std::initializer_list<const char*> systems) {
    for (const std::string name : systems) {
        const auto it = sim.discoveredAccess().find(name);
        if (it == sim.discoveredAccess().end() || !it->second.runs || !it->second.declared)
            throw std::runtime_error(name + " did not run with a declaration");
        const auto& seen = it->second;
        size_t i = 0;
        while (i < sim.systemCount() && sim.systemName(i) != name) ++i;
        if (!sim.systemDeclared(i)) throw std::runtime_error(name + " missing registration");
        const auto& access = sim.systemAccess(i);
        auto require = [&](bool ok, AccessId id) {
            if (!ok) throw std::runtime_error(name + " missing access to " + AccessTypeNames::name(id));
        };
        for (auto id : seen.reads) require(access.mayRead(id), id);
        for (auto id : seen.writes) require(access.mayWrite(id), id);
        for (auto id : seen.resourceReads)
            require(access.mayWriteResource(id) || SystemAccess::contains(access.resourceReads, id), id);
        for (auto id : seen.resourceWrites) require(access.mayWriteResource(id), id);
        if (seen.structural && !access.structural) throw std::runtime_error(name + " missing structure access");
        for (const auto& violation : sim.accessViolations())
            if (violation.system == name) throw std::runtime_error(name + " violation " + violation.typeName());
    }
}
} // namespace aiverse::runtime_test
