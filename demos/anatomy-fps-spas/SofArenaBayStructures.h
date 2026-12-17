#pragma once
// Shared arena scene PODs, per-material box batcher, and 4-bay tactical yard cover,
// Bay B fracture plinths, Bay C spider climb block, range lane markings, and floodlight poles.

#include "SofArenaTextures.h"
#include "engine/render/Model.h"
#include "engine/render/Renderer3D.h"
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct SolidBox {
    render::float3 minPt{};
    render::float3 maxPt{};
    bool metallic = false;
};

struct SofArenaBuildingPlacement {
    std::unique_ptr<render::Model> model;
    render::mat4 world = render::mat4::identity();
};

struct SofArenaTreePlacement {
    std::size_t modelIndex = 0;
    render::mat4 world = render::mat4::identity();
};

struct SofArenaSceneData {
    std::unique_ptr<render::Model> groundModel;
    std::unique_ptr<render::Model> propsModel;
    std::vector<SofArenaBuildingPlacement> buildings;
    std::vector<std::unique_ptr<render::Model>> treeModels;
    std::vector<SofArenaTreePlacement> treePlacements;
    render::Mesh markingsMesh{};
    render::Mesh lampFixturesMesh{};
    render::Mesh lampBulbsMesh{};
    std::vector<SolidBox> solids;
};

struct SofMaterialBoxBatcher final {
    struct StagedBox {
        render::float3 center{};
        render::float3 size{};
        float uvTile = 1.0f;
    };

    std::map<int, std::vector<StagedBox>> buckets;

    void add(int matIdx, render::float3 center, render::float3 size, float uvTile) {
        buckets[matIdx].push_back({center, size, uvTile});
    }

    static void emitBoxGeometry(std::vector<render::ModelVertex>& verts,
                                std::vector<uint32_t>& inds,
                                render::float3 center,
                                render::float3 size,
                                float uvTile) {
        using namespace render;
        const float hx = size.x * 0.5f, hy = size.y * 0.5f, hz = size.z * 0.5f;
        auto addFace = [&](float3 a, float3 b, float3 c, float3 d, float3 n, float su, float sv) {
            const uint32_t base = static_cast<uint32_t>(verts.size());
            const float3 pts[4] = {a, b, c, d};
            const float2 uvs[4] = {{0, 0}, {su, 0}, {su, sv}, {0, sv}};
            for (int i = 0; i < 4; ++i) {
                ModelVertex v;
                v.pos = center + pts[i];
                v.nrm = n;
                v.uv = uvs[i];
                v.color = 0xffffffffu;
                verts.push_back(v);
            }
            const uint32_t quad[6] = {0, 1, 2, 0, 2, 3};
            for (uint32_t q : quad) inds.push_back(base + q);
        };
        addFace({-hx,  hy, -hz}, {-hx,  hy,  hz}, { hx,  hy,  hz}, { hx,  hy, -hz}, {0,  1, 0}, size.x * uvTile, size.z * uvTile);
        addFace({-hx, -hy,  hz}, {-hx, -hy, -hz}, { hx, -hy, -hz}, { hx, -hy,  hz}, {0, -1, 0}, size.x * uvTile, size.z * uvTile);
        addFace({-hx, -hy,  hz}, { hx, -hy,  hz}, { hx,  hy,  hz}, {-hx,  hy,  hz}, {0, 0,  1}, size.x * uvTile, size.y * uvTile);
        addFace({ hx, -hy, -hz}, {-hx, -hy, -hz}, {-hx,  hy, -hz}, { hx,  hy, -hz}, {0, 0, -1}, size.x * uvTile, size.y * uvTile);
        addFace({ hx, -hy,  hz}, { hx, -hy, -hz}, { hx,  hy, -hz}, { hx,  hy,  hz}, { 1, 0, 0}, size.z * uvTile, size.y * uvTile);
        addFace({-hx, -hy, -hz}, {-hx, -hy,  hz}, {-hx,  hy,  hz}, {-hx,  hy, -hz}, {-1, 0, 0}, size.z * uvTile, size.y * uvTile);
    }

    void flushToModel(render::Model& model) const {
        for (const auto& [matIdx, boxes] : buckets) {
            if (boxes.empty()) continue;
            const uint32_t firstV = static_cast<uint32_t>(model.vertices.size());
            const uint32_t firstI = static_cast<uint32_t>(model.indices.size());
            for (const auto& b : boxes) emitBoxGeometry(model.vertices, model.indices, b.center, b.size, b.uvTile);
            render::Primitive prim;
            prim.material = matIdx;
            prim.firstVertex = firstV;
            prim.vertexCount = static_cast<uint32_t>(model.vertices.size()) - firstV;
            prim.firstIndex = firstI;
            prim.indexCount = static_cast<uint32_t>(model.indices.size()) - firstI;
            model.meshes[0].primitives.push_back(prim);
        }
    }
};

struct SofArenaBayStructures final {
    static void addSolidBox(SofArenaSceneData& out, SofMaterialBoxBatcher& batcher, int matIdx,
                            render::float3 center, render::float3 size, float uvTile,
                            bool metallic, bool collide = true) {
        batcher.add(matIdx, center, size, uvTile);
        if (collide) {
            const render::float3 half = size * 0.5f;
            out.solids.push_back({center - half, center + half, metallic});
        }
    }

    static void buildCoverAndProps(gfx::Device& device, SofArenaSceneData& out) {
        buildBatchedYardProps(device, out);
        buildRangeMarkings(device, out);
        buildFloodlightPoles(device, out);
    }

private:
    static void initPropsMaterials(render::Model& m) {
        using namespace render;
        m.images.push_back(SofArenaTextures::makeAsphaltTexture(128));
        m.images.push_back(SofArenaTextures::makeCorrugatedTexture(128, 165, 58, 44, 511u));
        m.images.push_back(SofArenaTextures::makeCorrugatedTexture(128, 52, 92, 138, 613u));
        m.images.push_back(SofArenaTextures::makeCrateTexture(128));

        auto pushMat = [&](const char* name, float4 col, float metal, float rough, int tex) {
            Material mat;
            mat.name = name; mat.baseColor = col; mat.metallic = metal; mat.roughness = rough; mat.baseTex = tex;
            m.materials.push_back(mat);
        };
        pushMat("sof.concrete",      {1.15f, 1.13f, 1.08f, 1.0f}, 0.00f, 0.88f, 0);
        pushMat("sof.container.red", {1.0f,  1.0f,  1.0f,  1.0f}, 0.45f, 0.52f, 1);
        pushMat("sof.container.blue",{1.0f,  1.0f,  1.0f,  1.0f}, 0.45f, 0.52f, 2);
        pushMat("sof.crate",         {1.0f,  1.0f,  1.0f,  1.0f}, 0.00f, 0.82f, 3);
        pushMat("sof.steel",         {0.16f, 0.19f, 0.22f, 1.0f}, 0.72f, 0.40f, -1);
    }

    static void buildBatchedYardProps(gfx::Device& device, SofArenaSceneData& out) {
        out.propsModel = std::make_unique<render::Model>();
        out.propsModel->path = "sof-arena/props";
        out.propsModel->batching.autoLod = false;
        out.propsModel->meshes.push_back({"props"});
        initPropsMaterials(*out.propsModel);

        SofMaterialBoxBatcher b;
        // Perimeter walls & buttresses
        addSolidBox(out, b, 0, {0.0f, 1.25f, 16.2f},  {33.0f, 2.5f, 0.6f},  0.35f, false);
        addSolidBox(out, b, 0, {0.0f, 1.25f, -14.2f}, {33.0f, 2.5f, 0.6f},  0.35f, false);
        addSolidBox(out, b, 0, {-16.2f, 1.25f, 1.0f}, {0.6f, 2.5f, 30.8f},  0.35f, false);
        addSolidBox(out, b, 0, { 16.2f, 1.25f, 1.0f}, {0.6f, 2.5f, 30.8f},  0.35f, false);
        for (float px = -12.0f; px <= 12.0f; px += 6.0f) {
            b.add(0, {px, 1.45f, 16.0f},  {0.7f, 2.9f, 0.9f}, 0.5f);
            b.add(0, {px, 1.45f, -14.0f}, {0.7f, 2.9f, 0.9f}, 0.5f);
        }
        // Flanking containers, low cover, Bay D blast berm
        addSolidBox(out, b, 1, {-9.2f, 1.35f, 6.2f},  {2.6f, 2.7f, 6.2f},   0.5f, true);
        addSolidBox(out, b, 2, { 9.2f, 1.35f, 4.4f},  {2.6f, 2.7f, 6.2f},   0.5f, true);
        addSolidBox(out, b, 0, {-7.6f, 0.52f, -2.4f}, {2.1f, 1.04f, 0.66f}, 0.5f, false);
        addSolidBox(out, b, 0, { 7.6f, 0.52f, -2.0f}, {2.1f, 1.04f, 0.66f}, 0.5f, false);
        addSolidBox(out, b, 0, { 0.0f, 0.52f, 11.8f}, {4.2f, 1.04f, 0.72f}, 0.5f, false);

        // Bay B (Glass gantry + Concrete wall curb) & Bay C (2-tier Spider climb block)
        addSolidBox(out, b, 4, {-4.8f,  0.42f, 1.8f}, {1.90f, 0.84f, 0.34f}, 0.8f, true);
        addSolidBox(out, b, 4, {-5.68f, 1.56f, 1.8f}, {0.11f, 1.46f, 0.14f}, 0.8f, true);
        addSolidBox(out, b, 4, {-3.92f, 1.56f, 1.8f}, {0.11f, 1.46f, 0.14f}, 0.8f, true);
        addSolidBox(out, b, 4, {-4.8f,  2.31f, 1.8f}, {1.88f, 0.10f, 0.14f}, 0.8f, true);
        addSolidBox(out, b, 0, {-4.8f,  0.07f, 4.4f}, {2.02f, 0.14f, 0.46f}, 0.6f, false);
        addSolidBox(out, b, 0, { 4.6f,  0.15f, 5.15f},{2.40f, 0.30f, 0.60f}, 0.6f, false);
        addSolidBox(out, b, 0, { 4.6f,  0.30f, 6.20f},{2.40f, 0.60f, 1.50f}, 0.6f, false);

        // Side crates, steel drums, corner planter curbs
        addSolidBox(out, b, 3, {-7.8f, 0.55f, 1.2f},  {1.15f, 1.10f, 1.15f}, 0.9f, false);
        addSolidBox(out, b, 3, { 7.4f, 0.58f, 1.0f},  {1.20f, 1.16f, 1.20f}, 0.9f, false);
        addSolidBox(out, b, 3, { 7.3f, 1.56f, 0.9f},  {0.82f, 0.80f, 0.82f}, 1.0f, false);
        addSolidBox(out, b, 3, {-7.6f, 0.50f, -6.5f}, {1.10f, 1.00f, 1.10f}, 0.9f, false);
        addSolidBox(out, b, 4, {-7.8f, 0.48f, -0.2f}, {0.62f, 0.96f, 0.62f}, 1.0f, true);
        addSolidBox(out, b, 4, { 7.5f, 0.48f,  2.5f}, {0.62f, 0.96f, 0.62f}, 1.0f, true);
        b.add(0, {-13.5f, 0.10f, 11.4f}, {4.4f, 0.20f, 0.25f}, 0.6f);
        b.add(0, {-11.4f, 0.10f, 13.5f}, {0.25f, 0.20f, 4.4f}, 0.6f);
        b.add(0, { 13.5f, 0.10f, 11.4f}, {4.4f, 0.20f, 0.25f}, 0.6f);
        b.add(0, { 11.4f, 0.10f, 13.5f}, {0.25f, 0.20f, 4.4f}, 0.6f);

        b.flushToModel(*out.propsModel);
        render::Node root;
        root.name = "props";
        root.mesh = 0;
        out.propsModel->nodes.push_back(root);
        for (const auto& p : out.propsModel->meshes[0].primitives) {
            render::generateTangents(out.propsModel->vertices, out.propsModel->indices, p.firstIndex, p.indexCount);
        }
        out.propsModel->finalize();
        (void)render::uploadModel(device, *out.propsModel);
    }

    static void buildRangeMarkings(gfx::Device& device, SofArenaSceneData& out) {
        using namespace render;
        MeshBuilder marks;
        const uint32_t yellow = rgba(212, 174, 58), white = rgba(196, 200, 205);
        const uint32_t cyan = rgba(68, 176, 208), amber = rgba(216, 128, 48);

        marks.color(yellow).box({0.0f, 0.008f, -3.5f}, {12.8f, 0.012f, 0.14f});
        marks.color(yellow).box({0.0f, 0.008f,  0.8f}, { 6.8f, 0.012f, 0.10f});
        marks.color(white).box({-3.6f, 0.008f, 3.0f},  {0.10f, 0.012f, 13.0f});
        marks.color(white).box({ 3.6f, 0.008f, 3.0f},  {0.10f, 0.012f, 13.0f});
        marks.color(white).box({ 0.0f, 0.008f, 7.2f},  {12.0f, 0.012f, 0.10f});
        marks.color(cyan).box({-4.8f, 0.008f, 0.6f},   {2.6f, 0.012f, 0.09f});
        marks.color(cyan).box({-4.8f, 0.008f, 5.6f},   {2.6f, 0.012f, 0.09f});
        marks.color(cyan).box({-6.1f, 0.008f, 3.1f},   {0.09f, 0.012f, 5.1f});
        marks.color(amber).box({ 4.6f, 0.008f, 0.6f},  {2.8f, 0.012f, 0.09f});
        marks.color(amber).box({ 4.6f, 0.008f, 7.1f},  {2.8f, 0.012f, 0.09f});
        marks.color(amber).box({ 6.0f, 0.008f, 3.85f}, {0.09f, 0.012f, 6.6f});
        out.markingsMesh = marks.upload(device);
    }

    static void buildFloodlightPoles(gfx::Device& device, SofArenaSceneData& out) {
        using namespace render;
        MeshBuilder poles, bulbs;
        const uint32_t poleSteel = rgba(48, 52, 58);
        static constexpr float3 kLamps[4] = {
            {-11.2f, 0.0f, -4.8f}, {11.2f, 0.0f, -4.8f}, {-11.2f, 0.0f, 8.8f}, {11.2f, 0.0f, 8.8f}
        };
        for (const auto& lp : kLamps) {
            const float inward = lp.x < 0.0f ? 0.65f : -0.65f;
            poles.color(poleSteel).cylinder(lp, 0.11f, 6.2f, 10, true, 0.07f);
            poles.color(poleSteel).box({lp.x + inward * 0.5f, 6.15f, lp.z}, {1.2f, 0.10f, 0.14f});
            bulbs.color(rgba(255, 240, 200)).box({lp.x + inward, 5.98f, lp.z}, {0.55f, 0.12f, 0.34f});
            out.solids.push_back({{lp.x - 0.18f, 0.0f, lp.z - 0.18f}, {lp.x + 0.18f, 6.2f, lp.z + 0.18f}, true});
        }
        out.lampFixturesMesh = poles.upload(device);
        out.lampBulbsMesh = bulbs.upload(device);
    }
};

} // namespace aiverse::demo::anatomy_fps
