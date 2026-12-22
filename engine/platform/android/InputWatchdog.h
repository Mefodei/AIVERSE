#pragma once
// Android input while a frame runs long. The system shows "app not responding" when an input event is not
// finished within 5 s, and the game thread reads its input queue only between frames: one touch during a
// long frame (a world build, the first frames on a cold shader cache: up to 150 s on an Adreno 610) was
// enough. A watchdog thread (PlatformAndroid.cpp) finishes the events itself, unread, once the game thread
// has not polled for InputStall::kStallNs, and the game thread then releases what those dropped events may
// have left held: touches it saw begin are cancelled, keys it saw go down come up.
//
// Pure state, no Android types, so it is testable on any host (tests/android_input_watchdog.cpp).
#include <algorithm>
#include <cstdint>
#include <vector>

namespace aiverse::platform::detail {

struct InputStall {
    static constexpr int64_t kStallNs = 2'000'000'000;   // well inside the 5 s input dispatch timeout
    static constexpr bool stalled(int64_t lastPollNs, int64_t nowNs) {
        return lastPollNs > 0 && nowNs - lastPollNs >= kStallNs;
    }
};

// Touches and keys the game has seen begin and not yet end. Game thread only.
class HeldInput {
public:
    struct Touch { int32_t id = 0; float x = 0, y = 0; };
    void touchBegin(int32_t id, float x, float y) {
        touchMove(id, x, y);
    }
    void touchMove(int32_t id, float x, float y) {
        for (auto& t : touches_) if (t.id == id) { t.x = x; t.y = y; return; }
        touches_.push_back({id, x, y});
    }
    void touchEnd(int32_t id) {
        touches_.erase(std::remove_if(touches_.begin(), touches_.end(), [id](const Touch& t) { return t.id == id; }),
                       touches_.end());
    }
    void keyDown(int key) {
        if (std::find(keys_.begin(), keys_.end(), key) == keys_.end()) keys_.push_back(key);
    }
    void keyUp(int key) { keys_.erase(std::remove(keys_.begin(), keys_.end(), key), keys_.end()); }
    // After a drain: what to cancel and release, once (both lists are empty afterwards).
    std::vector<Touch> takeTouches() { auto out = std::move(touches_); touches_.clear(); return out; }
    std::vector<int> takeKeys() { auto out = std::move(keys_); keys_.clear(); return out; }
    size_t touches() const { return touches_.size(); }
    size_t keys() const { return keys_.size(); }

private:
    std::vector<Touch> touches_;
    std::vector<int> keys_;
};

} // namespace aiverse::platform::detail
