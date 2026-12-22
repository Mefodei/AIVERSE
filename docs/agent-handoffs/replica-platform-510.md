# Network platform coverage on 773b14710f9c5ed8d7ec6a7343a35e13c756c2af

[Run 50811636520](https://github.com/chromealex/AIVERSE/actions/runs/50811636520).
Compared exact CTest result rows in each completed Linux job with the
test_reports commands in the four manifests. Each log records this commit
and 1081 CTest entries with zero failures. The final skipped lists contain
13 entries on arm64 and three on each x64 job, none in this matrix.

| CTest | [arm64 GCC](https://github.com/chromealex/AIVERSE/actions/runs/50811636520/job/156810999682) | [x64 GCC](https://github.com/chromealex/AIVERSE/actions/runs/50811636520/job/156810999738) | [x64 Clang](https://github.com/chromealex/AIVERSE/actions/runs/50811636520/job/156811000021) |
|---|---|---|---|
| #58 mp_execution | pass 0.00 s | pass 0.00 s | pass 0.00 s |
| #59 ecs_cow_rollback_session_test | pass 0.00 s | pass 0.01 s | pass 0.01 s |
| #60 aiverse_replica_tests | pass 0.65 s | pass 0.82 s | pass 0.92 s |
| #267 aiverse_net_tests | pass 18.58 s | pass 29.16 s | pass 27.24 s |
| #729 physis_remote_edit | pass 0.01 s | pass 0.00 s | pass 0.01 s |
| place, place_input, place_secure, place_studio_group, studio_session | absent | absent | absent |

- typed-ecs-replication and replica-fields each cover 1 of 5 requested CTests
  (#60). Both typed_entity_replication_tracks_native_components and
  ecs_field_policy_validates_and_filters_player_data belong to place
  (tests/place/place_tests.cpp), so neither has a result here. No
  tests/editor/replica_fields_mcp.py evidence.
- project-place covers 0 of 1 requested CTests (studio_session missing).
  The packaged arena runs with and without --windows remain unverified.
- multiplayer-wave-one covers 4 of 7 desktop entries (#58, #59, #267, #729)
  and 3 of 7 headless entries (#58, #59, #60). The union covers 5 of 10.
  Neither packaged Studio assets nor the scene launch checks are established.

The Place targets require AIVERSE_ENABLE_PHYSICS=ON (default OFF in
CMakeLists.txt), tests enabled and a non-Emscripten build. The Studio group
also needs desktop and Python. Enable the Studio target with its prebuilt
frontend and platform dependencies for studio_session. Run the five missing
CTest entries and the packaged, MCP and graphical scenarios explicitly.

## Windows follow-up

[MSVC](https://github.com/chromealex/AIVERSE/actions/runs/50811636520/job/156811000119)
finished with zero failures across 1084 CTest entries. Exact result rows
confirmed mp_execution (0.01 s), ecs_cow_rollback_session_test (0.02 s),
aiverse_replica_tests (1.76 s), aiverse_net_tests (44.26 s),
physis_remote_edit (0.02 s) and studio_session (27.51 s). Also passed
authority_server_handoff (9.08 s for the suite) and library_glyph (0.01 s).
No CTest rows for place, place_input, place_secure or place_studio_group.
Keep all four network platform checks open until the missing test and
packaged scenario coverage is established.

## Focused network profile

Source 3a6805c9932571efa83d52a17e52309af6b1ab5b on
16a91f03b481ae200ec13ceb3d7c1fbc4f826fca. The profile changed the CI
workflow and runner and registered the existing Studio session test on
Linux plus Studio authored lights on Linux and Windows. No product edits.
The initial Linux attempt on d6d7f579e937e32b0adef66df10f521a467ab85e
could not find the Studio session target. Windows already registered it.
The follow-up used Release with physics, graphical Place, Vulkan and Studio
enabled. Only the staged Studio assets, MCP host, Place and test targets
were needed. No claim about interactive use of the Studio desktop shell.

The [coverage record](../evidence/network-platform-3a6805c993.json)
checks job identity, exact test names, results and required markers for
[Linux x64 GCC](https://github.com/chromealex/AIVERSE/actions/runs/50862881234/job/156989124803),
[Linux x64 Clang](https://github.com/chromealex/AIVERSE/actions/runs/50862881234/job/156989125009),
[Linux arm64 GCC](https://github.com/chromealex/AIVERSE/actions/runs/50862881234/job/156989124679)
and [Windows MSVC](https://github.com/chromealex/AIVERSE/actions/runs/50862881234/job/156989124235).
All ten CTests in the matrix above passed on all four runners, including
the two named field cases. The staging checks, MCP edit and reopen,
bundled headless group and both graphical two-client scenes passed.
Linux used Xvfb. Windows used disposable Mesa GL libraries in the test
directory. Each Linux job also passed the headless arena scenario.

Windows failed the headless arena scenario after the group profile
recovered. A read of the first client status file raised PermissionError.
The log verifier accounts for this failure explicitly. Its successful
exit means the named results were verified. The Windows job failed.
The project-place platform gate needs follow-up. Previous Mac performance
numbers remain historical. Publication is independent of these tests.

Stage 1ef7ba3e768b4e325727468da86b71848e959ce0 added
docs/evidence/network-platform-3a6805c993.json and updated
docs/features/{project-place,typed-ecs-replication,replica-fields,multiplayer-wave-one}.json.
The strict gate then reported five open items, four publication checks
and project-place platform acceptance. The [first Windows job](https://github.com/chromealex/AIVERSE/actions/runs/50861913741/job/156985721742)
has since completed. The same client1 PermissionError occurred in the
headless bundled scene instead of the arena. All ten CTests, replica MCP,
the arena and both graphical scenarios passed on this VM.
Both headless scenarios need a repeat on one stable candidate before
closing the intermittent observer issue. A green CTest run alone does
not establish it. Next compare the original and bounded observer and
repeat the full staged checks with tests/place/studio_group.py.

## Windows observer recheck

Stage f633459548b8cd7e17d80d56c8434c9c611a2e44 includes the verified
tests/place/studio_group.py observer and docs/evidence/network-platform-a738060947.json.
The [comparison](https://github.com/chromealex/AIVERSE/actions/runs/50874503686/job/157029735692)
on 3e7bc12afb0f1b4238198a3b99fc1ff31c874435 alternated ten arena trials
per implementation. Both passed ten times, so it did not reproduce the
earlier two failures or measure a failure rate reduction.

The final observer limits retries to Windows reads of the two per-client
snapshots. Missing or inaccessible files are retried every 50 ms for up
to one second. A persistent error or exited child raises the read error.
Existing deadlines, validation of all eight fields and other platforms
are unchanged. Local Python fault injection passed transient errors,
permanent denial, exited child, non-Windows and malformed data cases.

[Final run](https://github.com/chromealex/AIVERSE/actions/runs/50877761406)
on a738060947c0dee150830b3cd8f9ccde879efaad passed on all four runners.
The test file matches that SHA. Each passed all ten network CTests,
replica MCP, Studio frontend checks and the staged player with scene,
arena and prefabs in both headless and graphical modes. The Windows
runner also passed ten additional headless runs for each of scene and
arena without a failed trial. The named checks cover the seven manifests
under docs/features for multiplayer-wave-one, multiplayer-wave-four,
multiplayer-wave-five, multiplayer-wave-six, typed-ecs-replication,
project-place and replica-fields. The strict gate reported seven
outstanding publication checks and no stale test reports. Next repeat
the merged candidate Mac gate and handle release publication separately.
