#pragma once
#include "../sim/Command.h"

namespace aiverse::game {
// Script points use the same two wire scalars for view.send and native HUD commands.
void appendScriptPoint(Command& command, Real x, Real z);
} // namespace aiverse::game
