#pragma once
#include "SceneEntityOps.h"
#include "engine/mechanics/TransmuteDocument.h"

namespace aiverse::editor {
inline void registerTransmuteOps(Workspace& ws) {
    namespace tx = lib::mechanics::transmute;
    auto read = [&ws](const Json& p) {
        if (ws.project.dir.empty() || ws.map.path.empty())
            throw std::runtime_error("Open a saved map before editing TRANSMUTE");
        const auto ref = resolveSceneEntity(ws,p);
        if (ref.source != DocumentEntityRef::Source::MapEntity)
            throw std::runtime_error("TRANSMUTE requires a map entity");
        const auto& comps = ws.map.data.entities.at(ref.index).extra["components"];
        if (!comps.isNull() && !comps.isObject()) throw std::runtime_error("Invalid components object");
        Json out = Json::object();
        out.set("entityId",p["entityId"]);
        out.set("map",Json::string(ws.relative(ws.map.path)));
        out.set("revision",Json::string(std::to_string(ws.map.revision)));
        out.set("present",Json::fromBool(comps.has(tx::kBodyKey)));
        tx::BodyConfig cfg;
        if (comps.has(tx::kBodyKey) && !tx::readBodyConfig(comps[tx::kBodyKey],cfg))
            throw std::runtime_error("Invalid TransmuteBody document");
        out.set("config",tx::writeBodyConfig(cfg));
        return out;
    };
    ws.registerOp({"transmute_get",
        "Inspect a scene_entity_list map entity. Returns defaults when absent, plus map and revision for transmute_set.",
        Json::parse(R"({"type":"object","properties":{"entityId":{"type":"string"}},"required":["entityId"],"additionalProperties":false})"),
        read,false});

    auto schema = Json::parse(R"({"type":"object","properties":{"entityId":{"type":"string"},"map":{"type":"string"},"revision":{"type":"string"},"remove":{"type":"boolean"}},"required":["entityId","map","revision"],"additionalProperties":false})");
    Json fields = Json::object();
    for (const auto& f : tx::bodyNumbers) {
        Json def = Json::object();
        def.set("type",Json::string("number"));
        def.set("minimum",Json::number(f.low));
        def.set("maximum",Json::number(f.high));
        fields.set(f.key,def);
    }
    for (const auto& f : tx::bodyIntegers)
        fields.set(f.key, Json::parse(R"({"type":"integer","minimum":0,"maximum":4294967295})"));
    for (const auto& f : tx::bodyFlags) fields.set(f.key,Json::parse(R"({"type":"boolean"})"));
    auto patch = Json::parse(R"({"type":"object","minProperties":1,"additionalProperties":false})");
    patch.set("properties",fields);
    schema.member("properties").set("patch",patch);
    ws.registerOp({"transmute_set",
        "Add or patch TransmuteBody, or remove it with remove:true. Supply map and revision from transmute_get. One undo step. Persist with map_save.",
        schema,[&ws,read](const Json& p) {
            for (const auto& [key,v] : p.members()) {
                (void)v;
                if (key!="entityId" && key!="map" && key!="revision" && key!="remove" && key!="patch")
                    throw std::runtime_error("Unknown TRANSMUTE argument");
            }
            const auto prior = read(p);
            if (prior["map"] != p["map"] || prior["revision"] != p["revision"])
                throw std::runtime_error("Stale map or revision. Read transmute_get again");
            if (p.has("remove") && p["remove"].type()!=Json::Type::Bool)
                throw std::runtime_error("remove must be boolean");
            const auto ref = resolveSceneEntity(ws,p);
            auto& target = ws.map.data.entities.at(ref.index);
            auto components = target.extra["components"];
            if (components.isNull()) components = Json::object();
            if (p.getBool("remove")) {
                if (p.has("patch") || !components.erase(tx::kBodyKey))
                    throw std::runtime_error("Remove requires an existing component and no patch");
            } else {
                const int type = ws.project.rules.findType(target.type);
                if (type >= 0 && ws.project.rules.types[size_t(type)].collider)
                    throw std::runtime_error("TRANSMUTE requires a spawned ECS entity");
                tx::BodyConfig config;
                if (!p["patch"].size() || !tx::readBodyConfig(prior["config"],config) ||
                    !tx::patchBodyConfig(p["patch"],config))
                    throw std::runtime_error("Invalid TRANSMUTE property or range");
                if (prior.getBool("present") && tx::writeBodyConfig(config)==prior["config"]) return prior;
                components.set(tx::kBodyKey,tx::writeBodyConfig(config));
            }
            auto next = target.extra;
            next.set("components",std::move(components));
            ws.map.beginEdit();
            target.extra = std::move(next);
            ws.map.touched();
            return read(p);
        },false});
}
} // namespace aiverse::editor
