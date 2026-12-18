// See SimTools.h.
#include "SimTools.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include "engine/game/Tiles.h"
#include "engine/game/Script.h"
#include "engine/game/Progression.h"
#include "engine/mechanics/world/RegionOwnershipDiagnostics.h"
#include <stdexcept>

namespace aiverse::editor {

using namespace aiverse::game;

namespace {
// Index = GameEvent value (GameCore.h). Keep in the enum's order; new events go at the end.
const char* const kEventNames[] = {
    "", "spawned", "died", "attack", "hit", "trainStarted", "trained", "buildPlaced", "built",
    "gathered", "captured", "playerDefeated", "notEnough", "researched", "levelUp", "ability", "miss",
    "readyToPlace", "sold", "regionClaimed", "wave", "lowPower", "upgraded",
    "message", "dug", "territory", "roomPainted", "recruited", "creatureLeft",
    "pickedUp", "dropped", "slapped", "possessed", "payday", "playerAbility", "produced", "delivered",
    "roadBuilt", "lanesChanged",
    "statusStart", "statusEnd", "areaStart", "areaTrigger", "areaEnd", "projectileLaunch", "impact",
    "chainJump", "castStart", "channelStart", "channelEnd", "alert", "garrisonChanged",
    "transitStart", "transitEnd",
    "triggerFired", "loaded", "unloaded", "cyclePhase", "traded", "diplomacy", "item", "merged",
    "objective", "dialog", "camera", "missionEnd",
    "learned", "crewKilled", "crewed", "infected", "submerged", "trapFired", "groupTeleport", "paved",   // originals / fidelity
    "morale", "turn", "fortified",
};
constexpr size_t kEventCount = sizeof(kEventNames) / sizeof(kEventNames[0]);
static_assert(kEventCount == size_t(kEvFortified) + 1, "kEventNames must list every GameEvent");

struct CmdName { const char* name; uint16_t type; };
const CmdName kCommands[] = {
    {"move", kCmdMove}, {"attack", kCmdAttack}, {"stop", kCmdStop}, {"hold", kCmdHold}, {"patrol", kCmdPatrol},
    {"gather", kCmdGather}, {"build", kCmdBuild}, {"train", kCmdTrain}, {"cancel_train", kCmdCancelTrain},
    {"rally", kCmdRally}, {"smart", kCmdSmart}, {"send", kCmdSend}, {"research", kCmdResearch}, {"place", kCmdPlace},
    {"sell", kCmdSell}, {"deploy", kCmdDeploy}, {"ability", kCmdAbility}, {"reinforce", kCmdReinforce},
    {"claim", kCmdClaim}, {"auto_build", kCmdAutoBuild}, {"upgrade", kCmdUpgrade}, {"surrender", kCmdSurrender},
    {"dig", kCmdDig}, {"paint_room", kCmdPaintRoom}, {"pick_up", kCmdPickUp}, {"drop", kCmdDrop}, {"slap", kCmdSlap},
    {"possess", kCmdPossess}, {"direct", kCmdDirect}, {"player_ability", kCmdPlayerAbility},
    {"build_road", kCmdBuildRoad}, {"connect_road", kCmdConnectRoad},
    {"stance", kCmdStance}, {"retreat", kCmdRetreat}, {"load", kCmdLoad}, {"unload", kCmdUnload},
    {"transit", kCmdTransit}, {"guard", kCmdGuard}, {"follow", kCmdFollow}, {"formation", kCmdFormation}, {"build_line", kCmdBuildLine},
    {"merge", kCmdMerge}, {"split", kCmdSplit}, {"trade", kCmdTrade}, {"trade_route", kCmdTradeRoute}, {"tribute", kCmdTribute},
    {"diplomacy", kCmdDiplomacy}, {"buy_item", kCmdBuyItem}, {"use_item", kCmdUseItem}, {"drop_item", kCmdDropItem}, {"pick_item", kCmdPickItem}, {"bounty", kCmdBounty}, {"rotate", kCmdRotate}, {"lock", kCmdLock}, {"end_turn", kCmdEndTurn},
    {"script", kCmdScript}, {"topdown", kCmdDirectControl}, {"topdown_ability", kCmdDirectControlAbility}, {"progression", kCmdProgression},
    {"repair", kCmdRepair}, {"reclaim", kCmdReclaim}, {"self_destruct", kCmdSelfDestruct},   // field operations (FieldOps.h)
};

Vec3 readPoint(const Json& p) {
    if (p["at"].isArray()) return {toFixed(p["at"][0].toDouble(0)), Real{}, toFixed(p["at"][1].toDouble(0))};
    return {toFixed(p["x"].toDouble(0)), Real{}, toFixed(p["z"].toDouble(0))};
}
} // namespace

Json mapForSim(Json map, const std::string& gameDir) {
    auto read = [&gameDir](const std::string& p, std::string& out) {
        std::ifstream f(gameDir + "/" + p, std::ios::binary);
        if (!f) return false;
        out.assign(std::istreambuf_iterator<char>(f), {});
        return true;
    };
    std::string err;
    if (!game::applyTilesToMap(map, read, &err)) throw std::runtime_error(err);
    return map;
}

Real toFixed(double v) { return fromQ16(int64_t(std::llround(v * double(kQ16One)))); }

// Events after kEvFortified (raids, progression, boss encounters, ...) use their Lua on() names (Script.cpp).
const char* simEventName(uint16_t type) {
    if (type < kEventCount) return kEventNames[type];
    const char* n = script::simEventName(type);
    return n ? n : "";
}
int simEventByName(const std::string& name) {
    for (size_t i = 1; i < kEventCount; ++i) if (name == kEventNames[i]) return int(i);
    const int t = script::simEventType(name);
    return t >= int(kEventCount) ? t : -1;
}
std::string simEventNames() {
    std::string s;
    for (size_t i = 1; i < kEventCount; ++i) s += (i > 1 ? ", " : "") + std::string(kEventNames[i]);
    for (uint32_t t = uint32_t(kEventCount); t <= uint32_t(kEvAttackReleased); ++t)   // kEvAttackReleased: last GameEvent
        if (const char* n = script::simEventName(uint16_t(t))) s += ", " + std::string(n);
    return s;
}
const char* orderName(OrderType t) {
    static const char* const n[] = {"move", "attackMove", "attack", "patrol", "gather", "return", "build", "repair",
                                    "enter", "cast", "dig", "claimCell", "need", "haul", "board", "unload", "follow", "rearm", "trade", "pickItem", "merge"};
    size_t i = size_t(t);
    return i < sizeof(n) / sizeof(n[0]) ? n[i] : "?";
}
std::string commandNames() {
    std::string s;
    for (auto& c : kCommands) s += (s.empty() ? "" : ", ") + std::string(c.name);
    return s;
}

// ---------------------------------------------------------------- references
bool SimRefs::matches(const Json& f, Entity e) const {
    World& w = sim.world();
    if (!w.alive(e) || !w.has<Unit>(e)) return false;
    const Unit& u = w.get<Unit>(e);
    if (u.hp <= Real{}) return false;
    const Rules& R = mod.rules();
    if (f.has("type") && R.types[u.type].id != f.getStr("type")) return false;
    if (f.has("tags")) {
        for (auto& t : f["tags"].items()) {
            auto it = std::find(R.tagNames.begin(), R.tagNames.end(), t.str());
            if (it == R.tagNames.end() || !(R.types[u.type].tags & (uint64_t(1) << (it - R.tagNames.begin())))) return false;
        }
    }
    if (f.has("owner")) {
        int64_t o = f["owner"].integer();
        uint8_t want = o == -1 ? kHostileNeutral : uint8_t(o);
        if (!w.has<Owner>(e) || w.get<Owner>(e).player != want) return false;
    }
    if (f.has("kind")) {
        bool st = R.types[u.type].structure;
        if ((f.getStr("kind") == "structure") != st) return false;
    }
    const Vec3 pos = w.get<Transform>(e).pos;
    if (f["area"].isArray()) {
        const Json& a = f["area"];
        double x = pos.x.toDouble(), z = pos.z.toDouble(), ax = a[0].toDouble(), az = a[1].toDouble();
        if (x < ax || z < az || x >= ax + a[2].toDouble() || z >= az + a[3].toDouble()) return false;
    }
    if (f["near"].isArray()) {
        double dx = pos.x.toDouble() - f["near"][0].toDouble(), dz = pos.z.toDouble() - f["near"][1].toDouble();
        double r = f["radius"].toDouble(3);
        if (dx * dx + dz * dz > r * r) return false;
    }
    return true;
}

void SimRefs::resolve(const Json& ref, std::vector<Entity>& out) const {
    if (ref.isArray()) { for (auto& r : ref.items()) resolve(r, out); return; }
    if (ref.isNumber()) { out.push_back(Entity::fromPacked(uint64_t(ref.integer()))); return; }
    if (ref.isString()) {
        auto it = ids.find(ref.str());
        if (it == ids.end()) throw std::runtime_error("unknown object id '" + ref.str() + "'");
        out.push_back(it->second);
        return;
    }
    if (ref.isObject()) {
        sim.world().each<Unit>([&](Entity e, Unit&) { if (matches(ref, e)) out.push_back(e); });
        return;
    }
    throw std::runtime_error("object reference must be an id number, a name or a filter object");
}

Entity SimRefs::one(const Json& ref) const {
    std::vector<Entity> v;
    resolve(ref, v);
    return v.empty() ? kNullEntity : v.front();
}

Json SimRefs::refJson(Entity e) const {
    for (auto& [k, v] : ids) if (v == e) return Json::string(k);
    return Json::number(int64_t(e.packed()));
}

std::map<std::string, Entity> mapEntityIds(Simulation& sim, GameCore& mod, const Json& map) {
    std::map<std::string, Entity> out;
    std::vector<Entity> used;
    World& w = sim.world();
    for (auto& ej : map["entities"].items()) {
        if (!ej.has("id")) continue;
        int t = mod.rules().findType(ej.getStr("type"));
        int64_t o = ej.getInt("owner", 0);
        uint8_t owner = o == -1 ? kHostileNeutral : uint8_t(o);
        double px = ej["pos"][0].toDouble(), pz = ej["pos"][1].toDouble();
        Entity best = kNullEntity;
        double bd = 1e18;
        w.each<Unit, Owner, Transform>([&](Entity e, Unit& u, Owner& ow, Transform& tr) {
            if (int(u.type) != t || ow.player != owner) return;
            if (std::find(used.begin(), used.end(), e) != used.end()) return;
            double dx = tr.pos.x.toDouble() - px, dz = tr.pos.z.toDouble() - pz, d = dx * dx + dz * dz;
            if (d < bd) { bd = d; best = e; }
        });
        if (best.valid()) { used.push_back(best); out[ej.getStr("id")] = best; }
    }
    return out;
}

// ---------------------------------------------------------------- commands
const char* kCommandHelp =
    "units: object references (packed id numbers from play_units, names from map/scenario 'id', or a filter "
    "{type, owner, tags, kind, area [x,z,w,h], near [x,z] + radius}); target: one reference; point: 'at' [x, z] or x, z. "
    "param by name: 'type' (build/train/upgrade/place), 'tech' (research), 'ability' (ability id of the first unit's type), "
    "'player_ability' (id), 'room' (paint_room), 'percent' (send), 'stance' (aggressive/defensive/hold/passive); or a raw 'param'. "
    "load: units board the target transport; unload: units = transports, with a point they drive there first. Rect commands (dig, paint_room, "
    "build_road): 'rect' [w, h] at the point with 'extra' (dig: 1 unmark; build_road: 1 remove). 'queue': true appends "
    "to the current orders (Shift). script: a rules \"commands\" command: 'id' + 'args' {name: value} (int / enum name / "
    "bool / point [x, z] / unit reference), units = the selection. topdown (rules topDown heroes): 'move' [x, z] stick vector "
    "(length = magnitude, at most 1), 'aim' [x, z] aim direction, 'fire' true; sticky until the next topdown command. "
    "topdown_ability: 'ability' id of the hero's type, optional point (default: along the aim / facing) or target; "
    "'phase' tap (default) / press / release / cancel, 'dir' [x, z] the button's stick, 'distance' 0..1 of the range; "
    "'escape': true sends the escape destination ('at', or 'dir' + 'distance' of the budget). "
    "progression (rules progression level-up offers): 'op' choose / reroll / close / open, 'card' (1-based) of the open offer.";

const char* commandSchemaProps() {
    return R"("command": {"type": "string"}, "player": {"type": "integer"},
        "units": {"description": "references: id numbers, names or a filter object"}, "target": {"description": "one reference"},
        "at": {"type": "array", "items": {"type": "number"}}, "x": {"type": "number"}, "z": {"type": "number"},
        "type": {"type": "string"}, "tech": {"type": "string"}, "ability": {"type": "string"}, "room": {"type": "string"}, "stance": {"type": "string"},
        "phase": {"type": "string"}, "dir": {"description": "conveyors: e / s / w / n; topdown_ability: [x, z] stick direction"}, "distance": {"type": "number"}, "escape": {"type": "boolean"},
        "player_ability": {"type": "string"}, "percent": {"type": "integer"}, "param": {"type": "integer"},
        "rect": {"type": "array", "items": {"type": "integer"}}, "extra": {"type": "integer"}, "queue": {"type": "boolean"}, "atPoint": {"type": "boolean"},
        "id": {"type": "string", "description": "script: rules commands id"}, "args": {"type": "object", "description": "script: arguments by name"},
        "move": {"type": "array", "items": {"type": "number"}, "description": "topdown: stick vector [x, z]"},
        "aim": {"type": "array", "items": {"type": "number"}, "description": "topdown: aim direction [x, z]"}, "fire": {"type": "boolean"},
        "op": {"type": "string", "description": "progression: choose / reroll / close / open"}, "card": {"type": "integer", "description": "progression: 1-based card of the open offer"})";
}

Command commandFromJson(const SimRefs& refs, const Json& p, uint8_t defPlayer) {
    const Rules& R = refs.mod.rules();
    const std::string name = p.getStr("command");
    auto it = std::find_if(std::begin(kCommands), std::end(kCommands), [&](const CmdName& c) { return name == c.name; });
    if (it == std::end(kCommands)) throw std::runtime_error("unknown command '" + name + "' (" + commandNames() + ")");
    Command c;
    c.type = it->type;
    c.player = uint8_t(p["player"].integer(defPlayer));
    if (p.has("units")) refs.resolve(p["units"], c.units);
    if (p.has("target")) {
        c.target = refs.one(p["target"]);
        if (!c.target.valid()) throw std::runtime_error("target matches no live object");
    }
    c.point = readPoint(p);
    if (p.has("y")) c.point.y = toFixed(p["y"].toDouble(0));   // altitude for 3D flyers
    if (!p.has("at") && !p.has("x") && c.target.valid() && refs.sim.world().alive(c.target))
        c.point = refs.sim.world().get<Transform>(c.target).pos;
    c.param = p["param"].integer(0);
    if (p.getBool("queue")) c.flags |= kCmdQueue;
    if (p.getBool("atPoint")) c.flags |= kCmdAtPoint;   // train: warp in at `point` (type warpIn)
    auto need = [](int idx, const std::string& what, const std::string& id) {
        if (idx < 0) throw std::runtime_error("unknown " + what + " '" + id + "'");
        return idx;
    };
    if (p.has("percent")) c.param = p["percent"].integer(50);
    if (p.has("stance")) {
        static const char* const st[] = {"aggressive", "defensive", "hold", "passive"};
        int idx = -1;
        for (int i = 0; i < 4; ++i) if (p.getStr("stance") == st[i]) idx = i;
        c.param = need(idx, "stance (aggressive, defensive, hold, passive)", p.getStr("stance"));
    }
    if (c.type == kCmdUnload && (p.has("at") || p.has("x"))) c.param = 1;   // drive there first
    if (p.has("type")) c.param = need(R.findType(p.getStr("type")), "type", p.getStr("type"));
    if (p.has("tech")) c.param = need(R.findTech(p.getStr("tech")), "tech", p.getStr("tech"));
    if (p.has("player_ability")) c.param = need(R.findPlayerAbility(p.getStr("player_ability")), "player ability", p.getStr("player_ability"));
    if (c.type == kCmdDirectControl || c.type == kCmdDirectControlAbility) {   // directly controlled heroes (DirectControl.h): readable stick fields
        const game::DirectControlRules* td = game::directControlRules(refs.sim.world());
        const Entity hero = td ? game::directControlHeroOf(refs.sim, c.player) : kNullEntity;
        if (hero.valid() && c.units.empty()) c.units = {hero};   // ability ids resolve against the hero's type
        if (c.type == kCmdDirectControl && !p.has("param")) {
            direct_control::Input in;
            auto vec = [&](const Json& v, Vec3& out) {
                if (!v.isArray()) return false;
                out = {toFixed(v[0].toDouble(0)), Real{}, toFixed(v[1].toDouble(0))};
                return out.x != Real{} || out.z != Real{};
            };
            Vec3 mv, av;
            if (vec(p["move"], mv)) {
                in.moveAngle = game::directControlAngleOf(mv);
                in.moveMag = int32_t(std::min<int64_t>(direct_control::kMagMax, (mv.length() * 1000).toInt()));
            }
            if (vec(p["aim"], av)) { in.aim = true; in.aimAngle = game::directControlAngleOf(av); }
            in.fire = p.getBool("fire", false);
            c.param = direct_control::pack(in);
        }
    }
    if (c.type == kCmdProgression && !p.has("param")) {   // level-up offers (Progression.h): the open offer's revision
        const std::string op = p.getStr("op", "choose");
        const int64_t o = op == "choose" ? int64_t(game::kProgChoose) : op == "reroll" ? int64_t(game::kProgReroll) : op == "close" ? int64_t(game::kProgClose) : op == "open" ? int64_t(game::kProgOpen) : int64_t(0);
        need(o ? 0 : -1, "progression op (choose, reroll, close, open)", op);
        const game::ProgressionConfig* pg = game::progressionConfig(refs.sim.world());
        const auto* pr = pg ? game::progressionProgress(refs.sim, c.player) : nullptr;
        c.param = game::progressionParam(o, int(p.getInt("card", 1) - 1), pr ? pr->offer.revision : 0);
    }
    if (p.has("ability")) {
        const std::string id = p.getStr("ability");
        int idx = -1;
        World& w = refs.sim.world();
        for (Entity e : c.units) {
            if (!w.alive(e) || !w.has<Unit>(e)) continue;
            auto& ab = R.types[w.get<Unit>(e).type].abilities;
            for (size_t i = 0; i < ab.size(); ++i) if (ab[i].id == id) { idx = int(i); break; }
            break;
        }
        c.param = need(idx, "ability of the first unit's type", id);
        if (c.type == kCmdDirectControlAbility) c.units.clear();   // no units on the wire: the sim uses the player's hero
    }
    if (c.type == kCmdDirectControlAbility && (p.has("phase") || p.has("dir") || p.has("escape"))) {
        // button events (engine/net/HeroInput.h): "phase": tap / press / release / cancel, "dir": [x, z] (the button's
        // stick), "distance": 0..1 of the range; "escape": true = the escape destination ("at" / "dir")
        direct_control::Ability ab;
        ab.index = p.getBool("escape", false) ? direct_control::kEscapeAbility : int(c.param & 0xFF);
        const std::string ph = p.getStr("phase", "tap");
        ab.phase = ph == "press" ? direct_control::Phase::Press : ph == "release" ? direct_control::Phase::Release : ph == "cancel" ? direct_control::Phase::Cancel
                 : ph == "tap" ? direct_control::Phase::Tap : direct_control::Phase(need(-1, "phase (tap, press, release, cancel)", ph) & 0);
        if (const Json& d = p["dir"]; d.isArray()) {
            const Vec3 v{toFixed(d[0].toDouble(0)), Real{}, toFixed(d[1].toDouble(0))};
            if (v.x != Real{} || v.z != Real{}) { ab.hasAngle = true; ab.angle = game::directControlAngleOf(v); }
        }
        ab.distance = int32_t(std::clamp(p["distance"].toDouble(0) * 1000.0, 0.0, 1000.0));
        ab.hasPoint = p.has("at");
        c.param = direct_control::abilityParam(ab);
        c.units.clear();
    }
    if (c.type == kCmdDirectControl) c.units.clear();
    if (c.type == kCmdRotate && p.has("dir")) {   // conveyors: "e", "s", "w", "n"
        const std::string d = p.getStr("dir");
        c.param = d == "e" ? 1 : d == "s" ? 2 : d == "w" ? 3 : d == "n" ? 4 : need(-1, "dir (e, s, w, n)", d);
    }
    if (p.has("resource")) {   // trade / tribute / bounty: readable fields instead of the packed param
        const int64_t res = need(R.findResource(p.getStr("resource")), "resource", p.getStr("resource"));
        const int64_t amount = p["amount"].integer(0);
        if (c.type == kCmdTrade) c.param = res | (p.getBool("sell", false) ? 256 : 0);
        else if (c.type == kCmdTribute) c.param = res | (p["to"].integer(0) << 8) | (amount << 16);
        else if (c.type == kCmdBounty) c.param = res | (amount << 8);
    }
    if (c.type == kCmdScript) {   // rules "commands": arguments by name, encoded like the client does
        game::ScriptEngine* se = refs.mod.scripts();
        const int k = se ? se->findCommand(p.getStr("id")) : -1;
        const auto& d = se->commands()[size_t(need(k, "script command", p.getStr("id")))];
        c.param = k;
        const Json& a = p["args"];
        for (auto& ad : d.args) {
            const Json& v = a[ad.name];
            switch (ad.kind) {
            case game::ScriptArgDef::Point:
                if (!v.isArray()) throw std::runtime_error("args." + ad.name + ": [x, z] expected");
                c.args.push_back(q16(toFixed(v[0].toDouble(0)))); c.args.push_back(q16(toFixed(v[1].toDouble(0))));
                break;
            case game::ScriptArgDef::Unit: case game::ScriptArgDef::Entity: {
                Entity e = refs.one(v);
                if (!e.valid()) throw std::runtime_error("args." + ad.name + " matches no live object");
                c.args.push_back(int64_t(e.packed()));
                break;
            }
            case game::ScriptArgDef::Enum: {
                int64_t idx = ad.def;
                if (v.isString()) idx = need(int(std::find(ad.values.begin(), ad.values.end(), v.str()) - ad.values.begin()) < int(ad.values.size())
                                             ? int(std::find(ad.values.begin(), ad.values.end(), v.str()) - ad.values.begin()) : -1, "args." + ad.name + " value", v.str());
                c.args.push_back(idx);
                break;
            }
            case game::ScriptArgDef::Bool: c.args.push_back(v.isNull() ? ad.def : v.boolean() ? 1 : 0); break;
            default: c.args.push_back(v.isNull() ? ad.def : v.integer(ad.def)); break;
            }
        }
    }
    if (p.has("rect")) {
        const Json& r = p["rect"];
        int extra = int(p["extra"].integer(0));
        if (p.has("room")) extra = p.getStr("room").empty() ? -1 : need(R.findRoom(p.getStr("room")), "room", p.getStr("room"));
        c.param = rectParam(int(r[0].integer(1)), int(r[1].integer(1)), extra);
    }
    return c;
}

// ---------------------------------------------------------------- state
Json entityJson(const SimRefs& refs, Entity e) {
    World& w = refs.sim.world();
    const Rules& R = refs.mod.rules();
    Json j = Json::object();
    j.set("id", refs.refJson(e));
    if (!w.alive(e) || !w.has<Unit>(e) || w.get<Unit>(e).hp <= Real{}) { j.set("alive", Json::fromBool(false)); return j; }
    const Unit& u = w.get<Unit>(e);
    j.set("alive", Json::fromBool(true));
    j.set("type", Json::string(R.types[u.type].id));
    if (w.has<Owner>(e)) j.set("owner", Json::number(int64_t(w.get<Owner>(e).player == kHostileNeutral ? -1 : w.get<Owner>(e).player)));
    const Vec3 pos = w.get<Transform>(e).pos;
    j.set("x", Json::number(pos.x.toDouble(), 2));
    j.set("z", Json::number(pos.z.toDouble(), 2));
    j.set("hp", Json::number(u.hp.toDouble(), 1));
    j.set("maxHp", Json::number(refs.mod.stat(refs.sim, e, Stat::MaxHp).toDouble(), 1));
    if (R.types[u.type].maxEnergy > Real{}) j.set("energy", Json::number(u.energy.toDouble(), 1));
    if (u.flags & kUnitUnderConstruction) j.set("underConstruction", Json::fromBool(true));
    if (u.flags & kUnitHold) j.set("hold", Json::fromBool(true));
    if (auto* od = w.tryGet<Orders>(e); od && !od->queue.empty()) {
        Json q = Json::array();
        for (auto& o : od->queue) q.push(Json::string(orderName(o.type)));
        j.set("orders", q);
    }
    if (auto* st = w.tryGet<Statuses>(e); st && !st->list.empty()) {
        Json s = Json::array();
        for (auto& si : st->list) s.push(Json::string(si.def < R.statuses.size() ? R.statuses[si.def].id : "?"));
        j.set("statuses", s);
    }
    if (auto* g = w.tryGet<Garrison>(e)) j.set("garrison", Json::number(int64_t(g->count)));
    if (auto* c = w.tryGet<Cargo>(e); c && c->res >= 0 && c->amount > Real{}) {
        Json cj = Json::object();
        cj.set(R.resources[size_t(c->res)].id, Json::number(c->amount.toDouble(), 1));
        j.set("carrying", cj);
    }
    if (auto* h = w.tryGet<Hero>(e)) j.set("level", Json::number(int64_t(h->level)));
    if (auto* v = w.tryGet<Veteran>(e); v && v->level > 1) j.set("rank", Json::number(int64_t(v->level)));
    if (auto* sh = w.tryGet<Shield>(e)) j.set("shield", Json::number(sh->value.toDouble(), 1));
    if (auto* b = w.tryGet<Belt>(e)) {
        static const char* n[] = {"?", "e", "s", "w", "n"};
        j.set("dir", Json::string(n[b->dir % 5]));
        const MechState& ms = refs.sim.world().resource<GameState>()->mech;
        int x, y; refs.sim.world().resource<GameState>()->grid.cellXY(w.get<Transform>(e).pos, x, y);
        const auto& gg = refs.sim.world().resource<GameState>()->grid;
        if (gg.inside(x, y) && size_t(gg.index(x, y)) < ms.beltRes.size() && ms.beltRes[size_t(gg.index(x, y))] >= 0) {
            Json it = Json::object();
            it.set(R.resources[size_t(ms.beltRes[size_t(gg.index(x, y))])].id, Json::number(ms.beltAmt[size_t(gg.index(x, y))].toDouble(), 1));
            j.set("carries", it);
        }
    }
    if (auto* cr = w.tryGet<Crafter>(e)) {
        Json in = Json::object(), out = Json::object();
        for (size_t k = 0; k < cr->in.size() && k < R.resources.size(); ++k) if (cr->in[k] > Real{}) in.set(R.resources[k].id, Json::number(cr->in[k].toDouble(), 1));
        for (size_t k = 0; k < cr->out.size() && k < R.resources.size(); ++k) if (cr->out[k] > Real{}) out.set(R.resources[k].id, Json::number(cr->out[k].toDouble(), 1));
        j.set("input", in); j.set("output", out);
    }
    if (auto* mo = w.tryGet<Morale>(e); mo && mo->init) {
        static const char* n[] = {"steady", "wavering", "routing"};
        if (R.mech.morale) { j.set("morale", Json::number(mo->value.toDouble(), 1)); j.set("moraleState", Json::string(n[mo->state % 3])); }
        if (R.mech.fatigue) j.set("fatigue", Json::number(mo->fatigue.toDouble(), 1));
        if (R.mech.supply) j.set("supplied", Json::fromBool(!mo->outOfSupply));
    }
    if (auto* tp = w.tryGet<Transport>(e); tp && !tp->cargo.empty()) {
        Json c = Json::array();
        for (Entity p : tp->cargo) c.push(refs.refJson(p));
        j.set("cargo", c);
    }
    if (auto* st = w.tryGet<Stance>(e)) { static const char* n[] = {"aggressive", "defensive", "hold", "passive"}; j.set("stance", Json::string(n[st->mode & 3])); }
    if (auto* rs = w.tryGet<ResourceStock>(e); rs && !rs->infinite) j.set("amount", Json::number(rs->amount.toDouble(), 0));
    return j;
}


// ---------------------------------------------------------------- play-test tools (any editor host)
const char* kPlayUnitsDescription =
    "Live objects of the running play-test: id (for play_command), map name, type, owner, position, hp, orders, statuses. "
    "Filter by owner / type; at most 'limit' (default 200).";
const char* kPlayUnitsSchema = R"({"properties": {"owner": {"type": "integer"}, "type": {"type": "string"}, "limit": {"type": "integer"}}})";

Json playUnitsJson(const SimRefs& refs, const Json& p) {
    const Rules& R = refs.mod.rules();
    const int wantType = p.has("type") ? R.findType(p.getStr("type")) : -1;
    if (p.has("type") && wantType < 0) throw std::runtime_error("unknown type '" + p.getStr("type") + "'");
    if (p.has("owner") && !p["owner"].isNumber()) throw std::runtime_error("owner must be an integer player slot");
    const int64_t limit = std::clamp<int64_t>(p["limit"].integer(200), 1, 2000);
    Json arr = Json::array();
    int64_t total = 0;
    refs.sim.world().each<Unit, Owner>([&](Entity e, Unit& u, Owner& o) {
        if (p.has("owner") && o.player != p["owner"].integer()) return;
        if (wantType >= 0 && u.type != wantType) return;
        if (++total > limit) return;
        Json j = entityJson(refs, e);
        j.set("id", Json::number(int64_t(e.packed())));
        for (auto& [name, pe] : refs.ids) if (pe == e) j.set("name", Json::string(name));
        arr.push(j);
    });
    Json r = Json::object();
    r.set("units", arr);
    r.set("total", Json::number(total));
    r.set("tick", Json::number(int64_t(refs.sim.tick())));
    return r;
}

std::string playCommandDescription() {
    return "Issue a player command in the running play-test, exactly like player input (the user sees it live). command: " +
           commandNames() + ". " + kCommandHelp + " Map entity names ('id' in the map) work as references. "
           "player defaults to the local human slot or 1.";
}
std::string playCommandSchema() {
    return std::string(R"({"properties": {)") + commandSchemaProps() + R"(}, "required": ["command"]})";
}

Json playCommandSubmit(const SimRefs& refs, const Json& p, uint8_t defPlayer) {
    Command c = commandFromJson(refs, p, defPlayer);
    refs.sim.submit(c);
    Json r = Json::object();
    r.set("ok", Json::fromBool(true));
    r.set("summary", Json::string("Command " + p.getStr("command") + " from player " + std::to_string(c.player)));
    r.set("player", Json::number(int64_t(c.player)));
    r.set("tick", Json::number(int64_t(refs.sim.tick())));
    r.set("units", Json::number(int64_t(c.units.size())));
    return r;
}

Json regionOwnershipJson(const World* world) {
    Json r = Json::object();
    const auto* d = world ? world->resourceConst<::aiverse::world::RegionOwnershipDiagnostics>() : nullptr;
    r.set("available", Json::fromBool(d != nullptr));
    if (!d) {
        r.set("reason", Json::string(world ? "No live region ownership diagnostics" : "No local match is running"));
        return r;
    }
    r.set("trackedEntities", Json::number(int64_t(d->trackedEntities)));
    r.set("scannedCars", Json::number(int64_t(d->scannedCars)));
    r.set("candidateCars", Json::number(int64_t(d->candidateCars)));
    r.set("pendingGroups", Json::number(int64_t(d->pendingGroups)));
    r.set("uncoveredSolo", Json::number(int64_t(d->uncoveredSolo)));
    r.set("uncoveredGroups", Json::number(int64_t(d->uncoveredGroups)));
    r.set("uncoveredLifecycle", Json::number(int64_t(d->uncoveredLifecycle)));
    r.set("journalOverflow", Json::fromBool(d->journalOverflow));
    r.set("soloCandidateMode", Json::fromBool(d->soloCandidateMode));
    return r;
}

} // namespace aiverse::editor
