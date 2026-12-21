# Studio · Mechanics Workshop for 5.2.0

Tested revision 62fe9f5ee312efd874448f07145d5dac9d5381ca. Implementation 72aaedbde7e0b53812e9c7f597339854ed4aeb4a. See the [native example](../../../examples/native/mechanics520/README.md), [combined handoff](../../agent-handoffs/mechanics-520-project.md) and [recorded checks](../../evidence/mechanics-520-project.log.txt).

The existing Inspector and component picker read the same integer fields as the MCP workspace and GameCore. Use the card scope on studio.setProperties. A conflicting map edit requires a fresh inspection. Catalog entries are unavailable on colliders, locked or hidden objects. The map describes initial state. The native installer must be enabled in the host.

On Mac arm64 the Studio session contract passed the catalog, add, duplicate add, field bounds, duplicate target, stale revision, undo, redo and removal checks for all eleven types. The existing web UI passed typechecking, 575 tests and production bundling, with a large chunk warning. The Studio Python suite passed 86 checks. A first local launcher selected a bundled server helper and exited at argument parsing. Selecting the Studio executable explicitly fixed the invocation.

The linked WebView test in tests/studio_plugins/mechanics_workshop.py opened a disposable workshop, checked all eleven cards and changed POLARIS from 75 to 110 N via MCP. The typed Inspector committed 123 N. MCP read the edit, saved the map and the GameCore consumer confirmed 123 N, damage sharing, save and recovery. No new physical bindings or panels. The Mac check used the WebView test controls. Windows, Linux, physical input and full release verification remain open.

![Studio Inspector showing 123 N on the first stand](../../evidence/mechanics-520-inspector.png)
