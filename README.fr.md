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

<h3 align="center">Un moteur de jeu pour tous les genres, où un agent IA construit le jeu à partir de données, pas de code</h3>

<p align="center">
  tous les genres · modules RTS et FPS complets · 166 bibliothèques de mécaniques · simulation déterministe · ~190 outils MCP · 6 plateformes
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
  <a href="README.md">English</a> · <a href="README.ru.md">Русский</a> · <a href="README.zh-CN.md">简体中文</a> · <a href="README.ja.md">日本語</a> · <a href="README.ko.md">한국어</a> · <a href="README.es.md">Español</a> · <a href="README.pt-BR.md">Português</a> · <a href="README.de.md">Deutsch</a> · <b>Français</b>
</p>

<p align="center">
  <a href="#pourquoi-il-existe">Pourquoi</a> ·
  <a href="#tous-les-genres">Genres</a> ·
  <a href="#fonctionnement">Fonctionnement</a> ·
  <a href="#modèles-prêts-à-lemploi">Modèles</a> ·
  <a href="#démarrage-rapide">Démarrage rapide</a> ·
  <a href="docs/fr/overview.md">Vue d’ensemble complète</a>
</p>

> **Vous utilisez AIVERSE depuis un autre projet ?** Agents et personnes qui partent d’un projet vide : commencez par [docs/agents/using-aiverse.md](docs/agents/using-aiverse.md). Il donne la première commande, les règles qui s’appliquent et comment trouver une fonction prête du moteur par l’intention.

---

## 📸 Captures d'écran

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

## ✨ En bref

**AIVERSE** est un moteur C++20 écrit de zéro dans un seul but : un jeu **de n’importe quel genre** doit
pouvoir être **décrit**, et non programmé de A à Z.

Un jeu est un dossier de données : objets, règles, niveaux, interface, audio, effets. Le moteur est une
bibliothèque de mécaniques déterministes prêtes à l’emploi qui donne vie à ces données — de la
construction de base et des armées de milliers d’unités jusqu’à la plateforme, au combat au corps à corps,
aux dialogues, aux règles de cartes et aux puzzles. Entre les deux se trouvent l’éditeur et un serveur MCP,
par lesquels une personne ou un agent IA travaille sur le projet : crée le jeu, ajuste l’équilibrage, lance
des parties entre bots, examine des captures d’écran et produit des builds pour les stores.

> Décrivez l’idée et indiquez un dossier d’illustrations : l’assistant **Créer un jeu** génère un projet
> avec niveaux, tutoriel, méta, boutique, icône et écran de démarrage, puis termine lui-même le tutoriel
> avec un bot et vérifie chaque niveau.

---

## 💡 Pourquoi il existe

Ce qui rend un jeu difficile, ce ne sont pas les graphismes. La difficulté est en dessous : déplacement,
combat, IA, réseau, équilibrage, progression. Les moteurs généralistes vous donnent un moteur de rendu et
vous laissent tout le reste. AIVERSE fournit les mécaniques elles-mêmes — et permet à un agent de
travailler sur le jeu.

| Problème | Comment AIVERSE le résout |
|---|---|
| **Les moteurs généralistes ne fournissent pas de gameplay.** Unity, Unreal et Godot offrent rendu et physique ; recherche de chemin pour des foules, combat avec combos et parades, IA ennemie, ordre des tours, règles de cartes, économie : chaque studio passe des mois à les écrire. | Les mécaniques sont les briques du moteur : modules RTS et FPS complets plus 166 bibliothèques déterministes pour les autres genres. Elles se configurent par les données et, quand cela ne suffit pas, s’étendent avec les modules C++ propres au projet ; Lua sert à la logique d’interface. |
| **Les moteurs classiques sont peu pratiques pour les agents IA.** Scènes binaires, tout passe par une interface graphique, pas de retour rapide : l’agent travaille à l’aveugle. | Un projet est fait de fichiers texte lisibles. ~190 outils MCP couvrent cartes, règles, terrain, UI, effets, éclairage et builds. L’agent vérifie lui-même son travail : parties entre bots, scénarios avec contrôles réussi/échoué, matrices d’équilibrage, un linter de règles qui suggère « did you mean… », captures d’écran. |
| **Le multijoueur, c’est des désynchronisations sans fin.** Un seul `float` suffit pour qu’une partie entre un iPhone et un Android diverge. | La simulation est identique au bit près partout : virgule fixe au lieu de flottants, générateur aléatoire propre, sommes de contrôle. La CI compare les parties sur Linux x64/ARM64, Windows et macOS à chaque push. Seules les commandes transitent sur le réseau ; il y a un lockstep avec rollback et un serveur avec matchmaking et verdict par replay. |
| **Les GPU mobiles sont faibles, mais le jeu doit être beau.** | Chaque fonction coûteuse — ombres, particules, terrain, post-traitement — a des niveaux de qualité et s’adapte au GPU, des vieux Mali et Adreno jusqu’à Apple Silicon. |
| **Sortir sur toutes les plateformes est un projet à part entière.** Signatures, icônes, SDK des stores et de la publicité. | `aiversebuild` produit en une commande un .app, un projet Xcode, Gradle/APK, web et .exe. Icônes et écrans de démarrage sont générés. Plugins pour l’App Store, Google Play, RuStore, Yandex Games, Steam, AdMob, AppLovin et d’autres — un build n’embarque que ceux que le jeu choisit. |
| **Chaque nouveau jeu repart de zéro.** | Plus de 30 modèles jouables, des kits de genre avec listes de recette, 343 compétences pour les agents. Un nouveau jeu part d’un jeu qui fonctionne déjà. |
| **La méta et le LiveOps sont réécrits dans chaque projet.** | `aiverse::meta` : boutique, monnaies, quêtes, passes, récompenses quotidiennes, énergie, clans, tournois, coffres avec garantie — configurés en JSON. |

---

## 🧭 Tous les genres

Deux genres disposent de modules moteur complets avec éditeur, bots et modèles. Tout le reste s’assemble à
partir des bibliothèques de mécaniques — chacune déterministe, testée, avec sauvegarde/restauration et une
configuration validable.

| Genre | Ce que fournit le moteur |
|---|---|
| **RTS, tower defense, jeux de conquête** | Module `rts` complet : unités et bâtiments définis par les données, A\* / HPA\* / flow fields pour des armées de milliers d’unités sur des cartes jusqu’à 2048², économie, construction, brouillard de guerre, IA, terrain et planètes, 26 modèles |
| **FPS et TPS** | Module `fps` complet : client et serveur autoritaire, grands mondes en streaming jusqu’à 100 joueurs, bots, 4 modèles ; `weapon-policies` (recul, balistique, pénétration), `match-rules` (manches, escorte, bombe, extraction) |
| **Action, combat, soulslike** | `combat-actions`, `melee-combat`, `anatomy-damage` : hitbox et hurtbox, combos et fenêtres d’annulation, invulnérabilité en esquive, parade, posture, verrouillage de cible ; `action-bots` pour les adversaires |
| **Plateforme, metroidvania** | `character-locomotion` : coyote time, tampon de saut, rebords, échelles, nage, escalade, franchissement ; `zone-graph` : verrous de capacité, points de contrôle et preuve d’absence de blocage |
| **Infiltration, immersive sim** | `stealth-senses` : cônes de vision, ouïe, soupçon et alerte, fouilles, déguisements ; `physical-interactions` : porter, lancer, cordes, portes, plateformes, objets destructibles |
| **Jeux narratifs, visual novels** | `narrative-graphs` : dialogues conditionnels, relations, conséquences, historique et défilement automatique de VN ; `cinematic-gameplay` : timelines, QTE, ralenti |
| **Tactique au tour par tour, cartes, jeux de plateau** | `turn-scheduler` : initiative, points d’action, réactions ; `card-runtime` : zones, pile de priorité, information cachée |
| **Puzzles** | `grid-puzzles` : règles de Sokoban, annuler/rétablir et un solveur ; `puzzle-machine` : une machine virtuelle pour les puzzles de programmation |
| **Roguelikes** | `run-graph` : runs à graine et budgets de rencontres ; `loot-tables` avec objet rare garanti |
| **Idle, usine, colonie** | `big-numbers`, `offline-production` (progression hors ligne exacte), `production-networks`, `logistics`, `tasks` |
| **Jeux de rythme** | `rhythm-timing` : cartes de tempo et jugement des frappes indépendant de la fréquence d’images |
| **Course, véhicules** | `vehicle-controllers` : voitures (couple, rapports, adhérence, drift), chars, aéroglisseurs, avions, sièges, zones de dégâts ; session de course : grille, compte à rebours, points de passage dans l’ordre, tours, classement, contresens, bots de course ; bloc `race` de la carte dans tout projet, HUD commun et caméra de poursuite, 2 modèles |
| **Tout jeu mobile** | `aiverse::meta` et LiveOps, tutoriels, écrans d’interface, plugins de stores et de publicité |

Les bateaux et les arrêts au stand sont encore dans la [feuille de route](docs/genre-mechanics-roadmap.md). Les règles sportives sont déjà dans `sports-rules`. Liste
complète des bibliothèques : [`libraries/catalog.json`](libraries/catalog.json) et [paquets de genre](docs/mechanics-packages.md).

---

## ⚙️ Fonctionnement

```mermaid
flowchart LR
    A["Idée, illustrations, musique"] --> B["Assistant « Créer un jeu »<br/>ou agent IA via MCP"]
    B --> C["Projet = données<br/>game.json · rules.json<br/>niveaux · ui · fx · audio"]
    C --> D["Moteur AIVERSE<br/>modules de genre · bibliothèques<br/>rendu · réseau · audio"]
    D --> E["Vérification<br/>bots · scénarios · équilibrage<br/>captures · replays"]
    E -- "corrections" --> C
    D --> F["aiversebuild<br/>iOS · Android · Web<br/>Windows · macOS"]
```

Un objet n’est qu’une description. Voici le paysan du modèle RTS `skirmish` : il récolte de l’or et du bois,
construit cinq bâtiments et se bat avec une pioche.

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

Quand les données ne suffisent pas, il y a deux paliers : **déclencheurs** en JSON → **modules C++ natifs**
propres au projet, qui branchent les bibliothèques ci-dessus. La logique de jeu est en C++ ; **Lua** (un bac à
sable avec mathématiques déterministes et rechargement à chaud) sert à la logique d’interface et aux aperçus en direct. Le moteur lui-même ne change pas : les mécaniques n’y sont
ajoutées que sous une forme générale, jamais pour un jeu particulier.

---

## 🔁 Venir d’Unity

Indiquez un projet Unity à l’importateur et obtenez un projet AIVERSE. Les ressources, les scènes et les paramètres sont transférés automatiquement ; le reste va dans un rapport à partir duquel un agent termine la migration via MCP. Également disponible dans l’éditeur via **Projet → Importer un projet de moteur** et par MCP avec `port_scan` / `port_import` / `port_report` / `port_resolve`.

```bash
python3 tools/importers/port/aiverse_port.py /path/to/UnityProject --out /path/to/MyGame --mode auto
```

| Dans Unity | Dans AIVERSE |
|---|---|
| Scène | carte `maps/*.json` : placement des objets, caméra, mode 2D ou 3D |
| Prefab, prefabs imbriqués et variantes | type d’objet dans `rules.json` ; les champs sérialisés (`hp`, `speed`, `damage`, `fireRate`, …) deviennent des blocs de données |
| ScriptableObject | données de règles |
| Logique MonoBehaviour en C# | portée par l’agent : blocs de données → module C++ natif |
| Modèles, textures, matériaux, audio | copiés tels quels ; matériaux PBR, glTF/FBX/OBJ chargés directement |
| Sprites et Tilemap | sprites d’atlas et cartes de tuiles |
| ParticleSystem | `fx/*.json`, presque tous les modules sont pris en charge |
| Inspector, Hierarchy, Scene, Game | les mêmes fenêtres dans l’éditeur AIVERSE |
| Build Settings, Unity IAP, Unity Ads | `aiversebuild`, plugins de stores et de publicité |
| Addressables / Asset Bundles | paquets `.rpak`, builds fractionnés et téléchargement de contenu |

Le rapport marque chaque élément comme transféré exactement, approximativement ou non transféré. Une réimportation conserve vos modifications. Le projet doit utiliser la sérialisation des ressources **Force Text**. Les projets Godot s’importent de la même façon. Détails : [Import d’un projet de moteur](docs/fr/engine-import.md).

---

## 🎮 Modèles prêts à l’emploi

Chaque modèle est un jeu entièrement jouable avec des bots. Ouvrez-le dans l’éditeur et modifiez-le aussitôt.

Les modèles sont des paquets du [catalogue](https://chromealex.github.io/AIVERSE/catalog.html) : l'écran d'accueil affiche les modèles officiels, **More templates** cherche les autres.

| Genre | Modèles |
|---|---|
| RTS classique avec base | **Iron and Gold** (Warcraft / Red Alert) · **Iron Front** (Red Alert : MCV, minerai, barre latérale) · **Starfall Sectors** (StarCraft : trois races) · **Frost Crown** (Warcraft III : héros, creeps, terrain) · **Four Ages** (Age of Empires II) · **Amber Sands** (Dune II) · **Metal Tide** (Total Annihilation : économie de flux, radar, récupération, avions, missiles nucléaires) |
| Conquête et garnisons | **Mushroom Clash** et **Shroom Wars** (Mushroom Wars 1–2) · **Spore Lanes** · **Spell Bunkers** (Bunker Wars) · **Border Rush** (State.io) · **Clan Lands** (Northgard) · **Flag Sectors** (Z) |
| Escouades, vagues, survie | **Hold the Line** (Company of Heroes) · **Last Colony** (They Are Billions) · **Lane Clash** (lane battler) |
| Économie et construction | **Hearth and Haul** (Knights and Merchants) · **Underlord** (Dungeon Keeper) |
| 2D et expériences | **Crystal Dunes** (tuiles, Dune II) · **Green Hills** (sprites 2D sur terrain 3D) · **Planets** (planètes sphériques et orbites) · **Wildfire** (champs : incendies et creep) |
| FPS | **Crossfire Arena** (5 contre 5) · **Breach Protocol** (manches tactiques) · **Last Survivor** (battle royale à 100 joueurs) · **Aim Lab** (stand de tir) |
| Course | **Oval Sprint** (course en tours contre trois bots) · **Road Circuit** (course sur une route en spline) |

---

## 🧩 Ce qu’il contient

<table>
<tr>
<td width="50%" valign="top">

**Gameplay**
- Simulation ECS en virgule fixe, replays, instantanés pour le rollback
- Modules de genre : RTS (économie, construction, armées, IA) et FPS (serveur autoritaire, grands mondes)
- 166 bibliothèques : déplacement, combat, armes, sens, dialogues, tours, cartes, puzzles, runs, rythme, production
- Recherche de chemin : A\*, HPA\*, flow fields, navmesh, ORCA/RVO2
- Terrain avec pentes et ligne de vue, cartes jusqu’à 2048², planètes sphériques
- Déclencheurs, Lua 5.4, modules C++ natifs

</td>
<td width="50%" valign="top">

**Graphismes et audio**
- RHI maison : Metal, GLES3 / WebGL2, GL 3.3, Vulkan (Windows / Linux / Android, en option)
- PBR, glTF/OBJ, animation squelettique et procédurale, câbles procéduraux, rendu des entités en hiérarchie, ciel physique, nuages volumétriques et rayons de soleil, brouillard volumétrique local en sphères/OBB avec dissipation à l’exécution
- Ombres, lumières dynamiques, nuit, post-traitement, Shader Graph
- Particules avec les modules du ParticleSystem d’Unity et importateur depuis Unity
- 2D : sprites, cartes de tuiles avec autotiling
- Audio : 3D, musique adaptative, compression par plateforme

</td>
</tr>
<tr>
<td valign="top">

**Outils**
- Éditeur à fenêtres ancrables façon Unity : scène, inspecteur, terrain, effets, éclairage, UI, partie de test et simulateur d’appareils
- `aiversemcp` — serveur MCP pour les agents — configuration PHYSIS des cartes, validation et Undo/Redo
- [PULSE](docs/pulse.md) — Repérer les images lentes par lieu, orientation de la caméra et événements
- Assistant **Créer un jeu**
- 343 compétences pour les agents et kits de genre avec listes de recette
- Importateurs de ressources de jeux classiques depuis votre propre copie

</td>
<td valign="top">

**Publication**
- `aiversebuild` : .app, Xcode, Gradle/APK, web, .exe
- Paquets de ressources `.rpak` (zstd), builds fractionnés et téléchargement de contenu
- Plugins de stores et de publicité
- Interface du jeu en HTML/CSS (RmlUi), localisation
- Multijoueur : UDP et WebSocket, serveur dédié, matchmaking Elo
- Bibliothèque méta et LiveOps

</td>
</tr>
</table>

---

## 🚀 Démarrage rapide

**1. Compiler le moteur** (macOS ; nécessite Xcode, Python 3 et CMake) :

```bash
./studio_mac.command                    # AIVERSE Studio, l'éditeur (requiert Xcode, CMake, Python 3, Node.js)
./studio_mac.command ~/.aiverse/packages/templates/mushrooms   # ...sur un autre projet
```

Windows : `studio_windows.cmd [project]` compile et ouvre `AiverseStudio.exe` (requiert Visual Studio 2022,
CMake, Python 3, Node.js ; fonctionne avec WebView2 Runtime et Vulkan).

`studio_mac.command` compile l'interface web et le Studio natif puis l'ouvre. Le moteur seul :
`cmake -S . -B build/mac -DCMAKE_BUILD_TYPE=Release && cmake --build build/mac -j 8`.

Sous Linux, HTML5 Studio utilise WebKitGTK 4.1 (2.40 ou plus récent), SQLite, X11 et Vulkan. Avec leurs paquets de développement, Node.js, Python 3, CMake et Ninja installés, compilez l’interface web avant de configurer Studio.

```bash
(cd apps/studio-web && npm install && npm run build)
cmake --preset linux-release -DAIVERSE_BUILD_STUDIO_HTML5=ON
cmake --build --preset linux-release --target aiverse_studio
./build/linux-release/apps/studio-native/AiverseStudio
```

Pour le moteur seul sous Linux : `cmake --preset linux-release -DAIVERSE_BUILD_STUDIO_HTML5=OFF` puis `cmake --build --preset linux-release`. La branche `builds` fournit aussi des outils précompilés. [Moteur et outils précompilés](docs/fr/overview.md#moteur-précompilé-branche-builds-et-aiversemcp-sans-compilateur)

**2. Créer un jeu.** Dans le hub, cliquez sur **Créer un jeu** ou créez un projet à partir d’un modèle. Vous
pouvez y jouer contre des bots tout de suite dans la fenêtre Game.

**3. Connecter un agent IA.** Le panneau **Agent** de Studio lance Claude Code directement sur le projet ouvert (chaque modification est une étape d’annulation). Pour connecter votre propre client, enregistrez `aiversemcp`. Pour Claude Code :

```bash
claude mcp add aiverse -- /path/to/aiversemcp --engine /path/to/AIVERSE
```

Ensuite, vous pouvez demander à l’agent par exemple : *« Fais un jeu de stratégie à la Northgard sur une
carte hivernale, vérifie l’équilibrage de trois factions avec des bots et compile une version web. »*

**4. Publier :**

```bash
./build/mac/aiversebuild --project "Mon jeu.aiverse" --target all   # macOS, iOS, Android, web, Windows
```

---

## 📊 État

Le moteur est en développement actif. Ce qui a été vérifié :

- ✅ **Linux** : client, éditeur, tests, parties entre bots ; sommes de contrôle identiques sur x64 et ARM64 ; le client sur Vulkan (Mesa lavapipe)
- ✅ **macOS / Metal** : compilation, tests, jeu ; `aiversebuild` → .app et un projet iOS avec build pour le simulateur
- ✅ **Web** : une partie tourne dans Chromium headless (WebGL2)
- ✅ **Windows** : .exe compilé en croisé avec MinGW, exécuté sous Wine
- 🛠 Des modèles pour les genres autres que RTS et FPS sont en préparation

Détails par sous-système dans
[Vérifié / non vérifié](docs/fr/overview.md#vérifié--non-vérifié).

---

## 📚 Documentation

Les documents de référence sont en anglais. La vue d’ensemble, l’assistant de création, la migration depuis Unity et les paquets de genre existent aussi en français.

| | |
|---|---|
| [**Vue d’ensemble complète**](docs/fr/overview.md) | tous les sous-systèmes, compilation, plateformes, CI, versions |
| [Format de jeu](docs/game-format.md) | `game.json`, `rules.json`, cartes et tous les blocs de données |
| [Paquets de genre](docs/mechanics-packages.md) · [Bibliothèques](docs/libraries.md) | des mécaniques pour tous les genres |
| [Assistant Créer un jeu](docs/fr/game-wizard.md) | comment une idée et des illustrations deviennent un projet fini |
| [Scripts](docs/scripting.md) · [Modules C++](docs/native-modules.md) | quand les données ne suffisent pas |
| [Terrain](docs/terrain.md) · [Planètes](docs/planets.md) · [Recherche de chemin](docs/nav.md) | monde et déplacement |
| [Particules](docs/particles.md) · [Modèles 3D](docs/models.md) · [Shader Graph](docs/shader-graph.md) | visuel |
| [Méta-jeu](docs/meta-game.md) · [LiveOps](docs/meta-liveops.md) · [Plugins](docs/plugins.md) | monétisation et stores |
| [FPS](docs/fps.md) · [Grands mondes](docs/large-worlds.md) | module FPS |
| [Héros en vue de dessus](docs/direct-control.md) · [Conduite](docs/driving.md) · [Trafic urbain](docs/traffic.md) | jeux de ville : voitures, feux, piétons, services, habitants avec un emploi |
| [AGENTS.md](AGENTS.md) | règles pour les agents qui modifient le moteur lui-même |
| [Using AIVERSE](docs/agents/using-aiverse.md) | utiliser le moteur depuis un autre projet : premiers pas, règles, recherche par intention |
| [Venir d’Unity](docs/fr/engine-import.md) | importer scènes, prefabs et ressources, puis porter la logique avec un agent |

## 📄 Licence

[MIT](LICENSE). Les bibliothèques tierces se trouvent dans `third_party/` avec leurs propres licences
(notamment MIT, MIT-0, BSD, ISC, zlib, OFL, CC0 et CC-BY). Les ressources originales des jeux commerciaux ne sont pas
incluses : les importateurs les lisent depuis votre propre copie.

Les builds incluent automatiquement `THIRD_PARTY_NOTICES.txt` ; le projet doit fournir les mentions des SDK externes (voir les [détails](docs/third-party-notices.md)).

- [TerraWeave Rocks](docs/terrain/rocks.md): Pierres, rochers, dalles et éclats décoratifs par graine ; export PBR partagé et trois LOD natifs (optionnel).

**Terra en premier :** [arbres natifs, herbe dense et workflows](docs/terrain/vegetation-authoring.md) ; génération personnalisée uniquement pour les capacités absentes de TerraWeave.

Caméras LENS : [création et MCP](skills/visuals/aiverse-lens/SKILL.md), [intégration native et capture](skills/visuals/aiverse-lens-native/SKILL.md).
