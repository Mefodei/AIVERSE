// directly controlled heroes in the client (rules / game.json "directControl"): touch sticks and ability buttons, WASD / arrows +
// mouse aim (held left button) + Space / keys, the follow camera, and the commands they send (kCmdDirectControl on
// change, kCmdDirectControlAbility per press). The model is engine/view/game/DirectControls.h; the sim side DirectControl.h.
#include "engine/data/ProjectKeys.h"
#include "GameClient.h"
#include "engine/view/game/GameView.h"
#include <cmath>
#include <cstdlib>

namespace aiverse::client {

using platform::Event;
using platform::EventType;
using platform::Key;

bool GameClient::directControlActive() const {
    return sim_ && !spectator_ && directControl_.active() && !planet();
}

bool GameClient::directControlTouchUi() const {
    static const bool forced = [] { const char* v = std::getenv("AIVERSE_TOUCH_CONTROLS"); return v && *v == '1'; }();   // testing: desktop screenshots
    return forced || directControl_.touchUi(platform::isTouchDevice());
}

void GameClient::directControlConfigure() {
    tdHooked_ = nullptr;
    tdInput_ = {};
    tdAbilityKeysHeld_.clear();
    const DirectControlRules* td = sim_ ? directControlRules(sim_->world()) : nullptr;
    if (!td) { directControl_ = {}; tdPredict_.reset(); return; }
    directControl_.configure(manifest_, (*td), mod().rules(), mapCamera_);   // game.json directControl.camera + the map's "camera"
    {   // game.json directControl.prediction (render only)
        const Json& pj = project_keys::control(manifest_)["prediction"];
        DirectControlPredictionConfig pc;
        if (pj.isObject()) {
            pc.enabled = pj.getBool("enabled", true);
            pc.maxLead = float(pj["maxLead"].toDouble(pc.maxLead));
            pc.maxOffset = float(pj["maxOffset"].toDouble(pc.maxOffset));
            pc.easeHalfLifeMs = float(pj["easeHalfLifeMs"].toDouble(pc.easeHalfLifeMs));
            pc.correctionHalfLifeMs = float(pj["correctionHalfLifeMs"].toDouble(pc.correctionHalfLifeMs));
        } else if (!pj.isNull()) pc.enabled = pj.boolean(true);
        tdPredict_.configure(pc);
    }
    // Project-authored DirectControlAbilities contexts always take precedence.
    // Otherwise synthesize Actions from game.json's game-specific ability
    // keys. Abilities still belong to the top-down module, not input core.
    auto& inputSystem=inputShortcuts_.system();
    // Regenerate engine-created bindings every time the hero/map is
    // configured; a previous level may have a different set of abilities.
    // Authored contexts are never overwritten by this runtime synthesis.
    if(tdAutoAbilityContext_ || !inputSystem.context("Units.DirectControlAbilities")){
        namespace ei=lib::gameplay::enhanced;
        ei::MappingContext abilityBindings{"Units.DirectControlAbilities"};
        for(std::size_t i=0;i<directControl_.config().buttons.size();++i) {
            const auto& button=directControl_.config().buttons[i];
            const std::string name="TopDownAbility"+std::to_string(i);
            inputSystem.defineAction({name,ei::ValueType::Boolean});
            if(button.key>0 && button.key<int(Key::Count))
                abilityBindings.bind(name,{ei::Device::Keyboard,button.key},{},
                                     {ei::Trigger::pressed()},false);
        }
        std::uint64_t next=1;
        for(auto& mapping:abilityBindings.mappings)mapping.id=next++;
        if(inputSystem.registerContext(std::move(abilityBindings)))
            tdAutoAbilityContext_=true;
    }
    tdAbilityKeysHeld_.assign(directControl_.config().buttons.size(),false);
    if (!directControlActive()) return;
    Entity h = directControlHeroOf(*sim_, human_);
    auto& g = mod().state(*sim_).grid;
    if (h.valid()) {
        const Vec3 p = sim_->world().get<Transform>(h).pos;
        directControl_.snapCamera(cam_, {float(p.x.toDouble()), 0, float(p.z.toDouble())}, float(g.w), float(g.h));
    }
}

bool GameClient::directControlEvent(const Event& e, bool uiWants,
                              const std::vector<std::string>& actions) {
    if (!directControlActive()) return false;
    const float W = platform::windowWidth(), H = platform::windowHeight();
    const auto triggered=[&](const std::string& name){
        return std::find(actions.begin(),actions.end(),name)!=actions.end();
    };
    // game.json directControl.moduleActions: project InputFlow actions that send a native module command
    if (!uiWants && !ui_.textInputFocused())
        for (const auto& ma : directControl_.config().moduleActions)
            if (triggered(ma.action)) {
                Command c; c.type = ma.command; c.param = ma.param;
                issue(c);
            }
    if (!actions.empty() && !uiWants && !ui_.textInputFocused()) {
        for(std::size_t i=0;i<directControl_.config().buttons.size();++i) {
            const auto name="TopDownAbility"+std::to_string(i);
            if(triggered(name)) {
                directControl_.buttonDown(int(i));
                tdAbilityKeysHeld_[i]=true;
                return true;
            }
        }
        if (triggered("DirectControlInteract") && commerceAction(0)) return true;
        for (int n=1;n<=9;++n)
            if (triggered("DirectControlChoice"+std::to_string(n)) && commerceAction(n)) return true;
        if (game::arsenalRules(sim_->world())) {   // weapons (rules "arsenal"): Z / X cycle, 1..9 pick a slot
            int64_t pick = 0;
            if (triggered("TopDownWeaponNext"))pick=kWeaponNext;
            else if (triggered("TopDownWeaponPrev"))pick=kWeaponPrev;
            else for(int slot=1;slot<=9;++slot)
                if(triggered("TopDownWeapon"+std::to_string(slot))) {
                    pick=kWeaponSlot+slot-1;break;
                }
            if (pick != 0) { Command c; c.type = kCmdDirectControlWeapon; c.param = pick; issue(c); return true; }
        }
        if (triggered("TopDownEnter")) {
            if (game::drivingData(sim_->world()) && game::drivingData(sim_->world())->rules.enabled) { Command c; c.type = kCmdDirectControlEnter; issue(c); }
            return true;
        }
    }
    switch (e.type) {
    case EventType::FocusLost:   // held buttons cancel; the escape preview stops (Drone Fall: losing focus stops it)
        directControl_.cancelAll(); directControl_.escape().cancel();
        std::fill(tdAbilityKeysHeld_.begin(),tdAbilityKeysHeld_.end(),false);
        return false;
    case EventType::TouchBegin:
        if (uiWants) return false;
        directControl_.pointerDown(e.touchId, e.x, e.y, W, H, directControlTouchUi());
        return true;   // the world never sees touches: no selection boxes / camera pans under a hero
    case EventType::TouchMove: directControl_.pointerMove(e.touchId, e.x, e.y); return true;
    case EventType::TouchEnd: case EventType::TouchCancel: directControl_.pointerUp(e.touchId, e.x, e.y); return true;
    case EventType::MouseDown:
        if (uiWants) return false;
        if (directControlTouchUi() && directControl_.pointerDown(-100 - e.button, e.x, e.y, W, H, true)) return true;   // desktop clicks on drawn sticks
        return true;   // the rig uses the separate CameraOrbitHold action
    case EventType::MouseMove:
        directControl_.pointerMove(-100, e.x, e.y);
        return false;
    case EventType::MouseUp:
        if (directControl_.pointerUp(-100 - e.button, e.x, e.y)) return true;
        return true;
    case EventType::KeyDown:
        if (uiWants || e.repeat || ui_.textInputFocused()) return false;
        if (e.key == Key::Escape) return false;   // pause menu
        return true;   // WASD etc. steer the hero, not RTS hotkeys
    case EventType::KeyUp:
        for(std::size_t i=0;i<tdAbilityKeysHeld_.size();++i) {
            if(!tdAbilityKeysHeld_[i])continue;
            const auto* state=inputShortcuts_.system().state(
                "TopDownAbility"+std::to_string(i));
            if(!state || !state->active) {
                directControl_.buttonUp(int(i));
                tdAbilityKeysHeld_[i]=false;
            }
        }
        return !uiWants;
    default: return false;
    }
}

// Time-triggered ability mappings use exactly the same module button state as
// a physical keyboard press, without needing synthetic OS events.
void GameClient::directControlTimedActions(const std::vector<std::string>& actions) {
    if(!directControlActive() || ui_.textInputFocused())return;
    for(std::size_t i=0;i<tdAbilityKeysHeld_.size();++i) {
        const auto name="TopDownAbility"+std::to_string(i);
        if(std::find(actions.begin(),actions.end(),name)!=actions.end() &&
           !tdAbilityKeysHeld_[i]) {
            directControl_.buttonDown(int(i));
            tdAbilityKeysHeld_[i]=true;
        }
    }
}

void GameClient::directControlFrame(double dt) {
    if (!directControlActive()) return;
    for(std::size_t i=0;i<tdAbilityKeysHeld_.size();++i) {
        if(!tdAbilityKeysHeld_[i])continue;
        const auto* state=inputShortcuts_.system().state(
            "TopDownAbility"+std::to_string(i));
        if(!state || !state->active) {
            directControl_.buttonUp(int(i));
            tdAbilityKeysHeld_[i]=false;
        }
    }
    const DirectControlRules* td = directControlRules(sim_->world());
    World& w = sim_->world();
    const Entity hero = directControlHeroOf(*sim_, human_);
    DirectControlFrameInput in;
    tdClock_ += float(std::max(0.0, dt));
    in.time = tdClock_;
    // aim assist (game.json directControl "aimAssist"): the targets in reach, only for the sources it is on for
    const DirectControlAimAssistConfig& assist = directControl_.config().assist;
    tdTargets_.clear();
    if (hero.valid() && ((assist.touch && directControlTouchUi()) || assist.pad || assist.mouse)) {
        tdTargets_ = directControlAimCandidates(*sim_, mod(), human_, Real::fromRatio(int64_t(assist.range * 256), 256));
        const Vec3 hp = w.get<Transform>(hero).pos;
        for (auto& t : tdTargets_)
            in.targets.push_back({t.e.packed(), float((t.pos.x - hp.x).toDouble()), float((t.pos.z - hp.z).toDouble())});
    }
    if (!ui_.textInputFocused()) {
        inputShortcuts_.setDirectControlEnabled(true);
        const auto& input=inputShortcuts_.system();
        if(const auto* move=input.state("TopDownMove")) {
            in.up=move->value.y>0.01f;
            in.down=move->value.y< -0.01f;
            in.right=move->value.x>0.01f;
            in.left=move->value.x< -0.01f;
        }
        if(const auto* fire=input.state("TopDownFire"))in.fireKey=fire->active;
    }
    if (directControl_.actionHeld("TopDownFire")) in.fireKey = true;   // a touch "action" button held for fire / run
    float3 g;
    const auto* aim=inputShortcuts_.system().state("TopDownAim");
    const bool wantMouse=directControl_.config().mouseAim==DirectControlControlConfig::MouseAim::Always ||
                         (aim && aim->active);
    if (wantMouse && hero.valid() && !ui_.pointerOverUi() && groundAt(mouseX_, mouseY_, g)) {
        const Vec3 p = w.get<Transform>(hero).pos;
        const float dx = g.x - float(p.x.toDouble()), dz = g.z - float(p.z.toDouble());
        if (std::hypot(dx, dz) > 0.25f) { in.mouseAim = true; in.mouseDirX = dx; in.mouseDirZ = dz; }
    }
    direct_control::Input q = directControl_.compose(in, cam_.yaw);
    auto toFx = [](float v) { return Real::fromRatio(int64_t(std::lround(double(v) * 256.0)), 256); };
    DirectControlEscapePreview& esc = directControl_.escape();
    if (esc.active) {   // escape preview: the stick walks the ghost; the hero stands, nothing fires
        q = direct_control::Input{};
        float mx, mz;
        directControl_.worldMove(mx, mz);
        if (esc.update(float(dt), mx, mz, [&](float x, float z) { return directControlPassable(hero, x, z); })) {
            direct_control::Ability a; a.index = direct_control::kEscapeAbility; a.hasPoint = true;
            Command c; c.type = kCmdDirectControlAbility; c.param = direct_control::abilityParam(a);
            c.point = {toFx(esc.x), Real{}, toFx(esc.z)};
            issue(c);
        }
    }
    tdInput_ = q;
    if (directControl_.changed(q)) {
        Command c; c.type = kCmdDirectControl; c.param = direct_control::pack(q);
        issue(c);
        directControl_.sent(q);
    }
    for (const DirectControlButtonEvent& ev : directControl_.takeButtonEvents()) {
        const DirectControlButtonConfig& bc = directControl_.config().buttons[size_t(ev.button)];
        if (!bc.action.empty()) {   // an InputFlow action's touch button: the module commands bound to that action
            const bool press = ev.phase == direct_control::Phase::Tap || ev.phase == direct_control::Phase::Press;
            if (press && !esc.active)
                for (const auto& ma : directControl_.config().moduleActions)
                    if (ma.action == bc.action) { Command c; c.type = ma.command; c.param = ma.param; issue(c); }
            continue;
        }
        if (bc.weaponStep != 0) {   // weapon switch buttons (rules "arsenal")
            const bool press = ev.phase == direct_control::Phase::Tap || ev.phase == direct_control::Phase::Press;
            if (press && game::arsenalRules(sim_->world())) { Command c; c.type = kCmdDirectControlWeapon; c.param = bc.weaponStep > 0 ? kWeaponNext : kWeaponPrev; issue(c); }
            continue;
        }
        if (bc.abilityIndex < 0 || !hero.valid()) continue;
        if (bc.abilityIndex == direct_control::kEscapeAbility) {   // starts the preview; the destination goes out when it ends
            if (ev.phase != direct_control::Phase::Tap && ev.phase != direct_control::Phase::Press) continue;
            if (esc.active || directControlEscapeBudget(*sim_, mod(), human_) <= Real{} || sim_->tick() < directControlEscapeReadyAt(*sim_, human_)) continue;
            const Vec3 p = w.get<Transform>(hero).pos;
            esc.begin(float(p.x.toDouble()), float(p.z.toDouble()), float(mod().stat(*sim_, hero, Stat::Speed).toDouble()),
                      float(td->escape.duration.toDouble()));
            continue;
        }
        if (esc.active) continue;   // Drone Fall: combat actions wait for the escape
        direct_control::Ability a = DirectControls::abilityEvent(ev, bc.abilityIndex, cam_.yaw);
        Command c; c.type = kCmdDirectControlAbility;
        // aimed with the mouse (no drag): the cursor point; touch / keys without a drag: the sim aims along the stick
        if (!a.hasAngle && in.mouseAim && ev.phase != direct_control::Phase::Cancel && groundAt(mouseX_, mouseY_, g)) {
            a.hasPoint = true;
            c.point = {toFx(g.x), Real{}, toFx(g.z)};
        }
        c.param = direct_control::abilityParam(a);
        issue(c);
    }
}

bool GameClient::directControlPassable(Entity hero, float x, float z) {
    auto& g = mod().state(*sim_).grid;
    uint8_t layer = kLayerGround;
    if (hero.valid() && sim_->world().alive(hero)) {
        const UnitType& t = rules_.types[sim_->world().get<Unit>(hero).type];
        if ((t.layer & kLayerAir) && !g.airSolid) return x >= 0 && z >= 0 && x < float(g.w) && z < float(g.h);
        layer = t.pathLayer;
    }
    const int cx = g.cellX(Real::fromRatio(int64_t(x * 256), 256)), cy = g.cellY(Real::fromRatio(int64_t(z * 256), 256));
    return g.inside(cx, cy) && g.passable(cx, cy, layer);
}

bool GameClient::directControlPaused() const {
    if (!directControlActive() || netMatch_ || !directControl_.escape().active) return false;
    const DirectControlRules* td = directControlRules(sim_->world());
    return td && td->escape.pause;
}

DirectControlPrediction::Positions GameClient::directControlPositions() {
    DirectControlPrediction::Positions out;
    World& w = sim_->world();
    for (auto& p : sim_->players()) {
        if (Entity h = directControlHeroOf(*sim_, p.slot); h.valid()) {
            const Vec3 v = w.get<Transform>(h).pos;
            out[h.packed()] = {float(v.x.toDouble()), float(v.z.toDouble())};
        }
        for (Entity m : directControlSquadOf(*sim_, p.slot)) {
            const Vec3 v = w.get<Transform>(m).pos;
            out[m.packed()] = {float(v.x.toDouble()), float(v.z.toDouble())};
        }
    }
    return out;
}

// Render only: the local hero is drawn where its in-flight input takes it (DirectControlPrediction.h); every hero and
// squad member blends rollback corrections in instead of jumping.
void GameClient::directControlPresent(double dt, float alpha) {
    if (!directControlActive()) return;
    if (netMatch_ && net_ && net_->session() && tdHooked_ != net_->session()) {
        tdHooked_ = net_->session();
        tdHooked_->setRollbackHook([this](bool before) {
            if (!sim_ || !directControlActive()) return;
            if (before) tdPredict_.beforeRollback(directControlPositions());
            else tdPredict_.afterRollback(directControlPositions());
        });
    }
    World& w = sim_->world();
    const Entity hero = directControlHeroOf(*sim_, human_);
    float wx = 0, wz = 0, hx = 0, hz = 0;
    bool have = false;
    for (auto& o : scene_->objects) if (hero.valid() && o.entity == hero) { hx = o.pos.x; hz = o.pos.z; have = true; break; }
    if (have && tdInput_.moveMag > 0 && !mod().isStunned(*sim_, hero)) {
        const float speed = float(mod().stat(*sim_, hero, Stat::Speed).toDouble()) * float(tdInput_.moveMag) / 1000.0f;
        const Vec2 d = direct_control::directionXZ(tdInput_.moveAngle);
        wx = float(d.x.toDouble()) * speed; wz = float(d.y.toDouble()) * speed;
    }
    // input issued now executes inputDelay ticks later; the drawn state lags the newest tick by (1 - alpha) ticks
    const float lead = (float(sim_->config().inputDelayTicks) + 1.0f - alpha) / float(std::max<uint32_t>(1, sim_->tickRate()));
    tdPredict_.frame(float(dt), wx, wz, lead, have && !directControlPaused(), hx, hz, [&](float x, float z) { return directControlPassable(hero, x, z); });
    for (auto& o : scene_->objects) {
        if (!o.entity.valid() || !w.alive(o.entity)) continue;
        const bool local = o.entity == hero;
        const Unit* ou = w.tryGet<Unit>(o.entity);   // scene objects also hold projectiles / pickups
        if (!local && !(ou && (ou->flags & kUnitPossessed)) && !(ou && directControlIsFollower(*sim_, o.entity))) continue;
        float dx, dz;
        tdPredict_.offset(o.entity.packed(), local, dx, dz);
        o.pos.x += dx; o.pos.z += dz;
    }
    // escape preview: the ghost point (a move marker) and the camera follow it
    if (directControl_.escape().active) scene_->moveMarkers.push_back({directControl_.escape().x, 0, directControl_.escape().z});
}

void GameClient::directControlCamera(double dt) {
    if (!directControlActive()) return;
    const Entity hero = directControlHeroOf(*sim_, human_);
    float3 pos{};
    bool have = false;
    // at the wheel the hero is off the map (not in the scene): the camera follows his car
    Entity follow = hero;
    const Entity car = game::drivingData(sim_->world()) && game::drivingData(sim_->world())->rules.enabled && hero.valid() ? game::drivingVehicleOf(*sim_, hero) : kNullEntity;
    if (car.valid()) follow = car;
    for (auto& o : scene_->objects) if (o.entity == follow && follow.valid()) { pos = o.pos; have = true; break; }   // interpolated + predicted
    if (!have && follow.valid() && sim_->world().alive(follow)) {   // not drawn this frame: the simulation position
        const Vec3 p = sim_->world().get<Transform>(follow).pos;
        pos = {float(p.x.toDouble()), 0, float(p.z.toDouble())}; have = true;
    }
    if (directControl_.escape().active) { pos = {directControl_.escape().x, pos.y, directControl_.escape().z}; have = true; }   // escape preview
    auto& g = mod().state(*sim_).grid;
    // the stick is pedals + steering there, not a direction: only the velocity look-ahead applies
    directControl_.setStickLookAhead(!car.valid());
    directControl_.updateCamera(cam_, pos, have, float(dt), float(g.w), float(g.h));
}

void GameClient::directControlDraw() {
    if (!directControlActive()) return;
    const bool touchUi = directControlTouchUi();
    std::vector<float> ready;
    const Entity hero = directControlHeroOf(*sim_, human_);
    World& w = sim_->world();
    for (auto& b : directControl_.config().buttons) {
        float r = 1;
        if (b.weaponStep != 0 || !b.action.empty()) r = 1;
        else if (hero.valid() && b.abilityIndex >= 0) {
            const UnitType& t = rules_.types[w.get<Unit>(hero).type];
            auto* st = w.tryGet<AbilityState>(hero);
            if (st && size_t(b.abilityIndex) < t.abilities.size() && b.abilityIndex < 8) {
                const float cd = float(t.abilities[size_t(b.abilityIndex)].cooldown.toDouble()) * float(sim_->tickRate());
                const float left = float(int64_t(st->readyAt[b.abilityIndex]) - int64_t(sim_->tick()));
                if (cd > 0 && left > 0) r = 1 - std::min(1.0f, left / cd);
            }
            if (!mod().canCast(*sim_, hero, b.abilityIndex) && r >= 1) r = 0.999f;
        } else r = 0;
        ready.push_back(r);
    }
    std::vector<ViewDrawBatch> batches;
    if (touchUi) batches = directControl_.draw(platform::windowWidth(), platform::windowHeight(), ready);
    if (const uint64_t lock = directControl_.assistTarget()) {   // aim assist: a lock marker on the target
        for (auto& o : scene_->objects) {
            if (!o.entity.valid() || o.entity.packed() != lock) continue;
            float2 sp;
            if (cam_.worldToScreen({o.pos.x, 0.3f, o.pos.z}, platform::windowWidth(), platform::windowHeight(), sp))
                batches.push_back(DirectControls::drawLock(sp.x, sp.y, 20, tdClock_));
            break;
        }
    }
    view_->drawCanvas(batches);
}

} // namespace aiverse::client
