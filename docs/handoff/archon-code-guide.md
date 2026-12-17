# ARCHON — гид по чтению кода (для C# / ПГС разработчика)

Короткий путеводитель по рефакторингу ARCHON в ветке `feature/aiv20261127_building_gen`.
Весь C++-код разложен на небольшие классы с явными интерфейсами (`I...`), без сложных шаблонов и макросов — его можно читать почти так же, как обычный C#.

---

## 1. Шпаргалка C# → C++ (только то, что реально есть в коде ARCHON)

| C# | Наш C++ | Что означает |
|---|---|---|
| `interface IBridgeScheme { void Build(BridgeBuilder b); }` | `class IBridgeScheme { public: virtual ~IBridgeScheme() = default; virtual void build(BridgeBuilder& b) const = 0; };` | Чисто виртуальный класс = интерфейс. `= 0` значит «реализация обязательна в наследнике». |
| `sealed class ArchBridgeScheme : IBridgeScheme` | `class ArchBridgeScheme final : public IBridgeScheme` | `final` = `sealed`, `: public` = реализация интерфейса. |
| `public override void Build(...)` | `void build(...) const override` | `override` проверяет сигнатуру при компиляции. `const` после скобок = метод не меняет поля самого объекта-стратегии. |
| `in BridgeSpec spec` / read-only ref | `const BridgeSpec& spec` | Передача по ссылке без копирования и без права менять объект. |
| `ref BridgeBuilder builder` | `BridgeBuilder& builder` | Передача по изменяемой ссылке. |
| `List<T>` | `std::vector<T>` | Динамический массив (`push_back` ≈ `Add`, `size()` ≈ `Count`, `empty()` ≈ `Count == 0`). |
| `T` в куче с автоудалением (RAII) | `std::unique_ptr<IBridgeScheme>` | Умный указатель с единственным владельцем; память освобождается автоматически при выходе из области видимости (как `using`, только без GC). |
| `scheme.Build(b)` | `scheme->build(b)` | Точка `.` — для значения/ссылки, стрелка `->` — для указателя (`unique_ptr` или `*`). |
| `namespace A.B` | `namespace aiverse::lib::systems::archon` | Пространство имён. `::` вместо `.` для статических методов и enum (`BridgeScheme::ArchUnder`). |
| `static readonly float` / `const` | `constexpr float kRailHeight = 0.96f;` | Константа времени компиляции. |
| Один `.cs` файл на класс | `#pragma once` + `.h` файл | В AIVERSE генераторы лежат в header-only библиотеках (`inline` / методы внутри класса), поэтому `.cpp` не нужен — код напрямую подключается и в Studio, и в игру, и в тесты. |

---

## 2. Карта архитектуры и паттернов

```mermaid
flowchart TD
    BG["BridgeGenerator.h (Facade, 68 строк)"] --> BB["BridgeBuilder.h (Builder)"]
    BG --> BSF["BridgeSchemeFactory (Factory)"]
    BSF --> IBS["IBridgeScheme (Strategy)"]
    IBS --> S1["BeamAndFrameBridgeScheme"]
    IBS --> S2["ArchBridgeScheme"]
    IBS --> S3["TrussBridgeScheme"]
    IBS --> S4["CableAndSuspensionBridgeScheme"]
    IBS --> S5["PontoonBridgeScheme"]
    IBS --> S6["MovableBridgeScheme"]

    BFG["BuildingFeatureGenerator.h (Facade)"] --> FRR["FunctionalRecipeReader"]
    BFG --> BSD["BuildingSolidDresser"]
    BFG --> BEP["BuildingExteriorPipeline (Pipeline)"]
    BEP --> P1["InteriorStairsPass"]
    BEP --> P2["FacadeSignagePass"]
    BEP --> P3["ExteriorAccessPass"]
    BEP --> P4["SubgradeFootingPass"]
    BEP --> P5["StructuralShellPass"]
    P5 --> SPF["StructuralExteriorPolicyFactory (Factory)"]
    SPF --> ISP["IStructuralExteriorPolicy (Policy/Strategy)"]
    ISP --> Pol1["FrameExteriorPolicy (RC / Steel / Scrap)"]
    ISP --> Pol2["MasonryExteriorPolicy (Brick / Stone)"]
    ISP --> Pol3["NullExteriorPolicy"]
```

### Мосты (`engine/toolkit/archon/bridges/`)

| Файл | Паттерн | Ответственность |
|---|---|---|
| `engine/toolkit/BridgeGenerator.h` | **Facade** | Публичная точка входа (`generateBridge`, `generateBridgeVisualLods`). Собирает `BridgeBuilder`, берёт стратегию из фабрики и вызывает `scheme->build(builder)`. |
| `engine/toolkit/archon/bridges/BridgeTypes.h` | **DTO + Parser** | Enums (`BridgeScheme`, `BridgeMaterial`), `BridgeSpec`, дескрипторы опор/понтонов для NEREID, чтение JSON и валидация. |
| `engine/toolkit/archon/bridges/BridgePrimitives.h` | **Geometry Helpers** | Базовые 3D-примитивы моста: опоры с ледорезами, устои, настил с тротуарами/перилами/фонарями, фермы, ванты, балки. |
| `engine/toolkit/archon/bridges/BridgeBuilder.h` | **Builder** | Держит состояние сборки одного моста: расчёт пролётов и высоты балки (`BridgeMetrics`), подбор палитры материалов (`BridgeMaterialPalette`), пошаговую сборку геометрии и коллайдеров. |
| `engine/toolkit/archon/bridges/IBridgeScheme.h` | **Strategy (Interface)** | Контракт `virtual void build(BridgeBuilder& builder) const = 0`. |
| `engine/toolkit/archon/bridges/BridgeFixedSchemes.h` | **Concrete Strategies** | 4 стратегии для стационарных мостов: балочно-рамные, арочные, ферменные, вантовые/висячие/комбинированные. |
| `engine/toolkit/archon/bridges/BridgeSpecialSchemes.h` | **Concrete Strategies + Factory** | `PontoonBridgeScheme`, `MovableBridgeScheme` (разводной раскрывающийся, вертикально-подъёмный, поворотный) и `BridgeSchemeFactory::create(scheme)`. |

### Здания (`engine/toolkit/archon/buildings/`)

| Файл | Паттерн | Ответственность |
|---|---|---|
| `engine/toolkit/BuildingFeatureGenerator.h` | **Facade / Orchestrator** | Главная функция `generateFunctionalBuilding`: строит граф помещений, выпускает твёрдые тела + коллайдеры, прогоняет `BuildingExteriorPipeline`, применяет поворот `yaw` и собирает LOD0–LOD3. |
| `engine/toolkit/archon/buildings/FunctionalRecipeReader.h` | **Parser** | Разбор и валидация JSON-рецепта здания (габариты, крыша, этажность, маски этажей, окна/двери/лестницы/лифты). |
| `engine/toolkit/archon/buildings/BuildingSolidDresser.h` | **Service / Dresser** | Подбор материала по части здания, ажурные лестничные ограждения, наличники проёмов без Z-fighting, парапеты с отливом, рельеф стен и скатов. |
| `engine/toolkit/archon/buildings/StructuralExteriorPolicy.h` | **Strategy / Policy + Factory** | `BuildingExteriorContext`, интерфейс `IStructuralExteriorPolicy`, `FrameExteriorPolicy` (двутавры/жб-колонны/ригели), `MasonryExteriorPolicy` (цоколь/карниз/руст), `StructuralExteriorPolicyFactory`. |
| `engine/toolkit/archon/buildings/BuildingExteriorPipeline.h` | **Pipeline / Chain of Responsibility** | `IBuildingExteriorPass` + 5 независимых проходов: `InteriorStairsPass` (марши Блонделя, косоуры, поручни), `FacadeSignagePass` (вывески), `ExteriorAccessPass` (пожарные лестницы и стремянки с корзиной), `SubgradeFootingPass` (свайный/ленточный/восьмигранный фундамент), `StructuralShellPass` (политика фасада + машинные помещения лифтов + STRATA кровля). |
| `engine/toolkit/archon/buildings/StructuralPrimitives.h` | **Primitives** | Шаг колонн (`pgsColumnGrid`), стальной двутавр с базовой плитой и анкерами, стропильная ферма, спайдер-крепления стекла, профлист, STRATA-черепица и каменная кладка. |
| `engine/toolkit/archon/buildings/BuildingSignageBuilder.h` | **Builder** | Вывески на фасаде и 3D-ферменные билборды на кровле (кириллица/латиница). |
| `engine/toolkit/archon/buildings/CurvedFacadeBuilder.h` | **Builder** | Криволинейные S-образные навесные фасады с диагрид-решёткой и спайдерным остеклением. |

### Адаптеры мира и Studio UI

| Файл | Паттерн | Ответственность |
|---|---|---|
| `engine/roads/RoadBridgeAdapter.h` | **Adapter** | Подбирает и строит мост ARCHON по сегменту сплайновой дороги и уровню воды. |
| `engine/toolkit/BridgeWorldIntegration.h` | **Adapter** | Экспорт опор и понтонов моста в NEREID (обтекание и плавучесть) и состояния разводного пролёта для навигации. |
| `apps/studio-web/src/panels/generated/BuildingStarterTemplates.ts` | **Catalog + Pure Validation** | Стартовые шаблоны зданий (6 шт.), пресеты мостов (6 шт.), типизированный `BridgeDraft` и чистые функции `validateBridgeDraft` / `buildBridgeRequest`. |
| `apps/studio-web/src/panels/generated/BuildingPreviewViewport.tsx` | **Reusable UI Component** | Единый интерактивный 3D-вьюпорт (orbit/pan/zoom) для вкладок зданий и мостов. |
| `apps/studio-web/src/panels/generated/BridgeGeneratorTab.tsx` | **UI Module** | Вся вкладка Bridges в Studio (пресеты, 16 схем, 5 материалов, габариты, разводной пролёт, LOD/STRATA, размещение в сцене). |
| `apps/studio-web/src/panels/generated/BuildingSurfacePreview.tsx` | **UI Module** | Превью и публикация процедурных PBR-карт материала + редактор параметров в графе. |

---

## 3. Порядок чтения кода за 15 минут

Если хочется быстро просмотреть и понять, как всё работает сверху вниз:

1. **`engine/toolkit/BridgeGenerator.h`** (68 строк) — за 1 минуту виден весь цикл генерации моста.
2. **`engine/toolkit/archon/bridges/IBridgeScheme.h` → `BridgeSpecialSchemes.h`** — как устроен выбор схемы через фабрику и реализация разводного / понтонного моста.
3. **`engine/toolkit/archon/bridges/BridgeBuilder.h`** — инженерный расчёт пролётов, строительной высоты балки `h = L / k` и сборка опор/настила.
4. **`engine/toolkit/BuildingFeatureGenerator.h`** — 4 понятных шага генерации здания (граф → твёрдые тела → пайплайн отделки → поворот `yaw`).
5. **`engine/toolkit/archon/buildings/BuildingExteriorPipeline.h` → `StructuralExteriorPolicy.h`** — как разделены 5 проходов отделки и политики каркасных/каменных фасадов.
6. **`apps/studio-web/src/panels/generated/BridgeGeneratorTab.tsx` + `BuildingStarterTemplates.ts`** — React/TypeScript часть, читается сразу без поправки на C++.
