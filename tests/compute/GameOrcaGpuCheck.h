// Game-level check of the runtime CPU/GPU switch for ORCA ("nav.orca"): a crowd of walkers crossing through a field
// of static colliders is played three times, on the CPU, on the GPU twin and with the path flipped every few ticks,
// and every per-tick checksum must match (the twin is bit-exact, so the choice never reaches simulation state).
// Float numeric mode (docs/numeric-mode.md): the twin runs on Q16 integers while the CPU runs on doubles, so the
// paths agree within a stated tolerance instead: every walker within kFloatTolerance of its CPU-run position over
// the first kFloatTicks ticks (a crowd is chaotic, later ticks diverge by design).
// Shared by the Vulkan / GLES / Metal runners; returns a process exit code (77 = the device cannot run the twin).
#pragma once
#include "engine/compute/ComputePolicy.h"
#include "engine/compute/ComputeReport.h"
#include "engine/game/GameCore.h"
#include "engine/nav/GpuOrca.h"
#include "engine/sim/Simulation.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::compute_check {

inline const char* kCrowdRules = R"J({
  "victory": "noUnits",
  "types": {
    "walker": {"health": {"max": 50}, "move": {"speed": 3, "radius": 0.35}, "sight": 4},
    "post":   {"health": {"max": 1000}, "invulnerable": true, "move": {"speed": 0, "radius": 0.45, "mass": 10000}, "collider": true}
  }
})J";

inline std::string crowdMap(int perSide) {
    const int w = 48, h = 32;
    std::string rows, ents;
    for (int y = 0; y < h; ++y) rows += std::string(y ? "," : "") + "\"" + std::string(size_t(w), '.') + "\"";
    auto add = [&](const char* type, int owner, double x, double y) {
        ents += std::string(ents.empty() ? "" : ",") + "{\"type\":\"" + type + "\",\"owner\":" + std::to_string(owner) +
                ",\"pos\":[" + std::to_string(x) + "," + std::to_string(y) + "]}";
    };
    for (int i = 0; i < perSide; ++i) {
        add("walker", 1, 3.5 + (i % 6) * 0.9, 4.5 + (i / 6) * 0.9);
        add("walker", 2, 44.5 - (i % 6) * 0.9, 4.5 + (i / 6) * 0.9);
    }
    for (int i = 0; i < 24; ++i) add("post", 0, 18.5 + (i % 6) * 2.0, 6.5 + (i / 6) * 4.0);
    return "{\"size\":[" + std::to_string(w) + "," + std::to_string(h) + "],\"players\":[{\"name\":\"A\",\"team\":1},{\"name\":\"B\",\"team\":2}]," +
           "\"terrain\":{\"rows\":[" + rows + "]},\"entities\":[" + ents + "]}";
}

enum class Run { Cpu, Gpu, Flip };

inline constexpr uint32_t kFloatTicks = 24;
inline constexpr double kFloatTolerance = 5e-2;   // world units (measured on llvmpipe: 0.0105)

struct RunResult {
    std::vector<uint64_t> checksums;
    std::vector<std::vector<double>> positions;   // first kFloatTicks ticks: x, z of every unit in entity order
    uint64_t gpuCalls = 0, cpuCalls = 0;
};

inline RunResult playCrowd(gfx::Device* device, Run mode, int perSide, uint32_t ticks) {
    RunResult r;
    SimConfig cfg;
    cfg.seed = 7;
    auto sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
    sim->setup(Json::parse(kCrowdRules), Json::parse(crowdMap(perSide)));
    auto& core = sim->module().as<game::GameCore>();
    compute::ComputeProfiler profiler;
    compute::ComputePolicy policy;
    profiler.setMonitoring(true);
    const int twin = compute::computeTwinIndex("nav.orca");
    core.setCompute({&profiler, &policy}, mode == Run::Cpu ? nullptr : device);   // CPU run: profiled, no device
    if (mode != Run::Cpu) policy.setMode(twin, compute::ComputeMode::Gpu);
    // every walker of each side marches to the other side, through the posts and the opposite crowd
    for (uint8_t p = 1; p <= 2; ++p) {
        Command c;
        c.player = p;
        c.type = game::kCmdMove;
        sim->world().each<game::Unit, Owner>([&](Entity e, game::Unit&, Owner& o) { if (o.player == p) c.units.push_back(e); });
        c.point = {Real::fromInt(p == 1 ? 44 : 4), Real{}, Real::fromInt(10)};
        sim->submit(c);
    }
    for (uint32_t t = 0; t < ticks; ++t) {
        if (mode == Run::Flip) policy.setMode(twin, (t / 7) % 2 ? compute::ComputeMode::Cpu : compute::ComputeMode::Gpu);
        sim->step();
        profiler.endFrame(t, 0.0, 0.0);
        const auto& s = profiler.lastFrame().twins[size_t(twin)];
        r.gpuCalls += s.gpuCalls;
        r.cpuCalls += s.cpuCalls;
        r.checksums.push_back(sim->checksum());
        if (t < kFloatTicks) {
            auto& row = r.positions.emplace_back();
            sim->world().each<game::Unit, Transform>([&](Entity, game::Unit&, Transform& x) {
                row.push_back(x.pos.x.toDouble());
                row.push_back(x.pos.z.toDouble());
            });
        }
    }
    core.setCompute({}, nullptr);
    return r;
}

// The host path: a ComputeRuntime owns the compute device (from `factory`), starts in Auto, and the Studio action
// "mode nav.orca gpu" arrives halfway. Checksums must still match `reference`; the report must show the switch.
inline bool runtimeRun(const compute::ComputeRuntime::DeviceFactory& factory, int perSide, uint32_t ticks,
                       const std::vector<uint64_t>& reference) {
    SimConfig cfg;
    cfg.seed = 7;
    auto sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
    sim->setup(Json::parse(kCrowdRules), Json::parse(crowdMap(perSide)));
    auto& core = sim->module().as<game::GameCore>();
    compute::ComputeRuntime rt(factory, compute::ComputeMode::Auto);
    core.setCompute(rt.context(), rt.device());
    for (uint8_t p = 1; p <= 2; ++p) {
        Command c;
        c.player = p;
        c.type = game::kCmdMove;
        sim->world().each<game::Unit, Owner>([&](Entity e, game::Unit&, Owner& o) { if (o.player == p) c.units.push_back(e); });
        c.point = {Real::fromInt(p == 1 ? 44 : 4), Real{}, Real::fromInt(10)};
        sim->submit(c);
    }
    bool ok = rt.device() != nullptr;
    if (!ok) std::printf("FAIL runtime has no compute device\n");
    for (uint32_t t = 0; t < ticks && ok; ++t) {
        if (t == ticks / 2) compute::applyComputeAction(rt, "mode", "nav.orca", "gpu", 0);
        if (t == ticks / 2 + 10) compute::applyComputeAction(rt, "capture", "", "", 30);
        const auto t0 = std::chrono::steady_clock::now();
        sim->step();
        rt.frame(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(), 0.0);
        if (kDeterministicSimulation && sim->checksum() != reference[t]) { std::printf("FAIL runtime run checksum differs at tick %u\n", t); ok = false; }
    }
    core.setCompute({}, nullptr);
    const Json report = compute::computeReportJson(&rt);
    const int orca = compute::computeTwinIndex("nav.orca");
    const Json& row = report["twins"][size_t(orca)];
    const Json& cap = row["captured"];
    bool switched = false;
    for (const auto& e : report["switches"].items())
        switched = switched || (e.getStr("twin") == "nav.orca" && e.getStr("to") == "gpu" && e.getStr("reason") == "mode");
    const bool reportOk = report["available"].boolean() && row.getStr("id") == "nav.orca" && row["live"].boolean() &&
                          row.getStr("path") == "gpu" && row.getStr("mode") == "gpu" && row["gpuAvailable"].boolean() &&
                          switched && report["capture"]["frames"].toDouble() == 30 && cap["gpuCalls"].toDouble() == 30 &&
                          report["history"].size() == compute::ComputeRuntime::kHistory && row["avgGpuMs"].toDouble() > 0 &&
                          cap["gpuHostMs"].toDouble() > 0;
    std::printf("runtime run: device %s, %zu switch(es), nav.orca path %s, captured %g GPU calls (%g ms GPU host)\n",
                report["device"].isString() ? report.getStr("device").c_str() : "none", report["switches"].size(),
                row.getStr("path").c_str(), cap["gpuCalls"].toDouble(), cap["gpuHostMs"].toDouble());
    if (!reportOk) std::printf("FAIL compute report: %s\n", row.dump().c_str());
    if (const char* out = std::getenv("AIVERSE_COMPUTE_REPORT_OUT")) {   // evidence: the report as Studio receives it
        Json evidence = report;
        evidence.set("epoch", Json::string("1"));
        evidence.set("controllable", Json::fromBool(true));
        std::ofstream(out, std::ios::binary) << evidence.dump() << '\n';
    }
    return ok && reportOk;
}

// Pipelined avoidance (rules movement.avoidanceTiming "pipelined", docs/webgpu.md W6d): each tick's ORCA batch is applied on
// the next tick, solved in between as an asynchronous twin on a device whose frames the host opens (as the web game
// does on WebGPU). Runs: CPU only; asynchronous with a frame after every tick; with frames missing on some ticks (those
// batches are solved on the CPU); and asynchronous with a save and load halfway. All must match the CPU run (checksums
// in the deterministic mode, positions within kFloatTolerance in the float mode).
enum class PipeRun { Cpu, Async, Gaps, Reload };
struct PipeResult { RunResult run; game::GameCore::AsyncComputeStats stats; bool reloaded = false; };

inline PipeResult playPipelined(gfx::Device* device, PipeRun mode, int perSide, uint32_t ticks) {
    PipeResult r;
    SimConfig cfg;
    cfg.seed = 7;
    const std::string rules = std::string("{\"movement\": {\"avoidanceTiming\": \"pipelined\"},") + (kCrowdRules + 1);
    auto sim = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
    sim->setup(Json::parse(rules), Json::parse(crowdMap(perSide)));
    compute::ComputeProfiler profiler;
    compute::ComputePolicy policy;
    const int twin = compute::computeTwinIndex("nav.orca");
    auto attach = [&](game::GameCore& core) {
        core.setCompute({&profiler, &policy}, nullptr);
        if (mode != PipeRun::Cpu) { core.setAsyncCompute(device); policy.setMode(twin, compute::ComputeMode::Gpu); }
    };
    attach(sim->module().as<game::GameCore>());
    for (uint8_t p = 1; p <= 2; ++p) {
        Command c;
        c.player = p;
        c.type = game::kCmdMove;
        sim->world().each<game::Unit, Owner>([&](Entity e, game::Unit&, Owner& o) { if (o.player == p) c.units.push_back(e); });
        c.point = {Real::fromInt(p == 1 ? 44 : 4), Real{}, Real::fromInt(10)};
        sim->submit(c);
    }
    game::GameCore::AsyncComputeStats before{};
    for (uint32_t t = 0; t < ticks; ++t) {
        if (mode == PipeRun::Reload && t == ticks / 2) {   // save with a batch in flight, load into a fresh simulation
            auto& old = sim->module().as<game::GameCore>();
            const std::string bytes = sim->serialize();
            before = old.asyncComputeStats();
            old.setAsyncCompute(nullptr);
            old.setCompute({}, nullptr);
            auto next = std::make_unique<Simulation>(cfg, std::make_unique<game::GameCore>());
            next->setup(Json::parse(rules), Json::parse(crowdMap(perSide)));
            std::string err;
            r.reloaded = !bytes.empty() && next->deserialize(bytes, &err);
            if (!r.reloaded) std::printf("FAIL reload: %s\n", err.c_str());
            sim = std::move(next);
            attach(sim->module().as<game::GameCore>());
        }
        auto& core = sim->module().as<game::GameCore>();
        sim->step();
        r.run.checksums.push_back(sim->checksum());
        if (t < kFloatTicks) {
            auto& row = r.run.positions.emplace_back();
            sim->world().each<game::Unit, Transform>([&](Entity, game::Unit&, Transform& x) {
                row.push_back(x.pos.x.toDouble());
                row.push_back(x.pos.z.toDouble());
            });
        }
        if (mode == PipeRun::Cpu || (mode == PipeRun::Gaps && t % 5 == 3)) continue;   // no host frame before the next tick
        device->beginFrame(8, 8);
        core.submitAsyncCompute(*device);
        device->endFrame();
        device->beginFrame(8, 8);   // results come back at a later beginFrame
        device->endFrame();
        (void)device->waitForSubmittedGpuWork();
        device->beginFrame(8, 8);
        device->endFrame();
    }
    auto& core = sim->module().as<game::GameCore>();
    r.stats = core.asyncComputeStats();
    r.stats.batches += before.batches; r.stats.submitted += before.submitted;
    r.stats.gpuApplied += before.gpuApplied; r.stats.cpuSolved += before.cpuSolved;
    core.setAsyncCompute(nullptr);
    core.setCompute({}, nullptr);
    return r;
}

inline bool runPipelinedCheck(gfx::Device& device, const char* backend, int perSide, uint32_t ticks) {
    if (!nav::GpuOrca::residentSupported(device)) { std::printf("SKIP pipelined: no resident GPU ORCA on %s\n", backend); return true; }
    const PipeResult cpu = playPipelined(nullptr, PipeRun::Cpu, perSide, ticks);
    const PipeResult async = playPipelined(&device, PipeRun::Async, perSide, ticks);
    const PipeResult gaps = playPipelined(&device, PipeRun::Gaps, perSide, ticks);
    const PipeResult reload = playPipelined(&device, PipeRun::Reload, perSide, ticks);
    auto diff = [&](const PipeResult& x) {
        if constexpr (!kDeterministicSimulation) {
            double worst = 0;
            int at = -1;
            for (size_t i = 0; i < cpu.run.positions.size(); ++i) {
                if (i >= x.run.positions.size() || x.run.positions[i].size() != cpu.run.positions[i].size()) return int(i);
                for (size_t k = 0; k < cpu.run.positions[i].size(); ++k) {
                    const double e = std::abs(x.run.positions[i][k] - cpu.run.positions[i][k]);
                    worst = std::max(worst, e);
                    if (e > kFloatTolerance && at < 0) at = int(i);
                }
            }
            std::printf("  float mode: max position error %.3g over %u ticks\n", worst, kFloatTicks);
            return at;
        }
        for (size_t i = 0; i < cpu.run.checksums.size(); ++i)
            if (i >= x.run.checksums.size() || x.run.checksums[i] != cpu.run.checksums[i]) return int(i);
        return -1;
    };
    auto show = [](const char* name, const PipeResult& x) {
        std::printf("pipelined %s: %llu batches, %llu submitted, %llu applied from the GPU, %llu solved on the CPU\n", name,
                    (unsigned long long)x.stats.batches, (unsigned long long)x.stats.submitted,
                    (unsigned long long)x.stats.gpuApplied, (unsigned long long)x.stats.cpuSolved);
    };
    show("cpu", cpu); show("async", async); show("gaps", gaps); show("reload", reload);
    bool ok = true;
    const int da = diff(async), dg = diff(gaps), dr = diff(reload);
    if (da >= 0) { std::printf("FAIL pipelined async run differs from the CPU run at tick %d\n", da); ok = false; }
    if (dg >= 0) { std::printf("FAIL pipelined run with missing frames differs at tick %d\n", dg); ok = false; }
    if (dr >= 0) { std::printf("FAIL pipelined run with save/load differs at tick %d\n", dr); ok = false; }
    if (!cpu.stats.batches || cpu.stats.cpuSolved != cpu.stats.batches - 1 || cpu.stats.gpuApplied) {
        std::printf("FAIL pipelined CPU run: every batch but the last must be solved on the CPU\n"); ok = false; }
    if (!async.stats.gpuApplied || async.stats.cpuSolved) { std::printf("FAIL async run did not apply every batch from the GPU\n"); ok = false; }
    if (!gaps.stats.gpuApplied || !gaps.stats.cpuSolved) { std::printf("FAIL gaps run did not use both paths\n"); ok = false; }
    if (!reload.reloaded || !reload.stats.gpuApplied) { std::printf("FAIL reload run\n"); ok = false; }
    if (ok) std::printf("OK pipelined avoidance on %s: async, gaps and save/load runs match the CPU run (%s)\n", backend,
                        kDeterministicSimulation ? "checksums" : "float tolerance");
    return ok;
}

inline int runGameOrcaGpuCheck(gfx::Device& device, const char* backend, const compute::ComputeRuntime::DeviceFactory& factory = {}) {
    if (!nav::GpuOrca::supported(device)) { std::printf("SKIP %s: no GPU ORCA on this device\n", backend); return 77; }
    const int perSide = 48;
    const uint32_t ticks = 240;
    const RunResult cpu = playCrowd(nullptr, Run::Cpu, perSide, ticks);
    const RunResult gpu = playCrowd(&device, Run::Gpu, perSide, ticks);
    const RunResult flip = playCrowd(&device, Run::Flip, perSide, ticks);
    auto firstDiff = [&](const RunResult& x) {
        if constexpr (!kDeterministicSimulation) {   // float: positions within the stated tolerance
            double worst = 0;
            int at = -1;
            for (size_t i = 0; i < cpu.positions.size(); ++i) {
                if (i >= x.positions.size() || x.positions[i].size() != cpu.positions[i].size()) return int(i);
                for (size_t k = 0; k < cpu.positions[i].size(); ++k) {
                    const double e = std::abs(x.positions[i][k] - cpu.positions[i][k]);
                    if (e > worst) worst = e;
                    if (e > kFloatTolerance && at < 0) at = int(i);
                }
            }
            std::printf("float mode: max position error %.3g over %u ticks (tolerance %g)\n", worst, kFloatTicks, kFloatTolerance);
            return at;
        }
        for (size_t i = 0; i < cpu.checksums.size(); ++i)
            if (i >= x.checksums.size() || x.checksums[i] != cpu.checksums[i]) return int(i);
        return -1;
    };
    const int dg = firstDiff(gpu), df = firstDiff(flip);
    std::printf("game ORCA on %s: %u ticks, %d walkers, cpu run %llu cpu solves; gpu run %llu gpu / %llu cpu batches; flip run %llu gpu / %llu cpu\n",
                backend, ticks, 2 * perSide, (unsigned long long)cpu.cpuCalls, (unsigned long long)gpu.gpuCalls,
                (unsigned long long)gpu.cpuCalls, (unsigned long long)flip.gpuCalls, (unsigned long long)flip.cpuCalls);
    bool ok = true;
    if (dg >= 0) { std::printf("FAIL gpu run checksum differs at tick %d\n", dg); ok = false; }
    if (df >= 0) { std::printf("FAIL flip run checksum differs at tick %d\n", df); ok = false; }
    if (!gpu.gpuCalls || gpu.cpuCalls) { std::printf("FAIL gpu run did not solve on the GPU every tick\n"); ok = false; }
    if (!flip.gpuCalls || !flip.cpuCalls) { std::printf("FAIL flip run did not use both paths\n"); ok = false; }
    if (!cpu.cpuCalls) { std::printf("FAIL no ORCA solves in the scene\n"); ok = false; }
    if (factory && !runtimeRun(factory, perSide, ticks, cpu.checksums)) ok = false;
    if (!runPipelinedCheck(device, backend, perSide, ticks)) ok = false;
    if (ok && !kDeterministicSimulation) std::printf("OK CPU, GPU and alternating paths agree within %g over %u ticks\n", kFloatTolerance, kFloatTicks);
    else if (ok) std::printf("OK checksums identical on CPU, GPU and alternating paths (final %016llx)\n", (unsigned long long)cpu.checksums.back());
    return ok ? 0 : 1;
}

}  // namespace aiverse::compute_check
