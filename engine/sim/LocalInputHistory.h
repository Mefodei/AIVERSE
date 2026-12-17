#pragma once

namespace aiverse {
class World;

// Policy for local command producers stored on permanent seats. During a
// network correction the client replays inputs already sent to the server,
// without calling their producers. Ordinary snapshot restores rewind both.
struct LocalInputHistory {
    void (*carryToPrediction)(const World& current, World& prediction) = nullptr;
};

} // namespace aiverse
