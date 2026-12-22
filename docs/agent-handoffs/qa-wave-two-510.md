# Second QA wave for 5.1.0

## Desktop native coverage

fd0c43c7a4a4c2b5c945e8b85d682a4f53811ddd updates the platform dimension
of docs/features/asset-license-ledger.json and flito-image-to-3d.json.
[The extraction](../evidence/desktop-qa-773b14710f.json) verified the
commit and 19 exact CTest passes per job in [CI](https://github.com/chromealex/AIVERSE/actions/runs/50811636520).
Both asset_license_import and asset_license_workspace ran on all five.
The latter requires splatconv and aiversemcp. Only synthetic exports
were used. The tool does not verify actual legal rights. No model
inference or real FLiTo export was tested. Keep Studio and release
acceptance separate. Next measure native audit performance.

## CPU performance

df9195ce2a71bc5469f7af8f4789420700ea179a updates the asset ledger
and ECS planet/light manifests. [Command and source](../evidence/cpu-budget-510-4756de8.json)
and [raw samples](../evidence/cpu-budget-510-4756de8.log.txt) use Apple
Clang -O2 on macOS arm64. The CPU check covers resource rebinding,
immutable reads and component scans. Zero ordinary operator new calls
are allowed after setup. It does not instrument malloc or aligned new.
Largest observed process RSS was 14893056 bytes, including the ECS probe.
At a 60 Hz reference tick, the 4096-light scan took under 0.03% of
16.67 ms. The 60 s asset timeout is a safety ceiling from CTest, not a
latency target. The large stream repeats the same GLB bytes 64 times
to exercise file hashing, without decoding it. Its RSS bound checks
that the process stays below one input-sized buffer. A first small-file
launch took 237.322 ms, included in the published five samples.
Next check the MCP methods declared by the ECS manifest.

## Combined network and ecology branch

0635e1e13b709e60f23e80834ca748abd0ca3e5e combines the [recovery](graphical-online-510.md)
and [ecology](ecoqa-510.md) stages. c7021da69192def1bff636b91409590becc7bbea
updates grass-ecosystem-traits, living-ecosystem-traits and
terraweave-photo-foliage under docs/features using the desktop CI matrix.
The core desktop simulation and photo import checks ran on all five
jobs. The Windows job has no stdio planet forest test. No physical
Vulkan or mobile GPU evidence was inferred. The fast lease target
applies to operators using --fast-recovery. Recheck all combined
manifests, especially those tracking tools/online/server.py.

## Regression on combined recovery and Studio code

e2cb62dfcb65a730a1d382808a97c5ca3a743f6a updates docs/evidence/pr657-workshop.json
and its log on 66fd502f2c901fc89d3b1dd09fc1e918c06a5553. All 82
Workshop cases passed, including 61 + 46 paired ticks direct and 86 + 46
on bad relay with 701/2787 and 596/2489 packets dropped. Elapsed
3.140 s direct, 15.107 s impaired with the standard lease. Use the
separate fast-recovery deadline test for the short-lease result.
The updated online_backend passed for wave eleven. See
network-510-recheck.md. Also integrated the physical Metal pressure
test (ac622c2e95f027db74b0209328d2c965c11bc56b), photo GPU profile
(4e3690526b85e50a0ea0015493c79728d4daf4ab) and Studio bake fix
(0b3218e594cb2689c9b4c5e3bdde7d9e75071c78). Repeat strict checks
after collecting Android and desktop results.

## Five-seed deadline and physical Android

5f0ba32b0ac93c22d20852836f21f1a76cba4042 adds a separate
[deadline run](../evidence/workshop-bad-seeds-ba95c22557.json).
B is the Workshop build, with AIVERSE_BACKGROUND and AIVERSE_NO_FOCUS
set to 1, AIVERSE_AUDIO and AIVERSE_SHADOWS off. Two physical Metal
client processes resumed at tick 60 in all five cases, with journal
agreement and 4086 drops in 16684 gameplay packets. First fresh checkpoint
elapsed 4.211, 4.004, 4.647, 4.382 and 4.433 s. This local control
network test does not measure internet control-plane outages.
The earlier baseline already met five seconds with fast leases in one
trial. Do not attribute the entire difference to concurrent ticket creation.

b8a0b00080bc447c87f0bdf38d30cd3f799f6507 integrates the
[dual GPU rerun](strata51-gallery-pressure.md) including Vulkan
readback on Android API 35. Next repeat Mac quick and review desktop
coverage separately.

## Additional desktop jobs

7746488b3edcd81d4f76dae5a8bc15e682e04754 records desktop checks in
the sprite-deformation, ecs-planet-surface-lights and vivid-humanoit
manifests. [Verification](../evidence/desktop-components-8be861b634.json)
checks the [job logs](https://github.com/chromealex/AIVERSE/actions/runs/50862881234)
from 3a6805c9932571efa83d52a17e52309af6b1ab5b. This CI-only branch
enables existing tests and adds registration on Linux. It does not
include the new recovery or Studio bake fixes. The nine CTest cases
and three MCP scripts passed on all four jobs. Windows failed in a
separate headless arena case while the graphical scenario passed.
Review network results independently. Physical MIMIC camera acceptance
was explicitly deferred to the manual pass by the owner.

## Mac physics-enabled follow-up

7f1363c9d0c2aa6d041910c3a48aab1cec85d88b adds
[ten additional Mac tests](../evidence/desktop-mac-7205462b16.json)
and two MCP checks to the same three manifests. B points to the physics
build on 967ea1b8ca5cec5bfc0a7b5ae6d872ce947a7590 with unchanged source
for these targets. Q holds private logs. No tests were skipped.
The separate quick gate on 8be861b634fdc46fad8c70fcf0cc1c3e82c654bd
passed 1075 of 1082 with seven skipped. Keep a distinct gate for any
subsequent change to test code or runtime.

## Final integration

1ce315261e7aaf3f859949551f3816c0e86821e4 records the
[Windows WebView2 result](mimic-webview2-510.md). No camera was used.
The [four-runner Place profile](https://github.com/chromealex/AIVERSE/actions/runs/50877761406)
passed with 20 additional Windows runs. See [the prior failures and
observer change](replica-platform-510.md). Changes to the CI matrix
and extra Linux registrations remain on the temporary test branches.

The local integration e0776f72f0c9733a4724962c5f1ee8e8835b9aaa passed
the Mac quick gate with seven build-dependent skips, 1075 pass, no
failure, CTest 4808.76 s. Command at this revision

```sh
./run-tests.sh --quick --build-dir "$Q" --jobs 7 --ctest-jobs 1 --debug-info none
```

Skips were museum_range_assets, video_clip_ops, material_technique_frame,
model_triplanar_frame, prisma_compositor_metal, quake3_bsp_frame and
lens_metal_frame. Two prior runs with two concurrent CTest workers
each failed once. First, authority_server_handoff timed out before
the UDP primary confirmation. Five isolated attempts and five with
concurrent PHYSIS load passed. Second, the fake tool_playtest process
timed out before the first tick. Five isolated attempts passed. Both
passed unchanged in the sequential run (14.91 s and 3.53 s).
The causes of the parallel timeouts are unconfirmed.

The strict run passed 23/54 manifests, with 58 findings for 31 others.
See [remaining dimensions](release-510-acceptance.md). Next complete
manual capture with consent, Studio review, fresh reports and authorized
publication. Main branch and release tags were not changed.
