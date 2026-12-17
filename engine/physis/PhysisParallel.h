// PHYSIS parallel grid update (2026-11-22).
//
// The per-tick grid passes (atmosphere, surface, disasters read/compute/commit)
// write each cell exactly once from values that do not depend on other cells'
// writes in the same pass, so they can run on several threads and still give
// BIT-IDENTICAL results to the serial order: no reductions over floats, no
// shared accumulators (flood transfer is gathered per receiving cell, integer
// sums are order independent). Tests: tests/physis_parallel_test.cpp.
//
// Opt-in and ambient: a host installs an executor for the duration of one
// PHYSIS system call with ScopedCellExecutor; every pass then splits its cell
// range. Without an executor (default) everything runs serially as before.
// physis::install creates one WorkerPool when
// InstallOptions::workerThreads != 1 (map "physis.workerThreads").
//
// Rules for custom forcing / surface providers passed to advanceWith while an
// executor is active: they are called concurrently and must only READ World
// (tryGetConst / eachExistingConst / resourceConst), like the built-in ones.
#pragma once
#include "engine/core/WorkerPool.h"
#include <algorithm>
#include <cstddef>
#include <thread>

namespace aiverse::physis {

// The calling thread is a lane. WorkerPool handles unavailable threads.
inline unsigned cellWorkerCount(unsigned lanes) {
    return std::clamp(lanes ? lanes : std::thread::hardware_concurrency(), 1u, 16u) - 1;
}

namespace parallel_detail {
inline thread_local WorkerPool* tlsExecutor = nullptr;
} // namespace parallel_detail

inline WorkerPool* currentCellExecutor() { return parallel_detail::tlsExecutor; }

class ScopedCellExecutor {
public:
    explicit ScopedCellExecutor(WorkerPool* executor)
        : previous_(parallel_detail::tlsExecutor) { parallel_detail::tlsExecutor = executor; }
    ~ScopedCellExecutor() { parallel_detail::tlsExecutor = previous_; }
    ScopedCellExecutor(const ScopedCellExecutor&) = delete;
    ScopedCellExecutor& operator=(const ScopedCellExecutor&) = delete;
private:
    WorkerPool* previous_;
};

// Below this many cells per lane a pass stays serial (thread wake-up costs
// more than the work).
inline constexpr std::size_t kMinParallelCells = 2048;

// True when the next forEachCellRange(count) would actually split.
inline bool cellPassIsParallel(std::size_t count) {
    auto* e = currentCellExecutor();
    return e && e->lanes() > 1 && count >= 2 * kMinParallelCells;
}

template<class Fn>
inline void forEachCellRange(std::size_t count, Fn&& fn) {
    if (!cellPassIsParallel(count)) { if (count) fn(std::size_t(0), count); return; }
    auto* e = currentCellExecutor();
    const std::size_t grain = std::max(kMinParallelCells / 2, count / (std::size_t(e->lanes()) * 4));
    e->parallelForRanges(count, grain, [&fn](std::size_t b, std::size_t end) { fn(b, end); });
}

} // namespace aiverse::physis
