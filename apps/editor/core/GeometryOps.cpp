#include "GeometryOps.h"
#include "Workspace.h"
#ifdef AIVERSE_STRATA_EDITOR_ENABLED
#include "engine/render/StrataModelAdapter.h"
#include "engine/render/StrataCooked.h"
#include "engine/render/StrataDiskPages.h"
#include "engine/render/StrataAutoSelect.h"
#endif
#include "engine/render/GeometryScene.h"
#include <filesystem>
#include <fstream>
#include <sstream>
#include <map>

namespace aiverse::editor {
namespace {
namespace fs=std::filesystem;
fs::path projectPath(const Workspace& ws,const std::string& relative){
    if(ws.project.dir.empty())throw std::runtime_error("open a project first");
    if(relative.empty()||fs::path(relative).is_absolute())throw std::runtime_error("expected project-relative path");
    const auto root=fs::weakly_canonical(ws.project.dir),target=fs::weakly_canonical(root/relative),rel=target.lexically_relative(root);
    if(rel.empty()||*rel.begin()=="..")throw std::runtime_error("path escapes project");
    return target;
}
render::FileReader reader(const Workspace& ws){return [&ws](const std::string& file,std::string& out){const auto path=projectPath(ws,file);std::ifstream f(path,std::ios::binary);if(!f)return false;std::ostringstream s;s<<f.rdbuf();out=s.str();return true;};}
// Same routing and upload preparation as GeometryScene. Only editor operations
// may write archives. The game reads them through the project FileReader.
using SceneModels=std::map<std::string,std::unique_ptr<render::Model>>;
static void cookScene(Workspace& ws, Json& scene, SceneModels* validated=nullptr) {
#ifdef AIVERSE_STRATA_EDITOR_ENABLED
    if (scene["hlod"].getBool("enabled") || !scene["strata"].getBool("enabled",true)) return;
    Json settings=scene.has("strata") ? scene["strata"] : Json::object();
    const auto dir=settings.getStr("cooked","strata-cooked");
    const auto root=projectPath(ws,dir);
    render::StrataAutoSelectConfig cfg;
    if (settings.getInt("minTriangles")>0) cfg.minTriangles=settings.getInt("minTriangles");
    const auto read=reader(ws);
    // Accumulate the routing policy once, even if a scene references a
    // source thousands of times. The full save already validated its models.
    struct Usage { size_t count=0,forced=0,disabled=0; bool geometry=false; };
    std::map<std::string,Usage> usages;
    for (const auto& i:scene["instances"].items()) {
        auto& use=usages[i.getStr("model")];
        ++use.count;
        const auto policy=render::parseGeometryPolicy(i["geometry"]);
        use.geometry |= policy.clusters || policy.shadowClusters || policy.occluder;
        if (i["strata"].type()==Json::Type::Bool)
            i["strata"].boolean()?++use.forced:++use.disabled;
    }
    size_t vertices=0;
    for (const auto& [file,use]:usages) {
        const auto& [count,forced,disabled,geometry]=use;
        if (disabled==count) continue;
        auto model=validated?std::move(validated->at(file)):render::loadModel(file,read);
        if (!model || (vertices+=model->vertices.size())>2000000)
            throw std::runtime_error("STRATA editor source budget exceeded");
        const bool automatic=settings.getStr("select")=="all" ||
            render::strataPreferred(render::strataSourceFacts(*model,count),cfg);
        if (!forced && !automatic) continue;
        if (geometry) render::prepareGeometry(*model);
        if (!disabled && (automatic || forced==count)) render::strata::prepareStrataOnlySource(*model);
        else render::prepareModelUpload(*model);
        const auto archive=root/render::strata::cookedFilename(file);
        if (fs::is_symlink(archive) || fs::is_symlink(archive.string()+".tmp"))
            throw std::runtime_error("STRATA archive may not be a symlink");
        render::strata::SceneStaging staging;
        staging.setAllowPreparedRootLods(true);
        staging.setTolerateSourceSeamDefects(true);
        render::strata::CookIo io;
        io.read=[&](const std::string& name,std::string& data){return read(dir+"/"+name,data);};
        io.writeDirectory=root.string();
        staging.setCookIo(std::move(io));
        if (!staging.stage(file,*model)) continue; // ineligible sources keep their original model
        const auto& record=staging.cookRecords().back();
        if (!record.writeError.empty()) throw std::runtime_error(record.writeError);
        const auto& stream=settings["streaming"];
        if (stream.isObject() && stream.getBool("enabled",true) && stream.getBool("diskPages",true)) {
            const auto pages=root/render::strata::DiskIndexPages::archiveFilename(file);
            if (fs::is_symlink(pages) || fs::is_symlink(pages.string()+".tmp"))
                throw std::runtime_error("STRATA page archive may not be a symlink");
            if ((record.written || !fs::is_regular_file(pages)) && !staging.writeDiskArchives(root.string()))
                throw std::runtime_error("Unable to publish STRATA disk pages for "+file);
            if(render::strata::DiskIndexPages::vertexBudgetBytes(stream["vertexBudgetMB"].toDouble(0))){
                const auto mesh=root/render::strata::DiskIndexPages::meshArchiveFilename(file,model->vertices);
                if(fs::is_symlink(mesh) || fs::is_symlink(mesh.string()+".tmp"))
                    throw std::runtime_error("STRATA mesh archive may not be a symlink");
                std::string error;
                if((record.written || !fs::is_regular_file(mesh)) &&
                   !staging.writeDiskArchives(root.string(),file,*model,&error))
                    throw std::runtime_error("Unable to publish STRATA mesh pages for "+file+": "+error);
            }
        }
    }
    settings.set("cooked",Json::string(dir));
    settings.set("enabled",Json::fromBool(true));
    scene.set("strata",settings);
#else
    (void)ws; (void)scene; (void)validated;
#endif
}
Json ok(){Json j=Json::object();j.set("ok",Json::fromBool(true));return j;}
}
std::string configuredGeometryScene(const Workspace& ws){
    if(ws.map.data.planet())return {};
    return ws.map.data.worldSpace ? ws.map.data.extra.getStr("geometryScene") : ws.project.manifest.getStr("geometryScene");
}

static std::string geometryFileForOperation(const Workspace& ws,const Json& params){
    if(params.getStr("scope","project")=="project")return ws.project.manifest.getStr("geometryScene","geometry.json");
    if(params.getStr("scope")!="document")throw std::runtime_error("Unknown geometry scope");
    if(!ws.map.data.worldSpace && !ws.map.data.planet())return ws.project.manifest.getStr("geometryScene","geometry.json");
    return configuredGeometryScene(ws);
}
void registerSurfaceProxyOps(Workspace& ws);
void registerGeometryOps(Workspace& ws){
    registerSurfaceProxyOps(ws);
    ws.registerOp({"strata_capabilities","Report compiled STRATA authoring support, analysis limits and verification boundaries; not live GPU status.",Json::parse(R"({"type":"object","properties":{},"additionalProperties":false})"),[](const Json&){
        auto r=Json::parse(R"({"ok":true,"analysis":"CPU import staging only","maxVertices":250000,"maxIndices":750000,"maxReadBytes":67108864,"changesRenderer":false,"gpuVerified":false,"documentation":"docs/strata.md","skill":"skills/visuals/aiverse-strata/SKILL.md"})");
#ifdef AIVERSE_STRATA_EDITOR_ENABLED
        r.set("builderAvailable",Json::fromBool(true));
        r.set("cookOnSave",Json::fromBool(true));
        r.set("meshletTables",Json::fromBool(true));
#else
        r.set("builderAvailable",Json::fromBool(false));
        r.set("cookOnSave",Json::fromBool(false));
        r.set("meshletTables",Json::fromBool(false));
#endif
        return r;
    }});
    ws.registerOp({"strata_model_analyze","Build bounded CPU STRATA staging from a project-relative model; report eligibility, seam certificates and auxiliary index bytes. Read-only; no GPU parity or performance claim.",Json::parse(R"({"type":"object","properties":{"model":{"type":"string","minLength":1}},"required":["model"],"additionalProperties":false})"),[&ws](const Json& p){
#ifndef AIVERSE_STRATA_EDITOR_ENABLED
        (void)ws;(void)p;
        throw std::runtime_error("STRATA builder unavailable; rebuild with AIVERSE_BUILD_STRATA=ON");
        return Json::object();
#else
        const auto name=p.getStr("model");
        projectPath(ws,name); // validate before invoking loaders, including their dependencies
        size_t remaining=64*1024*1024;
        auto model=render::loadModel(name,[&](const std::string& file,std::string& out){
            const auto path=projectPath(ws,file);
            std::ifstream f(path,std::ios::binary|std::ios::ate);
            if(!f)return false;
            const auto length=f.tellg();
            if(length<0||uint64_t(length)>remaining)throw std::runtime_error("STRATA input exceeds 64 MiB read budget");
            remaining-=size_t(length);out.resize(size_t(length));f.seekg(0);
            return bool(f.read(out.data(),std::streamsize(length)));
        });
        if(model->vertices.size()>250000||model->indices.size()>750000)
            throw std::runtime_error("STRATA analysis exceeds 250000 vertices or 750000 indices");
        render::strata::ModelAsset asset;std::string error;
        if(!render::strata::buildModelAsset(*model,{},asset,&error))throw std::runtime_error("STRATA build: "+error);
        auto r=ok();Json skipped=Json::array();
        for(const auto& v:asset.skipped){auto j=Json::object();j.set("mesh",Json::number(int64_t(v.mesh)));j.set("primitive",Json::number(int64_t(v.primitive)));j.set("reason",Json::string(v.reason));skipped.push(j);}
        uint64_t nodes=0,meshlets=0,bytes=0,rejected=0,certified=0;
        for(const auto& v:asset.primitives){nodes+=v.geometry.nodes.size();meshlets+=v.geometry.meshlets.size();bytes+=v.geometry.indices.size()*sizeof(uint32_t);rejected+=v.geometry.seamRejectedParents;certified+=v.geometry.seamCertified;}
        r.set("eligiblePrimitives",Json::number(int64_t(asset.primitives.size())));
        r.set("skipped",skipped);r.set("clusterNodes",Json::number(int64_t(nodes)));
        r.set("meshlets",Json::number(int64_t(meshlets)));r.set("auxiliaryIndexBytes",Json::number(int64_t(bytes)));
        r.set("seamCertifiedPrimitives",Json::number(int64_t(certified)));r.set("seamRejectedParents",Json::number(int64_t(rejected)));
        r.set("sourceSeamsCertified",Json::fromBool(asset.sourceSeamsCertified));
        r.set("sharedBoundarySegments",Json::number(int64_t(asset.sharedGeometricBoundarySegments)));
        r.set("note",Json::string("CPU import analysis only. Certificates do not prove GPU pixel parity; bytes are auxiliary CPU index storage, not VRAM. Renderer settings unchanged."));
        return r;
#endif
    }});

    ws.registerOp({"geometry_catalog","Geometry optimization choices, eligibility and platform-independent budgets. Analyze assets before selecting policies.",Json::object(),[](const Json&){return Json::parse(R"({"surfaceProxy":{"bake":"geometry_proxy_bake: offline plane/box GLB with embedded material maps","bind":"geometry_proxy_lod for RTS types; instance.proxy for static scenes","limits":"distant rigid opaque/masked PBR; sampled silhouette, no parallax; inspect oblique views"},"policies":{"shadowClusters":"Opt-in rigid shadow detail using the light matrix and shadowErrorPixels; masked casters stay fine. Never use camera occlusion for shadows.","clusters":"Large rigid opaque meshes: spatial clusters with boundary-locked coarse indices and pixel-error selection. Instanced batches remain whole.","occlusion":"Conservative current-frame CPU coverage, 64x36 cells, at most 8192 source triangles per frame. No temporal GPU readback.","occluder":"Only real opaque source triangles; never windows, bounds, transparent materials, animated or simplified HLOD proxies.","hlod":"Static decorative instances only. Spatial hierarchy merges compatible materials and chooses a proxy by pixel extent and geometric error. Not collision, entities, fog-of-war or destructible gameplay."},"selection":{"rtsCrowds":"Keep instancing and animation LOD; do not request clusters by default.","largeStaticMeshes":"Analyze triangle and material counts, enable clusters if profiling helps.","interiorsCities":"Use a small number of simple opaque occluders; test holes and camera changes.","distantScenery":"Put static decoration in geometry_scene_set with HLOD enabled.","mobileWeb":"Start with policies off; compare frame time and memory on target hardware."},"limits":{"sceneInstances":4096,"sourceVertices":2000000,"proxyVertices":2000000},"verification":["compare policy on/off","near/far and orthographic cameras","holes and near plane","shadows and reflections","CPU time and draw calls on target hardware"],"rtsScene":"game.json geometryScene; game-wide static scenery, flat maps only","fpsScene":"map geometryScene; map-local scenery","limitations":["CPU preparation at scene load, no disk streaming","two cluster detail levels, not Nanite","HLOD transitions switch without cross-fade","static scenery is visible regardless of RTS fog-of-war"]})");}});
    const auto analyze=Json::parse(R"({"type":"object","properties":{"model":{"type":"string"},"platform":{"enum":["desktop","mobile","web"]},"context":{"enum":["largeStatic","crowd","interior","scenery"]}},"required":["model"]})");
    ws.registerOp({"geometry_analyze","Inspect a real model and report eligibility, cluster reduction and a suggested policy. Does not modify the game or claim measured GPU speedup.",analyze,[&ws](const Json& p){
        auto model=render::loadModel(p.getStr("model"),reader(ws));
        if(model->vertices.size()>2000000)throw std::runtime_error("geometry analyze: exceeds 2 million vertices");
        size_t triangles=0;bool morph=false,opaque=true;
        for(auto& mesh:model->meshes)for(auto& primitive:mesh.primitives){triangles+=primitive.indexCount/3;morph|=primitive.morphTargets>0;}
        for(auto& material:model->materials)opaque&=material.alpha==render::AlphaMode::Opaque&&!material.transparent&&!material.shaderGraph;
        const bool rigid=model->skins.empty()&&model->clips.empty()&&!morph;
        render::prepareGeometry(*model);
        size_t clusters=0,fine=0,coarse=0;
        if(model->geometry)for(auto& group:model->geometry->primitives)for(auto& c:group){++clusters;fine+=c.indexCount/3;coarse+=c.coarseCount/3;}
        auto r=ok();r.set("triangles",Json::number(int64_t(triangles)));r.set("vertices",Json::number(int64_t(model->vertices.size())));r.set("materials",Json::number(int64_t(model->materials.size())));
        r.set("rigid",Json::fromBool(rigid));r.set("opaque",Json::fromBool(opaque));r.set("clusters",Json::number(int64_t(clusters)));r.set("clusterFineTriangles",Json::number(int64_t(fine)));r.set("clusterCoarseTriangles",Json::number(int64_t(coarse)));
        const auto context=p.getStr("context","largeStatic"),platform=p.getStr("platform","desktop");
        if(context!="largeStatic"&&context!="crowd"&&context!="interior"&&context!="scenery")throw std::runtime_error("unknown geometry context");
        if(platform!="desktop"&&platform!="mobile"&&platform!="web")throw std::runtime_error("unknown geometry platform");
        Json policy=Json::object();policy.set("clusters",Json::fromBool(rigid&&opaque&&triangles>=4096&&context!="crowd"&&platform=="desktop"));
        policy.set("occlusion",Json::fromBool(rigid&&context=="interior"));policy.set("occluder",Json::fromBool(rigid&&opaque&&triangles<=1024&&context=="interior"));policy.set("errorPixels",Json::number(int64_t(platform=="desktop"?1:2)));
        r.set("suggestedPolicy",policy);r.set("hlodCandidate",Json::fromBool(rigid&&opaque&&context=="scenery"));r.set("note",Json::string("Heuristic recommendation, not a performance measurement. HLOD only for immutable decorative scenery."));return r;
    }});
    const auto policy=Json::parse(R"({"type":"object","properties":{"type":{"type":"string"},"policy":{"type":"object"}},"required":["type","policy"]})");
    ws.registerOp({"geometry_policy_set","Validate and save a rules type's view.geometry policy. Existing LOD and instancing settings are preserved.",policy,[&ws](const Json& p){
        render::parseGeometryPolicy(p["policy"]);const auto type=p.getStr("type");
        if(!ws.project.rulesJson["types"][type].isObject())throw std::runtime_error("unknown type '"+type+"'");
        // Avoid interpreting user IDs as JSON paths: merge an object rooted at types.
        Json v=Json::object(),t=Json::object(),view=Json::object(),fields=Json::object();fields.set("geometry",p["policy"]);view.set("view",fields);t.set(type,view);v.set("types",t);
        Json request=Json::object();request.set("path",Json::string(""));request.set("value",v);return ws.call("rules_merge",request);
    }});
    const auto scene=Json::parse(R"({"type":"object","properties":{"scene":{"type":"object"}},"required":["scene"]})");
    ws.registerOp({"geometry_scene_validate","Validate static scenery/HLOD schema without saving. Does not load assets or render.",scene,[](const Json& p){render::GeometryScene::validate(p["scene"]);return ok();}});
    ws.registerOp({"geometry_scene_get","Read the saved geometry.json static scenery manifest.",Json::object(),[&ws](const Json&){auto r=ok();r.set("scene",Json::parseFile(projectPath(ws,"geometry.json").string()));return r;}});
    ws.registerOp({"geometry_scene_set","Validate and atomically save geometry.json. Grid maps: applies game-wide static scenery and rebuilds views. World-space maps: set map geometryScene=geometry.json separately. Never move gameplay entities into static scenery.",scene,[&ws](const Json& p){
        render::GeometryScene::validate(p["scene"]);
        if(fs::is_symlink(fs::path(ws.project.dir)/"geometry.json.tmp"))throw std::runtime_error("geometry scene: temporary path is symlink");
        const auto file=projectPath(ws,"geometry.json"),tmp=projectPath(ws,"geometry.json.tmp");
        Json scene=p["scene"];
        auto text=scene.dump(2)+"\n";if(text.size()>2*1024*1024)throw std::runtime_error("geometry scene: exceeds 2 MiB");
        // Validate all referenced assets before committing the scene file.
        SceneModels validated; size_t vertices=0;
        for(auto& i:p["scene"]["instances"].items())for(const auto& file:{i.getStr("model"),i["proxy"].getStr("model")})if(!file.empty()&&!validated.count(file)){
            auto& m=validated[file];
            m=render::loadModel(file,reader(ws));
            if(m->vertices.empty()||m->indices.empty())throw std::runtime_error("geometry scene: source has no triangles");
            vertices+=m->vertices.size();if(vertices>2000000)throw std::runtime_error("geometry scene: exceeds 2 million source vertices");
            if(!m->skins.empty()||!m->clips.empty())throw std::runtime_error("geometry scene: animated assets must remain entities");
            for(auto& mesh:m->meshes)for(auto& primitive:mesh.primitives)if(primitive.morphTargets)throw std::runtime_error("geometry scene: morph assets must remain entities");}
        cookScene(ws,scene,&validated);
        text=scene.dump(2)+"\n";
        if(text.size()>2*1024*1024)throw std::runtime_error("geometry scene: exceeds 2 MiB");
        if(fs::is_symlink(tmp))throw std::runtime_error("geometry scene: temporary path is symlink");
        {std::ofstream f(tmp,std::ios::binary|std::ios::trunc);f<<text;f.close();if(!f)throw std::runtime_error("geometry scene: write failed");}fs::rename(tmp,file);
        if(!ws.map.data.worldSpace){Json q=Json::object();q.set("path",Json::string("geometryScene"));q.set("value",Json::string("geometry.json"));auto result=ws.call("set_manifest",q);if(result.has("error"))return result;}
        ws.note({Change::Rules,0,0,-1,-1,-1,"Geometry scene updated"});return ok();
    }});
    // Per-object STRATA choice in the game's static geometry scene (the file
    // named by game.json "geometryScene", geometry.json by default):
    // "auto" (the model's automatic choice), "strata" (force STRATA) or "lod"
    // (force the ordinary LOD path). Writes the scene atomically and reloads.
    ws.registerOp({"geometry_instances_list","List static scene objects and their configured rendering modes.",Json::parse(R"({"type":"object","properties":{"scope":{"type":"string","enum":["project","document"]}}})"),[&ws](const Json& p){
        const auto relative=geometryFileForOperation(ws,p);
        auto result=ok();
        result.set("file",Json::string(relative));
        result.set("source",Json::string(p.getStr("scope")=="document" && ws.map.data.worldSpace ? "map" : "project"));
        Json rows=Json::array();
        if(!relative.empty() && fs::exists(projectPath(ws,relative))){
            const auto file=projectPath(ws,relative);
            const Json scene=Json::parseFile(file.string());
            const auto& settings=scene["strata"];
            const auto& stream=settings["streaming"];
#ifdef AIVERSE_STRATA_EDITOR_ENABLED
            result.set("canStreamVertices",Json::fromBool(!scene["hlod"].getBool("enabled") &&
                settings.getBool("enabled",true)));
#endif
            if(stream.getBool("enabled",true) && stream.getBool("diskPages",true) && stream.has("vertexBudgetMB"))
                result.set("vertexBudgetMB",stream["vertexBudgetMB"]);
            for(const auto& instance:scene["instances"].items()){
                Json row=Json::object();
                row.set("id",instance["id"]);
                row.set("model",instance["model"]);
                const auto& strata=instance["strata"];
                row.set("mode",Json::string(strata.type()!=Json::Type::Bool?"auto":strata.boolean()?"strata":"lod"));
                rows.push(std::move(row));
            }
        }
        result.set("instances",std::move(rows));
        return result;
    }});
    Json strataSchema=Json::parse(R"({"type":"object","properties":{"scope":{"type":"string","enum":["project","document"]},"expectedFile":{"type":"string"},"id":{"type":"string","description":"instance id"},"vertexBudgetMB":{"type":"number","minimum":0,"maximum":1024,"description":"Scene-wide per-source budget in MiB, 0 removes the override"},"mode":{"type":"string","enum":["auto","strata","lod"]}},"oneOf":[{"required":["id","mode"]},{"required":["vertexBudgetMB"]}]})");
    ws.registerOp({"geometry_strata_set","Set an object rendering mode or the per-model vertex streaming budget for the static scene.",strataSchema,[&ws](const Json& p){
        const std::string rel=geometryFileForOperation(ws,p);
        if(rel.empty())throw std::runtime_error("No static geometry file configured for this document");
        if(p.has("expectedFile")&&p.getStr("expectedFile")!=rel)throw std::runtime_error("Static geometry file changed; reload the panel");
        const auto file=projectPath(ws,rel);
        Json scene=Json::parseFile(file.string());
        std::string change;
        if(p.has("vertexBudgetMB")){
#ifndef AIVERSE_STRATA_EDITOR_ENABLED
            throw std::runtime_error("STRATA editor support is unavailable");
#else
            const auto& budget=p["vertexBudgetMB"];
            if(p.has("id") || p.has("mode") || !budget.isNumber() ||
               (budget.toDouble()!=0 && !render::strata::DiskIndexPages::vertexBudgetBytes(budget.toDouble())))
                throw std::runtime_error("Set a separate vertex budget of 1–1024 MiB or 0 to disable");
            Json settings=scene.has("strata") ? scene["strata"] : Json::object();
            if(scene["hlod"].getBool("enabled") || !settings.getBool("enabled",true))
                throw std::runtime_error("Vertex streaming requires STRATA without HLOD");
            Json stream=settings.has("streaming") ? settings["streaming"] : Json::object();
            if(budget.toDouble()==0)stream.erase("vertexBudgetMB");
            else {
                stream.set("enabled",Json::fromBool(true));
                stream.set("diskPages",Json::fromBool(true));
                stream.set("vertexBudgetMB",budget);
            }
            settings.set("streaming",stream);
            scene.set("strata",settings);
            change="STRATA vertex streaming budget";
#endif
        }else{
            if(!p.has("id"))throw std::runtime_error("geometry_strata_set: missing instance id");
            const std::string id=p.getStr("id"),mode=p.getStr("mode");
            if(mode!="auto"&&mode!="strata"&&mode!="lod")throw std::runtime_error("geometry_strata_set: mode must be auto, strata or lod");
            bool found=false;
            Json instances=Json::array();
            for(auto& i:scene["instances"].items()){
                Json copy=i;
                if(i.getStr("id")==id){
                    found=true;
                    Json next=Json::object();
                    for(auto& [k,v]:i.members())if(k!="strata")next.set(k,v);
                    if(mode=="strata")next.set("strata",Json::fromBool(true));
                    else if(mode=="lod")next.set("strata",Json::fromBool(false));
                    copy=next;
                }
                instances.push(copy);
            }
            if(!found)throw std::runtime_error("geometry_strata_set: no instance '"+id+"' in "+rel);
            scene.set("instances",instances);
            change="STRATA choice of "+id+": "+mode;
        }
        render::GeometryScene::validate(scene);
        cookScene(ws,scene);
        const auto tmp=projectPath(ws,rel+".tmp");
        if(fs::is_symlink(tmp))throw std::runtime_error("geometry scene: temporary path is symlink");
        {std::ofstream f(tmp,std::ios::binary|std::ios::trunc);f<<scene.dump(1)<<"\n";f.close();if(!f)throw std::runtime_error("geometry scene: write failed");}
        fs::rename(tmp,file);
        ws.note({Change::Rules,0,0,-1,-1,-1,change});
        auto r=ok();r.set("file",Json::string(rel));return r;
    }});
}
}
