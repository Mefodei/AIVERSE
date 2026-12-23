#pragma once
#include "demos/shared/Shapes.h"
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
// What a scene shows: solids in metres around the middle of a paved place. x right, y up, z towards the viewer.
// main.cpp draws them with the engine's Renderer3D. All colours are 0xRRGGBB.
struct Set : demo::Shapes {
    double seconds = 0;
    float beat(float speed) const { return float(std::fmod(seconds * speed, 1.)); }
};
inline constexpr uint32_t mint=0x65efc3, amber=0xffc468, steel=0x96aec9, ink=0x1a2638,
                          blue=0x74b7ff, violet=0xb19aff, coral=0xff816f, white=0xf2f6ff, stone=0x8d9099, slate=0x4c5f78, wood=0xa8703c, gold=0xf0b040;
struct Exhibit {
    const char* id;
    Text title, hint, primary, secondary;
    void (*setup)(Simulation&);
    void (*act)(Simulation&, int); // 0 primary, 1 secondary. Only a validated live command calls this.
    std::string (*status)(const World&, bool ru);
    void (*draw)(const World&, Set&);
};
inline float num(Real v) { return float(v.toDouble()); }
using demo::Paint;
using render::float3;
extern const Exhibit chronos, nexus, polaris, palimpsest, oath, resonance, parallax, forensics, umbra, fold, glyph;
} // namespace lab
