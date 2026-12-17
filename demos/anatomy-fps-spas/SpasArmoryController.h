#pragma once
// 5-Weapon Schism Armory controller:
//   - Independent per-weapon ammo pools (30-rd 5.56 mag, 8-shell 12ga tube, 6 M67 grenades, unlimited Slicer)
//   - Articulated multi-node PBR viewmodels (real sliding SPAS-12 pump forend, reciprocating Carbine bolt &
//     dropping mag, animated M67 pull-pin, rotating twin-prong Schism Slicer head)
//   - Live worldMuzzlePosition() computed from exact current camera + weaponLocal transform
//   - Ejected 12ga red/green hulls & 5.56 brass casings + translucent 3D laser cut-plane preview.

#include "SpasArmoryTypes.h"
#include "WeaponMeshFactory.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace aiverse::demo::anatomy_fps {

class SpasArmoryController final {
public:
    void init(gfx::Device& device,
              const std::string& externalSpasPath = {},
              bool preferExternalSpas = false) {
        spas_ = WeaponMeshFactory::buildSpas12(device);
        carbine_ = WeaponMeshFactory::buildCarbine(device);
        grenade_ = WeaponMeshFactory::buildGrenade(device);
        slicer_ = WeaponMeshFactory::buildSlicer(device);
        if (preferExternalSpas && !externalSpasPath.empty()) {
            externalSpas_ = WeaponMeshFactory::tryLoadExternalGlb(device, externalSpasPath);
        }
        flashMesh_ = WeaponMeshFactory::buildMuzzleFlashMesh(device);
        shellMesh_ = WeaponMeshFactory::buildShellCasingMesh(device);
        slicerBeamMesh_ = WeaponMeshFactory::buildSlicerLaserRibbonMesh(device);
        resetAmmo();
    }

    void shutdown(gfx::Device& device) {
        auto relModel = [&](std::unique_ptr<render::Model>& m) {
            if (m) {
                render::releaseModel(device, *m);
                m.reset();
            }
        };
        relModel(spas_.model);
        relModel(carbine_.model);
        relModel(grenade_.model);
        relModel(slicer_.model);
        relModel(externalSpas_.model);
        auto relMesh = [&](render::Mesh& mesh) {
            if (mesh.vb.valid()) device.destroyBuffer(mesh.vb);
            if (mesh.ib.valid()) device.destroyBuffer(mesh.ib);
            mesh = {};
        };
        relMesh(flashMesh_);
        relMesh(shellMesh_);
        relMesh(slicerBeamMesh_);
        ejectedShells_.clear();
    }

    void resetAmmo() noexcept {
        ammoPools_[0] = 30; // 5.56 Carbine STANAG magazine
        ammoPools_[1] = 8;  // SPAS-12 12ga tubular magazine
        ammoPools_[2] = 6;  // M67 Frag Grenades
        ammoPools_[3] = 0;  // Schism Slicer (unlimited)
    }

    bool hasPbrModels() const noexcept {
        return spas_.model != nullptr && carbine_.model != nullptr &&
               grenade_.model != nullptr && slicer_.model != nullptr;
    }

    void collectWarmupModels(std::vector<const render::Model*>& out) const {
        if (spas_.model) out.push_back(spas_.model.get());
        if (carbine_.model) out.push_back(carbine_.model.get());
        if (grenade_.model) out.push_back(grenade_.model.get());
        if (slicer_.model) out.push_back(slicer_.model.get());
        if (externalSpas_.model) out.push_back(externalSpas_.model.get());
    }

    bool hasExternalSpas() const noexcept { return externalSpas_.model != nullptr; }

    ArmoryWeaponKind activeWeapon() const noexcept { return activeWeapon_; }

    bool selectWeapon(ArmoryWeaponKind next) noexcept {
        if (next == ArmoryWeaponKind::Count || next == activeWeapon_) {
            return false;
        }
        activeWeapon_ = next;
        cooldown_ = 0.0f;
        reloadTimer_ = 0.0f;
        pumpDelayTimer_ = 0.0f;
        pumpTimer_ = 0.0f;
        adsWeight_ = 0.0f;
        adsActive_ = false;
        equipTimer_ = 0.22f;
        return true;
    }

    void cycleWeapon(int delta) noexcept {
        if (delta == 0) return;
        int idx = (static_cast<int>(activeWeapon_) + delta) % kArmoryWeaponCount;
        if (idx < 0) idx += kArmoryWeaponCount;
        (void)selectWeapon(static_cast<ArmoryWeaponKind>(idx));
    }

    void setAdsActive(bool active) noexcept {
        const auto& spec = armoryWeaponSpec(activeWeapon_);
        adsActive_ = spec.supportsAds && active && reloadTimer_ <= 0.0f;
    }

    bool adsActive() const noexcept { return adsActive_; }
    float adsWeight() const noexcept { return adsWeight_; }

    void rotateSlicerAngleDeg(float deltaDeg) noexcept {
        slicerRollDeg_ = std::fmod(slicerRollDeg_ + deltaDeg, 180.0f);
        if (slicerRollDeg_ < 0.0f) slicerRollDeg_ += 180.0f;
    }

    void snapSlicerAngle45() noexcept {
        // Cycles cleanly through 0° (horizontal), 45° (diagonal), 90° (vertical), 135° (counter-diagonal).
        const int step = (static_cast<int>(std::round(slicerRollDeg_ / 45.0f)) + 1) % 4;
        slicerRollDeg_ = float(step) * 45.0f;
    }

    float slicerRollDeg() const noexcept { return slicerRollDeg_; }
    float slicerRollRad() const noexcept { return slicerRollDeg_ * (WeaponMeshFactory::kPi / 180.0f); }

    SlicerPlaneQuery buildSlicerQuery(const render::float3& eyePos,
                                      const render::quat& camRot) const noexcept {
        using namespace render;
        const float roll = slicerRollRad();
        const float3 fwd = normalize(camRot.rotate({0.0f, 0.0f, -1.0f}));
        const float3 right = normalize(camRot.rotate({1.0f, 0.0f, 0.0f}));
        const float3 up = normalize(camRot.rotate({0.0f, 1.0f, 0.0f}));
        const float c = std::cos(roll);
        const float s = std::sin(roll);
        SlicerPlaneQuery q;
        q.origin = eyePos;
        q.aimDir = fwd;
        q.planeTangent = normalize(right * c + up * s);
        q.planeNormal = normalize(up * c - right * s);
        q.rollRad = roll;
        q.maxRangeMeters = 18.0f;
        q.impulseScale = 2.6f;
        return q;
    }

    void forceReadyForSmoke(ArmoryWeaponKind weapon) noexcept {
        activeWeapon_ = weapon;
        cooldown_ = 0.0f;
        reloadTimer_ = 0.0f;
        pumpDelayTimer_ = 0.0f;
        pumpTimer_ = 0.0f;
        equipTimer_ = 0.0f;
        const auto& spec = armoryWeaponSpec(weapon);
        if (spec.magCapacity > 0 && ammoPools_[static_cast<std::size_t>(spec.ammoPoolIndex)] <= 0) {
            ammoPools_[static_cast<std::size_t>(spec.ammoPoolIndex)] = spec.magCapacity;
        }
    }

    int currentAmmo() const noexcept {
        const auto& spec = armoryWeaponSpec(activeWeapon_);
        if (spec.magCapacity <= 0) return -1; // unlimited
        return ammoPools_[static_cast<std::size_t>(spec.ammoPoolIndex)];
    }

    int currentMagCapacity() const noexcept {
        return armoryWeaponSpec(activeWeapon_).magCapacity;
    }

    bool reloading() const noexcept { return reloadTimer_ > 0.0f; }

    bool canFire(ArmoryWeaponKind weapon, bool infiniteAmmo) const noexcept {
        const auto& spec = armoryWeaponSpec(weapon);
        const bool hasRound = infiniteAmmo || spec.magCapacity <= 0 ||
                              ammoPools_[static_cast<std::size_t>(spec.ammoPoolIndex)] > 0;
        return hasRound && cooldown_ <= 0.0f && reloadTimer_ <= 0.0f;
    }

    bool tryFire(ArmoryWeaponKind weapon,
                 bool infiniteAmmo,
                 const render::float3& cameraPos,
                 const render::quat& cameraRot) {
        if (!canFire(weapon, infiniteAmmo)) {
            return false;
        }
        const auto& spec = armoryWeaponSpec(weapon);
        if (!infiniteAmmo && spec.magCapacity > 0) {
            auto& pool = ammoPools_[static_cast<std::size_t>(spec.ammoPoolIndex)];
            if (pool > 0) --pool;
        }
        cooldown_ = spec.fireCooldownSec;
        recoilKick_ = spec.recoilKick;
        boltKick_ = 1.0f;
        if (spec.isPlaneSlicer) {
            slicerFlashTimer_ = 0.14f;
        } else if (spec.isThrowable) {
            pinPullTimer_ = 0.24f;
        } else {
            muzzleFlashTimer_ = (weapon == ArmoryWeaponKind::TacticalCarbine) ? 0.045f : 0.068f;
            if (spec.hasPumpRack) {
                pumpDelayTimer_ = 0.13f;
                pumpTimer_ = 0.0f;
                pendingEjectKind_ = (weapon == ArmoryWeaponKind::SpasSlug) ? 1u : 0u;
            } else if (weapon == ArmoryWeaponKind::TacticalCarbine) {
                spawnEjectedShell(cameraPos, cameraRot, 2u);
            }
        }
        return true;
    }

    bool startReload() noexcept {
        const auto& spec = armoryWeaponSpec(activeWeapon_);
        if (spec.magCapacity <= 0 || reloadTimer_ > 0.0f) {
            return false;
        }
        const int cur = ammoPools_[static_cast<std::size_t>(spec.ammoPoolIndex)];
        if (cur >= spec.magCapacity) {
            return false;
        }
        reloadDuration_ = spec.reloadSec;
        reloadTimer_ = spec.reloadSec;
        reloadSoundTimer_ = 0.16f;
        adsActive_ = false;
        return true;
    }

    ArmoryAudioCues update(float dt,
                           float walkSpeedRatio,
                           const render::float3& cameraPos,
                           const render::quat& cameraRot) {
        ArmoryAudioCues cues;
        const auto& spec = armoryWeaponSpec(activeWeapon_);

        cooldown_ = std::max(0.0f, cooldown_ - dt);
        equipTimer_ = std::max(0.0f, equipTimer_ - dt);
        muzzleFlashTimer_ = std::max(0.0f, muzzleFlashTimer_ - dt);
        slicerFlashTimer_ = std::max(0.0f, slicerFlashTimer_ - dt);
        pinPullTimer_ = std::max(0.0f, pinPullTimer_ - dt);
        recoilKick_ = std::max(0.0f, recoilKick_ - dt * (activeWeapon_ == ArmoryWeaponKind::TacticalCarbine ? 6.8f : 4.2f));
        boltKick_ = std::max(0.0f, boltKick_ - dt * 9.5f);

        const float adsTarget = adsActive_ ? 1.0f : 0.0f;
        adsWeight_ += (adsTarget - adsWeight_) * std::min(1.0f, dt * 12.0f);

        if (pumpDelayTimer_ > 0.0f) {
            pumpDelayTimer_ -= dt;
            if (pumpDelayTimer_ <= 0.0f) {
                pumpDelayTimer_ = 0.0f;
                pumpTimer_ = 0.24f;
                cues.playPumpRack = true;
                spawnEjectedShell(cameraPos, cameraRot, pendingEjectKind_);
            }
        }
        if (pumpTimer_ > 0.0f) {
            pumpTimer_ = std::max(0.0f, pumpTimer_ - dt);
        }

        if (reloadTimer_ > 0.0f) {
            reloadTimer_ -= dt;
            reloadSoundTimer_ -= dt;
            if (spec.shellByShellReload && reloadSoundTimer_ <= 0.0f && reloadTimer_ > 0.20f) {
                reloadSoundTimer_ = 0.24f;
                cues.playReloadShell = true;
            }
            if (reloadTimer_ <= 0.0f) {
                reloadTimer_ = 0.0f;
                ammoPools_[static_cast<std::size_t>(spec.ammoPoolIndex)] = spec.magCapacity;
                if (spec.hasPumpRack) {
                    pumpTimer_ = 0.22f;
                    cues.playPumpRack = true;
                } else {
                    cues.playMagReload = true;
                }
            }
        }

        bobPhase_ += dt * (2.2f + walkSpeedRatio * 7.2f);
        bobAmp_ = (0.003f + walkSpeedRatio * 0.010f) * (1.0f - adsWeight_ * 0.72f);

        // Integrate live ejected hulls / casings with simple floor bounce.
        for (auto& sh : ejectedShells_) {
            sh.age += dt;
            sh.vel.y -= 9.8f * dt;
            sh.pos += sh.vel * dt;
            sh.rot += sh.angVel * dt;
            if (sh.pos.y < 0.014f) {
                sh.pos.y = 0.014f;
                sh.vel.y = -sh.vel.y * 0.28f;
                sh.vel.x *= 0.62f;
                sh.vel.z *= 0.62f;
                sh.angVel = sh.angVel * 0.55f;
            }
        }
        std::erase_if(ejectedShells_, [](const EjectedShellVisual& s) { return s.age >= s.maxAge; });
        return cues;
    }

    float muzzleLightStrength() const noexcept {
        if (slicerFlashTimer_ > 0.0f) {
            return std::clamp(slicerFlashTimer_ / 0.14f, 0.0f, 1.0f) * 0.75f;
        }
        return std::clamp(muzzleFlashTimer_ / 0.068f, 0.0f, 1.0f);
    }

    render::float3 worldMuzzlePosition(const render::float3& cameraPos,
                                       const render::quat& cameraRot) const noexcept {
        using namespace render;
        const mat4 camWorld = mat4::translate(cameraPos) * mat4::rotate(cameraRot);
        const mat4 wLocal = computeWeaponLocalMatrix(activeWeapon_);
        return (camWorld * wLocal).transformPoint(activeMuzzleLocal());
    }

    float fovMultiplier() const noexcept {
        return 1.0f - adsWeight_ * 0.22f;
    }

    void draw(render::Renderer3D& renderer,
              const render::float3& cameraPos,
              const render::quat& cameraRot) const {
        using namespace render;
        const mat4 camWorld = mat4::translate(cameraPos) * mat4::rotate(cameraRot);
        const mat4 weaponLocal = computeWeaponLocalMatrix(activeWeapon_);
        const mat4 weaponWorld = camWorld * weaponLocal;

        if (activeWeapon_ == ArmoryWeaponKind::TacticalCarbine && carbine_.model) {
            const float magDrop = reloadTimer_ > 0.0f
                ? std::sin(std::clamp(reloadTimer_ / std::max(0.1f, reloadDuration_), 0.0f, 1.0f) * WeaponMeshFactory::kPi) * 0.14f
                : 0.0f;
            drawNodeWorld_.assign(carbine_.model->nodes.size(), mat4::identity());
            drawNodeWorld_[static_cast<std::size_t>(carbine_.boltNode)] = mat4::translate({0.0f, 0.0f, boltKick_ * 0.052f});
            drawNodeWorld_[static_cast<std::size_t>(carbine_.magNode)] = mat4::translate({0.0f, -magDrop, 0.0f});
            ModelDraw md;
            md.model = carbine_.model.get();
            md.world = weaponWorld;
            md.nodeWorld = &drawNodeWorld_;
            renderer.drawModel(md);
        } else if ((activeWeapon_ == ArmoryWeaponKind::SpasBuckshot || activeWeapon_ == ArmoryWeaponKind::SpasSlug)) {
            const float pumpPhase = pumpTimer_ > 0.0f
                ? std::sin((pumpTimer_ / 0.24f) * WeaponMeshFactory::kPi)
                : 0.0f;
            if (externalSpas_.model) {
                ModelDraw md;
                md.model = externalSpas_.model.get();
                md.world = weaponWorld * mat4::rotateZ(-pumpPhase * 0.06f) * externalSpas_.normalizeXf;
                renderer.drawModel(md);
            } else if (spas_.model) {
                // Real independently sliding forend + bolt + mode-colored chambered shell!
                drawNodeWorld_.assign(spas_.model->nodes.size(), mat4::identity());
                drawNodeWorld_[static_cast<std::size_t>(spas_.forendNode)] = mat4::translate({0.0f, 0.0f, pumpPhase * 0.095f});
                drawNodeWorld_[static_cast<std::size_t>(spas_.boltNode)] = mat4::translate({0.0f, 0.0f, pumpPhase * 0.058f});
                drawNodeMask_.assign(spas_.model->nodes.size(), 1u);
                const bool isSlug = (activeWeapon_ == ArmoryWeaponKind::SpasSlug);
                drawNodeMask_[static_cast<std::size_t>(spas_.buckShellNode)] = isSlug ? 0u : 1u;
                drawNodeMask_[static_cast<std::size_t>(spas_.slugShellNode)] = isSlug ? 1u : 0u;
                ModelDraw md;
                md.model = spas_.model.get();
                md.world = weaponWorld;
                md.nodeWorld = &drawNodeWorld_;
                md.nodeMask = &drawNodeMask_;
                renderer.drawModel(md);
            }
        } else if (activeWeapon_ == ArmoryWeaponKind::FragGrenade && grenade_.model) {
            const float pull = pinPullTimer_ > 0.0f
                ? std::sin((pinPullTimer_ / 0.24f) * WeaponMeshFactory::kPi)
                : 0.0f;
            drawNodeWorld_.assign(grenade_.model->nodes.size(), mat4::identity());
            drawNodeWorld_[static_cast<std::size_t>(grenade_.pinNode)] =
                mat4::translate({-pull * 0.06f, pull * 0.018f, 0.0f}) * mat4::rotateZ(pull * 0.6f);
            ModelDraw md;
            md.model = grenade_.model.get();
            md.world = weaponWorld;
            md.nodeWorld = &drawNodeWorld_;
            renderer.drawModel(md);
        } else if (activeWeapon_ == ArmoryWeaponKind::SchismSlicer && slicer_.model) {
            const float roll = slicerRollRad();
            drawNodeWorld_.assign(slicer_.model->nodes.size(), mat4::identity());
            // Rotate twin emitter prongs around the -Z cutting axis to reflect exact cut-plane roll!
            drawNodeWorld_[static_cast<std::size_t>(slicer_.emitterHeadNode)] =
                mat4::translate({0.0f, 0.012f, 0.0f}) *
                mat4::rotateZ(roll) *
                mat4::translate({0.0f, -0.012f, 0.0f});
            ModelDraw md;
            md.model = slicer_.model.get();
            md.world = weaponWorld;
            md.nodeWorld = &drawNodeWorld_;
            renderer.drawModel(md);

            // Live 3D laser cut-plane preview ribbon aligned to center aim axis & current roll angle.
            const float pulse = slicerFlashTimer_ > 0.0f ? 4.8f : 1.65f;
            const mat4 beamWorld = camWorld *
                mat4::translate({0.0f, -0.02f, -0.35f}) *
                mat4::rotateZ(roll);
            renderer.drawMesh(slicerBeamMesh_, beamWorld, {0.18f, 0.92f, 1.0f, 0.34f},
                              kDrawTransparent | kDrawUnlit, 0.0f, pulse);
        }

        if (muzzleFlashTimer_ > 0.0f && activeWeapon_ != ArmoryWeaponKind::FragGrenade &&
            activeWeapon_ != ArmoryWeaponKind::SchismSlicer) {
            const float flashScale = (activeWeapon_ == ArmoryWeaponKind::TacticalCarbine) ? 0.72f : 1.0f;
            const mat4 flashXf = weaponWorld *
                mat4::translate(activeMuzzleLocal()) *
                mat4::scale({flashScale, flashScale, flashScale});
            renderer.drawMesh(flashMesh_, flashXf, {1.0f, 0.86f, 0.44f, 1.0f},
                              kDrawNoCastShadow | kDrawUnlit, 0.0f, 3.2f);
        }

        // Draw live ejected 12ga red/green hulls and 5.56 brass casings.
        for (const auto& sh : ejectedShells_) {
            const mat4 sxf = mat4::translate(sh.pos) *
                             mat4::rotateY(sh.rot.y) *
                             mat4::rotateX(sh.rot.x) *
                             mat4::rotateZ(sh.rot.z);
            float4 col{0.78f, 0.10f, 0.08f, 1.0f};
            float scale = 1.0f;
            if (sh.shellKind == 1u) {
                col = {0.14f, 0.48f, 0.16f, 1.0f}; // green heavy slug hull
            } else if (sh.shellKind == 2u) {
                col = {0.82f, 0.66f, 0.24f, 1.0f}; // 5.56 brass casing
                scale = 0.65f;
            }
            renderer.drawMesh(shellMesh_, sxf * mat4::scale({scale, scale, scale}), col,
                              kDrawNoCastShadow, 0.32f, 0.0f);
        }
    }

private:
    render::float3 activeMuzzleLocal() const noexcept {
        if (activeWeapon_ == ArmoryWeaponKind::TacticalCarbine) return carbine_.muzzleLocal;
        if (activeWeapon_ == ArmoryWeaponKind::SchismSlicer) return slicer_.muzzleLocal;
        if (externalSpas_.model) return externalSpas_.muzzleLocal;
        return spas_.muzzleLocal;
    }

    render::mat4 computeWeaponLocalMatrix(ArmoryWeaponKind weapon) const noexcept {
        using namespace render;
        const auto& spec = armoryWeaponSpec(weapon);
        const float bobX = std::cos(bobPhase_) * bobAmp_;
        const float bobY = std::abs(std::sin(bobPhase_)) * bobAmp_;
        const float equipDip = (equipTimer_ / 0.22f) * 0.16f;
        const float reloadDip = reloadTimer_ > 0.0f
            ? std::sin(std::clamp(reloadTimer_ / std::max(0.1f, reloadDuration_), 0.0f, 1.0f) * WeaponMeshFactory::kPi) * 0.10f
            : 0.0f;

        float3 hipPos{0.205f, -0.215f, -0.44f};
        float3 adsPos{0.0f,   -0.068f, -0.34f};
        float toeYaw = 0.032f;

        if (weapon == ArmoryWeaponKind::TacticalCarbine) {
            hipPos = {0.195f, -0.205f, -0.42f};
            adsPos = {0.0f,   -0.066f, -0.30f};
            toeYaw = 0.025f;
        } else if (weapon == ArmoryWeaponKind::FragGrenade) {
            hipPos = {0.19f, -0.175f, -0.36f};
            adsPos = hipPos;
            toeYaw = 0.08f;
        } else if (weapon == ArmoryWeaponKind::SchismSlicer) {
            hipPos = {0.20f, -0.195f, -0.39f};
            adsPos = hipPos;
            toeYaw = 0.02f;
        }

        const float3 basePos = hipPos * (1.0f - adsWeight_) + adsPos * adsWeight_;
        // Strictly clamp Z rearward offset so no part of any viewmodel ever crosses cam.zNear (0.08m).
        const float clampedZ = std::min(-0.28f, basePos.z + recoilKick_ * 0.065f);
        const float3 offset{
            basePos.x + bobX,
            basePos.y - bobY - reloadDip - equipDip,
            clampedZ
        };
        const float pitch = recoilKick_ * spec.recoilPitchRad - reloadDip * 0.85f - equipDip * 1.4f;
        const float yaw = toeYaw * (1.0f - adsWeight_);
        return mat4::translate(offset) * mat4::rotateY(yaw) * mat4::rotateX(pitch);
    }

    void spawnEjectedShell(const render::float3& cameraPos,
                           const render::quat& cameraRot,
                           uint8_t shellKind) {
        using namespace render;
        const mat4 camWorld = mat4::translate(cameraPos) * mat4::rotate(cameraRot);
        const mat4 wWorld = camWorld * computeWeaponLocalMatrix(activeWeapon_);
        const float3 portLocal = (activeWeapon_ == ArmoryWeaponKind::TacticalCarbine)
            ? carbine_.ejectionLocal
            : spas_.ejectionLocal;
        EjectedShellVisual sh;
        sh.pos = wWorld.transformPoint(portLocal);
        const float3 rightW = cameraRot.rotate({1.0f, 0.0f, 0.0f});
        const float3 upW = cameraRot.rotate({0.0f, 1.0f, 0.0f});
        const float3 backW = cameraRot.rotate({0.0f, 0.0f, 1.0f});
        sh.vel = rightW * 1.85f + upW * 1.35f + backW * 0.45f;
        sh.angVel = {11.0f, 7.5f, 14.0f};
        sh.shellKind = shellKind;
        ejectedShells_.push_back(sh);
        if (ejectedShells_.size() > 24u) {
            ejectedShells_.erase(ejectedShells_.begin());
        }
    }

    Spas12RigModel spas_;
    CarbineRigModel carbine_;
    GrenadeRigModel grenade_;
    SlicerRigModel slicer_;
    ExternalWeaponOverride externalSpas_;
    render::Mesh flashMesh_{};
    render::Mesh shellMesh_{};
    render::Mesh slicerBeamMesh_{};
    std::vector<EjectedShellVisual> ejectedShells_;
    // Persistent draw buffers so ModelDraw::nodeWorld / nodeMask stay valid until renderer_.render().
    mutable std::vector<render::mat4> drawNodeWorld_;
    mutable std::vector<uint8_t> drawNodeMask_;

    ArmoryWeaponKind activeWeapon_ = ArmoryWeaponKind::SpasBuckshot;
    std::array<int, 4> ammoPools_{{30, 8, 6, 0}};
    float cooldown_ = 0.0f;
    float equipTimer_ = 0.0f;
    float reloadTimer_ = 0.0f;
    float reloadDuration_ = 1.05f;
    float reloadSoundTimer_ = 0.0f;
    float recoilKick_ = 0.0f;
    float boltKick_ = 0.0f;
    float muzzleFlashTimer_ = 0.0f;
    float slicerFlashTimer_ = 0.0f;
    float pinPullTimer_ = 0.0f;
    float pumpDelayTimer_ = 0.0f;
    float pumpTimer_ = 0.0f;
    uint8_t pendingEjectKind_ = 0u;
    bool adsActive_ = false;
    float adsWeight_ = 0.0f;
    float slicerRollDeg_ = 0.0f;
    float bobPhase_ = 0.0f;
    float bobAmp_ = 0.0f;
};

} // namespace aiverse::demo::anatomy_fps
