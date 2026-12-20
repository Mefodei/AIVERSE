#include "Scene.h"
#include <algorithm>
#include <cstdio>
#include <string_view>

int aiverseMain(int argc, char** argv) {
    using namespace aiverse;
    bool russian = true;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--lang=en") russian = false;
        if (std::string_view(argv[i]) == "--lang=ru") russian = true;
    }

    transmute_demo::Scene scene;
    bool initialized = false;
    platform::AppConfig config;
    config.title = "AIVERSE · TRANSMUTE";
    config.width = 1120;
    config.height = 432;
    config.minWidth = 760;
    config.minHeight = 340;
    platform::AppCallbacks callbacks;
    callbacks.init = [&](gfx::Device& device) {
        initialized = scene.init(device);
        if (!initialized) {
            std::fputs("TRANSMUTE scene initialization failed\n", stderr);
            platform::requestQuit();
        }
    };
    callbacks.event = [&](const platform::Event& event) {
        // Widget activations enter the same InputFlow context as the web host.
        scene.layer.handleEvent(event);
        using Type = platform::EventType;
        if (event.type == Type::FocusLost || event.type == Type::TouchCancel ||
            event.type == Type::QuitRequested) cancelInput();
        if (event.type == Type::QuitRequested) platform::requestQuit();
    };
    callbacks.frame = [&](gfx::Device& device, double dt) {
        if (!initialized) return;
        constexpr float gap = 16, controls = 96, aspect = 0.54f;
        const float width = platform::windowWidth(), height = platform::windowHeight();
        const float panel = std::min((width - 3 * gap) / 2, (height - 2 * gap - controls) / aspect);
        if (panel <= 0) return;
        const float x = (width - 2 * panel - gap) / 2;
        const float y = (height - panel * aspect - controls) / 2;
        scene.frame(device, dt, {x, y, panel}, {x + panel + gap, y, panel}, russian, true);
    };
    callbacks.shutdown = [&] {
        cancelInput();
        scene.layer.shutdown();
    };
    const int result = platform::run(config, callbacks);
    return result || initialized ? result : 1;
}
