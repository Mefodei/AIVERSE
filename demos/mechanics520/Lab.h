#pragma once
#include "engine/sim/Simulation.h"
#include <cstdint>
#include <string>

namespace lab {
using namespace aiverse;
struct Text {
    const char* ru;
    const char* en;
    const char* get(bool russian) const { return russian ? ru : en; }
};
// 800 x 400 logical units. All colours are 0xRRGGBB.
// Implemented by the AIVERSE ImGuiLayer renderer. Centre text horizontally and vertically.
struct Canvas {
    bool ru;
    double seconds;
    void box(float x,float y,float width,float height,uint32_t rgb,float radius=0);
    void line(float x,float y,float x2,float y2,uint32_t rgb,float thickness=3);
    void disc(float x,float y,float radius,uint32_t rgb);
    void ring(float x,float y,float radius,uint32_t rgb,float thickness=3);
    void label(float x,float y,const std::string& value,uint32_t rgb=0xf2f6ff,float size=22);
    const char* tr(const char* russian,const char* english) const { return ru ? russian : english; }
};
inline constexpr uint32_t mint=0x65efc3, amber=0xffc468, steel=0x96aec9, ink=0x0b1626,
                          blue=0x74b7ff, violet=0xb19aff, coral=0xff816f, white=0xf2f6ff;
struct Exhibit {
    const char* id;
    Text title, hint, primary, secondary;
    void (*setup)(Simulation&);
    void (*act)(Simulation&, int); // 0 primary, 1 secondary. Only a validated live command calls this.
    std::string (*status)(const World&, bool ru);
    void (*draw)(const World&, Canvas&);
};
extern const Exhibit chronos, nexus, polaris, palimpsest, oath, resonance, parallax, forensics, umbra, fold, glyph;
} // namespace lab
