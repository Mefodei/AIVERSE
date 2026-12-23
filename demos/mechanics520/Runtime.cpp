#include "Runtime.h"

namespace lab {
namespace {
namespace flow = lib::gameplay::inputflow;
constexpr uint16_t primary = 41001, secondary = 41002;
const flow::Control channels[]{
    {flow::Device::MouseButton,0}, {flow::Device::Touch,0},
    {flow::Device::Keyboard,int(platform::Key::Enter)},
    {flow::Device::Keyboard,int(platform::Key::Space)}
};

// GPU-TWIN: exempt — discrete widget and command routing. Simulation stays with ECS owners.
struct Module {
    const Exhibit& exhibit;
    std::string name() const { return exhibit.id; }
    void setup(Simulation& sim, const Json&, const Json&) { exhibit.setup(sim); }
    void applyCommand(Simulation& sim, const Command& cmd) {
        if (cmd.player != 1 || cmd.tick != sim.tick() || cmd.flags || cmd.param ||
            !cmd.args.empty() || !cmd.units.empty() || cmd.target.valid() ||
            cmd.point != Vec3{} || (cmd.type != primary && cmd.type != secondary)) return;
        exhibit.act(sim,cmd.type-primary);
    }
    int result(Simulation&) { return 0; }
    void hashState(Simulation&, Hasher&) {}
};
}

bool Runtime::start(int index) {
    if (sim || index < 0 || index >= int(exhibits.size())) return false;
    flow::InputContext widgets{"MechanicsLab.Panel"};
    if (!panel.defineAction({"Activate",flow::ValueType::Boolean})) return false;
    for (auto channel : channels)
        widgets.bind("Activate",channel,{}, {flow::Trigger::pressed()});
    if (!panel.registerContext(widgets) || !panel.activateContext("MechanicsLab.Panel")) return false;
    select(index);
    return true;
}

Set Runtime::picture() const {
    Set set;
    set.seconds = simulation().tick() / 60.;
    current().draw(simulation().world(), set);
    return set;
}

void Runtime::select(int index) {
    cancel();
    selected = index;
    SimConfig cfg;
    cfg.inputDelayTicks = 0;
    cfg.tickRate = 60;
    cfg.recordCommands = false;
    sim = std::make_unique<Simulation>(cfg,std::make_unique<Module>(Module{current()}));
#ifndef __EMSCRIPTEN__
    sim->setAccessAudit(true);
#endif
    sim->setup(Json::object(),Json::object());
}

void Runtime::pulse(int device,int widget) {
    if (!sim || device < 0 || device >= int(std::size(channels)) ||
        widget < 0 || widget >= 3 + int(exhibits.size())) return;
    panel.setControl(channels[device],1);
    bool active = false;
    for (const auto& event : panel.update(0.f))
        if (event.action == "Activate" && event.phase == flow::Phase::Triggered) active = true;
    panel.setControl(channels[device],0);
    panel.update(0.f);
    if (!active) return;
    if (widget >= 2) {
        select(widget == 2 ? selected : widget - 3);
        return;
    }
    Command cmd;
    cmd.player = 1;
    cmd.type = widget == 0 ? primary : secondary;
    sim->submit(std::move(cmd));
}
} // namespace lab
