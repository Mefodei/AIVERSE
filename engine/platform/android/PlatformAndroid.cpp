// Android: NativeActivity (android_native_app_glue) + EGL + OpenGL ES 3.
// Content is packed into the APK under assets/content and read through AAssetManager.
#include "../PlatformCommon.h"
#include "../../pulse/PlatformTiming.h"
#include "../../pack/ProtectedKey.h"
#include "GpuExit.h"
#include "InputWatchdog.h"
#include "../Plugins.h"
#include "../GraphicsSettings.h"
#include "../SystemSpeech.h"
#include "../../gfx/Gfx.h"
#include "../../gfx/GpuTier.h"
#if defined(AIVERSE_WITH_VULKAN)
#include "../../gfx/vulkan/Vulkan.h"
#endif
#include <android/native_window.h>

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <android/asset_manager.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <android/input.h>
#include <android/keycodes.h>
#include <android/log.h>
#include <sched.h>
#include <sys/system_properties.h>
#include <unistd.h>
#include <android_native_app_glue.h>
#include <jni.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <thread>
#include <cstring>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace aiverse::platform {
using detail::state;
namespace detail { bool androidGamepadEvent(const AInputEvent* ev); }   // gamepad/GamepadAndroid.cpp

namespace {
android_app* g_app = nullptr;
EGLDisplay g_dpy = EGL_NO_DISPLAY;
EGLContext g_ctx = EGL_NO_CONTEXT;
EGLSurface g_surf = EGL_NO_SURFACE;
EGLConfig g_cfg = nullptr;
std::unique_ptr<gfx::Device> g_device;
bool g_quarantineGpu = false;
bool g_inited = false;
bool g_vulkan = false;   // g_device is the Vulkan backend: no EGL, the swapchain follows the native window
// Input during long frames (InputWatchdog.h): the game thread holds g_inputMutex while it polls the looper
// (which reads the input queue); the watchdog finishes queued events itself only when it can take the mutex
// and the game thread has not polled for InputStall::kStallNs. g_held: what those dropped events may leave held.
std::mutex g_inputMutex;
std::atomic<int64_t> g_lastPollNs{0};
std::atomic<int> g_inputDropped{0};
detail::HeldInput g_held;
float g_density = 1.0f;       // physical px per point (touches, insets and the keyboard arrive in physical px)
float g_renderScale = 1.0f;   // window buffer / physical size; the display hardware scales the buffer up
int g_bufW = 0, g_bufH = 0;      // window buffer size (render resolution); Vulkan reads it, not the window
bool g_weakGpu = false;       // gfx::isWeakMobileGpu: a lower render resolution (540 instead of 720 lines)
float g_scaleFactor = 1.0f;   // setRenderScaleFactor: run-time factor on top of the default render scale
float g_scaleRequest = -1.0f; // pending factor, applied between frames on the game thread

// Render resolution: the window's buffers are made smaller than the screen and the compositor / display
// controller scales them up for free (both GLES and Vulkan, no extra pass). A 2400x1080 phone drew
// 2.6 Mpx per frame, which entry-level GPUs can't fill at 60 fps. Default: the short side at most
// 720 px, 540 px on weak GPUs (GpuTier.h; Adreno 610: 65 -> 40 ms a frame);
// AIVERSE_RENDER_SCALE=<0.25..1> overrides (1 = native).
void applyRenderScale(ANativeWindow* win) {
    ANativeWindow_setBuffersGeometry(win, 0, 0, 0);   // back to the native size to measure it
    const int w = ANativeWindow_getWidth(win), h = ANativeWindow_getHeight(win);
    if (w <= 0 || h <= 0) return;
    float s = std::min(1.0f, (g_weakGpu ? 540.0f : 720.0f) / float(std::min(w, h))) * g_scaleFactor;
    if (const char* e = std::getenv("AIVERSE_RENDER_SCALE"); e && *e) s = std::clamp(float(std::atof(e)), 0.25f, 1.0f);
    const int bw = std::max(1, int(float(w) * s + 0.5f)), bh = std::max(1, int(float(h) * s + 0.5f));
    if (s < 1.0f) ANativeWindow_setBuffersGeometry(win, bw, bh, 0);
    g_renderScale = s < 1.0f ? float(bw) / float(w) : 1.0f;
    g_bufW = s < 1.0f ? bw : w; g_bufH = s < 1.0f ? bh : h;
    state().scale = g_density * g_renderScale;   // framebuffer px per point
    static int logged = -1;
    const int logKey = int(g_weakGpu) + 2 * int(g_scaleFactor * 1000.0f + 0.5f);
    if (logged != logKey) { logged = logKey; __android_log_print(ANDROID_LOG_INFO, "AIVERSE", "[gfx] screen %dx%d, render %dx%d (scale %.3f)", w, h, s < 1.0f ? bw : w, s < 1.0f ? bh : h, double(g_renderScale)); }
}

// ---- benchmarks over adb (AIVERSE_PERF_LOG=<seconds>): frame-time windows printed to logcat as
// "[perf] ..." lines. wall = time between frame starts (what the player sees), cpu = time spent in the
// frame callback + endFrame + swap on the game thread (GPU-bound frames show wall >> cpu).
struct PerfLog {
    double window = 0;          // seconds per printed window; 0 = off
    long exitAfter = 0;         // AIVERSE_EXIT_AFTER_FRAMES
    long frames = 0, windows = 0;
    double windowStart = -1, last = -1;
    std::vector<float> wall, cpu, allWall, allCpu;
    static float pct(std::vector<float> v, double q) {
        if (v.empty()) return 0;
        size_t i = std::min(v.size() - 1, size_t(q * double(v.size() - 1) + 0.5));
        std::nth_element(v.begin(), v.begin() + long(i), v.end());
        return v[i];
    }
    static void print(const char* what, const std::vector<float>& w, const std::vector<float>& c, double seconds) {
        if (w.empty()) return;
        double sum = 0, csum = 0; float mx = 0;
        for (float x : w) { sum += x; mx = std::max(mx, x); }
        for (float x : c) csum += x;
        long jank = 0; for (float x : w) if (x > 1000.0f / 30.0f) ++jank;
        __android_log_print(ANDROID_LOG_INFO, "AIVERSE",
            "[perf] %s backend=%s frames=%zu fps=%.1f wall_ms avg=%.2f p50=%.2f p95=%.2f p99=%.2f max=%.2f cpu_ms avg=%.2f p95=%.2f jank33=%ld",
            what, g_vulkan ? "vulkan" : "gles", w.size(), seconds > 0 ? double(w.size()) / seconds : 0.0,
            sum / double(w.size()), double(pct(w, 0.5)), double(pct(w, 0.95)), double(pct(w, 0.99)), double(mx),
            c.empty() ? 0.0 : csum / double(c.size()), double(pct(c, 0.95)), jank);
    }
    // true when the run should end (AIVERSE_EXIT_AFTER_FRAMES reached)
    bool frame(double start, double cpuMs) {
        if (window <= 0 && exitAfter <= 0) return false;
        ++frames;
        if (last >= 0 && frames > 30) {   // the first frames load the map: not part of the numbers
            float ms = float((start - last) * 1000.0);
            wall.push_back(ms); cpu.push_back(float(cpuMs));
            if (windows > 0) { allWall.push_back(ms); allCpu.push_back(float(cpuMs)); }   // summary: after the first window (splash, map load)
            if (windowStart < 0) windowStart = last;
        }
        last = start;
        if (window > 0 && windowStart >= 0 && start - windowStart >= window) {
            print("window", wall, cpu, start - windowStart); wall.clear(); cpu.clear(); windowStart = start; ++windows;
        }
        // with windows on, count the frames after the first one (splash / loading frames are ~1 ms)
        if (exitAfter > 0 && (window > 0 ? long(allWall.size()) : frames) >= exitAfter) {
            double total = 0; for (float x : allWall) total += double(x);
            print("summary", allWall, allCpu, total / 1000.0);
            return true;
        }
        return false;
    }
} g_perf;

// ---- on-screen keyboard (AiverseActivity.java). Java calls arrive on the UI thread; they are queued
// and dispatched on the game thread, which owns the UI and the sim.
struct TextMsg { enum Kind { Text, Backspace, Enter, Keyboard, Ended, SafeArea } kind; std::string text; int px = 0; int inset[4] = {}; };
std::mutex g_textMutex;
std::vector<TextMsg> g_textQueue;
void pushText(TextMsg m) { std::lock_guard<std::mutex> l(g_textMutex); g_textQueue.push_back(std::move(m)); }

void drainTextQueue() {
    std::vector<TextMsg> q;
    { std::lock_guard<std::mutex> l(g_textMutex); q.swap(g_textQueue); }
    for (auto& m : q) {
        switch (m.kind) {
        case TextMsg::Text: detail::dispatchText(m.text); break;
        case TextMsg::Backspace: detail::dispatchKeyPress(Key::Backspace); break;
        case TextMsg::Enter: detail::dispatchKeyPress(Key::Enter); break;
        case TextMsg::Keyboard: detail::setKeyboardHeight(float(m.px) / g_density); break;
        case TextMsg::Ended: detail::textInputEndedByUser(); break;
        case TextMsg::SafeArea: {
            const float s = g_density;
            detail::setSafeArea({float(m.inset[0]) / s, float(m.inset[1]) / s, float(m.inset[2]) / s, float(m.inset[3]) / s});
            break;
        }
        }
    }
}

std::string utf8(JNIEnv* env, jstring s) {
    if (!s) return {};
    const char* c = env->GetStringUTFChars(s, nullptr); // modified UTF-8; fine for BMP text,
    std::string r = c ? c : "";                          // supplementary chars are rebuilt below
    if (c) env->ReleaseStringUTFChars(s, c);
    // modified UTF-8 encodes U+10000.. as two 3-byte surrogates: merge them into 4-byte UTF-8
    std::string out;
    for (size_t i = 0; i < r.size();) {
        auto b = [&](size_t k) { return uint32_t(static_cast<unsigned char>(r[k])); };
        if (i + 5 < r.size() && b(i) == 0xED && (b(i + 1) & 0xF0) == 0xA0 && b(i + 3) == 0xED && (b(i + 4) & 0xF0) == 0xB0) {
            uint32_t hi = 0xD000 | ((b(i + 1) & 0x3F) << 6) | (b(i + 2) & 0x3F);
            uint32_t lo = 0xD000 | ((b(i + 4) & 0x3F) << 6) | (b(i + 5) & 0x3F);
            uint32_t cp = 0x10000 + ((hi - 0xD800) << 10) + (lo - 0xDC00);
            out += char(0xF0 | (cp >> 18)); out += char(0x80 | ((cp >> 12) & 63));
            out += char(0x80 | ((cp >> 6) & 63)); out += char(0x80 | (cp & 63));
            i += 6;
        } else {
            out += r[i++];
        }
    }
    return out;
}

// JNIEnv of the game thread (attached on first use, detached when android_main ends).
JNIEnv* gameThreadEnv() {
    static thread_local JNIEnv* env = nullptr;
    if (!env && g_app) g_app->activity->vm->AttachCurrentThread(&env, nullptr);
    return env;
}
detail::FrameClock g_clock;

#if defined(AIVERSE_WITH_VULKAN)
// The GPU name is known only once the device exists: a weak one gets the lower resolution right away
// (before the renderer allocates its targets). True when the window buffers changed.
bool lowerResolutionForWeakGpu(ANativeWindow* win) {
    if (g_weakGpu || !g_device || !win) return false;
    if (const char* e = std::getenv("AIVERSE_RENDER_SCALE"); e && *e) return false;   // explicit choice
    if (!gfx::isWeakMobileGpu(g_device->info().name)) return false;
    g_weakGpu = true;
    applyRenderScale(win);
    return true;
}
#endif

bool initEGL() {
    if (g_dpy == EGL_NO_DISPLAY) {
        g_dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        eglInitialize(g_dpy, nullptr, nullptr);
        const EGLint attrs[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
                                EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_DEPTH_SIZE, 24, EGL_NONE};
        EGLint n = 0;
        if (!eglChooseConfig(g_dpy, attrs, &g_cfg, 1, &n) || n == 0) return false;
        const EGLint ctxAttrs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
        g_ctx = eglCreateContext(g_dpy, g_cfg, EGL_NO_CONTEXT, ctxAttrs);
        // The GPU name before the window surface exists (EGL_KHR_surfaceless_context): a weak GPU gets its
        // lower render resolution now. Re-creating the surface afterwards left the window black on Adreno.
        const char* ext = eglQueryString(g_dpy, EGL_EXTENSIONS);
        if (ext && std::strstr(ext, "EGL_KHR_surfaceless_context") && !(std::getenv("AIVERSE_RENDER_SCALE") && *std::getenv("AIVERSE_RENDER_SCALE")) &&
            eglMakeCurrent(g_dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, g_ctx)) {
            const char* r = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
            if (r && gfx::isWeakMobileGpu(r)) { g_weakGpu = true; applyRenderScale(g_app->window); }
            eglMakeCurrent(g_dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        }
    }
    g_surf = eglCreateWindowSurface(g_dpy, g_cfg, g_app->window, nullptr);
    if (!eglMakeCurrent(g_dpy, g_surf, g_surf, g_ctx)) return false;
    if (const char* u = std::getenv("AIVERSE_BENCH_UNCAPPED"); u && *u == '1') eglSwapInterval(g_dpy, 0);   // benchmarks
    EGLint w = 0, h = 0;
    eglQuerySurface(g_dpy, g_surf, EGL_WIDTH, &w);
    eglQuerySurface(g_dpy, g_surf, EGL_HEIGHT, &h);
    auto& S = state();
    S.fbW = w; S.fbH = h;
    S.winW = float(w) / S.scale; S.winH = float(h) / S.scale;
    return true;
}

void termSurface() {
    if (g_surf != EGL_NO_SURFACE) {
        eglMakeCurrent(g_dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroySurface(g_dpy, g_surf);
        g_surf = EGL_NO_SURFACE;
    }
}

void onCmd(android_app* app, int32_t cmd) {
    auto& S = state();
    switch (cmd) {
    case APP_CMD_INIT_WINDOW:
        if (app->window) applyRenderScale(app->window);   // before the EGL surface / swapchain exist
#if defined(AIVERSE_WITH_VULKAN)
        if (app->window && (g_vulkan || (!g_device && wantVulkan(S.cfg)))) {   // GraphicsSettings.h
            gfx::VulkanWindow vw;
            vw.kind = gfx::VulkanWindow::Kind::Android;
            vw.window = uint64_t(reinterpret_cast<uintptr_t>(app->window));
            if (app->activity && app->activity->internalDataPath) vw.shaderCacheDir = std::string(app->activity->internalDataPath) + "/vk-shader-cache";
            if (const char* u = std::getenv("AIVERSE_BENCH_UNCAPPED"); u && *u == '1') vw.vsync = false;   // benchmarks: MAILBOX / IMMEDIATE when offered
            if (g_device) gfx::vulkanSetWindow(*g_device, &vw);
            else {
                std::string err;
                g_device = gfx::createVulkanDevice(vw, &err);
                if (g_device) {
                    g_vulkan = true;
                    if (lowerResolutionForWeakGpu(app->window)) gfx::vulkanSetWindow(*g_device, &vw);   // new swapchain size
                    if (S.cb.init) S.cb.init(*g_device);
                }
                else __android_log_print(ANDROID_LOG_WARN, "AIVERSE", "[gfx] %s, using OpenGL ES", err.c_str());
            }
            if (g_vulkan) {
                // the swapchain size is ours (GfxVulkan: Android swapchains take any extent, the compositor scales):
                // the window reports its physical size once a swapchain of that size was made
                S.fbW = g_bufW > 0 ? g_bufW : ANativeWindow_getWidth(app->window);
                S.fbH = g_bufH > 0 ? g_bufH : ANativeWindow_getHeight(app->window);
                S.winW = float(S.fbW) / S.scale; S.winH = float(S.fbH) / S.scale;
                g_inited = true;
                Event e; e.type = EventType::Resized; detail::dispatch(e);
                break;
            }
        }
#endif
        if (app->window && initEGL()) {
            if (!g_device) {
                // GfxGL.cpp program binary cache: linked programs kept in the app's files (an explicit
                // AIVERSE_GL_PROGRAM_CACHE wins; "0" turns it off).
                if (app->activity && app->activity->internalDataPath) {
                    const std::string dir = std::string(app->activity->internalDataPath) + "/gl-programs";
                    mkdir(dir.c_str(), 0700);
                    setenv("AIVERSE_GL_PROGRAM_CACHE", dir.c_str(), 0);
                }
                g_device = gfx::createGLDevice(gfx::Backend::GLES3);
                if (S.cb.init) S.cb.init(*g_device);
            }
            g_inited = true;
            Event e; e.type = EventType::Resized; detail::dispatch(e);
        }
        break;
    case APP_CMD_TERM_WINDOW:
#if defined(AIVERSE_WITH_VULKAN)
        if (g_vulkan && g_device) gfx::vulkanSetWindow(*g_device, nullptr);
#endif
        termSurface(); g_inited = false; g_clock.reset(); break;
    case APP_CMD_GAINED_FOCUS: { Event e; e.type = EventType::FocusGained; detail::dispatch(e); break; }
    case APP_CMD_LOST_FOCUS: { Event e; e.type = EventType::FocusLost; detail::dispatch(e); break; }
    case APP_CMD_DESTROY:
        __android_log_print(ANDROID_LOG_INFO, "AIVERSE", "[android] APP_CMD_DESTROY");
        S.quit = true; break;
    default: break;
    }
}

Key mapKeycode(int32_t k) {
    if (k >= AKEYCODE_A && k <= AKEYCODE_Z) return Key(int(Key::A) + (k - AKEYCODE_A));
    if (k >= AKEYCODE_0 && k <= AKEYCODE_9) return Key(int(Key::Num0) + (k - AKEYCODE_0));
    if (k >= AKEYCODE_F1 && k <= AKEYCODE_F12) return Key(int(Key::F1) + (k - AKEYCODE_F1));
    switch (k) {
    case AKEYCODE_BACK: case AKEYCODE_ESCAPE: return Key::Escape; // Back = Escape: pause / close a menu
    case AKEYCODE_ENTER: case AKEYCODE_NUMPAD_ENTER: return Key::Enter;
    case AKEYCODE_DEL: return Key::Backspace;
    case AKEYCODE_FORWARD_DEL: return Key::Delete;
    case AKEYCODE_TAB: return Key::Tab;
    case AKEYCODE_SPACE: return Key::Space;
    case AKEYCODE_INSERT: return Key::Insert;
    case AKEYCODE_DPAD_LEFT: return Key::Left;
    case AKEYCODE_DPAD_RIGHT: return Key::Right;
    case AKEYCODE_DPAD_UP: return Key::Up;
    case AKEYCODE_DPAD_DOWN: return Key::Down;
    case AKEYCODE_MOVE_HOME: return Key::Home;
    case AKEYCODE_MOVE_END: return Key::End;
    case AKEYCODE_PAGE_UP: return Key::PageUp;
    case AKEYCODE_PAGE_DOWN: return Key::PageDown;
    case AKEYCODE_SHIFT_LEFT: return Key::LeftShift;
    case AKEYCODE_SHIFT_RIGHT: return Key::RightShift;
    case AKEYCODE_CTRL_LEFT: return Key::LeftCtrl;
    case AKEYCODE_CTRL_RIGHT: return Key::RightCtrl;
    case AKEYCODE_ALT_LEFT: return Key::LeftAlt;
    case AKEYCODE_ALT_RIGHT: return Key::RightAlt;
    case AKEYCODE_META_LEFT: return Key::LeftSuper;
    case AKEYCODE_META_RIGHT: return Key::RightSuper;
    case AKEYCODE_MINUS: return Key::Minus;
    case AKEYCODE_EQUALS: return Key::Equal;
    case AKEYCODE_LEFT_BRACKET: return Key::LeftBracket;
    case AKEYCODE_RIGHT_BRACKET: return Key::RightBracket;
    case AKEYCODE_SEMICOLON: return Key::Semicolon;
    case AKEYCODE_APOSTROPHE: return Key::Apostrophe;
    case AKEYCODE_COMMA: return Key::Comma;
    case AKEYCODE_PERIOD: return Key::Period;
    case AKEYCODE_SLASH: return Key::Slash;
    case AKEYCODE_BACKSLASH: return Key::Backslash;
    case AKEYCODE_GRAVE: return Key::GraveAccent;
    default: return Key::Unknown;
    }
}

uint8_t modsOf(int32_t meta) {
    return uint8_t(((meta & AMETA_SHIFT_ON) ? kModShift : 0) | ((meta & AMETA_CTRL_ON) ? kModCtrl : 0) |
                   ((meta & AMETA_ALT_ON) ? kModAlt : 0) | ((meta & AMETA_META_ON) ? kModSuper : 0));
}

// The character a hardware key produces with the current layout and modifiers (KeyCharacterMap via
// android.view.KeyEvent.getUnicodeChar): the NDK key event carries only the key code.
uint32_t unicodeOf(int32_t action, int32_t code, int32_t meta) {
    JNIEnv* env = gameThreadEnv();
    if (!env) return 0;
    static jclass cls = nullptr;
    static jmethodID ctor = nullptr, getChar = nullptr;
    if (!cls) {
        jclass local = env->FindClass("android/view/KeyEvent");
        if (!local) { env->ExceptionClear(); return 0; }
        cls = jclass(env->NewGlobalRef(local));
        env->DeleteLocalRef(local);
        ctor = env->GetMethodID(cls, "<init>", "(II)V");
        getChar = env->GetMethodID(cls, "getUnicodeChar", "(I)I");
    }
    jobject ke = env->NewObject(cls, ctor, action, code);
    jint ch = ke ? env->CallIntMethod(ke, getChar, meta) : 0;
    if (ke) env->DeleteLocalRef(ke);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return 0; }
    return ch > 0 ? uint32_t(ch) : 0;
}

int32_t onKey(AInputEvent* ev) {
    const int32_t code = AKeyEvent_getKeyCode(ev), action = AKeyEvent_getAction(ev), meta = AKeyEvent_getMetaState(ev);
    const Key key = mapKeycode(code);
    if (key == Key::Unknown) {
        // volume, media, camera... stay with the system; unmapped printable keys still type
        if (action != AKEY_EVENT_ACTION_DOWN) return 0;
        uint32_t cp = unicodeOf(action, code, meta);
        if (cp < 32) return 0;
        Event c; c.type = EventType::Char; c.codepoint = cp; detail::dispatch(c);
        return 1;
    }
    if (action != AKEY_EVENT_ACTION_DOWN && action != AKEY_EVENT_ACTION_UP) return 1;
    Event e;
    e.type = action == AKEY_EVENT_ACTION_DOWN ? EventType::KeyDown : EventType::KeyUp;
    e.key = key; e.mods = modsOf(meta); e.repeat = AKeyEvent_getRepeatCount(ev) > 0;
    if (e.type == EventType::KeyDown) g_held.keyDown(int(key)); else g_held.keyUp(int(key));
    detail::dispatch(e);
    if (action == AKEY_EVENT_ACTION_DOWN && code != AKEYCODE_BACK && !(meta & (AMETA_CTRL_ON | AMETA_META_ON))) {
        uint32_t cp = unicodeOf(action, code, meta);
        if (cp >= 32 && cp != 127) { Event c; c.type = EventType::Char; c.codepoint = cp; detail::dispatch(c); }
    }
    return 1; // consumed: Back must not finish the activity, the game decides
}

// Mouse / touchpad (Chromebooks, Samsung DeX, OTG mice): real buttons, hover and wheel instead of touches.
int32_t onMouse(AInputEvent* ev) {
    const int32_t code = AMotionEvent_getAction(ev) & AMOTION_EVENT_ACTION_MASK;
    Event e;
    e.x = AMotionEvent_getX(ev, 0) / g_density; e.y = AMotionEvent_getY(ev, 0) / g_density;
    e.mods = modsOf(AMotionEvent_getMetaState(ev));
    auto buttonOf = [](int32_t b) { return b == AMOTION_EVENT_BUTTON_SECONDARY ? 1 : b == AMOTION_EVENT_BUTTON_TERTIARY ? 2 : 0; };
    // The button of a press / release from the change of the button state (API 14): AMotionEvent_getActionButton
    // only exists from Android 33 (API level), above the minimum SDK.
    static int32_t lastButtons = 0;
    const int32_t buttons = AMotionEvent_getButtonState(ev), changed = buttons ^ lastButtons;
    lastButtons = buttons;
    const int32_t actionButton = changed ? (changed & -changed) : AMOTION_EVENT_BUTTON_PRIMARY;
    switch (code) {
    case AMOTION_EVENT_ACTION_BUTTON_PRESS: e.type = EventType::MouseDown; e.button = buttonOf(actionButton); break;
    case AMOTION_EVENT_ACTION_BUTTON_RELEASE: e.type = EventType::MouseUp; e.button = buttonOf(actionButton); break;
    case AMOTION_EVENT_ACTION_MOVE: case AMOTION_EVENT_ACTION_HOVER_MOVE: case AMOTION_EVENT_ACTION_HOVER_ENTER: e.type = EventType::MouseMove; break;
    case AMOTION_EVENT_ACTION_SCROLL:
        e.type = EventType::MouseWheel;
        e.wheelX = -AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_HSCROLL, 0);
        e.wheelY = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_VSCROLL, 0);
        break;
    case AMOTION_EVENT_ACTION_DOWN: case AMOTION_EVENT_ACTION_UP: return 1; // BUTTON_PRESS/RELEASE carry the button
    default: return 0;
    }
    detail::dispatch(e);
    return 1;
}

int32_t onInput(android_app*, AInputEvent* ev) {
    if (detail::androidGamepadEvent(ev)) return 1;   // engine/platform/gamepad/GamepadAndroid.cpp
    if (AInputEvent_getType(ev) == AINPUT_EVENT_TYPE_KEY) return onKey(ev);
    if (AInputEvent_getType(ev) != AINPUT_EVENT_TYPE_MOTION) return 0;
    if (AMotionEvent_getToolType(ev, 0) == AMOTION_EVENT_TOOL_TYPE_MOUSE) return onMouse(ev);
    int32_t action = AMotionEvent_getAction(ev);
    int32_t code = action & AMOTION_EVENT_ACTION_MASK;
    size_t idx = size_t((action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);
    auto emit = [&](EventType t, size_t i) {
        Event e; e.type = t;
        e.x = AMotionEvent_getX(ev, i) / g_density; e.y = AMotionEvent_getY(ev, i) / g_density;
        e.touchId = AMotionEvent_getPointerId(ev, i);
        if (t == EventType::TouchBegin || t == EventType::TouchMove) g_held.touchMove(e.touchId, e.x, e.y);
        else g_held.touchEnd(e.touchId);
        detail::dispatch(e);
    };
    switch (code) {
    case AMOTION_EVENT_ACTION_DOWN: case AMOTION_EVENT_ACTION_POINTER_DOWN: emit(EventType::TouchBegin, idx); break;
    case AMOTION_EVENT_ACTION_UP: case AMOTION_EVENT_ACTION_POINTER_UP: emit(EventType::TouchEnd, idx); break;
    case AMOTION_EVENT_ACTION_CANCEL:
        for (size_t i = 0; i < AMotionEvent_getPointerCount(ev); ++i) emit(EventType::TouchCancel, i);
        break;
    case AMOTION_EVENT_ACTION_MOVE:
        for (size_t i = 0; i < AMotionEvent_getPointerCount(ev); ++i) emit(EventType::TouchMove, i);
        break;
    default: return 0;
    }
    return 1;
}
} // namespace

namespace detail {
// Haptics (engine/platform/haptics/HapticsAndroid.cpp) reaches AiverseActivity through these.
JNIEnv* androidGameThreadEnv() { return gameThreadEnv(); }
jobject androidActivity() { return g_app && g_app->activity ? g_app->activity->clazz : nullptr; }
void showSoftKeyboard(bool show, const TextInputArea&) {
    JNIEnv* env = gameThreadEnv();
    if (!env) return;
    jobject activity = g_app->activity->clazz;
    jclass cls = env->GetObjectClass(activity);
    jmethodID m = env->GetMethodID(cls, "showTextInput", "(Z)V");
    if (m) env->CallVoidMethod(activity, m, jboolean(show));
    else __android_log_print(ANDROID_LOG_WARN, "rts", "activity has no showTextInput: not AiverseActivity?");
    if (env->ExceptionCheck()) env->ExceptionClear(); // never let a Java error kill the game thread
    env->DeleteLocalRef(cls);
}
} // namespace detail

const char* name() { return "android"; }
bool setRenderScaleFactor(float factor) {
    if (const char* e = std::getenv("AIVERSE_RENDER_SCALE"); e && *e) return false;   // explicit absolute scale wins
    if (!std::isfinite(factor)) return false;
    factor = std::clamp(factor, 0.5f, 1.0f);
    if (factor == (g_scaleRequest > 0 ? g_scaleRequest : g_scaleFactor)) return true;
    g_scaleRequest = factor;
    return true;
}
float renderScaleFactor() { return g_scaleRequest > 0 ? g_scaleRequest : g_scaleFactor; }

namespace {
jstring toJString(JNIEnv* env, const std::string& s) {
    std::u16string u; // NewStringUTF expects modified UTF-8; go through UTF-16 for emoji etc.
    for (size_t i = 0; i < s.size();) {
        uint32_t c = static_cast<unsigned char>(s[i]);
        int n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        if (n) c &= 0x3Fu >> n;
        ++i;
        for (; n > 0 && i < s.size(); --n, ++i) c = (c << 6) | (static_cast<unsigned char>(s[i]) & 0x3Fu);
        if (c >= 0x10000) { c -= 0x10000; u += char16_t(0xD800 + (c >> 10)); u += char16_t(0xDC00 + (c & 0x3FF)); }
        else u += char16_t(c);
    }
    return env->NewString(reinterpret_cast<const jchar*>(u.data()), jsize(u.size()));
}
} // namespace

// ---- system text-to-speech for the screen reader (SystemSpeech.h, VOCE S5c): AiverseActivity -> SystemSpeech.java
namespace {
bool callActivityBool(const char* name, const char* sig, const std::string* text, const std::string* lang, bool flag) {
    if (!g_app || !g_app->activity || !g_app->activity->clazz) return false;
    JNIEnv* env = gameThreadEnv();
    if (!env) return false;
    jobject act = g_app->activity->clazz;
    jclass cls = env->GetObjectClass(act);
    jmethodID m = cls ? env->GetMethodID(cls, name, sig) : nullptr;
    bool out = false;
    if (m && !env->ExceptionCheck()) {
        if (text) {
            jstring jt = toJString(env, *text), jl = toJString(env, lang ? *lang : std::string());
            out = env->CallBooleanMethod(act, m, jt, jl, jboolean(flag)) == JNI_TRUE;
            env->DeleteLocalRef(jt);
            env->DeleteLocalRef(jl);
        } else {
            out = env->CallBooleanMethod(act, m) == JNI_TRUE;
        }
    }
    if (env->ExceptionCheck()) { env->ExceptionClear(); out = false; }   // an older activity without the methods
    if (cls) env->DeleteLocalRef(cls);
    return out;
}
} // namespace
bool systemSpeechAvailable() { return callActivityBool("ttsAvailable", "()Z", nullptr, nullptr, false); }
bool systemSpeak(const std::string& text, const std::string& lang, bool interrupt) {
    if (text.empty()) return false;
    return callActivityBool("ttsSpeak", "(Ljava/lang/String;Ljava/lang/String;Z)Z", &text, &lang, interrupt);
}
void systemSpeechStop() {
    if (!g_app || !g_app->activity || !g_app->activity->clazz) return;
    JNIEnv* env = gameThreadEnv();
    if (!env) return;
    jobject act = g_app->activity->clazz;
    jclass cls = env->GetObjectClass(act);
    if (jmethodID m = cls ? env->GetMethodID(cls, "ttsStop", "()V") : nullptr) env->CallVoidMethod(act, m);
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (cls) env->DeleteLocalRef(cls);
}
bool systemScreenReaderActive() { return callActivityBool("screenReaderActive", "()Z", nullptr, nullptr, false); }

// ---- native plugins: Java classes registered in the manifest (AiverseActivity / AiversePlugin.java)
namespace {
struct AndroidPluginBackend : plugins::detail::Backend {
    bool available(const std::string& name) override {
        JNIEnv* env = gameThreadEnv();
        if (!env) return false;
        jobject act = g_app->activity->clazz;
        jclass cls = env->GetObjectClass(act);
        jmethodID m = env->GetMethodID(cls, "pluginAvailable", "(Ljava/lang/String;)Z");
        jstring js = toJString(env, name);
        bool r = m && env->CallBooleanMethod(act, m, js);
        if (env->ExceptionCheck()) { env->ExceptionClear(); r = false; }
        env->DeleteLocalRef(js);
        env->DeleteLocalRef(cls);
        return r;
    }
    void call(const std::string& name, const std::string& method, const std::string& args, uint64_t id) override {
        JNIEnv* env = gameThreadEnv();
        if (!env) { plugins::detail::completeCall(id, false, "no JNI environment"); return; }
        jobject act = g_app->activity->clazz;
        jclass cls = env->GetObjectClass(act);
        jmethodID m = env->GetMethodID(cls, "pluginCall", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;J)V");
        if (!m) {
            if (env->ExceptionCheck()) env->ExceptionClear();
            plugins::detail::completeCall(id, false, "activity has no pluginCall: not AiverseActivity");
        } else {
            jstring a = toJString(env, name), b = toJString(env, method), c = toJString(env, args);
            env->CallVoidMethod(act, m, a, b, c, jlong(id));
            if (env->ExceptionCheck()) { env->ExceptionClear(); plugins::detail::completeCall(id, false, "pluginCall threw"); }
            env->DeleteLocalRef(a); env->DeleteLocalRef(b); env->DeleteLocalRef(c);
        }
        env->DeleteLocalRef(cls);
    }
} g_pluginBackend;
} // namespace

std::string clipboardText() {
    JNIEnv* env = gameThreadEnv();
    if (!env) return state().clipboard;
    jobject act = g_app->activity->clazz;
    jclass cls = env->GetObjectClass(act);
    jmethodID m = env->GetMethodID(cls, "clipboardText", "()Ljava/lang/String;");
    std::string out = state().clipboard;
    if (m) {
        auto js = jstring(env->CallObjectMethod(act, m));
        if (!env->ExceptionCheck() && js) out = utf8(env, js);
        if (js) env->DeleteLocalRef(js);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(cls);
    return out;
}

void setClipboardText(const std::string& s) {
    state().clipboard = s;
    JNIEnv* env = gameThreadEnv();
    if (!env) return;
    jobject act = g_app->activity->clazz;
    jclass cls = env->GetObjectClass(act);
    if (jmethodID m = env->GetMethodID(cls, "setClipboardText", "(Ljava/lang/String;)V")) {
        jstring js = toJString(env, s);
        env->CallVoidMethod(act, m, js);
        env->DeleteLocalRef(js);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(cls);
}
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
bool setClipboardPng(const std::vector<uint8_t>& png) {
    if (png.empty() || png.size()>16u*1024u*1024u) return false;
    if (!g_app || !g_app->activity) return false;
    JNIEnv* env=gameThreadEnv();
    if (!env) return false;
    if (env->PushLocalFrame(12)<0) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return false;
    }
    const auto copy=[&]() -> bool {
        jobject act=g_app->activity->clazz;
        if(!act)return false;
        jclass activityClass=env->GetObjectClass(act);
        if(!activityClass||env->ExceptionCheck())return false;
        jmethodID getLoader=env->GetMethodID(activityClass,"getClassLoader","()Ljava/lang/ClassLoader;");
        if(!getLoader||env->ExceptionCheck())return false;
        jobject loader=env->CallObjectMethod(act,getLoader);
        if(!loader||env->ExceptionCheck())return false;
        jclass loaderClass=env->GetObjectClass(loader);
        if(!loaderClass||env->ExceptionCheck())return false;
        jmethodID loadClass=env->GetMethodID(loaderClass,"loadClass","(Ljava/lang/String;)Ljava/lang/Class;");
        if(!loadClass||env->ExceptionCheck())return false;
        jstring name=env->NewStringUTF("com.aiverse.platform.MarkupClipboardProvider");
        if(!name||env->ExceptionCheck())return false;
        auto provider=static_cast<jclass>(env->CallObjectMethod(loader,loadClass,name));
        if(!provider||env->ExceptionCheck())return false;
        jmethodID method=env->GetStaticMethodID(provider,"copyPng","(Landroid/content/Context;[B)Z");
        if(!method||env->ExceptionCheck())return false;
        jbyteArray bytes=env->NewByteArray(static_cast<jsize>(png.size()));
        if(!bytes||env->ExceptionCheck())return false;
        env->SetByteArrayRegion(bytes,0,static_cast<jsize>(png.size()),
                                reinterpret_cast<const jbyte*>(png.data()));
        if(env->ExceptionCheck())return false;
        const jboolean ok=env->CallStaticBooleanMethod(provider,method,act,bytes);
        return !env->ExceptionCheck() && ok==JNI_TRUE;
    };
    const bool success=copy();
    if(env->ExceptionCheck())env->ExceptionClear();
    env->PopLocalFrame(nullptr);
    return success;
}
#endif
bool openUrl(const std::string& url) {
    if (!detail::urlAllowed(url)) return false;
    JNIEnv* env = gameThreadEnv();
    if (!env) return false;
    jobject act = g_app->activity->clazz;
    jclass cls = env->GetObjectClass(act);
    bool ok = false;
    if (jmethodID m = env->GetMethodID(cls, "openUrl", "(Ljava/lang/String;)Z")) {
        jstring js = toJString(env, url);
        ok = env->CallBooleanMethod(act, m, js);
        env->DeleteLocalRef(js);
    }
    if (env->ExceptionCheck()) { env->ExceptionClear(); ok = false; }
    env->DeleteLocalRef(cls);
    return ok;
}
void setTitle(const std::string&) {}

namespace {
// Packs inside the APK. `noCompress 'rpak'` in Gradle keeps them uncompressed in the APK, so
// AASSET_MODE_BUFFER maps the file instead of inflating it into memory.
class AssetSource final : public pack::Source {
public:
    explicit AssetSource(AAsset* a) : a_(a), size_(uint64_t(AAsset_getLength64(a))), map_(static_cast<const uint8_t*>(AAsset_getBuffer(a))) {}
    ~AssetSource() override { AAsset_close(a_); }
    uint64_t size() const override { return size_; }
    bool read(uint64_t off, void* dst, size_t n) override {
        if (off > size_ || n > size_ - off) return false;
        if (map_) {
            std::memcpy(dst, map_ + off, n);
            // The mapping is read-only and file-backed: once copied, release
            // the pages from this process (they stay in the page cache and
            // fault back in on the next access). Otherwise every byte ever
            // loaded from the pack stays counted in the app's memory (PSS).
            const uintptr_t page = uintptr_t(sysconf(_SC_PAGESIZE));
            const uintptr_t lo = (uintptr_t(map_ + off) + page - 1) & ~(page - 1);
            const uintptr_t hi = uintptr_t(map_ + off + n) & ~(page - 1);
            if (n >= 4 * page && hi > lo) madvise(reinterpret_cast<void*>(lo), hi - lo, MADV_DONTNEED);
            return true;
        }
        if (AAsset_seek64(a_, off64_t(off), SEEK_SET) < 0) return false;
        return AAsset_read(a_, dst, n) == int(n);
    }
    const uint8_t* mapped() const override { return map_; }

private:
    AAsset* a_;
    uint64_t size_;
    const uint8_t* map_;
};

std::unique_ptr<pack::Source> openAssetPack(const std::string& path) {
    if (!g_app) return nullptr;
    AAsset* a = AAssetManager_open(g_app->activity->assetManager, path.c_str(), AASSET_MODE_BUFFER);
    return a ? std::make_unique<AssetSource>(a) : nullptr;
}
} // namespace

bool mountPack(const std::string& path) {
    detail::ensurePacks(openAssetPack);
    return detail::mountPackWith(openAssetPack, path.rfind("content/", 0) == 0 ? path : "content/" + path);
}

static bool readOwnContentFile(const std::string& rel, std::string& out) {
    if (!state().packs.empty()) {
        if (state().packs.read(rel, out)) return true;
        detail::requestChunkFor(rel);
        if (state().packs.read(rel, out)) return true;
    }
    // Protected build: content comes only from its own encrypted pack — no loose files that could replace it.
    if (pack::isProtectedBuild()) return false;
    AAsset* a = AAssetManager_open(g_app->activity->assetManager, ("content/" + rel).c_str(), AASSET_MODE_BUFFER);
    if (!a) return false;
    const char* data = static_cast<const char*>(AAsset_getBuffer(a));
    const size_t n = size_t(AAsset_getLength(a));
    if (!data) { AAsset_close(a); return false; }
    out.assign(data, n);
    // Stored (uncompressed) assets are views into the APK mapping, which the
    // asset manager keeps for the whole process: drop the copied pages from
    // this process so loaded content does not stay counted in its memory.
    const uintptr_t page = uintptr_t(sysconf(_SC_PAGESIZE));
    const uintptr_t lo = (uintptr_t(data) + page - 1) & ~(page - 1);
    const uintptr_t hi = uintptr_t(data + n) & ~(page - 1);
    if (!AAsset_isAllocated(a) && n >= 4 * page && hi > lo) madvise(reinterpret_cast<void*>(lo), hi - lo, MADV_DONTNEED);
    AAsset_close(a);
    return true;
}

bool readContentFile(const std::string& rel, std::string& out) {
    if (!g_app) return false;
    detail::ensurePacks(openAssetPack);
    if (detail::overlayRead(rel, out, readOwnContentFile)) return true;   // player mods (docs/mods.md)
    return readOwnContentFile(rel, out);
}

namespace {
int64_t monotonicNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
// Watchdog thread: finishes the input events the game thread cannot read during a long frame. Keys the
// engine does not map (volume, media) go back to the system unhandled, as onKey leaves them; the rest are
// consumed, so Back does not finish the activity behind the game's back.
void inputWatchdog(std::atomic<bool>* stop) {
    while (!stop->load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        if (!detail::InputStall::stalled(g_lastPollNs.load(), monotonicNs())) continue;
        std::unique_lock<std::mutex> lock(g_inputMutex, std::try_to_lock);
        if (!lock.owns_lock()) continue;   // the game thread is polling: it reads them itself
        AInputQueue* q = g_app ? g_app->inputQueue : nullptr;
        if (!q) continue;
        int n = 0;
        AInputEvent* ev = nullptr;
        while (AInputQueue_getEvent(q, &ev) >= 0) {
            if (AInputQueue_preDispatchEvent(q, ev)) continue;
            int32_t handled = 1;
            if (AInputEvent_getType(ev) == AINPUT_EVENT_TYPE_KEY && mapKeycode(AKeyEvent_getKeyCode(ev)) == Key::Unknown) handled = 0;
            AInputQueue_finishEvent(q, ev, handled);
            ++n;
        }
        if (n) g_inputDropped.fetch_add(n);
    }
}
// Game thread, after a poll: release what dropped events may have left held (touches cancelled where they
// were last seen, keys up) and say once how many events a long frame swallowed.
void releaseDroppedInput() {
    const int n = g_inputDropped.exchange(0);
    if (!n) return;
    __android_log_print(ANDROID_LOG_WARN, "AIVERSE", "[android] %d input events arrived during a frame over %.0f s and were finished unread",
                        n, double(detail::InputStall::kStallNs) * 1e-9);
    for (const auto& t : g_held.takeTouches()) {
        Event e; e.type = EventType::TouchCancel; e.x = t.x; e.y = t.y; e.touchId = t.id;
        detail::dispatch(e);
    }
    for (int k : g_held.takeKeys()) {
        Event e; e.type = EventType::KeyUp; e.key = Key(k);
        detail::dispatch(e);
    }
}
} // namespace

int run(const AppConfig& cfg, AppCallbacks cb) {
    auto& S = state();
    S.cfg = cfg; S.cb = std::move(cb);
    S.touch = true;
    S.contentRoot = "content";
    S.userDir = g_app->activity->internalDataPath ? g_app->activity->internalDataPath : ".";
    pack::setAndroidJavaVm(g_app->activity->vm);   // HTTP downloads of pack chunks
    AConfiguration* conf = AConfiguration_new();
    AConfiguration_fromAssetManager(conf, g_app->activity->assetManager);
    int32_t density = AConfiguration_getDensity(conf);
    AConfiguration_delete(conf);
    S.scale = density > 0 ? float(density) / 160.0f : 1.0f;
    g_density = S.scale;
    // game data: only the RHI backend matters here (game.json "graphics"); the window is the whole screen
    if (S.cb.configure) { AppConfig c = S.cfg; S.cb.configure(c); S.cfg.graphics = c.graphics; }

    if (const char* e = std::getenv("AIVERSE_PERF_LOG")) g_perf.window = std::atof(e);
    if (const char* e = std::getenv("AIVERSE_EXIT_AFTER_FRAMES")) g_perf.exitAfter = std::atol(e);
    g_app->onAppCmd = onCmd;
    g_app->onInputEvent = onInput;
    plugins::detail::setBackend(&g_pluginBackend);
    const char* loopExitReason = "quit requested";
    std::atomic<bool> watchdogStop{false};
    std::thread watchdog(inputWatchdog, &watchdogStop);
    struct WatchdogJoin {
        std::atomic<bool>& stop; std::thread& t;
        ~WatchdogJoin() { stop = true; if (t.joinable()) t.join(); }
    } watchdogJoin{watchdogStop, watchdog};
    while (!S.quit) {
        int events = 0;
        android_poll_source* src = nullptr;
        {
            std::lock_guard<std::mutex> inputLock(g_inputMutex);
            while (ALooper_pollOnce(g_inited ? 0 : -1, nullptr, &events, reinterpret_cast<void**>(&src)) >= 0) {
                if (src) src->process(g_app, src);
                if (g_app->destroyRequested) { loopExitReason = "activity destroyed"; S.quit = true; break; }
            }
            g_lastPollNs = monotonicNs();
        }
        releaseDroppedInput();
        if (g_device) drainTextQueue();
        if (!g_inited || S.quit) continue;
        EGLint w = 0, h = 0;
        if (g_vulkan) {
            w = g_bufW > 0 ? g_bufW : ANativeWindow_getWidth(g_app->window);
            h = g_bufH > 0 ? g_bufH : ANativeWindow_getHeight(g_app->window);
        }
        else {
            eglQuerySurface(g_dpy, g_surf, EGL_WIDTH, &w);
            eglQuerySurface(g_dpy, g_surf, EGL_HEIGHT, &h);
        }
        if (g_scaleRequest > 0 && g_app->window) {
            // setRenderScaleFactor: new window buffer size between frames. GLES: the next buffer the surface
            // dequeues has it (eglQuerySurface reports it after this swap); Vulkan: the swapchain follows g_bufW/H.
            g_scaleFactor = g_scaleRequest; g_scaleRequest = -1.0f;
            applyRenderScale(g_app->window);
            if (g_vulkan) { w = g_bufW; h = g_bufH; }
        }
        if (w != S.fbW || h != S.fbH) {
            S.fbW = w; S.fbH = h; S.winW = float(w) / S.scale; S.winH = float(h) / S.scale;
            Event e; e.type = EventType::Resized; detail::dispatch(e);
        }
        const double frameStart = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        double dt = g_clock.tick(frameStart);
        aiverse::pulse::timed(aiverse::pulse::Phase::Begin, [&] { g_device->beginFrame(S.fbW, S.fbH); });
        if (g_vulkan && !g_device->gpuHealthy()) { loopExitReason = "Vulkan beginFrame unhealthy"; break; }
        if (S.cb.frame) S.cb.frame(*g_device, dt);
        aiverse::pulse::timed(aiverse::pulse::Phase::End, [&] { g_device->endFrame(); });
        // Lost devices submit no work. Do not report empty frames as FPS.
        if (g_vulkan && !g_device->gpuHealthy()) { loopExitReason = "Vulkan endFrame unhealthy"; break; }
        if (S.cb.afterFrame) S.cb.afterFrame(*g_device);
        if (!g_vulkan) aiverse::pulse::timed(aiverse::pulse::Phase::Present, [&] { eglSwapBuffers(g_dpy, g_surf); });
        const double frameEnd = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        if (g_perf.frame(frameStart, (frameEnd - frameStart) * 1000.0)) {
            loopExitReason = "benchmark frame limit"; S.quit = true;
        }
    }
    // Log directly, not through the detached stdio forwarding thread:
    // startup failures can otherwise exit before its final messages drain.
    __android_log_print(ANDROID_LOG_INFO, "AIVERSE",
        "[android] game loop exit: %s; backend=%s initialized=%d destroyRequested=%d gpuError=%s",
        loopExitReason, g_vulkan ? "vulkan" : "gles", int(g_inited),
        int(g_app->destroyRequested), g_device ? g_device->lastError().c_str() : "no device");
    if (!detail::finishAndroidGpu(g_device.get(), [&S] {
            if (S.cb.shutdown) S.cb.shutdown();
        })) {
        __android_log_print(ANDROID_LOG_ERROR, "AIVERSE",
            "[gpu] %s idle unavailable at exit; retaining device and owners until process exit",
            g_vulkan ? "vulkan" : "gles");
        g_quarantineGpu = true;
        return 0;
    }
    g_device.reset();
    termSurface();
    if (g_ctx != EGL_NO_CONTEXT) eglDestroyContext(g_dpy, g_ctx);
    if (g_dpy != EGL_NO_DISPLAY) eglTerminate(g_dpy);
    return 0;
}

} // namespace aiverse::platform

// ---- JNI entry points of com.aiverse.platform.AiverseActivity (UI thread)

extern "C" {
JNIEXPORT void JNICALL Java_com_aiverse_platform_AiverseActivity_nativeText(JNIEnv* env, jclass, jstring s) {
    aiverse::platform::pushText({aiverse::platform::TextMsg::Text, aiverse::platform::utf8(env, s)});
}
JNIEXPORT void JNICALL Java_com_aiverse_platform_AiverseActivity_nativeKey(JNIEnv*, jclass, jint key) {
    aiverse::platform::pushText({key == 0 ? aiverse::platform::TextMsg::Backspace : aiverse::platform::TextMsg::Enter, {}});
}
JNIEXPORT void JNICALL Java_com_aiverse_platform_AiverseActivity_nativeKeyboard(JNIEnv*, jclass, jint px) {
    aiverse::platform::TextMsg m{aiverse::platform::TextMsg::Keyboard, {}}; m.px = px;
    aiverse::platform::pushText(std::move(m));
}
JNIEXPORT void JNICALL Java_com_aiverse_platform_AiverseActivity_nativeSafeArea(JNIEnv*, jclass, jint l, jint t, jint r, jint b) {
    aiverse::platform::TextMsg m{aiverse::platform::TextMsg::SafeArea, {}};
    m.inset[0] = l; m.inset[1] = t; m.inset[2] = r; m.inset[3] = b;
    aiverse::platform::pushText(std::move(m));
}
JNIEXPORT void JNICALL Java_com_aiverse_platform_AiverseActivity_nativePluginReply(JNIEnv* env, jclass, jlong id, jboolean ok, jstring data) {
    aiverse::plugins::detail::completeCall(uint64_t(id), ok != JNI_FALSE, aiverse::platform::utf8(env, data));
}
JNIEXPORT void JNICALL Java_com_aiverse_platform_AiverseActivity_nativePluginEvent(JNIEnv* env, jclass, jstring plugin, jstring event, jstring data) {
    aiverse::plugins::emit(aiverse::platform::utf8(env, plugin), aiverse::platform::utf8(env, event), aiverse::platform::utf8(env, data));
}
JNIEXPORT void JNICALL Java_com_aiverse_platform_AiverseActivity_nativeTextInputEnded(JNIEnv*, jclass) {
    aiverse::platform::pushText({aiverse::platform::TextMsg::Ended, {}});
}
}

namespace {
// stdout / stderr of the engine ("[gfx] Vulkan <GPU>", warnings) go to logcat under the AIVERSE tag
void redirectStdioToLogcat() {
    static int fds[2] = {-1, -1};
    if (fds[0] >= 0 || pipe(fds) != 0) return;
    setvbuf(stdout, nullptr, _IOLBF, 0); setvbuf(stderr, nullptr, _IONBF, 0);
    dup2(fds[1], 1); dup2(fds[1], 2);
    std::thread([] {
        char buf[1024]; std::string line;
        for (ssize_t n; (n = read(fds[0], buf, sizeof buf)) > 0;) {
            line.append(buf, size_t(n));
            for (size_t nl; (nl = line.find('\n')) != std::string::npos; line.erase(0, nl + 1))
                __android_log_write(ANDROID_LOG_INFO, "AIVERSE", line.substr(0, nl).c_str());
        }
    }).detach();
}
// The game thread (simulation + view + RHI submission) on the fastest cores. big.LITTLE schedulers
// often leave a busy thread on a little core for long stretches (Galaxy A05s: 4x A53 1.9 GHz +
// 4x A73 2.4 GHz). AIVERSE_BIG_CORES=0 leaves the choice to the scheduler.
void pinToBigCores() {
    if (const char* e = std::getenv("AIVERSE_BIG_CORES"); e && *e == '0') return;
    long best = 0, freq[64] = {};
    int n = 0;
    for (; n < 64; ++n) {
        char path[96];
        std::snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", n);
        FILE* f = std::fopen(path, "r");
        if (!f) break;
        if (std::fscanf(f, "%ld", &freq[n]) != 1) freq[n] = 0;
        std::fclose(f);
        best = std::max(best, freq[n]);
    }
    if (n < 2 || best <= 0) return;
    cpu_set_t set; CPU_ZERO(&set);
    int count = 0;
    for (int i = 0; i < n; ++i) if (freq[i] == best) { CPU_SET(i, &set); ++count; }
    if (count == n) return;   // all cores alike
    const int r = sched_setaffinity(0, sizeof set, &set);
    __android_log_print(ANDROID_LOG_INFO, "AIVERSE", "[cpu] game thread on %d of %d cores (max %ld kHz)%s", count, n, best, r == 0 ? "" : " - refused");
}
std::string systemProperty(const char* name) {
    char v[PROP_VALUE_MAX] = {};
    return __system_property_get(name, v) > 0 ? std::string(v) : std::string();
}
} // namespace

void android_main(android_app* app) {
    aiverse::platform::g_app = app;
    redirectStdioToLogcat();
    // Testing over adb without a rebuild (only the device's shell can set debug.* properties):
    //   adb shell setprop debug.aiverse.args "--map 0 --spectate --gfx vulkan"
    //   adb shell setprop debug.aiverse.env0 "AIVERSE_PERF_LOG=5"   (env0..env15, one AIVERSE_NAME=value each)
    std::vector<std::string> args{"aiverse"};
    {
        std::string a = systemProperty("debug.aiverse.args");
        for (size_t i = 0; i < a.size();) {
            size_t j = a.find(' ', i); if (j == std::string::npos) j = a.size();
            if (j > i) args.push_back(a.substr(i, j - i));
            i = j + 1;
        }
        for (int i = 0; i < 16; ++i) {
            std::string kv = systemProperty(("debug.aiverse.env" + std::to_string(i)).c_str());
            size_t eq = kv.find('=');
            if (eq == std::string::npos || kv.compare(0, 8, "AIVERSE_") != 0) continue;
            setenv(kv.substr(0, eq).c_str(), kv.substr(eq + 1).c_str(), 1);
            // Never echo secrets (pairing codes, tokens) into logcat.
            const std::string key = kv.substr(0, eq);
            const bool secret = key.find("CODE") != std::string::npos || key.find("TOKEN") != std::string::npos ||
                                key.find("SECRET") != std::string::npos;
            __android_log_print(ANDROID_LOG_INFO, "AIVERSE", "[adb] %s", secret ? (key + "=<redacted>").c_str() : kv.c_str());
        }
        if (args.size() > 1) __android_log_print(ANDROID_LOG_INFO, "AIVERSE", "[adb] args: %s", a.c_str());
    }
    pinToBigCores();
    std::vector<char*> argv;
    for (auto& s : args) argv.push_back(s.data());
    argv.push_back(nullptr);
    const int result = aiverseMain(int(args.size()), argv.data());
    __android_log_print(ANDROID_LOG_INFO, "AIVERSE", "[android] aiverseMain returned %d", result);
    app->activity->vm->DetachCurrentThread();
    // NativeActivity may call android_main again in the same process when the activity is
    // recreated, but the engine and the app keep function-level statics (platform state with
    // quit=true, the game client) that are not designed to be re-entered. Ending the process
    // gives the next launch a clean start, which is what players expect after "back".
    if (aiverse::platform::g_quarantineGpu) {
        std::fflush(nullptr);
        std::_Exit(0); // bypass static client, device and EGL teardown only on a failed barrier
    }
    std::exit(0);
}
