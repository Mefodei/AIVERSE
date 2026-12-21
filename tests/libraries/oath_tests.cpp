#include "aiverselib/systems/Oath.h"
#include "engine/mechanics/EcsDamageSystems.h"
#include <iostream>
#include <stdexcept>
#include <string>

using namespace aiverse;
using namespace aiverse::lib::systems;
namespace m=aiverse::lib::mechanics;

static void check(bool result,const char* why) {
    if(!result)throw std::runtime_error(why);
}

static constexpr uint64_t kHero=1,kWeapon=2,kPotion=4;
static constexpr uint64_t kArrowWard=1,kOtherBuff=2;
static constexpr OathRule unarmed{11,7,5,{kHero,0,0},kWeapon,kWeapon,kArrowWard,41};
static constexpr OathEvent equip{OathAction::Equip,OathOutcome::Committed,kWeapon};

static std::string save(OathState state) {
    std::string bytes;
    Archive write(&bytes);
    write(state);
    check(write.ok(),"serialize");
    return bytes;
}

static void lifecycle(bool cow) {
    World world;
    Entity hero=world.create();
    world.add<OathState>(hero);
    world.add<m::HitPointsComponent>(hero);
    world.enableCowSnapshots(cow);
    auto state=[&]() -> OathState& {return world.get<OathState>(hero);};
    check(!acceptOath(state(),unarmed,1,0,0),"missing entry tags");
    check(!acceptOath(state(),unarmed,1,kHero,kWeapon),"already armed");
    check(acceptOath(state(),unarmed,1,kHero,0),"unarmed oath");
    OathRule other{12,7,9,{},0,kPotion,kOtherBuff,42};
    check(!acceptOath(state(),other,1,kHero,0),"exclusive group");
    other.exclusiveGroup=0;
    check(acceptOath(state(),other,1,kHero,0),"independent oath");
    check(!acceptOath(state(),other,1,kHero,0),"duplicate oath");
    const OathEvent ignored[]={{OathAction::Equip,OathOutcome::Attempt,kWeapon},
                               {OathAction::Use,OathOutcome::Forced,kWeapon}};
    const auto intact=settleOaths(state(),1,ignored);
    check(intact && !intact->count,"attempt or forced action broke oath");
    auto arrow=[&](uint64_t external) {
        const auto tags=external|oathRewardTags(state());
        const int32_t amount=matches(tags,{kArrowWard,0,0})?0:20;
        return m::applyIntegerHitPointDamage(world.get<m::HitPointsComponent>(hero).current,amount);
    };
    check(arrow(0)==0,"missing ward");
    const auto bytes=save(state());
    const World before=world;
    auto breakOath=[&] {
        const OathEvent actions[]={equip,equip};
        auto changes=settleOaths(state(),2,actions,11);
        check(changes && changes->count==1 && changes->ended[0].reason==OathEnd::Broken &&
              changes->ended[0].id==11 && changes->ended[0].consequence==41,
              "breach should outrank cancellation and fire once");
        check(oathRewardTags(state())==kOtherBuff,"removed unrelated reward");
        check(!settleOaths(state(),2,actions) && !settleOaths(state(),1,{}),"duplicate or stale batch");
        check(arrow(kArrowWard)==0 && arrow(0)==20,"external ward or revocation failed");
        return save(state());
    };
    const auto after=breakOath();
    world=before;
    check(breakOath()==after,"snapshot continuation");
    world=before;
    state()={};
    Archive read(bytes);
    read(state());
    check(read.ok() && !read.remaining() && breakOath()==after,"load continuation");
    for(int i=0;i<3;++i) {
        std::string bad=bytes;
        if(!i)bad.pop_back();
        if(i==1)bad[0]=2;
        if(i==2)bad[6]=100;
        Archive corrupt(bad);
        corrupt(state());
        check(!corrupt.ok() && save(state())==after,"bad archive mutated state");
    }
    const auto cancelled=settleOaths(state(),3,{},12);
    check(cancelled && cancelled->count==1 && cancelled->ended[0].reason==OathEnd::Cancelled &&
          !cancelled->ended[0].consequence && !oathRewardTags(state()),"cancellation");
}

static void bounds() {
    OathState state;
    check(!acceptOath(state,unarmed,UINT32_MAX-1,kHero,0),"overflow");
    check(acceptOath(state,unarmed,5,kHero,0),"accept");
    const auto before=save(state);
    std::array<OathEvent,65> tooMany{};
    check(!settleOaths(state,6,tooMany) && save(state)==before,"oversized batch");
    const OathEvent bad[]={{OathAction::Use,static_cast<OathOutcome>(99),kWeapon}};
    check(!settleOaths(state,6,bad) && save(state)==before,"bad event");
    const OathEvent actions[]={equip};
    const auto expired=settleOaths(state,10,actions,11);
    check(expired && expired->count==1 && expired->ended[0].reason==OathEnd::Expired &&
          expired->ended[0].consequence==0 && !oathRewardTags(state),"expiry priority");
    check(!acceptOath(state,unarmed,10,kHero,0),"reopen a settled tick");
    for(uint32_t n=1;n<=4;++n) {
        OathRule rule{n,0,10,{},0,kPotion,kArrowWard,7};
        check(acceptOath(state,rule,11,0,0),"fill slots");
    }
    check(!acceptOath(state,unarmed,11,kHero,0),"capacity");
    const auto cancel=settleOaths(state,11,{},1);
    check(cancel && cancel->count==1 && oathRewardTags(state)==kArrowWard,"overlapping rewards");
    const OathEvent use[]={{OathAction::Use,OathOutcome::Committed,kPotion}};
    const auto broken=settleOaths(state,12,use);
    check(broken && broken->count==3 && !oathRewardTags(state),"use event");
    for(uint32_t n=0;n<3;++n)
        check(broken->ended[n].id==n+2 && broken->ended[n].consequence==7,"order");
}

int main() {
    lifecycle(false);
    lifecycle(true);
    bounds();
    std::cout<<"PASS OATH admission, action results, precedence, shared grants, queue bounds, save and rollback\n";
}
