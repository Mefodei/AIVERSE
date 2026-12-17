// Asynchronous GPU twin in the browser (docs/webgpu.md, W6d): the game's ORCA avoidance with rules
// movement.avoidanceTiming "pipelined" on WebGPU without ASYNCIFY, as in the web game. 96 walkers cross a field of
// posts. A CPU-only pipelined run (the reference) and the same match on the GPU advance one tick per browser
// frame on the page's own WebGPU device: after each tick the batch is submitted into the frame
// (GameCore::submitAsyncCompute) and its velocities come back through readBufferAsync before the next tick.
// ?every=N runs a tick every N frames (default 3: a 20 Hz game at 60 fps); ?gaps=1 skips the submission on every
// fifth tick (those batches are solved on the CPU). A batch whose readback is still in flight at the next tick is
// solved on the CPU too: the share applied from the GPU depends on the GPU's speed.
// Every tick's checksum (deterministic build) or the walkers' positions (float build) must match the reference.
// Logs "[orca-web] ..." and publishes Module.aiverseOrcaWeb = {ok, ticks, batches, submitted, gpu, cpu, firstDiff}.
// Run: node tools/webgpu/record_misses.mjs --dir $WEB --corpus $C --page webgpu-orca.html --play 1
//      --until 'orca-web\] (OK|FAIL)' --show 'orca-web'
#include "engine/platform/Platform.h"
#include "engine/gfx/Gfx.h"
#include "engine/compute/ComputePolicy.h"
#include "engine/compute/ComputeProfile.h"
#include "engine/game/GameCore.h"
#include "engine/nav/GpuOrca.h"
#include "engine/sim/Simulation.h"
#include "tests/compute/GameOrcaGpuCheck.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>
#include <emscripten.h>

using namespace aiverse;

namespace {
std::string query(const char* key) {
    char out[64] = {};
    EM_ASM({ var v = new URLSearchParams(location.search).get(UTF8ToString($0)) || ""; stringToUTF8(v, $1, $2); }, key, out,
           int(sizeof out));
    return out;
}

int kPerSide = 48;   // ?per=N walkers per side
constexpr uint32_t kTicks = 240;

struct App {
    compute_check::PipeResult reference;
    std::unique_ptr<Simulation> sim, ref;
    compute::ComputeProfiler profiler;
    compute::ComputePolicy policy;
    std::vector<uint64_t> checksums;
    std::vector<std::vector<double>> positions;
    bool gaps = false, started = false, done = false;
    uint32_t tick = 0, every = 3;
    uint64_t frames = 0;
} g;

game::GameCore& core() { return g.sim->module().as<game::GameCore>(); }

std::unique_ptr<Simulation> makeCrowd(compute::ComputeProfiler* profiler, compute::ComputePolicy* policy) {
    SimConfig cfg;
    cfg.seed = 7;
    const std::string rules = std::string("{\"movement\": {\"avoidanceTiming\": \"pipelined\"},") + (compute_check::kCrowdRules + 1);
    auto sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
    sim->setup(Json::parse(rules), Json::parse(compute_check::crowdMap(kPerSide)));
    sim->module().as<game::GameCore>().setCompute({profiler, policy}, nullptr);
    for (uint8_t p = 1; p <= 2; ++p) {
        Command c;
        c.player = p;
        c.type = game::kCmdMove;
        sim->world().each<game::Unit, Owner>([&](Entity e, game::Unit&, Owner& o) { if (o.player == p) c.units.push_back(e); });
        c.point = {Real::fromInt(p == 1 ? 44 : 4), Real{}, Real::fromInt(10)};
        sim->submit(c);
    }
    return sim;
}

void record(Simulation& sim, uint32_t tick, std::vector<uint64_t>& sums, std::vector<std::vector<double>>& pos) {
    sums.push_back(sim.checksum());
    if (tick >= compute_check::kFloatTicks) return;
    auto& row = pos.emplace_back();
    sim.world().each<game::Unit, Transform>([&](Entity, game::Unit&, Transform& x) {
        row.push_back(x.pos.x.toDouble());
        row.push_back(x.pos.z.toDouble());
    });
}

void start(gfx::Device& d) {
    g.started = true;
    if (!nav::GpuOrca::residentSupported(d)) {
        std::printf("[orca-web] FAIL no resident GPU ORCA on this device (%s)\n", d.lastError().c_str());
        g.done = true;
        return;
    }
    // the CPU reference advances one tick per tick of the GPU run (a long first frame loses the device)
    g.ref = makeCrowd(nullptr, nullptr);
    g.sim = makeCrowd(query("profile") == "1" ? &g.profiler : nullptr, &g.policy);
    core().setAsyncCompute(&d);
    g.policy.setMode(compute::computeTwinIndex("nav.orca"), compute::ComputeMode::Gpu);
}

void finish() {
    g.done = true;
    int diff = -1;
    double worst = 0;
    if constexpr (kDeterministicSimulation) {
        for (size_t i = 0; i < g.reference.run.checksums.size() && diff < 0; ++i)
            if (i >= g.checksums.size() || g.checksums[i] != g.reference.run.checksums[i]) diff = int(i);
    } else {
        for (size_t i = 0; i < g.reference.run.positions.size(); ++i)
            for (size_t k = 0; k < g.reference.run.positions[i].size() && k < g.positions[i].size(); ++k) {
                const double e = std::abs(g.positions[i][k] - g.reference.run.positions[i][k]);
                worst = std::max(worst, e);
                if (e > compute_check::kFloatTolerance && diff < 0) diff = int(i);
            }
    }
    const auto st = core().asyncComputeStats();
    const bool ok = diff < 0 && st.gpuApplied > 0 && (!g.gaps || st.cpuSolved > 0);
    std::printf("[orca-web] %s pipelined ORCA on WebGPU: %u ticks, %llu batches, %llu submitted, %llu applied from the GPU, "
                "%llu solved on the CPU, first difference %d%s, %s\n",
                ok ? "OK" : "FAIL", g.tick, (unsigned long long)st.batches, (unsigned long long)st.submitted,
                (unsigned long long)st.gpuApplied, (unsigned long long)st.cpuSolved, diff, g.gaps ? " (gaps)" : "",
                kDeterministicSimulation ? "checksums" : "float tolerance");
    char json[256];
    std::snprintf(json, sizeof json, "{\"ok\":%s,\"ticks\":%u,\"batches\":%llu,\"submitted\":%llu,\"gpu\":%llu,\"cpu\":%llu,\"firstDiff\":%d,\"maxError\":%g}",
                  ok ? "true" : "false", g.tick, (unsigned long long)st.batches, (unsigned long long)st.submitted,
                  (unsigned long long)st.gpuApplied, (unsigned long long)st.cpuSolved, diff, worst);
    EM_ASM({ Module.aiverseOrcaWeb = JSON.parse(UTF8ToString($0)); }, json);
    core().setAsyncCompute(nullptr);
    core().setCompute({}, nullptr);
}

void frame(gfx::Device& d) {
    if (!g.started) start(d);
    if (!g.done && g.sim && g.frames++ % g.every == 0) {
        g.ref->step();
        record(*g.ref, g.tick, g.reference.run.checksums, g.reference.run.positions);
        g.sim->step();
        record(*g.sim, g.tick, g.checksums, g.positions);
        if (!(g.gaps && g.tick % 5 == 3)) core().submitAsyncCompute(d);   // as GameClient::computeFrame does
        if (g.tick % 20 == 0) {
            const auto st = core().asyncComputeStats();
            std::printf("[orca-web] tick %u: %llu submitted, %llu from the GPU, %llu on the CPU\n", g.tick,
                        (unsigned long long)st.submitted, (unsigned long long)st.gpuApplied, (unsigned long long)st.cpuSolved);
        }
        if (++g.tick == kTicks) finish();
    }
    gfx::PassDesc screen;
    const float t = float(g.tick) / float(kTicks);
    screen.clearColor[0] = .05f; screen.clearColor[1] = .1f + .4f * t; screen.clearColor[2] = .1f;
    d.beginPass(screen);
    d.endPass();
}
} // namespace

int aiverseMain(int, char**) {
    g.gaps = query("gaps") == "1";
    if (const std::string n = query("per"); !n.empty()) kPerSide = std::max(1, std::atoi(n.c_str()));
    if (const std::string e = query("every"); !e.empty()) g.every = uint32_t(std::max(1, std::atoi(e.c_str())));
    platform::AppConfig c;
    c.title = "AIVERSE pipelined ORCA on WebGPU";
    c.width = 320; c.height = 200;
    platform::AppCallbacks cb;
    cb.frame = [](gfx::Device& d, double) { frame(d); };
    return platform::run(c, cb);
}
