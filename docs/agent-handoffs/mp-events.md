# Place RPC and events, 5.1.0 wave two

Stage `697e329fdfdba69324d9a7cb512d678b5a3e08a5` on `codex/aiv510-wave2-events`, based on `ed349ad757`.

## Contract

- `engine/net/replica/EcsRpc.h` owns the bounded catalog, codec and per-player ECS inbox. A scene may declare up to 32 routes such as `{"rpc":[{"name":"setPower","target":"gate","field":"Gate.power","event":"powerChanged"}]}`. The matching replication field must allow owner writes. For the player's own character omit target from replication and omit it or use an empty string in rpc.
- `apps/place/PlaceProtocol.h` and `apps/place/PlaceProtocol.cpp` reserve reliable channels 9–11 and omit the catalog from the public scene. `apps/place/PlaceClient.h`, `apps/place/PlaceClient.cpp`, `apps/place/PlaceServer.h`, `apps/place/PlaceServer.cpp` handle requests, acknowledgments, owner-only events and consumption. A call writes the declared field through the existing ECS validation path. Only accepted calls reach the server inbox. Server emit validates an independent value without writing the field. Event request zero indicates an unsolicited event.
- `engine/net/replica/EcsRpcLua.h` offers opt-in `openRpcClient` and `openRpcServer` bindings. The endpoint must outlive the VM. Use `rpc.call(id, name, value)` and `rpc.take()` on the client, `rpc.take(slot)` and `rpc.emit(id, name, value)` on the server. No network-selected script functions are executed. Host applications install their own endpoint before running a script.
- Each inbox keeps the newest 64 messages. Drain regularly. Reads discard revoked leases. Local call refusal returns zero in C++ and malformed Lua arguments return nil. Transport drops or revoked leases may leave requests without a reply.
- GPU-TWIN exemption covers bounded I/O, authority checks and Lua adapters.

## Evidence and integration

`git diff --check ed349ad757..HEAD` and the staged privacy scan passed. `tests/place/place_tests.cpp` adds `owner_rpc_replies_events_and_lua` and `CMakeLists.txt` links Lua to `aiverse_place_tests`. The integrator owns compilation and CTest `place` on the combined tree. No local build or test run here. Verify both rpc and prefabs are stripped by staticPart when integrating parallel work.
