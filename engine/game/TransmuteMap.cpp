#include "TransmuteMap.h"
#include "GameCore.h"
#include "Script.h"
#include "engine/mechanics/EcsTransmuteHost.h"
#include "engine/mechanics/TransmuteDocument.h"

namespace aiverse::game {
namespace {
namespace tx = lib::mechanics::transmute;

template<class Property>
bool sequenceAllowed(const World& world, const Command& command) {
    const auto* access = world.tryGetConst<tx::TransferAccess<Property>>(command.units.front());
    if (!access) return false;
    const auto seq = uint64_t(command.args[2]);
    // Do not let a client consume a stream by jumping to the maximum ID.
    return tx::BodyAction(command.param) == tx::BodyAction::Cancel
        ? seq == access->lastSent : seq == access->lastSent + 1;
}

// applyBodyCommand has checked the wire shape and both generations.
bool canTransmute(const World& world, const Command& command) {
    const auto* player = playerInfoAt(world, command.player);
    if (!player || !player->alive) return false;
    for (Entity e : {command.units.front(), command.target}) {
        const auto* owner = world.tryGetConst<Owner>(e);
        const auto* unit = world.tryGetConst<Unit>(e);
        if (!owner || owner->player != player->slot || !unit || unit->hp <= Real{}) return false;
    }
    return tx::BodyField(command.args[0]) == tx::BodyField::Mass
        ? sequenceAllowed<tx::Mass>(world, command)
        : sequenceAllowed<tx::Restitution>(world, command);
}
} // namespace

// GPU-TWIN: exempt — one-time map decoding and command authorization.
// SIMD: exempt — heterogeneous setup and per-command checks.
void setupTransmuteMap(Simulation& sim, const Json& map) {
    auto& world = sim.world();
    const auto& placed = mapPlaced(world);
    std::vector<std::pair<Entity, tx::BodyConfig>> bodies;
    bool budgeted = false;
    const auto& entities = map["entities"].items();
    for (size_t i = 0; i < entities.size(); ++i) {
        const auto& components = entities[i]["components"];
        if (!components.has(tx::kBodyKey)) continue;
        tx::BodyConfig config;
        if (i >= placed.size() || !world.alive(placed[i]) ||
            !tx::readBodyConfig(components[tx::kBodyKey], config))
            throw std::runtime_error("Invalid TransmuteBody or missing ECS entity at map index " + std::to_string(i));
        budgeted |= config.credits || config.cost || config.maxDurationTicks;
        bodies.emplace_back(placed[i], config);
    }
    if (bodies.empty()) return;
    SystemAccess rights;
    rights.read<Owner, Unit, PlayerInfo>().readResource<PlayerRoster>();
    if (!tx::installBodies(sim, kCmdTransmute, canTransmute, rights))
        throw std::runtime_error("TRANSMUTE command or schema already registered");
    if (budgeted) tx::registerActionBudget(sim);
    for (const auto& [entity, config] : bodies) {
        if (!tx::installBody(world, entity, config))
            throw std::runtime_error("Cannot install TransmuteBody on occupied ECS endpoint");
        if (config.credits || config.cost || config.maxDurationTicks)
            world.add<tx::ActionBudget>(entity, tx::ActionBudget{config.credits, config.cost, config.maxDurationTicks});
    }
}
} // namespace aiverse::game
