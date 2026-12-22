# Android long frames: input watchdog and GLES program cache for 5.1.0

Stage 475a737ba8b3d02e55650dcd27f3b3e0497c1ec4 on claude/android-input-watchdog (PR #659)

- engine/platform/android/InputWatchdog.h
- engine/platform/android/PlatformAndroid.cpp
- engine/gfx/gl/GfxGL.cpp
- tests/android_input_watchdog.cpp
- CMakeLists.txt
- docs/devlog/systems.json
- docs/devlog/live/site.json

Mac quick (`./run-tests.sh --quick`) PASS on 475a737ba8b3d02e55650dcd27f3b3e0497c1ec4: 1081 of 1081 CTest,
including android_input_watchdog; 7 skipped as usual. See
docs/evidence/android-long-frame-input-510.json and its log.

On a Galaxy A05s (Adreno 610, GLES3, genesis_wild APK, NDK 27 arm64):
- keys during a fresh-install medium load: 1 ANR before, 0 after
  (51 events finished during frames over 2 s);
- medium first frame on a later launch: 32-46 s before, 0.55 s after
  (50 programs from the binary cache in 0.5 s); mobile 25 programs
  16.5 s -> 0.4 s.

Not covered: lifecycle commands that make Android's main thread wait for
the game thread still wait for the end of a long frame; gamepad state is
not released after a drain. The first launch after an install still
compiles every program. Next: verify the release tree under the MAIN
integration gate.
