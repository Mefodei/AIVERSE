# Studio first light bake on a project with built-in shapes

Initial MCP run on the Workshop build at fb53548aba failed when
publishing house.lmuv. The sample had no content directory.
96cdb65d2d9169e298b174a28a08100bfb5f2f6f changes
apps/studio-native/StudioLightBakeFiles.h to prepare UV parent
directories under the validated project root after the baseline
check in both publication paths. Tests in tests/studio_plugins/lightbake_mcp.py
use a temporary copy of examples/genres/rts/tower-defense.

[Evidence](../evidence/studio-first-bake-96cdb65d2d.json) on macOS
covers registry parity, two scene entity fixtures, planet forest edits,
preview bake through the live Studio link, undo and redo, removal
and recovery of the UV folder with byte comparison, saved hash after
reopen and studio_metal_lighting. Set B to the native build and Q to
a temporary directory. Windows GUI behavior remains untested here.
Next repeat the shared Workshop suite with the fast recovery patch.
