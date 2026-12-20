# Scripting (Lua)

> **Rule (2026-12-05): gameplay logic is C++; Lua is for UI logic only.** Write match rules, victory
> conditions, event reactions, player command handlers and AI as a project C++ module (`native/`,
> [native-modules.md](native-modules.md)); rules commands name their module with `"native"`. Use Lua for
> UI scripts (`ui/`), view scripts that present events, and LivePatch previews that are never persisted
> ([livepatch.md](livepatch.md)). The simulation still runs rules `"scripts"` so that existing projects keep
> working while they are ported, and `tests/checksums/games/lua_lab` keeps testing that API; new gameplay
> must not be written here. `tools/agent_bridge/lua_policy.py` reports simulation Lua. Porting:
> [native-modules.md](native-modules.md#porting-gameplay-lua-to-c), the rule: [lua-coverage.md](lua-coverage.md).

Mechanics that the data blocks of `rules.json` can't express are written as **Lua 5.4 scripts** in
the game folder. Scripts are content: they are read when a match starts, packed into
`content.rpak` like any other file, edited in the editor with hot reload, and the engine never has
to be rebuilt.

There are two kinds of scripts:

| | simulation scripts | view scripts |
|---|---|---|
| listed in | rules / map `"scripts": ["scripts/x.lua"]` | rules / map `"viewScripts": ["scripts/view/x.lua"]` |
| runs | inside the deterministic tick, on every machine of a match, in replays | on the local machine only, every frame |
| numbers | integers and `fx` (fixed point); **no floats** | normal Lua numbers |
| may | read and change the game (`game.*` actions) | read the game, show notices / effects / sounds |

A game without `"scripts"` runs only the engine's standard library (below): no "scripts" system, no budget, identical checksums.

```json
// rules.json
{
  "scripts": ["scripts/rules.lua", "scripts/abilities.lua"],
  "scriptBudget": 1000000,            // optional: VM instructions per tick for all simulation scripts
  "types": {
    "archer": {"abilities": [{"id": "mend", "target": "none", "cooldown": 20, "autocast": true,
                "effects": [{"type": "script", "fn": "chain_heal", "jumps": 3, "amount": 60}]}]}
  }
}
```

Sample: `templates/scripted` (Iron and Gold + a war chest, veterans, a scripted chain heal and a
custom defeat condition).

## A first script

```lua
-- scripts/rules.lua
local util = require("lib.util")            -- scripts/lib/util.lua (only files of the game)

function on_start()                          -- global on_<event> functions are handlers
  state.kills = {}                           -- persistent data lives in `state`
  game.message(0, "Hold the bridge!")        -- 0 = every player
end

-- every 30 seconds the player with the most units gets 50 gold
every(30, function(tick)
  local best, most = nil, -1
  for _, p in ipairs(game.players()) do
    local n = game.count{owner = p, kind = "unit"}
    if game.player_alive(p) and n > most then best, most = p, n end
  end
  if best then game.give(best, "gold", 50) end
end)

on("unit_died", function(e)
  state.kills[e.owner] = (state.kills[e.owner] or 0) + 1
  if state.kills[e.owner] >= 50 then game.defeat(e.owner) end
end)
```

## Determinism rules (simulation scripts)

Lockstep multiplayer and replays re-run the same scripts on every machine and must get bit-identical
results on Windows, macOS, iOS, Android and the web. The engine enforces most of it; the rest is a
small contract.

### Numbers: integers and `fx`

Lua 5.4 has integers and floats. Floats can differ between platforms, so a simulation script never
sees one:

1. **Float literals are rejected when a file loads** — `x * 1.5`, `1e3`, `.5`, `0x1p4` give
   `scripts/x.lua:12: float literal 1.5 - use fx("1.5") or an integer`.
2. **Float arithmetic raises an error** — `/` and `^` always produce floats in Lua, so `7 / 2`,
   `n / 2`, `2 ^ 3` fail with *"float arithmetic is not allowed in simulation scripts (use fx()
   numbers, or // for integer division)"*. Use `7 // 2` (integer division, = 3) or `fx(7) / 2`
   (= 3.5). The guard sits inside the VM (`third_party/lua/aiverse_luaconf.h`), so it also catches
   floats made from strings (`"1.5" + 1`).
3. **Every API function that takes a number accepts only integers or `fx`**; a float gives
   *"got a float - use fx() or integers"*.

`fx` is the engine's fixed-point number (Q47.16, `engine/core/Fixed.h`), the same type all
gameplay math uses:

```lua
local a = fx(3)              -- 3
local b = fx(3, 4)           -- 0.75  (3 / 4)
local c = fx("1.25")         -- 1.25  (decimal string, parsed with integers only)
local d = a * b + 2          -- fx mixes with integers: + - * / // % unary -
if d >= 4 then ... end       -- < <= > >= work between fx and integers
print(d, tostring(c))        -- "4.25"  (formatted without floats)
fx.sqrt(d) fx.abs(x) fx.min(a, b) fx.max(a, b) fx.lerp(a, b, t)
fx.floor(d) fx.ceil(d) fx.round(d) fx.int(d)   -- -> integers (also d:floor() ...)
fx.is(v)  math.type(v) == "fx"
```

**Pitfall:** `fx(1) == 1` is `false` — Lua only calls `__eq` when both values are tables or
userdata. Compare `fx` with `fx` (`v == fx(1)`) or use `<`, `<=`, `>=`.

Values from the game are `fx` when they can be fractional (positions, hp, resources, time) and
integers when they can't (ticks, counts, players, levels, handles). `math` keeps `abs`, `min`, `max`,
`floor`, `ceil`, `sqrt` (→ fx), `tointeger`, `type`, `maxinteger`, `mininteger` and
`math.random` (simulation RNG: `math.random(n)`, `math.random(a, b)` integers, `math.random()` an
fx in [0, 1)). `tonumber("12")` works; `tonumber("1.5")` is an error (use `fx("1.5")`).

### IEEE floats as bit patterns: `f32`, `f64`

A script that must reproduce another program's floating-point results exactly (a port of a game that
simulates in `float`) keeps each value as its IEEE bit pattern in an integer: binary32 as `0..0xffffffff`,
binary64 as the signed 64-bit reinterpretation (`BitConverter.DoubleToInt64Bits`). The `f32` and `f64`
tables do one correctly rounded IEEE operation per call (round to nearest even; NaN results are the
canonical quiet NaN `0x7fc00000` / `0x7ff8000000000000`), so results are identical on every platform:

| | |
|---|---|
| `f32.add/sub/mul/div(a, b)`, `f32.sqrt(a)` | binary32 arithmetic |
| `f32.dot2(a, b, c, d)` | `a*b + c*d` rounded once (fused two-term dot product) |
| `f32.fromint(i)`, `f32.tof64(a)` | integer → binary32 (rounded); binary32 → binary64 (exact) |
| `f32.lt/le/eq(a, b)` | IEEE comparisons (NaN unordered, `-0 == +0`) |
| `f32.fdot2(a, b, c, d)` | `dot2` of finite operands (a non-finite operand is an error) |
| `f32.sqdist(p, q)` | `fdot2(x, x, y, y)` of `x = p.x - q.x`, `y = p.y - q.y` (tables with `x`, `y`; each difference rounded) |
| `f32.floorint(a)` | floor as an integer; `a` finite with `|a| < 2^31`, otherwise an error |
| `f32.atan2(y, x)`, `f32.sincos(a)` | binary32 atan2 / sine and cosine: an exact series in 96-bit fixed point rounded once (sticky bit), as an integer-only port computes them; `|a| <= 2^33`, finite operands, otherwise an error |
| `f32.segment(walkable, burning, owners, w, h, first, second, from, to)` | four-connected grid walk from point `from` to `to` (corner crossings check both cells): true when every cell is inside, `walkable[c] == true`, not in `burning` (may be nil) and owned by `first` or `second` (may be nil); the crossing parameters are binary32 operations; more than `w + h` steps is false |
| `f32.cellat(p, w, h)` | grid cell `y*w + x` of `x = floorint(p.x)`, `y = floorint(p.y)`, or `-1` outside `0..w-1 × 0..h-1` |
| `f64.add/sub/mul/div(a, b)`, `f64.sqrt(a)`, `f64.fromint(i)`, `f64.tof32(d)`, `f64.lt/le/eq(a, b)` | the same for binary64 |

Arguments must be integers (`f32` ones in range), otherwise the call is an error. Both tables exist in
simulation and view scripts. (Built on the host's IEEE operations with one operation per call, no FMA
contraction and a check of the default floating-point environment: `engine/game/ScriptIeee.cpp`.)

### State: `state`, `game.data(h)`, not upvalues

Everything a script remembers between ticks must be in the global table **`state`**, in an
entity's own table **`game.data(h)`**, or in trigger variables (`game.set_var`). The system
`scripts.flush` follows `scripts` even while gameplay is paused. It commits the global table to
`ScriptStore` and touched entity tables to `ScriptData` with sorted keys. A checksum, snapshot or
save also commits later writes. Rewinding reloads these tables from the world, including when
a snapshot separates two calls in the same tick.

A command with a cooldown starts it only after its handler accepts. The deadline lives in
`ScriptCooldowns` on the issuing seat. Games with user scripts keep their existing archive layout.
For a native handler without user scripts, saves use v19 after the first cooldown starts.
Older native-only saves omitted deadlines and load with commands ready.

Native systems use [hasScriptDataKey](native-modules.md#read-committed-lua-entity-data) after `scripts.flush`.
The Lua key test and unit filter read the same component, with pending edits visible in the current handler.

- **`game.data(h)`** returns the entity's own table (created on first use, gone when the entity
  dies, kept by `transform`). Only tables handed out since the last write are serialized again, and
  only changed ones are re-hashed, so per-unit records belong here, not in one big `state` table:
  ```lua
  local d = game.data(h)            -- {} the first time
  d.morale = (d.morale or 10) - 1
  for _, h in ipairs(game.units{has = "morale"}) do ... end   -- entities whose table has the key
  game.has_data(h, "morale")  game.clear_data(h)
  ```
  View scripts get a read-only copy of the stored table.
  The editor shows these tables too (Inspector «Детали» → «Данные скрипта»; Hierarchy search `d:`); with game.json
  `editor.hierarchy` a key can name the row (`label`) or group the tree (`data:<key>`), docs/editor-world-tree.md.
- Allowed in `state` and `game.data`: integers, `fx`, strings, booleans and nested tables whose keys
  are integers or strings. A value that can't be stored (function, float, table key, cycle) is left
  out of the saved state and logged; keep such values out of persistent tables.
- **Globals are read-only after loading**: assigning a new global in a handler is an error, reading
  an undefined one too (typos show up immediately). Define functions and constants at the top level.
- **Don't change file-level `local` variables from handlers** (`local count = 0` ... `count = count + 1`
  in a handler): such state isn't part of the snapshot, so a rollback can't restore it. Use `state`.
  Constants and helper functions as locals are fine.
- Don't keep references to `state` sub-tables or `game.data` tables in locals across ticks (a rollback
  replaces them); call `game.data(h)` again.

### Order and randomness

- `pairs()` iterates in **sorted key order** (booleans, integers, then strings), never in hash order,
  so loops over tables are deterministic. `sorted_pairs` is the same function. `next` is not
  available (iteration order would leak). Keys of other types can't be iterated with `pairs`.
  `table.count(t)` is the number of entries of `t` (no walk in key order needed just to count).
- `game.units{...}` returns handles sorted by entity index.
- Randomness only from `math.random` / `game.random` (the simulation RNG).
- `tostring` never shows addresses (`"table"`, `"function"`), `string.format("%p")` is refused.
- String hashing and `table.sort` pivots use constant seeds (identical on all machines).
- Not available: `os`, `io`, `debug`, `package`, `load`, `loadfile`, `dofile`, `collectgarbage`,
  `string.dump`; `setmetatable` refuses `__gc` and `__mode` (they depend on garbage collection).

### Budget and errors

- All simulation scripts together get `scriptBudget` VM instructions per tick (default 1,000,000).
  An endless loop is stopped with *"instruction budget exceeded"* — even inside `pcall` — and the
  game goes on; handlers that didn't get to run in that tick are skipped once.
- Any error is logged with `file:line` (headless output, editor **Console** and **Скрипты** windows,
  MCP `play_status.scriptErrors`, `script_check`) and **disables that handler** for the rest of the
  match (deterministically: the flag is simulation state). Functions called from data
  (`"fn"` of effects and trigger hooks) are disabled the same way.
- Loading errors (syntax, float literals, a missing file) skip that file; the match still starts.
- Script cost per tick: `aiverse_headless --tick-times FILE` writes the wall time of every simulation step
  (`tick microseconds` per line).

## Events

Handlers are registered at the top level of a file (while it loads):

| registration | called | argument |
|---|---|---|
| `on("start", fn)` / `function on_start()` | once, first tick | — |
| `on("tick", fn)` / `on_tick` | every tick | tick |
| `every(seconds, fn)` | every N seconds (seconds: integer or fx) | tick |
| `on("unit_died", fn)` / `on_unit_died` | a unit or structure died | `e.unit` (dead handle), `e.owner`, `e.unit_type`, `e.x`, `e.z`, `e.killer` (last damage source, may be dead too), `e.killer_owner` (when the killer lives) |
| `on("spawned" \| "built" \| "trained" \| "upgraded", fn)` | created / construction done / trained / upgraded | `e.unit`, `e.owner`, `e.unit_type` (`trained`: `e.producer`) |
| `on("researched", fn)` | a tech finished | `e.player`, `e.tech`, `e.producer` |
| `on("captured", fn)` | changed owner | `e.unit`, `e.owner`, `e.old_owner`, `e.by` |
| `on("player_defeated", fn)` | a player is out | `e.player`, `e.surrendered` |
| `on("ability", fn)` | a unit used an ability | `e.caster`, `e.player`, `e.ability`, `e.index`, `e.target`, `e.x`, `e.z` |
| `on("damage", fn)` | damage dealt | `e.unit`, `e.source`, `e.player` (source owner), `e.amount` (fx) |
| `on("level_up", fn)` | a hero levelled | `e.unit`, `e.player`, `e.level` |
| `on_area(name, "enter" \| "leave", fn)` | a unit entered / left a map area (map `"areas"`, checked every 5 ticks) | `e.unit`, `e.owner`, `e.area`, `e.x`, `e.z` |
| `game.after(seconds, "fn_name", arg)` | once, at least one tick later. Timers due on the same tick run in registration order | `arg` (storable like `state`) |

Every event table also has `e.event`, `e.tick`, `e.player`. Scripts run in the **scripts** phase at
the end of the tick (after triggers) and see every event of that tick.

**Every other simulation event** works with `on(name, fn)` too and gets a generic table `{event,
player, tick, x, z, unit (a), other (b), value}` plus `unit_type` (spawn / train / build / upgrade
events), `status` (`status_start`, `status_end`), `resource` (`gathered`, `delivered`, `produced`),
`amount` (`damage`), `text` (`message`). Names: `attack hit miss train_started build_placed gathered
not_enough ready_to_place sold region_claimed wave low_power message dug territory room_painted
recruited creature_left picked_up dropped slapped possessed payday player_ability produced delivered
road_built lanes_changed status_start status_end area_start area_trigger area_end projectile_launch
impact chain_jump cast_start channel_start channel_end alert garrison_changed transit_start
transit_end trigger_fired loaded unloaded cycle_phase traded diplomacy item merged objective dialog
camera mission_end learned crew_killed crewed infected submerged trap_fired group_teleport paved
morale turn` (what `unit` / `other` / `value` mean per event: `GameEvent` in engine/game/GameCore.h).
View scripts get the same names with `view.on` (read-only).

**Before-hooks** — global functions the engine calls *before* something happens, in the middle of
the tick (so keep them short; they share the tick budget and don't nest: damage dealt from inside a
hook doesn't call `before_damage` again):

| function | called | return |
|---|---|---|
| `before_damage(e)` | every hit, after armor / mitigation: `e = {unit, source, player, amount, damage_type}` | the new amount (fx / integer, >= 0); nothing = unchanged |
| `before_command(player, c)` | every built-in player command: `c = {type, units, target, x, z, param, queue}` (`type` as in `game.command`) | `false [, reason]` drops it |
| `can_train(player, type, producer)` | a train command passed the engine's checks | `false [, reason]` refuses |
| `can_build(player, type, x, z, builder)` | build order / sidebar placement | `false [, reason]` refuses |
| `can_cast(caster, ability, target, x, z)` | an ability is about to fire (commands, autocast, AI) | `false [, reason]` refuses |

A `reason` string is shown to that player like `game.message`. Games without these functions pay
nothing (the module checks a flag).

## The `game` table

Entities are integer **handles**. A handle of a dead or removed unit is harmless: queries return
`nil` / `false`, actions do nothing.

Queries (simulation and view scripts):

| function | result |
|---|---|
| `game.api_version()` | public API version as a string, e.g. `"5.0"`, shared with C++ and MCP |
| `game.tick()`, `game.time()`, `game.tick_rate()` | tick, seconds (fx), ticks per second |
| `game.players()` | player seats in slot order, including defeated players |
| `game.player(p)` | `{slot, team, alive, name, controller, faction, supply, supply_cap}` or nil for an unknown seat |
| `game.player_alive(p)` | false for a missing or defeated seat. Slots must be in 1..254. Slot 257 never aliases slot 1. |
| `game.team(p)` | team number. An unknown player raises an error. |
| `game.hostile(a, b)` | hostility according to match rules |
| `game.resource(p, "gold")`, `game.resources(p)` | fx / `{gold = fx, ...}` |
| `game.units(filter)`, `game.count(filter)`, `game.nearest(x, z, filter)` | handles sorted by index / count / nearest handle |
| `game.unit(h)` | `{id, type, name, owner, x, y, z, hp, max_hp, energy, structure, under_construction, level, garrison, tags, statuses}` |
| `game.alive(h)`, `game.owner(h)`, `game.type_of(h)`, `game.pos(h)` → x, z, `game.hp(h)` → hp, max | |
| `game.stat(h, "damage")`, `game.has_status(h, "slow")` | effective stat (techs, buffs, statuses) |
| `game.type_info("footman")`, `game.types()` | `{id, name, structure, max_hp, speed, armor, cost, tags, upgrades}` (upgrades: type ids of its in-place upgrades) |
| `game.map_size()` → w, h, `game.passable(x, z [, "ground"\|"air"\|"naval"])`, `game.level(x, z)`, `game.height(x, z)`, `game.area(name)` | map |
| `game.traffic_light(x, z [, "x"\|"z"])` → `"green"`\|`"yellow"`\|`"red"`\|nil | signal of the junction at / next to the point (rules `traffic`, docs/traffic.md) |
| `game.traffic_report(kind, x, z [, offender])` → id\|nil, `game.traffic_incidents()` → `{{id, kind, x, z, state}, ...}` | city incidents (`"injured"`, `"crime"`, `"fire"`, `"wreck"`) and what the services are doing about them (docs/traffic.md) |
| `game.traffic_gang()` → `{state, x, z, car, size, loot}`\|nil, `{robberies, caught, loot}` | the gang of citizens that is out robbing now and the totals (rules `traffic.gangs`) |
| `game.traffic_citizen(h)` → `{state, commute, leg, home, work = {x, z, kind, open}, shift = {from, to}}`\|nil, `game.traffic_clock()` → hour | the citizen behind a person on the street or the car he drives (`commute`: walk / car / bus; `leg` on his way: walk, to_stop, at_stop, drive) and the game day (rules `traffic.population`) |
| `game.traffic_kind(h)` → `"car"`\|`"bus"`\|`"emergency"`\|nil | a vehicle the traffic drives (sirens, HUD) |
| `game.var(name)` | trigger variable (fx) |
| `game.data(h)`, `game.has_data(h, key)` | the entity's own persistent table (view: read-only copy of the table as the simulation scripts hold it now, any unit incl. neutral props) / does it have the key |
| `game.orders(h)`, `game.current_order(h)` | the order queue / its first order: `{order, x, z, target, param, state}` (`order`: `move attack_move attack patrol gather return build repair enter cast dig claim_cell need haul board unload follow rearm trade pick_item merge`) |
| `game.target(h)`, `game.idle(h)` | weapon target (else the current order's target) / no orders, not moving, not fighting, nothing in production |
| `game.facing(h)` → dx, dz, `game.velocity(h)` → vx, vz, `game.path(h)`, `game.energy(h)` → energy, max | `path`: remaining waypoints `{{x, z}, ...}` ending at the goal |
| `game.log(...)`, `print(...)` | script log |

Filter: `{owner = 2, type = "footman", tag = "mechanical", kind = "unit" | "structure", area = "gate", x = 10, z = 12, radius = 6, has = "morale", sort = "id" | "dist", limit = 5}` (all optional; `has`: the entity's `game.data` table has that key; `sort = "dist"`: nearest to x, z first, ties by handle).
Radius queries use a bucket grid of the living units, built on the first radius query and kept while
the script only reads (any action, or C++ running in between, drops it): many `game.units{x, z, radius}`
calls in one handler cost one pass over the units plus the buckets they touch. Results are exactly
those of a full scan (same order).

Actions (simulation scripts only):

| function | |
|---|---|
| `game.give(p, res, amount)`, `game.take(p, res, amount)` → taken | resources |
| `game.spawn(type, owner, x, z)` → handle or nil | owner 0 = neutral, 255 = hostile creeps |
| `game.attack_event(actor, target)` | emit the standard attack animation/FX/audio cue for scripted combat; no damage, projectile or order; false for invalid/dead handles; simulation only |
| `game.kill(h [, silent])`, `game.damage(h, amount [, source [, damageType]])`, `game.heal(h, amount)` | |
| `game.set_owner(h, p)` | ownership change: per-type counts move, production / orders / target are cleared, `captured` fires |
| `game.set_pos(h, x, z [, exact])` (alias `game.teleport`) | mobile units only: the nearest passable cell (unless `exact` or flying), path dropped; false when it can't be placed |
| `game.set_facing(h, dx, dz)`, `game.impulse(h, dx, dz)`, `game.knockback(h, x, z, distance)` | turn; push by a vector / away from a point (negative: towards), stopped by terrain in 8 steps |
| `game.set_hp(h, hp)`, `game.set_energy(h, e)` | clamped to [0, max]; hp 0 = a normal death |
| `game.set_garrison(h, n)` | units inside a garrison structure (>= 0, may exceed its growth max: scripted reinforcements, tutorials); false without a garrison |
| `game.set_ability_cooldown(p, id, seconds)` | restarts a player ability's cooldown (0 = ready now; tutorials, scripted events); false for an unknown ability |
| `game.player_abilities(p)` | the player's skill cards (rules `playerAbilities`, read-only): `{id, index (0-based), owned, automatic (passive / timer), level, charges, cooldown, ready_in (seconds), usable, cost = {resource = n}}` per ability |
| `game.modes()` | read-only snapshot of the match modes (docs/game-format.md § Match modes), nil without a `modes` block: `real_time`, `speed`, `time_left` (time limit), `sudden_death` (0 before, 1 preview, 2 on, 3 decided) + `sudden_death_at` + `sd_counter`, `koh[team]` scores, `points` (`{unit, kind = "domination" \| "koh", hold}`), `levels[resource][slot]` (resource `levels`: morale stars), `outcome[slot]` (0 playing, 1 won, 2 lost, 3 draw) |
| `game.set_stat_base(h, stat, value \| nil)` | replaces the type's base value of a stat (`maxHp speed armor sight range ...`) for this unit; techs, levels, buffs apply on top; `maxHp` keeps the hp fraction; nil restores |
| `game.set_deformation(h, fields \| nil)` | Patch persistent ECS points, grid or health response on one entity. Nil restores its type. See [runtime deformation](object-deformation.md). |
| `game.set_speed_modifier(h, add, mul \| nil)` | Speed of this unit after the built-in modifiers: `(speed + add) * mul`; nil clears (component `SpeedModifier`) |
| `game.set_send_gate(h, refuse_in, refuse_out)` | this structure refuses garrison sends to it / from it (commands, effects, bots); both false clears (`SendGate`) |
| `game.set_damage_taken(h, mul \| nil)` | damage this unit takes is multiplied before mitigation; 0: it is not hit at all; nil clears (`DamageTaken`) |
| `game.set_defeat_guard(player, on)` | match modes and `game.defeat` keep this side in the match (`DefeatGuard` on the seat) |
| `game.set_garrison_growth(h, rate \| nil[, cap])` | growth factor of this garrison (replaces 1 for owned, 0 for neutral: neutral garrisons grow only with it) and its maximum (`GarrisonGrowthMod`) |
| `game.set_upgrade_modifier(h, {cost=, time=, type=, refuse=} \| nil)` | upgrade orders of this structure: cost / time factors, another target type of the same kind, or refused (`UpgradeModifier`) |
| `game.transform(h, type)` | the unit becomes another type in place (same handle, `game.data`, hp fraction); unit ↔ structure is refused |
| `game.add_status(h, "status" [, seconds [, caster]])`, `game.buff(h, stat, add, mul [, seconds])` | statuses of rules `"statuses"`; stat modifiers |
| `game.order(units, "move"\|"attack"\|"patrol"\|"stop"\|"hold", x, z \| target)` | through the normal command path |
| `game.command(p, {type = "train", units = {h}, param = "footman", x =, z =, target =, queue =})` | any player command, validated like network input (see below) |
| `game.cast(h, ability, target \| x, z)`, `game.player_ability(p, id, x, z [, free])` | abilities |
| `game.set_var(name, v)`, `game.add_var(name, v)` | trigger variables, shared with rules triggers |
| variable `gameplay_scale` | gameplay time scale in [0, 1] (unset / >= 1: normal): 0 freezes every gameplay system (economy, production, movement, weapons, abilities, modes, environment, ...) while commands, vision, victory, triggers and scripts keep running; 0.5 runs them on every second tick (tutorial windows, slow motion). The engine keeps its accumulator in `gameplay_scale_acc` |
| `game.message(p, text [, x, z])` | a notice (p = 0: everyone) |
| `game.victory(p)`, `game.defeat(p)`, `game.draw()` | end conditions |
| `game.clear_data(h)` | forget the entity's `game.data` table |
| `game.research(p, tech)`, `game.enable_type(p, type, on)`, `game.add_score(p, n)`, `game.enable_trigger(id, on)` | |
| `game.random(n)`, `game.random(a, b)` | simulation RNG |

`game.command` types (all player commands of the engine): `move attack stop hold patrol gather build
train cancel rally smart send research place sell deploy ability reinforce claim auto_build upgrade
surrender player_ability dig paint_room pick_up drop slap possess direct build_road connect_road transit
stance retreat load unload guard follow formation build_line merge split trade trade_route tribute
diplomacy buy_item use_item drop_item pick_item learn bounty rotate lock end_turn`. `param` is a number
or a name: a type (`train build upgrade build_line`), a tech (`research`), a player ability, a stance
(`aggressive defensive hold passive`) or a formation (`line box wedge loose none`). Packed params can
be given by field instead: rect commands (`dig paint_room build_road`) `w, h, extra`; `build_line`
`end_x, end_z` (cells); `trade` `resource, sell`; `tribute` `resource, to, amount`; `diplomacy`
`other, ally`; `bounty` `resource, reward`.

Not available yet: fog reveal from scripts (use a `reveal` effect in an ability).

### Routes and the screen

Maps with `routes` / `screen` (docs/game-format.md § Routes): `game.can_send(a, b)` (an open route joins the two
garrisons; always true without routes), `game.route_length(a, b)` (line 0, nil without a route), `game.screen()` ->
x, z, w, h of the current screen (nil without one), `game.on_screen(x, z)`, and in simulation scripts
`game.set_screen(x, z)` (moves the screen centre, clamped to its bounds).

### Grid fields: the `field` table

Per-cell layers (fire, water, creep, influence...) defined in rules `"fields"` run as C++ kernels; scripts
read and write them: `field.get(id, x, z [, player])`, `field.set` / `field.add` / `field.fill_rect` /
`field.fill_circle`, `field.sum` / `field.max` / `field.count` / `field.find` over a rectangle or disc, and
`on_field_threshold(id, value, fn [, "rise" | "fall"])` hooks. Values are integers (`int` fields) or `fx`
(`fixed`). View scripts get the read-only part. Reference: `docs/fields.md`.

## The `services` table (traffic services)

State of the city services (`traffic.services`, ServiceState.h) and the handles a script uses to take a person,
a vehicle or a hero over for a while. Queries work in view scripts too; the actions only in simulation scripts.

| Query | Returns |
|---|---|
| `services.custody(player)` | phase (0 free, 1 cuffed, 2 walked, 3 boarding, 4 driven, 5 delivered), custody vehicle or nil, deliveries |
| `services.held_by(e)` | the custody vehicle holding `e`, or nil |
| `services.stand_in(body)` | victim handle and victim type id of a stand-in body, or nil |
| `services.custody_car(car)` / `services.carry(car)` | phase (0: none), prisoner / patient or nil |
| `services.carried(car)` | delivered, x, z of the carry the vehicle ended within the last minute, or nil |
| `services.totals()` | custody deliveries, carry deliveries, calls answered by a vehicle already out |
| `services.crossing(e)` | 0 walking, 1 waiting for a vehicle, 2 peeking past a parked one |
| `services.passenger(e)` | claim, aboard, walk result, walk done |
| `services.citizen(id)` | held, off, journey (nil: no such citizen) |

| Action | Effect |
|---|---|
| `services.claim(e, claim)` | take a person over (0 gives him back to the pedestrians) |
| `services.board(e, aboard)` | a claimed person rides inside a vehicle |
| `services.walk(e, request, x, z)` | a claimed person walks to (x, z); `passenger` answers +request / -request, then done |
| `services.signals(vehicle, beacon, siren)` | >0 on, <0 off, 0 automatic |
| `services.door(vehicle, open)` | 0 closed, -1 / 1 open left / right (presentation) |
| `services.hold(car, held)` | the script runs the crew's work at the scene and their way back in |
| `services.set_citizen(id, held, off, journey)` | held: the schedule leaves him alone; journey 1 to work, 2 home |
| `services.control(player, held)` | the player's stick does not move his hero while held |

## Data hooks: scripts inside rules

```json
{"type": "script", "fn": "chain_heal", "jumps": 3, "amount": 60}
```

- **Ability effect** (any effect list: abilities, projectiles, areas, statuses...): `fn(ctx)` with
  `ctx = {caster, owner, target, x, z, scale, source_type, targets, args}` — `targets` are the
  handles the effect's filter selected (`radius`, `affects`...), `args` is the effect's JSON. It runs
  in the scripts phase of the same tick.
- **Trigger action** `{"type": "script", "fn": "f", ...}`: `fn(ctx)`, `ctx = {player, unit, x, z,
  tick, trigger, args}`.
- **Trigger condition** `{"type": "script", "fn": "f", ...}`: `fn(ctx)` returns true / false.

Functions named in data that the scripts don't define are reported when the match loads.

## Territory brushes and scripted formations

These APIs let games implement front lines in Lua without adding game-specific C++ behavior.
Simulation arguments use integers or `fx`; persistent assignments belong in `state`.

| API | Contract |
|---|---|
| `game.territory_at(x,z)` | Ground cell owner, including neutral `0`; `nil` outside ground. Flat maps only. |
| `game.territory_count(player)` | Number of owned cells; uses the same counters as victory and the HUD. |
| `game.frontier(player)` | Array of unit-length land boundary segments, sorted by cell index then east/south/west/north edge. Each `{x,z,nx,nz,owner,cell}` has an `fx` midpoint, integer outward normal, neighbouring owner and zero-based neighbouring cell index. Excludes the sea and map rim. |
| `game.order_target(unit)` | `x,z` for the first move/attack-move order; otherwise `nil`. Read this before consuming the order with `set_position`. |
| `game.paint_territory(player,x,z,radius,connected=false)` | Change ground cells whose **centres** lie inside the disk, returning the changed count. Radius must be 0..64, player must exist (0 clears ownership), and `rules.territory` must be enabled. Off-map centre returns 0. With `connected=true`, candidate cells must touch ownership present before this brush call. Uses normal territory events, counters, room invalidation and save/hash state. |
| `game.set_position(unit,x,z)` | Place a living mobile unit on flat-map ground; returns false for stale handles, structures, water or out-of-map destinations. Stops native movement, clears queued orders and preserves `prevPos` for frame interpolation. Does not pathfind, avoid other units or test intermediate terrain. The game script chooses legal trajectories. |

`territory_at`, `frontier`, `paint_territory` and `set_position` currently reject planet maps
with an explicit error. Queries are available in view scripts; the two mutation methods are not.
`frontier` scans the map: cache its result in `state` and refresh a few times per second, not once
per soldier. Read endpoints and distribute slots by length, then match soldiers to nearby free
slots in deterministic handle order. Move a bounded distance per tick; paint only after successful
placement. User destinations must originate in regular commands, obtainable through `order_target`.

```lua
local x,z = game.pos(unit)
if game.set_position(unit, x + fx(1,20), z) then
  game.paint_territory(game.owner(unit), x + fx(1,20), z, fx("0.8"), true)
end
```

Use `movement.avoidance: "none"` to disable both ORCA and body separation for formations;
body radii retain their meaning for range queries. Smooth rendering is optional and independent
of simulation: `game.json` → `terrain.territory: {smooth:true, transition:0.2, fill:0.4}`.
Ownership remains deterministic cell data; the view reconstructs a soft contour and animates it.
The view never writes ownership or decides victory.

Validation for this API: `aiverse_tests script_territory_brush_frontier_and_placement` checks brush
counts, overwriting ownership, the connected-brush restriction, frontier segment counts,
invalid placement, overlapping units with `avoidance:none`, and snapshot replay equivalence.
The full macOS suite passed 4967 checks. A 3600-tick project battle replay matched all checkpoints.
The 78 template/fixture checksum runs retained current HEAD behavior: the checked-in baseline
contains duplicate obsolete `lastcolony` entries and stale `planets` sums; all six relevant seed
results were reproduced with an independently built unmodified `fd300f2`. The baseline was not
rewritten. Metal visuals were inspected; GL/Android/web were not exercised in this change.
## Script commands (player input with data)

A game defines its own player commands in rules; each becomes a button (with hotkey) on the command
card of the client and of the editor play-test, can be sent from view scripts and through MCP
(`play_command` with `command: "script"`), and arrives in the simulation as one generic command
(`kCmdScript`) that the engine validates before the game's handler sees it. The handler is the project's C++
module when the definition has `"native": "<module id>"` (`NativeModule::scriptCommand`,
[native-modules.md](native-modules.md#rules-commands-handled-in-c)) — the required form for gameplay; otherwise
the Lua function `fn` (default `on_command`).

```json
"commands": {
  "rally_cry": { "label": "Rally cry", "hotkey": "Y", "tip": "+25% damage for 10 s",
                 "targets": ["footman", "archer", "tag:infantry"], "cost": { "gold": 25 }, "cooldown": 30 },
  "muster":    { "label": "Muster", "hotkey": "U", "targets": ["footman"], "cooldown": 5,
                 "args": [{ "name": "where", "type": "point" },
                          { "name": "pace", "type": "enum", "values": ["walk", "run"], "default": "run" },
                          { "name": "count", "type": "int", "min": 1, "max": 20, "default": 5 }] }
}
```

```lua
function on_command(player, id, args)      -- or per command: "fn": "global_function_name"
  if id == "muster" then game.order(args.units, "move", args.where.x, args.where.z) end
  -- return false: refused (cost and cooldown are not taken)
end
```

| key | |
|---|---|
| `label`, `icon`, `hotkey` (one letter / digit), `tip` | the button; script hotkeys win over the built-in ones (A, S, H, P) |
| `targets` | unit types / `"tag:x"` / `"any"`: shown when the selection has such an own unit, and only those units reach the handler (`args.units`, sorted by handle); without `targets` the command needs no selection |
| `args` | array `[{name, type, ...}]` (or an object `{name: {type, ...}}`): `int` (`min`, `max`, `default`), `enum` (`values`, `default`), `bool`, `point` (`{x, z}` in the handler), `unit` (a living unit; `own: true` = of the sender), `entity` |
| `cost`, `cooldown` | resources taken and cooldown (seconds, per player) started when the handler accepts; while unaffordable / cooling down the command is dropped (the card shows the remaining seconds) |
| `fn` | handler function (default `on_command`) |
| `card` | `false`: no button and no hotkey on the command card; view scripts (`view.send`), HUD documents (`send('id')`) and MCP still send it (a tutorial's "Next", a game's own panels). Default `true` |
| `mapClick` | `true`: a plain left click / tap on the map (normal input mode, nothing armed) sends this command with the clicked ground point as its first `point` argument (on release; a press that moves more than 10 px pans the camera instead, a finger drag pans and two fingers zoom; a press on a script HUD element with the attribute `map-drag` released over the map also sends it there: drag-to-cast discs whose own `data-event-mousedown` arms the aim); for games whose input is tapping the map (OpenWar). Needs a `point` argument and no `targets`; the first such command (by id) wins. Client and editor Game view; test `script_command_map_click` |

The first `point` / `unit` / `entity` argument is what a click picks: the button enters a targeting
mode and the next left click fills it in; the other arguments take their defaults (view scripts and
MCP pass them by name). Wire format: `param` = the command's index in id order, `args` = one integer
per value (points: x and z as raw fx), so replays and network play carry them. Invalid input (unknown
index, wrong count, out of range, dead or foreign handles, a point off the map) is dropped silently.
Each player's handlers have their own instruction budget per tick (rules `"commandBudget"`, default
200000): a player who sends endless loops only burns their own commands. `game.commands()` lists the
definitions, `game.command_cooldown(p, id)` gives the remaining seconds; view scripts send with
`view.send("muster", {where = {x = 10, z = 12}, pace = "walk", units = {h1, h2}})`.

## View scripts

`view.on("order", function(e) ... end)` runs once when this client submits a move, smart order,
attack, patrol, rally, send, follow, guard, gather or repair. `e.kind` is the submitted command name.
`e.x, e.y, e.z` give the target entity's position at submission, or the ordered point.
`e.unit` is the first issuing entity, `e.target` the optional target, and `e.queued` the queue flag.
The handler can request effects with the usual view API. An overlay can use
`"event": {"on": "order", "lifetime": 1.2, "grow": 1.5}` to animate a ring at the same point.
These local events are independent of the simulation tick and replay command stream.

```lua
-- scripts/view/hud.lua  (rules: "viewScripts": ["scripts/view/hud.lua"])
view.on("unit_died", function(e)
  if e.owner == view.player() then view.notice("We lost a " .. e.unit_type) end
end)
view.on_frame(function(dt) end)            -- dt in seconds (float)
```

View scripts are presentation: floats are fine, `game.*` queries work, actions don't exist.
`view.screen()` tells what the host shows over the match: `"playing"`, `"paused"` (the pause screen: the simulation
does not tick, view scripts keep running, so a game can draw its own pause panel) or `"over"` (the match has ended). Their
outputs are requests the host shows: `view.notice(text)`, `view.effect(name, x, z[, y])` (particle
effect of `fx/`), `view.sound(name, x, z)`, and script commands as the local player
(`view.send(id, args)`, above). They never change the simulation directly, so they don't need the
determinism rules.

### Sound: the `sound` table (view scripts and the UI Lua)

`view.sound(name, x, z)` plays a sound of `audio.json` fire-and-forget. A game that runs its own mixer (voice pools,
per-play gain / pan / pitch, fades, ducking — e.g. a port of Unity's AudioSources) uses the `sound` table instead;
the same table exists in view scripts and in the client's UI Lua (`ui/*.lua`), so one Lua module serves the menus and
the battle. Presentation only, never part of the simulation.

| call | meaning |
|---|---|
| `sound.play(name, {gain, pan, pitch, variant, at, loop})` → handle \| nil | starts a sound of the bank: `gain` multiplies its `volume`; `pan` -1..1 stereo balance; `pitch` multiplies its random pitch; `variant` 1-based file of `files` (default random, never twice in a row); `at` seconds into the clip; `loop` true / false overrides the sound's. nil when nothing plays (no audio device, headless, unknown sound, the sound's own `cooldown` / `maxInstances`) |
| `sound.set(h, {gain, pan, pitch})` | changes a playing voice (missing fields stay); `pitch` is the absolute rate. Call it every frame for fades / ducking: changes ramp over one mix block |
| `sound.stop(h [, fade])`, `sound.pause(h, on)`, `sound.seek(h, seconds)` | stop (fade seconds, default 0.02); pause holds the voice silent at its place; seek jumps within the clip |
| `sound.state(h)` → playing, time, paused | what the mixer reported last (one audio period behind; a start still queued counts as playing at its start time) |
| `sound.variants(name)`, `sound.length(name [, variant])` | number of files; length of one in seconds (0 unknown) |
| `sound.music(name \| nil [, fade])`, `sound.current_music()` | plays a playlist of `"music"` (crossfade `fade` seconds, default 1.5; a playlist that is still fading out comes back from where it is); nil stops |
| `sound.music_gain(g)` | script level of the music 0..4 (ducking), on top of the bus and the player's setting |
| `sound.settings()` → `{music, sfx, musicOn, sfxOn}` | the player's volumes 0..1 and on / off switches (client data model `music`, `sfx`, `musicOn`, `sfxOn`) |
| `sound.say(text, {voice, seed, gain, pan, pitch, x, y, z, speaker, label, priority, interrupt})` → handle \| nil | speaks a line in a voice from `audio.json` `"speech"` (VOCE, [docs/speech.md](speech.md)); `seed` gives each character its own shade of a voice with `"vary": true`; a position makes it 3D |
| `sound.speaking(handle)` → playing, time, word, wordText, visemes | where a line is now: 1-based word index and text for subtitles, mouth weights `{silence, aa, ee, oh, fv, mbp}` for a face |
| `sound.caption(handle)` → before, word, after \| nil | the line split around the word being spoken, for karaoke subtitles (all of the line in `before` between words and after the end) |
| `sound.speaker(id)` → handle \| nil, queued | the line a speaking character (`speaker` in `say`: one line at a time, the next ones queued by `priority`; `interrupt` cuts in) says now, for its lips |
| `sound.silence(id [, fade])` | the character stops talking and drops its queued lines |
| `sound.prepare(text, {voice, seed, speaker})` → ready | renders a line of a `"neural"` voice ahead (the next dialogue lines) so the later `sound.say` with the same voice / seed / speaker starts at once; true when it can already play (any other voice: always). A `say` of a neural line that is not rendered yet returns nil and plays when ready (a speaker's line counts in `queued`) |
| `sound.captions()` → `{{speaker, label, text, before, word, after, time, seconds}, ...}` | subtitles: every speaker line playing now, oldest first, split around the spoken word |
| `sound.available()`, `sound.trace(text)` | a mixer runs; `trace` prints `audio\| text` on stdout when `AIVERSE_AUDIO_LOG=1` (tools compare a game's sound decisions) |

**One mixer for menus and matches: `view.ui_call(name, ...)`** → `ok, results...` calls the client UI Lua's global function
`name` (dotted, e.g. `"MyAudio.play"`) synchronously with the arguments copied (nil, booleans, numbers, strings, tables of
those; functions / userdata become nil) and copies its results back; `false, message` without a UI Lua (headless) or when
the function is missing or fails. A game keeps its mixer state (voice pools, cooldowns, ducking, the requested music) in
the UI Lua, which lives across menu -> match -> menu, and its view scripts play through it (OpenWar:
`ui/audio/ui_audio.lua`). Test: `view_script_ui_call`; engine side `ui::luaCallAcross` / `ui::luaCopy` (engine/ui/UiLua.h).

With `"scripted": true` in audio.json the client never starts or stops music by itself (no `menu` / `match` /
`battle` / `victory` playlists) and starting or leaving a match stops only the `sfx` bus, so a click on a result
screen keeps ringing into the menu. OpenWar ports Unity's GameAudio this way (`scripts/openwar/audio/`). Tests:
`audio_voice_handles`, `audio_scripted_music_and_bus_switches`, `view_script_sound_table`.

## Script UI (view scripts drive in-match panels)

View scripts own a data model **`script`** in the client's RmlUi: they set values, open the game's
documents `ui/hud/<name>.rml` and receive their button events. Simulation state stays read-only:
buttons act through script commands (above), which go through the simulation like any input.

```lua
-- scripts/view/hud.lua
ui.open("war", {title = "War report"})                -- ui/hud/war.rml; params -> {{params.title}}
ui.on("hide", function(args) ui.close("war") end)      -- data-event-click="event('hide', 1)" -> args = {1}
view.on_frame(function()
  local s = view.state()                                -- read-only copy of the simulation's `state`
  ui.set("trained", (s.trained or {})[view.player()] or 0)   -- {{trained}}
end)
```

```html
<!-- ui/hud/war.rml: links ../theme.rcss, ../skin.rcss like the engine HUD; body ignores the mouse, panels take it -->
<div class="root" data-model="script">
  <div class="panel">{{params.title}}: {{trained}}
    <button data-event-click="send('rally_cry')">Rally cry</button>          <!-- rules "commands" -->
    <button data-event-click="send('muster', {where = {x = 10, z = 12}})">Muster</button>
    <button data-event-click="event('hide')">Hide</button>
  </div>
</div>
```

| view Lua | |
|---|---|
| `ui.set(key, value)` | a top-level value of model `script` (numbers, strings, booleans, fx, tables / arrays); unchanged values are not resent. A document binds its `{{names}}` when it loads: set every key it uses before (or in the same frame as) its first `ui.open` |
| `ui.open(name [, params])`, `ui.close(name)` | show / hide `ui/hud/<name>.rml` (while the host screen is `playing`, or one of the screens its `<body screens="playing paused over">` lists: a game's own pause / result panels, a HUD under them); `params` -> `{{params.*}}` |
| `ui.on(event, fn(args))` | `event('name', ...)` in a document; `args` = the extra values as an array |
| `ui.on("back", fn(args))` | Esc / Android Back (Back arrives as Escape) during a match (`playing` or `paused`). With such a handler the client skips its own pause / resume / tool cancel and leaves the key to the script: `args = {screen = "playing" \| "paused", platform = "android" \| "ios" \| "web" \| "macos" \| "windows" \| "linux"}`; return `true` to also cancel the pointer interaction in progress (a `map-drag` press, a skill drag, a tool mode). Pause / resume from the script with `view.ui_call('game.pause')` / `view.ui_call('game.resume')` (client, and the editor's Game window playing as in the client while it has focus) |
| `view.state()` | the simulation scripts' `state` as of this tick (a copy; writing to it changes nothing) |

`send('id', {...})` in a document sends a script command as the local player (the current selection
is added as `units` unless given). The engine part is `engine/ui/lib/scriptui.lua` (model, documents)
and `apps/client/ClientScriptUi.cpp` (bridge); the UI documents' general rules (styles, `@keys`,
sandbox) are in docs/ui-scripting.md. Sample: `templates/scripted` (`ui/hud/war.rml`).

Effect coordinates are world coordinates; optional `y` is absolute height (default 0.5,
preserving existing calls), not an offset from terrain. Coordinates must be finite.
Both client and editor play these one-shot requests through the particle system and its
quality budgets. View scripts must throttle repeated trail emissions and avoid replaying
historical bursts on load; requests are drained once per presentation update.

## Engine standard library (rule-level mechanics in Lua)

Part of the engine's own mechanics is written in Lua: `engine/game/lua/*.lua`, compiled into the
engine (`embed.cmake` turns them into a header, so every platform loads them without file access)
and run by every game, before the game's own scripts, in the same deterministic VM. The C++ core
keeps everything hot (ECS, commands, movement, pathfinding, avoidance, targeting and weapons,
projectiles, vision, hashing, data parsing) and offers aggregate queries and primitives in the
low-level `rts` table (`engine/game/ScriptStd.cpp`); Lua decides the rules.

| module | replaces (C++) | called |
|---|---|---|
| `victory.lua` (`std.victory`) | `GameCore::sysVictory` | "victory" system, every 10 ticks (`std.period.victory`) |
| `waves.lua` (`std.waves`) | `GameCore::sysWaves` (+ wave objective scan, kept as `rts.wave_objective`) | "waves" system, only in games with waves |
| `triggers.lua` (`std.triggers`) | `GameCore::sysTriggers`, `triggerConditions`, `runTriggerActions` (parsing stays in `Triggers.cpp`) | "triggers" system, only in games with triggers |
| `commands.lua` (`std.auto_build`, `std.sell`) | the `kCmdAutoBuild` and `kCmdSell` branches of `GameCore::applyCommand` | from `applyCommand` |

Every module is **bit-identical** to the C++ it replaced: same iteration order (ECS order comes from
the C++ helpers), the same `Fixed` operations (`fx` metamethods call the engine's `Fixed`), the same
RNG calls. `tests/checksums/check.sh` compares the checksums of every sample game and of the fixtures
in `tests/checksums/games` (seeds 1-3) with `baseline.txt`, recorded from the C++ implementation;
`tests/checksums/perf.py` compares two builds (wall time, or exact instruction counts with `--ir`).

- Modules run without the instruction budget (engine code) and keep their state in the C++
  `GameState` (hashed and rolled back as before), so a game with no scripts of its own has
  unchanged checksums.
- A module schedules itself: `std.period.<name> = N` (every N ticks; 0 = never in this game).
- **Override**: a game replaces a module with `scripts/std/<name>.lua` listed in its rules
  `"scripts"` (same contract: define `std.<name>`). Its changes are then the game's own rules.
- Kept in C++ after measuring: the per-player economy pass (upkeep, capacity, income) — it runs over
  all 256 player slots every tick, and the Lua version cost +50% instructions on `ironfront`.


## Editor, hot reload, MCP

- Window **Скрипты** lists the files and the script log of the running play-test; script errors
  also appear in **Console**. When a `.lua` file under `scripts/` changes on disk, its syntax is
  checked and a running play-test restarts with the new scripts (the VM is built from the sources
  when the match starts).
- MCP: `script_api` (this reference as JSON), `script_list`, `script_read`,
  `script_write {path, text, register}` (compiled first — a syntax error or a float literal is
  returned and nothing is saved; `register: true` adds it to rules `"scripts"`), `script_check
  {seconds, seed}` (compiles everything and runs a headless bot match, returns errors with
  file:line). `game_file_write` checks `.lua` files the same way.
- Headless: `aiverse_headless --project templates/scripted --seed 3` prints the script log (errors also with
  `--quiet`).

## Engine side

`engine/game/Script.h` (design notes), `Script.cpp` (VM, sandbox, fx, serialization),
`ScriptEngine.cpp` (handlers, dispatch, `state`), `ScriptApi.cpp` (`game` table and
`scriptApiReference()`), `modules/rts/view/RtsViewScript.*` (view VM). Loaders call
`game::embedScripts(rules, map, reader)` next to `applyTilesToMap`: script sources travel inside the
rules JSON, so the simulation needs no file access. Lua 5.4.7 is vendored in `third_party/lua`
(compiled as C, without the os / io / package / debug libraries; local changes in `README.rts.md`).

### Render textures and paint layers (view scripts)

`view.render_texture{width,height}` creates a persistent mask canvas; `view.paint_layer{bounds,
texture?,color?,...}` displays a canvas over terrain (or creates its own). `:stroke(x0,z0,x1,z1,
{radius,softness})`, `:clear()` and `:destroy()` operate on manual canvases. An optional
`source="territory",owner=N` derives the mask from visible ownership. These APIs are presentation-only;
see [render-texture.md](render-texture.md) for examples, limits, lifetime and backend conventions.

### Script-driven HUD

Optional `game.json.scriptHud` panels bind localized text, numeric counters and choice
indices to `game.set_var` values. Buttons send ordinary player-ability commands; the
simulation validates their effects. Shared client/editor evaluator and schema:
[Script HUD bindings](script-hud.md). This API is presentation-only.

### Local point-target drags

`view.targeting()` returns `{ability, x, z, active, overWorld}` for the local UI's
current player-ability target. Coordinates are world X/Z floats. This is presentation
state only: it is neither replicated nor written into the simulation. Use it for
allowed-area masks and cursor previews; authoritative validation remains in the
command's simulation handler. Client and editor clear it when targeting ends.
In `mapClick` games a drag that started on a `map-drag` HUD element (drag-to-cast discs) reports
`ability = "map-drag"` with the pointer's ground point while the drag lasts (`overWorld`: over the
map, not over the UI, where a release taps the map); client and the editor's Game window when it plays as in the
client (the same GameClient; its touch device profiles send the left button as a finger, so `touch` is true there
as on a phone). A map-drag also reports `touch` (the drag
is a touch, not the mouse) and `sx`, `sy` (the pointer in window points). `view.set_map_drag_offset(dx, dy)`
(window points, reset when a map-drag starts) moves the point the drag aims at: the ground point (`x`, `z`)
and the release tap are taken at the pointer + (dx, dy), while `overWorld` and the release over the UI stay
the pointer's own — e.g. aim above a finger so the target is not under it.

The client data-model callback `skill_drag(actionId, progress)` starts a point-target
HUD drag on `mousedown` for an enabled action with nonnegative progress (the support
button convention). Pair it with `support_click(actionId, progress)` on `click` for
non-target actions such as rearm. Release over the world submits the command;
release over UI, Escape, lost focus, and touch cancellation cancel the gesture.
The editor's point-target script HUD buttons use the same press/drag/release flow.

`paintLayer:set_opacity(value)` clamps finite values to 0..1 without clearing its
canvas. Two pairs of layers can retain the previous geometry while animating a new
network, avoiding destructive clear/repaint flicker. The existing 16-layer budget
still applies.

### Camera (view scripts)

`view.camera()` returns the host camera `{x, z, zoom, pitch, yaw, width, height, ortho}`: target on the ground, zoom in
the units of game.json `"camera"` (orthographic: visible view-plane height in world units; perspective: distance),
angles in degrees, viewport in framebuffer pixels. `view.set_camera{x =, z =, zoom =, pitch =, yaw =}` changes any
subset after the frame's view scripts, before client world streaming and rendering (pitch 5..90, zoom > 0,
finite values). The world scene and `view.to_screen` use the resulting camera in the same frame. A game ports its own framing with it
(OpenWar: `scripts/view/openwar/camera.lua`, Unity's ArmyMapView). Presentation only; the client applies it, the
editor Game view does not yet. Test: `openwar_player_colors_flat_lighting_view_camera`.

During the game client's `view.on_frame`, `view.visual_position(hero)` returns
the current scene position as Lua numbers in **x, z, y** order, including
interpolation and local prediction. It returns `nil` when unavailable, hidden,
remembered or only a radar contact. `game.pos(hero)` still reads simulation
coordinates. For a hero using the Mobile component's velocity, use this
inside your view callback with the current hero handle.

```lua
local x, z = view.visual_position(hero)
if not x then return end
local vx, vz = game.velocity(hero)
local lead = 0.1  -- seconds
if vx then
    x, z = x + lead * fx.num(vx), z + lead * fx.num(vz)
end
view.set_camera{x = x, z = z}
```

If movement uses a custom velocity, sample `game.pos(hero)` only when
`game.tick()` changes. Divide the displacement by the elapsed tick count
over `game.tick_rate()`. Hold this velocity between ticks and reset the
sample on a target change, a teleport or a rewind. Use the visual position
as the camera origin on every frame.

### Screen canvas (view scripts)

`view.to_screen(x, z [, y])` returns `sx, sy, onScreen`: the window point (logical points, top-left origin) of a world
point (`y` = height, default 0) through the host camera; `onScreen` is false behind the camera or outside the window.
A `view.set_camera` earlier in the same frame is already applied, so a script listed after the camera script projects
with the frame's final camera. `view.draw(verts [, {image = "ui/x.png", layer = 0}])` adds a triangle list in those
window points for this frame only: without `image` each vertex is `x, y, rgba`, with `image` it is `x, y, u, v, rgba`
(uv 0..1 over the image, `0, 0` = its top left; atlases work). `rgba` is an integer `0xRRGGBBAA`. Consecutive calls
with the same image and layer share one batch; batches are drawn in ascending `layer` (call order within a layer)
after the world, the particles and the overlays, under the UI documents. A call with a partial triangle, a non-finite
number or more than 1048576 vertices a frame raises an error and adds nothing. This is how a game ports a 2D vector
board drawn over the 3D map (OpenWar: Unity's `ArmyBoard` VertexHelper meshes, `scripts/view/openwar/board.lua`).
Client only (the editor Game view does not draw it yet); presentation only. Test: `view_to_screen_and_draw_canvas`.
`transform = {xx, xy, yx, yy, ox, oy}` maps the batch's points on the host side (`x' = ox + x*xx + y*yx`,
`y' = oy + x*xy + y*yy`, binary64 in that order, then float like any vertex): a script keeps a batch in its own
coordinates (e.g. ground coordinates under an orthographic camera, whose ground-to-screen map is affine: three
`view.to_screen` calls give it) and redraws the same table every frame without rebuilding it when only the camera moves
— the result equals the same sum written in Lua. OpenWar's nuclear scorch uses it. Test: `view_draw_transform`.

`view.draw_ground(verts [, {image = "ui/x.png", layer = 0}])` is the world-space counterpart for marks lying on the
map: each vertex is `x, y, z, rgba` (with `image`: `x, y, z, u, v, rgba`) in world units (`y` up, absolute height —
put it a few hundredths above the ground). The triangles are drawn inside the 3D scene after the opaque and
translucent meshes, depth tested without depth writes and with a small bias towards the camera, so units and buildings
standing on a mark hide it (the screen canvas above draws over them). Batches are sorted by `layer`, then call order;
same image and layer merge; one frame only; the texture alpha below .02 is cut (vertex alpha is free). Same limits and
errors as `view.draw` (1048576 vertices a frame). Client only; presentation only (`modules/rts/view/GameGroundCanvas.*`).
OpenWar draws its ground ability areas, railways and nuclear target rings with it, as Unity's ground canvases under
the units. Test: `view_draw_ground_world_triangles`.

`view.control_button(id, shown)` shows or hides a touch button of game.json `directControl.buttons` (`topDown`) by
its `id` (default: its `action`): contextual buttons such as "strike" only while a threat is near. The host applies
the calls after the frame's scripts; a hidden button is not drawn and takes no touches (docs/direct-control.md
"Action buttons"). Client only; presentation only. Test: `view_control_button_requests`.

A unit type's view can carry a flat ground shadow image drawn through the same ground canvas (layer -1, before the
view scripts' `draw_ground` batches of layer >= 0): `"groundShadow": {"image": "ui/shadows/Tank.png", "size": [w, d],
"offset": [x, z], "color": [r, g, b, a], "lift": .05, "flip": [u, v]}` — `size` and `offset` in world units in the
model's frame (the drawn model's rotation, without its scale), `color` multiplies the image (default black at alpha
.55), the image's u runs along the model's +x and its top lies towards the model's -z unless flipped. It follows the
interpolated position and facing and replaces the default blob of air units. OpenWar ports Unity's footprint
sprites (`ArmyUnitModelLayer.AttachShadow`) with it. Client only (drawn by `GameView::drawGround`). Test:
`view_ground_shadow_option`.

### Entity scale and opacity (view scripts)

`view.entity_parent(child, parent, {x=0,y=0,z=0,yaw=0})` attaches an entity's presentation
 to another entity's final rendered frame. Offsets are in cells: +X forward, +Y up, +Z right;
 yaw is in degrees. Nested attachments inherit translation, rotation, tilt and scale. Cycles
 and non-finite offsets are rejected. `view.entity_parent(child, nil)` detaches. Native hosts
 may provide `GameScene::entityFrames` for physics-driven chassis after their visual update.
 Children use that same frame rather than independently interpolated simulation positions.
 This is a **presentation-only** hierarchy: collision, ownership and simulation positions do
 not change. Links are cleared with the view and when either entity dies; rebuild them from
 saved simulation state in `view.on_frame` after loading a game. Tests: `view_entity_parent_frames`
 and `view_entity_parent_api`.

`view.entity_fx(h, fields)` overrides how one entity (unit, structure, prop: any handle of `game.units`) is drawn,
on the local machine only:

| field | meaning (default) |
|---|---|
| `scale` | number or `{x, y, z}`: multiplies the model in its own axes about its ground point (1) |
| `lift` | world units the model is raised along its up (negative: lowered); the ground shadow stays (0) |
| `pitch`, `roll` | degrees the model tilts on top of its facing, about its origin (lift included): `pitch` > 0 lowers the nose, `roll` > 0 raises the right side; applied roll first, then pitch, then the facing (Unity's `Euler(pitch, yaw, roll)`), so a flyer can dive and bank while `game.set_facing` / its movement turn it; the sun shadow follows, the `groundShadow` image does not; 3D models only (0, 0) |
| `corpse_age` | seconds since the death on the script's own clock: the corpse (death clip, fall, sink, `corpseFade`) shows that moment and stays while it is below the type's `corpse` (a paused match holds a dying model like Unity's frozen `Elapsed`); an entity removed without a death event (`game.kill(h, true)`, or a death in a frame that ran several ticks) becomes a corpse when its values carry `corpse_age`; `false`: the view's frame clock again (unset) |
| `opacity` | 0..1: below .99 the model is drawn in the blended pass (sorted back to front, no shadow-map casting) and still writes depth, so the ground layers drawn after that pass (paint layers, `draw_ground`, sprites) stay behind it; 0 draws nothing (1) |
| `tint` | `{r, g, b}` multiplies the surface colour (1, 1, 1) |
| `team_mix` | `{r, g, b, amount}`: the team colour moves towards rgb by amount, in display space, before it is applied to the team-coloured surfaces (Unity's `Color.Lerp` of a `_BaseColor`) (amount 0) |
| `team_glow` | emission of the team colour on team-coloured surfaces: `team * team_glow` in display space (0) |
| `shadow` | 0..1: the type's `groundShadow` image (and the air blob) fades by `opacity * shadow` (1) |
| `shadow_scale` | number or `{x, y, z}`: size of the `groundShadow` image; by default it follows `scale`; `false` makes it follow again |
| `time`, `ease` | seconds to ease from the values drawn now to the new ones (frame time, also while paused; default 0 = at once) and `"linear"` / `"smooth"` (smoothstep) |

Fields left out keep their current target. `view.entity_fx(h)` returns the values drawn now (`scale`, `tint`,
`team_mix`, `shadow_scale` as arrays) or nil, `view.entity_fx(h, nil)` removes them (drawn unchanged at once). A call with
a bad field raises an error and changes nothing. The values follow the entity's interpolated position and facing, its
attachments, effect anchors, selection outline (faded with it) and, when it dies, its corpse (death clip / fall / fade)
for up to 10 s after it left the simulation; then they are dropped. They apply on every backend (GL / GLSL and Metal
share the model shaders: `ModelDraw::tint.w`, `teamGlow` = instance `draw.w`), on planets, and to 2D sprites (`scale`
x = width, y = height, `opacity`). Scripts that run per frame can also set values every frame from their own clock
(OpenWar computes Unity's per-tick curves from the match time it publishes in `state`). Presentation only: the
simulation and its checksum never see them; the headless server has no view scripts. Store: `engine/view/game/EntityFx.h`
(`ViewScripts::entityFx()` -> `GameScene::entityFx`, client and editor play-test). Tests: `view_entity_fx_script_api`,
`view_entity_fx_renders_scaled_translucent`, `view_entity_fx_ground_shadow`, `view_entity_fx_pitch_roll`.

View script budget: every handler call (`view.on`, `view.on_frame`, `ui.on`) has its own budget of 5,000,000 VM
instructions (the C functions it calls are not counted), so one heavy handler never starves the others in that frame.
A call over the budget is aborted and skipped for that frame (logged `... [view handler skipped once]`, at most 20
times a handler); the handler is disabled only after 10 calls in a row over the budget (an endless loop, not a spike)
or on an error (`[view handler disabled ...]`). An aborted call may leave its own caches half built, so a script that
builds incrementally should publish a cache only once it is whole. `ViewScripts::profile()` gives the instructions
per handler (calls, total, most expensive call, last frame, overruns, disabled) and per frame; `AIVERSE_VIEW_PROFILE=file`
makes the client write it every frame (`h <index> <file:line>` once per handler, then `f <tick> <frame total>
<per handler ...>`, -1 = disabled), and `AIVERSE_SIM_SPEED=s` (testing) runs the match s times faster than real time
(up to 8*s ticks a frame) so long battles fit a profiling run. Test: `view_handler_budget_per_call`.

View scripts' log (`game.log` lines and errors, which disable the failing handler) is kept by the host; with
`AIVERSE_SCRIPT_LOG=1` the client also prints each line on stdout as `[view] t=<tick> ...` / `[view error] ...`, next to the
simulation scripts' `[script] ...` lines (screenshot and capture runs). Hook: `ViewScripts::onLog`; test
`view_script_log_callback`.

### Categorical cell layers

`view.paint_layer{bounds = {x, z, w, h}, cells = {width = W, height = H}, density = 1..4, smooth = .75..2,
borderWidth = 0..2, borderColor = {r, g, b [, a]}, outside = id, opacity, lift, landOnly}` creates a raster of one id
byte per cell (row-major, z rows) drawn as smooth categorical regions: every pixel takes the id with the largest
smoothstep-weighted coverage of its 5x5 texel neighbourhood (`smooth` = falloff in texels), and a border of
`borderWidth` texels is drawn where the coverage of an id crosses one half (2x2 bilinear coverage on low material
quality). `layer:set_cells(bytes)` takes a Lua string of W * H bytes, `layer:set_palette{[id] = {r, g, b [, a]}}` sets
colours (0..1); `outside` is the id used beyond the raster edge. `transparent = id` draws that id fully transparent (an overlay raster over
another layer, e.g. OpenWar's capture flashes: id 0 empty, the flashed cells white, `layer:set_opacity(v)` animated per
frame); palette alpha is not used (the texel alpha holds the id). `density` repeats each cell as density x density
texels (smoothing and border widths are in texels). One quad per layer, texelFetch on an RGBA8 texture (rgb colour,
a id); presentation only. OpenWar draws its ownership raster with it (ArmyMapWorld look).

`ground = {scale, strength, flipHeight, team = {min, max}, context = {min, max}, linear, coast = {sea, drop, beach,
shallow, earthNear, earthFar, foam}}` adds a ground surface (a port of ArmyMapWorld's meadow and coast): land ids in
`team` keep their colour under a world-anchored meadow relief (patches, blots, pale spots; `scale` = patch size in world
units, `strength` = fine variation), other land ids get the neutral meadow (green / olive / pale), ids in `context` a faint
noise; `flipHeight` > 0 anchors the noise at y = flipHeight - z (north-up source maps); `relief` = 1 / 2 replaces the
meadow of non-context land with the biome surface (the id colour under broad relief and snow / dune ripples of frequency
8 / 12: ArmyMapWorld ApplyMeadow for ice / desert campaigns), 0 (default) keeps the meadow. With `coast`, the id `sea` is
water: a static signed shoreline distance (texels, chamfer + 3x3 smoothing, rebuilt only when the sea mask changes) gives
a beach rim on land and shallows, a shore shadow, a cliff on the shore facing `drop` (texture-row direction, -1 = towards
-z) and an animated foam line on water (colours 0..1). `linear = true` runs the surface maths on linear colour (sRGB in
and out), as a linear-space Unity project. The value noise uses the desktop sine hash, the mobile hash on low material
quality (as the source's ARMY_MOBILE variant). Test: `view_paint_layer_ground_options`.

### Scripted air placement

`game.set_position(unit, x, z)` keeps its flat-map, living mobile-unit and in-bounds validation. Air-layer units can be placed over water; other units still require a ground cell. Previous render position is preserved for interpolation, native movement/orders are cleared, and presentation applies the configured flight height. The API does not paint territory or find routes. Covered by `script_air_position_over_water`, including snapshot replay.

### Immutable match seed

`game.seed()` returns the configured match seed as a Lua integer (the signed two's-complement representation of the full 64-bit seed). It is available in simulation and view scripts, consumes no RNG values, and is unchanged by rollback. Games can use it for deterministic keyed decisions whose result must not depend on unrelated RNG calls. Store accepted decisions and command identities in `state` as usual.

### Custom grid paths

`game.grid_path(width, height, cells, start, goal [, label])` performs a deterministic native A* query over a custom four-neighbour grid in both sim and view scripts. It does not move units or inspect/change the engine map. Cell IDs are zero-based (`z*width+x`); `cells` is a sparse Lua table. Without `label`, only boolean `true` is passable. With an integer label, only cells containing exactly that Lua integer are passable (including label 0); missing values are blocked. Metatables are not consulted.

The returned one-based array excludes start and includes goal; unreachable or out-of-range endpoints return nil. An in-range start equal to goal returns an empty array. A blocked start is allowed so a unit can escape newly blocked ground; all subsequent cells, including goal, must be passable. Width/height must be integers in 1..4096 and their product at most 262144; malformed dimensions/tables/labels raise a script error. Costs are integer, ties use remaining Manhattan distance then cell ID. No persistent query cache or state is created: changed masks take effect immediately, and scripts store accepted paths in hashed `state` as usual. Unit radius, diagonals, height and dynamic avoidance remain the caller's responsibility.

`game.grid_sample_segment(width,height,cells,x,z,tx,tz[,label[,margin[,density]]])` checks a fixed-point segment against the same masks/labels. It returns false for out-of-grid endpoints or any blocked sample. The start is excluded, the destination included, and a zero-length segment samples its single point. There are `floor(length*density)+1` evenly spaced samples; density defaults to 8 and must be an integer in 1..16, with a 65536-sample cap. Coordinates/margin are integer or fx; margin defaults to zero (allowed 0..4096). A nonzero margin adds four probes at ±margin on each axis per sample. This is a sampled cross footprint, **not** continuous collision detection or a swept circle/rectangle: narrow diagonal obstacles can be missed. Use it for steering shortcuts only where that sampling model is appropriate. Out-of-grid margin probes block; malformed arguments raise a script error. The query reads raw table entries, has no cache/mutation, and uses the same integer/fx arithmetic in sim/view; native query work is outside Lua instruction counting, so callers must bound query frequency too.

### Headless snapshot and save-state verification

`aiverse_headless --project <dir> --max-seconds 35 --verify-restore-at 15 --verify-restore-ticks 200` captures both `SimSnapshot` and `Simulation::serialize()` at 15 seconds, advances 200 ticks, then repeats the same interval after snapshot and serialized restoration in the **same live VM**, and after serialized restoration into a newly initialized simulation/VM. Every tick's simulation checksum must match, and script errors fail the verification. External C++ bot objects are copied along with the verification baseline so their input decisions repeat; ordinary save-state files do not serialize those external controllers. A plain `--load` bot match can therefore receive different commands and is not by itself a deterministic save/load comparison.

The checker retains normal final state and recording behavior. `--record` can be replayed normally; verification wall time includes the repeated intervals and is not a normal performance benchmark. Restore ticks must be 1..100000 and fit before the requested match limit. A natural match end shortens the checked interval and the actual count is printed. A match ending before the restore point fails rather than reporting success. Verification cannot be combined with replay/setup-only/path/group benchmark modes. Exit 1 reports failed verification; exit 2 reports invalid configuration or failed setup. `tests/check_headless_restore.py <binary>` exercises all three restoration paths, tick-zero startup, replay consistency, invalid intervals and a deliberately untracked Lua local that must desynchronize.

This checks identical-input continuation, not arbitrary alternate command histories, cross-platform equivalence, UI/visual state, or migration between game versions. Use targeted game tests for those additional requirements.

### Entity-anchored point actions

`view.targeting()` now also exposes `caster`, the packed source entity ID (0 for
player abilities). The manifest may opt into generic world-anchored entity controls;
see [Entity action controls](entity-action-controls.md). Presentation captures an
explicit source, while normal entity commands and game handlers remain authoritative.

Use `view.entity_fx(entity, {hit_flash = 0})` to suppress the model hit highlight for one entity. The multiplier defaults to 1 and uses the existing entity_fx timing and easing.

Match view handlers may register `ui.on("keydown", function(e) ... end)`. The payload has the platform key name (e.g. `F9`, `Enter` or `Num1`), boolean `shift`, `ctrl`, `alt`, `super` and `screen` (`"playing"`, or `"paused"`: keys reach the handler while the match is paused too, so a panel that pauses the game can close on its own key). Return true to consume the press. Text fields retain keyboard input and an existing back handler takes precedence for Escape. Rules command hotkeys also accept these key names.

For a positional loop use `local h = sound.play("machinery", {x=12, z=5, y=1, loop=true})`. Move it with `sound.set(h, {x=13,z=5,y=1})`; stop it with `sound.stop(h, 0.2)`. Coordinates are world units, and omitted y defaults to zero.

UI Lua `game.announce(text[, interrupt])` reads a message aloud when the player has the screen reader on (returns false otherwise) and `game.screenReader([on])` reads or changes that setting ([docs/speech.md](speech.md#screen-reader)); documents mark changing text with `aria-live="polite"` or `"assertive"` instead.

`game.message(player, text, x, z, duration, style)` accepts optional display seconds and one project CSS class; use nil coordinates for a HUD-only line. Player 0 broadcasts. View scripts can use `view.notice(text, {duration=5, style="warning"})`; UI Lua supports `game.notice(text, 5, "warning")`. The Messages button reopens match history with newest lines first, including chat and system notices.

In-match chat from the Messages panel travels in the simulation command stream. Use `on("chat", function(e) ... end)` in simulation scripts to handle `e.player` and `e.text` deterministically; view scripts can use `view.on("chat", fn)`. Each message is one line of UTF-8, up to 256 bytes. Lobby chat uses its existing relay.

`game.player(slot).controller` is `human`, `computer` or `empty`. The server records controller transitions in confirmed input. Use `on("player_left", function(e) ... end)` to observe the departing slot in `e.player` and the replacement kind in `e.controller`. Disconnects leave a human seat empty until it resumes; reassignment of an existing bot to a different host keeps its computer controller.

View Lua can retain a particle handle from `h = view.start_fx(name, x, z, y)`. Use `view.move_fx(h, x, z, y, dx, dy, dz)` for an absolute position or `view.attach_fx(h, entity, offsetX, offsetZ, offsetY)` to follow a visible holder. The direction defaults to local up. `view.stop_fx(h)` lets particles fade and `view.kill_fx(h)` removes them immediately. Handles belong to the current match.

Use `view.shake_camera{amplitude=0.4,frequency=12,duration=0.5,x=20,z=15,radius=30}` to shake the main camera. Amplitude is in metres, frequency in Hz and duration in seconds. Radius gives linear distance falloff to zero. Omit radius for full strength everywhere.

### Native game-view data

`view.native_snapshot(module_id)` returns a detached viewer-authorized JSON object as a Lua table, or nil if no loaded module provides one or its snapshot is refused. This is view-only and uses the existing local viewer; it does not expose the privileged editor Inspector. The native owner is responsible for current visibility and permissions, bounded work and excluding private data. No simulation writes, external calls or implicit network replication. See `docs/native-modules.md`. Use existing `view.visual_position`, `view.to_screen`, `view.draw` (flat numeric triangle array) and script HUD documents to present that data. Source acceptance pending.

## Shared match queries in 5.0

The game query table reads existing ECS components and configuration. Both simulation and view VMs
can read `game.modes()` and `game.player_abilities(p)`. The view has no command actions. Use
`game.commands()` for immutable definitions and `game.command_cooldown(p, id)` for remaining
time. `game.hostile(a, b)` accepts owners 0 through 255 and rejects larger integers before conversion.
Owner 0 is passive, 255 is hostile to all players. The owner filter also accepts -1 for any owner.
Native equivalents and access declarations are in [match queries](native-modules.md#native-and-lua-match-queries).
