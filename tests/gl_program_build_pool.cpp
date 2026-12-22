// ProgramBuildPool (engine/gfx/gl/ProgramBuildPool.h): background GL program builds, without GL.
#include "engine/gfx/gl/ProgramBuildPool.h"
#include "tests/AlwaysCheck.h"

#include <atomic>
#include <chrono>
#include <thread>

int main() {
    using aiverse::gfx::detail::ProgramBuildJob;
    using aiverse::gfx::detail::ProgramBuildPool;
    using namespace std::chrono_literals;
    {
        // Workers whose context fails to start leave an unusable pool: the device builds itself.
        ProgramBuildPool p;
        AIVERSE_TEST_CHECK(p.start(3, [] { return false; }, [](ProgramBuildJob&) {}) == 0);
        AIVERSE_TEST_CHECK(p.threads() == 0);
    }
    {
        // Every job is built once, on the workers, and its result is seen after wait().
        std::atomic<int> inits{0}, exits{0}, built{0};
        ProgramBuildPool p;
        AIVERSE_TEST_CHECK(p.start(3, [&] { ++inits; return true; },
                                   [&](ProgramBuildJob& j) {
                                       std::this_thread::sleep_for(2ms);
                                       j.binary.assign(j.vs.begin(), j.vs.end());
                                       j.binary.insert(j.binary.end(), j.fs.begin(), j.fs.end());
                                       j.format = 7; j.ok = true; ++built;
                                   },
                                   [&] { ++exits; }) == 3);
        AIVERSE_TEST_CHECK(inits == 3);
        std::vector<std::shared_ptr<ProgramBuildJob>> jobs;
        for (int i = 0; i < 40; ++i) jobs.push_back(p.submit("v" + std::to_string(i), "f"));
        for (int i = 0; i < 40; ++i) {
            auto& j = *jobs[size_t(i)];
            if (!j.done() && ProgramBuildPool::claim(j)) continue;   // the device thread took it
            p.wait(j);
            AIVERSE_TEST_CHECK(j.done() && j.ok && j.format == 7);
            AIVERSE_TEST_CHECK(std::string(j.binary.begin(), j.binary.end()) == "v" + std::to_string(i) + "f");
        }
        p.stop();
        AIVERSE_TEST_CHECK(exits == 3);
        int claimed = 0;
        for (auto& j : jobs) claimed += j->state.load() == ProgramBuildJob::Claimed;
        AIVERSE_TEST_CHECK(built + claimed == 40);   // nothing built twice, nothing lost
    }
    {
        // A claimed job is never built by a worker, and a job a worker runs cannot be claimed.
        std::atomic<bool> release{false};
        std::atomic<int> built{0};
        ProgramBuildPool p;
        AIVERSE_TEST_CHECK(p.start(1, [] { return true; },
                                   [&](ProgramBuildJob&) { while (!release) std::this_thread::sleep_for(1ms); ++built; }) == 1);
        auto a = p.submit("a", "a");
        while (a->state.load() != ProgramBuildJob::Running) std::this_thread::sleep_for(1ms);
        auto b = p.submit("b", "b");
        AIVERSE_TEST_CHECK(!ProgramBuildPool::claim(*a));
        AIVERSE_TEST_CHECK(ProgramBuildPool::claim(*b));
        release = true;
        p.wait(*a);
        p.stop();
        AIVERSE_TEST_CHECK(built == 1 && a->done() && b->state.load() == ProgramBuildJob::Claimed);
    }
}
