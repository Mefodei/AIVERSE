#pragma once
#include "ObjectDeformation.h"
#include "Components.h"
#include "engine/sim/CommonComponents.h"
#include "engine/core/FixedMath.h"
#include "engine/spatial/Surface.h"
#include <optional>

namespace aiverse::game {
// Type defaults are immutable rule data. Instance changes live only in ObjectDeformation.
// GPU-TWIN: exempt — contact-level lookup for an existing candidate, in simulation Real.
struct DeformationContacts {
    struct Body {
        bool enabled=false,sprite=false;
        Real scale=Real::fromInt(1);
        DeformationShape defaults;
    };
    std::vector<Body> types;
    Real maxReach{};
    explicit DeformationContacts(const Rules& rules){
        for(const auto& t:rules.types){
            auto& body=types.emplace_back();
            const auto& sp=t.view["sprite"];
            body.sprite=sp.isObject();
            const Json& recipe=body.sprite?sp["deformation"]:t.view["deformation"];
            body.enabled=(body.sprite||recipe.isObject())&&recipe.getBool("collision",true)&&
                (!body.sprite||sp.getStr("mode")!="ground");
            if(body.enabled){
                try{if(recipe.isObject())body.defaults=readDeformation(recipe,body.sprite);}
                catch(const std::invalid_argument&){body.enabled=false;}
                if(!body.sprite)body.scale=fxAbs(t.view.getFx("scale",Real::fromInt(1)));
            }
            maxReach=fxMax(maxReach,fxMax(t.radius,Real::fromRatio(6,10))*(body.enabled?2:1));
        }
    }
};

struct DeformedContact {
    const DeformationShape* shape=nullptr;
    bool sprite=false;
    Vec3 forward{},up{},side{};
    Real scale{},health{};
    explicit operator bool()const{return shape!=nullptr;}

    // Sample the surface of the gameplay disk/sphere in the contact direction.
    // The projected radius never exceeds twice the original broad-phase radius.
    Real radius(Vec3 direction,Real base)const{
        if(!shape||base<=Real{}||direction.lengthSq()==Real{})return base;
        const Real one=Real::fromInt(1);
        direction=fxNormalize(direction);
        Vec3 normal{forward.dot(direction),up.dot(direction),side.dot(direction)};
        Vec3 sample;
        if(sprite){
            normal={normal.x,normal.z,Real{}};
            sample={(one+normal.x)/2,(one+normal.y)/2,Real{}};
        }else sample=normal*(base/scale);
        Real change{};
        for(const auto& p:shape->points){
            Vec3 d=sample-Vec3{p.x,p.y,sprite?Real{}:p.z};
            if(fxAbs(d.x)>=p.radius||fxAbs(d.y)>=p.radius||fxAbs(d.z)>=p.radius)continue;
            d=d/p.radius;
            const Real w=fxMax(Real{},one-d.lengthSq());
            Vec3 push{p.dx,p.dy,sprite?Real{}:p.dz};
            Real amplitude=p.strength;
            if(sprite)amplitude=amplitude*Real::fromRatio(44,100)*p.radius/fxMax(one,push.length());
            change+=push.dot(normal)*amplitude*w*w;
        }
        change=change*health*(sprite?base*2:scale);
        return fxClamp(base+change,Real{},base*2);
    }
};

inline DeformedContact deformationContact(const World& world,const Rules& rules,
                                         Entity entity,const Surface* surface=nullptr){
    const auto* data=world.resourceConst<DeformationContacts>();
    if(!data)return {};
    const auto* u=world.tryGetConst<Unit>(entity);
    if(!u||u->type>=data->types.size())return {};
    const auto& b=data->types[u->type];
    if(!b.enabled||b.scale<=Real{})return {};
    const auto* component=world.tryGetConst<ObjectDeformation>(entity);
    const auto& shape=component&&component->shape?*component->shape:b.defaults;
    if(shape.points.empty())return {};
    const Real one=Real::fromInt(1),maxHp=rules.types[u->type].maxHp;
    Real strength=shape.byHealth&&maxHp>Real{}?one-fxClamp(u->hp/maxHp,Real{},one):one;
    if(strength==Real{})return {};
    Vec3 up{Real{},one,Real{}},east{one,Real{},Real{}},south{Real{},Real{},one};
    if(surface){
        const auto* tr=world.tryGetConst<Transform>(entity);
        if(!tr)return {};
        up=surface->up(tr->pos);
        surface->frame(tr->pos,east,south);
    }
    Vec3 forward=east;
    if(!b.sprite){
        const auto tangent=u->facing-up*u->facing.dot(up);
        if(tangent.lengthSq()>Real{})forward=fxNormalize(tangent);
    }
    const Vec3 side=b.sprite?south:Vec3{forward.y*up.z-forward.z*up.y,
        forward.z*up.x-forward.x*up.z,forward.x*up.y-forward.y*up.x};
    return {&shape,b.sprite,forward,up,side,b.scale,strength};
}

inline Real contactSpan(const World& world,Real fallback,Real own=Real{}){
    const auto* data=world.resourceConst<DeformationContacts>();
    return data&&data->maxReach>Real{}?fxMax(fallback,own*2+data->maxReach):fallback;
}

// Refine only the interval crossing the conservative bound. Include the
// closest approach explicitly so grazing contacts survive short intervals.
inline std::optional<Real> sweptDeformation(const DeformedContact& body,Vec3 offset,Vec3 dir,
                                          Real length,Real base,Real padding,Real entry){
    const Real closest=fxClamp(-offset.dot(dir),entry,length);
    const Real end=fxMin(length,closest+base*2+padding);
    auto inside=[&](Real t){
        const auto d=offset+dir*t;
        return d.length()<=body.radius(d,base)+padding;
    };
    if(inside(entry))return entry;
    Real before=entry;
    for(auto bound:{closest,end}){
        const auto start=before;
        for(int i=1;i<=16;++i){
            Real after=start+(bound-start)*i/16;
            if(inside(after)){
                for(int k=0;k<12;++k){
                    Real mid=before+(after-before)/2;
                    if(inside(mid))after=mid;else before=mid;
                }
                return after;
            }
            before=after;
        }
    }
    return {};
}
} // namespace aiverse::game
