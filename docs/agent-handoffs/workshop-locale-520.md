# Workshop command localization · 5.2.0

## Delivery plan

Base `3c3272df409baab18add0cabddad1b748dc05a0f`. The client displayed English card names in both the HUD grid and the targeting hint even after switching to Russian. The game language tables did not include command labels.

Use the existing extractor, language catalog and HUD. Give command labels their own key namespace. Check explicit references, untranslated fallback and a shared identifier with an ability. Translate every Workshop card, type, player and map name. Exercise the English and Russian HUDs with the same mouse and touch event sequences. Keep command definitions, indices, default arguments and game state unchanged.

## Localize cards and targeting prompts · d4d0c880a1f86206e6ca577d8cb04ef8400e90ad

`engine/i18n/SourceStrings.h` and `SourceStrings.cpp` share the key format `scriptCommand.<id>` with `apps/client/ClientScriptCmd.cpp`. One display helper handles the card and the active target prompt. Explicit `@key` and `@@literal` labels use the existing localization resolver. The simulation keeps the source label, index, input defaults and payload. The example changes only `game.json`, `lang/ru.json` and its README. Test paths are `tests/i18n/i18n_text_tests.cpp`, `tests/render/mechanics520_controls_frame.cpp` and `CMakeLists.txt`. The eleven gameplay manifests, `docs/localization.md` and `docs/gameplay/mechanics-5.2.md` track delivery.

Apple Clang arm64 syntax checks passed for all four changed C++ translation units. Isolated objects for the extractor, CLI and text test linked against compatible Debug engine libraries. The [recorded command](../evidence/workshop-locale-520.json) uses `TEXT_TEST` for the text test and `I18N` for the CLI. [Results](../evidence/workshop-locale-520.log.txt) include 43/43 strings translated, zero missing strings and zero Workshop warnings from the table check. The extractor tested a duplicate identifier across distinct key namespaces, ID fallback, explicit and escaped labels, and malformed input. The CLI also accepted five other projects with script commands. The separate `fonts --lang ru` check failed on U+2212 in the engine's `net.rating_down` only. No Workshop strings use that character.

The integrator ran `ctest -R '^(i18n_text|client_controls_frame|mechanics520_hud_.*)$'` on `d4ac14abdcd576e6a93e2a42358284738799cead`. All six tests passed. This includes the real Metal client in English and Russian for both mouse and touch. Each Workshop run checks 20 accepted commands across 19 buttons, the active target hints, duplicate clicks and cancellation.

Standalone Metal QA used the same integrated client and this branch's example. In the first timed captures some frames still showed asset loading. Repeated with `AIVERSE_BACKGROUND=1`, `AIVERSE_NO_FOCUS=1`, `AIVERSE_EAGER_LOADING=1`, `AIVERSE_EXIT_AFTER_FRAMES=42`, `AIVERSE_UI_TEXT_REPORT` and `--map 0 --lang ru`. A temporary copy used `view.select` and read the actual RmlUi labels. The runner prompt was activated by a RmlUi mouse click. Observed the five selectable type names, both player names, all 19 commands and the translated active prompt. The text reports contained no overflows in six 1024 × 640 frames or the 1440 × 880 prompt frame. All four buttons flagged by the static width comparison fit. At 1024 pixels the translucent prompt background darkens the left edge of the score panel, with no text collision. At 1440 pixels the panels are separate.

[Runner and prompt](../evidence/mechanics-520-client/ru-hint.png) · [Stand](../evidence/mechanics-520-client/ru-stand.png) · [Panel](../evidence/mechanics-520-client/ru-portal.png) · [Witness](../evidence/mechanics-520-client/ru-witness.png)

Next verify the layout on physical phones and rerun the merged-tree Mac gate before release. The native touch test used normalized events. Physical touch devices were outside this check.
