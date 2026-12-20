# Multiplayer wave eight

Planned on 5.1.0: reliable public replication of selected native fracture, deformation and plant state. Inspector controls, late join and lifecycle checks.

2682268f8c9919fbd61122ffa3ab05b2c6b346f6 - docs/features/multiplayer-wave-eight.json, docs/agents/feature-policy.json, docs/devlog. Python 3.12 feed, whitespace and privacy checks passed. Next integrate explicit public world streams, native codecs and Studio.

55c14f4f72dea68005129adb4286330824dac9a8 - apps/studio-web replication inspector and policy. Vite build and 24 Node tests passed.
d358c31d6a7d1025b6218bd6d746539be1762533 and 8a7b50f77147d927385d7765fab2e773c846336f - engine/net/replica/DamageReplica.h and PlantReplica.h. Standalone syntax checks passed.
c3f1de3ccf171093cf523e9856435c1a182810e4 - apps/place/PlaceProtocol.cpp, PlaceServer.*, engine/net/replica/EcsEntities.h and WorldReplica.h. Fixed a trailing blank line found during staging. Built aiverse_place on macOS. Next verify native state transitions and late join.

e34934421e78c4575f466ca378b87a22a8ca2be0 - tests/place/place_tests.cpp, examples/place/arena.json and tests/editor/replica_fields_mcp.py. Both new native tests passed 38 checks, including a 145-point multi-field update, max uint64 plant key, grass lineage, oversize retirement, late join, deletion and malformed policies. Browser inspector saved Sprite, species 7 and full-width plant key. Next project into the existing client ECS mirror.

2177842d66974c34b3546556f590887bea915e64 - apps/place/PlaceClient.*, engine/net/replica/EcsMirrors.h and WorldReplica.h, tests/place/place_tests.cpp. Client ECS tracking, replacement and retirement passed 32 checks. Malformed declarations and payloads passed 13 checks. Next verify bundled Studio, MCP and native regression suites.

2994df56e9284737d18ce07d5cfdb02ce888e937 - docs/multiplayer-wave-one.md and skills/network/aiverse-replica/SKILL.md. [Test record](../evidence/multiplayer-wave-eight-2994df56e9.json) covers five native suites, 24 Node tests, graphical reconnect and MCP policy save and launch. [Inspector](../evidence/multiplayer-wave-eight-state.png) saved the three channel settings using a browser file fixture. Only the native stream tests seeded live ECS data. The bundled arena declares channels without creating new ecology, fracture or deformation state. Applications consume client mirrors for presentation. Next squash into 5.1.0. Other hosts and public release pending.
