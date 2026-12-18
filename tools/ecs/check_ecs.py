#!/usr/bin/env python3
"""ECS only — no objects, ever (CTest ecs_only_engine; owner rule in docs/agents/contracts/architecture-common.md).

Scans engine, library, game, plugin and runtime-app code for five kinds of object-model debt:

  undeclared_system  Simulation::addSystem / insertSystem calls without a SystemAccess declaration
                     (engine/sim/SystemAccess.h): a system must state what it reads and writes
  component_object   fields of `struct *Component` that hold behaviour: std::function, an owning or mutable
                     shared/unique pointer, or a value of a class type that has virtual or non-trivial methods
                     (shared_ptr<const Asset> references to immutable assets are allowed)
  entity_store       member vectors / maps documented as kept per entity ("sorted by entity", "ascending entity
                     index", "per entity index", ...): entity data hidden in a resource or a manager
  entity_map         std::map / std::unordered_map / multimap (also std::pmr) keyed by Entity in any namespace,
                     anywhere, or keyed by uint64_t (packed entity ids) in presentation code (engine/view, engine/fx, engine/audio, apps/client): per-entity state
                     in a manager instead of components
  virtual_sim        `virtual` in simulation code (game, sim, mechanics, actor, vehicles, buildings, physics,
                     world, physis, nav, animation, destruction, fluid, xr, gameplay, libraries): object
                     hierarchies and callback hosts instead of components, events and systems
  captured_host      a system callable (addSystem / insertSystem / wrapSystems) that captures `this`, `*this` or
                     everything by default ([=], [&]): systems are free functions over the World; a host's
                     services are reached through its registration (hostOf, host(sim)), never captured
  gamestate_list     a container of records in `struct GameState` (engine/game): lists of map or scene objects
                     belong on entities or in resources of their own; GameState keeps scalars, Entity handles and
                     derived grids only

Every finding fails. The audit and migration stages are in docs/agents/ecs-only-audit.md.
Usage: check_ecs.py [REPO_ROOT] [--report]"""
import os
import re
import sys

args = [a for a in sys.argv[1:] if not a.startswith("--")]
REPORT = "--report" in sys.argv[1:]
ROOT = args[0] if args else os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SCAN = ("engine", "libraries", "games", "plugins", os.path.join("apps", "client"), os.path.join("apps", "server"),
        os.path.join("apps", "headless"))
SKIP_DIRS = ("third_party", "node_modules")
CODE = (".h", ".hpp", ".cpp", ".mm", ".inc")
SIM_DIRS = tuple(d + "/" for d in (
    "engine/game", "engine/sim", "engine/mechanics", "engine/actor", "engine/vehicles", "engine/buildings",
    "engine/physics", "engine/world", "engine/physis", "engine/nav", "engine/animation", "engine/destruction",
    "engine/fluid", "engine/xr", "engine/gameplay", "libraries/include", "libraries/adapters", "games"))
PRESENTATION_DIRS = ("engine/view/", "engine/fx/", "engine/audio/", "apps/client/")
# The declaration type and the scheduler themselves.
EXEMPT = {"engine/sim/Simulation.h", "engine/sim/Simulation.cpp", "engine/sim/SystemAccess.h"}

SYSTEM_CALL = re.compile(r"\b(?:addSystem|insertSystem)\s*\(")
# insertSystem takes the insertion position before the declaration. An index variable
# is as valid as a literal. Never consider the index itself an access declaration.
INSERT_POSITION = re.compile(r"\s*\*?\s*(?:\d+|[A-Za-z_]\w*)\s*,")
DECLARED_ARG = re.compile(r"\s*(?:std::move\s*\(\s*)?(?:aiverse::)?(?:SystemAccess\b|\w*[Aa]ccess\w*\s*[,)(]|"
                          r"\w*[Dd]ecl\w*\s*[,)])")
COMPONENT = re.compile(r"\bstruct\s+(\w+Component\w*)\s*(?:final\s*)?\{")
CLASS_DEF = re.compile(r"^\s*class\s+(\w+)\s*(?:final\s*)?(?::[^{;]*)?\{", re.M)
BEHAVIOUR_FIELD = re.compile(r"std::function\s*<|(?:shared|unique)_ptr\s*<\s*(?!const\b)[\w:]+")
STORE_COMMENT = re.compile(r"(sorted by (?:entity|entityPacked)|ascending entity|by entity index|per entity index|"
                           r"keyed by entity|indexed by entity)", re.I)
MEMBER_CONTAINER = re.compile(r"std::(?:vector|map|unordered_map|set|unordered_set|deque)\s*<.*>\s*\w+\s*(?:=[^;]*|\{[^}]*\})?;")
# Any namespace qualification (aiverse::, ecs::, ::), std::pmr containers and multimaps count as well.
ENTITY_MAP = re.compile(r"std::(?:pmr::)?(?:unordered_)?(?:multi)?map\s*<\s*(?:::)?(?:\w+::)*Entity\b")
U64_MAP = re.compile(r"std::(?:pmr::)?(?:unordered_)?(?:multi)?map\s*<\s*(?:::)?(?:std::)?uint64_t\s*,")
VIRTUAL = re.compile(r"\bvirtual\b")
HOST_CALL = re.compile(r"\b(?:addSystem|insertSystem|wrapSystems)\s*\(")
HOST_CAPTURE = re.compile(r"(?:^|,)\s*(?:\*?\s*this|[=&])\s*(?:,|$)")
GAME_STATE = re.compile(r"\bstruct\s+GameState\s*(?:final\s*)?\{")
RECORD_LIST = re.compile(r"^\s*(?:std::)?(?:vector|deque|list|map|unordered_map|set|unordered_set)\s*<\s*(.+?)\s*>\s+\w+\s*(?:=[^;]*|\{[^}]*\})?$", re.S)
SCALAR = re.compile(r"^(?:const\s+)?(?:std::)?(?:u?int(?:8|16|32|64)_t|int|unsigned|size_t|bool|char|float|double|"
                    r"(?:aiverse::)?(?:Real|Fixed|Entity)|string)$")


def strip(text):
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    return re.sub(r'"(?:\\.|[^"\\\n])*"', '""', text)


def files():
    for top in SCAN:
        for base, dirs, names in os.walk(os.path.join(ROOT, top)):
            rel_base = os.path.relpath(base, ROOT)
            dirs[:] = sorted(d for d in dirs if not any(os.path.join(rel_base, d).startswith(s) or d == s
                                                         for s in SKIP_DIRS))
            for name in sorted(names):
                if name.endswith(CODE):
                    path = os.path.join(base, name)
                    yield os.path.relpath(path, ROOT).replace(os.sep, "/"), path


def body_at(text, start):
    depth, i = 1, start
    while i < len(text) and depth:
        depth += (text[i] == "{") - (text[i] == "}")
        i += 1
    return text[start:i - 1]


def host_captures(code):
    """Lambdas passed directly to a system registration that capture the host or everything by default."""
    n = 0
    for m in HOST_CALL.finditer(code):
        if code[m.start() - 1:m.start()] == ":" or re.search(r"\b(?:void|auto|bool)\s+$", code[max(0, m.start() - 12):m.start()]):
            continue   # a qualified definition or a declaration of a function with that name
        i, depth = m.end(), 0
        while i < len(code):
            ch = code[i]
            if ch == "[" and depth == 0 and re.search(r"[,(]\s*$", code[m.end() - 1:i]):
                j = code.find("]", i)
                if j < 0:
                    break
                if re.match(r"\s*[({]", code[j + 1:j + 4]) and HOST_CAPTURE.search(code[i + 1:j]):
                    n += 1
                i = j + 1
                continue
            if ch in "([{":
                depth += 1
            elif ch in ")]}":
                if depth == 0:
                    break
                depth -= 1
            i += 1
    return n


def game_state_lists(code):
    """Record containers among the direct fields of struct GameState."""
    n = 0
    for m in GAME_STATE.finditer(code):
        body, depth, flat = body_at(code, m.end()), 0, []
        for ch in body:   # drop nested type bodies (struct Resurface { ... }) and member function bodies
            if ch == "{":
                depth += 1
                flat.append(" ")
            elif ch == "}":
                depth -= 1
            elif depth == 0:
                flat.append(ch)
        for field in "".join(flat).split(";"):
            field = field.strip()
            hit = RECORD_LIST.match(field)
            if hit and not all(SCALAR.match(t.strip()) for t in split_args(hit.group(1))):
                n += 1
    return n


def split_args(text):
    out, depth, cur = [], 0, ""
    for ch in text:
        if ch == "<":
            depth += 1
        elif ch == ">":
            depth -= 1
        if ch == "," and depth == 0:
            out.append(cur)
            cur = ""
        else:
            cur += ch
    return out + [cur]


def behaviour_classes(sources):
    """Classes (not structs) declared in engine and libraries: types with their own methods and invariants."""
    names = set()
    for rel, text in sources:
        if rel.startswith(("engine/", "libraries/")) and rel.endswith((".h", ".hpp")):
            names.update(CLASS_DEF.findall(strip(text)))
    return names - {"World", "Fixed", "Real", "Entity", "Json", "Archive", "Hasher", "Random"}


def scan():
    sources = []
    for rel, path in files():
        with open(path, encoding="utf-8", errors="replace") as f:
            sources.append((rel, f.read()))
    classes = behaviour_classes(sources)
    class_ref = re.compile(r"(?<![\w:])(?:\w+::)*(" + "|".join(sorted(map(re.escape, classes))) + r")\b(?!\s*[(:])") \
        if classes else None
    found = {}
    for rel, text in sources:
        code = strip(text)
        counts = {}
        if rel not in EXEMPT:
            n = 0
            for m in SYSTEM_CALL.finditer(code):
                if code[m.start() - 1:m.start()] in (":",) or re.match(r"\s*\)", code[m.end():]):
                    continue
                before = code[max(0, m.start() - 12):m.start()]
                if re.search(r"\b(?:void|auto|bool)\s+$", before):
                    continue   # a declaration or definition of a function with that name
                arguments = code[m.end():m.end() + 160]
                if m.group().startswith("insertSystem"):
                    position = INSERT_POSITION.match(arguments)
                    if not position:
                        n += 1
                        continue
                    arguments = arguments[position.end():]
                if not DECLARED_ARG.match(arguments):
                    n += 1
            if n:
                counts["undeclared_system"] = n
        n = 0
        for m in COMPONENT.finditer(code):
            body = body_at(code, m.end())
            for line in body.split(";"):
                if "(" in line and ")" in line and "{" in line:
                    continue   # a helper method, not a field
                if BEHAVIOUR_FIELD.search(line) or (class_ref and class_ref.search(line)):
                    n += 1
        if n:
            counts["component_object"] = n
        n = sum(1 for line in text.split("\n") if STORE_COMMENT.search(line) and MEMBER_CONTAINER.search(line))
        if n:
            counts["entity_store"] = n
        n = len(ENTITY_MAP.findall(code))
        if rel.startswith(PRESENTATION_DIRS):
            n += len(U64_MAP.findall(code))
        if n:
            counts["entity_map"] = n
        if rel.startswith(SIM_DIRS):
            n = len(VIRTUAL.findall(code))
            if n:
                counts["virtual_sim"] = n
        if rel not in EXEMPT:
            n = host_captures(code)
            if n:
                counts["captured_host"] = n
        if rel.startswith("engine/game/"):
            n = game_state_lists(code)
            if n:
                counts["gamestate_list"] = n
        if counts:
            found[rel] = counts
    return found


def report(found):
    totals, per = {}, {}
    for rel, counts in found.items():
        for kind, n in counts.items():
            totals[kind] = totals.get(kind, 0) + n
            per.setdefault(kind, []).append((n, rel))
    for kind in sorted(totals):
        print(f"{kind}: {totals[kind]} in {len(per[kind])} files")
        for n, rel in sorted(per[kind], reverse=True)[:8]:
            print(f"    {n:5}  {rel}")


def main():
    if any(arg.startswith("--") and arg != "--report" for arg in sys.argv[1:]) or len(args) > 1:
        sys.exit("Usage: check_ecs.py [REPO_ROOT] [--report]")
    if not os.path.isdir(os.path.join(ROOT, "engine")):
        sys.exit("Missing engine source tree")
    found = scan()
    if REPORT:
        report(found)
    if found:
        for path, counts in sorted(found.items()):
            for kind, count in sorted(counts.items()):
                print(f"{path}: {count} {kind} hit(s); use components and declared systems")
        print(f"FAIL ecs_only_engine: {len(found)} file(s)")
        return 1
    print("PASS ecs_only_engine: zero findings")
    return 0


if __name__ == "__main__":
    sys.exit(main())
