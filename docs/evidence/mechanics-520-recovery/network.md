# Workshop diagnostic controls

The frozen baseline was 3c3272df40. The updated server and graphical test sources match 878171d257 after newline normalization. The new binaries use the corresponding recovery build. Client, relay and battle tool hashes are listed in that order in base-hashes and updated-hashes. They were checked before and after each run.

Each real test used two independent Metal clients and a temporary copy of Workshop with a second human, disposable local profiles, both regional relays and the local online service. Rules retained all 19 commands. The test read runner and witness HP through the view API. Only player 1 issued commands. The journal check decoded TickBatch, retained raw records only in memory and compared their exact prefixes across rotations. Checks included match, seed, slots, teams, peer states at common rendered ticks and post-switch command effects. Peer observations are predicted frames, sampled per rendered tick. No claim is made for unsampled ticks.

## Before

The pre01 harness guard stopped before launching any test process. In pre02 the initial command window was skipped. No action was sent, making the gameplay assertion inconclusive. The underlying recovery succeeded through t220. No detailed timing trace was retained for pre02. The subsequent dual test sends OATH on the first available frame before expiration. No probe issued an action via direct simulation mutation.

- pre03 PASS. NEXUS t24, OATH t28. Switch observed at t80. A later journal sample from the primary advanced to t100. Both peers restored at t100, with 75/95 HP at t100, followed by NEXUS t111 and HP 60/90. Final t160. Paired samples agreed on 89 + 103 ticks.
- pre04 PASS. OATH t1 before, NEXUS t96 after. Switch t60, restore t80, first new journal t100 after about 15.25 seconds, final t140. Paired samples agreed on 90 + 102 ticks. Final 75/95.

## After

All six runs passed the server recovery, matching resume tick, local start, command and final-state checks. A separate stricter observation that predicted frames must be identical failed on both lossy links. Those failures remain in the logs.

| Probe | Link | Fast | First fresh checkpoint | Restore | Last checkpoint | Paired HP observations |
|---|---|---|---|---|---|---|
| post01 dual | normal | yes | 3.138 s | 60 | 120 | 136 agree |
| post02 dual | simulated 3g | yes | 4.185 s | 60 | 120 | differ t77 to t81 only |
| post03 triple | normal | yes | 3.060 s | 60 | 120 | 130 agree |
| post04 dual | simulated bad | yes | 4.330 s | 60 | 120 | differ t77 to t80 only |
| post05 dual | normal | no | 14.984 s | 80 | 140 | 176 agree |
| post06 triple | normal | yes | 3.029 s | 60 | 120 | 131 agree |

For both lossy links t76 NEXUS appeared on the sender at t77 and on the observer at t82 (3g) or t81 (bad). Both peers agreed on HP 90/100 at restore and 75/95 in the end. There was no reported desync. The new checkpoints preserved the prior command prefix. 3g dropped 598 of 3899 datagrams across both links. Bad dropped 922 of 3728. This was an emulated transport, with no external service or hardware phone.

## Earlier failures and limits

- Earlier 02 was void before the deliberate primary stop. There is no retained reason or evidence of any command. The new harness records the void class.
- Earlier 03 did not satisfy the fresh-checkpoint and new-frame gate in time despite identical observed HP. No command loss was demonstrated. A matched event or a database server address change alone does not demonstrate a fresh agreement.
- Earlier 04 showed a restore tick no higher than t21 after an earlier agreement at t60. The prior 75/95 became 85/95. The test exited before identifying the exact match, restore tick and history. post06 reproduced a possible mechanism offline by giving the old and new Online.accept_checkpoint implementations in-memory copies of actual Workshop agreements t20, t60 and delayed t20. The old implementation fell back to t20 with NEXUS alone. The updated implementation kept t60, including OATH. This establishes the behavior of the two functions under delayed input. It cannot establish the exact delivery order of the earlier failure.

Keep assertions for match identity, seed, slot and team, earliest restore, actual local start and the immutable journal prefix. Require a newly agreed tick after restore and compare both peers after prediction settles. Keep predicted-frame differences as diagnostics. Record whether each command was attempted, committed and visible to both peers. Keep raw player data and service state out of durable reports.
