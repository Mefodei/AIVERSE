// CTest compute_policy: automatic CPU/GPU selection by device load, switch safety and hysteresis (no GPU needed).
#include "engine/compute/ComputePolicy.h"
#include "engine/compute/ComputeRuntime.h"
#include <cstdio>

using namespace aiverse::compute;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

// Runs `frames` policy frames under `load` with the profiler monitoring (no calls recorded: costs stay seeded).
static void run(ComputePolicy& policy, ComputeProfiler& prof, const ComputeLoad& load, uint32_t frames) {
    for (uint32_t i = 0; i < frames; ++i) { prof.endFrame(i, load.cpuFrameMs, load.gpuFrameMs); policy.endFrame(prof, load); }
}

int main() {
    const int orca = computeTwinIndex("nav.orca");            // bit-exact
    const int mesh = computeTwinIndex("spatial.mesh_sdf");    // tolerance (caverns.mesh is bit-exact since 4d2c34d1)
    const int watershed = computeTwinIndex("grid.watershed"); // exempt
    ComputeProfiler prof;
    prof.setMonitoring(true);

    // Defaults: CPU until a twin is confirmed on the device; exempt twins can never use the GPU.
    {
        ComputePolicy p;
        CHECK(p.choose(orca) == ComputePath::Cpu);
        p.setMode(orca, ComputeMode::Gpu);
        CHECK(p.choose(orca) == ComputePath::Cpu);             // not available
        p.setGpuAvailable(orca, true);
        CHECK(p.choose(orca) == ComputePath::Gpu);
        p.setMode(orca, ComputeMode::Cpu);
        CHECK(p.choose(orca) == ComputePath::Cpu);
        p.setGpuAvailable(watershed, true);
        CHECK(!p.gpuAvailable(watershed));
        auto log = p.switches();
        CHECK(log.size() == 2 && log[0].reason == SwitchReason::Mode && log[0].to == ComputePath::Gpu);
    }

    // Auto follows load: CPU-bound frame -> GPU, GPU-bound frame -> CPU, with confirmation and dwell.
    {
        ComputePolicy p;
        p.setGpuAvailable(orca, true);
        p.seed(orca, 4096, 4.0, 1.0);                          // 4 ms on CPU, 1 ms on GPU at 4096 agents
        CHECK(p.choose(orca, {4096}) == ComputePath::Cpu);
        const ComputeLoad cpuBound{20.0, 5.0, 16.7, false};
        run(p, prof, cpuBound, ComputePolicy::kConfirmFrames - 1);
        CHECK(p.current(orca) == ComputePath::Cpu);            // not yet confirmed
        run(p, prof, cpuBound, ComputePolicy::kDwellFrames);
        CHECK(p.current(orca) == ComputePath::Gpu);
        CHECK(p.switches().back().reason == SwitchReason::CpuBound);
        CHECK(p.choose(orca, {4096}) == ComputePath::Gpu);     // bit-exact: switches at the next call
        // GPU-bound: the GPU is at 30 ms, CPU has headroom -> back to the CPU after the dwell time.
        const ComputeLoad gpuBound{6.0, 30.0, 16.7, false};
        run(p, prof, gpuBound, ComputePolicy::kConfirmFrames);
        CHECK(p.current(orca) == ComputePath::Gpu);            // dwell not over
        run(p, prof, gpuBound, ComputePolicy::kDwellFrames);
        CHECK(p.current(orca) == ComputePath::Cpu);
        CHECK(p.switches().back().reason == SwitchReason::GpuBound);
        // Balanced and small gain: no flapping.
        const size_t before = p.switches().size();
        run(p, prof, ComputeLoad{8.0, 8.0, 16.7, false}, 500);
        CHECK(p.switches().size() <= before + 1);
    }

    // Tolerance twin: the policy decides, the call site's safe point applies it.
    {
        ComputePolicy p;
        p.setGpuAvailable(mesh, true);
        p.seed(mesh, 1000, 6.0, 1.0);
        CHECK(p.choose(mesh, {1000}) == ComputePath::Cpu);
        run(p, prof, ComputeLoad{20.0, 4.0, 16.7, false}, ComputePolicy::kDwellFrames + ComputePolicy::kConfirmFrames);
        CHECK(p.current(mesh) == ComputePath::Gpu);
        CHECK(p.choose(mesh, {1000}) == ComputePath::Cpu);     // mid-sequence: keep the CPU result stream
        CHECK(p.running(mesh) == ComputePath::Cpu);
        CHECK(p.choose(mesh, {1000, true}) == ComputePath::Gpu);   // safe point
        CHECK(p.choose(mesh, {1000}) == ComputePath::Gpu);
    }

    // Deterministic mode: a non-bit-exact twin never runs on the GPU for simulation state.
    {
        ComputePolicy p;
        p.setDeterministic(true);
        p.setGpuAvailable(mesh, true);
        p.setGpuAvailable(orca, true);
        p.setMode(mesh, ComputeMode::Gpu);
        p.setMode(orca, ComputeMode::Gpu);
        CHECK(p.choose(mesh, {0, true, true}) == ComputePath::Cpu);
        CHECK(p.choose(mesh, {0, true, false}) == ComputePath::Gpu);   // presentation use
        CHECK(p.choose(orca, {0, false, true}) == ComputePath::Gpu);   // bit-exact
    }

    // Gameplay kernels share a policy id between Fixed and FloatReal. Safe points
    // are required in Auto even though direct Fixed fixture comparisons are exact.
    {
        ComputePolicy p;
        constexpr const char* kernels[] = {
            "gameplay.polaris_pairs", "gameplay.resonance_response", "gameplay.resonance_transfer",
            "gameplay.umbra_projection", "gameplay.umbra_support"
        };
        for (auto id : kernels) {
            const int index = computeTwinIndex(id);
            CHECK(index >= 0);
            if (index < 0) continue;
            const auto& row = computeTwins()[size_t(index)];
            CHECK(row.hasGpu() && row.check == TwinCheck::Tolerance && !row.switchableLive());
            p.setGpuAvailable(index, true);
            p.seed(index, 1000, 6.0, 1.0);
            CHECK(p.choose(index, {1000}) == ComputePath::Cpu);
        }
        run(p, prof, ComputeLoad{20.0, 4.0, 16.7, false}, ComputePolicy::kDwellFrames + ComputePolicy::kConfirmFrames);
        for (auto id : kernels) {
            const int index = computeTwinIndex(id);
            if (index < 0) continue;
            CHECK(p.choose(index, {1000, false, true}) == ComputePath::Cpu);
            CHECK(p.choose(index, {1000, true, true}) == ComputePath::Gpu);
            p.setDeterministic(true);
            CHECK(p.choose(index, {1000, true, true}) == ComputePath::Cpu);
            p.setDeterministic(false);
        }
        for (const auto& row : computeTwins()) {
            if (row.area != "gameplay" || row.check != TwinCheck::Exempt) continue;
            const int index = computeTwinIndex(row.id);
            p.setGpuAvailable(index, true);
            CHECK(!p.gpuAvailable(index));
        }
    }

    // Thermal throttling weights GPU cost up.
    {
        ComputePolicy p;
        p.setGpuAvailable(orca, true);
        p.setMode(orca, ComputeMode::Gpu);
        p.setMode(orca, ComputeMode::Auto);
        p.seed(orca, 1000, 1.2, 1.0);
        run(p, prof, ComputeLoad{10.0, 15.9, 16.7, true}, ComputePolicy::kDwellFrames + ComputePolicy::kConfirmFrames);
        CHECK(p.current(orca) == ComputePath::Cpu);
        CHECK(p.switches().back().reason == SwitchReason::Thermal);
    }

    // Unknown cost: a bit-exact twin probes the other path for one frame, then returns.
    {
        ComputePolicy p;
        p.setGpuAvailable(orca, true);
        p.seed(orca, 1000, 2.0, 0.0);                          // GPU cost unknown
        run(p, prof, ComputeLoad{10.0, 5.0, 16.7, false}, ComputePolicy::kProbeFrames);
        CHECK(p.current(orca) == ComputePath::Gpu);
        CHECK(p.switches().back().reason == SwitchReason::Probe);
        run(p, prof, ComputeLoad{10.0, 5.0, 16.7, false}, 1);
        CHECK(p.current(orca) == ComputePath::Cpu);
        CHECK(p.switches().back().reason == SwitchReason::ProbeDone);
    }

    // Costs are learned from the monitoring profiler.
    {
        ComputePolicy p;
        p.setGpuAvailable(orca, true);
        CHECK(p.choose(orca, {500}) == ComputePath::Cpu);
        prof.addCall(orca, ComputePath::Cpu, 2'000'000);       // 2 ms for 500 agents
        prof.endFrame(1, 10, 5);
        p.endFrame(prof, ComputeLoad{10, 5, 16.7, false});
        CHECK(std::abs(p.cpuCostPerElement(orca) - 2.0 / 500) < 1e-9);
        CHECK(prof.lastFrame().twins[size_t(orca)].cpuCalls == 1);
        CHECK(prof.frames().empty());                          // monitoring keeps no capture
    }

    // Host bundle: modes from the setting, no device without a factory, frames advance the policy and profiler.
    {
        CHECK(parseComputeMode("cpu") == ComputeMode::Cpu && parseComputeMode("off") == ComputeMode::Cpu);
        CHECK(parseComputeMode("gpu") == ComputeMode::Gpu && parseComputeMode("bogus") == ComputeMode::Auto);
        ComputeRuntime rt({}, ComputeMode::Gpu);
        CHECK(rt.device() == nullptr && !rt.deviceCreated());
        CHECK(rt.policy().mode(orca) == ComputeMode::Gpu);
        CHECK(rt.context().choose(orca) == ComputePath::Cpu);   // no device: GPU never confirmed
        rt.profiler().addCall(orca, ComputePath::Cpu, 1000000);
        rt.frame(10.0, 4.0);
        CHECK(rt.frames() == 1 && rt.profiler().lastFrame().twins[size_t(orca)].cpuCalls == 1);
        CHECK(rt.profiler().lastFrame().cpuFrameMs == 10.0);
        int made = 0;
        ComputeRuntime failing([&]() -> std::unique_ptr<aiverse::gfx::Device> { ++made; return nullptr; });
        CHECK(failing.device() == nullptr && failing.device() == nullptr && made == 1);   // tried once only
    }

    if (failures) { std::printf("compute_policy: %d failure(s)\n", failures); return 1; }
    std::printf("compute_policy: OK\n");
    return 0;
}
