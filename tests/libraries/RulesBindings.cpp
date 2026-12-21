#include "aiverselib/mechanics/project/RulesBindings.h"
#include "engine/game/Damage.h"
#include "tests/AlwaysCheck.h"
#include "tests/RuntimeAccess.h"
#include <iostream>

namespace {
using namespace aiverse;
using namespace aiverse::lib::mechanics::authoring;
using namespace aiverse::lib::systems;
namespace m=aiverse::lib::mechanics;
constexpr Spec other{"Other","OTHER","Unrelated",{}};
constexpr uint64_t claimBit=uint64_t{1}<<63;
constexpr uint64_t reward=uint64_t{1}<<58;

// Pure damage still goes through the real Unit/Transform and event owner.
struct Hooks {
    bool before(Entity,Entity,Real&)const{return true;}
    Real mitigate(Entity,Real amount,const game::WeaponDef*,uint16_t)const{return amount;}
    Real taken(Entity,Entity,Real amount)const{return amount;}
    uint32_t statusFlags(Entity)const{return 0;}
    Real stat(Entity,game::Stat)const{return 1_fx;}
    Real finish(Entity,Entity,uint8_t,uint16_t,Real amount)const{return amount;}
    void hit(Entity,Entity,Real)const{}
    void afterHit(Entity,Entity,const game::WeaponDef*,bool)const{}
};

bool strike(Simulation& sim,Entity target,uint64_t event);

struct Host {
    bool reverse=false;
    Entity hero{},peer{},judge{},closed{},clue{},scene{};
    std::string name()const{return "rules-project";}
    void setup(Simulation& sim,const Json&,const Json&) {
        auto& w=sim.world();
        hero=w.create(); peer=w.create(); judge=w.create(); closed=w.create(); clue=w.create(); scene=w.create();
        for(Entity e:{hero,peer}) {
            w.add<game::Unit>(e).hp=100_fx;
            w.add<Transform>(e);
        }
        const auto initial=sim.persistentSchemas().size();
        const auto count=sim.systemCount();
        const Binding unrelated[]={{hero,&other,Json::object()},{kNullEntity,&rulesSpecs[1],Json::object()}};
        installRules(sim,{});
        installRules(sim,unrelated);
        AIVERSE_TEST_CHECK(initial==sim.persistentSchemas().size() && count==sim.systemCount());
        AIVERSE_TEST_CHECK(!w.has<OathState>(hero) && !w.resourceConst<m::NexusDamageCursor>());

        std::vector<Binding> bindings{
            {hero,&rulesSpecs[0],Json::parse(R"({"channel":77,"shareBps":2500})")},
            {judge,&rulesSpecs[0],Json::parse(R"({"channel":8})")},
            {peer,&rulesSpecs[0],Json::parse(R"({"channel":77,"shareBps":10000})")},
            {closed,&rulesSpecs[0],Json::parse(R"({"channel":8})")},
            {clue,&rulesSpecs[0],Json::parse(R"({"channel":8})")},
            {scene,&rulesSpecs[0],Json::parse(R"({"channel":9})")},
            {hero,&rulesSpecs[1],Json::parse(R"({"durationTicks":20,"forbiddenEquipBit":63,"rewardBit":58,"breachEffect":72})")},
            {peer,&rulesSpecs[1],Json::parse(R"({"durationTicks":2})")},
            {hero,&rulesSpecs[2],Json::parse(R"({"credibility":500,"topicBit":63,"shareEvidence":1})")},
            {judge,&rulesSpecs[2],Json::parse(R"({"acceptance":400000,"topicBit":1})")},
            {closed,&rulesSpecs[2],Json::parse(R"({"acceptance":500001,"topicBit":2})")},
            {clue,&rulesSpecs[2],Json::parse(R"({"topicBit":4,"shareEvidence":0})")},
            {hero,&rulesSpecs[3],Json::parse(R"({"player":4,"revision":7,"knownSigns":1})")},
            {peer,&rulesSpecs[3],Json::parse(R"({"player":5,"revision":7,"knownSigns":2})")},
            {hero,&other,Json::object()}};
        if(reverse)std::reverse(bindings.begin(),bindings.end());
        installRules(sim,bindings);
        AIVERSE_TEST_CHECK(!w.has<m::NexusDamageLink>(judge) && !w.has<m::NexusDamageLink>(scene));
        AIVERSE_TEST_CHECK(!w.has<m::HitPointsComponent>(hero) && !w.resourceConst<m::DamageQueue>());
        AIVERSE_TEST_CHECK(w.get<m::NexusDamageLink>(hero).peer==peer);
        AIVERSE_TEST_CHECK(w.get<m::NexusDamageLink>(peer).peer==hero);
        AIVERSE_TEST_CHECK(w.get<m::NexusDamageLink>(peer).shareBps==10000);
        AIVERSE_TEST_CHECK(w.get<society::Person>(hero).credibility==500);
        AIVERSE_TEST_CHECK(w.get<society::DisclosureScope>(clue).shareTopics==0);
        AIVERSE_TEST_CHECK(oathRewardTags(w.get<OathState>(hero))==reward);
        AIVERSE_TEST_CHECK(w.get<GlyphBook>(hero).lastObservation==1);
        AIVERSE_TEST_CHECK(w.get<GlyphBook>(peer).lastObservation==2);
        // The scene and contact topology belong to their original owners.
        w.add<imprint::Cell>(scene).footprint=90;
        imprint::install(sim);
        sim.addSystem(SystemAccess::named("project.test.strike").include(projectNexusAccess())
            .write<game::Unit,Transform,Owner,game::Guard,game::Combat,game::Statuses>(),
            [target=hero](Simulation& current) {
                if(current.tick()==0)AIVERSE_TEST_CHECK(strike(current,target,1));
            });
        w.add<society::Contact>(w.create(),society::Contact{hero,judge,800});
        w.add<society::Contact>(w.create(),society::Contact{hero,closed});
        w.add<society::Contact>(w.create(),society::Contact{clue,judge});
    }
    void applyCommand(Simulation&,const Command&){}
    int result(Simulation&){return 0;}
    // Minimal native test host. The game module owns the mutable combat fields.
    bool serializeState(Simulation& sim,Archive& ar) {
        for(Entity e:{hero,peer}) {
            if(!ar.writing()) {
                sim.world().add<game::Unit>(e);
                sim.world().add<Transform>(e);
            }
            auto& u=sim.world().get<game::Unit>(e);
            ar(u.hp,u.lastAttacker,u.lastHitBy);
        }
        return ar.ok();
    }
    void hashState(Simulation& sim,Hasher& h) {
        for(Entity e:{hero,peer}) {
            const auto& u=*sim.world().tryGetConst<game::Unit>(e);
            h.fx(u.hp);h.u32(u.lastAttacker);h.u64(u.lastHitBy.packed());
        }
    }
};

bool strike(Simulation& sim,Entity target,uint64_t event) {
    game::Rules rules;
    rules.types.resize(1);
    return deliverProjectNexus(sim.world(),target,20_fx,event,[&](Entity e,Real amount) {
        game::applyDamage(sim,rules,e,amount,game::kDamagePure,kNullEntity,1,nullptr,Hooks{});
    });
}

void scenario(bool cow) {
    SimConfig cfg{73,60,0,true};
    auto first=std::make_unique<Host>(),second=std::make_unique<Host>();
    const auto* host=first.get();
    second->reverse=true;
    Simulation sim(cfg,std::move(first)),restored(cfg,std::move(second));
    for(auto* s:{&sim,&restored}) {
        s->setup(Json::object(),Json::object());
        s->world().enableCowSnapshots(cow);
        runtime_test::traceAccess(*s);
    }
    AIVERSE_TEST_CHECK(sim.checksum()==restored.checksum());
    const auto [reverse,hero,peer,judge,closed,clue,scene]=*host;
    (void)reverse;
    auto& w=sim.world();
    const auto words=projectGlyphWords(7);
    auto speak=[&](const World& world,uint8_t player) {
        return glyphCommand(world,hero,player,words,{1,2},{1,2,BuiltinInteraction::ToggleLock,2},
                            peer,kNullEntity,[&](Entity learner,const Command& c) {
            return learner==hero && c.player==4 && c.type==game::kCmdLock && c.param==2;
        });
    };
    AIVERSE_TEST_CHECK(!speak(w,4) && observeGlyph(w,hero,words,2,2,2));
    AIVERSE_TEST_CHECK(speak(w,4) && !speak(w,5));
    sim.step();
    AIVERSE_TEST_CHECK(!strike(sim,hero,1));
    AIVERSE_TEST_CHECK(w.get<game::Unit>(hero).hp==85_fx && w.get<game::Unit>(peer).hp==95_fx);
    AIVERSE_TEST_CHECK(!(w.get<society::Person>(judge).knowledge&(uint64_t{1}<<4)));
    AIVERSE_TEST_CHECK(society::recordCustody(w,clue,{1,0,hero,peer,hero,scene,society::TransferKind::Plant}));
    AIVERSE_TEST_CHECK(society::recordClaim(w,clue,{claimBit,1,hero,peer,society::ClaimKind::Accusation}));
    AIVERSE_TEST_CHECK(!society::investigate(w,clue,closed,peer,1));
    const auto bytes=sim.serialize();
    AIVERSE_TEST_CHECK(!bytes.empty());
    const auto checksum=sim.checksum();
    AIVERSE_TEST_CHECK(restored.deserialize(bytes));
    AIVERSE_TEST_CHECK(restored.checksum()==checksum);
    AIVERSE_TEST_CHECK(!restored.deserialize(bytes.substr(0,bytes.size()-1)));
    AIVERSE_TEST_CHECK(restored.checksum()==checksum);
    for(auto* current:{&sim,&restored}) {
        auto& world=current->world();
        AIVERSE_TEST_CHECK(speak(world,4) && !speak(world,5));
        AIVERSE_TEST_CHECK(!observeGlyph(world,hero,words,2,2,2));
        auto finding=society::investigate(world,clue,judge,peer,1);
        AIVERSE_TEST_CHECK(finding && finding->supportPermille()==500);
        AIVERSE_TEST_CHECK(!society::investigate(world,clue,closed,peer,1));
        AIVERSE_TEST_CHECK(world.get<society::ForensicFile>(clue).transfers[0].footprint==80);
        AIVERSE_TEST_CHECK(!strike(*current,hero,1) && strike(*current,peer,2));
        AIVERSE_TEST_CHECK(world.get<game::Unit>(hero).hp==65_fx && world.get<game::Unit>(peer).hp==95_fx);
        auto& vow=world.get<OathState>(hero);
        AIVERSE_TEST_CHECK(oathRewardTags(vow)==reward);
        const OathEvent equip[]={{OathAction::Equip,OathOutcome::Committed,claimBit}};
        auto changes=settleOaths(vow,current->tick(),equip);
        AIVERSE_TEST_CHECK(changes && changes->count==1 && changes->ended[0].consequence==72);
        AIVERSE_TEST_CHECK(!settleOaths(vow,current->tick(),equip) && !oathRewardTags(vow));
        current->step();
        AIVERSE_TEST_CHECK(oathRewardTags(world.get<OathState>(peer))==2);
        current->step();
        AIVERSE_TEST_CHECK(!oathRewardTags(world.get<OathState>(peer)));
        runtime_test::checkAccess(*current,{"project.test.strike","project.oath.expiry","project.forensics.knowledge","imprint.diffusion"});
    }
    AIVERSE_TEST_CHECK(sim.checksum()==restored.checksum());
    w.destroy(peer);
    AIVERSE_TEST_CHECK(strike(sim,hero,3) && w.get<game::Unit>(hero).hp==45_fx);
    std::cout<<"PASS native NEXUS, OATH, FORENSICS and GLYPH byte restore and resume, COW="<<cow<<'\n';
}

struct ExistingSociety {
    void hashState(Simulation&,Hasher&){}
    std::string name()const{return "existing-society";}
    void setup(Simulation& sim,const Json&,const Json&) {
        auto& world=sim.world();
        society::install(sim);
        society::registerDisclosurePersistence(sim);
        const auto count=sim.systemCount(),schemas=sim.persistentSchemas().size();
        const auto who=world.create();
        world.add<society::Person>(who).knowledge=8;
        world.add<society::DisclosureScope>(who,society::DisclosureScope{0,8});
        const Binding row{who,&rulesSpecs[2],Json::parse(R"({"shareEvidence":1,"topicBit":1})")};
        installRules(sim,{&row,1});
        AIVERSE_TEST_CHECK(count==sim.systemCount() && schemas+1==sim.persistentSchemas().size());
        AIVERSE_TEST_CHECK(world.has<society::ForensicFile>(who));
        AIVERSE_TEST_CHECK(world.get<society::Person>(who).knowledge==10);
        const auto& policy=world.get<society::DisclosureScope>(who);
        AIVERSE_TEST_CHECK(policy.shareTopics==0 && policy.receiveTopics==8);
    }
    void applyCommand(Simulation&,const Command&){}
    int result(Simulation&){return 0;}
};
}

int main() {
    Simulation alreadyInstalled(SimConfig{73,60,0,true},std::make_unique<ExistingSociety>());
    alreadyInstalled.setup(Json::object(),Json::object());
    scenario(false);
    scenario(true);
}
