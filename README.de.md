<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/images/aiverse-engine-dark.svg">
    <img src="docs/images/aiverse-engine-light.svg" alt="AIVERSE ENGINE" width="480">
  </picture>
</p>

<p align="center">
  <img alt="Release 5.1.0" src="https://img.shields.io/badge/release-5.1.0-2ea44f">
  <img alt="343 agent skills" src="https://img.shields.io/badge/agent%20skills-343-d97757">
  <img alt="166 libraries" src="https://img.shields.io/badge/libraries-166-6a3de8">
  <img alt="Deterministic" src="https://img.shields.io/badge/simulation-deterministic-111">
</p>

<p align="center">
  <a href="https://chromealex.github.io/AIVERSE/en/"><img alt="Open the website" src="https://img.shields.io/badge/%F0%9F%8C%90%20Open%20the%20website-chromealex.github.io%2FAIVERSE-2ea44f?style=for-the-badge"></a>
</p>

<h3 align="center">Eine Game-Engine für jedes Genre, in der ein KI-Agent das Spiel aus Daten baut, nicht aus Code</h3>

<p align="center">
  jedes Genre · vollständige RTS- und FPS-Module · 166 Mechanik-Bibliotheken · deterministische Simulation · ~190 MCP-Tools · 6 Plattformen
</p>

<p align="center">
  <img alt="C++20" src="https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus&logoColor=white">
  <img alt="Platforms" src="https://img.shields.io/badge/platforms-iOS%20·%20Android%20·%20Web%20·%20Windows%20·%20macOS%20·%20Linux-444">
  <img alt="Rendering" src="https://img.shields.io/badge/rendering-Metal%20·%20GLES3%20·%20WebGL2%20·%20Vulkan-6a3de8">
  <img alt="MCP" src="https://img.shields.io/badge/AI%20agents-MCP-d97757">
  <img alt="MIT" src="https://img.shields.io/badge/license-MIT-2ea44f">
  <a href="https://chromealex.github.io/AIVERSE/en/"><img alt="Website" src="https://img.shields.io/badge/website-chromealex.github.io%2FAIVERSE-111?logo=googlechrome&logoColor=white"></a>
  <a href="https://t.me/aiverseengine"><img alt="Telegram" src="https://img.shields.io/badge/Telegram-@aiverseengine-26A5E4?logo=telegram&logoColor=white"></a>
</p>

<p align="center">
  <a href="README.md">English</a> · <a href="README.ru.md">Русский</a> · <a href="README.zh-CN.md">简体中文</a> · <a href="README.ja.md">日本語</a> · <a href="README.ko.md">한국어</a> · <a href="README.es.md">Español</a> · <a href="README.pt-BR.md">Português</a> · <b>Deutsch</b> · <a href="README.fr.md">Français</a>
</p>

<p align="center">
  <a href="#warum-es-sie-gibt">Warum</a> ·
  <a href="#jedes-genre">Genres</a> ·
  <a href="#funktionsweise">Funktionsweise</a> ·
  <a href="#fertige-vorlagen">Vorlagen</a> ·
  <a href="#schnellstart">Schnellstart</a> ·
  <a href="docs/de/overview.md">Vollständige Übersicht</a>
</p>

> **AIVERSE aus einem anderen Projekt nutzen?** Agenten und Menschen, die in einem leeren Projekt beginnen, starten mit [docs/agents/using-aiverse.md](docs/agents/using-aiverse.md): der erste Befehl, welche Regeln gelten und wie man eine fertige Engine-Funktion über die Absicht findet.

---

## 📸 Screenshots

<p align="center">
  <img src="docs/images/readme/museum-atrium.jpg" alt="AIVERSE museum atrium: GI, reflections, volumetric light and a tree" width="860">
</p>

<p align="center">
  <img src="docs/images/readme/sponza-night.jpg" alt="Sponza at night: PBR materials, particles and light" width="420">
  <img src="docs/images/readme/planets-coasts.jpg" alt="Spherical planet with generated coastlines" width="420">
</p>

<p align="center">
  <img src="docs/images/readme/rts-fps-campaign.png" alt="Campaign encounter: RTS HUD and first-person view" width="420">
  <img src="docs/images/readme/nereid-river.jpg" alt="River with reflections and fog" width="420">
</p>

<p align="center">
  <img src="docs/images/readme/city-roads.jpg" alt="City built by an agent with the aiverse-roads and aiverse-city-blocks skills" width="860">
</p>

---

## ✨ Kurz gesagt

**AIVERSE** ist eine von Grund auf neu geschriebene C++20-Engine mit einem einzigen Ziel: Ein Spiel
**jedes Genres** soll man **beschreiben** können, statt es von Null an zu programmieren.

Ein Spiel ist ein Ordner mit Daten: Objekte, Regeln, Level, Oberfläche, Audio, Effekte. Die Engine ist
eine Bibliothek fertiger, deterministischer Mechaniken, die diese Daten zum Leben erweckt – vom Basisbau
und Armeen aus Tausenden Einheiten bis zu Plattforming, Nahkampf, Dialogen, Kartenregeln und Rätseln.
Dazwischen stehen der Editor und ein MCP-Server, über die ein Mensch oder ein KI-Agent am Projekt
arbeitet: das Spiel erstellt, das Balancing abstimmt, Bot-Matches laufen lässt, Screenshots prüft und
Store-Builds erzeugt.

> Beschreiben Sie die Idee und geben Sie einen Ordner mit Grafiken an – der Assistent **Spiel erstellen**
> baut ein Projekt mit Leveln, Tutorial, Meta, Shop, Icon und Startbildschirm, spielt das Tutorial
> anschließend selbst mit einem Bot durch und prüft jedes Level.

---

## 💡 Warum es sie gibt

Schwierig an einem Spiel ist nicht die Grafik. Schwierig ist, was darunter liegt: Bewegung, Kampf, KI,
Netzwerk, Balancing, Progression. Universelle Engines liefern einen Renderer und überlassen Ihnen den Rest.
AIVERSE liefert die Mechaniken selbst – und macht das Spiel zu etwas, an dem ein Agent arbeiten kann.

| Problem | Wie AIVERSE es löst |
|---|---|
| **Universelle Engines liefern kein Gameplay.** Unity, Unreal und Godot bieten Rendering und Physik; Wegfindung für Massen, Kampf mit Kombos und Paraden, Gegner-KI, Zugreihenfolge, Kartenregeln, Wirtschaft – das schreibt jedes Studio monatelang selbst. | Mechaniken sind die Bausteine der Engine: vollständige RTS- und FPS-Module plus 166 deterministische Bibliotheken für andere Genres. Sie werden mit Daten konfiguriert und, wenn das nicht reicht, mit projekteigenen C++-Modulen erweitert; Lua ist für UI-Logik da. |
| **Klassische Engines sind für KI-Agenten unpraktisch.** Binäre Szenen, alles über eine GUI, kein schnelles Feedback – der Agent arbeitet blind. | Ein Projekt besteht aus lesbaren Textdateien. ~190 MCP-Tools decken Karten, Regeln, Terrain, UI, Effekte, Beleuchtung und Builds ab. Der Agent prüft seine Arbeit selbst: Bot-Matches, Szenarien mit Bestanden/Durchgefallen-Prüfungen, Balancing-Matrizen, ein Regel-Linter mit „did you mean…“-Hinweisen, Screenshots. |
| **Multiplayer heißt endlose Desyncs.** Ein einziges `float` genügt, damit ein Match zwischen iPhone und Android auseinanderläuft. | Die Simulation ist überall bitgenau identisch: Festkomma statt Gleitkomma, eigener Zufallsgenerator, Prüfsummen. Die CI vergleicht bei jedem Push Matches auf Linux x64/ARM64, Windows und macOS. Über das Netz gehen nur Befehle; es gibt Lockstep mit Rollback und einen Server mit Matchmaking und Entscheidungen anhand von Replays. |
| **Mobile GPUs sind schwach, das Spiel soll trotzdem gut aussehen.** | Jede teure Funktion – Schatten, Partikel, Terrain, Post-Effekte – hat Qualitätsstufen und passt sich der GPU an, von alten Mali- und Adreno-Chips bis Apple Silicon. |
| **Die Veröffentlichung auf allen Plattformen ist ein eigenes Projekt.** Signaturen, Icons, Store- und Werbe-SDKs. | `aiversebuild` erzeugt mit einem Befehl eine .app, ein Xcode-Projekt, Gradle/APK, Web und .exe. Icons und Startbildschirme werden generiert. Plugins für App Store, Google Play, RuStore, Yandex Games, Steam, AdMob, AppLovin und mehr – ein Build enthält nur die, die das Spiel auswählt. |
| **Jedes neue Spiel beginnt bei null.** | Über 30 spielbare Vorlagen, Genre-Kits mit Abnahme-Checklisten, 343 Skills für Agenten. Ein neues Spiel beginnt mit einem, das bereits funktioniert. |
| **Meta und LiveOps werden in jedem Projekt neu geschrieben.** | `aiverse::meta`: Shop, Währungen, Quests, Pässe, tägliche Belohnungen, Energie, Clans, Turniere, Truhen mit Pity-System – in JSON konfiguriert. |

---

## 🧭 Jedes Genre

Zwei Genres haben vollständige Engine-Module mit Editor, Bots und Vorlagen. Alles andere wird aus den
Mechanik-Bibliotheken zusammengesetzt – jede deterministisch, getestet, mit Speichern/Wiederherstellen und
validierbarer Konfiguration.

| Genre | Was die Engine bietet |
|---|---|
| **RTS, Tower Defense, Eroberungsspiele** | Vollständiges `rts`-Modul: datengetriebene Einheiten und Gebäude, A\* / HPA\* / Flow Fields für Armeen aus Tausenden Einheiten auf Karten bis 2048², Wirtschaft, Bau, Nebel des Krieges, KI, Terrain und Planeten, 26 Vorlagen |
| **FPS und TPS** | Vollständiges `fps`-Modul: Client und autoritativer Server, große gestreamte Welten für bis zu 100 Spieler, Bots, 4 Vorlagen; `weapon-policies` (Rückstoß, Ballistik, Durchschlag), `match-rules` (Runden, Payload, Bombe, Extraktion) |
| **Action, Fighting, Soulslike** | `combat-actions`, `melee-combat`, `anatomy-damage`: Hitboxen und Hurtboxen, Kombos und Abbruchfenster, Unverwundbarkeit beim Ausweichen, Parade, Haltung, Zielerfassung; `action-bots` für Gegner |
| **Plattformer, Metroidvania** | `character-locomotion`: Coyote Time, Sprungpuffer, Kanten, Leitern, Schwimmen, Klettern, Überklettern; `zone-graph`: Fähigkeitssperren, Checkpoints und Nachweis, dass es keine Sackgassen gibt |
| **Stealth, Immersive Sim** | `stealth-senses`: Sichtkegel, Gehör, Verdacht und Alarm, Suche, Verkleidung; `physical-interactions`: Tragen, Werfen, Seile, Türen, Plattformen, zerstörbare Objekte |
| **Storyspiele, Visual Novels** | `narrative-graphs`: Dialoge mit Bedingungen, Beziehungen, Konsequenzen, VN-Verlauf und automatisches Weiterblättern; `cinematic-gameplay`: Zeitleisten, QTE, Zeitlupe |
| **Rundentaktik, Karten- und Brettspiele** | `turn-scheduler`: Initiative, Aktionspunkte, Reaktionen; `card-runtime`: Zonen, Prioritätsstapel, verdeckte Informationen |
| **Rätsel** | `grid-puzzles`: Sokoban-Regeln, Rückgängig/Wiederholen und ein Löser; `puzzle-machine`: eine virtuelle Maschine für Programmierrätsel |
| **Roguelikes** | `run-graph`: Runs mit Seed und Begegnungsbudgets; `loot-tables` mit garantiertem seltenem Drop |
| **Idle, Fabrik, Kolonie** | `big-numbers`, `offline-production` (exakter Offline-Fortschritt), `production-networks`, `logistics`, `tasks` |
| **Rhythmusspiele** | `rhythm-timing`: Tempokarten und bildratenunabhängige Trefferbewertung |
| **Rennspiele, Fahrzeuge** | `vehicle-controllers`: Autos (Drehmoment, Gänge, Traktion, Drift), Panzer, Hovercrafts, Flugzeuge, Sitze, Schadenszonen; Rennsitzung: Startaufstellung, Countdown, Checkpoints in Reihenfolge, Runden, Platzierungen, Falschfahrt, Renn-Bots; `race`-Block der Karte in jedem Projekt, gemeinsames HUD und Verfolgerkamera, 2 Vorlagen |
| **Jedes Mobile-Spiel** | `aiverse::meta` und LiveOps, Tutorials, UI-Bildschirme, Store- und Werbe-Plugins |

Boote und Boxenstopps stehen noch auf der [Roadmap](docs/genre-mechanics-roadmap.md). Sportregeln sind bereits im Paket `sports-rules` enthalten. Vollständige
Liste der Bibliotheken: [`libraries/catalog.json`](libraries/catalog.json) und [Genre-Pakete](docs/mechanics-packages.md).

---

## ⚙️ Funktionsweise

```mermaid
flowchart LR
    A["Idee, Grafik, Musik"] --> B["Assistent „Spiel erstellen“<br/>oder KI-Agent über MCP"]
    B --> C["Projekt = Daten<br/>game.json · rules.json<br/>Level · ui · fx · audio"]
    C --> D["AIVERSE-Engine<br/>Genre-Module · Bibliotheken<br/>Rendering · Netzwerk · Audio"]
    D --> E["Prüfung<br/>Bots · Szenarien · Balancing<br/>Screenshots · Replays"]
    E -- "Korrekturen" --> C
    D --> F["aiversebuild<br/>iOS · Android · Web<br/>Windows · macOS"]
```

Ein Objekt ist nur eine Beschreibung. Hier der Arbeiter aus der RTS-Vorlage `skirmish`: Er sammelt Gold
und Holz, baut fünf Gebäude und kämpft mit einer Spitzhacke.

```jsonc
"peasant": {
  "health":  { "max": 220, "armorType": "light" },
  "move":    { "speed": 2.4, "radius": 0.35 },
  "sight":   7,
  "weapons": [{ "id": "pick", "range": 0.5, "damage": 5, "cooldown": 1.5 }],
  "cost":    { "gold": 75, "time": 12, "supply": 1 },
  "gather":  { "gold": { "carry": 10, "time": 2.0 }, "wood": { "carry": 10, "time": 3.0 } },
  "builds":  ["townhall", "farm", "barracks", "workshop", "tower"],
  "view":    { "shape": "worker", "scale": 0.8 }
}
```

Reichen Daten nicht aus, gibt es zwei Stufen: **Trigger** in JSON → projekteigene **native C++-Module**,
die die obigen Bibliotheken einbinden. Gameplay-Logik ist C++; **Lua** (eine Sandbox mit deterministischer
Mathematik und Hot Reload) ist für UI-Logik und Live-Vorschauen da. Die Engine selbst bleibt unverändert: Mechaniken kommen nur in allgemeiner Form
hinzu, nie als Sonderfall für ein bestimmtes Spiel.

---

## 🔁 Umstieg von Unity

Richten Sie den Importer auf ein Unity-Projekt und erhalten Sie ein AIVERSE-Projekt. Assets, Szenen und Parameter werden automatisch übernommen; alles andere landet in einem Bericht, anhand dessen ein Agent die Portierung über MCP abschließt. Auch im Editor unter **Projekt → Engine-Projekt importieren** und per MCP mit `port_scan` / `port_import` / `port_report` / `port_resolve`.

```bash
python3 tools/importers/port/aiverse_port.py /path/to/UnityProject --out /path/to/MyGame --mode auto
```

| In Unity | In AIVERSE |
|---|---|
| Szene | Karte `maps/*.json`: Objektplatzierung, Kamera, 2D- oder 3D-Modus |
| Prefab, verschachtelte Prefabs und Varianten | Objekttyp in `rules.json`; serialisierte Felder (`hp`, `speed`, `damage`, `fireRate`, …) werden zu Datenblöcken |
| ScriptableObject | Regeldaten |
| MonoBehaviour-Logik in C# | portiert der Agent: Datenblöcke → natives C++-Modul |
| Modelle, Texturen, Materialien, Audio | werden unverändert kopiert; PBR-Materialien, glTF/FBX/OBJ werden direkt geladen |
| Sprites und Tilemap | Atlas-Sprites und Tilemaps |
| ParticleSystem | `fx/*.json`, fast alle Module werden unterstützt |
| Inspector, Hierarchy, Scene, Game | dieselben Fenster im AIVERSE-Editor |
| Build Settings, Unity IAP, Unity Ads | `aiversebuild`, Store- und Werbe-Plugins |
| Addressables / Asset Bundles | `.rpak`-Pakete, geteilte Builds und Nachladen von Inhalten |

Der Bericht markiert jedes Element als exakt, näherungsweise oder nicht übernommen. Ein erneuter Import behält Ihre Änderungen. Das Projekt braucht die Asset-Serialisierung **Force Text**. Godot-Projekte werden auf dieselbe Weise importiert. Details: [Import von Engine-Projekten](docs/de/engine-import.md).

---

## 🎮 Fertige Vorlagen

Jede Vorlage ist ein vollständig spielbares Spiel mit Bots. Im Editor öffnen und direkt loslegen.

Vorlagen sind Pakete des [Katalogs](https://chromealex.github.io/AIVERSE/catalog.html): Der Startbildschirm zeigt die offiziellen, **More templates** durchsucht die übrigen.

| Genre | Vorlagen |
|---|---|
| Klassisches RTS mit Basisbau | **Iron and Gold** (Warcraft / Red Alert) · **Iron Front** (Red Alert: MCV, Erz, Seitenleiste) · **Starfall Sectors** (StarCraft: drei Völker) · **Frost Crown** (Warcraft III: Helden, Creeps, Terrain) · **Four Ages** (Age of Empires II) · **Amber Sands** (Dune II) · **Metal Tide** (Total Annihilation: Flusswirtschaft, Radar, Recycling, Flugzeuge, Atomraketen) |
| Eroberung und Garnisonen | **Mushroom Clash** und **Shroom Wars** (Mushroom Wars 1–2) · **Spore Lanes** · **Spell Bunkers** (Bunker Wars) · **Border Rush** (State.io) · **Clan Lands** (Northgard) · **Flag Sectors** (Z) |
| Trupps, Wellen, Überleben | **Hold the Line** (Company of Heroes) · **Last Colony** (They Are Billions) · **Lane Clash** (Lane-Battler) |
| Wirtschaft und Aufbau | **Hearth and Haul** (Knights and Merchants) · **Underlord** (Dungeon Keeper) |
| 2D und Experimente | **Crystal Dunes** (Tiles, Dune II) · **Green Hills** (2D-Sprites auf 3D-Terrain) · **Planets** (kugelförmige Planeten und Umlaufbahnen) · **Wildfire** (Felder: Waldbrände und Creep) |
| FPS | **Crossfire Arena** (5 gegen 5) · **Breach Protocol** (taktische Runden) · **Last Survivor** (Battle Royale mit 100 Spielern) · **Aim Lab** (Schießstand) |
| Rennspiel | **Oval Sprint** (Rundenrennen gegen drei Bots) · **Road Circuit** (Rennen auf einer Spline-Straße) |

---

## 🧩 Was drinsteckt

<table>
<tr>
<td width="50%" valign="top">

**Gameplay**
- ECS-Simulation in Festkomma, Replays, Snapshots für Rollback
- Genre-Module: RTS (Wirtschaft, Bau, Armeen, KI) und FPS (autoritativer Server, große Welten)
- 166 Bibliotheken: Bewegung, Kampf, Waffen, Sinne, Dialoge, Züge, Karten, Rätsel, Runs, Rhythmus, Produktion
- Wegfindung: A\*, HPA\*, Flow Fields, Navmesh, ORCA/RVO2
- Terrain mit Steigungen und Sichtlinie, Karten bis 2048², kugelförmige Planeten
- Trigger, Lua 5.4, native C++-Module

</td>
<td width="50%" valign="top">

**Grafik und Audio**
- Eigenes RHI: Metal, GLES3 / WebGL2, GL 3.3, Vulkan (Windows / Linux / Android, optional)
- PBR, glTF/OBJ, Skelett- und prozedurale Animation, prozedurale Kabel, Rendering hierarchischer Entitäten, physikalischer Himmel, volumetrische Wolken und Sonnenstrahlen, lokaler volumetrischer Nebel in Kugeln/OBBs mit Freilegung zur Laufzeit
- Schatten, dynamische Lichter, Nacht, Post-Effekte, Shader Graph
- Partikel mit den Modulen von Unitys ParticleSystem und Importer aus Unity
- 2D: Sprites, Tilemaps mit Autotiling
- Audio: 3D, adaptive Musik, plattformspezifische Kompression

</td>
</tr>
<tr>
<td valign="top">

**Werkzeuge**
- Andockbarer Editor im Unity-Stil: Szene, Inspector, Terrain, Effekte, Beleuchtung, UI, Testspiel und Gerätesimulator
- `aiversemcp` – MCP-Server für Agenten – PHYSIS-Kartenkonfiguration, Validierung und Undo/Redo
- [PULSE](docs/pulse.md) — Langsame Frames nach Ort, Kamerarichtung und Ereignissen finden
- Assistent **Spiel erstellen**
- 343 Skills für Agenten und Genre-Kits mit Abnahme-Checklisten
- Importer für Assets klassischer Spiele aus Ihrer eigenen Kopie

</td>
<td valign="top">

**Veröffentlichung**
- `aiversebuild`: .app, Xcode, Gradle/APK, Web, .exe
- `.rpak`-Ressourcenpakete (zstd), geteilte Builds und Nachladen von Inhalten
- Store- und Werbe-Plugins
- Spiel-UI in HTML/CSS (RmlUi), Lokalisierung
- Multiplayer: UDP und WebSocket, dedizierter Server, Elo-Matchmaking
- Meta-Bibliothek und LiveOps

</td>
</tr>
</table>

---

## 🚀 Schnellstart

**1. Engine bauen** (macOS; benötigt Xcode, Python 3 und CMake):

```bash
./studio_mac.command                    # AIVERSE Studio, der Editor (braucht Xcode, CMake, Python 3, Node.js)
./studio_mac.command ~/.aiverse/packages/templates/mushrooms   # ...mit einem anderen Projekt
```

Windows: `studio_windows.cmd [project]` baut und öffnet `AiverseStudio.exe` (braucht Visual Studio 2022,
CMake, Python 3, Node.js; läuft auf WebView2 Runtime und Vulkan).

`studio_mac.command` baut die Web-Oberfläche und das native Studio und öffnet es. Nur die Engine:
`cmake -S . -B build/mac -DCMAKE_BUILD_TYPE=Release && cmake --build build/mac -j 8`.

Unter Linux nutzt HTML5 Studio WebKitGTK 4.1 (2.40 oder neuer), SQLite, X11 und Vulkan. Installiere ihre Entwicklungspakete sowie Node.js, Python 3, CMake und Ninja und baue die Web-Oberfläche, bevor du Studio konfigurierst.

```bash
(cd apps/studio-web && npm install && npm run build)
cmake --preset linux-release -DAIVERSE_BUILD_STUDIO_HTML5=ON
cmake --build --preset linux-release --target aiverse_studio
./build/linux-release/apps/studio-native/AiverseStudio
```

Nur die Engine unter Linux: `cmake --preset linux-release -DAIVERSE_BUILD_STUDIO_HTML5=OFF` und `cmake --build --preset linux-release`. Der Branch `builds` enthält auch fertige Tools. [Fertige Engine und Tools](docs/de/overview.md#fertige-engine-branch-builds-und-aiversemcp-ohne-compiler)

**2. Spiel erstellen.** Im Hub auf **Spiel erstellen** klicken oder ein Projekt aus einer Vorlage anlegen.
Im Game-Fenster lässt es sich sofort gegen Bots spielen.

**3. KI-Agent verbinden.** Das Panel **Agent** in Studio führt Claude Code direkt im offenen Projekt aus (jede Änderung ist ein Undo-Schritt). Für einen eigenen Client registrieren Sie `aiversemcp`. Für Claude Code:

```bash
claude mcp add aiverse -- /path/to/aiversemcp --engine /path/to/AIVERSE
```

Danach können Sie dem Agenten etwa sagen: *„Mach ein Strategiespiel im Stil von Northgard auf einer
Winterkarte, prüfe das Balancing von drei Fraktionen mit Bots und baue eine Web-Version.“*

**4. Veröffentlichen:**

```bash
./build/mac/aiversebuild --project "Mein Spiel.aiverse" --target all   # macOS, iOS, Android, Web, Windows
```

---

## 📊 Status

Die Engine wird aktiv weiterentwickelt. Bereits geprüft:

- ✅ **Linux**: Client, Editor, Tests, Bot-Matches; identische Prüfsummen auf x64 und ARM64; der Client auf Vulkan (Mesa lavapipe)
- ✅ **macOS / Metal**: Build, Tests, Spiel; `aiversebuild` → .app und ein iOS-Projekt mit Simulator-Build
- ✅ **Web**: ein Match läuft in Headless-Chromium (WebGL2)
- ✅ **Windows**: .exe per MinGW-Cross-Build, unter Wine ausgeführt
- 🛠 Fertige Vorlagen für Genres jenseits von RTS und FPS sind in Arbeit

Details je Subsystem unter
[Geprüft / nicht geprüft](docs/de/overview.md#geprüft--nicht-geprüft).

---

## 📚 Dokumentation

Die Referenzdokumente sind auf Englisch. Die Übersicht, der Spiel-Assistent, der Umstieg von Unity und die Genre-Pakete gibt es auch auf Deutsch.

| | |
|---|---|
| [**Vollständige Übersicht**](docs/de/overview.md) | alle Subsysteme, Build, Plattformen, CI, Releases |
| [Spielformat](docs/game-format.md) | `game.json`, `rules.json`, Karten und alle Datenblöcke |
| [Genre-Pakete](docs/mechanics-packages.md) · [Bibliotheken](docs/libraries.md) | Mechaniken für jedes Genre |
| [Assistent Spiel erstellen](docs/de/game-wizard.md) | wie aus Idee und Grafik ein fertiges Projekt wird |
| [Scripting](docs/scripting.md) · [C++-Module](docs/native-modules.md) | wenn Daten nicht ausreichen |
| [Terrain](docs/terrain.md) · [Planeten](docs/planets.md) · [Wegfindung](docs/nav.md) | Welt und Bewegung |
| [Partikel](docs/particles.md) · [Modelle](docs/models.md) · [Shader Graph](docs/shader-graph.md) | Grafik |
| [Meta-Spiel](docs/meta-game.md) · [LiveOps](docs/meta-liveops.md) · [Plugins](docs/plugins.md) | Monetarisierung und Stores |
| [FPS](docs/fps.md) · [Große Welten](docs/large-worlds.md) | FPS-Modul |
| [Top-down-Helden](docs/direct-control.md) · [Fahren](docs/driving.md) · [Stadtverkehr](docs/traffic.md) | Stadtspiele: Autos, Ampeln, Fußgänger, Dienste, Einwohner mit Arbeit |
| [AGENTS.md](AGENTS.md) | Regeln für Agenten, die die Engine selbst ändern |
| [Using AIVERSE](docs/agents/using-aiverse.md) | die Engine aus einem anderen Projekt nutzen: erste Schritte, Regeln, Suche nach Absicht |
| [Umstieg von Unity](docs/de/engine-import.md) | Szenen, Prefabs und Assets importieren, Logik mit einem Agenten portieren |

## 📄 Lizenz

[MIT](LICENSE). Drittanbieter-Bibliotheken liegen mit ihren eigenen Lizenzen in `third_party/` (unter anderem MIT, MIT-0, BSD, ISC, zlib, OFL, CC0 und CC-BY). Originale Assets kommerzieller Spiele sind nicht enthalten: Die Importer
lesen sie aus Ihrer eigenen Kopie.

Spiel-Builds enthalten automatisch `THIRD_PARTY_NOTICES.txt`; Hinweise für externe SDKs muss das Projekt bereitstellen (siehe [Details](docs/third-party-notices.md)).

- [TerraWeave Rocks](docs/terrain/rocks.md): Dekorative Steine, Felsbrocken, Platten und Splitter per Seed; gemeinsamer PBR-Export und drei native LODs (optional).

**Terra zuerst:** [native Bäume, dichtes Gras und Workflows](docs/terrain/vegetation-authoring.md); eigene Weltgenerierung nur für fehlende TerraWeave-Funktionen.

LENS-Kameraabläufe: [Authoring und MCP](skills/visuals/aiverse-lens/SKILL.md), [native Integration und Aufnahme](skills/visuals/aiverse-lens-native/SKILL.md).
