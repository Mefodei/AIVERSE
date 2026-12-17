#pragma once
// Scene rendering, Prisma HDR/PhysicalSky setup, startup pipeline prewarming
// (Renderer3D::warmModelPipelinesChecked), post-warmup CPU frame-time telemetry
// (Renderer3D::renderSections), FX mesh management, and HUD dispatch.

#include "DemoSceneState.h"
#include "FractureMeshAdapter.h"
#include "OrganicGoreMeshes.h"
#include "RangeTargetSpawner.h"
#include "SchismMaterialBank.h"
#include "SofArenaLevel.h"
#include "SpasArmoryController.h"
#include "SpasDemoHud.h"
#include "engine/platform/Platform.h"
#include "engine/render/ImGuiLayer.h"
#include "engine/render/Prisma.h"
#include "engine/render/Renderer3D.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

class DemoSceneRenderer final {
public:
    static constexpr float kEyeHeight = 1.62f;
    static constexpr uint32_t kWarmupTelemetryFrameCutoff = 30u;

    bool init(gfx::Device& device, const std::string& uiFontPath, std::string& outErr) {
        if (!renderer_.init(device)) {
            outErr = "Failed to initialize Renderer3D on this GPU device.";
            return false;
        }
        renderer_.setMaterialQuality(render::MaterialQuality::High);
        renderer_.setShadowQuality(render::ShadowQuality::High);

        prismaReady_ = prisma_.init(device);
        if (prismaReady_) {
            render::PrismaSettings ps;
            ps.enabled = true;
            ps.hdr = render::HdrMode::On;
            prisma_.setQuality(render::PrismaQuality::High);
            prisma_.setSettings(ps);
            prisma_.setEnabled(true);
        }

        uiReady_ = ui_.init(device, uiFontPath.empty() ? nullptr : uiFontPath.c_str(), 15.0f);
        materialBank_.init(device);
        goreAssets_.init(device, materialBank_);
        buildFxMeshes(device);
        return true;
    }

    void shutdown(gfx::Device& device) {
        goreAssets_.shutdown(device);
        materialBank_.shutdown(device);
        destroyMesh(device, armorVestMesh_);
        destroyMesh(device, armorShardMesh_);
        destroyMesh(device, bloodMesh_);
        destroyMesh(device, sparkMesh_);
        destroyMesh(device, grenadeMesh_);
        destroyMesh(device, blastMesh_);
        if (prismaReady_) { prisma_.shutdown(); prismaReady_ = false; }
        if (uiReady_) { ui_.shutdown(); uiReady_ = false; }
        renderer_.shutdown();
    }

    void warmStartupPipelines(const SofArenaLevel& level,
                              const SpasArmoryController& armory,
                              const RangeWorldEntities& world) {
        render::Renderer3D::PipelineWarmVariants wv;
        wv.surfaceGBuffer = prismaReady_;
        renderer_.setPipelineWarmVariants(wv);
        // Demo uses non-instanced, non-fading, non-outlined model draws; skip unused
        // upstream warm permutations to keep cold Vulkan startup fast.
        render::Renderer3D::PipelineWarmForms forms;
        forms.instanced = false;
        forms.fades = false;
        forms.outline = false;
        forms.receiverPasses = false;

        std::vector<const render::Model*> models;
        models.reserve(48u);
        level.collectWarmupModels(models);
        goreAssets_.collectWarmupModels(models);
        armory.collectWarmupModels(models);
        for (const auto& m : world.mechs) if (m && m->warmupModel()) models.push_back(m->warmupModel());
        for (const auto& s : world.spiders) if (s && s->warmupModel()) models.push_back(s->warmupModel());
        for (const auto& p : world.props) {
            if (p && p->warmupModel()) models.push_back(p->warmupModel());
            if (p && p->warmupFrameModel()) models.push_back(p->warmupFrameModel());
        }
        for (const render::Model* m : models) if (m) (void)renderer_.warmModelPipelinesChecked(*m, nullptr, forms);
        for (const auto& h : world.humanoids) {
            if (h && h->modelBundle() && h->modelBundle()->asset.head) {
                (void)renderer_.warmModelPipelinesChecked(*h->modelBundle()->asset.head, &h->modelBundle()->materials, forms);
                if (h->modelBundle()->asset.hair) (void)renderer_.warmModelPipelinesChecked(*h->modelBundle()->asset.hair, nullptr, forms);
            }
        }
    }

    render::Renderer3D& renderer() noexcept { return renderer_; }
    render::ImGuiLayer& ui() noexcept { return ui_; }
    bool uiReady() const noexcept { return uiReady_; }
    const SchismMaterialBank& materialBank() const noexcept { return materialBank_; }
    const OrganicGoreMeshSet& goreAssets() const noexcept { return goreAssets_; }
    double warmupCpuMs() const noexcept { return warmupCpuMs_; }
    double lastFrameCpuMs() const noexcept { return lastFrameCpuMs_; }
    std::size_t postWarmupSampleCount() const noexcept { return postWarmupMs_.size(); }

    double postWarmupMedianMs() const {
        if (postWarmupMs_.empty()) return lastFrameCpuMs_;
        std::vector<double> s = postWarmupMs_;
        std::sort(s.begin(), s.end());
        return s[s.size() / 2u];
    }

    double postWarmupP95Ms() const {
        if (postWarmupMs_.empty()) return lastFrameCpuMs_;
        std::vector<double> s = postWarmupMs_;
        std::sort(s.begin(), s.end());
        return s[std::min(s.size() - 1u, (s.size() * 95u) / 100u)];
    }

    SpasHudOutput renderFrame(gfx::Device& device, float dt, double elapsedSec,
                              const render::float3& playerPos, const render::quat& camRot,
                              const SofArenaLevel& level, const SpasArmoryController& armory,
                              const SchismProfileSet& profiles, const DemoWorldConfig& cfg,
                              bool gameplayActive, const SchismPhysicsWorld& physWorld,
                              SchismGpuRetirementManager& retirement, RangeWorldEntities& world,
                              SpasAudioSystem& audio, DemoRuntimeTelemetry& telemetry,
                              SpasHudState& ioHudState) {
        retirement.collectAtFrameBoundary(device);

        const render::float3 eyePos{playerPos.x, playerPos.y + kEyeHeight, playerPos.z};
        render::Camera3D cam;
        cam.zNear = 0.08f; cam.zFar = 160.0f; cam.fovY = 1.12f * armory.fovMultiplier();
        cam.setPose(eyePos, camRot);

        renderer_.beginScene(cam, platform::framebufferWidth(), platform::framebufferHeight());
        level.applyLighting(renderer_, prismaReady_ ? &prisma_ : nullptr, cfg.atmosphere, elapsedSec,
                            armory.worldMuzzlePosition(eyePos, camRot), armory.muzzleLightStrength());
        drawArenaAndPools(level, world);
        drawTargetsAndProps(device, profiles, cfg.showHitboxes, world);
        drawDebrisAndParticles(world);
        armory.draw(renderer_, eyePos, camRot);

        gfx::PassDesc pass;
        pass.clearColor[0] = 0.25f; pass.clearColor[1] = 0.36f; pass.clearColor[2] = 0.52f;
        renderer_.render(pass, prismaReady_ ? static_cast<render::PostProcess*>(&prisma_) : nullptr);
        if (prismaReady_) {
            renderer_.resolvePrisma();
            if (prisma_.stats().physicalSkyEncoded) telemetry.skyEncoded = true;
        }
        recordFrameTiming(telemetry.frameIndex);

        SpasHudOutput hudOut{};
        if (uiReady_) {
            hudOut = renderHudOverlay(dt, playerPos, armory, profiles, cfg, gameplayActive,
                                      physWorld, world, audio, telemetry, ioHudState);
        }
        device.endPass();
        return hudOut;
    }

private:
    void drawArenaAndPools(const SofArenaLevel& level, const RangeWorldEntities& world) {
        level.draw(renderer_);
        if (goreAssets_.bloodPoolModel) {
            for (const auto& pool : world.bloodPools) {
                render::ModelDraw pd;
                pd.model = goreAssets_.bloodPoolModel.get();
                pd.world = render::mat4::translate(pool.pos) * render::mat4::rotateY(pool.yaw) *
                           render::mat4::scale({pool.currentRadius, 1.0f, pool.currentRadius * 0.90f});
                renderer_.drawModel(pd);
            }
        }
        world.splatters.draw(renderer_, goreAssets_);
    }

    void drawTargetsAndProps(gfx::Device& device, const SchismProfileSet& profiles,
                             bool showHitboxes, RangeWorldEntities& world) {
        const EnemyOverlayMeshes overlays{
            goreAssets_.stumpFleshModel.get(), goreAssets_.stumpBoneModel.get(),
            goreAssets_.exposedRibsModel.get(), goreAssets_.bulletHoleModel.get(),
            goreAssets_.exitWoundModel.get(), goreAssets_.cavityPlugModel.get(),
            &armorVestMesh_
        };
        for (auto& h : world.humanoids) {
            if (!h) continue;
            h->draw(device, renderer_, profiles.humanoidEffective, overlays);
            if (showHitboxes) h->drawHitboxes(renderer_);
        }
        for (const auto& m : world.mechs) {
            if (!m) continue;
            m->draw(renderer_, goreAssets_);
            if (showHitboxes) m->drawHitboxes(renderer_);
        }
        for (const auto& s : world.spiders) {
            if (!s) continue;
            s->draw(renderer_, goreAssets_);
            if (showHitboxes) s->drawHitboxes(renderer_);
        }
        for (const auto& p : world.props) {
            if (!p) continue;
            p->draw(renderer_);
            if (showHitboxes) p->drawHitboxes(renderer_);
        }
    }

    void drawDebrisAndParticles(const RangeWorldEntities& world) {
        using namespace render;
        for (const auto& piece : world.pieces) {
            const mat4 pieceW = mat4::translate(piece.pos) * mat4::rotateY(piece.rot.y) *
                                mat4::rotateX(piece.rot.x) * mat4::rotateZ(piece.rot.z);
            if ((piece.pieceKind == 0 || piece.pieceKind == 3) && piece.bundle && piece.bundle->asset.head) {
                ModelDraw limbDraw;
                limbDraw.model = piece.bundle->asset.head.get();
                limbDraw.world = pieceW;
                limbDraw.nodeWorld = &piece.localNodeMatrices;
                limbDraw.materials = &piece.bundle->materials;
                if (!piece.nodeMask.empty()) limbDraw.nodeMask = &piece.nodeMask;
                if (!piece.frozenPose.empty()) limbDraw.pose = &piece.frozenPose;
                renderer_.drawModel(limbDraw);
                if (piece.includeHair && piece.bundle->asset.hair) {
                    ModelDraw hd;
                    hd.model = piece.bundle->asset.hair.get();
                    hd.world = pieceW * piece.hairLocalMatrix;
                    renderer_.drawModel(hd);
                }
                if (goreAssets_.stumpFleshModel) {
                    ModelDraw cd;
                    cd.model = goreAssets_.stumpFleshModel.get();
                    cd.world = pieceW * mat4::translate(piece.cutCapLocalPos) *
                               mat4::scale({piece.cutCapRadius * 0.78f, piece.cutCapRadius * 0.65f, piece.cutCapRadius * 0.78f});
                    renderer_.drawModel(cd);
                }
                if (piece.pieceKind == 0 && goreAssets_.stumpBoneModel) {
                    ModelDraw bd;
                    bd.model = goreAssets_.stumpBoneModel.get();
                    bd.world = pieceW * mat4::translate(piece.cutCapLocalPos) *
                               mat4::scale({piece.cutCapRadius * 0.30f, piece.cutCapRadius * 1.05f, piece.cutCapRadius * 0.30f});
                    renderer_.drawModel(bd);
                }
            } else if (piece.pieceKind == 2) {
                renderer_.drawMesh(armorShardMesh_, pieceW * mat4::scale(piece.gibScale), {1, 1, 1, 1}, 0, 0.48f, 0.0f);
            } else if (!goreAssets_.gibModels.empty()) {
                const auto& gib = goreAssets_.gibModels[static_cast<std::size_t>(piece.gibVariant) % goreAssets_.gibModels.size()];
                if (gib) {
                    ModelDraw gd;
                    gd.model = gib.get();
                    gd.world = pieceW * mat4::scale(piece.gibScale);
                    renderer_.drawModel(gd);
                }
            }
        }
        for (const auto& p : world.particles) {
            renderer_.drawMesh(bloodMesh_, orientDroplet(p.pos, p.vel, p.size * 0.72f),
                               {0.28f, 0.007f, 0.008f, 1.0f}, kDrawNoCastShadow, 0.16f, 0.0f);
        }
        for (const auto& s : world.sparks) {
            renderer_.drawMesh(sparkMesh_, orientDroplet(s.pos, s.vel, 0.0055f),
                               {1.0f, 0.84f, 0.42f, 1.0f}, kDrawNoCastShadow | kDrawUnlit, 0.0f, 3.2f);
        }
        for (const auto& g : world.grenades) {
            renderer_.drawMesh(grenadeMesh_, mat4::translate(g.pos), {1, 1, 1, 1}, 0, 0.45f, 0.0f);
        }
        for (const auto& bf : world.blastFlashes) {
            const float u = bf.age / bf.maxAge, rad = 0.4f + u * 2.4f;
            renderer_.drawMesh(blastMesh_, mat4::translate(bf.pos) * mat4::scale({rad, rad, rad}),
                               {1.0f, 0.62f, 0.18f, 1.0f}, kDrawNoCastShadow | kDrawUnlit, 0.0f, (1.0f - u) * 3.5f);
        }
    }

    void recordFrameTiming(uint32_t frameIndex) {
        double totalCpuMs = 0.0;
        for (const auto& sec : renderer_.renderSections()) totalCpuMs += sec.ms;
        lastFrameCpuMs_ = totalCpuMs;
        if (frameIndex == 1u) warmupCpuMs_ = totalCpuMs;
        else if (frameIndex > kWarmupTelemetryFrameCutoff) postWarmupMs_.push_back(totalCpuMs);
    }

    SpasHudOutput renderHudOverlay(float dt, const render::float3& playerPos,
                                   const SpasArmoryController& armory, const SchismProfileSet& profiles,
                                   const DemoWorldConfig& cfg, bool gameplayActive,
                                   const SchismPhysicsWorld& physWorld, const RangeWorldEntities& world,
                                   SpasAudioSystem& audio, const DemoRuntimeTelemetry& telemetry,
                                   SpasHudState& ioHud) {
        const NearestTargetSnapshot nearest = RangeTargetSpawner::findNearestTarget(world, playerPos);
        ioHud.gameplayActive = gameplayActive;
        ioHud.infiniteAmmo = cfg.infiniteAmmo;
        ioHud.showHitboxes = cfg.showHitboxes;
        ioHud.slowMo = cfg.slowMo;
        ioHud.gore = cfg.gore;
        ioHud.selectedArchetype = cfg.selectedVividArchetype;
        ioHud.enemyBehavior = cfg.enemyBehavior;
        ioHud.atmosphere = cfg.atmosphere;
        ioHud.useArmoryState = true;
        ioHud.activeWeapon = armory.activeWeapon();
        ioHud.ammoInMag = armory.currentAmmo();
        ioHud.ammoCapacity = armory.currentMagCapacity();
        ioHud.shells = armory.currentAmmo();
        ioHud.reloading = armory.reloading();
        ioHud.slicerRollDeg = armory.slicerRollDeg();
        ioHud.spawnTargetKind = cfg.spawnTargetKind;
        ioHud.realActorsActive = !world.humanoids.empty() && world.humanoids.front()->isSkinnedActor();
        ioHud.realMocapActive = !world.humanoids.empty() && world.humanoids.front()->hasMocapWalk();
        ioHud.realWeaponModel = armory.hasPbrModels();
        ioHud.enemyCount = world.humanoids.size() + world.mechs.size() + world.spiders.size();
        ioHud.propCount = world.props.size();
        ioHud.pieceCount = world.pieces.size() + physWorld.dynamicShardCount();
        ioHud.poolCount = world.bloodPools.size() + world.splatters.count();
        ioHud.cumulativeWounds = telemetry.totalWoundsRecorded;
        ioHud.lastHitSummary = &telemetry.lastHitSummary;
        ioHud.activeProfile = &profiles.humanoidEffective;
        ioHud.nearestEnemy = world.humanoids.empty() ? nullptr : world.humanoids.front().get();
        ioHud.nearestTargetStatus = nearest.valid ? &nearest.status : nullptr;
        ioHud.nearestTargetBody = nearest.valid ? nearest.body : nullptr;
        ioHud.nearestTargetProfile = nearest.valid ? nearest.profile : nullptr;
        ioHud.audio = &audio;
        return drawSpasDemoHud(ui_, dt, ioHud);
    }

    static render::mat4 orientDroplet(render::float3 pos, render::float3 vel, float size) noexcept {
        using namespace render;
        const float speed = length(vel);
        if (speed < 0.15f) return mat4::translate(pos) * mat4::scale({size * 1.15f, size * 0.40f, size * 1.15f});
        const float3 z = vel * (1.0f / speed);
        const float3 upRef = std::abs(z.y) < 0.9f ? float3{0, 1, 0} : float3{1, 0, 0};
        const float3 x = normalize(cross(upRef, z)), y = cross(z, x);
        mat4 basis = mat4::identity();
        basis.m[0] = x.x; basis.m[1] = x.y; basis.m[2] = x.z;
        basis.m[4] = y.x; basis.m[5] = y.y; basis.m[6] = y.z;
        basis.m[8] = z.x; basis.m[9] = z.y; basis.m[10] = z.z;
        basis.m[12] = pos.x; basis.m[13] = pos.y; basis.m[14] = pos.z;
        return basis * mat4::scale({size * 0.72f, size * 0.72f, size * std::clamp(1.2f + speed * 0.55f, 1.2f, 3.2f)});
    }

    static void destroyMesh(gfx::Device& device, render::Mesh& m) {
        if (m.vb.valid()) device.destroyBuffer(m.vb);
        if (m.ib.valid()) device.destroyBuffer(m.ib);
        m = {};
    }

    void buildFxMeshes(gfx::Device& device) {
        using namespace render;
        MeshBuilder vest;
        const uint32_t dark = rgba(36, 40, 44), mid = rgba(52, 58, 64), tan = rgba(138, 122, 88);
        vest.color(dark).box({0.0f, 0.01f, 0.118f}, {0.255f, 0.295f, 0.036f});
        vest.color(dark).box({0.0f, 0.01f, -0.108f}, {0.255f, 0.295f, 0.036f});
        vest.color(mid).box({-0.145f, -0.045f, 0.005f}, {0.038f, 0.165f, 0.225f});
        vest.color(mid).box({ 0.145f, -0.045f, 0.005f}, {0.038f, 0.165f, 0.225f});
        vest.color(mid).box({-0.068f, -0.065f, 0.146f}, {0.072f, 0.095f, 0.032f});
        vest.color(mid).box({ 0.068f, -0.065f, 0.146f}, {0.072f, 0.095f, 0.032f});
        vest.color(mid).box({-0.098f,  0.172f, 0.005f}, {0.052f, 0.036f, 0.235f});
        vest.color(mid).box({ 0.098f,  0.172f, 0.005f}, {0.052f, 0.036f, 0.235f});
        vest.color(tan).box({0.0f, 0.090f, 0.140f}, {0.115f, 0.038f, 0.014f});
        armorVestMesh_ = vest.upload(device);

        MeshBuilder shard;
        shard.color(rgba(44, 48, 54)).box({0.0f, 0.0f, 0.0f}, {1.25f, 0.55f, 1.05f});
        shard.color(rgba(78, 82, 88)).box({0.35f, 0.12f, 0.25f}, {0.55f, 0.40f, 0.55f});
        armorShardMesh_ = shard.upload(device);

        MeshBuilder blood; blood.color(rgba(255, 255, 255)).sphere({0, 0, 0}, 1.0f, 6, 8);
        bloodMesh_ = blood.upload(device);
        MeshBuilder spark; spark.color(rgba(255, 230, 120)).sphere({0, 0, 0}, 1.0f, 6, 8);
        sparkMesh_ = spark.upload(device);
        MeshBuilder gren;
        gren.color(rgba(52, 72, 46)).sphere({0, 0, 0}, 0.07f, 10, 12);
        gren.color(rgba(165, 165, 155)).box({0.0f, 0.075f, 0.0f}, {0.032f, 0.032f, 0.032f});
        grenadeMesh_ = gren.upload(device);
        MeshBuilder blast; blast.color(rgba(255, 168, 52)).sphere({0, 0, 0}, 1.0f, 10, 14);
        blastMesh_ = blast.upload(device);
    }

    render::Renderer3D renderer_;
    render::Prisma prisma_;
    bool prismaReady_ = false;
    render::ImGuiLayer ui_;
    bool uiReady_ = false;
    SchismMaterialBank materialBank_;
    OrganicGoreMeshSet goreAssets_;
    render::Mesh armorVestMesh_{}, armorShardMesh_{}, bloodMesh_{}, sparkMesh_{}, grenadeMesh_{}, blastMesh_{};
    double warmupCpuMs_ = 0.0;
    double lastFrameCpuMs_ = 0.0;
    std::vector<double> postWarmupMs_;
};

} // namespace aiverse::demo::anatomy_fps
