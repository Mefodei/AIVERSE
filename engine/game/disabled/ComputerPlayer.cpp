// Built-in policy omitted from a packaged client. The shared host keeps
// registered controllers and saved-state format. An accidental request is
// an error rather than a silently inactive enemy.
#include "../ComputerPlayerSystem.h"
#include <stdexcept>
namespace aiverse::game {
void ComputerPlayerSystem::updateBuiltin(Simulation&,GameCore&){
    throw std::runtime_error("Built-in computer player is not in this build; add computer-player to packaging.engineModules");
}
}
