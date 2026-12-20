#pragma once
#include "engine/data/Json.h"
#include "engine/net/replica/ReplicaPrefab.h"
#include "engine/sim/CommonComponents.h"
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>

namespace aiverse::net::replica {

// GPU-TWIN: exempt — bounded validation, native member access and reliable I/O.
class EcsFields {
    friend class EcsMirrors;
    friend class EcsEntities;
    std::string visual_;
    float radius_ = 0, priority_ = 1;
    ReplicaPlayback playback_;
    bool localVisual_ = false;
    bool publicBinding(const char* member) const {
        for (const auto& [key,field] : entries_)
            if (field.binding == member && field.read == "public") return true;
        return false;
    }
public:
    enum class Origin { Server, VerifiedOwner };
private:
    struct Entry {
        std::string type, read, binding;
        bool ownerWrites;
        double low, high;
        Json value;
    };
    std::map<std::string, Entry> entries_;
    bool dirty_ = true;
    std::map<std::string,Json> predicted_; // owner-only validation policy, never sent to observers

    static double numeric(const Json& j) {
        if (!j.isNumber()) return NAN;
        // Json retains the original literal. Reject partial conversions such as 1e.
        const auto token = j.dump(-1);
        char* end = nullptr;
        const double n = std::strtod(token.c_str(), &end);
        return !token.empty() && end == token.data()+token.size() && std::isfinite(n) ? n : NAN;
    }
    static bool integer(const Json& j) {
        if (!j.isNumber()) return false;
        const auto s = j.dump(-1);
        int32_t n = 0;
        auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), n);
        return error == std::errc{} && end == s.data() + s.size();
    }
    static Json scalar(double d) {
        char s[32];
        std::snprintf(s, sizeof s, "%.9g", double(float(d)));
        for (auto& c : s) {
            if (!c) break;
            if (c == ',') c = '.';
        }
        return Json::numberText(s);
    }
    static bool normalize(const Entry& e, Json& j) {
        if (e.type == "bool") return j.type() == Json::Type::Bool;
        if (e.type == "string") return j.isString() && j.dump(-1).size() <= 256;
        if (e.type == "int") return integer(j) && j.integer() >= e.low && j.integer() <= e.high;
        auto valid = [&](double n) { return n >= e.low && n <= e.high && std::isfinite(float(n)); };
        if (e.type == "float") {
            if (!valid(numeric(j))) return false;
            j = scalar(numeric(j));
            return true;
        }
        const bool rotation = e.type == "quat";
        const size_t count = rotation ? 4 : e.type == "vec3" ? 3 : 2;
        if (!j.isArray() || j.size() != count) return false;
        double norm = 0;
        for (const auto& v : j.items()) {
            double n = numeric(v);
            if (!std::isfinite(float(n)) || (!rotation && !valid(n))) return false;
            norm += n*n;
        }
        if (rotation && !(norm > 1e-20)) return false;
        const double scale = rotation ? 1/std::sqrt(norm) : 1;
        Json result = Json::array();
        for (const auto& v : j.items()) result.push(scalar(numeric(v)*scale));
        j = std::move(result);
        return true;
    }

    static Json vector(Vec3 v) {
        auto result = Json::array();
        for (auto part : {v.x, v.y, v.z}) result.push(scalar(part.toDouble()));
        return result;
    }
    static Json quaternion(Rotation r) {
        auto result = vector({r.x,r.y,r.z});
        result.push(scalar(r.w.toDouble()));
        return result;
    }
    // Explicit allowlist. No offsets, reflection writes or ownership component.
    static Json sample(const World& world, Entity id, const std::string& b) {
        if (b == "Rotation") {
            if (auto* r = world.tryGetConst<Rotation>(id)) return quaternion(*r);
        } else if (b.starts_with("Transform.")) {
            if (auto* t = world.tryGetConst<Transform>(id))
                return b == "Transform.pos" ? vector(t->pos) : scalar(t->yaw.toDouble());
        } else if (auto* t = world.tryGetConst<LocalTransform>(id)) {
            if (b == "LocalTransform.rotation") return quaternion(t->rotation);
            return vector(b == "LocalTransform.position" ? t->position : t->scale);
        }
        return {};
    }
    static bool apply(World& world, Entity id, const Entry& e, const Json& j, bool create) {
        // A fixed-point build may round past a field limit. Check the stored
        // representation before touching ECS, including prevPos.
        auto fits = [&](const Json& component) {
            double n = numeric(component);
            if (!std::isfinite(n) || std::abs(n)>1e12) return false;
            double stored = numeric(scalar(realFromDouble(n).toDouble()));
            return stored >= e.low && stored <= e.high;
        };
        if (e.type == "float" && !fits(j)) return false;
        if (e.type == "vec3") for (const auto& v : j.items()) if (!fits(v)) return false;
        auto part = [&](size_t i) { return realFromDouble(numeric(j[i])); };
        auto vec = [&] { return Vec3{part(0),part(1),part(2)}; };
        auto rot = [&] { return Rotation{part(0),part(1),part(2),part(3)}; };
        const auto& b = e.binding;
        if (b == "Rotation") {
            if (create && !world.has<Rotation>(id)) world.add<Rotation>(id);
            auto* r = world.tryGet<Rotation>(id);
            if (!r) return false;
            *r = rot();
        } else if (b.starts_with("Transform.")) {
            if (create && !world.has<Transform>(id)) world.add<Transform>(id);
            auto* t = world.tryGet<Transform>(id);
            if (!t) return false;
            if (b == "Transform.pos") {
                t->prevPos = create ? vec() : t->pos;
                t->pos = vec();
            } else t->yaw = realFromDouble(numeric(j));
        } else {
            if (create && !world.has<LocalTransform>(id)) world.add<LocalTransform>(id);
            auto* t = world.tryGet<LocalTransform>(id);
            if (!t) return false;
            if (b == "LocalTransform.rotation") t->rotation = rot();
            else if (b == "LocalTransform.position") t->position = vec();
            else t->scale = vec();
        }
        return true;
    }
public:
    static EcsFields read(const Json& scene) {
        EcsFields result;
        if (!scene.has("replication")) return result;
        const auto& rows = scene["replication"];
        if (!rows.isArray() || rows.size() > 32) throw std::runtime_error("expected up to 32 fields per entity");
        std::set<std::string> bindings;
        size_t shared = 2, owner = 2;
        for (const auto& row : rows.items()) {
            const auto key = row.getStr("key"), writer = row.getStr("write");
            const auto dot = key.find('.');
            size_t animationKeys=0;
            for (auto k:{"prefab","clip","loop","speed","fade"}) animationKeys+=row.has(k);
            if (animationKeys && row.getStr("visual")!="prefab")
                throw std::runtime_error("animation settings require a prefab visual");
            const size_t interestKeys = size_t(row.has("radius")) + size_t(row.has("priority"));
            if (interestKeys && !row.has("visual"))
                throw std::runtime_error("interest settings require a visual position");
            if (row.size() != 6 + size_t(row.has("prediction")) + animationKeys + interestKeys + size_t(row.has("type")) + size_t(row.has("binding")) + size_t(row.has("visual")) ||
                key.size() > 64 || dot == std::string::npos || !dot || dot + 1 == key.size() ||
                key.find('.', dot + 1) != std::string::npos ||
                key.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.") != std::string::npos)
                throw std::runtime_error("invalid Component.field definition");
            Entry e{row.has("type") ? row.getStr("type") : "int", row.getStr("read"), row.getStr("binding"),
                    writer == "owner", numeric(row["min"]), numeric(row["max"]), row["initial"]};
            if ((e.read != "public" && e.read != "server" && e.read != "owner") ||
                (writer != "server" && (!e.ownerWrites || e.read == "server")))
                throw std::runtime_error("invalid replication permissions");
            static const std::map<std::string,size_t> sizes{
                {"int",11},{"float",16},{"bool",5},{"string",256},{"vec2",35},{"vec3",52},{"quat",69}};
            static const std::map<std::string,std::string> native{
                {"Transform.pos","vec3"},{"Transform.yaw","float"},{"Rotation","quat"},
                {"LocalTransform.position","vec3"},{"LocalTransform.scale","vec3"},{"LocalTransform.rotation","quat"}};
            if (!sizes.contains(e.type) || !(e.low <= e.high) || !std::isfinite(float(e.low)) ||
                !std::isfinite(float(e.high)) || (e.type == "int" && (!integer(row["min"]) || !integer(row["max"]))))
                throw std::runtime_error("invalid replication type or bounds");
            if (row.has("binding") && (!native.contains(e.binding) || native.at(e.binding) != e.type ||
                !bindings.insert(e.binding).second || std::abs(e.low)>1e12 || std::abs(e.high)>1e12 ||
                (e.binding == "Transform.yaw" && (e.low<0 || e.high>=1))))
                throw std::runtime_error("invalid or duplicate native member binding");
            if (row.has("visual")) {
                const auto shape = row.getStr("visual");
                if (!result.visual_.empty() || (shape != "box" && shape != "sphere" && shape != "prefab") ||
                    e.read != "public" || (e.binding != "Transform.pos" && e.binding != "LocalTransform.position") ||
                    e.low < -1024 || e.high > 1024)
                    throw std::runtime_error("visual requires one public position within [-1024,1024]");
                if (shape=="prefab") {
                    auto& p=result.playback_;
                    p.prefab=row.getStr("prefab");
                    p.clip.name=row.getStr("clip");
                    if (row.has("speed")) p.clip.speed=float(numeric(row["speed"]));
                    if (row.has("fade")) p.fade=float(numeric(row["fade"]));
                    p.clip.loop=row.getBool("loop",true);
                    if (!p.valid() || (row.has("loop") && row["loop"].type()!=Json::Type::Bool) ||
                        (row.has("clip") && !row["clip"].isString()))
                        throw std::runtime_error("invalid network prefab playback");
                }
                const double radius = row.has("radius") ? numeric(row["radius"]) : 0;
                const double priority = row.has("priority") ? numeric(row["priority"]) : 1;
                if (!(radius == 0 || (radius >= 0.1 && radius <= 1024)) ||
                    !(priority >= 0.1 && priority <= 10))
                    throw std::runtime_error("invalid visual radius or snapshot priority");
                result.radius_ = float(radius);
                result.priority_ = float(priority);
                result.visual_ = shape;
                result.localVisual_ = e.binding == "LocalTransform.position";
            }
            if (!normalize(e, e.value) || !result.entries_.emplace(key, e).second)
                throw std::runtime_error("invalid initial value or duplicate replication key");
            if (row.has("prediction")) {
                if (row["prediction"].type()!=Json::Type::Bool)
                    throw std::runtime_error("prediction must be boolean");
                if (row.getBool("prediction")) {
                    if (!e.ownerWrites) throw std::runtime_error("prediction requires owner writes");
                    Json rule=Json::object();
                    rule.set("type",Json::string(e.type));
                    rule.set("min",row["min"]);
                    rule.set("max",row["max"]);
                    if (e.read=="public" && !e.binding.empty()) rule.set("binding",Json::string(e.binding));
                    if (result.predicted_.empty()) owner+=40; // envelope and uint32 acknowledgement
                    owner+=key.size()+rule.dump(-1).size()+16+sizes.at(e.type);
                    result.predicted_.emplace(key,std::move(rule));
                }
            }
            if (e.read != "server") {
                auto& bytes = e.read == "public" ? shared : owner;
                bytes += key.size()+4+sizes.at(e.type);
                if (bytes > 4095 || owner > 4095) throw std::runtime_error("replication projection exceeds reliable payload limit");
            }
        }
        // Mirror publishVisual's choice of transform space and rotation source.
        for (auto& [key,rule]:result.predicted_) {
            auto name=rule.getStr("binding");
            if (result.visual_.empty() || name.starts_with("LocalTransform.")!=result.localVisual_ ||
                (name=="Transform.yaw" && result.publicBinding("Rotation"))) rule.erase("binding");
        }
        return result;
    }
    static bool normalizePrediction(const Json& rule, Json& value) {
        Entry e{rule.getStr("type"),"owner","",true,numeric(rule["min"]),numeric(rule["max"]),{}};
        return normalize(e,value);
    }
    bool empty() const { return entries_.empty(); }
    bool bound() const {
        for (const auto& [key,e] : entries_) if (!e.binding.empty()) return true;
        return false;
    }
    // Only initialize defaults for newly authored entities. Existing native
    // entities retain their state and must already have the selected members.
    bool sync(World& world, Entity id, bool initialize = false) {
        if (!world.alive(id)) return false;
        for (auto& [key,e] : entries_) if (!e.binding.empty()) {
            if (initialize && !apply(world,id,e,e.value,true)) return false;
            auto current = sample(world,id,e.binding);
            if (!normalize(e,current)) return false;
            if (current != e.value) {
                e.value = std::move(current);
                if (e.read != "server") dirty_ = true;
            }
        }
        return true;
    }
    std::optional<Json> value(const std::string& key) const {
        auto it = entries_.find(key);
        if (it == entries_.end()) return {};
        return it->second.value;
    }
    std::optional<int32_t> get(const std::string& key) const {
        auto it = entries_.find(key);
        if (it == entries_.end() || it->second.type != "int") return {};
        return int32_t(it->second.value.integer());
    }
    bool write(const std::string& key, Json value, Origin origin, World* world = nullptr, Entity id = {}) {
        auto it = entries_.find(key);
        if (it == entries_.end()) return false;
        auto& e = it->second;
        if ((origin != Origin::Server && !e.ownerWrites) || !normalize(e,value)) return false;
        if (!e.binding.empty()) {
            if (!world || !world->alive(id) || !apply(*world,id,e,value,false)) return false;
            value = sample(*world,id,e.binding);
            if (!normalize(e,value)) return false;
        }
        if (value != e.value && e.read != "server") dirty_ = true;
        e.value = std::move(value);
        return true;
    }
    // A receiving host supplies its own trusted policy and a local mirror.
    // Never use a peer-provided member path or overwrite an authority world.
    bool applyToMirror(World& mirror, Entity id, const std::string& key, Json value) const {
        auto it = entries_.find(key);
        if (!mirror.alive(id) || it == entries_.end()) return false;
        const auto& e = it->second;
        return e.read != "server" && !e.binding.empty() && normalize(e,value) && apply(mirror,id,e,value,false);
    }
    bool set(const std::string& key, int64_t value, Origin origin) {
        auto it = entries_.find(key);
        return it != entries_.end() && it->second.type == "int" && write(key, Json::number(value), origin);
    }
    bool project(std::string& shared, std::string& owner, bool initial = false) {
        if (!dirty_ && !initial) return false;
        Json a = Json::object(), b = Json::object();
        for (const auto& [key, e] : entries_) {
            if (e.read == "server") continue;
            (e.read == "public" ? a : b).set(key, e.value);
        }
        shared = a.size() ? a.dump(-1) : "";
        owner = b.size() ? b.dump(-1) : "";
        dirty_ = false;
        return true;
    }
};
} // namespace aiverse::net::replica
