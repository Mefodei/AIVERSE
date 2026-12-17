#pragma once
// LivePatch Stage 36: parity probes over native module state (the "touched fields" of a logic edit that ends as a
// project C++ module). One probe per NativeState value present now: "native:<id>/<key>". Probes read by module id, so
// a rebuilt build with the same modules in another order still reads the same values.
#include "Relaunch.h"
#include "engine/game/GameCore.h"
#include "engine/game/Native.h"
#include <string>
#include <vector>

namespace aiverse::livepatch {

inline std::vector<ParityProbe> nativeStateProbes(Simulation& sim, const std::string& moduleId = {}) {
    std::vector<ParityProbe> out;
    auto* core = sim.module().getIf<game::GameCore>();
    const auto* store = sim.world().resource<game::NativeStore>();
    if (!core || !store) return out;
    const auto ids = core->native().ids();
    for (std::size_t i = 0; i < ids.size() && i < store->modules.size(); ++i) {
        if (!moduleId.empty() && ids[i] != moduleId) continue;
        for (const auto& [key, value] : store->modules[i].values) {
            (void)value;
            if (out.size() >= kParityMaxProbes) return out;
            std::string name = "native:" + ids[i] + "/" + key;
            if (!relaunch_detail::probeName(name)) continue;
            out.push_back({std::move(name), [id = ids[i], key](Simulation& s) -> std::optional<int64_t> {
                auto* c = s.module().getIf<game::GameCore>();
                const auto* st = s.world().resource<game::NativeStore>();
                if (!c || !st) return std::nullopt;
                const auto list = c->native().ids();
                for (std::size_t k = 0; k < list.size() && k < st->modules.size(); ++k)
                    if (list[k] == id) {
                        const auto it = st->modules[k].values.find(key);
                        if (it == st->modules[k].values.end()) return std::nullopt;
                        return it->second;
                    }
                return std::nullopt;
            }});
        }
    }
    return out;
}

} // namespace aiverse::livepatch
