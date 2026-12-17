#pragma once
// Client UI shortcut. Its owner remains active over menus independently of the gameplay asset.
#include "engine/platform/EnhancedInputAdapter.h"
#include <stdexcept>

namespace aiverse::client {
class UiDebuggerInput {
public:
    static constexpr const char* context = "UI.Debugger";
    static constexpr const char* action = "UI.ToggleDebugger";
    static constexpr std::uint64_t mapping = 1;

    UiDebuggerInput() {
        using namespace lib::gameplay::inputflow;
        InputContext keys{context};
        keys.bind(action, {Device::Keyboard, int(platform::Key::F8)}, {}, {Trigger::pressed()});
        keys.mappings.back().id = mapping;
        if (!flow_.defineAction({action, ValueType::Boolean}) ||
            !flow_.registerContext(std::move(keys)) || !flow_.activateContext(context))
            throw std::logic_error("UI.Debugger context");
    }
    UiDebuggerInput(const UiDebuggerInput&) = delete;
    UiDebuggerInput& operator=(const UiDebuggerInput&) = delete;
    auto& system() { return flow_; }

    struct Result { bool toggle = false, consumed = false; };
    Result route(const platform::Event& e, bool allowed) {
        using E = platform::EventType;
        if (e.type == E::FocusLost || e.type == E::FocusGained) focused_ = e.type == E::FocusGained;
        if (!allowed || !focused_) {
            if (e.type == E::FocusLost || e.type == E::KeyDown || e.type == E::KeyUp) {
                captured_ = platform::Key::Unknown;
                adapter_.focusLost();
                flow_.update(0);
            }
            return {};
        }
        if (e.type != E::KeyDown && e.type != E::KeyUp) return {};
        const bool captured = captured_ != platform::Key::Unknown && captured_ == e.key;
        if (e.type == E::KeyDown && e.repeat) return {false, captured};
        adapter_.onEvent(e);
        for (const auto& event : flow_.update(0)) {
            if (event.action == action && event.phase == lib::gameplay::inputflow::Phase::Triggered) {
                captured_ = e.key;
                return {true, true};
            }
        }
        if (e.type == E::KeyUp && captured) captured_ = platform::Key::Unknown;
        return {false, captured};
    }
private:
    lib::gameplay::inputflow::InputFlow flow_;
    platform::InputFlowAdapter adapter_{flow_};
    platform::Key captured_ = platform::Key::Unknown;
    bool focused_ = true;
};
} // namespace aiverse::client
