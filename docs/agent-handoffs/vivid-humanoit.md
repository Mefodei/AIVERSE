
# VIVID body measurements · 5.1.0

0f4a29e972abdb291920011bcc9185b4d3d77ccc registered docs/devlog/systems.json, docs/agents/feature-policy.json and docs/features/vivid-humanoit.json. Diff check passed. Next implement imported body controls.

907e98d0ad7ef546898576e25fb35efb0d94a7f0 adds body controls in engine/character/vivid/{HumanAppearance.h,HumanMaterials.cpp}, human_look_save in apps/editor/core/HumanCreatorOps.cpp, catalog row in engine/compute/ComputeTwinCatalog.h, tests/vivid/{human_appearance.cpp,portrait_mcp.py}, docs/vivid.md and skills/editor/aiverse-human-creator/SKILL.md. No Humanoit code or assets were copied.

Focused macOS Debug CTests vivid_human_appearance and studio_human_creator passed, see [record](../evidence/vivid-humanoit-907e98d0ad.json). HumanCreatorOps.cpp clang syntax check with editor core flags passed. Initial configure with tools disabled lacked the modeling CLI. Enabling tools resolved it. Layers and skills catalog passed. Twin catalog reports pre-existing missing Online.cpp and BattleControl.cpp entries, referred to integrator.

Next run tests/vivid/portrait_mcp.py with the integrated MCP executable. Inspect the eight body fields on imported upright full-body assets in the installed plugin. Knee and hip positions refer to the profile field, not detected skeletal landmarks. Other Humanoit items, performance, other platforms, plugin visual tests, site and merged Mac gate remain open.
