#pragma once
#include "Encounters.h"
#include "engine/mechanics/EncounterPersistence.h"

namespace aiverse::game {

// AVS5 identifies a cast by t.id. The runtime-only slot and generation are
// private to the resource and must never affect save bytes or checksums.
inline void ioEncounterCasts(Archive& a, EncounterCasts& casts, size_t attackCount) {
    auto fields = [&](EncCast& c) {
        lg::io(a, c.t);
        a(c.caster, c.owner, c.attack, c.damageMilli);
    };
    const auto count = a.count(casts.order.size());
    if (a.writing()) {
        for (Entity id : casts.order) fields(casts.world.get<EncCast>(id));
        return;
    }
    for (Entity id : casts.order) casts.world.destroy(id);
    casts.order.clear();
    int64_t previous = 0;
    for (uint32_t i = 0; i < count && a.ok(); ++i) {
        EncCast cast;
        fields(cast);
        if (!a.ok() || cast.t.id <= previous || cast.attack >= attackCount ||
            cast.t.attack != int64_t(cast.attack) + 1) { a.fail(); return; }
        previous = cast.t.id;
        appendEncounterCast(casts, std::move(cast));
    }
}

} // namespace aiverse::game
