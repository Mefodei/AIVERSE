#pragma once
#include "apps/studio-native/StudioCaptionFont.h"
#include "apps/studio-native/StudioLuaPanel.h"
#include "apps/studio-native/StudioWorldProcessesGizmos.h"
#include "engine/platform/Platform.h"

namespace aiverse::studio {
inline void checkSceneLabels(std::unique_ptr<gfx::Device> device,const std::filesystem::path& out,
                             const std::string& assets) {
    platform::setEngineAssetsDir(assets);
    StudioCaptionFont font(assets);
    const auto glyphs=font.layout("БЯA?éΩ");
    if(glyphs.glyphs.size()!=6)throw std::runtime_error("Missing UI font or invalid UTF-8 count");
    for(size_t i=0;i<glyphs.glyphs.size();++i){
        if(glyphs.glyphs[i].glyph->runs.empty())throw std::runtime_error("Empty caption mask");
        for(size_t j=0;j<i;++j)if(glyphs.glyphs[i].glyph==glyphs.glyphs[j].glyph)
            throw std::runtime_error("Missing distinct caption glyphs");
    }
    for(std::string last:{"Z","Я","€","🌍"}){
        std::string prefix;
        for(int i=0;i<63;++i)prefix+="Б";
        const auto expected=prefix+last;
        auto text=expected+"extra";
        StudioCaptionFont::limitLabel(text);
        if(text!=expected || font.layout(text).glyphs.size()!=64)
            throw std::runtime_error("Invalid character limit");
    }
    StudioScene scene(std::move(device));
    editor::MapDoc doc;doc.reset(8,8);
    doc.data.extra.set("terrainPresentation",Json::string("legacy"));
    scene.setShotCamera(4,0,4,10,0,.8f);
    scene.setOrientationGizmo(false);
    constexpr int width=640,height=360;
    const StudioSceneDocument document{"demo","labels.json","history",1,doc.revision};
    const auto project=out/"caption-fixture";
    std::filesystem::create_directories(project/"editor");
    std::ofstream(project/"editor/extensions.lua")<<R"(
function scene_gizmos(ctx)
    return {{kind="label",text=ctx.time==0 and "Скала • Café 42" or "Почва • Café 42"}}
end
)";
    StudioLuaPanel panel;
    const auto labels=[&](double time){
        StudioLuaContext ctx;ctx.time=time;
        const auto shapes=panel.gizmos(project.string(),ctx);
        if(shapes.items().size()!=1 || shapes[0].getStr("kind")!="label")
            throw std::runtime_error("Missing Lua label");
        StudioScene::OverlayShape label;
        label.kind=4;label.text=shapes[0].getStr("text");label.a={1,.5f,3};
        label.r=255;label.g=64;label.bl=220;
        scene.setOverlayShapes({label,worldprocess_gizmos::makeLabel({1,.5f,5},"Ветер • Wind 12",64,220,255)});
    };
    const auto capture=[&](const char* name,double time,bool clean){
        labels(time);
        editor::SceneScreenshotOptions options;
        options.width=width;options.height=height;options.clean=clean;
        auto sample=std::make_shared<std::promise<std::vector<uint8_t>>>();
        auto ready=sample->get_future();
        scene.requestMapCapture(document,options,[sample](int,int,std::vector<uint8_t> pixels){
            sample->set_value(std::move(pixels));
        });
        scene.renderMapOutput(document,width,height,[&](int w,int h){
            scene.frame(w,h,doc,false,"","",Json{},0);
        });
        for(int i=0;i<80 && ready.wait_for(std::chrono::milliseconds(4))!=std::future_status::ready;++i)
            scene.serviceMapCaptureReadback();
        if(ready.wait_for(std::chrono::seconds(2))!=std::future_status::ready)
            throw std::runtime_error("Caption readback timeout");
        const auto pixels=ready.get();
        if(pixels.size()!=width*height*4)throw std::runtime_error("Wrong caption capture size");
        std::ofstream file(out/name,std::ios::binary);
        file<<"P6\n"<<width<<" "<<height<<"\n255\n";
        std::vector<uint8_t> mask;
        for(size_t i=0;i<pixels.size();i+=4){
            file.write(reinterpret_cast<const char*>(&pixels[i]),3);
            mask.push_back(pixels[i]>150 && pixels[i+1]<130 && pixels[i+2]>135 ? 1 :
                           pixels[i]<130 && pixels[i+1]>150 && pixels[i+2]>150 ? 2 : 0);
        }
        if(!file)throw std::runtime_error("Caption capture write failed");
        return mask;
    };
    const auto a=capture("labels.ppm",0,false);
    const auto b=capture("renamed.ppm",1,false);
    const auto clean=capture("clean.ppm",1,true);
    int changed=0,world=0,leaked=0;
    for(size_t i=0;i<a.size();++i){
        changed+=(a[i]==1)!=(b[i]==1);
        world+=a[i]==2 && b[i]==2;
        leaked+=clean[i]!=0;
    }
    std::cout<<"Caption pixels changed="<<changed<<" world="<<world<<" clean="<<leaked<<"\n";
    if(changed<30 || world<30 || leaked)throw std::runtime_error("Incorrect UTF-8 Scene label masks");
    scene.setContinuousRedraw(false);
    const auto draw=[&]{scene.frame(160,160,doc,false,"","",Json{},0);};
    const auto skipped=scene.framesSkipped();
    for(int i=0;i<400 && scene.framesSkipped()==skipped;++i)draw();
    if(scene.framesSkipped()==skipped)throw std::runtime_error("Labels did not settle");
    const auto drawn=scene.framesDrawn();
    labels(1);draw();
    if(scene.framesDrawn()!=drawn)throw std::runtime_error("Unchanged label redrawn");
    labels(0);draw();
    if(scene.framesDrawn()!=drawn+1)throw std::runtime_error("Renamed label not redrawn");
}
}
