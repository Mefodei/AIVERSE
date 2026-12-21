// Manual, process-isolated Workshop benchmark. No allocator replacement in the game or ordinary tests.
#include <aiverselib/mechanics/project/ProjectMechanics.h>
#include "engine/sim/Replay.h"
#include "tests/AlwaysCheck.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <new>
#include <set>
#include <vector>

// Count requests on the stepping thread, not retained memory. Aligned new, malloc,
// external allocators and other threads are outside this counter. TSan owns new/delete.
#if defined(__SANITIZE_THREAD__)
#define WORKSHOP_BENCH_TSAN 1
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer)
#define WORKSHOP_BENCH_TSAN 1
#endif
#endif

namespace {
struct Requests {
    uint64_t calls = 0, bytes = 0;
};
thread_local Requests* recording = nullptr;
}

#ifndef WORKSHOP_BENCH_TSAN
void* operator new(std::size_t n) {
    if (void* p = std::malloc(n ? n : 1)) {
        if (recording) {
            ++recording->calls;
            recording->bytes += n;
        }
        return p;
    }
    throw std::bad_alloc();
}
void* operator new[](std::size_t n) { return ::operator new(n); }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
    try { return ::operator new(n); } catch (...) { return nullptr; }
}
void* operator new[](std::size_t n, const std::nothrow_t& tag) noexcept { return ::operator new(n, tag); }
// Keep the malloc/free backend out of callers of the replacement delete.
// Inlining free there makes GCC diagnose ordinary new/delete pairs as mixed.
#if defined(__GNUC__) && !defined(__clang__)
[[gnu::noinline]]
#endif
static void releaseRequest(void* p) noexcept { std::free(p); }
void operator delete(void* p) noexcept { releaseRequest(p); }
void operator delete[](void* p) noexcept { releaseRequest(p); }
void operator delete(void* p, std::size_t) noexcept { releaseRequest(p); }
void operator delete[](void* p, std::size_t) noexcept { releaseRequest(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { releaseRequest(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { releaseRequest(p); }
#endif

namespace {
using namespace aiverse;
namespace project = lib::mechanics::authoring;
constexpr unsigned burst = 40, duration = 160, rounds = 20;
using Clock = std::chrono::steady_clock;

struct Scenario {
    const Replay& replay;
    bool active;
    uint64_t expected = 0;
    std::vector<uint64_t> times, early;
    std::array<Requests, duration> allocations{};
    std::clock_t cpu = 0;
    std::array<size_t, 4> sizes{};

    Scenario(const Replay& rep, bool actions) : replay(rep), active(actions) {
        times.reserve(rounds * duration);
        early.reserve(rounds * burst);
    }

    std::unique_ptr<Simulation> start() const {
        std::vector<game::NativeDefinition> defs{{"project_mechanics", 1, project::createProjectMechanics}};
        auto sim = std::make_unique<Simulation>(SimConfig{replay.seed, replay.tickRate, replay.inputDelay, true},
                                               std::make_unique<game::GameCore>(std::move(defs)));
        sim->setup(Json::parseFile(replay.rulesPath), Json::parseFile(replay.mapPath));
        sim->world().enableCowSnapshots(false);
        AIVERSE_TEST_CHECK(game::mapPlaced(sim->world()).size() == 6);
        AIVERSE_TEST_CHECK(game::scriptCommands(sim->world()).size() == 19);
        if (active) for (const auto& cmd : replay.commands) sim->submit(cmd);
        return sim;
    }

    // Check admission and all checkpoints before measuring. Serialization also stays outside timings.
    void verify() {
        auto sim = start();
        sim->setAccessAudit(true);
        const auto player = sim->playerEntity(1);
        std::set<int64_t> admitted;
        size_t sample = 0;
        for (unsigned t = 0; t < duration; ++t) {
            sim->step();
            AIVERSE_TEST_CHECK(sim->tick() == t + 1 && sim->accessViolations().empty());
            if (active) {
                const auto& cursor = sim->world().get<project::ActionCursor>(player);
                for (const auto& c : replay.commands)
                    if (c.type == game::kCmdScript && c.tick == t && c.player == 1 &&
                        cursor.accepted && cursor.tick == t && cursor.sequence == c.seq)
                        admitted.insert(c.param);
                const auto& [tick, checksum] = replay.checksums[t];
                AIVERSE_TEST_CHECK(tick == t + 1 && sim->checksum() == checksum);
            }
            if (t + 1 == 8 || t + 1 == 13 || t + 1 == 31 || t + 1 == duration) {
                sizes[sample++] = sim->serialize().size();
                AIVERSE_TEST_CHECK(sizes[sample - 1] > 0);
            }
        }
        expected = sim->checksum();
        if (active) AIVERSE_TEST_CHECK(admitted.size() == 19 && expected == replay.finalChecksum);
    }

    void measure() {
        auto sim = start();
        std::array<uint64_t, duration> sample{};
        const auto begin = std::clock();
        for (auto& ns : sample) {
            const auto start = Clock::now();
            sim->step();
            ns = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
        }
        const auto end = std::clock();
        AIVERSE_TEST_CHECK(begin != std::clock_t(-1) && end >= begin);
        cpu += end - begin;
        times.insert(times.end(), sample.begin(), sample.end());
        early.insert(early.end(), sample.begin(), sample.begin() + burst);
        AIVERSE_TEST_CHECK(sim->tick() == duration && sim->checksum() == expected);
    }

    void countRequests() {
        auto sim = start();
        for (auto& tick : allocations) {
            recording = &tick;
            sim->step();
            recording = nullptr;
        }
        AIVERSE_TEST_CHECK(sim->checksum() == expected);
    }

    void distribution(std::vector<uint64_t>& samples, unsigned ticks) const {
        std::sort(samples.begin(), samples.end());
        const auto percentile = [&](size_t p) { return samples[(p * samples.size() + 99) / 100 - 1]; };
        std::cout << " ticks=" << ticks << " samples=" << samples.size()
                  << " wall_ns_p50=" << percentile(50) << " wall_ns_p95=" << percentile(95)
                  << " wall_ns_max=" << samples.back();
#ifndef WORKSHOP_BENCH_TSAN
        uint64_t calls = 0, bytes = 0, peakCalls = 0, peakBytes = 0;
        for (unsigned t = 0; t < ticks; ++t) {
            calls += allocations[t].calls;
            bytes += allocations[t].bytes;
            peakCalls = std::max(peakCalls, allocations[t].calls);
            peakBytes = std::max(peakBytes, allocations[t].bytes);
        }
        std::cout << " new_calls=" << calls << " new_bytes=" << bytes
                  << " max_calls_in_step=" << peakCalls << " max_bytes_in_step=" << peakBytes;
#else
        std::cout << " new_counts=unavailable-tsan";
#endif
        std::cout << '\n';
    }

    void report() {
        const auto label = active ? "cards" : "idle";
        std::cout << label << " process_cpu_us_per_step=" << 1e6 * cpu / CLOCKS_PER_SEC / times.size()
                  << " save_bytes_t8_t13_t31_t160=" << sizes[0] << ',' << sizes[1] << ',' << sizes[2] << ',' << sizes[3] << '\n';
        std::cout << label;
        distribution(early, burst);
        std::cout << label;
        distribution(times, duration);
    }
};
}

#include "mechanics520_scale.h"

int main(int argc, char** argv) {
    AIVERSE_TEST_CHECK(argc == 2);
    Replay rep;
    AIVERSE_TEST_CHECK(rep.load(argv[1]) && rep.playableHere() && rep.module == "game");
    AIVERSE_TEST_CHECK(rep.dataHash == hashGameData(rep.rulesPath, rep.mapPath));
    AIVERSE_TEST_CHECK(rep.seed == 41 && rep.tickRate == 20 && rep.inputDelay == 0);
    AIVERSE_TEST_CHECK(rep.endTick == duration && rep.checksums.size() == duration && rep.commands.size() == 27);
    for (const auto& c : rep.commands) AIVERSE_TEST_CHECK(c.tick < burst);
    Scenario idle(rep, false), cards(rep, true);
    idle.verify();
    cards.verify();
    idle.countRequests();
    cards.countRequests();
    for (unsigned i = 0; i < rounds; ++i) {
        (i % 2 ? cards : idle).measure();
        (i % 2 ? idle : cards).measure();
    }
    std::cout << "Workshop mode=" << numericModeName(kNumericMode)
              << " placed=6 hz=20 rounds=" << rounds << " cards=19 commands=27 verified=160\n";
    idle.report();
    cards.report();
    workshop_scale::run(rep, [](Simulation& sim, unsigned steps) {
        Requests result;
        recording = &result;
        for (unsigned i = 0; i < steps; ++i) sim.step();
        recording = nullptr;
        return result;
    });
}
