// Embedded UI: isolated project files, viewport density and the shared client's data bindings.
#include "engine/ui/UiLayer.h"
#include "apps/client/UiModel.h"
#include "apps/client/UiDebuggerInput.h"
#include <RmlUi/Debugger.h>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <RmlUi/Core.h>
#include <map>
class UiTestDevice final : public aiverse::gfx::Device {
public:
    std::vector<std::pair<int, int>> created;
    int alive = 0;
    aiverse::gfx::DeviceInfo info_;
    std::string err_;
    const aiverse::gfx::DeviceInfo& info() const override { return info_; }
    aiverse::gfx::BufferHandle createBuffer(const aiverse::gfx::BufferDesc&) override { return {}; }
    void updateBuffer(aiverse::gfx::BufferHandle, const void*, size_t, size_t) override {}
    void destroyBuffer(aiverse::gfx::BufferHandle) override {}
    aiverse::gfx::TextureHandle createTexture(const aiverse::gfx::TextureDesc& d) override { created.push_back({d.width, d.height}); ++alive; return {uint32_t(created.size())}; }
    void updateTexture(aiverse::gfx::TextureHandle, int, int, int, int, const void*, int) override {}
    void destroyTexture(aiverse::gfx::TextureHandle) override { --alive; }
    aiverse::gfx::ShaderHandle createShader(const aiverse::gfx::ShaderDesc&) override { return {1}; }
    void destroyShader(aiverse::gfx::ShaderHandle) override {}
    aiverse::gfx::PipelineHandle createPipeline(const aiverse::gfx::PipelineDesc&) override { return {1}; }
    void destroyPipeline(aiverse::gfx::PipelineHandle) override {}
    const std::string& lastError() const override { return err_; }
    void beginFrame(int, int) override {}
    void endFrame() override {}
    void beginPass(const aiverse::gfx::PassDesc&) override {}
    void endPass() override {}
    aiverse::gfx::Rect viewport;
    void setViewport(const aiverse::gfx::Rect& r) override { viewport = r; }
    std::vector<aiverse::gfx::Rect> scissors;
    void setScissor(const aiverse::gfx::Rect& r) override { scissors.push_back(r); }
    void setPipeline(aiverse::gfx::PipelineHandle) override {}
    void setVertexBuffer(aiverse::gfx::BufferHandle, size_t) override {}
    void setIndexBuffer(aiverse::gfx::BufferHandle, size_t) override {}
    void setTexture(int, aiverse::gfx::TextureHandle) override {}
    void setUniforms(int, const void*, size_t) override {}
    void draw(uint32_t, uint32_t) override {}
    void drawIndexed(uint32_t, uint32_t, int32_t, uint32_t) override {}
};
namespace aiverse::platform {
int framebufferWidth() { return 1920; }
int framebufferHeight() { return 1080; }
float dpiScale() { return 1; }
bool isTouchDevice() { return false; }
bool readContentFile(const std::string&, std::string&) { return false; }
std::string clipboardText() { return {}; }
void setClipboardText(const std::string&) {}
void startTextInput(const TextInputArea&) {}
void stopTextInput() {}
bool textInputActive() { return false; }
}
int testFontEffects(Rml::RenderManager& manager);
int testScreenReader(aiverse::ui::UiLayer& ui);
int testTouchScroll(aiverse::ui::UiLayer& ui);
int main() {
    int errors = 0;
    auto check = [&](bool ok, const char* name) { if(!ok) { std::fprintf(stderr,"FAIL: %s\n",name); ++errors; } };
    UiTestDevice dev;
    aiverse::ui::UiLayer ui;
    std::map<std::string,std::string> files{
        {"engine/ui/keyboard.rml", "<rml><body/></rml>"},
        {"engine/ui/hud.rml", "<rml><body id='fallback'/></rml>"},
        {"ui/hud.rml", R"rml(<rml><head><link type="text/rcss" href="skin.rcss"/></head><body><div data-model="game"><button id="action" data-event-click="act()"/></div></body></rml>)rml"},
        {"ui/clip.rml", R"rml(<rml><head><style>body { margin: 0; } #frame { display: block; position: absolute; left: 10px; top: 20px; width: 200px; height: 200px; transform: scale(0.5); transform-origin: 0 0; }
 #list { position: absolute; left: 40px; top: 60px; width: 100px; height: 80px; overflow: hidden; } #item { display: block; width: 100px; height: 300px; background-color: #00ff00; }</style></head>
 <body><div id="frame"><div id="list"><div id="item"/></div></div></body></rml>)rml"},
        {"ui/skin.rcss", "body { margin: 0; } button { display: block; width: 100dp; height: 40dp; background-color: #ff0000; }"}
    };
    auto read=[&](const std::string& path,std::string& out) { auto i=files.find(path); if(i==files.end())return false; out=i->second; return true; };
    check(ui.init(dev,nullptr,read),"initialization");
    if (!ui.context()) return 1;
    check(testFontEffects(ui.context()->GetRenderManager())==0,"font effect rendering");
    ui.setOnScreenKeyboard(aiverse::ui::UiLayer::OnScreenKeyboard::Never);
    auto c=ui.context()->CreateDataModel("game");
    aiverse::client::UiState bound;
    aiverse::client::bindUiState(c,bound);
    // The real How to play document uses the client translation transform.
    c.RegisterTransformFunc("tr", [](const Rml::VariantList& args) -> Rml::Variant {
        return args.empty() ? Rml::Variant() : args.front();
    });
    int clicks=0;
    c.BindEventCallback("act",[&](Rml::DataModelHandle,Rml::Event&,const Rml::VariantList&){++clicks;});
    auto* doc=ui.loadDocument("hud.rml");
    check(doc && doc->GetElementById("action"),"project overrides engine document");
    ui.setViewport(800,600,2); ui.update();
    check(ui.context()->GetDimensions()==Rml::Vector2i(800,600),"embedded dimensions");
    check(ui.dpRatio()==2,"embedded density");
    auto* button=doc?doc->GetElementById("action"):nullptr;
    check(button && button->GetBox().GetSize(Rml::BoxArea::Content).x==200,"project CSS and dp scaling");
    auto next=bound; next.screen="playing"; next.scriptTitle="support";
    aiverse::client::syncUiState(c.GetModelHandle(),bound,next);
    check(bound.screen=="playing" && bound.scriptTitle=="support","shared model synchronization");
    ui.update();
    auto* same=doc->GetElementById("action");
    aiverse::client::syncUiState(c.GetModelHandle(),bound,next); ui.update();
    check(same==doc->GetElementById("action"),"unchanged model preserves input elements");
    ui.context()->ProcessMouseMove(20,20,0); ui.context()->ProcessMouseButtonDown(0,0); ui.context()->ProcessMouseButtonUp(0,0);
    check(clicks==1,"RML action callback");
    ui.render(); check(dev.viewport.w==800 && dev.viewport.h==600,"render uses embedded target");
    ui.setViewport(360,640,1); ui.update(); ui.render();
    check(dev.viewport.w==360 && dev.viewport.h==640 && ui.dpRatio()==1,"orientation and density change");
    // overflow clipping inside a transformed (scaled) element: the clip mask becomes the scissor of its screen bounds
    if(auto* clip=ui.loadDocument("clip.rml")){
        clip->Show(); ui.update(); dev.scissors.clear(); ui.render();
        bool found=false;
        for(auto& r:dev.scissors) if(r.x==30 && r.y==50 && r.w==50 && r.h==40) found=true;
        if(!found) for(auto& r:dev.scissors) std::fprintf(stderr,"scissor %d %d %d %d\n",r.x,r.y,r.w,r.h);
        check(found,"clip mask under a scale transform -> scissor 30,50 50x40");
        clip->Close(); ui.update();
    } else check(false,"clip document");
    // a new style attribute replaces the previous one (HTML semantics); properties set through the style API stay
    if(doc){
        if(auto* el=doc->GetElementById("action")){
            el->SetAttribute("style","left: 5px; opacity: 0.5;"); ui.update();
            el->SetProperty("top","7px");
            el->SetAttribute("style","opacity: 0.25;"); ui.update();
            check(el->GetLocalStyleProperties().count(Rml::PropertyId::Left)==0,"style attribute drops properties it no longer lists");
            const Rml::Property* op=el->GetLocalProperty(Rml::PropertyId::Opacity);
            check(op && op->Get<float>()==0.25f,"style attribute sets the new value");
            check(el->GetLocalProperty(Rml::PropertyId::Top)!=nullptr,"style API properties survive a style attribute change");
            el->RemoveAttribute("style"); ui.update();
            check(el->GetLocalProperty(Rml::PropertyId::Opacity)==nullptr,"removing the style attribute drops its properties");
        }
    }
    // RmlUi 6.3: a style attribute can also set custom properties and var() shorthands; a new one drops those too
    if(auto* vd=ui.context()->LoadDocumentFromMemory(
           R"(<rml><head><style>#v{display:block;width:var(--w,10px);height:10px;}</style></head><body><div id="v"/></body></rml>)","style-vars")){
        vd->Show(); auto* v=vd->GetElementById("v");
        v->SetAttribute("style","--w: 40px; margin: var(--m, 4px);"); ui.update();
        const bool set=v->GetBox().GetSize().x==40 && v->GetBox().GetEdge(Rml::BoxArea::Margin,Rml::BoxEdge::Left)==4;
        v->SetAttribute("style","opacity: 1;"); ui.update();
        check(set && v->GetBox().GetSize().x==10 && v->GetBox().GetEdge(Rml::BoxArea::Margin,Rml::BoxEdge::Left)==0,
              "style attribute drops custom properties and var() shorthands it no longer lists");
        vd->Close(); ui.update();
    } else check(false,"style-vars document");
    // The shipped "How to play" window stays above a menu that took the focus (RmlUi pulls focused documents to the front)
    {
        for(const char* name:{"howto.rml","theme.rcss"}) {
            std::ifstream in(std::string(AIVERSE_UI_ASSETS)+"/"+name,std::ios::binary);
            files[std::string("ui/")+name]=std::string(std::istreambuf_iterator<char>(in),{});
        }
        files["ui/menu-under.rml"]="<rml><head><style>body{position:absolute;left:0;top:0;right:0;bottom:0;} #open{display:block;width:100%;height:100%;}</style></head><body><button id='open'/></body></rml>";
        auto* menu=ui.loadDocument("menu-under.rml"); auto* howto=ui.loadDocument("howto.rml");
        check(menu && howto,"menu and How to play documents");
        if(menu && howto) {
            menu->Show(); howto->Show(); ui.update();
            const Rml::Vector2f middle(ui.context()->GetDimensions().x*.5f,ui.context()->GetDimensions().y*.5f);
            auto top=[&]{ auto* e=ui.context()->GetElementAtPoint(middle); return e?e->GetOwnerDocument():nullptr; };
            check(top()==menu,"a closed How to play window lets the pointer through");
            menu->GetElementById("open")->Focus();
            auto open=bound; open.hasHowto=open.howtoOpen=true;
            aiverse::client::syncUiState(c.GetModelHandle(),bound,open); ui.update();
            check(top()==howto,"How to play opens above the focused menu");
            auto closed=bound; closed.howtoOpen=false;
            aiverse::client::syncUiState(c.GetModelHandle(),bound,closed);
            menu->Close(); howto->Close(); ui.update();
        }
    }
    check(testScreenReader(ui)==0,"screen reader");
    ui.setViewport(800,600,1); ui.update();
    check(testTouchScroll(ui)==0,"touch scrolling");
    {   // The RmlUi debugger exists only after F8: its hidden documents would be updated every frame.
        auto debugDocuments=[&]{
            int n=0; auto* root=ui.context()->GetRootElement();
            for(int i=0;i<root->GetNumChildren();++i) n+=root->GetChild(i)->GetId().rfind("rmlui-debug",0)==0;
            return n;
        };
        check(debugDocuments()==0,"no debugger documents before the first toggle");
        using namespace aiverse;
        using K = platform::Key;
        using E = platform::EventType;
        client::UiDebuggerInput shortcut;
        auto send = [&](E type, K key = K::Unknown, bool allowed = true, bool repeat = false) {
            platform::Event event;
            event.type = type; event.key = key; event.repeat = repeat;
            const bool captured = ui.handleEvent(event);
            const auto result = shortcut.route(event, allowed && !captured && !ui.textInputFocused());
            if (result.toggle) ui.toggleDebugger();
            return result;
        };
        check(!send(E::KeyDown, K::F8, false).toggle, "captured keyboard cannot open debugger");
        send(E::KeyUp, K::F8);
        send(E::FocusLost);
        check(!send(E::KeyDown, K::F8).toggle, "unfocused shortcut ignored");
        send(E::FocusGained);
        check(!send(E::KeyDown, K::F8, true, true).toggle && !debugDocuments(), "no repeat after blur");

        // A foreign plugin forces Initialise to fail. Do not change its visibility or
        // advance the local toggle state. After the plugin leaves, the first press opens.
        check(Rml::Debugger::Initialise(ui.context()), "foreign debugger setup");
        Rml::Debugger::SetVisible(false);
        ui.toggleDebugger(); ui.update();
        check(!Rml::Debugger::IsVisible(), "initialisation failure leaves foreign debugger hidden");
        Rml::Debugger::Shutdown(); ui.update();
        check(!debugDocuments(), "foreign debugger released");
        auto down = send(E::KeyDown, K::F8);
        ui.update(); ui.render();
        check(down.toggle && down.consumed && debugDocuments()>0 && Rml::Debugger::IsVisible(), "F8 creates debugger after failure");
        auto repeated = send(E::KeyDown, K::F8, true, true);
        check(!repeated.toggle && repeated.consumed && !send(E::KeyDown, K::F8).toggle, "held key toggles once");
        check(send(E::KeyUp, K::F8).consumed, "debugger owns key release");
        check(shortcut.system().rebind(shortcut.context, shortcut.mapping,
              {lib::gameplay::inputflow::Device::Keyboard, int(K::F7)}), "remap debugger");
        check(!send(E::KeyDown, K::F8).consumed, "original F8 no longer bound");
        send(E::KeyUp, K::F8);
        check(send(E::KeyDown, K::F7).toggle, "rebound key toggles");
        ui.update();
        check(!Rml::Debugger::IsVisible() && debugDocuments()>0, "hidden debugger stays allocated");
        send(E::FocusLost); send(E::FocusGained);
        check(send(E::KeyDown, K::F7).toggle, "focus loss releases held shortcut");
        ui.update();
        check(Rml::Debugger::IsVisible(), "owner debugger visible");
    }
    // X6c: further layers (several in-world panels): own context, size, documents and input on the first layer's RmlUi.
    {
        aiverse::ui::UiLayer panel;
        check(panel.init(dev,nullptr,read),"second layer");
        check(panel.context() && panel.context()!=ui.context(),"second layer has its own context");
        ui.toggleDebugger(); ui.update();
        panel.toggleDebugger(); ui.update();
        check(!Rml::Debugger::IsVisible(), "secondary layer cannot open owner debugger");
        ui.toggleDebugger(); ui.update();
        panel.toggleDebugger(); ui.update();
        check(Rml::Debugger::IsVisible(), "secondary layer cannot hide owner debugger");
        ui.toggleDebugger(); ui.update();
        auto pm=panel.context()->CreateDataModel("game");
        int panelClicks=0;
        pm.BindEventCallback("act",[&](Rml::DataModelHandle,Rml::Event&,const Rml::VariantList&){++panelClicks;});
        auto* pdoc=panel.loadDocument("hud.rml");
        check(pdoc && pdoc->GetElementById("action"),"second layer loads documents through the shared files");
        panel.setViewport(512,256,1); panel.update();
        check(panel.context()->GetDimensions()==Rml::Vector2i(512,256) && ui.context()->GetDimensions()==Rml::Vector2i(800,600),"layers keep their own sizes");
        const int before=clicks;
        panel.context()->ProcessMouseMove(20,20,0); panel.context()->ProcessMouseButtonDown(0,0); panel.context()->ProcessMouseButtonUp(0,0);
        check(panelClicks==1 && clicks==before,"input goes to the layer it is given to");
        panel.render(); check(dev.viewport.w==512 && dev.viewport.h==256,"second layer renders at its size");
        ui.update(); ui.render(); check(dev.viewport.w==800 && dev.viewport.h==600,"first layer still renders");
        aiverse::ui::UiLayer third;
        check(third.init(dev,nullptr,read) && third.context()!=panel.context(),"third layer");
        third.shutdown();
        ui.update(); ui.render(); panel.update(); panel.render();
        check(dev.viewport.w==512 && dev.viewport.h==256, "remaining panel renders after another closes");
        check(panel.context() && panel.context()->GetNumDocuments()>=1,"shutting a further layer down leaves the others");
        // The first layer shuts RmlUi down: a further layer still alive becomes inert, and its shutdown is safe.
        aiverse::ui::UiLayer late;
        check(late.init(dev,nullptr,read),"late layer");
        ui.shutdown();
        check(!late.context() && !panel.context(),"further layers are inert after the first layer's shutdown");
        late.update(); late.render(); late.shutdown(); panel.shutdown();
        check(dev.alive==0,"UI texture cleanup with several layers");
        check(ui.init(dev,nullptr,read),"first layer again after several layers");
    }
    ui.shutdown(); check(dev.alive==0,"UI texture cleanup");
    check(ui.init(dev,nullptr,read),"reinitialize for another play session");
    ui.shutdown(); check(dev.alive==0,"second session texture cleanup");
    std::printf("embedded UI: %d failures\n",errors); return errors?1:0;
}
