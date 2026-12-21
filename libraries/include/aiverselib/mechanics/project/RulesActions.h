#pragma once
#include "RulesBindings.h"
#include "engine/game/GameCore.h"
#include "engine/game/Script.h"

namespace aiverse::lib::mechanics::authoring {

// GPU-TWIN: exempt — native command authorization and dispatch to existing owners.
// SIMD: exempt — individual actions and a sparse one-shot contact cleanup.
namespace rules_actions {
using namespace aiverse::lib::systems;

inline bool enabled(const World& world,std::string_view action) {
    for(const auto& def:game::scriptCommands(world))
        if(def.id==action && def.native=="project_mechanics")return true;
    return false;
}

inline bool mine(const World& world,Entity e,uint8_t player) {
    const auto* owner=world.tryGetConst<Owner>(e);
    const auto* unit=world.tryGetConst<game::Unit>(e);
    constexpr auto blocked=game::kUnitOffMap|game::kUnitHidden|game::kUnitUnderConstruction;
    return player && owner && owner->player==player && unit && unit->hp>Real{} &&
           !(unit->flags&blocked) && world.has<Transform>(e);
}

inline bool nearOwn(const World& w,Entity actor,Entity target,uint8_t player) {
    if(actor==target || !mine(w,target,player))return false;
    const auto from=w.tryGetConst<Transform>(actor)->pos;
    const auto to=w.tryGetConst<Transform>(target)->pos;
    const Real dx=to.x-from.x,dz=to.z-from.z;
    return dx>=-6_fx && dx<=6_fx && dz>=-6_fx && dz<=6_fx && dx*dx+dz*dz<=36_fx;
}

// Only the map-authored peer may take part. A client cannot supply an amount,
// damage class or arbitrary victim. Sequence numbers are per-player, so consume
// the shared native hit cursor only after dispatch has deduplicated the command.
inline bool pulse(Simulation& sim,Entity actor,uint8_t player) {
    auto& w=sim.world();
    const auto* link=w.tryGetConst<NexusDamageLink>(actor);
    const auto* cursor=w.resourceConst<NexusDamageCursor>();
    if(!link || !cursor || cursor->lastEventId==UINT64_MAX ||
       !nearOwn(w,actor,link->peer,player))return false;
    const auto* peer=w.tryGetConst<NexusDamageLink>(link->peer);
    if(!peer || peer->peer!=actor)return false;
    return deliverProjectNexus(w,actor,20_fx,cursor->lastEventId+1,[&](Entity target,Real amount) {
        game::hostOf(sim).environmentDamage(sim,target,amount,kNullEntity);
    });
}

// A one-time offer at the Workshop, only for a bearer without an external
// inventory. Frozen project terms fix the item tag and the consequence.
// Stage the normal equipment operation and lifecycle together before committing.
inline bool equip(Simulation& sim,Entity actor) {
    auto& w=sim.world();
    if(!rules_detail::registered(sim,"project.oath.equipment"))return false;
    const auto* gear=w.tryGetConst<InventoryEquipment>(actor);
    const auto* oath=w.tryGetConst<OathState>(actor);
    if(!gear || !gear->slots.empty() || !oath || oath->count!=1 ||
       w.has<InventoryComponent>(actor) || w.has<game::Inventory>(actor) ||
       w.has<game::ItemBag>(actor))return false;
    const auto& rule=oath->active[0];
    if(rule.id!=rules_detail::projectOath || sim.tick()>=rule.expiresAt ||
       !std::has_single_bit(rule.forbiddenEquip) || rule.breachEffect>1)return false;
    const gameplay::ItemType item{0x4f410000+std::countr_zero(rule.forbiddenEquip),1,0,1};
    std::vector<gameplay::ItemStack> offer{{item.id,1}};
    auto nextGear=*gear;
    if(!gameplay::equipItem(offer,nextGear.slots,item.id,0,[&](int64_t id) {
        return id==item.id?std::optional{item}:std::nullopt;
    }))return false;
    auto next=*oath;
    const OathEvent event{OathAction::Equip,OathOutcome::Committed,rule.forbiddenEquip};
    const auto changes=settleOaths(next,sim.tick(),{&event,1});
    if(!changes || changes->count!=1 || changes->ended[0].reason!=OathEnd::Broken)return false;
    w.get<InventoryEquipment>(actor)=std::move(nextGear);
    w.get<OathState>(actor)=next;
    // Workshop effect 1 is a single environmental hit. 0 disables it.
    if(changes->ended[0].consequence==1)
        game::hostOf(sim).environmentDamage(sim,actor,10_fx,kNullEntity);
    return true;
}

// The extra tag identifies project-owned contact slots. Do not clear any
// other SOCIETY edges on the same map.
struct InterviewSlot {};
inline void io(Archive&,InterviewSlot&) {}

inline bool interview(World& w,Entity actor,Entity witness) {
    using namespace aiverse::society;
    const auto* slot=w.tryGetConst<society::Contact>(actor);
    const auto* source=w.tryGetConst<Person>(witness);
    const auto* listener=w.tryGetConst<Person>(actor);
    const auto* offer=w.tryGetConst<DisclosureScope>(witness);
    const auto* scope=w.tryGetConst<DisclosureScope>(actor);
    if(!slot || slot->enabled || !w.has<InterviewSlot>(actor) ||
       !w.has<ForensicFile>(witness) || !w.has<ForensicFile>(actor) ||
       !source || !listener || !source->enabled || !listener->enabled ||
       !valid(*source) || !valid(*listener) || !offer || !scope ||
       !(source->knowledge & offer->shareTopics & scope->receiveTopics & ~listener->knowledge))
        return false;
    const society::Contact contact{witness,actor,1000};
    if(uint32_t(contact.trust)*source->credibility<listener->acceptance)return false;
    // SOCIETY performs the actual disclosure from its own snapshot. No
    // actor, scene, timeline or private custody is copied from ForensicFile.
    w.get<society::Contact>(actor)=contact;
    return true;
}

inline bool gate(Simulation& sim,Entity actor,Entity target,uint8_t player,bool learn) {
    auto& w=sim.world();
    const auto* book=w.tryGetConst<GlyphBook>(actor);
    const auto* lock=w.tryGetConst<game::BridgeLaid>(target);
    const auto* unit=w.tryGetConst<game::Unit>(target);
    const auto& types=game::hostOf(sim).rules().types;
    if(!book || book->player!=player || !lock || !unit || unit->type>=types.size() ||
       !types[unit->type].mech.gate || !w.has<game::Footprint>(target))return false;
    const auto words=projectGlyphWords(book->revision);
    if(learn) {
        if(book->lastObservation==UINT64_MAX)return false;
        for(uint8_t i=0;i<2;++i)
            if(book->entries[i].possible!=words.meanings[i])
                return observeGlyph(w,actor,words,book->lastObservation+1,i+1,words.meanings[i]);
        return false;
    }
    const auto* cursor=w.tryGetConst<GlyphGateCursor>(actor);
    if(!cursor || cursor->lastEvent==UINT64_MAX)return false;
    const GlyphRule phrase{1,2,BuiltinInteraction::ToggleLock,uint8_t(lock->laid?1:2)};
    return executeGlyphGate(w,game::hostOf(sim).state(sim).grid,types,actor,player,target,
        cursor->lastEvent+1,words,{1,2},phrase,[&](Entity speaker,const Command& order) {
            return speaker==actor && order.player==player && order.units.size()==1 &&
                   order.units.front()==target && nearOwn(w,speaker,target,player);
        });
}
} // namespace rules_actions

inline SystemAccess rulesActionAccess() {
    return game::nativeOpsAccess(game::NativeOps::World)
        .include(projectNexusAccess()).include(systems::glyphGateAccess())
        .read<Transform,InventoryComponent,game::Inventory,game::ItemBag,rules_actions::InterviewSlot,
              society::ForensicFile,society::Person,society::DisclosureScope>()
        .write<InventoryEquipment,systems::OathState,society::Contact>()
        .writeResource<game::GameState>().readResource<game::ScriptCommandsConfig>().hasOrderedEffects();
}

// The project dispatcher owns live seat checks, input identity and replay filtering.
inline bool rulesAction(Simulation& sim,std::string_view action,const Command& cmd) {
    auto& w=sim.world();
    if(cmd.units.size()!=1 || cmd.tick!=sim.tick() || !cmd.args.empty() ||
       !rules_actions::enabled(w,action))return false;
    const Entity actor=cmd.units.front();
    if(!rules_actions::mine(w,actor,cmd.player))return false;
    if(action=="nexus_pulse")
        return cmd.target==kNullEntity && rules_actions::pulse(sim,actor,cmd.player);
    if(action=="oath_equip")
        return cmd.target==kNullEntity && rules_actions::equip(sim,actor);
    if(!rules_actions::nearOwn(w,actor,cmd.target,cmd.player))return false;
    if(action=="forensics_interview")return rules_actions::interview(w,actor,cmd.target);
    if(action=="glyph_learn" || action=="glyph_toggle")
        return rules_actions::gate(sim,actor,cmd.target,cmd.player,action=="glyph_learn");
    return false;
}

inline void installRulesActions(Simulation& sim,std::span<const Binding> bindings) {
    auto& w=sim.world();
    // Do not adopt an inventory pool supplied by another native module.
    const bool equip=rules_actions::enabled(w,"oath_equip") && !w.countExisting<InventoryEquipment>();
    const bool interview=rules_actions::enabled(w,"forensics_interview");
    const bool gate=rules_actions::enabled(w,"glyph_toggle");
    for(const auto& b:bindings) {
        if(!b.spec || !b.spec->id || !w.alive(b.entity))continue;
        const auto who=b.entity;
        const std::string_view id=b.spec->id;
        if(equip && id=="Oath" && w.has<systems::OathState>(who) &&
           !w.has<InventoryEquipment>(who) && !w.has<InventoryComponent>(who) &&
           !w.has<game::Inventory>(who) && !w.has<game::ItemBag>(who)) {
            if(!rules_detail::registered(sim,"project.oath.equipment"))
                sim.registerPersistentComponent<InventoryEquipment>("project.oath.equipment");
            w.add<InventoryEquipment>(who);
        }
        if(gate && id=="Glyph" && w.has<systems::GlyphBook>(who) &&
           !w.has<systems::GlyphGateCursor>(who)) {
            if(!rules_detail::registered(sim,"project.glyph.gate"))
                sim.registerPersistentComponent<systems::GlyphGateCursor>("project.glyph.gate");
            w.add<systems::GlyphGateCursor>(who);
        }
        if(interview && id=="Forensics" && w.has<society::ForensicFile>(who) &&
           !w.has<society::Contact>(who)) {
            if(!rules_detail::registered(sim,"project.forensics.interview")) {
                sim.registerPersistentComponent<rules_actions::InterviewSlot>("project.forensics.interview");
                // Installed after the SOCIETY knowledge stage. An interview
                // grants one tick of contact, never a permanent subscription.
                sim.addSystem(SystemAccess::named("project.forensics.close")
                    .read<rules_actions::InterviewSlot>().write<society::Contact>()
                    .stage("society"),[](Simulation& current) {
                        auto& world=current.world();
                        world.eachExistingConst<rules_actions::InterviewSlot>([&](Entity e,const auto&) {
                            if(auto* slot=world.tryGet<society::Contact>(e);slot && slot->enabled)
                                *slot={kNullEntity,kNullEntity,0,false};
                        });
                    });
            }
            w.add<rules_actions::InterviewSlot>(who);
            w.add<society::Contact>(who,society::Contact{kNullEntity,kNullEntity,0,false});
        }
    }
}
} // namespace aiverse::lib::mechanics::authoring
