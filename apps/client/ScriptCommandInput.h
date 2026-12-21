// Presentation-only client adapter. The simulation owns command admission.
#pragma once
#include "ClientInputRouting.h"
#include "engine/game/Script.h"
#include "engine/platform/KeyNames.h"
#include "engine/game/ScriptCommandWire.h"
#include "engine/sim/CommonComponents.h"
#include <optional>

namespace aiverse::client::cards {

inline std::string action(const game::ScriptCommandDef& def) { return "Card.Script." + def.id; }

inline void bindDefaults(ClientInputRouting& route, const game::ScriptCommands& defs) {
    for (const auto& def : defs) {
        if (!def.card || def.hotkey.empty()) continue;
        const auto key = platform::keyFromName(def.hotkey);
        if (key != platform::Key::Unknown)
            route.bindCardDefault(action(def), {ei::Device::Keyboard, int(key)}, ei::Trigger::pressed());
    }
}

// Borrow the live client state for a single UI callback, never across ticks.
struct Selection {
    const World& world;
    const game::Rules& rules;
    uint8_t player;
    const std::vector<Entity>& units;

    bool fits(const game::ScriptCommandDef& def) const {
        if (!def.card) return false;
        if (!def.needUnits) return true;
        for (Entity e : units) {
            if (!world.alive(e)) continue;
            const auto* unit = world.tryGetConst<game::Unit>(e);
            const auto* owner = world.tryGetConst<Owner>(e);
            if (!unit || unit->hp <= Real{} || !owner || owner->player != player) continue;
            const auto t = unit->type;
            if ((def.types.empty() && !def.tags) ||
                std::find(def.types.begin(), def.types.end(), t) != def.types.end() ||
                (def.tags && t < rules.types.size() && (rules.types[t].tags & def.tags))) return true;
        }
        return false;
    }

    bool stillTargeting(int index, const std::vector<Entity>& original) const {
        if (units != original || index < 0) return false;
        const auto& defs = game::scriptCommands(world);
        return size_t(index) < defs.size() && defs[index].pick >= 0 && fits(defs[index]);
    }

    int shortcut(const std::vector<std::string>& actions, const std::string& page) const {
        const auto& defs = game::scriptCommands(world);
        for (size_t i = 0; i < defs.size(); ++i) {
            const auto& def = defs[i];
            if (ClientInputRouting::fired(actions, action(def)) &&
                def.cardSlot.getStr("page") == page && fits(def)) return int(i);
        }
        return -1;
    }

    std::optional<Command> plan(int index, Entity target, Vec3 point, bool havePoint) const {
        const auto& defs = game::scriptCommands(world);
        if (index < 0 || size_t(index) >= defs.size()) return {};
        const auto& def = defs[size_t(index)];
        if (!def.mapClick && !fits(def)) return {};
        Command cmd;
        cmd.player = player;
        cmd.type = game::kCmdScript;
        cmd.param = index;
        cmd.units = units;
        for (const auto& arg : def.args) {
            switch (arg.kind) {
            case game::ScriptArgDef::Point:
                if (!havePoint) return {};
                game::appendScriptPoint(cmd, point.x, point.z);
                break;
            case game::ScriptArgDef::Unit:
            case game::ScriptArgDef::Entity: {
                if (!world.alive(target) || !world.has<Transform>(target)) return {};
                const auto* unit = world.tryGetConst<game::Unit>(target);
                if (arg.kind == game::ScriptArgDef::Unit && (!unit || unit->hp <= Real{})) return {};
                const auto* owner = world.tryGetConst<Owner>(target);
                if (arg.own && (!owner || owner->player != player)) return {};
                cmd.args.push_back(int64_t(target.packed()));
                break;
            }
            default: cmd.args.push_back(arg.def); break;
            }
        }
        return cmd;
    }
};

} // namespace aiverse::client::cards
