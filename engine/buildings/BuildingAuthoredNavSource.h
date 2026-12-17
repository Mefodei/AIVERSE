#pragma once
// Native nav::Source over verified imported building boxes. Only explicitly
// authored static support surfaces create spans. The lift and other moving
// geometry are blockers, never ordinary vertical nav portals.
// Lifetime: one exclusive world/graph ACK barrier, no live source retained
// by nav::Mesh. No second SpatialWorld, ECS registry or path solver.
#include "engine/nav/NavMesh.h"
#include "engine/mechanics/world/SpatialWorld.h"
#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace aiverse::building {
class BuildingAuthoredNavSource final {
public:
    static bool validConfig(const nav::Config& cfg,Real height){
        const auto limit=Real::fromInt(100000);
        return cfg.width>0&&cfg.depth>0&&int64_t(cfg.width)*cfg.depth<=262144&&
            cfg.tile>0&&cfg.tile<=1024&&cfg.flat&&cfg.maxRectRatio==Real{}&&
            cfg.maxSpans>0&&cfg.maxSpans<=1048576&&
            cfg.cell>=Real::fromRatio(1,20)&&cfg.cell<=Real::fromInt(4)&&
            cfg.originX>=-limit&&cfg.originX<=limit&&cfg.originZ>=-limit&&cfg.originZ<=limit&&
            height>=Real::fromRatio(1,10)&&height<=Real::fromInt(10);
    }
    bool initialize(const world::SpatialWorld& spatial,nav::Config cfg,Real height,
                    std::map<uint32_t,world::Bounds> verified,
                    std::set<uint32_t> supports){
        if(!validConfig(cfg,height)||verified.empty()||verified.size()>65535||supports.empty())
            return false;
        Real lo=verified.begin()->second.min.y,hi=verified.begin()->second.max.y;
        for(const auto& [id,b]:verified){
            if(!spatial.isBoxCollider(id)||!same(spatial.colliders().at(id).bounds,b)||
               b.min.x>=b.max.x||b.min.y>=b.max.y||b.min.z>=b.max.z)return false;
            lo=fxMin(lo,b.min.y);hi=fxMax(hi,b.max.y);
        }
        for(auto id:supports)if(!verified.contains(id))return false;
        spatial_=&spatial;version_=spatial.mutationVersion();
        cfg_=cfg;height_=height;minY_=lo;maxY_=hi;
        boxes_=std::move(verified);supports_=std::move(supports);
        columns_.clear();
        return true;
    }
    bool current()const noexcept{return spatial_&&spatial_->mutationVersion()==version_;}
    void spans(int32_t x,int32_t z,std::vector<nav::Span>& out)const{
        if(!inside(x,z)||!current())return;
        const auto& c=column(x,z);
        out.insert(out.end(),c.begin(),c.end());
    }
    bool link(int32_t x0,int32_t z0,uint32_t i,int32_t x1,int32_t z1,uint32_t j)const{
        if(!current()||!inside(x0,z0)||!inside(x1,z1)||
           std::abs(x0-x1)+std::abs(z0-z1)!=1)return false;
        const auto& a=column(x0,z0);
        const auto& b=column(x1,z1);
        // Entire neighbouring cell footprints are supported and clear.
        // Equal-height only: stair and lift rides require explicit actions.
        return i<a.size()&&j<b.size()&&a[i].y==b[j].y;
    }
private:
    static bool same(const world::Bounds& a,const world::Bounds& b){
        return a.min.x==b.min.x&&a.min.y==b.min.y&&a.min.z==b.min.z&&
               a.max.x==b.max.x&&a.max.y==b.max.y&&a.max.z==b.max.z;
    }
    bool inside(int32_t x,int32_t z)const noexcept{
        return x>=0&&z>=0&&x<cfg_.width&&z<cfg_.depth;
    }
    const std::vector<nav::Span>& column(int32_t x,int32_t z)const{
        const size_t key=size_t(z)*size_t(cfg_.width)+size_t(x);
        const auto existing=columns_.find(key);
        if(existing!=columns_.end())return existing->second;
        auto& out=columns_[key];
        const Real x0=cfg_.originX+cfg_.cell*int64_t(x),x1=x0+cfg_.cell;
        const Real z0=cfg_.originZ+cfg_.cell*int64_t(z),z1=z0+cfg_.cell;
        const auto candidates=spatial_->query({{x0,minY_,z0},{x1,maxY_,z1}});
        for(auto id:candidates){
            if(!supports_.contains(id))continue;
            const auto& floor=boxes_.at(id);
            if(floor.min.x>x0||floor.max.x<x1||floor.min.z>z0||floor.max.z<z1)
                continue; // never invent support over a gap
            const Real y=floor.max.y;
            bool blocked=false;
            for(auto other:candidates){
                const auto it=boxes_.find(other);
                if(it==boxes_.end())continue; // unrelated geometry/actors are not baked into this region
                const auto& b=it->second;
                if(b.min.x<x1&&b.max.x>x0&&b.min.z<z1&&b.max.z>z0&&
                   b.min.y<y+height_&&b.max.y>y){blocked=true;break;}
            }
            if(!blocked)out.push_back({y,1});
        }
        std::sort(out.begin(),out.end(),[](const auto& a,const auto& b){return a.y<b.y;});
        out.erase(std::unique(out.begin(),out.end(),[](const auto& a,const auto& b){return a.y==b.y;}),out.end());
        return out;
    }
    const world::SpatialWorld* spatial_=nullptr;
    uint64_t version_=0;
    nav::Config cfg_{};
    Real height_{},minY_{},maxY_{};
    std::map<uint32_t,world::Bounds> boxes_;
    std::set<uint32_t> supports_;
    mutable std::map<size_t,std::vector<nav::Span>> columns_;
};
} // namespace aiverse::building
