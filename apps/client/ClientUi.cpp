#include "engine/view/PortraitOptions.h"
// Client UI: the "game" data model behind engine/assets/ui/{menu,hud,lobby}.rml.
// Everything here reads the simulation and turns clicks into Commands; layout and looks are in
// the documents, so games restyle or rearrange the HUD with their own ui/ files.
#include <RmlUi/Core.h>

#include <algorithm>
#include <cmath>
#include <set>
#include <cstdio>

#include "GameClient.h"
#include "engine/platform/SystemSpeech.h"
#include "engine/ui/UiLua.h"
#include "engine/ui/UiScreenReader.h"
#include "engine/ui/UiLanguage.h"
#include "ClientMinimap.h"
#include "engine/render/Renderer3D.h"
#include "engine/view/ModelPreview.h"
#include "engine/view/game/GameView.h"
#include "engine/view/game/GamePortrait.h"
#include "engine/view/game/RegionSwipe.h"
#include "engine/view/game/EntityActionControls.h"
#include "RegionSettings.h"
#include "ResourceHud.h"
#include "engine/game/MatchChat.h"
#include "engine/game/Mech.h"
#include "engine/view/game/ScriptHud.h"
#include "engine/view/game/WorldCounters.h"
#include "engine/net/NetLocalize.h"
#include "engine/game/Localize.h"
#include "engine/atlas/AtlasFormat.h"
#include "engine/ui/UiColor.h"

namespace aiverse::client {

using i18n::Args;

namespace {

std::string clockText(int64_t seconds) {
    char b[32];
    std::snprintf(b, sizeof b, "%lld:%02lld", (long long)(seconds / 60), (long long)(seconds % 60));
    return b;
}

std::string fmt(const char* f, auto... args) {
    char b[256];
    std::snprintf(b, sizeof b, f, args...);
    return b;
}

void pushSection(UiState& s, const UiSection& sec) {
    UiAction h;
    h.header = true; h.label = sec.title; h.kind = sec.kind; h.id = -1;
    s.card.push_back(h);
    for (UiAction a : sec.actions) { a.kind = sec.kind; s.card.push_back(std::move(a)); }
}

std::string cssColor(float4 c) {
    return fmt("color: rgb(%d, %d, %d);", int(c.x * 255), int(c.y * 255), int(c.z * 255));
}

class MinimapListener final : public Rml::EventListener {
public:
    explicit MinimapListener(GameClient& c) : client_(c) {}
    void ProcessEvent(Rml::Event& ev) override {
        Rml::Element* el = ev.GetCurrentElement();
        const Rml::Vector2f o = el->GetAbsoluteOffset(Rml::BoxArea::Content);
        const Rml::Vector2f sz = el->GetBox().GetSize(Rml::BoxArea::Content);
        if (sz.x <= 0 || sz.y <= 0) return;
        const float x = ev.GetParameter("mouse_x", 0.0f), y = ev.GetParameter("mouse_y", 0.0f);
        client_.minimapPointer(std::clamp((x - o.x) / sz.x, 0.0f, 1.0f), std::clamp((y - o.y) / sz.y, 0.0f, 1.0f),
                               ev.GetParameter<int>("alt_key", 0) != 0, ev.GetId() == Rml::EventId::Mousedown);
    }

private:
    GameClient& client_;
};

} // namespace

void GameClient::initUi() {
    if (!ui_.init(*dev_, "fonts/ui.ttf")) { error_ = "ui: init failed"; return; }
    setupScreenReader();
    {   // game.json "ui": {"blend": "linear"}: translucent UI blends in linear light (before any image loads)
        std::string err;
        if (ui::parseUiBlend(manifest_, &err) == ui::UiBlend::Linear) ui_.setLinearBlending(true);
        if (!err.empty()) std::fprintf(stderr, "[ui] %s\n", err.c_str());
    }
    const auto& portrait = manifest_["ui"]["portrait"];
    showPortrait_ = portrait.isObject() ? portrait.getBool("enabled",true) : manifest_["ui"].getBool("portrait");
    portraitSize_ = int(std::clamp<int64_t>(portrait.getInt("size",192),16,1024));
    ui_.setDynamicTexture("portrait", {}, portraitSize_, portraitSize_, true);
    initLua();   // before any document: <script> and onclick="..." need the plugin
    spine_.init(*dev_, ui_, manifest_);   // game.json "spine" views (<img src="#spine:NAME"/>)
    ui::applyUiLanguage(ui_, loc_, pickerFonts());   // fallback fonts ("@font"), right-to-left, keyboard layout
    // UI images the build packed into texture atlases are no longer plain files.
    auto atlasImages = std::make_shared<atlas::ImageSource>([](const std::string& p, std::string& o) { return platform::readContentFile(p, o); }, atlas::decodeImageFile);
    if (!atlasImages->manifest().empty())
        ui_.setImageSource([atlasImages](const std::string& path, int& w, int& h, std::vector<unsigned char>& rgba) {
            atlas::Image img;
            if (!atlasImages->load(path, img)) return false;
            w = img.width; h = img.height; rgba = std::move(img.rgba);
            return true;
        });
    Rml::DataModelConstructor c = ui_.context()->CreateDataModel("game");
    if (!c) return;
    bindUiState(c, bound_);
    // Static text in documents:  {{ 'menu.map' | tr(lang) }}. The `lang` argument is unused by the
    // function but makes each expression depend on that variable, so all text follows a language
    // switch in place (no document reload: open screens keep their state).
    c.RegisterTransformFunc("tr", [this](const Rml::VariantList& a) -> Rml::Variant {
        return a.empty() ? Rml::Variant() : Rml::Variant(loc_.tr(a[0].Get<Rml::String>()));
    });
    // two-way bindings (menu controls write straight into the client)
    c.Bind("difficulty", &difficulty_);
    c.Bind("spectator", &spectator_);
    c.Bind("shadows", &shadowQuality_);
    c.Bind("materials", &matQuality_);
    c.Bind("particles", &fxQuality_);
    c.Bind("volume", &volume_);
    c.Bind("music", &musicVolume_);
    c.Bind("sfx", &sfxVolume_);          // sound effects (every bus but music), percent
    c.Bind("musicOn", &musicOn_);        // music on / off (1 / 0), keeps the volume
    c.Bind("sfxOn", &sfxOn_);
    c.Bind("screenReader", &screenReader_);
    c.Bind("screenReaderVoice", &screenReaderVoice_);   // 1 = the OS voice, 0 = the game's VOCE voice
    c.Bind("screenReaderHover", &screenReaderHover_);   // screen reader on / off (VOCE S5); Ctrl+Alt+R does the same
    c.Bind("netAddress", &netAddress_);
    c.Bind("netName", &netName_);
    c.Bind("chatInput", &chatInput_);
    c.Bind("roomName", &roomName_);

    using VArgs = const Rml::VariantList&;
    c.BindEventCallback("start", [this](Rml::DataModelHandle, Rml::Event&, VArgs a) { if (!a.empty()) { sound_.play(Cue::MenuClick); startMatch(size_t(a[0].Get<int>())); } });
    c.BindEventCallback("act", [this](Rml::DataModelHandle, Rml::Event& event, VArgs a) {
        if (a.empty()) return;
        const int id = a[0].Get<int>(-1);
        Cue cue = screen_ == Screen::Playing ? Cue::TopClick : Cue::MenuClick;
        for (auto* el = event.GetTargetElement(); el; el = el->GetParentNode()) {
            if (el->GetId() == "card" || el->GetId() == "tools") { cue = Cue::CardClick; break; }
        }
        if (id < 0 || size_t(id) >= actions_.size() || !actions_[size_t(id)]) {
            sound_.play(Cue::Error);
            return;
        }
        if (event.GetId() != Rml::EventId::Dblclick) sound_.play(cue);
        actions_[size_t(id)]();
    });
    c.BindEventCallback("skill_drag", [this](Rml::DataModelHandle, Rml::Event& event, VArgs a) {
        if(a.size()<2 || a[1].Get<float>(-1)<0 || event.GetParameter<int>("button",0)!=0)return;
        const int id=a[0].Get<int>(-1);
        if(id<0||size_t(id)>=actions_.size()||!actions_[size_t(id)]){sound_.play(Cue::Error);return;}
        sound_.play(Cue::CardClick);
        actions_[size_t(id)]();
        if(mode_==Mode::Skill){skillDragging_=true;skillOverWorld_=false;regionSwipe_->cancel();}
    });
    c.BindEventCallback("support_click", [this](Rml::DataModelHandle, Rml::Event&, VArgs a) {
        if(a.size()<2 || a[1].Get<float>(-1)>=0)return;
        const int id=a[0].Get<int>(-1);
        if(id>=0&&size_t(id)<actions_.size()&&actions_[size_t(id)]){sound_.play(Cue::CardClick);actions_[size_t(id)]();}
        else sound_.play(Cue::Error);
    });
    c.BindEventCallback("match_chat", [this](Rml::DataModelHandle, Rml::Event& event, VArgs a) {
        if (!sim_ || screen_ != Screen::Playing || spectator_) return;
        if (!a.empty()) {
            const auto key = a[0].Get<int>();
            if (key != Rml::Input::KI_RETURN && key != Rml::Input::KI_NUMPADENTER) return;
        }
        Command cmd = chatCommand(chatInput_);
        if (!cmd.param) { sound_.play(Cue::Error); return; }
        issue(std::move(cmd));
        chatInput_.clear();
        // RmlUi emits a change with the field's value after handling Enter.
        if (!a.empty()) event.GetCurrentElement()->SetAttribute("value", Rml::String{});
        model_.DirtyVariable("chatInput");
    });
    c.BindEventCallback("message_log", [this](Rml::DataModelHandle, Rml::Event&, VArgs) { messageLogOpen_ = !messageLogOpen_; sound_.play(Cue::TopClick); });
    c.BindEventCallback("pause", [this](Rml::DataModelHandle, Rml::Event&, VArgs) { sound_.play(Cue::TopClick); if (screen_ == Screen::Playing) setScreen(Screen::Paused); });
    c.BindEventCallback("matchFile", [this](Rml::DataModelHandle, Rml::Event&, VArgs args) {
        if (args.empty()) return;
        const auto op = args[0].Get<std::string>();
        if (op == "toggle" && playback_) { playbackPaused_ = !playbackPaused_; return; }
        if (op == "speed" && playback_) { playbackSpeed_ = playbackSpeed_ >= 4 ? .5 : playbackSpeed_ * 2; return; }
        const bool replay = op == "watch" || op == "record";
        const auto slot = args.size()>1 ? args[1].Get<std::string>() : std::string{};
        if (op == "save" || op == "record") {
            auto name = slot;
            if (name.empty()) {
                const auto existing = matchFileList(replay);
                for (size_t n=1;;++n) {
                    name = "slot_" + std::to_string(n);
                    if (!std::binary_search(existing.begin(),existing.end(),name)) break;
                }
            }
            writeMatchFile(name,replay);
        } else if (op == "load" || op == "watch") openMatchFile(slot,replay);
    });
    c.BindEventCallback("resume", [this](Rml::DataModelHandle, Rml::Event&, VArgs) { sound_.play(Cue::MenuClick); if (screen_ == Screen::Paused) setScreen(Screen::Playing); });
    c.BindEventCallback("howto", [this](Rml::DataModelHandle, Rml::Event&, VArgs) { sound_.play(Cue::MenuClick); howtoOpen_ = !howtoOpen_; });
    c.BindEventCallback("restart", [this](Rml::DataModelHandle, Rml::Event&, VArgs) { sound_.play(Cue::MenuClick); startMatch(mapIndex_); });
    c.BindEventCallback("tomenu", [this](Rml::DataModelHandle, Rml::Event&, VArgs) { sound_.play(Cue::MenuClick);
        if (netMatch_) { leaveNetMatch(); return; }
        toMenu();
    });
    c.BindEventCallback("quit", [this](Rml::DataModelHandle, Rml::Event&, VArgs) {
        sound_.play(Cue::MenuClick);
        platform::requestQuit();
    });
    // net('connect'), net('create', i) ... -> Lobby.cpp
    c.BindEventCallback("net", [this](Rml::DataModelHandle, Rml::Event&, VArgs a) { sound_.play(Cue::MenuClick);
        if (!a.empty()) netAction(a[0].Get<Rml::String>(), a.size() > 1 ? a[1].Get<int>(-1) : -1);
    });
    model_ = c.GetModelHandle();

    shadowQuality_ = boundShadowQuality_ = int(r3d_->shadowQuality());
    fxQuality_ = boundFxQuality_ = fxQuality();
    matQuality_ = boundMatQuality_ = int(r3d_->materialQuality());
    ui_.setTranslator([this](const std::string& key) { return tr(key); });
    minimapListener_ = std::make_unique<MinimapListener>(*this);
    loadDocuments();
    runGameScript();   // ui/main.lua
}

// Loads every document (once; also usable to pick up edited documents). The data model survives
// a reload; documents rebind to it.
void GameClient::loadDocuments() {
    if (minimapEl_) {
        minimapEl_->RemoveEventListener(Rml::EventId::Mousedown, minimapListener_.get());
        minimapEl_->RemoveEventListener(Rml::EventId::Drag, minimapListener_.get());
        minimapEl_ = nullptr;
    }
    for (Rml::ElementDocument* d : {menuDoc_, hudDoc_, lobbyDoc_, howtoDoc_}) if (d) d->Close();
    menuDoc_ = ui_.loadDocument("menu.rml");
    lobbyDoc_ = ui_.loadDocument("lobby.rml");
    hudDoc_ = ui_.loadDocument("hud.rml");
    howtoDoc_ = ui_.loadDocument("howto.rml");   // last: above the menu and the pause modal
    if (!menuDoc_ || !hudDoc_ || !lobbyDoc_) error_ = "ui: documents not found (engine/ui/menu.rml, hud.rml, lobby.rml)";
    if (hudDoc_) minimapEl_ = hudDoc_->GetElementById("minimap-img");
    if (minimapEl_) {
        minimapEl_->AddEventListener(Rml::EventId::Mousedown, minimapListener_.get());
        minimapEl_->AddEventListener(Rml::EventId::Drag, minimapListener_.get());
    }
}

// LivePatch Kind::Ui (engine/livepatch/UiPatch.h): a UI file changed in the overlay. Reload the fixed documents,
// the game's screens (meta.lua ui._reload) and the script UI documents (scriptui._reload). False when a fixed
// document did not load, so the patch puts the previous text back.
bool GameClient::reloadUiForPatch() {
    if (!ui_.context()) return false;
    ui_.clearDocumentCaches();
    loadDocuments();
    engineMenuShown_ = true;   // loadDocument shows the menu; the next update hides it again for game screens
    if (lua_) {
        std::string err;
        if (!ui::luaRunString(lua_, "if ui and ui._reload then ui._reload() end "
                                    "if scriptui and scriptui._reload then scriptui._reload() end", "=uipatch", &err)) {
            std::fprintf(stderr, "[lua] ui patch: %s\n", err.c_str());
            return false;
        }
    }
    model_.DirtyAllVariables();
    return menuDoc_ && hudDoc_ && lobbyDoc_;
}

void GameClient::shutdownUi() {
    if (minimapEl_ && minimapListener_) {
        minimapEl_->RemoveEventListener(Rml::EventId::Mousedown, minimapListener_.get());
        minimapEl_->RemoveEventListener(Rml::EventId::Drag, minimapListener_.get());
    }
    minimapEl_ = nullptr;
    menuDoc_ = hudDoc_ = lobbyDoc_ = howtoDoc_ = nullptr;
    ui_.shutdown();
    shutdownLua();
    minimapListener_.reset();
}

void GameClient::setScreen(Screen s) {
    const bool changed = screen_ != s;
    screen_ = s;
    if (s != Screen::Playing) {
        edgePointer_.reset();
        inputShortcuts_.reset(); // release camera and gameplay actions on pause/menu
        boxing_ = panning_ = sendDrag_ = false; mode_ = Mode::Normal;
    }
    if (!changed) return;
    if (s == Screen::Over && sim_) {   // UI scripts: rewards, progress (game.on("matchEnd", fn))
        const int res = sim_->result();
        auto* me = sim_->player(human_);
        Json r = Json::object();
        r.set("won", Json::fromBool(!spectator_ && res > 0 && me && me->team == res));
        r.set("result", Json::number(int64_t(res)));
        r.set("seconds", Json::number(int64_t(sim_->tick() / std::max<uint32_t>(1, sim_->tickRate()))));
        r.set("map", Json::number(int64_t(mapIndex_ + 1)));
        r.set("mapTitle", Json::string(mapIndex_ < maps_.size() ? maps_[mapIndex_].title : ""));
        r.set("difficulty", Json::number(int64_t(difficulty_)));
        r.set("spectator", Json::fromBool(spectator_));
        r.set("online", Json::fromBool(netMatch_));
        // the simulation's variables at the end (game.set_var): how a game's scripts hand details of the ending to its
        // screens (e.g. "retry" chosen on an in-match result panel); integers stay integers
        Json vars = Json::object();
        for (const auto& [name, v] : game::triggerState(sim_->world()).vars) {
            const double d = v.toDouble();
            if (d == double(int64_t(d))) vars.set(name, Json::number(int64_t(d))); else vars.set(name, Json::number(d, 6));
        }
        r.set("vars", vars);
        lastResult_ = r;
        luaEmit("matchEnd", r);
    }
    luaEmit("screen", Json::string(screenName()));
}

void GameClient::minimapPointer(float u, float v, bool ping, bool pressed) {
    if (!sim_) return;
    if (planet()) { minimap_->planetPointer(*view_, u, v); return; }   // MinimapPlanet.cpp
    const float3 point=minimap_->pointer(u,v);
    if (ping) { if (pressed) pingMap(point); }
    else cam_.target = point;
}

const SceneObject* GameClient::shortcutUnit(int type, bool idleWorker) {
    const SceneObject* first = nullptr;
    auto& world = sim_->world();
    for (const auto& object : scene_->objects) {
        if (!object.selectable(rules_) || !world.alive(object.entity)) continue;
        const auto* owner = world.tryGet<Owner>(object.entity);
        const auto* unit = world.tryGet<Unit>(object.entity);
        if (!owner || owner->player != human_ || !unit || unit->hp <= Real{} || (unit->flags & kUnitInHand)) continue;
        if (type >= 0 && unit->type != type) continue;
        if (idleWorker) {
            const auto* orders = world.tryGet<Orders>(object.entity);
            if (!rules_.types[unit->type].worker || !orders || !orders->queue.empty()) continue;
        }
        if (selection_.size() == 1 && selection_.front() == object.entity) return &object;
        if (!first || object.entity.packed() < first->entity.packed()) first = &object;
    }
    return first;
}

bool GameClient::visibleSelectionUnit(Entity e) {
    auto& world = sim_->world();
    if (!world.alive(e)) return false;
    const auto* unit = world.tryGet<Unit>(e);
    const auto* owner = world.tryGet<Owner>(e);
    const auto* tr = world.tryGet<Transform>(e);
    return unit && owner && tr && rules_.types[unit->type].selectable && unit->hp > Real{} && !(unit->flags & kUnitInHand) &&
           (spectator_ || owner->player == human_ || mod().isVisible(*sim_, human_, tr->pos));
}

void GameClient::renderSelectionPortrait() {
    if (portraitFailed_ || (!showPortrait_ && !ui_.usesDynamicTexture("portrait"))) return;
    if (!selectionPortrait_->texture().valid()) {
        if (!sim_ || !portraitSubject_.valid()) return;
        if (!selectionPortrait_->init(*dev_, portraitSize_)) {
            selectionPortrait_->shutdown();
            portraitFailed_ = true;
            std::fprintf(stderr,"[ui] could not initialize the selected unit portrait\n");
            return;
        }
        portraitModel_->setReader([](const std::string& path,std::string& bytes) {
            return platform::readContentFile(path,bytes);
        });
        ui_.setDynamicTexture("portrait",selectionPortrait_->texture(),portraitSize_,portraitSize_,true);
    }
    if (!sim_ || !portraitSubject_.valid() || !visibleSelectionUnit(portraitSubject_)) {
        if (!portraitBlank_) {selectionPortrait_->clear();portraitModel_->reset();}
        portraitBlank_ = true;
        return;
    }
    auto& world = sim_->world();
    const auto type = world.get<Unit>(portraitSubject_).type;
    const auto owner = world.get<Owner>(portraitSubject_).player;
    const auto& options = rules_.types[type].view["portrait"];
    const auto& defaults = manifest_["ui"]["portrait"];
    const auto look=::aiverse::view::PortraitOptions::resolve(options,defaults,GameView::playerColor(owner));
    const auto color=GameView::playerColor(owner);
    const bool separate=!look.model.empty() && selectionPortrait_->renderModelPreview(
        *portraitModel_,look,{color.x,color.y,color.z},time_);
    if(!separate) {
        portraitModel_->reset();
        selectionPortrait_->render(*view_,type,owner,time_,look.yaw,look.zoom,look.focusHeight,look.background);
    }
    portraitBlank_ = false;
}

void GameClient::buildSelectionData(UiState& state) {
    auto& world = sim_->world();
    for (Entity e : selection_) {
        if (!visibleSelectionUnit(e)) continue;
        const auto* u = world.tryGet<Unit>(e);
        const UnitType& t = rules_.types[u->type];
        if (!portraitSubject_.valid()) {
            portraitSubject_ = e;
            state.hasPortrait = !portraitFailed_;
            state.showPortrait = showPortrait_ && state.hasPortrait;
        }
        SelectedUnit row;
        row.type = t.id; row.name = t.name;
        row.icon = t.view.getStr("icon");
        row.subgroup = t.view.getStr("subgroup", t.id);
        row.unitClass = t.view.getStr("class", t.hero ? "hero" : t.worker ? "worker" : t.structure ? "structure" : "unit");
        row.hp = float(u->hp.toDouble());
        row.maxHp = float(mod().stat(*sim_, e, Stat::MaxHp).toDouble());
        row.hpFraction = row.maxHp > 0 ? std::clamp(row.hp / row.maxHp, 0.f, 1.f) : 0;
        row.energy = float(u->energy.toDouble());
        row.armor = float(mod().stat(*sim_, e, Stat::Armor).toDouble());
        if (t.armorType < rules_.armorTypes.size()) row.armorType = rules_.armorTypes[t.armorType];
        if (!t.weapons.empty()) {
            const auto& weapon = t.weapons.front();
            row.attackMin = row.attackMax = float(mod().currentWeaponDamage(*sim_, e).value_or(Real{}).toDouble());
            if (weapon.damageType < rules_.damageTypes.size()) row.damageType = rules_.damageTypes[weapon.damageType];
        }
        row.invulnerable = t.invulnerable || (mod().statusFlags(*sim_, e) & kStInvulnerable);
        row.hasInventory = world.has<ItemBag>(e) || world.has<Inventory>(e);
        if (selection_.size() == 1) {
            if (const auto* statuses = world.tryGet<Statuses>(e))
                for (const auto& status : statuses->list)
                    if (status.def < rules_.statuses.size() && (!status.until || status.until > sim_->tick()))
                        state.selectedStatuses.push_back(rules_.statuses[status.def].id);
        }
        row.selectAction = addAction([this, e] {
            if (visibleSelectionUnit(e) && std::find(selection_.begin(), selection_.end(), e) != selection_.end())
                selection_ = {e};
        });
        state.selectedUnits.push_back(std::move(row));
    }
}

void GameClient::buildSelectionShortcut(UiState& state) {
    const auto& config = manifest_["selectionShortcut"];
    if (!config.isObject() || spectator_) return;
    const std::string typeId = config.getStr("type");
    const int type = rules_.findType(typeId);
    const bool idleWorker = config.getBool("idleWorker");
    if (type < 0 && (!idleWorker || !typeId.empty())) return;
    UiAction button;
    button.label = config.has("label") ? loc_.text(config.getStr("label")) :
        type >= 0 ? rules_.types[size_t(type)].name : tr("hud.idle_worker");
    button.image = config.getStr("image");
    button.hotkey = config.getStr("hotkey");
    button.enabled = shortcutUnit(type, idleWorker) != nullptr;
    button.id = addAction([this, type, idleWorker] {
        const auto* target = shortcutUnit(type, idleWorker);
        if (!target) return;
        if (selection_.size() == 1 && selection_.front() == target->entity) {
            if (planet() && target->body >= 0) {
                auto& camera = view_->planetCamera();
                camera.focus(target->body);
                camera.setDir(target->pos);
            } else cam_.target = target->pos;
        } else {
            selection_ = {target->entity};
            acknowledgeSelectionClick(target->entity);
        }
    }, button.enabled);
    if (button.enabled && !button.hotkey.empty()) {
        const auto key = ClientGamepad::keyFromName(button.hotkey);
        if (key != platform::Key::Unknown) cardKeys_.emplace(key, button.id);
    }
    state.selectionShortcuts.push_back(std::move(button));
}

// ------------------------------------------------------------------ per-frame model

void GameClient::updateUi() {
    portraitSubject_ = kNullEntity;
    UiState s;
    s.screen = screen_ == Screen::Menu ? "menu" : screen_ == Screen::Lobby ? "lobby" : screen_ == Screen::Playing ? "playing"
             : screen_ == Screen::Paused ? "paused" : "over";
    if (slotsDirty_) {
        saveSlots_ = matchFileList(false); replaySlots_ = matchFileList(true);
        slotsDirty_ = false;
    }
    if (!netMatch_ && !city_) { s.saveSlots = saveSlots_; s.replaySlots = replaySlots_; }
    s.canSaveMatch = sim_ && !playback_ && !netMatch_ && !city_ && !mapLoading_;
    s.watchingReplay = playback_.has_value(); s.replayPaused = playbackPaused_;
    s.replaySpeed = fmt("%.2gx",playbackSpeed_);
    s.gameName = gameName_;
    s.error = error_;
    s.platformInfo = std::string(platform::name()) + " · " + dev_->info().name;
    s.lang = loc_.language() + (loc_.pseudo() ? "-qps" : "");
    for (auto& m : maps_) s.maps.push_back(m.title);
    s.touch = platform::isTouchDevice();
    s.showCard = !spectator_;
    nextActions_.clear();
    cardKeys_.clear();

    if (langs_.available.size() > 1)
        for (size_t i = 0; i < langs_.available.size() && i < langNames_.size(); ++i) {
            UiAction a;
            a.label = langNames_[i];
            a.active = langs_.available[i] == loc_.language();
            const std::string tag = langs_.available[i];
            a.id = addAction([this, tag] { applyLanguage(tag, true); }, !a.active);
            s.languages.push_back(a);
        }
    if (screen_ == Screen::Lobby || net_) buildLobby(s);
    if (screen_ == Screen::Playing || screen_ == Screen::Lobby || screen_ == Screen::Over) howtoOpen_ = false;  // menu and pause only
    buildHowto(s);

    if (sim_) {
        cleanSelection();
        buildTopBar(s);
        buildSelectionShortcut(s);
        buildSelectionData(s);
        if (selection_ != cardKeySelection_) cardPage_.clear();
        cardKeySelection_ = selection_;
        if (!spectator_) { buildCommandCard(s); buildScriptCommands(s); layoutCommandCard(s); buildTools(s); }
        buildOverlays(s);
        s.canChat = !spectator_ && screen_ == Screen::Playing;
        s.hasMessageLog = true;
        s.messageLogOpen = messageLogOpen_;
        std::erase_if(activeNoticeIndices_, [&](size_t i) { return notices_[i].until <= time_; });
        const size_t first = activeNoticeIndices_.size() > 4 ? activeNoticeIndices_.size() - 4 : 0;
        for (size_t i = first; i < activeNoticeIndices_.size(); ++i) {
            const auto& notice = notices_[activeNoticeIndices_[i]];
            UiItem row; row.text = notice.text; row.sub = notice.style;
            s.notices.push_back(row.text);
            s.noticeRows.push_back(std::move(row));
        }
        if (messageLogOpen_) {
            for (auto it = notices_.rbegin(); it != notices_.rend(); ++it) {
                UiItem row; row.text = it->text; row.sub = it->style;
                s.messageHistory.push_back(std::move(row));
            }
        }
        if (screen_ == Screen::Over) {
            const int res = sim_->result();
            auto* me = sim_->player(human_);
            const bool won = !spectator_ && res > 0 && me && me->team == res;
            if (playback_ && res == 0) s.overTitle = tr("matchfiles.finished");
            else s.overTitle = tr(spectator_ ? "pause.match_over" : won ? "pause.victory" : "pause.defeat");
            s.overTime = tr("pause.time", Args().str("time", clockText(sim_->tick() / sim_->tickRate())));
        }
        // minimap image
        auto& gs = mod().state(*sim_);
        const float W = platform::windowWidth(), H = platform::windowHeight();
        float3 q[4];
        if (planet()) minimap_->updatePlanet(*dev_, *view_, *scene_, rules_, !spectator_);
        else {
        const bool haveQuad = groundAt(0, 0, q[0]) && groundAt(W, 0, q[1]) && groundAt(W, H, q[2]) && groundAt(0, H, q[3]);
        minimap_->update(*dev_, gs, rules_, *scene_, spectator_ ? nullptr : &game::sideOf<game::SideVision>(sim_->world(), human_).cells, q, haveQuad, &view_->overlays().minimapMarks());
        }
        const float side = s.touch ? 150.0f : 190.0f;
        const int imageWidth = std::max(1, minimap_->width()), imageHeight = std::max(1, minimap_->height());
        const float k = side / float(std::max(imageWidth, imageHeight));
        s.minimapStyle = fmt("width: %.0fdp; height: %.0fdp;", imageWidth * k, imageHeight * k);
    }

    if (menuDoc_ && engineMenu_ != engineMenuShown_) {   // game.engineMenu(false): the game's own screens
        if (engineMenu_) menuDoc_->Show(Rml::ModalFlag::None, Rml::FocusFlag::None); else menuDoc_->Hide();
        engineMenuShown_ = engineMenu_;
    }
    actions_.swap(nextActions_);
    // push only what changed: unchanged variables keep their elements (and hover/press state)
    if (model_) {
        syncUiState(model_, bound_, std::move(s));
        if (shadowQuality_ != boundShadowQuality_) { // changed from the pause menu
            r3d_->setShadowQuality(ShadowQuality(std::clamp(shadowQuality_, 0, 3)));
            boundShadowQuality_ = shadowQuality_;
            quality_.lock();   // the player chose: no adaptive changes any more
        }
        if (matQuality_ != boundMatQuality_) { // changed from the pause menu
            r3d_->setMaterialQuality(aiverse::render::MaterialQuality(std::clamp(matQuality_, 0, 2)));
            boundMatQuality_ = matQuality_;
            quality_.lock();   // the player chose: no adaptive changes any more
        }
        if (fxQuality_ != boundFxQuality_) { // changed from the pause menu
            setFxQuality(fxQuality_);
            boundFxQuality_ = fxQuality_;
        }
    }
    if (screenReader_ != boundScreenReader_) setScreenReader(screenReader_ != 0, true);   // pause menu row
    if (screenReaderVoice_ != boundScreenReaderVoice_ || screenReaderHover_ != boundScreenReaderHover_) {   // main menu
        auto rs = ui_.screenReader().settings();
        rs.systemVoice = screenReaderVoice_ != 0;
        rs.hover = screenReaderHover_ != 0;
        ui_.screenReader().setSettings(rs);
        boundScreenReaderVoice_ = screenReaderVoice_;
        boundScreenReaderHover_ = screenReaderHover_;
        if (!rs.systemVoice) platform::systemSpeechStop();
        saveScreenReader();
    }
    ui_.update();
    {   // localization fit check (AIVERSE_UI_TEXT_REPORT, used by i18n_fit_check)
        static long uiFrames = 0;
        ui::writeUiTextReport(ui_, loc_.language() + (loc_.pseudo() ? "-qps" : ""), ++uiFrames);
    }
}

void GameClient::beginBuildPlacement(uint16_t type) {
    if (!sim_ || spectator_ || type >= rules_.types.size() || !mod().canTrain(*sim_, human_, type)) return;
    int missing = -1;
    if (!mod().canAffordBuildStart(*sim_, human_, type, &missing)) {
        if (mode_ == Mode::Place) mode_ = Mode::Normal;
        placeType_ = -1;
        placeProducer_ = kNullEntity;
        noticeMissingResource(missing);
        sound_.onMissingResource(missing);
        return;
    }
    mode_ = Mode::Place;
    placeType_ = type;
    placeProducer_ = kNullEntity;
}

void GameClient::buildTopBar(UiState& s) {
    auto& gs = mod().state(*sim_);
    const auto& eco = sideEconomy(sim_->world(), spectator_ ? 1 : human_);
    for (size_t r = 0; r < rules_.resources.size(); ++r) {
        const auto& rd = rules_.resources[r];
        UiItem it;
        it.text = resourceHudLabel(rd, eco, r);
        if (rd.kind == ResourceKind::Capacity) {
            it.warn = eco.capUsed[r] > eco.capProvided[r];
        } else {
            if ((rd.kind == ResourceKind::Flow || rd.capped) && eco.cap[r] > Real{}) it.sub = fmt("/%lld", (long long)eco.cap[r].toInt());
            if (rd.kind == ResourceKind::Flow) it.sub += " " + tr("hud.per_second", Args().str("value", fmt("%+.1f", eco.income[r].toDouble())));
        }
        s.top.push_back(it);
    }
    if (const ArsenalRules* ar = arsenalRules(sim_->world()); ar && !spectator_) {   // weapon in hand and its ammo (rules "arsenal")
        const ArsenalHand* h = arsenalHand(*sim_, human_);
        if (h && size_t(h->current) < h->ammo.size()) {
            const int32_t n = h->ammo[size_t(h->current)];
            const std::string name = tr(ar->weapons[size_t(h->current)].name);
            s.top.push_back({n < 0 ? name : fmt("%s: %d", name.c_str(), int(n)), "", "", n == 0});
        }
    }
    commerceTop(s.top);   // the day, the debt, the deals at the door (rules "commerce", ClientCommerce.cpp)
    if (eco.supplyCap > Real{} || eco.supplyUsed > Real{})
        s.top.push_back({tr("hud.supply", Args().num("used", eco.supplyUsed.toInt()).num("cap", eco.supplyCap.toInt())), "", "", eco.supplyUsed >= eco.supplyCap});
    if (rules_.resources.empty()) {
        for (auto& p : sim_->players()) {
            int g = 0;
            sim_->world().each<Garrison, Owner>([&](Entity, Garrison& gg, Owner& o) { if (o.player == p.slot) g += gg.count; });
            sim_->world().each<Unit, Owner>([&](Entity en, Unit&, Owner& o) { if (o.player == p.slot && sim_->world().has<Mobile>(en)) ++g; });
            // online: names come from the lobby (bots and unnamed players as "@net.*" keys)
            const std::string name = netMatch_ ? net::displayName(loc_, p.name, p.slot)
                                   : mapIndex_ >= maps_.size() ? p.name : localizedPlayerName(loc_, maps_[mapIndex_].file, size_t(p.slot - 1), p.name);
            s.top.push_back({fmt("%s %d", name.c_str(), g) + (p.alive ? "" : tr("hud.eliminated")), "", cssColor(GameView::playerColor(p.slot)), false});
        }
    }
    const auto& vic = gs.victory;
    if (vic.mode == VictoryMode::Tickets)
        for (size_t t = 1; t < gs.tickets.size(); ++t) s.top.push_back({tr("hud.team", Args().num("team", int64_t(t)).num("tickets", gs.tickets[t].toInt())), "", "", false});
    if (vic.mode == VictoryMode::Score)
        for (size_t t = 1; t < gs.score.size(); ++t)
            s.top.push_back({fmt("%lld", (long long)gs.score[t].toInt()), "", cssColor(GameView::playerColor(uint8_t(t))), false});
    if (vic.mode == VictoryMode::Survive || vic.mode == VictoryMode::Score) {
        int64_t left = std::max<int64_t>(0, (vic.surviveSeconds * int64_t(sim_->tickRate())).toInt() - int64_t(sim_->tick())) / sim_->tickRate();
        s.top.push_back({tr("hud.time_left", Args().str("time", clockText(left))), "", "", left < 30});
    }
    if (uint32_t wt = mod().ticksUntilWave(*sim_)) s.top.push_back({tr("hud.wave_in", Args().num("count", wt / sim_->tickRate() + 1)), "", "", false});
    if (!gs.regions.empty() && !spectator_) {
        const int owned = game::regionsOwned(sim_->world(), human_);
        s.top.push_back({tr("hud.regions", Args().num("count", owned)), "", "", false});
        UiAction a;
        a.label = tr("hud.claim"); a.active = mode_ == Mode::Claim;
        a.id = addAction([this] { mode_ = Mode::Claim; });
        s.topActions.push_back(a);
    }
    if (!rules_.autoBuildPool.empty() && !spectator_) {
        UiAction a;
        a.label = tr("hud.auto_build");
        for (auto& c : mod().autoBuildCost(*sim_, human_, rules_.autoBuildPool[0]))
            a.cost += (a.cost.empty() ? "" : " ") + std::to_string(c.value.toInt()) + " " + rules_.resources[c.res].name;
        a.id = addAction([this] { Command c; c.type = kCmdAutoBuild; c.param = -1; issue(c); });
        s.topActions.push_back(a);
    }
    s.clock = fmt("%u:%02u", sim_->tick() / sim_->tickRate() / 60, sim_->tick() / sim_->tickRate() % 60);
}

void GameClient::layoutCommandCard(UiState& state) {
    std::set<std::string> pages;
    bool configured = false;
    for (const auto& action : state.card) {
        if (!action.positioned) continue;
        configured = true;
        std::string path = action.page;
        while (!path.empty() && pages.insert(path).second) {
            const auto slash = path.rfind('/');
            if (slash == std::string::npos) break;
            path.resize(slash);
        }
    }
    if (!configured) { cardPage_.clear(); return; }
    if (!pages.count(cardPage_)) cardPage_.clear();
    state.cardPage = cardPage_;
    const auto& layout = manifest_["commandCard"];
    std::vector<UiAction> grid, legacy;
    UiAction header;
    bool pendingHeader = false;
    for (auto& action : state.card) {
        if (action.header) { header = std::move(action); pendingHeader = true; continue; }
        if (action.positioned) {
            if (action.page == cardPage_) grid.push_back(std::move(action));
        } else if (cardPage_.empty()) {
            if (pendingHeader) { legacy.push_back(std::move(header)); pendingHeader = false; }
            legacy.push_back(std::move(action));
        }
    }
    auto navigation = [&](const std::string& dest, const std::string& label, const Json& slot) {
        UiAction action;
        applyCardSlot(action, slot);
        action.positioned = true;
        action.page = cardPage_;
        action.label = label;
        action.id = addAction([this,dest] { cardPage_ = dest; });
        grid.push_back(std::move(action));
    };
    for (const auto& path : pages) {
        const auto slash = path.rfind('/');
        const auto parent = slash == std::string::npos ? std::string{} : path.substr(0,slash);
        if (parent != cardPage_) continue;
        const auto& slot = layout["pages"][path];
        navigation(path, slot.getStr("label", path.substr(slash == std::string::npos ? 0 : slash+1)), slot);
    }
    if (!cardPage_.empty()) {
        const auto slash = cardPage_.rfind('/');
        navigation(slash == std::string::npos ? "" : cardPage_.substr(0,slash),
                   layout["back"].getStr("label", tr("meta.back")), layout["back"]);
    }
    int columns = int(std::clamp<int64_t>(layout.getInt("columns", 4),1,16));
    for (const auto& a : grid) columns = std::max(columns, a.column + 1);
    std::set<int> occupied;
    for (auto& a : grid) {
        if (a.column < 0 || a.row < 0 || !occupied.insert(a.row*columns+a.column).second)
            a.column = a.row = -1;
    }
    int next = 0, rows = 0;
    for (auto& a : grid) {
        if (a.column < 0) {
            while (!occupied.insert(next).second) ++next;
            a.column = next % columns; a.row = next / columns;
        }
        rows = std::max(rows, a.row+1);
        a.cellStyle = fmt("left: %.4f%%; top: %ddp; width: %.4f%%;", 100.*a.column/columns,
                          a.row*52, 100./columns);
    }
    state.cardGridStyle = fmt("height: %ddp;", rows*52);
    state.card = std::move(legacy);
    for (auto& a : grid) state.card.push_back(std::move(a));
}

void GameClient::buildCommandCard(UiState& s) {
    if (!spectator_) for (const auto& panel : game::scriptHud(manifest_, game::triggerState(std::as_const(sim_->world())), rules_, human_, loc_)) {
        UiSection sec{panel.title, "list", {}};
        for (const auto& item : panel.items) {
            UiAction a; a.label = item.label; a.tip = item.description; a.enabled = item.enabled; a.image=item.image.rfind("ui/",0)==0?item.image.substr(3):item.image; a.frame=item.frameSprite.empty()?"none":"image("+item.frameSprite+" fill)"; a.hotkey=item.badge; a.cost=item.status; a.progress=item.progress;
            a.active = item.pointTarget && mode_ == Mode::Skill && abilityIndex_ == item.ability;
            if (item.ability >= 0) a.id = addAction([this, index=item.ability, pointTarget=item.pointTarget] {
                if(pointTarget){mode_=Mode::Skill;abilityIndex_=index;pairFirst_=false;}
                else {Command c; c.type=kCmdPlayerAbility; c.param=index; issue(c);}
            }, a.enabled);
            else { a.id=-1; a.enabled=false; }
            sec.actions.push_back(a);
        }
        if(panel.layout=="cards") {s.scriptTitle=panel.title;for(auto a:sec.actions)s.scriptCards.push_back(a);}
        else if(panel.layout=="status") {for(auto a:sec.actions)s.scriptStatus.push_back(a);}
        else if(panel.layout=="top") {for(auto a:sec.actions)s.scriptTop.push_back(a);}
        else if(panel.layout=="support") {for(auto a:sec.actions)s.scriptSupport.push_back(a);}
        else pushSection(s, sec);
    }
    if (regionSwipe_->enabled) {
        s.emptyHint=tr("controls.region_hint");
        const auto info=regionSwipe_->infoKey();
        if(!info.empty()){s.hasSelection=true;s.selTitle=tr(info+".title");s.selInfo.push_back(tr(info+".description"));}
        UiSection sec{tr("controls.region_ratio",Args().num("ratio",regionSwipe_->ratio)), "list", {}};
        for(int ratio:{35,50,100}) { UiAction a;a.label=std::to_string(ratio)+"%";a.active=regionSwipe_->ratio==ratio;
            a.id=addAction([this,ratio]{regionSwipe_->ratio=ratio;saveRegionRatio(ratio);});sec.actions.push_back(a); }
        pushSection(s,sec);buildToolCard(s);return;
    }
    World& w = sim_->world();
    if (selection_.empty()) {
        s.emptyHint = tr(platform::isTouchDevice() ? "card.hint_touch" : "card.hint_mouse");
        UiSection sec{"", "list", {}};
        UiAction a;
        applyCardSlot(a, manifest_["commandCard"]["buttons"]["card.all_army"]);
        a.label = tr("card.all_army");
        a.id = addAction([this] {
            for (auto& o : scene_->objects)
                if (o.owner == human_ && !o.isProjectile && rules_.types[o.type].selectable && !rules_.types[o.type].structure && !rules_.types[o.type].worker && !rules_.types[o.type].weapons.empty())
                    selection_.push_back(o.entity);
        });
        sec.actions.push_back(a);
        pushSection(s, sec);
        return;
    }
    s.hasSelection = true;
    std::map<uint16_t, int> counts;
    for (Entity e : selection_) counts[w.get<Unit>(e).type]++;
    for (auto& [t, n] : counts) {
        if (!s.selTitle.empty()) s.selTitle += ", ";
        s.selTitle += n > 1 ? fmt("%s ×%d", rules_.types[t].name.c_str(), n) : rules_.types[t].name;
    }
    const Entity e0 = selection_[0];
    const UnitType& t0 = rules_.types[w.get<Unit>(e0).type];
    if (selection_.size() == 1) {
        const Unit& u = w.get<Unit>(e0);
        if (!t0.invulnerable) s.selInfo.push_back(tr("card.health", Args().num("hp", u.hp.toInt()).num("max", t0.maxHp.toInt())));
        if (auto* rs = w.tryGet<ResourceStock>(e0)) s.selInfo.push_back(tr("card.stock", Args().num("amount", rs->amount.toInt())));
        if (auto* g = w.tryGet<Garrison>(e0)) s.selInfo.push_back(tr("card.garrison", Args().num("count", g->count).num("max", t0.garrisonMax)));
    }
    if (w.get<Owner>(e0).player != human_) return;
    s.ownSelection = true;

    auto costText = [&](uint16_t type) {
        std::string c;
        for (auto& x : rules_.types[type].cost) c += (c.empty() ? "" : "  ") + std::to_string(x.value.toInt()) + " " + rules_.resources[x.res].name;
        if (rules_.types[type].supplyUsed > Real{}) c += (c.empty() ? "" : "  ") + tr("card.supply_cost", Args().num("count", rules_.types[type].supplyUsed.toInt()));
        return c;
    };
    auto reqText = [&](const std::vector<Requirement>& req) {
        std::string r;
        for (auto& q : req) r += (r.empty() ? "" : ", ") + (q.tech ? rules_.techs[q.index].name : rules_.types[q.index].name);
        return r.empty() ? r : tr("card.requires", Args().str("list", r));
    };
    auto simple = [&](uint16_t type, std::vector<Entity> units, int64_t param = 0) {
        return [this, type, units, param] { Command c; c.type = type; c.units = units; c.param = param; issue(c); };
    };

    if (selectionHasGarrison()) {
        UiSection sec{tr("card.send"), "row", {}};
        for (int p : {25, 50, 75, 100}) {
            UiAction a;
            a.label = fmt("%d%%", p); a.active = sendPercent_ == p; a.hotkey = std::to_string(p / 25);
            a.id = addAction([this, p] { sendPercent_ = p; });
            sec.actions.push_back(a);
        }
        pushSection(s, sec);
        s.selInfo.push_back(tr(platform::isTouchDevice() ? "ui.send_hint_touch" : "card.send_hint"));
    }
    bool anyMobile = false, anyWeapon = false;
    std::vector<uint16_t> buildable;
    for (Entity e : selection_) {
        const UnitType& t = rules_.types[w.get<Unit>(e).type];
        if (t.speed > Real{}) anyMobile = true;
        if (!t.weapons.empty()) anyWeapon = true;
        for (uint16_t b : t.builds) if (std::find(buildable.begin(), buildable.end(), b) == buildable.end()) buildable.push_back(b);
    }
    if (anyMobile || anyWeapon) {
        UiSection sec{"", "row", {}};
        auto add = [&](const std::string& labelKey, const char* key, bool active, std::function<void()> fn) {
            UiAction a; applyCardSlot(a, manifest_["commandCard"]["buttons"][labelKey]);
            a.label = tr(labelKey); a.hotkey = key; a.active = active; a.id = addAction(std::move(fn));
            sec.actions.push_back(a);
        };
        if (anyMobile) add("card.move", "M", mode_ == Mode::Move, [this] { mode_ = Mode::Move; });
        if (anyWeapon) add("card.attack", "A", mode_ == Mode::AttackMove, [this] { mode_ = Mode::AttackMove; });
        add("card.stop", "S", false, simple(kCmdStop, selection_));
        if (anyMobile) add("card.hold", "H", false, simple(kCmdHold, selection_));
        if (anyMobile) add("card.patrol", "P", mode_ == Mode::Patrol, [this] { mode_ = Mode::Patrol; });
        if (const FieldOpsRules* fo = fieldOpsRules(sim_->world()); anyMobile && fo) {   // field operations (rules repair / reclaim / selfDestruct)
            if (!buildable.empty()) {
                add("card.repair", "R", mode_ == Mode::Repair, [this] { mode_ = Mode::Repair; });
                add("card.reclaim", "E", mode_ == Mode::Reclaim, [this] { mode_ = Mode::Reclaim; });
            }
            if (fo->selfDestructOn) add("card.self_destruct", "", false, simple(kCmdSelfDestruct, selection_));
        }
        pushSection(s, sec);
    }
    auto bindCardKey = [&](UiAction& action, const std::string& name) {
        action.hotkey = name;
        if (action.page != cardPage_ || !action.enabled || name.empty()) return;
        const auto key = ClientGamepad::keyFromName(name);
        if (key != platform::Key::Unknown) cardKeys_.emplace(key, action.id);
    };
    if (!buildable.empty()) {
        UiSection sec{tr("card.build"), "grid", {}};
        for (uint16_t b : buildable) {
            UiAction a;
            a.label = rules_.types[b].name; a.cost = costText(b);
            a.enabled = mod().canTrain(*sim_, human_, b);
            if (!a.enabled) a.tip = reqText(rules_.types[b].requires_);
            a.active = mode_ == Mode::Place && placeType_ == b && !placeProducer_.valid();
            a.id = addAction([this, b] { beginBuildPlacement(b); }, a.enabled);
            applyCardSlot(a, rules_.types[b].cardSlot);
            bindCardKey(a, rules_.types[b].hotkey);
            sec.actions.push_back(a);
        }
        pushSection(s, sec);
    }
    if (!t0.abilities.empty()) {
        UiSection sec{tr("ui.abilities"), "grid", {}};
        for (size_t i = 0; i < t0.abilities.size(); ++i) {
            const AbilityDef& ab = t0.abilities[i];
            UiAction a;
            applyCardSlot(a, ab.cardSlot);
            a.label = ab.name;
            if (ab.aura) {
                a.tip = tr("card.aura", Args().str("name", ab.name));
                a.enabled = false;
                a.id = addAction([] {}, false);
                sec.actions.push_back(a);
                continue;
            }
            if (ab.energyCost > Real{}) a.cost = tr("card.energy_cost", Args().num("count", ab.energyCost.toInt()));
            a.enabled = mod().canCast(*sim_, e0, int(i));
            a.active = mode_ == Mode::Ability && abilityIndex_ == int(i);
            const bool instant = ab.target == TargetKind::None || ab.target == TargetKind::Self;
            a.id = addAction(instant ? simple(kCmdAbility, selection_, int64_t(i)) : std::function<void()>([this, i] { mode_ = Mode::Ability; abilityIndex_ = int(i); }), a.enabled);
            sec.actions.push_back(a);
        }
        if (!sec.actions.empty()) pushSection(s, sec);
    }
    if (auto* prod = w.tryGet<Production>(e0); prod && !(w.get<Unit>(e0).flags & kUnitUnderConstruction)) {
        UiSection sec{tr("ui.production"), "grid", {}};
        if (prod->ready != kNoType) {
            UiAction a;
            a.label = tr("card.place", Args().str("name", rules_.types[prod->ready].name));
            a.active = mode_ == Mode::Place && placeProducer_ == e0;
            uint16_t ready = prod->ready;
            a.id = addAction([this, ready, e0] { mode_ = Mode::Place; placeType_ = ready; placeProducer_ = e0; });
            sec.actions.push_back(a);
        }
        if (t0.chargesMax > 0) s.selInfo.push_back(tr("card.charges", Args().num("count", prod->charges).num("max", t0.chargesMax)));
        for (uint16_t p : t0.produces) {
            UiAction a;
            a.label = rules_.types[p].name; a.cost = costText(p);
            a.enabled = mod().canTrain(*sim_, human_, p);
            if (!a.enabled) a.tip = reqText(rules_.types[p].requires_);
            a.id = addAction([this, p, e0] {
                World& ww = sim_->world();
                if (!ww.alive(e0) || !ww.has<Unit>(e0)) return;
                // queue on the least busy producer of the same type in the selection
                Entity best = e0; size_t bestQ = SIZE_MAX;
                for (Entity e : selection_)
                    if (ww.alive(e) && ww.has<Unit>(e) && ww.get<Unit>(e).type == ww.get<Unit>(e0).type)
                        if (auto* pp = ww.tryGet<Production>(e); pp && pp->queue.size() < bestQ) { bestQ = pp->queue.size(); best = e; }
                Command c; c.type = kCmdTrain; c.param = p; c.units = {best};
                issue(c);
            }, a.enabled);
            applyCardSlot(a, rules_.types[p].cardSlot);
            bindCardKey(a, rules_.types[p].hotkey);
            sec.actions.push_back(a);
        }
        const auto& eco = sideEconomy(sim_->world(), human_);
        for (uint16_t k : t0.researches) {
            const TechDef& tech = rules_.techs[k];
            if (eco.researched[k]) continue;
            UiAction a;
            a.label = tr("card.research", Args().str("name", tech.name));
            for (auto& c : tech.cost) a.cost += (a.cost.empty() ? "" : "  ") + std::to_string(c.value.toInt()) + " " + rules_.resources[c.res].name;
            a.enabled = !eco.researching[k] && mod().requirementsMet(*sim_, human_, tech.requires_);
            if (!a.enabled && !eco.researching[k]) a.tip = reqText(tech.requires_);
            a.id = addAction(simple(kCmdResearch, {e0}, k), a.enabled);
            applyCardSlot(a, tech.cardSlot);
            bindCardKey(a, tech.hotkey);
            sec.actions.push_back(a);
        }
        for (uint16_t up : t0.upgrades) {
            UiAction a;
            a.label = tr("card.upgrade", Args().str("name", rules_.types[up].name)); a.cost = costText(up);
            a.id = addAction(simple(kCmdUpgrade, {e0}, up));
            applyCardSlot(a, rules_.types[up].cardSlot);
            bindCardKey(a, rules_.types[up].hotkey);
            sec.actions.push_back(a);
        }
        if (!t0.produces.empty()) {
            UiAction a;
            applyCardSlot(a, manifest_["commandCard"]["buttons"]["card.rally"]);
            a.label = tr("card.rally"); a.active = mode_ == Mode::Rally;
            a.id = addAction([this] { mode_ = Mode::Rally; });
            sec.actions.push_back(a);
        }
        if (!sec.actions.empty()) pushSection(s, sec);
        if (!prod->queue.empty()) {
            UiSection q{tr("ui.queue"), "queue", {}};
            for (size_t i = 0; i < prod->queue.size(); ++i) {
                const ProdItem& it = prod->queue[i];
                UiAction a;
                a.label = it.item >= 0 ? rules_.types[size_t(it.item)].name : rules_.techs[size_t(~it.item)].name;
                if (i == 0 || t0.chargesMax > 0) a.progress = float(std::clamp(it.progress.toDouble(), 0.0, 1.0));
                a.id = addAction(simple(kCmdCancelTrain, {e0}, int64_t(i)));
                q.actions.push_back(a);
            }
            pushSection(s, q);
        }
    }
    UiSection special{"", "row", {}};
    auto addSpecial = [&](const char* key, std::function<void()> fn) {
        UiAction a; applyCardSlot(a, manifest_["commandCard"]["buttons"][key]);
        a.label = tr(key); a.id = addAction(std::move(fn)); special.actions.push_back(a);
    };
    if (t0.structure && t0.sellable && !w.has<Construction>(e0)) addSpecial("card.sell", simple(kCmdSell, {e0}));
    if (t0.deploysTo != kNoType) addSpecial("card.deploy", simple(kCmdDeploy, {e0}));
    if (t0.members > 1) {
        s.selInfo.push_back(tr("card.squad", Args().num("alive", mod().membersAlive(*sim_, e0)).num("max", t0.members)));
        addSpecial("card.reinforce", simple(kCmdReinforce, selection_));
    }
    if (auto* h = w.tryGet<Hero>(e0)) s.selInfo.push_back(tr("card.hero", Args().num("level", h->level).num("xp", h->xp.toInt())));
    if (t0.maxEnergy > Real{}) s.selInfo.push_back(tr("card.energy", Args().num("energy", w.get<Unit>(e0).energy.toInt()).num("max", t0.maxEnergy.toInt())));
    if (w.has<Construction>(e0)) addSpecial("card.cancel_build", simple(kCmdCancelTrain, {e0}));
    if (!special.actions.empty()) pushSection(s, special);
    buildToolCard(s);
}

void GameClient::buildOverlays(UiState& s) {
    const float k = platform::dpiScale(); // logical points -> context (framebuffer) pixels
    if (boxing_ && std::hypot(mouseX_ - downX_, mouseY_ - downY_) > 6) {
        const float x0 = std::min(downX_, mouseX_), y0 = std::min(downY_, mouseY_);
        s.boxStyle = fmt("left: %.0fpx; top: %.0fpx; width: %.0fpx; height: %.0fpx;", x0 * k, y0 * k,
                         std::abs(mouseX_ - downX_) * k, std::abs(mouseY_ - downY_) * k);
    }
    for(const auto& counter:game::worldCounters(game::triggerState(sim_->world()).vars,manifest_["worldCounters"])) {
        render::float2 point;
        const float w=float(platform::windowWidth()),h=float(platform::windowHeight());
        if(!cam_.worldToScreen(counter.position,w,h,point)||point.x<0||point.y<0||point.x>=w||point.y>=h)continue;
        UiItem row;row.text=std::to_string(counter.value);
        row.style=fmt("left: %.1fpx; top: %.1fpx; width: %.1fpx;",(point.x-32)*k,(point.y-14)*k,64*k);
        s.worldCounters.push_back(std::move(row));
    }
    if(regionSwipe_->enabled) {
        entityActions_->refresh(*sim_,mod(),spectator_?0:human_,manifest_["entityActionControls"]);
        for(const auto& box:entityActions_->screen(cam_,float(platform::windowWidth()),float(platform::windowHeight()))){
            const auto& item=entityActions_->items()[box.index];UiItem row;
            row.text=tr(item.label);row.warn=!item.enabled;row.progress=item.progress();
            row.sub=tr("entity_action.price",Args().num("cost",item.cost))+" / "+
                tr(item.remaining>0?"hud.cooldown_seconds":item.enabled?"hud.ready":"entity_action.unavailable",Args().num("seconds",item.remaining));
            row.style=fmt("left: %.1fpx; top: %.1fpx; width: %.1fpx; height: %.1fpx;",box.x*k,box.y*k,box.w*k,box.h*k);
            s.entityActions.push_back(std::move(row));
        }
        const auto color=GameView::playerColor(human_);
        for(auto q:regionSwipe_->controlFlags(cam_,float(platform::windowWidth()),float(platform::windowHeight()))){
            s.lines.push_back(fmt("left: %.1fpx; top: %.1fpx; width: %.1fpx; height: %.1fpx; background-color: #f5f5eb; border: 1px #142332;",(q.x-1)*k,(q.y-26)*k,2*k,26*k));
            s.lines.push_back(fmt("left: %.1fpx; top: %.1fpx; width: %.1fpx; height: %.1fpx; background-color: rgb(%d,%d,%d); border: 1px white; border-radius: 2px;",(q.x+1)*k,(q.y-25)*k,19*k,13*k,int(color.x*255),int(color.y*255),int(color.z*255)));
        }
        const auto strokes=regionSwipe_->strokes(cam_,float(platform::windowWidth()),float(platform::windowHeight()),time_,[&](float x,float z){return view_->heightAt(mod().state(*sim_).grid,x,z);});
        for(int layer=0;layer<2;++layer)for(const auto& stroke:strokes){
            if(stroke.shadow!=(layer==0))continue;
            const bool pass=layer==1;
            auto a=stroke.a,b=stroke.b;float dx=(b.x-a.x)*k,dy=(b.y-a.y)*k,width=stroke.width*k;
            const float light=.35f+.65f*stroke.highlight,tint=1-light;
            const int red=pass?int((light+tint*color.x)*255):18,green=pass?int((light+tint*color.y)*255):31,blue=pass?int((light+tint*color.z)*255):46;
            s.lines.push_back(fmt("left: %.1fpx; top: %.1fpx; width: %.1fpx; height: %.1fpx; margin-top: %.1fpx; border-radius: %.1fpx; background-color: rgb(%d,%d,%d); opacity: %.3f; transform: rotate(%.2fdeg);",a.x*k,a.y*k,std::max(.5f,std::hypot(dx,dy)),width,-width*.5f,stroke.shadow?0:width*.5f,red,green,blue,stroke.alpha,std::atan2(dy,dx)*57.29578f));
        }
        for(const auto& u:regionSwipe_->accepted()){
            float2 q;if(cam_.worldToScreen({float(u.x.toDouble()),.12f,float(u.z.toDouble())},float(platform::windowWidth()),float(platform::windowHeight()),q))
                s.lines.push_back(fmt("left: %.1fpx; top: %.1fpx; width: %.1fpx; height: %.1fpx; margin-top: 0px; border: 2px #64ebffff; border-radius: %.1fpx; background-color: #46dcff40;",(q.x-7)*k,(q.y-7)*k,14*k,14*k,9*k));
        }
        for(const auto& u:regionSwipe_->preview()){
            float2 q;if(cam_.worldToScreen({float(u.x.toDouble()),.12f,float(u.z.toDouble())},float(platform::windowWidth()),float(platform::windowHeight()),q))
                s.lines.push_back(fmt("left: %.1fpx; top: %.1fpx; width: %.1fpx; height: %.1fpx; margin-top: 0px; border: 2px #fff5aaff; border-radius: %.1fpx; background-color: #ffe67840;",(q.x-7)*k,(q.y-7)*k,14*k,14*k,9*k));
        }
        if(regionSwipe_->dragging) {
            const bool valid=regionSwipe_->valid();
            s.dispatchCount=valid?std::to_string(regionSwipe_->count()):"—";
            s.dispatchCaption=tr(valid?"controls.region_send":"controls.region_invalid");
            s.dispatchRatio=std::to_string(regionSwipe_->previewRatio())+"%";
            const float x=std::clamp(mouseX_+22,8.0f,std::max(8.0f,float(platform::windowWidth())-204));
            const float y=std::clamp(mouseY_-102,8.0f,std::max(8.0f,float(platform::windowHeight())-94));
            s.dispatchStyle=fmt("left: %.0fpx; top: %.0fpx; color: %s;",x*k,y*k,!valid?"#ff9a90":regionSwipe_->favorable()?"#83e5ee":"#ffd58a");
        }
    }
    if (sendDrag_) {
        for (Entity e : selection_) {
            auto* t = sim_->world().tryGet<Transform>(e);
            float2 a;
            if (!t || !cam_.worldToScreen({float(t->pos.x.toDouble()), 0.5f, float(t->pos.z.toDouble())}, platform::windowWidth(), platform::windowHeight(), a))
                continue;
            const float dx = (mouseX_ - a.x) * k, dy = (mouseY_ - a.y) * k;
            s.lines.push_back(fmt("left: %.1fpx; top: %.1fpx; width: %.1fpx; transform: rotate(%.2fdeg);", a.x * k, a.y * k,
                                  std::hypot(dx, dy), std::atan2(dy, dx) * 57.29578f));
        }
    }
    if (screen_ == Screen::Playing && possessedUnit().valid() && mode_ == Mode::Normal) {
        s.modeHint = tr("mode.possessed");
    }
    if (mode_ != Mode::Normal && screen_ == Screen::Playing) {
        std::string th = toolHint();
        if (th.empty()) th = scriptCommandHint();
        s.modeHint = !th.empty() ? th : tr(mode_ == Mode::Move ? "mode.move" : mode_ == Mode::AttackMove ? "mode.attack" : mode_ == Mode::Patrol ? "mode.patrol"
                      : mode_ == Mode::Rally ? "mode.rally" : mode_ == Mode::Ability ? "mode.ability"
                      : mode_ == Mode::Claim ? "mode.claim" : "mode.place");
    }
    if (!s.modeHint.empty()) {
        const float width = platform::windowWidth(), height = platform::windowHeight();
        const bool placeLeft = mouseX_ > width * .5f, placeAbove = mouseY_ > height * .5f;
        const float dx = placeLeft ? width - mouseX_ : mouseX_;
        const float dy = placeAbove ? height - mouseY_ : mouseY_;
        const float hintWidth = std::min(320.f, width * .4f) * k;
        if (campaignCamera_ && mode_ == Mode::Normal) {
            s.hintStyle = fmt("left: %.0fpx; bottom: 55dp; width: %.0fpx; text-align: center;",
                              (width * k - hintWidth) * .5f, hintWidth);
        } else {
            float offset = (dy + 8) * k;
            // Keep the entire background clear of the score, including before
            // the first pointer motion and when the bar wraps in translation.
            if (!placeAbove && hudDoc_) {
                if (auto* bar = hudDoc_->GetElementById("topbar"); bar && bar->IsVisible(true)) {
                    const auto origin = bar->GetAbsoluteOffset(Rml::BoxArea::Border);
                    const auto size = bar->GetBox().GetSize(Rml::BoxArea::Border);
                    const float below = origin.y + size.y + 4 * k;
                    if (below < height * k * .5f) offset = std::max(offset, below);
                }
            }
            s.hintStyle = fmt("%s: %.0fpx; %s: %.0fpx; width: %.0fpx;", placeLeft ? "right" : "left",
                              (dx + 12) * k, placeAbove ? "bottom" : "top", offset, hintWidth);
        }
    }
}

} // namespace aiverse::client
