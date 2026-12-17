// LivePatch Stage 39 — Lua twin of a native module (docs/livepatch.md, docs/native-modules.md "Lua twins").
//
// A project C++ module (native/<id>/) may have a Lua twin (native/<id>/<id>.twin.lua): the same gameplay logic,
// written against the deterministic simulation Lua (docs/scripting.md: integers and fx only) and the state proxy
// `s`. C++ stays the source of truth and the only shipped form. The twin exists so that a Debug build that cannot
// load code (Android, iOS, Web) can change logic on a paused frame: the agent edits the twin and sends it as the
// payload of the LivePatch Kind Logic target lua:<id>; the same edit goes into the C++ module and the rebuilt
// build checks parity from the same tick (Stage 36). A CI parity test runs C++ and twin from one seed and compares
// Simulation::stateChecksum() every tick, so the copies cannot drift apart unnoticed.
//
// The twin wraps the module's active C++ instance. Hook functions the twin defines replace the C++ hook; every
// other hook, the configuration (setup, liveConfig), live edit fields, adoptState, inspection and presentation
// (sceneBodies, viewSnapshot) stay C++. Twin hook functions (all optional, global):
//   tick(s)                                   command(s, cmd)
//   script_command(s, def_id, cmd) -> bool    filter_command(s, cmd) -> bool
// Entities are packed integers (as in the `game` table), Fixed values are fx, cmd is a table
// {type, player, param, flags, tick, seq, target, x, y, z, units = {...}, args = {...}}.
// State: s.v[key] is NativeState::values (integers; Fixed values are stored raw: fx.rawof / fx.raw), s.a[key] is
// a copy of NativeState::arrays[key] (assign a whole table back to change it); nil erases. twin.resource_name(i) and
// twin.type_name(i) turn the rules indices modules keep in state into the names the game table takes.
// The twin keeps no state of its own: globals are frozen after the file runs, and module state lives in `s`.
// A runtime error in a hook is logged once per message, counted, and the hook does nothing for that call
// (deterministic: the same error happens on every machine).
#pragma once
#include "Native.h"
#include <memory>
#include <string>

namespace aiverse::game {

struct LuaTwinStatus {
    bool active = false;
    uint64_t errors = 0;
    std::string lastError;
};

// Compiles a twin around `base` (the C++ instance it shadows). Null with a reason (syntax, float literal, a top-level
// error, a hook function the base module does not declare in hooks()).
std::shared_ptr<NativeModule> makeLuaTwin(std::shared_ptr<NativeModule> base, const std::string& id,
                                          const std::string& source, std::string* why = nullptr);
// The twin's runtime counters (inactive for a C++ instance).
LuaTwinStatus luaTwinStatus(const NativeModule& instance);
// The C++ instance a twin shadows (the instance itself when it is not a twin).
const NativeModule& luaTwinBase(const NativeModule& instance);

} // namespace aiverse::game
