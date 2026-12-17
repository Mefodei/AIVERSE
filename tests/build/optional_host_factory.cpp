#include "engine/game/GameCore.h"
#include <iostream>
#include <stdexcept>
#include <string_view>

using aiverse::Json;
using aiverse::game::GameCore;

namespace {
using namespace aiverse;
static_assert(!std::is_polymorphic_v<game::HostSystems>);
static_assert(!std::is_copy_constructible_v<game::HostSystems>);

struct Probe final {
    static inline int live = 0;
    Probe() { ++live; }
    Probe(const Probe&) = delete;
    ~Probe() { --live; }
    void setup(Simulation&, const Json&, const Json&) {}
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    bool serializeState(Simulation&, Archive&) { return true; }
    int result(Simulation&) { return 0; }
};

bool typedRegistration(const Json& rules, const Json& map) {
    game::registerHostSystems({"probe",
        [](const Json&, const Json&) { return true; },
        &game::HostSystems::bind<Probe>});
    auto first = GameCore::makeHostSystems(rules, map);
    auto second = GameCore::makeHostSystems(rules, map);
    if (!first || !second || Probe::live != 2 || first->getIf<Json>()) return false;
    auto* owner = first->getIf<Probe>();
    if (!owner || owner == second->getIf<Probe>()) return false;
    std::shared_ptr<const game::HostSystems> retained = first;
    first.reset();
    second.reset();
    if (Probe::live != 1 || retained->getIf<Probe>() != owner) return false;
    retained.reset();
    return Probe::live == 0;
}
}

static bool rejected(const Json& rules,const Json& map,std::string_view expected) {
    try {
        (void)GameCore::makeHostSystems(rules,map);
        return false;
    } catch(const std::runtime_error& e) {
        return std::string_view(e.what()).find(expected)!=std::string_view::npos;
    }
}

int main(){
    const auto empty=Json::object();
    const auto actor=Json::parse(R"({"colliders":[],"spawns":[]})");
    const auto voxel=Json::parse(R"({"voxelGame":{}})");
    if(GameCore::makeHostSystems(empty,empty))return 1;
    if(!rejected(empty,actor,"actor-systems"))return 2;
    if(!rejected(voxel,empty,"voxel-systems"))return 3;
    // The enabled factory historically selects world-space maps first.
    if(!rejected(voxel,actor,"actor-systems"))return 4;
    if(!typedRegistration(empty,empty))return 5;
    std::cout<<"PASS packaged host rejection, selection priority and independent typed registration lifetimes\n";
}
