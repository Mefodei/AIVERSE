# NEREID spectral sea, 2026-12-22

Branch `feature/aiv661_nereid_spectral_sea` from `5.1.0` at 339f4f4909. Guide: `docs/nereid/spectral-sea.md`.

**Why.** The project owner asked for the sea of the GENESIS planet viewer inside the engine, so that NEREID draws the same water:
wind waves of every length instead of six sines, surf, the view from under water.

**What.** `"waves": {"mode": "spectral"}` on the one `infinite` body of a world. `NereidSea` is the picture and knows no scene;
`NereidSeaScene` hosts it for `Renderer3D`; `WorldScene` and `GameView` call it. Scenes without the key take the same path as
before. The viewer keeps a thin layer over `NereidSea`, so there is one sea to repair.

**Decisions.**

- Presentation only. Buoyancy stays on `WaterWaveComponent`; `heightAt` is for cameras, spray and sound.
- One GLSL body per shader, rewritten for Metal by `PortableShader.h`, instead of a second copy by hand.
- The spectral body gives `NereidUnderwaterView` no absorption: the sea draws the water before the eye itself.
- The transform goes four points at a time, and the small levels come from a sheet of an eighth: half the passes of the first cut.

**Traps found.**

- Vulkan binds a declaration, not a name: `sampler2D tex0,tex1;` shares one binding. `portableGlsl` splits such lists.
- A fragment `in` must be told from an `out` by its own word, not by the stage. Metal compiles the mistake and draws white water;
  `ecs_nereid_spectral_sea_test` now looks for the copy of the inputs.

**Open.** Phones are not measured. Wakes and rings of `NereidRippleField`, authored water colours and currents are not drawn on
this sea. No lakes or rivers.

**Checks.** See `docs/features/nereid-spectral-sea.json` and the numbers below.
- Metal, M3 Ultra, arm64 Release at 3fe7edcb9d: `nereid_sea_renderer` and `ecs_nereid_spectral_sea_test` passed; stills from the
  beach, from above and from under water looked at; best frame 4.0 to 4.8 ms (the machine was shared) against 1.3 to 1.6 ms with the wave mesh.
- Linux: GLES 3.2 and Vulkan on software rasterisers, with the earlier NEREID tests: `docs/evidence/nereid-spectral-sea-linux-20261222-3.json`.
- Linux, whole CTest at 3fe7edcb9d (gcc 13, Release): see the pull request; `aiverse_net_tests` needs IPv6, which that machine lacks.

**After PR 663.** ceac801f8d: where the heights the host gives show no water up to the horizon of a kilometre, the sea neither moves its
waves nor draws. `nereid_sea_renderer` checks it. Settling and the bed survey now go before the waves, the pictures are the same.
