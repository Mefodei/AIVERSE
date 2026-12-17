#pragma once
#include "engine/core/ECS.h"
#include "engine/sim/SystemAccess.h"
#include <set>

// A full fixture must exercise every declared type. Writes include read permission.
inline bool exactPresentationAccess(const aiverse::SystemAccess& declared, const aiverse::WorldAccessAudit& audit) {
    using Ids = std::set<aiverse::AccessId>;
    Ids reads(audit.reads.begin(), audit.reads.end());
    const Ids writes(audit.components.begin(), audit.components.end());
    for (auto id : writes) reads.erase(id);
    return reads == Ids(declared.reads.begin(), declared.reads.end()) &&
           writes == Ids(declared.writes.begin(), declared.writes.end()) &&
           declared.structural == audit.structural && !declared.orderedSideEffects &&
           declared.resourceReads.empty() && declared.resourceWrites.empty() &&
           audit.resources.empty() && audit.resourceReads.empty();
}
