#pragma once
#include <aiverselib/BehaviorAdmission.h>
#include <aiverselib/BehaviorRuntime.h>
#include <aiverselib/BehaviorSimulationLodEcs.h>
#include "engine/sim/Simulation.h"
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::lib {

// The observation/command owner updates revision on semantic change, not
// every tick. Participating agents share this epoch across all AI channels.
struct AiBudgetParticipant {
    std::uint32_t channels{},sampleTick{UINT32_MAX};
    std::uint64_t revision{};
};
struct AiSharedGrant {
    AiChannelGrant value;
    std::uint64_t revision{};
};
struct AiSharedBudget {
    AiSharedBudgetConfig config;
    AiVisitCursor cursor;
    std::uint32_t tick{},reservedCredits{};
    bool initialized{};
    std::vector<AiSharedGrant> grants;
};
inline void io(Archive& a,AiBudgetParticipant& p) {
    a(p.channels,p.sampleTick,p.revision);
    if (!p.channels || (p.channels&~aiAllChannels)) a.fail();
}
inline void ioAiSharedBudget(Archive& a,AiSharedBudget& s,std::size_t channelCount) {
    a(s.config.tickCredits,s.config.desiredPeriod);
    if (!a.writing()) s.config.caps.fill(0);
    for (std::size_t i=0;i<channelCount;++i) a(s.config.caps[i]);
    a(s.cursor.last,s.cursor.initialized,s.tick,s.reservedCredits,s.initialized);
    const auto credits=aiVisitCredits(s.config);
    if (!credits || s.reservedCredits>s.config.tickCredits ||
        (!s.cursor.initialized && s.cursor.last) ||
        (!s.initialized && (s.tick || s.reservedCredits || s.cursor.initialized))) {a.fail();return;}
    if (a.writing() && s.grants.size()>1000000) {a.fail();return;}
    std::uint32_t n=static_cast<std::uint32_t>(s.grants.size());
    a(n);
    if (!a.ok() || n>1000000 || std::uint64_t(n)*(*credits)!=s.reservedCredits) {a.fail();return;}
    if (!a.writing()) s.grants.assign(n,{});
    std::uint64_t previous=0;
    for (std::size_t i=0;i<s.grants.size();++i) {
        auto& g=s.grants[i];
        a(g.value.entity,g.value.allowed,g.value.used,g.revision);
        if (!validAiGrant(g.value) || (g.value.allowed&~((std::uint32_t{1}<<channelCount)-1)) ||
            (i && g.value.entity<=previous)) {a.fail();return;}
        previous=g.value.entity;
    }
}
inline void io(Archive& a,AiSharedBudget& s) {ioAiSharedBudget(a,s,aiChannelCount);}
inline void installAiSharedBudget(Simulation& sim,std::string name,AiSharedBudgetConfig config={}) {
    const auto credits=aiVisitCredits(config);
    if (!credits || sim.world().resourceConst<AiSharedBudget>())
        throw std::invalid_argument("invalid or duplicate shared AI budget");
    sim.registerPersistentComponent<AiBudgetParticipant>("ai.budget.participant",1);
    sim.registerPersistentResource<AiSharedBudget>("ai.budget.shared",12);
    sim.registerPersistentResourceMigration<AiSharedBudget>("ai.budget.shared",1,
        [](Archive& a,AiSharedBudget& s){ioAiSharedBudget(a,s,aiLegacyChannelCount);});
    sim.registerPersistentResourceMigration<AiSharedBudget>("ai.budget.shared",2,
        [](Archive& a,AiSharedBudget& s){ioAiSharedBudget(a,s,9);});
    sim.registerPersistentResourceMigration<AiSharedBudget>("ai.budget.shared",3,
        [](Archive& a,AiSharedBudget& s){ioAiSharedBudget(a,s,10);});
    sim.registerPersistentResourceMigration<AiSharedBudget>("ai.budget.shared",4,
        [](Archive& a,AiSharedBudget& s){ioAiSharedBudget(a,s,11);});
    sim.registerPersistentResourceMigration<AiSharedBudget>("ai.budget.shared",5,
        [](Archive& a,AiSharedBudget& s){ioAiSharedBudget(a,s,12);});
    sim.registerPersistentResourceMigration<AiSharedBudget>("ai.budget.shared",6,
        [](Archive& a,AiSharedBudget& s){ioAiSharedBudget(a,s,13);});
    sim.registerPersistentResourceMigration<AiSharedBudget>("ai.budget.shared",7,
        [](Archive& a,AiSharedBudget& s){ioAiSharedBudget(a,s,14);});
    sim.registerPersistentResourceMigration<AiSharedBudget>("ai.budget.shared",8,
        [](Archive& a,AiSharedBudget& s){ioAiSharedBudget(a,s,15);});
    sim.registerPersistentResourceMigration<AiSharedBudget>("ai.budget.shared",9,
        [](Archive& a,AiSharedBudget& s){ioAiSharedBudget(a,s,16);});
    sim.registerPersistentResourceMigration<AiSharedBudget>("ai.budget.shared",10,
        [](Archive& a,AiSharedBudget& s){ioAiSharedBudget(a,s,17);});
    sim.registerPersistentResourceMigration<AiSharedBudget>("ai.budget.shared",11,
        [](Archive& a,AiSharedBudget& s){ioAiSharedBudget(a,s,18);});
    AiSharedBudget initial{};initial.config=config;
    sim.world().setResource<AiSharedBudget>(std::move(initial));
    sim.addPersistentLoadValidator("ai.budget.config",
        [config](const World& world,std::string& reason) {
            const auto* s=world.resourceConst<AiSharedBudget>();
            if (!s || s->config!=config) {reason="AI shared budget differs";return false;}
            return true;
        });
    // Install after all observation refresh stages and before decision stages.
    sim.addSystem(SystemAccess::named(std::move(name))
        .read<AiBudgetParticipant>()
        .write<AiDecisionLodComponent>()
        .writeResource<AiSharedBudget>().stage("ai.budget"), [config,credits=*credits](Simulation& current) {
        auto& world=current.world();
        auto* s=world.resource<AiSharedBudget>();
        if (!s || s->config!=config || (s->initialized && current.tick()<=s->tick)) return;
        s->grants.clear();s->reservedCredits=0;s->tick=current.tick();s->initialized=true;
        const World& read=world;
        if (read.countExisting<AiBudgetParticipant>()>1000000) return;
        std::vector<std::uint64_t> ids;
        read.eachExistingConst<AiBudgetParticipant>([&](Entity e,const auto& p) {
            if (!read.alive(e) || p.sampleTick!=current.tick() ||
                !p.channels || (p.channels&~aiAllChannels)) return;
            const auto* lod=read.tryGetConst<AiDecisionLodComponent>(e);
            if (!lod || aiDecisionDue(lod->cadence,current.tick())) ids.push_back(e.packed());
        });
        std::sort(ids.begin(),ids.end());
        auto visits=scheduleAiVisits(ids,s->cursor,config.tickCredits,credits,config.desiredPeriod);
        if (!visits.valid) return;
        std::sort(visits.ids.begin(),visits.ids.end());
        for (auto id:visits.ids) {
            const auto* p=read.tryGetConst<AiBudgetParticipant>(Entity::fromPacked(id));
            if (p) {
                s->grants.push_back({{id,p->channels,0},p->revision});
                if (auto* lod=world.tryGet<AiDecisionLodComponent>(Entity::fromPacked(id)))
                    (void)noteAiDecisionGrant(lod->cadence,current.tick());
            }
        }
        s->reservedCredits=static_cast<std::uint32_t>(s->grants.size())*credits;
    });
}
inline const AiSharedGrant* findAiGrant(const AiSharedBudget& s,Entity e) {
    const auto it=std::lower_bound(s.grants.begin(),s.grants.end(),e.packed(),
        [](const auto& g,auto id){return g.value.entity<id;});
    return it!=s.grants.end() && it->value.entity==e.packed()?&*it:nullptr;
}
// No global budget installed: standalone existing channel API. When installed,
// stale/missing grants fail closed. Only this routine consumes grant bits.
inline bool consumeAiChannel(World& world,Entity e,std::uint32_t tick,
    AiChannel channel,std::uint32_t credits) {
    const World& read=world;
    const auto* existing=read.resourceConst<AiSharedBudget>();
    const auto* p=read.tryGetConst<AiBudgetParticipant>(e);
    if (!existing) return p==nullptr;
    const auto* g=findAiGrant(*existing,e);
    if (!existing->initialized || existing->tick!=tick || !p || p->sampleTick!=tick ||
        !g || p->revision!=g->revision || !(p->channels&aiChannelBit(channel))) return false;
    auto* s=world.resource<AiSharedBudget>();
    auto it=std::lower_bound(s->grants.begin(),s->grants.end(),e.packed(),
        [](const auto& v,auto id){return v.value.entity<id;});
    return consumeAiGrant(it->value,s->config,channel,credits);
}
inline bool evaluatedAiChannel(const World& world,Entity e,std::uint32_t tick,AiChannel channel) {
    const auto* s=world.resourceConst<AiSharedBudget>();
    const auto* p=world.tryGetConst<AiBudgetParticipant>(e);
    if (!s || !s->initialized || s->tick!=tick || !p || p->sampleTick!=tick) return false;
    const auto* g=findAiGrant(*s,e);
    return g && g->revision==p->revision && (p->channels&aiChannelBit(channel)) &&
        (g->value.used&aiChannelBit(channel));
}

} // namespace aiverse::lib
