#pragma once
#include "Lab.h"
#include "engine/platform/Platform.h"
#include "engine/platform/input/InputFlowCore.h"
#include <array>
#include <memory>

namespace lab {
inline constexpr std::array exhibits{&chronos,&nexus,&polaris,&palimpsest,&oath,
    &resonance,&parallax,&forensics,&umbra,&fold,&glyph};

class Runtime {
public:
    bool start(int index);
    void cancel() { panel.cancelAll(); }
    void pulse(int device, int widget);
    void step() { sim->step(); }
    int index() const { return selected; }
    const Exhibit& current() const { return *exhibits[selected]; }
    // A session borrows this world only until the next reset or scene change.
    Simulation& simulation() { return *sim; }
    const Simulation& simulation() const { return *sim; }
    std::string status(bool ru) const { return current().status(sim->world(),ru); }
    // The picture of the current tick as a list of solids. The scene ticks at 60 Hz.
    Set picture() const;
private:
    void select(int index);
    std::unique_ptr<Simulation> sim;
    lib::gameplay::inputflow::InputFlow panel;
    int selected = -1;
};
} // namespace lab
