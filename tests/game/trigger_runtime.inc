#include "engine/game/GameState.h"
#include "engine/game/TriggerArchive.h"

TEST(trigger_handlers_match_avs5_columns_and_checksum) {
    std::vector<game::TriggerDef> defs(3);
    defs[1].enabled = false;
    game::TriggerState state;
    game::initTriggerHandlers(state, defs);
    state.handlers.dataAt(0).fired.set(255);
    state.handlers.dataAt(2).edge.set(0);
    state.handlers.dataAt(1).inside = {Entity{9, 2}.packed(), Entity{9, 3}.packed()};
    state.vars["counter"] = Real::fromInt(7);
    state.messages.emplace_back("event");
    state.started = true;
    game::initTriggerHandlers(state, defs); // scheduler re-entry must preserve flags
    std::vector<uint8_t> enabled{1, 0, 1};
    std::vector<std::vector<uint8_t>> fired(3, std::vector<uint8_t>(256)), edge = fired;
    std::vector<std::vector<uint64_t>> inside(3);
    fired[0][255] = edge[2][0] = 1;
    inside[1] = {Entity{9, 2}.packed(), Entity{9, 3}.packed()};
    std::string legacy, current;
    Archive oldWriter(&legacy), writer(&current);
    oldWriter(enabled, fired, inside, edge, state.vars, state.messages, state.started);
    writer(state);
    CHECK(writer.ok() && current == legacy);
    Hasher oldHash, newHash;
    for (auto flag : enabled) oldHash.u32(flag);
    game::hashTriggerEnabled(newHash, state);
    CHECK(oldHash.value() == newHash.value());
    Hasher oldArchiveHash, newArchiveHash;
    Archive legacyHasher(oldArchiveHash), hasher(newArchiveHash);
    legacyHasher(enabled, fired, inside, edge, state.vars, state.messages, state.started);
    hasher(state);
    CHECK(oldArchiveHash.value() == newArchiveHash.value());
    Archive reader(legacy);
    game::TriggerState restored;
    reader(restored);
    CHECK(reader.ok() && !reader.remaining());
    CHECK(restored.handlers.size() == 3 && restored.handlers.dataAt(0).fired[255]);
    CHECK(restored.handlers.dataAt(2).edge[0] && restored.handlers.dataAt(1).inside == inside[1]);
    CHECK(restored.vars == state.vars && restored.messages == state.messages && restored.started);
    std::string again;
    Archive repeat(&again);
    repeat(restored);
    CHECK(again == legacy);
    auto rejects = [](const std::string& bytes) {
        Archive read(bytes);
        game::TriggerState invalid;
        read(invalid);
        return !read.ok();
    };
    CHECK(rejects(legacy.substr(0, legacy.size() - 1)));
    auto malformed = legacy;
    malformed[4] = 2;  // non-boolean enabled
    CHECK(rejects(malformed));
    malformed = legacy;
    malformed[7] = 2;  // fired outer count
    CHECK(rejects(malformed));
    malformed = legacy;
    malformed[11] = 1; // first slot count, 257 instead of 256
    CHECK(rejects(malformed));
    malformed = legacy;
    malformed[15] = 2; // non-boolean flag
    CHECK(rejects(malformed));
    std::reverse(inside[1].begin(), inside[1].end());
    malformed.clear();
    Archive unsorted(&malformed);
    unsorted(enabled, fired, inside, edge, state.vars, state.messages, state.started);
    CHECK(rejects(malformed));

    // Before the first scheduler call every column is empty.
    game::TriggerState empty;
    std::string before;
    Archive emptyWriter(&before);
    emptyWriter(empty);
    Archive emptyReader(before);
    emptyReader(restored);
    CHECK(emptyReader.ok() && !emptyReader.remaining() && !restored.handlers.size() && !restored.started);
}

TEST(trigger_handlers_snapshots_isolate_flags_and_area_generations) {
    for (bool cow : {false, true}) {
        World world;
        world.enableCowSnapshots(cow);
        world.setResource<game::GameState>();
        auto& initial = world.setResource<game::TriggerState>();
        std::vector<game::TriggerDef> defs(2);
        game::initTriggerHandlers(initial, defs);
        Entity unit = world.create();
        CHECK(unit.index == 0);
        initial.handlers.dataAt(0).inside.push_back(unit.packed());
        initial.handlers.dataAt(1).edge.set(127);
        World snapshot = world;
        world.destroy(unit);
        Entity replacement = world.create();
        auto& changed = *world.resource<game::TriggerState>();
        changed.handlers.dataAt(0).inside[0] = replacement.packed();
        changed.handlers.dataAt(1).enabled = 0;
        changed.handlers.dataAt(1).edge.reset();
        changed.handlers.dataAt(1).fired.set(255);
        world = snapshot;
        const auto& rows = world.resourceConst<game::TriggerState>()->handlers;
        CHECK(world.alive(unit) && !world.alive(replacement));
        CHECK(rows.dataAt(0).inside == std::vector<uint64_t>{unit.packed()});
        CHECK(rows.dataAt(1).enabled && rows.dataAt(1).edge[127] && !rows.dataAt(1).fired.any());
    }
}
