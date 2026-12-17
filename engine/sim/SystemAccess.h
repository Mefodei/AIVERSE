// Declared data access of one ECS system (ECS-only rule: logic lives in systems with explicit reads/writes).
//
//   sim.addSystem(SystemAccess::named("economy.income")
//                     .read<Owner, Extractor>()
//                     .write<ResourceStock>()
//                     .writeResource<GameState>()
//                     .stage("economy"),
//                 [](Simulation& s) { ... });
//
// read / write: component types the system reads or changes. readResource / writeResource: World resources
// (rules, grids, queues, RNG-like singletons). changesStructure(): the system creates or destroys entities or adds
// / removes components. hasOrderedEffects(): it emits events or commands whose order matters. stage: a free-form
// tick stage label for tools ("input", "movement", "combat", "presentation.collect"...).
//
// The declaration is data only. Simulation keeps the registration order (determinism); dependencyWaves() reports
// which neighbouring systems could run together, and an access audit (Simulation::setAccessAudit) checks in
// tests and tools that the mutable World access of each declared system stays inside its declaration.
#pragma once
#include <algorithm>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <typeinfo>
#include <utility>
#include <vector>
#include "../core/ECS.h"

namespace aiverse {

using AccessId = uint32_t;

// Readable names of component / resource type ids for diagnostics (filled as declarations name types).
class AccessTypeNames {
public:
    static void note(AccessId id, const char* name) {
        std::lock_guard lock(mutex());
        names().try_emplace(id, name ? name : "");
    }
    static std::string name(AccessId id) {
        std::lock_guard lock(mutex());
        const auto it = names().find(id);
        return it == names().end() ? "#" + std::to_string(id) : it->second;
    }
private:
    static std::map<AccessId, std::string>& names() { static std::map<AccessId, std::string> m; return m; }
    static std::mutex& mutex() { static std::mutex m; return m; }
};

template <class T> AccessId accessId() {
    const AccessId id = detail::componentTypeId<T>();
    AccessTypeNames::note(id, typeid(T).name());
    return id;
}

// Field order is kept aggregate-compatible with the experimental wave runner (tests/ecs/experiments), which uses
// this same type: {name, reads, writes, resourceReads, resourceWrites, structural, orderedSideEffects, stage}.
struct SystemAccess {
    std::string name;
    std::vector<AccessId> reads, writes;
    std::vector<AccessId> resourceReads, resourceWrites;
    bool structural = false;
    bool orderedSideEffects = false;
    std::string stageName = {};   // default initializer: aggregate inits without a stage stay clean under -Wmissing-field-initializers (clang)

    static SystemAccess named(std::string n) { SystemAccess a; a.name = std::move(n); return a; }
    template <class... T> SystemAccess& read() { (add(reads, accessId<T>()), ...); return *this; }
    template <class... T> SystemAccess& write() { (add(writes, accessId<T>()), ...); return *this; }
    template <class... T> SystemAccess& readResource() { (add(resourceReads, accessId<T>()), ...); return *this; }
    template <class... T> SystemAccess& writeResource() { (add(resourceWrites, accessId<T>()), ...); return *this; }
    SystemAccess& changesStructure(bool on = true) { structural = on; return *this; }
    SystemAccess& hasOrderedEffects(bool on = true) { orderedSideEffects = on; return *this; }
    SystemAccess& stage(std::string s) { stageName = std::move(s); return *this; }
    // Adds everything `other` declares (a system that does what several declared pieces do; name and stage kept).
    SystemAccess& include(const SystemAccess& other) {
        for (AccessId id : other.reads) add(reads, id);
        for (AccessId id : other.writes) add(writes, id);
        for (AccessId id : other.resourceReads) add(resourceReads, id);
        for (AccessId id : other.resourceWrites) add(resourceWrites, id);
        structural = structural || other.structural;
        orderedSideEffects = orderedSideEffects || other.orderedSideEffects;
        return *this;
    }

    bool mayWrite(AccessId id) const { return contains(writes, id); }
    bool mayRead(AccessId id) const { return contains(reads, id) || contains(writes, id); }
    bool mayWriteResource(AccessId id) const { return contains(resourceWrites, id); }

    // A replacement runs under the installed system name. Access sets are
    // unordered, and a write already grants the corresponding read.
    bool sameDependencies(const SystemAccess& other) const {
        auto covers = [](const SystemAccess& a, const SystemAccess& b) {
            for (auto id : b.writes) if (!a.mayWrite(id)) return false;
            for (auto id : b.reads) if (!a.mayRead(id)) return false;
            for (auto id : b.resourceWrites) if (!a.mayWriteResource(id)) return false;
            for (auto id : b.resourceReads)
                if (!a.mayWriteResource(id) && !contains(a.resourceReads, id)) return false;
            return true;
        };
        return structural == other.structural && orderedSideEffects == other.orderedSideEffects &&
               stageName == other.stageName && covers(*this, other) && covers(other, *this);
    }

    static bool contains(const std::vector<AccessId>& ids, AccessId id) {
        return std::find(ids.begin(), ids.end(), id) != ids.end();
    }
private:
    static void add(std::vector<AccessId>& ids, AccessId id) { if (!contains(ids, id)) ids.push_back(id); }
};

inline bool accessIntersects(const std::vector<AccessId>& a, const std::vector<AccessId>& b) {
    for (auto x : a) if (SystemAccess::contains(b, x)) return true;
    return false;
}

// Two systems conflict when one writes what the other reads or writes, or either is structural / ordered.
inline bool accessConflicts(const SystemAccess& a, const SystemAccess& b) {
    if (a.structural || b.structural || a.orderedSideEffects || b.orderedSideEffects) return true;
    return accessIntersects(a.writes, b.reads) || accessIntersects(a.reads, b.writes) ||
           accessIntersects(a.writes, b.writes) || accessIntersects(a.resourceWrites, b.resourceReads) ||
           accessIntersects(a.resourceReads, b.resourceWrites) || accessIntersects(a.resourceWrites, b.resourceWrites);
}

// Access discovery (Simulation::setAccessDiscovery): what one system really touched over the ticks it ran, declared
// or not. Feeds tools/ecs/declare_access.py, which writes the SystemAccess declaration of undeclared systems.
// writes: components reached through a mutable World call (a mutable get that only reads still counts as a write);
// resourceWrites: resource<T>() / setResource / eraseResource; reads / resourceReads: const reads only.
struct DiscoveredAccess {
    std::vector<AccessId> reads, writes, resourceReads, resourceWrites;
    bool structural = false;
    bool declared = false;
    uint64_t runs = 0;
};

// One access-audit finding: a declared system changed a component or resource it did not declare as written.
struct SystemAccessViolation {
    std::string system;
    AccessId type = 0;
    bool resource = false;
    uint32_t tick = 0;
    std::string typeName() const { return AccessTypeNames::name(type); }
};

} // namespace aiverse
