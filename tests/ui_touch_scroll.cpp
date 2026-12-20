// Touch scrolling of UI overflow boxes (engine/ui/UiTouchScroll.h, UiLayer): slop, tap vs pan, fling, edges.
#include "engine/ui/UiLayer.h"
#include "engine/ui/UiTouchScroll.h"
#include <RmlUi/Core.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>

using aiverse::ui::TouchScroll;
using aiverse::ui::UiLayer;
namespace platform = aiverse::platform;

namespace {
int failures = 0;
void check(bool ok, const char* name) {
    if (!ok) { std::fprintf(stderr, "FAIL: touch scroll: %s\n", name); ++failures; }
}

// The gesture alone, on an explicit clock.
void gestureTests() {
    {   // below the slop it stays a tap
        TouchScroll g;
        g.begin(0);
        auto d = g.move(3, 4, 0.01);
        check(d.x == 0 && d.y == 0 && g.phase() == TouchScroll::Phase::Pending, "under slop: no motion, still pending");
        check(!g.end(0.02) && g.phase() == TouchScroll::Phase::Idle, "tap release: no fling");
    }
    {   // crossing the slop hands over everything moved so far
        TouchScroll g;
        g.begin(0);
        g.move(0, -5, 0.01);
        auto d = g.move(0, -5, 0.02);
        check(g.panning() && d.y == -10, "slop crossing returns the whole motion");
        d = g.move(0, -2, 0.03);
        check(d.y == -2, "pan follows the finger 1:1");
    }
    {   // a steady flick of 2000 px/s flings at about that speed and travels v / friction
        TouchScroll g;
        g.begin(0);
        double t = 0;
        for (int i = 0; i < 10; ++i) { t += 0.01; g.move(0, -20, t); }
        check(g.end(t + 0.005) && g.flinging(), "flick release flings");
        check(std::abs(g.velocity().y + 2000) < 1, "release velocity from the last 100 ms");
        float total = 0;
        for (int i = 0; i < 600 && g.flinging(); ++i) total += g.step(1.f / 60).y;
        const float expected = -g.flingDistance(2000) + g.config().stopSpeed / g.config().friction;
        check(!g.flinging() && std::abs(total - expected) < 2, "fling distance = v / friction, then it stops");
    }
    {   // frame rate does not change how far a fling goes
        auto glide = [](float dt) {
            TouchScroll g;
            g.begin(0);
            double t = 0;
            for (int i = 0; i < 10; ++i) { t += 0.01; g.move(0, 15, t); }
            g.end(t);
            float total = 0;
            for (int i = 0; i < 5000 && g.flinging(); ++i) total += g.step(dt).y;
            return total;
        };
        check(std::abs(glide(1.f / 30) - glide(1.f / 120)) < 2, "fling distance independent of frame rate");
    }
    {   // a finger that stopped before lifting doesn't fling
        TouchScroll g;
        g.begin(0);
        double t = 0;
        for (int i = 0; i < 10; ++i) { t += 0.01; g.move(0, -20, t); }
        check(!g.end(t + 0.2) && !g.flinging(), "rested finger: no fling");
    }
    {   // the slowest drags just stop; a wild flick is capped
        TouchScroll g;
        g.begin(0);
        double t = 0;
        for (int i = 0; i < 20; ++i) { t += 0.01; g.move(0, -0.6f, t); }
        check(!g.end(t), "slow drag: no fling");
        g.begin(1);
        t = 1;
        for (int i = 0; i < 10; ++i) { t += 0.001; g.move(0, -40, t); }
        check(g.end(t) && std::abs(g.velocity().y) <= g.config().maxFlingSpeed + 0.5f, "fling speed capped");
        check(g.begin(t + 0.01) && g.caughtFling(), "touch during a fast fling catches it");
        check(!g.flinging(), "caught fling stops");
    }
}

void touch(UiLayer& ui, platform::EventType type, float x, float y, int64_t id = 7) {
    platform::Event e;
    e.type = type; e.x = x; e.y = y; e.touchId = id;
    ui.handleEvent(e);
}
void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

// Through UiLayer: InputFlow context, press cancel, fling in update(), edges.
void layerTests(UiLayer& ui) {
    using platform::EventType;
    Rml::Context* c = ui.context();
    int clicks = 0, outside = 0;
    Rml::ElementDocument* d = c->LoadDocumentFromMemory(R"rml(<rml><head><style>
        body { margin: 0; width: 100%; height: 100%; }
        #list { position: absolute; left: 0; top: 0; width: 200px; height: 300px; overflow-y: auto; }
        #list button { display: block; width: 180px; height: 100px; }
        #plain { position: absolute; left: 300px; top: 0; width: 100px; height: 100px; display: block; }
        scrollbarvertical { width: 6px; }
        scrollbarvertical sliderbar { min-height: 10px; }
    </style></head><body>
        <div id="list"><button id="b0"/><button id="b1"/><button id="b2"/><button id="b3"/><button id="b4"/>
        <button id="b5"/><button id="b6"/><button id="b7"/><button id="b8"/><button id="b9"/></div>
        <button id="plain"/>
    </body></rml>)rml", "touch-scroll");
    if (!d) { check(false, "test document"); return; }
    d->Show();
    struct Counter : Rml::EventListener {
        int* n; explicit Counter(int* n) : n(n) {}
        void ProcessEvent(Rml::Event&) override { ++*n; }
    } onList(&clicks), onPlain(&outside);
    for (int i = 0; i < 10; ++i) d->GetElementById("b" + std::to_string(i))->AddEventListener(Rml::EventId::Click, &onList);
    d->GetElementById("plain")->AddEventListener(Rml::EventId::Click, &onPlain);
    ui.update();
    Rml::Element* list = d->GetElementById("list");
    check(list->GetScrollHeight() > list->GetClientHeight(), "list overflows");

    // tap: the button clicks, nothing scrolls
    touch(ui, EventType::TouchBegin, 50, 50); touch(ui, EventType::TouchMove, 52, 53); touch(ui, EventType::TouchEnd, 52, 53);
    check(clicks == 1 && list->GetScrollTop() == 0, "tap clicks the button under the finger");

    // slow drag: the list follows the finger, the press is cancelled, no fling
    touch(ui, EventType::TouchBegin, 50, 250);
    for (int i = 1; i <= 10; ++i) { touch(ui, EventType::TouchMove, 50, 250 - 12.f * i); sleepMs(2); }
    check(ui.touchScrolling(), "drag pans");
    check(std::abs(list->GetScrollTop() - 120) <= 1, "content follows the finger 1:1");
    sleepMs(150);
    touch(ui, EventType::TouchEnd, 50, 130);
    ui.update();
    check(clicks == 1, "drag over a button does not click it");
    check(!ui.touchScrolling() && std::abs(list->GetScrollTop() - 120) <= 1, "rested release: no fling");

    // flick: the list glides on after release and stops at its end. The finger covers 200 px and leaves 60 px for
    // the glide, so a busy machine that stretches the sleeps (a slower flick) still reaches the end.
    const float maxTop = list->GetScrollHeight() - list->GetClientHeight();
    list->SetScrollTop(maxTop - 260);
    touch(ui, EventType::TouchBegin, 50, 280);
    for (int i = 1; i <= 8; ++i) { sleepMs(8); touch(ui, EventType::TouchMove, 50, 280 - 25.f * i); }
    touch(ui, EventType::TouchEnd, 50, 80);
    const float atRelease = list->GetScrollTop();
    check(ui.touchScrolling(), "flick starts a fling");
    ui.update();
    for (int i = 0; i < 400 && ui.touchScrolling(); ++i) { sleepMs(4); ui.update(); }
    check(list->GetScrollTop() > atRelease, "fling keeps scrolling after the finger lifts");
    check(!ui.touchScrolling() && std::abs(list->GetScrollTop() - maxTop) <= 1, "fling stops at the end of the list");
    check(clicks == 1, "flick does not click");

    // touching a gliding list catches it: no click on the button under the finger
    list->SetScrollTop(0);
    touch(ui, EventType::TouchBegin, 50, 280);
    for (int i = 1; i <= 6; ++i) { sleepMs(8); touch(ui, EventType::TouchMove, 50, 280 - 30.f * i); }
    touch(ui, EventType::TouchEnd, 50, 100);
    ui.update(); sleepMs(8); ui.update();
    check(ui.touchScrolling(), "second fling running");
    touch(ui, EventType::TouchBegin, 50, 150); touch(ui, EventType::TouchEnd, 50, 150);
    const float caught = list->GetScrollTop();
    sleepMs(20); ui.update();
    check(!ui.touchScrolling() && list->GetScrollTop() == caught, "a touch stops the fling");
    // RmlUi 6.2+ has its own touch scrolling with inertia (Context::ProcessTouch*). UiLayer never feeds it, so once
    // UiLayer's fling is caught mid-list nothing else keeps the list gliding or clicks.
    for (int i = 0; i < 20; ++i) { sleepMs(5); ui.update(); }
    check(list->GetScrollTop() == caught && list->GetScrollTop() < list->GetScrollHeight() - list->GetClientHeight() - 1,
          "one scroller per gesture: a caught fling stays caught mid-list");
    check(clicks == 1, "the catching touch is not a tap");
    touch(ui, EventType::TouchBegin, 50, 150); touch(ui, EventType::TouchEnd, 50, 150);
    check(clicks == 2, "next tap clicks again");

    // nothing to scroll: a drag stays with the widget, so a sloppy tap on a plain button still clicks
    touch(ui, EventType::TouchBegin, 320, 20); touch(ui, EventType::TouchMove, 340, 30); touch(ui, EventType::TouchEnd, 340, 30);
    check(outside == 1 && !ui.touchScrolling(), "drag on a box that can't scroll keeps the press");

    // a second finger doesn't disturb the pan; cancel ends it without a fling
    const float before = list->GetScrollTop();
    touch(ui, EventType::TouchBegin, 50, 200);
    touch(ui, EventType::TouchBegin, 120, 200, 8);
    touch(ui, EventType::TouchMove, 50, 170);
    touch(ui, EventType::TouchMove, 120, 100, 8);
    check(std::abs(list->GetScrollTop() - (before + 30)) <= 1 || before + 30 > list->GetScrollHeight() - list->GetClientHeight(),
          "only the primary finger pans");
    touch(ui, EventType::TouchCancel, 50, 170);
    touch(ui, EventType::TouchEnd, 120, 100, 8);
    ui.update();
    check(!ui.touchScrolling(), "cancel: no fling");
    d->Close();
    ui.update();
}
} // namespace

int testTouchScroll(UiLayer& ui) {
    failures = 0;
    gestureTests();
    layerTests(ui);
    std::printf("touch scroll: %d failures\n", failures);
    return failures;
}
