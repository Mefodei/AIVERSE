# Inspection depth for 5.1.0

Stage 64f65491b242dc0eea2f132644984c7c39721434 on codex/inspection-depth-510

- engine/render/SunShadowFit.h
- tests/render/sun_shadow_cascade_settings.cpp
- docs/web-shadow-fit.md
- docs/features/web-shadow-fit.json
- docs/devlog/systems.json
- docs/devlog/live/site.json

The new foreground and radius test failed before the change. The focused
native cascade and VSM suite passed after it, including D24 separation at
unit scales 1 and 128. Renderer3D.h passed syntax checking with a pragma
once warning. See docs/evidence/inspection-depth-510.json and its log.
Feed regeneration completed. No GPU capture or full Mac quick gate was run.
Next, verify the release tree under the MAIN integration gate. Callers must
include all foreground geometry when bounding minimum clearance.
