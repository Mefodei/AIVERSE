#pragma once
#include "engine/mechanics/RulesFields.h"
#include "engine/mechanics/EcsDamageSystems.h"
#include "aiverselib/systems/Glyph.h"
#include "aiverselib/systems/Oath.h"
#include "aiverselib/world/SocietyForensics.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <string_view>

namespace aiverse::lib::mechanics::authoring {

// GPU-TWIN: exempt — map setup and ordered dispatch to existing ECS owners.
// SIMD: exempt — sparse entity bindings and one command at a time.
namespace rules_detail {
inline int field(const Binding& binding,const Field& f) {
    return int(std::clamp<int64_t>(binding.config.getInt(f.key,f.initial),f.low,f.high));
}
inline uint64_t bit(const Binding& binding,const Field& f) {
    return uint64_t{1}<<field(binding,f);
}
inline bool registered(const Simulation& sim,std::string_view id) {
    for(const auto& schema:sim.persistentSchemas())if(schema.id==id)return true;
    return false;
}
using Rows=std::map<uint64_t,const Binding*>;

inline void installNexus(Simulation& sim,const Rows& rows) {
    if(rows.empty())return;
    if(!registered(sim,"nexus.damage.link"))
        sim.registerPersistentComponent<NexusDamageLink>("nexus.damage.link");
    if(!registered(sim,"nexus.damage.cursor"))
        sim.registerPersistentResource<NexusDamageCursor>("nexus.damage.cursor");
    auto& w=sim.world();
    if(!w.resourceConst<NexusDamageCursor>())w.setResource<NexusDamageCursor>();
    std::map<int,std::vector<const Binding*>> channels;
    for(const auto& [key,b]:rows)channels[field(*b,nexusFields[0])].push_back(b);
    for(const auto& [channel,members]:channels) {
        // No "first two win" fallback. A third participant disables
        // the entire channel until the map specifies an unambiguous pair.
        if(members.size()!=2)continue;
        for(size_t i=0;i<2;++i) {
            const auto& b=*members[i];
            w.add<NexusDamageLink>(b.entity,NexusDamageLink{
                members[1-i]->entity,uint16_t(field(b,nexusFields[1]))});
        }
    }
}

inline constexpr uint32_t projectOath=0x4f415448;
inline void installOath(Simulation& sim,const Rows& rows) {
    using namespace aiverse::lib::systems;
    if(rows.empty())return;
    if(!registered(sim,"oath.state")) {
        sim.registerPersistentComponent<OathState>("oath.state");
        sim.addSystem(SystemAccess::named("project.oath.expiry").write<OathState>()
            .stage("oath"),[](Simulation& current) {
                current.world().eachExisting<OathState>([&](Entity,OathState& state) {
                    // Explicit action batches run through settleOaths. Never
                    // settle other commitments on an existing host's behalf.
                    if(state.count==1 && state.active[0].id==projectOath &&
                       current.tick()>=state.active[0].expiresAt)
                        (void)settleOaths(state,current.tick(),{});
                });
            });
    }
    for(const auto& [key,b]:rows) {
        auto& world=sim.world();
        if(world.has<OathState>(b->entity))continue;
        OathRule rule{projectOath,0,uint32_t(field(*b,oathFields[0])),{},
            bit(*b,oathFields[1]),0,bit(*b,oathFields[2]),uint32_t(field(*b,oathFields[3]))};
        OathState state;
        if(acceptOath(state,rule,sim.tick(),0,0))world.add<OathState>(b->entity,state);
    }
}

inline void installForensics(Simulation& sim,const Rows& rows) {
    using namespace aiverse::society;
    if(rows.empty())return;
    if(!registered(sim,"society.person"))society::install(sim,"project.forensics.knowledge");
    if(!registered(sim,"society.disclosure.scope"))registerDisclosurePersistence(sim);
    if(!registered(sim,"society.forensics.file"))
        sim.registerPersistentComponent<ForensicFile>("society.forensics.file");
    auto& w=sim.world();
    for(const auto& [key,b]:rows) {
        const auto who=b->entity;
        const Mask topic=bit(*b,forensicsFields[2]);
        auto& witness=w.has<Person>(who)?w.get<Person>(who):w.add<Person>(who);
        witness.credibility=uint16_t(field(*b,forensicsFields[0]));
        witness.acceptance=uint32_t(field(*b,forensicsFields[1]));
        witness.knowledge|=topic;
        if(!w.has<ForensicFile>(who))w.add<ForensicFile>(who);
        // Preserve stricter host permissions. No unrelated private
        // topic is disclosed by enabling the configured bit.
        const Mask share=field(*b,forensicsFields[3])?topic:0;
        if(auto* scope=w.tryGet<DisclosureScope>(who))scope->shareTopics&=share;
        else w.add<DisclosureScope>(who,DisclosureScope{share});
    }
}
} // namespace rules_detail

// The gate puzzle defines sign 1 as the verb and sign 2 as the object.
inline systems::GlyphVocabulary projectGlyphWords(uint32_t revision) {
    return {revision,{1,2}};
}

namespace rules_detail {
inline void installGlyph(Simulation& sim,const Rows& rows) {
    using namespace aiverse::lib::systems;
    if(rows.empty())return;
    if(!registered(sim,"glyph.book")) {
        sim.registerPersistentComponent<GlyphBook>("glyph.book");
        sim.addPersistentLoadValidator("project.glyph.words",[](const World& world,std::string& err) {
            bool valid=true;
            world.eachExistingConst<GlyphBook>([&](Entity,const GlyphBook& book) {
                if(!validGlyphBook(book,projectGlyphWords(book.revision)))valid=false;
            });
            if(!valid)err="inconsistent gate vocabulary";
            return valid;
        });
    }
    auto& w=sim.world();
    for(const auto& [key,b]:rows) {
        if(w.has<GlyphBook>(b->entity))continue;
        auto words=projectGlyphWords(uint32_t(field(*b,glyphFields[1])));
        w.add<GlyphBook>(b->entity,GlyphBook{words.revision,uint8_t(field(*b,glyphFields[0]))});
        const int known=field(*b,glyphFields[2]);
        for(int i=0;i<known;++i)
            (void)observeGlyph(w,b->entity,words,uint64_t(i+1),uint8_t(i+1),words.meanings[i]);
    }
}
} // namespace rules_detail

// Call once in setup, after spawning entities and installing any configured
// SOCIETY suite. The normalized host list can include unrelated capabilities.
inline void installRules(Simulation& sim,std::span<const Binding> bindings) {
    std::array<rules_detail::Rows,std::size(rulesSpecs)> rows;
    for(const auto& b:bindings) {
        if(!b.spec || !b.spec->id || !sim.world().alive(b.entity))continue;
        for(size_t i=0;i<rows.size();++i)
            if(std::string_view(b.spec->id)==rulesSpecs[i].id) {
                rows[i].try_emplace(b.entity.packed(),&b);
                break;
            }
    }
    rules_detail::installNexus(sim,rows[0]);
    rules_detail::installOath(sim,rows[1]);
    rules_detail::installForensics(sim,rows[2]);
    rules_detail::installGlyph(sim,rows[3]);
}

inline SystemAccess projectNexusAccess() {
    return SystemAccess{}.read<NexusDamageLink,game::Unit>()
        .writeResource<NexusDamageCursor>().hasOrderedEffects();
}

// Entry for an authorized original hit before GameCore applies mitigation.
// Emit terminal parts through the host's normal damage owner. Never install a
// second HP pool or route terminal hits back into the original event stream.
// First check for NexusDamageLink. A false return on a linked entity
// rejects the hit (including duplicates), so do not fall back to another
// delivery. Add the terminal handler's access to projectNexusAccess().
template<class Deliver>
[[nodiscard]] bool deliverProjectNexus(World& w,Entity target,Real incoming,
                                       uint64_t eventId,Deliver deliver) {
    const auto* cursor=w.resourceConst<NexusDamageCursor>();
    const auto* link=w.tryGetConst<NexusDamageLink>(target);
    const auto* unit=w.tryGetConst<game::Unit>(target);
    if(!cursor || eventId<=cursor->lastEventId || !unit || unit->hp<=Real{} ||
       !link || !validNexusDamageLink(*link) || incoming<=Real{} ||
       !std::isfinite(incoming.toDouble()))return false;
    const auto partner=link->peer;
    const auto* peer=w.tryGetConst<game::Unit>(partner);
    const Real share=peer && peer->hp>Real{} && partner!=target
        ? incoming*Real::fromRatio(link->shareBps,NexusDamageLink::kFullShare) : Real{};
    w.resource<NexusDamageCursor>()->lastEventId=eventId;
    if(incoming>share)deliver(target,incoming-share);
    if(share>Real{})deliver(partner,share);
    return true;
}
} // namespace aiverse::lib::mechanics::authoring
