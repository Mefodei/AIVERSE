# ECS only: аудит движка и план миграции E0–E9

Ревизия `main` от 2026-12-14 (после правила «ECS only — no objects, ever», коммит f4b137fc). Код не менялся: это карта долга и план, решение о рефакторинге за вами.

## Коротко

Ядро ECS (`engine/core/ECS.h`) и большая часть новых подсистем уже правильные: компоненты почти везде чистые данные, а мир, вода, погода, разрушение, XR и пакеты `libraries/` (`lib_ecs_*`) написаны как компоненты плюс системы. Основной долг сосредоточен в трёх местах:

1. **Игровое ядро `engine/game` (GameCore, 64 тыс. строк).** Системы здесь методы одного «бога-объекта», 14 подсистем живут как классы за виртуальным интерфейсом `GameHost`, а данные сущностей спрятаны в ресурсах-«Store» в виде векторов, отсортированных по Entity. Игроки вообще не сущности.
2. **Публичный API для новых фич.** `NativeModule` (нативный код игр) — это виртуальные хуки над `GameCore&` с непрозрачным `NativeState` (map строк в числа). Новая фича игры сегодня пишется как объект с колбэками, а не как компоненты и системы.
3. **Представление (вид, звук, VFX, анимация).** Состояние по сущностям хранится в картах менеджеров (`GameView`, `ClientFx`, `GameAudio`), а часть компонентов анимации содержит объекты с логикой (`MontagePlayer`, `PoseInertializer`, `AnimationGraphInstance`, `Animator`).

Плюс сквозной пробел: у систем нет объявленных reads/writes. `Simulation::addSystem(name, fn)` принимает только имя и лямбду (171 вызов по движку), а правило требует явный доступ.

## Как проверял

* Прочитал правило (AGENTS.md и раздел «ECS only — no object model, ever» в `docs/agents/contracts/architecture-common.md`), контракт ECS-механик и `docs/agents/ecs.md`.
* Скриптом прошёл все `engine/*`, `libraries/`, `apps/client`, `apps/editor`, `apps/studio-native`, `games/`, `plugins/` и SDK-репозитории: виртуальные классы, глобальное и статическое изменяемое состояние, синглтоны, использование World, ресурсы (`setResource<>`, 80 типов), регистрация систем.
* Отдельно проверил все `struct *Component`: есть ли в них методы (нашёлся 1 безобидный кодек) и поля-объекты с логикой, `std::function` или владеющие указатели (нашлось 7, ниже).
* Вручную прочитал ключевые места: `GameCore.h`, `GameHost.h`, `GameState.h`, `Native.h`, ресурсы-Store, `GameView.h`, `EcsAnimationSystems.h`, `physics/World.h`, `BuildingCirculationHost.h`, `Editor.h`.

Это статический обзор: тесты не запускались, а оценки по размеру работ приблизительные.

## Шкала серьёзности

| Уровень | Что значит |
|---|---|
| **S1 критично** | Авторитетное состояние симуляции вне компонентов, или публичный путь для новых фич построен на объектах. Мешает правилу напрямую и тиражируется. |
| **S2 высокое** | Логика внутри компонентов; объекты сцены, которые не сущности; данные сущностей в ресурсах и менеджерах. |
| **S3 среднее** | Состояние представления по сущностям в менеджерах; системы без объявленного доступа; объектные «хосты» с колбэками. |
| **S4 низкое** | Именование, допустимые сервисы, мелкие карты идентификаторов. |

## Что уже соответствует правилу

* `engine/core/ECS.h`: sparse-set пулы, поколения Entity, ресурсы, отслеживание изменений.
* Компоненты: из всех `struct *Component` в `engine/` и `libraries/` методы с логикой не найдены. `engine/sim/CommonComponents.h` и `engine/game/Components.h` (Transform, Unit, Combat, Production…) это чистые данные.
* `engine/world` (TerraWeave, регионы, LOD симуляции), `engine/physis`, NEREID (вода, около 40 компонентов `Water*Component`), `engine/destruction`, `engine/xr` (XrGrabbable, XrHeld; драйверы выдают команды), камеры (`Camera*Component`), видео (`VideoSource` + `VideoPlayback`).
* `libraries/include/aiverselib`: пакеты `lib_ecs_*` (оружие, снаряды, урон, hitscan, инвентарь, локомоция), Behavior*Ecs, EchoEcs.
* `engine/mechanics`: 64 файла, в основном чистые политики. Это разрешено (п. 3 контракта ECS-механик).
* Глобального изменяемого состояния в симуляции почти нет: статика и синглтоны только в бэкендах (gfx, platform, grpc, pack), профилировочных счётчиках `GameView.cpp` и реестре `NativeRegistry`.

## Находки по подсистемам

### 1. Ядро симуляции (`engine/sim`)

| # | Серьёзность | Что | Где |
|---|---|---|---|
| 1.1 | S2 | Система — это `{name, std::function}` без reads/writes, ресурсов и стадии. Порядок задаётся порядком вызовов `addSystem`, параллелизм и проверка доступа невозможны. Есть опытный `EcsGuardedWorld`, но в работу он не подключён. | `Simulation.h:306`, 171 вызов `addSystem` |
| 1.2 | S1 | Игроки (`PlayerInfo`: слот, команда, жив ли, кто управляет) хранятся в `Simulation::players_` и копируются в снимок отдельно от World. | `Simulation.h:64`, `SimSnapshot.players` |
| 1.3 | S3 | `GameModule` — виртуальный интерфейс модуля с хуками `environmentDamage`, `environmentWaterDepth` и др. Общие системы (PHYSIS-смерчи) зовут игру через объект, а не через компоненты (Health, WaterDepth) и события. | `Simulation.h:72` |

### 2. Игровое ядро (`engine/game`, 64 тыс. строк) — главный долг

| # | Серьёзность | Что | Где |
|---|---|---|---|
| 2.1 | S1 | **GameCore — бог-объект.** 357 методов, 30 систем `sys*` — это методы класса, которые регистрируются лямбдами с `this` (41 `addSystem` в `GameCore.cpp`). Системы нельзя взять отдельно от GameCore, что прямо противоречит п. 6 контракта. | `GameCore.h:62`, `GameCore.cpp:100+` |
| 2.2 | S1 | **14 подсистем-объектов за `GameHost`** (39 виртуальных методов): Arsenal, Career, Commerce, Driving, Encounters, Environment, FieldOps, GridFields, Progression, Prompts, Raid, Sensors, DirectControl, Traffic. Каждая — класс с конфигом в полях и логикой в методах, а общается с другими через виртуальные запросы к хосту. | `GameHost.h:18-60` |
| 2.3 | S1 | **Данные сущностей в ресурсах-«Store».** Вектора, «отсортированные по entity»: `EncounterStore.bosses/adds/mobs`, `ProgressionStore.units`, `ArsenalStore.crates`, `TrafficStore.cars/people/used`, `FieldOpsStore.selfDestruct/stocks/runs`, `RaidStore.uses`, `EnvState.units`, `GameState.laneRoundRobin` (по индексу entity). Это ровно «manager owns a vector of world objects», только внутри World. | `Encounters.h:114`, `Progression.h:48`, `Arsenal.h:94`, `Traffic.h:315`, `FieldOps.h:62`, `Raid.h:75`, `Environment.h:113`, `GameState.h:156` |
| 2.4 | S1 | **Игроки не сущности.** `GameState.players` (экономия), `vision`, `fogMemory`, `hand`, `possessed`, `playerAbilities`; `CareerStore.players`, `ArsenalStore.hands`, `RaidStore.players`, `CommerceStore.accounts` — всё это массивы по слоту. | `GameState.h:107-146`, `Career.h:49`, `Arsenal.h:93` |
| 2.5 | S2 | Изменяемые поля модуля вне World: `gatherCount_` (mutable, по индексу entity), `slotClaims_`, `deathSpawns_`, `areaDeaths_`, ленивый кэш `flyingLanes` («made on first use»), `Encounters::preferred_`, `Sensors::radars_`. Большинство пересобирается за тик и в снимок не попадает, но правило запрещает такие кэши вне компонентов и ресурсов. | `GameCore.h:574-614`, `Encounters.h:174` |
| 2.6 | S2 | Определение «рода» сущности через `dynamic_cast<GameCore*>` и `dynamic_cast<ActorHost*>`. | `HostSystems.cpp:49`, `Campaign.cpp:54`, `PlaytestHost.cpp:31` |
| 2.7 | S2 | ИИ-игроки (`ComputerPlayer`) — объекты со своим `rng_`, таймерами и волнами. Это контроллер, который выдаёт команды, но его состояние — объект, а не компоненты игрока. Рядом уже есть ECS-путь `Behavior*Ecs`, то есть путей два. | `ComputerPlayer.h:37-96` |
| 2.8 | S3 | Сетка, туман, регионы, полосы (`vision`, `regionOwner`, `lanes`, `roadComp`) лежат в `GameState`. Сеточные поля как ресурс — это нормально, но регионы и полосы — объекты мира и должны быть сущностями (см. 7.1). | `GameState.h:113-164` |

### 3. Публичный API нативного кода и скриптов

| # | Серьёзность | Что | Где |
|---|---|---|---|
| 3.1 | S1 | **`NativeModule`** — около 25 виртуальных хуков (`tick`, `damage`, `unitDied`, `unitSpeed`, `allowSend`, `upgradeOrder`…), все принимают `GameCore&`, а состояние модуля — `NativeState{map<string,int64>, map<string,vector<int64>>}`. Нативная фича игры пишется как объект с колбэками, а не как компоненты и системы. Это главный путь, который тиражирует нарушение. | `Native.h:17-135` |
| 3.2 | S2 | Lua: `ScriptStore` держит сериализованную таблицу `state`, таймеры и «кто внутри зоны» по обработчикам, а данные по сущностям живут в VM и пишутся в World лениво (`prepareSnapshot`). По правилу скрипты читают и пишут компоненты через системы. | `Script.h:56-66`, `Simulation.h:92` |
| 3.3 | E4.4 | Виртуальная иерархия удалена. Настройки контроллера читает система из мира, состояние хранится на месте игрока. | `AIControllers.h`, `ComputerPlayerHost.cpp` |

### 4. Транспорт и игровые хосты (`engine/vehicles`, `engine/buildings`, `engine/toolkit`)

| # | Серьёзность | Что | Где |
|---|---|---|---|
| 4.1 | S3 | `VehicleHost` / `VehicleImpacts` — система машин вызывает виртуальные колбэки хоста (`driverPedals`, `ground`, `sweep`). Ввод и контакты должны приходить компонентами (`VehicleInput`, `VehicleContacts`). | `vehicles/Vehicles.h:124-141` |
| 4.2 | E6.5 | В подключённом мире состояние кабины хранит BuildingLiftCabin. BuildingLiftPassenger связан с сущностью пассажира. Индекс для обхода пассажиров находится в том же мире. | engine/buildings/BuildingCirculationEcsScene.h, tests/building_lift_authored_ecs.cpp |
| 4.3 | E6.1 | В актуальном хосте ресурс `voxelgame::State` владеет `VoxelWorld`, очередью обновлений, игроками и мобами. Команды и такт объявляют запись в этот ресурс. `Client::mirror_` получает реплики для отображения и предсказания. | `games/voxel-sandbox/native/VoxelGame.cpp`, `VoxelSession.cpp`, `games/voxel-sandbox/tests/game_tests.cpp` |
| 4.4 | E6.4.4 | Общие генераторы и библиотеки размещены в toolkit. Состав и пространства имён сохранены. | `engine/toolkit` |

### 5. Физика, ткань, анимация

| # | Серьёзность | Что | Где |
|---|---|---|---|
| 5.1 | E6.3–4 | World и Scene используют компоненты для тел, коллайдеров и соединений. Box3DBackend содержит решатель и часы. RagdollBone связан с тем же телом и переживает восстановление решателя. | engine/physics/Scene.cpp, tests/animation/ragdoll.cpp |
| 5.2 | S2 | **Компоненты с объектами внутри:** `AnimationPlayerComponent` (`shared_ptr<AnimationGraphInstance>`), `AnimationMontageSlotsComponent` (`vector<MontagePlayer>`), `AnimationRecoveryComponent` (`PoseInertializer`), `AnimationCrowdComponent` (`render::Animator`). Это объекты со своим состоянием и методами `play/update`. Ссылки на неизменяемые ассеты (`shared_ptr<const AnimationGraph>`, `FacialControlRig`) допустимы. | `animation/EcsAnimationSystems.h:27-90`, `aiverselib/animation/AnimationCrowdSystems.h:12` |
| 5.3 | E6.6 | ClothState в мире отображения и ClothSystem используют общий шаг XPBD. Отдельный пакетный интерфейс сохранён для GPU и LOD. | engine/cloth/Cloth.h, tests/cloth/tests.cpp |
| 5.4 | E7 | Портрет Spine — компонент `SpinePlayback` в мире представления `ClientSpine`. Классы `SpinePlayer` и `SpineFrame` удалены; шаг, анимации, скин и рамка — свободные функции над данными компонента (`stepSkeleton`, `playAnimation`, `setPoseSkin`, `poseBounds`, `drawSkeleton`). | `engine/spine/SpineSkeleton.h`, `engine/spine/SpineRender.h`, `apps/client/ClientSpine.cpp` |

### 6. Представление: вид, свет, VFX, звук (`engine/view`, `engine/fx`, `engine/audio`, `apps/client`)

Представление по правилу может держать GPU-данные вне авторитетной симуляции, но «всё равно привязано к сущностям через компоненты».

| # | Серьёзность | Что | Где |
|---|---|---|---|
| 6.1 | S2 | `GameView` держит 11 карт по entity: `entityLooks_`, `entityMaterials_`, `entityScreens_`, `anims_`, `facingTracks`, `vehicleBodyTracks`, `reloadPlayback_`, `streamingChoices_`, `planetLast_`… Всего 46 таких карт в `engine/view`, `engine/fx`, `engine/audio`, `apps/client`. Это «менеджер с объектами по сущностям». | `view/game/GameView.h:189-1412` |
| 6.2 | S2 | Свет не компонент: `GameLights` строит списки ламп из правил типа («view.light») и `map.lights` (`mapLights_`), а частицы добавляют свет через `ClientFx::addLights`. Нужен компонент `Light` (point/spot) на сущности. | `view/game/GameLights.h:71-148` |
| 6.3 | S3 | В ClientFx удалён второй кэш правил по составному числу. Правила разрешает SpectraFxEntityTable. Эмиттеры скрипта и состояние эффектов живут в ECS представления. Маршруты проектов и SpectraSourceComponent остаются разными входами, их унификация здесь не проверялась. | `apps/client/ClientFx.h`, `engine/fx/SpectraFxEntityEffects.h`, `aiverselib/mechanics/EcsVfxPresentation.h` |
| 6.4 | S3 | Звук: компонента источника звука нет (кроме `AcousticEmitter` в ECHO). `GameAudio` проигрывает по событиям и держит `constructionVoices_` по entity. | `audio/GameAudio.h:39-89` |
| 6.5 | S4 | Рендер-бэкенд (GeometryScene, RtScene, PersistentGpuScene, реестры света и теней) — это сервисы, их правило разрешает. Важно лишь, чтобы источником были компоненты, а не прямые вызовы игры (см. 6.2). | `engine/render` |

### 7. Объекты сцены, которые не сущности

| # | Серьёзность | Что | Где |
|---|---|---|---|
| 7.1 | S2 | Зоны (areas), регионы, волны, триггеры, дороги, тела планет, лампы карты, блоки JSON карты — в редакторе это отдельные виды выбора, а в рантайме вектора в `GameState` / `Rules`. Правило «каждый объект сцены — Entity» здесь не выполнено. | `apps/editor/Editor.h:83-93`, `GameState.h` |
| 7.2 | S3 | Документ редактора — JSON карты, сущностями он становится только после `setup`. Рантайм-объекты (`Live`, `ActorRuntimeObject`) — отдельные виды. Цель: авторинг = сериализованные сущности и компоненты. | `apps/editor/Editor.h`, `EditorWorld.cpp` |
| 7.3 | S4 | `net::city::Mirror` хранит карты «сущность сервера → локальная» (`map_`, `shots_`). Лучше компонент `NetId`. | `net/city/CityMirror.h:39` |

### 8. Studio и редактор (`apps/editor`, `apps/studio-native`)

Код окон, виджетов и инструментов по правилу разрешён как обычный C++. Нарушения тут только в том, что редактор отражает модель движка (7.1, 7.2) и держит свои превью-миры (`PhysisNaturePreview`, `StudioCamerasWindow`). Отдельной объектной модели сцены, вроде `EditorObject`, нет. Синглтонов 4 (контекстные меню, Lua-расширения, окно), и все они относятся к UI.

### 9. SDK-репозитории

| # | Серьёзность | Что | Где |
|---|---|---|---|
| 9.1 | S3 | `aiverse-sdk-hospital` (7 тыс. строк): предметная модель — структуры `Site`, `Building`, `Floor`, `Road` и JSON-документы `work` / `devices` со своими часами. ECS не использует. | `src/Site.h`, `src/Work.h`, `src/Devices.h` |
| 9.2 | S3 | `aiverse-simulation-sdk` (1,1 тыс. строк): header-only библиотека сценариев, ECS не использует. | `include/aiverse/simulation/*.hpp` |
| 9.3 | — | `aiverse-sdk-humancreator`: C++ кода нет. | — |

## Сводка

| Подсистема | S1 | S2 | S3 | S4 |
|---|---|---|---|---|
| sim | 1 | 1 | 1 | — |
| game (GameCore) | 4 | 3 | 1 | — |
| Native/Lua API | 1 | 1 | 1 | — |
| vehicles / buildings / voxel | — | 1 | 2 | 1 |
| физика / ткань / анимация | — | 2 | 2 | — |
| представление | — | 2 | 2 | 1 |
| объекты сцены / редактор | — | 1 | 1 | 1 |
| SDK | — | — | 2 | — |
| **Всего** | **6** | **11** | **12** | **3** |

## План миграции по этапам

Каждый этап — отдельная ветка со squash в `main`, по процедуре фичи (манифест, handoff, тесты). По правилу «Everything runs on ECS» старые пути удаляются без режимов совместимости, поэтому старые сохранения и реплеи могут сломаться. На каждом этапе это фиксируется в handoff, а базовые checksum обновляются намеренно.

| Этап | Что делаем | Закрывает | Риск / объём |
|---|---|---|---|
| **E0. Инструменты** | (a) `SystemDesc` в `Simulation`: reads, writes, ресурсы, стадия; debug-проверка через `EcsGuardedWorld`. (b) `tools/agents/check_ecs.py` с храповиком долга (как `engine_tiers.json`): поля-объекты в компонентах, ресурсы с векторами по entity, `addSystem` без описания, новые виртуальные классы в sim-папках. Долг может только убывать. | 1.1, контроль остального | Низкий, M |
| **E1. Игрок — сущность** | `PlayerInfo`, `PlayerEconomy`, туман, память тумана, способности, рука, possessed, Career/Arsenal/Raid/Commerce по слоту → компоненты на сущности игрока. | 1.2, 2.4 | Средний (сохранения), L |
| **E2. Store → компоненты** | Encounters (boss/add/mob/cast), Progression, Arsenal crates, FieldOps, Raid uses, Traffic cars/people/used, Environment units, laneRoundRobin, NatureFall bindings — каждое в компонент на своей сущности. Store остаются только для глобальных счётчиков. | 2.3 | Средний, L, можно по одной подсистеме |
| **E3. Разобрать GameCore** | `sys*` → свободные системы над компонентами с `SystemDesc`; правила → неизменяемый ресурс `Rules`; интерфейс `GameHost` → ресурсы и функции-запросы; 14 классов подсистем → наборы систем с ресурсом конфигурации; убрать `dynamic_cast<GameCore*>`, кэши 2.5 → компоненты или ресурсы с хуком пересборки. | 2.1, 2.2, 2.5, 2.6, 1.3 | Высокий, XL, по подсистеме за раз |
| **E4. Нативный и Lua API** | Нативная игра регистрирует свои компоненты и системы (как `lib_ecs_*`); хуки `damage`, `unitDied` и др. → события и буферы команд, читаемые системами; `NativeState` → типизированные компоненты. Lua пишет компоненты через системы, состояние по сущностям — в компонентах (основа: `ScriptData`). Перевести `games/bunker-wars`. | 3.1, 3.2, 3.3 | Высокий (API игр), L |
| **E5. Объекты сцены — сущности** | Зоны, регионы, волны, триггеры, дороги, тела планет, лампы карты → сущности с компонентами; виды выбора в редакторе сводятся к Entity; документ карты = сериализованные сущности. | 7.1, 7.2, 2.8, 6.2 | Высокий (формат карт, Studio), L |
| **E6. Физика, здания, воксели, ткань** | `RigidBody`, `Collider`, `Joint` и Box3D как ресурс-бэкенд; рэгдолл на тех же компонентах; кабины лифтов и пассажиры → компоненты; владение `VoxelWorld` проверяется в E6.1 (4.3); `Cloth` → компонент и система. Генераторы и библиотеки размещены в `engine/toolkit`. | 5.1, 5.3, 4.2, 4.3, 4.4 | Средний, L |
| **E7. Анимация и представление** | `MontagePlayer`, `PoseInertializer`, `AnimationGraphInstance`, `Animator` → состояние данными в компонентах плюс чистые функции шага. Карты `GameView` → компоненты представления (не хэшируются). Свет — компонент `Light`. Один путь VFX через `SpectraSourceComponent`; `AudioEmitter`; Spine-компонент. `VehicleHost` → компоненты ввода и контактов. | 5.2, 5.4, 6.1-6.4, 4.1 | Средний, XL |
| **E8. ИИ-игроки** | Состояние `ComputerPlayer` → компоненты контроллера на сущности игрока, общий путь с `Behavior*Ecs`. | 2.7 | Средний, M |
| **E9. SDK** | Перевести модели Hospital и Simulation SDK на сущности и компоненты движка — если решите, что правило к ним относится. | 9.1, 9.2 | M |

Предлагаемый порядок: E0 → E1 → E2 → E3 (по подсистемам) → E4 → E5, а E6–E8 параллельно с E3, потому что они в других областях. E0 стоит сделать первым в любом случае: без него новый долг будет появляться быстрее, чем уходить старый.

## Решения и состояние

Пользователь 2026-12-14 выбрал весь план E0–E9, включая SDK; поломка старых сохранений и реплеев принята
(записывается в handoff каждого этапа, базовые checksum обновляются намеренно). Для E7.1 выбраны отдельные пулы представления с исходными идентификаторами сущностей. Они не входят в сохраняемый мир.

| Этап | Состояние |
|---|---|
| E0 | `engine/sim/SystemAccess.h`, `Simulation::addSystem(SystemAccess, fn)`, аудит доступа, профайлер Studio, CTest `ecs_only_engine` и `ecs_system_access`; первые объявленные системы — `engine/mechanics/EcsTimedMechanics.h`. |
| E1.1 | Места игроков `Simulation` — сущности: компонент `PlayerInfo`, ресурс `PlayerRoster` (слот → сущность), `Simulation::players()` — представление над World, `playerEntity(slot)`. Формат сохранения не изменился; снимки и checksum несут места вместе с World. CTest `ecs_player_entities_test`. |
| E1.2 | `GameState::players` убран: `PlayerEconomy` — компонент на сущностях сторон (места 1..N; нейтральная сторона, слот 0, — ресурс мира `NeutralSide`), ресурс `SideRoster`, доступ `game::sideEconomy(w, slot)`, `sideEconomySlots(w)`, `sideEconomies(w)`. Поток сохранения и checksum прежние. |
| E1.3 | Девять векторов по игрокам из `GameState` (туман, видимые клетки, память тумана, autoBuilt, территория, клетки комнат, рука, possessed, способности) — компоненты `Side*` на сущностях мест; нейтральная сторона — ресурс `NeutralSideOf<T>`. Общий механизм `sideOf<T>`, `sideCount<T>`, `assignSides`, `clearSides`, `gatherSides`/`scatterSides` (для потока сохранения). |
| E1.4 | Хранилища по слотам вне `GameState`: `SideCareer`, `SidePrompt` (на всех местах), `RaidPlayer` (только на местах участников рейда, с квитанцией), `CustodyPlayer` (задержанный игрок, постоянный компонент `traffic.custody_player`). Разреженный доступ `sideIf<T>`, `sidesWith<T>`. Commerce (записи счетов, привязываемые к слотам) уходит в E2. |
| E1.5 | `SideFogSeen` (туман без памяти), `SideDeck` (колоды), `SideAllyRequests` (запросы союза), `SideProgression` (магнит, убийства). |
| E1.6 | Состояние режимов матча по сторонам (`ModesState` zone, ruleOn, level, decayTimer, lastStock, lastGain, stats, abilityUses, outcome) — компонент `SideMatch`; поток сохранения и хэш в прежней раскладке. |
| E1.7 | `DirectControlPilot` (управление героем) — компонент на местах; общий проход по всем сторонам `allSides<T>`. E1 закрыт. Стратегический слой (`Strategic::treasury_`) — в E3, `TriggerState` fired/edge — в E5, Commerce — в E2. |
| E2.1 | `FieldOpsStore` selfDestruct/stocks/runs → компоненты `FieldSelfDestruct`, `FieldStockpile`, `FieldAttackRun`; порядок по индексу сущности через `entitiesByIndex<T>`, поток сохранения `ioByIndex<T>`. Долг check_ecs 392 → 389. |
| E2.2 | `EncounterStore` bosses/adds/mobs → компоненты `EncBossState`, `EncAdd`, `EncMobState` (без зеркального поля entity); порядок по упакованному дескриптору `entitiesByPacked<T>`. Долг 389 → 386. |
| E2.3 | `RaidStore::uses`, `ProgressionStore::units`, `EnvState::units` → компоненты `RaidUse`, `ProgUnit`, `EnvBlizzard`. Долг 386 → 383. |
| E2.4 | `ArsenalStore::crates`, `NatureFallHostState::bindings` → компоненты `ArsenalCrate`, `NatureFallPlant` (постоянный). Долг 383 → 381. |
| E2.5 | `TrafficStore::cars/people/used` → компоненты `TrafficCar`, `TrafficPerson`, `TrafficUsedCar`; записи уничтоженных машин держит `TrafficStore::gone` до следующего тика трафика (`Traffic::unitDied`). Долг 381 → 378. |
| E2.6 | `ModesState::pointProduced/pointKills` → компонент `ModePointStats` на точке. E2 закрыт; производные кэши `GameCore::gatherCount_` и записи кэша обзора (Vision.cpp) уходят в E3 вместе с разделением GameCore. |
| E3.1 | Объекты `Sensors` и `Prompts` из GameCore → ресурс `SensorRules` + свободные функции (Sensors.h, Prompts.h); виртуальные `GameHost::sensors()/prompts()` удалены (39 → 37). Формат сохранений и хэш не изменены. |
| E3.2 | Объект `Career` из GameCore → ресурс `CareerRules` + свободные функции `career*` (Career.h); виртуальная `GameHost::career()` удалена (37 → 36). Формат сохранений и хэш не изменены. |
| E3.3 | Объект `Commerce` из GameCore → ресурс `CommerceRules` + свободные функции `commerce*` (Commerce.h); виртуальная `GameHost::commerce()` удалена (36 → 35). Формат сохранений и хэш не изменены. |
| E3.4 | Объекты `Arsenal`, `FieldOps`, `Raid` из GameCore → ресурсы `ArsenalRules` / `FieldOpsRules` / `RaidRules` + свободные функции; виртуальные `GameHost::arsenal()/fieldOps()/raid()` удалены (35 → 32). Формат сохранений и хэш не изменены. |
| E3.5 | Объекты `Progression`, `Encounters`, `Environment`, `GridFields`, `Traffic`, `Driving`, `DirectControl` из GameCore → ресурсы `*Config` (тяжёлые данные за `shared_ptr`) + свободные функции; виртуальные `GameHost` удалены (32 → 25). Формат сохранений и хэш не изменены. |
| E3.6 | Данные мира с GameCore → ресурсы: маршруты и экран (`RoutesConfig`), расставленные сущности карты (`MapPlacement`, `mapPlaced(w)`), рабочие буферы систем (`CoreScratch`), правила матча (`RulesConfig`, `gameRules(w)`). Стратегическая кампания: провинции, армии и фракции — сущности своего World (`CampaignProvince/Army/Faction`, ресурс `CampaignState`), методы `StrategicGame` → свободные `campaign*`. Формат сохранений, JSON кампании и хэш не изменены. |
| E3.9 | Обнаружение доступа (`Simulation::setAccessDiscovery`, `AIVERSE_ECS_ACCESS_DISCOVERY`, `tools/ecs/declare_access.py`): что каждая система реально читает и пишет. Все 42 системы GameCore объявляют `SystemAccess` (`GameCoreAccess.cpp`); тест аудита по всем шаблонам игр. Долг ECS 364 → 322. |
| E3.10 | Триггеры (`TriggersConfig`, `triggerSet(w)`), режимы матча (`ModesConfig`, `modesRules(w)`), правила ИИ по местам (`AIPlayersConfig`, `aiPlayerRules(sim, slot)`) и кэш видимости (`VisionScratch`) — ресурсы мира; у GameCore не осталось своих данных матча. |
| E4.0 | Все исходники нативных модулей (примеры, демо, Bunker Wars) компилируются в сборке Linux (`aiverse_native_sources_check`). |
| E4.1 | tick каждого нативного модуля — своя система `native.<id>` с объявленным доступом (`NativeModule::tickAccess()`, `nativeOpsAccess(NativeOps)`); модуль без объявления получает самый широкий доступ; аудит доступа в `lua_port_parity`. Долг ECS 322 → 321. |
| E4.2 | Игровые хуки нативных модулей стали данными и событиями: `SpeedModifier`, `SendGate`, `DamageTaken`, `DefeatGuard`, `GarrisonGrowthMod`, `UpgradeModifier` (сохраняются с версии 18, в хэше), гибель и штурм — события `kEvDied`/`kEvRemoved`/`kEvAssault`; Lua `game.set_*` для тех же данных; Lua-двойник со старым хуком отклоняется. Остались хук сцены (E7) и фильтр команд (E4.2b). Долг ECS 321 → 313. |
| E4.2b | Фаза команд (приказы игроков, команды правил, фильтры команд модулей, правки LivePatch) выполняется как система `commands` с объявленным доступом (`Simulation::setCommandAccess`), под аудитом и замером доступа, как остальные системы. |
| E4.3a | Lua-таблица `state` и данные сущностей (`game.data`) пишутся в `ScriptStore` / `ScriptData` в конце каждого тика системой `scripts.flush`, а не только когда мир читают снаружи: компоненты стали источником истины, таблицы VM — кэш. |
| E4.3b | ScriptTimers и ScriptAreaMembership хранят очередь и наборы зон на постоянной сущности первого места, а в матче без мест — в ресурсах мира. Порядок полей сохранения и хэша сохраняется. |
| E7.1 | История поворотов и положения кузова перенесена в два пула компонентов представления вне сохраняемого мира. Проверяются поколение сущности и ревизия восстановления. В GameView.h осталось девять карт по сущностям. |
| E8 | У локального ИИ одна запись `ComputerPlayerState` на существующей сущности игрока. Снимок мира сохраняет её вместе с остальными компонентами. В файле матча остаётся блок бота v4. Коррекция по сети повторяет уже отправленные команды. Виртуальный API подключаемых контроллеров из п. 3.3 сохраняется. |
| E6.1 | Воксельный мир и доступ систем. См. `docs/agent-handoffs/ecs-only-migration-e6-voxel.md`. |
| E4.3c | Время готовности команд хранит ScriptCooldowns на местах игроков. Версия 19 сохраняет его для нативных игр без пользовательского Lua. |
| E4.1b | NativeSystem регистрирует типизированный ресурс, принимает команды и обрабатывает тики. Четыре модуля победы по запасам ресурсов читают типизированные настройки. |
| E4.4 | Регистрация типизированного контроллера через `makeAIController`. Порядок полей локального блока v4 сохранён. |
| E4.5 | Восемь жанровых примеров и четыре демо используют типизированные ресурсы. Модули регистрации ИИ обходятся без пустой таблицы. |
| E4–E9 | Продолжаются перенос и проверка на объединённой версии. |
| E3.11 | Ни одна система не захватывает хост. 16 регистраций GameCore (Lua-системы, `weapon.cadence`, тики подсистем, `outcome`, `gameplayClock`) и обёртка `wrapSystems` — свободные функции или лямбды без захвата: правила и триггеры читаются из ресурсов мира (`gameRules`, `triggerSet`), Lua-VM и сервисы хоста — через регистрацию модуля (`hostOf(sim)`). Флаг такта игрового времени `gameplayRun_` пока остаётся на GameCore: обёртка читает его через `hostOf(sim)`. Чтение из мира добавило бы обёрнутым системам чужих модулей (например, `nereid.sphere.drift`) необъявленное чтение ресурса (CTest `ecs_derived`); для переноса нужен API `Simulation`, расширяющий объявления обёрнутых систем. Пять систем ActorHost, `actor.regionResidency` и система вокселей тоже без захвата (`actor::host(sim)`, `voxelgame::host(sim)`). Порядок систем, поток сохранения и хэш прежние. |
| E5.5 | Дороги поселенцев, полосы, комнаты подземелья и очередь всплытия ушли из GameState в свои ресурсы мира: `SettlerRoads` (граф дорог между сущностями карты, компоненты дорог по клеткам), `LaneNetwork` (полосы, подпись, round-robin по индексу гарнизона), `DungeonRooms`, `ResurfaceQueue`; доступ — `settlerRoads(w)`, `laneNetwork(w)`, `dungeonRooms(w)`, `resurfaceQueue(w)` (константные варианты не создают ресурс; вид, хэш и ИИ Bunker Wars читают только их). Поток сохранения и хэш пишут поля в прежнем порядке, версия сохранения не меняется. Объявления: каждая система, пишущая GameState, может писать и эти ресурсы, читающая — читать. В GameState не осталось контейнеров записей; `trig` (пул обработчиков и переменные скриптов) и поверхность планеты (`surface`, `authoredSurface`, `planetTerrainRevision`) пока поля GameState. |
| E5.6 | `TriggerState` (пул обработчиков триггеров, переменные скриптов, тексты сообщений) — ресурс мира, а не поле `GameState::trig`; доступ `triggerState(w)` (константный вариант не создаёт ресурс). Поток сохранения пишет его на прежнем месте внутри блока GameState, хэш — в прежнем порядке. Объявления систем, пишущих или читающих GameState, включают и `TriggerState`. `scriptHud` принимает `TriggerState`. Клиент, редактор, сеть города, вид, ИИ Bunker Wars и тесты читают ресурс напрямую. |
| Gate+ | `check_ecs.py` запрещает и `captured_host` (лямбда системы в `addSystem`/`insertSystem`/`wrapSystems` захватывает `this`, `*this`, `[=]` или `[&]`), и `gamestate_list` (контейнер записей среди полей `struct GameState`). Обе проверки на дереве дают ноль; `ecs_strict_gate` проверяет запрещённые и разрешённые формы. |
| Gate | 2026-12-18, `main` 4f8862a3: `check_ecs.py` — ноль находок, файла допусков нет, любая находка проваливает `ecs_only_engine` и сборку (`aiverse_ecs_check`). Ветка agent-50-ecs-zero расширила `entity_map` на ключи `Entity` с любым пространством имён, `std::pmr` и multimap (сейчас ноль совпадений), `ecs_strict_gate` проверяет эти формы. Остаток вне регулярных выражений — в `docs/agent-handoffs/agent-50-ecs-zero.md`. |

Счёт долга: `python3 tools/ecs/check_ecs.py --report`. Манифест: `docs/features/ecs-only-migration.json`.

## E5 · 2026-12-16

First move region names, neighbours, centres and ownership into one component
per map region. Keep tile-to-region lookup as a grid field. Preserve authored
entity placement order and the existing commands. Verify saves, rollback,
claim rules, UI readers and the Lua boundary. Area callbacks and timers
remain with their E4 owner. See ecs-only-migration-e5.md in agent-handoffs.

E5.1 now uses MapRegion for painted regions. Loading rebuilds the slot index
from components. The map editor still authors painted rows. Named trigger
areas, wave definitions and the remaining scene object classes are separate
work. This closes only the painted-region runtime portion of E5.

### E5.2 · 2026-12-17

Move named and inline trigger rectangles to permanent MapZone components.
Keep the immutable source TriggerSet for name lookup and validation. Route
simulation queries, overlay and callbacks through the entity. Check archive
restore, legacy migration and the unchanged Lua area membership behavior.

E5.2 uses MapZone and MapZoneIndex for rectangles. Named and inline areas
round-trip with and without painted regions. Map rows and rectangle JSON
remain authoring inputs. Waves, trigger state, roads, bodies and lights
still require separate migrations.

### E5.3 · 2026-12-17

Move scripted map waves and completion counters from GameState to components.
Keep authored order, lane-wave rules and Lua scheduling unchanged. Exercise
repeated spawns, route ownership, replay from snapshot and disk continuation.

E5.3 gives scripted wave entries and progress their own entities. Lane
spawners stay attached to existing structures. Trigger runtime flags,
roads, planet bodies, map lights and authoring selection still need work.

### E5.4 · 2026-12-17

Use generation-checked ECS pools for derived per-node harvest occupancy
and observer visibility. Preserve cell and tile fields, restore invalidation
and the archive layout. Declare the real dependencies of planet drift.

E5.4 removes exactly the GameCore.h and Vision.cpp entity_store entries
and the Planets.cpp undeclared_system entry. The reference line-of-sight
comparison, generation reuse and measured drift access are exercised
by ecs_derived. Other baseline limits and the checker are unchanged.

### E7.7 · View migration · 2026-12-17

Finish entity_map and undeclared_system in engine/view. Cover source identity,
ordered native frames, scene publication, camera LOD and measured access for
the three ordered event sinks. Keep simulation storage and checksum untouched.

## Runtime access and navigation, 2026-12-17

The runtime stage covers 32 registrations in actor, buildings, destruction, fluid, mechanics, neural and physics.
Check declared access against live ticks, including dynamically selected region payloads and host callbacks.
Then remove virtual dispatch from stream delivery, composite routing and mesh input. Keep tick order, save
formats and navigation results. Track both stages in the runtime strict handoff. The combined gate stays open.

Runtime migration uses a C++20 concept for mesh sources, plain configuration records and a shared leg solver
for composite navigation. AsyncChunkStream transports shared data with a checked type at publication.
Hosts return a shared pointer from preparation and use Payload::get<T>() at publication. An empty pointer
fails preparation. No new entity store, solver, persistence schema, GPU kernel or scheduling order.

### World and PHYSIS · 2026-12-17

Declare the actual reads, writes, structural edits and ordered effects of
all 43 registration sites in engine/world and engine/physis. Replace the
three virtual cell executor methods with direct shared WorkerPool calls.
Retain cell math, system order, ownership, replay and archive contracts.

### E7.8 · Native Caverns position reads · 2026-12-17

Forward the caller's positionAccess metadata from the native view installer
to both canonical navigation systems. Exercise component and resource reads
through access discovery before and after restoring a simulation snapshot.
