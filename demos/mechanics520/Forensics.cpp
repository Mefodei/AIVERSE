#include "Lab.h"
#include "aiverselib/world/SocietyForensics.h"
#include <cmath>

namespace lab {
namespace testimony {
using namespace society;
namespace m=aiverse::lib::mechanics;
struct Case {
    Entity clue{},suspect{},viewer{};
    Entity channels[2][3]{};
    int interview[2]{},active=-1;
    int flash=0;
};

void setup(Simulation& sim) {
    sim.setCommandAccess(SystemAccess::named("lab.interview").write<Contact>()
        .writeResource<Case>().hasOrderedEffects().stage("input"));
    auto& w=sim.world();
    auto& file=w.setResource<Case>();
    file.clue=w.create();file.suspect=w.create();file.viewer=w.create();
    w.add<ForensicFile>(file.clue);
    w.add<Person>(file.viewer);
    const auto thief=w.create(),tile=w.create();
    w.add<imprint::Cell>(tile).footprint=90;
    w.add<m::InventoryComponent>(thief).items={{1,1}};
    w.add<m::InventoryComponent>(file.suspect);
    w.setResource<m::InventoryCatalog>().byType.emplace(1,lib::gameplay::ItemType{1,1,1,0});
    // A planted item starts this investigation. Only the server knows
    // who put it there. The canvas receives the investigator's counts.
    if(!imprint::advance(w,sim.tick()) ||
       !transferEvidence(sim,file.clue,{1,sim.tick(),thief,file.suspect,thief,tile,TransferKind::Plant},
            [&](Entity e,const CustodyEvent& incident) {
                return e==file.clue && incident.actor==thief && incident.to==file.suspect?1:0;
            }))return;
    for(int group=0;group<2;++group)for(int i=0;i<3;++i) {
        const auto witness=w.create();
        const Mask topic=Mask{1}<<(3*group+i);
        w.add<Person>(witness,Person{topic});
        const auto kind=group?ClaimKind::Alibi:ClaimKind::Accusation;
        if(!recordClaim(w,file.clue,{topic,1,witness,file.suspect,kind,30,uint32_t(50+i*15)}))return;
        const auto link=w.create();
        w.add<Contact>(link,Contact{witness,file.viewer,1000,false});
        file.channels[group][i]=link;
    }
    society::install(sim,"lab.forensics.knowledge");
    sim.addSystem(SystemAccess::named("lab.forensics.interview").writeResource<Case>()
        .write<Contact>().stage("close"),[](Simulation& current) {
            auto& w=current.world();
            auto& f=*w.resource<Case>();
            if(f.flash)--f.flash;
            if(f.flash==51) {
                // Close every link opened this tick, including two rapid
                // interviews submitted before the same simulation barrier.
                for(const auto& group:f.channels)for(Entity link:group)
                    if(auto* contact=w.tryGet<Contact>(link))contact->enabled=false;
            }
        });
}

void act(Simulation& sim,int action) {
    if(action<0 || action>1)return;
    auto& w=sim.world();
    auto& f=*w.resource<Case>();
    int index=f.interview[action]%3;
    auto* contact=w.tryGet<Contact>(f.channels[action][index]);
    if(!contact)return;
    contact->enabled=true;
    f.interview[action]=index+1;
    f.active=action;f.flash=52;
}

Investigation counts(const World& world,const Case& f) {
    return investigate(world,f.clue,f.viewer,f.suspect,1).value_or(Investigation{});
}

std::string status(const World& world,bool ru) {
    const auto& f=*world.resourceConst<Case>();
    if(f.active<0)return ru?"Улика найдена. Версия не проверена.":"Clue found. No testimony yet.";
    auto assessment=counts(world,f);
    return std::string(f.active?(ru?"Алиби ":"Alibi "):(ru?"Свидетель ":"Witness "))+
        std::to_string(f.interview[f.active])+(ru?"   /   Вес обвинения ":"   /   Case strength ")+
        std::to_string(assessment.supportPermille()/10)+"%";
}

void draw(const World& world,Canvas& c) {
    const auto& f=*world.resourceConst<Case>();
    const auto publicCase=counts(world,f);
    c.box(63,57,674,272,0x07121f,19);
    c.box(58,49,674,272,0x5d4837,19);c.box(65,56,660,258,0x263244,12);
    for(float x:{80.f,710.f})for(float y:{72.f,298.f})c.disc(x,y,4,steel);
    c.line(180,103,391,155,coral,3);c.line(607,103,391,155,mint,3);
    c.line(180,103,409,226,coral,3);c.line(607,103,409,226,mint,3);
    // A pinned witness statement and an independent time check.
    for(int i=0;i<2;++i) {
        float x=i?611:180;
        uint32_t color=i?mint:coral;
        bool active=f.active==i && f.flash;
        float y=156.f-(active?7:0);
        c.box(x-66,y-61,140,151,0x101c2c,6);
        c.box(x-70,y-65,140,150,active?white:0xd9e4e6,5);
        c.box(x-62,y-57,124,111,0xbccecf,4);
        c.disc(x,y-58,10,0x284154);c.disc(x-1,y-61,9,color);
        c.disc(x-4,y-64,3,white);
        if(i) {
            c.ring(x,y+3,38,0x235859,5);
            for(int j=0;j<12;++j) {
                float a=j*.523599f;
                c.disc(x+31*std::cos(a),y+3+31*std::sin(a),2,0x235859);
            }
            c.line(x,y+3,x,y-20,ink,5);c.line(x,y+3,x+18,y+14,ink,5);c.disc(x,y+3,5,ink);
        } else {
            c.box(x-42,y-23,84,48,0x873f42,11);
            c.line(x-25,y+19,x-31,y+38,0x873f42,10);
            for(int a:{-1,0,1})c.disc(x+19*a,y,5,white);
        }
        int known=i?publicCase.contradictions:publicCase.accusations;
        for(int j=0;j<3;++j) {
            float px=x-27+j*27.f;
            c.disc(px,y+69,8,known>j?(i?0x176756:0xa8343b):0x8296a3);
            if(known>j)c.disc(px,y+69,3,white);
        }
        c.label(x,274,i?c.tr("Алиби","Alibis"):c.tr("Показания","Witnesses"),color,24);
    }
    c.box(325,99,150,156,0x121e30,8);c.box(320,93,150,155,0xe0d8c6,7);
    c.box(330,103,130,135,0x426485,4);
    c.disc(395,148,30,0x1b304a);c.box(344,180,102,58,0x1b304a,27);
    c.line(428,207,475,259,ink,20);
    c.line(428,207,475,259,amber,12);
    c.ring(395,168,61,ink,11);c.ring(395,168,61,amber,5);
    c.line(353,156,379,128,white,4);
    c.disc(395,98,8,amber);
    c.label(395,202,std::to_string(publicCase.supportPermille()/10)+"%",white,30);
    c.label(395,355,c.tr("Вес обвинения","Case strength"),amber,27);
}
} // namespace testimony
const Exhibit forensics{"forensics",{"Проверка улик","Weighing evidence"},
    {"Сопоставьте показания с алиби. Повторный опрос того же свидетеля не усилит обвинение.",
     "Compare testimony with alibis. Interviewing the same witness twice adds no weight."},
    {"Опросить свидетеля","Ask witness"},{"Проверить алиби","Check alibi"},
    testimony::setup,testimony::act,testimony::status,testimony::draw};
} // namespace lab
