// Experimental dependency analysis for ECS systems.
// Scheduling order is stable and deterministic; independent systems are only
// marked as compatible. Running separate systems simultaneously remains opt-in.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include "engine/sim/SystemAccess.h"

namespace aiverse::ecs_experiment {

// One declaration type for production systems and this experimental runner (engine/sim/SystemAccess.h).
using AccessId=::aiverse::AccessId;
using SystemAccess=::aiverse::SystemAccess;
inline bool intersection(const std::vector<AccessId>& a,const std::vector<AccessId>& b) {
    return ::aiverse::accessIntersects(a,b);
}
inline bool conflicts(const SystemAccess& a,const SystemAccess& b) {return ::aiverse::accessConflicts(a,b);}
class DependencyPlan {
    std::vector<SystemAccess> entries_;
public:
    void add(SystemAccess access) {entries_.push_back(std::move(access));}
    const std::vector<SystemAccess>& systems() const{return entries_;}
    // Preserve registration order. Each wave contains pairwise independent systems.
    // A later system cannot leap ahead of an earlier conflicting system, even
    // transitively; this is essential for stateful deterministic behavior.
    std::vector<std::vector<size_t>> waves() const {
        std::vector<std::vector<size_t>> groups;
        std::vector<size_t> waveFor(entries_.size());
        for(size_t i=0;i<entries_.size();++i) {
            size_t minWave=0;
            for(size_t j=0;j<i;++j)
                if(conflicts(entries_[j],entries_[i]))
                    minWave=std::max(minWave,waveFor[j]+1);
            waveFor[i]=minWave;
            if(groups.size()<=minWave)groups.resize(minWave+1);
            groups[minWave].push_back(i);
        }
        return groups;
    }
};
} // namespace aiverse::ecs_experiment
