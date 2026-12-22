# Studio vertex budget and external import checks, 2026-12-22

Tested 66098cc11b5ed69143f7f23f7314ecb31dd6314d on codex/qa-host-panels-510.
[Command](../evidence/studio-vertex-import-510.json) and
[results](../evidence/studio-vertex-import-510.log.txt). The first three
digests identify the native macOS Studio, aiversemcp and splatconv binaries
in that order. Reused the existing Studio and MCP build. The associated
checkout e2cb62dfcb had identical apps, engine and tools/models sources.
No clean binary rebuild or independent converter revision check in this run.

Set ST to the Studio executable, MCP to aiversemcp, CONV to splatconv and
Q and TMPDIR to private scratch space. The full fixture and runner are embedded in the report argv. Rerun that
command from a clean checkout after reviewing the recorded arguments. The test
uses the existing isolated reviewer plugin in a native WebView. It activates
real widgets, without physical device mappings. The first attempt waited
for a single dismissal and timed out. The tour and migration prompt appear
sequentially. The final test dismisses them through their ordinary buttons
and confirms no open modal before collecting native window captures.
Only cropped panel regions are retained. The final two log digests are
the [geometry](../evidence/studio-vertex-import-510-static_geometry.png)
and [Build](../evidence/studio-vertex-import-510-build.png) PNGs.

Registry audit found 751 operations with both features registered. The
standalone STRATA cook and reopen check passed. The linked Studio test
rejected a 1025 MiB budget, preserved the 24 MiB setting, changed it to
16 MiB through Static Geometry and selected LOD for Gallery. It checked the
native operation readback, file bytes and compact archive after restarting
Studio with a clean profile on the same disposable project. These are
immediate file operations without a scene edit undo command.

The importer rejected each fixture without acknowledgement. With fixture-only
declarations, the GLB, PLY and SPZ bytes survived import. The linked MCP
host found Vase in the triangle model and one point in each scan. Build's
Check declarations control reported three assets and a successful metadata
check in both sessions. The ledger bytes did not change. No real FLiTo
export or authorization was available. No weights, inference, production
grant or publication were tested. The check covers the supported external
file workflow on synthetic data only.

The standalone runner was first validated on 79e886f669, then repeated
verbatim in the recorded command on the candidate. Existing platform and
rendering test reports remain in both manifests. The older shared FLiTo
compute report needs a separate refresh after the CMake change. The new shared Studio report covers this change. It does not rerun
Windows, Linux or Android. Review publication and full Mac quick on integration.
