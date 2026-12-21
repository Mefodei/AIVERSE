#include <aiverselib/mechanics/portals-rewind/Chronos.h>
#include "tests/AlwaysCheck.h"
#include <iostream>

using namespace aiverse;
using namespace aiverse::lib::mechanics;

int main() {
    World world;
    const auto source = world.create(), actor = world.create(), target = world.create();
    auto& clip = world.add<ChronosClip>(source);
    clip.source = source;
    clip.player = 1;
    clip.firstTick = 10;
    clip.tickRate = 1;
    Command cmd;
    cmd.player = 1;
    cmd.units = {source};
    cmd.type = 40000;
    cmd.tick = 10;
    cmd.seq = 19;
    cmd.flags = kCmdQueue;
    cmd.point = {1_fx, 2_fx, 3_fx};
    cmd.param = 42;
    cmd.target = target;

    auto before = save(clip);
    auto reject = [&](Command invalid) {
        AIVERSE_TEST_CHECK(!recordChronos(clip, world, 10, &invalid));
        AIVERSE_TEST_CHECK(save(clip) == before);
    };
    auto bad = cmd; bad.type = kLiveEditCommand; reject(bad);
    bad.type = kSetSeatController; reject(bad);
    bad = cmd; bad.type = 0; reject(bad);
    bad = cmd; bad.player = 0; reject(bad);
    bad = cmd; bad.player = 2; reject(bad);
    bad = cmd; bad.tick = 9; reject(bad);
    bad = cmd; bad.units.push_back(actor); reject(bad);
    bad = cmd; bad.units = {actor}; reject(bad);
    bad = cmd; bad.args = {1}; reject(bad);
    bad = cmd; bad.flags = kCmdHasArgs; reject(bad);
    bad = cmd; bad.point.x = 100001_fx; reject(bad);

    AIVERSE_TEST_CHECK(recordChronos(clip, world, 10, &cmd));
    AIVERSE_TEST_CHECK(!recordChronos(clip, world, 10, &cmd));
    AIVERSE_TEST_CHECK(!recordChronos(clip, world, 12, nullptr));
    AIVERSE_TEST_CHECK(recordChronos(clip, world, 11, nullptr));
    cmd.tick = 12; cmd.target = source;
    AIVERSE_TEST_CHECK(recordChronos(clip, world, 12, &cmd));
    cmd.tick = 13; cmd.target = target;
    AIVERSE_TEST_CHECK(recordChronos(clip, world, 13, &cmd));
    cmd.tick = 14; cmd.target = {};
    AIVERSE_TEST_CHECK(recordChronos(clip, world, 14, &cmd));
    before = save(clip);
    AIVERSE_TEST_CHECK(!startChronos(clip, world, actor, 14));
    AIVERSE_TEST_CHECK(!startChronos(clip, world, actor, UINT32_MAX));
    AIVERSE_TEST_CHECK(!startChronos(clip, world, source, 15));
    AIVERSE_TEST_CHECK(before == save(clip));
    auto copy = clip;
    AIVERSE_TEST_CHECK(startChronos(copy, world, actor, 20));
    AIVERSE_TEST_CHECK(!recordChronos(copy, world, 15, nullptr));
    AIVERSE_TEST_CHECK(!startChronos(copy, world, target, 21));
    auto& playback = world.add<ChronosClip>(actor, copy);
    auto first = stepChronos(playback, world, 20);
    AIVERSE_TEST_CHECK(first.step == ChronosStep::Proposed && first.proposal);
    auto expected = cmd;
    expected.tick = 20; expected.seq = 0; expected.units = {actor}; expected.target = target;
    AIVERSE_TEST_CHECK(*first.proposal == expected);
    auto checkpoint = save(playback);
    AIVERSE_TEST_CHECK(!checkpoint.empty());
    AIVERSE_TEST_CHECK(stepChronos(playback, world, 20).step == ChronosStep::Rejected);
    AIVERSE_TEST_CHECK(stepChronos(playback, world, 22).step == ChronosStep::Rejected);
    AIVERSE_TEST_CHECK(save(playback) == checkpoint);
    ChronosClip restored;
    AIVERSE_TEST_CHECK(load(checkpoint, restored));
    AIVERSE_TEST_CHECK(policyHash(restored) == policyHash(playback));
    auto wrong = checkpoint; wrong[4] ^= 1;
    AIVERSE_TEST_CHECK(!load(wrong, restored));
    wrong = checkpoint; wrong[6] ^= 1;
    AIVERSE_TEST_CHECK(!load(wrong, restored));
    AIVERSE_TEST_CHECK(!load(checkpoint + "x", restored));
    AIVERSE_TEST_CHECK(!load(checkpoint.substr(0, checkpoint.size() - 1), restored));
    AIVERSE_TEST_CHECK(save(restored) == checkpoint);

    world.destroy(target);
    auto reused = world.create();
    AIVERSE_TEST_CHECK(reused.index == target.index && reused != target);
    for (auto* p : {&playback, &restored}) {
        AIVERSE_TEST_CHECK(stepChronos(*p, world, 21).step == ChronosStep::Idle);
        auto self = stepChronos(*p, world, 22);
        AIVERSE_TEST_CHECK(self.proposal && self.proposal->target == actor);
        auto stale = stepChronos(*p, world, 23);
        AIVERSE_TEST_CHECK(stale.step == ChronosStep::StaleTarget && !stale.proposal);
        auto last = stepChronos(*p, world, 24);
        AIVERSE_TEST_CHECK(last.proposal && last.proposal->target == kNullEntity);
        AIVERSE_TEST_CHECK(stepChronos(*p, world, 25).step == ChronosStep::Rejected);
    }
    AIVERSE_TEST_CHECK(policyHash(restored) == policyHash(playback));
    AIVERSE_TEST_CHECK(save(world.get<ChronosClip>(source)) == before);

    ChronosClip rolling;
    rolling.source = source; rolling.player = 1; rolling.tickRate = 1;
    for (uint32_t t = 0; t < 63; ++t) {
        cmd.tick = t; cmd.param = t;
        AIVERSE_TEST_CHECK(recordChronos(rolling, world, t, &cmd));
    }
    AIVERSE_TEST_CHECK(rolling.frames.size() == 30 && rolling.firstTick == 33);
    AIVERSE_TEST_CHECK(load(save(rolling), restored));
    AIVERSE_TEST_CHECK(startChronos(restored, world, actor, 63));
    for (uint32_t t = 0; t < 30; ++t) {
        auto action = stepChronos(restored, world, 63 + t);
        AIVERSE_TEST_CHECK(action.proposal && action.proposal->param == 33 + t);
    }
    AIVERSE_TEST_CHECK(startChronos(rolling, world, actor, 63));
    world.destroy(actor);
    AIVERSE_TEST_CHECK(world.create().index == actor.index);
    AIVERSE_TEST_CHECK(stepChronos(rolling, world, 63).step == ChronosStep::Rejected);
    AIVERSE_TEST_CHECK(!rolling.cursor);
    std::cout << "CHRONOS rolling capture, replay, stale identities and persistence passed\n";
}
