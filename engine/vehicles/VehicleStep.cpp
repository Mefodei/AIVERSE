// Shared vehicle runtime, independently linkable from queries and archive code.
#include "Vehicles.h"
#include "VehicleRace.h"
#include "engine/core/FixedMath.h"

namespace aiverse::vehicles {

namespace detail {
void pose(VehicleOccupant& o, Entity vehicle, const VehicleDrive& d) {
    o.vehicle = vehicle; o.type = d.type; o.position = d.controller.position; o.yaw = d.controller.yaw;
    o.speed = lm::vehicleForwardSpeed(d.controller); o.deck = d.deck;
}

// Each collision pass is consumed before the next sweep. Capture credit
// and damage before any victim can be removed by a damage system.
std::vector<VehicleDamage> collisionDamage(const World& w, const DriveRules& rules,
                                            const VehicleRace* race, Entity car, const VehicleSweep& s) {
    const VehicleDrive* d = driveOf(w, car);
    const uint8_t player = d ? d->player : 0;
    std::vector<VehicleDamage> hurt;
    for (const auto& h : s.hits) {
        if (h.kind == VehicleHit::Crash) {
            if (h.speed > rules.crashMinSpeed) hurt.push_back({h.victim, (h.speed - rules.crashMinSpeed) * rules.crashDamage, car, player});
        } else if (h.speed > rules.runOverMinSpeed) hurt.push_back({h.victim, (h.speed - rules.runOverMinSpeed) * rules.runOverDamage, car, player});
    }
    if (s.impact > rules.crashMinSpeed && (!race || race->crashHurts(w, car)))   // racers: rules race.crashDamage
        hurt.push_back({car, (s.impact - rules.crashMinSpeed) * rules.crashDamage, kNullEntity, 0});
    return hurt;
}

std::optional<lm::VehicleStepResult> advance(const VehicleType& type, VehicleDrive& d,
                                             uint32_t tick, Real dt, const VehicleFrame& frame) {
    return lm::stepVehicle(type.def, d.controller, tick, dt, frame.input, frame.contacts);
}

// A suspended body still bouncing keeps the car awake (without suspension the slots are zero: the old rule).
bool bodySettled(const VehicleType& t, const lm::VehicleState& s) {
    if (t.def.kind != lm::VehicleKind::Wheeled || !t.def.wheeled.suspension.enabled()) return true;
    const auto b = lm::vehicleBody(s);
    return b.heaveRate == Real{} && b.pitchRate == Real{} && b.rollRate == Real{};
}
} // namespace detail
} // namespace aiverse::vehicles
