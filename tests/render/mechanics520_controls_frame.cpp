// Actual hosted client, stock RmlUi HUD and ordinary platform input on Metal.
#include "apps/client/GameClient.h"
#include "engine/render/RenderTargetPool.h"
#include <RmlUi/Core.h>
#include <stdexcept>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <aiverselib/mechanics/project/ProjectActions.h>
#include <aiverselib/mechanics/project/PhysicsActions.h>
using namespace aiverse;
namespace {
void require(bool ok, const char* why) {
    if (!ok)
        throw std::runtime_error(why);
}
Rml::Element* element(const char* selector) {
    auto* context = Rml::GetContext("main");
    if (!context)
        return nullptr;
    for (int i = 0; i < context->GetNumDocuments(); ++i)
        if (context->GetDocument(i)->IsVisible())
            if (auto* e = context->GetDocument(i)->QuerySelector(selector); e && e->IsVisible(true))
                return e;
    return nullptr;
}
Rml::Element* button(const char* text) {
    auto* context = Rml::GetContext("main");
    if (!context)
        return nullptr;
    for (int i = 0; i < context->GetNumDocuments(); ++i) {
        if (!context->GetDocument(i)->IsVisible())
            continue;
        Rml::ElementList buttons;
        context->GetDocument(i)->QuerySelectorAll(buttons, "button");
        for (auto* e : buttons)
            if (e->IsVisible(true) && e->GetInnerRML().find(text) != std::string::npos)
                return e;
    }
    return nullptr;
}
} // namespace
int aiverseMain(int argc, char** argv) {
    require(argc == 4 || argc == 5, "usage: mechanics520_controls_frame PROJECT ENGINE_ASSETS mouse|touch [en|ru]");
    const std::string lang = argc == 5 ? argv[4] : "en";
    require(lang == "en" || lang == "ru", "unknown language");
    const bool ru = lang == "ru";
    require(std::string(argv[3]) == "mouse" || std::string(argv[3]) == "touch", "unknown pointer mode");
    client::GameClient client;
    render::CameraRenderTargetPool targets;
    platform::HostedView hosted;
    hosted.width = hosted.fbWidth = 1440;
    hosted.height = hosted.fbHeight = 880;
    hosted.touch = std::string(argv[3]) == "touch";
    hosted.contentRoot = argv[1];
    hosted.engineAssets = argv[2];
    gfx::Device* device = nullptr;
    int frames = 0, ready = 0, stage = 0;
    bool failed = false, done = false;
    auto click = [&](float x, float y) {
        platform::Event e;
        e.x = x;
        e.y = y;
        e.type = platform::EventType::MouseMove;
        client.event(e);
        e.type = platform::EventType::MouseDown;
        e.button = 0;
        client.event(e);
        e.type = platform::EventType::MouseUp;
        client.event(e);
    };
    auto tap = [&](float x, float y) {
        platform::Event e;
        e.x = x;
        e.y = y;
        e.touchId = 17;
        e.type = platform::EventType::TouchBegin;
        client.event(e);
        e.type = platform::EventType::TouchEnd;
        client.event(e);
    };
    platform::AppConfig app;
    app.title = "Client controls acceptance";
    app.width = 1440;
    app.height = 880;
    app.highDpi = false;
    platform::AppCallbacks cb;
    cb.init = [&](gfx::Device& d) {
        device = &d;
        platform::setHostedView(&hosted);
        try {
            require(targets.init(d), "target pool init");
            client.forceLanguage(lang);
            client.init(d);
            require(client.errorText().empty(), client.errorText().c_str());
            client.autostart(0);
        } catch (const std::exception& e) {
            std::cerr << e.what() << '\n';
            failed = true;
        }
        platform::setHostedView(nullptr);
    };
    cb.frame = [&](gfx::Device& d, double) {
        if (failed || done) {
            platform::requestQuit();
            return;
        }
        platform::setHostedView(&hosted);
        try {
            require(++frames < 1200, "client acceptance timeout");
            const auto* target = targets.acquire(1, 1440, 880);
            require(target, "target allocation");
            client.setHostTarget(target->color, target->depth, 1440, 880);
            client.frame(d, 1.0 / 60);
            require(client.errorText().empty(), client.errorText().c_str());
            if (!client.inMatch()) {
                platform::setHostedView(nullptr);
                return;
            }
            if (++ready % 12) {
                platform::setHostedView(nullptr);
                return;
            }
            using namespace aiverse::lib::mechanics::authoring;
            auto group = [&](bool save) {
                platform::Event e;
                e.type = platform::EventType::KeyDown;
                e.key = platform::Key::Num1;
                e.mods = save ? platform::kModCtrl : 0;
                client.event(e);
                e.type = platform::EventType::KeyUp;
                client.event(e);
            };
            auto& sim = *client.simulation();
            const auto& w = sim.world();
            const auto ids = game::mapPlaced(w);
            const auto runner = ids.at(0), witness = ids.at(1), stand = ids.at(2), panel = ids.at(3),
                       gate = ids.at(5);
            auto worldPress = [&](int x, int y) {
                if (hosted.touch)
                    tap(x, y);
                else
                    click(x, y);
            };
            auto press = [&](const char* text) {
                auto* b = button(text);
                if (!b)
                    std::cerr << "Missing button " << text << std::endl;
                require(b, "real HUD button");
                auto p = b->GetAbsoluteOffset(Rml::BoxArea::Border);
                auto size = b->GetBox().GetSize(Rml::BoxArea::Border);
                require(size.x > 0 && size.y > 0 && !b->IsClassSet("disabled"), "enabled button");
                worldPress(p.x + size.x / 2, p.y + size.y / 2);
            };
            auto armed = [&](const char* text) {
                auto* h = element("#modehint");
                require(h && h->GetInnerRML().find(text) != std::string::npos, "active targeting hint");
            };
            auto last = [&](const char* name, Entity source, Entity unit = kNullEntity) {
                const auto& history = sim.executedCommands();
                require(!history.empty(), "expected a command");
                const auto& c = history.back();
                const auto* receipt = w.tryGetConst<ActionCursor>(sim.playerEntity(1));
                const auto& defs = game::scriptCommands(w);
                const auto index = game::scriptCommandIndex(defs, name);
                bool ok = c.type == game::kCmdScript && index >= 0 && c.param == index && c.player == 1 &&
                          c.units.size() == 1 && c.units[0] == source && receipt && receipt->accepted &&
                          receipt->tick == c.tick && receipt->sequence == c.seq;
                if (unit.valid())
                    ok = ok && c.args.size() == 1 && c.args[0] == int64_t(unit.packed());
                require(ok, "command route or receipt mismatch");
            };
            // Screen-space fixture calibrated with view.to_screen on the fixed
            // Workshop camera. Only the input events reach the client's picker.
            auto point = [&](Entity e) {
                auto* t = w.tryGetConst<Transform>(e);
                require(t, "missing Transform");
                const double dx = t->pos.x.toDouble() - 4., dz = t->pos.z.toDouble() - 4.;
                worldPress(int(143.5 + 60.5 * dx + 23.2 * dz), int(398.5 - 17.2 * dx + 44.9 * dz));
            };
            switch (stage++) {
            case 0: point(runner); break;
            case 1:
                require(button(ru ? "Записать путь" : "Record move"), "Runner selected");
                group(true);
                press(ru ? "Разделить урон" : "Share damage");
                break;
            case 2:
                last("nexus_pulse", runner);
                require(w.tryGetConst<game::Unit>(runner)->hp == 85_fx &&
                            w.tryGetConst<game::Unit>(witness)->hp == 95_fx,
                        "shared damage");
                press(ru ? "Надеть запретную вещь" : "Equip forbidden item");
                break;
            case 3:
                last("oath_equip", runner);
                require(w.tryGetConst<game::Unit>(runner)->hp == 75_fx, "vow cost");
                press(ru ? "Опросить свидетеля" : "Interview witness");
                break;
            case 4:
                armed(ru ? "Опросить свидетеля" : "Interview witness");
                point(witness);
                break;
            case 5:
                last("forensics_interview", runner, witness);
                press(ru ? "Изучить знак" : "Learn gate sign");
                break;
            case 6:
                armed(ru ? "Изучить знак" : "Learn gate sign");
                point(gate);
                break;
            case 7:
                last("glyph_learn", runner, gate);
                press(ru ? "Сказать фразу" : "Speak gate phrase");
                break;
            case 8:
                armed(ru ? "Сказать фразу" : "Speak gate phrase");
                point(gate);
                break;
            case 9:
                last("glyph_toggle", runner, gate);
                point(stand);
                break;
            case 10:
                require(!button(ru ? "Разделить урон" : "Share damage"), "stale card");
                press(ru ? "Закрепить тень" : "Pin shadow");
                break;
            case 11:
                armed(ru ? "Закрепить тень" : "Pin shadow");
                point(runner);
                break;
            case 12:
                last("umbra_pin", stand, runner);
                require(w.tryGetConst<ShadowHold>(stand)->target == runner, "pin");
                press(ru ? "Отпустить тень" : "Release shadow");
                break;
            case 13:
                last("umbra_release", stand);
                press(ru ? "Притянуть магнитом" : "Link magnet");
                break;
            case 14:
                armed(ru ? "Притянуть магнитом" : "Link magnet");
                point(runner);
                break;
            case 15:
                last("polaris_engage", stand, runner);
                require(w.tryGetConst<MagnetGrip>(stand)->target == runner, "grip");
                press(ru ? "Отключить магнит" : "Release magnet");
                break;
            case 16:
                last("polaris_release", stand);
                press(ru ? "Включить резонатор" : "Drive resonator");
                break;
            case 17:
                last("resonance_drive", stand);
                require(sim.executedCommands().back().args.at(0) == 160, "drive frequency");
                press(ru ? "Выключить резонатор" : "Stop resonator");
                break;
            case 18:
                last("resonance_stop", stand);
                point(runner);
                break;
            case 19: press(ru ? "Записать путь" : "Record move"); break;
            case 20:
                armed(ru ? "Записать путь" : "Record move");
                worldPress(206, 381);
                break;
            case 21:
                last("chronos_move", runner);
                require(sim.executedCommands().back().args.size() == 2, "ground point");
                break;
            case 22: break;
            case 23: press(ru ? "Повторить путь" : "Replay move"); break;
            case 24:
                last("chronos_echo", runner);
                point(panel);
                break;
            case 25: press(ru ? "Сломать панель" : "Break panel"); break;
            case 26:
                last("palimpsest_break", panel);
                press(ru ? "Отодвинуть" : "Place farther");
                break;
            case 27:
                last("parallax_far", panel);
                press(ru ? "Вернуть панель" : "Restore panel");
                break;
            case 28:
                last("palimpsest_restore", panel);
                press(ru ? "Придвинуть" : "Place nearer");
                break;
            // RmlUi also emits a double-click for this pair. It must not issue a third command.
            case 29:
                last("parallax_near", panel);
                press(ru ? "Переключить шов" : "Toggle seam");
                break;
            case 30:
                last("fold_toggle", panel);
                require(sim.executedCommands().size() == 18, "first toggle count");
                break;
            case 31: press(ru ? "Переключить шов" : "Toggle seam"); break;
            case 32:
                last("fold_toggle", panel);
                require(sim.executedCommands().size() == 19, "duplicate toggle");
                point(witness);
                break;
            case 33: press(ru ? "Перейти через шов" : "Cross seam"); break;
            case 34:
                armed(ru ? "Перейти через шов" : "Cross seam");
                point(panel);
                break;
            case 35:
                last("fold_cross", witness, panel);
                require(w.tryGetConst<Transform>(witness)->pos.x > 19_fx, "witness crossing");
                require(sim.executedCommands().size() == 20, "duplicate command");
                point(stand);
                break;
            case 36: press(ru ? "Притянуть магнитом" : "Link magnet"); break;
            case 37:
                armed(ru ? "Притянуть магнитом" : "Link magnet");
                point(ids.at(4));
                break;
            case 38:
                require(!element("#modehint") && sim.executedCommands().size() == 20, "foreign target");
                press(ru ? "Притянуть магнитом" : "Link magnet");
                break;
            case 39: {
                armed(ru ? "Притянуть магнитом" : "Link magnet");
                platform::Event e;
                e.type = platform::EventType::FocusLost;
                client.event(e);
                e.type = platform::EventType::FocusGained;
                client.event(e);
                break;
            }
            case 40:
                require(!element("#modehint"), "focus did not cancel");
                point(runner);
                break;
            case 41:
                require(sim.executedCommands().size() == 20 && button(ru ? "Записать путь" : "Record move"), "cancel leaked");
                if (hosted.touch) {
                    done = true;
                    break;
                }
                point(stand);
                break;
            case 42: press(ru ? "Закрепить тень" : "Pin shadow"); break;
            case 43:
                armed(ru ? "Закрепить тень" : "Pin shadow");
                group(false);
                break;
            case 44:
                require(button(ru ? "Разделить урон" : "Share damage"), "selected Runner from group");
                require(!element("#modehint"), "stale targeting hint");
                point(stand);
                break;
            case 45:
                require(button(ru ? "Закрепить тень" : "Pin shadow"), "first click selects the stand after cancellation");
                require(sim.executedCommands().size() == 20, "stale targeting dispatched");
                // Moving into the top edge can scroll the camera. Do this only
                // after the fixed-view picking checks are complete.
                press(ru ? "Закрепить тень" : "Pin shadow");
                {
                    platform::Event move;
                    move.type = platform::EventType::MouseMove;
                    move.x = hosted.width / 2;
                    move.y = 1;
                    client.event(move);
                }
                break;
            case 46: {
                armed(ru ? "Закрепить тень" : "Pin shadow");
                auto* bar = element("#topbar");
                require(bar, "scoreboard");
                const auto edge = Rml::BoxArea::Border;
                const float bottom = bar->GetAbsoluteOffset(edge).y + bar->GetBox().GetSize(edge).y;
                require(element("#modehint")->GetAbsoluteOffset(edge).y >= bottom, "hint over score");
                done = true;
            }
                break;
            }
            if (done)
                std::cout << "Workshop HUD: 19 cards, 20 accepted, focus reset, "
                          << (hosted.touch ? "touch" : "mouse") << " passed\n";
        } catch (const std::exception& e) {
            std::cerr << "stage " << stage << ": " << e.what() << '\n';
            failed = true;
        }
        platform::setHostedView(nullptr);
    };
    cb.shutdown = [&] {
        platform::setHostedView(&hosted);
        if (device && device->waitForResourceIdle()) {
            client.shutdown();
            targets.shutdownAfterGpuIdle();
        } else
            failed = true;
        platform::setHostedView(nullptr);
        if (failed || !done) {
            std::fflush(nullptr);
            std::exit(1);
        }
    };
    platform::run(app, cb);
    return failed || !done ? 1 : 0;
}
