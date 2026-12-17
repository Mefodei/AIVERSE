#pragma once
#include <aiverselib/systems/Persistence.h>

namespace workshop_demo {
struct Workshop {
    aiverse::lib::systems::ReservationBook book;
    aiverse::lib::systems::SequenceState sequence;
    aiverse::lib::systems::LootState loot;
    int64_t capacity = 10, lastLoot = -1;
};
void initialize(Workshop&);
bool step(aiverse::Simulation&, Workshop&);
bool read(const aiverse::game::NativeState&, Workshop&);
void write(aiverse::game::NativeState&, const Workshop&);
}
