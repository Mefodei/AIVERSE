// City traffic adapter for packaged clients built without the "traffic" engine module
// (packaging.engineModules, CMake AIVERSE_GAME_WITH_TRAFFIC=OFF). Traffic stays inactive, so the
// simulation never registers its system, hash or save block: games without rules "traffic" run,
// hash and save exactly as with the full module. Rules that enable traffic fail at match start.
#include "../Traffic.h"
#include <stdexcept>

namespace aiverse::game {
namespace {
[[noreturn]] void missingModule() {
    throw std::runtime_error("rules.traffic: this client was built without the traffic module; "
                             "add \"traffic\" (or \"auto\") to packaging.engineModules in game.json");
}
bool enabled(const Json& j) { return j.isObject() && j.getBool("enabled", true); }
} // namespace

const TrafficData* trafficData(const World&) { return nullptr; }
void hashTraffic(Simulation&, Hasher&) {}
void ioTraffic(Simulation&, Archive&) {}
TrafficRules parseTraffic(const Json& j, const std::vector<std::string>&, uint32_t) {
    if (enabled(j)) missingModule();
    return {};
}
void parseTrafficCity(const Json& j, TrafficRules&, const std::vector<std::string>&, uint32_t) { if (enabled(j)) missingModule(); }
void parseTrafficGangs(const Json& j, TrafficRules&, const std::vector<std::string>&, uint32_t) { if (enabled(j)) missingModule(); }
void parseTrafficPopulation(const Json& j, TrafficRules&, const std::vector<std::string>&, uint32_t) { if (enabled(j)) missingModule(); }
void setupTraffic(Simulation&, GameCore&, const Json& rulesJson, const Json& map) {
    const Json& mapBlock = map["traffic"];
    if (mapBlock.type() == Json::Type::Bool && !mapBlock.boolean(true)) return;   // this map has no traffic
    if (enabled(rulesJson["traffic"])) missingModule();
}
void tickTraffic(Simulation&, GameCore&) {}
void tickTrafficCollect(Simulation&) {}
bool trafficActive(const TrafficData&) { return false; }
bool trafficAiInput(Simulation&, Entity, lib::mechanics::VehicleInput&) { return false; }
const TrafficCitizen* trafficCitizenOf(Simulation&, Entity) { return nullptr; }
int trafficJunctionAt(const TrafficData&, Real, Real) { return -1; }
int trafficKindOf(Simulation&, Entity) { return -1; }
lib::mechanics::TrafficLight trafficLight(Simulation&, int, lib::mechanics::TrafficAxis) { return lib::mechanics::TrafficLight::Green; }
size_t trafficLineCount(const TrafficData&) { return 0; }
const std::string& trafficLineId(const TrafficData&, int) { static const std::string none; return none; }
const std::vector<int32_t>& trafficLineStops(const TrafficData&, int) { static const std::vector<int32_t> none; return none; }
int trafficMinuteOfDay(Simulation&) { return 0; }
const lib::mechanics::TrafficNet& trafficNet(const TrafficData& T) { return T.net; }
uint32_t trafficOffset(const TrafficData&, int) { return 0; }
bool trafficOnRoad(const TrafficData&, Vec2) { return false; }
const std::vector<TrafficPlace>& trafficPlaces(const TrafficData& T) { return T.places; }
int trafficPresent(Simulation&, int) { return 0; }
void trafficProjectHome(Simulation&, GameCore&, TrafficStore&, int) {}
bool trafficProjectOnShift(const TrafficData&, const TrafficCitizen&, int) { return false; }
bool trafficProjectReturnCar(Simulation&, GameCore&, TrafficStore&, int, Entity) { return false; }
bool trafficProjectRoute(Simulation&, TrafficCar&, Vec2, Vec2, Vec2) { return false; }
bool trafficProjectSidewalk(const TrafficData&, Vec2) { return false; }
uint32_t trafficReport(Simulation&, uint8_t, Vec2, Entity, Entity, bool) { return 0; }
const TrafficRules& trafficRules(const TrafficData& T) { return T.rules; }
void trafficScaleLimits(World&, int) {}
TrafficStore* trafficStore(Simulation&) { return nullptr; }
int trafficStripAt(const TrafficData&, int) { return -1; }
void trafficUnitDied(Simulation&, Entity) {}
bool trafficWalkAllowed(Simulation&, int) { return true; }

} // namespace aiverse::game
