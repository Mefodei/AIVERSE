#pragma once
// SHATTER D3/D4: GPU twins of the area damage kernel, load paths (engine/destruction/Load.h) and the debris
// integrator (engine/destruction/Debris.h) vs the CPU references, bit for bit.
#include "engine/destruction/GpuDestructionDebris.h"
#include "engine/destruction/GpuDestructionLoad.h"
#include "engine/destruction/GpuDestructionSplit.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace aiverse::computegpu::test {
inline void destructionRequire(bool ok, const char* why, const gfx::Device& d) {
    if (!ok) throw std::runtime_error(std::string(why) + ": " + d.lastError());
}
inline gfx::BufferHandle destructionBuffer(gfx::Device& d, std::size_t size, const void* data = nullptr) {
    gfx::BufferDesc bd{};
    bd.type = gfx::BufferType::Storage;
    bd.size = std::max<std::size_t>(size, 64);
    // createBuffer reads bd.size bytes even for a single counter or a one-node graph.
    std::array<std::uint8_t, 64> padded{};
    if (data && size < bd.size) {
        std::memcpy(padded.data(), data, size);
        data = padded.data();
    }
    bd.data = data;
    auto h = d.createBuffer(bd);
    destructionRequire(h.valid(), "allocate destruction buffer", d);
    return h;
}
inline void runDestructionArea(gfx::Device& d, destruction::GpuDestructionLoad& k, std::uint32_t n, std::uint32_t requests,
                               std::uint32_t seed) {
    using namespace destruction;
    std::uint32_t s = seed;
    auto next = [&] { s = s * 1664525u + 1013904223u; return s >> 8; };
    std::vector<AreaChunk> chunks(n);
    for (auto& c : chunks) {
        const int x = int(next() % 40000) - 20000, y = int(next() % 4000), z = int(next() % 40000) - 20000;
        c.lo = {x, y, z, int(next() % 3 == 0 ? next() % 5000 : 0)};
        c.hi = {x + int(next() % 2000), y + int(next() % 2000), z + int(next() % 2000), next() % 10 == 0 ? 0 : 1};
    }
    if (n > 2) {  // extremes: the far corner of the largest radius, and a chunk at the +-2^30 limit
        chunks[0].lo = {32767, 32767, 32767, 0};
        chunks[0].hi = {40000, 40000, 40000, 1};
        chunks[1].lo = {-kMaxQuantized, -kMaxQuantized, -kMaxQuantized, 0};
        chunks[1].hi = {kMaxQuantized, kMaxQuantized, kMaxQuantized, 1};
    }
    std::vector<AreaRequest> reqs(requests);
    for (auto& r : reqs) {
        r.centre = {int(next() % 40000) - 20000, int(next() % 4000), int(next() % 40000) - 20000, int(1 + next() % kMaxAreaRadius)};
        r.amount = {1 + next() % kMaxAreaAmount, 0, 0, 0};
    }
    if (requests) reqs[0].centre = {0, 0, 0, int(kMaxAreaRadius)};
    const auto expected = areaDamageReference(chunks, reqs);
    d.beginFrame(8, 8);
    GpuAreaDamageBuffers b{destructionBuffer(d, chunks.size() * sizeof(AreaChunk), chunks.data()),
                           destructionBuffer(d, reqs.size() * sizeof(AreaRequest), reqs.empty() ? nullptr : reqs.data()),
                           destructionBuffer(d, std::size_t(n) * 4)};
    auto aliased = b;
    aliased.hits = b.chunks;
    destructionRequire(!k.areaDamage(d, aliased, n, requests), "reject aliased area buffers", d);
    destructionRequire(k.areaDamage(d, b, n, requests), "encode area damage", d);
    d.endFrame();
    destructionRequire(d.waitForSubmittedGpuWork() && d.gpuHealthy(), "GPU completion", d);
    std::vector<std::uint32_t> got(n);
    destructionRequire(d.readBuffer(b.hits, got.data(), got.size() * 4), "read area hits", d);
    for (std::size_t i = 0; i < n; ++i)
        if (got[i] != expected[i]) {
            std::cerr << "area damage mismatch chunk=" << i << " gpu=" << got[i] << " cpu=" << expected[i] << '\n';
            break;
        }
    destructionRequire(got == expected, "GPU area damage equals CPU reference bit for bit", d);
    for (auto h : {b.chunks, b.requests, b.hits}) d.destroyBuffer(h);
}
inline destruction::LoadGraph destructionGraph(std::uint32_t n, std::uint32_t degree, std::uint32_t anchors, std::uint32_t seed) {
    destruction::LoadGraph g;
    std::uint32_t s = seed;
    auto next = [&] { s = s * 1664525u + 1013904223u; return s >> 8; };
    std::vector<std::vector<std::uint32_t>> adj(n);
    for (std::uint32_t i = 1; i < n; ++i) {  // a mostly local lattice-like graph with a few long links
        for (std::uint32_t e = 0; e < degree; ++e) {
            const std::uint32_t span = next() % 16 == 0 ? n : 8;
            const std::uint32_t j = (i + n - 1 - next() % std::min(span, i)) % n;
            if (j == i || next() % 7 == 0) continue;
            adj[i].push_back(j);
            adj[j].push_back(i);
        }
    }
    g.offsets.push_back(0);
    for (std::uint32_t i = 0; i < n; ++i) {
        auto& v = adj[i];
        std::sort(v.begin(), v.end());
        v.erase(std::unique(v.begin(), v.end()), v.end());
        g.adjacency.insert(g.adjacency.end(), v.begin(), v.end());
        g.offsets.push_back(std::uint32_t(g.adjacency.size()));
        g.mass.push_back(next() % (destruction::kMaxChunkMass + 1));
        g.anchor.push_back(i < anchors || next() % 97 == 0 ? 1u : 0u);
    }
    return g;
}
inline void runDestructionLoad(gfx::Device& d, destruction::GpuDestructionLoad& k, const destruction::LoadGraph& g, bool exactDepth,
                               bool shared = false) {
    using namespace destruction;
    destructionRequire(validLoadGraph(g), "valid test graph", d);
    const auto expected = loadPathsReference(g, shared);
    const std::uint32_t n = g.size();
    std::vector<std::uint32_t> massAnchor(n), graph(g.offsets);
    for (std::uint32_t i = 0; i < n; ++i) massAnchor[i] = g.mass[i] | (g.anchor[i] << 31);
    graph.insert(graph.end(), g.adjacency.begin(), g.adjacency.end());
    graph.insert(graph.end(), g.height.begin(), g.height.end());
    for (const auto& box : g.box)
        for (const std::int32_t v : box) graph.push_back(std::uint32_t(v));
    const bool directed = !g.height.empty();
    const std::uint32_t zero = 0;
    d.beginFrame(8, 8);
    GpuLoadBuffers b{destructionBuffer(d, std::size_t(n) * 4, massAnchor.data()), destructionBuffer(d, graph.size() * 4, graph.data()),
                     destructionBuffer(d, std::size_t(n) * 4), destructionBuffer(d, std::size_t(n) * 4),
                     destructionBuffer(d, std::size_t(n) * 4), destructionBuffer(d, 4, &zero)};
    const std::uint32_t depth = exactDepth ? expected.depth : n;  // any upper bound gives the same result
    destructionRequire(!k.loadPaths(d, b, n, std::uint32_t(g.adjacency.size()), n + 1), "reject depth above count", d);
    destructionRequire(k.loadPaths(d, b, n, std::uint32_t(g.adjacency.size()), depth, shared, directed), "encode load paths", d);
    d.endFrame();
    destructionRequire(d.waitForSubmittedGpuWork() && d.gpuHealthy(), "GPU completion", d);
    std::vector<std::uint32_t> level(n), parent(n), load(n), counter(1);
    destructionRequire(d.readBuffer(b.level, level.data(), n * 4) && d.readBuffer(b.parent, parent.data(), n * 4) &&
                           d.readBuffer(b.load, load.data(), n * 4) && d.readBuffer(b.counter, counter.data(), 4),
                       "read load paths", d);
    std::uint32_t supported = 0;
    for (std::uint32_t i = 0; i < n; ++i) supported += expected.level[i] != kNone && expected.level[i] > 0;
    for (std::uint32_t i = 0; i < n; ++i)
        if (level[i] != expected.level[i] || parent[i] != expected.parent[i] || load[i] != expected.load[i]) {
            std::cerr << "load paths mismatch n=" << n << " chunk=" << i << " gpu=" << level[i] << "/" << parent[i] << "/"
                      << load[i] << " cpu=" << expected.level[i] << "/" << expected.parent[i] << "/" << expected.load[i] << '\n';
            break;
        }
    destructionRequire(level == expected.level && parent == expected.parent && load == expected.load,
                       "GPU load paths equal CPU reference bit for bit", d);
    destructionRequire(counter[0] == supported, "BFS counter counts every supported non-anchor chunk", d);
    if (directed && g.box.size() == n) {  // bending over the finished level and load buffers
        const auto bend = destructionBuffer(d, std::size_t(n) * 4);
        d.beginFrame(8, 8);
        destructionRequire(k.bending(d, b.graph, b.level, b.load, bend, n, std::uint32_t(g.adjacency.size())), "encode bending", d);
        d.endFrame();
        destructionRequire(d.waitForSubmittedGpuWork() && d.gpuHealthy(), "GPU completion", d);
        std::vector<std::uint32_t> got(n);
        destructionRequire(d.readBuffer(bend, got.data(), n * 4), "read bending", d);
        const auto want = bendingStress(g, expected);
        std::uint32_t nonzero = 0;
        for (std::uint32_t i = 0; i < n; ++i) {
            nonzero += want[i] != 0;
            if (got[i] != want[i]) {
                std::cerr << "bending mismatch n=" << n << " chunk=" << i << " gpu=" << got[i] << " cpu=" << want[i] << '\n';
                break;
            }
        }
        destructionRequire(got == want && nonzero > 0, "GPU bending equals CPU reference bit for bit (and is not all zero)", d);
        d.destroyBuffer(bend);
    }
    for (auto h : {b.massAnchor, b.graph, b.level, b.parent, b.load, b.counter}) d.destroyBuffer(h);
}
inline void runDestructionDebris(gfx::Device& d, destruction::GpuDestructionDebris& k, std::uint32_t n, std::uint32_t ticks,
                                 std::uint32_t seed, std::uint32_t boxes) {
    using namespace destruction;
    std::uint32_t s = seed;
    auto next = [&] { s = s * 1664525u + 1013904223u; return s >> 8; };
    std::vector<DebrisState> bodies(n);
    std::vector<DebrisSpin> spins(n);
    for (std::size_t i = 0; i < n; ++i) {
        auto& b = bodies[i];
        b.half = {int(1 + next() % 1500), int(1 + next() % 1500), int(1 + next() % 1500), 0};
        b.pos = {int(next() % 40000) - 20000, int(next() % 20000) - 2000, int(next() % 40000) - 20000,
                 (next() % 9 == 0 ? kDebrisResting : 0) | (next() % 6 == 0 ? kDebrisGhost : 0)};
        b.sub = {int(next() % 256), int(next() % 256), int(next() % 256), int(next() % 50)};
        b.vel = {int(next() % 200000) - 100000, int(next() % 200000) - 100000, int(next() % 200000) - 100000, 0};
        auto& r = spins[i];
        for (int t = 0; t < 4; ++t)
            debrisRotate(r.rot, {int(next() % 4097) - 2048, int(next() % 4097) - 2048, int(next() % 4097) - 2048, 0});
        r.spin = {int(next() % 4097) - 2048, int(next() % 4097) - 2048, int(next() % 4097) - 2048, 0};
        if (next() % 5 == 0) r.spin = {};
    }
    if (n > 3) {  // extremes: full speed, near the +-2^30 limit, already expired
        bodies[0].vel = {kMaxDebrisSpeed, -kMaxDebrisSpeed, kMaxDebrisSpeed, 0};
        bodies[1].pos = {(1 << 30) - 3000, 0, -(1 << 30) + 3000, 0};
        bodies[1].vel = {4000000, 0, -4000000, 0};
        bodies[2].pos[3] = kDebrisExpired;
    }
    std::vector<DebrisStatic> statics(boxes);
    for (auto& b : statics) {
        b.centre = {int(next() % 40000) - 20000, int(next() % 4000), int(next() % 40000) - 20000, 0};
        b.half = {int(256 + next() % 3000), int(256 + next() % 2000), int(256 + next() % 3000), 0};
    }
    DebrisParams p;
    p.motion = {int(65536 * 98 / 10 / 3600), int(next() % 2000) - 1000, int(next() % 256), int(next() % 257)};
    p.limits = {1500, int(30 + next() % 200), int(n), int(boxes)};
    p.shape = {n > 1 ? int(256 + next() % 1500) : 0, 0, 0, 0};  // topple on every run but the single body
    destructionRequire(validDebrisParams(p), "valid debris params", d);
    for (std::size_t i = 0; i < n; ++i)
        destructionRequire(validDebrisState(bodies[i]) && validDebrisSpin(spins[i]), "valid debris state", d);
    auto expected = bodies;
    auto expectedSpins = spins;
    std::size_t touched = 0;
    {  // coverage: the first tick has contacts with bodies and boxes
        auto b0 = bodies;
        auto r0 = spins;
        for (std::size_t i = 0; i < n; ++i) debrisIntegrate(b0[i], r0[i], p);
        for (std::uint32_t i = 0; i < n; ++i) touched += (debrisContact(i, b0, r0, statics, p).push[3] & 1) != 0;
    }
    destructionRequire(n < 64 || touched > 0, "debris run covers contacts", d);
    for (std::uint32_t t = 0; t < ticks; ++t) debrisTickReference(expected, expectedSpins, statics, p);
    if (p.shape[0] && n >= 64 && ticks >= 8) {  // coverage: toppling changed the outcome
        auto b1 = bodies;
        auto r1 = spins;
        auto off = p;
        off.shape = {};
        for (std::uint32_t t = 0; t < ticks; ++t) debrisTickReference(b1, r1, statics, off);
        bool differs = false;
        for (std::size_t i = 0; i < n && !differs; ++i) differs = std::memcmp(&r1[i], &expectedSpins[i], sizeof(DebrisSpin)) != 0;
        destructionRequire(differs, "debris run covers toppling", d);
    }
    d.beginFrame(8, 8);
    const auto buf = destructionBuffer(d, bodies.size() * sizeof(DebrisState), bodies.data());
    const auto spinBuf = destructionBuffer(d, spins.size() * sizeof(DebrisSpin), spins.data());
    std::vector<DebrisContact> scratch(n);
    const auto contactBuf = destructionBuffer(d, scratch.size() * sizeof(DebrisContact), scratch.data());
    gfx::BufferHandle staticBuf{};
    if (boxes) staticBuf = destructionBuffer(d, statics.size() * sizeof(DebrisStatic), statics.data());
    auto bad = p;
    bad.motion[2] = 256;
    destructionRequire(!k.step(d, buf, spinBuf, staticBuf, contactBuf, bad), "reject invalid debris params", d);
    destructionRequire(k.step(d, buf, spinBuf, staticBuf, contactBuf, p, ticks), "encode debris ticks", d);
    d.endFrame();
    destructionRequire(d.waitForSubmittedGpuWork() && d.gpuHealthy(), "GPU completion", d);
    std::vector<DebrisState> got(n);
    std::vector<DebrisSpin> gotSpins(n);
    destructionRequire(d.readBuffer(buf, got.data(), got.size() * sizeof(DebrisState)), "read debris bodies", d);
    destructionRequire(d.readBuffer(spinBuf, gotSpins.data(), gotSpins.size() * sizeof(DebrisSpin)), "read debris spins", d);
    std::size_t resting = 0, expired = 0;
    for (std::size_t i = 0; i < n; ++i) {
        if (std::memcmp(&got[i], &expected[i], sizeof(DebrisState)) != 0 ||
            std::memcmp(&gotSpins[i], &expectedSpins[i], sizeof(DebrisSpin)) != 0) {
            std::cerr << "debris mismatch body=" << i << " gpu pos=" << got[i].pos[0] << "," << got[i].pos[1] << ","
                      << got[i].pos[2] << " flags=" << got[i].pos[3] << " rot.w=" << gotSpins[i].rot[3]
                      << " cpu pos=" << expected[i].pos[0] << "," << expected[i].pos[1] << "," << expected[i].pos[2]
                      << " flags=" << expected[i].pos[3] << " rot.w=" << expectedSpins[i].rot[3] << '\n';
            break;
        }
        resting += (expected[i].pos[3] & kDebrisResting) != 0;
        expired += (expected[i].pos[3] & kDebrisExpired) != 0;
    }
    destructionRequire(std::memcmp(got.data(), expected.data(), got.size() * sizeof(DebrisState)) == 0 &&
                           std::memcmp(gotSpins.data(), expectedSpins.data(), gotSpins.size() * sizeof(DebrisSpin)) == 0,
                       "GPU debris tick (rotation, contacts) equals CPU reference bit for bit", d);
    destructionRequire(n < 64 || (resting > 0 && expired > 0), "debris run covers resting and expired bodies", d);
    d.destroyBuffer(buf);
    d.destroyBuffer(spinBuf);
    d.destroyBuffer(contactBuf);
    if (boxes) d.destroyBuffer(staticBuf);
}
inline void runDestructionSplit(gfx::Device& d, destruction::GpuDestructionSplit& k, std::uint32_t grid,
                                std::uint32_t sites, std::array<std::int32_t, 3> weight, std::uint64_t key, bool duplicates) {
    using namespace destruction;
    SplitInput in;
    in.grid = grid;
    in.weight = weight;
    in.sites = splitSites(key, grid, sites);
    if (duplicates) in.sites[1] = in.sites[0];  // ties: the lower index wins on both sides
    destructionRequire(validSplitInput(in), "valid split input", d);
    const auto expected = splitReference(in);
    std::vector<std::uint32_t> cells(std::size_t(sites) * kSplitCellWords, 0);
    for (std::uint32_t s = 0; s < sites; ++s)
        for (int a = 1; a <= 3; ++a) cells[s * kSplitCellWords + a] = 0xffffffffu;
    const std::vector<std::uint32_t> contacts(std::size_t(sites) * sites, 0);
    const std::uint32_t n = grid * grid * grid;
    d.beginFrame(8, 8);
    GpuSplitBuffers b{destructionBuffer(d, in.sites.size() * 16, in.sites.data()), destructionBuffer(d, std::size_t(n) * 4),
                      destructionBuffer(d, cells.size() * 4, cells.data()), destructionBuffer(d, contacts.size() * 4, contacts.data())};
    auto aliased = b;
    aliased.cells = b.labels;
    destructionRequire(!k.split(d, aliased, in), "reject aliased split buffers", d);
    destructionRequire(k.split(d, b, in), "encode split", d);
    d.endFrame();
    destructionRequire(d.waitForSubmittedGpuWork() && d.gpuHealthy(), "GPU completion", d);
    std::vector<std::uint32_t> labels(n), gotCells(cells.size()), gotContacts(contacts.size());
    destructionRequire(d.readBuffer(b.labels, labels.data(), labels.size() * 4) &&
                           d.readBuffer(b.cells, gotCells.data(), gotCells.size() * 4) &&
                           d.readBuffer(b.contacts, gotContacts.data(), gotContacts.size() * 4),
                       "read split results", d);
    if (labels != expected.labels || gotCells != expected.cells || gotContacts != expected.contacts)
        std::cerr << "split mismatch grid=" << grid << " sites=" << sites << " labels=" << (labels == expected.labels)
                  << " cells=" << (gotCells == expected.cells) << " contacts=" << (gotContacts == expected.contacts) << '\n';
    destructionRequire(labels == expected.labels && gotCells == expected.cells && gotContacts == expected.contacts,
                       "GPU runtime split equals CPU reference bit for bit", d);
    for (auto h : {b.sites, b.labels, b.cells, b.contacts}) d.destroyBuffer(h);
}
inline void runDestruction(gfx::Device& d) {
    destruction::GpuDestructionLoad k;
    if (!destruction::GpuDestructionLoad::supported(d)) {
        std::cout << "SHATTER GPU destruction load SKIP (unsupported)\n";
        return;
    }
    destructionRequire(k.initialize(d), "compile destruction kernels", d);
    runDestructionArea(d, k, 1, 1, 3);
    runDestructionArea(d, k, 300, 0, 5);
    runDestructionArea(d, k, 4096, 64, 7);
    runDestructionArea(d, k, 10000, 17, 11);
    runDestructionLoad(d, k, destructionGraph(1, 0, 1, 1), true);
    runDestructionLoad(d, k, destructionGraph(64, 2, 1, 3), false);
    runDestructionLoad(d, k, destructionGraph(1000, 3, 4, 5), true);
    runDestructionLoad(d, k, destructionGraph(4096, 3, 16, 9), true);
    runDestructionLoad(d, k, destructionGraph(500, 1, 0, 13), true);  // anchors only from the random 1/97 draw
    runDestructionLoad(d, k, destructionGraph(64, 2, 1, 3), false, true);  // shared load: every support takes its share
    runDestructionLoad(d, k, destructionGraph(1000, 3, 4, 5), true, true);
    runDestructionLoad(d, k, destructionGraph(4096, 3, 16, 9), true, true);
    for (const auto& [n, seed] : {std::pair{64u, 21u}, std::pair{1000u, 23u}, std::pair{4096u, 29u}}) {
        auto g = destructionGraph(n, 3, 4, seed);
        std::uint32_t s = seed;
        for (std::uint32_t i = 0; i < n; ++i) {
            s = s * 1664525u + 1013904223u;
            g.height.push_back((1u << 30) + (s >> 24) % 9u * 256u);  // nine storeys: ties within a storey
            // a box per chunk on a coarse grid: bottom = its storey, plan cell from the index, 0.5..4 m wide
            const std::int32_t y0 = std::int32_t(g.height.back() - (1u << 30)), cx = std::int32_t(i % 16) * 512 - 4096,
                               cz = std::int32_t((i / 16) % 16) * 512 - 4096, w = 128 + std::int32_t((s >> 12) % 896);
            g.box.push_back({cx - w / 2, y0, cz - w / 3, cx + w / 2, y0 + 200 + std::int32_t((s >> 4) % 300), cz + w});
        }
        runDestructionLoad(d, k, g, true, true);
    }
    k.shutdown(d);
    destruction::GpuDestructionDebris debris;
    if (!destruction::GpuDestructionDebris::supported(d)) {
        std::cout << "SHATTER GPU debris SKIP (unsupported)\n";
        return;
    }
    destructionRequire(debris.initialize(d), "compile debris kernel", d);
    runDestructionDebris(d, debris, 1, 1, 17, 0);
    runDestructionDebris(d, debris, 100, 60, 19, 0);
    runDestructionDebris(d, debris, 600, 120, 23, 64);
    runDestructionDebris(d, debris, 64, 240, 29, 300);
    debris.shutdown(d);
    destruction::GpuDestructionSplit split;
    if (!destruction::GpuDestructionSplit::supported(d)) {
        std::cout << "SHATTER GPU split SKIP (unsupported)\n";
        return;
    }
    destructionRequire(split.initialize(d), "compile split kernels", d);
    runDestructionSplit(d, split, 2, 2, {256, 256, 256}, 1, false);
    runDestructionSplit(d, split, 12, 8, {256, 64, 128}, 99, false);
    runDestructionSplit(d, split, 32, 32, {1, 256, 7}, 12345, false);
    runDestructionSplit(d, split, 16, 5, {256, 256, 256}, 7, true);
    split.shutdown(d);
    std::cout << "SHATTER GPU destruction twins parity PASS (area damage, load paths, debris tick with rotation, contacts and toppling, runtime split: bit-exact)\n";
}
}  // namespace aiverse::computegpu::test
