// GameClient input: platform events, picking, selection, commands and their acknowledgements, notices
// and simulation event processing. Split from GameClient.cpp (build memory).
#include <algorithm>
#include "engine/ui/UiScreenReader.h"
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "GameClient.h"
#include "ScriptCommandInput.h"
#include "NoticeEvents.h"
#include "engine/view/game/GameView.h"
#include "engine/view/game/RegionSwipe.h"
#include "engine/view/game/EntityActionControls.h"
#include "engine/game/Localize.h"
#include "engine/game/Tiles.h"
#include "engine/view/game/GameOverlayData.h"
#include "engine/view/game/GameOverlays.h"

using namespace aiverse;
using platform::Event;
using platform::EventType;
using platform::Key;
using i18n::Args;

namespace aiverse::client {

// After the simulation advanced: sounds of what happened, acknowledgements, listener at the camera.
void GameClient::acknowledgeSelectionClick(Entity target) {
    const auto* owner = sim_->world().alive(target) ? sim_->world().tryGet<Owner>(target) : nullptr;
    if (!owner || owner->player != human_ || spectator_) {
        sound_.resetSelectionClicks();
        return;
    }
    if (sound_.onSelectionClick(*sim_, target)) heardSelection_ = selection_;
}

void GameClient::presentOrder(const Command& c) {
    if (c.units.empty()) return;
    switch (c.type) {
    case kCmdMove: case kCmdAttack: case kCmdSmart: case kCmdPatrol: case kCmdRally:
    case kCmdSend: case kCmdFollow: case kCmdGuard: case kCmdGather: case kCmdRepair:
        break;
    default: return;
    }
    Vec3 pos = c.point;
    // a remembered (fog memory) target stays where the player last saw it: c.point, not the live position
    if (c.target.valid() && (!mod().rules().fog.memory || mod().targetInSight(*sim_, c.player, c.target)))
        if (const auto* transform = sim_->world().tryGet<Transform>(c.target)) pos = transform->pos;
    SimEvent event{kViewEventOrder, c.player, c.units.front(), c.target, c.type, pos};
    event.flags = c.flags;
    pendingOrders_.push_back(event);
    viewScripts_.queueLocalOrder(event);
}

void GameClient::pingMap(float3 point) {
    pendingPings_.push_back({point, human_});
    sound_.play(Cue::Ping);
}

// ------------------------------------------------------------------ picking / selection

bool GameClient::groundAt(float sx, float sy, float3& out) const {
    if (planet()) { // planet picking -> sim-space point (anchor(body) + body-local, Surface.h)
        int body; float3 local;
        if (!view_->pickPlanet(cam_, sx, sy, platform::windowWidth(), platform::windowHeight(), body, local)) return false;
        out = GameView::bodyToSim(body, local);
        return true;
    }
    return cam_.screenToGround(sx, sy, platform::windowWidth(), platform::windowHeight(), out);
}

#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)   // declared only in Debug builds (GameClient.h), like the other MARKUP hooks
bool GameClient::markupCameraAvailable() const {
    return !planet() && !directControlActive() && !campaignCamera_;
}
std::function<bool()> GameClient::markupCameraSnapshot() {
    if (!markupCameraAvailable()) return {};
    const float3 target=cam_.target;
    const float distance=cam_.distance,pitch=cam_.pitch,yaw=cam_.yaw;
    return [this,target,distance,pitch,yaw] {
        if (!markupCameraAvailable()) return false;
        cam_.target=target;cam_.distance=distance;cam_.pitch=pitch;cam_.yaw=yaw;
        return true;
    };
}
bool GameClient::markupCameraNavigate(float panX,float panY,float zoom,float focusX,float focusY) {
    if (!markupCameraAvailable() || !std::isfinite(panX) || !std::isfinite(panY) || !std::isfinite(zoom) ||
        zoom <= 0 || !std::isfinite(focusX) || !std::isfinite(focusY)) return false;
    // Same ground-anchored drag and distance zoom as ordinary camera input.
    if (panX != 0 || panY != 0) {
        float3 a, b;
        if (groundAt(focusX - panX, focusY - panY, a) && groundAt(focusX, focusY, b)) cam_.target += a - b;
    }
    if (zoom != 1.0f) cam_.distance = std::clamp(cam_.distance / zoom, cam_.minDistance, cam_.maxDistance);
    return true;
}
#endif

Entity GameClient::pick(float sx, float sy, bool targets) const {
    float3 g;
    if (!groundAt(sx, sy, g)) return kNullEntity;
    Entity best; float bestD = 1e9f;
    for (auto& o : scene_->objects) {
        if (!(targets ? o.targetable(rules_) : o.selectable(rules_))) continue;
        const UnitType& t = rules_.types[o.type];
        if (view_->spriteHit(cam_, o, sim_->module().as<GameCore>().state(*sim_).grid, sx, sy, platform::windowWidth(), platform::windowHeight())) {
            if (bestD > 0.01f) { best = o.entity; bestD = 0.01f; } // sprites stand above their ground point
            continue;
        }
        if (t.layer & kLayerAir) { // flyers are drawn above the ground: test in screen space
            float2 sp;
            if (objectScreen(o, 2.4f, sp)) {
                float d = std::hypot(sp.x - sx, sp.y - sy);
                if (d < 22 && d * 0.05f < bestD) { best = o.entity; bestD = d * 0.05f; }
            }
            continue;
        }
        float r = view_->selectionRadius(o.type) + (t.structure ? 0.2f : 0.35f);
        float d = std::hypot(g.x - o.pos.x, g.z - o.pos.z);
        if (planet()) { // same body, 3D distance between the picked ground point and the object's (body-local)
            int gb; float3 gl;
            if (o.body < 0 || !GameView::simToBody(g, gb, gl) || gb != o.body) continue;
            d = length(gl - o.pos);
        }
        if (d < r && d < bestD) { best = o.entity; bestD = d; }
    }
    return best;
}

void GameClient::cleanSelection() {
    World& w = sim_->world();
    selection_.erase(std::remove_if(selection_.begin(), selection_.end(), [&](Entity e) {
        const auto* unit = w.tryGetConst<Unit>(e);
        return !unit || (unit->flags & kUnitInHand) || !rules_.types[unit->type].selectable;
    }), selection_.end());
    // Selection may change through a view script without a pointer event.
    // Cancel now so returning to the original unit cannot revive its request.
    if (mode_ == Mode::ScriptCmd &&
        (spectator_ || !cards::Selection{w, rules_, human_, selection_}.stillTargeting(scriptCmd_, scriptSelection_))) {
        mode_ = Mode::Normal;
        scriptCmd_ = -1;
        scriptSelection_.clear();
    }
}

bool GameClient::selectionHasGarrison() const {
    for (Entity e : selection_) if (sim_->world().has<Garrison>(e)) return true;
    return false;
}

bool GameClient::selectionBuilds() const {   // a builder is selected (repair / reclaim modes)
    for (Entity e : selection_)
        if (auto* u = sim_->world().tryGet<Unit>(e); u && !rules_.types[u->type].builds.empty()) return true;
    return false;
}

void GameClient::selectBox(float x0, float y0, float x1, float y1, bool add) {
    if (x0 > x1) std::swap(x0, x1);
    if (y0 > y1) std::swap(y0, y1);
    std::vector<Entity> units, structs;
    for (auto& o : scene_->objects) {
        if (o.owner != human_ || !o.selectable(rules_)) continue;
        float2 sp;
        float y = (rules_.types[o.type].layer & kLayerAir) ? 2.4f : 0.3f;
        if (!objectScreen(o, y, sp)) continue;
        if (sp.x < x0 || sp.x > x1 || sp.y < y0 || sp.y > y1) continue;
        (rules_.types[o.type].structure ? structs : units).push_back(o.entity);
    }
    if (!add) selection_.clear();
    for (Entity e : units.empty() ? structs : units)
        if (std::find(selection_.begin(), selection_.end(), e) == selection_.end()) selection_.push_back(e);
}

void GameClient::selectSameType(Entity e) {
    auto* u = sim_->world().tryGet<Unit>(e);
    if (!u) return;
    selection_.clear();
    for (auto& o : scene_->objects) {
        if (o.owner != human_ || o.type != u->type || !o.selectable(rules_)) continue;
        float2 sp;
        if (objectScreen(o, o.pos.y, sp) && sp.x >= 0 && sp.y >= 0 &&
            sp.x <= platform::windowWidth() && sp.y <= platform::windowHeight())
            selection_.push_back(o.entity);
    }
}

void GameClient::command(uint16_t type, float sx, float sy, bool queue) {
    cleanSelection();
    if (selection_.empty()) return;
    Command c;
    c.type = type;
    c.flags = queue ? kCmdQueue : 0;
    c.units = selection_;
    float3 g;
    const bool hitGround = groundAt(sx, sy, g);
    if (hitGround) c.point = {Real::fromInt(int64_t(std::lround(g.x * 256))) / 256, Real{}, Real::fromInt(int64_t(std::lround(g.z * 256))) / 256};
    if (planet() && hitGround) c.point = simPoint(g);   // planets: all three coordinates
    Entity t = pick(sx, sy, type != kCmdMove && type != kCmdPatrol);   // order targets include remembered objects
    if (type != kCmdMove && type != kCmdPatrol) c.target = t;
    if (type == kCmdSmart && selectionHasGarrison()) {
        if (!t.valid() || !sim_->world().has<Garrison>(t)) return;
        c.type = kCmdSend; c.param = sendPercent_;
        std::vector<Entity> src;
        for (Entity e : selection_) if (e != t && sim_->world().has<Garrison>(e)) src.push_back(e);
        c.units = src;
    }
    if (!hitGround && !c.target.valid()) return;
    issue(c);
    if (hitGround) markers_.push_back({g, time_ + 0.6});
}

GameClient::BuildPreview GameClient::buildPreview(float sx, float sy) {
    float3 g;
    if (placeType_ < 0 || size_t(placeType_) >= rules_.types.size() || !groundAt(sx, sy, g)) return {};
    const UnitType& type = rules_.types[size_t(placeType_)];
    // Preserve the side of every half-cell boundary when converting a flat pick.
    const auto fixed = [](float v) { return fromQ16(int64_t(std::floor(double(v) * kQ16One))); };
    const Vec3 point = planet() ? simPoint(g) : Vec3{fixed(g.x), Real{}, fixed(g.z)};
    const Vec3 centre = GameCore::snapToFootprint(type, point, mod().surface(*sim_));
    return {centre, true, mod().canPlace(*sim_, human_, uint16_t(placeType_), centre)};
}

// ------------------------------------------------------------------ input

void GameClient::event(const Event& incoming) {
    const bool cancelCard = inputShortcuts_.cancelCard(incoming.type);
    if (incoming.type == EventType::FocusLost) {
        panning_ = sendDrag_ = false;
        touches_.clear();
    }
    const bool videoCaptured = cutscene_.onEvent(incoming);
    if (mode_ == Mode::ScriptCmd && (cancelCard || videoCaptured || mapLoading_ || howtoOpen_ || ui_.textInputFocused()))
        mode_ = Mode::Normal;
    if (videoCaptured || mapLoading_) debuggerInput_.route(incoming, false);
    if (videoCaptured) return;   // a full-screen video takes all input (Video.Skip)
    // UI/platform routing sees the physical device; only world-level gameplay
    // receives the logical button assigned to semantic Select/Command Actions.
    Event mapped=incoming;
    const Event& e=mapped;
    if (mapLoading_) { if (e.type == EventType::KeyDown && e.key == Key::Escape) toMenu(); return; }
    if (!padInjecting_ && (e.type == EventType::MouseMove || e.type == EventType::MouseDown || e.type == EventType::TouchBegin))
        gamepad_.mouseUsed(e.x, e.y);   // a real pointer hides the pad cursor (ClientGamepad.cpp)
    const bool encounterPointer = campaignCamera_ && screen_ == Screen::Playing && !howtoOpen_ &&
        (e.type == EventType::MouseMove || e.type == EventType::MouseDown || e.type == EventType::MouseUp ||
         e.type == EventType::MouseWheel) && platform::pointerLocked();
    if (encounterPointer && e.type == EventType::MouseWheel) return;
    for (const std::string& a : readerInput_.onEvent(e)) {   // screen reader shortcuts work on every screen
        if (a == "Accessibility.ToggleReader") setScreenReader(!ui_.screenReader().enabled(), true);
        else if (a == "Accessibility.ReadScreen") ui_.screenReader().readScreen(ui_.context());
        else ui_.screenReader().readAgain();
    }
    bool uiWants = !encounterPointer && ui_.handleEvent(e);
    if (e.type == EventType::FocusLost) {
        telemetry_.flush();   // the OS may kill a backgrounded app: send / store what was measured
        std::fill_n(keys_,int(platform::Key::Count),false);
        mouseX_ = mouseY_ = -1;
        edgePointer_.reset();
    }
    if(screen_!=Screen::Playing || e.type==EventType::FocusLost){entityActions_->cancel();entityPointer_=false;mapTapPending_=false;}
    const auto debug = debuggerInput_.route(e, !uiWants && !howtoOpen_ && !ui_.textInputFocused());
    if (debug.toggle) ui_.toggleDebugger();
    if (debug.consumed) return;
    // a press that started on the UI keeps the pointer until release (dragging out of a panel
    // must not start a selection box); a press that started in the world ignores the UI
    if (e.type == EventType::MouseDown || e.type == EventType::TouchBegin) uiOwnsPointer_ = uiWants;
    if (e.type == EventType::MouseMove || e.type == EventType::TouchMove) uiWants = uiWants && !boxing_ && !sendDrag_ && !panning_;
    if (e.type == EventType::MouseUp || e.type == EventType::TouchEnd || e.type == EventType::TouchCancel) uiWants = uiOwnsPointer_;
    inputShortcuts_.setDirectControlEnabled(screen_==Screen::Playing && directControlActive());
    inputShortcuts_.setPlanetEnabled(screen_==Screen::Playing && planet());
    inputShortcuts_.setPossessionEnabled(screen_==Screen::Playing && possessedUnit().valid());
    const bool gameplayAllowed = screen_ == Screen::Playing && !uiWants && !howtoOpen_ && sim_;
    if (gameplayAllowed && e.type == EventType::KeyDown && !ui_.textInputFocused()) bindCommandCards();
    const auto inputActions=inputShortcuts_.onEvent(e,gameplayAllowed);
    // camera orbit (InputFlow CameraOrbit while CameraOrbitHold) for the ECS view camera's rig: mouse deltas live until
    // the next InputFlow update, which onEvent runs per event, so they are taken here and not in the camera update
    if (e.type == EventType::MouseMove && screen_ == Screen::Playing && directControlActive())
    {
        const auto* orbit = inputShortcuts_.system().state("CameraOrbit");
        const auto* tilt = inputShortcuts_.system().state("CameraTilt");
        viewCameraLook(orbit && orbit->active ? orbit->value.x : 0.f, tilt && tilt->active ? tilt->value.x : 0.f);
    }
    voice_.onEvent(e, !ui_.textInputFocused());   // Voice.* actions work in menus too, never while typing
    clip_.onEvent(e, !ui_.textInputFocused());    // Clip.Record works in menus too
    if (platform::isTouchDevice() && (e.type == EventType::FocusLost || e.type == EventType::FocusGained))
        voice_.setPaused(e.type == EventType::FocusLost);   // mobile app in the background: microphone and voices off
    if(!uiWants && screen_==Screen::Playing && !directControlActive() &&
       !regionSwipe_->enabled && !planet() && !possessedUnit().valid() &&
       (e.type==EventType::MouseDown||e.type==EventType::MouseUp)) {
        mapped.button=inputShortcuts_.logicalMouseButton(incoming.button);
        if(mapped.button<0)return; // unassigned physical button cannot select/order
    }
    if (!uiWants) overlay_.handleEvent(e);
    mapDragEvent(e, uiWants);   // rules "mapClick": drag from a map-drag HUD element onto the map (ClientScriptCmd.cpp)
    if (e.type == EventType::KeyDown || e.type == EventType::KeyUp) {
        const int code=int(e.key);
        if (code>=0 && code<int(platform::Key::Count)) {
            const bool allowed=screen_==Screen::Playing && !uiWants &&
                               !ui_.textInputFocused() && !howtoOpen_;
            // Read-only overlay history. Do not resolve gameplay from keys_.
            keys_[code]=e.type==EventType::KeyDown && allowed;
        }
    }
    if (campaignCamera_ && screen_ == Screen::Playing && e.type == EventType::MouseMove && !howtoOpen_) {
        const auto* look = inputShortcuts_.system().state("PossessedLook");
        if (look && look->active) encounterLook_.motion(look->value.x, look->value.y);
        mouseX_ = e.x;
        mouseY_ = e.y;
        return;
    }
    if (e.type == EventType::MouseMove || e.type == EventType::MouseDown) { mouseX_ = e.x; mouseY_ = e.y; }
    // A view script with ui.on("back", fn) owns Esc / Android Back (which arrives as Escape) during a match: the engine's
    // pause / resume / tool cancel are skipped; a true return cancels the pointer interaction in progress (docs/scripting.md)
    if (e.type == EventType::KeyDown && e.key == Key::Escape && !e.repeat && sim_ && !howtoOpen_ &&
        (screen_ == Screen::Playing || screen_ == Screen::Paused) && viewScripts_.hasUiHandler("back")) {
        Json args = Json::object();
        args.set("screen", Json::string(screen_ == Screen::Paused ? "paused" : "playing"));
        args.set("platform", Json::string(platform::name()));
        if (viewScripts_.uiEvent(*sim_, "back", args)) {
            mapDrag_ = false; skillDragging_ = false; skillTouch_ = -1; rectDrag_ = false; uiOwnsPointer_ = false;
            if (mode_ != Mode::Normal) mode_ = Mode::Normal;
        }
        return;
    }
    if (e.type == EventType::KeyDown && !e.repeat && e.key != Key::Unknown && sim_ &&
        (screen_ == Screen::Playing || screen_ == Screen::Paused) && !uiWants && !ui_.textInputFocused() && !howtoOpen_ &&
        viewScripts_.hasUiHandler("keydown")) {
        // also while paused (a script panel that pauses the match closes on its own key), like "back"
        Json args = Json::object();
        args.set("screen", Json::string(screen_ == Screen::Paused ? "paused" : "playing"));
        args.set("key", Json::string(ClientGamepad::keyName(e.key)));
        args.set("shift", Json::fromBool(e.mods & platform::kModShift));
        args.set("ctrl", Json::fromBool(e.mods & platform::kModCtrl));
        args.set("alt", Json::fromBool(e.mods & platform::kModAlt));
        args.set("super", Json::fromBool(e.mods & platform::kModSuper));
        if (viewScripts_.uiEvent(*sim_, "keydown", args)) {
            keys_[int(e.key)] = false;
            inputShortcuts_.suppressKey(e.key);
            return;
        }
    }
    // Script HUD drags own their pointer from button press through release on the world.
    if(skillDragging_) {
        const bool begin=e.type==EventType::MouseDown||e.type==EventType::TouchBegin;
        if(begin){
            if(e.type==EventType::TouchBegin&&skillTouch_!=-1&&skillTouch_!=e.touchId){skillDragging_=false;mode_=Mode::Normal;return;}
            skillStartX_=e.x;skillStartY_=e.y;skillTouch_=e.type==EventType::TouchBegin?e.touchId:-1;
        }
        if(e.type==EventType::FocusLost||e.type==EventType::TouchCancel||
           (e.type==EventType::KeyDown&&e.key==Key::Escape)||
           (e.type==EventType::MouseDown&&e.button==1)) {
            skillDragging_=false;skillTouch_=-1;mode_=Mode::Normal;return;
        }
        if(begin||e.type==EventType::MouseMove||e.type==EventType::TouchMove||e.type==EventType::MouseUp||e.type==EventType::TouchEnd){
            if((e.type==EventType::TouchMove||e.type==EventType::TouchEnd)&&e.touchId!=skillTouch_)return;
            mouseX_=e.x;mouseY_=e.y;
            auto move=e;move.type=EventType::MouseMove;
            ui_.handleEvent(move);skillOverWorld_=!ui_.pointerOverUi();
            if(e.type==EventType::MouseUp||e.type==EventType::TouchEnd){
                if(screen_==Screen::Playing&&skillOverWorld_&&std::hypot(e.x-skillStartX_,e.y-skillStartY_)>=6){
                    auto click=e;click.type=EventType::MouseDown;click.button=0;toolMouseDown(click);
                }
                skillDragging_=false;skillTouch_=-1;mode_=Mode::Normal;uiOwnsPointer_=false;
            }
            return;
        }
    }
    // mobile apps go quiet in the background; desktop keeps playing when the window loses focus
    if (e.type == EventType::FocusLost && platform::isTouchDevice()) audio_.setPaused(true);
    if (e.type == EventType::FocusGained) audio_.setPaused(false);
    // hosted battles on phones: away in the background (nobody waits for our input), back with a reconnect if long
    if (battle_ && net_ && e.type == EventType::FocusLost && platform::isTouchDevice()) net_->suspend(net::nowMs());
    if (battle_ && net_ && e.type == EventType::FocusGained && net_->suspended()) net_->resume(net::nowMs());
    if (e.type == EventType::Resized) luaEmit("resize", Json());   // UI scripts: safe area, layout
    if (howtoOpen_ && e.type == EventType::KeyDown && e.key == Key::Escape) { howtoOpen_ = false; return; }
    // the game's own screens (ui/lib/meta.lua): Esc / Android back goes through ui.back()
    if (screen_ == Screen::Menu && !engineMenu_ && e.type == EventType::KeyDown && e.key == Key::Escape && !e.repeat) { luaEmit("back", Json()); return; }
    if (screen_ == Screen::Paused && e.type == EventType::KeyDown && e.key == Key::Escape && !uiWants) { setScreen(Screen::Playing); return; }
    if (screen_ != Screen::Playing || !sim_) return;
    if (!planet() && !uiWants && e.type == EventType::MouseDown && e.button == 0 && (e.mods & platform::kModAlt)) {
        float3 point;
        if (groundAt(e.x, e.y, point)) pingMap(point);
        return;
    }
    if (planet() && planetCameraEvent(e, uiWants, inputActions)) return;   // orbit camera (ClientPlanet.cpp)
    if (regionEvent(e, uiWants)) return;
    if (directControlEvent(e, uiWants, inputActions)) return;   // directly controlled heroes: sticks, buttons, WASD + mouse aim (ClientDirectControl.cpp)
    World& w = sim_->world();
    switch (e.type) {
    case EventType::MouseDown:
        if (uiWants) return;
        downX_ = e.x; downY_ = e.y;
        if (toolMouseDown(e)) return;   // skills, rect tools, hand, possession (ClientActions.cpp)
        if (e.button == 0) {
            if (mode_ == Mode::Place) {
                const auto preview = buildPreview(e.x, e.y);
                const bool ok = preview.allowed;
                const Vec3 c = preview.centre;
                if (!ok) sound_.play(Cue::Error);
                if (ok && placeProducer_.valid()) {
                    Command cmd; cmd.type = kCmdPlace; cmd.units = {placeProducer_}; cmd.point = c;
                    issue(cmd);
                    placeProducer_ = kNullEntity;
                    mode_ = Mode::Normal;
                    return;
                }
                if (ok) {
                    Command cmd; cmd.type = kCmdBuild; cmd.param = placeType_; cmd.flags = (e.mods & platform::kModShift) ? kCmdQueue : 0;
                    for (Entity s : selection_)
                        if (auto* u = w.tryGet<Unit>(s); u && std::find(rules_.types[u->type].builds.begin(), rules_.types[u->type].builds.end(), uint16_t(placeType_)) != rules_.types[u->type].builds.end()) { cmd.units = {s}; break; }
                    cmd.point = c;
                    if (!cmd.units.empty()) issue(cmd);
                }
                if (!(e.mods & platform::kModShift)) mode_ = Mode::Normal;
                return;
            }
            if (mode_ == Mode::ScriptCmd && !inputShortcuts_.confirmCard(inputActions, e.type)) return;
            if (scriptCommandClick(e)) return;   // ClientScriptCmd.cpp
            if (mode_ == Mode::Ability || mode_ == Mode::Claim) {
                float3 g;
                if (groundAt(e.x, e.y, g)) {
                    Command c;
                    c.type = mode_ == Mode::Claim ? kCmdClaim : kCmdAbility;
                    c.point = {Real::fromRatio(int64_t(g.x * 256), 256), Real{}, Real::fromRatio(int64_t(g.z * 256), 256)};
                    if (planet()) c.point = simPoint(g);
                    if (mode_ == Mode::Ability) {
                        c.param = abilityIndex_;
                        c.target = pick(e.x, e.y);
                        for (Entity s2 : selection_) {
                            auto& st = rules_.types[w.get<Unit>(s2).type];
                            if (size_t(abilityIndex_) < st.abilities.size()) c.units.push_back(s2);
                        }
                    }
                    issue(c);
                }
                mode_ = Mode::Normal;
                return;
            }
            if (mode_ == Mode::Move || mode_ == Mode::AttackMove || mode_ == Mode::Patrol || mode_ == Mode::Rally) {
                command(mode_ == Mode::Move ? kCmdMove : mode_ == Mode::AttackMove ? kCmdAttack : mode_ == Mode::Patrol ? kCmdPatrol : kCmdRally, e.x, e.y, e.mods & platform::kModShift);
                mode_ = Mode::Normal;
                return;
            }
            if (mode_ == Mode::Repair || mode_ == Mode::Reclaim) {   // field operations: click the unit / wreck
                command(mode_ == Mode::Repair ? kCmdRepair : kCmdReclaim, e.x, e.y, e.mods & platform::kModShift);
                mode_ = Mode::Normal;
                return;
            }
            Entity t = pick(e.x, e.y);
            if (t.valid() && w.has<Garrison>(t) && w.get<Owner>(t).player == human_) {
                sendDrag_ = true; // Mushroom-Wars gesture: drag from own building to a target
                if (std::find(selection_.begin(), selection_.end(), t) == selection_.end()) {
                    if (!(e.mods & platform::kModShift)) selection_.clear();
                    selection_.push_back(t);
                }
                acknowledgeSelectionClick(t);
                return;
            }
            if (t.valid() && selectionHasGarrison() && w.has<Garrison>(t)) { command(kCmdSmart, e.x, e.y, false); return; }
            boxing_ = true;
        } else if (e.button == 1) {
            if (mode_ != Mode::Normal) { mode_ = Mode::Normal; rectDrag_ = false; return; }
            command(kCmdSmart, e.x, e.y, e.mods & platform::kModShift);
        } else if (const auto* drag=inputShortcuts_.system().state("CameraDragHold")) {
            panning_ = drag->active;
        }
        break;
    case EventType::MouseMove:
        hover_ = uiWants ? kNullEntity : pick(e.x, e.y);
        if (mapTapPending_ && std::hypot(e.x - mapTapX_, e.y - mapTapY_) > 10) {   // the press became a drag: pan from here
            mapTapPending_ = false; panning_ = true; downX_ = e.x; downY_ = e.y;
        }
        if (panning_) {
            float3 a, b;
            if (groundAt(downX_, downY_, a) && groundAt(e.x, e.y, b)) cam_.target += a - b;
            downX_ = e.x; downY_ = e.y;
        }
        if (sendDrag_) {
            Entity t = pick(e.x, e.y);
            if (t.valid() && w.has<Garrison>(t) && w.get<Owner>(t).player == human_ &&
                std::find(selection_.begin(), selection_.end(), t) == selection_.end()) selection_.push_back(t); // swipe-select
        }
        break;
    case EventType::MouseUp:
        if (mapTapPending_) {
            mapTapPending_ = false;
            if (e.button == 0) { mapClickTap(e.x, e.y); panning_ = false; break; }
        }
        if (toolMouseUp(e)) { panning_ = false; break; }
        if (e.button == 0) {
            if (sendDrag_) {
                Entity t = pick(e.x, e.y);
                bool moved = std::hypot(e.x - downX_, e.y - downY_) > 10;
                if (moved && t.valid() && w.has<Garrison>(t)) command(kCmdSmart, e.x, e.y, false);
                sendDrag_ = false;
            } else if (boxing_) {
                boxing_ = false;
                bool add = e.mods & platform::kModShift;
                if (std::hypot(e.x - downX_, e.y - downY_) > 6) selectBox(downX_, downY_, e.x, e.y, add);
                else {
                    Entity t = pick(e.x, e.y);
                    if (t.valid() && time_ - lastClickTime_ < 0.3 && w.get<Owner>(t).player == human_) selectSameType(t);
                    else if (t.valid()) {
                        if (!add) selection_.clear();
                        if (std::find(selection_.begin(), selection_.end(), t) == selection_.end()) selection_.push_back(t);
                    } else if (!add) selection_.clear();
                    acknowledgeSelectionClick(t);
                    lastClickTime_ = time_;
                }
            }
        }
        panning_ = false;
        break;
    case EventType::MouseWheel: {
        if (uiWants) return;
        // Mouse wheel drives semantic CameraZoom (potentially rebound/scaled per project).
        const auto* zoom=inputShortcuts_.system().state("CameraZoom");
        if(zoom && zoom->value.x!=0.0f)
            cam_.distance=std::clamp(cam_.distance*std::pow(0.88f,zoom->value.x),
                                     cam_.minDistance,cam_.maxDistance);
        break;
    }
    case EventType::TouchBegin:
        if (uiWants && touches_.empty()) return;
        touches_[e.touchId] = {e.x, e.y};
        if (touches_.size() == 1) {
            downX_ = mouseX_ = e.x; downY_ = mouseY_ = e.y; touchMoved_ = false;
            if (rectMode()) { rectDrag_ = true; rectX_ = e.x; rectY_ = e.y; sendDrag_ = false; break; }
            Entity t = pick(e.x, e.y);
            sendDrag_ = mode_ != Mode::ScriptCmd && t.valid() && w.has<Garrison>(t) && w.get<Owner>(t).player == human_;
            if (sendDrag_) {
                if (std::find(selection_.begin(), selection_.end(), t) == selection_.end()) selection_ = {t};
                acknowledgeSelectionClick(t);
            }
        } else if (touches_.size() == 2) {
            sendDrag_ = false;
            if (mode_ == Mode::ScriptCmd) touchMoved_ = true;
            auto it = touches_.begin(); auto a = it->second; auto b = (++it)->second;
            pinchDist_ = std::hypot(a.first - b.first, a.second - b.second);
            downX_ = (a.first + b.first) * 0.5f; downY_ = (a.second + b.second) * 0.5f;
        }
        break;
    case EventType::TouchMove: {
        if (!touches_.count(e.touchId)) return;
        touches_[e.touchId] = {e.x, e.y};
        if (touches_.size() == 1) {
            if (std::hypot(e.x - downX_, e.y - downY_) > 12) touchMoved_ = true;
            mouseX_ = e.x; mouseY_ = e.y;
            if (rectDrag_) break;   // painting a rect, not panning
            if (sendDrag_) {
                Entity t = pick(e.x, e.y);
                if (t.valid() && w.has<Garrison>(t) && w.get<Owner>(t).player == human_ &&
                    std::find(selection_.begin(), selection_.end(), t) == selection_.end()) selection_.push_back(t);
            } else if (touchMoved_) {
                float3 a,b;
                const auto* drag=inputShortcuts_.system().state("CameraTouchDrag");
                const float dx=drag?drag->value.x:0.0f;
                const float dy=drag?drag->value.y:0.0f;
                if(drag && groundAt(e.x-dx,e.y-dy,a)&&groundAt(e.x,e.y,b))
                    cam_.target+=a-b;
                downX_=e.x;downY_=e.y;
            }
        } else if (touches_.size() == 2) {
            auto it = touches_.begin(); auto a = it->second; auto b = (++it)->second;
            const float rawDistance=std::hypot(a.first-b.first,a.second-b.second);
            const auto* pinch=inputShortcuts_.system().state("CameraPinch");
            const float appliedDelta=pinch?pinch->value.x:0.0f;
            // Keep the previous reference distance, not the authored scaling,
            // so CameraPinch modifiers can tune sensitivity without jumps.
            if(pinchDist_>1 && rawDistance>1)
                cam_.distance=std::clamp(cam_.distance*pinchDist_/
                        std::max(1.0f,pinchDist_+appliedDelta),
                        cam_.minDistance,cam_.maxDistance);
            pinchDist_=rawDistance;
            const float cx=(a.first+b.first)*0.5f,cy=(a.second+b.second)*0.5f;
            const auto* pan=inputShortcuts_.system().state("CameraTouchPan");
            const float px=pan?pan->value.x:0.0f;
            const float py=pan?pan->value.y:0.0f;
            float3 p0,p1;
            if(pan && groundAt(cx-px,cy-py,p0)&&groundAt(cx,cy,p1))
                cam_.target+=p0-p1;
            downX_=cx;downY_=cy;
            touchMoved_=true;
        }
        break;
    }
    case EventType::TouchEnd: case EventType::TouchCancel: {
        if (!touches_.count(e.touchId)) return;
        bool single = touches_.size() == 1 && e.type == EventType::TouchEnd;
        touches_.erase(e.touchId);
        // a pinch ends with one finger left: it pans from where it is (not from the pinch midpoint)
        if (touches_.size() == 1) { downX_ = touches_.begin()->second.first; downY_ = touches_.begin()->second.second; }
        if (rectDrag_) {
            Event up = e; up.type = EventType::MouseUp; up.button = 0;
            if (single) toolMouseUp(up); else rectDrag_ = false;
            break;
        }
        if (single) {
            if (sendDrag_) {
                if (touchMoved_) command(kCmdSmart, e.x, e.y, false);
            } else if (!touchMoved_ && !uiWants) {
                Entity t = pick(e.x, e.y);
                if (mapClickTap(e.x, e.y)) {   // rules "mapClick": a tap is the game's tap command, as a mouse click
                } else if (mode_ == Mode::ScriptCmd) {
                    if (inputShortcuts_.confirmCard(inputActions, e.type)) scriptCommandClick(e);
                } else if (mode_ == Mode::Move || mode_ == Mode::Place || mode_ == Mode::Ability || mode_ == Mode::Claim || mode_ == Mode::Skill || mode_ == Mode::Drop) {
                    Event fake = e; fake.type = EventType::MouseDown; fake.button = 0; fake.mods = 0;
                    event(fake);
                } else if (t.valid() && w.get<Owner>(t).player == human_ && !selectionHasGarrison()) {
                    if (time_ - lastClickTime_ < 0.3) selectSameType(t); else selection_ = {t};
                    acknowledgeSelectionClick(t);
                    lastClickTime_ = time_;
                } else if (!selection_.empty()) {
                    command(mode_ == Mode::AttackMove ? kCmdAttack : kCmdSmart, e.x, e.y, false);
                    mode_ = Mode::Normal;
                } else if (t.valid() && w.get<Owner>(t).player == human_) {
                    selection_ = {t};
                    acknowledgeSelectionClick(t);
                }
            }
        }
        sendDrag_ = false;
        break;
    }
    case EventType::KeyDown: {
        if (uiWants) return;
        const bool ctrl = e.mods & (platform::kModCtrl | platform::kModSuper);
        if (e.key == Key::Escape && possessedUnit().valid() && mode_ == Mode::Normal) { Command c; c.type = kCmdPossess; issue(c); break; }
        if (e.key == Key::Escape && mode_ == Mode::Normal && !cardPage_.empty()) {
            const auto slash = cardPage_.rfind('/');
            cardPage_ = slash == std::string::npos ? "" : cardPage_.substr(0,slash);
            break;
        }
        if (e.key == Key::Escape) { if (mode_ != Mode::Normal) { mode_ = Mode::Normal; rectDrag_ = false; } else setScreen(Screen::Paused); }
        if (possessedUnit().valid()) break;   // WASD steers the possessed creature
        if (!ctrl && inputShortcuts_.focused() && !ui_.textInputFocused() && !howtoOpen_) {
            if (scriptCommandKey(inputActions, e.repeat)) {
                inputShortcuts_.suppressKey(e.key);
                break; // authored script shortcuts still take precedence
            }
            if (selection_ == cardKeySelection_) {
                for (const auto& [key, id] : cardKeys_) {
                    if (size_t(id) >= actions_.size() ||
                        !ClientInputRouting::fired(inputActions, ClientInputRouting::cardSlot(key))) continue;
                    inputShortcuts_.suppressKey(e.key);
                    if (!e.repeat && actions_[size_t(id)]) actions_[size_t(id)]();
                    return;
                }
            }
        }
        if (e.key >= Key::Num1 && e.key <= Key::Num9) {
            int gi = int(e.key) - int(Key::Num0);
            if (ctrl) groups_[size_t(gi)] = selection_;
            else if (selectionHasGarrison() && gi <= 4) sendPercent_ = gi * 25; // garrison games: 1-4 = 25..100%
            else if (!groups_[size_t(gi)].empty()) {
                selection_ = groups_[size_t(gi)];
                cleanSelection();
            }
        }
        applyRtsActions(inputActions,!ctrl);
        break;
    }
    default: break;
    }
}

// Semantic RTS Actions can fire on a physical event OR after a timed
// Hold/Pulse interval. Both paths must send the same validated Commands.
void GameClient::applyRtsActions(const std::vector<std::string>& actions,bool allowOrders) {
    if(actions.empty() || !sim_ || screen_!=Screen::Playing ||
       directControlActive() || possessedUnit().valid())return;
    const auto fired=[&](const char* name){
        return std::find(actions.begin(),actions.end(),name)!=actions.end();
    };
    if(allowOrders && !selection_.empty()) {
        if(fired("Move"))mode_=Mode::Move;
        if(fired("AttackMove"))mode_=Mode::AttackMove;
        if(fired("Patrol"))mode_=Mode::Patrol;
        if(game::fieldOpsRules(sim_->world()) && selectionBuilds()) {
            if(fired("Repair"))mode_=Mode::Repair;
            if(fired("Reclaim"))mode_=Mode::Reclaim;
        }
        if(fired("Stop")){Command c;c.type=kCmdStop;c.units=selection_;issue(c);}
        if(fired("Hold")){Command c;c.type=kCmdHold;c.units=selection_;issue(c);}
    }
    if(fired("FocusCamera"))fitCamera();
}

void GameClient::attachNoticeEvents(bool confirmedOnly) {
    notices_.clear();
    activeNoticeIndices_.clear();
    messageLogOpen_ = false;
    cardPage_.clear();
    cameraShake_.clear();
    shakeBindings_.clear();
    std::unordered_set<uint16_t> events;
    for (const auto& binding : manifest_["camera"]["shakes"].items()) {
        const int kind = game::script::simEventType(binding.getStr("event"));
        if (kind < 0) continue;
        events.insert(uint16_t(kind));
        shakeBindings_[uint16_t(kind)].push_back(binding);
    }
    noticeEvents_ = collectNoticeEvents(*sim_, confirmedOnly, std::move(events));
}

void GameClient::notice(const std::string& text, double duration, std::string style) {
    if (style.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != std::string::npos)
        style.clear();
    notices_.push_back({text, std::move(style), time_ + (std::isfinite(duration) ? std::max(0.0, duration) : 2.5)});
    if (notices_.back().until > time_) activeNoticeIndices_.push_back(notices_.size() - 1);
}

void GameClient::noticeMissingResource(int64_t resource) {
    if (resource >= 0 && size_t(resource) < rules_.resources.size())
        notice(tr("notice.not_enough", Args().str("resource", rules_.resources[size_t(resource)].name)));
}

void GameClient::processEvents() {
    if (!noticeEvents_ || !sim_) return;
    // Input can be confirmed before the corresponding tick is simulated.
    const uint32_t confirmed = netMatch_ && net_ && net_->session()
        ? std::min(sim_->tick(), net_->session()->confirmedNext()) : 0;
    for (const auto& ev : noticeEvents_->drain(confirmed)) {
        hapticSimEvent(ev);
        const auto shakes = shakeBindings_.find(ev.type);
        if (shakes != shakeBindings_.end() && (spectator_ || ev.player == human_ || mod().isVisible(*sim_, human_, ev.pos))) {
            const Unit* source = sim_->world().alive(ev.a) ? sim_->world().tryGet<Unit>(ev.a) : nullptr;
            const int64_t type = ev.type == kEvDied ? ev.value : source ? source->type : -1;
            for (const auto& binding : shakes->second) {
                if (binding.has("type") && (type < 0 || size_t(type) >= rules_.types.size() ||
                    rules_.types[size_t(type)].id != binding.getStr("type"))) continue;
                if (binding.has("ability") && (ev.type != kEvAbility || !source || source->type >= rules_.types.size() ||
                    ev.value < 0 || size_t(ev.value) >= rules_.types[source->type].abilities.size() ||
                    rules_.types[source->type].abilities[size_t(ev.value)].id != binding.getStr("ability"))) continue;
                cameraShake_.start(binding, float(ev.pos.x.toDouble()), float(ev.pos.z.toDouble()));
            }
        }
        if (ev.type == kEvChat && ev.message) {
            const auto* sender = sim_->player(ev.player);
            if (sender) notice(sender->name + ": " + ev.message->text, 2.5, "chat");
            continue;
        }
        if (ev.type == kEvMessage) {
            if (ev.player != 0 && (ev.player != human_ || spectator_)) continue;
            if (ev.message) notice(ev.message->text, ev.message->duration, ev.message->style);
            else {
                const auto& texts = game::triggerState(sim_->world()).messages;
                if (ev.value >= 0 && size_t(ev.value) < texts.size()) notice(texts[size_t(ev.value)]);
            }
            continue;
        }
        if (ev.player != human_ || spectator_) continue;
        if (ev.type == kEvNotEnough) {
            if (ev.value == 255) notice(tr("notice.need_supply"));
            else if (ev.value == 254) notice(tr("notice.no_room"));
            else noticeMissingResource(ev.value);
        } else if (ev.type == kEvBuildDone) notice(tr("notice.built", Args().str("name", rules_.types[size_t(ev.value)].name)));
        else if (ev.type == kEvReadyToPlace) notice(tr("notice.ready_to_place", Args().str("name", rules_.types[size_t(ev.value)].name)));
        else if (ev.type == kEvResearched) notice(tr("notice.researched", Args().str("name", rules_.techs[size_t(ev.value)].name)));
        else if (ev.type == kEvLevelUp) notice(tr("notice.hero_level", Args().num("level", ev.value)));
        else if (ev.type == kEvLowPower) notice(tr("notice.low_power"));
        else if (ev.type == kEvUpgraded) notice(tr("notice.upgraded", Args().str("name", rules_.types[size_t(ev.value)].name)));
        else if (ev.type == kEvRegionClaimed) notice(tr("notice.region_claimed"));
        else if (ev.type == kEvPlayerDefeated) notice(tr("notice.defeated"));
    }
}

} // namespace aiverse::client
