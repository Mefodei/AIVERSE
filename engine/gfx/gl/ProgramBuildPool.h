// Background GL program builds for drivers without KHR_parallel_shader_compile (GLES on Android).
//
// A weak phone GPU's compiler runs on the CPU, one program at a time, inside glLinkProgram: on an
// Adreno 610 a model program takes about 2 s, and a first launch of genesis_wild medium compiled
// 50-57 of them one after another (52 s for the first frame). The pool runs the compiles on worker
// threads, each with its own small GL context, and hands back the linked program's binary
// (glGetProgramBinary). The device thread loads it with glProgramBinary in a few milliseconds.
//
// The pool knows nothing of GL: ThreadInit / ThreadExit make and release a worker's context and
// Work builds one job. A job the device thread needs before a worker took it is claimed by the
// device thread (claim()), which builds it itself instead of waiting behind the queue.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace aiverse::gfx::detail {

struct ProgramBuildJob {
    enum State : int { Queued, Running, Done, Claimed };
    std::string vs, fs;            // complete sources, as glShaderSource gets them
    std::vector<char> binary;      // glGetProgramBinary of the linked program (empty on failure)
    uint32_t format = 0;           // its binary format
    bool ok = false;               // linked and the binary was read
    double ms = 0;                 // compile + link + read on the worker
    bool counted = false;          // device thread only: counted in its statistics
    std::atomic<int> state{Queued};
    bool done() const { return state.load(std::memory_order_acquire) == Done; }
};

class ProgramBuildPool {
public:
    using ThreadInit = std::function<bool()>;   // on a new worker: make its context current; false ends it
    using ThreadExit = std::function<void()>;   // on the worker, before it ends
    using Work = std::function<void(ProgramBuildJob&)>;

    ProgramBuildPool() = default;
    ProgramBuildPool(const ProgramBuildPool&) = delete;
    ProgramBuildPool& operator=(const ProgramBuildPool&) = delete;
    ~ProgramBuildPool() { stop(); }

    // Starts `threads` workers. Returns how many have a context (0: the pool is not usable and the
    // caller builds everything itself). Waits for the workers' init so the answer is known.
    int start(int threads, ThreadInit init, Work work, ThreadExit exit = {}) {
        work_ = std::move(work);
        std::atomic<int> ready{0}, answered{0};
        for (int i = 0; i < threads; ++i)
            workers_.emplace_back([this, init, exit, &ready, &answered] {
                const bool ok = !init || init();
                if (ok) ready.fetch_add(1);
                {
                    std::lock_guard<std::mutex> l(m_);
                    answered.fetch_add(1);
                }
                cv_.notify_all();
                if (ok) run();
                if (ok && exit) exit();
            });
        std::unique_lock<std::mutex> l(m_);
        cv_.wait(l, [&] { return answered.load() == threads; });
        live_ = ready.load();
        return live_;
    }
    int threads() const { return live_; }

    std::shared_ptr<ProgramBuildJob> submit(std::string vs, std::string fs) {
        auto j = std::make_shared<ProgramBuildJob>();
        j->vs = std::move(vs);
        j->fs = std::move(fs);
        {
            std::lock_guard<std::mutex> l(m_);
            queue_.push_back(j);
        }
        cv_.notify_one();
        return j;
    }
    // The device thread needs the job now. True: it was still queued and is now the caller's to build
    // (the workers skip it). False: a worker has it; wait() for it.
    static bool claim(ProgramBuildJob& j) {
        int expected = ProgramBuildJob::Queued;
        return j.state.compare_exchange_strong(expected, ProgramBuildJob::Claimed, std::memory_order_acq_rel);
    }
    void wait(ProgramBuildJob& j) {
        std::unique_lock<std::mutex> l(m_);
        doneCv_.wait(l, [&] { return j.done(); });
    }

    void stop() {
        {
            std::lock_guard<std::mutex> l(m_);
            stopping_ = true;
        }
        cv_.notify_all();
        for (auto& t : workers_)
            if (t.joinable()) t.join();
        workers_.clear();
        queue_.clear();
        live_ = 0;
    }

private:
    void run() {
        for (;;) {
            std::shared_ptr<ProgramBuildJob> j;
            {
                std::unique_lock<std::mutex> l(m_);
                cv_.wait(l, [&] { return stopping_ || !queue_.empty(); });
                if (stopping_) return;
                j = std::move(queue_.front());
                queue_.pop_front();
            }
            int expected = ProgramBuildJob::Queued;
            if (!j->state.compare_exchange_strong(expected, ProgramBuildJob::Running, std::memory_order_acq_rel))
                continue;   // claimed by the device thread
            work_(*j);
            {
                std::lock_guard<std::mutex> l(m_);
                j->state.store(ProgramBuildJob::Done, std::memory_order_release);
            }
            doneCv_.notify_all();
        }
    }

    Work work_;
    std::vector<std::thread> workers_;
    std::deque<std::shared_ptr<ProgramBuildJob>> queue_;
    std::mutex m_;
    std::condition_variable cv_, doneCv_;
    bool stopping_ = false;
    int live_ = 0;
};

} // namespace aiverse::gfx::detail
