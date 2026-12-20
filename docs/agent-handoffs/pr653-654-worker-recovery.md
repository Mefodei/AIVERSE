# Match recovery during PR 653 and 654 verification

Tested commit 1aa40f6735535002acc9151f90cd274ee8f35dc3 on codex/pr653-654-51.
The Mac quick run started at 32face5ac6 and the original standalone repeat
timed out waiting for the restored match. A controlled reproduction expired
the spare process's idle timer after allocation but before the reply.
It failed on the old pool and passed with the fix. This confirms a race,
although the original timeouts alone do not prove their cause.

tools/online/server.py keeps local workers with unresolved recovery requests
out of idle shutdown. tests/online/online_backend_test.py forces this race.
docs/online-backend.md and the devlog describe the change.
The standalone suite passed in 58.50 seconds and passed again on the clean
commit. See [recorded run](../evidence/recovery-pending-1aa40f67.json).
Two secure peers agreed after snapshot replay and genuine idle shutdown passed.
This check used the backend fixture, without graphical clients.

Next check the combined Mac gate and outstanding release requirements in
docs/features/multiplayer-wave-eleven.json before integration.
