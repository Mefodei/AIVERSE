#include "CapturedBake.h"
#include "SceneBuilder.h"
#include "StaticSurface.h"
#include <algorithm>
#include <cstring>
#include <cmath>
#include <set>

namespace aiverse::bake {
namespace {
constexpr float3 ground{0.30f, 0.28f, 0.24f};

// Resolve textures once on the worker. Keep the BVH independent of live terrain resources.
void shadeTerrain(BakeScene& scene, const CapturedBake& in, const ReadFn& read, std::string& warnings) {
    auto& mesh = scene.meshes[size_t(scene.instances[size_t(scene.terrain.instance)].mesh)];
    render::Image images[4];
    for (size_t k = 0; k < in.layers.size(); ++k) {
        const auto& path = in.layers[k].texture;
        std::string bytes;
        if (!path.empty() && (!read || !read(path, bytes) || !render::decodeImage(bytes, images[k]))) {
            warnings += "Missing terrain texture: " + path + " (using tint only)\n";
            images[k] = {};
        }
    }
    scene.materials[mesh.triMaterial.front()].albedo = {1, 1, 1};
    mesh.colors.reserve(mesh.pos.size());
    for (size_t i = 0; i < mesh.pos.size(); ++i) {
        float3 sum{};
        float total = 0;
        for (size_t k = 0; k < in.layers.size(); ++k) {
            const float weight = in.weights[4*i+k];
            if (!weight) continue;
            const auto& layer = in.layers[k];
            const auto& img = images[k];
            float3 c = layer.tint;
            if (img.width > 0 && img.height > 0 && img.rgba.size() >= size_t(img.width)*img.height*4) {
                auto coord = [&](float x, int size) {
                    const float uv = x / layer.scale;
                    return std::min(size-1, int((uv-std::floor(uv))*size));
                };
                const auto p = mesh.pos[i];
                const auto* texel = img.rgba.data() + 4*(size_t(coord(p.z,img.height))*img.width + coord(p.x,img.width));
                c = {c.x*texel[0]/255.f, c.y*texel[1]/255.f, c.z*texel[2]/255.f};
            }
            sum = sum + c * weight;
            total += weight;
        }
        float3 c = ground;
        if (total > 0) {
            const auto s = sum * (1.f/total);
            c = ground + (float3{s.x*s.x,s.y*s.y,s.z*s.z}-ground)*in.splatStrength;
        }
        auto byte = [](float v) { return uint32_t(std::clamp(v,0.f,1.f)*255.f+0.5f); };
        mesh.colors.push_back(byte(c.x) | (byte(c.y)<<8) | (byte(c.z)<<16) | 0xff000000u);
    }
}
} // namespace
void markStaticNodes(CapturedBake& input, std::vector<CapturedBake::Draw>& previous) {
    if (!input.buildShapes) {
        auto shape = [](const CapturedBake::Draw& d) { return d.path.starts_with("shape:"); };
        std::erase_if(input.draws,shape);
        std::erase_if(previous,shape);
    }
    const bool compare = previous.size() == input.draws.size();
    for (size_t i = 0; i < input.draws.size(); ++i) {
        auto& d = input.draws[i];
        d.still.assign(d.nodeWorld.size(), 1);
        if (!compare || previous[i].path != d.path || previous[i].nodeWorld.size() != d.nodeWorld.size()) continue;
        for (size_t n = 0; n < d.nodeWorld.size(); ++n)
            d.still[n] = std::memcmp(d.nodeWorld[n].m, previous[i].nodeWorld[n].m, sizeof d.nodeWorld[n].m) == 0;
    }
    previous.clear();
}

CapturedBakeResult runCapturedBake(const CapturedBake& in, const ReadFn& read,
                                   const WriteFn& write, const ProgressFn& progress) {
    CapturedBakeResult result;
    if ((in.nx || in.nz) && (in.nx < 2 || in.nz < 2 || !(in.step > 0) ||
        size_t(in.nx) > in.heights.size() / size_t(in.nz) ||
        size_t(in.nx) * size_t(in.nz) != in.heights.size())) {
        result.error = "Invalid captured terrain grid";
        return result;
    }
    if (!in.layers.empty() && (in.layers.size() > 4 || !in.nx || in.step < 0.05f ||
        !std::isfinite(in.ex) || !std::isfinite(in.ez) || in.ex <= 0 || in.ez <= 0 ||
        std::ceil(in.ex/in.step) != in.nx-1 || std::ceil(in.ez/in.step) != in.nz-1 ||
        in.weights.size() != in.heights.size()*4 || !(in.splatStrength >= 0 && in.splatStrength <= 1) ||
        std::any_of(in.layers.begin(), in.layers.end(), [](const auto& l) {
            return !(l.scale >= 0.0001f) || !std::isfinite(l.scale) ||
                   !std::isfinite(l.tint.x) || !std::isfinite(l.tint.y) || !std::isfinite(l.tint.z);
        }))) {
        result.error = "Invalid captured terrain materials";
        return result;
    }
    BakeScene scene;
    SceneBuilder sb(scene, read, write, in.settings.texelsPerUnit);
    std::string err;
    CapturedBake::Generated shapes;
    if (in.buildShapes && std::any_of(in.draws.begin(),in.draws.end(),[](const auto& d){return d.path.starts_with("shape:");})) {
        shapes = in.buildShapes();
    }
    sb.generatedModel = [&](const std::string& path) -> std::unique_ptr<render::Model> {
        if (auto it=in.surfaces.find(path);it!=in.surfaces.end() && it->second) return it->second->model();
        for (auto& [name,model] : shapes) if (model && model->path == path) return std::move(model);
        return {};
    };
    std::set<std::string> failed;
    for (const auto& d : in.draws)
        if (!failed.count(d.path) && !sb.addModel(d.path, d.nodeWorld, d.materials.empty() ? nullptr : &d.materials, d.receive, 1, err, &d.still)) {
            result.warnings += err + "\n";   // once per model
            failed.insert(d.path);
        }
    const int nx = in.nx, nz = in.nz;
    auto height = [&in, nx, nz](float x, float z) {
        const float fx = std::clamp(x / in.step, 0.0f, float(nx - 1)), fz = std::clamp(z / in.step, 0.0f, float(nz - 1));
        const int x0 = std::min(int(fx), nx - 2), z0 = std::min(int(fz), nz - 2);
        const float tx = fx - float(x0), tz = fz - float(z0);
        auto h = [&](int a, int b) { return in.heights[size_t(b) * size_t(nx) + size_t(a)]; };
        return (h(x0, z0) * (1 - tx) + h(x0 + 1, z0) * tx) * (1 - tz) + (h(x0, z0 + 1) * (1 - tx) + h(x0 + 1, z0 + 1) * tx) * tz;
    };
    if (nx >= 2 && nz >= 2) sb.addTerrain(height, 0, 0, in.ex, in.ez, in.step, ground);
    if (!in.layers.empty()) shadeTerrain(scene, in, read, result.warnings);
    scene.sun = in.sun; scene.sky = in.sky; scene.lights = in.lights;
    result.generatedUvs = sb.unwrapped != 0;
    for (const auto& w : sb.warnings) result.warnings += w + "\n";
    result.hash = hashBakeInput(scene, in.settings);
    if (!in.force && result.hash == in.oldHash) {
        result.unchanged = true;
        return result;
    }
    LightmapData data;
    if (bakeLighting(scene, in.settings, data, result.error, progress, &result.stats))
        saveLightmapData(in.folder, data, write, result.error);
    return result;
}
} // namespace aiverse::bake
