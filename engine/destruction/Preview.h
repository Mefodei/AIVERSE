// SHATTER D8: headless preview of a destruction asset for tools and agents (MCP destruction_preview / _inspect).
// Builds a throwaway Simulation, places the asset at the origin, applies shots in order (each on its own tick),
// runs the remaining ticks and reports what broke, what fell, the runtime split pieces and the debris. Same code
// path as a game (install + tick), so the report is what a game would get for the same inputs.
//
// GPU-TWIN: exempt — tool glue around the SHATTER tick (whose kernels are twinned); runs on demand in the editor.
#pragma once
#include "engine/destruction/Asset.h"
#include "engine/sim/Simulation.h"
#include <memory>

namespace aiverse::destruction {

struct PreviewShot {
    std::string chunk;            // chunk id: direct hit on it, or
    Vec3 at{};                    // area hit centre when `chunk` is empty
    Real radius = Real::fromInt(1);
    std::int64_t amount = 100;
};

namespace preview_detail {
struct Host final {
    std::string name() const { return "destruction-preview"; }
    void setup(Simulation& sim, const Json&, const Json&) { install(sim); }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    bool serializeState(Simulation&, Archive& ar) { return ar.ok(); }
};
inline Json boxJson(const world::Bounds& b) {
    auto a = Json::array();
    for (Real v : {b.min.x, b.min.y, b.min.z, b.max.x, b.max.y, b.max.z}) a.push(realJson(v));
    return a;
}
}  // namespace preview_detail

// Summary of an asset without simulating it.
inline Json inspectAsset(const Asset& a) {
    auto j = Json::object();
    j.set("id", Json::string(a.id));
    j.set("chunks", Json::number(static_cast<std::int64_t>(a.chunks.size())));
    j.set("bonds", Json::number(static_cast<std::int64_t>(a.bonds.size())));
    std::vector<int> level(a.chunks.size(), 0);
    std::int64_t anchors = 0, mass = 0, maxLevel = 0;
    for (std::size_t i = 0; i < a.chunks.size(); ++i) {
        const auto& c = a.chunks[i];
        level[i] = c.parent < 0 ? 0 : level[std::size_t(c.parent)] + 1;
        maxLevel = std::max<std::int64_t>(maxLevel, level[i]);
        anchors += c.anchored;
        if (level[i] == 0) mass += c.mass;
    }
    j.set("levels", Json::number(maxLevel + 1));
    j.set("anchoredChunks", Json::number(anchors));
    j.set("topLevelMass", Json::number(mass));
    j.set("runtimeFracture", Json::fromBool(a.runtime.has_value()));
    auto warnings = Json::array();
    if (!anchors) warnings.push(Json::string("no anchored chunk: the whole object falls as debris on the first tick"));
    std::vector<int> bonded(a.chunks.size(), 0);
    for (const auto& b : a.bonds) {
        ++bonded[std::size_t(b.a)];
        ++bonded[std::size_t(b.b)];
    }
    for (std::size_t i = 0; i < a.chunks.size(); ++i)
        if (!bonded[i] && !a.chunks[i].anchored && a.chunks.size() > 1)
            warnings.push(Json::string("chunk " + a.chunks[i].id + " has no bond and no anchor: it falls once active"));
    j.set("warnings", warnings);
    return j;
}

// Simulate `shots` then `ticks` more ticks (1..2000). Throws std::invalid_argument on bad input.
// `settings` (optional object) goes through applySettingsJson before the asset is placed.
inline Json previewAsset(const Asset& asset, const std::vector<PreviewShot>& shots, std::uint32_t ticks,
                         DebrisMode debris = DebrisMode::Gameplay, const Json& settings = Json()) {
    if (ticks < 1 || ticks > 2000 || shots.size() > 64) throw std::invalid_argument("ticks 1..2000, shots 0..64");
    auto sim = std::make_unique<Simulation>(SimConfig{1, 20, 0, false}, std::make_unique<preview_detail::Host>());
    sim->setup(Json::object(), Json::object());
    auto& w = sim->world();
    w.get<DebrisSettings>(root(w)).tickRate = 20;
    std::string why;
    if (!settings.isNull() && !applySettingsJson(w, settings, &why)) throw std::invalid_argument(why);
    std::vector<Entity> chunks;
    if (!instantiate(w, asset, {}, debris, &chunks).valid()) throw std::invalid_argument("asset does not fit the budgets");
    std::uint64_t key = 0;
    for (const auto& s : shots) {
        bool ok = false;
        if (!s.chunk.empty()) {
            for (std::size_t i = 0; i < asset.chunks.size(); ++i)
                if (asset.chunks[i].id == s.chunk) ok = applyDamage(w, {++key, chunks[i], s.amount});
            if (!ok) throw std::invalid_argument("shot: unknown chunk or bad amount: " + s.chunk);
        } else if (!applyAreaDamage(w, {++key, s.at, s.radius, s.amount})) {
            throw std::invalid_argument("shot: radius 1/256..128 m, amount 1..2^30");
        }
        sim->step();
    }
    for (std::uint32_t t = 0; t < ticks; ++t) sim->step();
    const World& read = w;
    auto out = Json::object();
    auto list = Json::array();
    for (std::size_t i = 0; i < asset.chunks.size(); ++i) {
        const auto* c = read.tryGetConst<Chunk>(chunks[i]);
        const auto* m = read.tryGetConst<fracture::Member>(chunks[i]);
        auto o = Json::object();
        o.set("id", Json::string(asset.chunks[i].id));
        o.set("health", Json::number(c->health));
        o.set("state", Json::string(c->dormant ? "dormant" : m && m->broken ? "broken" : m && m->detached ? "fallen" : "standing"));
        o.set("box", preview_detail::boxJson(chunkBox(read, chunks[i])));
        list.push(o);
    }
    out.set("chunks", list);
    std::int64_t splitPieces = 0;
    read.eachExistingConst<SplitPiece>([&](Entity e, const SplitPiece&) { splitPieces += read.alive(e); });
    const auto st = stats(read);
    out.set("splitPieces", Json::number(splitPieces));
    out.set("debrisBodies", Json::number(static_cast<std::int64_t>(st.debrisBodies)));
    out.set("restingBodies", Json::number(static_cast<std::int64_t>(st.restingBodies)));
    out.set("droppedIslands", Json::number(static_cast<std::int64_t>(st.droppedIslands)));
    out.set("activeChunks", Json::number(static_cast<std::int64_t>(st.active)));
    out.set("ticks", Json::number(static_cast<std::int64_t>(sim->tick())));
    out.set("checksum", Json::string(std::to_string(sim->checksum())));
    return out;
}

}  // namespace aiverse::destruction
