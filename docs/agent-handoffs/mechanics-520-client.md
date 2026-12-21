# Workshop client · 5.2.0

Branch feature/aiv520_client from 3ee970e7961915f8d09af0f502026dc990da0c17. Continuing the existing gameplay area. Integrate the native scene projection, viewer scopes, action inputs and prediction recovery for the eleven mechanics. Check the real Mac client and the separate command, render and network fixtures. Keep the public site and main at their existing release.

## Plan Workshop scene, control and network checks · a6628b548ac7a8c969b45fef28f6f264faaeccb4

Updated the gameplay roadmap, eleven manifests and delivery log. Structural checks passed on all eleven. Next wire viewer-scoped native presentation and verify mixed matches.

## Show Workshop mechanics in GameView and exercise InputFlow and match rollback · 2e359783e38f0fb6b624f1c601903c24dc119b6f

Integrated time 60af86e260 (handoff 502d2fe838), input 65f88a7ce0 (e6a7d1aee2) and network a6965e1d3e (35e5841fc5) over 3ee970e796. See docs/agent-handoffs/{time,input,network}-client-520.md for source checks.

- engine/game/Native*, engine/view/game/{GameView,GameViewDraw}.cpp, ScenePoseLift.h, libraries/include/aiverselib/mechanics/project/{ProjectMechanics,ProjectView,TimeView}.h. Typed viewer-only scene bodies use existing model types. GameCore keeps sole authority. No NativeStore in the typed-only case. Two bounded lists with at most 128 entries each. Existing fog filtering still applies.
- examples/native/mechanics520/{game.json,rules.json,models,README.md} and tests/libraries/mechanics520_capture.py. Three real Mac Metal frames in docs/evidence/mechanics-520-client/{idle,active,shadow}.png. A temporary view script issued commands, without physical input. The first active frame exposed stale height on reusing an anonymous row. Both portals now keep the crossbars at the correct heights. OCR found no private markers. PNG pixels compared byte for byte with the client captures.
- apps/client/{ClientInputRouting,GameClient,ScriptCommandInput}.h, ClientScriptCmd.cpp and GameClientInput.cpp route card shortcuts and pointer confirmation through InputFlow. engine/game/ScriptCommandWire.h and ScriptCommands.cpp share point packing between Lua and the HUD. Removed two redundant bridge calls from tools/numeric/numeric_mode_debt.json.
- CMakeLists.txt, tests/libraries/{TimeView.cpp,mechanics520_*_tests.cpp}. Initial integration issues included the missing platform entry point, a separate library-only target outside this build, and a stale link during the point codec change. Rebuilt with aiverseMain and the shared codec. The first scene assertions missed the third pole on the portal and tried to pin an already occupied runner. The test now checks each receipt and releases the magnet before requesting the pin. The native client built, the individual scene check passed, and both snapshot modes confirmed 6001 ticks, 19 cards, five denials, 755 duplicate batches and nine rollbacks (34 resimulated ticks). Final hash 6100ea97512df271. Separate headless replay matched 160/160 checkpoints on 27 commands.
- docs/gameplay/mechanics-5.2.md, docs/native-modules.md, docs/compute-gpu.md, engine/compute/ComputeTwinCatalog.h, docs/features and related handoffs document this development checkpoint. Numeric, privacy and eleven structural checks passed.

Next run the clean combined test matrix and record provenance. Physical touch, end-to-end HUD picking, remote server reconnect, non-Mac coverage and release acceptance remain open.

## Record Workshop client and deterministic match checks · 0119779ea9a254b455e6b3306610552cd90994ac

Tested clean tree cae284ec7f72d5c0ec9e9e446be1074872b6159e with the code from 2e359783e38f0fb6b624f1c601903c24dc119b6f. docs/evidence/mechanics-520-client.json and mechanics-520-client.log.txt cover the native client build and 15/15 selected CTests on arm64 Mac Fixed Debug. The input fixture accepted 19 cards in two runs. Each loopback mode agreed with the reference through 6001 confirmed ticks, 755 duplicate batches and nine rollbacks. The headless replay matched all 160 checkpoints. ECS, layers, genre registry, skills, GPU twin catalog, numeric mode, site and catalogs passed. Updated the eleven docs/features manifests. See examples/native/mechanics520/README.md for the three scene captures and steps.

Next squash this checkpoint to 5.2.0 and verify its tree. Still pending are physical device and HUD interaction checks, network server/reconnect, other platforms and full release gates. This is a development branch checkpoint.
