// TerraWeave Arbor growth: tree skeletons that grow towards light.
// Branches compete for points of light inside the outline of a crown (space colonization,
// Runions, Lane, Prusinkiewicz 2007), conifers extend whorls of boughs, and a branch is as thick as
// the shoots it feeds (da Vinci's rule, areas add up). Integer millimetres, no global RNG: the same
// form and seed give the same tree on every platform, so colliders and wind may use it.
// Meshes: TerraWeaveArborGrowthMesh.h.
#pragma once
#include "engine/world/TerraWeave.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

namespace aiverse::terraweave {

enum class ArborCrown : uint8_t { Round, Umbrella, Whorled, Bush };

struct ArborGrowthForm {
    ArborCrown crown = ArborCrown::Round;
    int32_t heightCm = 1600;
    int32_t crownRadiusCm = 620;
    int32_t trunkRadiusCm = 42;
    uint32_t crownBasePermille = 220; // height of the lowest leaves
    uint32_t bolePermille = 0;        // height of the first fork, 0 = where the crown begins
    uint32_t masses = 13;             // rounded clumps of foliage that make the outline
    uint32_t massPermille = 420;      // size of a clump against the crown
    uint32_t lights = 3200;           // points of light: more give a finer crown
    uint32_t hollowPermille = 450;    // empty share inside each clump
    uint32_t limbs = 4;               // scaffold limbs (Bush: stems from the ground)
    uint32_t limbLengthPermille = 170;// against the height
    uint32_t limbRisePermille = 1000; // 1000 = 45 degrees
    int32_t stepCm = 34;
    uint32_t wanderPermille = 160;    // crookedness
    uint32_t droopPermille = 40;      // weight of the shoots
    uint32_t leanPermille = 40;       // lean of the bole
    uint32_t twigs = 2;               // leafy side twigs on every thin node, 0..4
    int32_t twigCm = 46;
    uint32_t twigRisePermille = 150;
    // Whorled crowns.
    uint32_t boughsPerWhorl = 6;
    int32_t whorlCm = 62;
    uint32_t boughRisePermille = 300; // young boughs rise, old ones sag by droopPermille
    uint32_t taperPermille = 820;     // 1000 = straight cone, less = fuller
};

struct ArborGrowthNode {
    int32_t x = 0, y = 0, z = 0; // mm, y up, ground at 0
    int32_t parent = -1;
    int64_t load = 0;            // shoots fed through this node
    int32_t radiusUm = 0;
    int32_t chain = -1;          // branch that owns this node
    uint32_t children = 0;
};

struct ArborGrowth {
    ArborGrowthForm form;
    uint64_t seed = 0;
    std::vector<ArborGrowthNode> nodes;
    std::vector<std::vector<int32_t>> chains; // fork to tip; [0] of a side branch is a node of its parent
    std::vector<int32_t> chainParent;         // always an earlier chain, trunk -1
};

namespace arbor_growth_detail {
struct P { int64_t x = 0, y = 0, z = 0; };
inline P operator+(P a, P b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline P operator-(P a, P b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline P scaled(P a, int64_t f, int64_t d) { return {a.x * f / d, a.y * f / d, a.z * f / d}; }
inline int64_t dist2(P a, P b) { const P d = a - b; return d.x * d.x + d.y * d.y + d.z * d.z; }
inline int64_t isqrt(int64_t v) {
    if (v <= 0) return 0;
    uint64_t n = uint64_t(v), r = 0, bit = uint64_t(1) << 62;
    while (bit > n) bit >>= 2;
    for (; bit; bit >>= 2) {
        if (n >= r + bit) { n -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
    }
    return int64_t(r);
}
constexpr int64_t kOne = 4096;
inline P unit(P v) {
    const int64_t l = isqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    return l ? P{v.x * kOne / l, v.y * kOne / l, v.z * kOne / l} : P{0, kOne, 0};
}
// Bhaskara's rational sine, milliradian-free: angle in 1/65536 of a turn, result against kOne.
inline int64_t isin(int64_t turn) {
    turn &= 65535;
    const bool minus = turn >= 32768;
    const int64_t a = turn & 32767, q = a * (32768 - a);
    const int64_t s = 16 * q * kOne / (5 * int64_t(32768) * 32768 - 4 * q);
    return minus ? -s : s;
}
inline int64_t icos(int64_t turn) { return isin(turn + 16384); }
struct Rng {
    uint64_t state;
    uint64_t next() { return detail::mix64(state += 0x9e3779b97f4a7c15ULL); }
    int64_t range(int64_t lo, int64_t hi) { return lo + int64_t(next() % uint64_t(hi - lo + 1)); }
    // Direction jitter with a bell-shaped spread, against kOne.
    P jitter(int64_t permille) {
        const auto one = [&] { return (range(-kOne, kOne) + range(-kOne, kOne) + range(-kOne, kOne)) * permille / 1700; };
        const int64_t x = one(), y = one(), z = one();
        return {x, y, z};
    }
    P sphere() {
        for (;;) {
            const P v{range(-kOne, kOne), range(-kOne, kOne), range(-kOne, kOne)};
            const int64_t l = v.x * v.x + v.y * v.y + v.z * v.z;
            if (l > kOne * 16 && l <= kOne * kOne) return unit(v);
        }
    }
};
constexpr int64_t kGolden = 25033; // golden angle, 1/65536 of a turn

struct Grower {
    ArborGrowth& out;
    Rng rng;
    P at(int32_t i) const { const auto& n = out.nodes[size_t(i)]; return {n.x, n.y, n.z}; }
    int32_t add(P p, int32_t parent) {
        out.nodes.push_back({int32_t(p.x), int32_t(p.y), int32_t(p.z), parent});
        if (parent >= 0) ++out.nodes[size_t(parent)].children;
        return int32_t(out.nodes.size()) - 1;
    }
    int32_t line(P p, int32_t parent, P d, int64_t length, int64_t step, int64_t wander, P pull = {}) {
        d = unit(d);
        const int64_t n = std::max<int64_t>(1, (length + step / 2) / step);
        for (int64_t i = 0; i < n; ++i) {
            d = unit(d + rng.jitter(wander) + scaled(pull, step, 1000));
            p = p + scaled(d, step, kOne);
            parent = add(p, parent);
        }
        return parent;
    }
    // Nodes grow towards the lights that see them as the nearest wood, until every light is reached.
    void colonize(std::vector<P> lights, int64_t step, int64_t reach, int64_t kill, int64_t droop, int64_t wander) {
        struct Near { int64_t d2; int32_t node; };
        std::vector<Near> near(lights.size(), {INT64_MAX, -1});
        size_t seen = 0;
        const int64_t reach2 = reach * reach, kill2 = kill * kill;
        for (int round = 0; round < 320 && !lights.empty(); ++round) {
            const size_t end = out.nodes.size();
            size_t keep = 0;
            for (size_t i = 0; i < lights.size(); ++i) {
                Near best = near[i];
                for (size_t k = seen; k < end; ++k) {
                    if (out.nodes[k].children >= 4) continue;
                    const int64_t d2 = dist2(lights[i], at(int32_t(k)));
                    if (d2 < best.d2) best = {d2, int32_t(k)};
                }
                if (round && best.d2 < kill2) continue;
                lights[keep] = lights[i]; near[keep++] = best;
            }
            lights.resize(keep); near.resize(keep);
            seen = end;
            std::vector<std::pair<int32_t, P>> pulls;
            for (size_t i = 0; i < keep; ++i)
                if (near[i].node >= 0 && near[i].d2 < reach2) pulls.push_back({near[i].node, unit(lights[i] - at(near[i].node))});
            if (pulls.empty()) break;
            std::stable_sort(pulls.begin(), pulls.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            for (size_t i = 0; i < pulls.size();) {
                const int32_t node = pulls[i].first;
                P sum;
                for (; i < pulls.size() && pulls[i].first == node; ++i) sum = sum + pulls[i].second;
                const int32_t up = out.nodes[size_t(node)].parent;
                P q = unit(unit(sum) + rng.jitter(wander) + P{0, -droop * kOne / 1000, 0});
                if (up >= 0) q = unit(q + scaled(unit(at(node) - at(up)), 55, 100));
                if (out.nodes[size_t(node)].children < 4) add(at(node) + scaled(q, step, kOne), node);
            }
            // A full node hands its lights to the wood that grew around it.
            bool stale = false;
            for (auto& n : near) if (n.node >= 0 && out.nodes[size_t(n.node)].children >= 4) { n = {INT64_MAX, -1}; stale = true; }
            if (stale) seen = 0;
        }
    }
};

// Points of light in a crown made of rounded clumps, most of them near its skin.
inline std::vector<P> crownLights(Rng& rng, const ArborGrowthForm& f, int64_t H, int64_t R) {
    const int64_t low = H * f.crownBasePermille / 1000, half = (H - low) / 2, mid = low + half;
    const int64_t count = std::max<int64_t>(1, f.masses);
    struct Clump { P centre; int64_t rx, ry; };
    std::vector<Clump> clumps;
    const int64_t turn0 = rng.range(0, 65535);
    for (int64_t k = 0; k < count; ++k) {
        const int64_t turn = turn0 + k * kGolden + rng.range(-4000, 4000);
        const int64_t size = f.massPermille * rng.range(820, 1200) / 1000;
        if (f.crown == ArborCrown::Umbrella) {
            // One layer of flat pads, the outer ones a little lower.
            const int64_t r = R * isqrt((2 * k + 1) * 1000000 / (2 * count)) / 1000 * 80 / 100;
            const int64_t edge = r * r / std::max<int64_t>(R, 1) * 10 / 100;
            clumps.push_back({{icos(turn) * r / kOne, H - half * 80 / 100 - edge - rng.range(0, half * 70 / 100), isin(turn) * r / kOne},
                              R * size / 1000, half * rng.range(50, 72) / 100});
            continue;
        }
        const int64_t y = kOne - (2 * k + 1) * kOne / count;
        const int64_t ring = isqrt(kOne * kOne - y * y), away = rng.range(560, 800);
        clumps.push_back({{icos(turn) * ring / kOne * R / kOne * away / 1000, mid + y * half / kOne * away * 95 / 100000,
                           isin(turn) * ring / kOne * R / kOne * away / 1000},
                          R * size / 1000, half * size / 1000});
    }
    std::vector<P> lights;
    lights.reserve(f.lights);
    for (uint32_t tries = 0; lights.size() < f.lights && tries < f.lights * 4; ++tries) {
        const auto& c = clumps[size_t(rng.next() % clumps.size())];
        const P d = rng.sphere();
        const int64_t r = isqrt(rng.range(int64_t(f.hollowPermille) * f.hollowPermille, 1000000));
        const P v = c.centre + P{d.x * r / 1000 * c.rx / kOne, d.y * r / 1000 * c.ry / kOne, d.z * r / 1000 * c.rx / kOne};
        if (v.y > low * 85 / 100 && v.y < H) lights.push_back(v);
    }
    return lights;
}
} // namespace arbor_growth_detail

inline void validateArborGrowth(const ArborGrowthForm& f) {
    if (f.heightCm < 20 || f.heightCm > 12000 || f.crownRadiusCm < 5 || f.crownRadiusCm > 6000 ||
        f.trunkRadiusCm < 1 || f.trunkRadiusCm > 1500 || f.crownBasePermille > 950 || f.bolePermille > 950 || f.masses < 1 || f.masses > 64 ||
        f.lights < 8 || f.lights > 20000 || f.hollowPermille > 990 || f.massPermille < 50 || f.massPermille > 1000 ||
        f.limbs < 1 || f.limbs > 24 || f.limbLengthPermille > 1000 || f.limbRisePermille > 8000 || f.stepCm < 1 ||
        f.stepCm > 200 || f.heightCm / f.stepCm > 2000 || f.wanderPermille > 600 || f.droopPermille > 1000 ||
        f.leanPermille > 500 || f.boughsPerWhorl < 1 || f.boughsPerWhorl > 16 || f.twigs > 4 || f.twigCm < 2 || f.twigCm > 400 || f.twigRisePermille > 2000 || f.whorlCm < 5 || f.whorlCm > 1000 ||
        f.boughRisePermille > 2000 || f.taperPermille < 200 || f.taperPermille > 2000 ||
        uint8_t(f.crown) > uint8_t(ArborCrown::Bush))
        throw std::invalid_argument("TerraWeave Arbor growth form");
}

inline ArborGrowth growArbor(const ArborGrowthForm& form, uint64_t seed) {
    using namespace arbor_growth_detail;
    validateArborGrowth(form);
    ArborGrowth out;
    out.form = form; out.seed = seed;
    Grower g{out, {detail::mix64(seed ^ 0xa4b0e6d1f35c2978ULL)}};
    const int64_t H = int64_t(form.heightCm) * 10, R = int64_t(form.crownRadiusCm) * 10, step = int64_t(form.stepCm) * 10;
    const int64_t lean = form.leanPermille * kOne / 1000;
    const P up{g.rng.range(-lean, lean), kOne, g.rng.range(-lean, lean)};
    const int32_t foot = g.add({0, -step * 3 / 4, 0}, -1);
    if (form.crown == ArborCrown::Whorled) {
        std::vector<int32_t> trunk{g.add({}, foot)};
        while (g.at(trunk.back()).y < H - step)
            trunk.push_back(g.line(g.at(trunk.back()), trunk.back(), up, step, step, 12));
        int64_t y = H * form.crownBasePermille / 1000, turn = g.rng.range(0, 65535);
        const int64_t base = y;
        while (y < H * 985 / 1000) {
            const int64_t above = (H - y) * 1000 / std::max<int64_t>(1, H - base); // 1000 at the lowest whorl
            // above^taper by blending the straight cone and a round shoulder.
            const int64_t round = isqrt(above * (2000 - above));
            const int64_t cone = (above * form.taperPermille + round * (1000 - std::min<int64_t>(1000, form.taperPermille))) / 1000;
            const int64_t young = std::min<int64_t>(1000, 620 + (1000 - above) * 4);
            const int64_t whorl = int64_t(form.boughsPerWhorl) + g.rng.range(-1, 1);
            for (int64_t j = 0; j < whorl; ++j) {
                turn += kGolden + g.rng.range(-3000, 3000);
                const int64_t h = y + g.rng.range(-form.whorlCm * 3, form.whorlCm * 3);
                const auto i = std::min<size_t>(trunk.size() - 1, size_t(std::max<int64_t>(0, h) / step));
                const int64_t length = (R * cone / 1000 * young / 1000 * g.rng.range(700, 1100)) / 1000 + 120;
                const int64_t rise = int64_t(form.boughRisePermille) + (1000 - above) * 420 / 1000 - above * int64_t(form.droopPermille) / 1000;
                const P d{icos(turn), rise * kOne / 1000, isin(turn)};
                const int64_t fine = std::min<int64_t>(step, 260);
                const size_t first = out.nodes.size();
                // Weight bends a bough down, light lifts its tip back.
                g.line(g.at(trunk[i]), trunk[i], d, length, fine, form.wanderPermille / 4, {0, kOne * 9 / 100, 0});
                const size_t last = out.nodes.size();
                for (size_t k = first; k < last; ++k) {
                    const int64_t t = int64_t(k - first) * 1000 / std::max<int64_t>(1, int64_t(last - first));
                    if ((k - first) % 2 && length > 700) continue;
                    const P along = unit(g.at(int32_t(k)) - g.at(out.nodes[k].parent));
                    const int64_t side = ((k - first) / 2) % 2 ? 1 : -1;
                    const P across = unit({-along.z * side, 0, along.x * side});
                    const int64_t reach = std::max<int64_t>(fine, length * 40 / 100 * (1000 - t * 70 / 100) / 1000 * std::min<int64_t>(1000, 350 + t * 4) / 1000);
                    g.line(g.at(int32_t(k)), int32_t(k), scaled(along, 75, 100) + across + P{0, -kOne * 8 / 100, 0}, reach, fine, form.wanderPermille / 3, {0, -kOne * 5 / 100, 0});
                }
            }
            y += int64_t(form.whorlCm) * 10 * (420 + 620 * above / 1000) / 1000;
        }
    } else {
        const int32_t root = g.add({}, foot);
        const int64_t bole = H * (form.bolePermille ? form.bolePermille : form.crownBasePermille) / 1000;
        int32_t top = root;
        if (form.crown != ArborCrown::Bush && bole <= H / 2) top = g.line({}, root, up, bole, step, 40);
        else if (form.crown != ArborCrown::Bush) // a stem through the crown keeps to its middle
            for (P d = up; g.at(top).y < bole;) {
                const P p = g.at(top);
                d = unit(d + g.rng.jitter(40) + P{-p.x * kOne / (H / 4), kOne / 10, -p.z * kOne / (H / 4)});
                top = g.add(p + scaled(d, step, kOne), top);
            }
        const int64_t turn0 = g.rng.range(0, 65535);
        for (uint32_t i = 0; i < form.limbs; ++i) {
            const int64_t turn = turn0 + int64_t(i) * (form.crown == ArborCrown::Bush ? kGolden : 65536 / form.limbs) + g.rng.range(-5000, 5000);
            int32_t from = top;
            if (form.crown != ArborCrown::Bush)
                for (uint32_t k = 0; k < (i * 5) % 7 && out.nodes[size_t(from)].parent > root; ++k) from = out.nodes[size_t(from)].parent;
            int64_t rise = int64_t(form.limbRisePermille) * g.rng.range(75, 130) / 100;
            const int64_t length = H * form.limbLengthPermille / 1000 * g.rng.range(80, 120) / 100;
            // The higher the crown for its width, the steeper its limbs: a tip outside the foliage would stay bare.
            if (form.crown == ArborCrown::Round) {
                const int64_t low = H * form.crownBasePermille / 1000, half = std::max<int64_t>(1, (H - low) / 2);
                for (; rise < 4000; rise += 100) {
                    const P tip = g.at(from) + scaled(unit({icos(turn), rise * kOne / 1000, isin(turn)}), length, kOne);
                    const int64_t away = isqrt(tip.x * tip.x + tip.z * tip.z) * 1000 / R, lift = (tip.y - low - half) * 1000 / half;
                    if (away * away + lift * lift < 760000) break;
                }
            }
            g.line(g.at(from), from, {icos(turn), rise * kOne / 1000, isin(turn)}, length, step, form.wanderPermille * 6 / 10, {0, kOne * 6 / 100, 0});
        }
        auto lights = crownLights(g.rng, form, H, R);
        const int64_t kill = step * 14 / 10;
        g.colonize(std::move(lights), step, std::max<int64_t>(R * 12 / 10, step * 10), kill, form.droopPermille, form.wanderPermille);
    }
    if (form.twigs) {
        // Leafy side twigs on the outer wood: that is where a real crown keeps its leaves.
        const size_t grown = out.nodes.size();
        std::vector<int32_t> depth(grown, 0);
        for (size_t i = grown; i-- > 1;) {
            auto& n = out.nodes[i];
            depth[size_t(n.parent)] = std::max(depth[size_t(n.parent)], depth[i] + 1);
        }
        const int64_t length = int64_t(form.twigCm) * 10, bit = std::max<int64_t>(20, length / 3);
        for (size_t i = 2; i < grown; ++i) {
            if (depth[i] > 5 || out.nodes[i].parent < 0) continue;
            const P along = unit(g.at(int32_t(i)) - g.at(out.nodes[i].parent));
            const P side = unit({-along.z, 0, along.x}), over = unit({side.y * along.z - side.z * along.y, side.z * along.x - side.x * along.z, side.x * along.y - side.y * along.x});
            const int64_t phase = int64_t(i) * kGolden;
            for (uint32_t k = 0; k < form.twigs; ++k) {
                const int64_t a = phase + int64_t(k) * 65536 / form.twigs + g.rng.range(-5000, 5000);
                const P around = scaled(side, icos(a), kOne) + scaled(over, isin(a), kOne);
                g.line(g.at(int32_t(i)), int32_t(i), around + scaled(along, 80, 100) + P{0, int64_t(form.twigRisePermille) * kOne / 1000, 0},
                       length * g.rng.range(65, 120) / 100, bit, form.wanderPermille / 2, {0, -int64_t(form.droopPermille) * kOne / 400, 0});
            }
        }
    }
    // Thickness: cross sections add up from the shoots to the foot.
    auto& nodes = out.nodes;
    for (size_t i = nodes.size(); i-- > 0;) {
        nodes[i].load = std::max<int64_t>(nodes[i].load, 1);
        if (nodes[i].parent >= 0) nodes[size_t(nodes[i].parent)].load += nodes[i].load;
    }
    const int64_t trunkUm = int64_t(form.trunkRadiusCm) * 10000, total = std::max<int64_t>(1, nodes[0].load);
    for (auto& n : nodes) n.radiusUm = int32_t(std::max<int64_t>(900, trunkUm * isqrt(n.load * 1000000 / total * 1000000 / 1000000) / 1000));
    // Branches: the thickest child goes on, the others start their own.
    std::vector<std::vector<int32_t>> kids(nodes.size());
    for (size_t i = 1; i < nodes.size(); ++i) kids[size_t(nodes[i].parent)].push_back(int32_t(i));
    struct Start { int32_t node, root, chain; };
    std::vector<Start> starts{{0, -1, -1}};
    for (size_t s = 0; s < starts.size(); ++s) {
        const Start start = starts[s];
        std::vector<int32_t> chain;
        if (start.root >= 0) chain.push_back(start.root);
        const auto id = int32_t(out.chains.size());
        for (int32_t i = start.node;;) {
            chain.push_back(i); nodes[size_t(i)].chain = id;
            const auto& k = kids[size_t(i)];
            if (k.empty()) break;
            const int32_t main = *std::max_element(k.begin(), k.end(), [&](int32_t a, int32_t b) {
                return nodes[size_t(a)].load != nodes[size_t(b)].load ? nodes[size_t(a)].load < nodes[size_t(b)].load : a > b; });
            for (int32_t q : k) if (q != main) starts.push_back({q, i, id});
            i = main;
        }
        out.chains.push_back(std::move(chain));
        out.chainParent.push_back(start.chain);
    }
    return out;
}

} // namespace aiverse::terraweave
