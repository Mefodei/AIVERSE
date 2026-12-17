// Packaged clients only. Disable the grid-map driving host, not the
// shared vehicle ECS, controller, persistence or road geometry libraries.
#include "../Driving.h"
#include "../Systems.h"
#include <stdexcept>

namespace aiverse::game {
const DrivingData* drivingData(const World&) { return nullptr; }
const std::vector<DrivingDeck>* drivingDecks(Simulation&) { return nullptr; }
void setupDriving(Simulation&, GameCore&, const Json& rulesJson) {
    if (rulesJson["driving"].isObject())
        throw std::runtime_error("rules.driving: add driving (or auto) to packaging.engineModules");
}
const vehicles::VehicleDrive* drivingCarOf(Simulation&, Entity) { return nullptr; }
Entity drivingVehicleOf(Simulation&, Entity) { return kNullEntity; }
const vehicles::VehicleDrive* drivingCar(Simulation&, Entity) { return nullptr; }
bool drivingSetAutopilot(Simulation&, Entity, const lib::mechanics::VehicleInput&) { return false; }
bool drivingClearAutopilot(Simulation&, Entity) { return false; }
bool drivingSetLocked(Simulation&, Entity, bool) { return false; }
bool drivingLocked(Simulation&, Entity) { return false; }
Real drivingSpeed(Simulation&, Entity) { return {}; }
void hashDriving(Simulation&, Hasher&) {}
void ioDriving(Simulation&, Archive&) {}
void drivingLoadMap(Simulation&, const Json&, const Json&) {}
int drivingDeckOf(Simulation&, Entity) { return -1; }
int drivingDeckIndex(Simulation&, const std::string&) { return -1; }
Real drivingHeight(Simulation&, Entity) { return {}; }
bool drivingSetDeck(Simulation&, Entity, int) { return false; }
bool drivingAdopt(Simulation&, GameCore&, Entity, Real) { return false; }
Entity drivingEnterTarget(Simulation&, GameCore&, Entity) { return kNullEntity; }
bool drivingPoliceExit(Simulation&, GameCore&, Entity) { return false; }
bool drivingCommand(Simulation&, GameCore&, const Command& cmd) { return cmd.type == kCmdDirectControlEnter; }
void tickDriving(Simulation&, GameCore&) {}
void drivingLoadRace(Simulation&, const Json&, const Json& map) {
    if (map.has("race"))
        throw std::runtime_error("map race: the cars are the vehicles of rules \"driving\"; this build requires the driving module");
}
bool drivingRacing(Simulation&) { return false; }
lib::mechanics::RaceView drivingRaceView(Simulation&, uint8_t) { return {}; }
bool drivingIsDriving(Simulation&, Entity) { return false; }
} // namespace aiverse::game
