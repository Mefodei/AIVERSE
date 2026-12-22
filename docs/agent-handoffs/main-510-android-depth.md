# Android and inspection depth integration

Main 9ab57827cf already records the 0299a50d48 squash in #657.
Commit d93796f5900b62eebea58dcec2df337df88b5614 applies the remaining
5.1.0 changes through 339f4f4909 from #658, #659 and #660, keeps
the completed shadow roadmap row and regenerates docs/devlog/live.
Non-Android GfxGL builds allow the unused background parameter.
tools/flags/runtime_flags.json registers all three GLES environment settings.

On macOS, the native watchdog test passed, the pool test passed five runs
and the cascade and VSM suite passed. Renderer3D syntax passed with the
expected standalone pragma warning. See the d93796f590 reports under
docs/evidence. Runtime flags checked 384 entries and site check passed
337 entries. Device timings are from the two original Android handoffs.
No new physical device session was run. Long lifecycle waits and gamepad
release after queue draining remain outside this patch.

Next verify the merged-tree Mac quick and CI 51055689323 before integration.

## Windows test isolation

[Main MSVC](https://github.com/chromealex/AIVERSE/actions/runs/51028766569/job/157547100877)
failed online_backend on initial worker count and library_mesh_fracture
at 46.1923 ms against 45 ms. Commit
4bb282525858e3291113aeff9f5a232d74c5be04 assigns CTest RUN_SERIAL
to those two tests only on Windows in CMakeLists.txt. A minimal CMake
configuration using the two actual blocks verified both properties with
WIN32 on and neither with it off. No threshold or assertion changed.
The focused native checks above passed again at this commit.
[CI rerun](https://github.com/chromealex/AIVERSE/actions/runs/51065743129)
supersedes the earlier branch dispatch. Check Windows before integration.

## Integrated verification

The merged candidate is 187ff239e0a87e5dcfeade42f59f2f9545f083e2
on 9ab57827cf6ad40d262d1c087abd41925a141e56, from 5.1.0 at
339f4f4909dea190e8b87e4a2287ded03a587fd2. The only change after
4bb2825258 before this gate was acceptance documentation and evidence.

The initial Mac run was interrupted to include Windows test scheduling.
The two full x86_64 Debug attempts then timed out in
sun_vsm_renderer_casters_metal at 180.42 and 180.92 s. Its separate
repeat timed out too. The second full attempt also failed
authority_server_handoff at tick 96. Three isolated repeats of that
handoff passed in 12.48, 14.35 and 15.03 s. Retain the timing risk for
x86_64. The timeouts and assertions have not been relaxed.

Full native Mac quick with CMAKE_OSX_ARCHITECTURES=arm64 passed configure,
build and CTest using ./run-tests.sh --quick --build-dir "$BUILD_ROOT"
--jobs 7 --ctest-jobs 1 --debug-info none. CTest took 5184.62 s.
Of 1084, 1077 passed and seven skipped (museum_range_assets, video_clip_ops,
material_technique_frame, model_triplanar_frame, prisma_compositor_metal,
quake3_bsp_frame and lens_metal_frame). Metal casters passed in 145.79 s
and authority_server_handoff in 11.12 s. Strict compliance for all three
integration manifests passed.

[MSVC](https://github.com/chromealex/AIVERSE/actions/runs/51065743129/job/157673488613)
passed 1071 CTest entries with zero failures, including online_backend
(43.11 s) and library_mesh_fracture (0.17 s). Initial Android dependency
downloads hit HTTP 429 and the macOS ECS fixture ran out of temporary
storage. Android and the macOS CTest step passed on retry.
Next verify Site on the pushed squash. MIMIC physical camera remains manual.
