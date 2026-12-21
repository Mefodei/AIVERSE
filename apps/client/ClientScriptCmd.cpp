// Script commands (rules "commands", docs/scripting.md § Script commands) in the client: a command card
// section for the selection, hotkeys, target picking for the first point / unit argument, and the
// commands view scripts send with view.send. Everything goes out as kCmdScript through issue(); the
// simulation validates it again (ScriptCommands.cpp).
#include <algorithm>
#include <cstdio>

#include "GameClient.h"
#include "ScriptCommandInput.h"
#include "engine/i18n/SourceStrings.h"

namespace aiverse::client {

using platform::Event;

namespace {

void pushSection(UiState& s, const UiSection& sec) {   // same layout as ClientUi.cpp
    UiAction h;
    h.header = true; h.label = sec.title; h.kind = sec.kind; h.id = -1;
    s.card.push_back(h);
    for (UiAction a : sec.actions) { a.kind = sec.kind; s.card.push_back(std::move(a)); }
}

std::string commandLabel(const game::ScriptCommandDef& def, const i18n::Localization& loc) {
    if (def.label.size() > 1 && def.label.front() == '@') return loc.text(def.label);
    return loc.trOr(game::scriptCommandLabelKey(def.id), def.label);
}

} // namespace

const std::vector<game::ScriptCommandDef>* GameClient::scriptCommands() {
    if (!sim_) return nullptr;
    const auto& defs = game::scriptCommands(sim_->world());
    return defs.empty() ? nullptr : &defs;
}

// Shown when the command needs no units, or one of the own selected units is of its "targets".
bool GameClient::scriptCommandFits(const game::ScriptCommandDef& d) {
    return cards::Selection{sim_->world(), rules_, human_, selection_}.fits(d);
}

void GameClient::buildScriptCommands(UiState& s) {
    const auto* cs = scriptCommands();
    if (!cs || spectator_) return;
    UiSection sec{"", "grid", {}};
    for (size_t i = 0; i < cs->size(); ++i) {
        const auto& d = (*cs)[i];
        if (!scriptCommandFits(d)) continue;
        UiAction a;
        applyCardSlot(a, d.cardSlot);
        a.label = commandLabel(d, loc_); a.hotkey = d.hotkey;   // the card shows `tip` as a red "why not" line: only for the cooldown
        for (auto& [r, v] : d.cost) {
            char b[64];
            std::snprintf(b, sizeof b, "%s%lld %s", a.cost.empty() ? "" : "  ", (long long)v.toInt(), rules_.resources[r].name.c_str());
            a.cost += b;
        }
        const Real cd = game::scriptCommandCooldown(sim_->world(), sim_->tick(), sim_->tickRate(), human_, int(i));
        a.enabled = cd <= Real{};
        if (!a.enabled) { char b[32]; std::snprintf(b, sizeof b, "%.0f s", cd.toDouble() + 0.5); a.tip = b; }
        a.active = mode_ == Mode::ScriptCmd && scriptCmd_ == int(i);
        a.id = addAction([this, i] { startScriptCommand(int(i)); }, a.enabled);
        sec.actions.push_back(a);
    }
    if (!sec.actions.empty()) pushSection(s, sec);
}

// Card click / hotkey: commands with a point / unit argument wait for a click; others go out now.
void GameClient::startScriptCommand(int index) {
    const auto* cs = scriptCommands();
    if (!cs || index < 0 || size_t(index) >= cs->size()) return;
    const auto& def = (*cs)[size_t(index)];
    if (spectator_ || screen_ != Screen::Playing || !inputShortcuts_.focused() || howtoOpen_ ||
        ui_.textInputFocused() || !scriptCommandFits(def) ||
        game::scriptCommandCooldown(sim_->world(), sim_->tick(), sim_->tickRate(), human_, index) > Real{}) return;
    if (def.pick >= 0) {
        inputShortcuts_.bindCardTouch();
        mode_ = Mode::ScriptCmd;
        scriptCmd_ = index;
        scriptSelection_ = selection_;
        return;
    }
    issueScriptCommand(index, kNullEntity, Vec3{}, false);
}

void GameClient::issueScriptCommand(int index, Entity target, Vec3 point, bool havePoint) {
    if (!sim_ || spectator_ || !inputShortcuts_.focused() ||
        game::scriptCommandCooldown(sim_->world(), sim_->tick(), sim_->tickRate(), human_, index) > Real{}) return;
    const cards::Selection selected{sim_->world(), rules_, human_, selection_};
    if (auto cmd = selected.plan(index, target, point, havePoint)) issue(std::move(*cmd));
}

bool GameClient::scriptCommandClick(const Event& e) {
    if (mode_ == Mode::Normal) {   // rules "mapClick": the game's tap command takes plain map clicks
        // a click, not a press: the tap goes out on release unless the pointer moved (a left drag pans the
        // camera instead), as touch taps / drags and uGUI's pointer-click / drag do (main.cpp MouseMove / MouseUp)
        const auto* cs = scriptCommands();
        if (!cs || game::mapClickCommand(*cs) < 0 || spectator_) return false;
        mapTapPending_ = true; mapTapX_ = e.x; mapTapY_ = e.y;
        return true;
    }
    if (mode_ != Mode::ScriptCmd) return false;
    if (scriptSelection_ != selection_) { mode_ = Mode::Normal; return true; }
    float3 g;
    Vec3 p{};
    const bool have = groundAt(e.x, e.y, g);
    if (have) p = planet() ? simPoint(g) : Vec3{Real::fromRatio(int64_t(g.x * 256), 256), Real{}, Real::fromRatio(int64_t(g.z * 256), 256)};
    issueScriptCommand(scriptCmd_, pick(e.x, e.y), p, have);
    if (!(e.mods & platform::kModShift)) mode_ = Mode::Normal;
    return true;
}

// A press on a script HUD element carrying the attribute map-drag (OpenWar's ability discs: uGUI drag sources) that is
// released over the map sends the mapClick tap at the release point (+ the view's view.set_map_drag_offset): the element's
// press armed the game's aim (its own mousedown event), the drop is the tap that casts. Released over the UI: nothing (the
// HUD element handles it).
void GameClient::mapDragEvent(const Event& e, bool uiWants) {
    using platform::EventType;
    if ((e.type == EventType::MouseDown && e.button == 0) || e.type == EventType::TouchBegin) {
        if (mapDrag_ && e.type == EventType::TouchBegin) return;   // a second finger
        mapDrag_ = uiWants && screen_ == Screen::Playing && ui_.pointerHasAttribute("map-drag");
        mapDragOverUi_ = true; mapDragTouch_ = e.type == EventType::TouchBegin ? e.touchId : -1;
        mapDragX_ = e.x; mapDragY_ = e.y;
        if (mapDrag_) viewScripts_.setMapDragOffset(0, 0);   // the view sets its offset for this drag (view.targeting().touch)
        return;
    }
    if (!mapDrag_) return;
    const bool touch = e.type == EventType::TouchMove || e.type == EventType::TouchEnd || e.type == EventType::TouchCancel;
    if (touch && e.touchId != mapDragTouch_) return;
    if (e.type == EventType::MouseMove || e.type == EventType::TouchMove) {
        mapDragOverUi_ = ui_.pointerOverUi(); mapDragX_ = e.x; mapDragY_ = e.y;
        return;
    }
    if (e.type == EventType::FocusLost || e.type == EventType::TouchCancel || screen_ != Screen::Playing) { mapDrag_ = false; return; }
    if (e.type == EventType::MouseUp || e.type == EventType::TouchEnd) {
        mapDrag_ = false;
        // touch: UiLayer already left the hover state on release, so the last move decides
        const bool overUi = e.type == EventType::MouseUp ? ui_.pointerOverUi() : mapDragOverUi_;
        float dx = 0, dy = 0; viewScripts_.mapDragOffset(dx, dy);   // view.set_map_drag_offset: the tap at the aimed point
        if (!overUi) mapClickTap(e.x + dx, e.y + dy);
    }
}

bool GameClient::mapClickTap(float x, float y) {
    const auto* cs = scriptCommands();
    const int i = cs ? game::mapClickCommand(*cs) : -1;
    if (i < 0 || spectator_ || mode_ != Mode::Normal) return false;
    float3 g;
    if (!groundAt(x, y, g)) return true;
    const Vec3 p = planet() ? simPoint(g) : Vec3{Real::fromRatio(int64_t(g.x * 256), 256), Real{}, Real::fromRatio(int64_t(g.z * 256), 256)};
    issueScriptCommand(i, kNullEntity, p, true);
    return true;
}

void GameClient::bindCommandCards() {
    if (const auto* defs = scriptCommands()) cards::bindDefaults(inputShortcuts_, *defs);
    for (const auto& entry : cardKeys_) {
        const auto key = entry.first;
        inputShortcuts_.bindCardDefault(ClientInputRouting::cardSlot(key),
            {ei::Device::Keyboard, int(key)}, ei::Trigger::pressed());
    }
}

bool GameClient::scriptCommandKey(const std::vector<std::string>& actions, bool repeat) {
    if (spectator_ || actions.empty()) return false;
    const cards::Selection selected{sim_->world(), rules_, human_, selection_};
    const int index = selected.shortcut(actions, cardPage_);
    if (index < 0) return false;
    if (!repeat) startScriptCommand(index);
    return true;
}

std::string GameClient::scriptCommandHint() {
    const auto* cs = scriptCommands();
    if (mode_ != Mode::ScriptCmd || !cs || scriptCmd_ < 0 || size_t(scriptCmd_) >= cs->size()) return {};
    return commandLabel((*cs)[size_t(scriptCmd_)], loc_);
}

void GameClient::issueViewCommands() {
    for (auto& c : viewScripts_.takeCommands()) if (!spectator_) issue(std::move(c));
}

} // namespace aiverse::client
