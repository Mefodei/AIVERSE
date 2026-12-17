#include "Strategic.h"
#include <algorithm>
#include <memory>
#include <stdexcept>
#include "engine/core/Random.h"
#include "engine/sim/Simulation.h"
#include "engine/game/GameCore.h"

namespace aiverse::strategic {

namespace {
[[noreturn]] void fail(const std::string& where, const std::string& what) { throw std::runtime_error("strategic " + where + ": " + what); }
Json str(const std::string& s) { return Json::string(s); }
Json fx(Real v) { return Json::number(v); }
Json raw(Real v) { return Json::number(int64_t(q16(v))); }
Real fromRaw(const Json& j) { return fromQ16(j.integer(0)); }
void setErr(std::string* err, const std::string& s) { if (err) *err = s; }
Json stacksJson(const std::vector<Stack>& v) {
    Json o = Json::object();
    for (auto& s : v) if (s.count > 0) o.set(s.type, Json::number(int64_t(s.count)));
    return o;
}
std::vector<Stack> stacksOf(const Json& j) {
    std::vector<Stack> v;
    for (auto& [t, n] : j.members()) if (n.integer(0) > 0) v.push_back({t, int(n.integer(0))});
    return v;
}
int totalOf(const std::vector<Stack>& units) { int n = 0; for (auto& s : units) n += s.count; return n; }

CampaignState& St(World& w) { return *w.resource<CampaignState>(); }
const CampaignState& St(const World& w) { return *w.resourceConst<CampaignState>(); }

// Fixed visiting orders: provinces by authored index, factions by seat, armies by creation sequence.
std::vector<Entity> provinceList(const World& w) {
    std::vector<std::pair<int, Entity>> v;
    w.eachExistingConst<CampaignProvince>([&](Entity e, const CampaignProvince& p) { v.push_back({p.index, e}); });
    std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<Entity> out;
    for (auto& [i, e] : v) out.push_back(e);
    return out;
}
std::vector<Entity> factionList(const World& w) {   // [0] = kNullEntity (neutral)
    std::vector<Entity> out(size_t(St(w).players) + 1, kNullEntity);
    w.eachExistingConst<CampaignFaction>([&](Entity e, const CampaignFaction& f) { if (f.slot > 0 && size_t(f.slot) < out.size()) out[size_t(f.slot)] = e; });
    return out;
}
std::vector<Entity> armyList(const World& w) {
    std::vector<std::pair<uint64_t, Entity>> v;
    w.eachExistingConst<CampaignArmy>([&](Entity e, const CampaignArmy& a) { v.push_back({a.seq, e}); });
    std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<Entity> out;
    for (auto& [s, e] : v) out.push_back(e);
    return out;
}
const CampaignProvince& provinceOf(const World& w, Entity e) { return *w.tryGetConst<CampaignProvince>(e); }
const CampaignArmy& armyOf(const World& w, Entity e) { return *w.tryGetConst<CampaignArmy>(e); }
int provinceIndex(const World& w, Entity e) { return e.valid() ? provinceOf(w, e).index : -1; }
std::vector<std::string> names(const World& w) {
    std::vector<std::string> out{""};
    for (Entity f : factionList(w)) if (f.valid()) out.push_back(w.tryGetConst<CampaignFaction>(f)->name);
    return out;
}
std::vector<std::vector<Real>> treasuryTable(const World& w) {   // [player][resource], row 0 empty
    const auto fl = factionList(w);
    std::vector<std::vector<Real>> t(fl.size(), std::vector<Real>(St(w).resources.size(), Real{}));
    for (size_t p = 1; p < fl.size(); ++p) if (fl[p].valid()) t[p] = w.tryGetConst<CampaignFaction>(fl[p])->treasury;
    return t;
}
void storeTreasury(World& w, const std::vector<std::vector<Real>>& t) {
    const auto fl = factionList(w);
    for (size_t p = 1; p < fl.size() && p < t.size(); ++p) if (fl[p].valid()) w.get<CampaignFaction>(fl[p]).treasury = t[p];
}
Real& treasuryAt(World& w, int player, int res) { return w.get<CampaignFaction>(factionList(w)[size_t(player)]).treasury[size_t(res)]; }
Army viewOf(const World& w, const CampaignArmy& a) {
    Army v; v.id = a.id; v.owner = a.owner; v.at = provinceIndex(w, a.at); v.movesLeft = a.movesLeft; v.units = a.units;
    return v;
}
int typeIndex(const CampaignState& S, const std::string& id) {
    int i = 0;
    for (auto& [k, v] : S.rules["types"].members()) { if (k == id) return i; ++i; }
    return -1;
}
Real strength(const CampaignState& S, const Army& a) {
    Real s{};
    for (auto& st : a.units) {
        const Json& t = S.rules["types"][st.type];
        const Real hp = t["health"].getFx("max", Real::fromInt(100));
        Real dps{};
        for (auto& wpn : t["weapons"].items()) {
            const Real cd = wpn.getFx("cooldown", Real::fromInt(1));
            dps += wpn.getFx("damage", Real::fromInt(10)) / (cd > Real{} ? cd : Real::fromInt(1));
        }
        s += hp * fxMax(dps, Real::fromRatio(1, 10)) * st.count / 100;
    }
    return s;
}
// first army (creation order) in `province` not owned by ownerNot with units left
Entity armyAt(const World& w, Entity province, int ownerNot) {
    for (Entity e : armyList(w)) {
        const CampaignArmy& a = armyOf(w, e);
        if (a.at == province && a.owner != ownerNot && totalOf(a.units) > 0) return e;
    }
    return kNullEntity;
}
Entity armyById(const World& w, int id) {
    for (Entity e : armyList(w)) if (armyOf(w, e).id == id) return e;
    return kNullEntity;
}
Entity newEntity(World& w) { return w.create(); }

void autoResolve(const CampaignState& S, Army& a, Army& d, BattleReport& r) {
    // Lanchester square law: the stronger side wins with sqrt(1 - (weak/strong)^2) of its army
    const Real sa = strength(S, a), sd = strength(S, d);
    Army& win = sa > sd ? a : d;
    Army& lose = sa > sd ? d : a;
    const Real sw = fxMax(strength(S, win), Real::fromRatio(1, 100));
    const Real ratio = fxMin(Real::fromInt(1), strength(S, lose) / sw);
    const Real keep = fxSqrt(fxMax(Real{}, Real::fromInt(1) - ratio * ratio));
    int left = 0;
    for (auto& s : win.units) { s.count = int((Real::fromInt(s.count) * keep).floorInt()); left += s.count; }
    if (left == 0 && !win.units.empty()) win.units[0].count = 1;
    for (auto& s : lose.units) s.count = 0;
    r.winner = win.owner;
}

Json battleMapOf(const CampaignState& S, const std::vector<std::string>& names, const Army& att, const Army& def, const Json& terrain) {
    const int w = S.battleW, h = S.battleH;
    Json m = Json::object();
    Json size = Json::array(); size.push(Json::number(int64_t(w))); size.push(Json::number(int64_t(h)));
    m.set("size", size);
    Json players = Json::array();
    Json p1 = Json::object(); p1.set("name", str(names[size_t(att.owner)])); p1.set("team", Json::number(int64_t(1))); players.push(p1);
    Json p2 = Json::object(); p2.set("name", str(names[size_t(def.owner)])); p2.set("team", Json::number(int64_t(2))); players.push(p2);
    m.set("players", players);
    if (terrain.isObject()) m.set("terrain", terrain);
    else {
        Json rows = Json::array();
        for (int y = 0; y < h; ++y) rows.push(str(std::string(size_t(w), '.')));
        Json t = Json::object(); t.set("rows", rows);
        m.set("terrain", t);
    }
    Json ents = Json::array();
    auto place = [&](const Army& a, int slot, bool left) {
        int k = 0;
        const int perCol = std::max(1, (h - 4) * 2 / 3);
        for (auto& s : a.units)
            for (int i = 0; i < s.count; ++i, ++k) {
                const int col = k / perCol, row = k % perCol;
                const Real x = Real::fromInt(left ? 4 + col * 2 : w - 5 - col * 2) + Real::fromRatio(1, 2);
                const Real y = Real::fromInt(2) + Real::fromRatio(3, 2) * row;
                Json e = Json::object();
                e.set("type", str(s.type));
                e.set("owner", Json::number(int64_t(slot)));
                Json pos = Json::array(); pos.push(fx(x)); pos.push(fx(y));
                e.set("pos", pos);
                ents.push(e);
            }
    };
    place(att, 1, true);
    place(def, 2, false);
    m.set("entities", ents);
    return m;
}


void simulate(const CampaignState& S, Army& a, Army& d, BattleReport& r, const std::vector<std::string>& names, const Json& terrain) {
    Json rules = S.rules;
    Json v = Json::object();
    v.set("mode", str("score")); v.set("seconds", Json::number(int64_t(100000))); v.set("keyLoses", Json::fromBool(false));
    rules.set("victory", v);
    const Json map = battleMapOf(S, names, a, d, terrain);
    SimConfig cfg;
    cfg.seed = S.seed ^ (uint64_t(S.turn) * 1000003ull) ^ (uint64_t(r.province) * 7919ull);
    Simulation sim(cfg, std::make_unique<game::GameCore>());
    sim.setup(rules, map);
    auto& mod = sim.module().as<game::GameCore>();
    World& w = sim.world();
    auto alive = [&](uint8_t side) {
        int n = 0;
        w.each<game::Unit, Owner>([&](Entity, game::Unit& u, Owner& o) { if (o.player == side && u.hp > Real{}) ++n; });
        return n;
    };
    const int ticks = S.battleSeconds * int(sim.tickRate());
    for (int i = 0; i < ticks && alive(1) > 0 && alive(2) > 0; ++i) {
        if (i % int(sim.tickRate()) == 0) {   // every second: idle fighters attack-move to the nearest enemy
            for (uint8_t side = 1; side <= 2; ++side) {
                std::vector<Vec3> foes;
                w.each<game::Unit, Owner, Transform>([&](Entity, game::Unit& u, Owner& o, Transform& t) { if (o.player != side && o.player != 0 && u.hp > Real{}) foes.push_back(t.pos); });
                if (foes.empty()) continue;
                w.each<game::Unit, Owner, Transform>([&](Entity e, game::Unit& u, Owner& o, Transform& t) {
                    if (o.player != side || u.hp <= Real{}) return;
                    auto* ord = w.tryGet<game::Orders>(e);
                    auto* c = w.tryGet<game::Combat>(e);
                    if ((ord && !ord->queue.empty()) || (c && w.alive(c->target))) return;
                    Vec3 best = foes[0];
                    for (auto& f : foes) if ((f - t.pos).xz().lengthSq() < (best - t.pos).xz().lengthSq()) best = f;
                    Command cmd; cmd.player = side; cmd.type = game::kCmdAttack; cmd.units = {e}; cmd.point = best;
                    sim.submit(cmd);
                });
            }
        }
        sim.step();
    }
    (void)mod;
    auto survivors = [&](uint8_t side, Army& army) {
        for (auto& s : army.units) s.count = 0;
        w.each<game::Unit, Owner>([&](Entity, game::Unit& u, Owner& o) {
            if (o.player != side || u.hp <= Real{}) return;
            const std::string& id = mod.rules().types[u.type].id;
            for (auto& s : army.units) if (s.type == id) { ++s.count; return; }
            army.units.push_back({id, 1});
        });
    };
    survivors(1, a);
    survivors(2, d);
    const int na = a.total(), nd = d.total();
    r.winner = na > 0 && nd == 0 ? a.owner : nd > 0 && na == 0 ? d.owner : (strength(S, a) > strength(S, d) ? a.owner : d.owner);
    // both sides standing at the time limit: the weaker one retreats beaten (loses its army)
    if (na > 0 && nd > 0) { Army& lose = r.winner == a.owner ? d : a; for (auto& s : lose.units) s.count = 0; }
    r.simulated = true;
}


void fight(World& w, Entity ae, Entity de) {
    const CampaignState& S = St(w);
    Army a = viewOf(w, armyOf(w, ae)), d = viewOf(w, armyOf(w, de));
    BattleReport r;
    r.turn = S.turn; r.province = d.at; r.attacker = a.owner; r.defender = d.owner;
    r.attackerBefore = a.units; r.defenderBefore = d.units;
    if (S.battleMode == "simulate") simulate(S, a, d, r, names(w), provinceOf(w, armyOf(w, de).at).terrain); else autoResolve(S, a, d, r);
    r.attackerAfter = a.units; r.defenderAfter = d.units;
    w.get<CampaignArmy>(ae).units = a.units;
    w.get<CampaignArmy>(de).units = d.units;
    St(w).battles.push_back(r);
}

enum class Entry : uint8_t { Denied, Transit, Conquer };
Entry provinceEntry(const World& w, int player, int province) {
    const CampaignState& S = St(w);
    const auto pl = provinceList(w);
    if (player <= 0 || player > S.players || province < 0 || size_t(province) >= pl.size()) return Entry::Denied;
    if (!S.diplomacy) return Entry::Conquer;
    const Entity pe = pl[size_t(province)];
    const auto host = provinceOf(w, pe).owner;
    const bool foreign = host > 0 && host != player;
    bool transit = foreign && S.diplomacy->passage(player, host);
    if (foreign && !transit && S.diplomacy->protects(player, host, S.turn)) return Entry::Denied;
    bool friendlyGuest = false, hostileGuest = false;
    for (Entity e : armyList(w)) {
        const CampaignArmy& a = armyOf(w, e);
        if (a.at != pe || totalOf(a.units) <= 0 || a.owner == player) continue;
        if (S.diplomacy->passage(player, a.owner)) friendlyGuest = true;
        else if (S.diplomacy->protects(player, a.owner, S.turn)) return Entry::Denied;
        else hostileGuest = true;
    }
    // Never use passage to attack a third party or claim a protected border.
    if (transit) return hostileGuest ? Entry::Denied : Entry::Transit;
    if (friendlyGuest) return host == player && !hostileGuest ? Entry::Transit : Entry::Denied;
    return Entry::Conquer;
}
CampaignDiplomacy::Facts diplomacyFacts(const World& w) {
    const CampaignState& S = St(w);
    CampaignDiplomacy::Facts facts;
    const auto table = treasuryTable(w);
    for (int p = 1; p <= S.players; ++p) {
        int64_t units = 0, land = 0, economy = 0;
        for (Entity e : armyList(w)) {
            const CampaignArmy& a = armyOf(w, e);
            if (a.owner == p) for (const auto& stack : a.units) units = std::min<int64_t>(1000000, units + std::max(0, stack.count));
        }
        for (Entity e : provinceList(w)) if (provinceOf(w, e).owner == p) ++land;
        for (const auto& stock : table[size_t(p)]) economy = std::min<int64_t>(1000000, economy + std::clamp<int64_t>(stock.floorInt(), 0, 1000000));
        facts.emplace(int64_t(p), dip::FactionFacts{int64_t(p), units, economy, land,
            (land > 0 || units > 0) && S.diplomacy && S.diplomacy->autonomous.contains(int64_t(p))});
    }
    return facts;
}
std::set<CampaignDiplomacy::Pair> tradeRoutes(const World& w) {
    std::set<CampaignDiplomacy::Pair> routes;
    for (Entity e : provinceList(w)) {
        const CampaignProvince& p = provinceOf(w, e);
        if (p.owner > 0)
            for (Entity nb : p.adj) {
                const auto b = provinceOf(w, nb).owner;
                if (b > 0 && b != p.owner) routes.insert(dip::pairKey(p.owner, b));
            }
    }
    return routes;
}
bool advanceDiplomacy(World& w, int round) {
    CampaignState& S = St(w);
    if (!S.diplomacy) return true;
    const auto facts = diplomacyFacts(w); const auto routes = tradeRoutes(w);
    auto next = *S.diplomacy;
    auto money = treasuryTable(w);
    if (!next.advance(uint32_t(round), facts, routes, S.resources, money)) return false;
    // Symmetric, authored commerce income once per connected pact per round;
    // not a payment taken from the other faction's wallet. No route, no income.
    for (const auto& pair : routes) {
        if (!next.has(pair.first, pair.second, dip::Treaty::TradePact) || next.has(pair.first, pair.second, dip::Treaty::War)) continue;
        for (const auto& [res, amount] : next.tradeIncome) {
            const auto found = std::find(S.resources.begin(), S.resources.end(), res);
            if (found == S.resources.end()) return false;
            const size_t index = size_t(found - S.resources.begin());
            const auto credit = Real::fromInt(amount);
            for (auto p : {pair.first, pair.second}) {
                auto& stock = money[size_t(p)][index];
                if (q16(stock) > INT64_MAX - q16(credit)) return false;
                stock += credit;
            }
        }
    }
    // Commit the policy and income together, before the next player's ordinary
    // income stage; a failed policy or overflow cannot pay one party alone.
    *S.diplomacy = std::move(next); storeTreasury(w, money); return true;
}
void checkWinner(World& w) {
    CampaignState& S = St(w);
    std::vector<int> standing;
    for (int p = 1; p <= S.players; ++p) {
        bool has = false;
        for (Entity e : provinceList(w)) if (provinceOf(w, e).owner == p) has = true;
        for (Entity e : armyList(w)) { const CampaignArmy& a = armyOf(w, e); if (a.owner == p && totalOf(a.units) > 0) has = true; }
        if (has) standing.push_back(p);
    }
    if (standing.size() == 1) S.winner = standing[0];
}
} // namespace

CampaignState& campaignState(StrategicGame& g) { return St(g.world); }
const CampaignState& campaignState(const StrategicGame& g) { return St(g.world); }
int campaignCurrent(const StrategicGame& g) { return St(g.world).current; }
int campaignTurn(const StrategicGame& g) { return St(g.world).turn; }
int campaignWinner(const StrategicGame& g) { return St(g.world).winner; }
const std::vector<BattleReport>& campaignBattles(const StrategicGame& g) { return St(g.world).battles; }

int campaignFindProvince(const StrategicGame& g, const std::string& id) {
    for (Entity e : provinceList(g.world)) { const CampaignProvince& p = provinceOf(g.world, e); if (p.id == id) return p.index; }
    return -1;
}

std::vector<Province> campaignProvinces(const StrategicGame& g) {
    std::vector<Province> out;
    for (Entity e : provinceList(g.world)) {
        const CampaignProvince& p = provinceOf(g.world, e);
        Province v; v.id = p.id; v.name = p.name; v.owner = p.owner; v.income = p.income; v.terrain = p.terrain; v.x = p.x; v.y = p.y;
        for (Entity nb : p.adj) v.adj.push_back(provinceIndex(g.world, nb));
        out.push_back(std::move(v));
    }
    return out;
}
std::vector<Army> campaignArmies(const StrategicGame& g) {
    std::vector<Army> out;
    for (Entity e : armyList(g.world)) out.push_back(viewOf(g.world, armyOf(g.world, e)));
    return out;
}

Real campaignTreasury(const StrategicGame& g, int player, int res) {
    const World& w = g.world;
    const auto fl = factionList(w);
    if (player <= 0 || size_t(player) >= fl.size() || !fl[size_t(player)].valid()) return Real{};
    const auto& t = w.tryGetConst<CampaignFaction>(fl[size_t(player)])->treasury;
    if (res < 0 || size_t(res) >= t.size()) return Real{};
    return t[size_t(res)];
}

StrategicGame campaignCreate(const Json& def, const Json& rules, uint64_t seed) {
    StrategicGame g;
    World& w = g.world;
    CampaignState& S = w.setResource<CampaignState>();
    S.rules = rules;
    S.seed = def.has("seed") ? uint64_t(def.getInt("seed")) : seed;
    for (auto& [id, r] : rules["resources"].members()) { (void)r; S.resources.push_back(id); }
    auto resIndex = [&](const std::string& where, const std::string& id) {
        for (size_t i = 0; i < S.resources.size(); ++i) if (S.resources[i] == id) return int(i);
        fail(where, "unknown resource '" + id + "'");
    };
    // players (faction entities, by seat)
    const Json& ps = def["players"];
    if (!ps.isArray() || ps.size() < 2) fail("players", "needs at least two players");
    S.players = int(ps.size());
    const size_t np = ps.size() + 1;
    for (size_t pi = 1; pi < np; ++pi) {
        const Json& p = ps[pi - 1];
        CampaignFaction f;
        f.slot = int(pi);
        f.name = p.getStr("name", "Player " + std::to_string(pi));
        f.treasury.assign(S.resources.size(), Real{});
        for (auto& [res, n] : def["start"].members()) f.treasury[size_t(resIndex("start", res))] = n.fx();
        for (auto& [res, n] : p["resources"].members()) f.treasury[size_t(resIndex("players.resources", res))] = n.fx();
        if (def.has("treasuryRaw") && pi - 1 < def["treasuryRaw"].size())
            for (size_t r = 0; r < S.resources.size() && r < def["treasuryRaw"][pi - 1].size(); ++r) f.treasury[r] = fromRaw(def["treasuryRaw"][pi - 1][r]);
        w.add<CampaignFaction>(newEntity(w), std::move(f));
    }
    // provinces
    std::vector<Entity> pl;
    auto find = [&](const std::string& id) {
        for (Entity e : pl) if (provinceOf(w, e).id == id) return e;
        return kNullEntity;
    };
    for (auto& pj : def["provinces"].items()) {
        CampaignProvince p;
        p.index = int(pl.size());
        p.id = pj.getStr("id");
        if (p.id.empty()) fail("provinces", "every province needs an id");
        if (find(p.id).valid()) fail("provinces", "duplicate id '" + p.id + "'");
        p.name = pj.getStr("name", p.id);
        p.owner = int(pj.getInt("owner", 0));
        if (p.owner < 0 || size_t(p.owner) >= np) fail("province '" + p.id + "'", "owner must be 0.." + std::to_string(np - 1));
        for (auto& [res, n] : pj["income"].members()) p.income.push_back({resIndex("province '" + p.id + "' income", res), n.fx()});
        p.terrain = pj["terrain"];
        if (pj["pos"].isArray()) { p.x = pj["pos"][size_t(0)].fx(); p.y = pj["pos"][size_t(1)].fx(); }
        const Entity e = newEntity(w);
        w.add<CampaignProvince>(e, std::move(p));
        pl.push_back(e);
    }
    if (pl.empty()) fail("provinces", "no provinces");
    size_t pi = 0;
    for (auto& pj : def["provinces"].items()) {
        for (auto& a : pj["adj"].items()) {
            const Entity j = find(a.str());
            if (!j.valid()) fail("province '" + provinceOf(w, pl[pi]).id + "' adj", "unknown province '" + a.str() + "'");
            auto add = [&](Entity x, Entity y) { auto& v = w.get<CampaignProvince>(x).adj; if (std::find(v.begin(), v.end(), y) == v.end()) v.push_back(y); };
            add(pl[pi], j);
            add(j, pl[pi]);
        }
        ++pi;
    }
    for (Entity e : pl) {
        auto& adj = w.get<CampaignProvince>(e).adj;
        std::sort(adj.begin(), adj.end(), [&](Entity a, Entity b) { return provinceIndex(w, a) < provinceIndex(w, b); });
    }
    // recruitable types and their cost (default: the type's cost in rules.json)
    auto costOf = [&](const std::string& t, const Json& c) {
        std::vector<std::pair<int, Real>> v;
        for (auto& [res, n] : c.members()) {
            if (res == "time" || res == "supply") continue;
            v.push_back({resIndex("recruit '" + t + "'", res), n.fx()});
        }
        return v;
    };
    if (def["recruit"].isObject()) {
        for (auto& [t, c] : def["recruit"].members()) {
            if (typeIndex(S, t) < 0) fail("recruit", "unknown type '" + t + "'");
            S.recruitCost.push_back({t, costOf(t, c.isObject() && c.size() > 0 ? c : rules["types"][t]["cost"])});
        }
    }
    S.movesPerTurn = int(def.getInt("movesPerTurn", 1));
    // armies
    for (auto& aj : def["armies"].items()) {
        CampaignArmy a;
        a.seq = S.nextSeq++;
        a.id = int(aj.getInt("id", 0));
        if (a.id == 0) a.id = S.nextArmy;
        S.nextArmy = std::max(S.nextArmy, a.id + 1);
        a.owner = int(aj.getInt("owner", 0));
        if (a.owner <= 0 || size_t(a.owner) >= np) fail("armies", "owner must be 1.." + std::to_string(np - 1));
        a.at = find(aj.getStr("at"));
        if (!a.at.valid()) fail("armies", "unknown province '" + aj.getStr("at") + "'");
        a.units = stacksOf(aj["units"]);
        for (auto& s : a.units) if (typeIndex(S, s.type) < 0) fail("armies", "unknown type '" + s.type + "'");
        a.movesLeft = int(aj.getInt("movesLeft", S.movesPerTurn));
        w.add<CampaignArmy>(newEntity(w), std::move(a));
    }
    if (const Json& b = def["battle"]; b.isObject()) {
        S.battleMode = b.getStr("mode", S.battleMode);
        if (S.battleMode != "auto" && S.battleMode != "simulate") fail("battle.mode", "expected auto or simulate");
        S.battleSeconds = int(b.getInt("seconds", S.battleSeconds));
        if (b["size"].isArray()) { S.battleW = int(b["size"][size_t(0)].integer(48)); S.battleH = int(b["size"][size_t(1)].integer(32)); }
    }
    S.turn = int(def.getInt("turn", 1));
    S.current = int(def.getInt("current", 1));
    S.winner = int(def.getInt("winner", 0));
    S.nextArmy = std::max(S.nextArmy, int(def.getInt("nextArmy", 1)));
    if (def.has("diplomacy")) {
        S.diplomacy = CampaignDiplomacy::read(def["diplomacy"], int(np) - 1, S.turn);
        if (!S.diplomacy->validResources(S.resources)) fail("diplomacy", "unknown payment resource");
        for (const auto& [res, amount] : S.diplomacy->tradeIncome) {
            (void)amount; (void)resIndex("diplomacy.tradeIncome", res);
        }
    }
    for (auto& bj : def["battles"].items()) {
        BattleReport r;
        r.turn = int(bj.getInt("turn")); r.province = provinceIndex(w, find(bj.getStr("province")));
        r.attacker = int(bj.getInt("attacker")); r.defender = int(bj.getInt("defender")); r.winner = int(bj.getInt("winner"));
        r.simulated = bj.getBool("simulated");
        r.attackerBefore = stacksOf(bj["attackerBefore"]); r.defenderBefore = stacksOf(bj["defenderBefore"]);
        r.attackerAfter = stacksOf(bj["attackerAfter"]); r.defenderAfter = stacksOf(bj["defenderAfter"]);
        S.battles.push_back(r);
    }
    return g;
}

StrategicGame campaignFromJson(const Json& state, const Json& rules) { return campaignCreate(state, rules); }

Json campaignToJson(const StrategicGame& g) {
    const World& w = g.world;
    const CampaignState& S = St(w);
    Json j = Json::object();
    j.set("seed", Json::number(int64_t(S.seed)));
    j.set("turn", Json::number(int64_t(S.turn)));
    j.set("current", Json::number(int64_t(S.current)));
    j.set("winner", Json::number(int64_t(S.winner)));
    j.set("nextArmy", Json::number(int64_t(S.nextArmy)));
    j.set("movesPerTurn", Json::number(int64_t(S.movesPerTurn)));
    Json ps = Json::array(), tr = Json::array();
    for (Entity fe : factionList(w)) {
        if (!fe.valid()) continue;
        const CampaignFaction& f = *w.tryGetConst<CampaignFaction>(fe);
        Json pj = Json::object();
        pj.set("name", str(f.name));
        Json res = Json::object();
        Json rawRow = Json::array();
        for (size_t r = 0; r < S.resources.size(); ++r) { res.set(S.resources[r], fx(f.treasury[r])); rawRow.push(raw(f.treasury[r])); }
        pj.set("resources", res);
        ps.push(pj);
        tr.push(rawRow);
    }
    j.set("players", ps);
    j.set("treasuryRaw", tr);
    Json pv = Json::array();
    for (Entity e : provinceList(w)) {
        const CampaignProvince& p = provinceOf(w, e);
        Json pj = Json::object();
        pj.set("id", str(p.id));
        if (p.name != p.id) pj.set("name", str(p.name));
        pj.set("owner", Json::number(int64_t(p.owner)));
        Json adj = Json::array();
        for (Entity a : p.adj) adj.push(str(provinceOf(w, a).id));
        pj.set("adj", adj);
        if (!p.income.empty()) {
            Json inc = Json::object();
            for (auto& [r, n] : p.income) inc.set(S.resources[size_t(r)], fx(n));
            pj.set("income", inc);
        }
        if (q16(p.x) || q16(p.y)) { Json pos = Json::array(); pos.push(fx(p.x)); pos.push(fx(p.y)); pj.set("pos", pos); }
        if (!p.terrain.isNull()) pj.set("terrain", p.terrain);
        pv.push(pj);
    }
    j.set("provinces", pv);
    Json ar = Json::array();
    for (Entity e : armyList(w)) {
        const CampaignArmy& a = armyOf(w, e);
        Json aj = Json::object();
        aj.set("id", Json::number(int64_t(a.id)));
        aj.set("owner", Json::number(int64_t(a.owner)));
        aj.set("at", str(provinceOf(w, a.at).id));
        aj.set("movesLeft", Json::number(int64_t(a.movesLeft)));
        aj.set("units", stacksJson(a.units));
        aj.set("strength", fx(strength(S, viewOf(w, a))));
        ar.push(aj);
    }
    j.set("armies", ar);
    if (!S.recruitCost.empty()) {
        Json rc = Json::object();
        for (auto& [t, c] : S.recruitCost) {
            Json cj = Json::object();
            for (auto& [r, n] : c) cj.set(S.resources[size_t(r)], fx(n));
            rc.set(t, cj);
        }
        j.set("recruit", rc);
    }
    Json b = Json::object();
    b.set("mode", str(S.battleMode));
    b.set("seconds", Json::number(int64_t(S.battleSeconds)));
    Json sz = Json::array(); sz.push(Json::number(int64_t(S.battleW))); sz.push(Json::number(int64_t(S.battleH)));
    b.set("size", sz);
    j.set("battle", b);
    const auto pl = provinceList(w);
    Json bl = Json::array();
    for (auto& r : S.battles) {
        Json rj = Json::object();
        rj.set("turn", Json::number(int64_t(r.turn)));
        rj.set("province", str(r.province >= 0 ? provinceOf(w, pl[size_t(r.province)]).id : ""));
        rj.set("attacker", Json::number(int64_t(r.attacker)));
        rj.set("defender", Json::number(int64_t(r.defender)));
        rj.set("winner", Json::number(int64_t(r.winner)));
        rj.set("simulated", Json::fromBool(r.simulated));
        rj.set("attackerBefore", stacksJson(r.attackerBefore)); rj.set("defenderBefore", stacksJson(r.defenderBefore));
        rj.set("attackerAfter", stacksJson(r.attackerAfter)); rj.set("defenderAfter", stacksJson(r.defenderAfter));
        bl.push(rj);
    }
    j.set("battles", bl);
    if (S.diplomacy) j.set("diplomacy", S.diplomacy->json());
    return j;
}

uint64_t campaignChecksum(const StrategicGame& g) {
    const std::string s = campaignToJson(g).dump(0);
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
    return h;
}

Json campaignBattleMap(const StrategicGame& g, const Army& att, const Army& def, int province) {
    const World& w = g.world;
    const auto pl = provinceList(w);
    const Json none;
    return battleMapOf(St(w), names(w), att, def, province >= 0 && size_t(province) < pl.size() ? provinceOf(w, pl[size_t(province)]).terrain : none);
}

bool campaignMayEnterProvince(const StrategicGame& g, int player, int province) {
    return provinceEntry(g.world, player, province) != Entry::Denied;
}
bool campaignMayConquerProvince(const StrategicGame& g, int player, int province) {
    return provinceEntry(g.world, player, province) == Entry::Conquer;
}
bool campaignCanBotPlay(const StrategicGame& g, int player) {
    const CampaignState& S = St(g.world);
    return !S.diplomacy || S.diplomacy->autonomous.contains(player);
}
Json campaignDiplomacyView(const StrategicGame& g) {
    const World& w = g.world;
    const CampaignState& S = St(w);
    const auto& diplomacy_ = S.diplomacy;
    const int turn_ = S.turn;
    const auto& resources_ = S.resources;
    const std::vector<std::string> playerNames_ = names(w);
    auto out=Json::object();out.set("enabled",Json::fromBool(bool(diplomacy_)));
    if(!diplomacy_)return out;
    const auto facts=diplomacyFacts(w);const auto routes=tradeRoutes(w);
    const dip::DiplomacyConfig config;
    auto pairs=Json::array(),factions=Json::array(),resources=Json::array();
    for(const auto& name:resources_)resources.push(Json::string(name));
    for(const auto& [id,f]:facts){
        auto row=Json::object();
        row.set("id",Json::number(id));row.set("name",Json::string(playerNames_[size_t(id)]));
        row.set("active",Json::fromBool(CampaignDiplomacy::active(facts,id)));
        row.set("ai",Json::fromBool(f.ai));row.set("military",Json::number(f.military));
        row.set("territory",Json::number(f.territory));row.set("economy",Json::number(f.economy));
        factions.push(std::move(row));
    }
    for(const auto& [a,fa]:facts)for(const auto& [b,fb]:facts){
        (void)fa;(void)fb;if(a>=b)continue;
        auto row=Json::object(),treaties=Json::array();
        row.set("a",Json::number(a));row.set("b",Json::number(b));
        row.set("relation",Json::number(dip::relation(diplomacy_->state,config,a,b)));
        row.set("route",Json::fromBool(routes.contains(dip::pairKey(a,b))));
        row.set("protected",Json::fromBool(diplomacy_->protects(int(a),int(b),turn_)));
        row.set("passage",Json::fromBool(diplomacy_->passage(int(a),int(b))));
        row.set("canWar",Json::fromBool(diplomacy_->canWar(a,b,uint32_t(turn_))));
        if(const auto it=diplomacy_->state.pairs.find(dip::pairKey(a,b));it!=diplomacy_->state.pairs.end()){
            row.set("truceUntil",Json::number(int64_t(it->second.truceUntil)));
            for(const auto& [t,round]:it->second.treaties){
                auto term=Json::object();term.set("kind",Json::string(CampaignDiplomacy::treatyName(t)));
                term.set("since",Json::number(int64_t(round)));
                term.set("canBreak",Json::fromBool(diplomacy_->canBreak(a,b,t,uint32_t(turn_))));
                treaties.push(std::move(term));
            }
        }
        row.set("treaties",std::move(treaties));pairs.push(std::move(row));
    }
    out.set("factions",std::move(factions));out.set("resources",std::move(resources));
    out.set("pairs",std::move(pairs));out.set("terms",diplomacy_->json());return out;
}

bool campaignDiplomaticOrder(StrategicGame& g, int player, const Json& order, std::string* err) {
    World& w = g.world;
    CampaignState& S = St(w);
    if (S.winner || player != S.current || !S.diplomacy) {
        setErr(err, "diplomacy requires the current seat of an active diplomatic campaign"); return false;
    }
    auto money = treasuryTable(w);
    if (!S.diplomacy->request(player, order, uint32_t(S.turn), diplomacyFacts(w), tradeRoutes(w), S.resources, money)) {
        setErr(err, "diplomatic request not permitted, expired, or conflicts with current terms"); return false;
    }
    storeTreasury(w, money);
    return true;
}

bool campaignMove(StrategicGame& g, int player, int army, int to, std::string* err) {
    World& w = g.world;
    CampaignState& S = St(w);
    if (S.winner) { setErr(err, "the campaign is over"); return false; }
    if (player != S.current) { setErr(err, "not your turn"); return false; }
    const Entity ae = armyById(w, army);
    if (!ae.valid() || armyOf(w, ae).owner != player) { setErr(err, "no such army of yours"); return false; }
    const auto pl = provinceList(w);
    if (to < 0 || size_t(to) >= pl.size()) { setErr(err, "unknown province"); return false; }
    const Entity toE = pl[size_t(to)];
    const auto& adj = provinceOf(w, armyOf(w, ae).at).adj;
    if (std::find(adj.begin(), adj.end(), toE) == adj.end()) { setErr(err, "not adjacent"); return false; }
    if (armyOf(w, ae).movesLeft <= 0) { setErr(err, "no moves left this turn"); return false; }
    const auto entry = provinceEntry(w, player, to);
    if (entry == Entry::Denied) { setErr(err, "province or army protected by diplomacy"); return false; }
    w.get<CampaignArmy>(ae).movesLeft--;
    const Entity de = entry == Entry::Transit ? kNullEntity : armyAt(w, toE, player);
    if (entry == Entry::Transit) {
        w.get<CampaignArmy>(ae).at = toE;   // no battle and no owner change for peaceful passage
    } else if (de.valid()) {
        fight(w, ae, de);
        if (totalOf(armyOf(w, ae).units) > 0 && totalOf(armyOf(w, de).units) == 0 &&
            (!S.diplomacy || !armyAt(w, toE, player).valid())) { w.get<CampaignArmy>(ae).at = toE; w.get<CampaignProvince>(toE).owner = player; }
    } else {
        w.get<CampaignArmy>(ae).at = toE;
        w.get<CampaignProvince>(toE).owner = player;
    }
    // merge own armies standing together, drop empty ones (creation order kept)
    for (Entity e : armyList(w)) if (totalOf(armyOf(w, e).units) == 0) w.destroy(e);
    std::vector<Entity> list = armyList(w);
    for (size_t i = 0; i < list.size(); ++i)
        for (size_t j = i + 1; j < list.size();) {
            const CampaignArmy& b = armyOf(w, list[j]);
            CampaignArmy& a = w.get<CampaignArmy>(list[i]);
            if (b.owner == a.owner && b.at == a.at) {
                for (auto& s : b.units) {
                    bool found = false;
                    for (auto& t : a.units) if (t.type == s.type) { t.count += s.count; found = true; }
                    if (!found) a.units.push_back(s);
                }
                a.movesLeft = std::min(a.movesLeft, b.movesLeft);
                w.destroy(list[j]);
                list.erase(list.begin() + std::ptrdiff_t(j));
            } else ++j;
        }
    checkWinner(w);
    return true;
}

bool campaignRecruit(StrategicGame& g, int player, int province, const std::string& type, int count, std::string* err) {
    World& w = g.world;
    CampaignState& S = St(w);
    if (S.winner) { setErr(err, "the campaign is over"); return false; }
    if (player != S.current) { setErr(err, "not your turn"); return false; }
    const auto pl = provinceList(w);
    if (province < 0 || size_t(province) >= pl.size() || provinceOf(w, pl[size_t(province)]).owner != player) { setErr(err, "not your province"); return false; }
    if (count <= 0) { setErr(err, "count must be > 0"); return false; }
    const std::vector<std::pair<int, Real>>* cost = nullptr;
    for (auto& [t, c] : S.recruitCost) if (t == type) cost = &c;
    if (!cost) { setErr(err, "'" + type + "' can't be recruited (campaign \"recruit\")"); return false; }
    for (auto& [r, n] : *cost) if (treasuryAt(w, player, r) < n * count) { setErr(err, "not enough " + S.resources[size_t(r)]); return false; }
    for (auto& [r, n] : *cost) treasuryAt(w, player, r) -= n * count;
    const Entity pe = pl[size_t(province)];
    for (Entity e : armyList(w)) {
        CampaignArmy& a = w.get<CampaignArmy>(e);
        if (a.owner == player && a.at == pe) {
            for (auto& s : a.units) if (s.type == type) { s.count += count; return true; }
            a.units.push_back({type, count});
            return true;
        }
    }
    CampaignArmy a;
    a.seq = S.nextSeq++;
    a.id = S.nextArmy++; a.owner = player; a.at = pe; a.movesLeft = 0;
    a.units.push_back({type, count});
    w.add<CampaignArmy>(newEntity(w), std::move(a));
    return true;
}

bool campaignEndTurn(StrategicGame& g, int player, std::string* err) {
    World& w = g.world;
    CampaignState& S = St(w);
    if (S.winner) { setErr(err, "the campaign is over"); return false; }
    if (player != S.current) { setErr(err, "not your turn"); return false; }
    const int np = S.players;
    for (int k = 1; k <= np; ++k) {
        const int next = (S.current - 1 + k) % np + 1;
        bool has = false;
        for (Entity e : provinceList(w)) if (provinceOf(w, e).owner == next) has = true;
        for (Entity e : armyList(w)) if (armyOf(w, e).owner == next) has = true;
        if (!has) continue;
        if (next <= S.current) {
            if (S.turn == INT32_MAX || !advanceDiplomacy(w, S.turn + 1)) { setErr(err, "diplomacy round refused"); return false; }
            ++S.turn;
        }
        S.current = next;
        break;
    }
    for (Entity e : provinceList(w)) {
        const CampaignProvince& pr = provinceOf(w, e);
        if (pr.owner == S.current) for (auto& [r, n] : pr.income) treasuryAt(w, S.current, r) += n;
    }
    for (Entity e : armyList(w)) if (armyOf(w, e).owner == S.current) w.get<CampaignArmy>(e).movesLeft = S.movesPerTurn;
    checkWinner(w);
    return true;
}

// ---------------------------------------------------------------- strategic AI

void campaignBotTurn(StrategicGame& g, int player) {
    World& w = g.world;
    const CampaignState& S = St(w);
    if (S.winner || player != S.current || !campaignCanBotPlay(g, player)) return;
    // recruit: the cheapest unit, as many as affordable (up to 10), in an owned province next to an enemy
    if (!S.recruitCost.empty()) {
        const auto pv = campaignProvinces(g);
        int where = -1;
        for (size_t i = 0; i < pv.size() && where < 0; ++i) {
            if (pv[i].owner != player) continue;
            for (int a : pv[i].adj) if (pv[size_t(a)].owner != player && campaignMayConquerProvince(g, player, a)) { where = int(i); break; }
        }
        for (size_t i = 0; i < pv.size() && where < 0; ++i) if (pv[i].owner == player) where = int(i);
        if (where >= 0) {
            size_t best = 0; Real bestCost{};
            for (size_t k = 0; k < S.recruitCost.size(); ++k) {
                Real c{};
                for (auto& [r, n] : S.recruitCost[k].second) c += n;
                if (k == 0 || c < bestCost) { best = k; bestCost = c; }
            }
            int n = 10;
            for (auto& [r, c] : S.recruitCost[best].second)
                if (c > Real{}) n = std::min(n, int((campaignTreasury(g, player, r) / c).floorInt()));
            if (n > 0) campaignRecruit(g, player, where, S.recruitCost[best].first, n);
        }
    }
    // armies: attack a weaker neighbour army, else take an undefended neighbour, else step towards the enemy
    std::vector<int> ids;
    for (auto& a : campaignArmies(g)) if (a.owner == player) ids.push_back(a.id);
    for (int id : ids) {
        for (int guard = 0; guard < 4; ++guard) {
            const auto armies = campaignArmies(g);
            const auto pv = campaignProvinces(g);
            auto armyIndexAt = [&](int province, int ownerNot) {
                for (size_t i = 0; i < armies.size(); ++i)
                    if (armies[i].at == province && armies[i].owner != ownerNot && armies[i].total() > 0) return int(i);
                return -1;
            };
            int ai = -1;
            for (size_t i = 0; i < armies.size(); ++i) if (armies[i].id == id) ai = int(i);
            if (ai < 0 || armies[size_t(ai)].movesLeft <= 0 || S.winner) break;
            const Army& a = armies[size_t(ai)];
            const Real mine = strength(S, a);
            int target = -1;
            Real weakest{};
            for (int p : pv[size_t(a.at)].adj) {
                if (!campaignMayConquerProvince(g, player, p)) continue;
                const int di = armyIndexAt(p, player);
                if (di < 0) continue;
                const Real s = strength(S, armies[size_t(di)]);
                if (s * 13 / 10 < mine && (target < 0 || s < weakest)) { target = p; weakest = s; }
            }
            if (target < 0)
                for (int p : pv[size_t(a.at)].adj)
                    if (campaignMayConquerProvince(g, player, p) && pv[size_t(p)].owner != player && armyIndexAt(p, player) < 0) { target = p; break; }
            if (target < 0) {
                // breadth-first towards the nearest province we don't own
                std::vector<int> from(pv.size(), -2);
                std::vector<int> q{a.at};
                from[size_t(a.at)] = -1;
                int found = -1;
                for (size_t qi = 0; qi < q.size() && found < 0; ++qi)
                    for (int nb : pv[size_t(q[qi])].adj) {
                        if (from[size_t(nb)] != -2 || !campaignMayEnterProvince(g, player, nb)) continue;
                        from[size_t(nb)] = q[qi];
                        if (pv[size_t(nb)].owner != player && campaignMayConquerProvince(g, player, nb)) { found = nb; break; }
                        q.push_back(nb);
                    }
                if (found >= 0) {
                    int step = found;
                    while (from[size_t(step)] != a.at && from[size_t(step)] >= 0) step = from[size_t(step)];
                    const int di = campaignMayConquerProvince(g, player, step) ? armyIndexAt(step, player) : -1;
                    if (di < 0 || strength(S, armies[size_t(di)]) * 13 / 10 < mine) target = step;
                }
            }
            if (target < 0 || !campaignMove(g, player, id, target)) break;
        }
    }
    campaignEndTurn(g, player);
}

} // namespace aiverse::strategic
