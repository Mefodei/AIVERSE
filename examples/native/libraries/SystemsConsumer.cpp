#include "Workshop.h"
#include <aiverselib/systems/EngineMechanics.h>
#include <array>
#include <stdexcept>

namespace workshop_demo {
using namespace aiverse::lib::systems;
void initialize(Workshop& w) {
    if (reserve(w.book, Quantities{{1,w.capacity}}, 1, 1, {{1,3}}) != ReserveResult::Ok)
        throw std::runtime_error("workshop initialization failed");
}
bool step(aiverse::Simulation& sim, Workshop& value) {
    Workshop next = value;
    Quantities stock{{1,next.capacity}};
    const std::array<ActionStage,1> plan{{{1,200,220}}};
    if (next.sequence.phase == SequencePhase::Ready || next.sequence.phase == SequencePhase::Running) {
        bool accepted = true;
        const bool advanced = advanceSequence(plan,next.sequence,sim.tick(),
            [&](auto) { return next.book.tickets.count(1) != 0; },
            [](auto) { return StageResult::Complete; },
            [&](auto,bool completed) {
                accepted = (completed ? commit(next.book,stock,1,1) : release(next.book,1,1)) == ReserveResult::Ok;
            });
        if (!advanced || !accepted) return false;
    }
    if (next.sequence.phase == SequencePhase::Complete && sim.tick()%20 == 0) {
        const std::array<LootRow,2> rows{{{1,9,false},{2,1,true}}};
        auto reward = rollSimLoot(sim,rows,{3},next.loot);
        if (!reward) return false;
        next.lastLoot = *reward;
    }
    next.capacity = stock.at(1);
    value = std::move(next);
    return true;
}
bool read(const aiverse::game::NativeState& in, Workshop& w) {
    auto book = loadReservations(in,"workshop.reservations");
    auto sequence = loadSequence(in,"workshop.sequence");
    auto loot = loadLoot(in,"workshop.loot");
    auto capacity = in.values.find("workshop.capacity"), reward = in.values.find("workshop.lastLoot");
    if (!book || !sequence || !loot || capacity == in.values.end() || reward == in.values.end() ||
        capacity->second < 0 || capacity->second > 10 || reward->second < -1 || reward->second > 2) return false;
    w = {std::move(*book),*sequence,*loot,capacity->second,reward->second};
    return true;
}
void write(aiverse::game::NativeState& out, const Workshop& w) {
    if (!storeReservations(out,"workshop.reservations",w.book) ||
        !storeSequence(out,"workshop.sequence",w.sequence) || !storeLoot(out,"workshop.loot",w.loot))
        throw std::logic_error("library_demo: invalid workshop state");
    out.values["workshop.capacity"] = w.capacity;
    out.values["workshop.lastLoot"] = w.lastLoot;
}
}
