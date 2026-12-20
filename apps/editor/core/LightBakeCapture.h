#pragma once
#include "engine/bake/CapturedBake.h"
#include "engine/render/Renderer3D.h"
#include "engine/view/game/GameLights.h"
#include "engine/view/game/GameTerrainRender.h"
#include "MapDoc.h"
#include <cmath>

namespace aiverse::editor {
inline void captureBakeMaterials(bake::CapturedBake& input, const MapData& map,
                                 const Json& rules, const Json& manifest) {
    input.layers.clear();
    input.weights.clear();
    if (!input.nx || !input.nz || map.w < 1 || map.h < 1) return;
    game::TerrainLook look;
    game::applyTerrainLook(look, rules["terrain"]);
    game::applyTerrainLook(look, manifest["terrain"]);
    if (look.layers.empty()) return;
    for (const auto& layer : look.layers)
        input.layers.push_back({layer.texture, layer.scale, layer.tint});
    input.splatStrength = look.splatStrength;
    const auto painted = game::parseMaterialRows(map.extra["terrainMaterial"], map.w, map.h);
    const int k = map.detailScale;
    const size_t stride = size_t(map.w)*k + 1;
    const bool detail = k > 0 && map.detailSplat.size() == stride*(size_t(map.h)*k+1)*4;
    input.weights.assign(input.heights.size()*4, 0);
    for (int z = 0; z < input.nz; ++z) {
        for (int x = 0; x < input.nx; ++x) {
            const float u = float(x)*map.w/(input.nx-1), v = float(z)*map.h/(input.nz-1);
            auto* weights = input.weights.data() + 4*(size_t(z)*input.nx+x);
            if (detail) {
                const size_t at = size_t(std::round(v*k))*stride + size_t(std::round(u*k));
                std::copy_n(map.detailSplat.data()+4*at, input.layers.size(), weights);
                if (weights[0] || weights[1] || weights[2] || weights[3]) continue;
            }
            const size_t i = size_t(std::min(int(v),map.h-1))*map.w + std::min(int(u),map.w-1);
            const int kind = game::terrainCellKind(game::cellFlagsFromChar(i < map.cells.size() ? map.cells[i] : '.'));
            const int layer = i < painted.size() && painted[i] < 4 ? painted[i] : look.cellLayer[kind];
            weights[std::clamp(layer,0,int(input.layers.size())-1)] = 255;
        }
    }
}

template<class Height>
void captureBakeEnvironment(bake::CapturedBake& input, const render::Lighting& lighting,
                            const Json& lights, int width, int depth, Height height, bool captureTerrain = true) {
    auto linear = [](render::float3 c) { return render::float3{c.x*c.x, c.y*c.y, c.z*c.z}; };
    input.sun.dir = lighting.sunDir;
    input.sun.color = linear(lighting.sunColor) * lighting.sunIntensity;
    input.sky.sky = linear(lighting.skyColor);
    input.sky.ground = linear(lighting.groundColor);
    input.lights.clear();
    const auto world = game::GameLights::parseLightWorld(lights);
    world.eachExistingConst<game::GameLights::Light>([&](Entity, const auto& source) {
        if (!source.bake) return;
        const auto light = game::GameLights::glowLight(source, {source.x, height(source.x,source.z), source.z}, 0, 1, 0, 0);
        bake::BakeLight output;
        output.pos = light.pos;
        output.color = light.color * light.intensity;
        output.radius = light.radius;
        output.dir = light.dir;
        output.cosOuter = light.cosOuter;
        output.cosInner = light.cosInner;
        output.bakedOnly = source.bake == 2;
        input.lights.push_back(output);
    });
    if (!captureTerrain) {
        input.ex = input.ez = 0;
        input.nx = input.nz = 0;
        input.heights.clear();
        return;
    }
    input.ex = float(width);
    input.ez = float(depth);
    input.nx = int(std::ceil(input.ex / input.step)) + 1;
    input.nz = int(std::ceil(input.ez / input.step)) + 1;
    input.heights.resize(size_t(input.nx) * input.nz);
    for (int z = 0; z < input.nz; ++z)
        for (int x = 0; x < input.nx; ++x)
            input.heights[size_t(z)*input.nx + x] =
                height(std::min(x*input.step,input.ex), std::min(z*input.step,input.ez));
}
} // namespace aiverse::editor
