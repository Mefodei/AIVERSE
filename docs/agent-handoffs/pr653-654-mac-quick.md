# PR 653 and 654 combined Mac verification

Branch codex/pr653-654-51 based on b0723e838a0060c29691a10ad2c9c2a37d8172ea.
Clean tested commit bac7490bb1b3de936bf56eddda665af116171848.
This handoff is a documentation-only follow-up.

First quick run started at 32face5ac6. Of 1044 tests, 1034 passed,
seven skipped, online_backend and compute_twin_catalog failed and
sun_vsm_renderer_casters_metal exceeded 180 seconds. See
[pool recovery](pr653-654-worker-recovery.md), [hand input](pr654-hand-catalog.md)
and [catalog consumers](pr654-catalog-consumers.md). The three standalone
repeats passed in 55.33, 0.97 and 104.39 seconds respectively. The cause
of the original Metal timeout remains unconfirmed. No timeout changed.

Full clean candidate repeat on Mac arm64 used the existing Debug tree.

```sh
./run-tests.sh --quick --build-dir "$BUILD_ROOT" --jobs 7 --ctest-jobs 4 --debug-info none
```

Exit 0. CTest took 1436.91 seconds. 1037 passed, zero failed, seven skipped.
online_backend passed in 61.45 seconds, compute_twin_catalog in 0.42 seconds
and sun_vsm_renderer_casters_metal in 82.43 seconds.
The skipped tests were video_clip_ops, museum_range_assets,
material_technique_frame, model_triplanar_frame, prisma_compositor_metal,
quake3_bsp_frame and lens_metal_frame. No coverage claimed for those tests.

The six changed manifests passed structural validation. Strict compliance
still requires platform verification for feature-gate and video-mocap,
plus publishing evidence for video-mocap and multiplayer-wave-eleven.
See [recorded hand scope](pr653-654-recorded-hand.md). Complete these checks
and rerun compliance before squash. Revalidate any new integration tree.
No changes to main, release tags or public deployment.
