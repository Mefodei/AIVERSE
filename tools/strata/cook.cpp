// STRATA cook: builds the cluster hierarchy of every model a geometry scene
// uses, once, on the developer machine, and writes it next to the content
// (StrataCooked.h), plus the index-page archives used for disk streaming.
// At run time the scene loads these instead of building (strata.cooked).
//
//   aiverse_strata_cook --project <dir> --scene <scene.json> [--out <dir>]
//   aiverse_strata_cook --project <dir> --scene <scene.json> --check
//
// --out defaults to <project>/<strata.cooked of the scene> (or strata-cooked).
// Sources already cooked with the current key are kept (read, not rebuilt).
// --check only reads: per source loaded / missing / stale (which key fields
// differ) and the time the rebuild would take; nothing is built or written.
// Exit code 0 only when every model was cooked (with --check: is current).
#include "engine/data/Json.h"
#include "engine/render/Model.h"
#include "engine/render/StrataCooked.h"
#include "engine/render/StrataDiskPages.h"
#include "engine/render/StrataModelAdapter.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
using namespace aiverse;
using namespace aiverse::render;
namespace fs = std::filesystem;

int main(int argc, char** argv) {
    std::string project, scene, out;
    bool check = false;
    for (int a = 1; a < argc; ++a) {
        if (!std::strcmp(argv[a], "--check")) { check = true; continue; }
        if (a + 1 >= argc) break;
        if (!std::strcmp(argv[a], "--project")) project = argv[++a];
        else if (!std::strcmp(argv[a], "--scene")) scene = argv[++a];
        else if (!std::strcmp(argv[a], "--out")) out = argv[++a];
    }
    if (project.empty() || scene.empty()) {
        std::fprintf(stderr, "usage: aiverse_strata_cook --project <dir> --scene <scene.json> [--out <dir>]\n");
        return 2;
    }
    const fs::path root(project);
    FileReader read = [&](const std::string& p, std::string& text) {
        std::ifstream in(root / p, std::ios::binary);
        if (!in) return false;
        std::stringstream s; s << in.rdbuf(); text = s.str(); return true;
    };
    std::string text;
    if (!read(scene, text)) { std::fprintf(stderr, "scene not found: %s\n", scene.c_str()); return 2; }
    Json json = Json::parse(text);
    if (out.empty()) {
        std::string dir = json["strata"].getStr("cooked");
        out = (root / (dir.empty() ? std::string("strata-cooked") : dir)).string();
    }
    const auto& streaming=json["strata"]["streaming"];
    const bool meshPages=streaming.getBool("enabled",true) && streaming.getBool("diskPages",true) &&
        strata::DiskIndexPages::vertexBudgetBytes(streaming["vertexBudgetMB"].toDouble(0));
    std::set<std::string> files;
    for (auto& i : json["instances"].items()) files.insert(i.getStr("model"));
    int bad = 0;
    strata::SceneStaging staging;
    staging.setAllowPreparedRootLods(true);
    staging.setTolerateSourceSeamDefects(true);
    strata::CookIo io;
    const std::string outDir = out;
    io.read = [outDir](const std::string& name, std::string& bytes) {
        std::ifstream in(fs::path(outDir) / name, std::ios::binary);
        if (!in) return false;
        std::stringstream s; s << in.rdbuf(); bytes = s.str(); return true;
    };
    io.readLocation = out + "/";
    if (!check) io.writeDirectory = out;
    io.log = [](const std::string& line) { std::printf("  %s\n", line.c_str()); std::fflush(stdout); };
    staging.setCookIo(io);
    for (const auto& file : files) {
        const auto t0 = std::chrono::steady_clock::now();
        std::vector<std::string> warnings;
        std::unique_ptr<Model> m;
        try { m = loadModel(file, read, &warnings); }
        catch (const std::exception& e) { std::printf("%s: load failed: %s\n", file.c_str(), e.what()); ++bad; continue; }
        // Exactly the preparation GeometryScene does for a STRATA-only source
        // (no generated LOD chain): the same prepared geometry, the same key.
        strata::prepareStrataOnlySource(*m);
        const auto t1 = std::chrono::steady_clock::now();
        if (check) {
            // Read-only: key + header, no build.
            const auto key = strata::cookKey(*m, {}, true, true);
            std::string bytes, why;
            const auto path = fs::path(out) / strata::cookedFilename(file);
            std::ifstream in(path, std::ios::binary);
            std::stringstream ss; if (in) ss << in.rdbuf(); bytes = ss.str();
            strata::CookFileInfo info;
            if (!in) { std::printf("%s: MISSING %s\n", file.c_str(), path.string().c_str()); ++bad; continue; }
            if (!strata::peekCookedAsset(bytes, info, &why)) { std::printf("%s: REJECTED %s: %s\n", file.c_str(), path.string().c_str(), why.c_str()); ++bad; continue; }
            if (info.key.signature == key.signature) {
                if(meshPages && !fs::is_regular_file(fs::path(out) /
                    strata::DiskIndexPages::meshArchiveFilename(file,m->vertices))){
                    std::printf("%s: MISSING mesh pages\n",file.c_str());
                    ++bad;
                    continue;
                }
                std::printf("%s: CURRENT %s (format %u, cook built in %.1f s)\n", file.c_str(), path.filename().string().c_str(), info.version, double(info.buildMs) / 1000.0);
                continue;
            }
            std::printf("%s: STALE %s: %s\n", file.c_str(), path.filename().string().c_str(),
                info.hasKey ? ("changed " + strata::cookKeyDifference(key, info.key)).c_str() : "signature differs (format 1 file)");
            ++bad;
            continue;
        }
        const uint32_t before = staging.stats().cookedWrittenSources + staging.stats().cookedLoadedSources;
        const bool ok = staging.stage(file, *m) &&
            staging.stats().cookedWrittenSources + staging.stats().cookedLoadedSources > before;
        const auto t2 = std::chrono::steady_clock::now();
        size_t tris = 0;
        for (const auto& n : m->nodes) if (n.mesh >= 0) for (const auto& p : m->meshes[size_t(n.mesh)].primitives) tris += p.indexCount / 3;
        const auto cooked = fs::path(out) / strata::cookedFilename(file);
        std::error_code ec;
        std::printf("%s: %s tris=%zu load=%.0fms build=%.0fms -> %s (%.1f MB)\n", file.c_str(),
            ok ? "COOKED" : "NOT COOKED", tris,
            std::chrono::duration<double, std::milli>(t1 - t0).count(),
            std::chrono::duration<double, std::milli>(t2 - t1).count(),
            cooked.filename().string().c_str(), ok ? double(fs::file_size(cooked, ec)) / 1048576.0 : 0.0);
        if (!ok) ++bad;
        else if(meshPages){
            std::string error;
            if(!staging.writeDiskArchives(out,file,*m,&error)){
                std::printf("  mesh archive failed: %s\n",error.c_str());
                ++bad;
            }
        }
    }
    if (check) return bad ? 1 : 0;
    for (const auto& w : staging.warnings()) std::printf("  warning: %s\n", w.c_str());
    // Index-page archives for disk streaming (Metal/Vulkan incremental residency).
    std::vector<std::string> failures;
    if (!staging.writeDiskArchives(out, &failures)) {
        for (const auto& f : failures) std::printf("  page archive failed: %s\n", f.c_str());
        ++bad;
    } else {
        std::printf("index-page archives written to %s\n", out.c_str());
    }
    return bad ? 1 : 0;
}
