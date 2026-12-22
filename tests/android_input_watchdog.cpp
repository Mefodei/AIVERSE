#include "engine/platform/android/InputWatchdog.h"
#include "tests/AlwaysCheck.h"

int main() {
    using aiverse::platform::detail::HeldInput;
    using aiverse::platform::detail::InputStall;
    // Not stalled before the first poll, nor under the threshold; stalled from it on.
    AIVERSE_TEST_CHECK(!InputStall::stalled(0, 10 * InputStall::kStallNs));
    AIVERSE_TEST_CHECK(!InputStall::stalled(1000, 1000 + InputStall::kStallNs - 1));
    AIVERSE_TEST_CHECK(InputStall::stalled(1000, 1000 + InputStall::kStallNs));
    AIVERSE_TEST_CHECK(InputStall::kStallNs < 5'000'000'000);   // inside Android's input dispatch timeout

    HeldInput h;
    h.touchBegin(3, 10, 20);
    h.touchBegin(5, 30, 40);
    h.touchMove(3, 11, 21);
    h.touchEnd(5);
    h.keyDown(7); h.keyDown(7); h.keyDown(9);
    h.keyUp(9);
    AIVERSE_TEST_CHECK(h.touches() == 1 && h.keys() == 1);
    const auto touches = h.takeTouches();
    const auto keys = h.takeKeys();
    // The touch still down is cancelled where it was last seen; the key still down comes up.
    AIVERSE_TEST_CHECK(touches.size() == 1 && touches[0].id == 3 && touches[0].x == 11 && touches[0].y == 21);
    AIVERSE_TEST_CHECK(keys.size() == 1 && keys[0] == 7);
    // Once.
    AIVERSE_TEST_CHECK(h.takeTouches().empty() && h.takeKeys().empty());
    h.touchEnd(3);   // a late end of a cancelled touch is harmless
    AIVERSE_TEST_CHECK(h.touches() == 0);
}
