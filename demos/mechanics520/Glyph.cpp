#include "Lab.h"
#include "aiverselib/systems/Glyph.h"
#include <cmath>

namespace lab {
namespace rune_gate {
using namespace aiverse::lib::systems;

constexpr GlyphVocabulary words{1,{1,2}};
constexpr GlyphPhrase phrase{1,2};
constexpr GlyphRule toggle{1,2,BuiltinInteraction::ToggleLock};
struct Puzzle {
    Entity pupil{},gate{};
    uint64_t observation=0;
    int selected=0;
    bool refused=false;
    int glow=0;
};
struct Threshold {
    // This room has just one occupied cell. The gate handler owns every
    // block edit. No navigation or path solver is required in this scene.
    int blockers=1;
    int motion=0;
    bool inside(int x,int y)const{return x==0 && y==0;}
    void block(int x,int y,int width,int height,int delta) {
        if(inside(x,y) && width==1 && height==1)blockers+=delta;
    }
    void cellChanged(int,int){motion=27;}
};

void setup(Simulation& s) {
    s.setCommandAccess(glyphGateAccess().write<Threshold>().writeResource<Puzzle>().stage("input"));
    auto& w=s.world();
    auto& p=w.setResource<Puzzle>();
    p.pupil=w.create();p.gate=w.create();
    w.add<GlyphBook>(p.pupil,GlyphBook{1,1});
    w.add<Owner>(p.pupil,Owner{1});w.add<Owner>(p.gate,Owner{1});
    w.add<game::Unit>(p.gate);
    w.add<game::Footprint>(p.gate,game::Footprint{0,0,1,1});
    w.add<game::BridgeLaid>(p.gate);
    w.add<Threshold>(p.gate);
    s.addSystem(SystemAccess::named("lab.glyph.motion").writeResource<Puzzle>()
        .write<Threshold>().stage("presentation"),[](Simulation& sim) {
            auto* p=sim.world().resource<Puzzle>();
            auto& tile=sim.world().get<Threshold>(p->gate);
            if(tile.motion)--tile.motion;
            if(p->glow)--p->glow;
        });
}

void act(Simulation& s,int action) {
    auto& w=s.world();
    auto& p=*w.resource<Puzzle>();
    if(action==0) {
        uint8_t sign=uint8_t(p.observation%2+1);
        if(observeGlyph(w,p.pupil,words,p.observation+1,sign,words.meanings[sign-1])) {
            ++p.observation;
            p.selected=sign;p.glow=52;p.refused=false;
        }
    } else if(action==1) {
        auto cmd=glyphCommand(w,p.pupil,1,words,phrase,toggle,p.gate,kNullEntity,
            [&](Entity who,const Command& c) {
                return w.tryGetConst<Owner>(who)->player==c.player && c.type==game::kCmdLock &&
                       c.units.size()==1 && c.units.front()==p.gate;
            });
        p.selected=0;p.glow=52;p.refused=!cmd;
        if(!cmd)return;
        game::UnitType type{};
        type.mech.gate=1;
        game::applyGateLockCommand(w,w.get<Threshold>(p.gate),{&type,1},*cmd);
    }
}

std::string status(const World& w,bool ru) {
    const auto& p=*w.resourceConst<Puzzle>();
    const auto& h=w.tryGetConst<GlyphBook>(p.pupil)->entries;
    if(p.refused)return ru?"Не все знаки знакомы. Изучите оба.":"Unknown phrase. Study both signs.";
    if(p.selected==1)return ru?"Первый знак означает «двигать»":"The first sign means 'move'";
    if(p.selected==2)return ru?"Второй знак означает «ворота»":"The second sign means 'gate'";
    if(!h[0].possible)return ru?"Знаки пока неизвестны":"The signs are unknown";
    return w.tryGetConst<game::BridgeLaid>(p.gate)->laid?
        (ru?"Ворота открыты":"Gate open"):(ru?"Ворота закрыты":"Gate closed");
}

void draw(const World& w,Set& s) {
    const auto& p=*w.resourceConst<Puzzle>();
    const auto& book=*w.tryGetConst<GlyphBook>(p.pupil);
    const auto& tile=*w.tryGetConst<Threshold>(p.gate);
    const bool open=tile.blockers==0;
    const float slide=open?1-tile.motion/27.f:tile.motion/27.f;
    const Paint state{p.refused?coral:open?mint:amber,.7f};
    // A stone arch with two bronze doors that slide apart.
    constexpr float gate=2.6f, z=-1.2f;
    for(float side:{-1.f,1.f}) {
        const float x=gate+side*2.2f;
        for(int i=0;i<6;++i)s.box({x,.35f+.62f*float(i),z},{1.02f-.04f*float(i%2),.6f,1.3f},i%2?stone:0x777b86);
        s.box({x,.1f,z},{1.4f,.2f,1.7f},slate);
        s.ball({x,2.2f,z+.66f},.17f,state);
        const float mid=gate+side*(.86f+1.75f*slide);
        s.box({mid,1.95f,z-.1f},{1.7f,3.6f,.22f},{0x9a5f34,0,1,.7f});
        for(float y:{.9f,2.9f})s.box({mid,y,z+.04f},{1.6f,.2f,.1f},{gold,0,1,.8f});
        for(float y:{.9f,2.9f})for(float d:{-.6f,0.f,.6f})s.ball({mid+d,y,z+.1f},.07f,{gold,.1f,1,.8f});
        s.ring({mid-side*.55f,1.9f,z+.12f},{0,0,1},.2f,.04f,{gold,0,1,.8f});
    }
    const auto arch=[&](float a){return float3{gate+2.2f*std::cos(a),3.7f+1.25f*std::sin(a),z};};
    for(int i=0;i<9;++i) {
        const float a=(float(i)+.5f)*demo::kPi/9;
        const demo::Shapes::Place here(s,render::mat4::translate(arch(a))*render::mat4::rotateZ(a-demo::kPi/2));
        s.box({0,0,0},{.72f,.75f,1.2f},i==4?slate:i%2?stone:0x777b86);
        if(i==4)s.crystal({0,-.28f,.66f},{0,.3f,.66f},.17f,state);
    }
    // The garden behind the gate.
    s.box({gate,.05f,z-2.2f},{3.2f,.1f,2.6f},0x7fa14c);
    for(int i=0;i<3;++i) {
        const float x=gate-1.f+float(i);
        s.rod({x,.1f,z-2.4f},{x,1.2f,z-2.4f},.07f,wood);
        s.ball({x,1.6f,z-2.4f},.52f,i%2?0x86b04a:0x6f9a3e);
    }
    // Two rune stones. A studied sign lights up and shows its meaning in small.
    for(int i=0;i<2;++i) {
        const bool known=book.entries[size_t(i)].possible!=0, active=p.glow && (p.selected==i+1);
        const Paint line{p.refused&&!known?coral:known?mint:violet,known||p.refused?.8f:.15f};
        const float lift=active?.18f*std::sin(float(p.glow)*demo::kPi/52):0;
        const demo::Shapes::Place here(s,demo::Shapes::at({-4.6f+2.4f*float(i),lift,1.1f},.18f));
        s.box({0,.1f,0},{1.9f,.2f,1.f},slate);
        s.box({0,1.55f,0},{1.6f,2.7f,.42f},i?0x6d7380:stone,0,.16f);
        const auto stroke=[&](float x,float y,float x2,float y2){
            s.rod({x,1.6f+y,.24f},{x2,1.6f+y2,.24f},.05f,line);
            s.ball({x,1.6f+y,.24f},.05f,line);s.ball({x2,1.6f+y2,.24f},.05f,line);
        };
        if(i==0) {
            stroke(-.42f,-.45f,.42f,.45f);stroke(-.08f,.45f,.42f,.45f);stroke(.42f,.45f,.42f,-.05f);
            stroke(-.42f,.05f,-.42f,-.45f);stroke(-.42f,-.45f,.08f,-.45f);
        } else {
            stroke(-.42f,-.5f,-.42f,.45f);stroke(.42f,-.5f,.42f,.45f);stroke(-.58f,.45f,.58f,.45f);stroke(0,.3f,0,-.5f);
        }
        if(!known)continue;
        if(i==0)s.arrow({-.4f,3.3f,0},{.5f,3.3f,0},.06f,line);
        else for(float d:{-.22f,.22f})s.box({d,3.35f,0},{.36f,.7f,.1f},{gold,.2f,1,.8f});
    }
    s.robot({-.6f,0,2.3f},demo::kPi*.8f,amber,0);
}
} // namespace rune_gate
const Exhibit glyph{"glyph",{"Язык рун","Rune language"},
    {"Изучите два знака. Повторите фразу, чтобы открыть или закрыть ворота.",
     "Study both signs. Speak the phrase to open or close the gate."},
    {"Изучить знак","Study sign"},{"Произнести фразу","Speak phrase"},
    rune_gate::setup,rune_gate::act,rune_gate::status,rune_gate::draw};
} // namespace lab
