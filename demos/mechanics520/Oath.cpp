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

void draw(const World& w,Canvas& c) {
    const auto& r=*w.resourceConst<ArcherRange>();
    bool ward=protectedNow(w,r.hero);
    bool equipped=!w.tryGetConst<m::InventoryEquipment>(r.hero)->slots.empty();
    uint32_t accent=ward?mint:coral;
    c.label(580,45,ward?c.tr("Клятва действует","Oath intact"):c.tr("Клятва нарушена","Oath broken"),accent,28);
    // Laminated bow, bound grip and nocked arrow.
    c.box(65,305,174,13,0x071325,7);
    for(int side:{-1,1}) {
        c.line(133,194,225,194+side*104,steel,2);
        for(int i=0;i<8;++i) {
            auto x=[](int j){return 173.f+.82f*j*j;};
            c.line(x(i),194+side*13*i,x(i+1),194+side*13*(i+1),0x6d3e2e,14);
            c.line(x(i)-3,194+side*13*i,x(i+1)-3,194+side*13*(i+1),amber,6);
        }
        c.disc(225,194+side*104,7,white);
    }
    c.box(161,167,24,54,0x714539,6);
    for(int i=0;i<5;++i)c.line(163,174+i*9,183,171+i*9,amber,3);
    c.label(172,350,c.tr("Лучник","Archer"),amber,26);

    // Helm, visor, articulated cuirass and greaves.
    c.box(478,310,204,21,0x061124,10);
    if(ward) {
        c.disc(580,199,119,0x0d3340);
        c.ring(580,199,120,mint,4);
        c.ring(580,199,109,0x25665f,3);
        for(int i=0;i<8;++i) {
            float a=float(c.seconds)*.52f+i*.785398f;
            c.disc(580+120*std::cos(a),199+120*std::sin(a),5,white);
        }
    }
    for(int side:{-1,1}) {
        c.line(580+side*22,244,580+side*28,299,0x30466e,25);
        c.box(580+side*31-19,289,38,19,steel,6);
        c.line(580+side*45,197,580+side*58,237,0x3e5b82,22);
        c.disc(580+side*42,190,19,blue);
    }
    c.box(541,174,78,87,0x47638a,14);
    c.box(545,177,70,65,0x749bd0,12);
    c.box(572,178,16,66,0xa8cdf5,7);
    c.box(537,238,86,13,0x4c3538,6); c.box(569,235,22,19,amber,3);
    c.box(544,112,72,62,0x9ebee0,22);
    c.box(549,119,62,48,0x557caf,14);
    c.box(552,138,56,14,ink,6);
    c.box(558,142,16,5,accent,2); c.box(586,142,16,5,accent,2);
    c.box(575,99,10,37,amber,5);
    c.disc(580,206,16,ink);c.disc(580,206,9,accent);
    if(equipped) {
        c.line(627,248,701,111,steel,17);
        c.line(633,234,704,104,white,6);
        c.line(622,211,663,235,amber,10);
        c.line(643,222,621,259,0xa16a43,10);
        c.disc(620,260,8,amber);
    }
    if(r.burst)for(int i=0;i<12;++i) {
        float a=i*.523599f,dist=128+(40-r.burst)*.43f;
        c.line(580+dist*std::cos(a),199+dist*std::sin(a),
               580+(dist+11)*std::cos(a),199+(dist+11)*std::sin(a),coral,4);
    }
    c.label(580,357,equipped?c.tr("С мечом","Sword drawn"):c.tr("Без оружия","Unarmed"),white,26);
    float p=r.flight?std::min(1.f,(54-r.flight)/24.f):0.f;
    float x=262+p*(r.stopped?195:275);
    if(r.flight && p==1) {
        c.ring(x,194,9+(30-r.flight)*.85f,r.stopped?mint:coral,3);
        c.label(340,132,r.stopped?c.tr("Блок","Blocked"):c.tr("Урон","Hit"),r.stopped?mint:coral,27);
    }
    c.line(x-129,194,x,194,amber,5);
    for(int side:{-1,1}) {
        c.line(x-126,194+side*10,x-108,194,coral,6);
        c.line(x-19,194+side*10,x,194,white,5);
    }
}
} // namespace arrow_ward
const Exhibit oath{"oath",{"Клятва безоружного","Unarmed oath"},
    {"Клятва отражает стрелы. Возьмите меч, затем уберите его, чтобы возобновить клятву.",
     "The oath blocks arrows. Draw your sword to break it, then sheathe it to renew the oath."},
    {"Выпустить стрелу","Shoot arrow"},{"Взять / убрать меч","Draw / sheathe sword"},
    arrow_ward::setup,arrow_ward::act,arrow_ward::status,arrow_ward::draw};
} // namespace lab
