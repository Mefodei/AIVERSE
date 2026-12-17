// Museum hall 6 shooting range for renderbench --walk (presentation host over shared engine code).
//
// Simulation: a small Simulation (60 Hz) with the shared ECS reactive targets library
// (engine/mechanics/EcsReactiveTargets.h): station pickup / put back / auto-return, trigger gate
// with the shared ammo / reload / cadence components, the shared hitscan resolution system, plate
// motion. This host only converts input (Bench::walkEvent) and rays into the hall space S, supplies the obstruction
// fraction from the walk collision (Box3D raycast) and presents the results:
//   * weapons from scene data (third-party GLBs): the held one is an arms + pistol rig played with
//     render::Animator (idle / walk / fire / reload clips); display weapons lie on the counter;
//   * SpectraFX ParticleSystem: muzzle flash, sparks on plates, dust on the backstop;
//   * ImpactMarkBuffer holes on plates (they move with the plate) and on the backstop;
//   * engine audio (procedural synth bank): shot, ricochet ting, thud, dry click, pickup, reload;
//   * crosshair and hit marker (camera-attached emissive bars), 7-segment scoreboard in the hall.
// Data: scene.json museum.halls[id == "range"].data.range (tools/renderbench/museum_rooms/range.py).
#pragma once
#include "BenchStreaming.h"   // BenchStreaming::reader: worker-safe reads under the scene folder
#include "WalkHall.h"
#include "WalkHost.h"
#include "WalkRangeContent.h"
#include "engine/audio/Audio.h"
#include "engine/fx/FxEffect.h"
#include "engine/fx/ParticleSystem.h"
#include "engine/mechanics/EcsReactiveTargets.h"
#include "engine/render/Animation.h"
#include "engine/render/ImpactMarks.h"
#include "engine/render/ProceduralMesh.h"
#include "engine/render/ModelUploadSlices.h"
#include "FrameStalls.h"
#include "engine/render/Renderer3D.h"
#include <array>
#include <future>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace aiverse::bench {

namespace range_detail {
namespace lg = aiverse::lib::mechanics;
inline Real fx(float v) { return fromQ16(int64_t(std::llround(double(v) * double(kQ16One)))); }
inline Vec3 fx3(render::float3 v) { return {fx(v.x), fx(v.y), fx(v.z)}; }
inline float fl(Real v) { return float(v.toDouble()); }
inline render::float3 fl3(Vec3 v) { return {fl(v.x), fl(v.y), fl(v.z)}; }
inline render::mat4 basis(render::float3 x, render::float3 y, render::float3 z, render::float3 p) {
    render::mat4 m;
    for (int i = 0; i < 3; ++i) {
        m.at(i, 0) = (&x.x)[i]; m.at(i, 1) = (&y.x)[i]; m.at(i, 2) = (&z.x)[i]; m.at(i, 3) = (&p.x)[i];
    }
    return m;
}
inline render::quat euler(render::float3 degrees) {
    const float k = 3.14159265f / 180.f;
    return render::qnormalize(render::quat::axisAngle({0, 1, 0}, degrees.y * k) * render::quat::axisAngle({1, 0, 0}, degrees.x * k) *
                              render::quat::axisAngle({0, 0, 1}, degrees.z * k));
}

struct TargetSpec { Vec3 base; Real width, height, thickness; uint32_t resetTicks; };
struct RangeSpec {
    std::vector<TargetSpec> targets;
    Vec3 stand{}; Real pickupRadius = Real::fromRatio(16, 10);
    Vec2 zoneMin{}, zoneMax{};
    int32_t magazine = 10, reserve = 60; uint32_t reloadTicks = 99, fireInterval = 10;
};
struct RangeIds { Entity shooter = kNullEntity; std::vector<Entity> targets; };

class RangeModule final {
public:
    explicit RangeModule(RangeSpec spec) : spec_(std::move(spec)) {}
    std::string name() const { return "museum-range"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        World& w = sim.world();
        lg::addReactiveRangeSystems(sim, "range");
        RangeIds ids;
        for (const auto& t : spec_.targets) {
            lg::ReactiveTargetComponent c;
            c.base = t.base; c.width = t.width; c.height = t.height; c.thickness = t.thickness;
            c.bullHeight = t.height * Real::fromRatio(45, 70);    // ring centre at the painted bull
            c.ringWidth = t.width / 10;
            c.resetTicks = t.resetTicks;
            const Entity e = w.create();
            w.add<lg::ReactiveTargetComponent>(e, c);
            ids.targets.push_back(e);
        }
        ids.shooter = w.create();
        w.add<lg::RangeStationInputComponent>(ids.shooter);
        lg::StationItemComponent item;
        item.stand = spec_.stand; item.pickupRadius = spec_.pickupRadius; item.zoneMin = spec_.zoneMin; item.zoneMax = spec_.zoneMax;
        w.add<lg::StationItemComponent>(ids.shooter, item);
        lg::WeaponStateComponent weapon; weapon.ammo = spec_.magazine;
        w.add<lg::WeaponStateComponent>(ids.shooter, weapon);
        lg::WeaponReloadComponent reload;
        reload.reserve = spec_.reserve; reload.magazineCapacity = spec_.magazine; reload.durationTicks = spec_.reloadTicks;
        w.add<lg::WeaponReloadComponent>(ids.shooter, reload);
        lg::WeaponParametersComponent params; params.fireInterval = spec_.fireInterval;
        w.add<lg::WeaponParametersComponent>(ids.shooter, params);
        w.setResource<RangeIds>(ids);
    }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation& sim, Hasher& h) {
        sim.world().eachExistingConst<lg::ReactiveTargetComponent>([&](Entity e, const lg::ReactiveTargetComponent& t) {
            h.u64(e.packed()); h.fx(t.pitch); h.fx(t.yaw); h.u32(uint32_t(t.phase));
        });
    }
    int result(Simulation&) { return 0; }
private:
    RangeSpec spec_;
};
}   // namespace range_detail

struct WalkRange {
    struct Weapon {
        Json cfg;
        std::string id, role;
        std::unique_ptr<render::Model> model;
        render::Animator animator;
        render::Pose pose;
        std::vector<render::mat4> world, standWorld;
        std::vector<uint8_t> hidden, standHidden, standMaterialMask;
        int idle = -1, walk = -1, fire = -1, reload = -1;
        int muzzleNode = -1;
        render::float3 muzzleOffset{0, 0, 0};   // model space (or relative to muzzleNode)
        render::mat4 stand;                     // world transform on the counter
        render::float3 viewOffset{0.0f, -0.0f, 0.0f}, viewRotation{0, 0, 0};
        float viewScale = 1, standScale = 1;
        std::string error;
    };
    struct Plate { std::unique_ptr<render::Model> model; Entity entity; float width = 0.5f, height = 0.7f; };

    bool enabled = false;
    std::string error;
    HallSpace hall;
    std::unique_ptr<Simulation> sim;
    range_detail::RangeIds ids;
    double accumulator = 0;
    std::vector<Plate> plates;
    std::vector<Weapon> weapons;
    int heldWeapon = -1;
    bool held = false, reloading = false;
    // Input from Bench::walkEvent (one-shot until consumed by a simulation tick).
    bool pendingUse = false, pendingTrigger = false, pendingReload = false;
    // Presentation.
    fx::ParticleSystem particles; bool particlesReady = false;
    int fxMuzzle = -1, fxSparks = -1, fxDust = -1;
    audio::AudioEngine sound; bool soundReady = false;
    render::ImpactMarkBuffer marks{160};
    std::unique_ptr<render::Model> markModel, segOn, segOff, crossModel, hitModel, killModel;
    float hitMarker = 0; bool hitKill = false;
    float kickPending = 0, kickRecover = 0, swayClock = 0, fireKick = 0;
    float maxDistance = 60, spread = 0.002f, recoilDegrees = 1.6f;
    Json scoreboard;
    uint32_t shotsFired = 0, hits = 0, dryFires = 0, pickups = 0;

    // ---------------------------------------------------------------- setup
    // `sceneRoot`: the scene folder, which weapon model paths are relative to. The worker import cannot
    // use platform::readContentFile: Bench's hosted view (content root = scene folder) is only set during
    // init, so a streamed read there resolves against the app's own content root / the CWD instead.
    std::string sceneRoot;
    void initialize(gfx::Device& d, const Json& config, const std::string& root) {
        sceneRoot = root;
        hall = HallSpace::find(config, "range");
        const Json& data = hall.data["range"];
        if (!hall.valid || !data.isObject()) return;
        using namespace range_detail;
        RangeSpec spec;
        for (const auto& t : data["targets"].items())
            spec.targets.push_back({fx3(HallSpace::vec(t["base"])), fx(float(t["width"].toDouble(0.5))), fx(float(t["height"].toDouble(0.7))),
                                    fx(float(t["thickness"].toDouble(0.025))), uint32_t(std::lround(t["resetSeconds"].toDouble(3) * 60))});
        spec.stand = fx3(HallSpace::vec(data["stand"]));
        spec.pickupRadius = fx(float(data["pickupRadius"].toDouble(1.6)));
        spec.zoneMin = {fx(float(data["zone"]["min"][0].toDouble(-4))), fx(float(data["zone"]["min"][1].toDouble(8)))};
        spec.zoneMax = {fx(float(data["zone"]["max"][0].toDouble(4))), fx(float(data["zone"]["max"][1].toDouble(12.4)))};
        maxDistance = float(data["maxDistance"].toDouble(60));
        spread = float(data["spreadMilliradians"].toDouble(2)) * 1e-3f;
        recoilDegrees = float(data["recoilDegrees"].toDouble(1.6));
        scoreboard = data["scoreboard"];
        // Weapons (large third-party GLBs) stream in with the hall: stream(d, true) imports them on a
        // worker, then uploads on this thread. Simulation parameters come from the data alone.
        weaponConfigs = data["weapons"];
        const Json* heldCfg = nullptr;
        for (const auto& w : data["weapons"].items()) if (w.getStr("role") == "held") { heldCfg = &w; break; }
        if (heldCfg) {
            const Json& w = *heldCfg;
            spec.magazine = int32_t(w["magazine"].toDouble(10));
            spec.reserve = int32_t(w["reserve"].toDouble(60));
            spec.reloadTicks = uint32_t(std::lround(w["reloadSeconds"].toDouble(1.65) * 60));
            spec.fireInterval = uint32_t(std::max(1L, std::lround(w["fireIntervalSeconds"].toDouble(0.16) * 60)));
        }
        sim = std::make_unique<Simulation>(SimConfig{29, 60, 0, false}, std::make_unique<RangeModule>(spec));
        sim->setup(Json::object(), Json::object());
        ids = *sim->world().resource<RangeIds>();
        for (size_t i = 0; i < spec.targets.size(); ++i) {
            Plate p;
            p.entity = ids.targets[i];
            p.width = fl(spec.targets[i].width); p.height = fl(spec.targets[i].height);
            p.model = plateModel(p.width, p.height, fl(spec.targets[i].thickness));
            if (!render::uploadModel(d, *p.model)) throw std::runtime_error("range: plate upload failed");
            plates.push_back(std::move(p));
        }
        buildProps(d);
        initEffects(d);
        initSound();
        enabled = true;
    }

    // ---------------------------------------------------------------- weapon streaming
    Json weaponConfigs;
    std::future<std::vector<Weapon>> weaponImport;
    bool weaponsRequested = false, weaponsResident = false;
    double weaponImportMs = 0;
    // Called every frame: `wanted` = the hall's streaming cell is wanted (or streaming is off).
    // Weapons stay resident once loaded (no unload: they are drawn every frame the hall is visible).
    void stream(gfx::Device& d, bool wanted) {
        if (!enabled) return;
        if (wanted && !weaponsRequested) {
            weaponsRequested = true;
            weaponImport = std::async(std::launch::async, [this, cfgs = weaponConfigs]() {
                std::vector<Weapon> out;
                const auto start = std::chrono::steady_clock::now();
                for (const auto& w : cfgs.items()) {
                    try { out.push_back(importWeapon(w)); }
                    catch (const std::exception& e) {
                        std::fprintf(stderr, "range: weapon %s unavailable: %s\n", w.getStr("id").c_str(), e.what());
                        Weapon missing; missing.id = w.getStr("id"); missing.role = "missing"; missing.cfg = w; missing.error = e.what();
                        out.push_back(std::move(missing));
                    }
                }
                weaponImportMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
                return out;
            });
        }
        if (weaponsRequested && !weaponsResident && !weaponsImported && weaponImport.valid() &&
            weaponImport.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            uploading = weaponImport.get();
            weaponsImported = true;
        }
        // Owner thread: one weapon per frame, its textures in slices of uploadBudgetBytes, then its buffers.
        if (weaponsImported && !weaponsResident) {
            const auto t0 = std::chrono::steady_clock::now();
            if (!uploading.empty()) {
                auto& wp = uploading.front();
                const std::string id = wp.id;
                bool done = true;
                if (!wp.model) error += std::string(error.empty() ? "" : "; ") + wp.id + ": " + wp.error;
                else if (!uploadSlices.step(d, *wp.model, uploadBudgetBytes)) done = false;
                else if (!render::uploadModel(d, *wp.model)) {
                    error += "; " + wp.id + ": upload failed: " + d.lastError();
                    pendingRelease.push_back({std::move(wp.model), d.gpuSubmissionFence()});   // partial textures, never drawn
                } else weapons.push_back(std::move(wp));
                if (stalls) stalls->add("range.upload", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(),
                                        id);
                if (done) { uploading.erase(uploading.begin()); uploadSlices = {}; }
            }
            if (uploading.empty()) {
                for (size_t i = 0; i < weapons.size(); ++i)
                    if (weapons[i].role == "held") { heldWeapon = int(i); break; }
                weaponsResident = true;
                std::fprintf(stderr, "range: %zu weapon(s) resident (import %.0f ms on a worker, upload over frames)%s%s\n", weapons.size(),
                             weaponImportMs, error.empty() ? "" : "; ", error.c_str());
            }
        }
        for (auto it = pendingRelease.begin(); it != pendingRelease.end();) {
            if (it->second && d.gpuCompletedFence() < it->second) { ++it; continue; }
            render::releaseModel(d, *it->first);
            it = pendingRelease.erase(it);
        }
    }
    std::vector<Weapon> uploading;                 // imported, waiting for their sliced upload
    render::ModelUploadSlices uploadSlices;
    std::vector<std::pair<std::unique_ptr<render::Model>, uint64_t>> pendingRelease;
    bool weaponsImported = false;
    uint64_t uploadBudgetBytes = uint64_t(8) << 20;
    FrameStalls* stalls = nullptr;

    // CPU only (worker thread): import, material fixes, clip lookup, muzzle and stand poses.
    Weapon importWeapon(const Json& w) const {
        Weapon wp;
        wp.cfg = w; wp.id = w.getStr("id"); wp.role = w.getStr("role", "display");
        std::vector<std::string> warnings;
        wp.model = render::loadModel(w.getStr("model"), BenchStreaming::reader(sceneRoot), &warnings);
        if (!wp.model) throw std::runtime_error("cannot load " + w.getStr("model") + " (relative to " + sceneRoot + ")");
        for (const auto& s : warnings) std::fprintf(stderr, "range weapon %s: %s\n", wp.id.c_str(), s.c_str());
        auto& m = *wp.model;
        auto nodeMask = [&](const Json& names) {
            std::vector<uint8_t> mask(m.nodes.size(), 0);
            for (const auto& n : names.items())
                for (size_t i = 0; i < m.nodes.size(); ++i)
                    if (m.nodes[i].name.find(n.str()) != std::string::npos) mask[i] = 1;
            // A hidden node hides its subtree.
            for (int i : m.order) if (m.nodes[size_t(i)].parent >= 0 && mask[size_t(m.nodes[size_t(i)].parent)]) mask[size_t(i)] = 1;
            return mask;
        };
        wp.hidden = nodeMask(w["hideNodes"]);
        wp.standHidden = nodeMask(w["standHideNodes"]);
        for (size_t i = 0; i < wp.hidden.size(); ++i) wp.standHidden[i] |= wp.hidden[i];
        for (const auto& hiddenMaterial : w["standHideMaterials"].items()) {
            if (wp.standMaterialMask.empty()) wp.standMaterialMask.assign(m.materials.size(), 1);
            for (size_t i = 0; i < m.materials.size(); ++i)
                if (m.materials[i].name == hiddenMaterial.str()) wp.standMaterialMask[i] = 0;
        }
        const Json& clips = w["clips"];
        auto clip = [&](const char* key) { return clips.has(key) ? m.findClip(clips.getStr(key)) : -1; };
        wp.idle = clip("idle"); wp.walk = clip("walk"); wp.fire = clip("fire"); wp.reload = clip("reload");
        const Json& view = w["view"];
        wp.viewOffset = HallSpace::vec(view["offset"], {0, 0, 0});
        wp.viewRotation = HallSpace::vec(view["rotationDegrees"], {0, 0, 0});
        wp.viewScale = float(view["scale"].toDouble(w["scale"].toDouble(1)));
        wp.standScale = float(w["stand"]["scale"].toDouble(w["scale"].toDouble(1)));
        // Spec-gloss materials import as factor approximations (roughness 0): data can correct them.
        for (const auto& [name, o] : w["materials"].members())
            for (auto& mat : m.materials)
                if (mat.name == name) {
                    mat.roughness = float(o["roughness"].toDouble(mat.roughness));
                    mat.metallic = float(o["metallic"].toDouble(mat.metallic));
                }
        m.markMaterialChanged();
        const Json& muzzle = w["muzzle"];
        if (const std::string node = muzzle.getStr("node"); !node.empty()) wp.muzzleNode = m.findNode(node);
        wp.muzzleOffset = HallSpace::vec(muzzle["offset"], {0, 0, 0});
        if (wp.muzzleNode >= 0 && muzzle.has("point")) {
            // Model-space muzzle at t = 0 of the idle clip -> offset in the node's frame (follows the slide).
            render::Pose p0; std::vector<render::mat4> w0;
            render::bindPose(m, p0);
            if (wp.idle >= 0) render::sampleClip(m.clips[size_t(wp.idle)], 0, p0);
            render::worldMatrices(m, p0, w0);
            wp.muzzleOffset = w0[size_t(wp.muzzleNode)].inverse().transformPoint(HallSpace::vec(muzzle["point"]));
        }
        // On the counter: hall position + yaw, then the asset's own rotation/offset to lie flat.
        const Json& st = w["stand"];
        const render::float3 pos = hall.point(HallSpace::vec(st["position"]));
        const float yaw = hall.yaw + float(st["yawDegrees"].toDouble(0)) * 3.14159265f / 180.f;
        wp.stand = render::mat4::trs(pos, render::quat::axisAngle({0, 1, 0}, yaw), {1, 1, 1}) *
                   render::mat4::trs(HallSpace::vec(st["offset"]), range_detail::euler(HallSpace::vec(st["rotationDegrees"])),
                                     {wp.standScale, wp.standScale, wp.standScale});
        wp.animator.setModel(wp.model.get());
        if (wp.idle >= 0) { render::Animator::Play p; p.fade = 0; wp.animator.play(0, wp.idle, p); }
        render::bindPose(m, wp.pose);
        if (!m.clips.empty() && wp.role == "held") {   // stand pose: first frame of the idle clip
            render::Pose idlePose; render::bindPose(m, idlePose);
            if (wp.idle >= 0) render::sampleClip(m.clips[size_t(wp.idle)], 0, idlePose);
            render::worldMatrices(m, idlePose, wp.standWorld);
        } else render::worldMatrices(m, wp.pose, wp.standWorld);
        collapse(wp.standWorld, wp.standHidden);
        render::prepareModelUpload(m);   // CPU half of uploadModel (LOD chain, batches) here, not on the owner thread
        return wp;
    }
    // Hidden nodes: zero scale about their own origin (skinned vertices on them collapse too).
    static void collapse(std::vector<render::mat4>& world, const std::vector<uint8_t>& hidden) {
        for (size_t i = 0; i < world.size() && i < hidden.size(); ++i)
            if (hidden[i]) {
                const render::float3 p{world[i].at(0, 3), world[i].at(1, 3), world[i].at(2, 3)};
                world[i] = render::mat4::translate(p) * render::mat4::scale({1e-5f, 1e-5f, 1e-5f});
            }
    }

    // Steel plate with painted rings; origin at the hinge (bottom centre), face towards -Z.
    static std::unique_ptr<render::Model> plateModel(float w, float h, float t) {
        auto m = std::make_unique<render::Model>();
        m->path = "range-plate";
        render::Node root; root.name = "plate"; m->nodes.push_back(root);
        using render::ProceduralMaterial;
        const int steel = render::addProceduralMaterial(*m, {"PlateSteel", {0.32f, 0.33f, 0.34f, 1}, 0.9f, 0.45f});
        const int white = render::addProceduralMaterial(*m, {"PlatePaintWhite", {0.78f, 0.77f, 0.74f, 1}, 0, 0.6f});
        const int black = render::addProceduralMaterial(*m, {"PlatePaintBlack", {0.03f, 0.03f, 0.035f, 1}, 0, 0.55f});
        const int red = render::addProceduralMaterial(*m, {"PlatePaintRed", {0.6f, 0.04f, 0.03f, 1}, 0, 0.45f});
        render::ProceduralMeshWriter wr(*m, 0, "Plate");
        wr.setMaterial(steel);
        wr.box({0, h / 2, 0}, {w / 2, h / 2, t / 2});
        const float bull = h * 45.f / 70.f, ring = w / 10;
        const float face = -t / 2;
        const struct { float r; int mat; } rings[] = {{ring * 4.6f, white}, {ring * 3.6f, black}, {ring * 2.6f, white},
                                                      {ring * 1.6f, black}, {ring * 0.7f, red}};
        for (size_t k = 0; k < std::size(rings); ++k) {
            wr.setMaterial(rings[k].mat);
            wr.disc({0, bull, face - 0.0008f * float(k + 1)}, {0, 0, -1}, rings[k].r, 40);
        }
        wr.finish();
        m->finalize();
        return m;
    }

    void buildProps(gfx::Device& d) {
        using namespace render;
        auto single = [&](const char* name, ProceduralMaterial mat, auto&& shape) {
            auto m = std::make_unique<Model>();
            m->path = name;
            Node root; root.name = name; m->nodes.push_back(root);
            const int id = addProceduralMaterial(*m, mat);
            ProceduralMeshWriter w(*m, 0, name);
            w.setMaterial(id);
            shape(w);
            w.finish();
            m->finalize();
            if (!uploadModel(d, *m)) throw std::runtime_error(std::string("range: upload failed: ") + name);
            return m;
        };
        // Hole: dark disc (unit radius, facing +Y) with a lighter burnished rim.
        markModel = single("RangeMark", {"BulletHole", {0.015f, 0.014f, 0.013f, 1}, 0.2f, 0.85f}, [](ProceduralMeshWriter& w) {
            w.disc({0, 0, 0}, {0, 1, 0}, 1.f, 10);
        });
        segOn = single("RangeSegOn", {"SegmentLit", {0.05f, 0.02f, 0.01f, 1}, 0, 0.5f, {1.0f, 0.42f, 0.08f}, 9.f, false},
                       [](ProceduralMeshWriter& w) { w.box({0, 0, 0}, {0.5f, 0.5f, 0.5f}); });
        segOff = single("RangeSegOff", {"SegmentDark", {0.035f, 0.03f, 0.03f, 1}, 0, 0.6f, {0, 0, 0}, 1.f, false},
                        [](ProceduralMeshWriter& w) { w.box({0, 0, 0}, {0.5f, 0.5f, 0.5f}); });
        crossModel = single("RangeCross", {"Crosshair", {0, 0, 0, 1}, 0, 1, {0.9f, 0.95f, 0.9f}, 2.f, false},
                            [](ProceduralMeshWriter& w) { w.box({0, 0, 0}, {0.5f, 0.5f, 0.5f}); });
        hitModel = single("RangeHit", {"HitMarker", {0, 0, 0, 1}, 0, 1, {1, 1, 1}, 4.f, false},
                          [](ProceduralMeshWriter& w) { w.box({0, 0, 0}, {0.5f, 0.5f, 0.5f}); });
        killModel = single("RangeKill", {"HitMarkerKill", {0, 0, 0, 1}, 0, 1, {1, 0.12f, 0.06f}, 5.f, false},
                           [](ProceduralMeshWriter& w) { w.box({0, 0, 0}, {0.5f, 0.5f, 0.5f}); });
    }

    void initEffects(gfx::Device& d) {
        if (!particles.init(&d)) { std::fprintf(stderr, "range: particles: %s\n", particles.lastError().c_str()); return; }
        particles.setQuality(fx::FxQuality::High);
        auto define = [&](const char* name, const char* json) {
            fx::EffectDef def; std::vector<std::string> errors;
            if (!fx::parseEffect(Json::parse(json), name, def, errors))
                for (const auto& e : errors) std::fprintf(stderr, "range fx %s: %s\n", name, e.c_str());
            return particles.define(name, def);
        };
        fxMuzzle = define("range_muzzle", range_content::kMuzzleFx);
        fxSparks = define("range_sparks", range_content::kSparksFx);
        fxDust = define("range_dust", range_content::kDustFx);
        particlesReady = true;
    }

    void initSound() {
        try {
            sound.init();
            const auto read = BenchStreaming::reader(sceneRoot);
            Json bank = Json::parse(range_content::kSoundBank);
            std::string actions;
            if (read("audio/actions.json", actions)) {
                Json sounds = bank["sounds"];
                const Json overrides = Json::parse(actions);
                for (const auto& [name, def] : overrides.members()) sounds.set(name, def);
                bank.set("sounds", std::move(sounds));
            }
            std::string err;
            soundReady = sound.loadBank(bank, read, &err);
            if (!soundReady) std::fprintf(stderr, "range: audio bank: %s\n", err.c_str());
            if (!sound.deviceOpen()) std::fprintf(stderr, "range: no audio device (%s)\n", sound.deviceError().c_str());
        } catch (const std::exception& e) { std::fprintf(stderr, "range: audio: %s\n", e.what()); soundReady = false; }
    }
    void play(const char* name, const render::float3* at = nullptr) {
        if (!soundReady) return;
        audio::PlayParams p;
        if (at) { p.positional = true; p.x = at->x; p.y = at->y; p.z = at->z; }
        sound.play(name, p);
    }

    // ---------------------------------------------------------------- input (Bench::walkEvent, before light switches)
    // E belongs to the range while holding the item or within reach of its position on the counter. Click and R only while holding.
    bool atPickupStand = false;
    bool event(const platform::Event& e) {
        if (!enabled) return false;
        using platform::EventType;
        if (e.type == EventType::KeyDown && !e.repeat && e.key == platform::Key::E && (held || atPickupStand)) { pendingUse = true; return true; }
        if (e.type == EventType::KeyDown && !e.repeat && e.key == platform::Key::R && held) { pendingReload = true; return true; }
        if (e.type == EventType::MouseDown && e.button == 0 && platform::pointerLocked() && held) { pendingTrigger = true; return true; }
        return false;
    }

    // ---------------------------------------------------------------- frame
    // `camera`: this frame's eye camera (before jitter); `walk`: feet, look and collision.
    void update(float dt, const render::Camera& camera, WalkHost& walk) {
        if (!enabled) return;
        using namespace range_detail;
        dt = std::clamp(dt, 0.f, 0.1f);
        const render::mat4 camToWorld = camera.view().inverse();
        const render::float3 eye = camera.eye();
        const render::float3 forward = render::normalize(render::float3{-camToWorld.at(0, 2), -camToWorld.at(1, 2), -camToWorld.at(2, 2)});
        const render::float3 right = render::normalize(render::float3{camToWorld.at(0, 0), camToWorld.at(1, 0), camToWorld.at(2, 0)});
        const render::float3 up = render::cross(right, forward);
        render::float3 feet = eye - render::float3{0, walk.eyeHeight, 0};
#ifdef AIVERSE_BENCH_WALK
        if (!walk.flying) feet = {walk.state.position.x, walk.state.position.y, walk.state.position.z};
#endif
        {
            const auto* item = sim->world().tryGetConst<lg::StationItemComponent>(ids.shooter);
            const render::float3 stand = hall.point(fl3(item->stand));
            const float flat = std::hypot(stand.x - feet.x, stand.z - feet.z);
            atPickupStand = !walk.flying && flat <= fl(item->pickupRadius) &&
                             lib::mechanics::insideStationZone(*item, fx3(hall.local(feet)));
        }
        accumulator = std::min(accumulator + double(dt), 0.25);
        World& w = sim->world();
        while (accumulator >= 1.0 / 60.0) {
            accumulator -= 1.0 / 60.0;
            auto* in = w.tryGet<lg::RangeStationInputComponent>(ids.shooter);
            const auto* session = w.resourceConst<lg::ReactiveRangeSession>();
            // Deterministic spread for the shot id this tick would take.
            const Vec2 s = lg::reactiveShotSpread(session->nextShotId, 0x6d757365756dull);
            const render::float3 dir = render::normalize(forward + right * (fl(s.x) * spread) + up * (fl(s.y) * spread));
            float fraction = 1;
            render::float3 wallNormal{0, 0, 0};
#ifdef AIVERSE_BENCH_WALK
            if (walk.world) {
                const auto hit = walk.world->raycast({eye.x, eye.y, eye.z}, {dir.x * maxDistance, dir.y * maxDistance, dir.z * maxDistance},
                                                    physics::QueryFilter{~0ull, walk.self, false});
                if (hit.body != physics::kNoBody) { fraction = hit.fraction; wallNormal = {hit.normal.x, hit.normal.y, hit.normal.z}; }
            }
#endif
            in->holder = fx3(hall.local(feet));
            in->origin = fx3(hall.local(eye));
            in->delta = fx3(hall.localDirection(dir * maxDistance));
            in->maximumFraction = fx(fraction);
            in->use = pendingUse; in->trigger = pendingTrigger && !walk.flying; in->reload = pendingReload;
            pendingUse = pendingTrigger = pendingReload = false;
            const int32_t ammoBefore = w.tryGetConst<lg::WeaponStateComponent>(ids.shooter)->ammo;
            sim->step();
            present(eye, dir, fraction, wallNormal, ammoBefore);
        }
        // Recoil: kick the view up quickly, give most of it back slowly.
        const float kick = std::min(kickPending, dt * recoilDegrees * 22.f);
        kickPending -= kick; kickRecover += kick * 0.75f;
        const float back = std::min(kickRecover, dt * recoilDegrees * 3.5f);
        kickRecover -= back;
        walk.look.pitch += (kick - back) / 360.f;
        fireKick = std::max(0.f, fireKick - dt * 9.f);
        hitMarker = std::max(0.f, hitMarker - dt);
        swayClock += dt;
        marks.age(dt);
        // Held weapon animation: idle / walk blend, one-shot fire and reload return to idle.
        if (heldWeapon >= 0) {
            auto& wp = weapons[size_t(heldWeapon)];
            if (held) {
#ifdef AIVERSE_BENCH_WALK
                const float speed = std::hypot(walk.state.velocity.x, walk.state.velocity.z);
#else
                const float speed = 0;
#endif
                if (wp.walk >= 0 && wp.idle >= 0 && wp.animator.clip(0) == wp.idle) wp.animator.setBlend(0, wp.walk, std::clamp(speed / 3.2f, 0.f, 1.f));
                if (wp.animator.clip(0) != wp.idle && wp.animator.finished(0) && wp.idle >= 0) {
                    render::Animator::Play p; p.fade = 0.12f; wp.animator.play(0, wp.idle, p);
                }
            }
            wp.animator.update(dt);
            wp.animator.evaluate(wp.pose);
            render::worldMatrices(*wp.model, wp.pose, wp.world);
            collapse(wp.world, wp.hidden);
        }
        if (soundReady) {
            audio::ListenerPose l;
            l.pos[0] = eye.x; l.pos[1] = eye.y; l.pos[2] = eye.z;
            l.forward[0] = forward.x; l.forward[1] = forward.y; l.forward[2] = forward.z;
            l.up[0] = up.x; l.up[1] = up.y; l.up[2] = up.z;
            sound.setListener(l);
        }
        if (particlesReady) {
            particles.setView(camera, camera.proj(float(std::max(1, platform::framebufferWidth())) / float(std::max(1, platform::framebufferHeight())), false) * camera.view(),
                              platform::framebufferWidth(), platform::framebufferHeight());
            particles.update(dt);
        }
        lastCamToWorld = camToWorld;
    }
    render::mat4 lastCamToWorld;

    render::mat4 plateWorld(const lib::mechanics::ReactiveTargetComponent& t) const {
        using namespace range_detail;
        const render::mat4 local = render::mat4::trs(fl3(t.base),
            render::qnormalize(render::quat::axisAngle({0, 1, 0}, fl(t.yaw)) * render::quat::axisAngle({1, 0, 0}, fl(t.pitch))), {1, 1, 1});
        return hall.toWorld() * local;
    }
    render::float3 muzzleWorld() const {
        if (heldWeapon < 0) return {};
        const auto& wp = weapons[size_t(heldWeapon)];
        const render::mat4 xf = viewModelMatrix(wp);
        if (wp.muzzleNode >= 0 && size_t(wp.muzzleNode) < wp.world.size()) return (xf * wp.world[size_t(wp.muzzleNode)]).transformPoint(wp.muzzleOffset);
        return xf.transformPoint(wp.muzzleOffset);
    }
    render::mat4 viewModelMatrix(const Weapon& wp) const {
        const float sway = 0.004f * std::sin(swayClock * 1.3f), bob = 0.003f * std::sin(swayClock * 2.1f);
        const render::float3 offset = wp.viewOffset + render::float3{sway, bob - 0.01f * fireKick, 0.025f * fireKick};
        const render::quat kick = render::quat::axisAngle({1, 0, 0}, 0.06f * fireKick);
        return lastCamToWorld * render::mat4::trs(offset, render::qnormalize(kick * range_detail::euler(wp.viewRotation)),
                                                  {wp.viewScale, wp.viewScale, wp.viewScale});
    }

    void present(render::float3 eye, render::float3 dir, float wallFraction, render::float3 wallNormal, int32_t ammoBefore) {
        using namespace range_detail;
        World& w = sim->world();
        const auto& in = *w.tryGetConst<lg::RangeStationInputComponent>(ids.shooter);
        const bool nowHeld = w.tryGetConst<lg::StationItemComponent>(ids.shooter)->held;
        if (in.lastAction != lg::StationItemAction::None) {
            ++pickups;
            if (in.lastAction == lg::StationItemAction::PickedUp) play("range_pickup");
            else if (in.lastAction == lg::StationItemAction::PutBack)
                play(sound.find("range_putdown") != audio::kNoSound ? "range_putdown" : "range_pickup");
            if (heldWeapon >= 0 && in.lastAction == lg::StationItemAction::PickedUp) {
                auto& wp = weapons[size_t(heldWeapon)];
                if (wp.idle >= 0) { render::Animator::Play p; p.fade = 0; p.restart = true; wp.animator.play(0, wp.idle, p); }
            }
        }
        held = nowHeld;
        const auto* reload = w.tryGetConst<lg::WeaponReloadComponent>(ids.shooter);
        const bool nowReloading = reload && reload->finishesAt != 0;
        if (nowReloading && !reloading && heldWeapon >= 0) {
            auto& wp = weapons[size_t(heldWeapon)];
            const int clip = ammoBefore == 0 || !wp.cfg["clips"].has("reloadPartial") ? wp.reload : wp.model->findClip(wp.cfg["clips"].getStr("reloadPartial"));
            if (clip >= 0) { render::Animator::Play p; p.loop = false; p.fade = 0.08f; p.restart = true; wp.animator.play(0, clip, p); }
            play("range_reload");
        }
        reloading = nowReloading;
        for (const auto& e : w.resourceConst<lg::ReactiveRangeSession>()->events) {
            if (e.dry) { ++dryFires; play("range_dry"); continue; }
            if (!e.fired) continue;
            ++shotsFired;
            kickPending += recoilDegrees; fireKick = 1;
            const render::float3 muzzle = heldWeapon >= 0 ? muzzleWorld() : eye + dir * 0.5f;
            play("range_shot");
            if (particlesReady) particles.play(fxMuzzle, muzzle, dir, 1.f);
            if (heldWeapon >= 0) {
                auto& wp = weapons[size_t(heldWeapon)];
                if (wp.fire >= 0) { render::Animator::Play p; p.loop = false; p.fade = 0.03f; p.restart = true; wp.animator.play(0, wp.fire, p); }
            }
            if (e.hit) {
                ++hits;
                size_t index = 0;
                for (; index < plates.size(); ++index) if (plates[index].entity == e.target) break;
                const render::float3 world = hall.point(fl3(e.point));
                if (index < plates.size()) {
                    // Hole in the plate's own frame (it moves with the plate): x across, y up, on the painted face.
                    marks.add(uint32_t(index + 1), {fl(e.localX), fl(e.localY), -0.0125f - 0.006f}, {0, 0, -1}, 0.008f, float(e.shotId) * 1.7f);
                }
                hitMarker = 0.22f; hitKill = e.reaction == lg::ReactiveTargetReaction::KnockDown;
                if (particlesReady) particles.play(fxSparks, world, render::float3{0, 0, 0} - dir, 1.f);
                play("range_ting", &world);
            } else if (wallFraction < 1) {
                const render::float3 world = eye + dir * (wallFraction * maxDistance);
                marks.add(0, world, wallNormal, 0.011f, float(e.shotId) * 1.3f);
                if (particlesReady) particles.play(fxDust, world, wallNormal, 1.f);
                play("range_thud", &world);
            }
        }
    }

    // ---------------------------------------------------------------- draw
    void draw(render::Renderer3D& r) {
        if (!enabled) return;
        using namespace range_detail;
        World& w = sim->world();
        for (size_t i = 0; i < plates.size(); ++i) {
            const auto* t = w.tryGetConst<lg::ReactiveTargetComponent>(plates[i].entity);
            if (!t) continue;
            render::ModelDraw md; md.model = plates[i].model.get(); md.world = plateWorld(*t);
            r.drawModel(md);
        }
        for (const auto& m : marks.marks()) {
            render::mat4 parent;
            if (m.parent == 0) parent = render::mat4{};
            else if (m.parent <= plates.size()) {
                const auto* t = w.tryGetConst<lg::ReactiveTargetComponent>(plates[m.parent - 1].entity);
                if (!t) continue;
                parent = plateWorld(*t);
            } else continue;
            render::ModelDraw md; md.model = markModel.get(); md.world = parent * render::ImpactMarkBuffer::markMatrix(m, 0.001f);
            r.drawModel(md);
        }
        for (size_t i = 0; i < weapons.size(); ++i) {
            auto& wp = weapons[i];
            render::ModelDraw md; md.model = wp.model.get();
            if (int(i) == heldWeapon && held) {
                md.world = viewModelMatrix(wp);
                md.nodeWorld = &wp.world; md.pose = &wp.pose;
            } else {
                md.world = wp.stand;
                md.nodeWorld = &wp.standWorld;
                if (!wp.standMaterialMask.empty()) md.materialMask = &wp.standMaterialMask;
            }
            r.drawModel(md);
        }
        drawScoreboard(r);
        drawReticle(r);
    }
    void drawEffects(render::Renderer3D& r) {
        if (enabled && particlesReady) particles.renderScene(r, {});
    }

    void drawBar(render::Renderer3D& r, const render::Model* m, const render::mat4& frame, render::float3 center, render::float3 size, float roll = 0) {
        render::ModelDraw md; md.model = m;
        md.world = frame * render::mat4::trs(center, render::quat::axisAngle({0, 0, 1}, roll), size);
        r.drawModel(md);
    }
    // Camera-attached reticle 0.5 m ahead (view space: +x right, +y up, -z forward).
    void drawReticle(render::Renderer3D& r) {
        if (!held) return;
        const float d = 0.5f, g = 0.0022f, l = 0.0035f, t = 0.00045f;
        for (int k = 0; k < 4; ++k) {
            const float a = k * 1.5707963f;
            const render::float3 c{std::cos(a) * (g + l / 2), std::sin(a) * (g + l / 2), -d};
            drawBar(r, crossModel.get(), lastCamToWorld, c, {l, t, t}, a);
        }
        if (hitMarker > 0) {
            const float s = 1.f + (0.22f - hitMarker) * 2.f;
            for (int k = 0; k < 4; ++k) {
                const float a = 0.785398f + k * 1.5707963f;
                const render::float3 c{std::cos(a) * 0.0048f * s, std::sin(a) * 0.0048f * s, -d};
                drawBar(r, hitKill ? killModel.get() : hitModel.get(), lastCamToWorld, c, {0.0036f, 0.0006f, 0.0006f}, a);
            }
        }
    }
    // 7-segment digits for score / hits / shots / ammo on the hall's scoreboard.
    void drawScoreboard(render::Renderer3D& r) {
        if (!scoreboard.isObject()) return;
        using namespace range_detail;
        World& w = sim->world();
        const auto* s = w.resourceConst<lg::ReactiveRangeSession>();
        const auto* weapon = w.tryGetConst<lg::WeaponStateComponent>(ids.shooter);
        const render::float3 rightS = HallSpace::vec(scoreboard["rightAxis"], {-1, 0, 0}), normalS = HallSpace::vec(scoreboard["normal"], {0, 0, -1});
        const render::float3 xAxis = render::normalize(hall.direction(rightS)), zAxis = render::normalize(hall.direction(normalS));
        const render::float3 yAxis = render::cross(zAxis, xAxis);
        const render::float3 origin = hall.point(HallSpace::vec(scoreboard["origin"]));
        const render::mat4 frame = basis(xAxis, yAxis, zAxis, origin);
        const float h = float(scoreboard["digitHeight"].toDouble(0.11)), dw = float(scoreboard["digitWidth"].toDouble(0.065));
        const float step = float(scoreboard["digitStep"].toDouble(0.085)), rowStep = float(scoreboard["rowStep"].toDouble(0.21));
        const int digits = int(scoreboard["digits"].toDouble(4));
        static const uint8_t kSegments[10] = {0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f};   // gfedcba
        int row = 0;
        for (const auto& key : scoreboard["rows"].items()) {
            int64_t value = 0;
            const std::string k = key.str();
            if (k == "score") value = s->score; else if (k == "hits") value = s->hits; else if (k == "shots") value = s->shots;
            else if (k == "ammo") value = weapon ? weapon->ammo : 0;
            value = std::clamp<int64_t>(value, 0, 9999);
            for (int dgt = 0; dgt < digits; ++dgt) {
                const int64_t place = int64_t(std::pow(10, digits - 1 - dgt));
                const bool blank = value < place && place > 1;
                const int n = int((value / place) % 10);
                const uint8_t mask = blank ? 0 : kSegments[n];
                const float cx = float(dgt) * step + dw / 2, cy = -float(row) * rowStep;
                const float t = h * 0.12f, half = h / 2;
                const struct { float x, y; bool horizontal; } seg[7] = {
                    {0, half, true}, {dw / 2, half / 2, false}, {dw / 2, -half / 2, false}, {0, -half, true},
                    {-dw / 2, -half / 2, false}, {-dw / 2, half / 2, false}, {0, 0, true}};
                for (int sg = 0; sg < 7; ++sg) {
                    const render::float3 size = seg[sg].horizontal ? render::float3{dw * 0.78f, t, 0.006f} : render::float3{t, half * 0.82f, 0.006f};
                    drawBar(r, (mask >> sg) & 1 ? segOn.get() : segOff.get(), frame, {cx + seg[sg].x, cy + seg[sg].y, 0}, size);
                }
            }
            ++row;
        }
    }

    Json report() const {
        Json j = Json::object();
        j.set("enabled", Json::fromBool(enabled));
        j.set("weaponsLoaded", Json::number(int64_t(weapons.size())));
        j.set("weaponsResident", Json::fromBool(weaponsResident));
        j.set("weaponImportMs", Json::number(weaponImportMs));
        j.set("heldWeapon", Json::fromBool(heldWeapon >= 0));
        j.set("targets", Json::number(int64_t(plates.size())));
        j.set("shots", Json::number(int64_t(shotsFired)));
        j.set("hits", Json::number(int64_t(hits)));
        j.set("dryFires", Json::number(int64_t(dryFires)));
        j.set("stationActions", Json::number(int64_t(pickups)));
        j.set("particles", Json::fromBool(particlesReady));
        j.set("audio", Json::fromBool(soundReady && sound.deviceOpen()));
        if (sim) j.set("score", Json::number(int64_t(sim->world().resourceConst<lib::mechanics::ReactiveRangeSession>()->score)));
        j.set("errors", Json::string(error));
        return j;
    }
    void shutdown(gfx::Device& d) {
        if (weaponImport.valid()) weaponImport.wait();
        if (particlesReady) particles.shutdown();
        particlesReady = false;
        if (soundReady || sound.running()) sound.shutdown();
        for (auto& p : plates) render::releaseModel(d, *p.model);
        for (auto& wp : weapons) render::releaseModel(d, *wp.model);
        for (auto& wp : uploading) if (wp.model) render::releaseModel(d, *wp.model);   // partly uploaded, never drawn
        for (auto& [model, fence] : pendingRelease) render::releaseModel(d, *model);
        uploading.clear(); pendingRelease.clear();
        for (auto* m : {&markModel, &segOn, &segOff, &crossModel, &hitModel, &killModel}) if (*m) render::releaseModel(d, **m);
        plates.clear(); weapons.clear();
        enabled = false;
    }
};
}
