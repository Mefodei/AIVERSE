#pragma once
#include <cstdint>

namespace aiverse {
class Json;
class Simulation;
namespace game {
// Reserved alongside the direct control inputs. Only active on maps with authored bodies.
inline constexpr uint16_t kCmdTransmute = 0xF102;
void setupTransmuteMap(Simulation& sim, const Json& map);
}
}
