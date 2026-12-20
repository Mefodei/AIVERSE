// Immutable snapshots: simulation owns the controls, never the derived GPU streams.
#pragma once
#include "engine/core/Archive.h"
#include "engine/core/ECS.h"
#include "engine/data/Json.h"
#include <memory>
#include <cmath>
#include <stdexcept>

namespace aiverse::game {
struct DeformationPoint {
    Real x{},y{},z{},radius=Real::fromRatio(45,100);
    Real dx{},dy=Real::fromInt(1),dz{},strength=Real::fromInt(1);
    friend void io(Archive& a,DeformationPoint& p){
        a(p.x,p.y,p.z,p.radius,p.dx,p.dy,p.dz,p.strength);
    }
};
struct DeformationShape {
    int32_t columns=12,rows=8;
    bool byHealth=false;
    std::vector<DeformationPoint> points;
    bool valid(bool sprite=false)const{
        if(columns<2||columns>48||rows<2||rows>48)return false;
        const auto one=Real::fromInt(1);
        for(const auto& p:points){
            for(auto v:{p.x,p.y,p.z,p.radius,p.dx,p.dy,p.dz,p.strength})
                if(!std::isfinite(v.toDouble())||std::abs(v.toDouble())>32767)return false;
            if(p.radius<=Real{}||p.strength<Real{})return false;
            if(sprite&&(p.x<Real{}||p.y<Real{}||p.x>one||p.y>one||
               p.radius<Real::fromRatio(15,100)||p.radius>one||
               p.dx < -one||p.dx>one||p.dy < -one||p.dy>one||p.strength>one))return false;
        }
        return true;
    }
};
struct ObjectDeformation {
    std::shared_ptr<const DeformationShape> shape;
    friend void io(Archive& a,ObjectDeformation& value){
        DeformationShape shape;
        if(a.writing()&&value.shape)shape=*value.shape;
        a(shape.columns,shape.rows,shape.byHealth,shape.points);
        if(!a.ok()||!shape.valid()){a.fail();return;}
        if(!a.writing())value.shape=std::make_shared<const DeformationShape>(std::move(shape));
    }
};
inline bool setObjectDeformation(World& world,Entity e,DeformationShape next,bool sprite=false){
    if(!world.alive(e)||!next.valid(sprite))return false;
    auto shape=std::make_shared<const DeformationShape>(std::move(next));
    auto* entry=world.tryGet<ObjectDeformation>(e);
    if(!entry)entry=&world.add<ObjectDeformation>(e);
    entry->shape=std::move(shape);
    return true;
}
inline void clearObjectDeformation(World& world,Entity e){
    if(world.alive(e)&&world.has<ObjectDeformation>(e))world.remove<ObjectDeformation>(e);
}
inline DeformationShape readDeformation(const Json& j,bool sprite){
    if(!j.isObject())throw std::invalid_argument("Deformation must be an object");
    if(j.has("interiors")){
        if(!j["interiors"].isArray())throw std::invalid_argument("Expected interiors array");
        for(const auto& zone:j["interiors"].items()){
            if(zone.getStr("node").empty())throw std::invalid_argument("Interior mesh node name required");
            for(auto key:{"x","y","z","threshold"})
                if(zone.has(key)&&(!zone[key].isNumber()||!std::isfinite(zone[key].toDouble(NAN))))
                    throw std::invalid_argument("Expected numeric interior coordinates and threshold");
            if(zone["threshold"].toDouble(0)<0)throw std::invalid_argument("Negative interior threshold");
        }
    }
    DeformationShape s;
    auto axis=[&](const char* key,int fallback){
        if(!j.has(key))return fallback;
        double n=j[key].toDouble(NAN);
        if(!j[key].isNumber()||!(n>=2&&n<=48)||n!=std::floor(n))
            throw std::invalid_argument("Invalid deformation grid");
        return int(n);
    };
    s.columns=axis("columns",12);s.rows=axis("rows",8);
    if(j.has("byHealth")&&j["byHealth"].type()!=Json::Type::Bool)
        throw std::invalid_argument("Expected boolean byHealth");
    s.byHealth=j.getBool("byHealth");
    auto append=[&](const Json& item){
        if(!item.isObject())throw std::invalid_argument("Expected deformation point");
        DeformationPoint p;
        auto get=[&](const char* name,Real fallback=Real{}){
            if(item.has(name)&&!item[name].isNumber())throw std::invalid_argument("Expected numeric deformation field");
            return item.getFx(name,fallback);
        };
        p.x=get("x",sprite?Real::fromRatio(1,2):Real{});p.y=get("y");p.z=get("z");
        p.dx=get("dx");p.dy=get("dy",p.dy);p.dz=get("dz");
        p.radius=get("radius",p.radius);p.strength=get("strength",p.strength);
        s.points.push_back(p);
    };
    if(j.has("points")){
        if(!j["points"].isArray())throw std::invalid_argument("Expected deformation points array");
        for(const auto& p:j["points"].items())append(p);
    }else if(sprite||j.has("radius")||j.has("x"))append(j);
    if(!s.valid(sprite))throw std::invalid_argument("Invalid deformation controls");
    return s;
}
} // namespace aiverse::game
