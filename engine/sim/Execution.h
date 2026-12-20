#pragma once
#include <cstdint>

namespace aiverse {

// Host-local, per world. A LAN relay and its local player are different roles.
// Never read these rights from a snapshot, peer message or content file.
enum class WorldRole : uint8_t {
    Offline, Authority, LockstepPeer, ReplicaClient, Mirror, Replay
};

constexpr bool ownsWorld(WorldRole role) noexcept {
    return role == WorldRole::Offline || role == WorldRole::Authority;
}
constexpr bool routesPlayerInput(WorldRole role) noexcept {
    return role == WorldRole::LockstepPeer || role == WorldRole::ReplicaClient || role == WorldRole::Mirror;
}
constexpr bool runsSimulation(WorldRole role) noexcept {
    return ownsWorld(role) || role == WorldRole::LockstepPeer || role == WorldRole::Replay;
}

} // namespace aiverse
