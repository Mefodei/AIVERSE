// Standalone macOS measurement of the production ECS ecology adapter.
// One workload per process so the peak RSS includes only that fixture.
#include "aiverselib/world/EvolvePlanetForestEcology.h"
#include <chrono>
#include <ctime>
#ifndef __APPLE__
#error This benchmark uses Darwin peak RSS units.
#endif
#include <cstdio>
#include <sys/resource.h>

using namespace aiverse;
using namespace aiverse::terraweave;

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const std::string mode(argv[1]);
    if (mode != "grass" && mode != "forest" && mode != "flat") return 2;
    const bool grass = mode == "grass";
    const bool flat = mode == "flat";
    game::Surface surface;
    game::BodyDef body;
    body.id = "terra";
    body.radius = 1024_fx;
    body.faceSize = 64;
    if (!flat) {
        surface.bodies.push_back(body);
        surface.build();
    }

    ForestEcologySettings cfg;
    ForestEcologySpecies species;
    species.speciesId = 1;
    species.matureTicks = 240;
    species.lifespanTicks = grass ? 4800 : 48000;
    species.seedIntervalTicks = 160;
    species.seedSpreadCm = grass ? 320 : 1200;
    species.inheritancePermille = 800;
    species.variationPermille = 100;
    const std::vector<ForestEcologySpecies> policies{species};
    World world;
    world.setResource<evolve::PlanetRootDeliveryResource>();
    world.setResource<TerraWeaveAuthorityResource>();
    auto& roots = world.resource<TerraWeaveAuthorityResource>()->rooted;
    // Leave room for one complete pass of bounded seed attempts.
    const size_t capacity = flat ? cfg.maxTrackedPlants : evolve::kMaxPlanetRootBindings;
    const auto slices = capacity / cfg.maxPlantsPerStep;
    const auto initial = capacity - slices * cfg.maxRecruitsPerStep;
    std::vector<evolve::PlanetRootBinding> bindings;
    for (size_t i = 0; i < initial; ++i) {
        AnchoredPlant p;
        p.anchor.plantKey = i + 1;
        p.anchor.speciesId = 1;
        p.anchor.roots = defaultRootProfile(grass ? PlantHabit::Grass : PlantHabit::Tree);
        p.environment.ageTicks = species.matureTicks;
        p.environment.matureTicks = species.matureTicks;
        p.environment.lifespanTicks = species.lifespanTicks;
        if (flat) {
            p.anchor.xCm = int64_t(i % 256) * 3000;
            p.anchor.zCm = int64_t(i / 256) * 3000;
            roots.push_back(p);
            continue;
        }
        roots.push_back(p);
        const auto cell = surface.gridCell(0, 0, int(i % 64), int(i / 64));
        bindings.push_back({{1, i + 1}, "terra", surface.cellCenter(cell)});
    }
    ForestEcologyResource planar;
    const ForestEcologySoilSampler soil = [](int64_t, int64_t) { return 0; };
    if (flat) {
        advanceForestEcology(planar, roots, 0, policies, soil, {}, cfg);
    } else {
        if (!evolve::setPlanetRootBindings(world, surface, bindings)) return 3;
        if (!evolve::advancePlanetForestEcology(world, surface, 0, policies, cfg)) return 4;
    }
    using Clock = std::chrono::steady_clock;
    std::vector<double> samples;
    size_t births = 0;
    const auto cpuStart = std::clock();
    for (size_t i = 1; i <= 2 * slices; ++i) {
        const auto tick = uint32_t(i * cfg.intervalTicks);
        const auto start = Clock::now();
        if (flat) {
            const auto result = advanceForestEcology(planar, roots, tick, policies, soil, {}, cfg);
            if (result.processed != cfg.maxPlantsPerStep) return 5;
            births += result.born.size();
        } else {
            const auto result = evolve::advancePlanetForestEcology(world, surface, tick, policies, cfg);
            if (!result || result->ecology.processed != cfg.maxPlantsPerStep) return 5;
            births += result->born.size();
        }
        samples.push_back(std::chrono::duration<double, std::milli>(Clock::now() - start).count());
    }
    const auto cpuEnd = std::clock();
    if (cpuStart == std::clock_t(-1) || cpuEnd == std::clock_t(-1)) return 8;
    const auto& history = flat ? planar.plants : world.resourceConst<ForestEcologyResource>()->plants;
    const auto descendants = std::count_if(history.begin(), history.end(), [](const auto& p) {
        return p.lineage.generation > 0 && p.lineage.parentKey != 0;
    });
    if (!births || size_t(descendants) != births || history.size() != initial + births) return 6;
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage)) return 7;
    std::sort(samples.begin(), samples.end());
    const auto n = samples.size();
    std::printf("%s initial=%zu final=%zu descendants=%zu samples=%zu slice=%u "
                "median_ms=%.3f p95_ms=%.3f max_ms=%.3f mean_cpu_ms=%.3f peak_rss_bytes=%ld\n",
                mode.c_str(), initial, history.size(), births, n, cfg.maxPlantsPerStep,
                (samples[n / 2 - 1] + samples[n / 2]) / 2, samples[(95 * n + 99) / 100 - 1],
                samples.back(), 1000.0 * (cpuEnd - cpuStart) / CLOCKS_PER_SEC / n, usage.ru_maxrss);
}
