#include "BuildingBridgeOps.h"
#include "engine/buildings/BuildingGlbWriter.h"
#include "engine/toolkit/BridgeGenerator.h"
#include "engine/toolkit/BuildingFeatureGenerator.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace aiverse::editor {
namespace {

using namespace aiverse::lib::systems;

// ==================== VALIDATION & FILE I/O HELPERS ====================

bool safeAssetName(const std::string& s) {
    if (s.empty() || s.size() > 64) return false;
    for (unsigned char c : s) {
        if (!std::isalnum(c) && c != '_' && c != '-') return false;
    }
    return true;
}

fs::path requireOpenProjectDir(const Workspace& ws) {
    if (ws.project.dir.empty()) throw std::runtime_error("no game is open: call open_game first");
    return fs::path(ws.project.dir);
}

std::string requireSafeAssetName(const Json& p) {
    const std::string name = p.getStr("name");
    if (!safeAssetName(name)) throw std::runtime_error("name must be 1..64 chars [A-Za-z0-9_-]");
    return name;
}

std::string readTextFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read file: " + p.string());
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::vector<fs::path> collectSortedJsonFiles(const fs::path& dir) {
    std::vector<fs::path> files;
    if (dir.empty() || !fs::is_directory(dir)) return files;
    for (const auto& entry : fs::directory_iterator(dir)) {
        if (entry.is_regular_file() && entry.path().extension() == ".json")
            files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    return files;
}

fs::path stylesRoot(const Workspace& ws) {
    if (ws.engineDir.empty()) throw std::runtime_error("engine directory is not configured");
    const fs::path dir = fs::path(ws.engineDir) / "engine" / "assets" / "building-styles";
    if (!fs::is_directory(dir)) throw std::runtime_error("engine/assets/building-styles not found");
    return dir;
}

fs::path recipesRoot(const Workspace& ws) {
    if (ws.engineDir.empty()) return {};
    const fs::path dir = fs::path(ws.engineDir) / "engine" / "assets" / "building-recipes";
    return fs::is_directory(dir) ? dir : fs::path{};
}

BuildingStyle loadStyleById(const Workspace& ws, const std::string& id) {
    if (!safeAssetName(id)) throw std::runtime_error("invalid style id: '" + id + "'");
    const fs::path file = stylesRoot(ws) / (id + ".json");
    if (!fs::is_regular_file(file)) throw std::runtime_error("unknown building style: '" + id + "'");
    return readBuildingStyle(Json::parse(readTextFile(file)), "building-styles/" + id);
}

Json resolveRecipeJson(const Workspace& ws, const Json& p) {
    if (p.has("recipe")) return p["recipe"];
    if (!p.has("recipeFile"))
        throw std::runtime_error("recipe mode requires 'recipe' object or 'recipeFile'");
    const std::string rf = p.getStr("recipeFile");
    if (rf.find("..") != std::string::npos || rf.find('/') != std::string::npos || rf.find('\\') != std::string::npos)
        throw std::runtime_error("recipeFile must be a filename from engine/assets/building-recipes");
    const fs::path rdir = recipesRoot(ws);
    if (rdir.empty() || !fs::is_regular_file(rdir / rf))
        throw std::runtime_error("built-in recipe not found: " + rf);
    return Json::parse(readTextFile(rdir / rf));
}

// ==================== ARGUMENT PARSING HELPERS ====================

BuildingDetailMode parseDetailArg(const std::string& d, bool& wantsLods) {
    wantsLods = false;
    if (d.empty() || d == "standard" || d == "lod0") return BuildingDetailMode::Standard;
    if (d == "lod") { wantsLods = true; return BuildingDetailMode::Standard; }
    if (d == "strata") return BuildingDetailMode::Strata;
    if (d == "lod1") return BuildingDetailMode::Lod1;
    if (d == "lod2") return BuildingDetailMode::Lod2;
    if (d == "lod3") return BuildingDetailMode::Lod3;
    throw std::runtime_error("detail must be 'standard', 'lod', 'strata', 'lod1', 'lod2' or 'lod3'");
}

WindowLightingMode parseWindowLighting(const std::string& arg) {
    if (arg.empty() || arg == "day") return WindowLightingMode::Day;
    if (arg == "evening-zones" || arg == "evening") return WindowLightingMode::EveningZones;
    if (arg == "all" || arg == "all-lit") return WindowLightingMode::AllLit;
    throw std::runtime_error("windowLighting must be 'day', 'evening-zones' or 'all'");
}

std::string defaultBridgeStyleFor(const BridgeSpec& spec) {
    if (spec.material == BridgeMaterialSystem::StoneMasonry || spec.material == BridgeMaterialSystem::Timber)
        return "medieval-fantasy";
    if (spec.scheme == BridgeScheme::CableStayed || spec.scheme == BridgeScheme::Combined)
        return "modern";
    return "industrial-steel";
}

float requireFiniteNumber(const Json& p, const char* key) {
    if (!p[key].isNumber()) throw std::runtime_error(std::string(key) + " must be a finite number");
    const double v = p[key].toDouble();
    if (!std::isfinite(v)) throw std::runtime_error(std::string(key) + " must be a finite number");
    return float(v);
}

BridgeSpec parseBridgeSpecArgs(const Json& p, bool& wantsLods) {
    BridgeSpec spec;
    spec.scheme = parseBridgeScheme(p.getStr("scheme"));
    spec.material = parseBridgeMaterial(p.getStr("material", "steel"));
    if (p.has("length")) spec.length = requireFiniteNumber(p, "length");
    if (p.has("height")) spec.deckHeight = requireFiniteNumber(p, "height");
    if (p.has("width")) spec.width = requireFiniteNumber(p, "width");
    if (p.has("spans")) {
        const int64_t sp = p.getInt("spans", -1);
        if (!p["spans"].isNumber() || sp < 0 || sp > 12)
            throw std::runtime_error("spans must be an integer in 0..12");
        spec.spans = uint32_t(sp);
    }
    if (p.has("waterLevel")) spec.waterLevel = requireFiniteNumber(p, "waterLevel");
    if (p.has("footingDepth")) spec.footingDepth = requireFiniteNumber(p, "footingDepth");
    if (p.has("openFraction")) spec.openFraction = requireFiniteNumber(p, "openFraction");
    if (p.has("sidewalks")) spec.sidewalks = p.getBool("sidewalks", true);
    if (p.has("streetLamps")) spec.streetLamps = p.getBool("streetLamps", true);
    spec.seed = uint64_t(std::max<int64_t>(0, p.getInt("seed", 42)));
    spec.targetTriangles = uint32_t(std::clamp<int64_t>(p.getInt("targetTriangles", 0), 0, 2000000));
    spec.detail = parseDetailArg(p.getStr("detail", "standard"), wantsLods);
    return spec;
}

// Parameter object bundling validated common inputs for building_generate handlers.
struct BuildingRequestContext {
    std::string name;
    std::string styleId;
    BuildingStyle style;
    uint32_t yaw = 0;
    uint64_t seed = 42;
    uint32_t targetTris = 0;
    float footing = 0.f;
    BuildingDetailMode detail = BuildingDetailMode::Standard;
    bool wantsLods = false;
    fs::path outDir;
    fs::path glbPath;
};

BuildingRequestContext parseBuildingRequest(const Workspace& ws, const Json& p) {
    BuildingRequestContext ctx;
    const fs::path projDir = requireOpenProjectDir(ws);
    ctx.name = requireSafeAssetName(p);
    ctx.styleId = p.getStr("style");
    ctx.style = loadStyleById(ws, ctx.styleId);
    const int64_t yawVal = p.getInt("yaw", 0);
    if (yawVal < 0 || yawVal > 3) throw std::runtime_error("yaw must be an integer in 0..3");
    ctx.yaw = uint32_t(yawVal);
    ctx.seed = uint64_t(std::max<int64_t>(0, p.getInt("seed", 42)));
    ctx.targetTris = uint32_t(std::clamp<int64_t>(p.getInt("targetTriangles", 0), 0, 2000000));
    if (p.has("footingDepth")) {
        const float f = requireFiniteNumber(p, "footingDepth");
        if (f < 0.f || f > 8.f) throw std::runtime_error("footingDepth must be in 0..8");
        ctx.footing = f;
    }
    ctx.detail = parseDetailArg(p.getStr("detail", "standard"), ctx.wantsLods);
    ctx.outDir = projDir / "content" / "GeneratedBuildings";
    ctx.glbPath = ctx.outDir / (ctx.name + ".glb");
    return ctx;
}

// ==================== JSON SERIALIZATION HELPERS ====================

Json vec3Arr(float x, float y, float z) {
    Json a = Json::array();
    a.push(Json::number(double(x), 3));
    a.push(Json::number(double(y), 3));
    a.push(Json::number(double(z), 3));
    return a;
}

Json lodsJson(const StyledStructure& st) {
    Json a = Json::array();
    for (const auto& lv : st.visualLods) {
        Json o = Json::object();
        o.set("detailLevel", Json::number(int64_t(lv.detailLevel)));
        o.set("maxPixels", Json::number(double(lv.maxPixels), 1));
        o.set("triangles", Json::number(int64_t(lv.mesh.triangles())));
        a.push(o);
    }
    return a;
}

void setMeshMetrics(Json& out, const StyledStructure& st) {
    out.set("triangles", Json::number(int64_t(st.mesh.triangles())));
    out.set("visualLods", lodsJson(st));
    out.set("boundsMin", vec3Arr(st.mesh.boundsMin[0], st.mesh.boundsMin[1], st.mesh.boundsMin[2]));
    out.set("boundsMax", vec3Arr(st.mesh.boundsMax[0], st.mesh.boundsMax[1], st.mesh.boundsMax[2]));
}

void setOutputFileInfo(Json& out, const fs::path& glbPath, const std::string& relativePath) {
    out.set("path", Json::string(glbPath.string()));
    out.set("relativePath", Json::string(relativePath));
    out.set("bytes", Json::number(int64_t(fs::file_size(glbPath))));
}

Json stairsJson(const std::vector<BuildingStairMetrics>& stairs) {
    Json arr = Json::array();
    for (const auto& sm : stairs) {
        Json sj = Json::object();
        sj.set("kind", Json::string(buildingStairKindName(sm.kind)));
        sj.set("material", Json::string(buildingStairMaterialName(sm.material)));
        sj.set("floor", Json::number(int64_t(sm.floor)));
        sj.set("riserMm", Json::number(double(sm.riser * 1000.f), 1));
        sj.set("treadMm", Json::number(double(sm.tread * 1000.f), 1));
        sj.set("blondelMm", Json::number(double(sm.blondelSum * 1000.f), 1));
        sj.set("totalSteps", Json::number(int64_t(sm.totalSteps)));
        sj.set("landingDepthM", Json::number(double(sm.landingDepth), 2));
        arr.push(sj);
    }
    return arr;
}

Json exteriorAccessJson(const std::vector<BuildingExteriorAccess>& access) {
    Json arr = Json::array();
    for (const auto& ea : access) {
        Json ej = Json::object();
        ej.set("id", Json::string(ea.id));
        ej.set("kind", Json::string(buildingFeatureName(ea.kind)));
        ej.set("side", Json::string(buildingFeatureSideName(ea.side)));
        ej.set("floorFrom", Json::number(int64_t(ea.floorFrom)));
        ej.set("floorTo", Json::number(int64_t(ea.floorTo)));
        ej.set("safetyCage", Json::fromBool(ea.safetyCage));
        ej.set("entry", vec3Arr(ea.entryX, ea.entryY, ea.entryZ));
        ej.set("exit", vec3Arr(ea.exitX, ea.exitY, ea.exitZ));
        arr.push(ej);
    }
    return arr;
}

Json piersJson(const std::vector<BridgePierInfo>& piers) {
    Json arr = Json::array();
    for (const auto& pr : piers) {
        Json pj = Json::object();
        pj.set("x", Json::number(double(pr.x), 2));
        pj.set("z", Json::number(double(pr.z), 2));
        pj.set("bottomY", Json::number(double(pr.bottomY), 2));
        pj.set("topY", Json::number(double(pr.topY), 2));
        pj.set("width", Json::number(double(pr.width), 2));
        pj.set("inWater", Json::fromBool(pr.inWater));
        pj.set("hasCutwater", Json::fromBool(pr.hasCutwater));
        arr.push(pj);
    }
    return arr;
}

Json pontoonsJson(const std::vector<BridgePontoonInfo>& pontoons) {
    Json arr = Json::array();
    for (const auto& pt : pontoons) {
        Json pj = Json::object();
        pj.set("x", Json::number(double(pt.x), 2));
        pj.set("y", Json::number(double(pt.y), 2));
        pj.set("z", Json::number(double(pt.z), 2));
        pj.set("length", Json::number(double(pt.length), 2));
        pj.set("width", Json::number(double(pt.width), 2));
        pj.set("draft", Json::number(double(pt.draft), 2));
        arr.push(pj);
    }
    return arr;
}

Json gatesJson(const std::vector<Vec3>& gates) {
    Json arr = Json::array();
    for (const auto& gp : gates)
        arr.push(vec3Arr(float(gp.x.toDouble()), float(gp.y.toDouble()), float(gp.z.toDouble())));
    return arr;
}

// ==================== COHESIVE MCP OPERATION HANDLERS ====================

Json handleListStyles(const Workspace& ws) {
    Json out = Json::object();
    out.set("ok", Json::fromBool(true));

    Json styles = Json::array();
    for (const auto& p : collectSortedJsonFiles(stylesRoot(ws))) {
        try {
            const Json doc = Json::parse(readTextFile(p));
            Json item = Json::object();
            item.set("id", Json::string(doc.getStr("id", p.stem().string())));
            item.set("name", Json::string(doc.getStr("name", p.stem().string())));
            Json roles = Json::array();
            if (doc.has("structures") && doc["structures"].isObject()) {
                for (const auto& entry : doc["structures"].members())
                    roles.push(Json::string(entry.first));
            }
            item.set("structures", roles);
            if (doc.has("engineering") && doc["engineering"].isObject())
                item.set("structuralSystem", Json::string(doc["engineering"].getStr("system", "none")));
            styles.push(item);
        } catch (...) {}
    }
    out.set("styles", styles);

    Json recipes = Json::array();
    for (const auto& p : collectSortedJsonFiles(recipesRoot(ws)))
        recipes.push(Json::string(p.filename().string()));
    out.set("recipes", recipes);

    Json schemes = Json::array();
    for (uint8_t i = 0; i < 16; ++i) schemes.push(Json::string(bridgeSchemeName(BridgeScheme(i))));
    out.set("bridgeSchemes", schemes);

    Json mats = Json::array();
    for (uint8_t i = 0; i < 5; ++i) mats.push(Json::string(bridgeMaterialName(BridgeMaterialSystem(i))));
    out.set("bridgeMaterials", mats);
    return out;
}

Json handleGenerateBuildingRecipe(const Workspace& ws, const Json& p, const BuildingRequestContext& ctx) {
    const Json recJson = resolveRecipeJson(ws, p);
    auto recipe = readFunctionalBuildingRecipe(recJson, ctx.name);
    if (p.has("width")) recipe.width = float(p["width"].toDouble());
    if (p.has("height")) recipe.height = float(p["height"].toDouble());
    if (p.has("depth")) recipe.depth = float(p["depth"].toDouble());
    if (p.has("seed")) recipe.seed = ctx.seed;
    if (p.has("footingDepth")) recipe.footingDepth = ctx.footing;
    if (p.has("pgsExterior")) recipe.pgsExterior = p.getBool("pgsExterior");
    if (p.has("facadeSign")) recipe.facadeSign = p.getStr("facadeSign");
    if (ctx.detail == BuildingDetailMode::Strata) {
        recipe.detailMode = 1;
        if (ctx.targetTris > 0) recipe.targetTriangles = ctx.targetTris;
    }

    auto res = generateFunctionalBuilding(ctx.style, recipe, {}, ctx.yaw);
    if (!res) throw std::runtime_error(res.error);

    fs::create_directories(ctx.outDir);
    buildingExport::Glb glb;
    if (ctx.wantsLods) {
        generateFunctionalBuildingVisualLods(ctx.style, recipe, res, {}, ctx.yaw);
        glb.addSemanticLods(res.building, ctx.name);
    } else {
        glb.add(res.building.mesh, ctx.name, &res.building);
    }
    glb.addLights(res.building.lights);
    glb.write(ctx.glbPath.string());

    const fs::path sidecar = ctx.outDir / (ctx.name + ".glb.recipe.json");
    std::ofstream sf(sidecar, std::ios::binary);
    sf << recJson.dump(2);

    Json out = Json::object();
    out.set("ok", Json::fromBool(true));
    out.set("style", Json::string(ctx.styleId));
    out.set("mode", Json::string("recipe"));
    out.set("recipePath", Json::string("content/GeneratedBuildings/" + ctx.name + ".glb.recipe.json"));
    setMeshMetrics(out, res.building);
    out.set("stairs", stairsJson(res.graph.stairs));
    out.set("exteriorAccess", exteriorAccessJson(res.graph.exteriorAccess));
    setOutputFileInfo(out, ctx.glbPath, "content/GeneratedBuildings/" + ctx.name + ".glb");
    return out;
}

Json handleGenerateBuildingPreset(const Json& p, const BuildingRequestContext& ctx) {
    const std::string kind = p.getStr("structure", "residence");
    StructureSize sz{};
    if (p.has("width") && p.has("height") && p.has("depth"))
        sz = {float(p["width"].toDouble()), float(p["height"].toDouble()), float(p["depth"].toDouble())};

    const WindowLightingMode wlm = parseWindowLighting(p.getStr("windowLighting", "day"));
    const BuildingGenerationOptions opts{ctx.detail, ctx.targetTris, ctx.footing, wlm, p.getStr("facadeSign")};
    auto st = dressStructure(ctx.style, kind, ctx.seed, {}, ctx.yaw, sz, opts);
    if (st.mesh.vertices.empty())
        throw std::runtime_error(st.fitError.empty() ? "unknown structure kind or invalid dimensions" : st.fitError);

    fs::create_directories(ctx.outDir);
    buildingExport::Glb glb;
    if (ctx.wantsLods) {
        generateStructureVisualLods(ctx.style, kind, ctx.seed, {}, ctx.yaw, sz, st, opts);
        glb.addSemanticLods(st, ctx.name);
    } else {
        glb.add(st.mesh, ctx.name);
    }
    glb.write(ctx.glbPath.string());

    Json out = Json::object();
    out.set("ok", Json::fromBool(true));
    out.set("style", Json::string(ctx.styleId));
    out.set("mode", Json::string("preset"));
    out.set("structure", Json::string(kind));
    setMeshMetrics(out, st);
    setOutputFileInfo(out, ctx.glbPath, "content/GeneratedBuildings/" + ctx.name + ".glb");
    return out;
}

Json handleGenerateBuilding(const Workspace& ws, const Json& p) {
    const BuildingRequestContext ctx = parseBuildingRequest(ws, p);
    const bool isRecipe = p.getStr("mode") == "recipe" || p.has("recipe") || p.has("recipeFile");
    return isRecipe ? handleGenerateBuildingRecipe(ws, p, ctx)
                    : handleGenerateBuildingPreset(p, ctx);
}

Json handleGenerateBridge(const Workspace& ws, const Json& p) {
    const fs::path projDir = requireOpenProjectDir(ws);
    const std::string name = requireSafeAssetName(p);

    bool wantsLods = false;
    const BridgeSpec spec = parseBridgeSpecArgs(p, wantsLods);
    const int64_t yawVal = p.getInt("yaw", 0);
    if (yawVal < 0 || yawVal > 3) throw std::runtime_error("yaw must be an integer in 0..3");
    const uint32_t yaw = uint32_t(yawVal);

    const std::string styleId = p.getStr("style", defaultBridgeStyleFor(spec));
    const BuildingStyle style = loadStyleById(ws, styleId);

    auto br = generateBridge(style, spec, {}, yaw);
    if (!br) throw std::runtime_error(br.error);

    const fs::path outDir = projDir / "content" / "GeneratedBridges";
    fs::create_directories(outDir);
    const fs::path glbPath = outDir / (name + ".glb");

    buildingExport::Glb glb;
    if (wantsLods) {
        generateBridgeVisualLods(style, spec, br, {}, yaw);
        glb.addSemanticLods(br.structure, name);
    } else {
        glb.add(br.structure.mesh, name);
    }
    glb.write(glbPath.string());

    Json out = Json::object();
    out.set("ok", Json::fromBool(true));
    out.set("scheme", Json::string(bridgeSchemeName(spec.scheme)));
    out.set("material", Json::string(bridgeMaterialName(spec.material)));
    out.set("style", Json::string(styleId));
    setOutputFileInfo(out, glbPath, "content/GeneratedBridges/" + name + ".glb");
    out.set("triangles", Json::number(int64_t(br.structure.mesh.triangles())));
    out.set("visualLods", lodsJson(br.structure));
    out.set("mainSpan", Json::number(double(br.mainSpan), 2));
    out.set("girderDepth", Json::number(double(br.girderDepth), 2));
    out.set("deckTopY", Json::number(double(br.deckTopY), 2));
    out.set("clearNavigationHeight", Json::number(double(br.clearNavigationHeight), 2));
    out.set("trafficPassable", Json::fromBool(br.trafficPassable));
    out.set("piers", piersJson(br.piers));
    out.set("pontoons", pontoonsJson(br.pontoons));
    out.set("gates", gatesJson(br.structure.gates));
    return out;
}

} // namespace

void registerBuildingBridgeOps(Workspace& ws) {
    Workspace* w = &ws;

    ws.registerOp({
        "building_list_styles",
        "List all shipped ARCHON building styles (with structure roles), built-in enterable tactical recipes "
        "(Blondel stairs, elevator shafts, NYC fire escapes, caged vertical ladders), and all 16 ARCHON bridge "
        "constructive schemes x 5 material systems. Does not require an open game.",
        Json::parse(R"({"type":"object","additionalProperties":false})"),
        [w](const Json&) { return handleListStyles(*w); }
    });

    ws.registerOp({
        "building_generate",
        "Generate a ARCHON architectural building or enterable tactical building (Blondel stairs, elevator shafts, "
        "NYC fire escapes, caged vertical ladders, ARCHON structural exterior) and write a real .glb asset into the open "
        "project's content/GeneratedBuildings/<name>.glb (plus .glb.recipe.json for enterable recipes). "
        "Supports detail: 'standard', 'lod' (unified LOD0-3 extras.aiverseLods), or 'strata' (high-poly with "
        "configurable targetTriangles) and sub-grade footingDepth (0..8m) for sloped TerraWeave terrain.",
        Json::parse(R"({
            "type": "object",
            "properties": {
                "name": {"type": "string"},
                "style": {"type": "string"},
                "mode": {"enum": ["preset", "recipe"]},
                "structure": {"type": "string"},
                "recipeFile": {"type": "string"},
                "recipe": {"type": "object"},
                "width": {"type": "number", "minimum": 4, "maximum": 160},
                "height": {"type": "number", "minimum": 3, "maximum": 80},
                "depth": {"type": "number", "minimum": 4, "maximum": 160},
                "seed": {"type": "integer", "minimum": 0, "maximum": 2147483647},
                "yaw": {"type": "integer", "minimum": 0, "maximum": 3},
                "detail": {"enum": ["standard", "lod", "strata", "lod1", "lod2", "lod3"]},
                "targetTriangles": {"type": "integer", "minimum": 0, "maximum": 2000000},
                "footingDepth": {"type": "number", "minimum": 0, "maximum": 8},
                "pgsExterior": {"type": "boolean"},
                "windowLighting": {"enum": ["day", "evening-zones", "all"]},
                "facadeSign": {"type": "string"}
            },
            "required": ["name", "style"],
            "additionalProperties": false
        })"),
        [w](const Json& p) { return handleGenerateBuilding(*w, p); }
    });

    ws.registerOp({
        "bridge_generate",
        "Generate any of the 16 ARCHON constructive bridge schemes (beam, continuous-beam, cantilever, frame, "
        "frame-suspended, arch-under, arch-through, truss-deck, truss-through, cable-stayed, suspension, "
        "combined, movable-bascule, movable-lift, movable-swing, pontoon) x 5 material systems (steel, "
        "rc-prestressed, rc-precast, stone, timber) into <project>/content/GeneratedBridges/<name>.glb. "
        "Returns NEREID river pier descriptors, pontoon buoyancy descriptors, navigation clearance, and "
        "movable drawbridge passability.",
        Json::parse(R"({
            "type": "object",
            "properties": {
                "name": {"type": "string"},
                "scheme": {"enum": ["beam","continuous-beam","cantilever","frame","frame-suspended","arch-under","arch-through","truss-deck","truss-through","cable-stayed","suspension","combined","movable-bascule","movable-lift","movable-swing","pontoon"]},
                "material": {"enum": ["steel","rc-prestressed","rc-precast","stone","timber"]},
                "style": {"type": "string"},
                "length": {"type": "number", "minimum": 12, "maximum": 320},
                "height": {"type": "number", "minimum": 2.2, "maximum": 45},
                "width": {"type": "number", "minimum": 4, "maximum": 36},
                "spans": {"type": "integer", "minimum": 0, "maximum": 12},
                "waterLevel": {"type": "number", "minimum": 0, "maximum": 30},
                "footingDepth": {"type": "number", "minimum": 0, "maximum": 10},
                "openFraction": {"type": "number", "minimum": 0, "maximum": 1},
                "sidewalks": {"type": "boolean"},
                "streetLamps": {"type": "boolean"},
                "detail": {"enum": ["standard", "lod", "strata", "lod1", "lod2", "lod3"]},
                "targetTriangles": {"type": "integer", "minimum": 0, "maximum": 2000000},
                "seed": {"type": "integer", "minimum": 0, "maximum": 2147483647},
                "yaw": {"type": "integer", "minimum": 0, "maximum": 3}
            },
            "required": ["name", "scheme"],
            "additionalProperties": false
        })"),
        [w](const Json& p) { return handleGenerateBridge(*w, p); }
    });
    registerBuildingModuleOps(ws);
}

} // namespace aiverse::editor
