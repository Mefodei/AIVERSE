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

void draw(const World& w,Canvas& c) {
    const auto& d=*w.resourceConst<Duel>();
    bool linked=w.tryGetConst<m::NexusDamageLink>(d.target)->shareBps!=0;
    float t=float(c.seconds);
    constexpr float y=192;
    for(int dir:{-1,1}) {
        float a=400+dir*6.f,b=400+dir*(linked?0.f:52.f);
        c.line(400+dir*156.f,y,b,y,0x071325,30);
        c.line(400+dir*156.f,y,b,y,linked?0x17616c:0x394765,16);
        c.line(400+dir*156.f,y,b,y,linked?mint:steel,3);
        if(!linked)c.line(a+dir*20,y-12,a+dir*4,y+12,coral,6);
    }
    if(linked) {
        for(int i=0;i<5;++i) {
            float x=262+std::fmod(t*95+i*55,276.f);
            c.disc(x,y,7,0x40b8a9); c.disc(x,y,3,white);
        }
    }
    c.label(400,135,linked?"50%":c.tr("Разрыв","Cut"),linked?mint:coral,30);
    c.label(400,247,c.tr("Удар 20","Hit 20"),steel,24);
    auto reactor=[&](Entity e,float x,uint32_t accent,uint32_t mid,const char* title) {
        int hp=w.tryGetConst<m::HitPointsComponent>(e)->current;
        int loss=w.tryGetConst<Impact>(e)->amount;
        float z=y+4.f*std::sin(t*2+(x>400?1:0));
        c.box(x-87,286,174,14,0x050e1d,7);
        c.box(x-72,277,144,14,0x203754,6);
        c.line(x-47,279,x+47,279,accent,3);
        c.disc(x,z,88,0x091427); c.ring(x,z,84,mid,6);
        for(int i=0;i<10;++i) {
            float u=(i-2.f)*.62831853f;
            float dx=std::cos(u),dy=std::sin(u);
            c.line(x+dx*72,z+dy*72,x+dx*79,z+dy*79,i<hp/10?accent:0x354361,8);
        }
        c.disc(x,z,61,mid); c.ring(x,z,61,accent,3);
        c.disc(x,z,53,ink);
        // Faceted energy crystal and a white specular ridge.
        for(int side:{-1,1}) {
            float q=x+side*35;
            c.line(x,z-40,q,z-2,accent,5); c.line(q,z-2,x,z+40,accent,5);
            c.line(q,z-2,x,z+11,side<0?white:mid,4);
        }
        c.line(x,z-38,x,z+37,accent,4);
        c.line(x-19,z-14,x-6,z-29,white,3);
        if(d.flash && loss) {
            if(d.flash>30)c.ring(x,z,88+(58-d.flash)*.46f,coral,3);
            c.label(x,57.f+d.flash*.26f,"-"+std::to_string(loss),coral,32);
        } else c.label(x,60,title,accent,28);
        c.label(x,336,std::to_string(hp)+" / 100",white,30);
    };
    reactor(d.target,184,blue,0x214b80,c.tr("Цель","Target"));
    reactor(d.partner,616,violet,0x543d84,c.tr("Союзник","Ally"));
}
} // namespace shared_hit
const Exhibit nexus{"nexus",{"Общий урон","Shared damage"},
    {"Ударьте по цели. Разорвите связь и сравните потери.","Hit the target. Break the link and compare the damage."},
    {"Ударить","Strike"},{"Переключить связь","Toggle link"},
    shared_hit::setup,shared_hit::act,shared_hit::status,shared_hit::draw};
} // namespace lab
