// Prompts: script-driven choice menus (see Prompts.h, docs/prompts.md), with the `prompt` Lua table.
#include "Prompts.h"
#include <algorithm>
#include "Systems.h"

namespace aiverse::game {

PromptStore* promptStore(Simulation& sim) { return sim.world().resource<PromptStore>(); }

void setupPrompts(Simulation& sim, const Json& rulesJson) {
    if (!rulesJson.getBool("prompts", false)) { sim.world().eraseResource<PromptStore>(); return; }
    sim.world().setResource<PromptStore>();
    assignSides<SidePrompt>(sim.world(), SidePrompt{});
}

const Prompt* promptOf(Simulation& sim, uint8_t player) {
    auto* st = promptStore(sim);
    World& w = sim.world();
    return st && player < sideCount<SidePrompt>(w) && sideOf<SidePrompt>(w, player).prompt.open() ? &sideOf<SidePrompt>(w, player).prompt : nullptr;
}

std::vector<PromptPick> promptPicks(Simulation& sim) {
    std::vector<PromptPick> out;
    if (auto* st = promptStore(sim))
        for (auto& k : st->picks) if (k.tick == sim.tick()) out.push_back(k);
    return out;
}

bool showPrompt(Simulation& sim, uint8_t player, Prompt p) {
    auto* st = promptStore(sim);
    World& w = sim.world();
    if (!st || player == 0 || player >= sideCount<SidePrompt>(w) || p.id.empty() || p.id.find(':') != std::string::npos) return false;
    if (p.options.empty() || p.options.size() > 9 || p.lines.size() > 8) return false;
    sideOf<SidePrompt>(w, player).prompt = std::move(p);
    return true;
}

void closePrompt(Simulation& sim, uint8_t player) {
    auto* st = promptStore(sim);
    if (st && player < sideCount<SidePrompt>(sim.world())) sideOf<SidePrompt>(sim.world(), player).prompt = {};
}

SystemAccess promptCommandAccess() {
    return SystemAccess::named("commands").readResource<SideRoster, NeutralSideOf<SidePrompt>>()
        .write<SidePrompt>().writeResource<PromptStore>().hasOrderedEffects();
}

std::optional<PromptInvocation> consumePrompt(Simulation& sim, const Command& cmd) {
    if (cmd.type != kCmdPrompt) return {};
    auto* st = promptStore(sim);
    if (!st || cmd.player == 0 || cmd.player >= sideCount<SidePrompt>(sim.world())) return {};
    Prompt& p = sideOf<SidePrompt>(sim.world(), cmd.player).prompt;
    std::erase_if(st->picks, [&](const PromptPick& k) { return k.tick != sim.tick(); });
    if (cmd.param == kPromptInteract) {
        if (p.open()) return {};
        st->picks.push_back({sim.tick(), cmd.player, {}, 0});
        return PromptInvocation{"on_interact", {}};
    }
    if (!p.open() || cmd.param < 0 || cmd.param >= int64_t(p.options.size())) return {};
    const auto option = int32_t(cmd.param + 1);
    PromptInvocation call{"on_prompt", p.id + ":" + std::to_string(option)};
    st->picks.push_back({sim.tick(), cmd.player, std::move(p.id), option});
    p = {};
    return call;
}

bool promptCommand(Simulation& sim, GameCore& m, const Command& cmd) {
    if (cmd.type != kCmdPrompt) return false;
    if (auto* vm = m.scripts()) {
        if (auto call = consumePrompt(sim, cmd))
            vm->allowNamed(sim, call->function, cmd.player, call->argument);
    }
    return true;
}

void hashPrompts(Simulation& sim, Hasher& h) {
    auto* st = promptStore(sim);
    if (!st) return;
    for (size_t s = 0; s < sideCount<SidePrompt>(sim.world()); ++s) {
        const Prompt& p = sideOf<SidePrompt>(static_cast<const World&>(sim.world()), s).prompt;
        h.str(p.id); h.str(p.title);
        h.u32(uint32_t(p.lines.size())); for (auto& s : p.lines) h.str(s);
        h.u32(uint32_t(p.options.size())); for (auto& s : p.options) h.str(s);
    }
    for (auto& k : st->picks) { h.u32(k.tick); h.u32(k.player); h.str(k.id); h.i32(k.option); }
}

void ioPrompts(Simulation& sim, Archive& a) {
    auto* st = promptStore(sim);
    if (!st) return;
    World& w = sim.world();
    uint32_t n = uint32_t(sideCount<SidePrompt>(w));
    a(n);
    if (!a.writing() && n != sideCount<SidePrompt>(w)) { a.fail(); return; }
    for (size_t s = 0; s < n; ++s) { Prompt& p = sideOf<SidePrompt>(w, s).prompt; a(p.id, p.title, p.lines, p.options); }
    uint32_t np = uint32_t(st->picks.size());
    a(np);
    if (!a.writing()) { if (np > 100000) { a.fail(); return; } st->picks.assign(np, {}); }
    for (auto& k : st->picks) a(k.tick, k.player, k.id, k.option);
}

} // namespace aiverse::game
