#pragma once
#include "SceneEntityOps.h"
#include "engine/mechanics/MechanicDocument.h"

namespace aiverse::editor {
inline void registerMechanicOps(Workspace& ws) {
    namespace ma=lib::mechanics::authoring;
    Json ids=Json::array(), catalog=Json::array();
    for (auto group : ma::groups) for (const auto& spec : group) {
        ids.push(Json::string(spec.id));
        Json item=Json::object(), fields=Json::object();
        item.set("componentId",Json::string(spec.id));
        item.set("description",Json::string(spec.description));
        item.set("defaults",ma::defaults(spec));
        for (const auto& f : spec.fields) {
            Json field=Json::object();
            field.set("label",Json::string(f.label));
            field.set("minimum",Json::number(int64_t(f.low)));
            field.set("maximum",Json::number(int64_t(f.high)));
            fields.set(f.key,std::move(field));
        }
        item.set("fields",std::move(fields));
        catalog.push(std::move(item));
    }
    ws.registerOp({"mechanic_list","List native mechanics, integer settings, ranges and defaults.",
        Json::parse(R"({"type":"object","properties":{},"additionalProperties":false})"),
        [catalog](const Json& p) {
            if (p.size()) throw std::runtime_error("mechanic_list takes no arguments");
            Json result=Json::object();
            result.set("mechanics",catalog);
            return result;
        },false});
    auto inspect=[&ws](const Json& p) {
        if (ws.project.dir.empty() || ws.map.path.empty())
            throw std::runtime_error("Open a saved map first");
        const auto* spec=ma::findSpec(p.getStr("componentId"));
        if (!spec) throw std::runtime_error("Unknown mechanic. Use mechanic_list");
        const auto ref=resolveSceneEntity(ws,p);
        if (ref.source!=DocumentEntityRef::Source::MapEntity)
            throw std::runtime_error("Mechanics require a map entity");
        const auto& target=ws.map.data.entities.at(ref.index);
        const auto& components=target.extra["components"];
        if (!components.isNull() && !components.isObject())
            throw std::runtime_error("Invalid components object");
        Json out=Json::object();
        out.set("entityId",p["entityId"]);
        out.set("componentId",p["componentId"]);
        out.set("map",Json::string(ws.relative(ws.map.path)));
        out.set("revision",Json::string(std::to_string(ws.map.revision)));
        const bool present=components.has(spec->id);
        out.set("present",Json::fromBool(present));
        out.set("config",present?ma::readConfig(*spec,components[spec->id]):ma::defaults(*spec));
        return out;
    };
    auto schema=Json::parse(R"({"type":"object","properties":{"entityId":{"type":"string"},"componentId":{"type":"string"}},"required":["entityId","componentId"],"additionalProperties":false})");
    schema.member("properties").member("componentId").set("enum",ids);
    ws.registerOp({"mechanic_get","Inspect a scene_entity_list map entity. Returns defaults when absent and the map and revision for mechanic_set.",
        schema,[inspect](const Json& p) {
            if (p.size()!=2) throw std::runtime_error("Expected entityId and componentId");
            return inspect(p);
        },false});
    for (const auto* key : {"map","revision"}) {
        schema.member("properties").set(key,Json::parse(R"({"type":"string"})"));
        schema.member("required").push(Json::string(key));
    }
    schema.member("properties").set("patch",Json::parse(R"({"type":"object","minProperties":1,"additionalProperties":{"type":"integer"}})"));
    schema.member("properties").set("remove",Json::parse(R"({"type":"boolean"})"));
    ws.registerOp({"mechanic_set","Add or change a mechanic with patch, or remove with remove:true. Supply map and revision from mechanic_get. Undoable until map_save. Use mechanic_list for integer bounds.",
        schema,[&ws,inspect](const Json& p) {
            for (const auto& [key,value] : p.members()) {
                (void)value;
                if (key!="entityId" && key!="componentId" && key!="map" && key!="revision" &&
                    key!="patch" && key!="remove") throw std::runtime_error("Unknown mechanic_set argument");
            }
            const auto prior=inspect(p);
            if (p["map"]!=prior["map"] || p["revision"]!=prior["revision"])
                throw std::runtime_error("Stale map or revision. Read mechanic_get again");
            if (p.has("remove") && p["remove"].type()!=Json::Type::Bool)
                throw std::runtime_error("remove must be boolean");
            const auto& spec=*ma::findSpec(p.getStr("componentId"));
            auto& target=ws.map.data.entities.at(resolveSceneEntity(ws,p).index);
            Json next=target.extra;
            auto components=next["components"];
            if (components.isNull()) components=Json::object();
            if (p.getBool("remove")) {
                if (p.has("patch") || !components.erase(spec.id))
                    throw std::runtime_error("Remove requires an existing mechanic and no patch");
            } else {
                const int type=ws.project.rules.findType(target.type);
                if (type>=0 && ws.project.rules.types[size_t(type)].collider)
                    throw std::runtime_error("Requires a spawned ECS entity");
                const auto config=ma::editedConfig(spec,prior["config"],p["patch"]);
                if (prior.getBool("present") && prior["config"]==config) return prior;
                components.set(spec.id,config);
            }
            next.set("components",std::move(components));
            ws.map.beginEdit();
            target.extra=std::move(next);
            ws.map.touched();
            return inspect(p);
        },false});
}
} // namespace aiverse::editor
