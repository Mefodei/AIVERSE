#pragma once
#include <aiverselib/BehaviorSocial.h>
#include <aiverselib/BehaviorBudgetEcs.h>
#include <aiverselib/world/SocietyEcs.h>
#include <string>
#include <utility>

namespace aiverse::lib {

// Existing SOCIETY remains the sole knowledge/propagation owner.
// The candidate provider may only use authorized observations and relationships.
struct AiSocialQueryComponent {std::uint32_t definition{},budget{128};};
struct AiSocialIntentComponent {std::uint32_t tick{};std::uint64_t action{};bool accepted{};};
struct AiNegotiationQueryComponent {std::uint32_t definition{},budget{256};};
struct AiNegotiationIntentComponent {
    std::uint32_t tick{};
    AiNegotiationChoice choice{};
};
struct AiNegotiationSample {
    std::vector<AiNegotiatingParty> parties;
    std::vector<AiNegotiationOffer> offers;
};
inline void io(Archive& a,AiSocialQueryComponent& c) {
    a(c.definition,c.budget);
    if (!c.definition || !c.budget || c.budget>4096) a.fail();
}
inline void io(Archive& a,AiSocialIntentComponent& c) {
    a(c.tick,c.action,c.accepted);
    if (!c.accepted && c.action) a.fail();
}
inline void io(Archive& a,AiNegotiationQueryComponent& c) {
    a(c.definition,c.budget);
    if (!c.definition || !c.budget || c.budget>65536) a.fail();
}
inline void io(Archive& a,AiNegotiationIntentComponent& c) {
    auto& d=c.choice;
    a(c.tick,d.valid,d.offer,d.minimumSurplus,d.totalSurplus);
    if ((!d.valid && d.offer) ||
        (!d.offer && (d.minimumSurplus || d.totalSurplus)) ||
        d.minimumSurplus<0 || d.minimumSurplus>2000000 ||
        d.totalSurplus<d.minimumSurplus || d.totalSurplus>64000000) a.fail();
}
inline void registerAiSocialComponents(Simulation& sim) {
    sim.registerPersistentComponent<AiSocialQueryComponent>("ai.social.query",1);
    sim.registerPersistentComponent<AiSocialIntentComponent>("ai.social.intent",1);
    sim.registerPersistentComponent<AiNegotiationQueryComponent>("ai.negotiation.query",1);
    sim.registerPersistentComponent<AiNegotiationIntentComponent>("ai.negotiation.intent",1);
}
// Provider: (const World&, Entity, const AiSocialQueryComponent&, tick)
// -> optional<vector<AiSocialOption>>. Install AFTER the existing society
// knowledge stage; never install/advance society a second time here.
template<class Provider>
void addAiSocialSystem(Simulation& sim,SystemAccess providerAccess,Provider provider) {
    sim.addSystem(SystemAccess::named(providerAccess.name)
        .read<AiSocialQueryComponent, society::Person, AiBudgetParticipant>()
        .write<AiSocialIntentComponent>()
        .writeResource<AiSharedBudget>()
        .include(providerAccess).stage("ai.decision"), [provider=std::move(provider)](Simulation& current) {
        auto& world=current.world();
        auto* outputs=world.prepareExistingWrite<AiSocialIntentComponent>();
        if (!outputs) return;
        const World& read=world;
        for (std::size_t i=0;i<outputs->size();++i) {
            const auto e=outputs->entityAt(i);
            if (!read.alive(e)) continue;
            if (evaluatedAiChannel(read,e,current.tick(),AiChannel::Social)) continue;
            AiSocialIntentComponent out{current.tick(),0,false};
            const auto* in=read.tryGetConst<AiSocialQueryComponent>(e);
            const auto* person=read.tryGetConst<society::Person>(e);
            if (in && in->definition && in->budget && in->budget<=4096 &&
                person && person->enabled && society::valid(*person) &&
                person->sampledTick==current.tick() &&
                consumeAiChannel(world,e,current.tick(),AiChannel::Social,in->budget)) {
                if (const auto sample=provider(read,e,*in,current.tick())) {
                    const auto result=chooseSocialAction(person->knowledge,*sample,in->budget);
                    out.action=result.action;out.accepted=result.valid;
                }
            }
            outputs->dataAt(i)=out;
        }
    });
}
// Provider: (const World&, Entity, const AiNegotiationQueryComponent&, tick)
// -> optional<AiNegotiationSample>. The diplomacy/economy owner values the
// candidate offers and checks participant authorization before ranking. This
// is an advisory result, not a treaty, transfer or multi-party transaction.
template<class Provider>
void addAiNegotiationSystem(Simulation& sim,SystemAccess providerAccess,Provider provider) {
    sim.addSystem(SystemAccess::named(providerAccess.name)
        .read<AiNegotiationQueryComponent, AiBudgetParticipant>()
        .write<AiNegotiationIntentComponent>()
        .writeResource<AiSharedBudget>()
        .include(providerAccess).stage("ai.decision"), [provider=std::move(provider)](Simulation& current) {
        auto& world=current.world();
        auto* outputs=world.prepareExistingWrite<AiNegotiationIntentComponent>();
        if (!outputs) return;
        const World& read=world;
        for (std::size_t i=0;i<outputs->size();++i) {
            const auto e=outputs->entityAt(i);
            if (!read.alive(e)) continue;
            if (evaluatedAiChannel(read,e,current.tick(),AiChannel::Negotiation)) continue;
            AiNegotiationIntentComponent out{current.tick(),{}};
            const auto* in=read.tryGetConst<AiNegotiationQueryComponent>(e);
            if (in && in->definition && in->budget && in->budget<=65536 &&
                consumeAiChannel(world,e,current.tick(),AiChannel::Negotiation,in->budget)) {
                if (const auto sample=provider(read,e,*in,current.tick()))
                    out.choice=chooseNegotiation(sample->parties,sample->offers,in->budget);
            }
            outputs->dataAt(i)=out;
        }
    });
}

} // namespace aiverse::lib
