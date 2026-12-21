#include "Runtime.h"
#include "imgui.h"

namespace lab {
namespace {
ImU32 color(uint32_t rgb) { return IM_COL32((rgb>>16)&255,(rgb>>8)&255,rgb&255,255); }
ImDrawList& background() { return *ImGui::GetBackgroundDrawList(); }
}
void Canvas::box(float x,float y,float w,float h,uint32_t rgb,float radius) {
    if (w>0 && h>0) background().AddRectFilled({x,y},{x+w,y+h},color(rgb),radius);
}
void Canvas::line(float x,float y,float x2,float y2,uint32_t rgb,float thickness) {
    background().AddLine({x,y},{x2,y2},color(rgb),thickness);
}
void Canvas::disc(float x,float y,float radius,uint32_t rgb) {
    background().AddCircleFilled({x,y},radius,color(rgb));
}
void Canvas::ring(float x,float y,float radius,uint32_t rgb,float thickness) {
    background().AddCircle({x,y},radius,color(rgb),0,thickness);
}
void Canvas::label(float x,float y,const std::string& value,uint32_t rgb,float size) {
    auto* font=ImGui::GetFont();
    const auto dim=font->CalcTextSizeA(size,10000,0,value.c_str());
    background().AddText(font,size,{x-dim.x*.5f,y-dim.y*.5f},color(rgb),value.c_str());
}
void Runtime::draw(bool ru) const {
    Canvas canvas{ru,simulation().tick()/60.};
    const auto top=color(0x10233a), bottom=color(ink);
    background().AddRectFilledMultiColor({0,0},{800,400},top,top,bottom,bottom);
    for (int y=20;y<400;y+=40)
        for (int x=20;x<800;x+=40) canvas.disc(x,y,1,0x243b53);
    current().draw(simulation().world(),canvas);
}
} // namespace lab
