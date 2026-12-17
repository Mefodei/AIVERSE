// Presentation hierarchy. Resolve once from the current frame, never interpolate children independently.
#pragma once
#include "../../render/Math3D.h"
#include "../../render/MotionFrame.h"
#include "../SceneHistory.h"
#include <cstdint>
#include <set>
namespace aiverse::game {
struct EntityParent { uint64_t parent=0; render::float3 offset{}; float yaw=0; };
struct EntityHierarchy {
 view::SceneRows<EntityParent, true> parents;
 bool set(uint64_t child,const EntityParent& link) {
  uint64_t current=link.parent;
  for(size_t depth=0;depth<=parents.size();++depth) {
   if(current==child)return false;
   auto it=parents.find(current);if(it==parents.end()){parents[child]=EntityParent(link);return true;}
   current=it->second.parent;
  }
  return false;
 }
 // Native hosts may still pass ordered key/frame pairs. Resolution and
 // the returned snapshot both use local frame components.
 using NativeFrames = view::SceneRows<render::mat4, true>;
 NativeFrames resolve(const NativeFrames& bases, const NativeFrames& effects) const {
  NativeFrames out;
  resolveInto([&](uint64_t id){return bases.get(id);},
              [&](uint64_t id){return effects.get(id);},
              [&](uint64_t id){return out.get(id);},
              [&](uint64_t id,const auto& frame){out[id]=frame;});
  return out;
 }

 struct Input { render::mat4 base,effect; };
 using Inputs = render::detail::MotionFrame<uint64_t,Input>;
 using Frames = render::detail::MotionFrame<uint64_t,render::mat4>;

 Frames resolveFrame(const Inputs& inputs) const {
  Frames out;
  resolveInto([&](uint64_t id){auto* row=inputs.find(id);return row?&row->base:nullptr;},
              [&](uint64_t id){return &inputs.find(id)->effect;},
              [&](uint64_t id){return out.find(id);},
              [&](uint64_t id,render::mat4 frame){out.insert(id,std::move(frame));});
  return out;
 }

private:
 // Base frames include the parent's rendered tilt/lift. Apply each local effect once.
 // SIMD: exempt — bounded parent traversal with dependent sparse reads.
 // GPU-TWIN: exempt — existing host attachment ordering and cycle rejection.
 template<class Base,class Effect,class Find,class Write>
 void resolveInto(Base base, Effect effect, Find find, Write write) const {
  std::set<uint64_t> visiting,failed;
  auto visit=[&](auto&& self,uint64_t id,size_t depth)->bool {
   if(find(id))return true;
   if(depth>256||failed.count(id))return false;
   const auto* local=base(id);
   if(!local||!visiting.insert(id).second)return false;
   auto parent=parents.find(id);bool ok=true;
   if(parent==parents.end())write(id,*local);
   else if(self(self,parent->second.parent,depth+1)) {
    const auto& p=parent->second;
    auto frame=*find(p.parent)*render::mat4::translate(p.offset)*render::mat4::rotateY(p.yaw);
    if(const auto* fx=effect(id))frame=frame*(*fx);
    write(id,frame);
   } else {failed.insert(id);ok=false;}
   visiting.erase(id);return ok;
  };
  for(const auto& [id,p]:parents){(void)p;visit(visit,id,0);}
 }
};
}
