# GLES: program builds on a background thread (Android) for 5.1.0

Branch claude/gl-parallel-compile (from 5.1.0 9cca2a4c).

- engine/gfx/gl/ProgramBuildPool.h (new): worker threads, jobs, claim/wait
- engine/gfx/gl/GfxGL.cpp: pool with its own EGL context per thread, prefetch at createShader,
  adopt the binary at first bind, one job per program source, statistics
- tests/gl_program_build_pool.cpp, CMakeLists.txt (`gl_program_build_pool`)
- docs/startup-loading.md, docs/devlog/systems.json, docs/devlog/live/site.json

How it works. Drivers without `KHR_parallel_shader_compile` (Adreno 610 on a Galaxy A05s) link
every program on the calling thread. On Android, when the host uses deferred builds
(`Device::setDeferredShaderBuild`) and the driver has program binary formats, the device starts
`AIVERSE_GL_BUILD_THREADS` workers (default 1, 0: off). Each owns an ES3 context of its own (not
shared) on a 1x1 pbuffer, compiles and links a program and reads it back with
`glGetProgramBinary`. The device thread loads the binary with `glProgramBinary` at the first bind
and writes it to the program cache of PR #659. While a program is pending, binds skip their draws as
with the KHR extension; passes that require linked programs still build on the device thread, and a
job still queued at that moment is claimed and built there. Shaders with the same source share one
job.

Mac quick (`./run-tests.sh --quick`) PASS on 6ccb50cb37: 1082 of 1082 CTest including
gl_program_build_pool; 7 skipped as usual. The later commit only changes the Android default from 3
to 1 thread (code under `__ANDROID__`, not compiled on the Mac). The pool test also passed 5 times
under `-fsanitize=thread`. See docs/evidence/gles-background-program-builds-510.json.

Galaxy A05s, genesis_wild (GENESIS with deferred builds and async model pipelines), empty program
cache, seconds from the app's first log line:

| run | world ready | frame 20 | all programs | longest frame |
|---|---|---|---|---|
| medium, before (no threads) | 11.7 | 69.9 | 107.7 | 41.1 s |
| medium, 3 threads | 12.2 | 44.9 | 99.9 | 10.5 s |
| medium, 2 threads | 11.7 | 39.1 | 95.2 | 7.1 s |
| medium, 1 thread | 12.0 | 20.9 | 76.5 | 2.7 s |
| mobile, before | 12.8 | 37.7 | 37.3 | < 2 s |
| mobile, 1 thread | 11.4 | 12.5 | 35.1 | < 2 s |

More threads are slower: each program took 3.2 s on 3 threads and 1.3-1.5 s on one, and the device
thread stalled for seconds, so the driver serialises them. Later launches still load from the binary
cache (medium 32 programs in 2.6 s, mobile 14 in 1.8 s).

Not covered: other GLES platforms (desktop GL, web) keep their behaviour; programs that a pass
requires linked still build on the device thread. Next: review, then the MAIN integration gate.
