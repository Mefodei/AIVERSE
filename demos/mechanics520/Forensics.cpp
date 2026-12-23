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

void draw(const World& world,Set& s) {
    const auto& f=*world.resourceConst<Case>();
    const auto file=counts(world,f);
    // A balance weighs testimony against alibis. Every witness counts once.
    const float weight=float(file.supportPermille())*.001f;
    const float lean=file.accusations+file.contradictions?std::clamp((weight-.5f)*.7f,-.3f,.3f):0;
    constexpr float top=3.9f, arm=2.3f;
    s.rod({0,0,-.6f},{0,.25f,-.6f},1.1f,slate);
    s.rod({0,.25f,-.6f},{0,top,-.6f},.12f,{gold,0,1,.8f});
    s.ball({0,top+.12f,-.6f},.22f,{gold,.1f,1,.8f});
    const float3 across{std::cos(lean),std::sin(lean),0};
    const float3 hinge{0,top,-.6f};
    s.rod(hinge-across*arm,hinge+across*arm,.08f,{gold,0,1,.8f});
    for(int side=0;side<2;++side) {
        const float dir=side?1.f:-1.f;
        const float3 end=hinge+across*(dir*arm), pan{end.x,end.y-2.1f,end.z};
        const uint32_t color=side?mint:coral;
        for(int i=0;i<3;++i) {
            const float a=float(i)*2.094f+.5f;
            s.rod(end,{pan.x+.82f*std::cos(a),pan.y,pan.z+.82f*std::sin(a)},.018f,gold);
        }
        s.rod({pan.x,pan.y-.08f,pan.z},{pan.x,pan.y,pan.z},.9f,{gold,0,1,.8f});
        const int known=side?file.contradictions:file.accusations;
        for(int i=0;i<known;++i) {
            const float a=float(i)*2.094f+1.57f;
            const float3 at{pan.x+.4f*std::cos(a),pan.y,pan.z+.4f*std::sin(a)};
            s.rod(at,{at.x,at.y+.42f,at.z},.24f,{color,.2f,1,.7f});
            s.ball({at.x,at.y+.5f,at.z},.1f,{color,.2f,1,.7f});
        }
        // Three witnesses stand on each side. The one who speaks steps forward and lights up.
        const int last=f.interview[side]?(f.interview[side]-1)%3:-1;
        for(int i=0;i<3;++i) {
            const bool speaks=f.active==side && f.flash && i==last, asked=i<f.interview[side];
            const float x=dir*(3.9f+1.15f*float(i)), z=.6f+.35f*float(i)+(speaks?.9f:0);
            s.robot({x,0,z},-dir*.5f,{asked?color:steel,speaks?.3f:0},speaks?float(s.seconds)*8:0,.95f);
            if(speaks)s.crystal({x,2.15f,z},{x,2.65f,z},.16f,{color,1});
        }
    }
    // The planted clue lies in front under glass.
    s.box({0,.4f,1.9f},{1.3f,.8f,1.f},wood);
    s.crystal({0,.85f,1.9f},{0,1.35f,1.9f},.2f,{violet,.5f,1,.9f});
    s.box({0,1.14f,1.9f},{.95f,.65f,.75f},{white,.05f,.18f,.9f});
    // Case strength from 0 to 100%.
    s.box({0,.12f,3.1f},{5.f,.2f,.4f},ink);
    s.bar({-2.4f+2.4f*weight,.24f,3.1f},{4.8f*weight,.1f,.26f},{amber,.6f});
}
} // namespace testimony
const Exhibit forensics{"forensics",{"Проверка улик","Weighing evidence"},
    {"Сопоставьте показания с алиби. Повторный опрос того же свидетеля не усилит обвинение.",
     "Compare testimony with alibis. Interviewing the same witness twice adds no weight."},
    {"Опросить свидетеля","Ask witness"},{"Проверить алиби","Check alibi"},
    testimony::setup,testimony::act,testimony::status,testimony::draw};
} // namespace lab
