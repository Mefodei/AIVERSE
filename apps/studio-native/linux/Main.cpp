#include "StudioWebAssets.h"
#include "engine/platform/EngineDir.h"
#include "engine/platform/WindowPresence.h"
#include "apps/editor/core/BuildTool.h"
#include "apps/editor/core/ProjectFile.h"
#include "apps/editor/core/FileAssoc.h"
#include "apps/editor/core/Net.h"
#include <cstdio>
#include "StudioWebBridge.h"
#include "StudioPreviewPackageWindow.h"
#include <cstdlib>
#include "StudioScenePointer.h"
#include "StudioPreviewPointer.h"
#include "StudioGamePointer.h"
#include "StudioSurfacePlatform.h"
#include <gdk/gdkx.h>
#include <iostream>
#include <map>
#include <regex>

namespace aiverse::studio {
static bool previewWebFocused(WebKitWebView* web){
    auto* widget=GTK_WIDGET(web);auto* top=gtk_widget_get_toplevel(widget);
    if(!GTK_IS_WINDOW(top)||!gtk_window_is_active(GTK_WINDOW(top)))return false;
    auto* focus=gtk_window_get_focus(GTK_WINDOW(top));
    return focus&&(focus==widget||gtk_widget_is_ancestor(focus,widget));
}
class GtkStudio final : public StudioSurfacePlatform {
public:
    GtkStudio(GtkOverlay* overlay, GtkWindow* window, WebKitWebView* web, const std::string& root)
        : StudioSurfacePlatform(overlay), window_(window), mainOverlay_(overlay),
          bridge_(web,[this,web](std::string message){host_.handleMessage(message,reinterpret_cast<std::uintptr_t>(web),previewWebFocused(web));},
                  [this,web]{host_.closePreviewWebView(reinterpret_cast<std::uintptr_t>(web));}), host_(*this,root,false),
          pointer_(widget(StudioSurface::Scene), host_, [this](double u, double v) { openSceneMenu(u, v); }),
          gamePointer_(widget(StudioSurface::Game), [this](const platform::Event& event){ host_.gameEvent(event); }) {
        for (auto surface : {StudioSurface::Character, StudioSurface::Appearance, StudioSurface::Nature,
                             StudioSurface::Fx, StudioSurface::EffectFile, StudioSurface::GpuEmitter})
            previewPointers_.push_back(std::make_unique<StudioPreviewPointer>(widget(surface), surface, host_));
        if (!bridge_.registered()) throw std::runtime_error("Studio web bridge unavailable");
    }
    ~GtkStudio() override {
        stopBackgroundWork();
        closePreviewPackageWindows();
        while (!floats_.empty()) {
            auto& panel = floats_.begin()->second;
            host_.closePreviewWebView(panel.bridge->identity());
            releaseSurfaces(panel.overlay);
            g_signal_handlers_disconnect_by_data(panel.window,this);
            gtk_widget_destroy(GTK_WIDGET(panel.window));
            floats_.erase(floats_.begin());
        }
        host_.shutdown();
    }
    bool hasFloatingWindows() override { return !floats_.empty(); }
    bool placeSurface(StudioSurface surface, const ViewportRect& rect, NativeViewportPlacement& out) override {
        auto* destination = current_ ? current_->overlay : mainOverlay_;
        auto* area = widget(surface);
        if (studioViewportHost(area) != destination) {
            if (!rect.visible) return false;
            moveStudioViewport(area, destination);
        }
        return StudioSurfacePlatform::placeSurface(surface, rect, out);
    }
    void evaluateScript(const std::string& js, bool currentOnly) override {
        if (currentOnly && current_) { current_->bridge->evaluate(js); return; }
        bridge_.evaluate(js);
        if (!currentOnly) for (auto& entry : floats_) entry.second.bridge->evaluate(js);
    }
    void openPreviewPackageWindow(const StudioPreviewPackageScopes::Grant& grant,const std::string& body) override {
        std::erase_if(packageWindows_,[](const auto& view){return view->closed();});
        auto view=std::make_shared<StudioPreviewPackageWindow>(host_,grant,body);
        packageWindows_.push_back(view);view->show();
    }
    void closePreviewPackageWindows() override {
        auto windows=std::move(packageWindows_);packageWindows_.clear();
        for(auto& view:windows)view->close();
    }
    void tick(){
        host_.tick();
        std::erase_if(packageWindows_,[](const auto& view){return view->closed();});
        if(fixtureAttempted_||host_.projectLoading()||host_.session().workspace().project.dir.empty())return;
        fixtureAttempted_=true;
        if(const char* map=std::getenv("AIVERSE_STUDIO_PREVIEW_PACKAGE_FIXTURE_MAP");map&&*map){
            try{
                StudioPreviewPackageScopes::Grant grant{"preview-fixture",host_.session().workspace().project.dir,{map},false};
                host_.openPreviewPackageWindow(grant,previewPackageFixtureBody());
            }catch(const std::exception& e){log(std::string("Package preview fixture failed: ")+e.what());}
        }
    }
    Json windowRequest(const std::string& method,const Json& params) override {
        Json result=Json::object();
        auto* target=current_ ? current_->window : window_;
        if (method=="studio.windowDrag") {
            auto* widget = GTK_WIDGET(target);
            auto* seat = gdk_display_get_default_seat(gtk_widget_get_display(widget));
            auto* pointer = seat ? gdk_seat_get_pointer(seat) : nullptr;
            auto* surface = gtk_widget_get_window(widget);
            if (pointer && surface) {
                GdkModifierType state{};
                gdk_window_get_device_position(surface, pointer, nullptr, nullptr, &state);
                if (state & GDK_BUTTON1_MASK) {
                    int x, y;
                    gdk_device_get_position(pointer, nullptr, &x, &y);
                    gtk_window_begin_move_drag(target, 1, x, y, gdk_x11_get_server_time(surface));
                }
            }
        } else if (method=="studio.windowZoom") {
            if (gtk_window_is_maximized(target)) gtk_window_unmaximize(target);
            else gtk_window_maximize(target);
        } else if (method=="studio.windowMinimize") gtk_window_iconify(target);
        else if (method=="studio.windowOpen") result.set("opened",Json::fromBool(openFloat(params)));
        else if (method=="studio.windowTitle" && current_) gtk_window_set_title(target,params.getStr("title").c_str());
        else if (method=="studio.windowClose") {
            const auto key=params.getStr("window");
            auto it=floats_.find(key);
            auto* closing=it!=floats_.end() ? it->second.window : key.empty() ? target : nullptr;
            if (closing) {
                // Finish the web request before destroying its bridge.
                g_idle_add_full(G_PRIORITY_DEFAULT_IDLE,+[](gpointer data)->gboolean {
                    gtk_window_close(GTK_WINDOW(data));
                    return G_SOURCE_REMOVE;
                },g_object_ref(closing),g_object_unref);
            }
            result.set("closed",Json::fromBool(closing!=nullptr));
        }
        return result;
    }
    StudioHost& host() { return host_; }
private:
    struct Floating {
        GtkWindow* window{};
        GtkOverlay* overlay{};
        std::unique_ptr<StudioWebBridge> bridge;
    };
    std::map<std::string,Floating> floats_;
    Floating* current_{};
    void openSceneMenu(double u, double v) {
        auto* overlay = studioViewportHost(widget(StudioSurface::Scene));
        StudioWebBridge* bridge = overlay == mainOverlay_ ? &bridge_ : nullptr;
        for (const auto& entry : floats_) {
            if (entry.second.overlay == overlay) { bridge = entry.second.bridge.get(); break; }
        }
        if (!bridge) return;
        bridge->focus();
        bridge->evaluate("(()=>{const el=document.querySelector('.viewport');if(!el)return;"
            "const r=el.getBoundingClientRect();el.dispatchEvent(new MouseEvent('contextmenu',"
            "{bubbles:true,cancelable:true,shiftKey:true,button:2,clientX:r.left+r.width*" +
            std::to_string(u) + ",clientY:r.top+r.height*" + std::to_string(v) + "}));})()");
    }
    bool openFloat(const Json& params) {
        const auto key=params.getStr("window"), title=params.getStr("title");
        static const std::regex keyPattern("[a-z0-9-]{1,40}"), panelPattern("[a-z][a-z0-9_]{0,31}");
        if (!std::regex_match(key,keyPattern) || title.size()>256) throw std::runtime_error("Invalid floating window");
        auto existing=floats_.find(key);
        if (existing!=floats_.end()) { gtk_window_present(existing->second.window); return true; }
        std::string panels;
        for (const auto& item : params["panels"].items()) {
            const auto id=item.str();
            if (!std::regex_match(id,panelPattern) || panels.size()>512) throw std::runtime_error("Invalid floating panel");
            panels+=(panels.empty()?"":",")+id;
        }
        if (panels.empty()) throw std::runtime_error("A floating window needs a panel");
        if (params.getBool("ifOutside")) {
            auto* seat=gdk_display_get_default_seat(gtk_widget_get_display(GTK_WIDGET(window_)));
            auto* pointer=seat?gdk_seat_get_pointer(seat):nullptr;
            if (pointer && gdk_device_get_window_at_position(pointer,nullptr,nullptr)) return false;
        }
        auto* web=WEBKIT_WEB_VIEW(webkit_web_view_new());
        auto bridge=std::make_unique<StudioWebBridge>(web,[this,key,web](std::string message) {
            auto* previous=current_;
            current_=&floats_.at(key);
            host_.handleMessage(message,reinterpret_cast<std::uintptr_t>(web),previewWebFocused(web));
            current_=previous;
        },[this,web]{host_.closePreviewWebView(reinterpret_cast<std::uintptr_t>(web));});
        if (!bridge->registered()) { g_object_ref_sink(web);g_object_unref(web);throw std::runtime_error("Floating bridge unavailable"); }
        auto* win=GTK_WINDOW(gtk_window_new(GTK_WINDOW_TOPLEVEL));
        gtk_window_set_title(win,title.empty()?"AIVERSE Studio":title.c_str());
        int width=std::clamp<int64_t>(params.getInt("width",640),220,6000);
        int height=std::clamp<int64_t>(params.getInt("height",560),160,4000);
        if (params["x"].isNumber() && params["y"].isNumber()) {
            int x=std::clamp<int64_t>(params.getInt("x"),G_MININT,G_MAXINT);
            int y=std::clamp<int64_t>(params.getInt("y"),G_MININT,G_MAXINT);
            auto* display=gtk_widget_get_display(GTK_WIDGET(win));
            if (auto* monitor=gdk_display_get_monitor_at_point(display,x,y)) {
                GdkRectangle work;
                gdk_monitor_get_workarea(monitor,&work);
                if (work.width>0 && work.height>0) {
                    width=std::min(width,work.width);
                    height=std::min(height,work.height);
                    x=std::clamp(x,work.x,work.x+work.width-width);
                    y=std::clamp(y,work.y,work.y+work.height-height);
                    gtk_window_move(win,x,y);
                }
            }
        }
        gtk_window_set_default_size(win,width,height);
        auto* overlay=GTK_OVERLAY(gtk_overlay_new());
        gtk_container_add(GTK_CONTAINER(overlay),GTK_WIDGET(web));
        gtk_container_add(GTK_CONTAINER(win),GTK_WIDGET(overlay));
        floats_.emplace(key,Floating{win,overlay,std::move(bridge)});
        g_signal_connect(win,"configure-event",G_CALLBACK(+[](GtkWidget* widget,GdkEventConfigure* event,gpointer data)->gboolean {
            auto& self=*static_cast<GtkStudio*>(data);
            for (const auto& entry : self.floats_) {
                if (GTK_WIDGET(entry.second.window)!=widget) continue;
                int x;
                int y;
                gtk_window_get_position(entry.second.window,&x,&y);
                Json frame=Json::object();
                frame.set("window",Json::string(entry.first));
                frame.set("x",Json::number(int64_t(x)));
                frame.set("y",Json::number(int64_t(y)));
                frame.set("width",Json::number(int64_t(event->width)));
                frame.set("height",Json::number(int64_t(event->height)));
                self.host_.sendEventPayload("window.floatFrame",frame);
                break;
            }
            return FALSE;
        }),this);
        g_signal_connect(win,"destroy",G_CALLBACK(+[](GtkWidget* widget,gpointer data) {
            auto& self=*static_cast<GtkStudio*>(data);
            for (auto it=self.floats_.begin();it!=self.floats_.end();++it) {
                if (GTK_WIDGET(it->second.window)!=widget) continue;
                const auto key=it->first;
                self.host_.closePreviewWebView(it->second.bridge->identity());
                self.releaseSurfaces(it->second.overlay);
                self.floats_.erase(it);
                self.host_.sendEvent("window.floatClosed",key);
                break;
            }
        }),this);
        gtk_widget_show_all(GTK_WIDGET(win));
        webkit_web_view_load_uri(web,("aiverse-studio://shell/index.html?window="+key+"&panels="+panels).c_str());
        return true;
    }
    void releaseSurfaces(GtkOverlay* overlay) {
        for (size_t index = 0; index < static_cast<size_t>(StudioSurface::Count); ++index) {
            auto surface = static_cast<StudioSurface>(index);
            auto* area = widget(surface);
            if (studioViewportHost(area) != overlay) continue;
            host_.surfaceDetached(surface);
            moveStudioViewport(area, mainOverlay_);
        }
    }
    GtkWindow* window_;
    GtkOverlay* mainOverlay_;
    StudioWebBridge bridge_;
    StudioHost host_;
    std::vector<std::shared_ptr<StudioPreviewPackageWindow>> packageWindows_;
    bool fixtureAttempted_=false;
    StudioScenePointer pointer_;
    StudioGamePointer gamePointer_;
    std::vector<std::unique_ptr<StudioPreviewPointer>> previewPointers_;
};
}

int aiverseMain(int argc,char** argv) {
    using namespace aiverse::studio;
    gdk_set_allowed_backends("x11");
    if (!gtk_init_check(&argc,&argv)) { std::cerr << "Studio requires an X11 display\n"; return 1; }
    std::string project, root=aiverse::platform::resolveEngineDir(AIVERSE_STUDIO_SOURCE_DIR,argv[0]);
    int listenPort=0;
    for (int i=1;i<argc;++i) {
        const std::string option=argv[i];
        if (i+1<argc && option=="--project") project=argv[++i];
        else if (i+1<argc && option=="--listen") {
            listenPort=aiverse::editor::net::parseListenPort(argv[++i]);
            if (!listenPort) { std::cerr << "Invalid Studio listener port\n"; return 2; }
        }
        else if (i+1<argc && option=="--engine") root=argv[++i];
        else if (const auto p=aiverse::platform::windowPresenceArgument(argv[i]);p!=aiverse::platform::WindowPresence::Foreground)
            setenv(aiverse::platform::windowPresenceEnvName(p),"1",1);   // Studio and every game it starts
        else if (project.empty() && aiverse::editor::isProjectFilePath(option)) {
            std::string error;
            project=aiverse::editor::resolveProjectDir(option,&error);
            if (project.empty()) { std::cerr << error << '\n'; return 2; }
        }
        else { std::cerr << "Unexpected Studio argument: " << option << '\n'; return 2; }
    }
    if (project.empty()) project=loadStudioLastProject();
    auto* window=GTK_WINDOW(gtk_window_new(GTK_WINDOW_TOPLEVEL));
    gtk_window_set_title(window,"AIVERSE Studio");
    gtk_window_set_default_size(window,1280,800);
    // --no-focus / AIVERSE_NO_FOCUS (agent runs, MCP launch): mapped without taking keyboard focus
    if (!aiverse::platform::windowTakesFocus(aiverse::platform::windowPresenceFromEnv())) gtk_window_set_focus_on_map(window,FALSE);
    auto* overlay=GTK_OVERLAY(gtk_overlay_new());
    auto* web=WEBKIT_WEB_VIEW(webkit_web_view_new());
    gtk_container_add(GTK_CONTAINER(overlay),GTK_WIDGET(web));
    gtk_container_add(GTK_CONTAINER(window),GTK_WIDGET(overlay));
    gtk_widget_show_all(GTK_WIDGET(window));
    int status=0;
    try {
        const auto executable=std::filesystem::read_symlink("/proc/self/exe");
        const auto dist=executable.parent_path()/"studio-web";
        if (!std::filesystem::is_regular_file(dist/"index.html")) throw std::runtime_error("Studio HTML bundle missing");
        registerStudioWebAssets(webkit_web_view_get_context(web),dist);
        aiverse::platform::setEngineAssetsDir((dist.parent_path()/"engine").string());
        GtkStudio studio(overlay,window,web,root);
        studio.host().session().setBuildTool(aiverse::editor::findBuildTool(dist.parent_path().string(),root));
        studio.host().session().setMcpTool((dist.parent_path()/"aiversemcp").string());
        if (listenPort && !studio.host().session().listenForAgent(listenPort))
            throw std::runtime_error("Could not start the authenticated Studio agent listener");
        // An agent / no-focus run without --listen still answers aiversemcp on the default port when it is free
        // (token-authenticated, localhost), so MCP reaches this Studio instead of starting a second one.
        else if (listenPort==0 && !aiverse::platform::windowTakesFocus(aiverse::platform::windowPresenceFromEnv()) &&
                 !studio.host().session().listenForAgent(aiverse::editor::net::kDefaultPort))
            std::fprintf(stderr,"[agent-link] port %d is busy: aiversemcp cannot reach this Studio; start it with --listen PORT\n",
                         aiverse::editor::net::kDefaultPort);
        const auto association=aiverse::editor::ensureFileAssociation(executable.string());
        if (!association.empty()) std::cerr << association << '\n';
        studio.host().setPendingProject(project);
        g_signal_connect(web,"load-failed",G_CALLBACK(+[](WebKitWebView*,WebKitLoadEvent,const gchar*,GError* error,gpointer data)->gboolean {
            std::cerr << "Studio page load failed: " << error->message << '\n';
            *static_cast<int*>(data)=1;
            gtk_main_quit();
            return TRUE;
        }),&status);
        g_signal_connect(web,"load-changed",G_CALLBACK(+[](WebKitWebView*,WebKitLoadEvent event,gpointer data){
            if (event==WEBKIT_LOAD_FINISHED && gtk_main_level()>0) static_cast<GtkStudio*>(data)->host().webReady();
        }),&studio);
        g_signal_connect(window,"delete-event",G_CALLBACK(+[](GtkWidget*,GdkEvent*,gpointer data)->gboolean{
            if (static_cast<GtkStudio*>(data)->host().confirmWindowClose()) gtk_main_quit();
            return TRUE;
        }),&studio);
        // A software Vulkan frame can take longer than the timer interval.
        // Leave GTK paint and WebKit message delivery runnable between ticks.
        const auto timer=g_timeout_add_full(G_PRIORITY_DEFAULT_IDLE,16,+[](gpointer data)->gboolean{
            static_cast<GtkStudio*>(data)->tick();
            return G_SOURCE_CONTINUE;
        },&studio,nullptr);
        webkit_web_view_load_uri(web,"aiverse-studio://shell/index.html");
        gtk_main();
        g_source_remove(timer);
        g_signal_handlers_disconnect_by_data(window,&studio);
        g_signal_handlers_disconnect_by_data(web,&studio);
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; status=1; }
    gtk_widget_destroy(GTK_WIDGET(window));
    return status;
}
