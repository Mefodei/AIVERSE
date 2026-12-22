# 5.1.0 publication checks

The [inventory and first deployment procedure](release-510-publication.md)
links each publishing dimension to its reviewed article. No release, live
upload, tag, branch push or main integration was performed.

## Assembled site

- 6e38fb08823cd468deb6f122f035a7157ff4796f integrated Studio publications.
- 92570c2027a777c3a115b868599ab5f93818578f added sprite media and the digest.
- 2e062fb5ca859cc6298202694854b7ade94a994a integrated network articles.
- 99e6ca9dee543b6f30df9d3208184c8503b4bcc4 integrated ecology and completed
  the combined site. All publication source and demo checks used this tree.
- 0760664702dd682b4897bd459c451ded1b867069 added ecology evidence.
- cfdb52f16d3f31b64c0e364edbae9e5fa8908d2a rechecked four historical
  network job logs and added missing dependency and roadmap links.
- e06d3d33d65524bd7a45fab541896f1e11427010 refreshed the remaining
  sprite, vegetation, SIMD and MIMIC checks. All 30 publication manifests
  passed tools/agents/check_feature.py --ready in three groups of ten.

## Results and limitations

See docs/evidence/pub4-*-99e6ca9dee.json for argv, git revision and
digests. The build directory variables are described in [wave three](qa-wave-three-510.md).
The web and portal reports use Q/p4 for the two demo roots, Playwright
installation and local site. EMSDK selects the pinned 6.0.13 SDK.

The [combined package](../evidence/pub4-web-99e6ca9dee.log.txt) passed
cold and repeat visits, mobile emulation and English and Russian controls.
One local ecology trial at 80 ms latency and 20 Mbps took 425 ms cold and
97 ms cached to reach the first confirmed input. These are individual samples.
The optional mobile sky check initially skipped without a fixture. A run
against the distinct night demo timed out waiting for the mobile canvas.
[The complete repeat](../evidence/pub4-portal-99e6ca9dee.log.txt) built
the intended mobile fixture and passed all 12 tests, plus four actual
system-page modal interactions. A second build in a separate output
directory reproduced all five pinned demo digests.

[Sprite and CCD](../evidence/pub4-sprite-99e6ca9dee.log.txt) passed
nine cases and dense guard measurements. [Mac](../evidence/pub4-mac-99e6ca9dee.log.txt)
passed ten CTests plus MCP. [Ecology](../evidence/pub4-eco-99e6ca9dee.log.txt)
and [Metal foliage](../evidence/pub4-bench-99e6ca9dee.log.txt) exercised
history, persistence, release of grass sites, plant preview and wind.
The [SIMD](../evidence/pub4-simd-99e6ca9dee.log.txt) repeat included
native, WebAssembly and compiler checks. The [MIMIC](../evidence/pub4-mimic-99e6ca9dee.log.txt)
repeat used prerecorded ASL only. The desktop and platform reports
rechecked prior CI logs and do not claim new hosted builds.

Next verify the Workshop and TRANSMUTE reports on this candidate. Confirm
remaining release scope and physical camera separately. No merged-tree Mac
quick run for this branch. Run it before integration.

## Final verification

0602c5a44118a607e38d9fea0dfa3e80f50fc38d integrates the Workshop and
TRANSMUTE repeats, with [handoff](workshop-publication-510.md) at
dbf6bb66d0db2da7d499a0a558fba1493e41e926. The 25 shared and 82
Workshop cases passed. Standard recovery with losses took 15.861 s.
This sample does not test the separate fast recovery setting.

On 0602c5a44118a607e38d9fea0dfa3e80f50fc38d the full inventory was checked
in four partitions with tools/agents/check_feature.py --ready. Only
video-mocap platforms remained open. The broader compliance audit also
found stale Motion Director and LightBake references outside this list.

1b549c21e82cc1032a84b423c12364aa57de5134 refreshes those two references.
[Motion Director](../evidence/pub4-motion-0602c5a441.json) reused the
previous flag-off helper after checking the relevant registration sources.
Five interop tests skipped without the collaboration host. With the host
set the full Studio web suite passed 580/580. [LightBake](../evidence/pub4-bake-dbf6bb66d0.json)
repeated 178 bake checks, 48 Metal shader variants, Studio terrain and
lighting, MCP and site brand checks. The first combined shell command
did not propagate a failed Python import through an AND list. Discarded
that attempt. Installed fonttools, brotli and skia-pathops under the
isolated dependency directory, then ran independent fail-fast commands.
All six font archives and 120 font files passed. Both updated manifests
passed the strict check. Neither stage changed engine or site sources.

ENDcat >>docs/agent-handoffs/qa-wave-four-510.md <<'END'
Final tools/agents/audit_compliance.py --base 773b14710f --head HEAD
on 1b549c21e82cc1032a84b423c12364aa57de5134 covered 54 changed manifests.
It remained red with three diagnostics for the same unrun video-mocap
platform dimension and dependency readiness. No stale evidence remained.
The changed-file audit and roadmap inventory are separate selections.
Keep the physical camera for manual acceptance. No merged-tree Mac quick,
main integration, deployment or release in this wave.
