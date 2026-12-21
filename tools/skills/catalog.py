#!/usr/bin/env python3
"""Find repository recipes and produce explicit, side-aware library selections (stdlib only)."""
import argparse
import importlib.util
import json
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
CATALOG = ROOT/'skills/catalog.json'
# Category folders: skills/<category>/<skill>/SKILL.md (AGENTS.md 'Adding and updating repository skills').
CATEGORIES = ('core','gameplay','ai','world','ui','visuals','network','verification','meta','workflow','editor')

def load_meta():
    spec = importlib.util.spec_from_file_location('meta_catalog', ROOT/'tools/meta/catalog.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module

# Search vocabulary is routing metadata, not another copy of skill instructions.
ALIASES = {
 'aiverse-transmute':'transmute exchange property mass restitution обмен свойствами передача массы упругость',
 'aiverse-ecs-impact-damage':'nexus damage sharing redirect linked entities разделение урона связь сущностей',
 'aiverse-tag-conditions':'oath vow commitment grant breach клятва клятвы обязательство нарушение',
 'aiverse-geometry-algorithms':'polygon hull intersection',
 'aiverse-random':'random pcg sampling',
 'aiverse-spatial':'spatial grid hash bvh quadtree octree nearest radius segment пространство сетка дерево',
 'aiverse-nav':'nav pathfinding path search astar a* dijkstra hpa jps theta navmesh funnel flow field orca avoidance lpa dstar поиск пути навигация',
 'aiverse-persistent-world':'persistence wal checkpoint recovery backup world fork сохранение восстановление',
 'aiverse-region-lifecycle':'region world streaming ledger ecs tombstone journal change tracking undo log dirty-only ownership diagnostics delta revision rollback hot cold регион стриминг сущность журнал simulation LOD decision cadence simulation budget',
 'aiverse-noise':'noise worley tileable gradient fbm fractal turbulence ridged derivatives billow vector domain warp curl jacobian simplex skew lattice batch aos soa sampling simd sse2 avx2 neon',
 'aiverse-pulse':'pulse profiling profiler stutters hitch hotspots fps slow frames тормозит фризы просадки кадров профилирование профайлер',
 'aiverse-simd':'simd vector vectorize vectorization sse2 avx2 neon wasm simd128 intrinsics hot loop hotspot speed up cpu kernel batch lanes scalar reference bit exact симд векторизация ускорить горячий цикл',
 'aiverse-compute-profiler':'compute profiler gpu twin cpu gpu switch auto policy load twin bench profiler compute device профайлер переключение',
 'aiverse-device-telemetry':'telemetry device crash crashes stack fps p95 memory thermal heat throttling players phones opt-in consent server телеметрия падения нагрев троттлинг',
 'aiverse-world-processes':'world processes deterministic ecs world systems mechanics universal processes игровые мир процессы экосистем общие механики',
 'aiverse-echo':'echo acoustics hearing sound portal zone acoustic npc ear noise звук слышимость шум акустика порталы зоны',
 'aiverse-fracture':'fracture structural support collapse bond breaking destruction damage разрушение обрушение опоры балки связи',
 'aiverse-aether':'aether gas ventilation smoke toxin oxygen diffusion leak airflow газ вентиляция дым кислород токсин утечка',
 'aiverse-morph':'morph deform softbody spring vertex bend skin shape impact деформация мягкое тело пружина вершины импульс',
 'aiverse-crowd':'crowd navmesh routes formation agents slots path finding avoidance queue толпа маршруты путь навмеш очередь npc',
 'aiverse-imprint':'imprint tracks footprint scent residue trace trail decay diffusion следы запах отпечатки диффузия',
 'aiverse-circuit':'circuit power electric wires switches gates light doors motor pump сеть питание электричество провода выключатель двери',
 'aiverse-granular':'granular sand loose material grains sediment terrain dig fill brush песок осыпание грунт сыпучие земля',
 'aiverse-evolve':'evolve ecology region fertility succession pollution climate forest growth эволюция регион природа лес плодородие',
 'aiverse-society':'society forensics alibi accusation custody testimony улики расследование алиби показания npc knowledge rumors trust contact messages dialogue quest relations общество память слухи npc доверие отношения',
 'aiverse-character-locomotion':'wallrun wall-run wall slide walljump dash air dash grapple hook glide glider one-way platform drop through parkour паркур бег по стене рывок крюк кошка планирование односторонн платформ locomotion movement jump coyote slope ledge ladder swim climb mantle vault движение прыжок склон уступ лестница плавание лазание',
 'aiverse-ecs-shared-static':'ecs shared static immutable configuration prefab interned dedup memory snapshot rollback staticref sharedref scene read-only component component storage game editor общие статические компоненты префаб память конфиг дедупликация снапшот откат',
 'aiverse-voxel-world':'voxel voxels block blocks chunk chunks minecraft dig mine place raycast region save воксел блок чанк майнкрафт копат ставит регион',
 'aiverse-voxel-light':'voxel light skylight blocklight torch shadow flood свет освещен факел тень воксел',
 'aiverse-voxel-mesh':'voxel mesh meshing greedy ambient occlusion chunk render меш воксел затенен рендер чанк',
 'aiverse-voxel-gen':'voxel worldgen generator terrain biome cave ore tree seed infinite генерац биом пещер руда дерев бесконечн мир',
 'aiverse-voxel-ticks':'voxel fluid water lava flow sand gravity growth tick жидкост вода лава песок рост тик',
 'aiverse-voxel-nav':'voxel mob pathfinding spawn monster path моб путь спавн монстр воксел',
 'aiverse-voxel-replication':'voxel network multiplayer stream chunk server client replication сеть мультиплеер стрим чанк сервер реплик',
 'aiverse-world-calendar':'calendar clock day week shift schedule routine needs errands календар часы день недел смен расписан распорядок потребност поручен',
 'aiverse-weather-timeline':'weather rain wind gust wet puddles sky погода дождь ветер лужи мокр небо',
 'aiverse-vehicle-fx':'headlight brake indicator hazard beacon siren lamp skid tyre marks фары стоп поворотник аварийк мигалк сирен следы шин',
 'aiverse-swept-shapes':'swept sweep crossing pedestrian collision slide wall broadphase переход пешеход столкновен скольжен стен',
 'aiverse-derived-keys':'cache keys trigger variables lookup performance кэш ключ переменн поиск производительн',
 'aiverse-city-traffic':'traffic cars lanes signals lights pedestrians bus police ambulance fire tow gangs population трафик машин полос светофор пешеход автобус полици скор пожар эвакуатор банд жител',
 'aiverse-rules-files':'rules include split rules_io правила разбить include',
 'aiverse-nereid-water':'water ocean lake river swim nereid вода река океан',
 'aiverse-nereid-buoyancy':'buoyancy float drag swimming water плавучесть сила вода',
 'aiverse-nereid-interactions':'water splash ripple wake entry exit брызги волны след',
 'aiverse-nereid-cascades':'cascade waterfall river flow join водопад каскад соединение',
 'aiverse-nereid-currents':'current river flow stream shear течени река скорость',
 'aiverse-nereid-vortices':'vortex water eddy whirlpool swirl вихрь водоворот течение',
 'aiverse-physics':'box3d physics rigid collider collision hinge weld sensor raycast физик коллайдер столкнов шарнир датчик character controller kinematic capsule prediction platform push персонаж предсказание',
 'meta-economy':'shop store offer currency wallet магазин оффер валют кошелек покупк',
 'meta-social':'leaderboard ranking chat лидeрборд лидерборд рейтинг таблица чат',
 'meta-progression':'daily energy battlepass achievement ежеднев энерг достижен боевой пропуск',
 'meta-clans':'clan guild клан гильди', 'meta-items':'equipment instance экипиров предмет',
 'meta-tournaments':'tournament league турнир лиг', 'meta-loot':'chest loot сундук лут',
 'meta-albums':'album collection trade альбом коллекц обмен', 'meta-jobs':'queue crafting очередь крафт',
 'meta-research':'research prestige исследован престиж', 'meta-quests':'quest квест задан',
 'meta-events':'event событ ивент', 'meta-wars':'clanwar войн',
 'meta-async-pvp':'raid revenge рейд месть асинхрон', 'meta-matchmaking':'matchmaking матчмейкинг подбор',
 'meta-ratings':'elo glicko эло глико', 'meta-referrals':'referral promo реферал промокод',
 'meta-ads':'rewarded ads реклам', 'meta-offer-chains':'chain цепочк',
 'meta-notifications':'notification badge уведомлен', 'meta-offline':'offline income оффлайн доход',
 'meta-database':'database sqlite migration бд баз данных миграц',
 'meta-backend':'entitlement subscription подписк прав',
 'meta-client':'client outbox retry клиент повтор', 'meta-server':'server сервер сервак',
 'meta-ui':'screen interface экран интерфейс',
 'aiverse-card-runtime':'cards deck карточ колод', 'aiverse-turn-scheduler':'turn пошаг ход',
 'aiverse-grid-puzzles':'sokoban deadlock сокобан',
 'aiverse-puzzle-solvers':'puzzle match3 match-3 cascade shuffle hint flood pipes connectivity sliding 15-puzzle klotski packing polyomino sudoku nonogram constraint csp solver головолом три-в-ряд пятнашки судоку японский кроссворд', 'aiverse-rhythm-timing':'rhythm ритм',
 'aiverse-narrative-graphs':'story narrative dialogue relationship knowledge bark visual novel backlog consequence сюжет диалог отношения реплик визуальная новелла', 'aiverse-bots-commander':'rts bot ртс бот',
 'aiverse-bots-combatant':'fps bot фпс бот', 'aiverse-camera':'camera камер',
 'aiverse-orchestrator':'skill catalog orchestration скилл каталог оркестратор',
 'aiverse-combat-actions':'hitbox hurtbox dodge parry stagger poise lockon хитбокс уклон парир стаггер захват',
 'aiverse-stealth-senses':'stealth sight hearing noise footprint scent suspicion alert disguise hiding стелс зрение слух шум след подозрен тревог маскиров укрыт',
 'aiverse-settlement-production':'colony settlement city factory production recipe workstation haul logistics job schedule needs mood power grid electricity fluid water brownout disaster колони поселен город фабрик производств рецепт верстак перенос работ расписан потребност настроен электросет энерг вода авари бедстви',
 'aiverse-survival-ecology':'survival temperature cold hypothermia wet hunger thirst stamina shelter clothing weather ecosystem population predator prey animal deer wolf regrowth renewable выживан температур холод мокр голод жажд выносливост укрыти одежд погод экосистем популяц хищник жертв животн олен волк восстановлен ресурс',
 'aiverse-cinematic-gameplay':'cinematic cutscene timeline qte slowmo hitstop timescale sync staging checkpoint катсцен ролик таймлайн замедлен синхрон постановк чекпоинт',
 'aiverse-card-games':'card deck hand mulligan stack priority counter ccg deckbuilder board game hidden reveal карт колод рука муллиган стек приоритет контр настольн скрыт',
 'aiverse-tactics-grid':'tactics tactical turn hex grid cover flank overwatch initiative action points wego line of fire тактик пошагов гекс сетк укрыт фланг дозор инициатив очки действ',
 'aiverse-cards-turns-bots':'card bot turn planner tactics ai opponent evaluator lookahead бот карт планировщ ход тактик противник',
 'aiverse-action-bots':'bot opponent squad role formation objective melee shooter бот противник отряд роль формаци цел',
 'aiverse-vehicle-controllers':'vehicle car kart truck tank hover plane flight drive gear drift traction seat race lap checkpoint racing машин авто танк самолет гонк круг чекпоинт сиден дрифт',
 'aiverse-sports-rules':'sport football soccer hockey basketball ball goal pass shot tackle foul penalty formation спорт футбол хоккей мяч гол пас удар отбор фол пенальти расстановк',
 'aiverse-match-progression':'perk modifier xp experience level levelup offer reroll summon ally deck loadout pickup magnet перк модификатор опыт уровень прокачк призыв союзник колод лут магнит',
 'aiverse-object-interactions':'glyph vocabulary gestures phrase context hypotheses learned sign глиф изучение незнакомый грамматика фраза жесты',
 'aiverse-physical-interactions':'parallax perspective placement перспектива размер предмета carry pickup throw push pull rope joint door lock key platform elevator breakable debris destructible переноск подня брос толка тянут верев канат двер замок ключ платформ лифт разруш обломк',
 'aiverse-roads':'road roads spline street avenue junction crossing bridge tunnel parking bay highway rural дорог сплайн улиц проспект перекрест переход мост тоннел парковк карман шоссе грунтовк',
 'aiverse-building-gen':'building house procedural interior floors stairs stairwell door window room enterable здание дом процедурн этаж лестниц дверь окно комнат интерьер',
 'aiverse-building-style':'building style setting sci-fi scifi facade cladding mesh look glb city стиль сеттинг сайфай фасад облицовк здани застройк город вид architecture settings medieval fantasy steampunk cyberpunk alien post-apocalypse modern ancient asian solarpunk underwater industrial hangar wasteland pgs blondel stairs fire-escape ladder elevator strata lod PBR procedural textures архитектура сеттинги материалы текстуры лестниц пожарная ангар башня штаб лифт',
 'aiverse-bridge-engineering':'bridge bridges viaduct cable-stayed suspension truss arch bascule lift swing pontoon drawbridge span pier cutwater nereid мост мосты виадук вантовый подвесной ферма арочный разводной понтонный пролет опора ледорез балочный рамный консольный',
 'aiverse-gear-tiers':'gear armor helmet vest backpack shield tier level durability wear absorb capacity broken броня шлем жилет рюкзак щит уровень прочность износ вместимость экипировк',
 'aiverse-snapshot-delta':'snapshot delta compression baseline ack bandwidth netcode replication diff дельта снапшот сжатие трафик канал репликац',
 'aiverse-last-standing':'battle royale last standing shrinking zone circle storm safe zone phase red zone bombardment airdrop supply drop plane jump skydive parachute knockdown knock revive placement killfeed lobby countdown королевская битва зона сужающ круг фаз красн бомбардир аирдроп сброс самолет прыжок парашют нокдаун нокнут поднять место киллфид лобби отсчет',
 'aiverse-boss-encounters':'boss telegraph windup cone slam phase enrage adds rotation status stun burn slow mob wander hunt flee swarm босс телеграф замах конус фаз ярост призыв ротаци статус оглушен горен замедлен моб блужд охот бегств рой',
 'aiverse-anatomy-damage':'anatomy dismemberment gore flesh limb sever amputation fracture gib torso head arm leg hitzone tissue layer capability loss crawling disarm stump расчленение конечности ткани перелом отсечение анатомия ранение ползание обезоруживание',
 'aiverse-mesh-fracture':'mesh fracture slice cut plane voronoi shatter glass concrete cap triangulation island split obb hull разрушение раскол разрез меша плоскостью вороной стекло осколки триангуляция крышки',
}

# MCP and repository workflows (no runtime library): id, summary, source of truth.
WORKFLOWS=[
 ('aiverse-project-mechanics','Configure eleven Workshop map components via Studio Inspector or MCP and verify GameCore commands','examples/native/mechanics520/README.md'),
 ('aiverse-template-kits','Studio template kits: the genre chosen at project creation maps to capability packages and acceptance scenarios','apps/studio-native/template-kits.json'),
 ('aiverse-physical-sky','Configure native map sky, daylight, volumetric clouds and sun with PRISMA','docs/physical-sky.md'),
 ('aiverse-graph-authoring','Shared Studio graph canvas and domain adapters without duplicate graph execution','docs/agents/graph-framework.md'),
 ('aiverse-new-feature','Plan, implement and verify feature evidence and integration readiness','docs/agents/feature-contract.md'),
 ('aiverse-pulse','Diagnose frame time by map location, direction and events in PULSE or renderbench traces','docs/pulse.md'),
 ('aiverse-simd','SIMD path for computational CPU loops: shared backend layer, scalar reference, bit-exact parity tests, measurements','docs/simd.md'),
 ('aiverse-compute-profiler','Compute profiler and runtime CPU/GPU twin selection: Studio window, MCP tool, wiring a call site','docs/compute-gpu.md'),
 ('aiverse-device-telemetry','Opt-in device telemetry: frame pacing, memory, crashes, heat from players; collection server, Studio window, MCP','docs/device-telemetry.md'),
 ('aiverse-mcp-coverage','Audit real MCP tools/list, GUI-only restrictions and verified capability calls','docs/agents/mcp-coverage.md'),
 ('aiverse-warcraft3-import','Import licensed Warcraft III map archives and assets using the bounded MPQ/Studio pipeline','docs/warcraft3-import.md'),
 ('aiverse-gpu-batching','Profile renderer instance/material batching, Metal GPU counters and A/B capture parity','docs/geometry-performance.md'),
 ('aiverse-lens','LENS camera scene authoring, MCP validation and native Studio PNG capture','apps/editor/core/LensOps.cpp'),
 ('aiverse-lens-native','LENS native multi-camera scheduling, prepared-frame replay and GPU capture ownership','docs/camera-system.md'),

 ('aiverse-scene-entities','Native scene entity and component MCP authoring with stable light identity','docs/studio-light-entities.md'),
 ('aiverse-collab','Collaborative Studio editing: host/join a session, presence, own undo for agents through collab_* MCP tools','docs/collab.md'),
 ('aiverse-packages','Optional content from the AIVERSE-PACKAGES catalog: search, install into projects, lock, verify, publish by PR','docs/packages.md'),
 ('aiverse-lighting','Light entity authoring, probe GI and Luma through native MCP and shared runtime','docs/dynamic-gi.md'),
 ('studio-ui','HTML5 Studio editor windows with shared UI v1 components, typed native bridge and visual QA','docs/studio-design-system.md'),
 ('aiverse-human-creator','VIVID digital humans: DNA skin/eyes/hair/proportions, 52 rest channels, routes, rig and skin edits via human_* MCP or Studio Human Creator','docs/vivid.md'),
 ('aiverse-bots-configure','Computer player setup: rules.ai knobs, play styles, scripted director, strategic bots','docs/ai-controllers.md'),
 ('aiverse-bots-tune','Bot strength tuning with bot batches and a sweep over every map','engine/game/ComputerPlayer.cpp'),
 ('aiverse-bots-debug','Diagnose bots that do not play and teach ComputerPlayer a new mechanic','engine/game/MechAI.cpp'),
 ('aiverse-map-build','Build a playable map: generation or painting, starts, symmetry, validation, bot check','tools/mcp/main.cpp'),
 ('aiverse-unit-balance','Unit and faction balance: stats, duels, counter matrix, rules edits, bot batches','apps/editor/core/BalanceOps.cpp'),
 ('aiverse-lua-gameplay','Simulation Lua gameplay with determinism and per-tick budget rules','docs/scripting.md'),
 ('aiverse-campaign','Campaign mission chain, objectives, dialogs, camera, carry-over, campaign_run','engine/game/Campaign.h'),
 ('aiverse-new-mechanic','End-to-end engine mechanic: branch, data, code, tests, AI, docs, prototype, checksums','docs/game-format.md'),
 ('aiverse-look','Lighting, post effects with phone cost, materials, model view blocks, screenshots','docs/postfx.md'),
 ('aiverse-fx','Visual effects from templates or Unity prefabs, tuning, event binding, preview','docs/particles.md'),
 ('aiverse-niagara-vfx','Legacy Niagara-style discovery alias; use the official SpectraFX workflow','docs/spectrafx.md'),
 ('aiverse-spectrafx','SpectraFX universal graphs, particle assets, GPU RNG, checkpoint rollback, replay, capture and Studio/MCP authoring for native games','docs/spectrafx.md'),
 ('aiverse-prisma','PRISMA universal HDR post-processing, screen effects, volumes, camera profiles and GPU quality','docs/prisma.md'),
 ('aiverse-animation-ecs','Legacy C++ presentation ECS animation API and fixed-point root-motion handoff','engine/animation/EcsAnimationSystems.h'),
 ('aiverse-view','Genre-independent scene View: appearance, layers, visibility, packets and rendering adapters','docs/view.md'),
 ('aiverse-game-screens','Game screens and HUD with RmlUi and Lua, validation, phone previews','docs/ui-scripting.md'),
 ('aiverse-ui-constructor','Choose an interface style, compare ten numbered sprite sheets and save the selected recipe','tools/art2d/UiSprites.h'),
 ('aiverse-release-build','Platform packaging: branding, toolchains, size estimate, build and status','docs/overview.md'),
 ('aiverse-cloud-build','Cloud build on GitHub Actions in the game\'s own repository: setup, signing secrets, start, progress, download','docs/cloud-build.md'),
 ('aiverse-markup-bridge','MARKUP Send to Agent from a Debug build via the Agent Bridge on the user\'s computer: network limits, start, pairing, feedback, LivePatch proposals, accept/rollback, wake-up, troubleshooting','docs/agent-bridge.md'),
 ('aiverse-port-game','Port Unity or Godot projects: scan, import, resolve report items, verify','docs/engine-import.md'),
 ('aiverse-agent-branch','Agent branch and worktree workflow: merge main, area, builds, commits','AGENTS.md'),
 ('aiverse-main-merge','MAIN merge of agent branches with full test and checksum gates','AGENTS.md'),
 ('aiverse-game-wizard','Whole game from art and an idea with game_make, then bot, screen and phone checks','docs/game-wizard.md'),
 ('aiverse-tiles-2d','2D tile games: tilesets, tile layers, painting, sprites, atlases','tools/mcp/main.cpp'),
 ('aiverse-planets','Planet and orbit maps: bodies, generation presets, layouts, orbit fleets','docs/planets.md'),
 ('aiverse-strategic-campaign','Strategic layer: regions, armies, turn orders, bot factions, spawned battles','docs/game-format.md'),
 ('aiverse-special-modes','Top-down heroes, extraction raids and city traffic: data, samples, bots, checks','docs/direct-control.md'),
 ('aiverse-assets-import','Models, textures, sounds and animations: import, view blocks, Spine, Unity animation','docs/models.md'),
 ('aiverse-shader-graph','Shader Graph materials, post effects, particles and baked lighting with phone cost','docs/shader-graph.md'),
 ('aiverse-localization','Lang keys, translations, consistency checks, fonts and long strings on phones','engine/i18n/README.md'),
 ('aiverse-video','Video textures, in-world screens and clips with synced sound, CPU frame reading, MP4/MOV tools','docs/video.md'),
 ('aiverse-splats','Scenes from scans: Gaussian splat import (.ply/.splat/.spz/.aspl/.gltf/.glb), .aspl conversion, preview, map placement, chunked GPU draw','docs/splats.md'),
 ('aiverse-audio','audio.json sounds, buses, music and event bindings, verified by recording the mix','docs/game-format.md'),
 ('aiverse-visual-qa','Screenshot checks: editor, headless Xvfb, before/after, phone profiles, quality levels','AGENTS.md'),
 ('aiverse-mobile-perf','Phone budgets: frame and tick, post effects, LOD, lighting, Lua and simulation cost','docs/lua-coverage.md'),
 ('aiverse-online-battles','Online PvP and PvE: rollback, tick rate, simulated mobile links, reconnect','docs/battle-net.md'),
 ('aiverse-lockstep','Lockstep multiplayer module: deterministic numeric mode, rollback session, replays, desync reports and diff','docs/lockstep.md'),
 ('aiverse-online-backend','Ready online backend: accounts, cloud saves with the numeric-mode mark, leaderboards, matchmaking with battle tickets, parties with voice rooms; reference server, engine and Lua client','docs/online-backend.md'),
 ('aiverse-speech','Talking characters and screen reader: VOCE voices, Lua sound.say, captions, lip sync, baked external voices (Piper / cloud TTS)','docs/speech.md'),
 ('aiverse-voice-chat','Voice chat in multiplayer: team / all / proximity voice, push-to-talk, mute and block, noise suppression, party relay, Lua voice.*','docs/voice-chat.md'),
 ('aiverse-mods','Player mods: game.json policy, signed (trusted) and sandboxed mods, author tool, load order, conflicts, protected builds','docs/mods.md'),
 ('aiverse-time-travel','Time-travel debugger: rewind a replay to any tick, ECS state with component values, first divergent tick and component, restore checks','docs/time-travel.md'),
 ('aiverse-determinism-triage','Checksum mismatches: first differing tick and field, causes, fix and proof','docs/native-toolkit.md'),
 ('aiverse-playtest','Agent playtest: bots play the game and report crashes, stuck objects, dead ends, frozen worlds, nondeterminism and balance with frames and replays','docs/playtest.md'),
 ('aiverse-devlog','Website development log: devlog entries with real engine screenshots, system covers and the main-page showcase','tools/site/build.py'),
 ('aiverse-site-publish','Publish to the website: roadmap item before starting, which site data a change touches, screenshots for visual features, build.py publish','tools/site/build.py'),
 ('aiverse-docs-upkeep','README and translations, translated docs, format sections, readme check','tools/readme/check.py'),
 ('aiverse-shared-capability','Make a module-only feature usable by every project: move to engine/libraries, data blocks instead of genre modes, no compatibility headers, thin host adapters, checksum A/B','AGENTS.md'),
 ('aiverse-capability-audit','Feasibility and gap estimates from the genre status file, catalogs and module docs, not from memory','docs/capability-status.json'),
 ('aiverse-capability-request','Prepare and submit consented, minimal missing-capability requests to AIVERSE GitHub Issues','tools/feedback/capability_request.py'),
 ('aiverse-terrain','Terrain levels, heightfield, sub-cell detail, materials and heightmaps through MCP','docs/terrain.md'),
 ('aiverse-terra-first','TerraWeave-first world capability selection for every new game; custom only for verified gaps','skills/workflow/aiverse-terra-first/SKILL.md'),
 ('aiverse-genesis-world','GENESIS Studio plugin: populate a planet with evolved trees, grazers and predators from a designer brief via the genesis_world MCP tool, then bake GLB','skills/world/aiverse-genesis-world/SKILL.md'),
 ('aiverse-terra-vegetation','Photo foliage, native Arbor trees, dense grass patches, rocks, PBR and LOD authoring','skills/world/aiverse-terra-vegetation/SKILL.md'),
 ('aiverse-terraweave-caverns','Deterministic underground chambers, tunnels, cave meshes and planetary portals','engine/world/TerraWeaveCaverns.h'),
 ('aiverse-bridge-engineering','16 ARCHON constructive bridge schemes x 5 material systems, unified LOD0-3 / STRATA GLB, RoadView spline bridges and NEREID pier/pontoon water integration','engine/toolkit/BridgeGenerator.h'),
 ('aiverse-terraweave','Procedural world terrain, biomes, Arbor/Flora, Horizon HLOD, authored seams and native C++ scene integration','docs/terrain/TERRAWEAVE.md'),
 ('aiverse-water','Spline straits, rivers and open sea with shore types, bridges and the water window','docs/water.md'),
 ('aiverse-physis-authoring','PHYSIS map configuration through revision-checked MCP operations and Undo/Redo','apps/editor/core/PhysisOps.cpp'),
 ('aiverse-physis','Genre-neutral nature, climate, wind, gravity, storms, ECS and Box3D adapter with editor diagnostics','docs/physis.md'),
 ('aiverse-city-blocks','City block paving, curb elevations, planting beds and street furniture','skills/world/aiverse-city-blocks/SKILL.md'),
 ('aiverse-city-planner','Procedural city maps with the city / metropolis generator preset','docs/city-planner.md'),
 ('aiverse-city-economy','City-game commerce, careers and the top-down hero arsenal','docs/commerce.md'),
 ('aiverse-projectile-programs','Ordered projectile flight programs: pierce, split, ricochet, arcs for RTS and FPS','docs/projectile-programs.md'),
 ('aiverse-cloth','Optional XPBD visual cloth: CPU/GPU solver, render, pins, colliders, wind, LOD','docs/cloth.md'),
 ('aiverse-shatter','SHATTER full destructibility: Voronoi fracture at the hit point, load through columns and slabs, collapse, deterministic debris','docs/agents/destruction.md'),
 ('aiverse-liqua','LIQUA volumetric particle liquids: water in vessels, jets, oil, honey, mud, lava; bodies, buoyancy, NEREID hand-over, surface rendering','docs/liqua.md'),
 ('aiverse-wind-masks','Hierarchical wind masks: shared mask library, per-class profiles, model sidecars, Arbor tree rigs, one GPU graph','docs/wind-masks.md'),
 ('aiverse-cables','Procedural cable geometry: power lines, ropes, wire bundles with sag','docs/cables.md'),
 ('aiverse-paint-layers','View Lua render-texture canvases and ground paint layers','docs/render-texture.md'),
 ('aiverse-script-hud','Data-only HUD bindings: scriptHud panels, world counters, entity actions','docs/script-hud.md'),
 ('aiverse-controls','Client gamepad and region swipe controls in game.json','docs/gamepad.md'),
 ('aiverse-editor-extension','Dockable HTML5 Studio panels, project Lua extensions, independent native preview viewports and Hierarchy grouping','apps/studio-web/src/panels/StudioPanelRenderer.tsx'),
 ('aiverse-modeling','In-engine model, rig and animation authoring through MCP and editor windows','docs/modeling.md'),
 ('aiverse-bunkerwars-skills','Convert Bunker Wars energy skills into rules player abilities','docs/bunkerwars-skills.md'),
 ('aiverse-flow-economy-warfare','Flow-economy wars: radar, jammers, reclaim, stockpiles and interceptors, wind, attack runs, TA import','docs/game-format.md'),
 ('aiverse-voxel-game','Minecraft-like game from the voxel packages and existing libraries: loop order, data, checks, gaps','docs/voxel.md'),
 ('aiverse-macro','MACRO custom surface graphs, metric relief, MCP authoring, procedural grains, per-view LOD and budgets','docs/macro.md'),
 ('aiverse-strata','STRATA virtual geometry CPU authoring, MCP analysis, native routing and GPU verification','docs/strata.md'),
 ('aiverse-texture-rhi','Native texture dimensions, virtual pages, mip streaming, backend sampling and GPU acceptance','docs/texture-rhi.md'),
 ('aiverse-webgpu','Web builds on WebGPU with WebGL2 fallback: WGSL shader pack recording and freshness, backend choice, browser GPU twins and pass timers','docs/webgpu.md'),
 ('aiverse-skill-authoring','Add or change a repository skill with its code, registration, catalog and audit','tools/skills/audit.py'),
 ('aiverse-publish-builds','Editor packages for Windows and macOS on the builds branch (MAIN only)','tools/release/publish_builds.py'),
 ('aiverse-driving','Top-down hero at the wheel: rules driving, handling table, steering wheels, decks, autopilot','docs/driving.md'),
 ('aiverse-racing','Races in any project: rules and map "race" (grid, countdown, ordered checkpoints, laps, standings, wrong way, respawn, race bots, shared HUD and chase camera), racegen tracks','docs/races.md'),
 ('aiverse-city-server','Persistent city server: near-hero snapshots, tickets, seats, accounts, client mirror','docs/city-server.md'),
 ('aiverse-replica','Generic server-authoritative replication: schema, delta snapshots, interest, budget, prediction, clock','docs/replica.md'),
 ('aiverse-place-server','Server-authoritative place hosting: tickets, encrypted UDP, WebSocket gate, reconnect, bots','docs/replica.md'),
 ('aiverse-autolod','Static model LOD generation with meshoptimizer and LOD transitions in the renderer','docs/autolod.md'),
 ('aiverse-qa-pass','QA of a built version: patch notes as test plan, preflight, build, read-only testers per instrument, merged evidence report','skills/workflow/aiverse-qa-pass/SKILL.md'),
 ('aiverse-feature-critic','Adversarial review of a landed game feature: reached in game, rulings built, unread keys, checks that cannot fail, determinism, saves','skills/verification/aiverse-feature-critic/SKILL.md'),
 ('aiverse-economy-model','Design-time seeded economy model on real analytics days: profiles, sweeps, targets with misses, owner rulings','tools/balance/economy_model.py'),
 ('aiverse-store-kit','Store listing and art: fact sheet from the build, short and full description, captions, posters with a real capture pasted in, icon, feature graphic','tools/store/composite.py'),
]
WORKFLOW_ALIASES={
 'aiverse-project-mechanics':'mechanics520 project_mechanics mechanic_list mechanic_get mechanic_set polaris resonance umbra workshop резонанс полярис умбра',
 'aiverse-qa-pass':'qa test testing tester smoke release candidate build version patch notes changelog regression verdict evidence device emulator adb publisher handover тест тестирование тестировщик смоук релиз кандидат версия билд патчноуты изменения регресс проверка девайс эмулятор издатель',
 'aiverse-feature-critic':'review reviewer critic adversarial audit second opinion verify claims unreachable feature dead key lint checks cannot fail determinism save migration ревью ревьюер критик проверка аудит второе мнение недостижим ключ сценарий детерминизм сохранение',
 'aiverse-economy-model':'economy design model progression pacing curve prices rewards rewarded ads content length days sessions analytics cohort profiles sweep targets idle tycoon экономика модель прогрессия темп кривая цены награды реклама длина контента дни сессии аналитика когорт профили свип цели баланс',
 'aiverse-store-kit':'store listing google play app store aso description short description title captions alt text screenshots posters icon feature graphic marketing стор магазин листинг описание короткое заголовок подписи скриншоты постеры иконка баннер маркетинг',
 'aiverse-physical-sky':'небо неба небес облак дневно закат рассвет атмосфер sky skies daylight sunset sunrise cloud clouds skydome skybox panorama atmosphere',
 'aiverse-mcp-coverage':'mcp protocol server tools registry capabilities coverage audit tools/list tools/call introspection registration agents проверка скиллы инструменты мсп',
 'aiverse-warcraft3-import':'warcraft warcraft3 wc3 wc3x mpq w3x w3m mdx mdl blp map importer stormlib reforged варкрафт импорт карта архив',
 'aiverse-gpu-batching':'gpu batching material batches instancing metal icb draw calls performance profiling counters renderer батчинг батчи инстансинг производительность отрисовка',
 'aiverse-packages':'package packages catalog plugins download install asset store marketplace pbr textures materials template пакет пакеты каталог плагины скачать установить магазин ассетов материалы текстуры шаблон',
 'aiverse-lens':'lens camera cameras capture offscreen minimap камер захват линз',
 'aiverse-lens-native':'lens native camera replay snapshot gpu capture натив камер захват',

 'aiverse-macro':'custom surface texture graph пользовательская поверхность свой материал macro microgeometry grains sand snow soil gravel surfel splat virtual material bark cone scale physical height MCP макро кора шишки микрогеометрия песок песчинки снег грунт гравий',
 'aiverse-strata':'strata страта virtual geometry meshlet streaming lod batching батчинг геометрия',
 'aiverse-physis-authoring':'physis authoring mcp map config validate weather wind gravity настройка погода карта',
 'aiverse-physis':'physis nature weather wind gust storms tornado hurricane gravity force physical fields ecs climate environment box3d diagnostics terra water природ природные явления ветер смерч ураган гравитац климат',
 'aiverse-racing':'racing race racer lap laps track circuit kart grid countdown checkpoint finish standings chase гонк гонщик трасс круг финиш старт заезд кольцев',
 'aiverse-driving':'drive driving car vehicle wheel steer autopilot deck tunnel bridge crash вожден машин руль колес автопилот туннел мост авари',
 'aiverse-city-server':'city server persistent world mmo seats tickets accounts mirror сервер город постоянн мир игроков билет счет',
 'aiverse-replica':'replica replication server authoritative snapshot delta interest budget prediction interpolation schema репликация сервер авторитетный снапшот предсказание',
 'aiverse-place-server':'place server host hosting tickets secure udp websocket wss reconnect bots replica сервер хостинг билет переподключение',
 'aiverse-autolod':'lod autolod meshoptimizer simplify levels detail упрощен уровни детализац',
 'aiverse-game-wizard':'wizard game_make whole game idea мастер сделать игру идея',
 'aiverse-tiles-2d':'2d tile tiles tileset sprite тайл тайлы тайлсет спрайт',
 'aiverse-planets':'planet planets orbit moon space планет орбит луна космос',
 'aiverse-strategic-campaign':'strategic campaign total war regions turns глобальн стратегическ карта регион ход',
 'aiverse-special-modes':'topdown twin-stick hero raid extraction traffic cars pedestrians герой рейд эвакуац трафик машин пешеход',
 'aiverse-assets-import':'asset model models texture import animation spine gltf ассет модел текстур импорт анимац',
 'aiverse-shader-graph':'shader graph lightmap bake probe gi шейдер граф запекан лайтмап',
 'aiverse-localization':'localization translation language lang i18n локализац перевод язык',
 'aiverse-video':'video mp4 mov movie clip cutscene screen texture playback frames record recording webcam видео ролик экран кадр запис клип',
 'aiverse-splats':'splat splats gaussian splatting 3dgs scan scanned photogrammetry ply spz aspl KHR_gaussian_splatting point cloud real place room скан сплат гауссов сканирование фотограмметрия облако точек',
 'aiverse-audio':'audio sound music sfx voice звук музык озвучк',
 'aiverse-visual-qa':'screenshot visual qa xvfb compare скриншот снимок визуальн проверк',
 'aiverse-mobile-perf':'performance perf fps phone mobile budget lod производительн фпс телефон мобильн бюджет',
 'aiverse-online-battles':'online network pvp pve rollback netcode multiplayer онлайн сеть мультиплеер откат',
 'aiverse-mods':'mods modding mod игроков игрокам модов player mods modpack workshop user generated content ugc signature trusted sandbox load order conflict overlay моды мод моддинг игроки подпись песочница порядок конфликт',
 'aiverse-speech':'озвуч озвучить персонаж говорить speech tts text-to-speech talking npc dialogue line narrator narration screen reader blind accessibility lip sync lipsync viseme subtitles captions piper baked voice синтез речи говорящ реплик диалог диктор чтец экрана слепых незрячих доступност губ субтитр',
 'aiverse-voice-chat':'voice chat microphone push-to-talk ptt opus mute block proximity positional team party relay noise suppression голосовой чат голос микрофон рация пати шумоподавление',
 'aiverse-lockstep':'lockstep multiplayer deterministic replay checksum desync rollback numeric mode fixed point детерминизм реплей рассинхрон чексумма мультиплеер',
 'aiverse-online-backend':'online backend party parties group friends squad invite code party voice server accounts login guest password cloud save saves leaderboard leaderboards matchmaking queue ticket rating elo backend аккаунт вход логин гость облачн сохранен сейв лидерборд таблица рекордов матчмейкинг очередь билет рейтинг бэкенд сервер группа пати друзья отряд код приглашения',
 'aiverse-time-travel':'time travel debugger rewind replay seek tick scrub state inspect divergence desync first tick component trace restore snapshot перемотка отладчик реплей тик состояние рассинхрон расхождение',
 'aiverse-determinism-triage':'determinism desync checksum mismatch детерминизм рассинхрон контрольн сумм',
 'aiverse-playtest':'playtest autoplay bots play test crash stuck dead end softlock freeze qa report frames replay balance плейтест автоплейтест боты падени застрева тупик зависан отчёт кадр баланс',
 'aiverse-site-publish':'publish site website gh-pages pages roadmap deploy upload screenshots system page docs releases выложить залить сайт опубликовать роадмап дорожная карта скрины',
 'aiverse-devlog':'devlog website site screenshots showcase cover changelog progress gh-pages pages ход разработки сайт скриншот скрин кадр обложка витрина',
 'aiverse-docs-upkeep':'docs readme documentation translation документац ридми перевод',
 'aiverse-shared-capability':'genre split shared capability any project module only extract move engine library adapter host compatibility header no genre mode жанр разделение общий любой проект вынести перенести модуль адаптер',
 'aiverse-capability-audit':'mechanics status what exists code audit stale механики пробелы что есть статус устарел capability audit gap gaps missing feasibility estimate limits can engine genre minecraft voxel sandbox чего не хватает оценк можно ли сделать возможност ограничен пробел жанр движок умеет',
 'aiverse-capability-request':'feature request missing capability feedback report engine gap github issue запрос фичи не хватает движок отправить пожелание',
 'aiverse-terrain':'terrain relief heightfield heightmap sculpt cliff detail splat рельеф высот скульпт обрыв ландшафт',
 'aiverse-terra-first':'new game create game world environment terra terraweave новый проект игра создать мир окружение терра',
 'aiverse-genesis-world':'genesis creature creatures fauna flora animal animals species predator grazer herbivore carnivore populate ecosystem evolution evolve planet alien wildlife monster beast существо существа фауна флора животное животные вид виды хищник травоядное заселить заселение экосистема эволюция планета инопланетный зверь',
 'aiverse-terra-vegetation':'terra trees grass rocks vegetation foliage arbor density lod pbr photo plant cutout терра деревья трава камни валуны растительность лес фото растение растения фотографии',
 'aiverse-terraweave':'terraweave terra weave terrain foliage forest arbor flora horizon hlod canopy biome tree generation seam near far генерация лес деревья биомы ландшафт',
 'aiverse-water':'water river strait sea shore beach cliff embankment вода река пролив море берег пляж набережн',
 'aiverse-city-blocks':'city blocks plaza courtyard curb sidewalk planter flowerbed paving zfight квартал площадь двор бордюр тротуар клумб мощение',
 'aiverse-city-planner':'city town streets blocks district generator gta город улиц квартал генератор',
 'aiverse-city-economy':'commerce business bank loan career rank perk arsenal weapon ammo money бизнес банк кредит карьер ранг оружие патрон деньг',
 'aiverse-projectile-programs':'projectile pierce split fork ricochet chain arc homing снаряд пробит рикошет разделен дуга самонавод',
 'aiverse-cloth':'cloth flag cape curtain sail xpbd ткань флаг плащ занавес парус',
 'aiverse-shatter':'shatter destruction destructible break breakable voronoi fracture collapse demolition column slab load debris rubble explosion разрушение разрушаемость обрушение колонна плита нагрузка обломки взрыв',
 'aiverse-liqua':'liquid fluid water vessel cup jet fountain pour splash lava mud honey oil sph pbf flip volumetric жидкость вода сосуд струя фонтан лава грязь мёд масло',
 'aiverse-wind-masks':'wind sway foliage tree branch mask vegetation ветер маска колыхание дерево ветка листва',
 'aiverse-cables':'cable cables wire power line rope трос провод кабель лэп',
 'aiverse-paint-layers':'render texture canvas paint trail mask decal холст рисован след маск',
 'aiverse-script-hud':'hud panel counter label binding entity action худ панел счётчик подпис кнопк',
 'aiverse-controls':'gamepad controller joystick swipe region controls геймпад джойстик свайп управлен',
 'aiverse-editor-extension':'editor window html5 studio dock panel lua hierarchy inspector details редактор окно иерарх инспектор preview viewport preview3d independent offscreen picking native camera sdk MCP session превью вьюпорт независимая камера выбор объект',
 'aiverse-modeling':'modeling mesh model rig weights animation lod fur шерсть мех моделирован меш модел риг анимац',
 'aiverse-bunkerwars-skills':'bunker wars mushroom energy skills converter бункер скилл энерг конвертер',
 'aiverse-flow-economy-warfare':'total annihilation ta flow radar sonar jammer stealth submarine reclaim repair assist patrol nuke anti-nuke stockpile intercept wind tidal geothermal bomber self-destruct hpi радар сонар глушилк стелс подлодк разбор ремонт помощь патрул ядерк противоракет накоплен перехват ветер прилив геотерм бомбардировщ самоуничтож',
 'aiverse-voxel-game':'minecraft voxel block sandbox survival craft mining майнкрафт воксел блок песочниц выживан крафт шахт',
 'aiverse-skill-authoring':'skill skills author add catalog audit скилл скиллы добав каталог аудит',
 'aiverse-publish-builds':'publish builds branch release editor zip публикац сборк редактор',
 'aiverse-bots-configure':'bot bots ai computer opponent rules.ai difficulty style personality scripted director бот боты ии компьютер противник сложност стиль характер',
 'aiverse-bots-tune':'bot bots tune strength winrate sweep balance_batch бот боты сила винрейт прогон карт',
 'aiverse-bots-debug':'bot bots debug stuck idle commands mechanic teach бот боты отладк застрял команд механик',
 'aiverse-map-build':'map level generate terrain start symmetry карта карты уровень генерац рельеф старт симметр',
 'aiverse-unit-balance':'balance unit units faction counter duel matrix баланс юнит юниты фракци контр дуэл матриц',
 'aiverse-lua-gameplay':'lua script scripting mechanic луа скрипт механик',
 'aiverse-campaign':'campaign mission briefing objective dialog cutscene кампани мисси брифинг цел диалог',
 'aiverse-new-mechanic':'mechanic feature engine branch механик фича движок',
 'aiverse-human-creator':'human character digital human face skin eyes iris hair groom dna creator vivid metahuman avatar персонаж человек лицо кожа глаза волосы причёска цифровой',
 'aiverse-look':'look lighting light postfx bloom material texture visual свет освещен постэффект материал текстур вид',
 'aiverse-fx':'fx effect particles explosion эффект частиц взрыв',
 'aiverse-niagara-vfx':'niagara unreal vfx legacy compatibility ниягара анриал старая совместимость',
 'aiverse-spectrafx':'spectrafx spectra vfx particles particle graph effects visual ecs game genre gpu cpu spectrum спектрафх эффекты частицы граф универсальн',
 'aiverse-scene-entities':'scene entity component inspector hierarchy transform mcp сущность компоненты лампа свет',
 'aiverse-collab':'collaborative co-editing multiplayer editor session invite presence cursor together совместное редактирование вместе приглашение курсоры одновременно',
 'aiverse-lighting':'lighting light luma gi probes mcp освещение свет лампа пробы',
 'aiverse-prisma':'prisma postfx postprocess post-processing bloom hdr exposure tonemap lut grade depth of field motion blur taa ssr volume screen-space постобработка постэффект призма камера',
 'aiverse-animation-ecs':'animation ecs clip montage retarget budget fixed root motion animation system анимация бюджет корневая',
 'aiverse-motionweave':'motionweave animation rig retarget pose workers scheduler shared universal анимация риг потоки montage notify root motion warp warping ragdoll inertialization crowd facial viseme монтаж ретаргет рэгдолл варпинг лицо',
 'aiverse-view':'view scene appearance packet visibility frustum layers universal genre independent отображение сцена видимость',
 'aiverse-game-screens':'ui screen menu hud shop rml интерфейс экран меню худ магазин',
 'aiverse-ui-constructor':'ui constructor sprite sprites kit palette modern flat illustrated styles compare variants конструктор интерфейс спрайт палитр стили стиль вариант выбрать кнопки рамки',
 'aiverse-release-build':'build release platform android ios web windows macos linux package сборк релиз платформ',
 'aiverse-cloud-build':'cloud build github actions ci remote ios without mac android windows signing secrets testflight облачн сборк облако без мака подпис',
 'aiverse-markup-bridge':'markup bug report screenshot send agent bridge pairing livepatch proposal debug lan wifi feedback разметк баг отчёт скриншот агент мост сопряжен отладк',
 'aiverse-port-game':'port import unity godot перенос импорт порт',
 'aiverse-agent-branch':'agent branch worktree commit merge агент ветк коммит',
 'aiverse-main-merge':'main merge integrate checksums мердж слияни интеграц',
}

PACKAGE_REF=re.compile(r'^[a-z0-9][a-z0-9-]{1,62}(@[\^~>=]*[0-9][0-9.]*)?$')

def skill_packages(path):
    """Content packages a skill needs, from its frontmatter line `packages: a, b@^1.2` (AIVERSE-PACKAGES
    catalog ids; agents install them with tools/pkg/aiverse_pkg.py skill <id> --project P)."""
    text=(ROOT/path).read_text(encoding='utf-8')
    if not text.startswith('---\n'):return []
    head=text[4:text.find('\n---',4)]
    for line in head.splitlines():
        if line.startswith('packages:'):
            refs=[x.strip() for x in line[len('packages:'):].replace('[','').replace(']','').split(',') if x.strip()]
            for r in refs:
                if not PACKAGE_REF.match(r):raise ValueError(f'{path}: bad package reference {r!r}')
            return refs
    return []

def skill_path(skill):
    hits=sorted((ROOT/'skills').glob(f'*/{skill}/SKILL.md'))
    if len(hits)!=1:raise ValueError('skill folder not found exactly once: '+skill)
    return hits[0].relative_to(ROOT).as_posix()

# Recipes that reuse existing engine owners, not independent CMake packages.
SHARED_RECIPES = [
    ('aiverse-spatial','Generic integer spatial grids, hashes, BVH and trees','engine/spatial/Spatial.h','tools',[],[]),
    ('aiverse-neural','SYNAPSE on-device neural networks: ONNX inference CPU + GPU twins, NeuralPolicy ECS, deterministic int8 path, neural locomotion, image upscale, training scripts','engine/neural/NeuralSession.h','tools',[],["neural","network","onnx","inference","policy","machine learning","imitation","train","quantize","upscale","locomotion","нейросеть","нейросети","обучение","политика"]),
    ('aiverse-fog-of-war','Fog of war per project: mode, optional memory (ghosts of last seen objects, orders on them), six look presets and every look value via rules, Studio and MCP','engine/game/FogMemory.cpp','tools',[],["fog","fog of war","vision","memory","ghost","explored","preset","туман","туман войны","память","призрак"]),
    ('aiverse-nav','NAV pathfinding: best-first search, graphs, navmesh funnel, grid A*/HPA*/JPS/Theta*, LPA*/D* Lite, flow fields, ORCA, GPU twins','engine/nav/BestFirstSearch.h','tools',[],[]),
    ("aiverse-building-alien-civilization", "Alien Civilization setting: neutral building massing, architectural grammar, decorations, PBR material maps", "engine/assets/building-styles/alien-civilization.json", "presentation", ["aiverse-building-style"], ["building","architecture","alien-civilization","texture","PBR","facade","style","здание","сеттинг"]),
    ("aiverse-building-ancient-civilizations", "Ancient Civilizations portable building grammar, authored material PBR texture patterns and facade decorations", "engine/assets/building-styles/ancient-civilizations.json", "presentation", ["aiverse-building-style"], ["building","ancient-civilizations","architecture","facade","materials","PBR","surface","texture","сеттинг","здание"]),
    ("aiverse-building-asian-historical", "Asian Historical procedural architectural forms, 128x128 PBR surface textures, material palettes and decorations", "engine/assets/building-styles/asian-historical.json", "presentation", ["aiverse-building-style"], ["building","asian-historical","architecture","style","PBR","surface","texture","decor","здание","сеттинг"]),
    ("aiverse-building-cyberpunk", "Cyberpunk setting: neutral building massing, architectural grammar, decorations, PBR material maps", "engine/assets/building-styles/cyberpunk.json", "presentation", ["aiverse-building-style"], ["building","architecture","cyberpunk","texture","PBR","facade","style","здание","сеттинг"]),
    ("aiverse-building-dark-fantasy", "Dark Fantasy building architecture grammar, deterministic PBR maps, materials, decorations and neutral structural silhouettes", "engine/assets/building-styles/dark-fantasy.json", "presentation", ["aiverse-building-style"], ["buildings","architecture","dark-fantasy","procedural","materials","PBR","textures","decor","здания","архитектура"]),
    ("aiverse-building-medieval-fantasy", "Medieval Fantasy building architecture grammar, deterministic PBR maps, materials, decorations and neutral structural silhouettes", "engine/assets/building-styles/medieval-fantasy.json", "presentation", ["aiverse-building-style"], ["buildings","architecture","medieval-fantasy","procedural","materials","PBR","textures","decor","здания","архитектура"]),
    ("aiverse-building-modern", "Modern / Contemporary portable building grammar, authored material PBR texture patterns and facade decorations", "engine/assets/building-styles/modern.json", "presentation", ["aiverse-building-style"], ["building","modern","architecture","facade","materials","PBR","surface","texture","сеттинг","здание"]),
    ("aiverse-building-post-apocalypse", "Post-Apocalypse portable building grammar, authored material PBR texture patterns and facade decorations", "engine/assets/building-styles/post-apocalypse.json", "presentation", ["aiverse-building-style"], ["building","post-apocalypse","architecture","facade","materials","PBR","surface","texture","сеттинг","здание"]),
    ("aiverse-building-scifi-space", "Sci-Fi / Space setting: neutral building massing, architectural grammar, decorations, PBR material maps", "engine/assets/building-styles/scifi-space.json", "presentation", ["aiverse-building-style"], ["building","architecture","scifi-space","texture","PBR","facade","style","здание","сеттинг"]),
    ("aiverse-building-solarpunk", "Solarpunk procedural architectural forms, 128x128 PBR surface textures, material palettes and decorations", "engine/assets/building-styles/solarpunk.json", "presentation", ["aiverse-building-style"], ["building","solarpunk","architecture","style","PBR","surface","texture","decor","здание","сеттинг"]),
    ("aiverse-building-steampunk", "Steampunk building architecture grammar, deterministic PBR maps, materials, decorations and neutral structural silhouettes", "engine/assets/building-styles/steampunk.json", "presentation", ["aiverse-building-style"], ["buildings","architecture","steampunk","procedural","materials","PBR","textures","decor","здания","архитектура"]),
    ("aiverse-building-underwater", "Underwater procedural architectural forms, 128x128 PBR surface textures, material palettes and decorations", "engine/assets/building-styles/underwater.json", "presentation", ["aiverse-building-style"], ["building","underwater","architecture","style","PBR","surface","texture","decor","здание","сеттинг"]),
    ("aiverse-building-modules", "Runtime open/close/toggle with speed of building doors, gates, operable windows and sliding roof as deterministic ECS state with collision, navigation, saves, replay and gameplay/AI events", "engine/buildings/BuildingModuleRuntime.h", "simulation", ["aiverse-building-style"], ["building","door","gate","window","roof","open","close","toggle","runtime","дверь","ворота","окно","крыша","открыть","закрыть"]),
    ("aiverse-persistent-world", "Durable world ledger WAL, checkpoints, recovery, retention and backup forks", "engine/world/PersistentWorldSession.h", "simulation", [], ["persistence","wal","checkpoint","recovery","backup","world fork","сохранение","восстановление"]),
    ("aiverse-haptics", "Haptic feedback: gamepad rumble, phone and web vibration from physics contacts, vehicle telemetry, PHYSIS quakes, damage, shots and sim events; game.json haptics effects and rules, player strength/off in the InputFlow profile", "engine/platform/Haptics.h", "presentation", [], ["haptic","haptics","vibration","rumble","force feedback","vibrate","gamepad","controller","phone","taptic","вибрация","тактильные","отдача"]),
    ("aiverse-xr", "VR headsets and phone AR: XR controllers and hands through InputFlow, XR rig, grab and throw, teleport, in-world UI panels, AR planes/anchors/hit tests, recorded AR sessions, OpenXR and WebXR hosts", "engine/xr/XrRig.h", "presentation", [], ["xr","vr","ar","virtual reality","augmented reality","headset","openxr","webxr","quest","arcore","arkit","hand tracking","teleport","grab","виртуальная реальность","дополненная реальность","шлем"]),
    ("aiverse-region-lifecycle", "Shared deterministic region identity, atomic vehicle groups, ECS change journals, sparse undo transactions, admission and ownership diagnostics; authoritative decision LOD", "engine/mechanics/world/RegionEntityLedger.h", "simulation", [], ["region","world","streaming","ledger","ecs","tombstone","journal","change tracking","undo log","dirty-only","ownership diagnostics","delta","revision","rollback","hot","cold","регион","стриминг","сущность","журнал","simulation LOD","decision cadence","hot warm cold","simulation budget","LOD симуляции"]),
]

def generate():
    entries=[]
    packages=json.loads((ROOT/'libraries/catalog.json').read_text(encoding='utf-8'))['packages']
    ids={p['id']:Path(p['skill']).parent.name for p in packages}
    for p in packages:
        entries.append(dict(id=ids[p['id']],package=p['id'],path=p['skill'],domain='gameplay',
            summary=p['summary'],side=p['layer'],runtime=p['runtime'],target=p.get('cmakeTarget'),
            dependencies=[ids[x] for x in p.get('packageDependencies',[])],
            backendDependencies=p.get('linkDependencies',[]),requiresOwner=p.get('requiresOwner'),
            source=p['source']))
    modules={p['id']:p for p in json.loads((ROOT/'engine/meta/modules.json').read_text(encoding='utf-8'))['modules']}
    for key,summary,skill,source in load_meta().PACKAGES:
        definition=modules.get(key)
        deps=['meta-'+d for d in definition['dependencies']] if definition else {'database':['meta-server'],'ui':['meta-client'],'server':['meta-economy']}.get(key,[])
        target=definition['target'] if definition else {'client':'AIVERSE::meta_client','server':'AIVERSE::meta_server'}.get(key)
        entries.append(dict(id=skill,package=key,path=f'skills/meta/{skill}/SKILL.md',domain='meta',summary=summary,
            side='client' if key in ('client','ui') else 'database' if key=='database' else 'server',
            runtime='static' if target else 'assets' if key=='ui' else 'none',target=target,
            dependencies=deps,backendDependencies=[],source=source))
    for name,description in [('meta-game','Choose meta-game recipes'),('meta-compose','Compose a selected meta project'),('aiverse-orchestrator','Find skills and resolve minimal library dependencies')]:
        entries.append(dict(id=name,package=None,path=skill_path(name),domain='workflow',summary=description,
            side='tools',runtime='none',target=None,dependencies=[],backendDependencies=[],source='tools/skills/catalog.py'))
    entries.append(dict(id='aiverse-roads',package=None,path='skills/world/aiverse-roads/SKILL.md',domain='gameplay',
        summary='Spline roads: road types, map roadNetwork, editor tool and road_* ops, tiles, checks',
        side='tools',runtime='none',target=None,dependencies=[],backendDependencies=[],source='engine/roads/RoadNet.cpp'))
    # Native ECS opt-in engine feature, not a separately installed library.
    # Register it as a gameplay recipe (runtime=none) so skill routing reads
    # its native headers without inventing a duplicate CMake library target.
    entries.append(dict(id='aiverse-ecs-shared-static',package=None,
        path='skills/gameplay/aiverse-ecs-shared-static/SKILL.md',
        domain='gameplay',
        summary='Immutable SharedRef and StaticRef ECS configs, prefab dedup, snapshots and multi-world scene integration',
        side='tools',runtime='none',target=None,dependencies=[],backendDependencies=[],
        source='engine/sim/SharedStaticComponents.h'))
    for name,summary,source,side,deps,keywords in SHARED_RECIPES:
        entries.append(dict(id=name,package=None,path=skill_path(name),domain='gameplay',
            summary=summary,side=side,runtime='none',target=None,dependencies=deps,
            backendDependencies=[],requiresOwner=None,source=source))
    # Native World Processes are opt-in ECS capabilities, not library packages.
    # Gameplay recipes have runtime=none: do NOT invent a CMake library per
    # skill or pull Box3D/PHYSIS/TerraWeave into unrelated games.
    world_process_skills=[
        ('aiverse-world-processes','Route ten genre-neutral ECS world mechanics to existing owners','engine/world/WorldProcesses.h',[]),
        ('aiverse-echo','ECHO hearing zones, portals and gameplay acoustic perception','libraries/include/aiverselib/world/EchoEcs.h',['aiverse-world-processes']),
        ('aiverse-fracture','FRACTURE support bonds, collapse events and PHYSIS bridge','engine/world/FractureEcs.h',['aiverse-world-processes']),
        ('aiverse-aether','AETHER gas diffusion, smoke, ventilation and PHYSIS fire coupling','libraries/include/aiverselib/world/AetherEcs.h',['aiverse-world-processes']),
        ('aiverse-morph','MORPH deformable nodes, springs and Box3D/Renderer3D adapters','engine/world/MorphEcs.h',['aiverse-world-processes']),
        ('aiverse-crowd','CROWD slot assignment, local avoidance and native NavMesh routes','libraries/include/aiverselib/world/CrowdEcs.h',['aiverse-world-processes']),
        ('aiverse-imprint','IMPRINT persistent trails, scent and movement-driven trace cells','libraries/include/aiverselib/world/ImprintEcs.h',['aiverse-world-processes']),
        ('aiverse-circuit','CIRCUIT powered logic gates, switches and real game devices','libraries/include/aiverselib/world/CircuitEcs.h',['aiverse-world-processes']),
        ('aiverse-granular','GRANULAR loose solids, Studio grid authoring and TerraWeave transfer','libraries/include/aiverselib/world/GranularEcs.h',['aiverse-world-processes']),
        ('aiverse-evolve','EVOLVE long-term regions, PHYSIS climate and TerraWeave ecology','libraries/include/aiverselib/world/EvolveEcs.h',['aiverse-world-processes']),
        ('aiverse-society','SOCIETY trusted NPC knowledge, rumors, quest triggers and FORENSICS custody and witness claims','libraries/include/aiverselib/world/SocietyEcs.h',['aiverse-world-processes']),
    ]
    for name,summary,source,deps in world_process_skills:
        entries.append(dict(id=name,package=None,path=skill_path(name),domain='gameplay',
            summary=summary,side='tools',runtime='none',target=None,
            dependencies=deps,backendDependencies=[],
            source=source))
    for name,summary,source in WORKFLOWS:
        entries.append(dict(id=name,package=None,path=skill_path(name),domain='workflow',summary=summary,
            side='tools',runtime='none',target=None,dependencies=[],backendDependencies=[],source=source))
    # Search words of the policy packages live next to their registration script (tools/skills/policy_packages.py).
    policy_aliases=json.loads((ROOT/'tools/skills/policy_aliases.json').read_text(encoding='utf-8')) if (ROOT/'tools/skills/policy_aliases.json').is_file() else {}
    shared_keywords={name:keywords for name,_,_,_,_,keywords in SHARED_RECIPES}
    for entry in entries:
        keywords=shared_keywords.get(entry['id'], []) + (ALIASES.get(entry['id'],'')+' '+WORKFLOW_ALIASES.get(entry['id'],'')+' '+policy_aliases.get(entry['id'],'')).split()
        entry['keywords']=[k for k in keywords if k.lower() not in STOP_WORDS]
        entry['contentPackages']=skill_packages(entry['path'])
    return dict(schema=1,skills=sorted(entries,key=lambda e:e['id']))

# Function words carry no capability: as aliases they gave 4-point hits to unrelated skills ("по", "of",
# "не", "можно", "add"), and in a query they matched those aliases (issue #443). Dropped on both sides.
STOP_WORDS=frozenset("""
по не можно ли и в во на с со к ко у о об от до за из для при что как это чтобы же бы или а но так где когда
есть быть сделать сделай добавить добавь хочу нужно надо мне мой моя мои
of the a an and or to in on for with by from at is are be can could what how my me i it its this that
add make want need
""".split())

def validate(data):
    entries=data['skills']; by_id={e['id']:e for e in entries}
    if len(by_id)!=len(entries):raise ValueError('duplicate skill id')
    actual={p.relative_to(ROOT).as_posix() for p in (ROOT/'skills').glob('*/*/SKILL.md')}
    registered={e['path'] for e in entries}
    if actual!=registered:raise ValueError('unregistered or missing skills: '+str(sorted(actual^registered)))
    targets=set()
    for e in entries:
        path=ROOT/e['path']
        if path.resolve().parent.parent.parent!=(ROOT/'skills').resolve() or path.parent.parent.name not in CATEGORIES:raise ValueError('skill path escapes catalog or unknown category: '+e['path'])
        if f"\nname: {e['id']}\n" not in path.read_text(encoding='utf-8'):raise ValueError('frontmatter id: '+e['id'])
        if not (ROOT/e['source']).is_file():raise ValueError('missing source: '+e['source'])
        if e['runtime'] in ('static','header'):
            if not e['target'] or e['target'] in targets:raise ValueError('missing or shared library target: '+e['id'])
            targets.add(e['target'])
            if e['target'] not in path.read_text(encoding='utf-8'):raise ValueError('skill missing library contract: '+e['id'])
            if any(d in ('aiverse::meta','AIVERSE::libraries','AIVERSE::mechanics','AIVERSE::genre') for d in e['backendDependencies']):raise ValueError('aggregate dependency: '+e['id'])
        elif e['target'] is not None:raise ValueError('non-code skill has C++ target')
        for dep in e['dependencies']:
            if dep not in by_id:raise ValueError('unknown dependency: '+dep)
        if e['side']=='client' and any(by_id[d]['side'] in ('server','database') for d in e['dependencies']):raise ValueError('client depends on server')
    closure(by_id,list(by_id))
    return by_id

def closure(entries,roots):
    done=set(); active=set(); order=[]
    def visit(key):
        if key not in entries:raise ValueError('unknown skill: '+key)
        if key in active:raise ValueError('dependency cycle: '+key)
        if key in done:return
        active.add(key)
        for dep in sorted(entries[key]['dependencies']):visit(dep)
        active.remove(key);done.add(key);order.append(key)
    for root in sorted(set(roots)):visit(root)
    return order

INTENTS = ROOT/'tools/skills/intents.json'

def load_intents():
    return json.loads(INTENTS.read_text(encoding='utf-8'))['intents'] if INTENTS.is_file() else []

def validate_intents(intents,by_id):
    seen=set()
    for i in intents:
        if i['id'] in seen:raise ValueError('duplicate intent: '+i['id'])
        seen.add(i['id'])
        for key in i['skills']:
            if key not in by_id:raise ValueError(f"intent {i['id']}: unknown skill {key}")
        for path in i.get('docs',[]):
            if not (ROOT/path).is_file():raise ValueError(f"intent {i['id']}: missing doc {path}")
        if not i['phrases']:raise ValueError(f"intent {i['id']}: no phrases")

def match_intents(query,intents=None):
    """Intents whose phrase stems all start some word of the query (stems under 3 letters match whole words); an
    intent is skipped when one of its optional "exclude" phrases matches the same way."""
    words=re.findall(r'\w+',query.lower().replace('ё','е'))
    hits=[]
    def has(phrase):
        stems=phrase.lower().replace('ё','е').split()
        return stems and all(any(w==t or (len(t)>=3 and w.startswith(t)) for w in words) for t in stems)
    for i in (load_intents() if intents is None else intents):
        # "exclude": wordings that name something outside the engine (a stock exchange, a Discord bot), #443
        if any(has(x) for x in i.get('exclude',[])):continue
        for phrase in i['phrases']:
            stems=phrase.lower().replace('ё','е').split()
            if stems and all(any(w==t or (len(t)>=3 and w.startswith(t)) for w in words) for t in stems):
                hits.append(i);break
    return hits

def search(entries,query,domain='all',details=False):
    words=[w for w in re.findall(r'[\w-]+',query.lower()) if w not in STOP_WORDS]
    intents=match_intents(query)
    results=[]
    for e in entries.values():
        if domain!='all' and e['domain']!=domain:continue
        aliases=e['keywords']; tokens=re.findall(r'[\w-]+',(e['id']+' '+e['summary']).lower())
        # Words inside the id count too ("behavior tree" finds aiverse-behavior, #443).
        parts=[x for x in e['id'].split('-') if x not in ('aiverse','meta') and len(x)>=3]
        def weight(w):
            if any(w==a or (len(a)>=4 and w.startswith(a)) for a in aliases):return 4
            if any(w==x or (len(x)>=4 and w.startswith(x)) or (len(w)>=4 and x.startswith(w)) for x in parts):return 4
            return 1 if w in tokens else 0
        weights=[weight(w) for w in words]
        score=sum(weights);covered=sum(1 for x in weights if x)
        if query in (e['id'],e['package']):score+=20
        for intent in intents:   # a known wording of a feature names its owners first (#443, #482)
            if e['id'] in intent['skills']:score+=30-5*intent['skills'].index(e['id'])   # the listed order is the owner order
        if score:results.append((score,covered,e))
    # Ties: more query words matched first, then the id (#443: the id order alone cut reference skills).
    ranked=sorted(results,key=lambda row:(-row[0],-row[1],row[2]['id']))
    if details:return ranked,len(words),{s for i in intents for s in i['skills']}
    return [(score,e) for score,covered,e in ranked]

def plan(entries,roots,side):
    original=sorted(set(roots)); selected=list(original)
    if side=='client':
        # Policies are server capabilities; a client calls their protocol instead of linking them.
        selected=[key for key in selected if entries[key]['side'] not in ('server','database')]
        if any(entries[key]['domain']=='meta' for key in original):selected.append('meta-client')
    elif side=='server':
        selected=[key for key in selected if entries[key]['side']!='client']
    elif side=='both' and any(entries[key]['domain']=='meta' and entries[key]['side'] in ('client','server') for key in selected):
        selected.append('meta-client')
    if any(entries[key]['domain']=='meta' and entries[key]['side']=='server' for key in selected):selected.append('meta-server')
    order=closure(entries,selected)
    choices=[entries[key] for key in order]
    policies=[e['package'] for e in choices if e['domain']=='meta' and e['runtime']=='static' and e['package'] not in ('server','client')]
    gameplay=[e['package'] for e in choices if e['domain']=='gameplay' and e['runtime']=='header']
    commands=[]
    if policies:commands.append('aiverse_add_meta_server(game_meta MODULES '+' '.join(policies)+')')
    if 'meta-client' in order:commands.append('target_link_libraries(game_client PRIVATE AIVERSE::meta_client)')
    if gameplay:commands.append('aiverse_native_use_libraries(aiverse_native_GAME '+' '.join(gameplay)+')')
    content=sorted({p for e in choices for p in e.get('contentPackages',[])})
    return dict(requested=original,side=side,read=[e['path'] for e in choices],
        contentPackages=content,
        installPackages=[f'python3 tools/pkg/aiverse_pkg.py add {p} --project <project>' for p in content],
        selection=[{k:e.get(k) for k in ('id','side','runtime','target','dependencies','requiresOwner')} for e in choices],
        cmake=commands,nativeCmake=(["aiverse_native_use_meta(aiverse_native_GAME game_meta)"] if policies else [])+(["aiverse_native_use_meta(aiverse_native_GAME CLIENT)"] if 'meta-client' in order else []),serverModules=policies,clientFeatures=[entries[key]['package'] for key in original if entries[key]['domain']=='meta'] if side in ('client','both') else [])

def short_summary(text,limit=110):
    """First clause of a summary for the compact skill list (#443: a model picks from id + this line)."""
    text=' '.join(text.split())
    cut=len(text)
    for sep in ('; ',': ',' (',' — ','. '):   # not ', ': lists such as "inventory, equipment and crafting" stay whole (#443)
        at=text.find(sep,40)   # a very short first clause ("Deterministic bot policies") says too little
        if 0<=at<cut:cut=at
    text=text[:cut]
    return text if len(text)<=limit else text[:limit-1].rstrip()+'…'
def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('command',choices=['generate','check','list','search','intent','plan'])
    parser.add_argument('query',nargs='?',default='')
    parser.add_argument('--skills',help='comma-separated exact skill IDs')
    parser.add_argument('--domain',choices=['all','meta','gameplay','workflow'],default='all')
    parser.add_argument('--side',choices=['both','client','server'],default='both')
    parser.add_argument('--json',action='store_true',help='machine envelope {"result"} / {"error"} for the editor and MCP')
    parser.add_argument('--short',action='store_true',help='list: one "id: first clause of the summary" line per skill')
    args=parser.parse_args()
    try:
        expected=generate()
        if args.command=='generate':
            validate(expected);CATALOG.write_text(json.dumps(expected,ensure_ascii=False,indent=2)+'\n',encoding='utf-8');print('Generated skill catalog');return
        data=json.loads(CATALOG.read_text(encoding='utf-8'));entries=validate(data)
        if args.command=='check':
            if data!=expected:
                actual_by_id={e['id']:e for e in data['skills']}
                expected_by_id={e['id']:e for e in expected['skills']}
                changed=sorted(k for k in actual_by_id.keys() & expected_by_id.keys()
                               if actual_by_id[k]!=expected_by_id[k])
                missing=sorted(expected_by_id.keys()-actual_by_id.keys())
                extra=sorted(actual_by_id.keys()-expected_by_id.keys())
                if changed or missing or extra:
                    details=f'changed={changed[:10]}, missing={missing[:10]}, extra={extra[:10]}'
                elif [e['id'] for e in data['skills']] != [e['id'] for e in expected['skills']]:
                    details='skill entries are out of canonical ID order'
                else:
                    details='top-level catalog metadata differs'
                raise ValueError(f'stale skill catalog ({details}); run generate')
            validate_intents(load_intents(),entries)
            print(f'Validated {len(entries)} skills, {len(load_intents())} intents and isolated library mappings');return
        if args.command=='list':
            listed=[e for e in entries.values() if args.domain=='all' or e['domain']==args.domain]
            if args.short:result=[e['id']+': '+short_summary(e['summary']) for e in listed]
            else:result=[{k:e[k] for k in ('id','summary','side','runtime','target')} for e in listed]
        elif args.command=='intent':
            result=[dict(intent=i['id'],**{k:i.get(k) for k in ('owner','use','webgl2','fallback','docs')},
                         skills=[{'id':key,'path':entries[key]['path']} for key in i['skills']]) for i in match_intents(args.query)]
        elif args.command=='search':result=[dict(score=score,**{k:e.get(k) for k in ('id','summary','side','path','target','contentPackages')}) for score,e in search(entries,args.query,args.domain)][:12]
        else:
            if args.skills:roots=[x.strip() for x in args.skills.split(',') if x.strip()]
            else:
                hits,count,named=search(entries,args.query,args.domain,details=True)
                # Explicit aliases select the mentioned capabilities; weak full-text hits are suggestions only. Only the
                # strong head of the ranking: at most 3, each at least half the best score, and either named by a known
                # wording (intent) or matching at least half of the request's words (#443: one stray alias such as
                # "network" must not turn a request for a missing feature into a plan).
                best=hits[0][0] if hits else 0
                roots=[e['id'] for score,covered,e in hits[:3] if score>=4 and score*2>=best and (e['id'] in named or covered*2>=count)]
                if not roots:raise ValueError('no unambiguous match; use search then --skills with exact IDs')
            for key in roots:
                if key not in entries:raise ValueError('unknown skill: '+key)
            result=plan(entries,roots,args.side)
        print(json.dumps({'result':result} if args.json else result,ensure_ascii=False,indent=None if args.json else 2))
    except (ValueError,OSError,KeyError) as error:
        if args.json:print(json.dumps({'error':str(error)},ensure_ascii=False));return
        parser.error(str(error))
if __name__=='__main__':main()
