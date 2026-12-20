
# VIVID body measurements · 5.1.0

0f4a29e972abdb291920011bcc9185b4d3d77ccc registered docs/devlog/systems.json, docs/agents/feature-policy.json and docs/features/vivid-humanoit.json. Diff check passed. Next implement imported body controls.

907e98d0ad7ef546898576e25fb35efb0d94a7f0 adds body controls in engine/character/vivid/{HumanAppearance.h,HumanMaterials.cpp}, human_look_save in apps/editor/core/HumanCreatorOps.cpp, catalog row in engine/compute/ComputeTwinCatalog.h, tests/vivid/{human_appearance.cpp,portrait_mcp.py}, docs/vivid.md and skills/editor/aiverse-human-creator/SKILL.md. No Humanoit code or assets were copied.

Focused macOS Debug CTests vivid_human_appearance and studio_human_creator passed, see [record](../evidence/vivid-humanoit-907e98d0ad.json). HumanCreatorOps.cpp clang syntax check with editor core flags passed. Initial configure with tools disabled lacked the modeling CLI. Enabling tools resolved it. Layers and skills catalog passed. Twin catalog reports pre-existing missing Online.cpp and BattleControl.cpp entries, referred to integrator.

Next extend Studio appearance preview and save with the shared centimetre fit. Run tests/vivid/portrait_mcp.py with the integrated MCP executable. Inspect the eight body fields on imported upright full-body assets in the installed plugin. Knee and hip positions refer to the profile field, not detected skeletal landmarks. Other Humanoit items, performance, other platforms, plugin visual tests, site and merged Mac gate remain open.

## Studio centimetre fitting on 5.1.0

Base b0723e838a0060c29691a10ad2c9c2a37d8172ea. Stage f55565a33ba1de7a90cd5d9bb85319cbcd3b7016
on codex/vivid51-finish. engine/character/vivid/HumanAppearance.h shares the four-field
centimetre parser across apps/editor/core/HumanCreatorOps.cpp and
apps/studio-native/StudioHumanCreator.cpp. apps/studio-web/src/types.ts describes
the optional input for preview and save. No change to stored look format.
Updated docs/features/vivid-humanoit.json, docs/devlog/systems.json, docs/vivid.md,
skills/editor/aiverse-human-creator/SKILL.md and this handoff.

Focused macOS arm64 checks used cached build flags and libraries with the three
changed C++ translation units rebuilt and linked into isolated test executables.
After fixing an indentation error in the expanded Python test,
tests/vivid/portrait_mcp.py passed on standalone aiversemcp with all eight body
keys retained through copy and readback. apps/studio-native/tests/StudioHumanLookSessionTests.cpp
exited 0 with fit preview, saved preset round trip, bad measurement rejection,
revision preservation and failed overwrite checks. Manifest structure, skills
catalogue and diff checks passed.

Next support optional sourceCm on reading presets in Studio and MCP. Verify the installed plugin on an upright imported actor with clothing,
run the integrated Studio build and Mac quick, regenerate the site feed with
other roadmap changes during integration. Visual acceptance, TypeScript build,
other platforms and full release checks remain open. No publication.

## Saved body readback and installed component check

Stage d773c9e12fa5ed8de3e5e116bf36d25b4ff2c1d0 on codex/vivid51-finish.
Compared b0723e838a0060c29691a10ad2c9c2a37d8172ea with
cee45320b515dd0de3ffa27cdb9a57053e67d2a3. The affected VIVID, Studio and
MCP code was unchanged on main. Merge the VIVID roadmap row with other
changes to docs/devlog/systems.json on integration.

engine/character/vivid/HumanAppearance.h derives measurement JSON for a
specific source height on demand. apps/editor/core/HumanCreatorOps.cpp
and apps/studio-native/StudioHumanCreator.cpp expose it on human_look_get
and studio.humanAppearanceLoad. Updated apps/studio-web/src/types.ts,
docs/features/vivid-humanoit.json, docs/vivid.md and
skills/editor/aiverse-human-creator/SKILL.md.

Rebuilt the three affected C++ objects with cached macOS arm64 flags and
relinked isolated executables against cached libraries. tests/vivid/portrait_mcp.py
passed on standalone MCP for two source heights, unchanged profiles and
rejected invalid height. apps/studio-native/tests/StudioHumanLookSessionTests.cpp
exited 0 for Studio dispatch and centimetre round trip. Offline npm cache was
incomplete and the first local dependency copy lacked jsonc-parser. After
copying installed jsonc-parser 3.3.1, npm run typecheck and test:dock (121),
test:facial (4), test:human (3) passed. Skills catalogue, manifest structure
and diff checks passed.

[Installed Human Creator 0.2.0 body sliders](../evidence/vivid-body-installed-panel-510.png)
shows the installed LookSliders component rendered in isolation with React,
the installed stylesheet, test theme colours and real human_look_schema data
in headless Chromium. All 21 controls fit, including the eight additions.
React development mode warned about missing list keys. The plugin declares
Studio >=4.1.0 <5.0.0, lacks a centimetre form and displays English fallback
labels for the eight new fields in Russian. Next update the external
AIVERSE-SDK-HumanCreator package and its compatibility tests, then verify
editing a clothed actor in the installed Studio host. Full platform and
release checks remain open. No changes were made to the installed package.

## Studio clothed actor acceptance

Engine checkout 13a5f09be28491d9571756c1b23936114f42922c. Separate local
Human Creator package 0.3.0 at 52b51e320ba100cecf847c2537c04d4a769f5c70.
The external package was tested without changing the user installation.
Its nine translations and 38 tests passed. The Studio package manager accepted
the archive, with the local engine pin to renew before publication.

[Report](../evidence/vivid-body-studio-13a5f09be2.json) covers the standalone
portrait MCP test, StudioHumanLookSessionTests and Studio Metal via --dev.
Used an isolated studio executable linked with the updated VIVID objects and
cached Mac dependencies. The temporary WebKit development page rendered
BodyFit and useHumanLook from the plugin bundle with a small UI adapter.
An upright Iris waves rig from the cached VividActors library included
clothing, shoes, hair and 73 nodes. The download attempt timed out. The
first preview raced extraction. After extraction, the preview and rerun
succeeded. Set source 160, height 180, knee 52 and hip 98 cm. Applied,
saved and reopened ActorQA. All four heights matched within 0.001 cm.
The native character snapshot handshake captured the full model
[before](../evidence/vivid-body-510-before.png) and
[after](../evidence/vivid-body-510-after.png). Both feet remained on the
floor. This checks the profile field, not anatomical landmark detection.

Metal at 580 × 680 on Apple M3 Ultra, including camera and fit changes.
The three rows report sample count, median and 95th percentile in ms.

```text
interval_ms 165 median 16.754 p95 17.675
submit_ms 165 median 2.588 p95 2.928
completed_gpu_ms 165 median 1.668 p95 1.83
```

The report command uses D for the isolated build directory. The preview
runner and binaries are local fixtures. The frames and timing log are
preserved here. Reproduce in Studio by showing Iris in Body, applying the
values above, saving a preset and loading it with sourceCm 160. Check the
full-body camera at both states. Windows, Linux, release installation,
publication and full merged-tree Mac quick remain open.
