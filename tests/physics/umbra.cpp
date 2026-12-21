#include "engine/mechanics/UmbraSupport.h"
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace aiverse;
using namespace aiverse::lib::mechanics::umbra;

static void check(bool result, const char* message) {
    if (!result) throw std::runtime_error(message);
}

template<class S> void testProjection() {
    const S one = S::fromInt(1);
    const S two = S::fromInt(2);
    BasicProjection<S> p;
    p.source = {{},two,{}};
    p.caster = {{{{},one,{}},{one,one,{}},{{},one,one}}};
    const BasicContour<S> expected{{{{},{}},{two,{}},{{},two}}};
    const auto server = project(p);
    check(server == expected, "known footprint");
    p.source.x = one;
    check(project(p)->at(0).x == -one, "source motion");
    p.source.x = {};
    p.receiverY = one;
    check(project(p)->at(1).x == one, "raised support");
    p.receiverY = {};
    p.caster[0].y = two;
    check(!project(p), "vertex at source");
    p.caster[0].y = -one;
    check(!project(p), "behind receiver");
    p.caster[0].y = S::fromRatio(31,16);
    check(!project(p), "excess magnification");
    p.caster[0].y = one;
    check(project(p) == server, "replay");
    p.caster[0] = p.caster[1];
    check(!project(p), "collapsed contour");
    p.source.y = {};
    check(!valid(p), "source on receiver");
}

static void testSupport() {
    World world;
    const auto first = world.create(), second = world.create();
    Projection p;
    p.source = {1_fx,2_fx,{}};
    p.caster = {{{{},1_fx,{}},{4_fx,1_fx,{}},{{},1_fx,4_fx}}};
    const auto old = project(p);
    p.source = {{},2_fx,1_fx}; // quarter turn around the caster
    const auto now = project(p);
    check(old && now,"orbit contours");
    Support contact{*old,*now,{1_fx,2_fx},Real::fromRatio(1,4)};
    const auto delta = carry(contact);
    check(delta && *delta == Vec2{1_fx,-1_fx},"rider motion");
    auto narrow = contact;
    narrow.halfWidth = 3_fx;
    check(!carry(narrow),"narrow section");
    auto tilted = contact;
    tilted.after[1].x += 2_fx;
    check(carry(tilted) == Vec2{Real::fromRatio(3,2),-1_fx},"barycentric carry");
    std::swap(tilted.after[1],tilted.after[2]);
    check(!carry(tilted),"flipped primitive");
    std::optional<Contact> chosen;
    const auto offer = [&](Entity e,Real speed,bool drop) {
        consider(world,e,contact,0_fx,0_fx,0_fx,speed,drop,chosen);
    };
    offer(first,1_fx,false);
    offer(first,0_fx,true);
    check(!chosen,"rising or dropping");
    offer(second,0_fx,false);
    offer(first,0_fx,false);
    offer(second,0_fx,false);
    check(chosen && chosen->owner == first,"stable overlap");
    lib::mechanics::LocomotionEnvironment env;
    check(!applySupport(world,*chosen,env,[](Vec3){return false;}) && !env.grounded,"blocked sweep");
    Vec3 rider{1_fx,{},2_fx};
    auto move = [&](Vec3 d){rider += d;return true;};
    check(applySupport(world,*chosen,env,move) && env.grounded && env.groundOneWay,"grounded");
    check(!applySupport(world,*chosen,env,move) && rider == Vec3{2_fx,{},1_fx},"one carry");
    env = {};
    world.destroy(first);
    const auto replacement = world.create();
    check(replacement.index == first.index && !applySupport(world,*chosen,env,move),"stale owner");
}

int main() {
    testSupport();
    testProjection<Fixed>();
    testProjection<FloatReal>();
    BasicProjection<Fixed> p;
    p.source.y = Fixed::fromRaw(INT64_MIN);
    check(!project(p), "extreme value");
    BasicProjection<FloatReal> q;
    q.source.y = FloatReal::fromDouble(std::numeric_limits<double>::quiet_NaN());
    check(!project(q), "nonfinite source");
    std::cout << "UMBRA headless projection and replay passed in both modes\n";
}
