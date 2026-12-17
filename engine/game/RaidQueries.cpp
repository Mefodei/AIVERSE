// Shared data lookups and inventory-based raider queries, retained even
// without the optional match/extraction lifecycle.
#include "Systems.h"
#include <algorithm>

namespace aiverse::game {
using namespace detail;
namespace {
const RaidRules kNoRaid{};
const RaidRules& rulesOf(const World& w) { const RaidRules* r = raidRules(w); return r ? *r : kNoRaid; }
} // namespace

const RaidRules* raidRules(const World& w) { return w.resourceConst<RaidRules>(); }
bool raidActive(const World& w) { const RaidRules* r = raidRules(w); return r && r->enabled; }
bool isRaider(Simulation& sim, GameCore& m, Entity e) {
    const RaidRules& RD = rulesOf(sim.world());
    const Unit* u = sim.world().tryGet<Unit>(e);
    if (!u) return false;
    const UnitType& t = m.rules().types[u->type];
    if (!RD.raiderTypes.empty() || RD.raiderTags)
        return std::find(RD.raiderTypes.begin(), RD.raiderTypes.end(), u->type) != RD.raiderTypes.end() || (t.tags & RD.raiderTags);
    return t.mech.inventorySlots > 0;
}

std::vector<Entity> raidersOf(Simulation& sim, GameCore& m, uint8_t player) {
    std::vector<Entity> out;
    sim.world().each<Unit, Owner>([&](Entity e, Unit& u, Owner& o) {
        if (o.player == player && u.hp > Real{} && !(u.flags & kUnitOffMap) && isRaider(sim, m, e)) out.push_back(e);
    });
    return out;
}

int RaidRules::findLoot(const std::string& id) const {
    for (size_t i = 0; i < loot.size(); ++i) if (loot[i].id == id) return int(i);
    return -1;
}
int RaidRules::findObjective(const std::string& id) const {
    for (size_t i = 0; i < objectives.size(); ++i) if (objectives[i].id == id) return int(i);
    return -1;
}
int RaidRules::findPoint(const std::string& id) const {
    for (size_t i = 0; i < points.size(); ++i) if (points[i].id == id) return int(i);
    return -1;
}

} // namespace aiverse::game
