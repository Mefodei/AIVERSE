# AIVERSE 5.0 project migration and match files

Base 08bcf4323df35bcc79960bf6eb946b77d1edd8e0. Keep the module-specific archive layout and numeric mode. Give 5.0 saves a distinct signature shared with cloud metadata readers. Require replay v3. Refuse earlier files before modifying live state and direct players to the original game version. Provide a bilingual project migration guide. No converter, change to rollback snapshots or external project edits.

Planned verification includes compact and extended save layouts, v17 and earlier rejection, replay v1/v2 rejection, current round trips and cloud metadata. NOT RUN at scope reservation.

## Mac file boundary checks

4e9892c65fec117b821706b1eb87a8c5dbfd68e7. SaveFormat.h, Simulation.cpp and Online.cpp now share the AVS5 generation. Replay.cpp rejects pre-v3 input. MatchFiles.h checks the old signature before map lookup. See docs/migration-5.0.md and docs/migration-5.0.ru.md.

Rebuilt the changed translation units and four test programs with Clang and the Debug build flags. Linked the changed objects against the existing Mac libraries. The first compilation hit a duplicate test variable, corrected before commit. Reran on the clean commit with the commands in docs/evidence/migration-match-50-mac.json. PASS native ECS persistence, online unit, 24 replay checks and PULSE file slots. PASS site check, 310 entries. The concurrent full Mac gate is on the earlier main, not this change. Windows, Linux, mobile and a complete relink remain unverified. Check the combined release tree next.
