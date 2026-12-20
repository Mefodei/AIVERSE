#pragma once
#include "engine/game/ObjectDeformation.h"
#include "engine/render/PointDeformation.h"
#include "engine/render/SpriteDeformation.h"

namespace aiverse::game {
inline std::vector<render::PointPush> deformationPushes(const DeformationShape& shape,float hp){
    std::vector<render::PointPush> out;
    const float amount=shape.byHealth?1.f-std::clamp(hp,0.f,1.f):1.f;
    for(const auto& p:shape.points){
        auto f=[](Real v){return float(v.toDouble());};
        const auto delta=render::float3{f(p.dx),f(p.dy),f(p.dz)}*(amount*f(p.strength));
        if(render::dot(delta,delta)>0)
            out.push_back({{f(p.x),f(p.y),f(p.z)},f(p.radius),delta});
    }
    return out;
}

// Interior anchors sample the actual combined field. Opposing pushes cancel.
inline bool interiorVisible(const Json& zone,const std::vector<render::PointPush>& pushes){
    auto f=[&](const char* name){return float(zone[name].toDouble(0));};
    auto delta=render::pointDisplacement({f("x"),f("y"),f("z")},pushes);
    const float threshold=std::max(0.f,float(zone["threshold"].toDouble(.01)));
    const float squared=render::dot(delta,delta);
    return squared>0&&squared>=threshold*threshold;
}

inline std::shared_ptr<const render::SpriteDeformation> bakeSpriteOverride(const DeformationShape& shape){
    if(shape.points.empty()||!shape.valid(true))return {};
    Json recipe=Json::object(),points=Json::array();
    recipe.set("columns",Json::number(int64_t(shape.columns)));
    recipe.set("rows",Json::number(int64_t(shape.rows)));
    recipe.set("byHealth",Json::fromBool(shape.byHealth));
    for(const auto& p:shape.points){
        Json value=Json::object();
        auto put=[&](const char* key,Real v){value.set(key,Json::number(v.toDouble(),8));};
        put("x",p.x);put("y",p.y);put("dx",p.dx);put("dy",p.dy);
        put("strength",p.strength);
        value.set("radius",Json::number(std::max(.15,p.radius.toDouble()),8));
        points.push(std::move(value));
    }
    recipe.set("points",std::move(points));
    return std::make_shared<const render::SpriteDeformation>(render::makeSpriteDeformation(recipe));
}

inline void deformationVisibility(const render::Model& model,const Json& config,
        const std::vector<render::PointPush>& pushes,std::vector<uint8_t>& mask,
        std::vector<uint8_t>& closed,std::vector<bool>& interior){
    mask.assign(model.nodes.size(),1);closed=mask;
    interior.assign(model.meshes.size(),false);
    for(const auto& zone:config["interiors"].items()){
        const int node=model.findNode(zone.getStr("node"));
        if(node<0)continue;
        const bool visible=interiorVisible(zone,pushes);
        for(size_t n=0;n<model.nodes.size();++n){
            for(int parent=int(n);parent>=0;parent=model.nodes[size_t(parent)].parent){
                if(parent!=node)continue;
                closed[n]=0;
                if(!visible)mask[n]=0;
                if(model.nodes[n].mesh>=0)interior[size_t(model.nodes[n].mesh)]=true;
                break;
            }
        }
    }
}

} // namespace aiverse::game
