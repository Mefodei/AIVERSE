// Grown trees behind the ordinary TreeProfile: generateTree() hands profiles with a grownForm here, so
// colliders, wind rigs, felling and impostors read the branches of the very tree that is drawn. Integers only.
#pragma once
#include "engine/world/TerraWeaveArbor.h"
#include "engine/world/TerraWeaveArborForms.h"

namespace aiverse::terraweave {

// The thick branches as a TreeSkeleton: colliders, wind rigs and harvest keep working on grown trees.
inline TreeSkeleton growthSkeleton(const ArborGrowth& g, uint32_t speciesId, std::vector<int32_t>* chainOwner = nullptr, size_t maximum = 220) {
    TreeSkeleton out;
    out.speciesId = speciesId; out.seed = g.seed; out.heightCm = g.form.heightCm; out.crownRadiusCm = g.form.crownRadiusCm;
    std::vector<int64_t> loads;
    for (const auto& c : g.chains) loads.push_back(g.nodes[size_t(c[c.size() > 1 ? 1 : 0])].load);
    auto sorted = loads; std::sort(sorted.rbegin(), sorted.rend());
    const int64_t least = sorted.size() > maximum ? sorted[maximum] + 1 : 0;
    std::vector<int32_t> owner(g.chains.size(), 0);
    const auto cm = [](int32_t mm) { return mm >= 0 ? (mm + 5) / 10 : (mm - 5) / 10; };
    for (size_t i = 0; i < g.chains.size(); ++i) {
        const int32_t parent = g.chainParent[i] < 0 ? -1 : owner[size_t(g.chainParent[i])];
        if (i && loads[i] < least) { owner[i] = parent; continue; }
        const auto& a = g.nodes[size_t(g.chains[i].front())]; const auto& b = g.nodes[size_t(g.chains[i].back())];
        const auto& r = g.nodes[size_t(g.chains[i][g.chains[i].size() > 1 ? 1 : 0])];
        owner[i] = int32_t(out.branches.size());
        out.branches.push_back({cm(a.x), i ? cm(a.y) : 0, cm(a.z), cm(b.x), cm(b.y), cm(b.z),
            std::max(1, (r.radiusUm + 5000) / 10000), std::max(1, (b.radiusUm + 5000) / 10000), parent});
        const auto h = detail::mix64(g.seed ^ uint64_t(i + 1) * 104729u);
        out.leaves.push_back({cm(b.x), cm(b.y), cm(b.z), 60u, uint32_t(h >> 32), owner[i]});
    }
    if (chainOwner) *chainOwner = std::move(owner);
    return out;
}

inline const ArborSpecies& grownSpecies(const TreeProfile& p) {
    if (!p.grownForm || p.grownForm > arborSpecies().size()) throw std::invalid_argument("TerraWeave grown form");
    return arborSpecies()[p.grownForm - 1];
}
inline uint32_t grownFormIndex(std::string_view name) {
    for (size_t i = 0; i < arborSpecies().size(); ++i) if (arborSpecies()[i].name == name) return uint32_t(i + 1);
    return 0;
}
inline void setGrownForm(TreeProfile& p, std::string_view name) {
    const uint32_t form = grownFormIndex(name);
    if (!form) throw std::invalid_argument("TerraWeave grown form name");
    p.grownForm = form;
}

// The species at the size of the profile. Detail follows the size, so a sapling is no miniature of an old tree:
// distances between buds stay close to life and the number of shoots falls.
inline ArborGrowthForm grownForm(const TreeProfile& p, uint64_t seed) {
    ArborGrowthForm f = grownSpecies(p).form;
    if (p.minHeightCm < 100 || p.maxHeightCm < p.minHeightCm || p.maxHeightCm > 12000 || p.trunkRadiusCm <= 0 || p.crownRadiusCm < 0 || p.crownRadiusCm > 6000)
        throw std::invalid_argument("TerraWeave grown tree size");
    const uint64_t h = detail::mix64(seed ^ (uint64_t(p.speciesId) << 32) ^ 0x67726f77ull);
    const int64_t natural = f.heightCm, height = p.minHeightCm + int64_t(h % uint64_t(p.maxHeightCm - p.minHeightCm + 1));
    const int64_t mean = (int64_t(p.minHeightCm) + p.maxHeightCm) / 2;
    const auto sized = [&](int64_t v) { return int32_t(std::max<int64_t>(1, v * height / natural)); };
    f.crownRadiusCm = p.crownRadiusCm ? int32_t(std::max<int64_t>(20, int64_t(p.crownRadiusCm) * height / mean)) : std::max(20, sized(f.crownRadiusCm));
    f.trunkRadiusCm = std::clamp<int32_t>(int32_t(int64_t(p.trunkRadiusCm) * height / mean), 1, int32_t(height / 12));
    f.heightCm = int32_t(height);
    // Between life size and a scaled copy.
    const int64_t half = (natural + height) / 2;
    f.stepCm = std::max<int32_t>(2, int32_t(f.stepCm * half / natural)); f.twigCm = std::max<int32_t>(3, int32_t(f.twigCm * half / natural));
    if (f.whorlCm > 0) f.whorlCm = std::max<int32_t>(8, int32_t(f.whorlCm * half / natural));
    f.lights = std::clamp<int32_t>(int32_t(int64_t(f.lights) * height / natural), 500, 9000);
    return f;
}

inline TreeSkeleton generateGrownTree(const TreeProfile& p, uint64_t seed, TreeLOD lod) {
    if (lod == TreeLOD::Impostor) { const auto f = grownForm(p, seed); TreeSkeleton out; out.speciesId = p.speciesId; out.seed = seed; out.heightCm = f.heightCm; out.crownRadiusCm = f.crownRadiusCm; return out; }
    return growthSkeleton(growArbor(grownForm(p, seed), seed), p.speciesId, nullptr, lod == TreeLOD::High ? 220 : lod == TreeLOD::Medium ? 80 : 24);
}

} // namespace aiverse::terraweave
