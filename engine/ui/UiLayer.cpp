#include "UiLayer.h"
#include "UiPatch.h"
#include "UiScreenReader.h"

#include <RmlUi/Core.h>
#include <RmlUi/Debugger.h>
#include <RmlUi/Lua.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <chrono>
#include <cstdlib>
#include <cstdio>

#include "UiInternal.h"
#include "UiKeyboard.h"
#include "UiLinear.h"
#include "UiTouchScroll.h"
#include "engine/platform/EnhancedInputAdapter.h"

namespace aiverse::ui {
namespace inputflow = ::aiverse::lib::gameplay::inputflow;

namespace {

class UiSystem final : public Rml::SystemInterface {
public:
    Rml::String cursorName;
    void SetMouseCursor(const Rml::String& name) override { cursorName = name; }
    double GetElapsedTime() override {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count();
    }
    bool LogMessage(Rml::Log::Type type, const Rml::String& message) override {
        static const char* names[] = {"always", "error", "assert", "warning", "info", "debug"};
        if (type > Rml::Log::LT_INFO) return true;
        // Only problems go to stderr: the web build shows stderr as console errors (and the smoke test fails on them).
        const bool problem = type == Rml::Log::LT_ERROR || type == Rml::Log::LT_ASSERT || type == Rml::Log::LT_WARNING;
        std::fprintf(problem ? stderr : stdout, "[ui %s] %s\n", type < 6 ? names[type] : "?", message.c_str());
        return true;
    }
    void JoinPath(Rml::String& out, const Rml::String& documentPath, const Rml::String& path) override {
        if (!path.empty() && path[0] == '#') { out = path; return; } // dynamic texture name
        Rml::SystemInterface::JoinPath(out, documentPath, path);
    }
    int TranslateString(Rml::String& out, const Rml::String& input) override {
        // only whole "@key" strings (surrounding whitespace allowed): plain text stays untouched
        const size_t b = input.find_first_not_of(" \t\r\n"), e = input.find_last_not_of(" \t\r\n");
        if (!translate || b == Rml::String::npos || input[b] != '@' || e == b) { out = input; return 0; }
        for (size_t i = b + 1; i <= e; ++i) {
            const char c = input[i];
            if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_' || c == '-')) { out = input; return 0; }
        }
        out = translate(input.substr(b + 1, e - b));
        return 1;
    }
    void SetClipboardText(const Rml::String& text) override { platform::setClipboardText(text); }

    void ActivateKeyboard(Rml::Vector2f caret, float) override { if (keyboard) keyboard->activate(caret.y); }
    void DeactivateKeyboard() override { if (keyboard) keyboard->deactivate(); }

    std::function<std::string(const std::string&)> translate;
    UiKeyboard* keyboard = nullptr;
    void GetClipboardText(Rml::String& text) override { text = platform::clipboardText(); }

private:
    std::chrono::steady_clock::time_point start_ = std::chrono::steady_clock::now();
};

// Content files through the platform layer; "engine/ui/x" prefers the game's "ui/x" and vice versa
// falls back, so overrides work for documents and everything they link to.
class UiFiles final : public Rml::FileInterface {
public:
    UiLayer::FileReader reader = platform::readContentFile;
    Rml::FileHandle Open(const Rml::String& path) override {
        auto f = std::make_unique<File>();
        if (!read(path, f->data)) return 0;
        return reinterpret_cast<Rml::FileHandle>(f.release());
    }
    void Close(Rml::FileHandle h) override { delete reinterpret_cast<File*>(h); }
    size_t Read(void* buffer, size_t size, Rml::FileHandle h) override {
        File& f = *reinterpret_cast<File*>(h);
        size = std::min(size, f.data.size() - f.pos);
        std::memcpy(buffer, f.data.data() + f.pos, size);
        f.pos += size;
        return size;
    }
    bool Seek(Rml::FileHandle h, long offset, int origin) override {
        File& f = *reinterpret_cast<File*>(h);
        long base = origin == SEEK_SET ? 0 : origin == SEEK_CUR ? long(f.pos) : long(f.data.size());
        long p = base + offset;
        if (p < 0 || size_t(p) > f.data.size()) return false;
        f.pos = size_t(p);
        return true;
    }
    size_t Tell(Rml::FileHandle h) override { return reinterpret_cast<File*>(h)->pos; }
    size_t Length(Rml::FileHandle h) override { return reinterpret_cast<File*>(h)->data.size(); }
    bool LoadFile(const Rml::String& path, Rml::String& out) override { return read(path, out); }

    struct File { std::string data; size_t pos = 0; };
    // LivePatch Kind::Ui (engine/livepatch/UiPatch.h): in-memory texts keyed by "ui/<name>", above the game's
    // file and the engine default. Owner thread only; empty unless a UI patch is previewed or accepted.
    std::map<std::string, std::shared_ptr<const std::string>> overlay;
    bool read(const std::string& path, std::string& out) {
        static const std::string kEngine = "engine/ui/", kGame = "ui/";
        if (!overlay.empty()) {
            const std::string key = path.rfind(kEngine, 0) == 0 ? kGame + path.substr(kEngine.size()) : path;
            if (auto it = overlay.find(key); it != overlay.end() && it->second) { out = *it->second; return true; }
        }
        if (path.rfind(kEngine, 0) == 0 && reader(kGame + path.substr(kEngine.size()), out)) return true;
        if (reader(path, out)) return true;
        if (path.rfind(kGame, 0) == 0) return reader(kEngine + path.substr(kGame.size()), out);
        return false;
    }
};

Rml::Input::KeyIdentifier toRmlKey(platform::Key k) {
    using platform::Key;
    using namespace Rml::Input;
    if (k >= Key::A && k <= Key::Z) return KeyIdentifier(KI_A + (int(k) - int(Key::A)));
    if (k >= Key::Num0 && k <= Key::Num9) return KeyIdentifier(KI_0 + (int(k) - int(Key::Num0)));
    if (k >= Key::F1 && k <= Key::F12) return KeyIdentifier(KI_F1 + (int(k) - int(Key::F1)));
    switch (k) {
    case Key::Escape: return KI_ESCAPE; case Key::Enter: return KI_RETURN; case Key::Tab: return KI_TAB;
    case Key::Backspace: return KI_BACK; case Key::Delete: return KI_DELETE; case Key::Insert: return KI_INSERT;
    case Key::Space: return KI_SPACE; case Key::Left: return KI_LEFT; case Key::Right: return KI_RIGHT;
    case Key::Up: return KI_UP; case Key::Down: return KI_DOWN; case Key::Home: return KI_HOME; case Key::End: return KI_END;
    case Key::PageUp: return KI_PRIOR; case Key::PageDown: return KI_NEXT;
    case Key::LeftShift: return KI_LSHIFT; case Key::RightShift: return KI_RSHIFT;
    case Key::LeftCtrl: return KI_LCONTROL; case Key::RightCtrl: return KI_RCONTROL;
    case Key::LeftAlt: return KI_LMENU; case Key::RightAlt: return KI_RMENU;
    case Key::LeftSuper: return KI_LMETA; case Key::RightSuper: return KI_RMETA;
    case Key::Minus: return KI_OEM_MINUS; case Key::Equal: return KI_OEM_PLUS; case Key::Comma: return KI_OEM_COMMA;
    case Key::Period: return KI_OEM_PERIOD; case Key::Slash: return KI_OEM_2; case Key::Semicolon: return KI_OEM_1;
    case Key::LeftBracket: return KI_OEM_4; case Key::RightBracket: return KI_OEM_6; case Key::Apostrophe: return KI_OEM_7;
    case Key::Backslash: return KI_OEM_5; case Key::GraveAccent: return KI_OEM_3;
    default: return KI_UNKNOWN;
    }
}

int toRmlMods(uint8_t m) {
    using namespace Rml::Input;
    return (m & platform::kModCtrl ? KM_CTRL : 0) | (m & platform::kModShift ? KM_SHIFT : 0) |
           (m & platform::kModAlt ? KM_ALT : 0) | (m & platform::kModSuper ? KM_META : 0);
}

} // namespace

namespace {
constexpr const char* kTouchScrollContext = "UI.TouchScroll";
constexpr const char* kTouchContact = "UiScrollContact";
constexpr const char* kTouchPan = "UiScrollPan";

// Primary finger down and its motion in logical px. Non-consuming: nothing else reads this private flow, but
// the bindings stay plain so a profile can rebind them like any other context.
void initTouchScroll(inputflow::InputFlow& flow) {
    using namespace inputflow;
    flow.defineAction({kTouchContact, ValueType::Boolean});
    flow.defineAction({kTouchPan, ValueType::Axis2D});
    MappingContext c{kTouchScrollContext};
    c.bind(kTouchContact, {Device::Touch, 0, 0}, {}, {}, false); c.mappings.back().id = 1;
    c.bind(kTouchPan, {Device::Touch, 1, 0}, {}, {}, false); c.mappings.back().id = 2;
    c.bind(kTouchPan, {Device::Touch, 2, 0}, {Modifier::swapXY()}, {}, false); c.mappings.back().id = 3;
    flow.registerContext(std::move(c));
    flow.activateContext(kTouchScrollContext);
}

bool canScroll(Rml::Element* e, bool vertical) {
    const auto& cv = e->GetComputedValues();
    const Rml::Style::Overflow o = vertical ? cv.overflow_y() : cv.overflow_x();
    if (o != Rml::Style::Overflow::Auto && o != Rml::Style::Overflow::Scroll) return false;
    return vertical ? e->GetScrollHeight() > e->GetClientHeight() + 0.5f : e->GetScrollWidth() > e->GetClientWidth() + 0.5f;
}

Rml::Element* scrollContainer(Rml::Element* e, bool vertical) {
    for (; e; e = e->GetParentNode())
        if (canScroll(e, vertical)) return e;
    return nullptr;
}

// Widgets that follow the finger themselves: scrollbars, sliders, text fields and anything with `drag`.
bool ownsDrag(Rml::Element* e) {
    for (; e; e = e->GetParentNode()) {
        const Rml::String& tag = e->GetTagName();
        if (tag == "scrollbarvertical" || tag == "scrollbarhorizontal" || tag == "textarea" || tag == "select") return true;
        if (tag == "input") {
            const Rml::String type = e->GetAttribute<Rml::String>("type", "text");
            if (type != "button" && type != "submit" && type != "checkbox" && type != "radio") return true;
        }
        if (e->GetComputedValues().drag() != Rml::Style::Drag::None) return true;
    }
    return false;
}

bool within(Rml::Element* e, Rml::Element* ancestor) {
    for (; e; e = e->GetParentNode()) if (e == ancestor) return true;
    return false;
}
// RmlUi keeps its interfaces and fonts process-wide. The first UiLayer initialises RmlUi (its system, file and font
// interfaces serve every layer); each further layer gets its own context with its own renderer (X6c: several
// in-world panels, each a UiLayer drawn into its own texture). The first layer shuts RmlUi down; the contexts of
// layers still alive then are gone, and those layers become inert.
struct RmlLayerSlot { Rml::Context** context; bool* shared; };
struct RmlRuntime {
    int layers = 0;
    int nextId = 0;
    std::vector<RmlLayerSlot> secondaries;
};
RmlRuntime& rmlRuntime() { static RmlRuntime r; return r; }

} // namespace

struct UiLayer::Impl {
    ScreenReader reader;   // VOCE S5: reads focus, hover and live regions when enabled
    UiSystem system;
    UiFiles files;
    UiRenderer renderer;
    UiFontEngine fonts;
    UiKeyboard keyboard;
    UiLinearComposite linear;
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    markup::UiCoverage* markupCoverage=nullptr; // synchronous render call only
#endif
    gfx::TextureHandle targetColor, targetDepth;
    Rml::Context* context = nullptr;
    gfx::Device* dev = nullptr;
    int width = 0, height = 0;
    float density = 1;
    int64_t primaryTouch = -1;
    // Touch scrolling of overflow boxes. The finger reaches it through InputFlow (context "UI.TouchScroll",
    // owned by this layer): the adapter normalises the primary touch, the actions give contact and motion.
    inputflow::InputFlow scrollFlow;
    platform::InputFlowAdapter scrollInput{scrollFlow};
    TouchScroll touchScroll;
    Rml::ObserverPtr<Rml::Element> scrollFrom;    // element under the finger when it went down (null: a widget owns the drag)
    Rml::ObserverPtr<Rml::Element> scrollTarget;  // box being panned or flung
    float scrollX = 0, scrollY = 0;               // its unrounded offset (RmlUi rounds every SetScrollTop to whole px)
    double inputClock = 0, frameClock = -1;
    bool touchCaught = false;                     // this touch only stopped a fling: it is not a tap
    bool debugger = false;
    bool debuggerReady = false;
    bool rtl = false;   // right-to-left UI language (class "rtl" on documents)
    Rml::Element* textField = nullptr; // field the on-screen keyboard was opened for
    bool owner = false;    // this layer initialised RmlUi (and shuts it down)
    bool shared = false;   // a further layer: own context and renderer on the first layer's RmlUi
    std::string contextName;
};

UiLayer::UiLayer() = default;
UiLayer::~UiLayer() { shutdown(); }

bool UiLayer::init(gfx::Device& dev, const char* gameFont, FileReader reader) {
    impl_ = std::make_unique<Impl>();
    Impl& m = *impl_;
    m.dev = &dev;
    if (reader) m.files.reader = std::move(reader);
    if (!m.renderer.init(dev)) { impl_.reset(); return false; }
    RmlRuntime& rt = rmlRuntime();
    if (rt.layers > 0) {
        // A further layer: fonts, files and the system interface are the first layer's.
        m.contextName = "layer" + std::to_string(++rt.nextId);
        m.context = Rml::CreateContext(m.contextName, {platform::framebufferWidth(), platform::framebufferHeight()}, &m.renderer);
        if (!m.context) {
            // CreateContext may allocate a render manager before its context factory fails.
            Rml::ReleaseRenderManagers();
            m.renderer.shutdown();
            impl_.reset();
            return false;
        }
        m.shared = true;
        ++rt.layers;
        rt.secondaries.push_back({&m.context, &m.shared});
        m.context->SetDensityIndependentPixelRatio(platform::dpiScale());
        m.keyboard.init(*m.context);
        setOnScreenKeyboard(OnScreenKeyboard::Never);   // the system interface opens the first layer's keyboard
        initTouchScroll(m.scrollFlow);
        return true;
    }
    Rml::SetSystemInterface(&m.system);
    Rml::SetFileInterface(&m.files);
    Rml::SetRenderInterface(&m.renderer);
    Rml::SetFontEngineInterface(&m.fonts);
    if (!Rml::Initialise()) { impl_.reset(); return false; }
    registerUiPatch();
    // Every family resolves to the first loaded font when unknown, so the game font goes first.
    std::string ttf;
    if (gameFont && m.files.reader(gameFont, ttf) && !ttf.empty())
        m.fonts.addFont(std::move(ttf), "ui", Rml::Style::FontStyle::Normal, Rml::Style::FontWeight::Auto);
    if (m.files.reader("engine/fonts/ui.ttf", ttf) && !ttf.empty())
        m.fonts.addFont(std::move(ttf), "ui", Rml::Style::FontStyle::Normal, Rml::Style::FontWeight::Auto);
    // headings: the game's display font as family "title" (falls back to "ui" when absent)
    if (m.files.reader("fonts/title.ttf", ttf) && !ttf.empty())
        m.fonts.addFont(std::move(ttf), "title", Rml::Style::FontStyle::Normal, Rml::Style::FontWeight::Auto);

    m.owner = true;
    ++rt.layers;
    m.contextName = "main";
    m.context = Rml::CreateContext("main", {platform::framebufferWidth(), platform::framebufferHeight()});
    if (!m.context) { shutdown(); return false; }
    m.context->SetDensityIndependentPixelRatio(platform::dpiScale());
    m.system.keyboard = &m.keyboard;
    setOnScreenKeyboard(OnScreenKeyboard::Auto);
    m.keyboard.init(*m.context); // its document is created last: drawn above the game's documents
    initTouchScroll(m.scrollFlow);
    return true;
}

void UiLayer::shutdown() {
    if (!impl_) return;
    RmlRuntime& rt = rmlRuntime();
    if (impl_->shared) {   // a further layer: only its context goes
        if (impl_->context) {
            impl_->keyboard.shutdown();
            Rml::RemoveContext(impl_->contextName);
            impl_->context = nullptr;
        }
        std::erase_if(rt.secondaries, [&](const RmlLayerSlot& s) { return s.context == &impl_->context; });
        --rt.layers;
        // The global runtime outlives this panel. Drop its unused render manager
        // while the interface that owns its textures and geometry is still alive.
        Rml::ReleaseRenderManagers();
        impl_->renderer.shutdown();
        impl_.reset();
        return;
    }
    if (impl_->owner) {
        // Rml::Shutdown below releases every context: the further layers still alive become inert.
        for (const RmlLayerSlot& s : rt.secondaries) { *s.context = nullptr; *s.shared = false; }
        rt.secondaries.clear();
        rt.layers = 0;
    }
    if (impl_->context) {
        impl_->system.keyboard = nullptr;
        impl_->keyboard.shutdown();
        if (impl_->debuggerReady) Rml::Debugger::Shutdown();
        Rml::Shutdown(); // releases contexts, documents and all render resources
        impl_->context = nullptr;
    }
    impl_->linear.shutdown();
    impl_->renderer.shutdown();
    impl_.reset();
}

void UiLayer::attachLua(lua_State* L) {
    if (L && context() && impl_->owner) Rml::Lua::Initialise(L);   // RmlUi is up: the plugin initialises at once (once per process)
}

Rml::Context* UiLayer::context() const { return impl_ ? impl_->context : nullptr; }

void UiLayer::setFileOverlay(const std::string& path, std::shared_ptr<const std::string> text) {
    if (!impl_) return;
    if (text) impl_->files.overlay[path] = std::move(text);
    else impl_->files.overlay.erase(path);
}

std::shared_ptr<const std::string> UiLayer::fileOverlay(const std::string& path) const {
    if (!impl_) return nullptr;
    auto it = impl_->files.overlay.find(path);
    return it == impl_->files.overlay.end() ? nullptr : it->second;
}

bool UiLayer::readFile(const std::string& path, std::string& out) const {
    return impl_ && impl_->files.read(path, out);
}

void UiLayer::clearDocumentCaches() {
    if (!context()) return;
    Rml::Factory::ClearStyleSheetCache();
    Rml::Factory::ClearTemplateCache();
}

Rml::ElementDocument* UiLayer::loadDocument(const std::string& name) {
    if (!context()) return nullptr;
    Rml::ElementDocument* doc = impl_->context->LoadDocument("engine/ui/" + name);
    if (doc) doc->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
    return doc;
}

void UiLayer::setDynamicTexture(const std::string& name, gfx::TextureHandle tex, int w, int h, bool renderTarget) {
    if (impl_) impl_->renderer.setDynamicTexture(name, tex, w, h, renderTarget);
}

bool UiLayer::usesDynamicTexture(const std::string& name) const {
    return impl_ && impl_->renderer.usesDynamicTexture(name);
}

void UiLayer::setTranslator(std::function<std::string(const std::string&)> fn) {
    if (impl_) impl_->system.translate = std::move(fn);
}

void UiLayer::setOnScreenKeyboard(OnScreenKeyboard mode) {
    if (!impl_) return;
    const char* env = std::getenv("AIVERSE_OSK");
    const bool on = mode == OnScreenKeyboard::Always ||
                    (mode == OnScreenKeyboard::Auto && (platform::isTouchDevice() || (env && env[0] == '1')));
    impl_->keyboard.setEnabled(on);
}

bool UiLayer::addFallbackFont(const std::string& path) {
    if (!impl_) return false;
    if (impl_->fonts.hasFallbackFont(path)) return true;
    std::string ttf;
    if (!impl_->files.reader(path, ttf) || ttf.empty()) {
        std::fprintf(stderr, "[ui] fallback font '%s' not found in content\n", path.c_str());
        return false;
    }
    return impl_->fonts.addFallbackFont(std::move(ttf), path);
}

void UiLayer::addLazyFallbackFont(const std::string& path) {
    if (!impl_) return;
    impl_->fonts.addLazyFallbackFont(path, [reader = impl_->files.reader, path](std::string& out) { return reader && reader(path, out); });
}

void UiLayer::setTextDirection(bool rtl) { if (impl_) impl_->rtl = rtl; }
bool UiLayer::rightToLeft() const { return impl_ && impl_->rtl; }

std::vector<UiLayer::TextOverflow> UiLayer::textOverflows() const {
    return context() ? collectTextOverflows(*impl_->context) : std::vector<TextOverflow>{};
}

void UiLayer::setKeyboardLanguage(const std::string& tag) { if (impl_) impl_->keyboard.setLanguage(tag); }
bool UiLayer::keyboardVisible() const { return impl_ && impl_->keyboard.visible(); }

void UiLayer::setImageSource(ImageSource source) {
    if (impl_) impl_->renderer.setImageSource(std::move(source));
}

float UiLayer::dpRatio() const { return context() ? impl_->context->GetDensityIndependentPixelRatio() : 1.0f; }

bool UiLayer::textInputFocused() const {
    if (!context()) return false;
    Rml::Element* f = impl_->context->GetFocusElement();
    return f && (f->GetTagName() == "input" || f->GetTagName() == "textarea" || f->GetTagName() == "select");
}

namespace {
// Fields that take typed text (checkboxes, ranges, buttons and selects don't need a keyboard).
bool isTextField(Rml::Element* f) {
    if (!f) return false;
    if (f->GetTagName() == "textarea") return true;
    if (f->GetTagName() != "input") return false;
    const std::string type = f->GetAttribute<Rml::String>("type", "text");
    return type == "text" || type == "password" || type == "search" || type == "email" || type == "number";
}
} // namespace

void UiLayer::syncTextInput() {
    if (!context()) return;
    Rml::Element* f = impl_->context->GetFocusElement();
    if (!isTextField(f)) f = nullptr;
    if (f) {
        if (f != impl_->textField || !platform::textInputActive()) {
            const float s = platform::dpiScale();
            const Rml::Vector2f pos = f->GetAbsoluteOffset(Rml::BoxArea::Border);
            const Rml::Vector2f size = f->GetBox().GetSize(Rml::BoxArea::Border);
            platform::startTextInput({pos.x / s, pos.y / s, size.x / s, size.y / s});
        }
    } else if (impl_->textField) {
        platform::stopTextInput();
    }
    impl_->textField = f;
}

void UiLayer::toggleDebugger() {
    // RmlUi has one process-wide debugger. Shared panels cannot operate it.
    if (!impl_ || !impl_->owner || !impl_->context) return;
    // Created on first use: its hidden documents are updated every frame, and the data model panel
    // holds an element for every bound value.
    if (!impl_->debuggerReady) {
        if (!Rml::Debugger::Initialise(impl_->context)) return;
        impl_->debuggerReady = true;
    }
    impl_->debugger = !impl_->debugger;
    Rml::Debugger::SetVisible(impl_->debugger);
}

std::string UiLayer::pointerCursor() const { return impl_ ? impl_->system.cursorName : std::string{}; }

bool UiLayer::pointerOverUi() const {
    auto* hover=context()?context()->GetHoverElement():nullptr;
    return hover&&hover->GetOwnerDocument();
}

bool UiLayer::pointerHasAttribute(const char* name) const {
    for (Rml::Element* el = context() ? context()->GetHoverElement() : nullptr; el; el = el->GetParentNode())
        if (el->HasAttribute(name)) return true;
    return false;
}

bool UiLayer::handleEvent(const platform::Event& e) {
    if (e.type == platform::EventType::TextInputEnded && context()) {
        // the user closed the keyboard: leave the field so the next tap opens it again
        if (Rml::Element* f = impl_->context->GetFocusElement(); f && f == impl_->textField) f->Blur();
        impl_->textField = nullptr;
        return false;
    }
    bool consumed = processEvent(e);
    // inside the input handler on purpose: mobile browsers open the keyboard only during a gesture
    syncTextInput();
    return consumed;
}

bool UiLayer::processEvent(const platform::Event& e) {
    using platform::EventType;
    if (!context()) return false;
    Impl& m = *impl_;
    Rml::Context& c = *m.context;
    const float s = platform::dpiScale();
    const int x = int(e.x * s), y = int(e.y * s), mods = toRmlMods(e.mods);
    switch (e.type) {
    case EventType::MouseMove: return !c.ProcessMouseMove(x, y, mods);
    case EventType::MouseDown:
        c.ProcessMouseMove(x, y, mods);
        return !c.ProcessMouseButtonDown(e.button, mods);
    case EventType::MouseUp:
        c.ProcessMouseMove(x, y, mods);
        return !c.ProcessMouseButtonUp(e.button, mods);
    case EventType::MouseWheel:
        m.touchScroll.stop();
        return !c.ProcessMouseWheel(Rml::Vector2f(-e.wheelX, -e.wheelY), mods);
    case EventType::TouchBegin: {
        if (m.primaryTouch != -1) return false;
        const double now = m.system.GetElapsedTime();
        c.ProcessMouseMove(x, y, 0);
        Rml::Element* hover = c.GetHoverElement();
        // A finger on a box that is still gliding catches it, as on iOS / Android: no tap on what's under it.
        if (m.touchScroll.flinging() && m.scrollTarget && within(hover, m.scrollTarget.get())) {
            m.touchCaught = m.touchScroll.begin(now);
            if (m.touchCaught) {
                c.ProcessMouseLeave();
                m.primaryTouch = e.touchId;
                m.scrollFrom = hover ? hover->GetObserverPtr() : Rml::ObserverPtr<Rml::Element>{};
                m.scrollInput.onEvent(e); m.scrollFlow.update(0); m.inputClock = now;
                return true;
            }
        }
        m.touchScroll.cancel();
        m.touchCaught = false;
        if (c.ProcessMouseButtonDown(0, 0)) { // not on the UI: the game owns it
            c.ProcessMouseLeave();
            // a tap outside a text field closes the on-screen keyboard, as in native apps
            if (Rml::Element* f = c.GetFocusElement(); isTextField(f)) f->Blur();
            return false;
        }
        m.primaryTouch = e.touchId;
        m.scrollFrom = hover && !ownsDrag(hover) ? hover->GetObserverPtr() : Rml::ObserverPtr<Rml::Element>{};
        m.scrollTarget.reset();
        m.touchScroll.begin(now);
        m.scrollInput.onEvent(e); m.scrollFlow.update(0); m.inputClock = now;
        return true;
    }
    case EventType::TouchMove: case EventType::TouchEnd: case EventType::TouchCancel: {
        if (e.touchId != m.primaryTouch) return false;
        const double now = m.system.GetElapsedTime();
        m.scrollInput.onEvent(e);
        m.scrollFlow.update(float(std::max(0.0, now - m.inputClock)));
        m.inputClock = now;
        const inputflow::ActionState* pan = m.scrollFlow.state(kTouchPan);
        const float dx = pan ? pan->value.x : 0, dy = pan ? pan->value.y : 0;
        const bool released = e.type != EventType::TouchMove;
        auto applyScroll = [&](TouchScroll::Vec d) { return moveTouchScroll(d.x, d.y); };
        bool pressLive = !m.touchCaught && !m.touchScroll.panning();
        if (m.touchScroll.phase() == TouchScroll::Phase::Pending || m.touchScroll.panning()) {
            const bool wasPanning = m.touchScroll.panning();
            const TouchScroll::Vec d = m.touchScroll.move(dx, dy, now);
            if (!wasPanning && m.touchScroll.panning()) {
                // The finger crossed the slop: pan the nearest box that scrolls along the finger's main axis.
                const TouchScroll::Vec total = m.touchScroll.total();
                const bool vertical = std::abs(total.y) >= std::abs(total.x);
                Rml::Element* from = m.scrollFrom.get();
                Rml::Element* t = from ? scrollContainer(from, vertical) : nullptr;
                if (!t && from) t = scrollContainer(from, !vertical);
                if (t) {
                    m.scrollTarget = t->GetObserverPtr();
                    m.scrollX = t->GetScrollLeft(); m.scrollY = t->GetScrollTop();
                    if (pressLive) { c.ProcessMouseLeave(); c.ProcessMouseButtonUp(0, 0); } // cancel the press: no click
                    pressLive = false;
                    applyScroll(d);
                } else {
                    m.touchScroll.cancel(); // nothing to scroll here: the widget keeps the gesture
                }
            } else if (wasPanning) {
                applyScroll(d);
            }
        }
        if (!released) {
            if (pressLive) c.ProcessMouseMove(x, y, 0);
            return true;
        }
        m.primaryTouch = -1;
        if (m.touchScroll.panning()) {
            if (e.type == EventType::TouchEnd) m.touchScroll.end(now); else m.touchScroll.cancel();
        } else if (m.touchScroll.phase() != TouchScroll::Phase::Flinging) {
            m.touchScroll.cancel();
        }
        if (pressLive) {
            c.ProcessMouseMove(x, y, 0);
            c.ProcessMouseButtonUp(0, 0);
        }
        c.ProcessMouseLeave(); // no hover state on touch screens
        m.touchCaught = false;
        return true;
    }
    case EventType::KeyDown: {
        if (e.key == platform::Key::Unknown) return false;
        bool notConsumed = c.ProcessKeyDown(toRmlKey(e.key), mods);
        return !notConsumed || textInputFocused();
    }
    case EventType::KeyUp:
        if (e.key == platform::Key::Unknown) return false;
        return !c.ProcessKeyUp(toRmlKey(e.key), mods) || textInputFocused();
    case EventType::Char:
        if (e.codepoint < 32 || e.codepoint == 127) return textInputFocused();
        return !c.ProcessTextInput(Rml::Character(e.codepoint)) || textInputFocused();
    case EventType::FocusLost:
        m.scrollInput.focusLost(); m.scrollFlow.update(0);
        m.touchScroll.cancel(); m.primaryTouch = -1; m.touchCaught = false;
        c.ProcessMouseLeave();
        return false;
    default: return false;
    }
}

void UiLayer::setViewport(int width, int height, float density) {
    if (!impl_) return;
    impl_->width = width; impl_->height = height; impl_->density = std::max(.01f, density);
}

void UiLayer::update() {
    if (!context()) return;
    Rml::Context& c = *impl_->context;
    const Rml::Vector2i dims{impl_->width > 0 ? impl_->width : platform::framebufferWidth(),
                            impl_->height > 0 ? impl_->height : platform::framebufferHeight()};
    const float density = impl_->width > 0 ? impl_->density : platform::dpiScale();
    if (c.GetDimensions() != dims) c.SetDimensions(dims);
    if (c.GetDensityIndependentPixelRatio() != density) c.SetDensityIndependentPixelRatio(density);
    impl_->keyboard.update();
    stepTouchScroll();
    for (int i = 0; i < c.GetNumDocuments(); ++i)   // right-to-left languages: class "rtl" on every <body>
        if (Rml::ElementDocument* d = c.GetDocument(i); d && d->IsClassSet("rtl") != impl_->rtl) d->SetClass("rtl", impl_->rtl);
    c.Update();
    syncTextInput(); // focus changed by a script or a closed document
    impl_->reader.update(&c);
}

// Moves the panned box by a finger motion (logical px; content goes the other way). False at its edge.
bool UiLayer::moveTouchScroll(float dx, float dy) {
    Impl& m = *impl_;
    Rml::Element* t = m.scrollTarget.get();
    if (!t) return false;
    const float s = platform::dpiScale();
    const float maxX = std::max(0.f, t->GetScrollWidth() - t->GetClientWidth());
    const float maxY = std::max(0.f, t->GetScrollHeight() - t->GetClientHeight());
    const float nx = std::clamp(m.scrollX - dx * s, 0.f, maxX), ny = std::clamp(m.scrollY - dy * s, 0.f, maxY);
    const bool moved = std::abs(nx - m.scrollX) > 0.01f || std::abs(ny - m.scrollY) > 0.01f;
    m.scrollX = nx; m.scrollY = ny;
    t->SetScrollLeft(nx); t->SetScrollTop(ny);
    return moved;
}

// Fling: the box keeps gliding after the finger lifts and slows down; it stops at its edge.
void UiLayer::stepTouchScroll() {
    Impl& m = *impl_;
    const double now = m.system.GetElapsedTime();
    const float dt = m.frameClock < 0 ? 0.f : float(std::min(0.1, now - m.frameClock));
    m.frameClock = now;
    if (!m.touchScroll.flinging()) return;
    Rml::Element* t = m.scrollTarget.get();
    if (!t) { m.touchScroll.stop(); return; }
    const TouchScroll::Vec d = m.touchScroll.step(dt);
    const bool moved = moveTouchScroll(d.x, d.y);
    if (!moved && dt > 0) m.touchScroll.stop(); // reached the edge
}

bool UiLayer::touchScrolling() const {
    return impl_ && (impl_->touchScroll.panning() || impl_->touchScroll.flinging());
}

ScreenReader& UiLayer::screenReader() { return impl_->reader; }

bool UiLayer::setLinearBlending(bool on) {
    if (!impl_) return false;
    Impl& m = *impl_;
    if (on == m.renderer.linear()) return true;
    if (on && !m.linear.ready() && !m.linear.init(*m.dev)) {
        std::fprintf(stderr, "[ui] linear blending: no sRGB render targets on this GPU, UI blends in sRGB\n");
        return false;
    }
    if (!m.renderer.setLinear(on)) { m.linear.shutdown(); return false; }
    if (!on) m.linear.shutdown();
    if (m.context) Rml::ReleaseTextures();   // loaded images change encoding: RmlUi reloads them on use
    return true;
}

bool UiLayer::linearBlending() const { return impl_ && impl_->renderer.linear(); }

void UiLayer::setTarget(gfx::TextureHandle color, gfx::TextureHandle depth) {
    if (impl_) { impl_->targetColor = color; impl_->targetDepth = depth; }
}

#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
std::optional<markup::UiCoverage> UiLayer::renderMarkupCoverage(markup::FrameKey frame) {
    if(!context()||!frame.valid()) {render();return {};}
    Impl& m=*impl_;
    markup::UiCoverage result;result.frame=frame;
    struct Reset {
        Impl& m;
        ~Reset(){m.renderer.setMarkupCoverage(nullptr);m.markupCoverage=nullptr;}
    } reset{m};
    m.markupCoverage=&result;
    m.renderer.setMarkupCoverage(&result);
    render();
    if(!result.recorded)return {};
    return result;
}
#endif

void UiLayer::render() {
    if (!context()) return;
    Impl& m = *impl_;
    const auto dims = m.context->GetDimensions();
    if (m.renderer.linear()) {
        m.dev->endPass();   // the caller's pass: the UI goes into the layer first
        const bool layer = m.linear.beginLayer(dims.x, dims.y);
        if (layer) {
            m.renderer.beginFrame(dims.x, dims.y);
            m.context->Render();
            m.dev->setScissor({});
            m.dev->endPass();
        }
        const bool drew=layer && m.renderer.draws() > 0;
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
        if(drew&&m.markupCoverage&&m.markupCoverage->recorded)
            m.markupCoverage->alphaEvidence=m.linear.captureMarkupAlpha(m.markupCoverage->frame);
#endif
        m.linear.composite(m.targetColor, m.targetDepth, dims.x, dims.y, drew);
        m.dev->setScissor({});
        return;
    }
    m.renderer.beginFrame(dims.x, dims.y);
    m.context->Render();
    m.dev->setScissor({});
}

} // namespace aiverse::ui
