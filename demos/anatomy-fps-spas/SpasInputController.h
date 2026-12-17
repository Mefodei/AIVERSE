#pragma once
// Canonical InputFlow controller for the Schism Anatomy & Mesh-Split FPS Showcase Range.
// Routes ALL interactive controls strictly through AIVERSE's canonical InputFlow pipeline.
// Escape (toggle_pause) always passes through even when ImGui has keyboard focus so the
// user can toggle between Menu and FPS mode reliably any number of times.

#include "engine/platform/InputFlow.h"
#include "engine/platform/Platform.h"

namespace aiverse::demo::anatomy_fps {

struct SpasInputFrame {
    float moveForward = 0.0f;
    float moveRight = 0.0f;
    float lookDeltaX = 0.0f;
    float lookDeltaY = 0.0f;
    float cutPlaneRotateAxis = 0.0f; // Q (-1) / E (+1) smooth cut-plane rotation
    float wheelDelta = 0.0f;         // MouseWheel Y via InputFlow Axis1D (slicer rotate / weapon cycle)
    bool primaryFire = false;        // LMB pressed (weapon-agnostic primary action)
    bool secondaryAction = false;    // RMB pressed (alt-fire / short grenade lob / slicer 45° snap)
    bool secondaryHeld = false;      // RMB held (ADS sight alignment for Carbine & SPAS-12)
    bool fireBuckshot = false;       // Compatibility alias for primaryFire
    bool fireSlug = false;           // Compatibility alias for secondaryAction
    bool reload = false;
    bool throwGrenade = false;
    bool toggleProfile = false;
    bool spawnEnemy = false;
    bool resetScene = false;
    bool clearGore = false;
    bool cycleTargetType = false;    // F8: cycle Humanoid / Mech / Spider / Glass / Concrete Wall
    bool spawnShowcaseLineup = false;// F9: populate full 5-target Schism showcase gallery
    bool toggleSlowMo = false;
    bool toggleHitboxes = false;
    bool togglePause = false;
    bool engageViewport = false;
    int selectWeapon = -1;           // 0=Carbine, 1=Buckshot, 2=Slug, 3=Grenade, 4=Schism Slicer
};

class SpasInputController final {
public:
    SpasInputController() : adapter_(flow_) {
        setupActionsAndContexts();
    }

    ~SpasInputController() {
        if (gameplayActive_) {
            platform::setPointerLock(false);
        }
    }

    void onPlatformEvent(const platform::Event& event,
                         bool uiCapturedPointer,
                         bool uiCapturedKeyboard) {
        if (event.type == platform::EventType::FocusLost) {
            setGameplayActive(false);
            adapter_.focusLost();
            return;
        }
        // Ignore OS key-repeat events so holding Escape/Tab/F5/F8/F9 never double-toggles actions.
        if (event.type == platform::EventType::KeyDown && event.repeat) {
            return;
        }
        // Escape must ALWAYS toggle pause/cursor even if an ImGui combo/slider holds keyboard focus.
        if ((event.type == platform::EventType::KeyDown || event.type == platform::EventType::KeyUp) &&
            event.key == platform::Key::Escape) {
            adapter_.onEvent(event);
            return;
        }
        if (uiCapturedPointer &&
            (event.type == platform::EventType::MouseDown ||
             event.type == platform::EventType::MouseUp ||
             event.type == platform::EventType::MouseMove ||
             event.type == platform::EventType::MouseWheel)) {
            adapter_.cancelPointer();
            return;
        }
        if (uiCapturedKeyboard &&
            (event.type == platform::EventType::KeyDown ||
             event.type == platform::EventType::KeyUp)) {
            adapter_.cancelKeyboard();
            return;
        }
        adapter_.onEvent(event);
    }

    void setGameplayActive(bool active) {
        if (gameplayActive_ == active) {
            return;
        }
        gameplayActive_ = active;
        if (active) {
            flow_.deactivateContext("fps.spas.menu");
            adapter_.cancelPointer();
            flow_.activateContext("fps.spas.gameplay", 10);
            platform::setPointerLock(true);
            // Swallow any stale trigger on the exact click that locked the mouse.
            swallowNextFireFrame_ = true;
        } else {
            flow_.deactivateContext("fps.spas.gameplay");
            adapter_.cancelPointer();
            adapter_.cancelKeyboard();
            flow_.activateContext("fps.spas.menu", 10);
            platform::setPointerLock(false);
            // Require a fresh click release/press before viewport click can re-engage.
            swallowNextEngageFrame_ = true;
        }
    }

    bool gameplayActive() const noexcept {
        return gameplayActive_;
    }

    SpasInputFrame sample(float dt) {
        using namespace lib::gameplay::inputflow;
        SpasInputFrame frame;
        const auto events = flow_.update(dt);

        auto triggered = [&](const char* name) {
            for (const auto& ev : events) {
                if (ev.action == name && ev.phase == Phase::Triggered) {
                    return true;
                }
            }
            return false;
        };

        frame.togglePause = triggered("toggle_pause");
        frame.toggleProfile = triggered("toggle_profile");
        frame.spawnEnemy = triggered("spawn_enemy");
        frame.resetScene = triggered("reset_scene");
        frame.clearGore = triggered("clear_gore");
        frame.cycleTargetType = triggered("cycle_target_type");
        frame.spawnShowcaseLineup = triggered("spawn_showcase_lineup");
        frame.toggleSlowMo = triggered("toggle_slowmo");
        frame.toggleHitboxes = triggered("toggle_hitboxes");
        if (triggered("weapon_1")) frame.selectWeapon = 0;
        else if (triggered("weapon_2")) frame.selectWeapon = 1;
        else if (triggered("weapon_3")) frame.selectWeapon = 2;
        else if (triggered("weapon_4")) frame.selectWeapon = 3;
        else if (triggered("weapon_5")) frame.selectWeapon = 4;

        if (!gameplayActive_) {
            if (swallowNextEngageFrame_) {
                swallowNextEngageFrame_ = false;
            } else {
                frame.engageViewport = triggered("engage_viewport");
            }
            return frame;
        }

        const auto isActive = [this](const char* actionName) -> bool {
            const auto* st = flow_.state(actionName);
            return st != nullptr && st->active;
        };
        const auto axisX = [this](const char* actionName) -> float {
            const auto* st = flow_.state(actionName);
            return st != nullptr ? st->value.x : 0.0f;
        };

        frame.moveForward = (isActive("move_forward") ? 1.0f : 0.0f) - (isActive("move_back") ? 1.0f : 0.0f);
        frame.moveRight = (isActive("move_right") ? 1.0f : 0.0f) - (isActive("move_left") ? 1.0f : 0.0f);
        frame.cutPlaneRotateAxis = (isActive("cut_plane_cw") ? 1.0f : 0.0f) - (isActive("cut_plane_ccw") ? 1.0f : 0.0f);

        frame.lookDeltaX = axisX("look_x");
        frame.lookDeltaY = axisX("look_y");
        frame.wheelDelta = axisX("wheel_axis");

        if (swallowNextFireFrame_) {
            swallowNextFireFrame_ = false;
        } else {
            frame.primaryFire = triggered("primary_fire");
            frame.secondaryAction = triggered("secondary_action");
            frame.secondaryHeld = isActive("secondary_hold");
            frame.fireBuckshot = frame.primaryFire;
            frame.fireSlug = frame.secondaryAction;
        }
        frame.reload = triggered("reload");
        frame.throwGrenade = triggered("throw_grenade");
        return frame;
    }

private:
    void setupActionsAndContexts() {
        using namespace lib::gameplay::inputflow;
        using platform::Key;

        flow_.defineAction({"move_forward", ValueType::Boolean});
        flow_.defineAction({"move_back", ValueType::Boolean});
        flow_.defineAction({"move_left", ValueType::Boolean});
        flow_.defineAction({"move_right", ValueType::Boolean});
        flow_.defineAction({"cut_plane_ccw", ValueType::Boolean});
        flow_.defineAction({"cut_plane_cw", ValueType::Boolean});
        flow_.defineAction({"look_x", ValueType::Axis1D});
        flow_.defineAction({"look_y", ValueType::Axis1D});
        flow_.defineAction({"wheel_axis", ValueType::Axis1D});
        flow_.defineAction({"primary_fire", ValueType::Boolean, {}, {Trigger::pressed()}});
        flow_.defineAction({"secondary_action", ValueType::Boolean, {}, {Trigger::pressed()}});
        flow_.defineAction({"secondary_hold", ValueType::Boolean});
        flow_.defineAction({"reload", ValueType::Boolean, {}, {Trigger::pressed()}});
        flow_.defineAction({"throw_grenade", ValueType::Boolean, {}, {Trigger::pressed()}});
        flow_.defineAction({"toggle_profile", ValueType::Boolean, {}, {Trigger::pressed()}});
        flow_.defineAction({"spawn_enemy", ValueType::Boolean, {}, {Trigger::pressed()}});
        flow_.defineAction({"reset_scene", ValueType::Boolean, {}, {Trigger::pressed()}});
        flow_.defineAction({"clear_gore", ValueType::Boolean, {}, {Trigger::pressed()}});
        flow_.defineAction({"cycle_target_type", ValueType::Boolean, {}, {Trigger::pressed()}});
        flow_.defineAction({"spawn_showcase_lineup", ValueType::Boolean, {}, {Trigger::pressed()}});
        flow_.defineAction({"toggle_slowmo", ValueType::Boolean, {}, {Trigger::pressed()}});
        flow_.defineAction({"toggle_hitboxes", ValueType::Boolean, {}, {Trigger::pressed()}});
        flow_.defineAction({"toggle_pause", ValueType::Boolean, {}, {Trigger::pressed()}});
        flow_.defineAction({"engage_viewport", ValueType::Boolean, {}, {Trigger::pressed()}});
        flow_.defineAction({"weapon_1", ValueType::Boolean, {}, {Trigger::pressed()}});
        flow_.defineAction({"weapon_2", ValueType::Boolean, {}, {Trigger::pressed()}});
        flow_.defineAction({"weapon_3", ValueType::Boolean, {}, {Trigger::pressed()}});
        flow_.defineAction({"weapon_4", ValueType::Boolean, {}, {Trigger::pressed()}});
        flow_.defineAction({"weapon_5", ValueType::Boolean, {}, {Trigger::pressed()}});

        MappingContext sysCtx;
        sysCtx.name = "fps.spas.system";
        sysCtx.bind("toggle_pause", {Device::Keyboard, int(Key::Escape)});
        sysCtx.bind("toggle_profile", {Device::Keyboard, int(Key::Tab)});
        sysCtx.bind("spawn_enemy", {Device::Keyboard, int(Key::F5)});
        sysCtx.bind("reset_scene", {Device::Keyboard, int(Key::F6)});
        sysCtx.bind("clear_gore", {Device::Keyboard, int(Key::F7)});
        sysCtx.bind("cycle_target_type", {Device::Keyboard, int(Key::F8)});
        sysCtx.bind("spawn_showcase_lineup", {Device::Keyboard, int(Key::F9)});
        sysCtx.bind("toggle_slowmo", {Device::Keyboard, int(Key::T)});
        sysCtx.bind("toggle_hitboxes", {Device::Keyboard, int(Key::H)});
        sysCtx.bind("weapon_1", {Device::Keyboard, int(Key::Num1)});
        sysCtx.bind("weapon_2", {Device::Keyboard, int(Key::Num2)});
        sysCtx.bind("weapon_3", {Device::Keyboard, int(Key::Num3)});
        sysCtx.bind("weapon_4", {Device::Keyboard, int(Key::Num4)});
        sysCtx.bind("weapon_5", {Device::Keyboard, int(Key::Num5)});
        flow_.registerContext(sysCtx);
        flow_.activateContext("fps.spas.system", 20);

        MappingContext menuCtx;
        menuCtx.name = "fps.spas.menu";
        menuCtx.bind("engage_viewport", {Device::MouseButton, 0});
        flow_.registerContext(menuCtx);
        flow_.activateContext("fps.spas.menu", 10);

        MappingContext playCtx;
        playCtx.name = "fps.spas.gameplay";
        playCtx.bind("move_forward", {Device::Keyboard, int(Key::W)});
        playCtx.bind("move_back", {Device::Keyboard, int(Key::S)});
        playCtx.bind("move_left", {Device::Keyboard, int(Key::A)});
        playCtx.bind("move_right", {Device::Keyboard, int(Key::D)});
        playCtx.bind("cut_plane_ccw", {Device::Keyboard, int(Key::Q)});
        playCtx.bind("cut_plane_cw", {Device::Keyboard, int(Key::E)});
        playCtx.bind("look_x", {Device::MouseAxis, 0});
        playCtx.bind("look_y", {Device::MouseAxis, 1});
        playCtx.bind("wheel_axis", {Device::MouseWheel, 1});
        playCtx.bind("primary_fire", {Device::MouseButton, 0});
        playCtx.bind("secondary_action", {Device::MouseButton, 1});
        playCtx.bind("secondary_hold", {Device::MouseButton, 1});
        playCtx.bind("reload", {Device::Keyboard, int(Key::R)});
        playCtx.bind("throw_grenade", {Device::Keyboard, int(Key::G)});
        flow_.registerContext(playCtx);
    }

    lib::gameplay::inputflow::InputFlow flow_;
    platform::InputFlowAdapter adapter_;
    bool gameplayActive_ = false;
    bool swallowNextFireFrame_ = false;
    bool swallowNextEngageFrame_ = false;
};

} // namespace aiverse::demo::anatomy_fps
