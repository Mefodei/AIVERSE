#include "engine/physics/NexusImpulse.h"
#include <iostream>
#include <limits>
#include <stdexcept>
using namespace aiverse;
namespace p=aiverse::physics;
using Result=p::NexusImpulseResult;

static void check(bool result,const char* why) {
    if(!result)throw std::runtime_error(why);
}
static bool near(float a,float b){return std::abs(a-b)<1e-5f;}

int main() {
    World world;
    const auto shield=world.create(),guard=world.create();
    world.setResource<p::NexusImpulseCursor>();
    world.add<p::NexusImpulseLink>(shield,p::NexusImpulseLink{guard,2500});
    world.add<p::NexusImpulseLink>(guard,p::NexusImpulseLink{shield,10000});
    p::SceneConfig cfg;
    cfg.gravity={0,0,0};
    p::Scene scene(cfg);
    p::BodyDesc box;
    box.density=1;
    box.linearDamping=0;
    auto a=scene.create(box);
    box.position={0,0,3};
    box.density=2;
    auto b=scene.create(box);
    box.position={2,0,3};
    box.motion=p::Motion::Static;
    auto wall=scene.create(box);
    check(a && b && wall,"create bodies");
    auto mapped=b;
    auto send=[&](uint64_t id,b3Vec3 impulse) {
        return p::applyNexusImpulse(world,scene,shield,impulse,id,[&](Entity e){
            return e==shield?a:mapped;
        });
    };
    check(send(1,{std::numeric_limits<float>::infinity(),0,0})==Result::Rejected,"non-finite");
    check(send(1,{10000001,0,0})==Result::Rejected,"limit");
    check(send(1,{16,0,0})==Result::Shared && send(1,{16,0,0})==Result::Duplicate,"once");
    check(near(scene.linearVelocity(a).x,12) && near(scene.linearVelocity(b).x,2),"momentum");
    std::string bytes;
    Archive write(&bytes);
    write(*world.resource<p::NexusImpulseCursor>(),world.get<p::NexusImpulseLink>(shield));
    bool contact=false;
    for(int tick=0;tick<45 && !contact;++tick) {
        scene.step();
        for(const auto& hit:scene.contactBegins())
            contact|=(hit.a==b && hit.b==wall) || (hit.a==wall && hit.b==b);
    }
    check(contact,"peer did not reach wall");
    world.resource<p::NexusImpulseCursor>()->lastEventId=0;
    Archive read(bytes);
    read(*world.resource<p::NexusImpulseCursor>(),world.get<p::NexusImpulseLink>(shield));
    check(write.ok() && read.ok() && send(1,{2,0,0})==Result::Duplicate,"restore cursor");
    mapped=wall;
    check(send(2,{0,-2,0})==Result::Local && near(scene.linearVelocity(a).y,-2),"static");
    mapped=a;
    check(send(3,{0,0,3})==Result::Local && near(scene.linearVelocity(a).z,3),"alias");
    mapped=b;
    check(scene.destroy(b) && send(4,{0,1,0})==Result::Local,"stale body");
    world.destroy(guard);
    box.motion=p::Motion::Dynamic;
    mapped=scene.create(box);
    check(world.create().index==guard.index && send(5,{0,1,0})==Result::Local &&
          near(scene.linearVelocity(mapped).y,0),"recycled entity");
    check(scene.destroy(a) && send(6,{1,0,0})==Result::Rejected &&
          world.resource<p::NexusImpulseCursor>()->lastEventId==5,"dead primary");
    std::cout<<"PASS NEXUS Box3D split, reciprocal link, wall contact, cursor and stale handles\n";
}
