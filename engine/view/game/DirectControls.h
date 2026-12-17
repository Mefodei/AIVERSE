// directly controlled hero controls on the client (presentation only; the sim side is engine/game/DirectControl.h).
//
// game.json "directControl" configures a floating or fixed virtual joystick (left), an optional aim stick (right), ability
// buttons, keyboard / mouse and gamepad equivalents and the follow camera. Every frame the host feeds the pointer
// events and the held keys / pad axes; compose() turns them into one camera-relative move vector + aim, quantized
// exactly as the sim re-quantizes it (rules directControl.input), and changed() says when a kCmdDirectControl command is due
// (input is sticky in the sim: commands go out on change only). The camera follows the hero with smoothing,
// look-ahead along the stick and map bounds (aiverselib gameplay camera maths). draw() returns the sticks and buttons
// as screen-canvas triangles (ViewCanvas.h). Nothing here touches the simulation.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "ViewCanvas.h"
#include "../../game/DirectControl.h"
#include "../../render/CameraBehavior.h"

namespace aiverse::game {

struct Rules;

struct DirectControlStickConfig {
    bool enabled = true;
    bool floating = true;            // floating: appears where the finger lands inside `area`; fixed: at `center`
    float radius = 64;               // logical points: full deflection
    float deadzone = 0.12f;          // fraction of the radius
    float area[4] = {0, 0.3f, 0.5f, 1};   // normalized screen rect x0 y0 x1 y1 that captures the finger
    float center[2] = {0.14f, 0.78f};     // fixed stick centre / idle drawing position (normalized)
};

struct DirectControlButtonConfig {
    std::string ability;             // ability id of the hero type; "escape": the escape mode button (rules directControl.escape)
    int abilityIndex = -1;           // resolved against the hero type (direct_control::kEscapeAbility for "escape")
    // tap: cast on press; aim: press shows the aim, dragging the button aims it (direction + distance), release casts;
    // hold: press starts, release stops (rules directControl.abilities.hold repeats it while held)
    enum class Mode { Tap, Aim, Hold } mode = Mode::Tap;
    float dragRadius = 90;           // logical points of drag for the full ability range (aim mode)
    int weaponStep = 0;              // "weapon": "next" (+1) / "prev" (-1): switches the weapon in hand (rules "arsenal")
    int key = 0;                     // platform::Key (0: none)
    int padButton = -1;              // host gamepad button index (-1: none)
    float anchor[2] = {1, 1};        // normalized screen point the offset starts from
    float offset[2] = {-110, -110};  // logical points
    float radius = 34;
    // "action": a project InputFlow action instead of an ability. A tap / press sends the native module commands that
    // directControl.moduleActions bind to it; "TopDownFire" (mode "hold") is held fire (sprint of a hero that reads
    // fire as run). Keys keep their own InputFlow bindings in input/actions.json, so `key` is not used for it.
    std::string action;
    std::string id;                  // name for view.control_button(id, shown) (view scripts show / hide the button)
    std::string icon;                // content image drawn inside the button ("" = none)
    bool shown = true;               // "shown": false starts hidden until a view script shows it
    float color[3] = {120 / 255.0f, 200 / 255.0f, 1.0f};   // "color": [r, g, b] 0..1 of the inner disc
};

// The follow camera is the shared LENS follow body (render::CameraFollowSettings / CameraFollow, CameraBehavior.h):
// game.json directControl.camera, then the map's "camera" block on top; both may name a preset.

// game.json directControl "aimAssist": the stick's aim bends toward the target nearest to it (client side: the sim gets an
// ordinary aim angle), per input source. Absent: off.
struct DirectControlAimAssistConfig {
    bool touch = false, pad = false, mouse = false;   // which aim sources it helps (true as the block: touch + pad)
    float cone = 30;                 // degrees either side of the stick that a target may be off
    float range = 0;                 // world units (0: the hero's aim / weapon range)
    float stickiness = 1.4f;         // the locked target stays while inside cone * stickiness
    bool tapFire = true;             // a short tap on the aim stick (touch) shoots at the nearest target
    float tapTime = 0.25f;           // seconds: a press shorter than this with a small deflection is a tap
    float tapFireTime = 0.4f;        // seconds of fire a tap gives
    bool any() const { return touch || pad || mouse; }
};

struct DirectControlControlConfig {
    bool enabled = false;
    enum class Touch { Auto, Always, Never } touch = Touch::Auto;   // touch sticks: on touch devices (auto)
    enum class MouseAim { Hold, Always, Off } mouseAim = MouseAim::Hold;   // aim at the cursor while LMB is held
    DirectControlStickConfig move, aim;
    std::vector<DirectControlButtonConfig> buttons;
    render::CameraFollowSettings camera;
    DirectControlAimAssistConfig assist;
    float padDeadzone = 0.15f;
    // "stick": "world" (default): the move stick / keys point in world directions under the camera yaw;
    // "screen": the sim gets the stick in screen axes (up = +z ... as if the camera yaw were 0), for games that read
    // it as forward / turn (tank steering) while the camera turns with the hero (ECS view camera, lens.screen)
    bool screenStick = false;
    // "moduleActions": [{"action": "<InputFlow action>", "command": 32768..65535, "param": n}]: when the project action
    // triggers (input/actions.json, e.g. in Units.DirectControl) the client sends that native module command with
    // `param` (NativeModule::command). Keys of a game whose actions a native module implements.
    struct ModuleAction { std::string action; uint16_t command = 0; int64_t param = 0; };
    std::vector<ModuleAction> moduleActions;
};

// game.json "directControl" (absent: enabled = false). Ability ids resolve against `heroAbilities` (missing ids: -1).
// mapCamera: the map's "camera" block (keys of directControl.camera: pitch, yaw, distance, fov, ...), null: none
DirectControlControlConfig parseDirectControls(const Json& gameJson, const std::vector<std::string>& heroAbilities, const Json& mapCamera = Json());

class VirtualStick {
public:
    void configure(const DirectControlStickConfig& c) { cfg_ = c; cancel(); }
    // A pointer press: captured when inside the area (or the fixed ring); returns true when taken.
    bool begin(int64_t id, float x, float y, float screenW, float screenH);
    bool move(int64_t id, float x, float y);
    bool end(int64_t id);                 // true when it was this stick's pointer
    void cancel() { active_ = false; pointer_ = -1; vx_ = vy_ = 0; }
    bool active() const { return active_; }
    int64_t pointer() const { return pointer_; }
    float rawDeflection() const;          // |offset| / radius of the held stick (0 when idle), before the dead zone
    // deflection in [-1, 1]^2 (screen axes: +y down), dead zone removed and rescaled; length <= 1
    void value(float& x, float& y) const;
    // where to draw: base centre and knob (logical points)
    void geometry(float screenW, float screenH, float& bx, float& by, float& kx, float& ky) const;
    const DirectControlStickConfig& config() const { return cfg_; }

private:
    DirectControlStickConfig cfg_;
    bool active_ = false;
    int64_t pointer_ = -1;
    float ox_ = 0, oy_ = 0, vx_ = 0, vy_ = 0;   // origin, raw offset (points)
};

// A button event for the host to send as kCmdDirectControlAbility (direct_control::Ability). dirX / dirY: the button's drag in
// screen axes (+y down), length 0..1 of dragRadius; hasDir false: no drag (the sim aims along the aim / facing).
struct DirectControlButtonEvent {
    int button = -1;
    direct_control::Phase phase = direct_control::Phase::Tap;
    bool hasDir = false;
    float dirX = 0, dirY = 0;
};

// Escape mode preview: for `duration` seconds the move stick walks a ghost point at the hero's
// speed (walls kept, at most `budget` world units travelled); then the host sends the point as the escape destination
// (kCmdDirectControlAbility, index direct_control::kEscapeAbility). The hero stands still meanwhile; a single-player match pauses.
struct DirectControlEscapePreview {
    bool active = false;
    float x = 0, z = 0, speed = 0, timeLeft = 0, duration = 0, travelled = 0, budget = 0;
    void begin(float heroX, float heroZ, float heroSpeed, float seconds) {
        active = true; x = heroX; z = heroZ; speed = heroSpeed; duration = timeLeft = seconds; travelled = 0; budget = heroSpeed * seconds;
    }
    void cancel() { active = false; }
    float progress() const { return duration > 0 ? 1 - timeLeft / duration : 1; }
    // dirX / dirZ: world move stick (length <= 1); true once, when the time is up (send x, z and stop)
    bool update(float dt, float dirX, float dirZ, const std::function<bool(float, float)>& passable);
};

// What the host read this frame besides pointer events.
struct DirectControlFrameInput {
    bool up = false, down = false, left = false, right = false;   // keyboard (WASD / arrows)
    float padMoveX = 0, padMoveY = 0, padAimX = 0, padAimY = 0;   // gamepad sticks, screen axes (+y down)
    bool padFire = false, fireKey = false;
    bool mouseAim = false;           // cursor aim valid this frame (host: LMB held / always, cursor over the ground)
    float mouseDirX = 0, mouseDirZ = 0;   // world direction hero -> cursor ground point
    // aim assist (config().assist): what the hero could shoot, world offsets hero -> target (directControlAimCandidates)
    struct Target { uint64_t id = 0; float dx = 0, dz = 0; };
    std::vector<Target> targets;
    float time = 0;                  // seconds, monotonic: taps on the aim stick
};

class DirectControls {
public:
    void configure(const Json& gameJson, const DirectControlRules& rules, const Rules& rts, const Json& mapCamera = Json());
    bool active() const { return cfg_.enabled && rules_.enabled; }
    const DirectControlControlConfig& config() const { return cfg_; }
    bool touchUi(bool touchDevice) const {
        return cfg_.touch == DirectControlControlConfig::Touch::Always || (cfg_.touch == DirectControlControlConfig::Touch::Auto && touchDevice);
    }
    // pointer events in logical points: true = consumed by a stick / button
    bool pointerDown(int64_t id, float x, float y, float screenW, float screenH, bool touchUi);
    bool pointerMove(int64_t id, float x, float y);
    bool pointerUp(int64_t id, float x, float y);
    void cancelAll();
    // keyboard / pad buttons: down / up (aim buttons aim with the cursor / aim stick then: no drag direction)
    void buttonDown(int button);
    void buttonUp(int button);
    void pressAbility(int button) { buttonDown(button); buttonUp(button); }   // a click: down + up
    std::vector<DirectControlButtonEvent> takeButtonEvents() { std::vector<DirectControlButtonEvent> e; e.swap(events_); return e; }
    // a button event as the sim's payload; the drag is turned into a world direction for this camera yaw
    static direct_control::Ability abilityEvent(const DirectControlButtonEvent& e, int abilityIndex, float cameraYaw);
    static void screenToWorldDir(float sx, float sy, float cameraYaw, float& wx, float& wz);
    DirectControlEscapePreview& escape() { return escape_; }
    const DirectControlEscapePreview& escape() const { return escape_; }
    void worldMove(float& x, float& z) const { x = moveDirX_; z = moveDirZ_; }   // last composed move stick (world)
    int buttonAt(float x, float y, float screenW, float screenH) const;   // -1: none (hidden buttons are skipped)
    // view.control_button(id, shown): a hidden button is not drawn and takes no touches; hiding a held one releases it
    void setShown(const std::string& id, bool shown);
    bool shown(size_t button) const { return button < shown_.size() && shown_[button]; }
    bool actionHeld(const std::string& action) const;   // an "action" button of that action is held by a finger

    // The input of this frame, camera-relative (cameraYaw radians, Camera convention), quantized like the sim.
    direct_control::Input compose(const DirectControlFrameInput& in, float cameraYaw);
    // true once per change: the host sends kCmdDirectControl with direct_control::pack(q) and calls sent(q)
    bool changed(const direct_control::Input& q) const { return !haveSent_ || !(q == sent_); }
    void sent(const direct_control::Input& q) { sent_ = q; haveSent_ = true; }
    void resetSent() { haveSent_ = false; }

    // aim assist: the target the aim is bent to / a tap shoots at (0: none), for a lock marker
    uint64_t assistTarget() const { return lockId_; }

    // Follow camera: heroPos / moving direction from the presentation (interpolated) state.
    void updateCamera(render::Camera& cam, render::float3 heroPos, bool haveHero, float dt, float mapW, float mapH);
    void snapCamera(render::Camera& cam, render::float3 heroPos, float mapW, float mapH);
    // false: the stick does not point where the hero goes (pedals of a vehicle), so the stick look-ahead is off and
    // only the velocity look-ahead moves the focus. The host sets it every frame before updateCamera.
    void setStickLookAhead(bool on) { stickLook_ = on; }
    float heroSpeed() const { return follow_.speed(); }   // smoothed, world units / s (speed camera)
    // Multiplier for the distance fog density (Renderer3D::setFogScale): 1 without a configured fov.
    float fogScale() const;

    // Screen-canvas triangles of the sticks and buttons; ready[i] in [0, 1] = ability button i charge (1 ready).
    std::vector<ViewDrawBatch> draw(float screenW, float screenH, const std::vector<float>& ready) const;
    // A lock marker (aim assist) around a screen point; `radius` in logical points, `time` animates it.
    static ViewDrawBatch drawLock(float x, float y, float radius, float time);

private:
    void buttonCenter(size_t i, float screenW, float screenH, float& x, float& y) const;
    DirectControlControlConfig cfg_;
    DirectControlRules rules_;
    VirtualStick move_, aim_;
    std::vector<int64_t> buttonPointers_;   // per button: pointer holding it (-1 none)
    std::vector<float> dragX_, dragY_, downX_, downY_;   // per button: where the finger went down / is now
    std::vector<uint8_t> keyHeld_;          // per button: held by its key / pad button
    std::vector<uint8_t> shown_;            // per button: drawn and touchable (setShown)
    std::vector<DirectControlButtonEvent> events_;
    DirectControlEscapePreview escape_;
    direct_control::Input sent_;
    bool haveSent_ = false;
    float moveDirX_ = 0, moveDirZ_ = 0, aimDirX_ = 0, aimDirZ_ = 0;   // last composed world directions (camera look-ahead)
    bool aiming_ = false;
    render::CameraFollow follow_;
    bool stickLook_ = true;
    // aim assist
    float clock_ = 0, aimDownAt_ = 0, aimMaxDefl_ = 0, tapUntil_ = 0;
    bool tapPending_ = false;
    uint64_t lockId_ = 0, tapId_ = 0;
};

} // namespace aiverse::game
