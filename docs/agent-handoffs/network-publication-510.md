# Network publication material for 5.1.0

Base `3570cfa87003f49f23856c0924fb15ceaeb687a9`. Local stage `e2a208564cc55c8736802d4d0efc74ae9bc42fd6` on `codex/network-devlog-510`. The stage updates eight RU/EN entries, the 21 corresponding roadmap rows and network description in `docs/devlog/systems.json`, the generated `docs/devlog/live/` feed and only the publishing check in the manifests below. It leaves the historical publication inventory unchanged.

| Entry | Manifest IDs in docs/features | Frames |
| --- | --- | ---: |
| [2026-12-22-network-lobby](../../docs/devlog/entries/2026-12-22-network-lobby.json) | multiplayer-wave-nine, multiplayer-wave-ten | 2 |
| [2026-12-22-network-mill](../../docs/devlog/entries/2026-12-22-network-mill.json) | multiplayer-wave-two, multiplayer-wave-three | 4 |
| [2026-12-22-network-place-scene](../../docs/devlog/entries/2026-12-22-network-place-scene.json) | multiplayer-wave-one, project-place, replica-fields, typed-ecs-replication, replica-visuals | 3 |
| [2026-12-22-network-prediction](../../docs/devlog/entries/2026-12-22-network-prediction.json) | multiplayer-wave-six, multiplayer-wave-seven, multiplayer-wave-eight | 3 |
| [2026-12-22-network-recovery](../../docs/devlog/entries/2026-12-22-network-recovery.json) | multiplayer-wave-eighteen | 1 |
| [2026-12-22-network-region](../../docs/devlog/entries/2026-12-22-network-region.json) | multiplayer-wave-fifteen, multiplayer-wave-sixteen, multiplayer-wave-seventeen | 3 |
| [2026-12-22-network-traffic](../../docs/devlog/entries/2026-12-22-network-traffic.json) | multiplayer-wave-four, multiplayer-wave-five | 3 |
| [2026-12-22-network-world](../../docs/devlog/entries/2026-12-22-network-world.json) | multiplayer-wave-twelve, multiplayer-wave-thirteen, multiplayer-wave-fourteen | 3 |

## Scope

Publishing passes cover local preparation of the feature materials. The [site contract](../agents/contracts/release-site.md) allows Studio captures for editor tools and an explicit browser limitation for unsupported scenarios. Place uses native UDP groups. Server supervision, worker processes, shared exclusive locks and regional recovery need hosts outside the browser. Each article explains its specific limit. No web demo, external upload, production verification, release, tag or push occurred.

The articles reuse 22 repository PNGs under `docs/evidence/`. The mill comparison is a native Metal client with default radii and radii of two units respectively. See [the capture record](multiplayer-wave-three.md). Studio captures include real UI components with sample values and test bridges. Example metrics and identifiers do not describe a production deployment. The tick 96 to 150 comparison comes from [the previous recheck](network-510-recheck.md). No gameplay or GUI tests were rerun for this editorial change.

## Local verification

- Reviewed all selected frames visually and screened PNG chunks and local OCR output. Apparent network hosts and long identifiers in the transfer controls are loopback addresses and the synthetic world ID. No private paths or personal data found.
- Ran `python3.12 -B tools/site/build.py feed`, `check`, `build --out "$SITE"`, and `check --site "$SITE"`. Both checks reported 333 entries and zero errors. Local output contained 9 languages, 1,404 pages and 682 media files.
- Compared English and Russian daily output for 2026-12-22 with all eight entry sources. Titles, summaries, paragraphs, verification, limitations, links and captions matched. All 22 media references per language resolved to byte-identical copies. Git whitespace and staged privacy checks passed.

- Structural validation passed for 21 manifests. A clean `--ready` run at the stage SHA returned four freshness errors. `multiplayer-wave-one`, `project-place`, `replica-fields` and `typed-ecs-replication` include `docs/devlog/live/site.json` in the scope of `network-platform-a738060947.json`. The feed changed with these articles. Recheck that scope after the final feed merge. The other 17 had no reported errors.

The integrator should merge the source records alongside the other daily entries, regenerate the combined feed and rerun checks. Verify the Site deployment and both public languages after authorized publication. Keep the release decision separate.
