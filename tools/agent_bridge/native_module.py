#!/usr/bin/env python3
"""Generate a project C++ gameplay module for a LivePatch logic edit (docs/livepatch.md, Stage 34).

Gameplay logic ships as C++ in the project's native modules (docs/native-modules.md).
Use tools/libraries/native_codegen.py for strict typed ECS schemas that rebuild on changes.
This generator preserves arbitrary LOGIC regions, live configuration and Lua twins through NativeState.
It
writes <project>/native/<id>/ (CMakeLists.txt and <Name>Module.cpp) and adds the module to rules.json
"nativeModules". Parameters come from the rules.json "config" object, are validated, kept in NativeState (rollback,
save states, replay) and can be changed in a running Debug build through the LivePatch Logic target native:<id>
(Stage 33); the code itself takes effect from the next build. The agent writes the logic between the LOGIC markers;
regenerating keeps those regions unless new ones are given.

  native_module.py new --project DIR --id pulse --param period:int=20:1 --param amount:fixed=1.5 \
      [--logic-setup FILE] [--logic-tick FILE] [--twin-tick FILE] [--title TEXT] [--bundle OUT.json] [--dry-run]

Every module also gets its Lua twin native/<id>/<id>.twin.lua (LivePatch Stage 39, docs/native-modules.md "Lua
twins"): the same tick logic in deterministic simulation Lua, between the twin's LOGIC-TICK markers (--twin-tick;
kept on regeneration). Setup and configuration stay C++. Keep both regions equal: aiverse_headless --lua-twin-parity
compares them every tick, and devices that cannot load code preview edits through lua:<id>.

Parameter form NAME:KIND=DEFAULT[:MIN]; KIND is int, fixed, bool, type (a rules type id) or resource.
--bundle writes the project patch bundle (repo-relative files with sha256/bytes and a base64 unified diff) for
livepatch_record_project_patch and tools/agent_bridge/carry_over.py. --dry-run writes nothing to the project.
"""
import argparse
import base64
import difflib
import hashlib
import json
import pathlib
import re
import sys

ID = re.compile(r"[a-z][a-z0-9_]{0,47}")
PARAM = re.compile(r"([a-z][A-Za-z0-9_]{0,31}):(int|fixed|bool|type|resource)=([^:]*)(?::(-?[0-9]+(?:\.[0-9]+)?))?")
NUMBER = re.compile(r"-?(0|[1-9][0-9]*)(\.[0-9]+)?")
INTEGER = re.compile(r"-?(0|[1-9][0-9]*)")
MARKERS = ("SETUP", "TICK")


class GenError(ValueError):
    pass


def camel(module_id):
    return "".join(p[:1].upper() + p[1:] for p in module_id.split("_") if p)


def parse_param(text):
    m = PARAM.fullmatch(text)
    if not m:
        raise GenError(f"parameter {text!r}: expected NAME:KIND=DEFAULT[:MIN]")
    name, kind, default, minimum = m.groups()
    if kind == "int" and not INTEGER.fullmatch(default):
        raise GenError(f"{name}: integer default expected")
    if kind == "fixed" and not NUMBER.fullmatch(default):
        raise GenError(f"{name}: plain decimal default expected")
    if kind == "bool" and default not in ("true", "false"):
        raise GenError(f"{name}: true or false expected")
    if kind in ("type", "resource") and not re.fullmatch(r"[A-Za-z0-9_.\-]{1,64}", default):
        raise GenError(f"{name}: {kind} id expected")
    if minimum is not None and kind not in ("int", "fixed"):
        raise GenError(f"{name}: a minimum only applies to int and fixed")
    if minimum is not None and kind == "int" and not INTEGER.fullmatch(minimum):
        raise GenError(f"{name}: integer minimum expected")
    if minimum is not None and float(default) < float(minimum):
        raise GenError(f"{name}: default below the minimum")
    return {"name": name, "kind": kind, "default": default, "min": minimum}


def config_value(p):
    if p["kind"] in ("int", "fixed"):
        return json.loads(p["default"])
    if p["kind"] == "bool":
        return p["default"] == "true"
    return p["default"]


def cxx_string(s):
    return json.dumps(s)


def read_params_body(module_id, params):
    lines = []
    keys = ", ".join(cxx_string(p["name"]) for p in params)
    lines.append(f"    static const char* const known[] = {{{keys}{', ' if params else ''}nullptr}};")
    lines.append("    for (const auto& [key, value] : config.members()) {")
    lines.append("        bool ok = false;")
    lines.append("        for (const char* const* k = known; *k; ++k) ok = ok || key == *k;")
    lines.append("        if (!ok) return fail(why, \"unknown config key '\" + key + \"'\");")
    lines.append("        (void)value;")
    lines.append("    }")
    for p in params:
        n, k, key = p["name"], p["kind"], cxx_string(p["name"])
        slot = cxx_string("cfg." + n)
        lines.append(f"    {{   // {n}: {k}, default {p['default']}" + (f", min {p['min']}" if p["min"] else ""))
        lines.append(f"        const Json& v = config[{key}];")
        if k == "int":
            lines.append(f"        if (!v.isNull() && (!v.isNumber() || q16(v.fx()) % kQ16One != 0)) return fail(why, \"{n}: integer expected\");")
            lines.append(f"        const int64_t x = v.isNull() ? int64_t({p['default']}) : v.fx().toInt();")
            if p["min"] is not None:
                lines.append(f"        if (x < int64_t({p['min']})) return fail(why, \"{n}: below {p['min']}\");")
            lines.append(f"        out.values[{slot}] = x;")
        elif k == "fixed":
            lines.append(f"        if (!v.isNull() && !v.isNumber()) return fail(why, \"{n}: number expected\");")
            lines.append(f"        const Real x = v.isNull() ? Json::numberText({cxx_string(p['default'])}).fx() : v.fx();")
            if p["min"] is not None:
                lines.append(f"        if (x < Json::numberText({cxx_string(p['min'])}).fx()) return fail(why, \"{n}: below {p['min']}\");")
            lines.append(f"        out.values[{slot}] = q16(x);")
        elif k == "bool":
            lines.append(f"        if (!v.isNull() && v.type() != Json::Type::Bool) return fail(why, \"{n}: boolean expected\");")
            lines.append(f"        out.values[{slot}] = v.isNull() ? {1 if p['default'] == 'true' else 0} : (v.boolean() ? 1 : 0);")
        else:
            finder = "findType" if k == "type" else "findResource"
            lines.append(f"        if (!v.isNull() && !v.isString()) return fail(why, \"{n}: {k} id expected\");")
            lines.append(f"        const int x = game.rules().{finder}(v.isNull() ? std::string({cxx_string(p['default'])}) : v.str());")
            lines.append(f"        if (x < 0) return fail(why, \"{n}: unknown {k}\");")
            lines.append(f"        out.values[{slot}] = x;")
        lines.append("    }")
    return "\n".join(lines)


def render_cpp(module_id, title, params, regions):
    name = camel(module_id)
    reg = {m: regions.get(m, "").rstrip("\n") for m in MARKERS}

    def region(m, indent):
        body = reg[m]
        inner = ("\n" + body) if body else ""
        return f"{indent}// LOGIC-{m}-BEGIN (agent-written; kept on regeneration){inner}\n{indent}// LOGIC-{m}-END"
    param_doc = "\n".join(f"//   {p['name']}: {p['kind']} = {p['default']}" + (f" (min {p['min']})" if p["min"] else "")
                          for p in params) or "//   (none)"
    return f"""// {title}: project C++ gameplay module (docs/native-modules.md), generated by
// tools/agent_bridge/native_module.py for a LivePatch logic edit (docs/livepatch.md Stage 34).
// Gameplay logic lives here, never in Lua. Parameters are read from rules.json "config", validated and kept in
// NativeState as cfg.<name> (Fixed values as raw); a running Debug build can change them through the LivePatch
// Logic target native:{module_id} (Stage 33). Edit only between the LOGIC markers; regenerate for parameter changes.
// Parameters:
{param_doc}
#include "engine/game/GameCore.h"
#include "engine/game/Native.h"
#include <memory>
#include <stdexcept>
#include <string>

namespace {{
using namespace aiverse;
using namespace aiverse::game;

bool fail(std::string* why, const std::string& reason) {{
    if (why) *why = reason;
    return false;
}}

// Validates the whole config first; `out` receives cfg.* values only when everything is valid.
bool readParams(const GameCore& game, const Json& config, NativeState& out, std::string* why) {{
    (void)game;
    if (!config.isObject()) return fail(why, "config must be an object");
{read_params_body(module_id, params)}
    return true;
}}

struct {name}Module {{
    static void setup(GameCore& game, Simulation& sim, NativeState& state, const Json& config) {{
        std::string why;
        NativeState params;
        if (!readParams(game, config, params, &why)) throw std::runtime_error("native module '{module_id}': " + why);
        for (const auto& [key, value] : params.values) state.values[key] = value;
        (void)sim;
{region("SETUP", "        ")}
    }}
    static void tick(GameCore& game, Simulation& sim, NativeState& state) {{
        (void)game; (void)sim; (void)state;
{region("TICK", "        ")}
    }}
    // LivePatch Stage 33: config reload at a paused tick boundary (also during replay). Validate everything first;
    // on success only the cfg.* values change, logic state is kept.
    static bool liveConfig(GameCore& game, Simulation&, NativeState& state, const Json&, const Json& next,
                    bool migrate) {{
        NativeState params;
        if (!readParams(game, next, params, nullptr)) return false;
        if (migrate)
            for (const auto& [key, value] : params.values) state.values[key] = value;
        return true;
    }}
}};
}} // namespace

std::unique_ptr<NativeModule> create{name}Module() {{ return NativeModule::bind<{name}Module>(); }}

#if defined(AIVERSE_NATIVE_HOT)   // desktop Debug hot-reload library (docs/livepatch.md Stage 35)
#include "engine/game/NativeAbi.h"
AIVERSE_NATIVE_MODULE_EXPORT({module_id}, 1, create{name}Module)
#endif
"""


def render_cmake(module_id):
    name = camel(module_id)
    return (f"# Generated by tools/agent_bridge/native_module.py (docs/livepatch.md Stage 34).\n"
            f"aiverse_native_module(ID {module_id} VERSION 1 ENTRY create{name}Module SOURCES {name}Module.cpp)\n")


TWIN_KIND = {"int": "integer", "fixed": "fixed, stored raw: fx.raw(v)", "bool": "0 or 1",
             "type": "type index: twin.type_name(v)", "resource": "resource index: twin.resource_name(v)"}


def render_twin(module_id, title, params, tick):
    body = tick.rstrip("\n")
    inner = ("\n" + body) if body else ""
    param_doc = "\n".join(f'--   s.v["cfg.{p["name"]}"]: {TWIN_KIND[p["kind"]]}' for p in params) or "--   (none)"
    return f"""-- {title}: Lua twin of native/{module_id}/{camel(module_id)}Module.cpp, generated by
-- tools/agent_bridge/native_module.py (docs/livepatch.md Stage 39). Debug-only preview form: C++ is the source of truth.
-- Mirror the C++ LOGIC-TICK block between the markers below (deterministic simulation Lua: integers and fx, no
-- floats; module state in s.v / s.a). aiverse_headless --lua-twin-parity checks both every tick. Parameters:
{param_doc}
function tick(s)
  -- LOGIC-TICK-BEGIN (agent-written; kept on regeneration){inner}
  -- LOGIC-TICK-END
end
"""


def existing_twin_tick(text):
    r = re.search(r"-- LOGIC-TICK-BEGIN[^\n]*\n(.*?)^[ \t]*-- LOGIC-TICK-END", text, re.S | re.M)
    return r.group(1) if r else ""


def existing_regions(text):
    out = {}
    for m in MARKERS:
        r = re.search(rf"// LOGIC-{m}-BEGIN[^\n]*\n(.*?)^[ \t]*// LOGIC-{m}-END", text, re.S | re.M)
        if r:
            out[m] = r.group(1)
    return out


def indent(body, spaces=8):
    pad = " " * spaces
    return "\n".join((pad + line.strip("\n")) if line.strip() else "" for line in body.strip("\n").split("\n"))


def add_to_rules(text, module_id, config):
    """Adds {"id","config"} to rules.json "nativeModules" textually (comments and layout stay)."""
    entry = json.dumps({"id": module_id, "config": config}, separators=(", ", ": "))
    m = re.search(r'"nativeModules"\s*:\s*\[', text)
    if m:
        if re.search(r'"id"\s*:\s*' + re.escape(json.dumps(module_id)), text[m.end():]):
            return text   # already listed (config edits go through livepatch Logic native:<id> or a manual diff)
        rest = text[m.end():]
        empty = re.match(r"\s*\]", rest) is not None
        return text[:m.end()] + entry + ("" if empty else ", ") + rest
    brace = re.search(r"^\s*\{", text, re.M)
    if not brace:
        raise GenError("rules.json: no top-level object")
    return text[:brace.end()] + f'\n  "nativeModules": [{entry}],' + text[brace.end():]


def bundle(changes):
    """changes: [(relpath, old_text_or_None, new_text)] -> project patch bundle for livepatch_record_project_patch."""
    files, diff = [], []
    for rel, old, new in changes:
        data = new.encode()
        files.append({"path": rel, "sha256": hashlib.sha256(data).hexdigest(), "bytes": len(data)})
        diff.extend(difflib.unified_diff((old or "").splitlines(True), new.splitlines(True),
                                         fromfile="/dev/null" if old is None else f"a/{rel}", tofile=f"b/{rel}"))
    text = "".join(line if line.endswith("\n") else line + "\n\\ No newline at end of file\n" for line in diff)
    return {"files": sorted(files, key=lambda f: f["path"]), "diff_base64": base64.b64encode(text.encode()).decode()}


def add_subdirectory(text, module_id):
    """native/CMakeLists.txt with add_subdirectory(<id>) present (appended once; other lines stay)."""
    if text is None:
        text = "# Project C++ native modules (docs/native-modules.md); one add_subdirectory per module.\n"
    if re.search(r"^\s*add_subdirectory\(\s*%s\s*\)" % re.escape(module_id), text, re.M):
        return text
    if text and not text.endswith("\n"):
        text += "\n"
    return text + f"add_subdirectory({module_id})\n"


def generate(project, module_id, params, title=None, logic=None, twin_tick=None):
    """Returns [(relpath, old_text_or_None, new_text)] without writing."""
    if not ID.fullmatch(module_id or ""):
        raise GenError("module id: lowercase letters, digits and _ (letter first, <= 48)")
    names = [p["name"] for p in params]
    if len(set(names)) != len(names):
        raise GenError("duplicate parameter")
    project = pathlib.Path(project)
    rules_path = project / "rules.json"
    if not rules_path.is_file():
        raise GenError("project has no rules.json")
    name = camel(module_id)
    cpp_rel = f"native/{module_id}/{name}Module.cpp"
    cmake_rel = f"native/{module_id}/CMakeLists.txt"
    old_cpp = (project / cpp_rel).read_text(encoding="utf-8") if (project / cpp_rel).is_file() else None
    regions = existing_regions(old_cpp) if old_cpp else {}
    for k, v in (logic or {}).items():
        if k not in MARKERS:
            raise GenError(f"unknown logic region {k}")
        if "LOGIC-" in v:
            raise GenError("logic text must not contain LOGIC markers")
        regions[k] = indent(v) + "\n"
    cpp = render_cpp(module_id, title or name, params, regions)
    twin_rel = f"native/{module_id}/{module_id}.twin.lua"
    old_twin = (project / twin_rel).read_text(encoding="utf-8") if (project / twin_rel).is_file() else None
    if twin_tick is not None:
        if "LOGIC-" in twin_tick:
            raise GenError("twin logic must not contain LOGIC markers")
        tick = indent(twin_tick, 2) + "\n"
    else:
        tick = existing_twin_tick(old_twin) if old_twin else ""
    twin = render_twin(module_id, title or name, params, tick)
    cmake = render_cmake(module_id)
    old_cmake = (project / cmake_rel).read_text(encoding="utf-8") if (project / cmake_rel).is_file() else None
    old_rules = rules_path.read_text(encoding="utf-8")
    new_rules = add_to_rules(old_rules, module_id, {p["name"]: config_value(p) for p in params})
    # engine/game/native/Build.cmake builds <project>/native/CMakeLists.txt: list the module there (created if missing).
    top_rel = "native/CMakeLists.txt"
    old_top = (project / top_rel).read_text(encoding="utf-8") if (project / top_rel).is_file() else None
    new_top = add_subdirectory(old_top, module_id)
    changes = []
    for rel, old, new in ((top_rel, old_top, new_top), (cmake_rel, old_cmake, cmake), (cpp_rel, old_cpp, cpp),
                          (twin_rel, old_twin, twin), ("rules.json", old_rules, new_rules)):
        if old != new:
            changes.append((rel, old, new))
    return changes


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="command", required=True)
    n = sub.add_parser("new", help="generate or regenerate a module")
    n.add_argument("--project", required=True)
    n.add_argument("--id", required=True)
    n.add_argument("--title")
    n.add_argument("--param", action="append", default=[])
    n.add_argument("--logic-setup")
    n.add_argument("--logic-tick")
    n.add_argument("--twin-tick")
    n.add_argument("--bundle")
    n.add_argument("--dry-run", action="store_true")
    a = ap.parse_args(argv)
    try:
        logic = {}
        if a.logic_setup:
            logic["SETUP"] = pathlib.Path(a.logic_setup).read_text(encoding="utf-8")
        if a.logic_tick:
            logic["TICK"] = pathlib.Path(a.logic_tick).read_text(encoding="utf-8")
        twin_tick = pathlib.Path(a.twin_tick).read_text(encoding="utf-8") if a.twin_tick else None
        changes = generate(a.project, a.id, [parse_param(p) for p in a.param], a.title, logic, twin_tick)
        if a.bundle:
            pathlib.Path(a.bundle).write_text(json.dumps(bundle(changes), indent=1) + "\n", encoding="utf-8")
        if not a.dry_run:
            for rel, _, new in changes:
                path = pathlib.Path(a.project) / rel
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(new, encoding="utf-8")
    except (GenError, OSError) as e:
        print(f"native_module: {e}", file=sys.stderr)
        return 2
    print(json.dumps({"module": a.id, "files": [rel for rel, _, _ in changes], "written": not a.dry_run}))
    return 0


if __name__ == "__main__":
    sys.exit(main())
