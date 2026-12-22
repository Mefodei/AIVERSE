# Third QA wave for 5.1.0

Tested 66098cc11b5ed69143f7f23f7314ecb31dd6314d. Changes since that
candidate are confined to reports, manifests and release preparation.

## Integrated stages

- 7cee1a3b7706ea311f46d058187627e6b04d68cd combines the [publication plan](release-510-publication.md),
  draft and public asset audit. 33 files matched. No upload or tag.
- 31b26ab8fb902c6eb249f699959ac040246693fd refreshes 13 network manifests.
  [Network checks](network-510-recheck.md) include 11 CTests, 29 Node tests
  and three isolated handoffs after one unexplained 15 s timeout. Keep
  monitoring under load. This run did not remeasure graphical recovery time.
- c86e911f78e95594ae8a467185c8e9656dbff20b adds [native Studio evidence](studio-vertex-import-510.md).
  The panels persisted the vertex budget and import declarations across
  restart. GLB, PLY and SPZ fixtures were synthetic. No authorized real
  FLiTo export or model execution was available.
- b741a7f7697007b4c63c334793b817632e02dd7b refreshes nine manifests under
  docs/features using the six reports below. Original reports remain archived.

## Reproduction and limits

Use the argv in each report with Q set to the Mac quick build, B to
the Metal Studio build with bundled web assets and N to the physics
build. All three are reusable build directories on the build volume.
Q corresponds to e0776f72f0c9733a4724962c5f1ee8e8835b9aaa with identical
apps, engine, tests and tools. B used e2cb62dfcb65a730a1d382808a97c5ca3a743f6a
with matching native sources. N at 967ea1b8ca5cec5bfc0a7b5ae6d872ce947a7590
matches physics and forest code but predates the light bake fix. Studio
light coverage therefore uses B. These are incremental tests.

- [Combined](../evidence/qa3-combined-66098cc11b.json) ran eight core
  and three Studio tests, checked packaged web markers, native portrait,
  license rejection in CLI and MCP, and a legacy project estimate.
- [Ecology](../evidence/qa3-eco-66098cc11b.json) ran GameCore, forest
  visual fixture, authoring, history, photo foliage and Studio session.
  The first report write ran out of space. The full repeat succeeded.
- [Platform logs](../evidence/qa3-platform-66098cc11b.json) rechecked
  19 exact passes per job across five jobs on 773b14710f. The source
  comparison covers the engine, libraries and relevant ecology tests.
  This is historical desktop evidence. The new benchmark and Metal
  fixture are covered separately in [wave two](qa-wave-two-510.md).
- [Sprite](../evidence/qa3-sprite-66098cc11b.json) repeated UI MCP,
  nine CTests, CPU and Metal checks and the CCD guard benchmark.
  The first Studio session timed out waiting for its local agent.
  The repeat isolated shell startup and cleared TMPDIR without changing
  timeouts. Guard p95 was 1.471 ms holding and 2.964 ms continuing.
- [MIMIC](../evidence/qa3-mimic-66098cc11b.json) used the documented
  [ASL recording](../video-mocap.md) under Q/qa3fixtures with the
  hand-env Python environment. Reference and fresh MediaPipe decode
  each passed 325 frames. Median difference was 0.128 mm against the
  reference. Physical camera acceptance remains manual.
- [Compute and Studio](../evidence/qa3-vivid-66098cc11b.json) passed
  eight CTests, portrait and cook MCP, TypeScript, dock and flag checks.
  This report is used by VIVID and external import.

See the [acceptance inventory](release-510-acceptance.md) for the next
steps. Repeat merged-tree Mac quick before main. No new quick run for
this documentation stage. No release authorization.
