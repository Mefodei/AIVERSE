# Release and roadmap refresh · 2026-12-20

Base f537b3ef4e8b9e5780a5647d9d263df9868535c3. Editorial candidate 88eb55b1e7a2abef43a2ec4032ce06d7e6274a34.
The [Site rebuild](https://github.com/chromealex/AIVERSE/actions/runs/50588913597) restored the published 5.0.0 release and count of ten after the release commit skipped CI.

Compared docs/devlog/systems.json with v5.0.0 and 1c828c54da7561e206e37b986ce48a6d792eac90.
Marked 33 delivered items done on release day. Device profiling, Galaxy A05s frame rate, camera capture and XR/AR remain active without a promised tag. Of 45 items targeting 5.1.0, 37 are active. Updated the preview in docs/devlog/releases.json and regenerated docs/devlog/live/site.json.

- git diff --name-status --no-renames origin/main HEAD and git diff --check origin/main HEAD showed only the three JSON files and no whitespace errors.
- python3.12 -B tools/agents/audit_compliance.py --base origin/main reported zero errors.
- python3.12 -B tools/site/build.py feed was stable on repeat. The check command validated 319 entries without errors.
- python3.12 -B tools/site/build.py build --out "$BUILD_ROOT/site500sync" and node tests/site_live_parity.mjs "$BUILD_ROOT/site500sync" passed across nine languages. Checked published release records against the tag and all 986 roadmap keys against the version branch.
- Mac quick NOT RUN. Only editorial site metadata, generated JSON and this handoff changed.

Next verify Site, Pages and both public languages after the squash. Keep release metadata in sync on 5.1.0.
