#pragma once
#include <aiverselib/BehaviorContext.h>
#include "engine/sim/Simulation.h"

namespace aiverse::lib {

// Attach to a squad, agent or organization Entity; share the same board by
// generation-safe Entity reference rather than copying the board per agent.
struct AiBlackboardComponent {AiBlackboard board;};
struct AiBlackboardRefComponent {Entity board{kNullEntity};};
inline void io(Archive& a,AiBlackboardComponent& c) {
    auto& b=c.board;
    if (a.writing() && !validBlackboard(b)) {a.fail();return;}
    a(b.revision);
    std::uint32_t count=static_cast<std::uint32_t>(b.values.size());
    a(count);
    if (!a.ok() || count>aiBlackboardCapacity) {a.fail();return;}
    if (a.writing()) {
        for (auto [key,value]:b.values) {
            std::uint32_t id=key;
            a(id,value.value,value.expiresAt);
        }
    } else {
        b.values.clear();
        std::uint32_t previous=0;
        for (std::uint32_t i=0;i<count && a.ok();++i) {
            std::uint32_t key=0;AiBlackboardValue value{};
            a(key,value.value,value.expiresAt);
            if (!a.ok() || key<=previous) {a.fail();return;}
            previous=key;
            b.values.emplace(key,value);
        }
        if (!validBlackboard(b)) a.fail();
    }
}
inline void io(Archive& a,AiBlackboardRefComponent& c) {a(c.board);}
inline void registerAiBlackboardComponents(Simulation& sim) {
    sim.registerPersistentComponent<AiBlackboardComponent>("ai.blackboard",1);
    sim.registerPersistentComponent<AiBlackboardRefComponent>("ai.blackboard.ref",1);
}
inline const AiBlackboard* resolveBlackboard(const World& world,Entity agent) {
    const auto* ref=world.tryGetConst<AiBlackboardRefComponent>(agent);
    if (!ref) return nullptr;
    const auto* board=world.tryGetConst<AiBlackboardComponent>(ref->board);
    return board?&board->board:nullptr;
}
// Read-only references are never permission to write. A validated command
// owner supplies authorization and a compare-and-swap revision.
template<class Authorize>
bool writeSharedBlackboard(World& world,Entity agent,std::uint64_t expectedRevision,
                           std::uint32_t key,AiBlackboardValue value,std::uint64_t now,
                           Authorize authorize) {
    const World& read=world;
    const auto* ref=read.tryGetConst<AiBlackboardRefComponent>(agent);
    if (!ref || !read.tryGetConst<AiBlackboardComponent>(ref->board) ||
        !authorize(agent,ref->board,key)) return false;
    const auto target=ref->board;
    auto* board=world.tryGet<AiBlackboardComponent>(target);
    return board && writeBlackboard(board->board,expectedRevision,key,value,now);
}
// Expiry is an independent, deterministic tick stage; register before reads.
inline void addAiBlackboardExpirySystem(Simulation& sim,std::string name) {
    sim.addSystem(SystemAccess::named(std::move(name))
        .write<AiBlackboardComponent>().stage("ai.expiry"), [](Simulation& current) {
        auto& world=current.world();
        auto* pool=world.prepareExistingWrite<AiBlackboardComponent>();
        if (!pool) return;
        for (std::size_t i=0;i<pool->size();++i)
            if (world.alive(pool->entityAt(i)))
                (void)expireBlackboard(pool->dataAt(i).board,current.tick());
    });
}

} // namespace aiverse::lib
