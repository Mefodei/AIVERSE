# 5.1.0 development integration and site

Main base 773b14710f9c5ed8d7ec6a7343a35e13c756c2af.
The user authorized main integration and website publication, keeping
physical camera capture for manual acceptance. There is no release tag
or editor package publication in this operation.

## Roadmap and rechecks

38fe19dd481878a118cd6de266c2e65181fb8da3 updates docs/devlog/systems.json,
the sprite entry and both generated indexes. Of 65 roadmap rows, 56
are done, MIMIC remains in progress and eight are planned. VIVID's
measurement adapter is experimental. The Studio import check uses
synthetic GLB, PLY and SPZ files only, without inference or a real
licensed FLiTo export. The STRATA acceptance covers actual Metal and
Android Vulkan runs. This records the integration scope, not a release.

39878212b7c0006bead2fbf40619e36ccd76228d records 13 repeated reports
under docs/evidence with suffix 38fe19dd48, updating 19 manifests whose
declared paths include the live site feed. Commands, SHA and digests are
in each JSON. Earlier results remain in the repository. No code, demo,
or site content changed between the quick candidate and these reports.

- [Web](../evidence/pub4-web-38fe19dd48.log.txt) and
  [portal](../evidence/pub4-portal-38fe19dd48.log.txt) verified both demos,
  nine languages, 337 entries, 1,404 pages, 699 media files, the mobile sky
  fixture, and actual interactive popups in English and Russian. Cold and
  cached ecology input took 488 and 107 ms on the local server.
- [Workshop](../evidence/pr657-workshop-38fe19dd48.log.txt) passed 82 cases.
  The two graphical clients agreed in both phases. First fresh checkpoint
  took 3.421 seconds directly and 18.236 seconds under the loss relay with
  standard leases. This is separate from the opt-in fast recovery profile.
  [Shared](../evidence/pr657-shared-38fe19dd48.log.txt) passed 25 tests.
- Rechecked historical CI logs against unchanged code for network and
  desktop scopes. The local repeat also exercised SIMD, vegetation, Metal
  foliage, sprite and CCD, and the MIMIC recorded hand fixture.
- All 54 manifests were checked with tools/agents/check_feature.py --ready.
  53 passed. tools/agents/audit_compliance.py --base 773b14710f --head HEAD
  reported three diagnostics, all tied to the same MIMIC platform check
  and its dependency status. No unverified camera result was marked passed.

## Main gate

Full Mac quick passed on 38fe19dd481878a118cd6de266c2e65181fb8da3.
Configure, build and CTest passed. 1,075 passed, zero failed, seven skipped
out of 1,082. CTest took 5,743.41 seconds. The command was

```sh
./run-tests.sh --quick --build-dir "$Q" --jobs 7 --ctest-jobs 1 --debug-info none
```

Q is the external Debug test build directory. The skipped tests were
museum_range_assets, video_clip_ops, material_technique_frame,
model_triplanar_frame, prisma_compositor_metal, quake3_bsp_frame and
lens_metal_frame. These were also skipped in wave two. The previously
intermittent tool_playtest and authority_server_handoff passed in 3.95 s
and 15.40 s respectively. No fix is inferred from this run.

The post-test commits only update feature records, evidence and handoffs.
6f5fafb5eb5a642a8eb1fd4c62b16e4789e2f392 records the publication rechecks.
After the squash, verify Site, use the staged demo root on the first
deployment and confirm the published content. Do not tag 5.1.0.
