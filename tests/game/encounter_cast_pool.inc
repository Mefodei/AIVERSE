#include "engine/game/EncounterCastArchive.h"

TEST(encounters_cast_identity_overlap_source_death_and_restore) {
    namespace combat = game::lg;
    using game::EncCast;
    using game::EncounterCasts;
    combat::TelegraphSet defs;
    defs[1].id = 1;
    defs[2].id = 2;
    defs[2].cancelOnSourceDeath = false;
    World simulation;
    simulation.enableCowSnapshots();
    simulation.setResource<EncounterCasts>();
    const Entity caster = simulation.create();
    auto start = [&](int64_t instance, int64_t attack, Entity source) {
        auto begun = combat::beginTelegraph(defs, attack, instance, 0, int64_t(source.packed()) + 1, 1, {}, {});
        CHECK(begun.has_value());
        EncCast cast;
        cast.t = begun.value();
        cast.caster = source.packed();
        cast.owner = 1;
        cast.attack = uint16_t(attack - 1);
        return game::appendEncounterCast(*simulation.resource<EncounterCasts>(), std::move(cast));
    };
    const Entity first = start(1, 2, caster);
    const Entity middle = start(2, 1, caster);
    const Entity last = start(3, 2, caster);
    World snapshot = simulation;
    simulation.destroy(caster);
    const Entity other = simulation.create();
    CHECK(other.index == caster.index && other != caster);
    auto& casts = *simulation.resource<EncounterCasts>();
    for (Entity id : casts.order) {
        auto& cast = casts.world.get<EncCast>(id);
        combat::CasterPose pose;
        pose.alive = simulation.alive(Entity::fromPacked(cast.caster));
        CHECK(!pose.alive);
        auto result = combat::stepTelegraph(defs, cast.t, 1, pose, {}, {});
        CHECK(result && cast.t.live == (id != middle));
    }
    game::retireFinishedCasts(casts);
    CHECK(!casts.world.alive(middle));
    const Entity fresh = start(4, 1, other);
    CHECK(fresh.index == middle.index && fresh.gen != middle.gen);
    CHECK(casts.order == std::vector<Entity>({first, last, fresh}));
    CHECK(!casts.world.tryGetConst<EncCast>(middle));
    CHECK(casts.world.get<EncCast>(last).caster == caster.packed());
    const auto& original = *snapshot.resourceConst<EncounterCasts>();
    CHECK(original.world.alive(middle) && !original.world.alive(fresh));
    CHECK(!original.world.tryGetConst<EncCast>(first)->t.stepped);

    std::string legacy, bytes;
    Archive old(&legacy), writer(&bytes);
    uint32_t n = 3;
    old(n);
    for (Entity id : {first, last, fresh}) {
        auto& c = casts.world.get<EncCast>(id);
        combat::io(old, c.t);
        old(c.caster, c.owner, c.attack, c.damageMilli);
    }
    game::ioEncounterCasts(writer, casts, defs.size());
    CHECK(writer.ok() && bytes == legacy);
    Hasher a, b;
    a.str(legacy);
    b.str(bytes);
    CHECK(a.value() == b.value());
    Archive reader(legacy);
    game::ioEncounterCasts(reader, casts, defs.size());
    CHECK(reader.ok() && !reader.remaining() && casts.order.size() == 3);
    CHECK(!casts.world.alive(first) && !casts.world.alive(last) && !casts.world.alive(fresh));
    CHECK(casts.world.get<EncCast>(casts.order[0]).t.id == 1);
    CHECK(casts.world.get<EncCast>(casts.order[1]).t.id == 3);
    CHECK(casts.world.get<EncCast>(casts.order[2]).t.id == 4);
    std::string again;
    Archive repeat(&again);
    game::ioEncounterCasts(repeat, casts, defs.size());
    CHECK(again == bytes);
    auto rejects = [](const std::string& data, size_t count) {
        EncounterCasts invalid;
        Archive read(data);
        game::ioEncounterCasts(read, invalid, count);
        return !read.ok();
    };
    CHECK(rejects(bytes.substr(0, bytes.size() - 1), defs.size()));
    CHECK(rejects(bytes, 1));
    bytes[4] = 3;   // duplicate/out-of-order instance ID
    CHECK(rejects(bytes, defs.size()));
    simulation = snapshot;
    CHECK(simulation.alive(caster));
    CHECK(simulation.resourceConst<EncounterCasts>()->world.alive(middle));
}
