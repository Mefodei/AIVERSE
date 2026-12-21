// AIVerse InputFlow: shared, presentation-side semantic RTS shortcuts. Input rules are independent of ECS and Commands.
// The UI owns text/modal capture; no raw key state may enter the deterministic simulation.
#pragma once
#include "engine/platform/input/InputFlowCore.h"
#include "engine/platform/Platform.h"
#include "engine/platform/InputFlow.h"
#include <algorithm>
#include <string>
#include <vector>

namespace aiverse::client {
namespace ei = aiverse::lib::gameplay::inputflow;

class ClientInputRouting {
public:
    ClientInputRouting() {
        const auto preset=platform::inputflow_presets::unitsReference();
        for(const auto& action:preset.actions) input_.defineAction(action);
        for(const auto& item:preset.contexts){
            input_.registerContext(item.context);
            if(item.active) input_.activateContext(item.context.name,item.priority);
        }
    }

    ei::InputFlow& system() { return input_; }
    const ei::InputFlow& system() const { return input_; }

    // The HUD supplies defaults from the rules. Register each once, so an
    // authored Action or a runtime rebind survives a page or selection change.
    // These mappings do not consume controls. Only a visible, eligible card
    // can take priority over other triggered Actions in the client.
    void bindCardDefault(const std::string& action, ei::Control control, ei::Trigger trigger) {
        if (input_.actionDefinition(action)) return;
        ei::MappingContext cards{"Units.CommandCards"};
        const auto* existing = input_.context(cards.name);
        const bool install = !existing;
        if (existing) cards = *existing;
        if (!input_.defineAction({action, ei::ValueType::Boolean})) return;
        cards.bind(action, control, {}, {trigger}, false);
        if (input_.registerContext(cards) && install) input_.activateContext(cards.name, 90);
    }
    static std::string cardSlot(platform::Key key) {
        return "Card.Slot." + std::to_string(int(key));
    }
    static bool fired(const std::vector<std::string>& actions, const std::string& name) {
        return std::find(actions.begin(), actions.end(), name) != actions.end();
    }
    void bindCardTouch() {
        bindCardDefault("Card.TouchConfirm", {ei::Device::Touch, 0, 0}, ei::Trigger::released());
    }
    bool confirmCard(const std::vector<std::string>& actions, platform::EventType type) const {
        if (!focused_) return false;
        return (type == platform::EventType::MouseDown && fired(actions, "Select")) ||
               (type == platform::EventType::TouchEnd && fired(actions, "Card.TouchConfirm"));
    }
    // Called even if a cutscene or loading overlay takes the event.
    bool cancelCard(platform::EventType type) {
        if (type == platform::EventType::FocusLost) { focused_ = false; reset(); }
        if (type == platform::EventType::FocusGained) focused_ = true;
        return !focused_ || type == platform::EventType::TouchCancel;
    }
    bool focused() const { return focused_; }

    // Call for every platform Event *after* UI capture is resolved; pass false for menus,
    // modal UI and text fields. A captured key is never left held when the UI takes focus.
    std::vector<std::string> onEvent(const platform::Event& e,bool gameplayAllowed) {
        if(e.type==platform::EventType::FocusLost) {
            adapter_.focusLost();
            return {};
        }
        if(!gameplayAllowed) {
            // A pointer over RmlUi must not clear an unrelated held keyboard
            // camera Action. Full FocusLost/modal lifecycle is handled above
            // and by GameClient::frame for text capture.
            switch(e.type) {
            case platform::EventType::KeyDown:case platform::EventType::KeyUp:
                adapter_.cancelKeyboard();break;
            case platform::EventType::MouseDown:case platform::EventType::MouseUp:
            case platform::EventType::MouseMove:case platform::EventType::MouseWheel:
                adapter_.cancelPointer();break;
            case platform::EventType::TouchBegin:case platform::EventType::TouchMove:
            case platform::EventType::TouchEnd:case platform::EventType::TouchCancel:
                adapter_.cancelTouch();break;
            default:break;
            }
            input_.update(0.0f); // settle canceled states without dispatching gameplay
            return {};
        }
        // Route all pointer/keyboard events after UI capture so authored semantic
        // actions can rebind clicks and zoom without altering selection gestures.
        adapter_.onEvent(e);
        std::vector<std::string> actions;
        for(const auto& event:input_.update(0.0f))
            if(event.phase==ei::Phase::Triggered)actions.push_back(event.action);
        return actions;
    }
    // Advance time-based Hold/Pulse/DoubleTap triggers once per presentation frame.
    // The adapter handles OS events immediately; only time advances here.
    std::vector<std::string> advance(float dt) {
        std::vector<std::string> actions;
        for(const auto& event:input_.update(dt))
            if(event.phase==ei::Phase::Triggered)actions.push_back(event.action);
        return actions;
    }
    // A script-defined hotkey takes precedence over generic input Actions.
    // Suppressing its held physical control also prevents later Hold/Pulse.
    void suppressKey(platform::Key key) {
        if(key==platform::Key::Unknown)return;
        input_.setControl({ei::Device::Keyboard,int(key)},0);
        input_.update(0.0f);
    }
    // Top-down possession is a higher-priority, optional context.
    // Omitted actions stay unbound in complete project assets.
    void setDirectControlEnabled(bool enabled) {
        for(const char* context:{"Units.DirectControl","Units.DirectControlAbilities"}) {
            if(!input_.context(context))continue;
            if(enabled && !input_.isContextActive(context))
                input_.activateContext(context,100);
            else if(!enabled && input_.isContextActive(context))
                input_.deactivateContext(context);
        }
    }
    void setPlanetEnabled(bool enabled) { setOptionalContext("Units.Planet",enabled,80); }
    void setPossessionEnabled(bool enabled) { setOptionalContext("Units.Possession",enabled,100); }

    // The world may still need pointer coordinates/drag sequences, but the
    // initiating physical mouse button must respect project-owned Select and
    // Command Action mappings. Return -1 when an unassigned button is pressed.
    int logicalMouseButton(int physical) const {
        const auto* ctx=input_.context("Units.Pointer");
        if(!ctx || !input_.isContextActive("Units.Pointer"))return -1;
        bool select=false,command=false,drag=false;
        for(const auto& mapping:ctx->mappings) {
            if(mapping.control.device!=ei::Device::MouseButton ||
               mapping.control.code!=physical || mapping.control.deviceIndex!=0)continue;
            if(mapping.action=="Select")select=true;
            if(mapping.action=="Command")command=true;
            if(mapping.action=="CameraDragHold")drag=true;
        }
        if(select)return 0; // explicit tie-break; conflicts() reports duplicates
        if(command)return 1;
        if(drag)return 2;
        return -1;
    }
    void reset() {adapter_.focusLost();}
private:
    void setOptionalContext(const char* name,bool enabled,int priority) {
        if(!input_.context(name))return;
        if(enabled && !input_.isContextActive(name))
            input_.activateContext(name,priority);
        else if(!enabled && input_.isContextActive(name))
            input_.deactivateContext(name);
    }
    bool focused_ = true;
    ei::InputFlow input_;
    platform::InputFlowAdapter adapter_{input_};
};
} // namespace aiverse::client
