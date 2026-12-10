// aiverse_actor_bake (spike, DungeonRealm engine-client-spike): bakes lightmaps and probes for an actor map
// without the editor. The static scene is the map's "geometryScene" (the same placements GeometryScene draws with
// kDrawStatic, world = T * Ry * Rx * Rz * S, node world = world * bindWorld), the lights are the map's "lights"
// ("bake": "baked" | "mixed"), the sky / sun come from the map's "lighting" and the settings from its "bake" block.
// Output: "<map>.bake/" next to the map plus "<model>.lmuv" sidecars for models without UV2 (docs/lightbake.md).
//
//   aiverse_actor_bake --project DIR [--map-index N] [--quality preview|medium|high] [--force]
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include "engine/actor/Project.h"
#include "engine/bake/CapturedBake.h"
#include "engine/render/Renderer3D.h"

using namespace aiverse;
namespace fs = std::filesystem;

namespace {
render::float3 vec(const Json& j, render::float3 fallback) {
    if (!j.isArray() || j.size() != 3) return fallback;
    return {float(j[0].toDouble()), float(j[1].toDouble()), float(j[2].toDouble())};
}
}

int main(int argc, char** argv) {
    std::string project, quality;
    size_t mapIndex = 0;
    bool force = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--project" && i + 1 < argc) project = argv[++i];
        else if (a == "--map-index" && i + 1 < argc) mapIndex = size_t(std::stoul(argv[++i]));
        else if (a == "--quality" && i + 1 < argc) quality = argv[++i];
        else if (a == "--force") force = true;
        else { std::fprintf(stderr, "usage: aiverse_actor_bake --project DIR [--map-index N] [--quality preview|medium|high] [--force]\n"); return 2; }
    }
    if (project.empty()) { std::fprintf(stderr, "--project is required\n"); return 2; }
    auto read = [&](const std::string& rel, std::string& out) {
        std::ifstream f(fs::path(project) / fs::u8path(rel), std::ios::binary);
        if (!f) return false;
        std::stringstream s; s << f.rdbuf(); out = s.str(); return true;
    };
    auto write = [&](const std::string& rel, const std::string& bytes) {
        const fs::path p = fs::path(project) / fs::u8path(rel);
        std::error_code ec; fs::create_directories(p.parent_path(), ec);
        std::ofstream f(p, std::ios::binary); f.write(bytes.data(), std::streamsize(bytes.size()));
        return bool(f);
    };
    try {
        const auto data = actor::readProject(read, mapIndex);
        const Json& map = data.map;
        bake::CapturedBake in;
        in.folder = bake::bakeFolderFor(data.mapFile);
        in.force = force;
        const Json& settings = map["bake"];
        if (settings.isObject()) {
            std::string err;
            if (!bake::settingsFromJson(settings.dump(0), in.settings, err)) throw std::runtime_error("bake settings: " + err);
        }
        if (quality == "preview") { in.settings.samples = 16; in.settings.bounces = 1; in.settings.texelsPerUnit = 2; }
        else if (quality == "medium") { in.settings.samples = 64; in.settings.bounces = 2; in.settings.texelsPerUnit = 4; }
        else if (quality == "high") { in.settings.samples = 256; in.settings.bounces = 3; in.settings.texelsPerUnit = 8; }
        // Old hash: skip the bake when nothing changed.
        { std::string header; bake::LightmapData old; std::string err;
          if (read(in.folder + "/lightmap.json", header) && bake::readLightmapHeader(in.folder, read, old, err)) in.oldHash = old.hash; }

        const std::string sceneFile = map.getStr("geometryScene");
        if (sceneFile.empty()) throw std::runtime_error("map has no geometryScene: nothing static to bake");
        std::string text;
        if (!read(sceneFile, text)) throw std::runtime_error("geometryScene not found: " + sceneFile);
        const Json scene = Json::parse(text);
        constexpr float deg = .0174532925199433f;
        std::set<std::string> excluded;
        for (const auto& id : map["bakeExclude"].items()) excluded.insert(id.str());
        // Map "bakeOccluders": ids of placements that shade the bake but receive no lightmap (detailed props: lit by
        // the probes at runtime, which keeps the lightmap pages for the large surfaces).
        std::set<std::string> occluders;
        for (const auto& id : map["bakeOccluders"].items()) occluders.insert(id.str());
        std::map<std::string, std::unique_ptr<render::Model>> models;
        for (const auto& i : scene["instances"].items()) {
            // Map "bakeExclude": ids of placements that can change at runtime (breakables): probe-lit, neither
            // lightmap receivers nor occluders, so they leave no baked shadow once they are gone.
            if (excluded.count(i.getStr("id"))) continue;
            const std::string file = i.getStr("model");
            auto& model = models[file];
            if (!model) {
                std::vector<std::string> warnings;
                model = render::loadModel(file, read, &warnings);
                if (!model) throw std::runtime_error("cannot load model " + file);
            }
            const auto rot = vec(i["rotation"], {});
            const render::mat4 world = render::mat4::translate(vec(i["position"], {})) * render::mat4::rotateY(rot.y * deg) *
                render::mat4::rotateX(rot.x * deg) * render::mat4::rotateZ(rot.z * deg) * render::mat4::scale(vec(i["scale"], {1, 1, 1}));
            bake::CapturedBake::Draw d;
            d.path = file;
            for (const auto& node : model->bindWorld) d.nodeWorld.push_back(world * node);
            d.still.assign(d.nodeWorld.size(), 1);
            d.receive = !occluders.count(i.getStr("id"));
            in.draws.push_back(std::move(d));
        }
        const Json& lighting = map["lighting"];
        const float sun = float(lighting["sunIntensity"].toDouble(1.05));
        in.sun.on = sun > 0;
        in.sun.dir = vec(lighting["sunDir"], in.sun.dir);
        in.sun.color = vec(lighting["sunColor"], {1.0f, 0.93f, 0.80f}) * sun;
        in.sky.sky = vec(lighting["skyColor"], in.sky.sky);
        in.sky.ground = vec(lighting["groundColor"], in.sky.ground);
        for (const auto& l : map["lights"].items()) {
            bake::BakeLight light;
            light.pos = vec(l["pos"], {});
            light.color = vec(l["color"], {1, 0.6f, 0.3f}) * float(l["intensity"].toDouble(1));
            light.radius = float(l["radius"].toDouble(8));
            light.bakedOnly = l.getStr("bake", "mixed") == "baked";
            in.lights.push_back(light);
        }
        const auto started = std::chrono::steady_clock::now();
        auto progress = [](const std::string& stage, float f) { std::fprintf(stderr, "\r%-24s %3d%%", stage.c_str(), int(f * 100)); return true; };
        const auto result = bake::runCapturedBake(in, read, write, progress);
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
        std::fprintf(stderr, "\n");
        if (!result.warnings.empty()) std::fprintf(stderr, "warnings:\n%s", result.warnings.c_str());
        if (!result.error.empty()) { std::fprintf(stderr, "bake failed: %s\n", result.error.c_str()); return 1; }
        if (result.unchanged) { std::printf("%s: up to date (hash %s)\n", in.folder.c_str(), bake::hex64(result.hash).c_str()); return 0; }
        const auto& st = result.stats;
        std::printf("%s: baked in %.1f s, %zu draws, %zu lights, generated UV2: %s, hash %s\n"
                    "  instances %d, regions %d, pages %d, texels %d, probes %d, triangles %d\n", in.folder.c_str(), seconds,
                    in.draws.size(), in.lights.size(), result.generatedUvs ? "yes" : "no", bake::hex64(result.hash).c_str(),
                    st.instances, st.regions, st.pages, st.texels, st.probes, st.triangles);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
