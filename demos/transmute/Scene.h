#pragma once
#include "engine/render/ImGuiLayer.h"

namespace transmute_demo {
// Coordinates in the logical window of the active AIVERSE device.
struct Panel { float x, y, width; };
struct Scene {
    aiverse::render::ImGuiLayer layer;
    double accumulated = 0;
    float opening = 0;
    bool init(aiverse::gfx::Device&);
    void frame(aiverse::gfx::Device&, double dt, Panel left, Panel right, bool russian, bool nativeControls);
};
}
extern "C" {
int initialize();
void tick();
void pulse(int device, int widget);
void cancelInput();
double readLab(int field);
}
