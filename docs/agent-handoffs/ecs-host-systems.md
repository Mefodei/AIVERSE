# ECS host systems, release 5.0

Branch `codex/50-ecs-host-systems` starts at `c177411a5c`. Scope is the remaining declarations in engine/sim and simulation interfaces in engine/game and engine/sim. No changes to the archive, replay protocol or ABI v2 are planned.

1. Declare the local and derived transform access for hierarchy updates. Check dirty, clean and restored branches with access audit and discovery.
2. Remove game and scripting dispatch interfaces. Verify the concrete systems and script consumers.
3. Check simulation and host registration, typed state ownership and published native ABI against existing consumers. A virtual ABI contract can only change in a coordinated SDK release.
4. Lower only verified debt and record focused checks and outstanding work. The merged gate belongs to the integrator.

This work concerns registration, control flow and audit metadata. It adds no compute kernel or new UI.

## Hierarchy · 13b530a0e9

The system in `engine/sim/SceneHierarchySystem.h` reads LocalTransform and parent WorldTransform and writes WorldTransform. World::add marks structure. The restore hook rebuilds the parent graph outside the tick. The extended `tests/ecs_scene_hierarchy_simulation_test.cpp` compares the declaration with discovery on a dirty subtree, audits the restored clean tick and checks the presentation matrix. Both this test and `tests/ecs_system_access_test.cpp` passed on macOS, deterministic mode, sequential standalone clang++ C++20 with Simulation, Fixed, FixedMath, Json and JsonCompose sources. ECS ratchet 288 → 287, only this file lowered. Built a pre-change Pulse library with ABI 2 and recorded layout sizes for the next check. No full build or CI.

## Native code access · 1c30179df6

A code offer previously compared hooks, field declarations and live config only. Registration retains its original SystemAccess across live changes, rewinds and replay. Native.cpp now compares the effective declaration at offer and fold using SystemAccess::sameDependencies. It normalizes the host-owned NativeStore write and ordering and treats read plus write as write. Stage, structural effects and component/resource permissions must agree. No broad fallback construction for explicit declarations. ABI and save schemas unchanged.

Sequential macOS checks on this change (scratch 5084 KiB):

* Ran ecs_system_access_test including reordered sets, escalation, stage, structure and effect changes, plus ecs_scene_hierarchy_simulation_test. Both passed.
* Built tests/livepatch/generated/v2/PulseModule.cpp with AIVERSE_NATIVE_HOT before host edits. A small standalone probe linked current NativeHotReload, Native, GameData, GameCoreAccess, Sha256, static Pulse and core sources. loadNativeCode rejected a different id, accepted the old library, invoked creation, queried live config and passed the compatibility check against static Pulse. Additional declarations with different writes failed the same check. The compiler's GameCore, ScriptEngine and Simulation field offsets matched the pre-change dump. ABI 2 and sizes NativeModule 168 and NativeState 48 on this toolchain.
* Syntax only for native_system, native_hot (requires its two CMake path defines), NativeLua, Income, Bunker Wars AI and Idle. No full GameCore swap or mixed test runtime claimed. ECS ratchet unchanged at 287.

Open ABI issue: removing the public GameHost and ScriptHooks bases changes the vtables reached from ABI 2. A bulk rewrite was rejected by approval review and was not applied. Size equality alone would not ensure compatibility. No checker or baseline relaxation. Next check independently migratable internal registrations.

## Prompt command · ca77cd283a42c86e034aa2d6dddad5055c3ad647

GameCore.cpp now consumes the ordered decision from Prompts.h/.cpp directly inside commands. SidePrompt owns the open options, PromptStore contains the original per-tick picks. consumePrompt closes the old selection before returning the owned Lua argument so a synchronous handler can open the next one. A missing VM still consumes no selection. The old promptCommand entry point forwards to the same decision for ABI v2 clients. GameCoreAccess.cpp includes the command's reads and writes. No change to scheduling, save bytes, validation limits or script names. Control flow and access metadata only, no new compute kernel.

CMake adds prompt_ecs. The isolated test in tests/game/prompt_ecs.cpp uses the real Simulation, prompt helpers, hashing and archive. It checks seat isolation, two commands in one tick, invalid picks, both script payloads, synchronous reopening, exact access discovery, deep and COW rewind, and binary restore. It emulates the handler without running a VM. The complete script scenario remains in tests/tests_career.inc.

Evidence in docs/evidence/ecs-host-systems-50-mac.json and its log. Six sequential deterministic C++20 Mac executables passed with the ECS ratchet. The evidence command uses the private scratch variable B and existing objects from engine/core/{Fixed,FixedMath}, engine/data/{Json,JsonCompose} and engine/sim/Simulation, all compiled with clang++ -std=c++20 -O0 -g0. GameCore.cpp and GameCoreAccess.cpp syntax passed. The old Pulse loader probe passed again. Scratch measured 7560 KiB after external checks. No full build, publication, CI or device run.

## Граница ABI и потребители · ca77cd283a, handoff 07896948da

Срез локальной ветки от c177411a5c. API 5.0 и ABI 2 различаются по назначению (docs/api-versioning.md). Символ aiverse_native_module_abi_v1 экспортирует таблицу AiverseNativeModuleAbi. Версию проверяет kNativeModuleAbi. NativeHotReload.cpp проверяет размеры NativeModule и NativeState, toolchain, id и фабрику. Совпадение этих полей не проверяет порядок виртуальных методов, RTTI, базовые классы, смещения inline-доступа или семантику World.

### Незакрытый virtual_sim

| Файл | Число | Контракт и потребители |
| --- | ---: | --- |
| engine/game/Native.h | 18 | Фабрика возвращает NativeModule*, библиотека предоставляет destroy. NativeSystem и LuaTwin используют эту базу. Старый модуль получает GameCore&, Simulation& и NativeState&. |
| engine/game/GameHost.h | 25 | Вторая база GameCore. Изменение влияет на преобразования указателей, vtable, RTTI и расположение полей. Системы используют запросы и действия над миром. |
| engine/game/ScriptHooks.h | 4 | База ScriptEngine. GameCore::scripts() выдаёт ScriptEngine*, GameHost::scripts() выдаёт ScriptHooks*. Доступны запрос функции, разрешение и запуск. |
| engine/sim/Simulation.h | 14 | GameModule является первой базой GameCore. Simulation::module() возвращает ссылку. Зависимы также building runtime, destruction preview, Hospital, headless, тестовые модули и потребители приведений в клиенте и редакторе. |
| engine/sim/HostSystems.h | 8 | GameCore::systems() и inline readyToStep открывают интерфейс выбранных систем. Реализации ActorHost и VoxelHost, фабрики и вариант без модулей. |

Итого 69. Обязательность сохранения v2 не означает, что все операции должны навсегда выполняться через эту иерархию. В этом срезе сохранена вся достижимая публичная поверхность. Путь prompts в GameCore больше не выполняет запросы GameHost и ScriptHooks. Старый вызов делегирует тому же consumePrompt. Входы в систему иерархии задекларированы, undeclared_system в engine/sim равен нулю. Границы сканера и лимиты virtual_sim не менялись.

### Проверка внешних репозиториев

Read-only поиск по индексированным веткам по умолчанию chromealex. Запросы NativeModule, NativeState, NativeSystem, NativeAbi, aiverse_native_module_abi_v1, GameCore, GameModule, GameHost, HostSystems, ScriptHooks, Simulation.h, engine/game, engine/sim, aiverse_engine, aiverse_game. Поиск не охватывает неиндексированные файлы, не проверяет все транзитивные зависимости и не доказывает бинарную совместимость. Для синтаксиса использованы исходники с указанного SHA, последовательный clang++ C++20 и заголовки этой ветки.

* AIVERSE-Demo-Bear 6078b3e171. В taiga/native прошли core/TaigaCore.cpp, family/Family.cpp, journeys/TaigaJourneys.cpp, wildlife/Wildlife.cpp, survival/TaigaSurvival.cpp и construction/TaigaConstruction.cpp. Все шесть реализуют setup, tick и viewSnapshot. Family, TaigaJourneys, TaigaSurvival и TaigaConstruction реализуют также command и scriptCommand. Деклараций tickAccess в шести исходниках не найдено. Для перехода нужны отдельные точные декларации с измерениями, перенос состояния, пересборка статической регистрации и всех шести модулей. Прошли также Stage2Check, Stage4Match, Stage4Tests. Оригинальный Stage3Check.cpp не собирается из-за engine/game/MapGrid.h, перемещённого в engine/nav/MapGrid.h (7801d63e4e). Отдельно проверена только подстановка нового include в потоке компилятора, она прошла. Владелец должен поправить include и повторить taiga_stage2_check, taiga_stage3_check и taiga_stage4_match.
* AIVERSE-SDK-Hospital 3baf4284ba, engine.lock.json b926c69d49. native/lift_host_smoke.cpp компилируется. Его Host наследует GameModule, реализует name, setup, applyCommand, hashState, result и serializeState. При изменении Simulation потребуется адаптировать и пересобрать hospital_lift_host_smoke вместе с библиотеками движка. Прямого экспорта NativeModule в SDK не найдено.
* AIVERSE-SDK-Medical b8bd19befa, engine.lock.json 0d048431d6. Rehab.cpp включает ScenarioTimeline.h и транзитивно Simulation.h. Patient.cpp включает TimelinePrefix.h без Simulation. Обе проверки на 5.0 прерваны отсутствием tools/modeling/Modeling.h. Заголовок существует в закреплённой ревизии, после 06ba516f98 владелец библиотеки предоставляет aiverselib/modeling/Modeling.h. При обновлении привязки проверить перенос include и линковки, пересобрать aiverse_medical_core и aiverse_medical_sdk, повторить пакетные тесты. Экспорт aiverseMedicalV1 относится к своему модулю. Его номер не меняется вместе с NativeModule.
* В AIVERSE-Vision-SDK 04bbebe455, AIVERSE-SDK-GENESIS de1ed71df2, AIVERSE-Simulation-SDK 639d1aaf81, AIVERSE-SDK-HumanCreator fb56b0fb81 и AIVERSE-PACKAGES 490e611b6d поиск не показал прямой привязки к этим типам. Также проверены AIVERSE-Demo-fable, AIVERSE-Demo-opus, AIVERSE-Demo-Astra6.3 и AIVERSE-Demo-Astra6.3_2 без прямых совпадений. Сборок этих проектов не было. Никаких изменений во внешних репозиториях.

### Решение для интегратора

Полностью двоично совместимый внешний адаптер для произвольных старых модулей не доказан. Перенос заголовка или таблица указателей вместо виртуальных методов не решает задачу. Старый код имеет прямой доступ к объектам C++, включая inline-доступ к миру. Отдельная копия GameCore или World создала бы второго владельца.

Возможна совместимость только на уровне регистрации для модулей после пересборки. В отдельном SDK при сборке модуль регистрирует схемы компонентов, функции установки и чистые системы с SystemAccess. Единственный World движка выполняет команды, хранит данные, считает хэш и сериализует их. На границу плагина выходят версионированный дескриптор, идентификаторы схем, ограниченные по времени представления данных и буфер команд. Перед изменением ABI нужны решение владельца и тест явного отказа старому двоичному модулю. До него не меняем v2.

Если переход одобрен, вместе меняются NativeAbi.h, NativeHotReload, NativeSystem, LuaTwin, генератор tools/agent_bridge/native_module.py, NativeRegistry и примеры. Пересобрать aiverse_engine, aiverse_game, actor, voxel и клиент без этих модулей, статические native targets, клиент, сервер, headless, редактор и Studio, desktop hot libraries и Web side modules совместимым инструментарием. Проверить отказ несовместимым библиотекам, смену кода и Lua, восстановление из снапшота и сохранения с прежним хэшем, replay и порядок команд на двух сторонах. Отдельно проверить загрузку внешних проектов. Сама по себе смена C++ API не требует изменения формата сохранений или Lua API.

### Контроль

На 07896948da проверка audit_compliance --base c177411a5c --allow-partial прошла для двух манифестов. Строгая проверка дала 48 ошибок. 40 ссылок на прежние результаты относятся к другим деревьям, оставшиеся сообщения относятся к платформам, публикации и готовности зависимостей. Новый отчёт ecs-host-systems-50-mac прошёл проверку актуальности. Реестр жанров и слои прошли. В float прошли иерархия, аудит доступа и prompt_ecs, включая локальное восстановление. Запуск детерминированного теста RollbackSession в float завершился LockstepModeError. Отдельный отрицательный тест подтвердил ожидаемый отказ до изменения тика и флага COW. В детерминированном режиме тест с поздними подтверждениями прошёл. Измеренный объём собственного каталога 13 824 КиБ. Полноценный LivePatch в GameCore, прогоны внешних приложений и общий Mac quick остаются за интегратором.

## 5.0 host migration approved

The owner approved an incompatible native ABI change, explicit rejection
of old binaries and SDK rebuilds. Move GameModule, GameHost, ScriptHooks,
HostSystems and NativeModule to typed installation and ECS data. Preserve
one World and all replay, command, readiness and save semantics. Validate
wrong-host queries, a real old module, static registration, hot reload and
the SDK consumers. No change to public API version 5.0 or save versions.

### Registration stage

fe43dbdd5e5064ca7ca53350b7bc071d97337751 adds engine/sim/SystemRegistration.h,
uses it in Simulation and HostSystems and replaces casts in the game,
presentation, live patch, city, world library and project adapters.
The PHYSIS editor service explicitly opts in through SimulationService.
The new owner is move-only, retains the concrete installer's address and
rejects null hosts. A detached Clang C++20 probe verified owner destruction,
moves, checked references, optional lookup and rejection of null pointers.
Mac CMake flags with -fsyntax-only passed for Simulation.cpp, GameCore.cpp,
tests/build/optional_host_factory.cpp, tests/ecs_cow_rollback_session_test.cpp,
tests/physis_live_edit_test.cpp, Campaign, PlaytestHost, ComputerPlayerHost,
HostSystems, GenWorld and Strategic. tools/ecs/check_ecs.py --lower recorded
18 remaining hits in Native.h. Linked tests require a full rebuild.

PR 646 code cfc9f0b0cf, test and handoff 14c33b07d7. See
docs/agent-handoffs/vulkan-cached-readback-646.md for the reproduced map
failure and successful fallback. The original measurements on NVIDIA came
from the contributor. Only software Vulkan was verified here.

### ABI 3 and hard gate

f68eb948916d7835f741fd38dcdff75376f8d759 moved headless, desktop,
Studio, viewer and demo consumers to typed registrations. Initial client
syntax checks used the wrong target without RmlUi. All five client files
passed using the hosted client flags. WorldInspect, CampaignOps, ScenarioOps
and Workspace passed. The waypoint example caught two owner comparisons.
628ab70f30 fixed BehaviorGameAlliance.h and BehaviorGameOrders.h.
WaypointModule, GatherModule and DirectorModule passed syntax again.

c6eeb26ca2 integrated the ABI 3 static descriptors. See native-abi3-50.md
for actual library rejection results. The owner approved deletion of
the remaining debt allowance. e3dc9d715b42b5be092cb9470f0f06cf715f6658
removed tools/ecs/ecs_debt.json, updated tools/ecs/check_ecs.py,
CMakeLists.txt, the architecture contract and three feature records.
tests/ecs/strict_gate.py covers each finding category, report mode and
retired baseline switches. docs/evidence/ecs-strict-abi3-50.json records
zero scanner findings, all five expected failures, zero tier inversions
and structural checks on c159678825. This is source-level validation.
Remaining work includes linked ABI 3 tests, replay, SDK and platform runs.

### Typed test hosts and SDK compatibility

At e977586d014576c6462b75bb28c8701da5b9b120 the remaining consumers in tests,
examples/world and demos/anatomy-fps-spas use typed registration and lookup.
29 of 30 translation units passed with the previous Mac flags. The LivePatch
fixture needed the new old-ABI definitions missing in that cache. Its separate
syntax check passed with all three library path macros supplied. Five additional
native translation units passed syntax checks. The browser ORCA fixture needs
Emscripten headers absent from the native compiler. Next run the web compiler
and the reconfigured Mac suite with real fixture libraries.

Hospital SDK d160517 on codex/studio-5-compat-1217 keeps the synthetic lift
host compatible with both registrations. Compiled its 11 translation units
and 38 Medical units for arm64 against both 78c8b66094 and c159678825
(98 separate objects). Recompiled the applied Hospital lift source against
both. Linking and runtime on the new ABI remain separate checks.

### Generator and migration guides

7fbb4ca17d41ada141d0d471ab1e84eafeb58067 updates tools/genres/create_samples.py,
docs/migration-5.0.md and its Russian counterpart, the breaking changes list,
API versioning, native modules, ECS Inspector and LivePatch guidance.
Generating into an empty scratch tree matched all eight checked-in GameRules.cpp
files after newline normalization. The outstanding e977586d01 browser ORCA
translation unit compiled with Emscripten 6.0.13 Release SIMD/LTO and WebGPU
(565496 bytes of LLVM bitcode). No browser runtime result from that compile.
Next verify the linked native targets in the release build.

### Strict check follow-up

4e308b623f2fbed2406f933112f1aedcbcf2e0be updates apps/client/GameClientLivePatch.cpp, docs/agents/ecs.md and the ECS and ABI feature manifests. The hosted client compiled in syntax-only mode with unused lambda captures promoted to errors. Both manifests passed structural validation. tests/ecs/strict_gate.py rejected all five negative cases and tools/ecs/check_ecs.py found zero violations. ABI 3 timing, other platforms and current-tree evidence remain pending.

### Mandatory source build gate

9ced891d50759fe9490c59546ea8ee4946ad3b8b wires aiverse_ecs_check into
aiverse_engine in CMakeLists.txt. All nine README quick starts now list
Python 3. docs/agents/ecs.md records the build dependency. The ABI manifest
links the Mac and Linux measurements from b819eecb83.

docs/evidence/ecs-build-strict-50.json records a Mac build of aiverse_engine
with tests disabled, a clean full scan and five rejected patterns. A separate
CMake probe using the same dependency rejected a newly added entity map on
the second invocation without reconfiguration. No changes were made to the
engine sources during the negative test. Next run the complete merged build.

### Numeric mode check after removing GameHost

336ef9d4c29947163c197df4bbdee6cb370eeead updates tools/numeric/numeric_mode_debt.json
and docs/features/ecs-only-migration.json. The combined checks on 8b007424b2 failed
because the GameHost Q16 bounty event conversion now lives in GameCore.h.
Compared the complete payUnitBounty function against ea54890a56^ and verified
that the sole numeric record change moves this one use. The numeric scanner
passed with 67 representation uses and 1476 bridge uses. The rerun passed the
26 feature gate tests and external project build, then failed to find tsc in
the isolated web workspace. An initial restaging also lacked the sibling editor
type registry. Repeat in a staged apps tree with the current source dependencies.

### Renderer flag references and current combined checks

1747cd4b4992cbcabe2b017fd183e66955dc35f0 refreshes docs/runtime-flags.md.
The first SIMD run at 336ef9d4c2 stopped after MinGW because the generated
documentation referenced Renderer3DModels.cpp before the split. Regeneration
changed 28 source references and left the flag catalog identical.

docs/evidence/simd-abi3-1747.json repeats the SIMD and mask checks against
the integrated code. docs/evidence/site-and-tooling-abi3-1747.json verifies
the bounty conversion, layers, external project build, native fixtures,
Studio web tests (545 passed), window scroll at three sizes and release
pages across nine languages. One Python Studio case and one site demo
case skipped. The collab web host came from the ongoing 0a52274acc build
with unchanged collab sources. Repeat after final Studio integration.
The 12 affected manifests reference these new reports without changing
review statuses. Other platforms and the aggregate release gate remain open.
