# FLiTo and asset licences · 5.1.0

4f8c985d504ba97fd26fc8891a0d1405013538a0 registers docs/features/{asset-license-ledger,flito-image-to-3d}.json, docs/agents/feature-policy.json and docs/devlog/systems.json on codex/aiv510-flito. Staged diff passed. Apple LICENSE_MODEL excludes product development. Next implement offline intake of separately authorized exports and project licence checks.

3ec41dc17d4769ebbda586f5215d732afc3d93d7 implements engine/data/AssetLicenses.h, tools/aiversebuild/main.cpp, apps/editor/core/NativeBuildOps.cpp, apps/studio-native/StudioTools.h, apps/studio-web/src/panels/BuildPanel.tsx, tools/models/flito_import.py and tests/asset_license_*. Clang syntax checks of packager and NativeBuildOps passed with cached build flags and the packager source version define. Initial isolated TypeScript check found an invalid alert tone and missing generated type-blocks dependency. Corrected both and tsc --noEmit passed. [Recorded native and Python fixture](../evidence/asset-license-ledger-3ec41dc17d.json) passed on macOS, with legacy, advisory, denial, separate grant, digest and container header cases. No model or weights were loaded. No end-to-end rendering, packaged release or live MCP test. Next document workflow and inspect manifests.

8c3cadf05000cfbb040c49e6d9122beb591eb11c registers CMakeLists.txt asset_license_import, engine/compute/ComputeTwinCatalog.h, docs/asset-licenses.md, skills/visuals/aiverse-modeling and skills/workflow/aiverse-release-build. Digest streaming in tools/models/flito_import.py works without Python 3.11-specific helpers. [Native fixture rerun](../evidence/asset-license-ledger-8c3cadf050.json) and skills catalog passed. CMake target not built via CTest here. Twin audit flagged existing Online.cpp and BattleControl.cpp exemptions, reported to integrator. Feature readiness pending live Studio/MCP, platform and publication evidence, authorization for direct FLiTo use and actual generation. Next run the new CTest on the integrated tree and verify the Build panel against a release package.

## Embedded geometry intake

70b1122bcbcde887ea83a3839e379f020ac66ed2 on codex/flito51-finish from b0723e838a0060c29691a10ad2c9c2a37d8172ea.
Updated tools/models/flito_import.py, tests/asset_license_import.py, docs/asset-licenses.md,
docs/devlog/systems.json and docs/features/flito-image-to-3d.json.
Checked [official weights](https://huggingface.co/apple/FLiTo) and
[model terms](https://github.com/apple-aiml-research/ml-flito/blob/main/LICENSE_MODEL).
Product inference still requires separate permission. No weights fetched.
The importer requires an embedded POSITION buffer. Sparse-only or compressed-only
geometry without this buffer requires conversion before intake. The engine still owns decoding.

macOS clang++ C++20 built tests/asset_license_audit.cpp with engine/core/Fixed.cpp
and engine/data/Json.cpp. Python 3.12 tests/asset_license_import.py with that binary
passed the triangle fixture and seven refusal cases with no asset, ledger or lock left.
Manifest structure and git diff --check passed. Mac quick, Studio and full render acceptance
remain pending for integration. Next verify actual authorized exports in the model viewer.

## Native scan check for authorized exports

Owner confirmed that 5.1 covers authorized exports only. No model execution or weights. Require the engine decoder before committing a scan and exercise the project ledger and model readers in a fresh Workspace.

Verified 541e63c23e046f90b54711d6021707f23f0524f9 on codex/flito51-finish.
[Mac report](../evidence/flito-native-541e63c23e.json) used cached arm64
splatconv, aiverse_asset_license_audit and aiversemcp from the main build.
tools/models/flito_import.py decoded staged scans. tests/asset_license_import.py
exercised the ledger, both readers, the named GLB mesh, incomplete scans,
unavailable converter and duplicate paths. Native registry and skills passed.
CMakeLists.txt registers asset_license_import and asset_license_workspace.
Tests used constructed data. No licensed customer export, external weights,
visible Studio or cross-platform run. The catalog command is catalog.py check.
Next run CTest on the combined tree and inspect the Studio viewer with a
cleared scan. Keep platform, large-file, Studio and publication checks open.

## Large synthetic import and linked Studio

6ef37b58b2ea5d858ad2d43126d12d9aa2e9c66e records the CLI performance check on
c142601f1a in docs/features/flito-image-to-3d.json and
docs/evidence/flito-glb-perf-c142601f1a.{json,log.txt}. The report includes the
reproduction command. A 72 MiB embedded GLB passed both digest comparisons,
7.404 s wall, 0.270 s CPU, peak RSS 40.9 MiB. No inference or weights involved.

The same fixture code as 541e63c23e and 149186e830 ran with the native audit,
splatconv and linked Studio agent. Used tests/asset_license_import.py with
tests/studio_plugins/editor_tool_ports.py helpers on a disposable project before
fixture cleanup. Checked asset_license_check (ok, 3 entries), model_info (Vase),
splat_info (1 point each for PLY and SPZ), editor_ui and editor_ui_state (build),
view_screenshot (all). Studio Mac bundle 5.0.0, executable SHA256
7333db489efbd65c7fb132fc3a5191208e6ebee7b988a9bad8a43de9fdb8c118.
Binary source revision unverified. OCR found Asset licences and Check declarations.
A modal obscured the panel, and the scene request returned no image. No private
frame retained in Git. Real authorized export, unobscured visual inspection,
cross-platform and publication remain pending. Strict check_feature.py --ready
reported studio, platforms and publishing open. Do not infer permission from a fixture.
