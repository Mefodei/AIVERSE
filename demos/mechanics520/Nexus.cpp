#include "Lab.h"
#include "engine/mechanics/EcsDamageSystems.h"
#include <cmath>

namespace lab {
namespace shared_hit {
namespace m=aiverse::lib::mechanics;
struct Duel {
    Entity target{},partner{};
    uint64_t shot=0;
    int flash=0;
};
struct Impact { int amount=0; };

void setup(Simulation& s) {
    s.setCommandAccess(m::nexusRouteAccess().write<m::NexusDamageLink,m::HitPointsComponent,Impact>()
        .writeResource<Duel>().stage("input"));
    auto& w=s.world();
    auto& d=w.setResource<Duel>();
    d.target=w.create(); d.partner=w.create();
    for(Entity e:{d.target,d.partner}) {
        w.add<m::HitPointsComponent>(e);
        w.add<Impact>(e);
    }
    w.add<m::NexusDamageLink>(d.target,m::NexusDamageLink{d.partner,5000});
    w.setResource<m::DamageQueue>();
    w.setResource<m::NexusDamageCursor>();
    s.addSystem(SystemAccess::named("lab.nexus.fade").writeResource<Duel>().stage("presentation"),
        [](Simulation& current) {
            auto& t=current.world().resource<Duel>()->flash;
            if(t>0)--t;
        });
    m::addDamageResolutionSystem(s,"lab.nexus.resolve",[](Simulation& current,const m::DamageApplied& hit){
        current.world().get<Impact>(hit.target).amount=hit.applied;
    },m::DirectHitDamagePolicy{},SystemAccess{}.write<Impact>());
}

// The lab has already authenticated this action. The barrier owns all HP loss.
void act(Simulation& s,int action) {
    auto& w=s.world();
    auto& d=*w.resource<Duel>();
    auto& link=w.get<m::NexusDamageLink>(d.target);
    if(action==1) {
        link.shareBps=link.shareBps?0:5000;
        d.flash=0;
    } else if(action==0) {
        // Start another trial on the next shot if a full hit would overkill.
        if(w.get<m::HitPointsComponent>(d.target).current<(link.shareBps?10:20)) {
            for(Entity e:{d.target,d.partner})w.get<m::HitPointsComponent>(e)={};
        }
        w.get<Impact>(d.target)={}; w.get<Impact>(d.partner)={};
        const uint64_t id=++d.shot;
        if(m::routeNexusDamage(w,{d.target,kNullEntity,uint32_t(id),20},id,1)==m::NexusDelivery::Queued)
            d.flash=58;
    }
}

std::string status(const World& w,bool ru) {
    const auto& d=*w.resourceConst<Duel>();
    bool linked=w.tryGetConst<m::NexusDamageLink>(d.target)->shareBps!=0;
    auto hp=[&](Entity e){return std::to_string(w.tryGetConst<m::HitPointsComponent>(e)->current);};
    return std::string(linked?(ru?"Связь 50%":"50% link"):(ru?"Связь разорвана":"Disconnected"))+
           "   /   "+hp(d.target)+" + "+hp(d.partner)+(ru?" ОЗ":" HP");
}

void draw(const World& w,Set& s) {
    const auto& d=*w.resourceConst<Duel>();
    const bool linked=w.tryGetConst<m::NexusDamageLink>(d.target)->shareBps!=0;
    const float t=float(s.seconds);
    constexpr float y=2.5f, apart=3.6f;
    // The link: a glass pipe with moving charges, or two torn ends.
    for(float side:{-1.f,1.f}) {
        s.rod({side*2.6f,y,0},{side*(linked?0:1.f),y,0},.16f,{linked?mint:steel,linked?.25f:0,.35f,.8f});
        s.ring({side*2.55f,y,0},{1,0,0},.3f,.08f,{steel,0,1,.7f});
        if(!linked) {
            s.ring({side*1.f,y,0},{1,0,0},.19f,.05f,{coral,.7f});
            for(int i=0;i<4;++i) {
                const float a=float(i)*1.57f+side, r=.12f+.1f*std::abs(std::sin(t*9+float(i)*2));
                s.rod({side*.98f,y,0},{side*.72f,y+std::sin(a)*r,std::cos(a)*r},.018f,{coral,.9f});
            }
        }
    }
    if(linked)for(int i=0;i<6;++i)
        s.ball({-2.5f+std::fmod(t*1.6f+float(i)*.833f,5.f),y,0},.1f,{white,1});
    const auto reactor=[&](Entity e,float x,uint32_t accent,float phase) {
        const int hp=w.tryGetConst<m::HitPointsComponent>(e)->current;
        const int loss=w.tryGetConst<Impact>(e)->amount;
        const float shock=d.flash && loss?float(d.flash)/58:0, shake=shock*.07f*std::sin(t*70);
        s.rod({x,0,0},{x,.35f,0},1.25f,slate);
        s.rod({x,.35f,0},{x,.6f,0},.95f,ink);
        s.ring({x,.36f,0},{0,1,0},1.12f,.05f,{accent,.6f});
        const float lift=y+.09f*std::sin(t*2+phase);
        s.crystal({x+shake,lift-1.15f,0},{x+shake,lift+1.25f,0},.68f,{shock>.5f?coral:accent,.35f+.4f*shock,1,.9f});
        // Ten cells of health stand around the crystal.
        for(int i=0;i<10;++i) {
            const float a=(float(i)+.5f)*demo::kPi/5+demo::kPi/2;
            const bool full=i<(hp+9)/10;
            const float3 at{x+1.5f*std::cos(a),lift,1.5f*std::sin(a)};
            s.box(at,{.16f,.62f,.34f},{full?accent:ink,full?.55f:0},-a);
        }
        if(shock>0)for(int i=0;i<loss/5;++i) { // fragments fly off: one for five points of damage
            const float a=float(i)*2.1f+.6f, r=1.f+(1-shock)*2.2f;
            s.crystal({x+std::cos(a)*r,lift+.6f+(1-shock)*1.2f,std::sin(a)*r},{x+std::cos(a)*r,lift+1.f+(1-shock)*1.2f,std::sin(a)*r},.11f,{coral,.9f});
        }
        if(shock>0)s.ring({x,lift,0},{0,1,0},1.7f+(1-shock)*1.4f,.03f,{coral,.9f,.3f+.6f*shock});
    };
    reactor(d.target,-apart,blue,0);
    reactor(d.partner,apart,violet,1);
    // The weapon that strikes the target.
    const float recoil=d.flash>48?.25f:0;
    s.rod({-apart,0,4.6f},{-apart,1.f,4.6f},.35f,slate);
    s.box({-apart,1.4f,4.7f+recoil},{.7f,.6f,1.2f},{steel,0,1,.6f},0,.12f);
    s.rod({-apart,1.45f,4.2f+recoil},{-apart,1.6f,3.3f+recoil},.13f,{ink,0,1,.6f});
    if(d.flash>46)s.rod({-apart,1.6f,3.3f},{-apart,y,.4f},.07f,{coral,1});
}
} // namespace shared_hit
const Exhibit nexus{"nexus",{"Общий урон","Shared damage"},
    {"Ударьте по цели. Разорвите связь и сравните потери.","Hit the target. Break the link and compare the damage."},
    {"Ударить","Strike"},{"Переключить связь","Toggle link"},
    shared_hit::setup,shared_hit::act,shared_hit::status,shared_hit::draw};
} // namespace lab
