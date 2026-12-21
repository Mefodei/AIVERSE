// aiverse_tests part 6: editor world tree, planet territory / fog / AI terrain, project files,
// match modes, routes, services, projectiles, navmesh, fields, raids, planet detail grids,
// window settings, game wizard, world-tree performance, Unity materials (after part 5).
#define AIVERSE_TEST_PART 6
#include "UnitTests.h"
#include "engine/render/CameraPostFxPool.h"
#include "engine/render/CameraFrameRecorder.h"
#include "engine/spatial/CubeSphere.h"
#include "engine/pack/PackWriter.h"
#include "engine/render/Animation.h"
#include "engine/fx/ParticleSystem.h"
#include "engine/view/game/GameTerrainSurface.h"
#include "engine/render/TextureCodec.h"
#include "engine/render/Model.h"
#include "engine/gfx/Gfx.h"
#include "engine/platform/Plugins.h"
#include "engine/platform/Platform.h"
#include "engine/view/game/GameView.h"
#include "engine/view/game/GamePlanet.h"
#include "apps/editor/core/MapDoc.h"
#include "engine/render/PostFxData.h"
#include "engine/game/Script.h"
#include "engine/game/ScriptInternal.h"
#include "engine/game/NativeLua.h"   // makeLuaTwin (tests_env.inc: retired hooks are refused)
#include "engine/view/game/GameViewScript.h"
#include "engine/view/game/GameWater.h"
#include "engine/view/game/GameGroundFx.h"
#include "engine/view/game/GameOverlays.h"
#include "engine/view/game/GameTerrainRender.h"
#include "engine/render/OwnerPrepareCommit.h"
#include "apps/editor/core/Workspace.h"
#include "engine/roads/RoadView.h"
#include "engine/render/PreparationAllocationBudget.h"
#include "engine/services/Ads.h"
using namespace aiverse::render;   // as from this point of the former single tests.cpp
#include "UnitTestsFiles.h"
#include "UnitTestsAudio.h"
#include "UnitTestsModels.h"
#include "UnitTestsRender.h"
#include "UnitTestsRaid.h"
#include "UnitTestsRules.h"
#include "UnitTestsFx.h"


// ---------------- Editor world tree (apps/editor/core/WorldInspect, docs/editor-world-tree.md) ----------------
#ifdef AIVERSE_TESTS_EDITOR_CORE
#include "apps/editor/core/SimTools.h"
#include "apps/editor/core/WorldInspect.h"
#include "engine/game/Save.h"
#include "engine/game/MapZone.h"
namespace {
std::filesystem::path worldTreeCopy(const char* tmpl) {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("aiverse_world_tree_" + std::string(tmpl) + "_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::remove_all(root);
    fs::create_directories(root);
    fs::copy(fs::path(AIVERSE_TEMPLATES_DIR) / tmpl, root / tmpl, fs::copy_options::recursive);
    return root;
}
bool worldTreePreview(editor::Workspace& ws, editor::WorldPreview& pv, const editor::WorldConfig& cfg) {
    const Json simMap = editor::mapForSim(ws.map.toJson(), ws.project.dir);
    return pv.build(ws.project.simRules(simMap), simMap, ws.map.data, cfg);
}
} // namespace

TEST(world_tree_preview_lists_map_entities) {
    namespace fs = std::filesystem;
    const fs::path root = worldTreeCopy("skirmish");
    editor::Workspace ws;
    ws.engineDir = AIVERSE_SOURCE_DIR;
    std::string err;
    CHECK(ws.openGame((root / "skirmish").string(), &err));
    CHECK(!ws.map.data.entities.empty());
    editor::WorldPreview pv;
    const editor::WorldConfig cfg = editor::parseWorldConfig(ws.project.manifest);
    CHECK(worldTreePreview(ws, pv, cfg) && pv.error().empty());
    editor::WorldModel m;
    readWorld(*pv.sim(), *pv.module(), cfg, pv.links(), pv.setupRefs(), &ws.map.data, m);
    // every map entity is linked to exactly one world object (map entity 0 is world object 0: ref 1, never 0)
    std::set<uint64_t> linked(pv.links().begin(), pv.links().end());
    CHECK(pv.links().size() == ws.map.data.entities.size() && !linked.count(0) && linked.size() == pv.links().size());
    CHECK(m.rows.size() == ws.map.data.entities.size());
    size_t mapRows = 0;
    for (auto& r : m.rows) mapRows += r.origin == editor::WorldOrigin::Map && r.doc >= 0;
    CHECK(mapRows == m.rows.size());
    const auto& R = pv.module()->rules();
    for (auto& r : m.rows) {
        const auto& de = ws.map.data.entities[size_t(r.doc)];
        if (R.types[size_t(r.type)].id != de.type || r.owner != de.owner) { CHECK(false); break; }
    }
    // grouping and search
    size_t peasants1 = 0;
    for (auto& e : ws.map.data.entities) peasants1 += e.type == "peasant" && e.owner == 1;
    size_t found = 0, owner1 = 0;
    for (auto& r : m.rows) {
        found += editor::worldRowMatches(m, R, &ws.map.data, r, "t:peasant p:Blue");
        owner1 += editor::worldGroupValue(m, R, r, "owner") == "Blue";
    }
    CHECK(peasants1 > 0 && found == peasants1);
    size_t docOwner1 = 0;
    for (auto& e : ws.map.data.entities) docOwner1 += e.owner == 1;
    CHECK(owner1 == docOwner1);
    size_t withUnit = 0;
    for (auto& r : m.rows) withUnit += editor::worldRowMatches(m, R, &ws.map.data, r, "c:unit");
    CHECK(withUnit == m.rows.size());
    // details of one object
    const editor::WorldRow* peasant = nullptr;
    for (auto& r : m.rows) if (R.types[size_t(r.type)].id == "peasant") { peasant = &r; break; }
    CHECK(peasant != nullptr);
    if (peasant) {
        const Json d = editor::inspectEntity(*pv.sim(), *pv.module(), peasant->e, ws.project.rulesJson);
        CHECK(d["components"]["Unit"].getStr("type") == "peasant");
        CHECK(d["components"].has("Transform") && d["components"].has("Owner") && d["components"].has("Mobile"));
        CHECK(d["stats"]["maxHp"]["base"].toDouble() > 0 && d["stats"]["maxHp"]["effective"].toDouble() == d["stats"]["maxHp"]["base"].toDouble());
        CHECK(d["rules"].isObject() && d.getStr("type") == "peasant");
    }
    // the same data gives the same refs (a selection survives a preview rebuild)
    editor::WorldPreview pv2;
    CHECK(worldTreePreview(ws, pv2, cfg));
    CHECK(pv2.links() == pv.links());
    fs::remove_all(root);
}

TEST(world_tree_describes_every_component_pool) {
    // a save state touches every pool type of the RTS module: the inspector must describe all of them
    namespace fs = std::filesystem;
    const fs::path root = worldTreeCopy("skirmish");
    editor::Workspace ws;
    ws.engineDir = AIVERSE_SOURCE_DIR;
    std::string err;
    CHECK(ws.openGame((root / "skirmish").string(), &err));
    editor::WorldPreview pv;
    CHECK(worldTreePreview(ws, pv, editor::WorldConfig{}));
    CHECK(!pv.sim()->serialize().empty());
    World described;
    const size_t n = editor::touchWorldComponentPools(described);
    CHECK(described.poolCount() == n);
    // Hierarchy is opt-in. Seat, module and script state use the same
    // non-scene pool inventory as the archive's completeness check.
    constexpr size_t kOptInHierarchyComponents = 3;
    CHECK(pv.sim()->world().poolCount() + kOptInHierarchyComponents == n + game::nonSceneSavePoolCount());
    CHECK(editor::worldComponents().size() == n && editor::findWorldComponent("unit") >= 0 && editor::findWorldComponent("Гарнизон") >= 0);
    fs::remove_all(root);
}

TEST(world_tree_map_scene_rows) {
    auto sim = makeSimJson(R"({"types":{"hall":{"structure":{"footprint":[2,2]}}}})",
        flatMap(8, 8, R"(,"waves":[{"player":2,"at":[6,4],"time":10,"spawn":[{"type":"hall"}]}],"areas":{"Gate":[2,1,2,4]},"regions":{"names":{"B":"Central pass"},"rows":["........","..BBBB..","..BBBB.."]})"));
    const auto& gs = mod(*sim).state(*sim);
    CHECK(gs.regions.size() == 1);
    const int id = editor::findWorldComponent("MapRegion");
    CHECK(id >= 0 && editor::worldComponentFields("MapRegion").size() == 4);
    editor::WorldRow row;
    CHECK(editor::readWorldRow(*sim, mod(*sim), {}, gs.regions.front(), row));
    CHECK(row.hasPos && row.x == 4 && row.z == 2 && row.runtimeName == "Central pass");
    CHECK(row.region == 0 && row.owner == 0 && row.comps.test(size_t(id)));
    const auto* zones = sim->world().resourceConst<game::MapZoneIndex>();
    CHECK(zones && zones->bySlot.size() == 1);
    CHECK(editor::readWorldRow(*sim, mod(*sim), {}, zones->bySlot.front(), row));
    CHECK(row.hasPos && row.x == 3 && row.z == 3 && row.runtimeName == "Gate");
    const int zone = editor::findWorldComponent("MapZone");
    CHECK(zone >= 0 && row.comps.test(size_t(zone)));
    CHECK(gs.waves.size() == 1);
    CHECK(editor::readWorldRow(*sim, mod(*sim), {}, gs.waves.front(), row));
    CHECK(row.hasPos && row.x == 6 && row.z == 4 && row.owner == 2 && row.runtimeName == "Wave #1");
    const int wave = editor::findWorldComponent("MapWave");
    CHECK(wave >= 0 && row.comps.test(size_t(wave)));
}

TEST(world_tree_script_objects_labels_and_groupings) {
    namespace fs = std::filesystem;
    const fs::path root = worldTreeCopy("skirmish");
    const fs::path dir = root / "skirmish";
    fs::create_directories(dir / "scripts");
    {
        std::ofstream(dir / "scripts" / "scouts.lua") <<
            "function on_start()\n"
            "  local h = game.spawn('peasant', 2, 30, 20)\n"
            "  local d = game.data(h)\n"
            "  d.name = 'Scout North'\n"
            "  d.front = 'north'\n"
            "end\n";
    }
    Json rules = Json::parseFile((dir / "rules.json").string());
    Json scripts = Json::array();
    scripts.push(Json::string("scripts/scouts.lua"));
    rules.set("scripts", scripts);
    { std::ofstream(dir / "rules.json") << rules.dump(); }
    Json game = Json::parseFile((dir / "game.json").string());
    game.set("editor", Json::parse(R"({"hierarchy": {"label": "name", "previewTicks": 3, "categories": ["nope"],
        "groupings": [{"title": "Фронты", "by": ["data:front", "owner"]}, {"title": "Плохая", "by": ["colour"]}]}})"));
    { std::ofstream(dir / "game.json") << game.dump(); }
    editor::Workspace ws;
    ws.engineDir = AIVERSE_SOURCE_DIR;
    std::string err;
    CHECK(ws.openGame(dir.string(), &err));
    const editor::WorldConfig cfg = editor::parseWorldConfig(ws.project.manifest);
    CHECK(cfg.labelKey == "name" && cfg.previewTicks == 3 && cfg.groupings.size() == 1 && cfg.errors.size() == 1);
    editor::WorldPreview pv;
    CHECK(worldTreePreview(ws, pv, cfg));
    CHECK(pv.error().empty());
    editor::WorldModel m;
    readWorld(*pv.sim(), *pv.module(), cfg, pv.links(), pv.setupRefs(), &ws.map.data, m);
    CHECK(m.rows.size() == ws.map.data.entities.size() + 1);
    const editor::WorldRow* scout = nullptr;
    for (auto& r : m.rows) if (r.doc < 0) scout = &r;
    CHECK(scout != nullptr);
    if (scout) {
        const auto& R = pv.module()->rules();
        CHECK(scout->origin == editor::WorldOrigin::Setup && scout->label == "Scout North" && scout->owner == 2);
        CHECK(editor::worldRowName(m, R, &ws.map.data, *scout) == "Scout North");
        CHECK(editor::worldGroupValue(m, R, *scout, "data:front") == "north");
        CHECK(editor::worldRowMatches(m, R, &ws.map.data, *scout, "d:north") && editor::worldRowMatches(m, R, &ws.map.data, *scout, "scout"));
        CHECK(!editor::worldRowMatches(m, R, &ws.map.data, m.rows[0], "d:north"));
        const Json d = editor::inspectEntity(*pv.sim(), *pv.module(), scout->e, ws.project.rulesJson);
        CHECK(d["components"]["ScriptData"].getStr("name") == "Scout North");
    }
    fs::remove_all(root);
}

TEST(world_tree_script_blob_decoding) {
    auto u64 = [](uint64_t v) { std::string s; for (int i = 0; i < 8; ++i) s += char(uint8_t(v >> (8 * i))); return s; };
    auto str = [&](const std::string& t) { return "s" + u64(t.size()) + t; };
    // {name = "a", hp = fx(1.5), list = {7, 8}, ok = true}
    std::string list = "{" + u64(2) + "i" + u64(1) + "i" + u64(7) + "i" + u64(2) + "i" + u64(8);
    std::string blob = "{" + u64(4) + str("hp") + "x" + u64(uint64_t(q16(Real::fromRatio(3, 2)))) + str("list") + list + str("name") + str("a") + str("ok") + "t";
    const Json j = editor::decodeScriptBlob(blob);
    CHECK(j.getStr("name") == "a" && j["hp"].toDouble() == 1.5 && j["list"].isArray() && j["list"].size() == 2 && j["list"][1].integer() == 8 && j.getBool("ok"));
    CHECK(editor::decodeScriptBlob("{" + u64(9)).isObject() && editor::decodeScriptBlob("{" + u64(9)).size() == 0);   // truncated: nothing, no crash
    CHECK(editor::decodeScriptBlob("").size() == 0);
}
#endif

TEST(models_gltf_punctual_lights) {
    using namespace render;
    auto read = modeltest::mapReader({});
    const std::string source = R"({"asset":{"version":"2.0"},"extensionsRequired":["KHR_lights_punctual"],
      "extensions":{"KHR_lights_punctual":{"lights":[{"type":"point","color":[1,0.5,0],"intensity":2,"range":3},
      {"type":"spot","spot":{"innerConeAngle":0.1,"outerConeAngle":0.5}},{"type":"directional"}]}},
      "nodes":[{"translation":[1,2,3],"children":[1]},{"translation":[0,4,0],"extensions":{"KHR_lights_punctual":{"light":0}}},
      {"extensions":{"KHR_lights_punctual":{"light":1}}}],"scenes":[{"nodes":[0]}]})";
    auto m = loadGltf("lights.gltf", source, read, nullptr);
    CHECK(m->lights.size() == 3 && m->nodes[1].light == 0 && m->nodes[2].light == -1);
    CHECK(m->lights[0].intensity == 2 && m->lights[0].range == 3 && m->lights[0].color.y == 0.5f);
    CHECK(m->lights[1].type == ModelLight::Type::Spot && m->lights[2].type == ModelLight::Type::Directional);
    const auto pos = m->bindWorld[1].transformPoint({0,0,0});
    CHECK(pos.x == 1 && pos.y == 6 && pos.z == 3);
    for (const std::string& bad : {std::string(R"({"type":"point","range":-1})"),
                                  std::string(R"({"type":"spot","spot":{"innerConeAngle":1,"outerConeAngle":0.5}})")}) {
        bool threw = false;
        try { loadGltf("bad.gltf", "{\"asset\":{\"version\":\"2.0\"},\"extensions\":{\"KHR_lights_punctual\":{\"lights\":["+bad+"]}}}", read, nullptr); }
        catch(const std::runtime_error&) { threw = true; }
        CHECK(threw);
    }
}

TEST(models_gltf_lod_metadata) {
    using namespace render;
    auto read = [](const std::string&, std::string&) { return false; };
    auto source = [](const std::string& levels, const std::string& other = "{}") {
        return "{\"asset\":{\"version\":\"2.0\"},\"meshes\":[{\"extras\":{\"rtsLods\":" + levels + "}}," + other + "]}";
    };
    auto model = loadGltf("lod.gltf", source(R"([{"mesh":1,"maxPixels":64}])"), read, nullptr);
    CHECK(model->meshes.size() == 2);
    CHECK(model->meshes[0].lods.size() == 1);
    CHECK(model->meshes[0].lods[0].mesh == 1);
    for (const char* levels : {R"([{"mesh":0,"maxPixels":64}])", R"([{"mesh":2,"maxPixels":64}])",
          R"([{"mesh":1,"maxPixels":0}])", R"([{"mesh":1,"maxPixels":32},{"mesh":1,"maxPixels":64}])", R"([{"maxPixels":64}])"}) {
        bool rejected = false;
        try { loadGltf("bad.gltf", source(levels), read, nullptr); } catch (const std::exception&) { rejected = true; }
        CHECK(rejected);
    }
    bool rejected = false;
    try { loadGltf("cycle.gltf", source(R"([{"mesh":1,"maxPixels":64}])", R"({"extras":{"rtsLods":[{"mesh":0,"maxPixels":32}]}})"), read, nullptr); }
    catch (const std::exception&) { rejected = true; }
    CHECK(rejected);
}
#include "tests_modes.inc"   // match modes (agent-bw-modes)
#include "tests_routes.inc"   // Bunker Wars routes, groups, multiscreen
#include "animation/view.inc"
#ifdef AIVERSE_TESTS_EDITOR_CORE
#include "animation/editor.inc"
#endif
#include "geometry/runtime.inc"
#include "tests_services.inc"   // analytics / privacy services (agent-sdk-plugins)
#include "tests_services_build.inc"   // aiversebuild iOS plugin step (agent-sdk-plugins)

#include "tests_projectiles.inc"
#include "tests_navmesh.inc"   // navigation mesh (engine/nav) + RTS movement.pathfinding
#include "tests_vfx_tools.inc"   // agent-vfxgraph

TEST(models_skinned_autolod_inherits_palette) {
    using namespace modeltest;
    Json doc=Json::parse(skinnedGltf());
    Json coarse=doc["meshes"][0];
    doc.member("meshes").push(coarse);
    doc.member("meshes").at(0).set("extras",Json::parse(R"({"rtsLods":[{"mesh":1,"maxPixels":128}]})"));
    auto m=loadGltf("lod.gltf",doc.dump(),mapReader({}),nullptr);
    CHECK(m->meshes[0].lods.size()==1);
    const auto& fine=m->meshes[0].primitives[0];const auto& lod=m->meshes[1].primitives[0];
    CHECK(!lod.jointPalette.empty() && lod.jointPalette==fine.jointPalette);
    Pose pose;bindPose(*m,pose);sampleClip(m->clips[0],.5f,pose);
    std::vector<mat4> world;worldMatrices(*m,pose,world);
    std::vector<mat4> a,b;paletteMatrices(*m,m->skins[0],fine,world,a);paletteMatrices(*m,m->skins[0],lod,world,b);
    CHECK(a.size()==b.size());
    for(size_t i=0;i<a.size();++i)for(int j=0;j<16;++j)CHECK(near(a[i].m[j],b[i].m[j]));
    // A missing weight stream must not silently produce an unanimated lower LOD.
    doc.member("meshes").at(1).member("primitives").at(0).member("attributes").erase("WEIGHTS_0");
    bool rejected=false;try{loadGltf("bad.gltf",doc.dump(),mapReader({}),nullptr);}catch(const std::exception&){rejected=true;}
    CHECK(rejected);
}

#include "engine/render/ModelMerge.h"

TEST(model_shadow_batches_preserve_visible_geometry) {
    using namespace aiverse::render;
    auto make = [] {
        Model m; m.materials.resize(4);
        MeshDef mesh;
        for (int k = 0; k < 4; ++k) {
            Primitive p; p.material = k; p.firstIndex = uint32_t(m.indices.size()); p.indexCount = 3;
            for (int j = 0; j < 3; ++j) {
                ModelVertex v; v.pos = {float(k*2 + (j == 1)), 0, float(j == 2)};
                m.indices.push_back(uint32_t(m.vertices.size())); m.vertices.push_back(v);
            }
            mesh.primitives.push_back(p);
        }
        m.meshes.push_back(mesh); Node node; node.mesh = 0; m.nodes.push_back(node); m.finalize(); return m;
    };
    Model m = make(); const auto original = m.indices;
    CHECK(prepareShadowBatches(m) == 4);
    CHECK(m.indices == original && m.vertices.size() == 12 && m.nodes.size() == 1);
    CHECK(m.meshes[0].primitives.size() == 4 && m.meshes[0].shadowBatch.indexCount == 12);
    CHECK(m.meshes[0].shadowBatch.boundsMax.x == 7);
    for (int i = 0; i < 4; ++i) {
        CHECK(m.meshes[0].primitives[i].firstIndex == uint32_t(i*3));
        CHECK(m.meshes[0].primitives[i].material == i && m.meshes[0].primitives[i].shadowBatched);
    }
    CHECK(prepareShadowBatches(m) == 0 && m.indices == original);
    // A masked gap must not leak into the opaque batch; visible index ranges stay intact.
    m = make(); m.materials[1].alpha = AlphaMode::Mask; m.materials[3].doubleSided = true;
    CHECK(prepareShadowBatches(m) == 2);
    CHECK(m.indices.size() == 18 && std::equal(original.begin(), original.end(), m.indices.begin()));
    CHECK(std::vector<uint32_t>(m.indices.begin()+12,m.indices.end()) == std::vector<uint32_t>({0,1,2,6,7,8}));
    CHECK(!m.meshes[0].primitives[1].shadowBatched && !m.meshes[0].primitives[3].shadowBatched);
    // Choose the larger culling group, never mix one- and two-sided casters.
    m = make(); for (int i=1;i<4;++i) m.materials[i].doubleSided = true;
    CHECK(prepareShadowBatches(m) == 3 && !m.meshes[0].primitives[0].shadowBatched);
    m = make(); m.materials[0].transparent = true; m.materials[1].castShadow = false; m.materials[2].alpha = AlphaMode::Blend;
    CHECK(prepareShadowBatches(m) == 0);
    m = make(); m.meshes[0].primitives[0].morphTargets = 1; CHECK(prepareShadowBatches(m) == 0);
    m = make(); m.skins.resize(1); CHECK(prepareShadowBatches(m) == 0);
    m = make(); m.meshes.push_back(m.meshes[0]); m.meshes[0].lods.push_back({1, 10}); CHECK(prepareShadowBatches(m) == 8);
    m = make(); m.meshes[0].deformable = true; CHECK(prepareShadowBatches(m) == 0);
    m = make(); m.meshes[0].primitives[0].variantMaterial = {1}; CHECK(prepareShadowBatches(m) == 0);
}

TEST(model_shadow_batches_material_overrides) {
    using namespace aiverse::render;
    MeshDef mesh; Primitive p; p.shadowBatched = true; p.indexCount = 3;
    mesh.primitives = {p, p}; mesh.primitives[1].material = 1; mesh.shadowBatch.indexCount = 6;
    std::vector<Material> mats(2);
    CHECK(shadowBatchCompatible(mesh, mats));
    mats[1].baseColor = {0, 1, 0, 1}; CHECK(shadowBatchCompatible(mesh, mats));
    mats[1].alpha = AlphaMode::Mask; CHECK(!shadowBatchCompatible(mesh, mats));
    mats[1] = Material{}; mats[1].doubleSided = true; CHECK(!shadowBatchCompatible(mesh, mats));
    mats[0].doubleSided = true; CHECK(shadowBatchCompatible(mesh, mats));
    mats[1].castShadow = false; CHECK(!shadowBatchCompatible(mesh, mats));
    mats[1] = Material{}; mats[1].transparent = true; CHECK(!shadowBatchCompatible(mesh, mats));
    CHECK(!shadowBatchCompatible(mesh, {}));
}

TEST(lens_topology_frame_uploads_once_and_keeps_live_state_on_failure) {
    struct Device final : fogfaulttest::Device {
        bool rejectVisibility=false;
        size_t terrainUploads=0;
        gfx::TextureHandle createTexture(const gfx::TextureDesc& desc) override {
            const std::string label=desc.label?desc.label:"";
            if(label.starts_with("terrain "))++terrainUploads;
            if(rejectVisibility && label=="terrain visibility COW")return {};
            return fogfaulttest::Device::createTexture(desc);
        }
    } dev;
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    game::Rules rules=skirmishRules();
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    game::GameView view;
    CHECK(view.init(dev,rules,missing));
    game::MapGrid grid;grid.init(8,6);
    for(auto& flag:grid.flags)flag=game::kCellGround;
    grid.corner.assign(size_t(grid.w+1)*size_t(grid.h+1),0);
    view.buildTerrain(dev,grid);
    game::GameScene scene;
    std::vector<uint8_t> vision(size_t(grid.w)*size_t(grid.h),2);
    render::Camera camera;
    camera.target={4,0,3};camera.distance=25;camera.pitch=1.0f;
    renderer.beginScene(camera,640,480);
    view.draw(renderer,scene,1.0,&vision,grid);
    renderer.render(gfx::PassDesc{});
    const auto oldRoad=view.roads().surfaceGeneration();
    grid.corner.assign(grid.corner.size(),32);
    renderer.beginScene(camera,640,480);
    dev.rejectVisibility=true;
    bool failed=false;
    try {view.prepareTerrainAtomicFrame(dev,grid,renderer,scene,2.0,&vision);}
    catch(const std::runtime_error&) {failed=true;}
    CHECK(failed);
    CHECK(std::fabs(view.heightAt(grid,4,3))<1e-5f);
    CHECK(view.roads().surfaceGeneration()==oldRoad);
    dev.rejectVisibility=false;
    CHECK(view.prepareTerrainAtomicFrame(dev,grid,renderer,scene,2.0,&vision));
    CHECK(std::fabs(view.heightAt(grid,4,3))<1e-5f);
    const auto uploads=dev.terrainUploads;
    renderer.beginScene(camera,640,480);
    view.draw(renderer,scene,2.0,&vision,grid);
    CHECK(dev.terrainUploads==uploads);
    CHECK(std::fabs(view.heightAt(grid,4,3)-2.0f)<1e-5f);
    CHECK(view.visualFrameReadyFor(grid,2.0));
    renderer.render(gfx::PassDesc{});
    view.shutdown(dev);
    renderer.shutdown();
}

TEST(lens_topology_prepared_trace_transfers_without_reupload) {
    fogfaulttest::Device dev;
    render::Renderer3D renderer;
    CHECK(renderer.init(dev));
    renderer.setShadowQuality(render::ShadowQuality::High);
    renderer.setTraceEnabled(true);
    game::TerrainRenderer terrain;
    game::Rules rules=skirmishRules();
    const render::FileReader missing=[](const std::string&,std::string&){return false;};
    terrain.init(dev,rules,missing,"");
    game::MapGrid grid;grid.init(4,4);
    for(auto& flag:grid.flags)flag=game::kCellGround;
    grid.corner.assign(25,0);
    CHECK(terrain.build(dev,grid,false));
    render::Camera camera;
    camera.target={2,0,2};camera.distance=25;camera.pitch=1.0f;
    renderer.beginScene(camera,640,480);
    grid.corner.assign(25,48);
    auto map=terrain.prepareMap(dev,grid,false);
    terrain.prepareMapVisible(map,renderer,grid,nullptr);
    CHECK(!terrain.heightField().tex.valid());
    const auto uploads=dev.textureAttempts;
    const auto buffers=dev.bufferAttempts;
    const auto pipelines=dev.pipelineAttempts;
    CHECK(terrain.commitMap(std::move(map)));
    if(renderer.traceActive()) {
        CHECK(terrain.heightField().tex.valid());
        CHECK(std::fabs(terrain.heightField().heightMin-3.0f)<1e-5f);
    }
    terrain.draw(renderer,grid,nullptr,false);
    CHECK(dev.textureAttempts==uploads);
    CHECK(dev.bufferAttempts==buffers);
    CHECK(dev.pipelineAttempts==pipelines);
    renderer.render(gfx::PassDesc{});
    terrain.shutdown(dev);
    renderer.shutdown();
}

TEST(lens_preparation_budget_shared_leases_and_overflow) {
    render::PreparationAllocationBudget budget(100);
    auto first=budget.acquire(),second=budget.acquire();
    first->reserve(6,10);second->reserve(4,10);
    CHECK(budget.used()==100);
    bool rejected=false;
    try {second->reserve(1);}catch(const std::length_error&){rejected=true;}
    CHECK(rejected && budget.used()==100);
    first.reset();CHECK(budget.used()==40);
    rejected=false;
    try {budget.setLimit(39);}catch(const std::logic_error&){rejected=true;}
    CHECK(rejected && budget.limit()==100);
    rejected=false;
    try {second->reserve(size_t(-1),2);}catch(const std::length_error&){rejected=true;}
    CHECK(rejected && budget.used()==40);
    second.reset();CHECK(budget.used()==0);
}

TEST(lens_topology_preparation_budget_rejects_before_gpu_and_recovers) {
    for(bool smooth:{false,true}) {
        fogfaulttest::Device dev;
        render::Renderer3D renderer;CHECK(renderer.init(dev));
        game::TerrainRenderer terrain;
        auto rules=skirmishRules();
        const render::FileReader reader=[smooth](const std::string& path,std::string& out) {
            if(path!="rules.json")return false;
            out=smooth?R"({"terrain":{"smooth":true}})":R"({"terrain":{"smooth":false}})";
            return true;
        };
        terrain.init(dev,rules,reader,"");
        game::MapGrid grid;grid.init(4,4);
        for(auto& flags:grid.flags)flags=game::kCellGround;
        grid.corner.assign(25,0);
        grid.flags[0]=game::kCellWater;
        CHECK(terrain.build(dev,grid,false));
        const auto revision=terrain.stateRevision();
        terrain.setTopologyPreparationBudgetBytes(0);
        const auto buffers=dev.bufferAttempts,textures=dev.textureAttempts;
        bool rejected=false;
        try {(void)terrain.prepareMap(dev,grid,false);}
        catch(const std::length_error&){rejected=true;}
        CHECK(rejected && terrain.topologyPreparationBytes()==0);
        CHECK(dev.bufferAttempts==buffers && dev.textureAttempts==textures);
        CHECK(terrain.stateRevision()==revision);
        terrain.setTopologyPreparationBudgetBytes(128u*1024u*1024u);
        auto candidate=terrain.prepareMap(dev,grid,false);
        const size_t bytes=terrain.topologyPreparationBytes();
        CHECK(bytes>0);
        terrain.setTopologyPreparationBudgetBytes(bytes);
        rejected=false;
        try {(void)terrain.prepareMap(dev,grid,false);}
        catch(const std::length_error&){rejected=true;}
        CHECK(rejected && terrain.topologyPreparationBytes()==bytes);
        render::Camera camera;camera.target={2,0,2};camera.distance=20;
        renderer.beginScene(camera,320,240);
        std::vector<uint8_t> vision(16,255);
        rejected=false;
        try {terrain.prepareMapVisible(candidate,renderer,grid,&vision);}
        catch(const std::length_error&){rejected=true;}
        CHECK(rejected && terrain.stateRevision()==revision);
        candidate.reset();CHECK(terrain.topologyPreparationBytes()==0);
        terrain.setTopologyPreparationBudgetBytes(128u*1024u*1024u);
        candidate=terrain.prepareMap(dev,grid,false);
        terrain.prepareMapVisible(candidate,renderer,grid,&vision);
        CHECK(terrain.commitMap(candidate));
        CHECK(terrain.topologyPreparationBytes()==0);
        candidate.reset();
        renderer.render(gfx::PassDesc{});
        terrain.shutdown(dev);renderer.shutdown();
    }
}

// LENS P2: a CameraLensComponent with driveExposure / driveDepthOfField pushes
// that camera's PRISMA manual EV and defocus override; values change only when
// the lens changes and are cleared when the drive is switched off.
TEST(lens_physical_lens_drives_prisma_exposure_and_dof) {
    {   // PRISMA per-view override API on its own (no device needed).
        render::Prisma post;
        render::Prisma::DepthOfFieldOverride in{};
        in.focusDistance=5000.f;in.focusRangeMeters=NAN;in.maxBlur=-3.f;
        post.setViewDepthOfField(9,in);
        render::Prisma::DepthOfFieldOverride got{};
        CHECK(post.viewDepthOfField(9,got));
        CHECK(got.focusDistance==2000.f && got.focusRangeMeters==4.f && got.maxBlur==0.f);
        CHECK(!post.viewDepthOfField(10,got));
        post.retireView(9);
        CHECK(!post.viewDepthOfField(9,got));
        post.setViewDepthOfField(3,render::Prisma::DepthOfFieldOverride{false,10.f,2.f,4.f});
        CHECK(post.viewDepthOfField(3,got) && !got.enabled);
        post.clearViewDepthOfField(3);
        CHECK(!post.viewDepthOfField(3,got));
    }
    entityfxtest::RecordingDevice dev;
    World world;
    const Entity cam=world.create();
    world.add<WorldTransform>(cam,hierarchy_detail::root({}));
    world.add<CameraComponent>(cam,CameraComponent{});
    CameraLensComponent lens;lens.driveExposure=true;lens.driveDepthOfField=true;
    lens.shutterSeconds=lens.shutterSeconds*2_fx;   // +1 stop vs the default lens
    world.add<CameraLensComponent>(cam,lens);
    render::CameraPostFxPool pool;
    CHECK(pool.init(dev));
    pool.configure(render::PostFxSettings{},render::PostFxQuality::High,false);
    pool.bindWorld(world);
    render::EcsCameraView view;
    CHECK(render::resolveEcsCamera(world,cam,view));
    pool.prepare(view,1920,1080);
    auto state=pool.lensState(cam);
    CHECK(state.exposure && std::fabs(state.ev-1.f)<0.01f);
    CHECK(state.depthOfField && state.dof.enabled);
    auto* post=static_cast<render::Prisma*>(pool.get(cam));
    CHECK(post!=nullptr);
    render::Prisma::DepthOfFieldOverride dof{};
    CHECK(post->viewDepthOfField(post->viewId(),dof));
    const auto plan=render::cameraLensDofPass(render::cameraLensDepthOfField(
        render::cameraLensValues(lens),1080));
    CHECK(plan.valid && std::fabs(dof.focusDistance-plan.focusDistance)<1e-4f &&
          std::fabs(dof.maxBlur-plan.maxBlurPx)<1e-4f);
    // Invalid lens: no stale focus is kept, defocus is switched off.
    world.get<CameraLensComponent>(cam).focusDistance=Real::fromRatio(1,100);
    pool.prepare(view,1920,1080);
    CHECK(post->viewDepthOfField(post->viewId(),dof) && !dof.enabled);
    // Drives off: both overrides cleared, authored PRISMA settings apply again.
    world.get<CameraLensComponent>(cam).driveExposure=false;
    world.get<CameraLensComponent>(cam).driveDepthOfField=false;
    pool.prepare(view,1920,1080);
    state=pool.lensState(cam);
    CHECK(!state.exposure && !state.depthOfField);
    CHECK(!post->viewDepthOfField(post->viewId(),dof));
    pool.shutdownAfterGpuIdle();
}

// LENS P2: HDR frame recorder reads an RGBA16F target back and writes linear
// EXR; rate limiting, single pending request and 8-bit rejection.
namespace lenshdrtest {
struct HalfReadDevice : entityfxtest::RecordingDevice {
    bool accept=true;gfx::PixelFormat format=gfx::PixelFormat::RGBA16F;
    std::vector<TextureReadFn> queued;
    bool readTextureAsync(gfx::TextureHandle,gfx::TextureReadbackDesc,TextureReadFn fn) override {
        if(!accept)return false;
        queued.push_back(std::move(fn));return true;
    }
    void complete() {
        auto pending=std::move(queued);queued.clear();
        for(auto& fn:pending) {
            gfx::TextureReadbackResult r;r.width=2;r.height=1;r.format=format;
            r.pixels.assign(r.width*r.height*(format==gfx::PixelFormat::RGBA16F?8:4),0);
            const uint16_t one=render::cameraFloatToHalf(3.5f); // HDR > 1
            r.pixels[0]=uint8_t(one);r.pixels[1]=uint8_t(one>>8);
            fn(std::move(r));
        }
    }
};
} // namespace lenshdrtest
TEST(lens_hdr_recorder_writes_linear_exr_frames) {
    lenshdrtest::HalfReadDevice dev;
    render::CameraHdrFrameRecorder recorder;
    std::vector<render::CameraCapturedHdrFrame> frames;
    recorder.start(10,[&](render::CameraCapturedHdrFrame f){frames.push_back(std::move(f));});
    const gfx::TextureHandle target{77};
    CHECK(recorder.tick(dev,target,0.0));
    CHECK(recorder.pending() && !recorder.tick(dev,target,1.0)); // one in flight
    dev.complete();
    CHECK(frames.size()==1 && frames[0].valid() && frames[0].index==0);
    CHECK(!recorder.tick(dev,target,0.05));                       // 10 Hz limit
    CHECK(recorder.tick(dev,target,0.1));
    dev.complete();
    CHECK(frames.size()==2 && frames[1].index==1);
    const std::string path=(std::filesystem::temp_directory_path()/"aiverse_lens_hdr.exr").string();
    CHECK(frames[1].writeExr(path));
    std::ifstream in(path,std::ios::binary);
    std::vector<uint8_t> file((std::istreambuf_iterator<char>(in)),{});
    in.close(); // Windows cannot remove a file that is still open
    CHECK(file.size()>8 && file[0]==0x76 && file[1]==0x2f && file[2]==0x31 && file[3]==0x01);
    std::filesystem::remove(path);
    // An 8-bit readback is never written as HDR.
    dev.format=gfx::PixelFormat::RGBA8;
    CHECK(recorder.tick(dev,target,0.2));
    dev.complete();
    CHECK(frames.size()==3 && !frames[2].valid() && recorder.rejectedFrames()==1);
    // A backend without HDR readback rejects up front.
    dev.accept=false;
    CHECK(!recorder.tick(dev,target,0.3) && !recorder.pending() && recorder.rejectedFrames()==2);
    // Stopping drops late completions.
    dev.accept=true;CHECK(recorder.tick(dev,target,0.4));
    recorder.stop();dev.complete();
    CHECK(frames.size()==3);
}


// ---- territory on planets (agent-planet-render): starts, unit claims, DK diggers / claimers across face seams
TEST(planet_territory_claims_and_dig_cross_seams) {
    const std::string rules = R"J({"victory": {"mode": "survive", "seconds": 600},
      "diggable": {"D": {"hardness": 1}},
      "territory": {"claimBy": "both", "startRadius": 5},
      "types": {"hall": {"structure": {"footprint": [2, 2]}, "invulnerable": true},
                "digger": {"move": {"speed": 3, "radius": 0.3}, "digs": {"rate": 3}, "claimer": {"time": 0.2}},
                "trooper": {"move": {"speed": 2, "radius": 0.3}, "claim": {"radius": 2, "rate": 3}}}})J";
    const std::string map = R"J({"players": [{"start": {"body": "p", "face": 4, "x": 4, "y": 4}}, {"start": {"body": "p", "face": 5, "x": 4, "y": 4}}],
      "world": {"start": "p", "bodies": [{"id": "p", "kind": "planet", "radius": 12, "faceSize": 8,
        "terrain": {"faces": [{}, {}, {}, {}, {"rows": ["........", "........", "........", "........", "........", "........", "DDDDDDDD", "........"]}, {}]}}]},
      "entities": [{"type": "hall", "owner": 1, "at": {"body": "p", "face": 4, "x": 4, "y": 4}},
                   {"type": "hall", "owner": 2, "at": {"body": "p", "face": 5, "x": 4, "y": 4}},
                   {"type": "digger", "owner": 1, "at": {"body": "p", "face": 4, "x": 4.5, "y": 5.5}},
                   {"type": "trooper", "owner": 1, "at": {"body": "p", "face": 4, "x": 0.5, "y": 2.5}}]})J";
    auto run = [&](bool checks) {
        auto sim = makeSimJson(rules, map, 2);
        auto& m = mod(*sim);
        const game::Surface* S = m.surface(*sim);
        if (!S) { CHECK(false); return uint64_t(0); }
        auto& g = m.state(*sim).grid;
        auto facesOf = [&](uint8_t p) {
            int mask = 0;
            for (size_t i = 0; i < g.territory.size(); ++i)
                if (g.territory[i] == p) { int b, f, x, y; if (S->cellFace(int(i), b, f, x, y)) mask |= 1 << f; }
            return mask;
        };
        const int t0 = m.territoryOf(*sim, 1);
        if (checks) {
            CHECK(t0 > 40 && m.territoryOf(*sim, 2) >= t0);   // start discs around both halls (player 1's has a rock row)
            CHECK((facesOf(1) & ~(1 << 4)) != 0);             // the start radius crosses a face seam
            CHECK(g.territory[size_t(S->gridCell(0, 4, 4, 6))] == 0);   // rock is not owned
        }
        // mark the rock row; the digger digs it and claims the floor
        Command dg; dg.player = 1; dg.type = game::kCmdDig; dg.point = S->cellCenter(S->gridCell(0, 4, 0, 6)); dg.param = game::rectParam(8, 1);
        sim->submit(dg);
        for (int i = 0; i < 20 * 40; ++i) sim->step();
        int rock = 0;
        for (int x = 0; x < 8; ++x) rock += g.dig[size_t(S->gridCell(0, 4, x, 6))] ? 1 : 0;
        const int t1 = m.territoryOf(*sim, 1);
        if (checks) {
            CHECK(rock < 8);            // dug through (dig jobs found the marked cells via the sphere BFS)
            CHECK(t1 > t0 + 10);        // claimed by the trooper / digger
            // every own cell is connected to the hall through own cells (4-neighbours across seams)
            std::vector<uint8_t> seen(g.territory.size(), 0);
            std::vector<int> q{S->gridCell(0, 4, 4, 4)};
            seen[size_t(q[0])] = 1;
            for (size_t k = 0; k < q.size(); ++k)
                for (int d = 0; d < 4; ++d) {
                    const int n = S->neighbor(q[k], d);
                    if (n >= 0 && !seen[size_t(n)] && g.territory[size_t(n)] == 1) { seen[size_t(n)] = 1; q.push_back(n); }
                }
            CHECK(int(q.size()) == t1);
            CHECK(game::sideOf<game::SideTerritory>(sim->world(), 1).cells == t1);
        }
        return sim->checksum();
    };
    const uint64_t a = run(true), b = run(false);
    CHECK(a == b);
}

// ---- planet fog blur (agent-planet-render): seam-aware separable blur, timing on faceSize 256
TEST(planet_fog_blur_seams_and_speed) {
    using namespace aiverse::game;
    auto S = std::make_shared<Surface>();
    BodyDef b; b.id = "p"; b.radius = Real::fromInt(400); b.faceSize = 256;
    S->bodies.push_back(b);
    S->build();
    const size_t n = size_t(S->W) * size_t(S->H);
    PlanetFieldBlur blur(S);
    // a uniform field stays uniform (padding never reads void / foreign cells)
    std::vector<uint8_t> f(n, 200);
    blur(f, 2);
    CHECK(std::all_of(f.begin(), f.end(), [](uint8_t v) { return v == 200; }));
    // a bright block on the edge of face 4 spreads onto the neighbouring face across the seam
    std::fill(f.begin(), f.end(), uint8_t(0));
    for (int y = 100; y < 110; ++y)
        for (int x = 252; x < 256; ++x) f[size_t(S->gridCell(0, 4, x, y))] = 255;
    const int edge = S->gridCell(0, 4, 255, 104), across = S->offset(edge, 1, 0);
    CHECK(across >= 0 && S->offset(across, -1, 0) == edge);
    blur(f, 2);
    CHECK(f[size_t(across)] > 60);    // light leaks over the seam like inside a face
    int b2, f2, x2, y2;
    S->cellFace(across, b2, f2, x2, y2);
    CHECK(f2 != 4);
    // never into the stacked next row of the grid (face 4 row 255 vs face 5 row 0 are not neighbours)
    std::fill(f.begin(), f.end(), uint8_t(0));
    for (int x = 0; x < 256; ++x) f[size_t(S->gridCell(0, 4, x, 255))] = 255;
    blur(f, 2);
    int b3, f3, x3, y3;
    S->cellFace(S->offset(S->gridCell(0, 4, 128, 255), 0, 1), b3, f3, x3, y3);
    CHECK(f[size_t(S->gridCell(0, 5, 128, 0))] == 0 || f3 == 5);
    // timing: the old per-pass 3x3 mean over the neighbour table vs the separable blur
    std::vector<uint8_t> g(n);
    for (size_t i = 0; i < n; ++i) g[i] = uint8_t((i * 2654435761u) >> 24) & 0x80 ? 255 : 0;
    auto old = [&](std::vector<uint8_t>& v, int radius) {
        std::vector<uint16_t> tmp(n);
        for (int pass = 0; pass < radius; ++pass) {
            for (int c = 0; c < int(n); ++c) {
                int bb, fc, x, y;
                if (!S->cellFace(c, bb, fc, x, y)) { tmp[size_t(c)] = v[size_t(c)]; continue; }
                int sum = v[size_t(c)], cnt = 1;
                for (int k = 0; k < 8; ++k) { const int o = S->neighbor(c, k); if (o >= 0) { sum += v[size_t(o)]; ++cnt; } }
                tmp[size_t(c)] = uint16_t(sum / cnt);
            }
            for (size_t c = 0; c < n; ++c) v[c] = uint8_t(tmp[c]);
        }
    };
    auto ms = [&](auto&& fn) {
        std::vector<uint8_t> v = g;
        const auto t0 = std::chrono::steady_clock::now();
        for (int k = 0; k < 5; ++k) { v = g; fn(v); }
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 5.0;
    };
    blur(g, 2);   // padding table built outside the timing
    for (size_t i = 0; i < n; ++i) g[i] = uint8_t((i * 2654435761u) >> 24) & 0x80 ? 255 : 0;
    const double tOld = ms([&](std::vector<uint8_t>& v) { old(v, 2); }), tNew = ms([&](std::vector<uint8_t>& v) { blur(v, 2); });
    std::printf("  fog blur faceSize 256 (%zu cells), radius 2: old %.2f ms, new %.2f ms per update\n", n, tOld, tNew);
    CHECK(tNew < tOld);
}

// ---- agent-ai-terrain: terrain analysis, bot save states, invasions of other planets
#include "engine/game/ComputerPlayerTerrain.h"
TEST(ai_terrain_analysis_high_ground_routes_chokes) {
    // 24x12 level map: a level-1 plateau in the middle (x 8..15) with a ramp, walls at the top and bottom rows
    // leave a 2-cell gap (choke) at x = 20.
    std::string rows, levels;
    for (int y = 0; y < 12; ++y) {
        std::string r(24, '.'), l(24, '0');
        for (int x = 8; x < 16; ++x) l[size_t(x)] = '1';
        if (y == 6) r[7] = '/', r[16] = '/';
        if (y != 5 && y != 6) r[20] = '#';
        rows += std::string(y ? "," : "") + "\"" + r + "\"";
        levels += std::string(y ? "," : "") + "\"" + l + "\"";
    }
    auto sim = makeSimJson(R"({"types": {"hall": {"structure": {"footprint": [2, 2]}}}})",
                           "{\"size\":[24,12],\"players\":[{\"name\":\"A\"},{\"name\":\"B\"}],\"terrain\":{\"rows\":[" + rows + "],\"levels\":[" + levels + "]}}");
    auto& g = mod(*sim).state(*sim).grid;
    game::AITerrain T;
    T.build(*sim, mod(*sim));
    CHECK(T.relief);
    CHECK(T.elev[size_t(g.index(10, 3))] == game::AITerrain::kUnit && T.elev[size_t(g.index(3, 3))] == 0);
    CHECK(T.over[size_t(g.index(5, 3))] == game::AITerrain::kUnit);   // overlooked by the plateau
    CHECK(T.over[size_t(g.index(10, 3))] == 0);
    CHECK(T.crest[size_t(g.index(9, 3))] == game::AITerrain::kUnit);  // edge of the plateau: prominent
    CHECK(T.clear[size_t(g.index(20, 5))] <= 1 && T.clear[size_t(g.index(3, 6))] >= 3);
    // from the west to the east side: the plain route climbs over the plateau, the weighted one goes around it
    std::vector<int> plain, weighted;
    CHECK(T.route(g, g.index(2, 3), g.index(22, 3), 0, 0, nullptr, plain));
    CHECK(T.route(g, g.index(2, 3), g.index(22, 3), 400, 120, nullptr, weighted));
    auto maxElev = [&](const std::vector<int>& r) { int32_t m = 0; for (int c : r) m = std::max(m, T.elev[size_t(c)]); return m; };
    CHECK(!plain.empty() && !weighted.empty());
    CHECK(maxElev(weighted) <= maxElev(plain));
    // every route passes the choke
    bool viaGap = false;
    for (int c : weighted) if (c % g.w == 20) viaGap = (c / g.w == 5 || c / g.w == 6);
    CHECK(viaGap);
}

TEST(ai_bot_state_survives_save_load) {
    // a bot match saved at 90 s and continued from the save (sim + bot states) ends exactly like the original
    for (const std::string& game : {kSkirmish, std::string(AIVERSE_TEMPLATES_DIR) + "/metaltide"}) {
        const std::string map = game == kSkirmish ? "maps/valley.json" : "maps/twin_craters.json";
        auto a = makeSim(game, map, 4);
        std::vector<game::ComputerPlayer> botsA;
        for (auto& p : a->players()) botsA.emplace_back(p.slot, 4);
        std::string simBytes;
        std::vector<std::string> botBytes;
        for (uint32_t t = 0; t < 20 * 150 && a->result() == 0; ++t) {
            if (t == 20 * 90) { simBytes = a->serialize(); for (auto& b : botsA) botBytes.push_back(b.saveState(*a)); }
            for (auto& b : botsA) b.update(*a);
            a->step();
        }
        auto b = makeSim(game, map, 4);
        CHECK(b->deserialize(simBytes));
        std::vector<game::ComputerPlayer> botsB;
        for (auto& p : b->players()) botsB.emplace_back(p.slot, 99);   // other seed: everything comes from the state
        for (size_t i = 0; i < botsB.size(); ++i) CHECK(botsB[i].loadState(*b,botBytes[i]));
        while (b->tick() < a->tick() && b->result() == 0) { for (auto& bt : botsB) bt.update(*b); b->step(); }
        CHECK(b->checksum() == a->checksum());
        CHECK(!botsB[0].loadState(*b,"garbage"));
    }
}

TEST(ai_invades_separate_planets) {
    // one planet per player (generated "separate" layout): the only way to win is an orbit fleet to the other body
    Json tmpl = Json::parseFile(kPlanets + "/maps/two_worlds.json");
    Json map = tmpl;
    Json g = Json::object();
    g.set("preset", Json::string("rocky")); g.set("seed", Json::number(int64_t(1))); g.set("players", Json::number(int64_t(2)));
    Json params = Json::object(); params.set("layout", Json::string("separate"));
    g.set("params", params); g.set("templateData", tmpl);
    map.set("generate", g);
    SimConfig cfg; cfg.seed = 1;
    Simulation sim(cfg, std::make_unique<game::GameCore>());
    sim.setup(Json::parseFile(kPlanets + "/rules.json"), map);
    std::vector<game::ComputerPlayer> bots;
    for (auto& p : sim.players()) bots.emplace_back(p.slot, 1);
    int transits = 0;
    for (uint32_t t = 0; t < 20 * 900 && sim.result() == 0; ++t) {
        for (auto& b : bots) b.update(sim);
        sim.step();
        for (auto& e : sim.events()) if (e.type == game::kEvTransitStart) ++transits;
    }
    std::printf("  separate planets: %d transfers, result %d at %u s\n", transits, sim.result(), sim.tick() / sim.tickRate());
    CHECK(transits >= 6);        // fleets, not pairs of scouts
    CHECK(sim.result() != 0);    // and they win the match
}
// ---- project-file agent: <Title>.aiverse, legacy .rtsproj (apps/editor/core/ProjectFile.h), OS file association
// (FileAssoc.h, Linux part under a temporary HOME), editor / document icons (tools/branding/ProjectIcon.h)
#ifdef AIVERSE_TESTS_EDITOR_CORE
#include "apps/editor/core/FileAssoc.h"
#include "apps/editor/core/ProjectFile.h"
#include "apps/editor/core/Projects.h"
#include "tools/branding/ProjectIcon.h"
namespace {
// HOME (and XDG_*) pointed at a fresh temp folder for the scope of a test: nothing reaches the real ~/.aiverse
struct TempHome {
    static void putEnv(const char* k, const char* v) {   // v == nullptr: remove the variable
#if defined(_WIN32)
        _putenv_s(k, v ? v : "");   // an empty value removes it on Windows
#else
        if (v) setenv(k, v, 1); else unsetenv(k);
#endif
    }
    std::filesystem::path dir;
    std::string oldHome, oldData, oldConfig;
    bool hadHome = false, hadData = false, hadConfig = false;
    explicit TempHome(const char* tag) {
        dir = std::filesystem::temp_directory_path() / (std::string("aiverse_") + tag + "_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(dir);
        auto save = [](const char* k, std::string& v, bool& had) { if (const char* e = std::getenv(k)) { v = e; had = true; } };
        save("HOME", oldHome, hadHome); save("XDG_DATA_HOME", oldData, hadData); save("XDG_CONFIG_HOME", oldConfig, hadConfig);
        // Windows too: the editor's home() (Projects.cpp, FileAssoc.cpp, McpInstall.cpp) takes HOME before USERPROFILE
        putEnv("HOME", dir.string().c_str());
        putEnv("XDG_DATA_HOME", nullptr);
        putEnv("XDG_CONFIG_HOME", nullptr);
    }
    ~TempHome() {
        auto restore = [](const char* k, const std::string& v, bool had) { putEnv(k, had ? v.c_str() : nullptr); };
        restore("HOME", oldHome, hadHome); restore("XDG_DATA_HOME", oldData, hadData); restore("XDG_CONFIG_HOME", oldConfig, hadConfig);
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};
std::string slurp(const std::filesystem::path& p) { std::ifstream f(p, std::ios::binary); std::stringstream ss; ss << f.rdbuf(); return ss.str(); }
} // namespace

TEST(editor_ops_run_quoted_command_lines) {
    // build_estimate and fx_import_unity start their command line with a quoted program; on Windows _popen runs
    // cmd /c, which drops the first and last quote of such a line unless the whole line is wrapped once more
    namespace fs = std::filesystem;
    using namespace aiverse::editor;
    TempHome home("quoted_cmd");
    const fs::path game = home.dir / "My Game";
    fs::create_directories(game / "maps");
    fs::copy_file(fs::path(AIVERSE_TEMPLATES_DIR) / "skirmish/rules.json", game / "rules.json");
    std::ofstream(game / "game.json") << R"({"name": "Quoted", "rules": "rules.json", "maps": []})";
    Workspace ws;
    ws.engineDir = AIVERSE_SOURCE_DIR;
    std::string err;
    CHECK(ws.openGame(game.string(), &err));
    // stand-ins for aiversebuild (writes the size report into <--out>/<--target>) and Python (prints an empty import report)
#if defined(_WIN32)
    const fs::path tool = home.dir / "fake build.cmd", py = home.dir / "fake python.cmd";
    std::ofstream(tool) << "@echo off\r\nmkdir \"%~9\\%~6\" 2>NUL\r\n>\"%~9\\%~6\\size-report.json\" echo {\"pack\": {\"packBytes\": 2048}, \"files\": []}\r\n";
    std::ofstream(py) << "@echo off\r\necho {\"effects\": [], \"warnings\": []}\r\n";
#else
    const fs::path tool = home.dir / "fake build", py = home.dir / "fake python";
    std::ofstream(tool) << "#!/bin/sh\nmkdir -p \"$9/$6\" && echo '{\"pack\": {\"packBytes\": 2048}, \"files\": []}' > \"$9/$6/size-report.json\"\n";
    std::ofstream(py) << "#!/bin/sh\necho '{\"effects\": [], \"warnings\": []}'\n";
    fs::permissions(tool, fs::perms::owner_all);
    fs::permissions(py, fs::perms::owner_all);
#endif
    ws.buildTool = tool.string();
    Json est = ws.call("build_estimate", Json::parse(R"({"target": "windows"})"));
    CHECK(!est.has("error") && est["pack"].getInt("packBytes") == 2048);
    if (est.has("error")) std::printf("  build_estimate: %s\n", est.getStr("error").c_str());
    // the target is not quoted on the command line, so anything but a known platform is refused before a shell runs
    const fs::path marker = home.dir / "injected";
    Json bad = Json::object();
    bad.set("target", Json::string("windows & echo injected > \"" + marker.string() + "\""));
    CHECK(ws.call("build_estimate", bad).has("error") && !fs::exists(marker));

    const char* oldPy = std::getenv("AIVERSE_PYTHON");
    const std::string keepPy = oldPy ? oldPy : "";
    TempHome::putEnv("AIVERSE_PYTHON", py.string().c_str());
    Json p = Json::object();
    p.set("source", Json::string(std::string(AIVERSE_SOURCE_DIR) + "/tests/data/unity_vfx/Assets/FX"));
    Json imp = ws.call("fx_import_unity", p);
    TempHome::putEnv("AIVERSE_PYTHON", oldPy ? keepPy.c_str() : nullptr);
    CHECK(!imp.has("error") && imp.has("effects") && imp.has("engineCheck"));
    if (imp.has("error")) std::printf("  fx_import_unity: %s\n", imp.getStr("error").c_str());
}

TEST(project_file_create_resolve_migrate) {
    namespace fs = std::filesystem;
    using namespace aiverse::editor;
    TempHome home("projfile");
    std::string err;
    // a new project from a template: its own <Title>.aiverse, the template's one is not copied
    const std::string dir = createProject(AIVERSE_SOURCE_DIR, "skirmish", "Моя стратегия", (home.dir / "Projects").string(), "", &err);
    CHECK(!dir.empty());
    const fs::path file = fs::path(dir) / "Моя стратегия.aiverse";
    CHECK(fs::exists(file) && projectFileName("Моя стратегия") == "Моя стратегия.aiverse");
    CHECK(!fs::exists(fs::path(dir) / "Iron and Gold.aiverse") && !fs::exists(fs::path(dir) / "Моя стратегия.rtsproj"));
    CHECK(findProjectFile(dir) == file.string());
    ProjectFile pf;
    CHECK(readProjectFile(file.string(), pf, &err));
    CHECK(pf.format == kProjectFormat && kProjectFormat == 5 && pf.name == "Моя стратегия" && pf.manifest == "game.json" && pf.engine == engineVersion() && pf.created.size() == 10);
    CHECK(!engineVersion().empty() && engineVersion() != "0.0.0");
    // the recent list remembers the file
    auto recent = recentProjects();
    CHECK(!recent.empty() && recent[0].file == fs::weakly_canonical(file).string() && recent[0].exists);

    // anything that means "this project" resolves to the folder
    const std::string canon = fs::path(dir).lexically_normal().string();
    CHECK(resolveProjectDir(file.string(), &err) == canon);
    CHECK(resolveProjectDir(dir, &err) == canon);
    CHECK(resolveProjectDir(dir + "/", &err) == canon);
    CHECK(resolveProjectDir(dir + "/game.json", &err) == canon);
    CHECK(resolveProjectDir(dir + "/rules.json", &err).empty() && err.find("not a project") != std::string::npos);
    CHECK(resolveProjectDir(dir + "/nope.aiverse", &err).empty() && err.find("not found") != std::string::npos);
    CHECK(resolveProjectDir(dir + "/nope.rtsproj", &err).empty() && err.find("not found") != std::string::npos);
    CHECK(resolveProjectDir((home.dir / "Projects").string(), &err).empty() && err.find("game.json") != std::string::npos);
    CHECK(isProjectFilePath("A/B/Game.AIVERSE") && isProjectFilePath("A/B/Game.RTSPROJ") && !isProjectFilePath("game.json"));
    CHECK(isLegacyProjectFilePath("A/Game.rtsproj") && !isLegacyProjectFilePath("A/Game.aiverse") && !isProjectFilePath("A/.aiverse"));

    // a file from a newer editor is refused with a readable reason; unknown keys survive a rewrite
    std::ofstream(fs::path(dir) / "future.aiverse") << R"({"format": 9, "name": "x"})";
    CHECK(!readProjectFile((fs::path(dir) / "future.aiverse").string(), pf, &err) && err.find("newer") != std::string::npos);
    fs::remove(fs::path(dir) / "future.aiverse");
    {
        std::ofstream(file) << "// project\n{\"format\": 1, \"name\": \"Old\", \"custom\": {\"k\": 3}}\n";
        ProjectFile n; n.name = "Моя стратегия";
        CHECK(writeProjectFile(file.string(), n, &err));
        Json j = Json::parseFile(file.string());
        CHECK(j["custom"].getInt("k") == 3 && j.getStr("name") == "Моя стратегия" && j.getStr("manifest") == "game.json");
    }

    // migration: a project made before project files existed gets a .aiverse when opened
    const fs::path old = home.dir / "Projects" / "legacy";
    fs::create_directories(old / "maps");
    fs::copy_file(fs::path(AIVERSE_TEMPLATES_DIR) / "skirmish/rules.json", old / "rules.json");
    std::ofstream(old / "game.json") << R"({"name": "Old Game", "rules": "rules.json", "maps": []})";
    {
        Workspace ws;
        ws.engineDir = AIVERSE_SOURCE_DIR;
        CHECK(ws.openGame(old.string(), &err));
        CHECK(ws.project.file == (fs::weakly_canonical(old) / "Old Game.aiverse").string());
        CHECK(fs::exists(old / "Old Game.aiverse") && !fs::exists(old / "Old Game.rtsproj"));
        {   // not migrated yet: legacy format until project_migrate / aiversebuild --migrate (build/project-migrate-5)
            ProjectFile opf;
            CHECK(readProjectFile((old / "Old Game.aiverse").string(), opf, &err) && opf.format == kLegacyProjectFormat);
        }
        bool created = true;
        CHECK(fs::weakly_canonical(ensureProjectFile(old.string(), &created)) == fs::weakly_canonical(ws.project.file) && !created);   // macOS: /var -> /private/var
        // and the .aiverse path opens the project (double-click / argv / MCP open_game)
        CHECK(ws.openGame(file.string(), &err));
        CHECK(ws.project.dir == fs::weakly_canonical(dir).string() && ws.project.file == fs::weakly_canonical(file).string());
        Json r = ws.call("open_game", Json::parse("{\"game\": \"" + (old / "Old Game.aiverse").generic_string() + "\"}"));
        CHECK(!r.has("error") && r.getStr("file").find("Old Game.aiverse") != std::string::npos);
        // template ids still work and the installed templates are not rewritten (no project file there)
        CHECK(ws.openGame("mushrooms", &err) && ws.project.file.empty() && !fs::exists(fs::path(AIVERSE_TEMPLATES_DIR) / "mushrooms" / "Mushroom Clash.aiverse"));
        CHECK(!ws.openGame((old / "missing.aiverse").string(), &err) && !err.empty());
    }
    // a project saved before the AIVERSE rename: its <Title>.rtsproj still opens it and stays the
    // project file (no second .aiverse appears); a .aiverse next to it wins
    const fs::path legacy = home.dir / "Projects" / "rts-era";
    fs::create_directories(legacy / "maps");
    fs::copy_file(fs::path(AIVERSE_TEMPLATES_DIR) / "skirmish/rules.json", legacy / "rules.json");
    std::ofstream(legacy / "game.json") << R"({"name": "Era Game", "rules": "rules.json", "maps": []})";
    std::ofstream(legacy / "Era Game.rtsproj") << R"({"format": 1, "name": "Era Game", "manifest": "game.json", "custom": 7})";
    {
        Workspace ws;
        ws.engineDir = AIVERSE_SOURCE_DIR;
        CHECK(resolveProjectDir((legacy / "Era Game.rtsproj").string(), &err) == legacy.lexically_normal().string());
        CHECK(ws.openGame((legacy / "Era Game.rtsproj").string(), &err));
        CHECK(fs::path(ws.project.file).filename() == "Era Game.rtsproj");
        CHECK(ws.openGame(legacy.string(), &err) && fs::path(ws.project.file).filename() == "Era Game.rtsproj");
        bool created = true;
        CHECK(fs::path(ensureProjectFile(legacy.string(), &created)).filename() == "Era Game.rtsproj" && !created);
        CHECK(!fs::exists(legacy / "Era Game.aiverse"));
        Json r = ws.call("open_game", Json::parse("{\"game\": \"" + (legacy / "Era Game.rtsproj").generic_string() + "\"}"));
        CHECK(!r.has("error") && r.getStr("file").find("Era Game.rtsproj") != std::string::npos);
        ProjectFile n; n.name = "Era Game";
        CHECK(writeProjectFile((legacy / "Era Game.rtsproj").string(), n, &err));   // rewritten in place, unknown keys kept
        CHECK(Json::parseFile((legacy / "Era Game.rtsproj").string()).getInt("custom") == 7);
    }
    std::ofstream(legacy / "A Era Game.aiverse") << R"({"format": 1, "name": "Era Game"})";   // sorts before the .rtsproj
    std::ofstream(legacy / "Z.aiverse") << R"({"format": 1, "name": "Era Game"})";
    CHECK(fs::path(findProjectFile(legacy.string())).filename() == "A Era Game.aiverse");
    fs::remove(legacy / "A Era Game.aiverse");
    CHECK(fs::path(findProjectFile(legacy.string())).filename() == "Z.aiverse");   // any .aiverse before a .rtsproj
}

TEST(templates_have_project_files) {
    // Template packages carry no project file (a project made from one writes its own, named after
    // game.json); opening an installed template creates it once, named after game.json.
    namespace fs = std::filesystem;
    using namespace aiverse::editor;
    int n = 0;
    for (auto& e : fs::directory_iterator(fs::path(AIVERSE_TEMPLATES_DIR))) {
        if (!fs::exists(e.path() / "game.json")) continue;
        ++n;
        for (auto& f : fs::directory_iterator(e.path())) CHECK(!isLegacyProjectFilePath(f.path().string()));
        const std::string name = Json::parseFile((e.path() / "game.json").string()).getStr("name");
        CHECK(!name.empty() && !projectFileName(name).empty());
    }
    CHECK(n >= 10);
    // aiversebuild's pack rules: a project file at the root (current or legacy) is not content
    aiverse::pack::IgnoreRules rules;
    rules.add("*.aiverse");
    rules.add("*.rtsproj");
    CHECK(rules.ignored("Iron and Gold.aiverse", false) && rules.ignored("Iron and Gold.rtsproj", false) && !rules.ignored("rules.json", false));
}

TEST(project_document_icons) {
    namespace fs = std::filesystem;
    using namespace aiverse::branding;
    TempHome home("projicon");
    std::string err;
    auto files = writeEditorIcons((home.dir / "icons").string(), std::string(AIVERSE_SOURCE_DIR) + "/apps/editor/branding/icon_1024.png", &err);
    CHECK(files.size() == 5);
    aiverse::branding::Image doc;
    CHECK(loadImageFile((home.dir / "icons" / "rtsproj.png").string(), doc, &err) && doc.width == 256 && doc.height == 256);
    CHECK(doc.px(2, 2)[3] == 0 && doc.px(253, 2)[3] == 0);           // the engine tile: transparent corners
    CHECK(doc.px(128, 128)[3] == 255 && doc.px(128, 70)[3] == 255);  // opaque tile
    const std::string ico = slurp(home.dir / "icons" / "rtsproj.ico"), icns = slurp(home.dir / "icons" / "rtsproj.icns");
    CHECK(ico.size() > 1000 && ico.compare(0, 4, std::string("\0\0\1\0", 4)) == 0 && uint8_t(ico[4]) == 7);
    CHECK(icns.size() > 1000 && icns.compare(0, 4, "icns") == 0);
    CHECK(icns.find("is32") != std::string::npos && icns.find("s8mk") != std::string::npos && icns.find("icp4") == std::string::npos);
    CHECK(slurp(home.dir / "icons" / "editor.ico").compare(0, 4, std::string("\0\0\1\0", 4)) == 0);
    CHECK(writeEditorIcons((home.dir / "fallback").string(), "/no/such/logo.png", &err).size() == 5);   // built-in icon
    CHECK(projectDocumentIcon(16).width == 16 && editorAppIcon(48).width == 48);
}

#if defined(__linux__)
TEST(file_assoc_linux_registration_temp_home) {
    namespace fs = std::filesystem;
    using namespace aiverse::editor;
    TempHome home("assoc");
    unsetenv("AIVERSE_FILE_ASSOC");
    // Exec= quoting (Desktop Entry spec)
    CHECK(desktopExec("/usr/bin/aiverse_editor") == "/usr/bin/aiverse_editor %f");
    CHECK(desktopExec("/opt/AIVERSE Engine/aiverse_editor") == "\"/opt/AIVERSE Engine/aiverse_editor\" %f");
    CHECK(desktopExec("/o/a$b\\c 100%") == "\"/o/a\\\\$b\\\\\\\\c 100%%\" %f");
    CHECK(xdgDataHome() == (home.dir / ".local" / "share").string() && xdgConfigHome() == (home.dir / ".config").string());

    const std::string exe = "/opt/AIVERSE Engine/aiverse_editor";
    AssocStatus st = fileAssociationStatus(exe);
    CHECK(st.supported && !st.registered && !st.otherDefault);
    std::string msg;
    CHECK(registerFileAssociation(exe, &msg));
    const fs::path data = home.dir / ".local" / "share";
    const std::string desk = slurp(data / "applications" / "aiverse-editor.desktop");
    CHECK(desk.find("Exec=\"/opt/AIVERSE Engine/aiverse_editor\" %f\n") != std::string::npos);
    CHECK(desk.find("MimeType=application/x-aiverse-project;\n") != std::string::npos && desk.find("Icon=aiverse-editor\n") != std::string::npos);
    const std::string xml = slurp(data / "mime" / "packages" / "aiverse-project.xml");
    CHECK(xml.find("type=\"application/x-aiverse-project\"") != std::string::npos && xml.find("<glob pattern=\"*.aiverse\"") != std::string::npos &&
          xml.find("<glob pattern=\"*.rtsproj\"") != std::string::npos);
    CHECK(fs::exists(data / "icons/hicolor/48x48/mimetypes/application-x-aiverse-project.png"));
    CHECK(fs::exists(data / "icons/hicolor/256x256/apps/aiverse-editor.png"));
    CHECK(slurp(home.dir / ".config" / "mimeapps.list").find("application/x-aiverse-project=aiverse-editor.desktop") != std::string::npos);
    st = fileAssociationStatus(exe);
    CHECK(st.registered);
    const bool mimeDb = std::system("command -v update-mime-database >/dev/null 2>&1") == 0;
    if (mimeDb) CHECK(slurp(data / "mime" / "globs2").find("application/x-aiverse-project:*.aiverse") != std::string::npos &&
                      slurp(data / "mime" / "globs2").find("application/x-aiverse-project:*.rtsproj") != std::string::npos);
    {   // an install from before .aiverse (its mime package only knew *.rtsproj) is re-registered
        const fs::path xmlFile = data / "mime" / "packages" / "aiverse-project.xml";
        std::string oldXml = xml;
        oldXml.erase(oldXml.find("    <glob pattern=\"*.aiverse\""), std::string("    <glob pattern=\"*.aiverse\" weight=\"80\"/>\n").size());
        std::ofstream(xmlFile, std::ios::binary) << oldXml;
        CHECK(!fileAssociationStatus(exe).registered);
        CHECK(registerFileAssociation(exe, &msg) && fileAssociationStatus(exe).registered);
        CHECK(slurp(xmlFile).find("<glob pattern=\"*.aiverse\"") != std::string::npos);
    }
    if (std::system("command -v xdg-mime >/dev/null 2>&1") == 0) {
        const std::string q = "xdg-mime query default application/x-aiverse-project > '" + (home.dir / "q.txt").string() + "' 2>/dev/null";
        CHECK(std::system(q.c_str()) == 0 && slurp(home.dir / "q.txt").find("aiverse-editor.desktop") != std::string::npos);
    }
    std::printf("  registered under a temp HOME (update-mime-database: %s): %s\n", mimeDb ? "yes" : "no", msg.c_str());

    // another editor build: not ours any more -> startup re-registers it
    CHECK(!fileAssociationStatus("/other/aiverse_editor").registered);
    CHECK(!ensureFileAssociation("/other/aiverse_editor").empty());
    CHECK(fileAssociationStatus("/other/aiverse_editor").registered && !fileAssociationStatus(exe).registered);
    CHECK(ensureFileAssociation("/other/aiverse_editor").empty());   // nothing to do
    // the user picked another program: reported, never overridden at startup
    {
        std::string list = slurp(home.dir / ".config" / "mimeapps.list");
        const std::string a = "application/x-aiverse-project=aiverse-editor.desktop";
        list.replace(list.find(a), a.size(), "application/x-aiverse-project=org.gnome.TextEditor.desktop");
        std::ofstream(home.dir / ".config" / "mimeapps.list") << list;
    }
    st = fileAssociationStatus("/other/aiverse_editor");
    CHECK(!st.registered && st.otherDefault && st.detail.find("org.gnome.TextEditor") != std::string::npos);
    CHECK(ensureFileAssociation("/other/aiverse_editor").empty());
    // the menu item does it on request
    CHECK(registerFileAssociation("/other/aiverse_editor", &msg) && fileAssociationStatus("/other/aiverse_editor").registered);
    // automated runs never touch the user's desktop
    setenv("AIVERSE_FILE_ASSOC", "off", 1);
    CHECK(ensureFileAssociation("/third/aiverse_editor").empty() && !fileAssociationStatus("/third/aiverse_editor").registered);
    unsetenv("AIVERSE_FILE_ASSOC");
}
#endif
#endif
#include "tests_fields.inc"   // grid fields (G5)
#include "tests_raid.inc"     // extraction raids (agent-extraction)
#include "tests_env.inc"      // map environment, gameplay hooks of native modules

// ------------------------------------------------------------------ planet detail grids (agent-terrain)

TEST(planet_detail_grid_seams_and_height) {
    using namespace aiverse::render;
    aiverse::game::PlanetBody b;
    b.id = "m"; b.kind = aiverse::game::PlanetBody::Kind::Moon; b.radius = 12; b.faceSize = 8;
    const int N = 8, S = (N + 1) * (N + 1);
    aiverse::spatial::CubeSphere cs(N);
    b.corners.assign(size_t(6 * S), 0);
    for (int f = 0; f < 6; ++f)   // smooth relief as a function of the direction: seam duplicates equal
        for (int j = 0; j <= N; ++j)
            for (int i = 0; i <= N; ++i) {
                const auto d = cs.cornerDir(f, i, j);
                b.corners[size_t(cs.cornerId(f, i, j))] = int16_t(std::lround(16.0 * 2.0 * std::sin(3.0 * d.x.toDouble()) * std::cos(2.0 * d.z.toDouble())));
            }
    b.flags.assign(size_t(6 * N * N), aiverse::game::kCellGround);
    aiverse::game::PlanetSurface s;
    s.init(b);
    CHECK(s.detailScale() == 0 && s.gridSize() == N);
    const float3 probe = normalize(float3{0.3f, 0.8f, -0.4f});
    CHECK(s.heightAt(probe) == s.coarseHeightAt(probe));   // no detail: the corner surface, unchanged
    aiverse::game::PlanetDetailParams p;
    p.k = 4; p.roughness = 0.08f; p.craters = 0.6f; p.seed = 7;
    s.initDetail(b, p);
    const int M = N * 4;
    CHECK(s.detailScale() == 4 && s.gridSize() == M);
    // seam samples: one direction (bit-identical) and one height on every face that has them
    aiverse::spatial::CubeSphere ds(M);
    bool same = true;
    for (int f = 0; f < 6; ++f)
        for (int j = 0; j <= M; ++j)
            for (int i = 0; i <= M; ++i) {
                if (i != 0 && j != 0 && i != M && j != M) continue;
                int dup[3];
                const int c = ds.cornerDuplicates(f, i, j, dup);
                for (int k = 1; k < c; ++k) {
                    const int g = dup[k] / ((M + 1) * (M + 1)), jj = (dup[k] % ((M + 1) * (M + 1))) / (M + 1), ii = dup[k] % (M + 1);
                    const float3 a = s.gridDir(f, i, j), e = s.gridDir(g, ii, jj);
                    if (a.x != e.x || a.y != e.y || a.z != e.z || s.gridHeight(f, i, j) != s.gridHeight(g, ii, jj)) same = false;
                }
            }
    CHECK(same);
    // heightAt follows the drawn grid; it differs from the corner surface by the synthesised relief only
    float maxDev = 0, maxGrid = 0;
    for (int j = 1; j < M; j += 3)
        for (int i = 1; i < M; i += 5) {
            maxGrid = std::max(maxGrid, std::fabs(s.heightAt(s.gridDir(2, i, j)) - s.gridHeight(2, i, j)));
            maxDev = std::max(maxDev, std::fabs(s.gridHeight(2, i, j) - s.coarseHeightAt(s.gridDir(2, i, j))));
        }
    CHECK(maxGrid < 2e-3f);
    CHECK(maxDev > 0.01f && maxDev < 2.5f);   // relief + craters, but no runaway overshoot
    // the ray hits the detail surface
    float3 hit;
    const float3 dd = s.gridDir(1, 7, 9);
    CHECK(s.raycast(dd * 100.0f, dd * -1.0f, hit) && length(hit - s.gridPos(1, 7, 9)) < 0.05f);
    // explicit detail: decode + resample to another k; seams stay equal
    std::vector<int16_t> ex(size_t(6) * size_t(M + 1) * size_t(M + 1));
    for (int f = 0; f < 6; ++f)
        for (int j = 0; j <= M; ++j)
            for (int i = 0; i <= M; ++i) ex[size_t(s.gridIndex(f, i, j))] = int16_t(std::lround(s.gridHeight(f, i, j) * aiverse::game::kPlanetDetailUnit));
    std::vector<int16_t> back;
    CHECK(aiverse::game::decodePlanetDetail(aiverse::game::encodePlanetDetail(ex), N, 4, back, nullptr) && back == ex);
    CHECK(!aiverse::game::decodePlanetDetail("xx", N, 4, back, nullptr));
    b.detail = ex; b.detailK = 4;
    aiverse::game::PlanetSurface e2;
    e2.init(b);
    aiverse::game::PlanetDetailParams p2; p2.k = 2;
    e2.initDetail(b, p2);
    CHECK(e2.gridSize() == 2 * N && std::fabs(e2.gridHeight(3, 6, 10) - s.gridHeight(3, 12, 20)) < 0.01f);
    // map keys
    Json map = Json::parse(R"({"world": {"bodies": [{"id": "p", "kind": "planet", "radius": 20, "faceSize": 4,
        "terrain": {"style": "smooth", "detailLook": {"scale": 2, "roughness": 0.1, "craters": 0.3}, "detail": {"scale": 2, "file": "maps/x.r16"}}}]}})");
    aiverse::game::PlanetWorld w = aiverse::game::loadPlanetWorld(map);
    CHECK(w.bodies[0].style == 1 && w.bodies[0].detailScale == 2 && std::fabs(w.bodies[0].craters - 0.3f) < 1e-6f && w.bodies[0].detailK == 2 && w.bodies[0].detail.empty());
    std::vector<std::string> warn;
    aiverse::game::loadPlanetDetailFiles(w, map, [](const std::string& f, std::string& out) { out.assign(size_t(6 * 9 * 9 * 2), '\0'); return f == "maps/x.r16"; }, &warn);
    CHECK(w.bodies[0].detail.size() == size_t(6 * 9 * 9) && warn.empty());
}

#ifdef AIVERSE_TESTS_EDITOR_CORE
#include "apps/editor/core/Workspace.h"
TEST(editor_player_set_ai_slot) {   // MCP player_set {ai}: validated like the loader, kept in the map, {} clears
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("aiverse_ai_slot_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root);
    fs::copy(kSkirmish, root / "skirmish", fs::copy_options::recursive);
    editor::Workspace ws;
    ws.engineDir = AIVERSE_SOURCE_DIR;
    std::string err;
    CHECK(ws.openGame((root / "skirmish").string(), &err));
    CHECK(!ws.call("map_open", Json::parse(R"({"file": "maps/valley.json"})")).has("error"));
    CHECK(!ws.call("player_set", Json::parse(R"({"player": 2, "ai": {"preset": "rush", "towers": 0}})")).has("error"));
    CHECK(ws.map.toJson()["players"][1]["ai"].getStr("preset") == "rush");
    CHECK(ws.call("player_set", Json::parse(R"({"player": 2, "ai": {"preset": "turtle"}})")).has("error"));
    CHECK(ws.map.toJson()["players"][1]["ai"].getStr("preset") == "rush");
    CHECK(!ws.call("map_validate", Json::object()).has("error"));
    CHECK(!ws.call("player_set", Json::parse(R"({"player": 2, "ai": {}})")).has("error"));
    CHECK(!ws.map.toJson()["players"][1].has("ai"));
    fs::remove_all(root);
}
#endif

#ifdef AIVERSE_TESTS_EDITOR_CORE
#include "apps/editor/core/PlanetOps.h"
TEST(planet_detail_editor_sculpt_seams_save) {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("aiverse_pdetail_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root);
    fs::copy(kPlanets, root / "planets", fs::copy_options::recursive);
    editor::Workspace ws;
    ws.engineDir = AIVERSE_SOURCE_DIR;
    std::string err;
    CHECK(ws.openGame((root / "planets").string(), &err));
    auto ok = [](const Json& r) { if (r.has("error")) std::printf("  (op error) %s\n", r.getStr("error").c_str()); return !r.has("error"); };
    CHECK(ok(ws.call("map_open", Json::parse(R"({"file": "maps/two_worlds.json"})"))));
    CHECK(ok(ws.call("terrain_detail", Json::parse(R"({"body": "luna", "action": "create", "scale": 4})"))));
    editor::DocBody* b = editor::planetBody(ws.map, "luna");
    CHECK(b && b->detailScale == 4);
    // a dab right on the seam of face 0 (x = 0): both faces change, duplicates equal, corners follow
    Json r = ws.call("terrain_sculpt", Json::parse(R"({"body": "luna", "op": "raise", "face": 0, "x": 0.0, "y": 6, "radius": 1.5, "strength": 1})"));
    CHECK(ok(r) && r["samples"].integer() > 50);
    const int N = b->faceSize, M = N * 4;
    aiverse::spatial::CubeSphere cs(M);
    int bad = 0, faces = 0;
    bool touched[6] = {};
    const std::vector<int16_t> fresh = b->detail;
    for (int f = 0; f < 6; ++f)
        for (int j = 0; j <= M; ++j)
            for (int i = 0; i <= M; ++i) {
                if (i != 0 && j != 0 && i != M && j != M) continue;
                int dup[3];
                const int c = cs.cornerDuplicates(f, i, j, dup);
                for (int k = 1; k < c; ++k) if (b->detail[size_t(dup[k])] != b->detail[size_t(dup[0])]) ++bad;
            }
    for (int f = 0; f < 6; ++f) for (int j = 0; j <= M; ++j) for (int i = 0; i <= M; ++i) if (b->detail[b->detailIndex(f, i, j)] > 200) touched[f] = true;
    for (bool t : touched) faces += t;
    CHECK(bad == 0 && faces >= 2);
    CHECK(b->corners[b->cornerIndex(0, 0, 6)] == int16_t(std::lround(b->detail[b->detailIndex(0, 0, 24)] * 16.0 / 256.0)));
    // corner sculpt carries the detail along
    const int16_t before = b->detail[b->detailIndex(2, 20, 20)];
    CHECK(ok(ws.call("terrain_sculpt", Json::parse(R"({"body": "luna", "op": "raise", "face": 2, "x": 5, "y": 5, "radius": 2, "strength": 1, "detail": false})"))));
    CHECK(b->detail[b->detailIndex(2, 20, 20)] > before);
    // save + reload: the detail file round-trips
    const std::vector<int16_t> saved = b->detail;
    CHECK(ok(ws.call("map_save", Json::parse("{}"))));
    CHECK(fs::exists(root / "planets/maps/two_worlds.luna.detail.r16"));
    editor::MapDoc doc;
    CHECK(doc.load((root / "planets/maps/two_worlds.json").string(), &err));
    CHECK(doc.data.bodies[2].detailScale == 4 && doc.data.bodies[2].detail == saved);
    Json info = ws.call("terrain_detail", Json::parse(R"({"body": "luna", "action": "info"})"));
    CHECK(info["scale"].integer() == 4);
    CHECK(!ok(ws.call("terrain_sculpt", Json::parse(R"({"body": "luna", "op": "erode", "face": 0, "x": 3, "y": 3, "detail": true})"))));
    (void)fresh;
    fs::remove_all(root);
}
#endif

#ifdef AIVERSE_TESTS_EDITOR_CORE
// A map whose players have no objects: an error for plain rules, only a warning when simulation scripts build the match.
TEST(mapdoc_validate_scripted_players_without_start) {
    editor::MapDoc doc;
    std::string err;
    CHECK(doc.loadJson(Json::parse(R"({"name": "t", "size": [8, 8], "players": [{"team": 1}, {"team": 2}], "entities": []})"), &err));
    Json rulesJson = Json::parseFile(kSkirmish + "/rules.json");
    const game::Rules rules = game::loadRules(rulesJson);
    auto startIssue = [&](const Json& rj, bool* error) {
        bool found = false;
        for (auto& i : doc.validate(rules, rj))
            if (i.text.find("стартовых объектов") != std::string::npos) { found = true; *error = i.error; }
        return found;
    };
    bool error = true;
    CHECK(startIssue(rulesJson, &error) && !error);   // a warning: the map can still be launched
    Json scripts = Json::array();
    scripts.push(Json::string("scripts/game.lua"));
    rulesJson.set("scripts", scripts);
    CHECK(startIssue(rulesJson, &error) && !error);
}

// One real player: rejected for a plain duel map, accepted when the map plays against it (raid, creeps owner 255,
// a monsters / waves side, scripts); the message comes from the editor string table (key editor.map.need_players).
TEST(mapdoc_validate_single_player_maps) {
    Json rulesJson = Json::parseFile(kSkirmish + "/rules.json");
    const game::Rules rules = game::loadRules(rulesJson);
    const std::string unit = rules.types[0].id;
    auto needPlayers = [&](const std::string& mapText, const Json& rj, std::string* text = nullptr) {
        editor::MapDoc doc;
        std::string err;
        CHECK(doc.loadJson(Json::parse(mapText), &err));
        for (auto& i : doc.validate(rules, rj))
            if (i.key == "editor.map.need_players") { if (text) *text = i.text; return true; }
        return false;
    };
    const std::string solo = R"({"name": "t", "size": [16, 16], "players": [{"team": 1, "start": [4, 4]}], "entities": []})";
    std::string text;
    editor::setEditorLanguage(std::string(AIVERSE_SOURCE_DIR) + "/engine/assets/lang", "en");
    CHECK(needPlayers(solo, rulesJson, &text));
    CHECK(text.find("At least 2 players") == 0);
    editor::setEditorLanguage(std::string(AIVERSE_SOURCE_DIR) + "/engine/assets/lang", "ru");
    CHECK(needPlayers(solo, rulesJson, &text) && text.find("Нужно минимум 2") == 0);
    // creeps (owner 255, also -1) play against the hero
    CHECK(!needPlayers(R"({"name": "t", "size": [16, 16], "players": [{"team": 1, "start": [4, 4]}], "entities": [{"type": ")" + unit +
                       R"(", "pos": [10, 10], "owner": 255}]})", rulesJson));
    editor::MapDoc creeps;
    std::string err;
    CHECK(creeps.loadJson(Json::parse(R"({"name": "t", "size": [16, 16], "players": [{"team": 1, "start": [4, 4]}], "entities": [{"type": ")" + unit +
                                      R"(", "pos": [10, 10], "owner": 255}]})"), &err));
    for (auto& i : creeps.validate(rules, rulesJson)) CHECK(i.text.find("владелец") == std::string::npos);   // 255 is a valid owner
    // a raid (map or rules block), a monsters side, scripts
    CHECK(!needPlayers(R"({"name": "t", "size": [16, 16], "players": [{"team": 1, "start": [4, 4]}], "entities": [], "raid": {"duration": 60}})", rulesJson));
    Json rj = rulesJson;
    Json scripts = Json::array();
    scripts.push(Json::string("scripts/game.lua"));
    rj.set("scripts", scripts);
    CHECK(!needPlayers(solo, rj));
    // two players stay fine, an empty player list does not
    CHECK(!needPlayers(R"({"name": "t", "size": [16, 16], "players": [{"team": 1}, {"team": 2}], "entities": []})", rulesJson));
    CHECK(needPlayers(R"({"name": "t", "size": [16, 16], "players": [], "entities": []})", rj));
    editor::setEditorLanguage(std::string(AIVERSE_SOURCE_DIR) + "/engine/assets/lang");
    // scenery that never moves (move speed 0) may stand on blocked cells, as the loader places it; a mover may not
    Json pr = rulesJson;
    pr.member("types").set("rock_prop", Json::parse(R"({"health": {"max": 1}, "invulnerable": true, "move": {"speed": 0, "radius": 0.1}})"));
    const game::Rules prules = game::loadRules(pr);
    auto blockedIssue = [&](const std::string& type) {
        editor::MapDoc doc;
        std::string e2;
        CHECK(doc.loadJson(Json::parse(R"({"name": "t", "size": [8, 8], "players": [{"team": 1}, {"team": 2}],
            "terrain": {"rows": ["........", "........", "...##...", "...##...", "........", "........", "........", "........"]},
            "entities": [{"type": ")" + type + R"(", "pos": [3.5, 2.5], "owner": 0}]})"), &e2));
        for (auto& i : doc.validate(prules, pr)) if (i.entity == 0 && i.error) return true;
        return false;
    };
    CHECK(!blockedIssue("rock_prop") && blockedIssue(unit));
}
#endif

// ---------------------------------------------------------------- game.json "window" (desktop window settings)
#include "engine/platform/WindowSettings.h"
TEST(window_settings_from_game_json) {
    using platform::AppConfig;
    AppConfig c;
    platform::applyWindowSettings(c, Json::parse(R"({"mode": "fixed", "width": 1024, "height": 768})"), "windows");
    CHECK(c.windowMode == AppConfig::WindowMode::Windowed && !c.resizable && c.width == 1024 && c.height == 768);
    AppConfig f;
    platform::applyWindowSettings(f, Json::parse(R"({"mode": "fullscreen", "allowFullscreen": false, "macos": {"mode": "maximized"}})"), "linux");
    CHECK(f.windowMode == AppConfig::WindowMode::Fullscreen && !f.allowFullscreen);
    AppConfig m;
    platform::applyWindowSettings(m, Json::parse(R"({"mode": "fullscreen", "macos": {"mode": "maximized", "minWidth": 800, "minHeight": 600}})"), "macos");
    CHECK(m.windowMode == AppConfig::WindowMode::Maximized && m.resizable && m.minWidth == 800 && m.minHeight == 600);
    AppConfig k;   // --size: the size from the command line wins, the rest still applies
    k.width = 540; k.height = 960;
    platform::applyWindowSettings(k, Json::parse(R"({"width": 1920, "height": 1080, "keepAspect": true, "minWidth": 4000})"), "linux", true);
    CHECK(k.width == 540 && k.height == 960 && k.keepAspect && k.minWidth == 540);
    AppConfig none;   // no block: defaults untouched
    platform::applyWindowSettings(none, Json(), "linux");
    CHECK(none.windowMode == AppConfig::WindowMode::Windowed && none.resizable && none.allowFullscreen && none.width == 1280);
    CHECK(platform::windowSettingsProblems(Json::parse(R"({"mode": "fixed", "width": 1280, "height": 720})")).empty());
    CHECK(platform::windowSettingsProblems(Json::parse(R"({"mode": "huge", "width": -5, "minHeight": 900, "height": 720, "windows": 3})")).size() == 4);
}

// ---------------------------------------------------------------- window presence: agent / test runs without focus
#include "engine/platform/WindowPresence.h"
TEST(window_presence_no_focus_and_background) {
    using platform::WindowPresence;
    CHECK(platform::windowPresenceFrom(nullptr, nullptr) == WindowPresence::Foreground);
    CHECK(platform::windowPresenceFrom("", "0") == WindowPresence::Foreground);
    CHECK(platform::windowPresenceFrom("0", "1") == WindowPresence::NoFocus);
    CHECK(platform::windowPresenceFrom(nullptr, "yes") == WindowPresence::NoFocus);
    CHECK(platform::windowPresenceFrom("1", "1") == WindowPresence::Background);   // background wins
    CHECK(platform::windowPresenceFrom("1", nullptr) == WindowPresence::Background);
    CHECK(platform::windowTakesFocus(WindowPresence::Foreground));
    CHECK(!platform::windowTakesFocus(WindowPresence::NoFocus) && !platform::windowTakesFocus(WindowPresence::Background));
    CHECK(platform::windowPresenceArgument("--no-focus") == WindowPresence::NoFocus);
    CHECK(platform::windowPresenceArgument("--background") == WindowPresence::Background);
    CHECK(platform::windowPresenceArgument("--project") == WindowPresence::Foreground);
    CHECK(platform::windowPresenceArgument(nullptr) == WindowPresence::Foreground);
    CHECK(std::string(platform::windowPresenceEnvName(WindowPresence::NoFocus)) == "AIVERSE_NO_FOCUS");
    CHECK(std::string(platform::windowPresenceEnvName(WindowPresence::Background)) == "AIVERSE_BACKGROUND");
    CHECK(platform::windowPresenceEnvName(WindowPresence::Foreground) == nullptr);
    // agent / CI shells default to no focus; an explicit "0" still asks for the foreground window
    CHECK(platform::windowPresenceFrom(nullptr, nullptr, true) == WindowPresence::NoFocus);
    CHECK(platform::windowPresenceFrom(nullptr, "0", true) == WindowPresence::Foreground);
    CHECK(platform::windowPresenceFrom("1", "0", true) == WindowPresence::Background);
    CHECK(platform::windowPresenceFrom(nullptr, "", false) == WindowPresence::Foreground);
    auto envOf = [](std::initializer_list<std::pair<const char*, const char*>> vars) {
        return [vars](const char* name) -> const char* {
            for (const auto& [k, v] : vars) if (std::string(k) == name) return v;
            return nullptr;
        };
    };
    CHECK(platform::agentRunFrom(envOf({{"CLAUDECODE", "1"}})));
    CHECK(platform::agentRunFrom(envOf({{"CI", "true"}})));
    CHECK(!platform::agentRunFrom(envOf({{"CI", "false"}})));
    CHECK(!platform::agentRunFrom(envOf({{"CI", "0"}, {"HOME", "x"}})));
    CHECK(!platform::agentRunFrom(envOf({})));
}

// ------------------------------------------------------------------ game wizard ("Сделать игру", docs/game-wizard.md)
TEST(script_command_card_false_hides_the_button) {
    game::Rules rules = game::loadRules(Json::parseFile(kSkirmish + "/rules.json"));
    const Json j = Json::parse(R"({"commands": {"a": {"label": "A"}, "b": {"label": "B", "card": false}}})");
    std::vector<std::string> errors;
    auto cs = game::parseScriptCommands(j, rules, &errors);
    CHECK(errors.empty() && cs.size() == 2);
    CHECK(cs[0].id == "a" && cs[0].card);
    CHECK(cs[1].id == "b" && !cs[1].card);
}

#ifdef AIVERSE_TESTS_EDITOR_CORE
#include "apps/editor/core/GameWizard.h"
#include "tools/branding/BrandImage.h"
TEST(game_wizard_plan_picks_a_template_by_the_idea) {
    using namespace aiverse::editor;
    WizardSpec s;
    s.title = "T";
    auto pick = [&](const std::string& idea) { s.idea = idea; return planGame(AIVERSE_SOURCE_DIR, s).getStr("template"); };
    const std::string shroom = pick("Грибы захватывают деревни, отправка процента войск");
    CHECK(shroom == "mushrooms" || shroom == "shroomwars" || shroom == "sporelanes" || shroom == "spellbunkers");
    CHECK(pick("StarCraft: три расы в космосе") == "starfall");
    CHECK(pick("Zombie hordes attack the colony, survive the waves") == "lastcolony");
    CHECK(pick("") == pick(""));                                   // the same answers make the same game
    // an idea with no template word still gets a safe template, but is not reported as missing
    s.idea = "zzqx vvbk";
    Json unmatched = planGame(AIVERSE_SOURCE_DIR, s);
    const std::string safe = unmatched.getStr("template");
    CHECK(safe == "skirmish" || safe == "mushrooms" || safe == "ironfront" || safe == "starfall");
    CHECK(unmatched.getStr("reason") == "в идее нет слов ни одного шаблона: мастер выбрал сам");
    CHECK(unmatched.getStr("fit") == "none" && unmatched.getStr("warning").find("каркас") != std::string::npos);   // #443
    s.idea = "Zombie hordes attack the colony, survive the waves";
    CHECK(planGame(AIVERSE_SOURCE_DIR, s).getStr("warning").empty());
    s.idea = "  ";
    CHECK(planGame(AIVERSE_SOURCE_DIR, s).getStr("reason") == "идея не задана: мастер выбрал сам");
    s.idea.clear();
    s.orientation = "portrait";
    const std::string portrait = planGame(AIVERSE_SOURCE_DIR, s).getStr("template");
    CHECK(portrait == "borderrush" || portrait == "laneclash");
    s.genre = "laneclash";
    Json p = planGame(AIVERSE_SOURCE_DIR, s);
    CHECK(p.getStr("template") == "laneclash" && p.getStr("tutorialArchetype") == "autobuild");
    CHECK(p.getStr("fit") == "chosen" && p.getStr("warning").empty());
    s.genre = "mushrooms";
    CHECK(planGame(AIVERSE_SOURCE_DIR, s).getStr("tutorialArchetype") == "garrison");
    s.genre = "nope";
    bool threw = false;
    try { planGame(AIVERSE_SOURCE_DIR, s); } catch (const std::exception&) { threw = true; }
    CHECK(threw);
    // the spec survives JSON (the .rtsproj keeps it)
    s.genre = "skirmish"; s.levels = 5; s.features = {"economy", "base"}; s.ads = true;
    WizardSpec back = WizardSpec::fromJson(s.toJson());
    CHECK(back.genre == "skirmish" && back.levels == 5 && back.features.size() == 2 && back.ads && back.orientation == "portrait");
    CHECK(WizardSpec::fromJson(Json::parse(R"({"levels": 999})")).levels == 40);
    Json cat = wizardCatalog(AIVERSE_SOURCE_DIR);
    CHECK(cat["templates"].size() >= 10 && cat["features"].size() > 5 && cat["defaults"].getStr("tutorial") == "both");
}

TEST(game_wizard_makes_a_playable_project) {
    namespace fs = std::filesystem;
    using namespace aiverse::editor;
    TempHome home("wizard");
    // the user's content: key art, an icon, a GDD
    const fs::path art = home.dir / "art";
    fs::create_directories(art);
    branding::Image key = branding::makeImage(320, 180, {0.1f, 0.2f, 0.6f, 1});
    branding::fillRect(key, 120, 50, 80, 80, {0.95f, 0.6f, 0.1f, 1});
    CHECK(branding::writePng((art / "key_art.png").string(), key));
    CHECK(branding::writePng((art / "logo_icon.png").string(), branding::makeImage(300, 300, {0.9f, 0.7f, 0.1f, 1})));
    { std::ofstream f(art / "gdd.md"); f << "Рыцари строят замок и добывают золото.\n"; }
    Workspace ws;
    ws.engineDir = AIVERSE_SOURCE_DIR;
    WizardSpec s;
    s.title = "Wizard Test";
    s.location = (home.dir / "Projects").string();
    s.artDir = art.string();
    s.genre = "skirmish";
    s.levels = 2;
    s.ads = true;
    s.purchases = true;
    s.idea = "X";                                                  // bytes 300 and 400 fall inside two-byte letters
    for (int i = 0; i < 250; ++i) s.idea += "я";
    GameMaker maker(ws, s);
    int steps = 0;
    while (maker.step()) ++steps;
    const Json& r = maker.report();
    CHECK(r.getBool("ok"));
    CHECK(steps > 10 && maker.done() && !maker.failed());
    const fs::path dir = maker.projectDir();
    CHECK(fs::equivalent(fs::path(ws.project.dir), dir));          // opened in the workspace (macOS: /var = /private/var)
    // the project file remembers the answers
    Json pf = Json::parseFile(maker.projectFile());
    CHECK(pf["wizard"]["spec"].getStr("title") == "Wizard Test" && pf["wizard"].getStr("template") == "skirmish");
    // maps: the levels first (the editor opens the first map), then the tutorial, then the template's own
    Json m = Json::parseFile((dir / "game.json").string());
    CHECK(m["maps"].size() == 3 + Json::parse(readSource("templates/skirmish/game.json"))["maps"].size() && m["maps"][0].getStr("file") == "maps/wiz_level_1.json" && m["maps"][2].getStr("file") == "maps/wiz_tutorial.json");
    CHECK(m.getStr("name") == "Wizard Test" && m["store"]["products"].size() == 3 && m["ads"].isObject() && m["plugins"].has("mock-ads"));
    CHECK(m["icons"].getStr("default") == "branding/wiz_icon.png" && m["splash"].getStr("image") == "content/art/key_art.png");
    // the idea is cut by whole UTF-8 characters, never inside one
    CHECK(m.getStr("description") == s.idea.substr(0, 299));
    CHECK(slurp(dir / "WIZARD.md").find("Идея игры: " + s.idea.substr(0, 399) + ". ") != std::string::npos);
    Json lv = Json::parseFile((dir / "maps/wiz_level_1.json").string());
    CHECK(lv["generate"].getStr("preset") == "classic" && lv["generate"].getStr("template") == "maps/valley.json");
    // the tutorial: steps from the rules, its scripts, hidden panel commands
    const std::string steps_ = slurp(dir / "scripts/wizard/tutorial_steps.lua");
    CHECK(steps_.find("id = \"gather\"") != std::string::npos && steps_.find("param = \"barracks\"") != std::string::npos);
    Json tm = Json::parseFile((dir / "maps/wiz_tutorial.json").string());
    CHECK(tm["scripts"][0].str() == "scripts/wizard/tutorial.lua" && tm["viewScripts"][0].str() == "scripts/view/wizard/tutorial_view.lua");
    Json rules = Json::parseFile((dir / "rules.json").string());
    CHECK(!rules["commands"]["wiz_tut_next"].getBool("card", true));
    bool hints = false, bonus = false;
    for (auto& v : rules["viewScripts"].items()) hints |= v.str() == "scripts/view/wizard/hints.lua";
    for (auto& v : rules["scripts"].items()) bonus |= v.str() == "scripts/wizard/meta_bonus.lua";
    CHECK(hints && bonus);
    // meta
    Json w = Json::parseFile((dir / "ui/wizard.json").string());
    CHECK(w["tutorial"].getInt("map") == 3 && w["levels"].size() == 2 && w["levels"][0].getInt("map") == 1 && w["upgrades"].size() >= 3);
    CHECK(w["ads"].getBool("rewardedDouble") && w["daily"]["rewards"].size() == 7);
    Json sj = Json::parseFile((dir / "ui/screens.json").string());
    CHECK(sj.getStr("start") == "home" && sj.getStr("afterMatch") == "result");
    for (const char* f : {"ui/screens/home.rml", "ui/screens/levels.rml", "ui/screens/upgrades.rml", "ui/screens/result.rml", "ui/wizard_meta.lua",
                          "ui/hud/wiz_tutorial.rml", "ui/hud/wiz_hint.rml", "ui/main.lua", "WIZARD.md", "content/art/key_art.png", "docs/gdd.md"})
        CHECK(fs::exists(dir / f));
    Json ru = Json::parseFile((dir / "lang/ru.json").string());
    CHECK(ru.getStr("game.name") == "Wizard Test" && ru.has("wiz.tut.gather") && ru.has("wiz.hint.camera") && ru.has("wiz.levels"));
    // the check played the tutorial by itself through the same gate as a player and won it; no script errors
    const Json& checks = r["plan"]["checks"];
    CHECK(checks.size() >= 3);
    bool tutorialWon = false;
    for (auto& c : checks.items()) tutorialWon |= c.getStr("map") == "maps/wiz_tutorial.json" && c.getInt("winner") == 1;
    CHECK(tutorialWon);
    CHECK(!rules["commands"]["wiz_tut_off"].getBool("card", true));
    for (auto& c : checks.items()) CHECK(c.getBool("ok") && !c.has("scriptErrors"));
    CHECK(r["warnings"].size() == 1);                              // only: the ad units are Yandex demo ones
}
#endif

// ---- dungeon walls (territory.fortify) and rock-bound fliers (movement.airOverRock)
TEST(mech_dungeon_fortified_walls) {
    std::string rules = kDungeonRules;
    const std::string terr = R"("territory": {"startRadius": 2, "buildOnlyOwned": true})";
    rules.replace(rules.find(terr), terr.size(), R"("territory": {"startRadius": 2, "buildOnlyOwned": true, "fortify": {"time": 0.5}})");
    auto sim = makeSimJson(rules, dungeonMap(R"(,{"type":"imp","owner":1,"pos":[7,6]},{"type":"imp","owner":2,"pos":[17,6]})"));
    auto& m = mod(*sim);
    auto& g = m.state(*sim).grid;
    CHECK(m.rules().territory.fortifyTime == Real::fromRatio(1, 2));
    CHECK(m.rules().diggables[0].fortifiable && !m.rules().diggables[1].fortifiable);   // plain rock yes, the vein no
    run(*sim, 80);   // A's imp claims its pocket up to the rock and then reinforces the rock face
    const size_t wall = size_t(g.index(10, 4));
    { int walls = 0; for (auto wv : g.wall) walls += wv == 1; std::printf("    walls of A: %d, floor (9,4) owner %d, wall (10,4) %d\n", walls, g.territory[size_t(g.index(9, 4))], g.wall[wall]); }
    CHECK(g.territory[size_t(g.index(9, 4))] == 1 && g.wall[wall] == 1 && g.dig[wall] != 0);
    CHECK(g.wall[size_t(g.index(10, 6))] == 0);                        // the gold vein is never reinforced
    CHECK(g.wall[size_t(g.index(13, 4))] == 2);                        // B does the same from its side
    // B marks A's wall: the mark is refused; A can still dig its own wall
    sim->submit(rectCmd(2, game::kCmdDig, 10, 4, 1, 1, 0));
    sim->submit(rectCmd(1, game::kCmdDig, 10, 4, 1, 1, 0));
    run(*sim, 0.5);
    CHECK((g.digMark[wall] & 2) == 0 && (g.digMark[wall] & 1) != 0);
    run(*sim, 20);
    CHECK(g.dig[wall] == 0 && g.wall[wall] == 0);                      // dug out by its owner: no wall any more
    // walls fall back to plain rock when the keeper loses the floor behind them
    const size_t wall2 = size_t(g.index(10, 3));
    CHECK(g.wall[wall2] == 1);
    for (int y = 1; y <= 10; ++y) for (int x = 1; x <= 13; ++x) if (g.territory[size_t(g.index(x, y))] == 1) m.setTerritory(*sim, g.index(x, y), 2);
    run(*sim, 1);
    CHECK(g.wall[wall2] == 0 || g.wall[wall2] == 2);                   // reverted (B's imps may already reinforce it for B)
    // save / load keeps the layer and the match stays deterministic
    const std::string blob = sim->serialize();
    auto sim2 = makeSimJson(rules, dungeonMap(R"(,{"type":"imp","owner":1,"pos":[7,6]},{"type":"imp","owner":2,"pos":[17,6]})"));
    CHECK(sim2->deserialize(blob));
    CHECK(mod(*sim2).state(*sim2).grid.wall == g.wall && sim2->checksum() == sim->checksum());
}

TEST(mech_dungeon_fliers_follow_tunnels) {
    const std::string bat = R"(,"bat": {"move": {"speed": 4, "layer": "air"}, "health": {"max": 40}, "sight": 6})";
    std::string rules = kDungeonRules;
    rules.insert(rules.rfind("}}}") + 3, bat);   // one more type at the end of "types"
    std::string bound = rules;
    bound.insert(bound.find("\"victory\""), R"("movement": {"airOverRock": false}, )");
    const std::string ents = R"(,{"type":"bat","owner":1,"pos":[7,6]})";
    {   // default: fliers cross rock
        auto sim = makeSimJson(rules, dungeonMap(ents));
        auto& g = mod(*sim).state(*sim).grid;
        CHECK(!g.airSolid && g.passable(11, 6, game::kLayerAir));
        Entity b = findType(*sim, "bat", 1);
        Command c; c.player = 1; c.type = game::kCmdMove; c.units = {b}; c.point = g.cellCenter(16, 6);
        sim->submit(c);
        run(*sim, 6);
        CHECK((sim->world().get<Transform>(b).pos - g.cellCenter(16, 6)).xz().length() < Real::fromInt(1));
    }
    {   // rock-bound: the wall stops the bat until a tunnel is dug
        auto sim = makeSimJson(bound, dungeonMap(ents + R"(,{"type":"imp","owner":1,"pos":[7,8]})"));
        auto& g = mod(*sim).state(*sim).grid;
        CHECK(g.airSolid && !g.passable(11, 6, game::kLayerAir) && g.passable(9, 6, game::kLayerAir));
        std::vector<Vec3> path;
        CHECK(!g.findPath(g.cellCenter(7, 6), g.cellCenter(16, 6), game::kLayerAir, path));
        Entity b = findType(*sim, "bat", 1);
        Command c; c.player = 1; c.type = game::kCmdMove; c.units = {b}; c.point = g.cellCenter(16, 6);
        sim->submit(c);
        run(*sim, 6);
        const Vec3 p = sim->world().get<Transform>(b).pos;
        CHECK(p.x < Real::fromInt(10));                                  // still on its side of the rock
        sim->submit(rectCmd(1, game::kCmdDig, 10, 6, 4, 1, 0));
        run(*sim, 40);
        CHECK(g.dig[size_t(g.index(13, 6))] == 0);
        sim->submit(c);
        run(*sim, 8);
        CHECK((sim->world().get<Transform>(b).pos - g.cellCenter(16, 6)).xz().length() < Real::fromInt(1));   // through the tunnel
    }
}

TEST(view_entity_fx_pitch_roll) {
    // view.entity_fx pitch / roll (degrees): the script API stores and returns them; GameView tilts the model in its
    // faced frame (world rotation = rotateY(yaw) * rotateZ(-pitch) * rotateX(-roll) * rotateY(-yaw) on top of the
    // plain matrix): pitch 90 turns the facing straight down, the column lengths (scale) stay
    using namespace entityfxtest;
    {
        Json rules = Json::parseFile(kSkirmish + "/rules.json");
        rules.set("viewScripts", Json::parse(R"(["scripts/view/tilt.lua"])"));
        Json src = Json::object(); src.set("scripts/view/tilt.lua", Json::string(R"LUA(
local a = game.units{player = 1}[1]
view.entity_fx(a, {pitch = 30, roll = -7})
local v = view.entity_fx(a)
assert(v.pitch == 30 and v.roll == -7 and v.lift == 0)
view.entity_fx(a, {lift = 1}); assert(view.entity_fx(a).pitch == 30)
assert(not pcall(view.entity_fx, a, {pitch = 0 / 0}))
view.entity_fx(a, {pitch = 0, roll = 0, time = 1}); assert(view.entity_fx(a).pitch == 30)   -- eases from what is drawn
)LUA")); rules.set("$scriptSources", src);
        Json map = Json::parseFile(kSkirmish + "/maps/valley.json");
        Simulation sim(SimConfig{}, std::make_unique<game::GameCore>()); sim.setup(rules, map);
        game::ViewScripts vs; CHECK(vs.load(sim, rules, map, 1));
        for (auto& l : vs.log()) std::printf("  tilt log: %s\n", l.text.c_str());
        CHECK(vs.log().empty());
        vs.update(sim, .5f);
        game::EntityFxValues v; auto fx = vs.entityFx();
        CHECK(fx && fx->entries.size() == 1);
        if (fx && !fx->entries.empty()) {
            CHECK(fx->lookup(fx->entries.begin()->first, v));
            CHECK(std::fabs(v.v[game::EntityFxValues::kPitch] - 15) < 1e-4f && std::fabs(v.v[game::EntityFxValues::kRoll] + 3.5f) < 1e-4f);
        }
    }
    Json rules = Json::parseFile(kSkirmish + "/rules.json"), map = Json::parseFile(kSkirmish + "/maps/valley.json");
    Simulation sim(SimConfig{}, std::make_unique<game::GameCore>()); sim.setup(rules, map);
    const game::Rules& R = mod(sim).rules();
    RecordingDevice dev;
    render::Renderer3D r3d; CHECK(r3d.init(dev));
    game::GameView view; CHECK(view.init(dev, R, [](const std::string&, std::string&) { return false; }));
    game::GameScene scene; game::sceneFromSim(sim, scene, 1, 0);
    game::SceneObject unit;
    for (auto& o : scene.objects) if (!o.isProjectile && !R.types[o.type].structure) { unit = o; break; }
    CHECK(unit.entity.valid());
    scene.objects = {unit};
    render::Camera cam; cam.target = unit.pos; cam.distance = 12; cam.pitch = 1.0f;
    auto frame = [&](double t) {
        dev.draws.clear();
        r3d.beginScene(cam, 640, 480);
        view.draw(r3d, scene, t, nullptr, mod(sim).state(sim).grid);
        r3d.render(aiverse::gfx::PassDesc{});
        std::vector<RecordingDevice::Draw> out = dev.draws;
        return out;
    };
    frame(0);
    const auto plain = frame(0);
    CHECK(!plain.empty());
    auto fx = std::make_shared<game::EntityFxStore>();
    game::EntityFxEntry e; using V = game::EntityFxValues;
    const float pitch = 90, roll = 20;
    e.to.v[V::kPitch] = pitch; e.to.v[V::kRoll] = roll; e.from = e.to;
    fx->entries[unit.entity.packed()] = e;
    scene.entityFx = fx;
    const auto tilted = frame(0);
    CHECK(tilted.size() == plain.size());
    if (tilted.size() != plain.size() || plain.empty()) return;
    const float yaw = std::atan2(-unit.facing.z, unit.facing.x), d = 0.017453292f;
    const render::mat4 rw = render::mat4::rotateY(yaw) * render::mat4::rotateZ(-pitch * d) * render::mat4::rotateX(-roll * d) * render::mat4::rotateY(-yaw);
    // the faced forward (cos yaw, 0, -sin yaw) points down at pitch 90
    const render::float3 fwd = rw.transformPoint({std::cos(yaw), 0, -std::sin(yaw)});
    CHECK(fwd.y < -0.999f);
    float worst = 0;
    for (size_t i = 0; i < plain.size(); ++i)
        for (uint32_t k = 0; k < plain[i].instances && k < tilted[i].instances; ++k) {
            const float* a = plain[i].inst.data() + size_t(k) * 32;
            const float* b = tilted[i].inst.data() + size_t(k) * 32;
            for (int c = 0; c < 3; ++c) {
                const render::float3 col = rw.transformPoint({a[c * 4], a[c * 4 + 1], a[c * 4 + 2]});
                const float scale = std::max(1e-3f, std::sqrt(a[c * 4] * a[c * 4] + a[c * 4 + 1] * a[c * 4 + 1] + a[c * 4 + 2] * a[c * 4 + 2]));
                worst = std::max({worst, std::fabs(col.x - b[c * 4]) / scale, std::fabs(col.y - b[c * 4 + 1]) / scale, std::fabs(col.z - b[c * 4 + 2]) / scale});
            }
        }
    CHECK(worst < 1e-3f);
}

// ---------------- Editor world tree performance (world-perf): background preview, cheap reads, Lua peek ----------------
#ifdef AIVERSE_TESTS_EDITOR_CORE
TEST(world_tree_background_preview_and_reused_reads) {
    namespace fs = std::filesystem;
    const fs::path root = worldTreeCopy("skirmish");
    editor::Workspace ws;
    ws.engineDir = AIVERSE_SOURCE_DIR;
    std::string err;
    CHECK(ws.openGame((root / "skirmish").string(), &err));
    const editor::WorldConfig cfg = editor::parseWorldConfig(ws.project.manifest);
    editor::WorldPreview sync;
    CHECK(worldTreePreview(ws, sync, cfg));
    // the background build (inputs made on the worker from copies) gives the same world
    editor::WorldPreview bg;
    const std::string dir = ws.project.dir;
    const Json rules = ws.project.rulesJson;
    auto data = std::make_shared<editor::MapData>(ws.map.data);
    const std::string path = ws.map.path;
    bg.start([data, path, dir, rules](Json& simRules, Json& simMap) {
        editor::MapDoc md;
        md.data = *data;
        md.path = path;
        simMap = editor::mapForSim(md.toJson(), dir);
        editor::Project p;
        p.dir = dir;
        p.rulesJson = rules;
        simRules = p.simRules(simMap);
    }, ws.map.data, cfg);
    CHECK(bg.busy() || AIVERSE_PREVIEW_THREAD == 0);
    bool adopted = false;
    for (int i = 0; i < 20000 && !adopted; ++i) { adopted = bg.poll(); if (!adopted) std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
    CHECK(adopted && !bg.busy() && bg.sim() && bg.error().empty());
    if (bg.sim()) {
        CHECK(bg.links() == sync.links() && bg.setupRefs() == sync.setupRefs());
        CHECK(bg.sim()->checksum() == sync.sim()->checksum());
    }
    // a second start while one runs: only the newest request is adopted
    bg.start([](Json&, Json&) { throw std::runtime_error("old request"); }, ws.map.data, cfg);
    bg.start([](Json&, Json&) { throw std::runtime_error("newest request"); }, ws.map.data, cfg);
    adopted = false;
    for (int i = 0; i < 20000 && !adopted; ++i) { adopted = bg.poll(); if (!adopted) std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
    CHECK(adopted && !bg.sim() && bg.error() == "newest request");
    // reads into the same model reuse its rows and give the same result; lookups by ref / map entity
    editor::WorldModel a, b;
    readWorld(*sync.sim(), *sync.module(), cfg, sync.links(), sync.setupRefs(), &ws.map.data, a);
    readWorld(*sync.sim(), *sync.module(), cfg, sync.links(), sync.setupRefs(), &ws.map.data, b);
    readWorld(*sync.sim(), *sync.module(), cfg, sync.links(), sync.setupRefs(), &ws.map.data, b, editor::WorldReadOptions{false});
    CHECK(a.rows.size() == b.rows.size() && b.serial == 2 && !b.scriptData && a.scriptData);
    bool same = a.rows.size() == b.rows.size();
    for (size_t i = 0; same && i < a.rows.size(); ++i)
        same = a.rows[i].ref == b.rows[i].ref && a.rows[i].doc == b.rows[i].doc && a.rows[i].comps == b.rows[i].comps && a.rows[i].x == b.rows[i].x &&
               a.rows[i].category == b.rows[i].category && b.find(a.rows[i].ref) == &b.rows[i];
    CHECK(same);
    for (size_t d = 0; d < ws.map.data.entities.size(); ++d) if (!b.findDoc(int(d)) || b.findDoc(int(d))->doc != int(d)) { CHECK(false); break; }
    CHECK(!b.find(0) && !b.find(a.rows.back().ref + (uint64_t(1) << 32)));   // other generation: not found
    // one row read alone equals the row of a full read
    editor::WorldRow one;
    CHECK(editor::readWorldRow(*sync.sim(), *sync.module(), cfg, a.rows[3].e, one) && one.ref == a.rows[3].ref && one.comps == a.rows[3].comps && one.type == a.rows[3].type);
    fs::remove_all(root);
}

TEST(world_tree_lua_peek_is_observation_only) {
    // The editor's Details read game.data through ScriptEngine::peekData every frame or so: it must show the
    // table's current content and never change the simulation (same checksums as without it).
    auto run = [&](bool peek, std::string* last) {
        auto sim = scriptSim({{"scripts/a.lua", R"(
            function on_start()
              local hall = game.units{owner = 1, type = "townhall"}[1]
              local x, z = game.pos(hall)
              state.h = game.spawn("peasant", 1, x + 3, z)
              game.data(state.h).n = 0
            end
            function on_tick(t)
              local d = game.data(state.h)
              d.n = d.n + 1
              d.label = "n" .. d.n
            end
        )"}});
        auto& m = mod(*sim);
        std::vector<uint64_t> sums;
        for (int i = 0; i < 60; ++i) {
            sim->step();
            if (peek && m.scripts()) {
                sim->world().each<game::ScriptData>([&](Entity e, game::ScriptData& sd) {
                    std::string blob;
                    const std::string before = sd.blob;
                    if (m.scripts()->peekData(*sim, e, blob)) { if (last) *last = blob; }
                    if (sd.blob != before) CHECK(false);   // the world copy is not written
                });
            }
            if (i % 10 == 9) sums.push_back(sim->checksum());
        }
        return sums;
    };
    std::string blob;
    const auto withPeek = run(true, &blob);
    const auto without = run(false, nullptr);
    CHECK(!withPeek.empty() && withPeek == without);
    const Json d = editor::decodeScriptBlob(blob);
    CHECK(d["n"].integer() >= 59 && d.getStr("label") == "n" + std::to_string(d["n"].integer()));
}
#endif
#include "bake/tests_baked_render.inc"   // baked lighting in the renderer (agent-lightbake)

// ---- agent-unity-materials: ASTC 6x6 runtime format and the packaging KTX2 writer (tools/aiversebuild/TextureCompress)
#include "tools/aiversebuild/TextureCompress.h"
TEST(ktx2_astc6x6_and_packaging_writer) {
    using namespace aiverse::render;
    CHECK(blockDim(BlockFormat::ASTC_6x6) == 6 && blockDim(BlockFormat::ASTC_4x4) == 4 && blockDim(BlockFormat::BC7) == 4);
    CHECK(levelByteSize(BlockFormat::ASTC_6x6, 13, 7) == size_t(3 * 2 * 16));
    CHECK(levelByteSize(BlockFormat::ASTC_4x4, 13, 7) == size_t(4 * 2 * 16));
    CHECK(isAstc(BlockFormat::ASTC_6x6) && !isAstc(BlockFormat::BC7));
    for (int block : {4, 6})
        for (bool srgb : {false, true}) {
            // 13x7 with a full chain: 13x7, 6x3, 3x1, 1x1
            std::vector<std::string> levels;
            for (int w = 13, h = 7, l = 0;; ++l) {
                std::string data(levelByteSize(block == 6 ? BlockFormat::ASTC_6x6 : BlockFormat::ASTC_4x4, w, h), '\0');
                for (size_t i = 0; i < data.size(); ++i) data[i] = char(i * 7 + size_t(l));
                levels.push_back(data);
                if (w == 1 && h == 1) break;
                w = std::max(1, w / 2); h = std::max(1, h / 2);
            }
            const std::string file = aiverse::build::makeAstcKtx2(block, srgb, 13, 7, levels);
            CompressedImage ci;
            std::string err;
            CHECK(parseKtx2(file, ci, err));
            CHECK(ci.format == (block == 6 ? BlockFormat::ASTC_6x6 : BlockFormat::ASTC_4x4) && ci.srgb == srgb);
            CHECK(ci.width == 13 && ci.height == 7 && ci.levels.size() == levels.size());
            for (size_t l = 0; l < levels.size() && l < ci.levels.size(); ++l)
                CHECK(std::string(ci.levels[l].begin(), ci.levels[l].end()) == levels[l]);
            const uint32_t dfd = uint32_t(uint8_t(file[48])) | uint32_t(uint8_t(file[49])) << 8;
            CHECK(dfd > 0 && dfd + 44 <= file.size() && uint8_t(file[dfd + 12]) == 162);   // KHR_DF_MODEL_ASTC
            CHECK(uint8_t(file[dfd + 16]) == block - 1 && uint8_t(file[dfd + 14]) == (srgb ? 2 : 1));
            Image img;
            CHECK(decodeImage(file, img) && img.compressed && img.rgba.empty() && img.width == 13);   // GPU-only (no CPU decoder)
        }
    // .astc container (astcenc output)
    std::string astc = {char(0x13), char(0xAB), char(0xA1), char(0x5C), 6, 6, 1, 13, 0, 0, 7, 0, 0, 1, 0, 0};
    astc += std::string(3 * 2 * 16, 'x');
    int bx = 0, by = 0, w = 0, h = 0;
    std::string blocks;
    CHECK(aiverse::build::readAstcFile(astc, bx, by, w, h, blocks) && bx == 6 && w == 13 && h == 7 && blocks.size() == 96);
    CHECK(!aiverse::build::readAstcFile(astc.substr(0, 40), bx, by, w, h, blocks));
    // with an encoder (AIVERSE_ASTCENC): a real 20x12 gradient through astcenc, 5 mips
    if (std::getenv("AIVERSE_ASTCENC")) {
        const std::string enc = aiverse::build::findAstcenc();
        std::vector<unsigned char> px(20 * 12 * 4);
        for (int i = 0; i < 20 * 12; ++i) { px[size_t(i) * 4] = uint8_t(i); px[size_t(i) * 4 + 1] = uint8_t(i * 3); px[size_t(i) * 4 + 2] = 90; px[size_t(i) * 4 + 3] = 255; }
        aiverse::build::AstcOptions opt;
        opt.quality = "fastest";
        std::string ktx2, err;
        CHECK(aiverse::build::encodeAstcKtx2(px.data(), 20, 12, opt, enc, (std::filesystem::temp_directory_path() / "aiverse-astc-test").string(), ktx2, err));
        CompressedImage ci;
        CHECK(parseKtx2(ktx2, ci, err) && ci.format == BlockFormat::ASTC_6x6 && ci.levels.size() == 5 && ci.srgb);
    }
}

#ifdef AIVERSE_TESTS_EDITOR_CORE
// match_run / scenario event filters know the events after kEvFortified by their Lua names (#443: boss_*).
TEST(editor_sim_event_names_cover_boss_events) {
    using namespace aiverse::editor;
    CHECK(simEventByName("boss_enraged") == int(game::kEvBossEnraged));
    CHECK(simEventByName("telegraph_strike") == int(game::kEvTelegraphStrike));
    CHECK(std::string(simEventName(game::kEvBossDefeated)) == "boss_defeated");
    CHECK(simEventByName("spawned") == int(game::kEvSpawned));
    CHECK(simEventByName("nope") < 0);
    CHECK(simEventNames().find("boss_engaged") != std::string::npos);
}
#endif
