# Structured demo state · 2026-12-17

Continuation from c632ff07527e28bbf5e294c252e6a84bf7194a64 on codex/50-e44-adapters.
Move strategy v4 and workshop v8 runtime state to typed ECS resources and use the existing
library adapters only at archive boundaries. Preserve scalar, array and checksum order.
Compare old and new factories, command outcomes, deep and COW rewind, malformed saves,
load continuation and runtime cost. No platform, network, SDK or outer format changes.
