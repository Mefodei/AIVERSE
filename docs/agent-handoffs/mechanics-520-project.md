# Gameplay 5.2.0 · project authoring

Base 8739de38e571577b031f5e73f458592a30d03eaf. Eleven map components, one document schema, opt-in GameCore native module, Studio and MCP. Verify the whole edit/save/reload flow and native owner restoration. Group owners cover fields, native bindings and persistence fixtures. All eleven mechanics remain in progress. This is a version checkpoint.

## Define the field contract for eleven editable mechanics · a61533d49bbb9784533b97e410d378c1e4321ffb

engine/mechanics/MechanicFields.h passed a standalone Apple Clang arm64 header check with C++20. Updated docs/gameplay/mechanics-5.2.md and eleven docs/features manifests. Next implement shared validation, a setup-only native module, inspector and MCP tools.

## Bind eleven native mechanics to GameCore maps, Studio and MCP · 72aaedbde7e0b53812e9c7f597339854ed4aeb4a

Combined the project branches for time 824f3058335928778ae94dfbfe4f1536f2697391, rules feafde7e23b8344140ba0d2eaa8b990fa5ef1d82 and physics a1d83ee113f9814169b2e06b863cae641517ee77. Group files match the remote trees. Per-group native checks and limitations are in docs/agent-handoffs/{time,rules,physics}-project-520.md.

The shared schema in engine/mechanics/MechanicDocument.h feeds the Inspector in apps/studio-native/StudioSession.cpp, apps/editor/core/MechanicOps.h and libraries/include/aiverselib/mechanics/project/ProjectMechanics.h. See examples/native/mechanics520 and tests/libraries/mechanics520_project_tests.cpp. CMake registers group, project and tools/mcp/test_mechanics_stdio.py cases. The new tests/studio_plugins/mechanics_workshop.py scenario uses the existing temporary WebView acceptance profile. docs/compute-gpu.md documents the sparse control exemptions.

Mac arm64 Debug deterministic initial CTest selection passed 6/6 including the shared compute policy, project, group and stdio tests. Studio session passed. Headless seed 41 matched all 8 checkpoints at 160 ticks with zero commands. The expanded standalone GameCore test passed both directions of NEXUS environment damage with duplicate and truncated restore rejection. Typecheck, 575 web tests, production web build and 86 Studio Python checks passed. Layer and genre checks, strict skills audit, site, numeric mode and catalog checks passed. The combined catalog covers the previously outstanding RulesBindings entry. Next rebuild after changing integer stepping, run the linked Studio scenario, record evidence on a clean revision and integrate on 5.2.0 only.

## Record Workshop Inspector, MCP and GameCore acceptance · c1ac1d6c908b62d7c11d4f097d32ae963825461c

Clean tested commit 62fe9f5ee312efd874448f07145d5dac9d5381ca. docs/evidence/mechanics-520-project.json and its log reproduce the six Mac CTest cases, session, registry, linked native Studio test, deterministic replay and policy checks. docs/handoff/studio-html5/mechanics520.md records the launcher correction, inspector frame and remaining platform checks. The host opened eleven cards, MCP changed the force to 110 N and Inspector saved 123 N. GameCore verified the edited value, NEXUS health and duplicate handling across restore, OATH expiry, corrupt snapshot rejection and 100 matching ticks.

Next integrate the verified tree into 5.2.0. Continue with authorized project commands, motion, original-hit routing and active interactions during saves. Keep all eleven features in development until the platform and release gates are complete.
