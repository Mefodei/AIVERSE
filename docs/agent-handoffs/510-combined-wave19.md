# AIVERSE 5.1.0 integration · 2026-12-20

Integration branch codex/aiv510-wave19-combined started at 1ef5e0c06f49e6ecb0e70dfe10acc8dee63ded44.
Each stage preserves its source branch history.

- c5afd51541 integrated [durable Online recovery](multiplayer-wave-nineteen.md) from ca2e1474666c3050db981713c4d7cf743ebec515.
- 304b5e7eef integrated [VIVID body controls](vivid-humanoit.md) from 03d5e900f8fdbe8ee76d28b404f9c21105b84105.
- b3cad34bb6 integrated [asset declarations and authorized export intake](flito-license.md) from 4e1e9056ee4a01c88de9b866aeaff7fe7c54053b.
- 1f36f17e21 integrated [planet resource and map lights](ecs-planet-surface-lights.md) from 472e2eb060987a52e06881ada5188b0323787d88.
- 68ef07ad933dbb866bc4c2b35881e38140182579 refreshed docs/devlog/live/site.json and replaced deprecated UTF-8 conversion in engine/data/AssetLicenses.h with coverage in tests/asset_license_import.py.

[Combined verification](../evidence/combined-510-68ef07ad93.json) passed 11 Mac CTest cases, the native portrait and asset audit operations, a Release web estimate with and without a denied resource, and packaged frontend checks. Built both client targets, standalone MCP, aiversebuild and Studio. Studio compiler warnings included existing WebKit process pool deprecations and an unused lambda capture. TypeScript, Vite, 29 Node tests and site check passed. The [licence panel](../evidence/combined-510-licences.png) was rendered in Chromium with mock bridge data. The [recovery panel](../evidence/multiplayer-wave-nineteen-studio.png) also used a fixture. The backend tests used live local processes.

Remaining work includes validating the installed character editor visually, further Humanoit tools, large scenes, deployed networks, cross-platform builds and final release gates. External file intake checks container headers and declarations. No FLiTo generation or model weights were included. See the [Apple model terms](https://github.com/apple-aiml-research/ml-flito/blob/main/LICENSE_MODEL). Use only independently authorized assets. Restart recovery assumes one trusted Online database, synchronized clocks and a spare.

Next run the full merged-tree Mac quick gate before main and complete the remaining release and publication checks. The already released 5.0.0 site is published separately from main.
