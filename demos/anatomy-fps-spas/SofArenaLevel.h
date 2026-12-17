#pragma once
// 4-bay tactical showcase yard for the Schism anatomy & mesh-split FPS demo.
// Runtime lighting/atmosphere, static-packet-cached rendering, pipeline-warmup model
// collection, solid AABB collision, and raycast queries.

#include "SofArenaBuilder.h"
#include "engine/render/Prisma.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

enum class YardAtmosphere : int {
    Daylight = 0,
    GoldenDusk = 1,
    NightFloodlights = 2
};

struct RaySolidHit {
    bool hit = false;
    float distance = 0.0f;
    render::float3 point{};
    render::float3 normal{0.0f, 1.0f, 0.0f};
    bool metallic = false;
};

class SofArenaLevel final {
public:
    static constexpr float kYardMinX = SofArenaBuilder::kYardMinX;
    static constexpr float kYardMaxX = SofArenaBuilder::kYardMaxX;
    static constexpr float kYardMinZ = SofArenaBuilder::kYardMinZ;
    static constexpr float kYardMaxZ = SofArenaBuilder::kYardMaxZ;

    bool init(gfx::Device& device, const std::string& stylesDir) {
        SofArenaBuilder::buildAll(device, stylesDir, scene_);
        return true;
    }

    void shutdown(gfx::Device& device) {
        if (scene_.groundModel) {
            render::releaseModel(device, *scene_.groundModel);
            scene_.groundModel.reset();
        }
        if (scene_.propsModel) {
            render::releaseModel(device, *scene_.propsModel);
            scene_.propsModel.reset();
        }
        for (auto& b : scene_.buildings) {
            if (b.model) {
                render::releaseModel(device, *b.model);
            }
        }
        scene_.buildings.clear();
        for (auto& tm : scene_.treeModels) {
            if (tm) {
                render::releaseModel(device, *tm);
            }
        }
        scene_.treeModels.clear();
        scene_.treePlacements.clear();
        destroyMesh(scene_.lampFixturesMesh, device);
        destroyMesh(scene_.lampBulbsMesh, device);
        destroyMesh(scene_.markingsMesh, device);
        scene_.solids.clear();
    }

    void collectWarmupModels(std::vector<const render::Model*>& out) const {
        if (scene_.groundModel) out.push_back(scene_.groundModel.get());
        if (scene_.propsModel) out.push_back(scene_.propsModel.get());
        for (const auto& b : scene_.buildings) {
            if (b.model) out.push_back(b.model.get());
        }
        for (const auto& tm : scene_.treeModels) {
            if (tm) out.push_back(tm.get());
        }
    }

    void applyLighting(render::Renderer3D& renderer,
                       render::Prisma* prisma,
                       YardAtmosphere atmosphere,
                       double elapsedSec,
                       const render::float3& muzzleLightPos,
                       float muzzleLightStrength) const {
        using namespace render;
        Lighting& l = renderer.lighting;
        l = Lighting{};
        l.tonemap = true;
        l.shadowContactHardening = false;
        l.shadowSoftness = 0.055f;

        PhysicalSkySettings sky;
        sky.enabled = true;
        sky.clouds = true;
        sky.godRays = true;

        float lampIntensity = 0.35f;
        float3 lampColor{1.0f, 0.90f, 0.74f};

        if (atmosphere == YardAtmosphere::Daylight) {
            l.sunDir = normalize({-0.42f, 0.56f, 0.71f});
            l.sunColor = {1.0f, 0.96f, 0.89f};
            l.sunIntensity = 1.28f;
            l.skyColor = {0.42f, 0.54f, 0.72f};
            l.groundColor = {0.26f, 0.25f, 0.23f};
            l.fogColor = {0.58f, 0.68f, 0.80f};
            l.fogDensity = 0.0038f;
            sky.coverage = 0.48f;
            sky.cloudBase = 1100.0f;
            sky.cloudThickness = 1400.0f;
            sky.cloudScale = 2200.0f;
            sky.rayleigh = 1.2f;
            sky.mie = 1.1f;
            sky.sunRadiance = 24.0f;
            sky.haze = 0.000018f;
            lampIntensity = 0.40f;
        } else if (atmosphere == YardAtmosphere::GoldenDusk) {
            l.sunDir = normalize({-0.55f, 0.16f, 0.82f});
            l.sunColor = {1.0f, 0.62f, 0.30f};
            l.sunIntensity = 1.22f;
            l.skyColor = {0.32f, 0.25f, 0.34f};
            l.groundColor = {0.18f, 0.14f, 0.12f};
            l.fogColor = {0.54f, 0.35f, 0.24f};
            l.fogDensity = 0.0060f;
            sky.coverage = 0.54f;
            sky.cloudBase = 1050.0f;
            sky.cloudThickness = 1500.0f;
            sky.cloudScale = 2200.0f;
            sky.rayleigh = 1.35f;
            sky.mie = 1.6f;
            sky.sunRadiance = 22.0f;
            sky.haze = 0.000042f;
            lampIntensity = 1.75f;
            lampColor = {1.0f, 0.80f, 0.50f};
        } else {
            l.sunDir = normalize({0.35f, -0.32f, 0.88f});
            l.sunColor = {0.42f, 0.56f, 0.82f};
            l.sunIntensity = 0.22f;
            l.skyColor = {0.11f, 0.15f, 0.24f};
            l.groundColor = {0.06f, 0.07f, 0.09f};
            l.fogColor = {0.07f, 0.09f, 0.14f};
            l.fogDensity = 0.0090f;
            sky.coverage = 0.30f;
            sky.stars = true;
            sky.moon = true;
            sky.moonPhase = 0.46f;
            sky.moonSize = 3.2f;
            sky.moonBrightness = 2.4f;
            sky.starBrightness = 1.8f;
            sky.nightGlow = 1.4f;
            lampIntensity = 3.2f;
            lampColor = {1.0f, 0.86f, 0.62f};
        }

        if (prisma) {
            prisma->setPhysicalSky(sky);
            prisma->setPhysicalSkyTime(elapsedSec * 0.35 + 18.0);
        }

        renderer.setShadowBounds({-22.0f, -0.5f, -18.0f}, {22.0f, 16.0f, 24.0f});
        renderer.lights.setQuality(LightQuality::High);

        const float3 lampPositions[4] = {
            {-11.2f, 5.7f, -4.8f},
            { 11.2f, 5.7f, -4.8f},
            {-11.2f, 5.7f,  8.8f},
            { 11.2f, 5.7f,  8.8f}
        };
        for (int i = 0; i < 4; ++i) {
            PointLight pl;
            pl.pos = lampPositions[i];
            pl.radius = 22.0f;
            pl.color = lampColor;
            pl.intensity = lampIntensity;
            pl.key = static_cast<uint32_t>(0xA100 + i);
            renderer.lights.add(pl);
        }

        PointLight targetFill;
        targetFill.pos = {0.0f, 4.8f, 1.5f};
        targetFill.radius = 16.0f;
        targetFill.color = {0.96f, 0.94f, 0.90f};
        targetFill.intensity = (atmosphere == YardAtmosphere::NightFloodlights) ? 2.4f : 0.75f;
        targetFill.key = 0xA110u;
        renderer.lights.add(targetFill);

        if (muzzleLightStrength > 0.01f) {
            PointLight flash;
            flash.pos = muzzleLightPos;
            flash.radius = 11.0f;
            flash.color = {1.0f, 0.72f, 0.32f};
            flash.intensity = 4.2f * muzzleLightStrength;
            flash.key = 0xA120u;
            renderer.lights.add(flash);
        }
    }

    // Uses kDrawStatic + stable persistentId + staticPacketRevision so Renderer3D caches static packets.
    void draw(render::Renderer3D& renderer) const {
        using namespace render;
        if (scene_.groundModel) {
            ModelDraw md;
            md.model = scene_.groundModel.get();
            md.world = mat4::identity();
            md.flags = kDrawStatic;
            md.persistentId = 0x50F001ull;
            md.staticPacketRevision = 1u;
            renderer.drawModel(md);
        }
        if (scene_.propsModel) {
            ModelDraw md;
            md.model = scene_.propsModel.get();
            md.world = mat4::identity();
            md.flags = kDrawStatic;
            md.persistentId = 0x50F002ull;
            md.staticPacketRevision = 1u;
            renderer.drawModel(md);
        }
        for (std::size_t i = 0; i < scene_.buildings.size(); ++i) {
            const auto& b = scene_.buildings[i];
            if (!b.model) {
                continue;
            }
            ModelDraw md;
            md.model = b.model.get();
            md.world = b.world;
            md.flags = kDrawStatic;
            md.persistentId = 0x50F100ull + static_cast<uint64_t>(i);
            md.staticPacketRevision = 1u;
            renderer.drawModel(md);
        }
        for (std::size_t i = 0; i < scene_.treePlacements.size(); ++i) {
            const auto& tp = scene_.treePlacements[i];
            if (tp.modelIndex >= scene_.treeModels.size() || !scene_.treeModels[tp.modelIndex]) {
                continue;
            }
            ModelDraw md;
            md.model = scene_.treeModels[tp.modelIndex].get();
            md.world = tp.world;
            md.flags = kDrawStatic;
            md.persistentId = 0x50F200ull + static_cast<uint64_t>(i);
            md.staticPacketRevision = 1u;
            renderer.drawModel(md);
        }

        renderer.drawMesh(scene_.markingsMesh, mat4::identity(), {1, 1, 1, 1},
                          kDrawStatic | kDrawNoCastShadow, 0.1f, 0.0f);
        renderer.drawMesh(scene_.lampFixturesMesh, mat4::identity(), {1, 1, 1, 1},
                          kDrawStatic, 0.45f, 0.0f);
        renderer.drawMesh(scene_.lampBulbsMesh, mat4::identity(), {1.0f, 0.94f, 0.78f, 1.0f},
                          kDrawStatic | kDrawUnlit | kDrawNoCastShadow, 0.0f, 2.2f);
    }

    render::float3 clampAndSlideXZ(render::float3 pos, float radius) const noexcept {
        pos.x = std::clamp(pos.x, kYardMinX + radius, kYardMaxX - radius);
        pos.z = std::clamp(pos.z, kYardMinZ + radius, kYardMaxZ - radius);

        for (int pass = 0; pass < 2; ++pass) {
            for (const auto& box : scene_.solids) {
                if (box.maxPt.y < 0.25f) {
                    continue;
                }
                const float cx = std::clamp(pos.x, box.minPt.x, box.maxPt.x);
                const float cz = std::clamp(pos.z, box.minPt.z, box.maxPt.z);
                const float dx = pos.x - cx;
                const float dz = pos.z - cz;
                const float distSq = dx * dx + dz * dz;
                if (distSq < radius * radius) {
                    if (distSq > 1e-6f) {
                        const float d = std::sqrt(distSq);
                        const float push = radius - d;
                        pos.x += (dx / d) * push;
                        pos.z += (dz / d) * push;
                    } else {
                        const float penLeft = std::abs(pos.x - box.minPt.x);
                        const float penRight = std::abs(box.maxPt.x - pos.x);
                        const float penBack = std::abs(pos.z - box.minPt.z);
                        const float penFront = std::abs(box.maxPt.z - pos.z);
                        const float m = std::min({penLeft, penRight, penBack, penFront});
                        if (m == penLeft) pos.x = box.minPt.x - radius;
                        else if (m == penRight) pos.x = box.maxPt.x + radius;
                        else if (m == penBack) pos.z = box.minPt.z - radius;
                        else pos.z = box.maxPt.z + radius;
                    }
                }
            }
        }
        return pos;
    }

    void collideFragment(render::float3& pos,
                         render::float3& vel,
                         float radius,
                         bool& bounced) const noexcept {
        bounced = false;
        if (pos.x < kYardMinX + radius) {
            pos.x = kYardMinX + radius;
            vel.x = std::abs(vel.x) * 0.42f;
            bounced = true;
        } else if (pos.x > kYardMaxX - radius) {
            pos.x = kYardMaxX - radius;
            vel.x = -std::abs(vel.x) * 0.42f;
            bounced = true;
        }
        if (pos.z < kYardMinZ + radius) {
            pos.z = kYardMinZ + radius;
            vel.z = std::abs(vel.z) * 0.42f;
            bounced = true;
        } else if (pos.z > kYardMaxZ - radius) {
            pos.z = kYardMaxZ - radius;
            vel.z = -std::abs(vel.z) * 0.42f;
            bounced = true;
        }

        for (const auto& box : scene_.solids) {
            if (pos.y - radius > box.maxPt.y || pos.y + radius < box.minPt.y) {
                continue;
            }
            const float cx = std::clamp(pos.x, box.minPt.x, box.maxPt.x);
            const float cy = std::clamp(pos.y, box.minPt.y, box.maxPt.y);
            const float cz = std::clamp(pos.z, box.minPt.z, box.maxPt.z);
            const float dx = pos.x - cx;
            const float dy = pos.y - cy;
            const float dz = pos.z - cz;
            const float distSq = dx * dx + dy * dy + dz * dz;
            if (distSq >= radius * radius) {
                continue;
            }
            if (distSq > 1e-6f) {
                const float d = std::sqrt(distSq);
                const render::float3 n{dx / d, dy / d, dz / d};
                pos += n * (radius - d);
                const float vn = render::dot(vel, n);
                if (vn < 0.0f) {
                    vel = vel - n * (1.42f * vn);
                    vel = vel * 0.72f;
                    bounced = true;
                }
            }
        }
    }

    RaySolidHit raycastSolids(const render::float3& origin,
                              const render::float3& dir,
                              float maxDist) const noexcept {
        RaySolidHit best;
        best.distance = maxDist;

        if (dir.y < -1e-5f && origin.y > 0.0f) {
            const float t = -origin.y / dir.y;
            if (t > 0.02f && t < best.distance) {
                best.hit = true;
                best.distance = t;
                best.point = origin + dir * t;
                best.normal = {0.0f, 1.0f, 0.0f};
                best.metallic = false;
            }
        }

        for (const auto& box : scene_.solids) {
            float tMin = 0.02f;
            float tMax = best.distance;
            render::float3 hitNormal{0.0f, 1.0f, 0.0f};
            bool ok = true;

            const float o[3] = {origin.x, origin.y, origin.z};
            const float d[3] = {dir.x, dir.y, dir.z};
            const float bMin[3] = {box.minPt.x, box.minPt.y, box.minPt.z};
            const float bMax[3] = {box.maxPt.x, box.maxPt.y, box.maxPt.z};

            for (int axis = 0; axis < 3; ++axis) {
                if (std::abs(d[axis]) < 1e-6f) {
                    if (o[axis] < bMin[axis] || o[axis] > bMax[axis]) {
                        ok = false;
                        break;
                    }
                    continue;
                }
                const float invD = 1.0f / d[axis];
                float t0 = (bMin[axis] - o[axis]) * invD;
                float t1 = (bMax[axis] - o[axis]) * invD;
                float sign = -1.0f;
                if (t0 > t1) {
                    std::swap(t0, t1);
                    sign = 1.0f;
                }
                if (t0 > tMin) {
                    tMin = t0;
                    hitNormal = {axis == 0 ? sign : 0.0f,
                                 axis == 1 ? sign : 0.0f,
                                 axis == 2 ? sign : 0.0f};
                }
                tMax = std::min(tMax, t1);
                if (tMin > tMax) {
                    ok = false;
                    break;
                }
            }
            if (ok && tMin < best.distance) {
                best.hit = true;
                best.distance = tMin;
                best.point = origin + dir * tMin;
                best.normal = hitNormal;
                best.metallic = box.metallic;
            }
        }
        return best;
    }

    const std::vector<SolidBox>& solids() const noexcept { return scene_.solids; }

private:
    static void destroyMesh(render::Mesh& m, gfx::Device& dev) {
        if (m.vb.valid()) dev.destroyBuffer(m.vb);
        if (m.ib.valid()) dev.destroyBuffer(m.ib);
        m = {};
    }

    SofArenaSceneData scene_;
};

} // namespace aiverse::demo::anatomy_fps
