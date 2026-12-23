#include "Lab.h"
#include "aiverselib/systems/OathInventory.h"
#include <cmath>

namespace lab {
namespace arrow_ward {
using namespace aiverse::lib::systems;
namespace m=aiverse::lib::mechanics;
namespace gp=aiverse::lib::gameplay;
struct ArcherRange {
    Entity hero{},archer{};
    uint64_t request=0;
    uint32_t defended=0,hits=0;
    int flight=0,burst=0;
    bool stopped=false;
};

constexpr OathRule unarmed{1,1,UINT32_MAX/2,{},1,0,2,9};
bool protectedNow(const World& world,Entity hero) {
    return (oathRewardTags(*world.tryGetConst<OathState>(hero))&2)!=0;
}

void setup(Simulation& s) {
    s.setCommandAccess(oathEquipAccess().write<OathState,m::InventoryComponent,m::InventoryEquipment>()
        .readResource<m::InventoryCatalog>().writeResource<ArcherRange>().stage("input"));
    auto& w=s.world();
    auto& r=w.setResource<ArcherRange>();
    r.hero=w.create(); r.archer=w.create();
    w.add<OathUses>(r.hero); w.add<OathEquipCursor>(r.hero);
    (void)acceptOath(w.add<OathState>(r.hero),unarmed,s.tick(),0,0);
    w.add<m::InventoryEquipment>(r.hero);
    w.add<m::InventoryComponent>(r.hero).items={{1,1}};
    w.setResource<m::InventoryCatalog>().byType.emplace(1,gp::ItemType{1,1,0,1});
    w.setResource<m::InventoryCommandQueue>();
    w.setResource<m::InventoryResultQueue>();
    m::addInventoryTransactionSystem(s,"lab.oath.inventory");
    s.addSystem(SystemAccess::named("lab.oath.settle").include(oathSettlementAccess())
        .writeResource<ArcherRange>().stage("settle"),[](Simulation& sim) {
            auto& w=sim.world();
            auto& r=*w.resource<ArcherRange>();
            if(r.flight)--r.flight;
            if(r.burst)--r.burst;
            (void)settleOathUses(w,r.hero,sim.tick(),[&](Entity,const OathTermination& end) {
                if(end.consequence==unarmed.breachEffect)r.burst=40;
            });
        });
}

void act(Simulation& sim,int action) {
    auto& w=sim.world();
    auto& r=*w.resource<ArcherRange>();
    if(action==0) {
        r.stopped=protectedNow(w,r.hero);
        if(r.stopped)++r.defended; else ++r.hits;
        r.flight=54;
    } else if(action==1) {
        auto& gear=w.get<m::InventoryEquipment>(r.hero);
        if(gear.slots.empty()) {
            (void)queueOathEquip(w,r.hero,sim.tick(),++r.request,1,0,
                [&](Entity actor,int64_t item,uint32_t slot)->std::optional<OathEquipTerms>{
                    if(actor!=r.hero || item!=1 || slot!=0)return {};
                    return OathEquipTerms{1,false};
                });
        } else {
            auto& bag=w.get<m::InventoryComponent>(r.hero);
            const auto& catalog=w.resourceConst<m::InventoryCatalog>()->byType;
            auto lookup=[&](int64_t type)->std::optional<gp::ItemType>{
                auto it=catalog.find(type);
                return it==catalog.end()?std::nullopt:std::optional<gp::ItemType>{it->second};
            };
            if(gp::unequipItem(bag.items,gear.slots,bag.config,0,lookup)) {
                (void)acceptOath(w.get<OathState>(r.hero),unarmed,sim.tick(),0,0);
                r.burst=0;
            }
        }
        r.flight=0;
    }
}

std::string status(const World& w,bool ru) {
    const auto& r=*w.resourceConst<ArcherRange>();
    bool ward=protectedNow(w,r.hero);
    return std::string(ward?(ru?"Под защитой":"Protected"):(ru?"Клятва нарушена":"Oath broken"))+
        (ru?"   Отбито ":"   Blocked ")+std::to_string(r.defended)+(ru?"   Попало ":"   Hits ")+std::to_string(r.hits);
}

void draw(const World& w,Set& s) {
    const auto& r=*w.resourceConst<ArcherRange>();
    const bool ward=protectedNow(w,r.hero);
    const bool equipped=!w.tryGetConst<m::InventoryEquipment>(r.hero)->slots.empty();
    const uint32_t accent=ward?mint:coral;
    constexpr float archer=-5.2f, hero=3.6f, aim=1.35f;
    const float p=r.flight?std::min(1.f,(54-r.flight)/24.f):0.f;
    // The archer holds a bow bent by the string.
    s.robot({archer,0,0},demo::kPi/2,amber,0,1.1f);
    const auto limb=[&](float u){return float3{archer+1.25f-.55f*u*u,aim+1.15f*u,.18f};};
    for(int i=-6;i<6;++i)s.rod(limb(float(i)/6),limb(float(i+1)/6),.055f-.004f*std::abs(float(i)),wood);
    const float pull=r.flight?0:.42f;
    for(float side:{-1.f,1.f})s.rod(limb(side),{archer+.7f-pull,aim,.18f},.012f,white);
    s.box({archer-.9f,.3f,-1.f},{.5f,.6f,.5f},wood); // quiver
    for(int i=0;i<4;++i)s.rod({archer-1.f+.08f*float(i),.4f,-1.f},{archer-1.05f+.12f*float(i),1.3f,-1.05f},.02f,steel);
    // The knight under the oath: armour, a crest and a shield of light.
    s.rod({hero,0,0},{hero,.16f,0},1.35f,slate);
    s.robot({hero,.16f,0},-demo::kPi/2,{0x7ea6da,0,1,.8f},0,1.25f);
    s.box({hero,2.62f,0},{.62f,.22f,.12f},amber);
    for(float z:{-.55f,.55f})s.ball({hero,1.68f,z},.24f,{steel,0,1,.9f});
    s.ball({hero-.36f,1.36f,0},.15f,{accent,.9f});
    if(ward) {
        s.ball({hero,1.55f,0},2.05f,{mint,.35f,.16f,.9f});
        for(int i=0;i<3;++i) {
            const float a=float(s.seconds)*.5f+float(i)*1.047f;
            s.ring({hero,1.55f,0},{std::cos(a),.45f,std::sin(a)},2.06f,.02f,{mint,.9f});
        }
    }
    // The sword waits in a stand until the knight draws it.
    const auto sword=[&](float3 grip,float3 tip) {
        const float3 d=render::normalize(tip-grip), cross=render::normalize(render::cross(d,{1,0,.01f}));
        s.rod(grip-d*.18f,grip+d*.18f,.05f,wood);
        s.rod(grip+d*.2f-cross*.24f,grip+d*.2f+cross*.24f,.045f,gold);
        s.cone(grip+d*.2f,tip,.075f,{white,.1f,1,.9f});
        s.ball(grip-d*.2f,.07f,gold);
    };
    if(equipped)sword({hero-.35f,1.05f,.72f},{hero-1.1f,2.75f,.95f});
    else {
        s.box({hero+.4f,.3f,2.6f},{.8f,.6f,.5f},stone);
        sword({hero+.4f,1.75f,2.6f},{hero+.4f,.45f,2.6f});
    }
    if(r.burst)for(int i=0;i<14;++i) { // the broken oath scatters
        const float a=float(i)*.449f, up=std::sin(float(i)*2.3f), d=2.05f+float(40-r.burst)*.035f;
        const float3 at{hero+d*std::cos(a),1.7f+up*d*.6f,d*std::sin(a)};
        s.crystal(at,{at.x,at.y+.35f,at.z},.1f,{coral,.9f});
    }
    // The arrow stops at the shield or reaches the armour.
    const float end=r.stopped?hero-2.05f:hero-.5f, start=archer+1.3f;
    const float x=start+p*(end-start);
    if(!r.flight || p<1 || r.flight>8) {
        const float drop=r.stopped && p==1?float(30-r.flight)*.035f:0;
        s.rod({x-1.1f,aim-drop*.6f,.18f},{x-.1f,aim-drop,.18f},.022f,wood);
        s.cone({x-.12f,aim-drop,.18f},{x+.05f,aim-drop,.18f},.055f,{white,0,1,.9f});
        for(float side:{-1.f,1.f})s.box({x-1.02f,aim-drop*.6f+side*.05f,.18f},{.2f,.08f,.015f},coral);
    }
    if(r.flight && p==1)s.ring({end,aim,.1f},{1,0,0},.2f+float(30-r.flight)*.035f,.03f,{r.stopped?mint:coral,1,float(r.flight)/30});
}
} // namespace arrow_ward
const Exhibit oath{"oath",{"Клятва безоружного","Unarmed oath"},
    {"Клятва отражает стрелы. Возьмите меч, затем уберите его, чтобы возобновить клятву.",
     "The oath blocks arrows. Draw your sword to break it, then sheathe it to renew the oath."},
    {"Выпустить стрелу","Shoot arrow"},{"Взять / убрать меч","Draw / sheathe sword"},
    arrow_ward::setup,arrow_ward::act,arrow_ward::status,arrow_ward::draw};
} // namespace lab
