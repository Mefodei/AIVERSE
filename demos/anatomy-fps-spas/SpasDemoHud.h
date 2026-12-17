#pragma once
// High-contrast ImGui HUD, 5-weapon tactical reticle (including rotating Schism Slicer cut-line),
// pause-only Demo Control Menu (5 weapons, 5 target/prop archetypes, Showcase Lineup, realism
// presets, gore/cutout tuning, 4 reaction modes), and polymorphic Zone Integrity Inspector.

#include "IRangeTarget.h"
#include "SofArenaLevel.h"
#include "SpasArmoryTypes.h"
#include "SpasAudioSystem.h"
#include "VividEnemyActor.h"
#include "engine/platform/Platform.h"
#include "engine/render/ImGuiLayer.h"
#include "imgui.h"
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <string>

namespace aiverse::demo::anatomy_fps {

namespace hud_style {
constexpr float kMarginPx = 14.0f;
constexpr float kMenuWidthPx = 330.0f;
constexpr float kMenuButtonHalfWidthPx = 152.0f;
constexpr float kSlicerReticleHalfLenPx = 42.0f;
constexpr float kDegToRad = 3.14159265f / 180.0f;
constexpr ImVec4 kPanelBg{0.06f, 0.08f, 0.11f, 0.86f};
constexpr ImVec4 kPanelBorder{0.32f, 0.42f, 0.54f, 0.72f};
} // namespace hud_style

struct SpasHudState {
    bool gameplayActive = false;
    bool infiniteAmmo = false;
    bool showHitboxes = false;
    bool slowMo = false;
    DemoGoreSettings gore{};
    int selectedArchetype = -1;
    EnemyBehaviorMode enemyBehavior = EnemyBehaviorMode::StandTarget;
    YardAtmosphere atmosphere = YardAtmosphere::Daylight;
    int shells = 0;
    bool reloading = false;
    bool realActorsActive = false;
    bool realMocapActive = false;
    bool realWeaponModel = false;
    std::size_t enemyCount = 0;
    std::size_t pieceCount = 0;
    std::size_t poolCount = 0;
    const std::string* lastHitSummary = nullptr;
    const lib::mechanics::AnatomyProfileDef* activeProfile = nullptr;
    const VividEnemyActor* nearestEnemy = nullptr;
    SpasAudioSystem* audio = nullptr;

    // Schism Showcase Armory & polymorphic target fields.
    bool useArmoryState = false;
    ArmoryWeaponKind activeWeapon = ArmoryWeaponKind::SpasBuckshot;
    int ammoInMag = -1;
    int ammoCapacity = 8;
    float slicerRollDeg = 0.0f;
    RangeTargetKind spawnTargetKind = RangeTargetKind::HumanoidVivid;
    std::size_t propCount = 0;
    int cumulativeWounds = -1;
    const RangeTargetHudStatus* nearestTargetStatus = nullptr;
    const lib::mechanics::AnatomyBodyState* nearestTargetBody = nullptr;
    const lib::mechanics::AnatomyProfileDef* nearestTargetProfile = nullptr;
};

struct SpasHudOutput {
    bool enterGameplay = false;
    bool presetChanged = false;
    bool goreConfigChanged = false;
    bool armorToggleChanged = false;
    bool spawnEnemy = false;
    bool spawnShowcaseLineup = false;
    bool targetKindChanged = false;
    bool weaponChanged = false;
    bool resetScene = false;
    bool clearGore = false;
    bool throwGrenade = false;
    bool menuRectValid = false;
    bool anyPopupOpen = false;
    ImVec2 menuRectMin{0.0f, 0.0f};
    ImVec2 menuRectMax{0.0f, 0.0f};
};

inline const char* presetLabel(DamageRealismPreset p) noexcept {
    switch (p) {
        case DamageRealismPreset::RealisticTactical: return "Realistic Tactical (TLOU2/RE2)";
        case DamageRealismPreset::DeepWoundsFlesh:   return "Deep Wounds / FLESH (L4D2/DI2)";
        case DamageRealismPreset::ArcadeSof:         return "Arcade Brutal (SoF)";
    }
    return "Realistic Tactical";
}

inline const char* weaponLabel(DemoWeaponKind w) noexcept {
    return armoryWeaponLabel(armoryWeaponFromLegacy(w));
}

inline const char* reactionLabel(EnemyReactionMode r) noexcept {
    switch (r) {
        case EnemyReactionMode::HybridIkRagdoll:  return "Hybrid: IK -> Box3D Ragdoll";
        case EnemyReactionMode::BiomechanicalIK:  return "Biomechanical IK + Limp";
        case EnemyReactionMode::FullBox3DRagdoll: return "Full Box3D Ragdoll";
        case EnemyReactionMode::ClipsOnly:        return "Clips / Stagger Only";
    }
    return "Hybrid";
}

inline void drawReticleAndSlicerOverlay(const SpasHudState& state,
                                        ArmoryWeaponKind activeW,
                                        float winW,
                                        float winH) {
    auto* dl = ImGui::GetForegroundDrawList();
    const ImVec2 center{winW * 0.5f, winH * 0.5f};
    const ImU32 shadowCol = IM_COL32(10, 14, 18, state.gameplayActive ? 190 : 90);

    if (activeW == ArmoryWeaponKind::SchismSlicer) {
        const ImU32 cyan = state.gameplayActive ? IM_COL32(72, 242, 255, 240) : IM_COL32(120, 210, 225, 130);
        const float roll = state.slicerRollDeg * hud_style::kDegToRad;
        const float dx = std::cos(roll) * hud_style::kSlicerReticleHalfLenPx;
        const float dy = -std::sin(roll) * hud_style::kSlicerReticleHalfLenPx;
        dl->AddLine({center.x - dx, center.y - dy}, {center.x + dx, center.y + dy}, shadowCol, 4.0f);
        dl->AddLine({center.x - dx, center.y - dy}, {center.x + dx, center.y + dy}, cyan, 2.0f);
        dl->AddCircle(center, 6.0f, cyan, 16, 1.5f);
        char angleBuf[32];
        std::snprintf(angleBuf, sizeof(angleBuf), "CUT %.0f deg", state.slicerRollDeg);
        dl->AddRectFilled({center.x + 14.0f, center.y + 12.0f}, {center.x + 104.0f, center.y + 30.0f},
                          IM_COL32(12, 18, 26, 200), 3.0f);
        dl->AddText({center.x + 19.0f, center.y + 14.0f}, cyan, angleBuf);
        return;
    }

    if (activeW == ArmoryWeaponKind::FragGrenade) {
        const ImU32 grenCol = state.gameplayActive ? IM_COL32(255, 192, 92, 230) : IM_COL32(200, 205, 210, 115);
        dl->AddCircle(center, 16.0f, shadowCol, 24, 3.0f);
        dl->AddCircle(center, 16.0f, grenCol, 24, 1.6f);
        dl->AddCircleFilled(center, 2.2f, grenCol, 10);
        return;
    }

    const ImU32 col = state.gameplayActive ? IM_COL32(255, 228, 102, 240) : IM_COL32(215, 224, 232, 120);
    const bool tight = (activeW == ArmoryWeaponKind::TacticalCarbine || activeW == ArmoryWeaponKind::SpasSlug);
    const float gap = tight ? 5.0f : 10.0f;
    const float arm = tight ? 9.0f : 12.0f;
    if (!tight) {
        dl->AddCircle(center, 22.0f, IM_COL32(255, 210, 90, state.gameplayActive ? 145 : 70), 24, 1.5f);
    } else {
        dl->AddCircleFilled(center, 2.4f, shadowCol, 12);
        dl->AddCircleFilled(center, 1.8f, col, 12);
    }
    auto drawArm = [&](ImVec2 a, ImVec2 b) {
        dl->AddLine(a, b, shadowCol, 3.4f);
        dl->AddLine(a, b, col, 1.8f);
    };
    drawArm({center.x - gap - arm, center.y}, {center.x - gap, center.y});
    drawArm({center.x + gap, center.y}, {center.x + gap + arm, center.y});
    drawArm({center.x, center.y - gap - arm}, {center.x, center.y - gap});
    drawArm({center.x, center.y + gap}, {center.x, center.y + gap + arm});
}

inline void drawTopTelemetryBar(const SpasHudState& state,
                                ArmoryWeaponKind activeW,
                                int curAmmo,
                                int curCap) {
    ImGui::SetNextWindowPos({hud_style::kMarginPx, hud_style::kMarginPx}, ImGuiCond_Always);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, hud_style::kPanelBg);
    ImGui::PushStyleColor(ImGuiCol_Border, hud_style::kPanelBorder);
    constexpr ImGuiWindowFlags kFlags =
        ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar;
    if (ImGui::Begin("Anatomy Telemetry", nullptr, kFlags)) {
        ImGui::TextColored({0.95f, 0.97f, 1.0f, 1.0f}, "AIVERSE Schism | %s%s",
                           presetLabel(state.gore.preset), state.slowMo ? " [SLOW-MO 0.25x]" : "");
        ImGui::TextColored({0.88f, 0.94f, 1.0f, 1.0f}, "Weapon: %s | Physics: %s",
                           armoryWeaponLabel(activeW), reactionLabel(state.gore.reactionMode));

        if (activeW == ArmoryWeaponKind::SchismSlicer) {
            ImGui::TextColored({0.58f, 0.95f, 1.0f, 1.0f},
                               "Charge: READY (Cut %.0f deg) | Targets: %zu | Props: %zu | Pieces: %zu",
                               state.slicerRollDeg, state.enemyCount, state.propCount, state.pieceCount);
        } else if (state.infiniteAmmo || curCap <= 0) {
            ImGui::Text("Ammo: INF | Targets: %zu | Props: %zu | Pieces: %zu | Pools: %zu",
                        state.enemyCount, state.propCount, state.pieceCount, state.poolCount);
        } else {
            ImGui::Text("Mag: %d/%d %s | Targets: %zu | Pieces: %zu",
                        curAmmo, curCap, state.reloading ? "[RELOADING]" : "",
                        state.enemyCount, state.pieceCount);
        }
        if (state.cumulativeWounds >= 0) {
            ImGui::SameLine();
            ImGui::TextColored({0.96f, 0.68f, 0.64f, 1.0f}, "| Wounds: %d", state.cumulativeWounds);
        }
        if (state.lastHitSummary) {
            ImGui::TextColored({1.0f, 0.88f, 0.46f, 1.0f}, "%s", state.lastHitSummary->c_str());
        }
        ImGui::TextColored({0.82f, 0.88f, 0.94f, 1.0f},
                           "1-5 Armory | LMB Fire/Cut | RMB ADS/Snap | Q/E/Wheel Angle | F8 Target | F9 Showcase | Esc Menu");
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
}

inline void drawWeaponStrip(ArmoryWeaponKind activeW, float winW, float winH) {
    ImGui::SetNextWindowPos({winW * 0.5f, winH - hud_style::kMarginPx}, ImGuiCond_Always, {0.5f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.05f, 0.07f, 0.10f, 0.84f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.32f, 0.42f, 0.54f, 0.65f));
    constexpr ImGuiWindowFlags kFlags =
        ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoInputs;
    if (ImGui::Begin("Armory Strip", nullptr, kFlags)) {
        for (int i = 0; i < kArmoryWeaponCount; ++i) {
            if (i > 0) ImGui::SameLine(0.0f, 12.0f);
            const auto wk = static_cast<ArmoryWeaponKind>(i);
            const bool sel = (wk == activeW);
            const ImVec4 col = sel
                ? (wk == ArmoryWeaponKind::SchismSlicer ? ImVec4(0.36f, 0.96f, 1.0f, 1.0f)
                                                        : ImVec4(1.0f, 0.88f, 0.36f, 1.0f))
                : ImVec4(0.72f, 0.77f, 0.84f, 1.0f);
            ImGui::TextColored(col, "%s[%d] %s%s", sel ? ">" : "", i + 1, armoryWeaponShortName(wk), sel ? "<" : "");
        }
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
}

inline void drawZoneIntegrityList(const lib::mechanics::AnatomyBodyState& body,
                                  const lib::mechanics::AnatomyProfileDef& profile) {
    if (!ImGui::CollapsingHeader("Zone Integrity Inspector")) return;
    for (const auto& [zid, zdef] : profile.zones) {
        const auto it = body.zones.find(zid);
        if (it == body.zones.end()) continue;
        const auto& zs = it->second;
        const char* status = "OK";
        ImVec4 col{0.45f, 0.92f, 0.50f, 1.0f};
        if (zs.gibbed) { status = "GIBBED"; col = {0.95f, 0.22f, 0.22f, 1.0f}; }
        else if (zs.detached) { status = "SEVERED"; col = {0.95f, 0.42f, 0.22f, 1.0f}; }
        else if (zs.fractured) { status = "FRACTURED"; col = {1.0f, 0.78f, 0.25f, 1.0f}; }
        else if (zs.exposedLayerIndex > 0) { status = "EXPOSED"; col = {1.0f, 0.88f, 0.45f, 1.0f}; }
        int32_t curHp = 0;
        for (int32_t v : zs.layerIntegrity) curHp += v;
        ImGui::TextColored(col, "%-13s : %-9s (%d)", zdef.name.c_str(), status, curHp);
    }
}

inline void drawZoneInspector(const SpasHudState& state) {
    if (state.nearestTargetStatus) {
        const auto& ts = *state.nearestTargetStatus;
        ImGui::Separator();
        ImGui::Text("Target: %s [%s]", ts.displayName.c_str(), ts.stateTag.c_str());
        if (ts.isProp) {
            ImGui::Text("Fracture Shards: %zu", ts.woundOrShardCount);
        } else {
            ImGui::Text("Wounds: %zu | Move:%d%% | Support:%d/%d",
                        ts.woundOrShardCount, ts.locomotionMilli / 10, ts.supportActive, ts.supportTotal);
        }
        if (state.nearestTargetBody && state.nearestTargetProfile) {
            drawZoneIntegrityList(*state.nearestTargetBody, *state.nearestTargetProfile);
        }
        return;
    }

    if (!state.nearestEnemy || !state.activeProfile) return;
    const VividEnemyActor* target = state.nearestEnemy;
    ImGui::Separator();
    const char* stateTag = target->isObliterated() ? "OBLITERATED"
        : (target->isDead() ? (target->isRagdollActive() ? "DEAD/RAGDOLL" : "DEAD")
            : (target->isRagdollActive() ? "RAGDOLL"
                : (target->isFallen() ? "DOWNED" : (target->isCrawling() ? "CRAWL" : "ALIVE"))));
    ImGui::Text("Target: %s [%s]", target->archetypeName(), stateTag);
    ImGui::Text("Wounds: %zu | Move:%d%% | Grip:%d%%/%d%%",
                target->woundPatchCount(), target->locomotionMilli() / 10,
                target->gripLMilli() / 10, target->gripRMilli() / 10);
    if (const auto* st = target->anatomyState()) {
        drawZoneIntegrityList(*st, *state.activeProfile);
    }
}

inline void drawPauseMenuControls(SpasHudState& state, ArmoryWeaponKind activeW, SpasHudOutput& out) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.52f, 0.24f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.65f, 0.32f, 1.0f));
    if (ImGui::Button("PLAY / LOCK MOUSE (or Click 3D View)", {-1.0f, 30.0f})) out.enterGameplay = true;
    ImGui::PopStyleColor(2);
    ImGui::Separator();

    static constexpr const char* kPresets[] = {
        "Realistic Tactical (TLOU2/RE2)", "Deep Wounds / FLESH (L4D2/DI2)", "Arcade Brutal (SoF)"
    };
    int presetIdx = static_cast<int>(state.gore.preset);
    if (ImGui::Combo("Damage Preset", &presetIdx, kPresets, 3)) {
        state.gore.preset = static_cast<DamageRealismPreset>(presetIdx);
        out.presetChanged = true;
    }

    static constexpr const char* kReactions[] = {
        "Hybrid: IK -> Box3D Ragdoll", "Biomechanical IK + Limp", "Full Box3D Ragdoll", "Clips / Stagger Only"
    };
    int reactIdx = static_cast<int>(state.gore.reactionMode);
    if (ImGui::Combo("Reaction Mode", &reactIdx, kReactions, 4)) {
        state.gore.reactionMode = static_cast<EnemyReactionMode>(reactIdx);
    }

    static constexpr const char* kWeapons[] = {
        "1: 5.56 Carbine (Neat Holes / ADS)", "2: SPAS-12 Buckshot (Pump)",
        "3: SPAS-12 Heavy Slug (Pump)", "4: M67 Frag Grenade (Blast)", "5: Schism Plasma Plane-Cutter"
    };
    int weapIdx = static_cast<int>(activeW);
    if (ImGui::Combo("Armory (1-5)", &weapIdx, kWeapons, kArmoryWeaponCount)) {
        state.activeWeapon = static_cast<ArmoryWeaponKind>(weapIdx);
        state.gore.weapon = legacyWeaponFromArmory(state.activeWeapon);
        out.weaponChanged = true;
    }

    if (ImGui::SliderFloat("Chunks / Gore", &state.gore.goreChunkIntensity, 0.0f, 1.0f, "%.2f")) out.goreConfigChanged = true;
    if (ImGui::Checkbox("Mesh Cutout Holes", &state.gore.meshCutoutHoles)) out.goreConfigChanged = true;
    ImGui::SameLine();
    if (ImGui::Checkbox("Exit Wounds", &state.gore.exitWounds)) out.goreConfigChanged = true;
    if (ImGui::Checkbox("Dismemberment", &state.gore.allowDismemberment)) out.goreConfigChanged = true;
    ImGui::SameLine();
    if (ImGui::Checkbox("Overkill Gibs", &state.gore.allowGibbing)) out.goreConfigChanged = true;
    if (ImGui::Checkbox("Chest Armor Vest", &state.gore.chestArmorVest)) out.armorToggleChanged = true;
    ImGui::SameLine();
    ImGui::Checkbox("Point-Blank Blast", &state.gore.pointBlankBlast);
    ImGui::Separator();
    ImGui::TextColored({0.78f, 0.84f, 0.90f, 1.0f}, "VIVID: %s | Anim: %s | Armory: %s",
                       state.realActorsActive ? "Skinned" : "Proc",
                       state.realMocapActive ? "CMU BVH" : "Proc",
                       state.realWeaponModel ? "PBR" : "Proc");
}

inline void drawPauseMenuSpawnerAndEnv(SpasHudState& state, SpasHudOutput& out) {
    static constexpr const char* kTargets[] = {
        "Humanoid (VIVID)", "Combat Mech", "8-Legged Spider", "Tempered Glass Pane", "Destructible Concrete Wall"
    };
    int targetIdx = static_cast<int>(state.spawnTargetKind);
    if (ImGui::Combo("Target (F8)", &targetIdx, kTargets, kRangeTargetKindCount)) {
        state.spawnTargetKind = static_cast<RangeTargetKind>(targetIdx);
        out.targetKindChanged = true;
    }
    if (state.spawnTargetKind == RangeTargetKind::HumanoidVivid) {
        static constexpr const char* kArchetypeLabels[] = {
            "Random VIVID Actor", "Luca (Operative)", "Omar (Mercenary)",
            "Kofi (Bruiser)", "Mateo (Veteran)", "Iris (Specialist)", "Ama (Recon)"
        };
        int comboIdx = state.selectedArchetype + 1;
        if (ImGui::Combo("VIVID Actor", &comboIdx, kArchetypeLabels, 7)) {
            state.selectedArchetype = comboIdx - 1;
        }
    }

    constexpr float kBtnW = hud_style::kMenuButtonHalfWidthPx;
    if (ImGui::Button("+ Spawn Target (F5)", {kBtnW, 0.0f})) out.spawnEnemy = true;
    ImGui::SameLine();
    if (ImGui::Button("Showcase All (F9)", {kBtnW, 0.0f})) out.spawnShowcaseLineup = true;
    if (ImGui::Button("Reset Range (F6)", {kBtnW, 0.0f})) out.resetScene = true;
    ImGui::SameLine();
    if (ImGui::Button("Clear Debris (F7)", {kBtnW, 0.0f})) out.clearGore = true;

    static constexpr const char* kBehaviors[] = {"Stand Still (Test)", "Patrol Yard", "Advance on Player"};
    int behIdx = static_cast<int>(state.enemyBehavior);
    if (ImGui::Combo("AI Behavior", &behIdx, kBehaviors, 3)) {
        state.enemyBehavior = static_cast<EnemyBehaviorMode>(behIdx);
    }

    ImGui::Checkbox("Infinite Ammo", &state.infiniteAmmo);
    ImGui::SameLine();
    ImGui::Checkbox("Hitboxes (H)", &state.showHitboxes);
    ImGui::Checkbox("Slow-Mo 0.25x (T)", &state.slowMo);
    ImGui::SameLine();
    if (ImGui::Button("Throw Grenade (G)")) out.throwGrenade = true;

    static constexpr const char* kAtmospheres[] = {"Daylight Yard", "Golden Dusk", "Night Floodlights"};
    int atmIdx = static_cast<int>(state.atmosphere);
    if (ImGui::Combo("Sky & Light", &atmIdx, kAtmospheres, 3)) {
        state.atmosphere = static_cast<YardAtmosphere>(atmIdx);
    }
    if (state.audio) {
        float vol = state.audio->masterVolume();
        if (ImGui::SliderFloat("Sound Vol", &vol, 0.0f, 1.0f, "%.2f")) state.audio->setMasterVolume(vol);
    }
}

inline void drawPauseMenu(SpasHudState& state, ArmoryWeaponKind activeW, float winW, SpasHudOutput& out) {
    ImGui::SetNextWindowPos({winW - hud_style::kMenuWidthPx - hud_style::kMarginPx, hud_style::kMarginPx}, ImGuiCond_Always);
    ImGui::SetNextWindowSize({hud_style::kMenuWidthPx, 0.0f}, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.92f);
    const bool menuOpen = ImGui::Begin("Schism Range & Armory Menu (Esc)", nullptr,
                                       ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
    const ImVec2 winPos = ImGui::GetWindowPos();
    const ImVec2 winSize = ImGui::GetWindowSize();
    out.menuRectMin = winPos;
    out.menuRectMax = {winPos.x + winSize.x, winPos.y + winSize.y};
    out.menuRectValid = true;
    if (menuOpen) {
        drawPauseMenuControls(state, activeW, out);
        drawPauseMenuSpawnerAndEnv(state, out);
        drawZoneInspector(state);
    }
    ImGui::End();
}

inline SpasHudOutput drawSpasDemoHud(render::ImGuiLayer& ui, float dt, SpasHudState& state) {
    SpasHudOutput out;
    ui.newFrame(dt);

    const ArmoryWeaponKind activeW = state.useArmoryState
        ? state.activeWeapon
        : armoryWeaponFromLegacy(state.gore.weapon);
    const int curAmmo = state.useArmoryState ? state.ammoInMag : state.shells;
    const int curCap = state.useArmoryState
        ? state.ammoCapacity
        : armoryWeaponSpec(ArmoryWeaponKind::SpasBuckshot).magCapacity;

    const float winW = platform::windowWidth();
    const float winH = platform::windowHeight();
    drawReticleAndSlicerOverlay(state, activeW, winW, winH);
    drawTopTelemetryBar(state, activeW, curAmmo, curCap);
    drawWeaponStrip(activeW, winW, winH);

    out.anyPopupOpen = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
    if (state.gameplayActive) {
        ImGui::SetNextWindowPos({winW - hud_style::kMarginPx, hud_style::kMarginPx}, ImGuiCond_Always, {1.0f, 0.0f});
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.06f, 0.09f, 0.12f, 0.88f));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.42f, 0.88f, 0.52f, 0.80f));
        constexpr ImGuiWindowFlags kHintFlags =
            ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoInputs;
        if (ImGui::Begin("FPS Menu Hint", nullptr, kHintFlags)) {
            ImGui::TextColored({0.78f, 1.0f, 0.82f, 1.0f}, "ESC: Pause / Menu");
        }
        ImGui::End();
        ImGui::PopStyleColor(2);
    } else {
        drawPauseMenu(state, activeW, winW, out);
    }

    ui.render();
    return out;
}

} // namespace aiverse::demo::anatomy_fps
