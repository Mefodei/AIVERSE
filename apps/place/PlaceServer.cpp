#include "apps/place/PlaceServer.h"
#include "engine/net/replica/WorldReplica.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>

namespace aiverse::place {
namespace {
using physics::BodyHandle;
using physics::kNoBody;
[[noreturn]] void fail(const std::string& m) { throw JsonError("place: " + m); }
float num(const Json& j, const char* key, float def, float lo, float hi) {
    if (!j.has(key)) return def;
    double v = j[key].isNumber() ? j[key].toDouble() : NAN;
    if (!std::isfinite(v) || v < lo || v > hi) fail(std::string(key) + " must be a number in [" + std::to_string(lo) + ", " + std::to_string(hi) + "]");
    return float(v);
}
// GPU-TWIN: exempt — parse the optional host policy once when opening a scene.
replica::ServerOptions deliveryOptions(const Json& scene, replica::ServerOptions options,
                                       int tickRate, float relevance) {
    options.tickRate = tickRate;
    options.defaultRadius = relevance;
    if (!scene.has("network")) return options;
    const auto& policy = scene["network"];
    if (!policy.isObject()) fail("network must be an object");
    for (const auto& [key, value] : policy.members()) {
        auto bounded = [&](int low, int high) {
            const double n = value.isNumber() ? value.toDouble(NAN) : NAN;
            if (!(n >= low && n <= high && n == std::floor(n)))
                fail("network." + key + " must be an integer in [" + std::to_string(low) + ", " + std::to_string(high) + "]");
            return int(n);
        };
        if (key == "snapshotRate") options.snapshotRate = std::min(tickRate, bounded(1,120));
        else if (key == "bytesPerSecond") options.bytesPerSecond = bounded(4096,10000000);
        else if (key == "maxSnapshotBytes") options.maxSnapshotBytes = bounded(512,120000);
        else fail("unknown network property");
    }
    return options;
}
b3Vec3 vec(const Json& j, const std::string& what) {
    if (!j.isArray() || j.size() != 3) fail(what + " must be an array of three numbers");
    float o[3];
    for (size_t i = 0; i < 3; ++i) {
        double v = j[i].isNumber() ? j[i].toDouble() : NAN;
        if (!std::isfinite(v) || std::fabs(v) > 1000) fail(what + " out of range");
        o[i] = float(v);
    }
    return {o[0], o[1], o[2]};
}
b3Vec3 add(b3Vec3 a, b3Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
b3Vec3 mul(b3Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
replica::Value quatValue(b3Quat q) { return quat(q.v.x, q.v.y, q.v.z, q.s); }
replica::Value yawValue(float yaw) { return quat(0, std::sin(yaw / 2), 0, std::cos(yaw / 2)); }
constexpr uint32_t kPalette[] = {0xE8574A, 0x4AA3E8, 0x6CCB5F, 0xF2C14E, 0xB57EDC, 0xF28E4E, 0x4ED6C9, 0xE86FA8};
}

PlaceConfig PlaceConfig::read(const Json& scene) {
    PlaceConfig c;
    const Json& p = scene["place"];
    if (p.isNull()) return c;
    if (!p.isObject()) fail("\"place\" must be an object");
    auto whole = [](const Json& j, const char* key, int limit) {
        if (!j.has(key)) return 0;
        double n = j[key].isNumber() ? j[key].toDouble(NAN) : NAN;
        if (!(n >= 0 && n <= limit && n == std::floor(n)))
            fail(std::string(key) + " must be an integer in [0, " + std::to_string(limit) + "]");
        return int(n);
    };
    c.bodyPredictionRadius = whole(p, "bodyPredictionRadius", 25);
    if (p.has("spawns")) {
        const auto& s = p["spawns"];
        if (!s.isArray() || s.size() == 0 || s.size() > 256) fail("spawns must be an array of 1..256 points");
        c.spawns.clear();
        for (size_t i = 0; i < s.size(); ++i) c.spawns.push_back(vec(s[i], "spawns[" + std::to_string(i) + "]"));
    }
    c.relevance = num(p, "relevance", c.relevance, 1, 10000);
    c.killY = num(p, "killY", c.killY, -10000, 0);
    const auto& box = p["spawnBox"];
    if (box.isObject()) {
        if (box.has("size")) c.boxSize = vec(box["size"], "spawnBox.size");
        if (c.boxSize.x < 0.05f || c.boxSize.y < 0.05f || c.boxSize.z < 0.05f || c.boxSize.x > 10 || c.boxSize.y > 10 || c.boxSize.z > 10)
            fail("spawnBox.size must be 0.05..10");
        c.spawnPerSecond = num(box, "perSecond", c.spawnPerSecond, 0, 60);
        c.spawnBurst = num(box, "burst", c.spawnBurst, 1, 100);
        c.maxSpawnedPerPlayer = int(num(box, "maxPerPlayer", float(c.maxSpawnedPerPlayer), 0, 1000));
        c.maxBodies = int(num(box, "maxBodies", float(c.maxBodies), 1, 65000));
    }
    const auto& push = p["push"];
    if (p.has("push") && !push.isObject()) fail("place.push must be an object");
    if (push.isObject()) {
        c.pushLagCompensationMs = whole(push, "lagCompensationMs", 250);
        c.pushSpeed = num(push, "speed", c.pushSpeed, 0, 50);
        c.pushRadius = num(push, "radius", c.pushRadius, 0.1f, 10);
        c.pushReach = num(push, "reach", c.pushReach, 0, 10);
        c.pushMaxMass = num(push, "maxMass", c.pushMaxMass, 1, 100000);
        c.pushCooldownTicks = int(num(push, "cooldownTicks", float(c.pushCooldownTicks), 1, 600));
    }
    const auto& movers = p["movers"];
    if (!movers.isNull() && (!movers.isArray() || movers.size() > 256)) fail("movers must be an array of at most 256 objects");
    for (size_t i = 0; i < movers.size(); ++i) {
        Mover m;
        m.body = movers[i].getStr("body");
        if (m.body.empty()) fail("movers[" + std::to_string(i) + "].body must name a kinematic body");
        m.offset = vec(movers[i]["offset"], "movers[" + std::to_string(i) + "].offset");
        m.period = num(movers[i], "period", m.period, 0.5f, 600);
        c.movers.push_back(m);
    }
    return c;
}

PlaceServer::PlaceServer(const Json& scene, replica::ServerOptions options, int workers)
    : rpcCatalog_(scene), config_(PlaceConfig::read(scene)), params_(characterParams()), scene_(physics::Scene::fromJson(scene, physics::Scene::Load::All, workers)),
      server_(schema_.schema, deliveryOptions(scene,options,scene_->tickRate(),config_.relevance)) {
    (void)replica::readPrefabs(scene); // validate declarations before binding entity IDs
    if (scene.has("replication")) {
        const auto& rows = scene["replication"];
        if (!rows.isArray()) fail("replication must be an array");
        std::map<std::string,Json> groups;
        std::map<std::string,std::string> owners;
        for (auto row : rows.items()) {
            const auto target = row.getStr("target");
            if ((row.has("target") && (target.empty() || target.size()>64 ||
                 target.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != std::string::npos)) ||
                (row.has("owner") && (target.empty() || !row["owner"].isString() || row.getStr("owner").size()>64)))
                fail("invalid entity target or owner");
            auto [it, inserted] = owners.emplace(target,row.getStr("owner"));
            if (!inserted && it->second != row.getStr("owner")) fail("conflicting entity owners");
            if (row.getBool("prediction") && (target.empty() || row.getStr("owner").empty()))
                fail("prediction requires a named entity and owner");
            row.erase("target");
            row.erase("owner");
            groups.try_emplace(target,Json::array()).first->second.push(std::move(row));
        }
        for (const auto& [target, group] : groups) {
            Json config = Json::object();
            config.set("replication",group);
            auto fields = replica::EcsFields::read(config);
            if (target.empty()) {
                if (fields.bound()) fail("native transform bindings require a named entity");
                fieldDefaults_ = std::move(fields);
            } else {
                Entity e = world_.create();
                if (!fields.sync(world_,e,true) || !entities_.bind(e,target,std::move(fields),owners.at(target)))
                    fail("cannot bind replicated entity");
            }
        }
    }
    streams_=std::make_unique<replica::WorldReplica>(world_,entities_,bridge_,scene);
    std::string text = staticPart(scene).dump(0);
    staticScene_.assign(text.begin(), text.end());
    int64_t kinematic = 0;
    for (const auto& look : bodyLooks(scene)) {
        if (look.motion == physics::Motion::Static) continue;
        if (look.motion == physics::Motion::Kinematic) ++kinematic;   // numbered in JSON order, as the client does
        BodyHandle h = scene_->find(look.id);
        if (h == kNoBody) continue;
        replica::ObjectId id = track(h, look, 0);
        if (look.motion == physics::Motion::Kinematic) server_.set(id, Schema::kBodyKinematic, integer(kinematic));
    }
    for (const auto& m : config_.movers) {
        BodyHandle h = scene_->find(m.body);
        if (h == kNoBody || scene_->motion(h) != physics::Motion::Kinematic) fail("mover body '" + m.body + "' must be a kinematic body");
        movers_.push_back({h, scene_->position(h), m.offset, scene_->rotation(h), m.period});
    }
    game_ = server_.create(schema_.game);
    server_.onJoin = [this](uint8_t slot) { join(slot); };
    server_.onLeave = [this](uint8_t slot) { leave(slot); };
    server_.onInput = [this](uint8_t slot, uint32_t seq, const net::Bytes& b) { input(slot, seq, b); };
    // Retire refusals on the same ordered stream. No JSON decode or mutation of
    // gameplay state here. The next flush coalesces replies per entity.
    server_.onRateLimited = [this](uint8_t slot, uint16_t ch, const net::Bytes& b) {
        if (ch!=kChannelPrediction || b.size()>1112) return;
        ByteReader reader(b.data(),b.size());
        const auto id=reader.u32();
        const auto lease=reader.u64();
        const auto key=reader.str();
        reader.str();
        const auto seq=reader.u32();
        if (reader.ok() && reader.atEnd() && key.size()<=64)
            entities_.acknowledgePrediction(id,slot,lease,seq,key);
    };
    server_.onMessage = [this](uint8_t slot, uint16_t ch, const net::Bytes& b) { message(slot, ch, b); };
}

PlaceServer::~PlaceServer() = default;

replica::ObjectId PlaceServer::track(BodyHandle h, const BodyLook& look, uint8_t spawnedBy) {
    Rep r;
    r.handle = h;
    r.id = server_.create(schema_.body);
    r.start = scene_->position(h);
    r.startRot = scene_->rotation(h);
    r.spawnedBy = spawnedBy;
    server_.set(r.id, Schema::kBodyPos, vec3(r.start.x, r.start.y, r.start.z));
    server_.set(r.id, Schema::kBodyRot, quatValue(r.startRot));
    server_.set(r.id, Schema::kBodyShape, integer(int64_t(look.shape)));
    server_.set(r.id, Schema::kBodySize, vec3(look.size[0], look.size[1], look.size[2]));
    server_.set(r.id, Schema::kBodyColor, integer(look.color));
    r.awake = scene_->awake(h);
    server_.set(r.id, Schema::kBodySleeping, integer(!r.awake));
    b3ShapeId shape;
    if (b3Body_GetShapes(scene_->native(h), &shape, 1) == 1) {
        replica::Value density, friction;
        density.f[0] = b3Shape_GetDensity(shape);
        friction.f[0] = b3Shape_GetFriction(shape);
        server_.set(r.id, Schema::kBodyDensity, density);
        server_.set(r.id, Schema::kBodyFriction, friction);
    }
    repOf_[h] = reps_.size();
    reps_.push_back(r);
    return r.id;
}

void PlaceServer::untrack(BodyHandle h) {
    auto it = repOf_.find(h);
    if (it == repOf_.end()) return;
    size_t i = it->second;
    server_.destroy(reps_[i].id);
    scene_->destroy(h);
    repOf_.erase(it);
    reps_.erase(reps_.begin() + long(i));
    for (size_t k = i; k < reps_.size(); ++k) repOf_[reps_[k].handle] = k;
}

std::vector<replica::ObjectId> PlaceServer::bodies() const {
    std::vector<replica::ObjectId> out;
    for (const auto& r : reps_) out.push_back(r.id);
    return out;
}
BodyHandle PlaceServer::bodyHandle(replica::ObjectId id) const {
    for (const auto& r : reps_) if (r.id == id) return r.handle;
    return kNoBody;
}
replica::ObjectId PlaceServer::characterOf(uint8_t slot) const {
    auto it = players_.find(slot);
    return it == players_.end() ? 0 : it->second.object;
}
const physics::CharacterState* PlaceServer::characterState(uint8_t slot) const {
    auto it = players_.find(slot);
    return it == players_.end() ? nullptr : &it->second.state;
}

void PlaceServer::respawn(Player& p, uint8_t slot) {
    b3Vec3 base = config_.spawns[size_t(slot) % config_.spawns.size()];
    // Spread players that share a spawn point over a small grid so the capsules do not start inside each other.
    int k = int(slot / config_.spawns.size());
    p.pushHistory.clear();
    p.state = {};
    p.state.position = add(base, {float(k % 4) * 1.2f - 1.8f, 0, float((k / 4) % 4) * 1.2f - 1.8f});
    scene_->moveCharacter(p.proxy, p.state, true);
}

bool PlaceServer::admits(const std::string& player) const {
    auto it = takeovers_.find(player);
    if (it == takeovers_.end() || it->second.size() < 3) return true;
    const uint64_t window = uint64_t(scene_->tickRate()) * 60;
    return tick_ - it->second.back() >= window;
}

uint8_t PlaceServer::attach(std::unique_ptr<net::Conn> connection, const std::string& player) {
    if (!connection) return 0;
    bool takeover = false;
    if (!player.empty()) {
        if (!admits(player)) { ++stats_.contested; connection->close(); return 0; }
        // SecureUdp can retire the previous connection before Hello reaches join.
        for (const auto& entry : players_) if (entry.second.id == player) takeover = true;
        // A pending Hello must never displace a playing client.
        for (auto it = attached_.begin(); it != attached_.end();) {   // not welcomed yet: nothing to tell
            if (it->second.id != player) { ++it; continue; }
            takeover |= it->second.takeover;
            uint8_t slot = it->first;
            it = attached_.erase(it);
            server_.kick(slot);
        }
    }
    uint8_t slot = server_.attach(std::move(connection));
    if (slot) attached_[slot] = {player, takeover};
    return slot;
}

const std::string& PlaceServer::playerOf(uint8_t slot) const {
    static const std::string none;
    auto it = players_.find(slot);
    return it == players_.end() ? none : it->second.id;
}

replica::ObjectId PlaceServer::characterOfPlayer(const std::string& player) const {
    for (auto& [slot, p] : players_) if (p.id == player) return p.object;
    auto it = away_.find(player);
    return it == away_.end() ? 0 : it->second.object;
}

const physics::CharacterState* PlaceServer::characterStateOf(const std::string& player) const {
    for (auto& [slot, p] : players_) if (p.id == player) return &p.state;
    auto it = away_.find(player);
    return it == away_.end() ? nullptr : &it->second.state;
}

std::string PlaceServer::describe(const Player& p, const std::string& what) const {
    char at[96];
    std::snprintf(at, sizeof at, " at (%.2f, %.2f, %.2f)", p.state.position.x, p.state.position.y, p.state.position.z);
    return "player " + (p.id.empty() ? std::string("(anonymous)") : p.id) + " " + what + at;
}

void PlaceServer::publishPlayerFields(Player& p) {
    int credits = int(world_.get<SpawnBudget>(p.entity).tokens);
    auto lease = bridge_.lease(p.entity);
    if (!fieldDefaults_.empty()) {
        std::string shared, owner;
        if (world_.get<replica::EcsFields>(p.entity).project(shared, owner)) {
            if (!shared.empty()) server_.set(p.object, Schema::kCharFields, text(std::move(shared)));
            if (owner != p.privateFields) {
                p.privateFields = std::move(owner);
                p.lastCredits = -1;
            }
        }
    }
    if (!lease || (p.lastCredits == credits && p.publishedLease == lease)) return;
    net::Bytes payload{uint8_t(credits)};
    payload.insert(payload.end(), p.privateFields.begin(), p.privateFields.end());
    if (bridge_.publishOwner(p.entity, payload)) {
        p.lastCredits = credits;
        p.publishedLease = lease;
    }
}

void PlaceServer::join(uint8_t slot) {
    std::string id;
    bool takeover = false;
    if (auto it = attached_.find(slot); it != attached_.end()) {
        id = std::move(it->second.id);
        takeover = it->second.takeover;
        attached_.erase(it);
    }
    entities_.joined(id,slot);
    Player* kept = nullptr;
    std::optional<Player> moving;
    if (!id.empty()) {
        if (auto it = away_.find(id); it != away_.end()) { moving = std::move(it->second); away_.erase(it); }
        else for (auto pit = players_.begin(); pit != players_.end(); ++pit)
            if (pit->second.id == id && pit->first != slot) {
                // Commit takeover only once the replacement passed schema negotiation.
                server_.send(pit->first, kChannelNotice, {kNoticeReplaced});
                kicking_[pit->first] = tick_ + uint64_t(scene_->tickRate() / 2);
                moving = std::move(pit->second);
                players_.erase(pit);
                takeover = true;
                break;
            }
        if (moving && takeover) {
            ++stats_.replaced;
            auto& history = takeovers_[id];
            history.push_back(tick_);
            const uint64_t window = uint64_t(scene_->tickRate()) * 60;
            while (history.size() > 3 || (!history.empty() && tick_ - history.front() >= window))
                history.pop_front();
        }
        if (moving) kept = &*moving;
    }
    if (kept) {
        // Reconnect: the kept character (position, velocity, spawned boxes) changes owner to the new slot.
        Player p = std::move(*kept);
        p.slot = slot;
        p.awayUntilTick = 0;
        p.lastInputTick = tick_;
        world_.get<replica::RpcInbox>(p.entity) = {};
        p.pushHistory.clear();
        p.inputs.clear();          // the new connection numbers its input frames from the start
        p.buffering = true;
        p.applied = 0;
        p.lastCredits = -1;
        if (!bridge_.setOwner(p.entity, slot)) fail("missing reconnect binding");
        players_[slot] = std::move(p);
        ++stats_.resumed;
        if (onEvent) onEvent(describe(players_[slot], "back on slot " + std::to_string(slot) + ", same character"));
        publishPlayerFields(players_.at(slot));
        server_.send(slot, kChannelScene, staticScene_);
        server_.send(slot, kChannelNotice, {kNoticeResumed});
        return;
    }
    Player p;
    p.id = id;
    p.slot = slot;
    p.proxy = scene_->createCharacter(params_, {0, 0, 0}, slot);
    p.entity = world_.create();
    if (!fieldDefaults_.empty()) world_.add<replica::EcsFields>(p.entity) = fieldDefaults_;
    world_.add<replica::RpcInbox>(p.entity);
    world_.add<SpawnBudget>(p.entity).tokens = config_.spawnBurst;
    p.object = bridge_.bind(p.entity, schema_.character);
    p.lastInputTick = tick_;
    respawn(p, slot);
    if (!bridge_.setOwner(p.entity, slot)) fail("missing player binding");
    server_.set(p.object, Schema::kCharName, text(id.empty() ? "Player " + std::to_string(slot) : id));
    server_.set(p.object, Schema::kCharColor, integer(kPalette[slot % (sizeof(kPalette) / sizeof(kPalette[0]))]));
    players_[slot] = std::move(p);
    ++stats_.joined;
    if (onEvent) onEvent(describe(players_[slot], "joined on slot " + std::to_string(slot)));
    publishPlayerFields(players_.at(slot));
    server_.send(slot, kChannelScene, staticScene_);
}

void PlaceServer::destroyPlayer(Player& p) {
    bridge_.unbind(p.entity);
    world_.destroy(p.entity);
    scene_->destroy(p.proxy);   // boxes it spawned stay in the world
}

void PlaceServer::leave(uint8_t slot) {
    attached_.erase(slot);
    kicking_.erase(slot);
    auto it = players_.find(slot);
    if (it == players_.end()) return;
    Player& p = it->second;
    world_.get<replica::RpcInbox>(p.entity) = {};
    if (!p.id.empty() && reconnectTicks_) {
        // Keep the character: nobody owns it now, it stands (idle steps: gravity, platforms) until the player is back.
        bridge_.setOwner(p.entity, 0);
        p.awayUntilTick = tick_ + reconnectTicks_;
        p.slot = 0;
        if (onEvent) onEvent(describe(p, "dropped, character kept " + std::to_string(reconnectTicks_ / uint64_t(scene_->tickRate())) + " s"));
        auto [old, fresh] = away_.try_emplace(p.id);
        if (!fresh) destroyPlayer(old->second);   // cannot happen (one connection per id), but never leak
        old->second = std::move(p);
    } else {
        destroyPlayer(p);
    }
    players_.erase(it);
}

void PlaceServer::expire() {
    for (auto it = away_.begin(); it != away_.end();) {
        if (tick_ < it->second.awayUntilTick) { ++it; continue; }
        if (onEvent) onEvent(describe(it->second, "did not come back: character removed"));
        destroyPlayer(it->second);
        ++stats_.expired;
        it = away_.erase(it);
    }
}

void PlaceServer::keepStanding(Player& p) {
    // A client that stopped sending (or dropped) still falls and rides platforms (its prediction reconciles later).
    if (tick_ - p.lastInputTick >= 60) { step(p, {}); ++stats_.idleSteps; }
    if (p.state.position.y < config_.killY) respawn(p, p.slot);
    scene_->moveCharacter(p.proxy, p.state);
}

void PlaceServer::step(Player& p, const physics::CharacterInput& in) {
    physics::Pushes pushes;
    physics::stepCharacter(scene_->world(), params_, p.state, in, scene_->dt(), &pushes, p.proxy);
    scene_->applyPushes(pushes);
}

namespace {
constexpr size_t kInputBuffer = 2;     // frames held before applying (absorbs ~2 ticks of arrival jitter)
constexpr size_t kInputCatchUp = 6;    // above this many queued, two frames per tick
constexpr size_t kInputQueueMax = 32;
}

void PlaceServer::input(uint8_t slot, uint32_t seq, const net::Bytes& frame) {
    auto it = players_.find(slot);
    if (it == players_.end()) return;
    Player& p = it->second;
    if (frame.size() != physics::CharacterInput::kPackedSize + 1) ++stats_.badMessages;   // still unpacked safely
    p.inputs.push_back({seq, Input::unpack(frame)});
    if (p.inputs.size() > kInputQueueMax) p.inputs.pop_front();
}

void PlaceServer::apply(Player& p, const Input& in) {
    ++stats_.inputs;
    step(p, in.move);
    p.lastInputTick = tick_;
    if ((in.actions & kActionPush) && tick_ >= p.pushReadyTick) {
        p.pushReadyTick = tick_ + uint64_t(config_.pushCooldownTicks);
        push(p);
    }
}

PlaceServer::PushSample PlaceServer::pushPose(const Player& p) const {
    b3Vec3 fwd{-std::sin(p.state.yaw), 0, -std::cos(p.state.yaw)};
    auto centre = add(add(p.state.position, mul(fwd, config_.pushReach)), {0, params_.height * 0.5f, 0});
    return {tick_, centre, fwd, {}};
}

// GPU-TWIN: exempt — bounded per-connection contact history. Geometry stays in the existing Box3D query.
void PlaceServer::recordPushContacts(Player& p) {
    const auto window = uint64_t(config_.pushLagCompensationMs * scene_->tickRate() / 1000);
    if (!window) return;
    auto& history = p.pushHistory;
    while (!history.empty() && tick_ - history.front().tick > window) history.pop_front();
    auto sample = pushPose(p);
    physics::QueryFilter filter;
    filter.mask = physics::kCategoryDynamic;
    // overlapSphere returns unique handles in stable order. Dense crowds retain
    // normal live queries even if their historical candidate list is truncated.
    for (auto h : scene_->overlapSphere(sample.centre, config_.pushRadius, filter)) {
        if (sample.contacts.size() == 32) break;
        sample.contacts.emplace_back(h, scene_->position(h));
    }
    history.push_back(std::move(sample));
}

void PlaceServer::push(Player& p) {
    ++stats_.pushes;
    const auto pose = pushPose(p);
    physics::QueryFilter f;
    f.mask = physics::kCategoryDynamic;
    b3Vec3 dir{pose.forward.x * 0.94f, 0.34f, pose.forward.z * 0.94f};
    auto impulse = [&](BodyHandle h) {
        float mass = b3Body_GetMass(scene_->native(h));
        scene_->applyImpulse(h, mul(dir, std::min(mass, config_.pushMaxMass) * config_.pushSpeed));
        ++stats_.pushedBodies;
    };
    const auto live = scene_->overlapSphere(pose.centre, config_.pushRadius, f);
    for (auto h : live) impulse(h);
    if (p.pushHistory.empty()) return;

    // Select exactly one past tick from host measurements, never a client timestamp.
    const auto hz = uint64_t(scene_->tickRate());
    const auto rtt = server_.rttMs(p.slot);
    if (!rtt) return;
    const auto age = std::min(config_.pushLagCompensationMs * hz / 1000,
                              (rtt * hz + 1000) / 2000 + kInputBuffer - 1);
    if (!age || age >= p.pushHistory.size()) return;
    const auto& past = p.pushHistory[p.pushHistory.size() - 1 - age];
    auto nearby = [&](b3Vec3 a, b3Vec3 b) {
        float x = a.x-b.x, y = a.y-b.y, z = a.z-b.z;
        return x*x + y*y + z*z <= config_.pushRadius * config_.pushRadius;
    };
    if (past.tick + age != tick_ || !nearby(pose.centre, past.centre) ||
        pose.forward.x*past.forward.x + pose.forward.z*past.forward.z < 0.9f) return;
    for (const auto& [h, position] : past.contacts) {
        if (!scene_->valid(h) || std::binary_search(live.begin(), live.end(), h) ||
            !nearby(position, scene_->position(h))) continue;
        impulse(h);
        ++stats_.compensatedBodies;
    }
}

void PlaceServer::spawnBox(uint8_t slot, Player& p) {
    double& tokens = world_.get<SpawnBudget>(p.entity).tokens;
    if (tokens < 1 || int(reps_.size()) >= config_.maxBodies || config_.maxSpawnedPerPlayer == 0) {
        ++stats_.spawnDenied;
        server_.send(slot, kChannelSpawnDenied, {});
        return;
    }
    if (int(p.spawned.size()) >= config_.maxSpawnedPerPlayer) {   // the oldest one of this player makes room
        untrack(p.spawned.front());
        p.spawned.pop_front();
    }
    float s = std::sin(p.state.yaw), c = std::cos(p.state.yaw);
    physics::BodyDesc d;
    d.shape = physics::ShapeKind::Box;
    d.size = config_.boxSize;
    d.density = 200;
    d.position = add(p.state.position, {-s * 1.6f, params_.height + 0.8f, -c * 1.6f});
    BodyHandle h = scene_->create(d);
    if (h == kNoBody) { ++stats_.spawnDenied; server_.send(slot, kChannelSpawnDenied, {}); return; }
    tokens -= 1;
    BodyLook look;
    look.shape = Shape::Box;
    look.size = {d.size.x, d.size.y, d.size.z};
    look.color = kPalette[(colorSeed_++ * 5) % (sizeof(kPalette) / sizeof(kPalette[0]))];
    track(h, look, slot);
    p.spawned.push_back(h);
    ++stats_.spawned;
}

std::optional<Json> PlaceServer::playerValue(uint8_t slot, const std::string& key) const {
    auto it = players_.find(slot);
    if (it == players_.end()) return {};
    const auto* fields = world_.tryGetConst<replica::EcsFields>(it->second.entity);
    return fields ? fields->value(key) : std::nullopt;
}

bool PlaceServer::setPlayerValue(uint8_t slot, const std::string& key, const Json& value) {
    auto it = players_.find(slot);
    return !fieldDefaults_.empty() && it != players_.end() &&
        world_.get<replica::EcsFields>(it->second.entity).write(key,value,replica::EcsFields::Origin::Server);
}

bool PlaceServer::setPlayerField(uint8_t slot, const std::string& key, int64_t value) {
    auto it = players_.find(slot);
    return !fieldDefaults_.empty() && it != players_.end() &&
        world_.get<replica::EcsFields>(it->second.entity).set(key, value, replica::EcsFields::Origin::Server);
}

std::optional<int32_t> PlaceServer::playerField(uint8_t slot, const std::string& key) const {
    auto it = players_.find(slot);
    if (fieldDefaults_.empty() || it == players_.end()) return {};
    const auto* fields = world_.tryGetConst<replica::EcsFields>(it->second.entity);
    return fields ? fields->get(key) : std::nullopt;
}

void PlaceServer::rpc(Player& p, const net::Bytes& payload) {
    replica::RpcMessage m;
    if (!replica::decodeRpc(payload,m) || !m.request || m.accepted) { ++stats_.badMessages; return; }
    auto& inbox = world_.get<replica::RpcInbox>(p.entity);
    const auto* route = rpcCatalog_.call(m.name);
    if (m.request > inbox.lastRequest && server_.ownerOf(m.object)==p.slot && server_.ownerLease(m.object)==m.lease) {
        inbox.lastRequest = m.request; // reliable and ordered, consume refusals too
        // Preview the charge. Bad arguments, wrong targets and failed writes
        // neither consume tokens nor count as rate-limited calls.
        replica::RpcBucket next;
        auto allow=[&] {
            if (!route->cooldownTicks) return true;
            if (!route->checked(m.value)) return false;
            if (auto it=inbox.buckets.find(m.name);it!=inbox.buckets.end()) next=it->second;
            if (next.spend(m.object,m.lease,tick_,route->cooldownTicks,route->burst)) return true;
            ++stats_.rpcRateLimited;
            return false;
        };
        if (route && route->target.empty() && m.object == p.object && bridge_.accepts(p.entity,p.slot,m.lease) && allow()) {
            auto* fields = world_.tryGet<replica::EcsFields>(p.entity);
            m.accepted = fields && fields->write(route->field,m.value,replica::EcsFields::Origin::VerifiedOwner);
            if (m.accepted) m.value = *fields->value(route->field);
        } else if (route && !route->target.empty() && entities_.find(route->target)==m.object && allow()) {
            m.accepted = entities_.request(m.object,p.slot,m.lease,route->field,m.value);
            if (m.accepted) m.value = *entities_.value(m.object,route->field);
        }
        if (m.accepted && route->cooldownTicks) inbox.buckets[m.name]=next;
    }
    if (!m.accepted) {
        ++stats_.badMessages;
        m.value = Json{};
    }
    server_.send(p.slot,kChannelRpcReply,replica::encodeRpc(m));
    if (!m.accepted) return;
    inbox.push(m);
    m.name = route->event;
    server_.send(p.slot,kChannelRpcEvent,replica::encodeRpc(m));
}

std::optional<replica::RpcMessage> PlaceServer::takeRpc(uint8_t slot) {
    auto it = players_.find(slot);
    if (it==players_.end()) return {};
    return world_.get<replica::RpcInbox>(it->second.entity).take([&](const auto& m) {
        return server_.ownerOf(m.object)==slot && server_.ownerLease(m.object)==m.lease;
    });
}

bool PlaceServer::emitEvent(replica::ObjectId id, const std::string& name, const Json& value) {
    const auto* route = rpcCatalog_.event(name);
    if (!route || !id) return false;
    auto slot = server_.ownerOf(id);
    auto lease = server_.ownerLease(id);
    if (!slot || !lease || !players_.contains(slot)) return false;
    if ((route->target.empty()?characterOf(slot):entities_.find(route->target))!=id) return false;
    auto checked = route->checked(value);
    if (!checked) return false;
    server_.send(slot,kChannelRpcEvent,replica::encodeRpc({id,lease,0,name,*checked,true,true}));
    return true;
}

void PlaceServer::message(uint8_t slot, uint16_t channel, const net::Bytes& payload) {
    auto it = players_.find(slot);
    if (it == players_.end()) return;
    if (channel == kChannelRpc) { rpc(it->second,payload); return; }
    if ((channel == kChannelTypedField || channel == kChannelPrediction) && payload.size() <= 1112) {
        ByteReader reader(payload.data(),payload.size());
        const auto id = reader.u32();
        const auto token = reader.u64();
        const auto key = reader.str();
        const auto encoded = reader.str();
        const auto seq = channel == kChannelPrediction ? reader.u32() : 0;
        bool accepted = false;
        if (reader.ok() && reader.atEnd() && key.size() <= 64 && encoded.size() <= 1024) {
            try {
                const auto value = Json::parse(encoded);
                auto& p = it->second;
                if (rpcCatalog_.protects(key,[&](const std::string& target) {
                    return id==(target.empty()?p.object:entities_.find(target));
                })) { ++stats_.badMessages; return; }
                if (channel == kChannelPrediction)
                    accepted = entities_.predict(id,slot,token,seq,key,value);
                else if (id == p.object && !fieldDefaults_.empty() && bridge_.accepts(p.entity,slot,token))
                    accepted = world_.get<replica::EcsFields>(p.entity).write(key,value,replica::EcsFields::Origin::VerifiedOwner);
                else accepted = entities_.request(id,slot,token,key,value);
            } catch (const JsonError&) {}
        }
        if (!accepted) ++stats_.badMessages;
    } else if (channel == kChannelField && !fieldDefaults_.empty() && payload.size() <= 84) {
        ByteReader reader(payload.data(), payload.size());
        const auto token = reader.u64();
        const auto key = reader.str();
        const auto value = reader.i64();
        const auto entity = it->second.entity; // never take a target entity from the client
        if (!reader.ok() || !reader.atEnd() || !bridge_.accepts(entity, slot, token) ||
            rpcCatalog_.protects(key,[](const std::string& target){return target.empty();}) ||
            !world_.get<replica::EcsFields>(entity).set(key, value, replica::EcsFields::Origin::VerifiedOwner))
            ++stats_.badMessages;
    } else if (channel == kChannelSpawnBox && payload.size() == 8) {
        ByteReader reader(payload.data(), payload.size());
        if (bridge_.accepts(it->second.entity, slot, reader.u64())) spawnBox(slot, it->second);
        else ++stats_.badMessages;
    }
    else if (channel == kChannelPing && payload.size() == 8) server_.send(slot, kChannelPing, payload);
    else ++stats_.badMessages;
}

void PlaceServer::syncBodies() {
    std::vector<BodyHandle> fallen;
    for (auto& r : reps_) {
        bool awake = scene_->awake(r.handle);
        if (!awake && !r.awake) continue;              // sleeping bodies cost nothing
        b3Vec3 pos = scene_->position(r.handle);
        if (pos.y < config_.killY) {
            if (r.spawnedBy) { fallen.push_back(r.handle); continue; }
            // Resetting a fallen body preserves its handle but breaks contact continuity.
            for (auto& [slot, player] : players_)
                for (auto& sample : player.pushHistory)
                    std::erase_if(sample.contacts, [&](const auto& item) { return item.first == r.handle; });
            scene_->setTransform(r.handle, r.start, r.startRot);
            scene_->setLinearVelocity(r.handle, {0, 0, 0});
            scene_->setAngularVelocity(r.handle, {0, 0, 0});
            pos = r.start;
        }
        const b3Quat q = scene_->rotation(r.handle);
        const b3Vec3 v = awake ? scene_->linearVelocity(r.handle)
                               : b3Vec3{0, 0, 0};
        // Four fields share one replica object/layout lookup. Values keep
        // the original field order and per-field quantization/reliable policy.
        const replica::FieldUpdate fields[] = {
            {Schema::kBodyPos, vec3(pos.x, pos.y, pos.z)},
            {Schema::kBodyRot, quatValue(q)},
            {Schema::kBodySleeping, integer(!awake)},
            {Schema::kBodyVelocity, vec3(v.x, v.y, v.z)},
        };
        server_.setFields(r.id, fields);
        r.awake = awake;
    }
    for (BodyHandle h : fallen) {
        for (auto& [slot, p] : players_) p.spawned.erase(std::remove(p.spawned.begin(), p.spawned.end(), h), p.spawned.end());
        for (auto& [id, p] : away_) p.spawned.erase(std::remove(p.spawned.begin(), p.spawned.end(), h), p.spawned.end());
        untrack(h);
    }
}

void PlaceServer::syncCharacters() {
    for (auto& [id, p] : away_) {
        const auto& st = p.state;
        const replica::FieldUpdate fields[] = {
            {Schema::kCharPos, vec3(st.position.x, st.position.y, st.position.z)},
            {Schema::kCharVelocity, vec3(st.velocity.x, st.velocity.y, st.velocity.z)},
            {Schema::kCharGrounded, integer(st.grounded)},
        };
        bridge_.publish(p.entity, fields);
    }
    for (auto& [slot, p] : players_) {
        const auto& st = p.state;
        const replica::FieldUpdate fields[] = {
            {Schema::kCharPos, vec3(st.position.x, st.position.y, st.position.z)},
            {Schema::kCharYaw, yawValue(st.yaw)},
            {Schema::kCharVelocity, vec3(st.velocity.x, st.velocity.y, st.velocity.z)},
            {Schema::kCharGrounded, integer(st.grounded)},
            {Schema::kCharInput, integer(int64_t(p.applied & 0xFFFFu))},
        };
        bridge_.publish(p.entity, fields);
        publishPlayerFields(p);
        server_.setViewer(slot, {st.position.x, st.position.y, st.position.z});
    }
}

void PlaceServer::update(uint64_t nowMs) {
    using TickClock = std::chrono::steady_clock;
    const auto t0 = TickClock::now();
    auto sampleStart = t0;
    const bool samplePhases = tickPhaseProfiling_;
    // No allocations, network I/O or logging during measurement; all
    // values are diagnostic-only sums over the same real server ticks.
    auto phase = [&](double& totalMs) {
        if (!samplePhases) return;
        const auto t = TickClock::now();
        totalMs += std::chrono::duration<double,std::milli>(
            t - sampleStart).count();
        sampleStart = t;
    };
    server_.poll(nowMs);                 // input frames (onInput, queued per player), messages
    phase(stats_.phases.pollMs);
    for (auto it = kicking_.begin(); it != kicking_.end();) {
        if (tick_ < it->second) { ++it; continue; }
        uint8_t slot = it->first;
        it = kicking_.erase(it);
        server_.kick(slot);
    }
    const float dt = scene_->dt();
    expire();
    for (auto& [id, p] : away_) keepStanding(p);
    for (auto& [slot, p] : players_) {
        if (config_.pushLagCompensationMs) recordPushContacts(p);
        if (p.inputs.empty()) { if (!p.buffering) ++stats_.inputUnderruns; p.buffering = true; }
        else if (p.buffering && p.inputs.size() >= kInputBuffer) p.buffering = false;
        if (p.buffering) continue;
        size_t n = p.inputs.size() > kInputCatchUp ? 2 : 1;
        if (n == 2) ++stats_.inputCatchUps;
        for (size_t k = 0; k < n && !p.inputs.empty(); ++k) {
            p.applied = p.inputs.front().first;
            Input in = p.inputs.front().second;
            p.inputs.pop_front();
            apply(p, in);
        }
    }
    for (auto& [slot, p] : players_) {
        keepStanding(p);
        std::erase_if(world_.get<replica::RpcInbox>(p.entity).buckets,[&](const auto& entry) {
            const auto& bucket=entry.second;
            return server_.ownerOf(bucket.object)!=slot || server_.ownerLease(bucket.object)!=bucket.lease;
        });
        double& tokens = world_.get<SpawnBudget>(p.entity).tokens;
        tokens = std::min<double>(config_.spawnBurst, tokens + config_.spawnPerSecond * dt);
    }
    for (const auto& m : movers_) {
        scene_->moveKinematic(m.handle, moverPosition(m.start, m.offset, m.period, tick_ + 1, dt), m.rot);
    }
    phase(stats_.phases.playersMs);
    scene_->step();
    phase(stats_.phases.physicsMs);
    ++tick_;
    syncBodies();
    syncCharacters();
    entities_.flush();
    streams_->flush();
    if (tick_ % 30 == 0 || tick_ == 1) {
        server_.set(game_, Schema::kGameTick, integer(int64_t(tick_)));
        server_.set(game_, Schema::kGamePlayers, integer(int64_t(players_.size())));
        server_.set(game_, Schema::kGameBodies, integer(int64_t(reps_.size())));
    }
    phase(stats_.phases.syncMs);
    server_.tick();
    server_.broadcast(nowMs);
    phase(stats_.phases.broadcastMs);
    const double ms = std::chrono::duration<double, std::milli>(
        TickClock::now() - t0).count();
    if (samplePhases) ++stats_.phases.samples;
    ++stats_.ticks;
    stats_.tickMsSum += ms;
    stats_.tickMsWorst = std::max(stats_.tickMsWorst, ms);
}
}
