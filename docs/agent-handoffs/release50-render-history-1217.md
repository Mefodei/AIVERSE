# Release 5.0 • Renderer3D and ECS history, 2026-12-17

The clean feature checkout fast-forwarded to `b65f633f9d427d448c554719aad75806de8f88d0`. Shared Mac sources `e07795a57eee85dcbd1b1ee90e687f02a49705e6` differ only in documents. No concurrent feature checkout owned these reports. The separate #645 change to SpatialSimd.h is outside the tested tree. No engine, test source, policy, CI or site publication changes.

## Reproducible records

The four JSON files under `docs/evidence/` contain the commands and hashes of their sibling logs. They cover one code revision with only evidence commits in between.

| Commit | Report | Scope |
| --- | --- | --- |
| `f6cd95ed070e58461ce2f5f7eec806719b9db21a` | `release50-render-history-cpu-1217` | Material tables, RT contracts, CPU device and AO layout, E7 controls and ownership checks |
| `a3ab584136e4dacdeb56f89967b1cdf6159b09f4` | `release50-render-history-metal-1217` | Seven registered Mac tests, original five repeated, procedural reflections |
| `faa13298c7e5c7c585af8a3089cdd2d9a54384c8` | `release50-selection-control-1217` | Byte comparisons and architecture boundary |
| `57f536dcc77b916dcf0583b2230bfd52fc28c2f2` | `release50-render-history-ecs-1217` | Linked GameView, two direct regressions and complete deferred loading |

To reproduce, use the matching read-only Mac CMake build as `$B`, an empty directory on the build volume as `$R`, and the retained E7 controls as `$GOLD`. The latter contains the original raw capture and four origwalk PNGs, motion/fresh-base outputs and the history-main control and old-new fixture sources. The replay verifies their hashes, checks source compatibility and linked object timestamps, and writes its CTest registration and outputs separately. From the last report commit run each stem above as `$ID` in order

```sh
python3.12 -B -c 'import json,subprocess,sys; subprocess.run(json.load(open("docs/evidence/"+sys.argv[1]+".json"))["argv"],check=True)' "$ID"
```

## Results

The arm64 material table fixture passed. The x86_64 RT scene contract passed all 144 checks, including nine refits in eight changed frames. CPU device, deform visibility caster, hybrid AO layout, additive blend, Metal window and outline tests passed with no skips. The five tests from the earlier renderer handoff also passed on repeat.

The temporary renderbench linked current client runtime, splash and atlas against the unmodified benchmark entry point. The initial standalone link lacked the atlas dependency. Its unused camera argument warning in the focused configuration is unchanged. The built-in 640 × 360 procedural scene ran 24 warmup and three measured frames in off, SSR, hybrid and full modes. Both Metal RT modes traced with temporal accumulation, six TLAS instances and six cached BLAS. The four recorded image hashes are distinct. These short runs establish functionality only. Throughput and dynamic-scene visual quality remain outside their scope. Vulkan, hardware beyond this Mac and other platforms were not rerun.

The 12 offscreen color/depth pairs at 96 × 96 and 128 × 128 matched the archived 1,622,016 bytes exactly. The first x86_64 window comparison to archived arm64 output failed. The four 960 × 640 images differ by 30, 30, 24 and 24 channel values respectively, each by one. The velocity payload differs in 1,695 of 4,915,200 bytes. These two builds do not have cross-architecture byte parity.

For a matched x86_64 comparison the control compiler overlay restored only Renderer3D.h, Renderer3DMotion.cpp and Renderer3DSurfaces.cpp from `cd91855d00`. These are the renderer files changed by E7.4. The overlay retained the present test and the same libraries and flags. Rebuilt all 30 translation units that depend on the renderer header and verified that the two motion objects use different symbols. Against this control the four window captures and complete velocity payload match **byte for byte**. Both show 28,819 moving skinned pixels. Outline counts are 4,174 and 3,580. No tolerance, production or baseline edits.

The appearance control passed 20,000 operations on 320 identities against three independent maps. Replayed 64,000 hierarchy lookups and 41,753 exact matrix comparisons against `7bb8b32fd5`, plus seven prediction/correction checks. The production test executable exercised six upgrade checks and 128 parent-frame assertions. Full deferred loading passed collector, animation, generation, snapshot lifetime and rollback checks. The ECS audit reported 69 known debt entries in five files and none new. Layers, genre registry and local site validation passed.

Updated only stale active references in `docs/features/` for particle-display-blending, rt-accel, rt-dynamic-geometry, rt-reflections and renderer3d-selection-pass. Prior historical results remain linked. The rt-materials-gbuffer active report was already current after #643 and remains unchanged. Recheck the combined tree after integration and repeat on native arm64 before claiming cross-build pixel equivalence.
