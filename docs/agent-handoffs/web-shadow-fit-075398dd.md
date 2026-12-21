# PRISMA inspection follow-up

Stage 075398dd3f10a94b92265533324fb86d718733a5 on codex/web-shadow-coverage-510

- docs/agent-handoffs/web-shadow-fit-initial.md
- docs/agents/feature-policy.json
- docs/devlog/systems.json
- docs/features/web-shadow-fit.json
- docs/web-shadow-fit.md
- engine/render/Renderer3D.h
- engine/render/SunShadowFit.h
- skills/visuals/aiverse-lighting/SKILL.md
- skills/visuals/aiverse-prisma/SKILL.md
- tests/render/sun_shadow_cascade_settings.cpp

The first isolated link lacked Fixed::parse. Including engine/core/Fixed.cpp
resolved it. The C++20 cascade settings executable passed transformed box,
depth range and inspection projection tests. Renderer3D.h passed syntax check.
See docs/evidence/web-shadow-fit.json. The separate pinned SDK tested the
approach on WebGL 2, not this engine revision. Next run the merged-tree Mac
gate and compare Emscripten Medium/High shadows before adopting a new SDK pin.
Stage 422804b91e581737749f0f9a32afcd235d4c7ba2 recorded evidence. Initial gate required performance and platform notes. Emscripten syntax check of tests/render/sun_shadow_cascade_settings.cpp passed. See docs/features/web-shadow-fit.json.
Stage 35a279171fd11337166547b81219acb5aca83f75 updated the manifest. The global ready gate also flags 29 unrelated roadmap entries. Site CI detected a stale feed. Regenerated docs/devlog/live/site.json with Python 3.12 and checked 321 entries with zero errors. Next verify CI on 5.1.0.

Stage 0d3e5367b9903011f1f56c991aaf9dbdedf6ba00 adds SunShadowFit::setSurvey in engine/render/SunShadowFit.h.
See docs/web-shadow-fit.md, docs/features/web-shadow-fit.json, docs/devlog/systems.json
and docs/devlog/live/site.json. C++20 tests/render/sun_shadow_cascade_settings.cpp
with Json.cpp and Fixed.cpp passed the pitch invariance and invalid light tests.
Renderer3D.h syntax passed with a standalone pragma warning. Site check passed
321 entries. The equivalent SDK calculation on its pinned engine held 2.206 m
and 4.102 m texels during three Safari pitches each at 2.1 km and 3.9 km.
The finite map still aliases at some shallow angles. Next check full CI and
the merged Mac tree before integration to main.
Evidence stage f84cb9af844f0a8044f74265c9a81f5bb85fc5ef reran the C++20 settings and syntax commands in docs/evidence/web-shadow-fit.json successfully. Next verify CI.
