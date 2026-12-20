#include "Scene.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace transmute_demo {
using namespace aiverse;
namespace {
constexpr ImU32 color(unsigned rgb, unsigned a = 255) {
    return IM_COL32((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, a);
}
constexpr auto mint = color(0x64efc7), amber = color(0xffbf55), steel = color(0xabced7);
struct Board {
    ImDrawList& draw;
    Panel panel;
    bool ru;
    float scale() const { return panel.width / 500; }
    ImVec2 p(float x, float y) const { return {panel.x + x*scale(), panel.y + y*scale()}; }
    void box(float x,float y,float w,float h,ImU32 tint,float radius=0) {
        draw.AddRectFilled(p(x,y),p(x+w,y+h),tint,radius*scale());
    }
    void line(float x,float y,float u,float v,ImU32 tint,float width=2) {
        draw.AddLine(p(x,y),p(u,v),tint,width*scale());
    }
    void label(float x,float y,std::string text,ImU32 tint=steel,float size=16) {
        auto* font=ImGui::GetFont();
        float px=size*scale();
        auto pos=p(x,y);
        const auto bounds=font->CalcTextSizeA(px,1e5f,0,text.c_str());
        draw.AddText(font,px,{pos.x-bounds.x/2,pos.y-bounds.y/2},tint,text.c_str());
    }
    void arrows(float x,float y) {
        for (int dir : {-1,1}) {
            const float edge=x+dir*20, row=y-dir*6;
            line(x-dir*20,row,edge,row,steel);
            line(edge,row,edge-dir*7,row+dir*6,steel);
        }
    }
    void backdrop() {
        auto top=color(0x102633), bottom=color(0x183947);
        draw.AddRectFilledMultiColor(p(0,0),p(500,270),top,top,bottom,bottom);
        for (int x=10;x<500;x+=20)
            for (int y=10;y<270;y+=20) box(x,y,1.3f,1.3f,color(0xc0e4ef,39));
    }
    void mass(float opening) {
        backdrop();
        const auto accent=readLab(2) ? mint : amber;
        const auto kg=[&](int field){return std::to_string(int(readLab(field)))+(ru?" кг":" kg");};
        box(25,216,450,10,color(0x081d26),3);
        box(25,209,450,9,color(0x76909c),3);
        draw.AddCircle(p(88,136),26*scale(),color(0x7094a3),40,13*scale());
        box(34,141,108,68,color(0x537989),12);
        draw.AddRectFilledMultiColor(p(40,146),p(135,203),steel,color(0x446274),
                                     color(0x354f60),color(0x789bac));
        box(45,157,86,35,color(0x193441),8);
        label(88,174,kg(1),color(0xf6ffff),20);
        label(88,66,ru?"Гиря":"Weight");
        arrows(179,128);
        const float y=151+opening*11;
        box(210,187,115,22,color(0x0b202a),4);
        box(250,y+45,35,12,color(0x4f6974),2);
        box(208,y+33,119,12,accent,4);
        draw.AddCircleFilled(p(267,y),33*scale(),color(0xb46717));
        draw.AddCircleFilled(p(267,y-2),32*scale(),color(0xffc553));
        draw.AddCircle(p(267,y-2),27*scale(),color(0xffecb7),40,3*scale());
        draw.AddCircle(p(267,y-2),25*scale(),color(0xc4882d),40,1.5f*scale());
        label(267,y-2,kg(0),color(0x532c0b),18);
        label(267,66,ru?"Монета":"Coin");
        line(267,226,267,242,accent);
        line(267,242,407,242,accent);
        line(407,242,407,226,accent);
        box(357,64,100,145,color(0x061c28),5);
        if (opening > .6f) {
            line(391,144,423,144,mint,4);
            line(411,132,423,144,mint,4);
            line(411,156,423,144,mint,4);
        }
        draw.PushClipRect(p(358,68),p(457,209),true);
        for (int j=0;j<7;j++) box(364,79+j*19-opening*135,86,17,color(0x526e7c),2);
        draw.PopClipRect();
        box(352,58,110,23,color(0x8097a4),6);
        for(int x:{355,450}) box(x,77,9,132,steel,2);
        box(391,65,32,8,accent,4);
        label(407,34,ru?"Порог 5 кг":"5 kg threshold",accent,15);
    }
    void bounce() {
        backdrop();
        const float h=float(readLab(5)), peak=float(readLab(6)), remaining=float(readLab(7));
        const auto accent=remaining>0 ? mint : amber;
        const auto percent=[](int field){return std::to_string(std::lround(100*readLab(field)))+"%";};
        for(int i=0;i<4;i++){
            const int y=205-52*i;
            line(205,y,463,y,color(0x60848f,93),1);
            line(450,y,461,y,steel);
            label(476,y,std::to_string(i),steel,14);
        }
        label(86,43,ru?"Пружина":"Spring");
        label(86,70,percent(4),remaining>0?amber:mint,22);
        box(37,206,98,12,color(0x76919d),4);
        for(int i=0;i<6;i++) {
            const auto center=p(86,199-i*17);
            draw.AddEllipse(center,{34*scale(),8*scale()},color(0x7297a8),-.12f,36,7*scale());
            draw.AddEllipse(center,{34*scale(),8*scale()},color(0xd0edf0),-.12f,36,2*scale());
        }
        box(38,100,96,10,steel,4);
        arrows(172,150);
        box(210,222,230,9,color(0x0a1e2b),3);
        box(210,205,230,17,accent,5);
        for(int x=221;x<430;x+=15) line(x,218,x+7,209,color(0x132a34,64),3);
        const float y=188-52*std::max(0.f,h);
        draw.AddEllipseFilled(p(329,203),{(21-3*h)*scale(),3*scale()},color(0x051a26,165));
        if(peak>.01f) {
            const float py=205-52*peak;
            for(int x=222;x<446;x+=11) line(x,py,x+6,py,mint);
            char text[32]; std::snprintf(text,sizeof text,"%.2f %s",peak,ru?"м":"m");
            if(ru) for(char& ch:text) if(ch=='.') ch=',';
            label(261,py-14,text,mint,15);
        }
        draw.AddCircleFilled(p(329,y),17*scale(),color(0xc44431));
        draw.AddCircleFilled(p(328,y-2),15*scale(),color(0xff7350));
        draw.AddCircleFilled(p(325,y-6),9*scale(),color(0xffae76));
        draw.AddCircleFilled(p(323,y-8),4*scale(),color(0xffedd5));
        label(326,250,(ru?"Пол  ":"Floor  ")+percent(3),accent);
        if(remaining>0) box(0,0,500*remaining/6,4,mint);
    }
};
}

bool Scene::init(gfx::Device& dev) {
    return initialize() && layer.init(dev,"engine/assets/fonts/ui.ttf",17);
}

void Scene::frame(gfx::Device& dev,double dt,Panel left,Panel right,bool russian,bool nativeControls) {
    dt=std::clamp(dt,0.,.1);
    accumulated+=dt;
    while(accumulated>=1./60){tick();accumulated-=1./60;}
    float step=float(dt)*2.7f;
    opening+=std::clamp(float(readLab(2))-opening,-step,step);
    layer.newFrame(dt);
    auto& draw=*ImGui::GetBackgroundDrawList();
    Board{draw,left,russian}.mass(opening);
    Board{draw,right,russian}.bounce();
    if(nativeControls) {
        ImGui::SetNextWindowPos({left.x,left.y+left.width*.54f+10});
        ImGui::Begin("TRANSMUTE",nullptr,ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoCollapse);
        const char* labels[]={russian?"Обменять массу":"Swap mass",russian?"Обменять на 6 с":"Swap elasticity for 6 s",
                              russian?"Бросить мяч":"Drop ball",russian?"Сбросить":"Reset"};
        for(int i=0;i<4;++i){
            if(i) ImGui::SameLine();
            ImGui::BeginDisabled(i==1 && readLab(7)>0);
            if(ImGui::Button(labels[i])) pulse(ImGui::GetIO().MouseSource==ImGuiMouseSource_TouchScreen ? 1:0,i);
            ImGui::EndDisabled();
        }
        ImGui::Text("%s: %.0f %s     %s: %.2f %s     %.1f %s",
                    russian?"На плите":"Plate load",readLab(0),russian?"кг":"kg",
                    russian?"Отскок":"Rebound",readLab(6),russian?"м":"m",readLab(7),russian?"с":"s");
        ImGui::End();
    }
    gfx::PassDesc pass;
    pass.clearColor[0]=244.f/255;pass.clearColor[1]=239.f/255;pass.clearColor[2]=229.f/255;
    dev.beginPass(pass);
    layer.render();
    dev.endPass();
}
} // namespace transmute_demo
