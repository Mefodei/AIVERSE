#pragma once
#include <array>
#include <string_view>

namespace aiverse::place {
// Index in the local network status file. Append only within version 2.
inline constexpr std::array<std::string_view,6> studioProfiles{"off","lan","wifi","4g","3g","bad"};
} // namespace aiverse::place
