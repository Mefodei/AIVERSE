#include "apps/place/PlaceInput.h"
#include <iostream>

int main(){
    using namespace aiverse;
    using E=platform::EventType;
    using K=platform::Key;
    auto check=[](bool pass,const char* why){if(!pass)throw std::runtime_error(why);};
    place::PlaceInput owner,other;
    auto send=[&](E type,K key=K::Unknown,bool repeat=false){
        platform::Event e{};
        e.type=type;e.key=key;e.repeat=repeat;
        return owner.event(e);
    };
    send(E::KeyDown,K::W);
    check(owner.movement().y==0,"uncaptured window");
    check(send(E::MouseDown).capture,"capture");
    owner.capture(true);
    check(owner.movement().y==0,"no stale movement");
    send(E::KeyDown,K::W);
    send(E::KeyDown,K::A);
    send(E::KeyDown,K::Space);
    send(E::KeyDown,K::RightShift);
    check(owner.movement().y==1&&owner.movement().x==-1&&owner.jump()&&owner.run(),"held movement");
    check(other.movement().y==0,"separate window");
    check(send(E::KeyDown,K::E).push&&!send(E::KeyDown,K::E,true).push,"single push");
    check(send(E::KeyDown,K::F).spawn&&!send(E::KeyUp,K::F).spawn,"single spawn");
    platform::Event e{};
    e.type=E::MouseMove;e.deltaX=-17;e.deltaY=21;
    auto look=owner.event(e);
    check(look.lookX==-17&&look.lookY==21,"look deltas");
    check(send(E::KeyUp,K::A).lookX==0,"delta consumed once");
    e.type=E::MouseWheel;e.wheelY=-2;
    check(owner.event(e).wheel==-2,"zoom");
    check(send(E::FocusLost).release&&!owner.captured()&&!owner.jump()&&!owner.run()&&owner.movement().y==0,"focus cancellation");
    check(!send(E::MouseDown).capture,"ignore background input");
    send(E::FocusGained);
    owner.capture(true);
    check(owner.system().rebind("Place.Game",8,{place::placeFlow::Device::Keyboard,int(K::Q)}),"rebind");
    check(!send(E::KeyDown,K::E).push&&send(E::KeyDown,K::Q).push,"rebound push");
    check(send(E::KeyDown,K::Escape).release,"release capture");
    owner.capture(false);
    e.type=E::MouseMove;
    check(owner.event(e).lookX==0&&owner.movement().x==0,"lost capture");
    std::cout<<"Place InputFlow actions PASS\n";
}
