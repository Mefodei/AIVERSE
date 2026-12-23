# NEREID spectral sea: wind waves, surf and the view from under water (2026-12-22)

Opt-in for one `shape: "infinite"` body per world. Presentation only: no ECS, save, checksum or sampling change. A scene that
does not ask for it draws the same wave mesh with the same six sines as before.

```json
{"id": 1, "kind": "ocean", "shape": "infinite", "surfaceY": 0, "bottomY": -200,
 "waves": {"mode": "spectral", "wind": 9, "direction": 30, "swell": 1, "clarity": 0.8, "gravity": 9.81, "seed": 1}}
```

| Key | Range | Meaning |
| --- | --- | --- |
| `mode` | `sines`, `spectral` | `sines` is the wave mesh, the default |
| `wind` | 0..40 m/s, 7 | mean wind; 0 is a mirror |
| `direction` | degrees, 0 | where it blows to: 0 along +X, 90 along +Z |
| `swell` | 0..2, 1 | share of the long waves from far storms |
| `clarity` | 0..1 | 0 green coastal water, 1 blue ocean; left out: by the depth |
| `gravity` | 0.1..40 m/s2, 9.81 | low gravity: long slow waves |
| `seed` | integer, 1 | another sea of the same kind |

## What is drawn

- **Waves.** Spectrum of Elfouhaily et al. (1997) and a swell, summed by an FFT on the GPU in five bands from 2.3 km to 1 cm.
  Every band always moves; one shows when its waves are wider than a pixel, until then the light sees it as roughness. So
  coming closer only adds. The sea repeats after 1024 s.
- **Shore.** Water stands wherever the ground lies below the sea, to the pixel. Waves lose height over a shoal, surf runs up
  the beach. The bed is seen bent and absorbed colour by colour, with the light the waves gather on it.
- **Light.** Mirror of the scene's sky (fog colour to zenith, `Lighting`), glitter of the sun from slopes too small to see,
  foam on steep crests and in the surf.
- **Under water.** The surface from below with the round window of the sky, daylight that fades with depth, haze of the water.
  `NereidUnderwaterView` of such a body has no absorption and no blend: PRISMA must not dim the water twice.

## Parts

| File | Job |
| --- | --- |
| `engine/render/NereidSeaWaves.h` | spectrum, transform, sheets of displacement and slope, `SeaWaves::glsl()` for other shaders |
| `engine/render/NereidSeaHeight.h` | the largest of the same waves summed on the CPU, for what rides on them (SSE/AVX2/NEON by `Simd.h`, same bits) |
| `engine/render/NereidSea.h` | the picture: grid, shore, light, under water. Knows no scene: `SeaHost` gives air, depth mapping, ground heights |
| `engine/world/NereidSeaScene.h` | host for `Renderer3D`: camera, `Lighting`, the opaque picture and its depth |
| `engine/render/PortableShader.h` | one GLSL body for GLES, WebGL, Vulkan and WebGPU, rewritten to MSL for Metal |

`WorldScene` draws it by itself. Ground heights for the shoal come from the procedural forest terrain or from
`WorldScene::setNereidSeaBed(x, z, step)`; without them depth is read from the picture, then waves in the shallows keep their
height. `GameView` (games with a height map) uses the map's ground.

A host with its own renderer and depth, or a planet seen from orbit, uses `NereidSea` directly: `SeaModel` takes a radius, and
without `ownWind` trade winds, westerlies and polar winds follow the latitude. A sheet of the ground (colour, height over the
sea) instead of the picture works at any distance. Things that swim in it take `NereidSea::optics()` for the same light.
`NereidSea::thin(1)` makes the water thin and lit from above, to show a whole wreck: a drawing, not the sea as it is, so say so
beside the picture. `litDepth()` is then the depth whose light is drawn, `depth()` stays the true one.
Where land reaches past the horizon the sea neither moves its waves nor draws, provided the host gives heights of the ground.

`NereidSeaScene::heightAt(x, z)` is for cameras, spray and sound. **Buoyancy still rides the ECS waves** (`WaterWaveComponent`),
floats of the GPU never enter the simulation.

## Limits

- One sea per world, `infinite` only. Lakes and rivers keep the mesh.
- Wakes and rings of `NereidRippleField` are not drawn on it, nor `style` colours, ripple tiles and tides other than the lift.
- An orthographic camera and a renderer that takes no opaque picture fall back to the wave mesh.
- Breakers do not curl over. Currents do not bend the waves.
- WebGPU: a game's WGSL pack must be recorded again after the switch, else the page goes back to WebGL2.
- Phones (`isWeakMobileGpu`): 128 points a band instead of 256, half the sectors, the transform every second frame. Not measured
  on a device yet.

## Speed

M3 Ultra, Metal, Release, 2560x1440, HDR, `--bench 2560 1440 200` twice, whole frame with the wait for the GPU, best frame (the
machine was shared, means are not usable): no sea 0.9 ms, wave mesh 1.3 to 1.6 ms, spectral sea 4.0 to 4.5 ms, under water 3.9 to
4.8 ms; with the waves held still 2.5 to 2.8 ms, so the transform takes about 1.6 ms. CPU share 0.4 to 0.5 ms.

## Checks

- `ecs_nereid_spectral_sea_test`: shader rewriter, SIMD bits, manifest, one owner of the water before the eye.
- `nereid_sea_renderer` (Vulkan on Linux, Metal on macOS), `nereid_sea_gles` (`AIVERSE_GLES_CAPTURE_GPU_TESTS`): whole
  `Renderer3D` frames in LDR and HDR over a beach, from above and under water, CPU heights against the sheets of the GPU
  (tolerance 0.15 m, measured 0.096 m), the wave mesh still drawn when not asked. `--still` writes a frame, `--bench` times it.
