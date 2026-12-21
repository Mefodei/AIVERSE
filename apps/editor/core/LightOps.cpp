#include "SceneEntityOps.h"
#include "TransmuteOps.h"
#include "MechanicOps.h"
#include "apps/editor/core/DocumentLightIdentity.h"
#include "LightOps.h"
#include "engine/render/SunShadowCascadeSettings.h"
#include "engine/render/VirtualShadowHostSettings.h"
#include <stdexcept>
#include <string>

namespace aiverse::editor {

namespace {
Json n3(double v) { return Json::number(v, 3); }
Json okJson() { Json r = Json::object(); r.set("ok", Json::fromBool(true)); return r; }
const char* kLightProps = R"J("x": {"type": "number"}, "z": {"type": "number"}, "height": {"type": "number", "description": "above the ground"},
    "color": {"type": "array", "items": {"type": "number"}, "description": "[r, g, b] 0..1"}, "radius": {"type": "number", "description": "cells"},
    "intensity": {"type": "number"}, "flicker": {"type": "number", "description": "0..1, fire"}, "halo": {"type": "number", "description": "glow sprite size, 0 = none"},
    "name": {"type": "string"}, "type": {"type": "string", "enum": ["point", "spot", "sphere", "tube"], "description": "spot = searchlight / lamp cone; sphere / tube = area sources shaded as such by Luma direct lighting (a point elsewhere)"},
    "sourceRadius": {"type": "number", "description": "sphere / tube: emitter radius (default 0.25)"}, "length": {"type": "number", "description": "tube: length along yaw (default 2)"},
    "angle": {"type": "number", "description": "spot cone, degrees (default 40)"}, "softness": {"type": "number", "description": "spot edge 0..1"},
    "pitch": {"type": "number", "description": "spot: degrees below the horizon (default 35)"}, "yaw": {"type": "number", "description": "spot: direction, degrees (0 = +x, 90 = +z)"},
    "sweep": {"type": "number", "description": "spot: swing amplitude, degrees (searchlight)"}, "sweepSpeed": {"type": "number", "description": "degrees per second"},
    "pattern": {"type": "string", "enum": ["steady", "pulse", "strobe", "beacon"], "description": "beacon: spots rotate, points blink"}, "rate": {"type": "number", "description": "pattern frequency, Hz"},
    "nightOnly": {"type": "boolean", "description": "on at dusk, off at dawn"}, "electric": {"type": "boolean", "description": "affected by power / damage (map lights: always powered)"},
    "shadowMode": {"type": "string", "enum": ["auto", "vsm", "rayTraced", "hybrid", "off"]},
    "bake": {"type": "string", "enum": ["realtime", "mixed", "baked"], "description": "light baker (lightbake_bake): mixed = realtime + baked bounce, baked = only baked (realtime light off once baked)"})J";
} // namespace

Json& mapLightsMut(MapDoc& doc) {
    Json& extra = doc.data.extra;
    if (!extra["lights"].isArray()) extra.set("lights", Json::array());
    return *extra.find("lights");
}

void applyLightParams(Json& l, const Json& p) {
    if (p.has("shadowMode")) {
        (void)render::parseShadowVisibilityMode(p.getStr("shadowMode"));
        l.set("shadowMode", p["shadowMode"]);
    }
    for (const char* k : {"x", "z", "height", "radius", "intensity", "flicker", "angle", "softness", "pitch", "yaw", "sweep", "sweepSpeed", "beam", "sourceRadius", "length"})
        if (p[k].isNumber()) l.set(k, n3(p[k].toDouble()));
    if (p["halo"].isNumber()) l.set("halo", n3(p["halo"].toDouble()));
    else if (p.has("halo")) l.set("halo", Json::fromBool(p["halo"].boolean(true)));
    if (const Json& c = p["color"]; c.size() >= 3) {
        Json a = Json::array();
        for (size_t i = 0; i < 3; ++i) a.push(n3(c[i].toDouble()));
        l.set("color", a);
    }
    if (p.has("name")) l.set("name", Json::string(p.getStr("name")));
    if (p.has("bake")) { const std::string b = p.getStr("bake"); if (b == "mixed" || b == "baked") l.set("bake", Json::string(b)); else l.erase("bake"); }   // agent-lightbake
    if (p.has("pattern")) {
        const std::string pat = p.getStr("pattern");
        if (pat == "steady" || pat.empty()) l.erase("pattern"); else l.set("pattern", Json::string(pat));
    }
    if (p["rate"].isNumber()) l.set("rate", n3(p["rate"].toDouble()));
    for (const char* k : {"electric", "nightOnly"}) if (p.has(k)) l.set(k, Json::fromBool(p[k].boolean(false)));
    if (p.has("type")) {
        const std::string type = p.getStr("type");
        if (type == "spot" || type == "sphere" || type == "tube") l.set("type", Json::string(type));
        else l.erase("type");
        if (type != "spot") for (const char* k : {"angle", "softness", "pitch", "sweep", "sweepSpeed"}) l.erase(k);
        if (type != "spot" && type != "tube") l.erase("yaw");
        if (type != "sphere" && type != "tube") l.erase("sourceRadius");
        if (type != "tube") l.erase("length");
    }
    if (p.has("x") || p.has("z")) l.erase("pos");
}

void patchMapLighting(Json& document, const Json& patch) {
    if (patch.getBool("remove")) {
        document.erase("lighting");
        return;
    }
    Json block = document["lighting"].isObject() ? document["lighting"] : Json::object();
    for (const auto& [key,value] : patch.members()) {
        if (key == "preset" && value.isString() && value.str().empty()) block.erase(key);
        else if (key != "remove") block.set(key,value);
    }
    // Validate before committing the new lighting block. Authoring does not
    // grant the renderer a complete-caster certificate.
    (void)render::parseSunVsmSettings(block);
    document.set("lighting",std::move(block));
}

void registerLightOps(Workspace& ws) {
    registerSceneEntityOps(ws);
    registerTransmuteOps(ws);
    registerMechanicOps(ws);
    auto add = [&ws](const char* name, const char* desc, const std::string& schema, Workspace::OpFn fn, bool gui = false) {
        ws.registerOp({name, desc, Json::parse(schema), std::move(fn), gui});
    };
    Workspace* w = &ws;
    add("light_list", "Decorative lights of the open map ('lights') and its 'lighting' block (time of day, dayLength, clouds, storm).",
        "{}", [w](const Json&) {
            Json r = okJson();
            const Json document=w->map.data.worldSpace?w->map.toJson():Json{};
            const Json& extra=w->map.data.worldSpace?document:w->map.data.extra;
            r.set("lights", extra["lights"].isArray() ? extra["lights"] : Json::array());
            r.set("lighting", extra["lighting"]);
            return r;
        });
    add("light_add", "Add a decorative point light to the map (lantern, campfire, lava glow): x, z in cells; height above "
        "ground (default 1); color [r,g,b] 0..1; radius in cells (default 4); intensity (default 1.5); flicker 0..1 for fire; "
        "halo = glow sprite size. type 'spot' makes a searchlight / lamp cone: angle, pitch, yaw (0 = +x, 90 = +z), sweep for a swinging "
        "searchlight. Shown once the cell is explored. Cheap on every quality tier, including old Android.",
        std::string(R"({"properties": {)") + kLightProps + R"(}, "required": ["x", "z"]})", [w](const Json& p) {
            Json l = Json::object();
            l.set("x", n3(0)); l.set("z", n3(0)); l.set("height", n3(1)); l.set("radius", n3(4)); l.set("intensity", n3(1.5));
            applyLightParams(l, p);
            w->map.beginEdit();
            Json& arr = mapLightsMut(w->map);
            arr.push(l);
            ensureDocumentLightIds(w->map.data.extra);
            w->map.touched();
            Json r = okJson();
            r.set("index", Json::number(int64_t(arr.size() - 1)));
            return r;
        });
    add("light_update", "Change a decorative map light by index (fields as in light_add; omitted fields are kept).",
        std::string(R"({"properties": {"index": {"type": "integer"}, )") + kLightProps + R"(}, "required": ["index"]})", [w](const Json& p) {
            const Json& cur = w->map.data.extra["lights"];
            const int64_t i = p.getInt("index", -1);
            if (i < 0 || size_t(i) >= cur.size()) throw std::runtime_error("light_update: no light with index " + std::to_string(i));
            Json candidate = cur[size_t(i)];
            applyLightParams(candidate, p);
            w->map.beginEdit();
            mapLightsMut(w->map).at(size_t(i)) = std::move(candidate);
            w->map.touched();
            return okJson();
        });
    add("light_delete", "Delete a decorative map light by index, or all of them with all=true.",
        R"({"properties": {"index": {"type": "integer"}, "all": {"type": "boolean"}}})", [w](const Json& p) {
            const Json& cur = w->map.data.extra["lights"];
            const int64_t i = p.getInt("index", -1);
            if (!p.getBool("all") && (i < 0 || size_t(i) >= cur.size())) throw std::runtime_error("light_delete: no light with index " + std::to_string(i));
            w->map.beginEdit();
            if (p.getBool("all")) w->map.data.extra.erase("lights");
            else mapLightsMut(w->map).eraseAt(size_t(i));
            w->map.touched();
            return okJson();
        });
    add("lighting_set", "Set the map's 'lighting' block (overrides game.json 'lighting', which set_manifest edits): time 0..1 "
        "(0 midnight, 0.25 dawn, 0.5 noon, 0.75 dusk), dayLength = game seconds per day (0 = time stays), nightLevel 0..1, "
        "clouds 0..1, cloudStrength, cloudScale, wind [x,z] cells/s, storm 0..1 (overcast + lightning), preset desert | snow | volcanic | "
        "overcast | cave (cave = underground: permanent night, only lights). sunVsmMode off|auto|combined|split and sunVsmPageJobs 0..32 request VSM; runtime may fall back until the source is certified. skyDome = true or {zenith [r,g,b], glow [r,g,b], glowStrength, height, disc}: gradient sky behind the scene (horizon = fog colour) instead of the flat clear colour. Omitted fields are kept; an empty preset inherits the project palette; remove=true deletes the block.",
        R"({"properties": {"time": {"type": "number"}, "dayLength": {"type": "number"}, "nightLevel": {"type": "number"}, "clouds": {"type": "number"},
            "cloudStrength": {"type": "number"}, "cloudScale": {"type": "number"}, "wind": {"type": "array", "items": {"type": "number"}},
            "storm": {"type": "number"}, "preset": {"type": "string", "enum": ["", "desert", "snow", "volcanic", "overcast", "cave"]},
            "sunVsmMode": {"type":"string","enum":["off","auto","combined","split"]}, "sunVsmPageJobs":{"type":"integer","minimum":0,"maximum":32},
            "skyDome": {"type": ["boolean", "object"]},
            "remove": {"type": "boolean"}}})", [w](const Json& p) {
            if(w->map.data.worldSpace){
                // The FPS document is serialized through the same validated
                // actor_set transaction as Studio's world-space light edit.
                Json draft=w->map.toJson();
                const Json before=draft["lighting"];
                patchMapLighting(draft,p);
                if(draft["lighting"]!=before){
                    Json input=Json::object();input.set("map",draft);
                    const auto result=w->call("actor_set",input,"lighting_set");
                    if(result.has("error"))throw std::runtime_error(result.getStr("error"));
                }
                Json r=okJson();r.set("lighting",w->map.toJson()["lighting"]);return r;
            }
            Json& extra = w->map.data.extra;
            Json draft=Json::object();
            if(extra.has("lighting"))draft.set("lighting",extra["lighting"]);
            patchMapLighting(draft,p); // validation before history or mutation
            w->map.beginEdit();
            if(draft.has("lighting"))extra.set("lighting",draft["lighting"]);
            else extra.erase("lighting");
            w->map.touched();
            Json r = okJson();
            r.set("lighting", extra["lighting"]);
            return r;
        });
    // Served by the linked HTML5 Studio (Scene weather preview, the same path as the Lighting panel).
    ws.registerOp({"view_lighting", "Studio Scene preview of time of day / clouds / storm (does not change the map): time 0..1, "
        "clouds 0..1, storm 0..1; off=true returns to the map's own lighting. Combine with view_screenshot to check night scenes.",
        Json::parse(R"({"properties": {"time": {"type": "number", "minimum": 0, "maximum": 1}, "clouds": {"type": "number", "minimum": 0, "maximum": 1}, "storm": {"type": "number", "minimum": 0, "maximum": 1}, "off": {"type": "boolean"}}})"),
        [](const Json&) -> Json { throw std::runtime_error("Requires an authenticated HTML5 Studio agent link"); }, false, true});
}

} // namespace aiverse::editor
