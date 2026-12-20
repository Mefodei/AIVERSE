#pragma once
#include "engine/gfx/Gfx.h"
#include <string>

namespace aiverse::physics {
// Seven float4 values per pair: A[3], B[3] in B's frame, and the centre delta.
// One float4 result: oriented axis.xyz and signed separation.w.
// Sweep mode takes six start and six end positions (skin in the first w)
// and returns the last axis and the impact fraction (1 for no crossing).
inline std::string meshPairAxesShader(bool metal,bool es=false,bool sweep=false){
#define AIV_PAIR_AXES(...) #__VA_ARGS__
    const char* axes=
#include "third_party/box3d/src/mesh_pair_axes.inl"
    ;
#undef AIV_PAIR_AXES
#define AIV_SWEEP(...) #__VA_ARGS__
    std::string advance=
#include "MeshSweep.inl"
    ;
#undef AIV_SWEEP
    advance.replace(advance.find("AIV_AXES_BODY"),13,axes);
#define AIV_IMPACT(...) #__VA_ARGS__
    const char* response=
#include "MeshImpact.inl"
    ;
#undef AIV_IMPACT
    std::string src;
    if(metal)src=R"(#include <metal_stdlib>
using namespace metal;
#define V float3
#define V4 float4
kernel void cs_main(const device float4* pairs [[buffer(0)]],device float4* outputPairs [[buffer(1)]],
    constant uint4& counts [[buffer(8)]],uint idx [[thread_position_in_grid]]){
)";
    else src=std::string(es?"#version 310 es\nprecision highp float;\nprecision highp int;\n":"#version 450\n")+R"(
#define V vec3
#define V4 vec4
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer MeshPairs {vec4 pairs[];};
layout(std430,binding=1) writeonly buffer MeshResults {vec4 outputPairs[];};
layout(std140,binding=8) uniform Params {uvec4 counts;};
void main(){uint idx=gl_GlobalInvocationID.x;
)";
    src+=R"(
#define sub(x,y) ((x)-(y))
#define negate(x) (-(x))
#define cp cross
#define dp dot
#define absolute abs
#define unit normalize
#define lo min
#define hi max
    if(idx>=counts.x)return;
#define zero V(0.0)
#define mixPoint mix
)";
    if(sweep)return src+R"(
    if(counts.y!=0u){
#define times(x,y) ((x)*(y))
#define plus(x,y) ((x)+(y))
#define minusV sub
#define magnitude length
        uint k=5u*idx;
        V relative=pairs[k].xyz,normal=pairs[k+1u].xyz;
        V ra=pairs[k+2u].xyz,rb=pairs[k+3u].xyz;
        float invMass=pairs[k].w,invA=pairs[k+2u].w,invB=pairs[k+3u].w;
        float bounce=pairs[k+4u].x,friction=pairs[k+4u].y;
)"+response+R"(
        outputPairs[idx]=V4(impulse,j);
        return;
    }
    V p[6],q[6];
    uint start=12u*idx;
    for(uint i=0u;i<6u;++i){p[i]=pairs[start+i].xyz;q[i]=pairs[start+6u+i].xyz;}
    float skin=pairs[start].w;
)"+advance+R"(
    outputPairs[idx]=V4(normal,fraction);
}
)";
    return src+R"(
    V a[3],b[3],normal;
    float gap;
    uint start=7u*idx;
    for(uint t=0u;t<3u;++t){a[t]=pairs[start+t].xyz;b[t]=pairs[start+3u+t].xyz;}
    V centres=pairs[start+6u].xyz;
)"+axes+R"(
    outputPairs[idx]=V4(normal,gap);
}
)";
}

inline gfx::ComputeHandle createMeshPairAxes(gfx::Device& dev,bool sweep=false){
    const auto metal=meshPairAxesShader(true,false,sweep),glsl=meshPairAxesShader(false,false,sweep);
    gfx::ComputeDesc desc{metal.c_str(),glsl.c_str(),"Mesh pair axes"};
    desc.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;
    desc.storageUniformSlots=9;desc.glesPortable=true;desc.glesBufferMask=3;
    return dev.createCompute(desc);
}
inline bool dispatchMeshPairAxes(gfx::Device& dev,gfx::ComputeHandle pipeline,
        gfx::BufferHandle input,gfx::BufferHandle output,uint32_t count,bool sweep=false,bool impact=false){
    gfx::BufferInfo src{},dst{};
    if((impact&&!sweep)||!pipeline.valid()||!input.valid()||!output.valid()||input==output||!count||
       !dev.bufferInfo(input,src)||!dev.bufferInfo(output,dst)||
       uint64_t(count)*(impact?80:sweep?192:112)>src.logicalBytes||uint64_t(count)*16>dst.logicalBytes||
       !dev.beginCompute(pipeline))return false;
    dev.setComputeBuffer(0,input);dev.setComputeBuffer(1,output);
    const uint32_t params[]={count,impact?1u:0u,0,0};
    dev.setComputeUniforms(params,sizeof params);
    const bool ok=dev.dispatchChecked(count);
    dev.endCompute();return ok;
}
} // namespace aiverse::physics
