#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridAoGpuBuild.h"
namespace aiverse::render::hybrid {
struct alignas(16) HybridAoGpuAlphaGatherParams {
 HybridAoGpuGatherParams geometry{};
 uint32_t alphaRange[4]{},alphaFlags[4]{};
 float uvRow0[4]{},uvRow1[4]{},alphaControl[4]{};
};
static_assert(sizeof(HybridAoGpuAlphaGatherParams)==176);
inline std::string hybridAoGpuAlphaGatherGlsl(){
 return std::string(R"S(#version 450
#define AO_ALPHA_GATHER 1
#define BITS(x) uintBitsToFloat(x)
layout(local_size_x=64) in;
struct Triangle{vec4 a,b,c;};
struct AlphaTriangle{vec4 uv01,uv2Alpha01,alpha2CutoffError;uvec4 page;};
layout(std430,binding=0) readonly buffer V{uint vertices[];};
layout(std430,binding=1) readonly buffer I{uint indices[];};
layout(std430,binding=2) writeonly buffer T{Triangle triangles[];};
layout(std430,binding=3) writeonly buffer A{AlphaTriangle alphaTriangles[];};
layout(std140,binding=8) uniform Params{uvec4 ranges,counts;vec4 row0,row1,row2,origin;
 uvec4 alphaRange,alphaFlags;vec4 uvRow0,uvRow1,alphaControl;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridAoGpuGatherBody+"}";
}
inline std::string hybridAoGpuAlphaGatherMsl(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#define AO_ALPHA_GATHER 1
#include <metal_stdlib>
using namespace metal;
#define BITS(x) as_type<float>(x)
#define vec2 float2
#define vec3 float3
#define vec4 float4
#define uvec4 uint4
struct Triangle{float4 a,b,c;};
struct AlphaTriangle{float4 uv01,uv2Alpha01,alpha2CutoffError;uint4 page;};
struct Params{uint4 ranges,counts;float4 row0,row1,row2,origin;
 uint4 alphaRange,alphaFlags;float4 uvRow0,uvRow1,alphaControl;};
kernel void cs_main(const device uint* vertices [[buffer(0)]],const device uint* indices [[buffer(1)]],
 device Triangle* triangles [[buffer(2)]],device AlphaTriangle* alphaTriangles [[buffer(3)]],
 constant Params& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint4 ranges=u.ranges,counts=u.counts,alphaRange=u.alphaRange,alphaFlags=u.alphaFlags;
 float4 row0=u.row0,row1=u.row1,row2=u.row2,origin=u.origin,uvRow0=u.uvRow0,uvRow1=u.uvRow1,alphaControl=u.alphaControl;
)S"))+hybridAoGpuGatherBody+"}";
}
inline gfx::ComputeHandle createHybridAoGpuAlphaGather(gfx::Device& d){
 const auto g=hybridAoGpuAlphaGatherGlsl(),m=hybridAoGpuAlphaGatherMsl();
 gfx::ComputeDesc desc{};desc.glsl=g.c_str();desc.msl=m.c_str();desc.label="Hybrid AO cutout gather";
 desc.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;desc.storageUniformSlots=9;
 desc.localSizeX=64;desc.localSizeY=1;return createHybridAoPortableCompute(d,desc,15u);
}
inline bool encodeHybridAoGpuAlphaGather(gfx::Device& d,gfx::ComputeHandle p,
 const HybridAoGpuIndexedSource& src,const float (&origin)[3],
 HybridLightingBuffer triangles,uint32_t offset,uint32_t total,
 HybridLightingBuffer metadata,uint32_t metaBase,uint32_t metaCapacity,uint32_t atlasTexels){
 if(!p.valid()||!src.alpha.enabled||!src.valid(d,d.gpuSubmissionFence())||
    !src.alpha.valid(atlasTexels,src.vertexStrideWords)||!total||total>4000000||
    !metaCapacity||metaCapacity>4000000||offset>total||metaBase>metaCapacity||
    src.indexCount/3>total-offset||src.indexCount/3>metaCapacity-metaBase)return false;
 const HybridLightingBuffer b[]={src.vertices,src.indices,triangles,metadata};
 const uint64_t minimum[]={src.vertices.bytes,src.indices.bytes,uint64_t(total)*48,uint64_t(metaCapacity)*64};
 for(unsigned i=0;i<4;++i){
  gfx::BufferInfo info{};
  if(!b[i].handle.valid()||b[i].bytes<minimum[i]||!d.bufferInfo(b[i].handle,info)||info.logicalBytes<minimum[i])return false;
  for(unsigned j=0;j<i;++j)if(b[i].handle.id==b[j].handle.id)return false;
 }
 HybridAoGpuAlphaGatherParams u{};
 u.geometry={{src.vertexOffsetWords,src.vertexStrideWords,src.vertexCount,src.firstIndex},
  {src.indexCount/3,offset,total,src.firstValidVertex},{},{origin[0],origin[1],origin[2],0}};
 for(unsigned row=0;row<3;++row)for(unsigned col=0;col<4;++col)u.geometry.rows[row][col]=src.world[col*4+row];
 const auto& a=src.alpha;
 u.alphaRange[0]=a.offset;u.alphaRange[1]=a.width;u.alphaRange[2]=a.height;u.alphaRange[3]=a.uvWord;
 u.alphaFlags[0]=a.flags;u.alphaFlags[1]=a.vertexAlphaWord;u.alphaFlags[2]=metaBase;
 std::copy_n(a.uvTransform.begin(),3,u.uvRow0);std::copy_n(a.uvTransform.begin()+3,3,u.uvRow1);
 u.alphaControl[0]=a.factor;u.alphaControl[1]=a.cutoff;u.alphaControl[2]=a.uvError;u.alphaControl[3]=a.alphaError;
 if(!d.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
 if(!bindHybridAoGpuGatherInputs(d,src))return false;
 d.setComputeBuffer(2,triangles.handle);d.setComputeBuffer(3,metadata.handle);
 d.setComputeUniforms(&u,sizeof u);return d.dispatchChecked(src.indexCount/3);
}
}
