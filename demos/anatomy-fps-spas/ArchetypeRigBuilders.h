#pragma once
// Procedural articulated PBR render::Model builders for Combat Mech (combat_mech.json)
// and 8-Legged Spider (spider_arachnid.json + SurfaceLocomotion.h), plus watertight
// closed manifold SplitMesh builders for Tempered Glass Panes and Destructible Concrete Walls.

#include "ProceduralPbrTextureUtil.h"
#include "SchismMaterialBank.h"
#include "engine/geometry/fracture/MeshFractureTypes.h"
#include "engine/render/Model.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct MechRigBundle final {
    std::unique_ptr<render::Model> model;
    std::map<int64_t, std::vector<int>> zoneRenderNodes; // All nodes belonging to zoneId
    std::map<int64_t, std::vector<int>> zoneArmorNodes;  // Outer armor shell nodes hidden when Armor breaks
    std::map<int64_t, int> zoneAnchorNode;               // Primary rigid transform node per zoneId
    int reactorMaterialIndex = -1;

    void releaseGpu(gfx::Device& device) {
        if (model) {
            render::releaseModel(device, *model);
            model.reset();
        }
    }
};

struct SpiderLegChainNodes final {
    int64_t zoneId = 0;
    int hipNode = -1;
    int kneeNode = -1;
    int footNode = -1;
    render::float3 home{};
    render::float3 pole{};
};

struct SpiderRigBundle final {
    std::unique_ptr<render::Model> model;
    int bodyNode = -1;
    int abdomenNode = -1;
    std::array<SpiderLegChainNodes, 8> legChains{};
    std::map<int64_t, std::vector<int>> zoneRenderNodes;
    std::map<int64_t, int> zoneAnchorNode;

    void releaseGpu(gfx::Device& device) {
        if (model) {
            render::releaseModel(device, *model);
            model.reset();
        }
    }
};

struct ArchetypeRigBuilders final {
    // Builds a 6-zone articulated PBR Combat Mech matching examples/libraries/mechanics/anatomy/combat_mech.json:
    //   1=chassis, 2=reactor_core, 3=cannon_arm_l, 4=missile_pod_r, 5=strut_leg_l, 6=strut_leg_r.
    // Every zone has separate inner mechanical frame nodes and outer detachable armor plate nodes.
    static MechRigBundle buildCombatMech(gfx::Device& device, const SchismMaterialBank& bank) {
        using namespace render;
        using U = ProceduralPbrUtil;

        MechRigBundle out;
        auto m = std::make_unique<Model>();
        m->path = "archetype/combat_mech";
        U::configureDynamicModelBatching(*m);

        const int armorMat = bank.bindMaterial(*m, SchismMaterialId::MechArmor);
        const int frameMat = bank.bindMaterial(*m, SchismMaterialId::MechFrame);
        const int coreMat = bank.bindMaterial(*m, SchismMaterialId::MechReactorCore);
        out.reactorMaterialIndex = coreMat;

        auto addNodeMesh = [&](const char* name, int parent, float3 t) -> int {
            MeshDef md;
            md.name = name;
            const int meshIdx = static_cast<int>(m->meshes.size());
            m->meshes.push_back(std::move(md));
            Node nd;
            nd.name = name;
            nd.parent = parent;
            nd.t = t;
            nd.mesh = meshIdx;
            nd.runtimeMutable = true;
            const int nodeIdx = static_cast<int>(m->nodes.size());
            m->nodes.push_back(std::move(nd));
            if (parent >= 0 && static_cast<std::size_t>(parent) < m->nodes.size()) {
                m->nodes[static_cast<std::size_t>(parent)].children.push_back(nodeIdx);
            }
            return nodeIdx;
        };

        // Zone 1: chassis (center y=1.80, half 0.80 x 0.60 x 0.70)
        const int chassisNode = addNodeMesh("chassis", -1, {0.0f, 1.80f, 0.0f});
        const std::size_t chassisMesh = static_cast<std::size_t>(m->nodes[static_cast<std::size_t>(chassisNode)].mesh);
        U::appendBoxPrimitive(*m, chassisMesh, frameMat, {0.0f, -0.05f, 0.0f}, {1.26f, 0.96f, 1.12f}, 1.4f);
        U::appendBoxPrimitive(*m, chassisMesh, frameMat, {0.0f, -0.52f, 0.0f}, {0.96f, 0.24f, 0.78f}, 1.6f); // pelvis block
        U::appendBoxPrimitive(*m, chassisMesh, coreMat,  {0.0f,  0.22f, 0.60f}, {0.56f, 0.16f, 0.12f}, 1.0f); // cockpit visor

        const int chassisArmorNode = addNodeMesh("chassis_armor", chassisNode, {0.0f, 0.0f, 0.0f});
        const std::size_t cArmorMesh = static_cast<std::size_t>(m->nodes[static_cast<std::size_t>(chassisArmorNode)].mesh);
        U::appendBoxPrimitive(*m, cArmorMesh, armorMat, {0.0f,  0.04f,  0.62f}, {1.44f, 0.94f, 0.16f}, 1.2f); // glacis front
        U::appendBoxPrimitive(*m, cArmorMesh, armorMat, {0.0f,  0.54f,  0.02f}, {1.48f, 0.18f, 1.24f}, 1.2f); // top roof
        U::appendBoxPrimitive(*m, cArmorMesh, armorMat, { 0.72f, 0.02f, 0.02f}, {0.16f, 0.92f, 1.20f}, 1.2f); // left flank
        U::appendBoxPrimitive(*m, cArmorMesh, armorMat, {-0.72f, 0.02f, 0.02f}, {0.16f, 0.92f, 1.20f}, 1.2f); // right flank
        out.zoneAnchorNode[1] = chassisNode;
        out.zoneRenderNodes[1] = {chassisNode, chassisArmorNode};
        out.zoneArmorNodes[1] = {chassisArmorNode};

        // Zone 2: reactor_core (world 0, 1.90, -0.40 -> local 0, +0.10, -0.40 under chassis)
        const int reactorNode = addNodeMesh("reactor_core", chassisNode, {0.0f, 0.10f, -0.42f});
        const std::size_t reactorMesh = static_cast<std::size_t>(m->nodes[static_cast<std::size_t>(reactorNode)].mesh);
        U::appendTaperedCylinder(*m, reactorMesh, coreMat, {0.0f, -0.26f, 0.0f}, {0.0f, 0.26f, 0.0f}, 0.24f, 0.24f, 14, true);
        U::appendBoxPrimitive(*m, reactorMesh, frameMat, {0.0f, 0.0f, -0.24f}, {0.56f, 0.52f, 0.08f}, 1.5f);

        const int reactorArmorNode = addNodeMesh("reactor_armor", reactorNode, {0.0f, 0.0f, -0.32f});
        const std::size_t rArmorMesh = static_cast<std::size_t>(m->nodes[static_cast<std::size_t>(reactorArmorNode)].mesh);
        U::appendBoxPrimitive(*m, rArmorMesh, armorMat, {0.0f, 0.0f, 0.0f}, {0.66f, 0.62f, 0.12f}, 1.4f);
        out.zoneAnchorNode[2] = reactorNode;
        out.zoneRenderNodes[2] = {reactorNode, reactorArmorNode};
        out.zoneArmorNodes[2] = {reactorArmorNode};

        // Zone 3: cannon_arm_l (capsule (0.90,1.90,0) -> (1.35,1.90,0.40) -> local (0.90, 0.10, 0.0))
        const int cannonNode = addNodeMesh("cannon_arm_l", chassisNode, {0.90f, 0.10f, 0.0f});
        const std::size_t cannonMesh = static_cast<std::size_t>(m->nodes[static_cast<std::size_t>(cannonNode)].mesh);
        U::appendTaperedCylinder(*m, cannonMesh, frameMat, {-0.14f, 0.0f, 0.0f}, {0.26f, 0.0f, 0.0f}, 0.16f, 0.15f, 10, true);
        U::appendBoxPrimitive(*m, cannonMesh, frameMat, {0.24f, 0.0f, 0.14f}, {0.32f, 0.30f, 0.56f}, 1.6f);
        U::appendTaperedCylinder(*m, cannonMesh, frameMat, {0.18f,  0.07f, 0.36f}, {0.18f,  0.07f, 1.15f}, 0.055f, 0.048f, 10, true);
        U::appendTaperedCylinder(*m, cannonMesh, frameMat, {0.30f, -0.07f, 0.36f}, {0.30f, -0.07f, 1.15f}, 0.055f, 0.048f, 10, true);

        const int cannonArmorNode = addNodeMesh("cannon_arm_l_armor", cannonNode, {0.24f, 0.04f, 0.12f});
        const std::size_t cnArmorMesh = static_cast<std::size_t>(m->nodes[static_cast<std::size_t>(cannonArmorNode)].mesh);
        U::appendBoxPrimitive(*m, cnArmorMesh, armorMat, {0.0f, 0.08f, 0.0f}, {0.42f, 0.38f, 0.64f}, 1.4f);
        out.zoneAnchorNode[3] = cannonNode;
        out.zoneRenderNodes[3] = {cannonNode, cannonArmorNode};
        out.zoneArmorNodes[3] = {cannonArmorNode};

        // Zone 4: missile_pod_r (box (-1.05,2.00,0.10), half 0.28x0.26x0.32 -> local (-1.05, 0.20, 0.10))
        const int podNode = addNodeMesh("missile_pod_r", chassisNode, {-1.05f, 0.20f, 0.10f});
        const std::size_t podMesh = static_cast<std::size_t>(m->nodes[static_cast<std::size_t>(podNode)].mesh);
        U::appendTaperedCylinder(*m, podMesh, frameMat, {0.32f, -0.08f, -0.06f}, {0.0f, -0.04f, -0.04f}, 0.14f, 0.14f, 10, true);
        U::appendBoxPrimitive(*m, podMesh, frameMat, {0.0f, 0.0f, 0.0f}, {0.48f, 0.44f, 0.54f}, 1.6f);
        for (int iy = -1; iy <= 1; ++iy) {
            for (int ix = -1; ix <= 1; ++ix) {
                U::appendTaperedCylinder(
                    *m, podMesh, coreMat,
                    {static_cast<float>(ix) * 0.14f, static_cast<float>(iy) * 0.13f, 0.22f},
                    {static_cast<float>(ix) * 0.14f, static_cast<float>(iy) * 0.13f, 0.30f},
                    0.042f, 0.036f, 8, true, rgba(235, 95, 45, 255));
            }
        }
        const int podArmorNode = addNodeMesh("missile_pod_r_armor", podNode, {0.0f, 0.0f, 0.0f});
        const std::size_t pArmorMesh = static_cast<std::size_t>(m->nodes[static_cast<std::size_t>(podArmorNode)].mesh);
        U::appendBoxPrimitive(*m, pArmorMesh, armorMat, {-0.26f, 0.0f, 0.0f}, {0.08f, 0.52f, 0.62f}, 1.4f);
        U::appendBoxPrimitive(*m, pArmorMesh, armorMat, {0.0f,  0.26f, 0.0f}, {0.56f, 0.08f, 0.62f}, 1.4f);
        out.zoneAnchorNode[4] = podNode;
        out.zoneRenderNodes[4] = {podNode, podArmorNode};
        out.zoneArmorNodes[4] = {podArmorNode};

        // Zones 5 & 6: strut_leg_l (+0.55) and strut_leg_r (-0.55)
        auto buildStrutLeg = [&](int64_t zoneId, const char* name, const char* armorName, float xOff) {
            const int legNode = addNodeMesh(name, chassisNode, {xOff, -0.56f, 0.0f}); // world y=1.24
            const std::size_t legMesh = static_cast<std::size_t>(m->nodes[static_cast<std::size_t>(legNode)].mesh);
            // Hip drum, angled upper hydraulic strut, knee knuckle, lower piston, heavy armored foot touching y=0
            U::appendTaperedCylinder(*m, legMesh, frameMat, {-xOff * 0.25f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, 0.16f, 0.16f, 10, true);
            U::appendTaperedCylinder(*m, legMesh, frameMat, {0.0f, 0.0f, 0.0f}, {0.0f, -0.54f, 0.10f}, 0.14f, 0.12f, 10, true);
            U::appendBoxPrimitive(*m, legMesh, frameMat, {0.0f, -0.56f, 0.10f}, {0.28f, 0.22f, 0.30f}, 1.5f);
            U::appendTaperedCylinder(*m, legMesh, frameMat, {0.0f, -0.58f, 0.08f}, {0.0f, -1.10f, -0.02f}, 0.12f, 0.14f, 10, true);
            U::appendBoxPrimitive(*m, legMesh, frameMat, {0.0f, -1.16f, 0.08f}, {0.42f, 0.16f, 0.62f}, 1.5f);

            const int legArmorNode = addNodeMesh(armorName, legNode, {0.0f, 0.0f, 0.0f});
            const std::size_t lArmorMesh = static_cast<std::size_t>(m->nodes[static_cast<std::size_t>(legArmorNode)].mesh);
            U::appendBoxPrimitive(*m, lArmorMesh, armorMat, {0.0f, -0.26f, 0.18f}, {0.36f, 0.44f, 0.12f}, 1.4f); // thigh plate
            U::appendBoxPrimitive(*m, lArmorMesh, armorMat, {0.0f, -0.82f, 0.16f}, {0.34f, 0.50f, 0.12f}, 1.4f); // shin greave
            out.zoneAnchorNode[zoneId] = legNode;
            out.zoneRenderNodes[zoneId] = {legNode, legArmorNode};
            out.zoneArmorNodes[zoneId] = {legArmorNode};
        };
        buildStrutLeg(5, "strut_leg_l", "strut_leg_l_armor",  0.55f);
        buildStrutLeg(6, "strut_leg_r", "strut_leg_r_armor", -0.55f);

        m->finalize();
        if (!render::uploadModel(device, *m)) {
            return {};
        }
        out.model = std::move(m);
        return out;
    }

    // Builds an 8-legged articulated PBR Spider matching BOTH spider_arachnid.json (zones 1..10)
    // AND engine/render/SurfaceLocomotion.h (uniform scale, body + hip0..7 -> knee0..7 -> foot0..7).
    static SpiderRigBundle buildArachnidSpider(gfx::Device& device, const SchismMaterialBank& bank) {
        using namespace render;
        using U = ProceduralPbrUtil;

        SpiderRigBundle out;
        auto m = std::make_unique<Model>();
        m->path = "archetype/spider_arachnid";
        U::configureDynamicModelBatching(*m);

        const int chitinMat = bank.bindMaterial(*m, SchismMaterialId::SpiderChitin);
        const int jointMat = bank.bindMaterial(*m, SchismMaterialId::SpiderJoint);
        const int eyeMat = bank.bindMaterial(*m, SchismMaterialId::MechShearedCap); // glowing crimson-orange eyes

        auto addNodeMesh = [&](const std::string& name, int parent, float3 t) -> int {
            MeshDef md;
            md.name = name;
            const int meshIdx = static_cast<int>(m->meshes.size());
            m->meshes.push_back(std::move(md));
            Node nd;
            nd.name = name;
            nd.parent = parent;
            nd.t = t;
            nd.s = {1.0f, 1.0f, 1.0f}; // strictly uniform scale for SurfaceLocomotion
            nd.mesh = meshIdx;
            nd.runtimeMutable = true;
            const int nodeIdx = static_cast<int>(m->nodes.size());
            m->nodes.push_back(std::move(nd));
            if (parent >= 0 && static_cast<std::size_t>(parent) < m->nodes.size()) {
                m->nodes[static_cast<std::size_t>(parent)].children.push_back(nodeIdx);
            }
            return nodeIdx;
        };

        // Zone 1: cephalothorax ("body" root at y=0.48)
        const int bodyNode = addNodeMesh("body", -1, {0.0f, 0.48f, 0.0f});
        const std::size_t bodyMesh = static_cast<std::size_t>(m->nodes[static_cast<std::size_t>(bodyNode)].mesh);
        U::appendBoxPrimitive(*m, bodyMesh, chitinMat, {0.0f, 0.0f, 0.12f}, {0.44f, 0.24f, 0.48f}, 2.0f);
        U::appendBoxPrimitive(*m, bodyMesh, jointMat,  {0.0f, 0.12f, 0.12f}, {0.34f, 0.08f, 0.36f}, 2.0f);
        // Twin mandibles + 4 glowing arachnid eyes on +Z front face
        U::appendTaperedCylinder(*m, bodyMesh, jointMat, { 0.10f, -0.04f, 0.34f}, { 0.06f, -0.14f, 0.46f}, 0.045f, 0.018f, 8, true);
        U::appendTaperedCylinder(*m, bodyMesh, jointMat, {-0.10f, -0.04f, 0.34f}, {-0.06f, -0.14f, 0.46f}, 0.045f, 0.018f, 8, true);
        const float eyeX[4] = {-0.10f, -0.038f, 0.038f, 0.10f};
        for (float ex : eyeX) {
            U::appendBoxPrimitive(*m, bodyMesh, eyeMat, {ex, 0.04f, 0.365f}, {0.036f, 0.034f, 0.030f}, 1.0f);
        }
        out.bodyNode = bodyNode;
        out.zoneAnchorNode[1] = bodyNode;
        out.zoneRenderNodes[1] = {bodyNode};

        // Zone 2: abdomen (world 0, 0.54, -0.34 -> local 0, +0.06, -0.34)
        const int abdNode = addNodeMesh("abdomen", bodyNode, {0.0f, 0.06f, -0.34f});
        const std::size_t abdMesh = static_cast<std::size_t>(m->nodes[static_cast<std::size_t>(abdNode)].mesh);
        U::appendTaperedCylinder(*m, abdMesh, chitinMat, {0.0f, 0.0f,  0.22f}, {0.0f, 0.04f, -0.04f}, 0.14f, 0.25f, 12, true);
        U::appendTaperedCylinder(*m, abdMesh, chitinMat, {0.0f, 0.04f, -0.04f}, {0.0f, -0.02f, -0.30f}, 0.25f, 0.12f, 12, true);
        U::appendBoxPrimitive(*m, abdMesh, jointMat, {0.0f, 0.18f, -0.06f}, {0.22f, 0.06f, 0.24f}, 2.2f);
        out.abdomenNode = abdNode;
        out.zoneAnchorNode[2] = abdNode;
        out.zoneRenderNodes[2] = {abdNode};

        // Zones 3..6 (leg_l1..l4, +X) and Zones 7..10 (leg_r1..r4, -X)
        const float legZ[4] = {0.34f, 0.13f, -0.09f, -0.30f};
        for (int i = 0; i < 8; ++i) {
            const bool isLeft = (i < 4);
            const int row = i % 4;
            const float side = isLeft ? 1.0f : -1.0f;
            const float z = legZ[row];
            const int64_t zoneId = static_cast<int64_t>(3 + i);

            const float3 femurVec{side * 0.32f, 0.12f, z * 0.14f};
            const float3 tibiaVec{side * 0.22f, -0.58f, 0.0f};

            const int hipIdx = addNodeMesh("hip" + std::to_string(i), bodyNode, {side * 0.20f, -0.02f, z});
            const std::size_t hipMesh = static_cast<std::size_t>(m->nodes[static_cast<std::size_t>(hipIdx)].mesh);
            U::appendTaperedCylinder(*m, hipMesh, chitinMat, {0.0f, 0.0f, 0.0f}, femurVec, 0.046f, 0.036f, 8, true);

            const int kneeIdx = addNodeMesh("knee" + std::to_string(i), hipIdx, femurVec);
            const std::size_t kneeMesh = static_cast<std::size_t>(m->nodes[static_cast<std::size_t>(kneeIdx)].mesh);
            U::appendTaperedCylinder(*m, kneeMesh, jointMat, {0.0f, 0.0f, 0.0f}, tibiaVec, 0.034f, 0.018f, 8, true);

            const int footIdx = addNodeMesh("foot" + std::to_string(i), kneeIdx, tibiaVec);
            const std::size_t footMesh = static_cast<std::size_t>(m->nodes[static_cast<std::size_t>(footIdx)].mesh);
            U::appendTaperedCylinder(*m, footMesh, chitinMat, {0.0f, 0.03f, 0.0f}, {side * 0.03f, 0.0f, 0.0f}, 0.022f, 0.012f, 6, true);

            SpiderLegChainNodes chain;
            chain.zoneId = zoneId;
            chain.hipNode = hipIdx;
            chain.kneeNode = kneeIdx;
            chain.footNode = footIdx;
            chain.home = {side * 0.74f, -0.48f, z * 1.12f};
            chain.pole = {side * 0.52f,  0.34f, z * 1.12f};
            out.legChains[static_cast<std::size_t>(i)] = chain;
            out.zoneAnchorNode[zoneId] = hipIdx;
            out.zoneRenderNodes[zoneId] = {hipIdx, kneeIdx, footIdx};
        }

        m->finalize();
        if (!render::uploadModel(device, *m)) {
            return {};
        }
        out.model = std::move(m);
        return out;
    }

    // Builds a strictly closed, watertight, manifold CCW SplitMesh box centered at origin.
    // Every edge is shared exactly twice by position (exact identical corner coordinates).
    static geometry::fracture::SplitMesh buildWatertightBoxSplitMesh(float width,
                                                                     float height,
                                                                     float depth,
                                                                     float uvTile = 1.0f,
                                                                     uint32_t exteriorMaterialSlot = 0u) {
        using namespace geometry::fracture;
        SplitMesh mesh;
        const float hx = width * 0.5f;
        const float hy = height * 0.5f;
        const float hz = depth * 0.5f;

        auto addFace = [&](Vec3f a, Vec3f b, Vec3f c, Vec3f d, Vec3f n, Vec4f tan, float uS, float vS) {
            const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
            const Vec3f pts[4] = {a, b, c, d};
            const Vec2f uvs[4] = {{0.0f, 0.0f}, {uS, 0.0f}, {uS, vS}, {0.0f, vS}};
            for (int i = 0; i < 4; ++i) {
                SplitVertex v{};
                v.pos = pts[i];
                v.normal = n;
                v.uv = uvs[i];
                v.tangent = tan;
                v.color = 0xffffffffu;
                v.flags = kSplitVertexExterior;
                mesh.vertices.push_back(v);
            }
            mesh.indices.push_back(base + 0u); mesh.indices.push_back(base + 1u); mesh.indices.push_back(base + 2u);
            mesh.indices.push_back(base + 0u); mesh.indices.push_back(base + 2u); mesh.indices.push_back(base + 3u);
            mesh.triMaterialSlots.push_back(exteriorMaterialSlot);
            mesh.triMaterialSlots.push_back(exteriorMaterialSlot);
            mesh.triIsCap.push_back(0u);
            mesh.triIsCap.push_back(0u);
        };

        // +Y, -Y, +Z, -Z, +X, -X (strictly outward CCW)
        addFace({-hx,  hy, -hz}, {-hx,  hy,  hz}, { hx,  hy,  hz}, { hx,  hy, -hz}, {0.f,  1.f, 0.f}, {1.f, 0.f, 0.f, 1.f}, width * uvTile, depth * uvTile);
        addFace({-hx, -hy,  hz}, {-hx, -hy, -hz}, { hx, -hy, -hz}, { hx, -hy,  hz}, {0.f, -1.f, 0.f}, {1.f, 0.f, 0.f, 1.f}, width * uvTile, depth * uvTile);
        addFace({-hx, -hy,  hz}, { hx, -hy,  hz}, { hx,  hy,  hz}, {-hx,  hy,  hz}, {0.f,  0.f, 1.f}, {1.f, 0.f, 0.f, 1.f}, width * uvTile, height * uvTile);
        addFace({ hx, -hy, -hz}, {-hx, -hy, -hz}, {-hx,  hy, -hz}, { hx,  hy, -hz}, {0.f,  0.f,-1.f}, {-1.f, 0.f, 0.f, 1.f}, width * uvTile, height * uvTile);
        addFace({ hx, -hy,  hz}, { hx, -hy, -hz}, { hx,  hy, -hz}, { hx,  hy,  hz}, {1.f,  0.f, 0.f}, {0.f, 0.f, -1.f, 1.f}, depth * uvTile, height * uvTile);
        addFace({-hx, -hy, -hz}, {-hx, -hy,  hz}, {-hx,  hy,  hz}, {-hx,  hy, -hz}, {-1.f, 0.f, 0.f}, {0.f, 0.f, 1.f, 1.f}, depth * uvTile, height * uvTile);
        return mesh;
    }

    // Tempered glass pane SplitMesh matching RangeBayLayout::kBayBGlassSize (1.65m x 1.40m,
    // thickness >= 0.030m so Box3D half-extent >= 0.015m for GJK/EPA stability).
    static geometry::fracture::SplitMesh buildTemperedGlassPaneSplitMesh(float width = 1.65f,
                                                                         float height = 1.40f,
                                                                         float thickness = 0.030f) {
        return buildWatertightBoxSplitMesh(width, height, thickness, 0.8f, 0u);
    }

    // Destructible concrete wall SplitMesh matching RangeBayLayout::kBayBWallSize (1.80m x 2.00m x 0.26m).
    static geometry::fracture::SplitMesh buildDestructibleWallSplitMesh(float width = 1.80f,
                                                                        float height = 2.00f,
                                                                        float thickness = 0.26f) {
        return buildWatertightBoxSplitMesh(width, height, thickness, 1.1f, 0u);
    }

    // Steel mounting frame surrounding a Tempered Glass Pane (remains standing when pane shatters).
    static std::unique_ptr<render::Model> buildGlassPaneFrameModel(gfx::Device& device,
                                                                   const SchismMaterialBank& bank,
                                                                   float paneWidth = 1.65f,
                                                                   float paneHeight = 1.40f,
                                                                   float frameThick = 0.08f,
                                                                   float frameDepth = 0.14f) {
        using U = ProceduralPbrUtil;
        auto m = std::make_unique<render::Model>();
        m->path = "prop/glass_pane_frame";
        m->meshes.push_back({"glass_pane_frame"});
        const int frameMat = bank.bindMaterial(*m, SchismMaterialId::MechFrame);
        const float hw = paneWidth * 0.5f + frameThick * 0.5f;
        const float hh = paneHeight * 0.5f + frameThick * 0.5f;
        U::appendBoxPrimitive(*m, 0, frameMat, {-hw, 0.0f, 0.0f}, {frameThick, paneHeight + frameThick * 2.0f, frameDepth}, 1.5f);
        U::appendBoxPrimitive(*m, 0, frameMat, { hw, 0.0f, 0.0f}, {frameThick, paneHeight + frameThick * 2.0f, frameDepth}, 1.5f);
        U::appendBoxPrimitive(*m, 0, frameMat, {0.0f,  hh, 0.0f}, {paneWidth, frameThick, frameDepth}, 1.5f);
        U::appendBoxPrimitive(*m, 0, frameMat, {0.0f, -hh, 0.0f}, {paneWidth + frameThick * 2.6f, frameThick * 1.4f, frameDepth * 2.4f}, 1.5f);
        return U::finalizeSingleNodeModel(device, std::move(m));
    }
};

} // namespace aiverse::demo::anatomy_fps
