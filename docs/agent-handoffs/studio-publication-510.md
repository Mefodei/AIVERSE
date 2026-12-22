# Studio publishing materials for 5.1.0

Branch `codex/qa-publishing-vertex-510`. Base and fixture run
`3570cfa87003f49f23856c0924fb15ceaeb687a9`. Materials commit
`e6509f1f5b86310332e2e18d37fbc39eced6b988`.

## Studio

[Reproduction command](../evidence/studio-publication-510.json) and
[run log](../evidence/studio-publication-510.log.txt). Set ST to the native
Mac Studio executable, MCP to aiversemcp, CONV to splatconv and Q and
TMPDIR to isolated scratch space on the build volume. Reused the Mac host
from the Studio QA build. The first three log hashes identify the binaries.
The last three identify the following panel captures, in order.

- [Static geometry](../evidence/studio-publication-510-static_geometry.png).
  The command line importer rejected missing acknowledgements and copied
  all three synthetic GLB, PLY and SPZ files byte for byte with test
  declarations. We added the imported GLB to the fixture scene and reopened
  it in a fresh Studio process and profile. MCP found the Vase node and
  one point per scan. Gallery retained LOD and the budget remained 16 MiB.
  This is the result of import. There is no photo generation UI.
- [Build acceptance](../evidence/studio-publication-510-approved.png).
  All three declarations accepted after opening the project again.
- [Build veto](../evidence/studio-publication-510-denied.png).
  Changed only the synthetic PLY declaration to denied. Studio flagged
  sample.ply and blocked release. MCP agreed. Restored and verified the
  original ledger bytes. No build was distributed.

The first crop was tight around the GLB row. Repeated the full procedure
with a taller panel crop. All three final captures were reviewed visually.
No weights, model inference, real FLiTo export or grant. A real export
remains untested without permission.

## Editorial verification

Updated the 2026-12-20 entries under `docs/devlog/entries` and regenerated
`docs/devlog/live`. The corresponding five manifests under `docs/features`
record local material readiness only. The editor tool exception in the
[site contract](../agents/contracts/release-site.md) applies to these
Studio controls. The internal ECS migration has no new visual output.

- [STRATA](../devlog/entries/2026-12-20-strata-vertex-pages.json) separates
  the saved UI budget from [Metal and Android Vulkan measurements](../evidence/strata-dual-510.log.txt).
- [VIVID](../devlog/entries/2026-12-20-vivid-humanoit.json) shows Iris at
  160 and 180 cm. The [plugin catalogue](../../tools/studio-plugins/catalog.json)
  and [GitHub releases](https://github.com/chromealex/AIVERSE-SDK-HumanCreator/releases)
  agreed on v0.2.0 on 2026-12-22. The catalogue targets Studio below 5.0.
  The development adapter for 0.3.0 remains separate and unreleased.
- [Controlled import and asset-license-ledger](../devlog/entries/2026-12-20-flito-image-to-3d.json)
  link to the asset policy and use all three new captures.
- [ECS](../devlog/entries/2026-12-20-ecs-planet-surface-lights.json)
  describes data ownership, save compatibility and the light bake check.

Ran the following locally with an isolated output directory.

```sh
python3.12 -B tools/site/build.py feed
python3.12 -B tools/site/build.py check
python3.12 -B tools/site/build.py build --out "$Q/published-site"
python3.12 -B tools/site/build.py check --site "$Q/published-site"
python3.12 -B tools/readme/check.py
```

Both site checks passed with 326 entries. The build produced 1,404 pages
in nine languages and 664 media files. Nine README files passed. The root
and Russian devlog indexes contain only titles for each entry. Checked
the full daily files under `devlog/2026-12-20.json` in both locales.
Titles, summaries, body text, verification notes, limits and captions
matched the four source entries. All seven linked images were byte-identical
to their sources in each locale.

Strict checks require a clean checkout. Repeated after committing the
materials. The five manifests passed `check_feature.py --ready`.
Strict `audit_compliance.py --base 3570cfa870 --head HEAD` also passed
for five manifests with zero errors.

Next the integrator should combine the separate roadmap and preview edits,
regenerate the feed and check the merged tree including Mac quick.
Verify live pages and media after deployment. No deployment, push,
plugin release or engine release in this stage.
