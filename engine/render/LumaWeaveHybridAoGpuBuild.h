#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "LumaWeaveHybridAoSoftwarePublication.h"
#include "LumaWeaveHybridAoAlphaAbi.h"
#include "HybridAoReceiverRegion.h"
#include "HybridAoReactiveHistory.h"
#include <array>
#include <span>
#include <cstring>

namespace aiverse::render::hybrid {
// GPU source contract: float32 XYZ, uint32 indices, affine column-major world.
// Vulkan/GLES inputs MUST be storage-bindable; Metal can also use vertex/index
// buffers. All producer writes must be encoded before gather, and resources
// must remain valid through the current submission. Never use a camera cut
// or an indirect command count as a certificate of full world coverage.
struct HybridAoGpuIndexedSource {
 HybridLightingBuffer vertices{},indices{};
 uint32_t vertexOffsetWords{},vertexStrideWords{15},vertexCount{};
 uint32_t firstIndex{},indexCount{};
 uint32_t firstValidVertex{}; // reject indices outside the evaluated pose span
 float world[16]{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
 uint64_t submissionFence{};
 bool storageBindable{}; // required on Vulkan/GLES, attested by producer
 HybridAoAlphaSource alpha{}; // only regional cutout publication may consume it
 bool valid(gfx::Device& d,uint64_t fence)const{
  if(!vertices.handle.valid()||!indices.handle.valid()||vertices.handle.id==indices.handle.id||
   submissionFence!=fence||!fence||!vertexCount||firstValidVertex>=vertexCount||vertexStrideWords<3||
   !indexCount||indexCount%3||((d.info().backend==gfx::Backend::Vulkan||d.info().backend==gfx::Backend::GLES3)&&!storageBindable))return false;
  if(!alpha.valid(kHybridAoAlphaMaxTexels,vertexStrideWords))return false;
  uint32_t tail=3;
  if(alpha.enabled){
   tail=std::max(tail,alpha.uvWord+2);
   if(alpha.vertexAlphaWord!=UINT32_MAX)tail=std::max(tail,alpha.vertexAlphaWord+1);
  }
  const uint64_t v=uint64_t(vertexOffsetWords)+uint64_t(vertexCount-1)*vertexStrideWords+tail;
  const uint64_t i=uint64_t(firstIndex)+indexCount;
  if(v>UINT32_MAX||i>UINT32_MAX||v*4>vertices.bytes||i*4>indices.bytes)return false;
  for(float x:world)if(!std::isfinite(x))return false;
  if(world[3]!=0||world[7]!=0||world[11]!=0||world[15]!=1)return false;
  gfx::BufferInfo vb{},ib{};
  return d.bufferInfo(vertices.handle,vb)&&d.bufferInfo(indices.handle,ib)&&
   v*4<=vb.logicalBytes&&i*4<=ib.logicalBytes&&
   (d.info().backend!=gfx::Backend::GLES3||(vb.computeStorageBindable&&ib.computeStorageBindable));
 }
};
enum class HybridAoGpuOrdering : uint8_t { SourceOrder, Morton };
// A regional producer enumerates the complete admitted AO region, not only
// visible draws or dirty chunks. Empty sources request an exact cached BLAS.
struct HybridAoGpuChunk {
 uint64_t id{},geometryRevision{},spatialKey{};
 uint32_t triangleCount{};
 std::vector<HybridAoGpuIndexedSource> sources;
 // A nonzero stable topology revision certifies source order, index mapping
 // and triangle identity across geometry revisions, enabling Morton refit.
 uint64_t topologyRevision{};
};
// Instanced regional mode: chunks describe UNIQUE object-local geometry.
// Each instance references a chunk ID in the current snapshot.
struct HybridAoGpuInstance {
 uint64_t id{},geometryId{},spatialKey{};
 std::array<float,16> world{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
 bool operator==(const HybridAoGpuInstance&)const=default;
};
// Advisory quality feedback. No extra GPU work/readback unless enabled.
// Hard topology and maxRefits rules remain in force without feedback.
struct HybridAoGpuQualityPolicy {
 bool enabled{};
 uint32_t maxProbes{32},minRefits{2};
 float costGrowth{1.35f},overlapGrowth{0.20f};
 bool valid()const{
  return !enabled||(maxProbes>0&&maxProbes<=32&&minRefits>0&&minRefits<=65536&&
    std::isfinite(costGrowth)&&costGrowth>=1.05f&&costGrowth<=2.0f&&
    std::isfinite(overlapGrowth)&&overlapGrowth>=0.05f&&overlapGrowth<=1.0f);
 }
};
struct HybridAoGpuGeometrySnapshot {
 std::vector<HybridAoGpuIndexedSource> sources;
 uint64_t sourceId{},submissionFence{};
 float origin[3]{};
 HybridAoSoftwareCertificate certificate{}; // uploadVersion must be zero
 // SourceOrder preserves the original low-memory path. Morton mode retains
 // the source-ordinal permutation for refits. A nonzero topologyRevision
 // certifies stable source ordering, index mapping and triangle identity.
 HybridAoGpuOrdering ordering{HybridAoGpuOrdering::SourceOrder};
 uint64_t topologyRevision{};
 uint32_t maxRefits{8}; // 0 = rebuild every geometry revision
 // Regional mode is mutually exclusive with flat sources. Stable capacities
 // bound the persistent arenas (including all in-flight versions and TLAS).
 std::vector<HybridAoGpuChunk> chunks;
 uint32_t arenaTriangles{},arenaNodes{};
 std::vector<HybridAoGpuInstance> instances;
 uint32_t arenaInstances{}; // fixed record capacity including in-flight generations
 HybridAoGpuQualityPolicy quality{}; // regional Morton only; advisory, bounded
 std::shared_ptr<const HybridAoAlphaAtlas> alphaAtlas; // immutable region-wide layout/content
 // Nonzero only for the automatic renderer's exact rigid opaque source
 // proof. Not a certificate for raw geometry or independent native RT.
 uint64_t staticSceneRevision{};
 HybridAoReceiverRegion receiverRegion{};
 HybridAoReactiveHistory reactiveHistory{};
 std::array<uint64_t,kHybridAoReactivePoseSources> reactivePoseInstances{};
 // Optional exact rigid presentation candidate, not an encoded native TLAS.
 bool nativeOpaqueCandidate{};
};
// A complete balanced binary heap, 1..8 triangles per leaf. No spatial
// sorting in this baseline; feed spatially ordered source ranges for quality.
// All offsets and levels derived on CPU; vertices and bounds never read back.
struct HybridAoGpuTreeLayout {
 uint32_t triangles{},leaves{},nodes{};
 uint64_t bytes{},work{};
 bool valid()const{return triangles&&leaves&&nodes;}
};
inline HybridAoGpuTreeLayout hybridAoGpuTreeLayout(uint32_t triangles){
 if(!triangles||triangles>UINT32_MAX/2)return {};
 uint32_t leaves=1;const uint32_t minimum=(triangles+7)/8;
 while(leaves<minimum)leaves*=2;
 const uint32_t nodes=2*leaves-1;
 // Gather + leaf scan + internal union. Logical operations, not GPU cycles.
 return {triangles,leaves,nodes,uint64_t(triangles)*48+uint64_t(nodes)*48,
  uint64_t(triangles)*2+nodes};
}
struct alignas(16) HybridAoGpuGatherParams {
 uint32_t ranges[4]; // vertex offset/stride/count, index offset
 uint32_t counts[4]; // triangle count, output offset, total triangles, first valid vertex
 float rows[3][4];   // affine transform rows
 float origin[4];
};
static_assert(sizeof(HybridAoGpuGatherParams)==96);
struct alignas(16) HybridAoGpuBuildParams {
 uint32_t counts[4]; // triangles, leaves, first local node, dispatch count
 uint32_t offsets[4]; // triangle base, node base, reserved, reserved
};
static_assert(sizeof(HybridAoGpuBuildParams)==32);

inline constexpr char hybridAoGpuGatherBody[]=R"S(
 if(i>=counts.x)return;
 uint dst=counts.y+i;
 if(dst>=counts.z)return;
 Triangle t;t.a=vec4(0.0);t.b=vec4(0.0);t.c=vec4(0.0);
 // w=0 marks invalid; w=1 marks a successfully gathered triangle.
 triangles[dst]=t;
 uint j=ranges.w+i*3u;
 uint ids[3];ids[0]=indices[j];ids[1]=indices[j+1u];ids[2]=indices[j+2u];
 vec4 p[3];
#ifdef AO_ALPHA_GATHER
 vec2 texcoord[3];float vertexAlpha[3];
#endif
 for(uint k=0u;k<3u;++k){
  if(ids[k]<counts.w||ids[k]>=ranges.z)return;
  uint at=ranges.x+ids[k]*ranges.y;
  vec4 v=vec4(BITS(vertices[at]),BITS(vertices[at+1u]),BITS(vertices[at+2u]),1.0);
  if(!(abs(v.x)<=1e9&&abs(v.y)<=1e9&&abs(v.z)<=1e9))return;
  vec3 q=vec3(dot(row0,v),dot(row1,v),dot(row2,v))-origin.xyz;
  if(!(abs(q.x)<=1e6&&abs(q.y)<=1e6&&abs(q.z)<=1e6))return;
  p[k]=vec4(q,1.0);
#ifdef AO_ALPHA_GATHER
  vec3 uv=vec3(BITS(vertices[at+alphaRange.w]),BITS(vertices[at+alphaRange.w+1u]),1.0);
  vec2 mapped=vec2(dot(uvRow0.xyz,uv),dot(uvRow1.xyz,uv));
  if(!(abs(mapped.x)<=1e6&&abs(mapped.y)<=1e6))return;
  texcoord[k]=mapped;
  vertexAlpha[k]=alphaControl.x;
  if(alphaFlags.y!=0xffffffffu)
   vertexAlpha[k]*=float((vertices[at+alphaFlags.y]>>24u)&255u)/255.0;
#endif
 }
 t.a=p[0];t.b=p[1];t.c=p[2];
#ifdef AO_ALPHA_GATHER
 uint meta=alphaFlags.z+i;
 AlphaTriangle a;
 a.uv01=vec4(texcoord[0],texcoord[1]);
 a.uv2Alpha01=vec4(texcoord[2],vertexAlpha[0],vertexAlpha[1]);
 a.alpha2CutoffError=vec4(vertexAlpha[2],alphaControl.y,alphaControl.z,alphaControl.w);
 a.page=uvec4(alphaRange.xyz,alphaFlags.x);
 alphaTriangles[meta]=a;
 t.c.w=-float(meta+1u); // exact at the bounded 4M arena capacity
#endif
 triangles[dst]=t;
)S";
inline constexpr char hybridAoGpuBuildBody[]=R"S(
 if(i>=counts.w)return;
 uint localId=counts.z+i,id=offsets.y+localId;
 Node n;n.lo=vec4(1.0);n.hi=vec4(-1.0);n.links=uvec4(0u);
 // Invalid bounds propagate to root. The AO tracer validates root bounds
 // before any culling, so malformed GPU input produces unknown for all rays.
 nodes[id]=n;
 uint leafBase=counts.y-1u;
 if(localId>=leafBase){
  uint leaf=localId-leafBase;
  uint q=counts.x/counts.y,r=counts.x%counts.y;
  uint first=leaf*q+min(leaf,r),count=q+(leaf<r?1u:0u);
  if(count==0u||count>8u||first>=counts.x||count>counts.x-first)return;
  vec3 lo=vec3(1e6),hi=vec3(-1e6);
  for(uint j=first;j<first+count;++j){
   Triangle t=triangles[offsets.x+j];
   if(t.a.w!=1.0||t.b.w!=1.0||!(t.c.w==1.0||
      (t.c.w<=-1.0&&t.c.w>=-4000000.0&&floor(t.c.w)==t.c.w)))return;
   lo=min(lo,min(t.a.xyz,min(t.b.xyz,t.c.xyz)));
   hi=max(hi,max(t.a.xyz,max(t.b.xyz,t.c.xyz)));
  }
  n.lo=vec4(lo,0.0);n.hi=vec4(hi,0.0);n.links=uvec4(offsets.x+first,count,0u,0u);
 }else{
  uint a=offsets.y+localId*2u+1u,b=a+1u;Node x=nodes[a],y=nodes[b];
  for(uint k=0u;k<3u;++k)
   if(!(x.lo[k]<=x.hi[k]&&y.lo[k]<=y.hi[k]))return;
  n.lo=min(x.lo,y.lo);n.hi=max(x.hi,y.hi);n.links=uvec4(0u,0u,a,b);
 }
 nodes[id]=n;
)S";
inline std::string hybridAoGpuGatherGlsl(){
 return std::string(R"S(#version 450
#define BITS(x) uintBitsToFloat(x)
layout(local_size_x=64) in;
struct Triangle{vec4 a,b,c;};
layout(std430,binding=0) readonly buffer V{uint vertices[];};
layout(std430,binding=1) readonly buffer I{uint indices[];};
layout(std430,binding=2) writeonly buffer T{Triangle triangles[];};
layout(std140,binding=8) uniform Params{uvec4 ranges,counts;vec4 row0,row1,row2,origin;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridAoGpuGatherBody+"}";
}
inline std::string hybridAoGpuGatherMsl(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define BITS(x) as_type<float>(x)
#define vec3 float3
#define vec4 float4
struct Triangle{float4 a,b,c;};
struct Params{uint4 ranges,counts;float4 row0,row1,row2,origin;};
kernel void cs_main(const device uint* vertices [[buffer(0)]],const device uint* indices [[buffer(1)]],
 device Triangle* triangles [[buffer(2)]],constant Params& u [[buffer(8)]],uint i [[thread_position_in_grid]]){
 uint4 ranges=u.ranges,counts=u.counts;float4 row0=u.row0,row1=u.row1,row2=u.row2,origin=u.origin;
)S"))+hybridAoGpuGatherBody+"}";
}
inline std::string hybridAoGpuBuildGlsl(){
 return std::string(R"S(#version 450
layout(local_size_x=64) in;
struct Triangle{vec4 a,b,c;};struct Node{vec4 lo,hi;uvec4 links;};
layout(std430,binding=0) readonly buffer T{Triangle triangles[];};
layout(std430,binding=1) buffer N{Node nodes[];};
layout(std140,binding=8) uniform Params{uvec4 counts,offsets;};
void main(){uint i=gl_GlobalInvocationID.x;
)S")+hybridAoGpuBuildBody+"}";
}
inline std::string hybridAoGpuBuildMsl(){
 return std::string(AIVERSE_MSL_SOURCE(R"S(#include <metal_stdlib>
using namespace metal;
#define vec3 float3
#define vec4 float4
#define uvec4 uint4
struct Triangle{float4 a,b,c;};struct Node{float4 lo,hi;uint4 links;};
struct Params{uint4 counts,offsets;};
kernel void cs_main(const device Triangle* triangles [[buffer(0)]],device Node* nodes [[buffer(1)]],
 constant Params& u [[buffer(8)]],uint i [[thread_position_in_grid]]){uint4 counts=u.counts,offsets=u.offsets;
)S"))+hybridAoGpuBuildBody+"}";
}
inline gfx::ComputeHandle createHybridAoGpuBuild(gfx::Device& d,bool gather){
 auto g=gather?hybridAoGpuGatherGlsl():hybridAoGpuBuildGlsl();
 auto m=gather?hybridAoGpuGatherMsl():hybridAoGpuBuildMsl();
 gfx::ComputeDesc desc{};desc.glsl=g.c_str();desc.msl=m.c_str();
 desc.label=gather?"Hybrid AO GPU triangle gather":"Hybrid AO GPU BVH level";
 desc.vulkanLayout=gfx::VulkanComputeLayout::StorageUniforms;desc.storageUniformSlots=9;
 desc.localSizeX=64;desc.localSizeY=1;return createHybridAoPortableCompute(d,desc,gather?7u:3u);
}
// Both gather shaders declare slots 0 and 1 readonly. Vulkan requires
// explicit admission for dedicated draw geometry. Never retry a rejected
// read through the ordinary writable storage path.
inline bool bindHybridAoGpuGatherInputs(gfx::Device& d,const HybridAoGpuIndexedSource& src){
 if(d.info().backend==gfx::Backend::Vulkan)
  return d.bindComputeGeometryRead(0,src.vertices.handle)&&d.bindComputeGeometryRead(1,src.indices.handle);
 d.setComputeBuffer(0,src.vertices.handle);d.setComputeBuffer(1,src.indices.handle);
 return true;
}
inline bool encodeHybridAoGpuGather(gfx::Device& d,gfx::ComputeHandle p,
 const HybridAoGpuIndexedSource& src,const float (&origin)[3],
 HybridLightingBuffer triangles,uint32_t offset,uint32_t total){
 if(src.alpha.enabled||!p.valid()||!src.valid(d,d.gpuSubmissionFence())||!triangles.handle.valid()||
   triangles.handle.id==src.vertices.handle.id||triangles.handle.id==src.indices.handle.id||
   uint64_t(total)*48>triangles.bytes||offset>total||src.indexCount/3>total-offset)return false;
 HybridAoGpuGatherParams u{{src.vertexOffsetWords,src.vertexStrideWords,src.vertexCount,src.firstIndex},
  {src.indexCount/3,offset,total,src.firstValidVertex},{},{origin[0],origin[1],origin[2],0}};
 for(unsigned row=0;row<3;++row)for(unsigned col=0;col<4;++col)u.rows[row][col]=src.world[col*4+row];
 if(!d.beginCompute(p))return false;
 struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
 if(!bindHybridAoGpuGatherInputs(d,src))return false;
 d.setComputeBuffer(2,triangles.handle);d.setComputeUniforms(&u,sizeof u);
 return d.dispatchChecked(src.indexCount/3);
}
inline bool encodeHybridAoGpuLevels(gfx::Device& d,gfx::ComputeHandle p,
 HybridLightingBuffer triangles,HybridLightingBuffer nodes,const HybridAoGpuTreeLayout& tree,
 uint32_t triangleBase=0,uint32_t nodeBase=0){
 if(!p.valid()||!tree.valid()||!triangles.handle.valid()||!nodes.handle.valid()||
  triangles.handle.id==nodes.handle.id||uint64_t(triangleBase)+tree.triangles>UINT32_MAX||
  uint64_t(nodeBase)+tree.nodes>UINT32_MAX||triangles.bytes<(uint64_t(triangleBase)+tree.triangles)*48||
  nodes.bytes<(uint64_t(nodeBase)+tree.nodes)*48)return false;
 gfx::BufferInfo tb{},nb{};
 if(!d.bufferInfo(triangles.handle,tb)||!d.bufferInfo(nodes.handle,nb)||
  tb.logicalBytes<(uint64_t(triangleBase)+tree.triangles)*48||
  nb.logicalBytes<(uint64_t(nodeBase)+tree.nodes)*48)return false;
 // Separate compute encoders/dispatch barriers per level, bottom to root.
 for(uint32_t n=tree.leaves;n;n/=2){
  HybridAoGpuBuildParams u{{tree.triangles,tree.leaves,n-1,n},{triangleBase,nodeBase,0,0}};
  if(!d.beginCompute(p))return false;
  struct End{gfx::Device& d;~End(){d.endCompute();}} end{d};
  d.setComputeBuffer(0,triangles.handle);d.setComputeBuffer(1,nodes.handle);
  d.setComputeUniforms(&u,sizeof u);if(!d.dispatchChecked(n))return false;
 }
 return true;
}
}
