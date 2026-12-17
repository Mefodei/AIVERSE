#include "engine/data/ProjectKeys.h"
#include "UnitBattle.h"
#include "engine/data/JsonCompose.h"
#include <algorithm>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include "engine/game/GameCore.h"
#include "engine/game/Script.h"
#include "engine/game/Tiles.h"
#include "engine/game/DirectControl.h"

namespace aiverse::battle {

namespace {
using game::GameCore;

void merge(Json& into, const Json& patch) {   // objects merge recursively, anything else replaces
    if (!patch.isObject() || !into.isObject()) { into = patch; return; }
    for (auto& [k, v] : patch.members()) {
        Json* cur = into.find(k);
        if (cur && cur->isObject() && v.isObject()) merge(*cur, v);
        else into.set(k, v);
    }
}

class RtsBattleGame final : public BattleGame {
public:
    explicit RtsBattleGame(const UnitBattleOptions& o) : opt_(o) {
        const std::string dir = o.project;
        auto read = [dir](const std::string& p, std::string& out) {
            std::ifstream f(dir + "/" + p, std::ios::binary);
            if (!f) return false;
            out.assign(std::istreambuf_iterator<char>(f), {});
            return true;
        };
        const Json manifest = Json::parseFile(dir + "/game.json");
        Json map = o.mapJson.empty() ? Json::parseFile(dir + "/" + (o.map.empty() ? manifest["maps"][size_t(0)].getStr("file") : o.map))
                                     : Json::parse(o.mapJson);
        std::string err;
        if (!game::applyTilesToMap(map, read, &err)) throw std::runtime_error("map: " + err);
        Json rules = readComposedJson(dir + "/" + manifest.getStr("rules", "rules.json"), fileReader());
        project_keys::upgradeControl(rules);
        if (!o.rulesPatch.empty()) {
            auto patch = Json::parse(o.rulesPatch);
            project_keys::upgradeControl(patch);
            merge(rules, patch);
        }
        if (!game::embedScripts(rules, map, read, &err)) throw std::runtime_error("scripts: " + err);
        if (!rules["directControl"].isObject()) throw std::runtime_error(dir + ": rules have no \"directControl\" block (no heroes to steer)");
        map_ = map.dump(-1);
        rules_ = rules.dump(-1);
        id_ = manifest.getStr("id", "rts");
    }
    std::string id() const override { return "rts-" + id_; }
    // The project's map; its player count must equal the allocation's players per match.
    std::string mapJson(uint32_t, uint32_t) const override { return map_; }
    std::unique_ptr<Simulation> create(const SimConfig& cfg, const net::MatchPayloadMsg*, const std::string& map) override {
        auto sim = std::make_unique<Simulation>(cfg, std::make_unique<GameCore>());
        sim->setup(Json::parse(rules_), Json::parse(map));
        return sim;
    }
    std::vector<uint8_t> resultBlob(Simulation& sim) override { return mod(sim).outcomeBlob(sim); }
    void bot(Simulation& sim, uint8_t slot, BotThumbs& t, uint64_t now, std::vector<Command>& out) override {
        const game::DirectControlRules* td = game::directControlRules(sim.world());
        if (!td) return;
        if (now >= t.nextInput) {   // the computer pilot (ComputerPlayer's hero steering) sends kCmdDirectControl on change only
            t.nextInput = now + opt_.steerEveryMs;
            Command c;
            if (game::directControlBotCommand(sim, mod(sim), slot, c)) out.push_back(c);
        }
        if (opt_.abilityEveryMs && now >= t.nextAbility) {
            t.nextAbility = now + opt_.abilityEveryMs / 2 + t.rng.below(opt_.abilityEveryMs);
            const Entity h = game::directControlHeroOf(sim, slot);
            if (!h.valid()) return;
            const auto& abilities = mod(sim).rules().types[sim.world().get<game::Unit>(h).type].abilities;
            if (abilities.empty()) return;
            direct_control::Ability a;
            a.index = int(t.rng.below(uint32_t(std::min<size_t>(abilities.size(), 8))));
            out.push_back(net::heroAbilityCommand(slot, a));   // a tap: along the aim / at the nearest target
        }
    }
    void heroPositions(Simulation& sim, std::map<uint64_t, std::pair<float, float>>& out) override {
        const game::DirectControlRules* td = game::directControlRules(sim.world());
        if (!td) return;
        World& w = sim.world();
        auto put = [&](uint64_t id, Entity e) {
            const Vec3 p = w.get<Transform>(e).pos;
            out[id] = {float(p.x.toDouble()), float(p.z.toDouble())};
        };
        for (auto& p : sim.players()) {
            if (Entity h = game::directControlHeroOf(sim, p.slot); h.valid()) put(p.slot, h);
            for (Entity m : game::directControlSquadOf(sim, p.slot)) put(uint64_t(1) << 63 | m.packed(), m);
        }
    }
    void corrupt(Simulation& sim, uint8_t slot) override {
        const game::DirectControlRules* td = game::directControlRules(sim.world());
        Entity h = td ? game::directControlHeroOf(sim, slot) : kNullEntity;
        if (h.valid()) sim.world().get<game::Unit>(h).hp -= Real::fromInt(1);
    }

private:
    static GameCore& mod(Simulation& sim) { return sim.module().as<GameCore>(); }
    UnitBattleOptions opt_;
    std::string map_, rules_, id_;
};
} // namespace

std::unique_ptr<BattleGame> unitBattleGame(const UnitBattleOptions& options) { return std::make_unique<RtsBattleGame>(options); }

} // namespace aiverse::battle
