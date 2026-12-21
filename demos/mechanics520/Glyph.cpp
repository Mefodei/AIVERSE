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

void draw(const World& w,Canvas& c) {
    const auto& p=*w.resourceConst<Puzzle>();
    const auto& book=*w.tryGetConst<GlyphBook>(p.pupil);
    const auto& tile=*w.tryGetConst<Threshold>(p.gate);
    bool open=tile.blockers==0;
    float slide=open?1-tile.motion/27.f:tile.motion/27.f;
    float glow=std::sin(float(c.seconds)*2);
    // Moonlit arch, stone jambs and twin bronze doors.
    c.box(419,311,314,22,0x030f20,11);
    c.box(436,296,280,18,0x415270,4);c.box(448,283,256,16,steel,4);
    c.disc(576,159,115,0x1c2b49);c.ring(576,159,111,0x607492,12);
    c.disc(576,159,91,0x103850);c.box(485,151,182,132,0x103850);
    c.disc(576,137,32,0xc0fff0);
    for(int i=0;i<5;++i)c.line(512+i*12,217+i*13,640-i*12,217+i*13,0x2d6872,5);
    for(int side:{-1,1}) {
        float mid=576+side*(45+41*slide);
        c.box(mid-46,119,92,165,0x192740,6);
        for(int i=-1;i<=1;++i)c.box(mid+i*28-12,123,24,156,0x684338,6);
        for(float y:{147.f,243.f}) {
            c.box(mid-43,y,86,13,0xbf8656,3);
            for(int i:{-1,1})c.disc(mid+29*i,y+6,3,amber);
        }
        c.ring(mid-side*19,194,10,amber,5);
        float x=576+side*111;
        c.box(x-23,125,46,161,0x233555,4);
        for(int j=0;j<4;++j) {
            c.box(x-19,130+j*38,38,34,0x516787,4);
            c.line(x-16,133+j*38,x+15,133+j*38,steel,2);
        }
        c.box(x-27,117,54,18,steel,4);c.box(x-28,267,56,17,steel,4);
        c.disc(x,187,14,0x194677);
        c.disc(x,187,8+glow*1.6f,open?mint:amber);
    }
    c.box(533,55,86,55,ink,14);
    c.ring(576,83,17,p.refused?coral:open?mint:amber,4);
    c.disc(576,83,6,p.refused?coral:open?mint:amber);
    c.label(576,358,open?c.tr("Открыто","Open"):c.tr("Закрыто","Closed"),open?mint:amber,27);
    c.label(205,72,c.tr("Фраза","Phrase"),white,28);
    for(int i=0;i<2;++i) {
        float x=119+i*170.f;
        bool known=book.entries[i].possible!=0;
        uint32_t color=p.refused&&!known?coral:known?mint:violet;
        bool active=p.glow && p.selected==i+1;
        float y=190.f-(active?7.f:0.f);
        c.box(x-63,122,126,161,0x08142b,19);
        c.box(x-63,y-77,126,155,active?color:0x465678,16);
        c.box(x-59,y-73,118,147,0x23334e,13);
        c.box(x-52,y-66,104,133,ink,10);
        if(i==0) {
            c.line(x-28,y+28,x+30,y-29,color,8);
            c.line(x-4,y-29,x+31,y-29,color,8);
            c.line(x+28,y-29,x+28,y+6,color,8);
            c.line(x-30,y-5,x-30,y+31,color,6);
            c.line(x-30,y+28,x+4,y+28,color,6);
        } else {
            c.line(x-30,y+35,x-30,y-30,color,8);
            c.line(x+30,y+35,x+30,y-30,color,8);
            c.line(x-41,y-28,x+41,y-28,color,8);
            c.line(x,y-22,x,y+34,color,6);
        }
        c.label(x,317,known?(i==0?c.tr("Двигать","Move"):c.tr("Ворота","Gate")):"?",color,25);
    }
}
} // namespace rune_gate
const Exhibit glyph{"glyph",{"Язык рун","Rune language"},
    {"Изучите два знака. Повторите фразу, чтобы открыть или закрыть ворота.",
     "Study both signs. Speak the phrase to open or close the gate."},
    {"Изучить знак","Study sign"},{"Произнести фразу","Speak phrase"},
    rune_gate::setup,rune_gate::act,rune_gate::status,rune_gate::draw};
} // namespace lab
