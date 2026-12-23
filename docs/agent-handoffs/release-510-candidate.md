# 5.1.0 candidate, 2026-12-23

- Code: main 27eb30dddd5991eacf1e304bf24ea97526675d11 (squash of the trees, the NEREID sea and the Release fix, version 5.1.0).
- CI 51199106380 at 61ca9c3d92 (same code): 15 of 15 jobs passed, with macOS, the iOS plugins, Windows and determinism across platforms.
- Release dry run 51206909426 (`publish=false`) at 27eb30dddd: every platform built, nothing published. All seven files opened in
  Actions run on this branch: no damaged entry, notices present, no local path in a built file, `scan-paths` ok. Names of folders found in
  packaged sources are made-up examples in tests, comments and notes. SHA-256 of the dry-run files:
  - engine windows 8158a252241deb63a9d5760e365ccfdae9470c70db6198cd690dba445e7ca263
  - engine macos 3a2af3fc61e40f7e10a8b087cb41f4a3e788daa3c6e5b75e8a7b643c2c83e7be
  - engine linux 7cbca2538cd301418967a8f731dee9704816c54c269c8aa4382f8b2c753a0c50
  - sample web 160f4552503cf1c2827423a2cb435088207675049339b6457f0637956b145df2
  - sample ios c2a57f8256a8c4ee2206db89f59ad6c4fb4832e808415e08fb9cbe041d9f2612
  - sample apk f95045ae951076fe62ce22193ea13e4f53b64dc03bc473b3fa07911459750d6a
  - sample aab d4a74277f7225322262a5309081438fddb9a3ff835bba222abf02ee1bba2ac80
- Mac quick passed at 969dc7ec02 (27eb30dddd with the fxBisect fix of main 2d2cccc4b): 1080 passed, 0 failed, 7 skipped
  (`docs/evidence/fxbisect-mac-quick-969dc7ec.json`). The packages were built without that fix: a header function nothing calls.
- Main CI 51205196761 at 27eb30dddd: 14 of 15 jobs passed. Windows: 1088 tests, none failed (17 skipped), then the packaged Studio
  acceptance timed out in its first case: no plugin state arrived from the page in 70 s (usually under half a second).
- Main CI 51237294425 at 2d2cccc4b, cancelled later: Linux arm64 failed `world_persistence_mcp_stdio` once. After the primary was
  killed the standby exited too, and the failover did not finish in 15 s. The test passed on every platform at 27eb30dddd.
- Main 27acedc39 repairs the Studio acceptance harness (hosted Windows machines have no GPU and answer late). CI 51313926704:
  15 of 15 jobs passed. Windows ran every CTest case and the packaged Studio acceptance.
- Main 7af60402c: the five web demos of this version are 3D scenes drawn by the engine (`engine-3d-demos.md`). Published on gh-pages 118446991.
- The owner approved the release on 2026-12-23 on the condition that the Windows check passes. It passed at 27acedc39.
- This branch holds the release commit: `releases.json` entry, README badges, release contract, next version 5.2.0.
  The tag goes on the commit that lands it.
- `video-mocap` (MIMIC) moved to 5.2.0 by the owner's choice: the camera check is their own and has not been done.
- Difference between the tested 27acedc39 and the tag: the demos, their tests, one header of the grown trees (20 Terra tests passed on
  Linux) and release texts. Main CI 51325671417 covers it after the tag, and the Release workflow builds every package again.
