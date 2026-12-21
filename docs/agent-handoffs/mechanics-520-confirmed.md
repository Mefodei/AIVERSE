# Workshop network presentation and acceptance

Baseline 6693d65b73487f31e2851a8e62374f3304c92dd4. The post02 and post04 diagnostics in docs/evidence/mechanics-520-recovery found 5 and 4 unequal HP ticks after NEXUS. Reproduce against the confirmed command history and test the existing lockstep policy in the Workshop queue. Leave other games and rollback coverage intact. Verify the whole selection after integrating the host, persistence and performance checks.

## Plan per-tick Workshop health verification under packet loss · 4ca1e6baf83d78e49105b875eb478460cadb0ee9

Updated the network, NEXUS and OATH manifests, Workshop roadmap and delivery record. All three manifests passed structural checks. Next reproduce the previous discrepancy with the stricter oracle.

## Reject changing HP at the same Workshop tick across real views · 69e33de4670a34e090775bf66484b2b7eaec2668

`tests/online/workshop_recovery.py` preserves every distinct rendered tick in memory through the last observation, without interpolating across missing frames. Baseline `graphical_recovery.py --workshop --profile 3g --seed 53000` failed after successful hashes at 60 and 120. One client changed HP at the same tick (16). `--profile bad --seed 54000` failed earlier at replacement connection after primary tick 60. Next apply the existing confirmed-input policy in the Workshop allocation, measure the effect latency and compare every sample with GameCore replay.

## Use confirmed Workshop state and release the input delay prefix on restore · bb83ba3d00c0c698c1372e1be3681cb252f3bc70

Configured examples/native/mechanics520/online/allocate.json for confirmed lockstep and five ticks of lead at 20 Hz. In engine/net/server/ServerMatch.cpp a confirmed-only restore releases only the initial ticks without input, preserving the first real command barrier. The new tests/net_mobile/battle_tests.cpp case failed 4 checks before, passed all 149 after. Both graphical tests compare HP for actual ticks with the natively decoded history. Tests passed 4/4. The standard loss case dropped 1209/4988 packets. Both clients agreed on 79+46 shared ticks. OATH and NEXUS became visible after 425 and 383 ms of frame time. At lead 2, commands were sometimes applied 9 ticks later. At lead 4 under concurrent site generation two fast-lease attempts failed (connect and void). Under lead 5 all three tuning cases passed. This does not isolate a cause for the two startup failures. Next combine the other acceptance changes, repeat with multiple seeds and retain the prior failures.

## Verify native Workshop commands and enforce the PALIMPSEST history window · 0b89cfaf1797377414ef9141f1ec5ecd52ad7761

Integrated d66045920b63c5773a81f724e17e69b5b66106dc, implementation 9f30767a7c. The GameCore checks in tests/libraries/mechanics520_host_checks.h use the linked project and verify 19 commands and 160 ticks. PALIMPSEST rejects expired claims at age 60 and accepts age 59, including after reload. See docs/agent-handoffs/workshop-host-acceptance-520.md. All eleven manifests passed structural validation. Next combine the historical save tests and rerun the linked host.

## Exercise historical Workshop saves alongside production host checks · fe34a92110f99bae2514e6523bacd25b285ecbed

Integrated 3c8aacb70855fce509ec20c006ffa0468da36d1c, code 8840ca56cd. The tests/libraries/fixtures/mechanics520 snapshots cover ticks 8, 13 and 31 from the earlier tree. See docs/agent-handoffs/mechanics-520-persistence.md for the two modes and schema checks. All eleven manifests passed structural validation. Next include the CPU scale scenarios and run both action gates.

## Combine Workshop CPU measurements for three scene sizes · 51495aec677b32693a71f65ba1cb3690862433d8

Integrated 49707d405da57630ac7849ba49102536ec4e233e, code e47d3d0f26. Tests in tests/libraries/mechanics520_scale.h cover 36 combinations of load and actions per numeric mode. All 5760 steps completed within the period in that run. See docs/agent-handoffs/mechanics-520-scale.md. All eleven manifests passed structural validation. Next run the integrated build and compare the linked project against the recorded baseline.

## Plan native Windows and Linux execution for all eleven lab scenes · bb01ce6fcda3232d67e96227167ce9ebc988670f

The project already has a cross-platform CTest for the lab. Run that source and the same 26 production translation units in a targeted hosted CI matrix. This supplements the local cross-links, simulator and WebGPU checks. The eleven manifests passed structural validation. Next run the portable checks, keep platform status open until execution is verified.

## Run the portable Workshop scenarios on Windows and Linux · 60a35e509d7dbdc813ae687eb6f94eba4eb5a1e8

Added .github/workflows/mechanics520-portable.yml with checkout permissions limited to read. Both hosts compile and run the lab in Fixed and Float. YAML parse, shell syntax and eleven structural manifest checks passed locally. Next inspect actual hosted jobs and retain the platform gaps until there is execution evidence.

## Plan WebAssembly audit and GLES execution for Workshop · 2c77eccb2947984b20bbc131192157d2b731e8dd

The first native [Windows and Linux matrix](https://github.com/chromealex/AIVERSE/actions/runs/50677068747) passed on b1ba173c80785b4d3f385fda5102c18ccad988fb. The original WebAssembly fixture failed before its first command. See docs/agent-handoffs/mechanics-520-platforms.md. The eleven manifests already include the fixture and workflow, all passed structural validation. Next import the verified fixture and run the revised matrix.

## Check fresh ECS instances on WebAssembly and execute Mesa GLES fixtures · 7dd6c3a48834d4c10e9d11755336c8f35af5694d

The approved test blob 0ab538337765315e0a79b2e3fdae7a626591d2bc from the platform investigation is included in tests/libraries/mechanics520_lab_tests.cpp. See docs/agent-handoffs/mechanics-520-platforms.md for the simulator, Mac, Node and native negative control. No production audit flags changed. Shell syntax, YAML, whitespace and manifest checks passed here. Next inspect all three hosted jobs in .github/workflows/mechanics520-portable.yml and run the integrated Mac matrix.

## Verify Workshop host state persistence scale and platform coverage · 05f9949df4885742446aa45897b9f3bcc71ccc2e

Tested 56c80bb26abf1fdf972199fc86050e950ab842c9. See docs/evidence/mechanics-520-confirmed.json and its SHA-256 verified log for the 74/74 integrated run, replay and CPU/Metal checks. On the standard lossy link 1271/5163 packets dropped, both clients matched all 75+46 common ticks. The 160-tick recording still matches the pre-change recording byte for byte. Hosted [CI](https://github.com/chromealex/AIVERSE/actions/runs/50677786588) passed Windows, Linux and software GLES. The platform scope is documented in docs/evidence/mechanics-520-confirmed/README.md. Twelve manifest checks passed. The 11 scene publications remain pending. Next verify further seeds and the live lab on the site.

## Verify both recovery modes under twelve seeded loss scenarios · 4aea13e1139e49614aac5bd8e0adb01751481813

Ran six input pairs twice with tests/online/graphical_recovery.py against 56c80bb26abf1fdf972199fc86050e950ab842c9. See docs/evidence/mechanics-520-confirmed/loss.md. All 12 passed with 9424/49713 packet drops, 1440 paired ticks, zero disagreements, frame latency 233–616 ms. Twelve manifest checks passed. Strict validation before this run left exactly one pending publication check per lab scene. The repeated Mac online_backend test for the separate website candidate passed without code changes. Next complete that quick run and verify the live links.

## Record verified live AIVERSE scenes for all eleven mechanics · 7be0b99e0f84240a923a8f87092a546bdfc722c3

Site squash a1055bd6f3500e154adba30ae43a425160dac2f7, Pages 692677cad36c6fe4fbe4346ec764d25aa0c9cc4a, [site receipt](https://github.com/chromealex/AIVERSE/blob/03f2adbc0da8631470b38775d08cb41c6d38780c/docs/agent-handoffs/workshop-520-preview.md). See docs/evidence/mechanics-520-confirmed/README.md for the failed initial attempt, the successful deployment and all eleven live tests. The exact site candidate passed Mac quick with 1044 passes and seven skips. The public bundle uses WebGPU only. All twelve structural manifests passed. Next enforce strict checks on the eleven gameplay records and verify the squash tree on 5.2.0.
