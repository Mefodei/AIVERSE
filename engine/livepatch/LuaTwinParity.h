#pragma once
// LivePatch Stage 39: parity of native modules and their Lua twins (engine/game/NativeLua.h). Two simulations are set
// up identically; the second one switches every module that has a twin to it (live data target lua:<id>) before the
// first tick. Both run the same number of ticks with the same driver (bots, scripted commands); the state hash without
// live data marks (Simulation::stateChecksum) must stay equal on every tick, and no twin may report a runtime error.
// Used by aiverse_headless --lua-twin-parity (a project's CI) and tests/livepatch/lua_twin.cpp.
#include "engine/data/Json.h"
#include "engine/game/GameCore.h"
#include "engine/game/Native.h"
#include "engine/sim/Simulation.h"
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace aiverse::livepatch {

struct LuaTwinDifference {
    std::string module, key;   // key: a NativeState value, or "[array]" + name
    std::string cpp, lua;      // "missing" when one side has no such key
};

struct LuaTwinParityReport {
    std::vector<std::string> twinned, missing;   // modules with / without a twin
    std::vector<std::string> refused;            // "<id>: reason" when lua:<id> was refused
    uint64_t ticks = 0;
    int64_t firstDivergence = -1;                // tick (Simulation::tick after the step) or -1
    std::vector<LuaTwinDifference> differences;  // NativeState differences at the first divergence (<= 32)
    std::map<std::string, uint64_t> errors;      // twin runtime errors per module
    std::map<std::string, std::string> lastErrors;
    bool ok() const { return refused.empty() && firstDivergence < 0 && errors.empty() && ticks > 0; }
    Json toJson() const {
        Json j = Json::object();
        auto list = [](const std::vector<std::string>& v) {
            Json a = Json::array();
            for (const auto& s : v) a.push(Json::string(s));
            return a;
        };
        j.set("ok", Json::fromBool(ok()));
        j.set("ticks", Json::number(int64_t(ticks)));
        j.set("twinned", list(twinned));
        j.set("missing", list(missing));
        j.set("refused", list(refused));
        j.set("firstDivergence", Json::number(firstDivergence));
        Json d = Json::array();
        for (const auto& x : differences) {
            Json o = Json::object();
            o.set("module", Json::string(x.module));
            o.set("key", Json::string(x.key));
            o.set("cpp", Json::string(x.cpp));
            o.set("lua", Json::string(x.lua));
            d.push(std::move(o));
        }
        j.set("differences", std::move(d));
        if (firstDivergence >= 0 && differences.empty())
            j.set("note", Json::string("module state is equal: the twin changed the world or players differently"));
        Json e = Json::object();
        for (const auto& [id, n] : errors) {
            Json o = Json::object();
            o.set("count", Json::number(int64_t(n)));
            o.set("last", Json::string(lastErrors.count(id) ? lastErrors.at(id) : std::string()));
            e.set(id, std::move(o));
        }
        j.set("errors", std::move(e));
        return j;
    }
};

// Twin sources of a project: native/**/<id>.twin.lua for every module id (first match in sorted path order).
inline std::map<std::string, std::string> findLuaTwins(const std::string& projectDir, const std::vector<std::string>& ids) {
    namespace fs = std::filesystem;
    std::map<std::string, std::string> out;
    const fs::path root = fs::path(projectDir) / "native";
    std::error_code ec;
    if (!fs::is_directory(root, ec)) return out;
    std::vector<fs::path> files;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file(ec) && it->path().filename().string().ends_with(".twin.lua")) files.push_back(it->path());
    std::sort(files.begin(), files.end());
    for (const auto& id : ids)
        for (const auto& f : files)
            if (f.filename().string() == id + ".twin.lua") {
                std::ifstream in(f, std::ios::binary);
                std::stringstream ss;
                ss << in.rdbuf();
                out.emplace(id, ss.str());
                break;
            }
    return out;
}

namespace twin_detail {
inline const game::NativeModules* modules(Simulation& sim) {
    auto* core = sim.module().getIf<game::GameCore>();
    return core ? &core->native() : nullptr;
}
inline void diff(Simulation& cpp, Simulation& lua, LuaTwinParityReport& r) {
    const auto* a = cpp.world().resourceConst<game::NativeStore>();
    const auto* b = lua.world().resourceConst<game::NativeStore>();
    const auto* m = modules(cpp);
    if (!a || !b || !m) return;
    const auto ids = m->ids();
    auto add = [&](const std::string& id, std::string key, std::string x, std::string y) {
        if (r.differences.size() < 32) r.differences.push_back({id, std::move(key), std::move(x), std::move(y)});
    };
    for (std::size_t i = 0; i < ids.size() && i < a->modules.size() && i < b->modules.size(); ++i) {
        const auto& x = a->modules[i];
        const auto& y = b->modules[i];
        std::map<std::string, int> keys;
        for (const auto& [k, v] : x.values) { (void)v; keys[k] |= 1; }
        for (const auto& [k, v] : y.values) { (void)v; keys[k] |= 2; }
        for (const auto& [k, mask] : keys) {
            const std::string xv = mask & 1 ? std::to_string(x.values.at(k)) : "missing";
            const std::string yv = mask & 2 ? std::to_string(y.values.at(k)) : "missing";
            if (xv != yv) add(ids[i], k, xv, yv);
        }
        std::map<std::string, int> arrays;
        for (const auto& [k, v] : x.arrays) { (void)v; arrays[k] |= 1; }
        for (const auto& [k, v] : y.arrays) { (void)v; arrays[k] |= 2; }
        for (const auto& [k, mask] : arrays) {
            const auto size = [](const std::vector<int64_t>& v) { return "size " + std::to_string(v.size()); };
            if (mask != 3) add(ids[i], "[array]" + k, mask & 1 ? size(x.arrays.at(k)) : "missing",
                               mask & 2 ? size(y.arrays.at(k)) : "missing");
            else if (x.arrays.at(k) != y.arrays.at(k)) add(ids[i], "[array]" + k, size(x.arrays.at(k)), size(y.arrays.at(k)));
        }
    }
}
} // namespace twin_detail

// make(): a fresh, identically set up simulation. drive(sim, side): issues this tick's commands (bots, scripts) before
// the step, side 0 = C++ run, 1 = twin run (keep one driver state per side); it must be deterministic in the state. Stops at the first
// divergence. A module without a twin is listed as missing and keeps its C++ in both runs.
inline LuaTwinParityReport runLuaTwinParity(const std::function<std::unique_ptr<Simulation>()>& make,
                                            const std::map<std::string, std::string>& twins, uint64_t ticks,
                                            const std::function<void(Simulation&, int)>& drive = {}) {
    LuaTwinParityReport r;
    auto cpp = make();
    auto lua = make();
    const auto* mods = twin_detail::modules(*lua);
    if (!cpp || !lua || !mods) { r.refused.push_back("simulation: not a GameCore game"); return r; }
    for (const auto& id : mods->ids()) {
        const auto it = twins.find(id);
        if (it == twins.end()) { r.missing.push_back(id); continue; }
        std::string why;
        if (lua->applyLiveData("lua:" + id, it->second, &why) != LiveEditResult::Ok) {
            r.refused.push_back(id + ": " + (why.empty() ? "refused" : why));
            continue;
        }
        r.twinned.push_back(id);
    }
    if (!r.refused.empty()) return r;
    if (cpp->stateChecksum() != lua->stateChecksum()) {
        r.firstDivergence = int64_t(lua->tick());
        twin_detail::diff(*cpp, *lua, r);
        return r;
    }
    for (uint64_t t = 0; t < ticks; ++t) {
        if (drive) { drive(*cpp, 0); drive(*lua, 1); }
        cpp->step();
        lua->step();
        ++r.ticks;
        if (cpp->stateChecksum() != lua->stateChecksum()) {
            r.firstDivergence = int64_t(lua->tick());
            twin_detail::diff(*cpp, *lua, r);
            break;
        }
    }
    for (const auto& id : r.twinned) {
        std::string last;
        if (const uint64_t n = mods->luaTwinErrors(id, &last)) { r.errors[id] = n; r.lastErrors[id] = last; }
    }
    return r;
}

} // namespace aiverse::livepatch
