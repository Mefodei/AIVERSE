# RmlUi debugger shortcut and owner · 2026-12-17

Branch codex/50-ui-debug-inputflow. Checked the UI and InputFlow work,
kept the open PR branch untouched and used the requested local integration
base d53ed77c5bb99cba9aa8ff40fec7e7dfb44ee3e3. Main 08bcf4323d was
already an ancestor. Implementation 52297d0d87b53ba09ee34c7ab3ec94d89e108ac2.
See docs/evidence/ui-debugger-inputflow-638.json and its paired log.

apps/client/UiDebuggerInput.h owns UI.Debugger. apps/client/GameClient.h
and apps/client/GameClientInput.cpp route the client shortcut independently
of gameplay. Mapping 1 defaults to F8. Pressed ignores key repeats and
the host consumes the matching release. Keyboard capture and focus loss
cancel the held action. No change to gameplay assets or saved controls.
Recompile clients that include GameClient.h.

engine/ui/UiLayer.cpp restricts the process-wide plugin to the runtime
owner. A failed initialization cannot set visibility or advance the next
toggle. RmlUi 6.3 keeps a render manager beyond RemoveContext, so release
unused managers while the secondary renderer still exists. This also covers
an orphaned manager after a failed context factory. RmlUi refreshes the
surviving contexts during that release.

tests/ui_viewport.cpp uses the real RmlUi debugger with a test device.
It now supplies the tr transform to the existing How to play fixture.
The initial focused run exposed missing transform assertions and a
RenderInterface lifetime assertion despite a zero test exit. Both were
absent on the recorded rerun. Missing font warnings from fixture documents
remain. The forced duplicate plugin warning is expected.

On Mac, used the CMake target flags and compatible static libraries with
AppleClang x86_64. Recompiled ui_viewport.cpp with AIVERSE_UI_ASSETS set
to engine/assets/ui, plus UiLayer.cpp from this stage and separately
from d53ed77c5b. Linked the same tests with each object ahead of the
cached UI archive. The old layer failed six checks and reported a live
render manager. The corrected layer passed the real failure, retry,
remapping, repeat, focus and multiple-context checks without assertions.
AppleClang syntax checking passed for GameClientInput.cpp. No shared
build edits. No full client launch, device, CI or Mac quick run here.
No new performance measurements.

Also changed docs/enhanced-input.md, docs/enhanced-input-agent-handoff.md,
docs/devlog/systems.json, docs/devlog/live/site.json and
docs/features/ui-debugger-on-demand.json. Next rebuild the merged client
and run aiverse_ui_viewport_tests. Verify one toggle per press over the
menu and no toggle in a text field.
