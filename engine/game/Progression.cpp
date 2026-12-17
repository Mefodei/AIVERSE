// In-match progression on real units: store, system, unit pipeline hooks, commands, bot (Progression.h).
#include "Progression.h"
#include "Systems.h"
#include "engine/mechanics/PerksData.h"
#include "engine/mechanics/PerksPersistence.h"
#include "../core/Archive.h"
#include "../core/Hash.h"
#include "../sim/Simulation.h"
#include <algorithm>
#include <stdexcept>

namespace aiverse::game {

using namespace detail;
namespace lg = aiverse::lib::mechanics;

namespace {
inline int64_t toMilli(Real v) { return (q16(v) * 1000 + (v >= Real{} ? 32768 : -32768)) / 65536; }
inline Real fromMilli(int64_t m) { return Real::fromRatio(m, 1000); }
inline int64_t allyId(Entity e) { return int64_t(e.packed()) + 1; }
inline Entity allyEntity(int64_t id) { return Entity::fromPacked(uint64_t(id - 1)); }
uint32_t msToTicks(uint32_t ms, uint32_t rate) { return uint32_t((uint64_t(ms) * rate + 999) / 1000); }
// engine stat -> library stat id (0: not mapped)
int64_t libStat(Stat s) {
    switch (s) {
        case Stat::Damage: return lg::perk_stat::OutgoingDamage;
        case Stat::Speed: return lg::perk_stat::MoveSpeed;
        case Stat::AttackSpeed: return lg::perk_stat::FireInterval;
        case Stat::Range: return lg::perk_stat::AttackRange;
        case Stat::MaxHp: return lg::perk_stat::MaxHealth;
        default: return 0;
    }
}
} // namespace


namespace {
const ProgressionConfig kNoProgression{};
const ProgressionConfig& rulesOf(const World& w) { const ProgressionConfig* r = progressionConfig(w); return r ? *r : kNoProgression; }
} // namespace
static lg::BattleDeck deckFor(const ProgressionConfig& PC, const Json& map, uint8_t player);
static void registerUnit(Simulation& sim, GameCore& m, ProgressionStore& st, Entity e, uint8_t player, int slot, uint8_t bearer);
static void adoptHeroes(Simulation& sim, GameCore& m, ProgressionStore& st);
static lg::PerkHooks hooks(Simulation& sim, GameCore& m);
static void dispatch(Simulation& sim, GameCore& m, uint8_t player, const std::vector<lg::PerkEvent>& ev);
static void maxHpBefore(Simulation& sim, GameCore& m, uint8_t player, std::vector<std::pair<Entity, Real>>& out);
static void maxHpAfter(Simulation& sim, GameCore& m, const std::vector<std::pair<Entity, Real>>& before);
static void collectDeaths(Simulation& sim, GameCore& m, ProgressionStore& st, std::vector<int64_t>& alliesDied);
static void stepPickups(Simulation& sim, GameCore& m, ProgressionStore& st);
static void stepSummons(Simulation& sim, GameCore& m, ProgressionStore& st, const std::vector<int64_t>& alliesDied);
static void stepUnits(Simulation& sim, GameCore& m, ProgressionStore& st);
static void openReady(Simulation& sim, GameCore& m, ProgressionStore& st);

const ProgressionConfig* progressionConfig(const World& w) { return w.resourceConst<ProgressionConfig>(); }
const ProgressionRules* progressionRules(const World& w) { const ProgressionConfig* c = progressionConfig(w); return c ? c->rules.get() : nullptr; }
ProgressionStore* progressionStore(Simulation& sim) { return progressionConfig(sim.world()) ? sim.world().resource<ProgressionStore>() : nullptr; }

const lg::PlayerProgress* progressionProgress(Simulation& sim, uint8_t player) {
    const ProgressionStore* st = progressionStore(sim);
    return st ? lg::progressOf(st->perks, player) : nullptr;
}

// ================================================================= setup

static lg::BattleDeck deckFor(const ProgressionConfig& PC, const Json& map, uint8_t player) {
    const ProgressionRules& R = *PC.rules;
    const std::string where = "progression: deck of player " + std::to_string(player);
    auto read = [&](const Json& j) {
        try { lg::BattleDeck d = lg::readBattleDeck(j); d.player = player; return d; }
        catch (const JsonError& e) { throw std::runtime_error(where + ": " + e.what()); }
    };
    // the match start payload (hosted battles put each slot's loadout into the map's player entry)
    if (map["players"].isArray() && player >= 1 && size_t(player) <= map["players"].size()) {
        const Json& pj = map["players"][size_t(player - 1)];
        if (pj.isObject() && pj.has("deck")) return read(pj["deck"]);
    }
    if (R.decks.isObject() && R.decks.has(std::to_string(player))) return read(R.decks[std::to_string(player)]);
    if (R.decks.isArray())
        for (auto& d : R.decks.items()) if (d.getInt("player", 0) == player) return read(d);
    if (!R.defaultDeck.isNull()) return read(R.defaultDeck);
    // no payload: the hero (lowest hero unit id) in slot 0, every other deck unit after it, all recruitable
    lg::BattleDeck d;
    d.player = player;
    d.enforceUnlocks = false;
    for (auto& [id, u] : R.defs.units) if (u.hero) { d.slots.push_back({0, id}); break; }
    for (auto& [id, u] : R.defs.units) {
        if (u.hero || d.slots.size() >= R.defs.deck.maxSlots) continue;
        d.slots.push_back({int32_t(d.slots.size()), id});
    }
    return d;
}

void setupProgression(Simulation& sim, GameCore& m, const Json& map) {
    World& w = sim.world();
    ProgressionConfig PC;
    PC.rules = m.rules().progression;
    if (!PC.rules || !PC.rules->enabled) { w.eraseResource<ProgressionConfig>(); w.eraseResource<ProgressionStore>(); return; }
    const uint32_t rate = sim.tickRate();
    // seconds -> ticks, per-second speeds -> per tick
    PC.pickup = PC.rules->pickup;
    PC.pickup.lifetime = msToTicks(PC.rules->pickup.lifetime, rate);
    PC.pickup.landing = msToTicks(PC.rules->pickup.landing, rate);
    PC.pickup.attractSpeed = PC.rules->pickup.attractSpeed / int64_t(rate);
    PC.pickup.attractAccel = PC.rules->pickup.attractAccel / int64_t(rate) / int64_t(rate);
    PC.pickup.maxSpeed = fxMax(PC.pickup.attractSpeed, PC.rules->pickup.maxSpeed / int64_t(rate));
    if (auto e = lg::pickupConfigError(PC.pickup); !e.empty()) throw std::runtime_error("progression." + e);
    PC.summon = PC.rules->summon;
    PC.summon.progressTicks = std::max<uint32_t>(1, msToTicks(PC.rules->summon.progressTicks, rate));
    PC.summon.cooldownTicks = msToTicks(PC.rules->summon.cooldownTicks, rate);
    PC.summon.chargeRecharge = msToTicks(PC.rules->summon.chargeRecharge, rate);
    if (auto e = lg::summonConfigError(PC.summon); !e.empty()) throw std::runtime_error("progression." + e);
    PC.points = PC.rules->points;   // the library file counts progressTicks / cooldownTicks in ticks already
    PC.allyLifetime = uint32_t((PC.rules->allyLifetimeSeconds * int64_t(rate)).toInt());
    // map summon circles: "progression": {"summonPoints": [...]} in the map adds / replaces points by id
    if (map["progression"].isObject()) {
        for (const auto& [k, v] : map["progression"].members()) {
            (void)v;
            if (k != "summonPoints") throw std::runtime_error("map progression: unknown key '" + k + "' (summonPoints)");
        }
        Json wrap = Json::object();
        wrap.set("summonPoints", map["progression"]["summonPoints"]);
        std::vector<lg::SummonPointDef> extra;
        try { extra = lg::readSummonPoints(wrap); } catch (const JsonError& e) { throw std::runtime_error(std::string("map progression: ") + e.what()); }
        for (auto& p : extra) {
            auto it = std::find_if(PC.points.begin(), PC.points.end(), [&](const lg::SummonPointDef& q) { return q.id == p.id; });
            if (it != PC.points.end()) *it = p; else PC.points.push_back(p);
        }
        std::sort(PC.points.begin(), PC.points.end(), [](const lg::SummonPointDef& a, const lg::SummonPointDef& b) { return a.id < b.id; });
    }
    w.setResource<ProgressionConfig>(PC);
    ProgressionStore& st = w.setResource<ProgressionStore>();
    assignSides<SideProgression>(sim.world(), SideProgression{});
    lg::seedPerks(st.perks, sim.config().seed ^ 0x50524f47ull);
    for (const auto& pi : sim.players()) {
        const uint8_t p = pi.slot;
        if (!PC.rules->players.empty() && !std::binary_search(PC.rules->players.begin(), PC.rules->players.end(), p)) continue;
        lg::BattleDeck deck = deckFor(PC, map, p);
        auto err = lg::battleDeckError(PC.rules->defs.units, PC.rules->defs.deck, deck, [&](int64_t id) { return PC.rules->defs.perks.contains(id); });
        if (!err.empty()) throw std::runtime_error("progression: deck of player " + std::to_string(p) + ": " + err);
        if (!lg::addPlayer(PC.rules->defs, st.perks, deck, 0)) throw std::runtime_error("progression: player " + std::to_string(p) + " could not join (too many perks?)");
        lg::addSummoner(PC.summon, st.summons, p, 0);
    }
    adoptHeroes(sim, m, st);
}

// ================================================================= unit table

static void registerUnit(Simulation& sim, GameCore& m, ProgressionStore& st, Entity e, uint8_t player, int slot, uint8_t bearer) {
    (void)st;
    World& w = sim.world();
    if (w.has<ProgUnit>(e)) return;
    w.add<ProgUnit>(e, ProgUnit{player, int8_t(slot), bearer});
    // a fresh unit at its type's health gets the perked maximum
    if (auto* u = w.tryGet<Unit>(e)) {
        const Real base = m.rules().types[u->type].maxHp;
        if (u->hp == base) u->hp = m.stat(sim, e, Stat::MaxHp);
    }
}

Entity progressionHeroOf(Simulation& sim, uint8_t player) {
    const ProgressionStore* st = progressionStore(sim);
    if (!st) return kNullEntity;
    World& w = sim.world();
    for (Entity e : entitiesByPacked<ProgUnit>(w)) {
        const ProgUnit& u = *w.tryGetConst<ProgUnit>(e);
        if (u.player == player && u.bearer == kProgBearerHero && w.has<Unit>(e) && w.get<Unit>(e).hp > Real{}) return e;
    }
    return kNullEntity;
}

static void adoptHeroes(Simulation& sim, GameCore& m, ProgressionStore& st) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    World& w = sim.world();
    // removed entities took their ProgUnit with them (ECS-only E2.3)
    const DirectControlRules* td = directControlRules(sim.world());
    for (auto& [player, p] : st.perks.players) {
        const uint8_t slot = uint8_t(player);
        if (progressionHeroOf(sim, slot).valid()) continue;
        Entity hero = td ? directControlHeroOf(sim, slot) : kNullEntity;
        if (!hero.valid() && !p.deck.slots.empty()) {
            auto ut = PC.rules->unitType.find(p.deck.slots[0].unit);
            if (ut != PC.rules->unitType.end())
                w.each<Unit, Owner>([&](Entity e, Unit& u, Owner& o) {
                    if (!hero.valid() && o.player == slot && u.type == ut->second && u.hp > Real{} && !w.has<ProgUnit>(e)) hero = e;
                });
        }
        if (hero.valid()) registerUnit(sim, m, st, hero, slot, 0, uint8_t(kProgBearerHero));
    }
}

Entity progressionSpawnSlot(Simulation& sim, GameCore& m, uint8_t player, int slot, Vec3 at, bool nearHero) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    ProgressionStore* st = progressionStore(sim);
    const lg::PlayerProgress* p = st ? lg::progressOf(st->perks, player) : nullptr;
    const lg::DeckSlot* ds = p ? lg::deckSlot(*p, slot) : nullptr;
    if (!ds) return kNullEntity;
    auto ut = PC.rules->unitType.find(ds->unit);
    if (ut == PC.rules->unitType.end()) return kNullEntity;
    const UnitType& t = m.rules().types[ut->second];
    if (nearHero) {
        Entity hero = progressionHeroOf(sim, player);
        if (hero.valid()) at = m.freeSpotNear(sim, hero, t.layer);
    }
    Entity e = m.spawn(sim, ut->second, player, at);
    if (!e.valid()) return e;
    registerUnit(sim, m, *st, e, player, slot, uint8_t(slot == 0 ? kProgBearerHero : kProgBearerAlly));
    return e;
}

// ================================================================= events

static lg::PerkHooks hooks(Simulation& sim, GameCore& m) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    lg::PerkHooks h;
    ScriptEngine* se = m.scripts();
    if (!se || !se->hasFunction("progression_can_offer")) return h;
    const ProgressionRules* R = PC.rules.get();
    GameCore* hm = &m;
    Simulation* s = &sim;
    h.weight = [R, hm, s, se](int64_t player, const lg::OfferItem& item, int64_t weight) -> int64_t {
        std::string arg;
        if (item.type == lg::OfferVariant::Recruit) {
            const ProgressionStore* st = s->world().resource<ProgressionStore>();
            const lg::PlayerProgress* p = st ? lg::progressOf(st->perks, player) : nullptr;
            const lg::DeckSlot* ds = p ? lg::deckSlot(*p, item.slot) : nullptr;
            auto ut = ds ? R->unitType.find(ds->unit) : R->unitType.end();
            arg = "recruit:" + (ut != R->unitType.end() ? hm->rules().types[ut->second].id : std::string("?"));
        } else {
            auto d = R->defs.perks.find(item.perk);
            arg = d != R->defs.perks.end() && !d->second.key.empty() ? d->second.key : std::to_string(item.perk);
        }
        return se->allowNamed(*s, "progression_can_offer", uint8_t(player), arg) ? weight : 0;
    };
    return h;
}

static void dispatch(Simulation& sim, GameCore& m, uint8_t player, const std::vector<lg::PerkEvent>& ev) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    World& w = sim.world();
    ProgressionStore& st = *progressionStore(sim);
    Entity hero = progressionHeroOf(sim, player);
    const Vec3 hp = hero.valid() ? w.get<Transform>(hero).pos : Vec3{};
    for (const auto& e : ev) {
        switch (e.kind) {
        case lg::PerkEventKind::XpGained:
            if (e.value > 0) sim.emit({kEvProgXp, player, hero, kNullEntity, e.value, hp});
            break;
        case lg::PerkEventKind::LevelReady:
            sim.emit({kEvProgLevel, player, hero, kNullEntity, e.value | e.extra << 32, hp});
            break;
        case lg::PerkEventKind::OfferOpened: case lg::PerkEventKind::OfferRerolled: case lg::PerkEventKind::OfferEmpty: {
            const ProgOfferEv k = e.kind == lg::PerkEventKind::OfferOpened ? ProgOfferEv::Opened : e.kind == lg::PerkEventKind::OfferRerolled ? ProgOfferEv::Rerolled : ProgOfferEv::Empty;
            sim.emit({kEvProgOffer, player, hero, kNullEntity, (e.value & 0xFFFFFFFF) | (e.extra & 0xFF) << 32 | int64_t(k) << 40, hp});
            break;
        }
        case lg::PerkEventKind::PerkSelected: case lg::PerkEventKind::PerkReplaced: {
            if (e.kind == lg::PerkEventKind::PerkReplaced) break;   // reported with the selection below
            Entity unit = hero;
            if (e.slot >= 0)
                for (Entity ue : entitiesByPacked<ProgUnit>(w))
                    if (const ProgUnit& u = *w.tryGetConst<ProgUnit>(ue); u.player == player && u.slot == e.slot) { unit = ue; break; }
            bool replaced = false;
            for (const auto& x : ev) if (x.kind == lg::PerkEventKind::PerkReplaced && x.slot == e.slot) replaced = true;
            sim.emit({kEvProgPerk, player, unit, kNullEntity, e.perk | int64_t(e.slot + 1) << 32 | (replaced ? int64_t(1) << 48 : 0), hp});
            if (!e.hook.empty() && m.scripts() && m.scripts()->hasFunction(e.hook)) {
                Json args = Json::object();
                auto d = PC.rules->defs.perks.find(e.perk);
                args.set("perk", Json::string(d != PC.rules->defs.perks.end() ? d->second.key : std::to_string(e.perk)));
                args.set("id", Json::number(e.perk));
                args.set("slot", Json::number(int64_t(e.slot)));
                args.set("level", Json::number(e.extra));
                m.scripts()->callAction(sim, e.hook, args, player, unit, hp, "progression");
            }
            break;
        }
        case lg::PerkEventKind::Recruit: {
            Entity a = progressionSpawnSlot(sim, m, player, e.slot, hp, true);
            if (a.valid()) {
                lg::AllyRecord rec{allyId(a), player, 0, e.slot, sim.tick(), PC.allyLifetime ? sim.tick() + PC.allyLifetime : 0, true, true};
                if (const auto* p = lg::progressOf(st.perks, player); p && lg::deckSlot(*p, e.slot)) rec.unit = lg::deckSlot(*p, e.slot)->unit;
                lg::registerAlly(st.summons, rec);
                sim.emit({kEvProgRecruit, player, a, kNullEntity, e.slot, w.get<Transform>(a).pos});
            }
            break;
        }
        default: break;
        }
    }
}

// Max health follows perks: growth keeps the health fraction, shrink clamps (library rescaleHealth).
static void maxHpBefore(Simulation& sim, GameCore& m, uint8_t player, std::vector<std::pair<Entity, Real>>& out) {
    World& w = sim.world();
    for (Entity e : entitiesByPacked<ProgUnit>(w))
        if (w.tryGetConst<ProgUnit>(e)->player == player && w.has<Unit>(e)) out.push_back({e, m.stat(sim, e, Stat::MaxHp)});
}
static void maxHpAfter(Simulation& sim, GameCore& m, const std::vector<std::pair<Entity, Real>>& before) {
    World& w = sim.world();
    for (auto& [e, oldMax] : before) {
        if (!w.alive(e)) continue;
        Unit& u = w.get<Unit>(e);
        const Real newMax = m.stat(sim, e, Stat::MaxHp);
        if (newMax == oldMax) continue;
        if (u.hp <= Real{} || oldMax <= Real{} || newMax <= Real{}) continue;
        // lg::rescaleHealth semantics in Fixed (raw products of large health pools would overflow int64)
        u.hp = newMax > oldMax ? fxMin(u.hp, oldMax) * newMax / oldMax : fxMin(u.hp, newMax);
    }
}

// ================================================================= actions

bool progressionGrantXp(Simulation& sim, GameCore& m, uint8_t player, int64_t amount, bool pickup) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    ProgressionStore* st = progressionStore(sim);
    if (!st) return false;
    auto ev = lg::grantXp(PC.rules->defs, PC.rules->perk, st->perks, player, amount, pickup);
    if (!ev) return false;
    dispatch(sim, m, player, *ev);
    return true;
}

bool progressionGrantPerk(Simulation& sim, GameCore& m, uint8_t player, int64_t perk, int slot) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    ProgressionStore* st = progressionStore(sim);
    if (!st) return false;
    std::vector<std::pair<Entity, Real>> before;
    maxHpBefore(sim, m, player, before);
    auto ev = lg::grantPerk(PC.rules->defs, st->perks, player, perk, slot, sim.tick());
    if (!ev) return false;
    maxHpAfter(sim, m, before);
    dispatch(sim, m, player, {*ev});
    return true;
}

bool progressionChoose(Simulation& sim, GameCore& m, uint8_t player, uint32_t revision, int index) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    ProgressionStore* st = progressionStore(sim);
    if (!st || index < 0) return false;
    std::vector<std::pair<Entity, Real>> before;
    maxHpBefore(sim, m, player, before);
    auto ev = lg::selectOffer(PC.rules->defs, PC.rules->perk, st->perks, player, revision, size_t(index), sim.tick(), hooks(sim, m));
    if (!ev) return false;
    maxHpAfter(sim, m, before);
    dispatch(sim, m, player, *ev);
    return true;
}

bool progressionReroll(Simulation& sim, GameCore& m, uint8_t player, uint32_t revision) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    ProgressionStore* st = progressionStore(sim);
    if (!st) return false;
    auto ev = lg::rerollOffer(PC.rules->defs, PC.rules->perk, st->perks, player, revision, hooks(sim, m));
    if (!ev) return false;
    dispatch(sim, m, player, *ev);
    return true;
}

bool progressionOpen(Simulation& sim, GameCore& m, uint8_t player) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    ProgressionStore* st = progressionStore(sim);
    if (!st) return false;
    auto ev = lg::openOffer(PC.rules->defs, PC.rules->perk, st->perks, player, hooks(sim, m));
    if (!ev) return false;
    dispatch(sim, m, player, *ev);
    return true;
}

bool progressionClose(Simulation& sim, uint8_t player) {
    ProgressionStore* st = progressionStore(sim);
    if (!st || !lg::closeOffer(st->perks, player)) return false;
    const auto* p = lg::progressOf(st->perks, player);
    sim.emit({kEvProgOffer, player, progressionHeroOf(sim, player), kNullEntity, int64_t(p->offer.revision) | int64_t(ProgOfferEv::Closed) << 40, {}});
    return true;
}

bool progressionCommand(Simulation& sim, GameCore& m, const Command& cmd) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    if (cmd.type != kCmdProgression) return false;
    if (!progressionConfig(sim.world()) || !progressionStore(sim)) return true;
    const int64_t op = cmd.param & 0xFF;
    const int index = int((cmd.param >> 8) & 0xFF);
    const uint32_t revision = uint32_t(cmd.param >> 16);
    switch (op) {
        case kProgChoose: progressionChoose(sim, m, cmd.player, revision, index); break;
        case kProgReroll: progressionReroll(sim, m, cmd.player, revision); break;
        case kProgClose: progressionClose(sim, cmd.player); break;
        case kProgOpen: if (!PC.rules->offerAtCircles || progressionAtCircle(sim, m, cmd.player)) progressionOpen(sim, m, cmd.player); break;
        default: break;   // invalid commands are ignored silently
    }
    return true;
}

bool progressionBotCommand(Simulation& sim, GameCore& m, uint8_t player, Command& out) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    const ProgressionStore* st = progressionStore(sim);
    const lg::PlayerProgress* p = st ? lg::progressOf(st->perks, player) : nullptr;
    if (!p) return false;
    if (!p->offer.open) {
        if (PC.rules->autoOpen || !lg::availableLevels(PC.rules->defs, PC.rules->perk, *p)) return false;
        out = Command{}; out.type = kCmdProgression; out.param = progressionParam(kProgOpen, 0, 0);
        return true;
    }
    bool low = false;
    if (Entity h = progressionHeroOf(sim, player); h.valid()) {
        const Real max = m.stat(sim, h, Stat::MaxHp);
        low = max > Real{} && sim.world().get<Unit>(h).hp * 100 < max * 35;
    }
    auto pick = lg::botOfferChoice(PC.rules->defs, PC.rules->perk, *p, low);
    if (!pick) return false;
    out = Command{};
    out.type = kCmdProgression;
    out.param = progressionParam(kProgChoose, int(*pick), p->offer.revision);
    return true;
}

// ================================================================= the system

static void collectDeaths(Simulation& sim, GameCore& m, ProgressionStore& st, std::vector<int64_t>& alliesDied) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    World& w = sim.world();
    const Rules& rules = m.rules();
    std::vector<lg::OrbSpawn> spawns;
    std::vector<std::pair<uint8_t, int64_t>> direct;
    w.each<Unit, Owner, Transform>([&](Entity e, Unit& u, Owner& o, Transform& t) {
        if (u.hp > Real{}) return;
        const UnitType& ut = rules.types[u.type];
        if ((ut.invulnerable && ut.resourceNode < 0) || (u.flags & kUnitSilent)) return;   // sysDeath restores / removes them silently
        if (const ProgUnit* pu = sim.world().tryGet<ProgUnit>(e); pu && pu->bearer == kProgBearerAlly) alliesDied.push_back(allyId(e));
        const uint8_t killer = u.lastAttacker;
        if (killer == 0 || killer == kHostileNeutral || !m.hostile(sim, killer, o.player)) return;
        if (killer < sideCount<SideProgression>(w) && lg::progressOf(st.perks, killer)) ++sideOf<SideProgression>(w, killer).kills;
        const int64_t xp = u.type < PC.rules->killXp.size() ? PC.rules->killXp[u.type] : 0;
        if (xp <= 0) return;
        if (!PC.rules->orbs) { if (lg::progressOf(st.perks, killer)) direct.push_back({killer, xp}); return; }
        if (!PC.rules->orbsForKiller || lg::progressOf(st.perks, killer)) spawns.push_back({PC.rules->orbsForKiller ? int64_t(killer) : 0, xp, flat(t.pos)});
    });
    for (auto& s : spawns) st.orbQueue.push_back(s);
    for (auto& [p, xp] : direct) progressionGrantXp(sim, m, p, xp, false);
}

static void stepPickups(Simulation& sim, GameCore& m, ProgressionStore& st) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    World& w = sim.world();
    lg::PickupInput in;
    in.spawns = std::move(st.orbQueue);
    st.orbQueue.clear();
    for (auto& [player, p] : st.perks.players) {
        (void)p;
        Entity h = progressionHeroOf(sim, uint8_t(player));
        if (!h.valid() || (w.get<Unit>(h).flags & kUnitOffMap)) continue;
        lg::XpCollector c;
        c.player = player;
        c.position = flat(w.get<Transform>(h).pos);
        c.radius = fromMilli(progressionStatOf(sim, h, lg::perk_stat::PickupRadius, toMilli(PC.pickup.collectRadius)));
        if (c.radius < Real{}) c.radius = Real{};
        c.magnet = size_t(player) < sideCount<SideProgression>(w) && sideOf<SideProgression>(w, size_t(player)).magnet;
        in.collectors.push_back(c);
    }
    for (size_t s = 0; s < sideCount<SideProgression>(w); ++s) sideOf<SideProgression>(w, s).magnet = 0;
    if (in.spawns.empty() && st.pickups.orbs.empty()) return;
    auto rep = lg::stepPickups(PC.pickup, st.pickups, sim.tick() + 1, in);
    if (!rep) return;   // a malformed input (impossible from here) leaves the state untouched
    for (auto& e : rep->events) {
        ProgOrbEv k;
        switch (e.kind) {
            case lg::PickupEventKind::Spawned: k = ProgOrbEv::Spawned; break;
            case lg::PickupEventKind::Collected: k = ProgOrbEv::Collected; break;
            case lg::PickupEventKind::Expired: case lg::PickupEventKind::Evicted: k = ProgOrbEv::Expired; break;
            case lg::PickupEventKind::Merged: k = ProgOrbEv::Merged; break;
            default: continue;
        }
        Vec3 at{};
        for (auto& o : st.pickups.orbs) if (o.id == e.orb) at = o.position;
        if (k == ProgOrbEv::Collected) if (Entity h = progressionHeroOf(sim, uint8_t(e.player)); h.valid()) at = w.get<Transform>(h).pos;
        sim.emit({kEvProgOrb, uint8_t(k == ProgOrbEv::Collected ? e.player : 0), kNullEntity, kNullEntity, e.value | int64_t(k) << 40, at});
    }
    for (auto& [player, xp] : rep->collected) progressionGrantXp(sim, m, uint8_t(player), xp, true);
}

static void stepSummons(Simulation& sim, GameCore& m, ProgressionStore& st, const std::vector<int64_t>& alliesDied) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    World& w = sim.world();
    if (PC.points.empty() && st.summons.allies.empty() && !PC.summon.chargeRecharge) return;
    lg::SummonInput in;
    in.died = alliesDied;
    for (auto& [id, a] : st.summons.allies) if (a.alive && !w.alive(allyEntity(id))) in.removed.push_back(id);   // removed without dying
    for (auto& [player, p] : st.perks.players) {
        (void)p;
        Entity h = progressionHeroOf(sim, uint8_t(player));
        if (!h.valid()) continue;
        in.players.push_back({player, int64_t(m.teamOf(sim, uint8_t(player))), flat(w.get<Transform>(h).pos), true});
    }
    auto rep = lg::stepSummons(PC.summon, PC.points, st.summons, sim.tick() + 1, in);
    if (!rep) return;
    auto centre = [&](int64_t point) { for (auto& d : PC.points) if (d.id == point) return d.position; return Vec3{}; };
    for (auto& e : rep->events) {
        if (e.kind == lg::SummonEventKind::Confirmed) continue;
        sim.emit({kEvProgSummon, uint8_t(e.player), e.ally ? allyEntity(e.ally) : kNullEntity, kNullEntity, e.point | int64_t(e.kind) << 32, centre(e.point)});
    }
    for (int64_t id : rep->despawn) {
        Entity e = allyEntity(id);
        if (!w.alive(e) || !w.has<Unit>(e)) continue;
        Unit& u = w.get<Unit>(e);
        u.hp = Real{};
        u.flags |= kUnitSilent;   // the lifetime ran out: removed without death effects
    }
    for (auto& q : rep->requests) {
        int slot = q.slot;
        if (q.recruit) {   // the lowest recruitable slot of the deck
            slot = -1;
            if (const auto* p = lg::progressOf(st.perks, q.player))
                for (auto& s : p->deck.slots) if (lg::canRecruit(PC.rules->defs, PC.rules->perk, *p, s.slot)) { slot = s.slot; break; }
        }
        Entity a = slot >= 0 ? progressionSpawnSlot(sim, m, uint8_t(q.player), slot, centre(q.point), false) : kNullEntity;
        if (!a.valid()) { lg::cancelSummon(PC.summon, st.summons, q); continue; }
        int64_t unit = 0;
        if (auto* p = lg::progressOf(st.perks, q.player)) {
            if (const auto* ds = lg::deckSlot(*p, slot)) unit = ds->unit;
            if (q.recruit) ++p->recruits[slot];   // slot perks reach the new squad member
        }
        lg::confirmSummon(PC.summon, PC.points, st.summons, q, allyId(a), unit, slot, sim.tick() + 1, PC.allyLifetime, true);
        sim.emit({kEvProgSummon, uint8_t(q.player), a, kNullEntity, q.point | int64_t(lg::SummonEventKind::Confirmed) << 32, centre(q.point)});
        sim.emit({kEvProgRecruit, uint8_t(q.player), a, kNullEntity, slot, w.get<Transform>(a).pos});
    }
}

static void stepUnits(Simulation& sim, GameCore& m, ProgressionStore& st) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    World& w = sim.world();
    const Real dt = sim.dt();
    (void)st;
    for (Entity e : entitiesByPacked<ProgUnit>(w)) {
        if (!w.has<Unit>(e) || !w.has<ProgUnit>(e)) continue;
        ProgUnit& pu = w.get<ProgUnit>(e);
        (void)pu;
        Unit& u = w.get<Unit>(e);
        if (u.hp <= Real{}) continue;
        // regeneration: healthRegen (milli hp per second)
        const int64_t regen = progressionStatOf(sim, e, lg::perk_stat::HealthRegen, 0);
        if (regen > 0) {
            const Real max = m.stat(sim, e, Stat::MaxHp);
            if (u.hp < max) u.hp = fxMin(max, u.hp + fromMilli(regen) * dt);
        }
        // squad: idle allies walk back to their hero
        if (pu.bearer != kProgBearerAlly || PC.rules->allyFollow <= Real{} || (sim.tick() + e.index) % 10 != 0) continue;
        Entity hero = progressionHeroOf(sim, pu.player);
        if (!hero.valid()) continue;
        auto* ord = w.tryGet<Orders>(e);
        auto* mob = w.tryGet<Mobile>(e);
        auto* cb = w.tryGet<Combat>(e);
        if (!mob || !ord || !ord->queue.empty() || (cb && w.alive(cb->target))) continue;
        const Vec3 hp = w.get<Transform>(hero).pos;
        if (dist2D(w.get<Transform>(e).pos, hp) > PC.rules->allyFollow) m.moveTo(sim, e, hp, PC.rules->allyFollow / 2);
    }
}

bool progressionBotGoal(Simulation& sim, GameCore& m, uint8_t player, Vec3& goal, Real& stand, Real orbRange) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    const ProgressionStore* st = progressionStore(sim);
    const Entity h = progressionHeroOf(sim, player);
    if (!st || !h.valid()) return false;
    const Vec3 at = sim.world().get<Transform>(h).pos;
    const lg::PlayerProgress* p = lg::progressOf(st->perks, player);
    auto d2 = [&](Vec3 q) { const Real dx = q.x - at.x, dz = q.z - at.z; return dx * dx + dz * dz; };
    if (p && PC.rules->offerAtCircles && (p->offer.open || lg::availableLevels(PC.rules->defs, PC.rules->perk, *p))) {
        if (progressionAtCircle(sim, m, player)) { goal = at; stand = Real::fromInt(1000); return true; }   // stay: the cards are (about to be) open
        const int64_t team = m.teamOf(sim, player);
        const lib::mechanics::SummonPointDef* best = nullptr;
        for (auto& d : PC.points) {
            if (d.team && d.team != team) continue;
            if (!best || d2(d.position) < d2(best->position)) best = &d;
        }
        if (best) { goal = best->position; stand = fxMax(best->radius - Real::fromRatio(1, 2), Real::fromRatio(1, 4)); return true; }
    }
    const lib::mechanics::XpOrb* orb = nullptr;
    const DirectControlRules* td = directControlRules(sim.world());
    const bool check = td && td->bot.pathCheck;   // rules directControl.bot.pathCheck: skip orbs it cannot walk to
    std::vector<const lib::mechanics::XpOrb*> near;
    for (auto& o : st->pickups.orbs) {   // orbs are kept in id order: ties go to the older one
        if (o.owner != 0 && o.owner != player) continue;
        if (d2(o.position) > orbRange * orbRange) continue;
        if (check) { near.push_back(&o); continue; }
        if (!orb || d2(o.position) < d2(orb->position)) orb = &o;
    }
    if (check) {
        std::stable_sort(near.begin(), near.end(), [&](auto* a, auto* b) { return d2(a->position) < d2(b->position); });
        for (size_t i = 0; i < near.size() && i < 4 && !orb; ++i) if (directControlReachable(sim, m, h, near[i]->position)) orb = near[i];
    }
    if (!orb) return false;
    goal = orb->position;
    stand = Real::fromRatio(1, 4);
    return true;
}

bool progressionAtCircle(Simulation& sim, GameCore& m, uint8_t player) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    Entity h = progressionHeroOf(sim, player);
    if (!h.valid()) return false;
    const Vec3 at = sim.world().get<Transform>(h).pos;
    const int64_t team = m.teamOf(sim, player);
    for (auto& d : PC.points) {
        if (d.team && d.team != team) continue;
        const Real dx = at.x - d.position.x, dz = at.z - d.position.z;
        if (dx * dx + dz * dz <= d.radius * d.radius) return true;
    }
    return false;
}

static void openReady(Simulation& sim, GameCore& m, ProgressionStore& st) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    if (!PC.rules->autoOpen) return;
    std::vector<uint8_t> ready, leave;
    for (auto& [player, p] : st.perks.players) {
        const bool here = !PC.rules->offerAtCircles || progressionAtCircle(sim, m, uint8_t(player));
        if (p.offer.open && !here) leave.push_back(uint8_t(player));   // stations: walking away closes the cards, xp stays banked
        else if (!p.offer.open && here && lg::availableLevels(PC.rules->defs, PC.rules->perk, p)) ready.push_back(uint8_t(player));
    }
    for (uint8_t p : leave) progressionClose(sim, p);
    for (uint8_t p : ready) progressionOpen(sim, m, p);
}

void tickProgression(Simulation& sim, GameCore& m) {
    ProgressionStore* st = progressionStore(sim);
    if (!st) return;
    adoptHeroes(sim, m, *st);
    std::vector<int64_t> alliesDied;
    collectDeaths(sim, m, *st, alliesDied);
    stepPickups(sim, m, *st);
    stepSummons(sim, m, *st, alliesDied);
    stepUnits(sim, m, *st);
    openReady(sim, m, *st);
}

// ================================================================= unit pipeline hooks

int64_t progressionStatOf(Simulation& sim, Entity e, int64_t stat, int64_t base) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    const ProgressionStore* st = progressionStore(sim);
    const ProgUnit* pu = st ? sim.world().tryGet<ProgUnit>(e) : nullptr;
    const lg::PlayerProgress* p = pu ? lg::progressOf(st->perks, pu->player) : nullptr;
    if (!p) return base;
    return lg::evaluateStat(PC.rules->defs, *p, stat, base, pu->slot, pu->bearer);
}

void progressionModStat(Simulation& sim, const GameCore& m, Entity e, Stat s, Real& value) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    const int64_t id = libStat(s);
    if (!id) return;
    const ProgressionStore* st = progressionStore(sim);
    const ProgUnit* pu = st ? sim.world().tryGet<ProgUnit>(e) : nullptr;
    const lg::PlayerProgress* p = pu ? lg::progressOf(st->perks, pu->player) : nullptr;
    if (!p || p->mods.empty()) return;
    const UnitType& t = m.rules().types[sim.world().get<Unit>(e).type];
    std::vector<lg::StatStep> steps;   // no effect on this stat: the engine value stays exact (no milli rounding)
    auto eval = [&](int64_t base) { steps.clear(); return lg::evaluateStat(PC.rules->defs, *p, id, base, pu->slot, pu->bearer, &steps); };
    switch (s) {
        case Stat::Range: {   // a bonus on top of the weapon range: the pipeline sees the whole range
            const Real wr = maxWeaponRange(t);
            const int64_t r = eval(toMilli(wr + value));
            if (!steps.empty()) value = fromMilli(r) - wr;
            break;
        }
        case Stat::AttackSpeed: {   // fireInterval in ms of the first weapon: interval = cooldown / attack speed
            if (t.weapons.empty() || value <= Real{} || t.weapons[0].cooldown <= Real{}) return;
            const Real cd = t.weapons[0].cooldown;
            const int64_t after = eval(toMilli(cd / value));
            if (!steps.empty()) value = after <= 0 ? Real::fromInt(1000) : fxMin(Real::fromInt(1000), cd * 1000 / after);
            break;
        }
        default: {
            const int64_t r = eval(toMilli(value));
            if (!steps.empty()) value = fromMilli(r);
            break;
        }
    }
}

Real progressionDamage(Simulation& sim, Entity target, Entity source, Real amount, bool* critical) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    if (critical) *critical = false;
    const ProgressionStore* st = progressionStore(sim);
    if (!st || amount <= Real{}) return amount;
    if (sim.world().tryGet<ProgUnit>(source)) {   // crits of the attacker
        const int64_t chance = progressionStatOf(sim, source, lg::perk_stat::CritChance, 0);
        if (chance > 0 && int64_t(sim.rng().below(1000)) < chance) {
            if (critical) *critical = true;
            amount = amount * progressionStatOf(sim, source, lg::perk_stat::CritDamage, PC.rules->critDamageMilli) / 1000;
        }
    }
    if (sim.world().tryGet<ProgUnit>(target)) {
        const int64_t mul = progressionStatOf(sim, target, lg::perk_stat::IncomingDamage, 1000);
        if (mul != 1000) amount = mul <= 0 ? Real{} : amount * mul / 1000;
    }
    return amount;
}

int16_t progressionHitPayload(Simulation& sim, Entity source) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    const ProgressionStore* st = progressionStore(sim);
    const ProgUnit* pu = st ? sim.world().tryGet<ProgUnit>(source) : nullptr;
    const lg::PlayerProgress* p = pu ? lg::progressOf(st->perks, pu->player) : nullptr;
    if (!p) return -1;
    // the first owned perk (occurrence order) with an on-hit payload that reaches this unit (everyNth: on that shot)
    for (auto& o : p->mods) {
        if (!lg::appliesTo(o, pu->slot)) continue;
        auto x = PC.rules->ext.find(o.perk);
        if (x == PC.rules->ext.end() || x->second.onHit < 0) continue;
        if (x->second.everyNth && pu->shots % x->second.everyNth != 0) continue;
        const auto& def = PC.rules->defs.perks.at(o.perk);
        if (def.bearer && def.bearer != pu->bearer) continue;
        if (x->second.onHitChance < Real::fromInt(1) && !(sim.rng().unit() < x->second.onHitChance)) return -1;
        return x->second.onHit;
    }
    return -1;
}

const projectile::ProjectileFlight* progressionVariantFlight(const World& w, int weapon) {
    const ProgressionConfig& PC = rulesOf(w);
    const int v = progressionVariantIndex(weapon);
    return PC.rules && v >= 0 && size_t(v) < PC.rules->variants.size() ? &PC.rules->variants[size_t(v)].flight : nullptr;
}

void progressionBeforeShot(Simulation& sim, Projectile& pr) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    const ProgressionStore* st = progressionStore(sim);
    const ProgUnit* pu = st ? sim.world().tryGet<ProgUnit>(pr.source) : nullptr;
    const lg::PlayerProgress* p = pu ? lg::progressOf(st->perks, pu->player) : nullptr;
    if (!p || p->mods.empty() || pr.weapon < 0) return;
    std::vector<lg::StatStep> steps;
    const int64_t splash = lg::evaluateStat(PC.rules->defs, *p, lg::perk_stat::SplashRadius, toMilli(pr.splash), pu->slot, pu->bearer, &steps);
    if (!steps.empty()) pr.splash = splash <= 0 ? Real{} : fromMilli(splash);
    if (pr.onHit < 0) pr.onHit = progressionHitPayload(sim, pr.source);
    uint32_t mask = 0;
    for (size_t k = 0; k < PC.rules->bulletPerks.size(); ++k) {
        const auto& def = PC.rules->defs.perks.at(PC.rules->bulletPerks[k]);
        if (def.bearer && def.bearer != pu->bearer) continue;
        if (const uint32_t n = PC.rules->ext.at(PC.rules->bulletPerks[k]).everyNth; n && pu->shots % n != 0) continue;   // not this shot
        for (auto& o : p->mods) if (o.perk == PC.rules->bulletPerks[k] && lg::appliesTo(o, pu->slot)) { mask |= 1u << k; break; }
    }
    if (PC.rules->restrictedVariants && pr.sourceType < PC.rules->bulletMaskOf.size()) mask &= PC.rules->bulletMaskOf[pr.sourceType];
    if (!mask) return;
    const int v = PC.rules->variantFor(pr.sourceType, pr.weapon, mask);
    if (v >= 0) pr.weapon = int8_t(-2 - v);
}

void progressionAfterShot(Simulation& sim, Projectile& pr) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    const int v = progressionVariantIndex(pr.weapon);
    if (v < 0 || size_t(v) >= PC.rules->variants.size() || !pr.program.enabled) return;
    const ProgFlightVariant& fv = PC.rules->variants[size_t(v)];
    const ProgressionStore* st = progressionStore(sim);
    const ProgUnit* pu = st ? sim.world().tryGet<ProgUnit>(pr.source) : nullptr;
    const lg::PlayerProgress* p = pu ? lg::progressOf(st->perks, pu->player) : nullptr;
    if (!p || pr.program.remaining.size() != fv.flight.modifiers.size()) return;
    // ricochet / fly-through counts grow with the number of times the perk was taken
    for (size_t i = 0; i < fv.perkOf.size(); ++i) {
        if (fv.perkOf[i] < 0) continue;
        const auto& m = fv.flight.modifiers[i];
        if (m.kind != projectile::ProjectileModKind::Ricochet && m.kind != projectile::ProjectileModKind::FlyThrough) continue;
        const int64_t perk = PC.rules->bulletPerks[size_t(fv.perkOf[i])];
        uint32_t n = 0;
        for (auto& o : p->mods) if (o.perk == perk && lg::appliesTo(o, pu->slot)) ++n;
        pr.program.remaining[i] = uint16_t(std::min<uint32_t>(m.count, uint32_t(fv.baseCount[i]) * std::max<uint32_t>(1, n)));
    }
}

void progressionOnShot(Simulation& sim, Entity firer) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    if (!PC.rules->anyNth) return;
    ProgressionStore* st = progressionStore(sim);
    if (ProgUnit* pu = st ? sim.world().tryGet<ProgUnit>(firer) : nullptr) ++pu->shots;
}

int progressionFireCount(Simulation& sim, Entity firer) {
    const ProgressionStore* st = progressionStore(sim);
    if (!st || !sim.world().tryGet<ProgUnit>(firer)) return 1;
    const int64_t n = progressionStatOf(sim, firer, lg::perk_stat::FireCount, 1000);   // milli bullets, like every stat
    return int(std::clamp<int64_t>(n / 1000, 1, 8));
}

bool progressionPausesGameplay(Simulation& sim) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    if (!PC.rules->pauseOnOffer) return false;
    const ProgressionStore* st = progressionStore(sim);
    if (!st) return false;
    for (auto& [player, p] : st->perks.players) if (p.offer.open) return true;
    return false;
}

// ================================================================= hash / save

void hashProgression(Simulation& sim, Hasher& h) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    const ProgressionStore* st = progressionStore(sim);
    if (!st) return;
    h.u64(PC.rules->defsHash); h.u64(PC.rules->configHash);
    h.u64(lg::progressionHash(st->perks));
    h.u64(lg::progressionHash(st->pickups));
    h.u64(lg::progressionHash(st->summons));
    const World& cw = sim.world();
    const auto pus = entitiesByPacked<ProgUnit>(cw);
    h.u32(uint32_t(pus.size()));
    for (Entity e : pus) { const ProgUnit& u = *cw.tryGetConst<ProgUnit>(e); h.u64(e.packed()); h.u32(u.player); h.i32(u.slot); h.u32(u.bearer); if (PC.rules->anyNth) h.u32(u.shots); }
    for (size_t s = 0; s < sideCount<SideProgression>(cw); ++s) h.u32(sideOf<SideProgression>(cw, s).magnet);
    for (size_t s = 0; s < sideCount<SideProgression>(cw); ++s) h.i64(sideOf<SideProgression>(cw, s).kills);
    h.u32(uint32_t(st->orbQueue.size()));
    for (auto& o : st->orbQueue) { h.i64(o.owner); h.i64(o.value); h.v3(o.position); }
}

namespace {
struct ProgUnitRow { uint64_t entity = 0; ProgUnit unit; };   // save stream row: packed handle + component
void io(Archive& a, ProgUnitRow& r) { a(r.entity, r.unit.player, r.unit.slot, r.unit.bearer); }
} // namespace

void ioProgression(Simulation& sim, Archive& a) {
    const ProgressionConfig& PC = rulesOf(sim.world());
    ProgressionStore* st = progressionStore(sim);
    if (!st) { a.fail(); return; }
    World& w = sim.world();
    // magnet / kills are SideProgression components (ECS-only E1.5); the stream keeps the former slot-ordered lists
    auto magnet = gatherSides(w, &SideProgression::magnet);
    auto kills = gatherSides(w, &SideProgression::kills);
    // progression units are ProgUnit components (ECS-only E2.3); the stream keeps the packed-sorted list
    std::vector<ProgUnitRow> units;
    if (a.writing()) for (Entity e : entitiesByPacked<ProgUnit>(w)) units.push_back({e.packed(), w.get<ProgUnit>(e)});
    a(st->perks, st->pickups, st->summons, units, magnet, kills);
    uint32_t n = uint32_t(st->orbQueue.size());
    a(n);
    if (!a.writing()) { if (n > lg::kPickupMaxSpawns) { a.fail(); return; } st->orbQueue.resize(n); }
    for (auto& o : st->orbQueue) a(o.owner, o.value, o.position);
    if (PC.rules->anyNth) for (auto& u : units) a(u.unit.shots);   // everyNth counters (games without such perks: not saved)
    if (!a.writing()) {
        const size_t slots = sim.players().size() + 1;
        bool sorted = std::is_sorted(units.begin(), units.end(), [](const ProgUnitRow& x, const ProgUnitRow& y) { return x.entity < y.entity; });
        for (Entity e : entitiesByPacked<ProgUnit>(w)) w.remove<ProgUnit>(e);
        for (auto& r : units) {
            const Entity e = Entity::fromPacked(r.entity);
            if (!w.alive(e) || w.has<ProgUnit>(e)) { sorted = false; break; }
            w.add<ProgUnit>(e, r.unit);
        }
        if (!lg::valid(st->perks) || !lg::valid(st->pickups) || !lg::valid(st->summons) || !sorted ||
            magnet.size() != slots || kills.size() != slots || !scatterSides(w, std::move(magnet), &SideProgression::magnet) ||
            !scatterSides(w, std::move(kills), &SideProgression::kills)) a.fail();
    }
}

} // namespace aiverse::game
