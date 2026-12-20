#ifdef NDEBUG
#undef NDEBUG
#endif
#include "apps/editor/core/Workspace.h"
#include "engine/render/StrataCooked.h"
#include "engine/render/StrataDiskPages.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <chrono>
using namespace aiverse;
using namespace aiverse::editor;
namespace fs=std::filesystem;
int main(){
    const auto root=fs::temp_directory_path()/("strata-editor-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root);
    struct Cleanup {fs::path path;~Cleanup(){fs::remove_all(path);}} cleanup{root};
    Workspace ws;
    assert(ws.call("strata_capabilities",Json::object(),"editor").getBool("builderAvailable",false));
    auto p=Json::parse(R"({"model":"model.gltf"})");
    assert(ws.call("strata_model_analyze",p,"editor").has("error"));
    ws.project.dir=root.string();
    const float vertices[]={0,0,0,1,0,0,0,1,0};const uint32_t indices[]={0,1,2};
    {std::ofstream f(root/"mesh.bin",std::ios::binary);f.write(reinterpret_cast<const char*>(vertices),sizeof vertices);f.write(reinterpret_cast<const char*>(indices),sizeof indices);}
    auto gltf=Json::parse(R"({"asset":{"version":"2.0"},"buffers":[{"uri":"mesh.bin","byteLength":48}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":12}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},{"bufferView":1,"componentType":5125,"count":3,"type":"SCALAR"}],"materials":[{}],"meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1,"material":0}]}],"nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}],"scene":0})");
    auto save=[&]{std::ofstream(root/"model.gltf")<<gltf.dump();};save();
    const auto revision=ws.map.revision;
    auto r=ws.call("strata_model_analyze",p,"editor");
    assert(!r.has("error")&&r.getInt("eligiblePrimitives",0)==1);
    assert(r.getInt("meshlets",0)>0&&r.getInt("auxiliaryIndexBytes",0)>0);
    assert(ws.map.revision==revision&&!ws.project.manifestDirty&&!ws.project.rulesDirty);
    // The Studio object operation prepares the same archive used in a game.
    const auto path=root/"geometry.json";
    std::ofstream(path)<<R"({"version":1,"strata":{"streaming":{"enabled":true}},"instances":[{"id":"one","model":"model.gltf"}]})";
    const auto force=Json::parse(R"({"id":"one","mode":"strata"})");
    assert(!ws.call("geometry_strata_set",force,"editor").has("error"));
    const auto scene=Json::parseFile(path.string());
    assert(scene["strata"].getBool("enabled"));
    auto archive=root/scene["strata"].getStr("cooked")/render::strata::cookedFilename("model.gltf");
    assert(fs::file_size(archive)>0);
    const auto pages=archive.parent_path()/render::strata::DiskIndexPages::archiveFilename("model.gltf");
    assert(fs::file_size(pages)>0);
    const auto stamp=fs::last_write_time(archive);
    assert(!ws.call("geometry_strata_set",force,"editor").has("error"));
    assert(stamp==fs::last_write_time(archive));
    auto budget=Json::parse(R"({"vertexBudgetMB":16})");
    assert(!ws.call("geometry_strata_set",budget,"editor").has("error"));
    auto listed=ws.call("geometry_instances_list",Json::object(),"editor");
    assert(listed.getBool("canStreamVertices") && listed.getInt("vertexBudgetMB")==16);
    assert(listed["instances"].items().front().getStr("mode")=="strata");
    fs::path mesh;
    for(const auto& item:fs::directory_iterator(archive.parent_path()))
        if(item.path().filename().string().find("mesh-")==0)mesh=item.path();
    assert(!mesh.empty() && fs::file_size(mesh)>0);
    const auto meshStamp=fs::last_write_time(mesh);
    assert(!ws.call("geometry_strata_set",budget,"editor").has("error"));
    assert(fs::last_write_time(mesh)==meshStamp);
    for(const auto* bad:{R"({"vertexBudgetMB":-1})",R"({"vertexBudgetMB":1025})",
                         R"({"vertexBudgetMB":0,"id":"one","mode":"lod"})"})
        assert(ws.call("geometry_strata_set",Json::parse(bad),"editor").has("error"));
    assert(!ws.call("geometry_strata_set",Json::parse(R"({"vertexBudgetMB":0})"),"editor").has("error"));
    assert(!Json::parseFile(path.string())["strata"]["streaming"].has("vertexBudgetMB"));
    std::ofstream(path)<<R"({"version":1,"strata":{"enabled":false,"cooked":"never"},"instances":[{"id":"one","model":"model.gltf"}]})";
    assert(!ws.call("geometry_strata_set",force,"editor").has("error"));
    assert(!fs::exists(root/"never") && !Json::parseFile(path.string())["strata"].getBool("enabled"));
    std::ofstream(path)<<R"({"version":1,"strata":{"cooked":"redirect"},"instances":[{"id":"one","model":"model.gltf"}]})";
    // Windows without Developer Mode or administrator rights cannot create
    // symlinks; the symlink cases are skipped there, as in lens_ops_test.
    std::error_code ec;
    fs::create_directory_symlink(root.parent_path(),root/"redirect",ec);
    if(!ec)assert(ws.call("geometry_strata_set",force,"editor").has("error"));
    gltf.set("materials",Json::parse(R"([{"alphaMode":"BLEND"}])"));save();
    r=ws.call("strata_model_analyze",p,"editor");
    assert(!r.has("error")&&r.getInt("eligiblePrimitives",-1)==0&&r["skipped"].size()==1);
    for(const auto& path:{"../outside.gltf","/tmp/outside.gltf","", "missing.gltf"}){p.set("model",Json::string(path));assert(ws.call("strata_model_analyze",p,"editor").has("error"));}
    fs::create_directory_symlink(root.parent_path(),root/"escape",ec);
    if(!ec){p.set("model",Json::string("escape/outside.gltf"));assert(ws.call("strata_model_analyze",p,"editor").has("error"));}
    p.set("model",Json::string("model.gltf"));
    gltf.set("buffers",Json::parse(R"([{"uri":"../outside.bin","byteLength":48}])"));save();
    assert(ws.call("strata_model_analyze",p,"editor").has("error"));
    // Reject oversized input before allocating the complete source buffer.
    {std::ofstream f(root/"large.glb",std::ios::binary);f.seekp(64*1024*1024);f.put('x');}
    p.set("model",Json::string("large.glb"));assert(ws.call("strata_model_analyze",p,"editor").has("error"));
}
