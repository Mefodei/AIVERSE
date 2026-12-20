# Studio Online lobby settings

636af45efa8388f03c0ef308328bdcd7ec037d51 adds apps/studio-web/src/panels/LobbySettings.tsx and lobbyPolicy.ts to ToolPanel.tsx. The online panel uses studio.op with expectedProject and an opaque expectedRevision for online_rooms_get and online_rooms_set. It displays capacity for each queue, requires explicit permission for listing and leaves invite-only rooms available. Reload re-reads the project after external edits.

Ran node --experimental-strip-types --test apps/studio-web/tests/lobbyPolicy.test.mjs. Three passed, covering revision preservation, size validation, disabled state and team capacity. Staged whitespace and privacy checks passed. Next integrate the native operations, run the web build and capture the browser fixture with the release integrator.
