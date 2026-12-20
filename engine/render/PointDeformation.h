#pragma once
#include "Model.h"
#include "engine/gfx/Gfx.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace aiverse::render {
struct alignas(16) PointPush {
    float3 center;
    float radius;
    float3 delta;
    float pad=0;
};
static_assert(sizeof(PointPush)==32);

// Compact support in the original mesh coordinates. Use the same gradient
// for surface tangents and bitangents so highlights follow the dent.
inline float3 pointDisplacement(float3 position,const std::vector<PointPush>& pushes,
                                float3* tangent=nullptr,float3* bitangent=nullptr){
    float3 displacement{};
    const float3 t=tangent?*tangent:float3{},b=bitangent?*bitangent:float3{};
    for(const auto& push:pushes){
        const auto d=position-push.center;
        const float inv=1.f/(push.radius*push.radius);
        const float w=std::max(0.f,1.f-dot(d,d)*inv);
        displacement=displacement+push.delta*(w*w);
        const auto gradient=d*(-4.f*w*inv);
        if(tangent)*tangent=*tangent+push.delta*dot(gradient,t);
        if(bitangent)*bitangent=*bitangent+push.delta*dot(gradient,b);
    }
    return displacement;
}
inline void deformVertex(ModelVertex& v,const std::vector<PointPush>& pushes){
    float3 t{v.tangent.x,v.tangent.y,v.tangent.z};
    auto b=cross(v.nrm,t);
    v.pos=v.pos+pointDisplacement(v.pos,pushes,&t,&b);
    const auto normal=cross(t,b);
    if(dot(normal,normal)>1e-12f&&dot(t,t)>1e-12f){
        v.nrm=normalize(normal);
        t=normalize(t);
        v.tangent={t.x,t.y,t.z,v.tangent.w};
    }
}

// Storage buffers contain position, tangent, bitangent triples and pairs of
// center/radius, delta/padding. One shared kernel for Metal and GLSL backends.
inline std::string pointDeformationShader(bool metal,bool es=false){
    const char* body=R"SHADER(
    if(i>=counts.x)return;
    uint start=3u*i;
    vec3 position=src[start].xyz,t=src[start+1u].xyz,b=src[start+2u].xyz;
    vec3 p=position,dt=t,db=b;
    for(uint j=0u;j<counts.y;j++){
        vec4 control=points[j*2u];
        vec3 delta=points[j*2u+1u].xyz;
        vec3 d=position-control.xyz;
        float inv=1.0/(control.w*control.w);
        float w=max(0.0,1.0-dot(d,d)*inv);
        p+=delta*(w*w);
        vec3 gradient=d*(-4.0*w*inv);
        dt+=delta*dot(gradient,t);
        db+=delta*dot(gradient,b);
    }
    dst[start]=vec4(p,1.0);
    dst[start+1u]=vec4(dt,0.0);
    dst[start+2u]=vec4(db,0.0);
}
)SHADER";
    if(metal)return std::string(R"MSL(#include <metal_stdlib>
using namespace metal;
#define vec3 float3
#define vec4 float4
kernel void cs_main(const device float4* src [[buffer(0)]],
    const device float4* points [[buffer(1)]],device float4* dst [[buffer(2)]],
    constant uint4& counts [[buffer(8)]],uint i [[thread_position_in_grid]]){
)MSL")+body;
    return std::string(es?"#version 310 es\nprecision highp float;\nprecision highp int;\n":"#version 450\n")+R"GLSL(
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer Source {vec4 src[];};
layout(std430,binding=1) readonly buffer Pushes {vec4 points[];};
layout(std430,binding=2) writeonly buffer OutputVertices {vec4 dst[];};
layout(std140,binding=8) uniform Params {uvec4 counts;};
void main(){uint i=gl_GlobalInvocationID.x;
)GLSL"+body;
}
inline gfx::ComputeHandle createPointDeformation(gfx::Device& dev){
    const auto metal=pointDeformationShader(true),glsl=pointDeformationShader(false);
    gfx::ComputeDesc desc{metal.c_str(),glsl.c_str(),"Object deformation"};
    desc.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;
    desc.storageUniformSlots=9;desc.glesPortable=true;desc.glesBufferMask=7;
    return dev.createCompute(desc);
}
inline bool dispatchPointDeformation(gfx::Device& dev,gfx::ComputeHandle pipeline,
        gfx::BufferHandle source,gfx::BufferHandle points,gfx::BufferHandle output,
        uint32_t count,uint32_t controls){
    if(!pipeline.valid()||!source.valid()||!points.valid()||!output.valid()||
       source==output||points==output||!count||!controls)return false;
    gfx::BufferInfo src{},push{},dst{};
    if(!dev.bufferInfo(source,src)||!dev.bufferInfo(points,push)||!dev.bufferInfo(output,dst)||
        uint64_t(count)*48>src.logicalBytes||uint64_t(count)*48>dst.logicalBytes||
        uint64_t(controls)*32>push.logicalBytes||!dev.beginCompute(pipeline))return false;
    dev.setComputeBuffer(0,source);dev.setComputeBuffer(1,points);dev.setComputeBuffer(2,output);
    uint32_t params[4]={count,controls,0,0};
    dev.setComputeUniforms(params,sizeof params);
    bool ok=dev.dispatchChecked(count);
    dev.endCompute();return ok;
}
} // namespace aiverse::render
