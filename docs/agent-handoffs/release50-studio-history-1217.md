# Studio document history • Mac replay, 2026-12-17

Evidence commit `dc8ce2a3d8003322a0071df10c17222b0d283d78` records clean `33daf99f1fd7922dcfe713a236b8941eaa67b2fa`. Shared build `4412f941cb7e3615a29ba7c3eb36533d44fe319f` has the same code. The replay verifies the source revision, documentation-only delta and library timestamps. Existing December 4 linked-history work was integrated. No other active checkout owned this verification. No source, policy, CI or publication changes.

## Native checks

The cached Studio app had different sources. The replay uses the current Mac GameCore and editor libraries, SQLite, the asset catalog and transfer objects from aiversemcp, and test translation units compiled serially from the matching checkout. Editor flags were redirected to one source tree because mixing header copies in a preliminary build caused duplicate declarations. The probe links one x86_64 test at a time with unused sections stripped. The current build is unoptimized, so the timings should not be compared with the December release run.

An intermediate run at the same source revision failed in StudioSessionTests.cpp when the local agent fixture did not create its fixture-ready file within 150 polls of 30 ms. Its preliminary report log SHA256 was d59f4e1c871662f27469625e6aa82e5dbbd0b7b047ab1d8b52d96f07c3091991. An earlier isolated run passed. The full recorded rerun started with StudioSession and kept all assertions, including that timeout, unchanged. The cause of the intermittent failure remains unresolved.

The four unmodified CTest entry points for owner history, catalog, transfers and StudioSession passed. The separate `--asset-history-scale` run indexed 4,096 generated 1 KiB files in 32 folders and completed authenticated loopback calls and native assertions. It exercises paired operations, failures, retries, undo, redo, delete and trash recovery. One early analysis expected 31 calls to studio_owner_history alone. Checking the old and current logs showed that the 31 measured reads cover 23 studio_owner_history, 6 studio_asset_history and 2 studio_agent_history_list calls. The recorded rerun verifies all three counts separately.

- Median of 31 linked reads **16.3227 ms**. Owner-only median **14.4838 ms**.
- One catalog page 196.043 ms, move commit 1913.64 ms, delete 2023.13 ms and trash restore 919.995 ms.
- The report retains individual read timings. Polling, SQLite and filesystem activity affect the measurements. The fixture has no throughput threshold.

## Web and tooling

Native MCP registration matched the manifest. The loopback fixture above exercised the history tools. The catalog, strict skills audit and local site check passed. The source-only Python run skipped a Vite bundle test. Isolating the web build initially omitted type-blocks.json and the engine branding asset. A separate preflight left five collaboration checks skipped without a native host. The final run supplies the original sibling sources and aiverse_collab_web_host. TypeScript, 10 focused history tests and all 545 web tests passed. The history cases are part of that total. The Vite build supplied the real bundle for 77 Studio tool tests, zero skips. An intermediate log parser also mistook the word skipped in two successful Python test names for a skip. The recorded parser requires exactly 77 individual ok results and a clean unittest summary. Earlier incomplete runs are excluded from passing evidence.

## Replay

The tested commands and their output are in `docs/evidence/release50-studio-history-1217.json` and its sibling `.log.txt`. From the evidence commit export the matching Mac build as `$B`, an empty scratch directory on the build volume as `$N`, and the compatible Studio node_modules directory as `$WEB_MODULES`. Run

```sh
python3.12 -B -c 'import json,subprocess; subprocess.run(json.load(open("docs/evidence/release50-studio-history-1217.json"))["argv"],check=True)'
```

Only `docs/features/studio-document-history.json` changes with this handoff. No packaged Studio UI acceptance, Windows or Linux result is inferred. Next run those checks on their respective platforms before claiming parity.
