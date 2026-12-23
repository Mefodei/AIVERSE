// Minimal GLB writer for Terra plants: named static meshes, embedded images, extra scalar attributes.
#pragma once
#include "engine/world/TerraWeaveArborMesh.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace aiverse::terrain_export {

struct PlantPrimitive { std::vector<float> position, normal, uv, open, sway, dry; std::vector<uint32_t> index; int material = 0; };
struct PlantMesh { std::string name; std::vector<PlantPrimitive> parts; };

// Metres, y up. One primitive per material of an Arbor mesh.
inline PlantMesh plantMesh(std::string name, const terraweave::ArborMesh& mesh, int barkMaterial, int leafMaterial, bool dry = false) {
    PlantMesh out{std::move(name), {}};
    for (int kind = 0; kind < 2; ++kind) {
        PlantPrimitive p; p.material = kind ? leafMaterial : barkMaterial;
        std::vector<uint32_t> remap(mesh.vertices.size(), UINT32_MAX);
        for (uint32_t i : mesh.indices) {
            const auto& v = mesh.vertices[i];
            if (v.material != kind) continue;
            if (remap[i] == UINT32_MAX) {
                remap[i] = uint32_t(p.open.size());
                for (float f : {v.x * .01f, v.y * .01f, v.z * .01f}) p.position.push_back(f);
                for (float f : {v.nx, v.ny, v.nz}) p.normal.push_back(f);
                p.uv.push_back(v.u); p.uv.push_back(v.v);
                p.open.push_back(float(v.color & 255) / 255.f); p.sway.push_back(float(v.color >> 24) / 255.f);
                if (dry) p.dry.push_back(float(v.color >> 8 & 255) / 255.f);
            }
            p.index.push_back(remap[i]);
        }
        if (!p.index.empty()) out.parts.push_back(std::move(p));
    }
    return out;
}

struct PlantImage { std::string mime, bytes, name; };

struct PlantGlb {
    std::vector<PlantMesh> meshes;
    std::vector<PlantImage> images;
    std::string materials;                                   // JSON array body
    std::string extras = "{}";

    void write(const std::string& path) const {
        std::string bin, views, accessors, meshJson, nodeJson, imageJson, textureJson, roots;
        int viewCount = 0, accessorCount = 0;
        const auto view = [&](const void* data, size_t bytes, int target) {
            while (bin.size() % 4) bin.push_back('\0');
            views += (viewCount ? "," : "") + std::string("{\"buffer\":0,\"byteOffset\":") + std::to_string(bin.size()) + ",\"byteLength\":" + std::to_string(bytes) +
                (target ? ",\"target\":" + std::to_string(target) : "") + "}";
            bin.append(static_cast<const char*>(data), bytes);
            return viewCount++;
        };
        const auto accessor = [&](const void* data, size_t count, int components, int type, int target, const std::string& more = "") {
            const int v = view(data, count * size_t(components) * 4, target);
            static const char* names[] = {"", "SCALAR", "VEC2", "VEC3", "VEC4"};
            accessors += (accessorCount ? "," : "") + std::string("{\"bufferView\":") + std::to_string(v) + ",\"componentType\":" + std::to_string(type) + ",\"count\":" + std::to_string(count) + ",\"type\":\"" + names[components] + "\"" + more + "}";
            return accessorCount++;
        };
        for (size_t m = 0; m < meshes.size(); ++m) {
            std::string parts;
            for (const auto& p : meshes[m].parts) {
                float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
                for (size_t i = 0; i < p.position.size(); ++i) { lo[i % 3] = std::min(lo[i % 3], p.position[i]); hi[i % 3] = std::max(hi[i % 3], p.position[i]); }
                const auto box = [](const float* f) { char b[80]; std::snprintf(b, sizeof b, "[%.9g,%.9g,%.9g]", double(f[0]), double(f[1]), double(f[2])); return std::string(b); }; // exact, viewers check it
                const size_t n = p.open.size();
                std::string a = "\"POSITION\":" + std::to_string(accessor(p.position.data(), n, 3, 5126, 34962, ",\"min\":" + box(lo) + ",\"max\":" + box(hi)));
                a += ",\"NORMAL\":" + std::to_string(accessor(p.normal.data(), n, 3, 5126, 34962));
                a += ",\"TEXCOORD_0\":" + std::to_string(accessor(p.uv.data(), n, 2, 5126, 34962));
                a += ",\"_OPEN\":" + std::to_string(accessor(p.open.data(), n, 1, 5126, 34962));
                a += ",\"_SWAY\":" + std::to_string(accessor(p.sway.data(), n, 1, 5126, 34962));
                if (!p.dry.empty()) a += ",\"_DRY\":" + std::to_string(accessor(p.dry.data(), n, 1, 5126, 34962));
                const int index = accessor(p.index.data(), p.index.size(), 1, 5125, 34963);
                parts += (parts.empty() ? "" : ",") + std::string("{\"attributes\":{") + a + "},\"indices\":" + std::to_string(index) + ",\"material\":" + std::to_string(p.material) + "}";
            }
            meshJson += (m ? "," : "") + std::string("{\"name\":\"") + meshes[m].name + "\",\"primitives\":[" + parts + "]}";
            nodeJson += (m ? "," : "") + std::string("{\"name\":\"") + meshes[m].name + "\",\"mesh\":" + std::to_string(m) + "}";
            roots += (m ? "," : "") + std::to_string(m);
        }
        for (size_t i = 0; i < images.size(); ++i) {
            const int v = view(images[i].bytes.data(), images[i].bytes.size(), 0);
            imageJson += (i ? "," : "") + std::string("{\"mimeType\":\"") + images[i].mime + "\",\"name\":\"" + images[i].name + "\",\"bufferView\":" + std::to_string(v) + "}";
            textureJson += (i ? "," : "") + std::string("{\"source\":") + std::to_string(i) + ",\"sampler\":0}";
        }
        while (bin.size() % 4) bin.push_back('\0');
        std::string json = "{\"asset\":{\"version\":\"2.0\",\"generator\":\"AIVERSE TerraWeave\",\"extras\":" + extras + "},\"scene\":0,\"scenes\":[{\"nodes\":[" + roots + "]}],\"nodes\":[" + nodeJson +
            "],\"meshes\":[" + meshJson + "],\"materials\":[" + materials + "],\"samplers\":[{\"magFilter\":9729,\"minFilter\":9987}]";
        if (!images.empty()) json += ",\"images\":[" + imageJson + "],\"textures\":[" + textureJson + "]";
        json += ",\"accessors\":[" + accessors + "],\"bufferViews\":[" + views + "],\"buffers\":[{\"byteLength\":" + std::to_string(bin.size()) + "}]}";
        while (json.size() % 4) json.push_back(' ');
        std::ofstream f(path, std::ios::binary);
        const auto word = [&](uint32_t v) { const char b[4] = {char(v), char(v >> 8), char(v >> 16), char(v >> 24)}; f.write(b, 4); };
        word(0x46546C67); word(2); word(uint32_t(28 + json.size() + bin.size()));
        word(uint32_t(json.size())); word(0x4E4F534A); f << json;
        word(uint32_t(bin.size())); word(0x004E4942); f << bin;
        if (!f) throw std::runtime_error("cannot write " + path);
    }
};

} // namespace aiverse::terrain_export
