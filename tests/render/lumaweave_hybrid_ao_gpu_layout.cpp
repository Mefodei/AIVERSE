#include "engine/render/LumaWeaveHybridAoGpuGeometryOwner.h"
#include "engine/render/LumaWeaveHybridAoGpuSources.h"
#include "engine/render/LumaWeaveHybridAoRegionalOwner.h"
#include "engine/render/LumaWeaveHybridAoRendererCapture.h"
#include "engine/render/LumaWeaveHybridAoComposite.h"
#include "engine/render/LumaWeaveHybridAoNativeDiagnostic.h"
#include "engine/render/LumaWeaveHybridAoNativeAssist.h"
#include "engine/render/LumaWeaveHybridComposite.h"
#include "engine/render/LumaWeaveDdgiViewRegistry.h"
#include <cstring>
#include <iostream>
#include <map>
#include <utility>
#include <vector>

using namespace aiverse::render::hybrid;
namespace {
using namespace aiverse;
using Key=std::pair<uint32_t,uint32_t>;
// CPU emulation of the shader's independent rank writes; detects collisions,
// holes, incorrect tail-run handling and nondeterminism on equal Morton keys.
bool mergeReference(uint32_t count){
 std::vector<Key> keys(count),expected,out(count);
 uint32_t state=0x9e3779b9u;
 for(uint32_t i=0;i<count;++i){state=state*1664525u+1013904223u;keys[i]={state%19,i};}
 expected=keys;std::sort(expected.begin(),expected.end());
 for(uint32_t width=1;width<count;width*=2){
  std::vector<bool> written(count,false);
  for(uint32_t i=0;i<count;++i){
   const uint32_t base=(i/(2*width))*(2*width),mid=std::min(base+width,count),end=std::min(base+2*width,count);
   const bool left=i<mid;
   uint32_t lo=left?mid:base,hi=left?end:mid,other=lo;
   while(lo<hi){const uint32_t m=lo+(hi-lo)/2;if(keys[m]<keys[i])lo=m+1;else hi=m;}
   const uint32_t dst=base+i-(left?base:mid)+lo-other;
   if(dst>=count||written[dst])return false;
   written[dst]=true;out[dst]=keys[i];
  }
  if(std::find(written.begin(),written.end(),false)!=written.end())return false;
  keys.swap(out);
 }
 return keys==expected;
}
// Recording RHI exercises the actual owner admission/dispatch/fence path.
// It does not execute shader code or claim hardware parity.
class RecordingDevice final : public gfx::Device {
 struct Buffer {size_t size{};uint64_t lastUse{};};
 gfx::DeviceInfo info_{};
 std::map<uint32_t,Buffer> buffers_;
 std::map<uint32_t,gfx::TextureInfo> textures_;
 std::map<uint32_t,std::string> pipelines_;
 uint32_t next_{1};gfx::ComputeHandle active_{};
 std::array<gfx::BufferHandle,7> bindings_{};
 std::string error_;
 std::vector<uint8_t> uniforms_;
 uint64_t activeScope_{};
 std::vector<GpuTiming> scopeResults_;
public:
 bool refuseScope{};
 int refusedGeometrySlot{-1};
 unsigned geometrySlots{};
 uint64_t fence{1},completed{};
 bool failNext{},badLifetime{},badBindings{},computeReadable{true};
 uint32_t failBufferAfter{UINT32_MAX};
 bool acceptQualityReadback{true};
 struct PendingRead {uint64_t fence;size_t bytes;gfx::Device::BufferReadFn callback;};
 std::vector<PendingRead> qualityReads;
 std::vector<HybridAoGpuQualityParams> qualityDispatches;
 std::vector<std::string> dispatches;
 std::vector<uint32_t> gatherOffsets,nodeBases;
 std::vector<HybridAoGpuTopLink> topLinks;
 std::vector<HybridAoGpuInstanceBuildRow> instanceRows;
 std::vector<HybridAoSoftwareTraceParams> traceParams;
 std::vector<std::array<uint32_t,4>> weightedParams;
 std::vector<HybridAoGpuAlphaGatherParams> alphaGathers;
 struct MortonDispatch {std::string pass;HybridAoGpuMortonParams params;std::array<gfx::BufferHandle,7> bindings;};
 std::vector<MortonDispatch> mortonDispatches;
 explicit RecordingDevice(gfx::Backend backend,bool native=false){info_.backend=backend;info_.rayTracing=info_.rayTracingHardware=native;}
 const gfx::DeviceInfo& info()const override{return info_;}
 const std::string& lastError()const override{return error_;}
 gfx::BufferHandle createBuffer(const gfx::BufferDesc& d)override{
  if(failBufferAfter==0){failBufferAfter=UINT32_MAX;return {};}
  if(failBufferAfter!=UINT32_MAX)--failBufferAfter;
  if(!d.size)return {};const uint32_t id=next_++;buffers_[id]={d.size,0};return {id};
 }
 void updateBuffer(gfx::BufferHandle,const void*,size_t,size_t)override{}
 void destroyBuffer(gfx::BufferHandle h)override{
  auto it=buffers_.find(h.id);if(it==buffers_.end()||it->second.lastUse>completed)badLifetime=true;
  if(it!=buffers_.end())buffers_.erase(it);
 }
 bool bufferInfo(gfx::BufferHandle h,gfx::BufferInfo& out)const override{
  auto it=buffers_.find(h.id);if(it==buffers_.end())return false;out.logicalBytes=it->second.size;out.computeStorageBindable=computeReadable;return true;
 }
 bool updateStorageBufferChecked(gfx::BufferHandle h,const void* data,size_t size,size_t offset)override{
  auto it=buffers_.find(h.id);return data&&it!=buffers_.end()&&offset<=it->second.size&&size<=it->second.size-offset;
 }
 bool readBufferAsync(gfx::BufferHandle h,size_t bytes,gfx::Device::BufferReadFn callback)override{
  auto it=buffers_.find(h.id);
  if(!acceptQualityReadback||it==buffers_.end()||!bytes||bytes>it->second.size||!callback)return false;
  it->second.lastUse=fence;qualityReads.push_back({fence,bytes,std::move(callback)});return true;
 }
 bool deliverQuality(uint64_t f,HybridAoGpuQualitySample sample,bool malformed=false){
  auto it=std::find_if(qualityReads.begin(),qualityReads.end(),[&](const auto& r){return r.fence==f;});
  if(it==qualityReads.end()||f>completed)return false;
  auto read=std::move(*it);qualityReads.erase(it);std::vector<uint8_t> bytes;
  if(!malformed){bytes.resize(read.bytes);for(size_t i=0;i<read.bytes;i+=sizeof sample)std::memcpy(bytes.data()+i,&sample,sizeof sample);}
  read.callback(std::move(bytes));return true;
 }
 gfx::TextureHandle createTexture(const gfx::TextureDesc& td)override{
  const auto id=next_++;textures_[id]={td.width,td.height,td.format};return {id};
 }
 bool textureInfo(gfx::TextureHandle h,gfx::TextureInfo& out)const override{
  auto it=textures_.find(h.id);if(it==textures_.end())return false;out=it->second;return true;
 }
 void updateTexture(gfx::TextureHandle,int,int,int,int,const void*,int)override{}
 void destroyTexture(gfx::TextureHandle h)override{textures_.erase(h.id);}
 gfx::ShaderHandle createShader(const gfx::ShaderDesc&)override{return {};}
 void destroyShader(gfx::ShaderHandle)override{}
 gfx::PipelineHandle createPipeline(const gfx::PipelineDesc&)override{return {};}
 void destroyPipeline(gfx::PipelineHandle)override{}
 void beginFrame(int,int)override{}void endFrame()override{}
 void beginPass(const gfx::PassDesc&)override{}void endPass()override{}
 void setViewport(const gfx::Rect&)override{}void setScissor(const gfx::Rect&)override{}
 void setPipeline(gfx::PipelineHandle)override{}
 void setVertexBuffer(gfx::BufferHandle,size_t)override{}void setIndexBuffer(gfx::BufferHandle,size_t)override{}
 void setTexture(int,gfx::TextureHandle)override{}void setUniforms(int,const void*,size_t)override{}
 void draw(uint32_t,uint32_t)override{}void drawIndexed(uint32_t,uint32_t,int32_t,uint32_t)override{}
 bool supportsCompute()const override{return true;}
 bool beginGpuScope(uint64_t tag)override{if(refuseScope||activeScope_)return false;activeScope_=tag;return true;}
 void endGpuScope()override{activeScope_=0;}
 std::vector<GpuTiming> takeGpuScopeTimings()override{return std::exchange(scopeResults_,{});}
 void completeScope(uint64_t tag,double ms,bool valid=true){scopeResults_.push_back({tag,ms,valid});}
 bool supportsStorageUniformCompute(uint32_t)const override{return true;}
 uint64_t gpuSubmissionFence()const override{return fence;}
 uint64_t gpuCompletedFence()const override{return completed;}
 gfx::ComputeHandle createCompute(const gfx::ComputeDesc& desc)override{
  if(!desc.glsl||!desc.msl||!desc.label)return {};
  const uint32_t id=next_++;pipelines_[id]=desc.label;return {id};
 }
 void destroyCompute(gfx::ComputeHandle h)override{pipelines_.erase(h.id);}
 bool beginCompute(gfx::ComputeHandle h)override{
  if(active_.valid()||!pipelines_.count(h.id))return false;
  active_=h;bindings_={};geometrySlots=0;uniforms_.clear();return true;
 }
 void setComputeBuffer(int slot,gfx::BufferHandle h)override{
  if(slot<0||slot>=int(bindings_.size())){badBindings=true;return;}
  bindings_[slot]=h;geometrySlots&=~(1u<<slot);
 }
 bool bindComputeGeometryRead(int slot,gfx::BufferHandle h)override{
  if(info_.backend!=gfx::Backend::Vulkan||!active_.valid()||slot<0||slot>=int(bindings_.size())||
     slot==refusedGeometrySlot||!computeReadable||!buffers_.count(h.id))return false;
  bindings_[slot]=h;geometrySlots|=1u<<slot;return true;
 }
 void setComputeUniforms(const void* data,size_t size)override{
  const auto* p=static_cast<const uint8_t*>(data);uniforms_.assign(p,p+size);
 }
 bool dispatchChecked(uint32_t x,uint32_t y)override{
  if(!active_.valid()||!x||y!=1)return false;
  const auto& label=pipelines_.at(active_.id);dispatches.push_back(label);
  const unsigned expectedReads=label=="RtDeform storage"?4u:
   (label=="Hybrid AO GPU triangle gather"||label=="Hybrid AO cutout gather")?3u:0u;
  if(geometrySlots!=(info_.backend==gfx::Backend::Vulkan?expectedReads:0u)){badBindings=true;return false;}
  const bool regionalCutout=label=="LumaWeave cutout BVH AO"||label=="LumaWeave transmission BVH AO";
  const bool instancedCutout=label=="LumaWeave instanced cutout BVH AO"||label=="LumaWeave instanced transmission BVH AO";
  const unsigned needed=label=="Hybrid AO regional TLAS"?1u:
   (regionalCutout||instancedCutout)?7u:
   label=="LumaWeave instanced software BVH AO"?5u:
   (label=="LumaWeave software BVH AO"||label=="Hybrid AO cutout gather"||label=="Weighted AO and bent normal")?4u:
   (label=="Hybrid AO GPU BVH level"||label=="AO Morton merge"||label=="AO Morton compact permutation"||label=="Hybrid AO instance leaves"||label=="Hybrid AO BVH quality")?2u:3u;
  if(label=="Hybrid AO GPU triangle gather"){
   HybridAoGpuGatherParams u{};if(uniforms_.size()!=sizeof u)return false;
   std::memcpy(&u,uniforms_.data(),sizeof u);gatherOffsets.push_back(u.counts[1]);
  }else if(label=="Hybrid AO cutout gather"){
   HybridAoGpuAlphaGatherParams u{};if(uniforms_.size()!=sizeof u)return false;
   std::memcpy(&u,uniforms_.data(),sizeof u);
   if(u.geometry.counts[0]!=x)return false;
   alphaGathers.push_back(u);gatherOffsets.push_back(u.geometry.counts[1]);
  }else if(label=="Hybrid AO GPU BVH level"){
   HybridAoGpuBuildParams u{};if(uniforms_.size()!=sizeof u)return false;
   std::memcpy(&u,uniforms_.data(),sizeof u);nodeBases.push_back(u.offsets[1]);
  }else if(label=="AO Morton keys"||label=="AO Morton merge"||label=="AO Morton scatter"||
           label=="AO Morton compact permutation"||label=="AO Morton ordinal scatter"){
   HybridAoGpuMortonParams u{};if(uniforms_.size()!=sizeof u)return false;
   std::memcpy(&u,uniforms_.data(),sizeof u);if(u.counts[0]!=x)return false;
   mortonDispatches.push_back({label,u,bindings_});
  }else if(label=="Hybrid AO BVH quality"){
   HybridAoGpuQualityParams u{};if(uniforms_.size()!=sizeof u)return false;
   std::memcpy(&u,uniforms_.data(),sizeof u);if(u.counts[0]!=x||x>kHybridAoQualityProbes)return false;
   qualityDispatches.push_back(u);
  }else if(label=="Hybrid AO regional TLAS"){
   HybridAoGpuTopParams u{};if(uniforms_.size()!=sizeof u)return false;
   std::memcpy(&u,uniforms_.data(),sizeof u);if(u.counts[0]!=x||x>kHybridAoTopBatch)return false;
   topLinks.insert(topLinks.end(),u.links,u.links+x);
  }else if(label=="Hybrid AO instance leaves"){
   HybridAoGpuInstanceParams u{};if(uniforms_.size()!=sizeof u)return false;
   std::memcpy(&u,uniforms_.data(),sizeof u);if(u.counts[0]!=x||x>kHybridAoInstanceBatch)return false;
   instanceRows.insert(instanceRows.end(),u.rows,u.rows+x);
  }else if(label=="LumaWeave instanced software BVH AO"||label=="LumaWeave software BVH AO"||
           regionalCutout||instancedCutout){
   HybridAoSoftwareTraceParams u{};if(uniforms_.size()!=sizeof u)return false;
   std::memcpy(&u,uniforms_.data(),sizeof u);traceParams.push_back(u);
  }
  if(label=="Weighted AO and bent normal"){
   std::array<uint32_t,4> u{};if(uniforms_.size()!=sizeof u)return false;
   std::memcpy(u.data(),uniforms_.data(),sizeof u);weightedParams.push_back(u);
  }
  for(unsigned i=0;i<needed;++i){
   if(regionalCutout&&i==4)continue;
   auto it=buffers_.find(bindings_[i].id);
   if(it==buffers_.end()){badBindings=true;return false;}
   it->second.lastUse=fence;
   for(unsigned j=0;j<i;++j)if(bindings_[j]==bindings_[i]){badBindings=true;return false;}
  }
  if(failNext){failNext=false;return false;}return true;
 }
 void endCompute()override{active_={};}
};
template<class Check>void geometryReadRegression(Check&& check){
 RecordingDevice d(gfx::Backend::Vulkan);
 const auto allocate=[&](gfx::BufferType type,size_t bytes){
  gfx::BufferDesc desc{};desc.type=type;desc.size=bytes;
  return HybridLightingBuffer{d.createBuffer(desc),bytes};
 };
 HybridAoGpuIndexedSource src{};
 src.vertices=allocate(gfx::BufferType::Vertex,180);
 src.indices=allocate(gfx::BufferType::Index,12);
 src.vertexCount=src.indexCount=3;src.storageBindable=true;src.submissionFence=d.fence;
 const auto triangles=allocate(gfx::BufferType::Storage,48),metadata=allocate(gfx::BufferType::Storage,64);
 const float origin[3]{};
 for(bool cutout:{false,true}){
  src.alpha.enabled=src.alpha.certified=cutout;src.alpha.width=src.alpha.height=1;
  const auto pipeline=cutout?createHybridAoGpuAlphaGather(d):createHybridAoGpuBuild(d,true);
  const auto encode=[&]{
   return cutout?encodeHybridAoGpuAlphaGather(d,pipeline,src,origin,triangles,0,1,metadata,0,1,1):
    encodeHybridAoGpuGather(d,pipeline,src,origin,triangles,0,1);
  };
  const auto before=d.dispatches.size();
  for(int slot:{0,1}){
   d.refusedGeometrySlot=slot;
   check(!encode()&&d.dispatches.size()==before,"rejected geometry read stops gather before dispatch");
  }
  d.refusedGeometrySlot=-1;
  check(encode()&&!d.badBindings&&d.dispatches.size()==before+1,"gather reads dedicated VB and IB after rejection");
 }
}
template<class Check>void ownerRegression(Check&& check,gfx::Backend backend){
 RecordingDevice d(backend);HybridAoGpuGeometryOwner owner;
 constexpr uint32_t n=17;
 const auto tree=hybridAoGpuTreeLayout(n);const auto plan=hybridAoGpuMortonPlan(tree);
 gfx::BufferDesc desc{};desc.type=gfx::BufferType::Storage;desc.size=n*3*12;
 auto vb=d.createBuffer(desc);desc.size=n*3*4;auto ib=d.createBuffer(desc);
 HybridAoGpuIndexedSource src{};src.vertices={vb,n*3*12};src.indices={ib,n*3*4};
 src.vertexStrideWords=3;src.vertexCount=n*3;src.indexCount=n*3;src.storageBindable=true;
 HybridAoGpuGeometrySnapshot v{};v.sources={src};v.sourceId=7;v.topologyRevision=1;
 v.ordering=HybridAoGpuOrdering::Morton;v.maxRefits=1;
 v.certificate.snapshotCertified=v.certificate.opaqueTwoSided=v.certificate.completeCoverage=v.certificate.numericsCertified=true;
 auto tick=[&](uint64_t revision,uint64_t token,uint64_t fence,uint64_t completed){
  d.fence=fence;d.completed=completed;v.submissionFence=fence;v.sources[0].submissionFence=fence;
  v.certificate.sceneToken=token;v.certificate.geometryRevision=revision;
 };
 const uint64_t budget=plan.bytes*3,build=plan.buildWork+1,refit=plan.refitWork+1;
 tick(1,1,1,0);
 check(!owner.publish(d,v,1,plan.bytes-1,build)&&!owner.bytes(),"Morton memory admission");
 check(!owner.publish(d,v,1,budget,build-1)&&!owner.bytes(),"Morton work admission");
 auto first=owner.publish(d,v,1,budget,build);
 check(bool(first)&&owner.stats().operation==HybridAoGpuBuildOperation::MortonBuild&&owner.bytes()==plan.bytes&&
  owner.stats().mergeRounds==plan.mergeRounds&&owner.stats().logicalWork==build,"Morton build publication");
 const auto dispatchCount=d.dispatches.size();
 tick(1,2,1,0);
 auto reused=owner.publish(d,v,2,budget,0);
 check(first&&reused&&first->revision==reused->revision&&owner.stats().operation==HybridAoGpuBuildOperation::Reuse&&
  d.dispatches.size()==dispatchCount,"same revision reused without compute");
 tick(2,3,2,0);
 auto second=owner.publish(d,v,3,budget,build);
 check(first&&second&&first->nodes.handle!=second->nodes.handle&&owner.bytes()==plan.bytes*2&&
  owner.stats().operation==HybridAoGpuBuildOperation::MortonBuild,"in-flight generation immutable");
 tick(3,4,3,1);
 auto moved=owner.publish(d,v,4,budget,refit);
 check(first&&moved&&first->nodes.handle==moved->nodes.handle&&first->revision!=moved->revision&&
  owner.stats().operation==HybridAoGpuBuildOperation::MortonRefit&&owner.stats().mergeRounds==0&&
  owner.stats().refits==1&&owner.stats().logicalWork==refit,"completed topology permutation refit");
 tick(4,5,4,3);v.topologyRevision=2;
 check(!owner.publish(d,v,5,budget,refit)&&owner.status()==HybridAoPublicationStatus::BudgetExceeded,"changed topology needs full build");
 check(bool(owner.publish(d,v,5,budget,build))&&owner.stats().operation==HybridAoGpuBuildOperation::MortonBuild,"changed topology rebuilt");
 tick(5,6,5,4);
 check(bool(owner.publish(d,v,6,budget,refit))&&owner.stats().refits==1,"first refit of new topology");
 tick(6,7,6,5);
 check(!owner.publish(d,v,7,budget,refit),"refit cap needs rebuild");
 d.failNext=true;
 check(!owner.publish(d,v,7,budget,build)&&owner.status()==HybridAoPublicationStatus::UploadFailed,"partial encode never publishes");
 check(!owner.canShutdown(d.fence),"failed generation remains pinned");
 owner.trimCompleted(0,d.fence);
 check(owner.bytes()>0&&!d.badLifetime,"cannot trim past actual completed fence");
 d.completed=d.fence;
 check(owner.canShutdown(d.completed),"completed generations retire");
 owner.shutdownAfterGpuIdle();
 check(!owner.bytes()&&!d.badLifetime&&!d.badBindings,"all Morton buffers retired safely");
 tick(7,8,7,6);v.ordering=HybridAoGpuOrdering::SourceOrder;
 auto simple=owner.publish(d,v,8,tree.bytes,tree.work+1);
 check(bool(simple)&&owner.stats().operation==HybridAoGpuBuildOperation::SourceOrder&&owner.bytes()==tree.bytes,"source-order budget compatibility");
 d.completed=d.fence;owner.shutdownAfterGpuIdle();d.destroyBuffer(vb);d.destroyBuffer(ib);
 check(!d.badLifetime&&!d.badBindings,"source-order resources retired safely");
}
template<class Check>void regionalRegression(Check&& check,gfx::Backend backend){
 RecordingDevice d(backend);HybridAoRegionalOwner owner;
 constexpr uint32_t n=4;
 const auto tree=hybridAoGpuTreeLayout(n);
 gfx::BufferDesc desc{};desc.type=gfx::BufferType::Storage;desc.size=n*3*12;
 auto vb=d.createBuffer(desc);desc.size=n*3*4;auto ib=d.createBuffer(desc);
 HybridAoGpuIndexedSource src{};src.vertices={vb,n*3*12};src.indices={ib,n*3*4};
 src.vertexStrideWords=3;src.vertexCount=n*3;src.indexCount=n*3;src.storageBindable=true;
 HybridAoGpuGeometrySnapshot v{};v.sourceId=7;v.arenaTriangles=12;v.arenaNodes=5;
 v.chunks={{10,1,1,n,{src}},{20,1,2,n,{src}}};
 v.certificate.snapshotCertified=v.certificate.opaqueTwoSided=v.certificate.completeCoverage=v.certificate.numericsCertified=true;
 auto tick=[&](uint64_t revision,uint64_t token,uint64_t fence,uint64_t completed){
  d.fence=fence;d.completed=completed;v.submissionFence=fence;
  v.certificate.sceneToken=token;v.certificate.geometryRevision=revision;
  for(auto& c:v.chunks)for(auto& s:c.sources)s.submissionFence=fence;
 };
 constexpr uint64_t budget=(12+5)*48;
 const uint64_t fullWork=2*(tree.work+1)+2,dirtyWork=tree.work+1+2;
 tick(1,1,1,0);
 check(!owner.publish(d,v,1,budget-1,fullWork)&&!owner.bytes(),"regional memory admission");
 check(!owner.publish(d,v,1,budget,fullWork-1)&&!owner.bytes(),"regional work admission");
 auto first=owner.publish(d,v,1,budget,fullWork);
 check(first&&first->historySource==4&&first->rootIndex==2&&owner.stats().builtChunks==2&&
  owner.stats().occupiedTriangles==8&&owner.stats().occupiedNodes==3&&
  d.gatherOffsets==std::vector<uint32_t>{0,4}&&d.nodeBases==std::vector<uint32_t>{0,1},
  "regional initial disjoint BLAS/TLAS publication");
 check(d.topLinks.size()==1&&d.topLinks[0].dst==2&&d.topLinks[0].left==0&&d.topLinks[0].right==1,
  "regional absolute TLAS links");
 const auto dispatches=d.dispatches.size();
 for(auto& c:v.chunks)c.sources.clear();
 tick(1,2,2,0);
 auto reused=owner.publish(d,v,2,budget,0);
 check(first&&reused&&reused->revision==first->revision&&owner.stats().topReused&&
  owner.stats().reusedChunks==2&&d.dispatches.size()==dispatches,"cached region without source buffers or dispatches");
 v.chunks[1].geometryRevision=2;v.chunks[1].sources={src};tick(2,3,3,0);
 auto moved=owner.publish(d,v,3,budget,dirtyWork);
 check(first&&moved&&moved->nodes.handle==first->nodes.handle&&moved->triangles.handle==first->triangles.handle&&
  moved->rootIndex==4&&moved->revision!=first->revision&&owner.stats().reusedChunks==1&&owner.stats().builtChunks==1&&
  d.gatherOffsets.size()==3&&d.gatherOffsets.back()==8&&d.nodeBases.back()==3,
  "dirty chunk allocated without touching in-flight region");
 v.chunks[1].geometryRevision=3;tick(3,4,4,0);
 const auto before=d.dispatches.size();
 check(!owner.publish(d,v,4,budget,dirtyWork)&&owner.status()==HybridAoPublicationStatus::InFlight&&
  d.dispatches.size()==before,"arena pressure refuses overwrite of in-flight chunk");
 tick(3,5,5,2);
 auto next=owner.publish(d,v,5,budget,dirtyWork);
 check(next&&next->rootIndex==2&&owner.stats().builtChunks==1&&owner.stats().reusedChunks==1&&
  d.gatherOffsets.back()==4&&d.nodeBases.back()==1,"completed obsolete BLAS range recycled");
 v.chunks[1].geometryRevision=2;tick(2,6,6,5);
 check(!owner.publish(d,v,6,budget,dirtyWork),"cached newer revision prevents stale chunk publication");
 v.chunks.resize(1);tick(4,7,6,5);
 auto single=owner.publish(d,v,7,budget,0);
 check(single&&single->rootIndex==0&&owner.stats().topNodes==0&&owner.stats().reusedChunks==1&&
  owner.stats().builtChunks==0,"stream-out excludes old chunk and bypasses TLAS");
 v.chunks.push_back({30,1,3,n,{}});tick(5,8,7,6);
 check(!owner.publish(d,v,8,budget,dirtyWork),"missing streamed-in chunk cannot become a miss");
 v.chunks[1].sources={src};tick(5,9,7,6);
 auto streamed=owner.publish(d,v,9,budget,dirtyWork);
 check(streamed&&owner.stats().evictedChunks>0&&owner.stats().builtChunks==1&&
  owner.stats().reusedChunks==1,"stream-in evicts completed inactive chunk");
 auto prior=v.chunks[1].geometryRevision;v.chunks[1].geometryRevision=prior+1;tick(6,10,8,7);
 d.failNext=true;
 check(!owner.publish(d,v,10,budget,dirtyWork)&&owner.status()==HybridAoPublicationStatus::UploadFailed,
  "partial chunk encoding never publishes stale TLAS");
 check(!owner.canShutdown(d.fence),"failed regional encoding pins arena");
 owner.trimCompleted(0,d.fence);
 check(owner.bytes()==budget&&!d.badLifetime,"regional trim respects actual GPU completion");
 d.completed=d.fence;owner.shutdownAfterGpuIdle();d.destroyBuffer(vb);d.destroyBuffer(ib);
 check(!owner.bytes()&&!d.badBindings&&!d.badLifetime,"regional arena retired safely");
}

template<class Check>void mortonScratchRegression(Check&& check,gfx::Backend backend){
 RecordingDevice d(backend);HybridAoMortonScratch pool;
 constexpr uint32_t n=32;
 constexpr uint64_t full=n*64,raw=n*48;
 const auto p=hybridAoRegionalMortonMemory(10000,n,true);
 const auto q=hybridAoRegionalMortonMemory(10000,n,false);
 check(p.valid&&q.valid&&p.persistent==40000&&p.scratch==full&&q.scratch==raw&&
  !hybridAoRegionalMortonMemory(10,11,true).valid,"compact regional memory plan");
 check(!pool.prepare(d,n,true,full-1)&&pool.status()==HybridAoPublicationStatus::BudgetExceeded&&
  !pool.bytes(),"scratch allocation rejected before mutation when over budget");
 auto a=pool.prepare(d,n,true,full*3);auto first=a?a->raw.handle:gfx::BufferHandle{};
 check(a&&a->sorting&&pool.bytes()==full&&pool.slots()==1,"allocate initial sort scratch");
 auto b=pool.prepare(d,n/2,false,full*3);
 check(b&&b->raw.handle==first&&pool.slots()==1,"reuse ordered scratch within submission");
 d.fence=2;auto c=pool.prepare(d,n,true,full*3);auto second=c?c->raw.handle:gfx::BufferHandle{};
 check(c&&second!=first&&pool.slots()==2,"overlapping submission gets separate scratch");
 d.fence=3;auto e=pool.prepare(d,n,true,full*3);
 check(e&&e->raw.handle!=first&&e->raw.handle!=second&&pool.slots()==3,"third overlapping submission gets separate scratch");
 d.fence=4;
 check(!pool.prepare(d,n,true,full*4)&&pool.status()==HybridAoPublicationStatus::InFlight,
  "bounded pool refuses fourth in-flight generation");
 check(!pool.prepare(d,0,false,0)&&pool.status()==HybridAoPublicationStatus::BudgetExceeded,
  "in-flight scratch cannot be trimmed by a static view");
 d.completed=2;
 check(!pool.prepare(d,0,false,full)&&pool.status()==HybridAoPublicationStatus::Ready&&
  pool.slots()==1&&pool.bytes()==full,"static view trims completed scratch only");
 d.completed=3;
 pool.trimCompleted(0,3);check(!pool.bytes(),"all completed scratch trimmed");
 auto r=pool.prepare(d,n,false,raw);
 check(r&&!r->sorting&&!r->keys[0].handle.valid()&&!r->keys[1].handle.valid()&&pool.bytes()==raw,
  "refit-only scratch allocates no keys");
 check(!pool.prepare(d,n,true,full)&&pool.status()==HybridAoPublicationStatus::BudgetExceeded,
  "cannot destroy current submission raw scratch to upgrade capacity");
 d.completed=4;d.fence=5;
 d.failBufferAfter=1;
 check(!pool.prepare(d,n,true,full)&&pool.status()==HybridAoPublicationStatus::UploadFailed&&pool.bytes()==full,
  "partial scratch allocation remains charged");
 check(!pool.canShutdown(4),"partial allocation remains pinned");
 pool.trimCompleted(0,5);
 check(pool.bytes()==full,"caller cannot overstate completed scratch fence");
 d.completed=5;d.fence=6;
 pool.trimCompleted(0,5);check(!pool.bytes(),"partial allocation retires after proven completion");
 check(bool(pool.prepare(d,n,true,full)),"scratch allocation recovers after failure");
 d.completed=6;pool.shutdownAfterGpuIdle();
 check(!pool.bytes()&&!d.badLifetime&&!d.badBindings,"scratch pool shutdown");
}

template<class Check>void alphaMaterialRegression(Check&& check){
 using namespace aiverse::render;
 HybridAoAlphaAtlas atlas{};atlas.revision=1;atlas.certified=true;
 const std::array<uint8_t,8> rgba{0,0,0,0,255,255,255,255};
 uint32_t offset=99;
 check(appendHybridAoAlphaRgba8(atlas,rgba,offset)&&offset==0&&atlas.texels==std::vector<uint32_t>{0,65535},
  "RGBA alpha coverage packing");
 const std::array<uint8_t,2> lo{10,60},hi{20,50};
 const auto before=atlas.texels;
 check(!appendHybridAoAlphaTexels(atlas,lo,hi,offset)&&atlas.texels==before,"invalid coverage interval leaves atlas unchanged");
 HybridAoAlphaPage page{0,2,1,kHybridAoAlphaRepeatU,1e-6f,1e-5f,true};
 Material mat{};mat.alpha=AlphaMode::Mask;mat.uvScale={2,3};mat.uvOffset={4,5};
 mat.uvRotation=0.5f;mat.baseColor.w=0.75f;mat.alphaCutoff=0.4f;
 auto a=makeHybridAoModelAlphaSource(mat,page,uint32_t(atlas.texels.size()));
 check(a&&a->enabled&&a->vertexAlphaWord==12&&a->factor==.75f&&a->cutoff==.4f&&
  std::abs(a->uvTransform[0]-2*std::cos(.5f))<1e-6f&&std::abs(a->uvTransform[4]-3*std::cos(.5f))<1e-6f&&
  a->uvTransform[2]==4&&a->uvTransform[5]==5,"material UV/vertex alpha parity");
 mat.vertexOcclusion=true;a=makeHybridAoModelAlphaSource(mat,page,2);
 check(a&&a->vertexAlphaWord==UINT32_MAX,"baked vertex AO is not opacity");
 mat.shading=ShadingModel::Hair;mat.humanProfile.x=2;
 check(!makeHybridAoModelAlphaSource(mat,page,2),"procedural hair mask not certified as texture-only");
 mat.shading=ShadingModel::Pbr;mat.team=TeamMode::BaseAlpha;
 check(!makeHybridAoModelAlphaSource(mat,page,2),"special team-alpha semantics refused");
 mat.team=TeamMode::None;page.certified=false;
 check(!makeHybridAoModelAlphaSource(mat,page,2),"uncertified texture coverage refused");
 page.certified=true;mat.alpha=AlphaMode::Blend;mat.baseColor.w=.75f;
 a=makeHybridAoModelAlphaSource(mat,page,2,true,.4f);
 check(a&&a->fractional()&&a->cutoff==0&&std::abs(a->factor-.3f)<1e-6f,"straight alpha blend includes draw opacity");
 check(!makeHybridAoModelAlphaSource(mat,page,2),"ordinary binary adapter refuses blended materials");
 mat.thinTransmission=.5f;check(!makeHybridAoModelAlphaSource(mat,page,2,true,1),"artist thin backlight is not fractional opacity");
 mat.thinTransmission=0;check(!makeHybridAoModelAlphaSource(mat,page,2,true,-1),"invalid fractional draw opacity rejected");
 page.flags|=kHybridAoAlphaFractional;check(!makeHybridAoModelAlphaSource(mat,page,2,true,1),"page resolver cannot select material mode");
}
template<class Check>void alphaCaptureRegression(Check&& check,gfx::Backend backend){
 using namespace aiverse::render;
 RecordingDevice d(backend);HybridAoRendererCapture capture;
 gfx::BufferDesc bd{};bd.type=gfx::BufferType::Vertex;bd.size=3*sizeof(ModelVertex);
 auto vb=d.createBuffer(bd);bd.type=gfx::BufferType::Index;bd.size=12;auto ib=d.createBuffer(bd);
 auto atlas=std::make_shared<HybridAoAlphaAtlas>();atlas->revision=1;atlas->certified=true;atlas->texels={0,65535};
 HybridAoAutomaticCaptureSettings cfg{};cfg.sourceId=1;cfg.arenaTriangles=8;cfg.arenaNodes=16;cfg.arenaInstances=8;
 cfg.certificate.sceneToken=cfg.certificate.geometryRevision=1;
 cfg.certificate.snapshotCertified=cfg.certificate.opaqueTwoSided=cfg.certificate.completeCoverage=cfg.certificate.numericsCertified=true;
 cfg.certificate.alphaCutoutCertified=true;cfg.alphaAtlas=atlas;
 check(!capture.begin(d,cfg),"automatic cutout capture requires page resolver");
 cfg.alphaPageResolver=[](const Model&,const Material&)->std::optional<HybridAoAlphaPage>{
  return HybridAoAlphaPage{0,2,1,kHybridAoAlphaRepeatU,1e-6f,1e-5f,true};
 };
 check(capture.begin(d,cfg),"automatic cutout capture begins");
 int asset=1;RtSourceItem s{};s.owner=&asset;s.ownerRevision=1;s.primitive=1;s.mask=gfx::kAccelMaskAlphaTested;
 s.geometry.vertexBuffer=vb;s.geometry.vertexStride=sizeof(ModelVertex);s.geometry.vertexCount=3;
 s.geometry.indexBuffer=ib;s.geometry.indexCount=3;s.geometry.opaque=false;
 HybridAoAlphaSource a{};a.enabled=a.certified=true;a.width=2;a.height=1;
 check(capture.beginDraw(1)&&capture.append(d,s,1,true,a),"capture first cutout material");
 s.world[12]=2;check(capture.beginDraw(2)&&capture.append(d,s,2,true,a),"capture shared cutout material");
 a.cutoff=.7f;s.world[12]=4;
 check(capture.beginDraw(3)&&capture.append(d,s,3,true,a),"capture different cutoff on same geometry");
 HybridAoGpuGeometrySnapshot v{};
 check(capture.publish(d,1,v)&&v.alphaAtlas==atlas&&v.certificate.alphaCutoutCertified&&
  v.chunks.size()==2&&v.instances.size()==3&&v.instances[0].geometryId==v.instances[1].geometryId&&
  v.instances[1].geometryId!=v.instances[2].geometryId&&capture.stats().alphaPrimitives==3,
  "exact cutout identity shares only matching alpha semantics");
 d.completed=1;capture.shutdown(d);d.destroyBuffer(vb);d.destroyBuffer(ib);
 check(!d.badLifetime&&!d.badBindings,"automatic cutout source lifetime");
}

template<class Check>void transmissionCaptureRegression(Check&& check,gfx::Backend backend){
 using namespace aiverse::render;
 RecordingDevice d(backend);HybridAoRendererCapture capture;
 gfx::BufferDesc bd{};bd.type=gfx::BufferType::Vertex;bd.size=3*sizeof(ModelVertex);
 auto vb=d.createBuffer(bd);bd.type=gfx::BufferType::Index;bd.size=12;auto ib=d.createBuffer(bd);
 HybridAoAutomaticCaptureSettings cfg{};cfg.sourceId=1;cfg.arenaTriangles=8;cfg.arenaNodes=16;cfg.arenaInstances=8;
 cfg.certificate.sceneToken=cfg.certificate.geometryRevision=1;
 cfg.certificate.snapshotCertified=cfg.certificate.opaqueTwoSided=cfg.certificate.completeCoverage=cfg.certificate.numericsCertified=true;
 cfg.resourceAlpha.enabled=true;cfg.certificate.alphaCutoutCertified=true;
 Model model{};Material mat{};mat.alpha=AlphaMode::Blend;mat.baseColor.w=.5f;
 check(capture.begin(d,cfg),"binary resource capture begins");
 check(!capture.resolveAlpha(d,model,mat,true),"fractional resolve needs distinct certificate");
 capture.resetScene();cfg.certificate.transmissionCertified=true;
 check(capture.begin(d,cfg),"fractional resource capture begins");
 auto a=capture.resolveAlpha(d,model,mat,true,.8f);
 check(a&&a->fractional()&&std::abs(a->factor-.4f)<1e-6f,"untextured blend resolves white atlas and draw opacity");
 int asset=1;RtSourceItem s{};s.owner=&asset;s.ownerRevision=1;s.primitive=1;s.mask=gfx::kAccelMaskTransparent;
 s.geometry.vertexBuffer=vb;s.geometry.vertexStride=sizeof(ModelVertex);s.geometry.vertexCount=3;
 s.geometry.indexBuffer=ib;s.geometry.indexCount=3;s.geometry.opaque=false;
 if(a){
  check(capture.beginDraw(1)&&capture.append(d,s,1,true,*a),"fractional source accepted");
  s.world[12]=2;check(capture.beginDraw(2)&&capture.append(d,s,2,true,*a),"same opacity shares local geometry");
  auto changed=*a;changed.factor=.2f;s.world[12]=4;
  check(capture.beginDraw(3)&&capture.append(d,s,3,true,changed),"different opacity gets separate local geometry");
 }
 HybridAoGpuGeometrySnapshot v{};
 check(capture.publish(d,1,v)&&v.certificate.transmissionCertified&&v.alphaAtlas&&
  v.chunks.size()==2&&v.instances.size()==3&&v.instances[0].geometryId==v.instances[1].geometryId&&
  v.instances[1].geometryId!=v.instances[2].geometryId&&capture.stats().transmissionPrimitives==3,
  "fractional automatic publication preserves opacity identity");
 d.completed=1;capture.shutdown(d);d.destroyBuffer(vb);d.destroyBuffer(ib);
 check(!d.badLifetime&&!d.badBindings,"fractional capture lifetime");
}

template<class Check>void resourceAlphaRegression(Check&& check,gfx::Backend backend){
 using namespace aiverse::render;
 RecordingDevice d(backend);HybridAoAutoAlphaAtlas registry;
 const auto before=modelAlphaCoverageBytes.load();
 {
  const std::array<uint8_t,16> rgba{0,0,0,0,0,0,0,255,0,0,0,128,0,0,0,64};
  auto lease=retainModelAlphaCoverage(2,2,rgba,false,true,true,15,250);
  check(lease&&lease->alpha==std::vector<uint8_t>{0,255,128,64}&&lease->hasMips&&
    lease->mipLo==0&&lease->mipHi==255,"retain uploaded alpha independent of colour storage");
  check(!retainModelAlphaCoverage(3,2,rgba,false,true,true),"reject invalid image byte extent");
  const std::array<uint8_t,8> solid{1,2,3,200,4,5,6,200};
  auto constant=retainModelAlphaCoverage(2,1,solid,true,false,false);
  check(constant&&constant->alpha.size()==1&&constant->alpha.front()==200,"constant coverage uses one byte");
  HybridAoResourceAlphaPolicy policy{};policy.enabled=true;policy.maxTexels=16;policy.maxPages=4;
  policy.mode=HybridAoResourceAlphaMode::BaseLevel;
  check(registry.begin(10,policy),"resource atlas begin");
  Model m;Material mat{};mat.alpha=AlphaMode::Mask;
  auto white=registry.resolve(d,m,mat);
  check(white&&white->offset==0&&white->width==1,"untextured mask uses white coverage");
  mat.baseTex=0;m.images.resize(2);auto& img=m.images[0];
  img.width=img.height=2;img.repeat=true;img.nearest=false;img.rayAlphaCoverage=lease;
  gfx::TextureDesc td{};td.width=td.height=2;
  img.tex=d.createTexture(td);img.rayAlphaTexture=img.tex;
  auto page=registry.resolve(d,m,mat);
  check(page&&page->offset==1&&page->width==2&&page->height==2&&
    page->flags==(kHybridAoAlphaRepeatU|kHybridAoAlphaRepeatV),"resource texture page resolves live uploaded lease");
  m.images[1]=img;mat.baseTex=1;auto shared=registry.resolve(d,m,mat);
  check(page&&shared&&shared->offset==page->offset&&registry.pageCount()==1,"shared texture lease deduplicates alpha pages");
  auto first=registry.seal();
  check(first&&first->appendOnly&&first->texels==std::vector<uint32_t>{65535,0,65535,32896,16448},"base-level atlas has exact uploaded alpha");
  check(registry.begin(10,policy),"next resource view");
  check(registry.resolve(d,m,mat).has_value()&&registry.seal()==first,"unchanged resource view reuses immutable atlas identity");
  check(registry.begin(10,policy),"virtual alpha view");
  mat.baseTex=0;img.virtualFallbackMaxDimension=1;img.virtualFallbackPreserveAlpha=true;
  td.format=gfx::PixelFormat::R8;img.virtualAlphaMask=d.createTexture(td);
  check(!registry.resolve(d,m,mat),"VT alpha must match retained provenance");
  img.rayAlphaTexture=img.virtualAlphaMask;
  auto vt=registry.resolve(d,m,mat);
  check(vt&&page&&vt->offset==page->offset,"full-resolution virtual coverage, not colour fallback");
  img.virtualAlphaMask={};check(!registry.resolve(d,m,mat),"missing VT mask refused");
  registry.cancel();
  check(registry.begin(10,policy),"cancelled draft can retry");
  auto extra=registry.resolveCoverage(constant);
  check(extra&&extra->offset==5&&extra->width==1&&extra->height==1,"new texture appends compact page");
  registry.cancel();
  check(registry.begin(10,policy)&&registry.seal()==first,"cancelled capture does not publish atlas changes");
  check(registry.begin(10,policy),"streaming replacement view");
  extra=registry.resolveCoverage(constant);auto second=registry.seal();
  check(extra&&second&&first&&second!=first&&second->revision>first->revision&&
   second->texels.size()==6&&std::equal(first->texels.begin(),first->texels.end(),second->texels.begin()),
   "stream-in publishes new immutable atlas with exact old prefix");
  m.images[1].invalidateRayAlphaCoverage();mat.baseTex=1;
  check(registry.begin(10,policy)&&!registry.resolve(d,m,mat),"missing provenance after in-place invalidation refuses capture");
  registry.cancel();
  policy.mode=HybridAoResourceAlphaMode::AllMipsEnvelope;++policy.epoch;
  check(registry.begin(10,policy),"explicit mip policy epoch reset");
  auto envelope=registry.resolveCoverage(lease);auto third=registry.seal();
  check(envelope&&envelope->width==1&&envelope->height==1&&third&&third->texels.size()==2&&
   third->texels[1]==65280u,"all-mip policy conservatively envelopes mixed alpha");
  policy.maxTexels=1;++policy.epoch;
  check(registry.begin(10,policy)&&!registry.resolveCoverage(lease)&&registry.texelCount()==1,
   "bounded atlas admission refuses page without mutating registry");
  registry.reset();
 }
 check(modelAlphaCoverageBytes.load()==before,"coverage CPU lease accounting returns to baseline");
}
template<class Check>void appendAtlasRegression(Check&& check,gfx::Backend backend,bool spatial){
 RecordingDevice d(backend);HybridAoRegionalOwner owner;
 gfx::BufferDesc bd{};bd.type=gfx::BufferType::Storage;bd.size=3*60;
 const auto vb=d.createBuffer(bd);bd.size=12;const auto ib=d.createBuffer(bd);
 HybridAoGpuIndexedSource mask{};mask.vertices={vb,180};mask.indices={ib,12};
 mask.vertexCount=3;mask.indexCount=3;mask.storageBindable=true;
 mask.alpha.enabled=mask.alpha.certified=true;mask.alpha.width=mask.alpha.height=1;
 auto atlas=std::make_shared<HybridAoAlphaAtlas>();atlas->revision=1;atlas->certified=atlas->appendOnly=true;atlas->texels={65535};
 HybridAoGpuGeometrySnapshot v{};v.sourceId=7;v.arenaTriangles=8;v.arenaNodes=16;
 v.chunks={{10,1,1,1,{mask},1}};v.alphaAtlas=atlas;
 v.ordering=spatial?HybridAoGpuOrdering::Morton:HybridAoGpuOrdering::SourceOrder;
 auto& cert=v.certificate;cert.snapshotCertified=cert.opaqueTwoSided=cert.completeCoverage=cert.numericsCertified=cert.alphaCutoutCertified=true;
 auto tick=[&](uint64_t token,uint64_t done){
  d.fence=token;d.completed=done;v.submissionFence=token;cert.sceneToken=token;cert.geometryRevision=1;
  for(auto& c:v.chunks)for(auto& s:c.sources)s.submissionFence=token;
 };
 const uint64_t base=(8+16)*48+8*64+(spatial?8*4:0);
 const uint64_t scratch=spatial?64:0;
 const auto tree=hybridAoGpuTreeLayout(1);
 const uint64_t build=(spatial?hybridAoGpuMortonPlan(tree).buildWork+1:tree.work)+1+8;
 tick(1,0);auto first=owner.publish(d,v,1,base+scratch+4,build+1);
 check(first&&owner.stats().alphaAtlasUploads==1,"initial automatic atlas charges upload work");
 bd.size=32;const auto ray=d.createBuffer(bd),ev=d.createBuffer(bd);const auto trace=createHybridAoSoftwareTrace(d,false,true);
 if(first)check(dispatchHybridAoSoftwareTrace(d,trace,*first,{ray,32},{ev,32},1,0,.01f,first->visitWork()*first->maxVisits),
  "old atlas trace encoded before stream-in");
 const auto extend=[&](uint32_t value){
  auto next=std::make_shared<HybridAoAlphaAtlas>(*v.alphaAtlas);
  ++next->revision;next->texels.push_back(value);v.alphaAtlas=std::move(next);
 };
 v.chunks[0].sources.clear();extend(0);tick(2,0);
 const uint64_t peak=base+scratch+12;
 check(!owner.publish(d,v,2,peak-1,2)&&owner.status()==HybridAoPublicationStatus::BudgetExceeded,"old and new atlas charged at transient peak");
 check(!owner.publish(d,v,2,peak,1)&&owner.status()==HybridAoPublicationStatus::BudgetExceeded,"append upload respects work budget");
 auto second=owner.publish(d,v,2,peak,2);
 check(first&&second&&second->alphaTexels.handle!=first->alphaTexels.handle&&second->alphaTexelCount==2&&
  second->nodes.handle==first->nodes.handle&&second->triangles.handle==first->triangles.handle&&
  owner.stats().topReused&&owner.stats().builtChunks==0&&owner.stats().reusedChunks==1&&
  owner.stats().retiredAtlasBytes==4&&owner.stats().alphaAtlasUploads==1,"append atlas preserves in-flight BLAS and TLAS");
 if(second)check(dispatchHybridAoSoftwareTrace(d,trace,*second,{ray,32},{ev,32},1,0,.01f,second->visitWork()*second->maxVisits),
  "new atlas trace encoded while old atlas still live");
 extend(128u*257u);tick(3,0);
 auto third=owner.publish(d,v,3,base+scratch+24,3);
 check(third&&owner.stats().retiredAtlasBytes==12&&owner.stats().topReused,"third in-flight atlas generation");
 extend(42u*257u);tick(4,0);
 check(!owner.publish(d,v,4,base+scratch+40,4)&&owner.status()==HybridAoPublicationStatus::InFlight,
  "fourth in-flight atlas generation refused");
 tick(4,2);auto fourth=owner.publish(d,v,4,base+scratch+40,4);
 check(fourth&&owner.stats().retiredAtlasBytes==12&&owner.stats().topReused,"completed old atlas generations retire before append");
 auto corrupt=std::make_shared<HybridAoAlphaAtlas>(*v.alphaAtlas);++corrupt->revision;corrupt->texels[0]=0;corrupt->texels.push_back(1);
 v.alphaAtlas=corrupt;tick(5,2);
 check(!owner.publish(d,v,5,base+scratch+64,5)&&owner.status()==HybridAoPublicationStatus::InFlight,
  "changed old atlas prefix cannot reuse resident metadata");
 d.completed=4;owner.trimCompleted(base+16,4);
 check(owner.stats().retiredAtlasBytes==0,"completed old atlas storage released");
 owner.shutdownAfterGpuIdle();d.destroyCompute(trace);d.destroyBuffer(ray);d.destroyBuffer(ev);d.destroyBuffer(vb);d.destroyBuffer(ib);
 check(!owner.bytes()&&!d.badLifetime&&!d.badBindings,"atlas generation retirement and shutdown");
}

template<class Check>void alphaRegionalRegression(Check&& check,gfx::Backend backend,bool spatial,bool instanced){
 RecordingDevice d(backend);HybridAoRegionalOwner owner;
 gfx::BufferDesc bd{};bd.type=gfx::BufferType::Storage;bd.size=3*60;
 auto vb=d.createBuffer(bd);bd.size=3*4;auto ib=d.createBuffer(bd);
 HybridAoGpuIndexedSource plain{};plain.vertices={vb,3*60};plain.indices={ib,3*4};
 plain.vertexCount=3;plain.indexCount=3;plain.storageBindable=true;
 HybridAoGpuIndexedSource mask=plain;mask.alpha.enabled=mask.alpha.certified=true;
 mask.alpha.width=mask.alpha.height=2;mask.alpha.vertexAlphaWord=12;
 auto atlas=std::make_shared<HybridAoAlphaAtlas>();atlas->revision=1;atlas->certified=true;
 atlas->texels={0,65535,0,65535};
 HybridAoGpuGeometrySnapshot v{};v.sourceId=17;v.arenaTriangles=8;v.arenaNodes=16;
 v.chunks={{10,1,1,1,{plain},1},{20,1,2,1,{mask},1}};
 v.ordering=spatial?HybridAoGpuOrdering::Morton:HybridAoGpuOrdering::SourceOrder;
 v.alphaAtlas=atlas;v.certificate.alphaCutoutCertified=true;
 v.certificate.snapshotCertified=v.certificate.opaqueTwoSided=v.certificate.completeCoverage=v.certificate.numericsCertified=true;
 if(instanced){
  v.arenaInstances=4;v.instances.resize(2);v.instances[0].id=100;v.instances[0].geometryId=10;
  v.instances[1].id=200;v.instances[1].geometryId=20;
 }
 auto tick=[&](uint64_t revision,uint64_t token,uint64_t fence,uint64_t completed){
  d.fence=fence;d.completed=completed;v.submissionFence=fence;
  v.certificate.sceneToken=token;v.certificate.geometryRevision=revision;
  for(auto& c:v.chunks)for(auto& s:c.sources)s.submissionFence=fence;
 };
 const uint64_t persistent=(uint64_t(v.arenaTriangles)+v.arenaNodes)*48+uint64_t(v.arenaInstances)*64+
  (spatial?uint64_t(v.arenaTriangles)*4:0)+hybridAoAlphaBytes(v.arenaTriangles,4);
 const uint64_t memory=persistent+(spatial?64:0);
 const auto tree=hybridAoGpuTreeLayout(1);
 const auto plan=hybridAoGpuMortonPlan(tree);
 const uint64_t build=(spatial?plan.buildWork+1:tree.work)+1,top=instanced?66:2;
 const uint64_t work=2*build+8+top;
 tick(1,1,1,0);
 v.certificate.alphaCutoutCertified=false;
 check(!owner.publish(d,v,1,memory,work)&&!owner.bytes(),"cutout atlas requires explicit certificate");
 v.certificate.alphaCutoutCertified=true;v.chunks[1].sources[0].alpha.offset=1;
 check(!owner.publish(d,v,1,memory,work)&&!owner.bytes(),"cutout page extent validation");
 v.chunks[1].sources[0].alpha.offset=0;
 check(!owner.publish(d,v,1,memory-1,work)&&!owner.bytes(),"cutout metadata and atlas memory admission");
 check(!owner.publish(d,v,1,memory,work-1)&&!owner.bytes(),"cutout gather work admission");
 auto first=owner.publish(d,v,1,memory,work);
 check(first&&first->cutout()&&first->instanced()==instanced&&first->alphaTexelCount==4&&
  owner.stats().alphaBytes==hybridAoAlphaBytes(8,4)&&owner.stats().activeAlphaTriangles==1&&
  d.alphaGathers.size()==1&&owner.bytes()==memory,"mixed opaque and alpha region published");
 if(!d.alphaGathers.empty()){
  const auto& g=d.alphaGathers.back();
  check(g.alphaFlags[2]==1&&g.geometry.counts[1]==(spatial?0u:1u)&&g.alphaRange[3]==6&&g.alphaFlags[1]==12,
   "source-ordinal metadata remains absolute even with zero-offset Morton scratch");
 }
 bd.size=32;auto ray=d.createBuffer(bd),evidence=d.createBuffer(bd);
 auto trace=createHybridAoSoftwareTrace(d,instanced,true);
 if(first){
  const auto rayWork=first->visitWork()*first->maxVisits;
  check(!dispatchHybridAoSoftwareTrace(d,trace,*first,{ray,32},{evidence,32},1,0,0.01f,rayWork-1),"cutout ray work admission");
  check(dispatchHybridAoSoftwareTrace(d,trace,*first,{ray,32},{evidence,32},1,0,0.01f,rayWork)&&
   !d.traceParams.empty()&&d.traceParams.back().traversal[2]==4&&d.traceParams.back().traversal[3]==(instanced?7u:6u),
   "cutout trace binds metadata and atlas with correct scene domain");
 }
 tick(1,2,2,1);
 v.chunks[1].sources[0].alpha.cutoff=.7f;
 check(!owner.publish(d,v,2,memory,work),"same geometry revision cannot change cutout material");
 v.chunks[1].geometryRevision=2;v.chunks[0].sources.clear();tick(2,2,2,1);
 auto updated=owner.publish(d,v,2,memory,work);
 check(updated&&owner.stats().builtChunks==1&&owner.stats().reusedChunks==1&&d.alphaGathers.size()==2&&
  d.alphaGathers.back().alphaControl[1]==.7f&&owner.stats().activeAlphaTriangles==1,
  "changed cutoff revision regenerates only its BLAS metadata");
 v.chunks[1].sources.clear();tick(2,3,3,1);
 check(bool(owner.publish(d,v,3,memory,0))&&owner.stats().topReused&&owner.stats().activeAlphaTriangles==1,
  "cached cutout region reuses immutable metadata without source buffers");
 auto nextAtlas=std::make_shared<HybridAoAlphaAtlas>(*atlas);nextAtlas->revision=2;nextAtlas->texels[0]=65535;
 v.alphaAtlas=nextAtlas;tick(3,4,4,2);
 check(!owner.publish(d,v,4,memory,work)&&owner.status()==HybridAoPublicationStatus::InFlight,
  "atlas replacement cannot invalidate old in-flight cutout BLAS");
 tick(3,5,5,3);
 check(!owner.publish(d,v,5,memory,work),"new atlas generation requires current source descriptors");
 v.chunks[0].sources={plain};v.chunks[1].sources={mask};v.chunks[1].geometryRevision=3;
 tick(3,5,5,3);
 check(bool(owner.publish(d,v,5,memory,work))&&owner.stats().builtChunks==2,
  "new atlas builds fresh arena after previous readers complete");
 d.completed=5;owner.shutdownAfterGpuIdle();d.destroyCompute(trace);
 d.destroyBuffer(ray);d.destroyBuffer(evidence);d.destroyBuffer(vb);d.destroyBuffer(ib);
 check(!owner.bytes()&&!d.badLifetime&&!d.badBindings,"cutout atlas and metadata retired safely");
}

template<class Check>void transmissionRegionalRegression(Check&& check,gfx::Backend backend,bool spatial,bool instanced){
 RecordingDevice d(backend);HybridAoRegionalOwner owner;
 gfx::BufferDesc bd{};bd.type=gfx::BufferType::Storage;bd.size=3*60;
 auto vb=d.createBuffer(bd);bd.size=12;auto ib=d.createBuffer(bd);
 HybridAoGpuIndexedSource plain{};plain.vertices={vb,180};plain.indices={ib,12};
 plain.vertexCount=3;plain.indexCount=3;plain.storageBindable=true;
 HybridAoGpuIndexedSource mask=plain;mask.alpha.enabled=mask.alpha.certified=true;
 mask.alpha.width=mask.alpha.height=1;
 auto layer=mask;layer.alpha.flags=kHybridAoAlphaFractional;layer.alpha.cutoff=0;layer.alpha.factor=.25f;
 auto atlas=std::make_shared<HybridAoAlphaAtlas>();atlas->revision=1;atlas->certified=true;atlas->texels={65535};
 HybridAoGpuGeometrySnapshot v{};v.sourceId=17;v.arenaTriangles=12;v.arenaNodes=24;
 v.chunks={{10,1,1,1,{plain},1},{20,1,2,1,{mask},1},{30,1,3,1,{layer},1}};
 v.ordering=spatial?HybridAoGpuOrdering::Morton:HybridAoGpuOrdering::SourceOrder;
 v.alphaAtlas=atlas;auto& cert=v.certificate;cert.alphaCutoutCertified=true;
 cert.snapshotCertified=cert.opaqueTwoSided=cert.completeCoverage=cert.numericsCertified=true;
 if(instanced){
  v.arenaInstances=8;
  for(uint32_t i=0;i<4;++i){
   HybridAoGpuInstance inst{};inst.id=i+1;inst.geometryId=i<2?10+10*i:30;
   inst.world[12]=float(i)*2;v.instances.push_back(inst);
  }
 }
 auto tick=[&](uint64_t token,uint64_t completed){
  d.fence=token;d.completed=completed;v.submissionFence=token;cert.sceneToken=token;cert.geometryRevision=1;
  for(auto& c:v.chunks)for(auto& s:c.sources)s.submissionFence=token;
 };
 const uint64_t memory=(uint64_t(v.arenaTriangles)+v.arenaNodes)*48+uint64_t(v.arenaInstances)*64+
  (spatial?uint64_t(v.arenaTriangles)*4+64:0)+hybridAoAlphaBytes(v.arenaTriangles,1);
 const auto tree=hybridAoGpuTreeLayout(1);
 const uint64_t build=(spatial?hybridAoGpuMortonPlan(tree).buildWork+1:tree.work)+1;
 const uint64_t top=instanced?134:4,work=3*build+16+top;
 tick(1,0);
 check(!owner.publish(d,v,1,memory,work)&&!owner.bytes(),"fractional source refused by binary certificate");
 cert.transmissionCertified=true;cert.transmissionTolerance=-1;
 check(!owner.publish(d,v,1,memory,work)&&!owner.bytes(),"invalid transmission tolerance refused");
 cert.transmissionTolerance=.03f;v.chunks.back().sources[0].alpha.cutoff=.5f;
 check(!owner.publish(d,v,1,memory,work)&&!owner.bytes(),"fractional mode cannot carry binary cutoff");
 v.chunks.back().sources[0].alpha.cutoff=0;
 check(!owner.publish(d,v,1,memory-1,work)&&!owner.bytes(),"fractional scene obeys existing metadata memory budget");
 check(!owner.publish(d,v,1,memory,work-1)&&!owner.bytes(),"fractional scene obeys existing gather budget");
 auto first=owner.publish(d,v,1,memory,work);
 check(first&&first->transmission()&&first->instanced()==instanced&&
  first->visitWork()==kHybridAoTransmissionVisitWork&&owner.stats().activeTransmissionTriangles==1&&
  owner.stats().activeAlphaTriangles==2&&owner.bytes()==memory&&d.alphaGathers.size()==2&&
  d.alphaGathers.back().alphaFlags[0]==kHybridAoAlphaFractional,"mixed binary and fractional scene publishes");
 bd.size=32;auto ray=d.createBuffer(bd),evidence=d.createBuffer(bd),ao=d.createBuffer(bd);
 bd.size=16;auto ranges=d.createBuffer(bd);
 const auto trace=createHybridAoSoftwareTrace(d,instanced,true,true),resolve=createHybridAoWeighted(d);
 if(first){
  const uint64_t rayWork=first->visitWork()*first->maxVisits;
  check(!dispatchHybridAoSoftwareTrace(d,trace,*first,{ray,32},{evidence,32},1,0,.01f,rayWork-1),"fractional traversal budget");
  check(dispatchHybridAoSoftwareTrace(d,trace,*first,{ray,32},{evidence,32},1,0,.01f,rayWork)&&
   !d.traceParams.empty()&&d.traceParams.back().traversal[3]==(instanced?9u:8u)&&
   d.traceParams.back().transmissionSettings[0]==.03f,"fractional traversal domain and tolerance");
  const uint32_t counts[]={1,1,1,1};
  check(dispatchHybridAoWeighted(d,resolve,{evidence,32},{ray,32},{ranges,16},{ao,32},counts,1)&&
   !d.weightedParams.empty()&&d.weightedParams.back()[3]==1,"fractional weighted resolve mode");
 }
 for(auto& c:v.chunks)c.sources.clear();
 tick(2,0);cert.transmissionCertified=false;
 check(!owner.publish(d,v,2,memory,0),"cached fractional geometry cannot downgrade to binary");
 cert.transmissionCertified=true;
 auto reused=owner.publish(d,v,2,memory,0);
 check(first&&reused&&reused->revision==first->revision&&owner.stats().topReused&&
  owner.stats().activeTransmissionTriangles==1,"immutable fractional BLAS and TLAS reused");
 tick(3,2);cert.transmissionTolerance=.04f;
 auto changed=owner.publish(d,v,3,memory,top);
 check(reused&&changed&&changed->revision!=reused->revision&&owner.stats().builtChunks==0,
  "changed tolerance invalidates temporal revision without rebuilding BLAS");
 d.completed=3;owner.shutdownAfterGpuIdle();d.destroyCompute(trace);d.destroyCompute(resolve);
 for(auto h:{ray,evidence,ao,ranges,vb,ib})d.destroyBuffer(h);
 check(!owner.bytes()&&!d.badLifetime&&!d.badBindings,"fractional scene fence retirement");
}

template<class Check>void qualityRegression(Check&& check,gfx::Backend backend){
 RecordingDevice d(backend);HybridAoRegionalOwner owner;
 constexpr uint32_t n=17;
 const auto tree=hybridAoGpuTreeLayout(n);
 const auto plan=hybridAoGpuMortonPlan(tree);
 const float samples=float(tree.leaves-1);
 HybridAoGpuQualitySample good{0.9f,0.05f,samples,1},bad{1.6f,0.45f,samples,1};
 HybridAoGpuQualityPolicy policy{};policy.enabled=true;policy.minRefits=1;
 HybridAoGpuQualityState state{good,bad};
 check(policy.valid()&&state.wantsRebuild(policy,1)&&!state.wantsRebuild(policy,0),"quality growth threshold and minimum refits");
 state.latest=good;check(!state.wantsRebuild(policy,8),"stable quality does not rebuild");
 state.latest=bad;state.latest.samples=0;check(!state.wantsRebuild(policy,8),"invalid sample cannot request rebuild");
 state.latest=bad;policy.costGrowth=1.99f;
 check(state.wantsRebuild(policy,1),"sibling overlap independently triggers rebuild");
 policy.costGrowth=1.35f;
 gfx::BufferDesc desc{};desc.type=gfx::BufferType::Storage;desc.size=n*3*12;
 auto vb=d.createBuffer(desc);desc.size=n*3*4;auto ib=d.createBuffer(desc);
 HybridAoGpuIndexedSource src{};src.vertices={vb,n*3*12};src.indices={ib,n*3*4};
 src.vertexStrideWords=3;src.vertexCount=n*3;src.indexCount=n*3;src.storageBindable=true;
 HybridAoGpuGeometrySnapshot v{};v.sourceId=7;v.arenaTriangles=2*n;v.arenaNodes=2*tree.nodes;
 v.chunks={{10,1,1,n,{src},11}};v.ordering=HybridAoGpuOrdering::Morton;v.maxRefits=8;v.quality=policy;
 v.certificate.snapshotCertified=v.certificate.opaqueTwoSided=v.certificate.completeCoverage=v.certificate.numericsCertified=true;
 auto tick=[&](uint64_t revision,uint64_t token,uint64_t fence,uint64_t completed){
  d.fence=fence;d.completed=completed;v.submissionFence=fence;
  v.certificate.sceneToken=token;v.certificate.geometryRevision=revision;
  v.chunks[0].geometryRevision=revision;
  for(auto& s:v.chunks[0].sources)s.submissionFence=fence;
 };
 const uint64_t persistent=(uint64_t(v.arenaTriangles)+v.arenaNodes)*48+uint64_t(v.arenaTriangles)*4;
 const uint64_t memory=persistent+n*64ull+1536;
 const uint64_t build=plan.buildWork+n+1,refit=plan.refitWork+1,probe=hybridAoQualityWork(tree.leaves-1);
 tick(1,1,1,0);
 auto first=owner.publish(d,v,1,memory,build+probe);
 check(first&&owner.stats().qualityProbed==1&&owner.stats().qualityReceived==0&&
  owner.stats().logicalWork==build+probe&&owner.stats().qualityBytes==512&&d.qualityReads.size()==1,
  "full sort queues a bounded asynchronous quality baseline");
 check(!d.deliverQuality(1,good),"readback cannot be delivered before completion");
 tick(2,2,2,1);check(d.deliverQuality(1,good),"completed baseline delivered");
 check(bool(owner.publish(d,v,2,memory,refit+probe))&&owner.stats().qualityReceived==1&&
  owner.stats().refittedChunks==1&&owner.stats().qualityProbed==1,"refit queues quality sample without waiting");
 tick(3,3,3,2);check(d.deliverQuality(2,bad),"completed degraded refit delivered");
 check(bool(owner.publish(d,v,3,memory,refit))&&owner.stats().qualityDeferred==1&&
  owner.stats().refittedChunks==1&&owner.stats().qualityRebuilt==0&&owner.stats().qualityProbed==0&&
  owner.stats().logicalWork==refit,"advisory rebuild deferred by work budget, no mandatory refit lost");
 tick(4,4,4,3);
 check(bool(owner.publish(d,v,4,memory,build+probe))&&owner.stats().qualityRebuilt==1&&
  owner.stats().mortonRebuiltChunks==1&&owner.stats().qualityProbed==1,"deferred rebuild runs when budget is available");
 tick(5,5,5,4);check(d.deliverQuality(4,good),"new sort baseline delivered");
 check(bool(owner.publish(d,v,5,memory,refit+probe))&&owner.stats().refittedChunks==1&&
  owner.stats().qualityRebuilt==0&&owner.stats().qualityProbed==1,"fresh sort resets degradation history");
 tick(6,6,6,5);
 check(bool(owner.publish(d,v,6,memory,refit))&&owner.stats().refittedChunks==1,
  "missing callback never blocks the next refit");
 tick(7,7,7,6);check(d.deliverQuality(5,bad),"late previous refit sample delivered");
 check(bool(owner.publish(d,v,7,memory,refit+probe))&&owner.stats().qualityStale==1&&
  owner.stats().refittedChunks==1&&owner.stats().qualityRebuilt==0,"stale revision cannot trigger a new sort");
 tick(8,8,8,7);check(d.deliverQuality(7,bad,true),"malformed feedback delivered");
 check(bool(owner.publish(d,v,8,memory,refit+probe))&&owner.stats().qualityInvalid==1&&
  owner.stats().refittedChunks==1,"malformed feedback falls back to normal refit policy");
 tick(9,9,9,8);check(d.deliverQuality(8,good),"recovered quality delivered");
 d.acceptQualityReadback=false;
 check(bool(owner.publish(d,v,9,memory,refit+probe))&&owner.stats().refittedChunks==1&&
  owner.stats().qualityProbed==0,"unsupported async readback does not suppress valid geometry");
 tick(9,10,10,9);v.chunks[0].sources.clear();
 const auto dispatched=d.qualityDispatches.size();
 check(bool(owner.publish(d,v,10,persistent,0))&&owner.stats().qualityBytes==0&&
  owner.stats().topReused&&d.qualityDispatches.size()==dispatched,"static reuse trims completed feedback and scratch");
 d.completed=10;owner.shutdownAfterGpuIdle();d.destroyBuffer(vb);d.destroyBuffer(ib);
 check(!owner.bytes()&&!d.badLifetime&&!d.badBindings,"quality resources retired after completion");
}

template<class Check>void regionalMortonRegression(Check&& check,gfx::Backend backend){
 RecordingDevice d(backend);HybridAoRegionalOwner owner;
 constexpr uint32_t n=17;
 const auto tree=hybridAoGpuTreeLayout(n);
 const auto plan=hybridAoGpuMortonPlan(tree);
 gfx::BufferDesc desc{};desc.type=gfx::BufferType::Storage;desc.size=n*3*12;
 auto vb=d.createBuffer(desc);desc.size=n*3*4;auto ib=d.createBuffer(desc);
 HybridAoGpuIndexedSource src{};src.vertices={vb,n*3*12};src.indices={ib,n*3*4};
 src.vertexStrideWords=3;src.vertexCount=n*3;src.indexCount=n*3;src.storageBindable=true;
 HybridAoGpuGeometrySnapshot v{};v.sourceId=7;v.arenaTriangles=3*n;v.arenaNodes=3*tree.nodes+3;
 v.chunks={{10,1,1,n,{src},11},{20,1,2,n,{src},21}};
 v.ordering=HybridAoGpuOrdering::Morton;v.maxRefits=1;
 v.certificate.snapshotCertified=v.certificate.opaqueTwoSided=v.certificate.completeCoverage=v.certificate.numericsCertified=true;
 auto tick=[&](uint64_t revision,uint64_t token,uint64_t fence,uint64_t completed){
  d.fence=fence;d.completed=completed;v.submissionFence=fence;
  v.certificate.sceneToken=token;v.certificate.geometryRevision=revision;
  for(auto& c:v.chunks)for(auto& s:c.sources)s.submissionFence=fence;
 };
 const uint64_t baseBytes=(uint64_t(v.arenaTriangles)+v.arenaNodes)*48;
 const uint64_t persistent=baseBytes+uint64_t(v.arenaTriangles)*4;
 const uint64_t minimum=persistent+uint64_t(n)*64,budget=persistent+2ull*n*64;
 const uint64_t build=plan.buildWork+n+1,refit=plan.refitWork+1;
 tick(1,1,1,0);
 check(!owner.publish(d,v,1,minimum-1,2*build+2)&&!owner.bytes(),"regional Morton memory includes compact permutation and peak dirty scratch");
 check(!owner.publish(d,v,1,budget,2*build+1)&&!owner.bytes(),"regional Morton work admitted before allocation");
 auto first=owner.publish(d,v,1,budget,2*build+2);
 check(first&&owner.stats().mortonRebuiltChunks==2&&owner.stats().refittedChunks==0&&
  owner.stats().mergeRounds==2*plan.mergeRounds&&owner.stats().permutationBytes==uint64_t(v.arenaTriangles)*4&&
  owner.stats().scratchBytes==uint64_t(n)*64&&owner.stats().scratchSlots==1&&owner.stats().peakDirtyTriangles==n&&
  owner.bytes()==minimum&&d.gatherOffsets==std::vector<uint32_t>{0,0},"two regional builds share one scratch allocation");
 const size_t passes=plan.mergeRounds+3;
 bool offsets=d.mortonDispatches.size()==2*passes;
 for(size_t chunk=0;offsets&&chunk<2;++chunk){
  const auto base=uint32_t(chunk)*n,root=uint32_t(chunk)*tree.nodes;
  const auto& keys=d.mortonDispatches[chunk*passes];
  offsets=keys.pass=="AO Morton keys"&&keys.params.offsets[0]==0&&keys.params.offsets[1]==root&&keys.params.offsets[2]==0;
  for(size_t i=1;offsets&&i<=plan.mergeRounds;++i){
   const auto& merge=d.mortonDispatches[chunk*passes+i];
   offsets=merge.pass=="AO Morton merge"&&merge.params.offsets[0]==0&&merge.params.offsets[1]==0;
  }
  const auto& compact=d.mortonDispatches[(chunk+1)*passes-2];
  const auto& scatter=d.mortonDispatches[(chunk+1)*passes-1];
  offsets=offsets&&compact.pass=="AO Morton compact permutation"&&compact.params.offsets[0]==0&&
   compact.params.offsets[1]==base&&scatter.pass=="AO Morton ordinal scatter"&&scatter.params.offsets[0]==0&&
   scatter.params.offsets[1]==base&&scatter.params.offsets[2]==base&&compact.bindings[1]==scatter.bindings[1]&&
   keys.bindings[0]==d.mortonDispatches[0].bindings[0]&&keys.bindings[2]==d.mortonDispatches[0].bindings[2];
 }
 check(offsets,"Morton scratch shared at zero; compact/scatter use selected persistent BLAS range");
 v.chunks[0].sources.clear();v.chunks[1].sources.clear();tick(1,2,2,0);
 auto reused=owner.publish(d,v,2,budget,0);
 check(first&&reused&&first->revision==reused->revision&&owner.stats().topReused&&
  d.mortonDispatches.size()==2*passes,"static Morton region reuses geometry and TLAS");
 v.chunks[1].geometryRevision=2;v.chunks[1].sources={src};tick(2,3,3,0);
 check(!owner.publish(d,v,3,budget,refit+2)&&owner.status()==HybridAoPublicationStatus::BudgetExceeded,
  "in-flight BLAS cannot be refitted");
 auto newer=owner.publish(d,v,3,budget,build+2);
 check(newer&&owner.stats().mortonRebuiltChunks==1&&owner.stats().refittedChunks==0&&
  owner.stats().reusedChunks==1&&d.gatherOffsets.back()==0&&owner.stats().occupiedTriangles==3*n&&
  owner.stats().scratchSlots==2&&owner.bytes()==budget&&
  d.mortonDispatches[2*passes].bindings[0]!=d.mortonDispatches[0].bindings[0],
  "busy Morton generation gets a disjoint range");
 v.chunks[1].geometryRevision=3;tick(3,4,4,2);
 const auto before=d.mortonDispatches.size();
 auto moved=owner.publish(d,v,4,budget,refit+2);
 check(moved&&owner.stats().refittedChunks==1&&owner.stats().mortonRebuiltChunks==0&&
  owner.stats().mergeRounds==0&&d.gatherOffsets.back()==0&&d.mortonDispatches.size()==before+1&&
  d.mortonDispatches.back().pass=="AO Morton ordinal scatter"&&d.mortonDispatches.back().params.offsets[1]==n,"completed topology refit reuses its permutation");
 // Both selected refit ranges must be protected before either update starts.
 v.chunks[0].geometryRevision=2;v.chunks[0].sources={src};
 v.chunks[1].geometryRevision=4;tick(4,5,5,4);
 owner.trimCompleted(persistent,d.completed);
 check(owner.bytes()==persistent&&owner.stats().scratchBytes==0,"completed sort scratch can retire while BLAS stays cached");
 check(bool(owner.publish(d,v,5,persistent+48ull*n,2*refit+2))&&owner.stats().refittedChunks==2&&
  owner.stats().scratchBytes==48ull*n&&owner.stats().scratchSlots==1&&
  owner.stats().mergeRounds==0&&owner.stats().mortonRebuiltChunks==0,
  "multiple dirty chunks independently refit without evicting their candidates");
 v.chunks[0].sources.clear();v.chunks[1].geometryRevision=5;tick(5,6,6,5);
 check(!owner.publish(d,v,6,budget,refit+2)&&owner.status()==HybridAoPublicationStatus::BudgetExceeded,
  "per-generation refit cap requires a new sort");
 check(bool(owner.publish(d,v,6,budget,build+2))&&owner.stats().mortonRebuiltChunks==1,
  "refit cap triggers independent rebuild");
 v.chunks[1].geometryRevision=6;v.chunks[1].topologyRevision=22;tick(6,7,7,6);
 check(!owner.publish(d,v,7,budget,refit+2)&&owner.status()==HybridAoPublicationStatus::BudgetExceeded,
  "topology change cannot reuse saved ordinals");
 check(bool(owner.publish(d,v,7,budget,build+2))&&owner.stats().mortonRebuiltChunks==1,
  "changed chunk topology sorted again");
 v.chunks[1].geometryRevision=7;tick(7,8,8,7);d.failNext=true;
 check(!owner.publish(d,v,8,budget,refit+2)&&owner.status()==HybridAoPublicationStatus::UploadFailed,
  "partial in-place refit never publishes");
 v.chunks[1].sources.clear();
 check(!owner.publish(d,v,8,budget,0),"failed revision is not cached ready");
 v.ordering=HybridAoGpuOrdering::SourceOrder;tick(8,9,9,7);
 check(!owner.publish(d,v,9,budget,2*tree.work+4)&&owner.status()==HybridAoPublicationStatus::InFlight,
  "ordering change cannot release in-flight sort buffers");
 d.completed=8;v.chunks[0].sources={src};v.chunks[1].sources={src};tick(8,10,9,8);
 check(bool(owner.publish(d,v,10,baseBytes,2*(tree.work+1)+2))&&owner.bytes()==baseBytes&&
  owner.stats().mortonBytes==0,"completed arena switches back to source order without extra sort storage");
 d.completed=d.fence;owner.shutdownAfterGpuIdle();d.destroyBuffer(vb);d.destroyBuffer(ib);
 check(!owner.bytes()&&!d.badBindings&&!d.badLifetime,"regional Morton arena retired safely");
}

template<class Check>void instanceRegression(Check&& check,gfx::Backend backend,bool spatial=false){
 RecordingDevice d(backend);HybridAoRegionalOwner owner;
 constexpr uint32_t n=4;
 const auto tree=hybridAoGpuTreeLayout(n);
 gfx::BufferDesc desc{};desc.type=gfx::BufferType::Storage;desc.size=n*3*12;
 auto vb=d.createBuffer(desc);desc.size=n*3*4;auto ib=d.createBuffer(desc);
 HybridAoGpuIndexedSource src{};src.vertices={vb,n*3*12};src.indices={ib,n*3*4};
 src.vertexStrideWords=3;src.vertexCount=n*3;src.indexCount=n*3;src.storageBindable=true;
 HybridAoGpuGeometrySnapshot v{};v.sourceId=7;v.arenaTriangles=8;v.arenaNodes=10;v.arenaInstances=4;
 v.chunks={{10,1,1,n,{src},1}};
 v.ordering=spatial?HybridAoGpuOrdering::Morton:HybridAoGpuOrdering::SourceOrder;
 v.instances.resize(2);v.instances[0].id=100;v.instances[1].id=200;
 for(auto& inst:v.instances)inst.geometryId=10;
 v.instances[1].world[12]=12;
 v.certificate.snapshotCertified=v.certificate.opaqueTwoSided=v.certificate.completeCoverage=v.certificate.numericsCertified=true;
 auto tick=[&](uint64_t revision,uint64_t token,uint64_t fence,uint64_t completed){
  d.fence=fence;d.completed=completed;v.submissionFence=fence;
  v.certificate.sceneToken=token;v.certificate.geometryRevision=revision;
  for(auto& c:v.chunks)for(auto& s:c.sources)s.submissionFence=fence;
 };
 const uint64_t budget=(8+10)*48+4*64+(spatial?8*4+n*64:0);
 const uint64_t transformWork=66,fullWork=(spatial?hybridAoGpuMortonPlan(tree).buildWork+n:tree.work)+1+transformWork;
 tick(1,1,1,0);
 check(!owner.publish(d,v,1,budget-1,fullWork)&&!owner.bytes(),"instance arena memory budget");
 check(!owner.publish(d,v,1,budget,fullWork-1)&&!owner.bytes(),"instance build work budget");
 auto first=owner.publish(d,v,1,budget,fullWork);
 check(first&&first->instanced()&&first->instanceCount==4&&first->rootIndex==3&&
  owner.stats().activeTriangles==4&&owner.stats().activeInstances==2&&owner.stats().builtChunks==1&&
  owner.stats().occupiedInstances==2&&d.gatherOffsets.size()==1,"two instances share one local BLAS");
 check(d.instanceRows.size()==2&&d.instanceRows[0].addresses[1]==d.instanceRows[1].addresses[1]&&
  d.instanceRows[0].addresses[0]!=d.instanceRows[1].addresses[0],"distinct leaves reference identical BLAS root");
 const auto dispatches=d.dispatches.size();
 v.chunks[0].sources.clear();tick(1,2,2,0);
 auto reused=owner.publish(d,v,2,budget,0);
 check(first&&reused&&reused->revision==first->revision&&owner.stats().topReused&&
  d.dispatches.size()==dispatches,"unchanged instance set reuses TLAS");
 v.instances[1].world[12]=14;tick(2,3,3,0);
 auto moved=owner.publish(d,v,3,budget,transformWork);
 check(first&&moved&&moved->triangles.handle==first->triangles.handle&&moved->rootIndex!=first->rootIndex&&
  owner.stats().builtChunks==0&&owner.stats().reusedChunks==1&&owner.stats().occupiedInstances==4&&
  d.gatherOffsets.size()==1,"transform-only change creates TLAS without gathering triangles");
 desc.size=32;auto ray=d.createBuffer(desc),evidence=d.createBuffer(desc);
 auto trace=createHybridAoSoftwareTrace(d,true);
 if(moved){
  const auto work=moved->visitWork()*moved->maxVisits;
  check(!dispatchHybridAoSoftwareTrace(d,trace,*moved,{ray,32},{evidence,32},1,0,0.01f,work-1),"instance trace budget");
  check(dispatchHybridAoSoftwareTrace(d,trace,*moved,{ray,32},{evidence,32},1,0,0.01f,work)&&
    !d.traceParams.empty()&&d.traceParams.back().traversal[0]==moved->rootIndex&&
    d.traceParams.back().traversal[1]==moved->instanceCount,"instance trace binds record arena and root");
 }
 v.origin[0]=10;tick(3,4,4,0);
 check(!owner.publish(d,v,4,budget,transformWork)&&owner.status()==HybridAoPublicationStatus::InFlight,
  "in-flight instance ranges cannot be overwritten");
 tick(3,5,5,2);
 auto rebased=owner.publish(d,v,5,budget,transformWork);
 check(first&&rebased&&rebased->rootIndex==first->rootIndex&&d.gatherOffsets.size()==1&&
  owner.stats().builtChunks==0&&owner.stats().reusedChunks==1,"rebase recycles completed TLAS without rebuilding local BLAS");
 v.chunks[0].geometryRevision=2;v.chunks[0].sources={src};tick(4,6,6,3);
 auto changed=owner.publish(d,v,6,budget,fullWork);
 check(changed&&owner.stats().builtChunks==1&&d.gatherOffsets.size()==2&&
  owner.stats().occupiedTriangles==8&&d.instanceRows.size()>=2&&
  d.instanceRows[d.instanceRows.size()-2].addresses[1]==d.instanceRows.back().addresses[1],
  "updated shared geometry built once while older BLAS remains pinned");
 v.chunks[0].sources.clear();tick(5,7,7,6);
 const auto before=d.dispatches.size();
 auto saved=v.instances[0].world;v.instances[0].world[0]=0;
 check(!owner.publish(d,v,7,budget,transformWork)&&d.dispatches.size()==before,"singular transform rejected before GPU writes");
 v.instances[0].world=saved;
 v.instances[1].geometryId=99;
 check(!owner.publish(d,v,7,budget,transformWork),"missing shared BLAS identity rejected");
 v.instances[1].geometryId=10;
 v.instances[1].id=100;
 check(!owner.publish(d,v,7,budget,transformWork),"duplicate instance identity rejected");
 v.instances[1].id=200;v.instances[1].world[13]=2;
 d.failNext=true;
 check(!owner.publish(d,v,7,budget,transformWork)&&owner.status()==HybridAoPublicationStatus::UploadFailed,
  "partial instance leaf generation cannot publish");
 check(!owner.canShutdown(d.fence),"failed TLAS generation remains pinned");
 d.completed=d.fence;owner.shutdownAfterGpuIdle();d.destroyCompute(trace);
 d.destroyBuffer(ray);d.destroyBuffer(evidence);d.destroyBuffer(vb);d.destroyBuffer(ib);
 check(!owner.bytes()&&!d.badLifetime&&!d.badBindings,"shared BLAS and instance records retire safely");
}
template<class Check>void affineRegression(Check&& check){
 const float origin[3]{100,200,300};
 const std::array<float,16> world{-2,0.25f,0,0, 0.5f,3,0.1f,0, 0,0.2f,0.75f,0, 105,207,311,1};
 auto row=hybridAoPrepareInstance(world,origin);
 check(bool(row),"nonuniform mirrored shear affine accepted");
 if(row){
  const float p[3]{1.5f,-3,4},d[3]{0.2f,0.7f,-0.5f};
  for(float t:{0.f,1.f,17.f}){
   double q[3]{},r[3]{};
   for(unsigned i=0;i<3;++i){
    q[i]=row->forward[i][3];
    for(unsigned j=0;j<3;++j)q[i]+=double(row->forward[i][j])*(p[j]+t*d[j]);
   }
   for(unsigned i=0;i<3;++i){
    r[i]=row->record.inverse[i][3];
    for(unsigned j=0;j<3;++j)r[i]+=double(row->record.inverse[i][j])*q[j];
   }
   bool ok=true;for(unsigned i=0;i<3;++i)ok=ok&&std::abs(r[i]-(p[i]+t*d[i]))<1e-4;
   check(ok,"affine inverse preserves ray parameter");
  }
 }
 auto singular=world;singular[0]=singular[1]=singular[2]=0;
 check(!hybridAoPrepareInstance(singular,origin),"singular affine refused");
 auto perspective=world;perspective[3]=0.5f;
 check(!hybridAoPrepareInstance(perspective,origin),"non-affine transform refused");
 auto extreme=world;extreme[0]=1000;
 check(!hybridAoPrepareInstance(extreme,origin),"unbounded scale refused");
}

template<class Check>void automaticCaptureRegression(Check&& check,gfx::Backend backend){
 using namespace aiverse::render;
 RecordingDevice d(backend);HybridAoRendererCapture capture;HybridAoRegionalOwner owner;
 gfx::BufferDesc bd{};bd.type=gfx::BufferType::Vertex;bd.size=3*sizeof(ModelVertex);
 auto vb=d.createBuffer(bd);bd.type=gfx::BufferType::Index;bd.size=3*sizeof(uint32_t);
 auto ib=d.createBuffer(bd);
 int asset=1;
 RtSourceItem src{};src.owner=&asset;src.ownerRevision=1;src.primitive=1;
 src.geometry.vertexBuffer=vb;src.geometry.vertexStride=sizeof(ModelVertex);src.geometry.vertexCount=3;
 src.geometry.indexBuffer=ib;src.geometry.indexType=gfx::IndexType::UInt32;src.geometry.indexCount=3;
 src.mask=gfx::kAccelMaskOpaque;
 HybridAoAutomaticCaptureSettings cfg{};cfg.sourceId=73;cfg.arenaTriangles=64;cfg.arenaNodes=64;cfg.arenaInstances=16;
 cfg.certificate.snapshotCertified=cfg.certificate.opaqueTwoSided=cfg.certificate.completeCoverage=cfg.certificate.numericsCertified=true;
 cfg.poseByteBudget=6*sizeof(ModelVertex);cfg.poseVertexBudget=6;
 auto start=[&](uint64_t token){capture.resetScene();cfg.certificate.sceneToken=token;cfg.certificate.geometryRevision=token;
  return capture.begin(d,cfg);};
 auto append=[&](uint64_t id,float x,bool model=true){src.world[12]=x;return capture.beginDraw(id)&&capture.append(d,src,id,model);};
 const uint64_t memory=uint64_t(cfg.arenaTriangles+cfg.arenaNodes)*128+uint64_t(cfg.arenaInstances)*128+65536;
 check(start(1),"automatic capture begins on active submission");
 check(!capture.begin(d,cfg),"duplicate capture begin rejected");
 check(append(100,0)&&append(200,20),"ordinary persistent model instances captured");
 check(capture.drawn(100)&&capture.drawn(200)&&!capture.drawn(300),"registered object deduplication identity");
 HybridAoGpuGeometrySnapshot first{};
 check(capture.publish(d,1,first)&&first.chunks.size()==1&&first.instances.size()==2&&
  first.instances[0].geometryId==first.instances[1].geometryId&&
  first.chunks[0].sources.size()==1&&first.chunks[0].sources[0].world[12]==0&&
  first.instances[1].world[12]==20&&capture.stats().uniqueGeometry==1,
  "automatic capture shares local BLAS across translated instances");
 auto scene=owner.publish(d,first,1,memory,1000000);
 check(bool(scene)&&owner.stats().builtChunks==1&&d.gatherOffsets.size()==1,"captured snapshot builds regional BLAS and TLAS");
 check(!capture.publish(d,1,first),"capture publication is one-shot");
 d.completed=1;d.fence=2;
 check(start(2)&&append(100,2)&&append(200,22),"next view captures moved rigid instances");
 HybridAoGpuGeometrySnapshot second{};
 check(capture.publish(d,2,second)&&second.chunks.size()==1&&!first.chunks.empty()&&
  second.chunks[0].id==first.chunks[0].id&&second.chunks[0].geometryRevision==first.chunks[0].geometryRevision,
  "rigid asset identity stable across views");
 const auto gathers=d.gatherOffsets.size();
 check(bool(owner.publish(d,second,2,memory,1000000))&&owner.stats().builtChunks==0&&
  owner.stats().reusedChunks==1&&d.gatherOffsets.size()==gathers,"transform-only change reuses captured BLAS");
 d.completed=2;d.fence=3;src.ownerRevision=2;
 check(start(3)&&append(100,2),"new immutable model revision captured");
 HybridAoGpuGeometrySnapshot changed{};
 check(capture.publish(d,3,changed)&&changed.chunks.size()==1&&!second.chunks.empty()&&
  changed.chunks[0].id!=second.chunks[0].id,"asset revision cannot alias old immutable BLAS");
 check(bool(owner.publish(d,changed,3,memory,1000000))&&owner.stats().builtChunks==1,"changed model rebuilds one BLAS");
 d.completed=3;d.fence=4;
 check(start(4)&&append(300,0,false),"raw mesh source captured");
 HybridAoGpuGeometrySnapshot dynamic1{},dynamic2{};
 check(capture.publish(d,4,dynamic1),"raw mesh snapshot published");
 d.completed=4;d.fence=5;
 check(start(5)&&append(300,0,false)&&capture.publish(d,5,dynamic2)&&
  dynamic1.chunks.size()==1&&dynamic2.chunks.size()==1&&dynamic1.chunks[0].id==dynamic2.chunks[0].id&&
  dynamic1.chunks[0].geometryRevision<dynamic2.chunks[0].geometryRevision&&dynamic2.chunks[0].topologyRevision==0,
  "unversioned raw geometry does not reuse stale contents");
 d.completed=5;d.fence=6;
 check(start(6),"deformed capture begins");
 src.deforming=true;
 auto posed=[&](uint64_t id,float x){
  if(!capture.beginDraw(id))return false;
  RtDeformJob job{};job.poseKey=capture.nextPoseKey();job.source=vb;job.sourceStorageBindable=true;
  job.bufferVertices=3;job.firstVertex=0;job.vertexCount=3;
  src.poseJob=capture.deform().addJob(job);src.world[12]=x;return capture.append(d,src,id,true);
 };
 check(posed(100,0)&&posed(200,20),"two independent pose jobs captured");
 HybridAoGpuGeometrySnapshot deformed{};
 check(capture.publish(d,6,deformed)&&deformed.chunks.size()==2&&deformed.instances.size()==2&&
  deformed.chunks[0].sources[0].vertices.handle!=deformed.chunks[1].sources[0].vertices.handle&&
  capture.stats().poseVertices==6&&capture.stats().deformed==2&&capture.deform().stats().dispatches==2,
  "posed instances publish separate freshly evaluated vertex streams");
 d.completed=6;d.fence=7;cfg.poseVertexBudget=2;
 check(start(7)&&!posed(100,0)&&capture.stats().rejected&&
       capture.stats().rejection==HybridAoCaptureRejection::PoseBudget,"pose budget rejection");
 capture.reject(HybridAoCaptureRejection::Producer);
 check(capture.stats().rejection==HybridAoCaptureRejection::PoseBudget,"first rejection reason retained");
 HybridAoGpuGeometrySnapshot invalid{};check(!capture.publish(d,7,invalid),"rejected capture cannot publish");
 src.deforming=false;cfg.poseVertexBudget=6;
 d.completed=7;d.fence=8;
 check(start(8)&&capture.stats().rejection==HybridAoCaptureRejection::None&&append(100,0),"new view clears previous rejection");
 d.fence=9;check(!capture.publish(d,8,invalid)&&capture.stats().rejection==HybridAoCaptureRejection::Submission,"submission change rejects captured sources");
 d.completed=8;d.fence=9;src.mask=gfx::kAccelMaskAlphaTested;
 check(start(9)&&!append(100,0)&&!capture.publish(d,9,invalid),"unsupported alpha-tested geometry fails closed");
 src.mask=gfx::kAccelMaskOpaque;
 d.completed=9;d.fence=10;check(start(10)&&append(100,0),"capture before model invalidation");
 capture.invalidateModels();check(!capture.publish(d,10,invalid)&&capture.stats().rejection==HybridAoCaptureRejection::Invalidated,"model invalidation cancels current publication");
 if(backend==gfx::Backend::Vulkan){
  d.completed=10;d.fence=11;d.computeReadable=false;
  check(start(11)&&!append(100,0),"unreadable Vulkan geometry refused");
  d.computeReadable=true;
 }
 d.completed=d.fence;owner.shutdownAfterGpuIdle();capture.shutdown(d);d.destroyBuffer(vb);d.destroyBuffer(ib);
 check(!d.badLifetime&&!d.badBindings,"automatic capture resources retired safely");
}


template<class Check>void nativePlanAndTimingRegression(Check&& check,gfx::Backend backend){
 RecordingDevice d(backend,true);
 gfx::BufferDesc desc{};desc.type=gfx::BufferType::Storage;desc.size=9*sizeof(float);
 auto vb=d.createBuffer(desc);desc.size=3*sizeof(uint32_t);auto ib=d.createBuffer(desc);
 HybridAoGpuIndexedSource src{};src.vertices={vb,9*sizeof(float)};src.indices={ib,3*sizeof(uint32_t)};
 src.vertexStrideWords=3;src.vertexCount=3;src.indexCount=3;src.storageBindable=true;src.submissionFence=1;
 HybridAoGpuGeometrySnapshot v{};v.sourceId=41;v.submissionFence=1;v.nativeOpaqueCandidate=true;
 v.arenaTriangles=4;v.arenaNodes=16;v.arenaInstances=4;
 v.certificate.sceneToken=v.certificate.geometryRevision=v.staticSceneRevision=1;
 v.certificate.snapshotCertified=v.certificate.opaqueTwoSided=v.certificate.completeCoverage=v.certificate.numericsCertified=true;
 HybridAoGpuChunk chunk{};chunk.id=9;chunk.geometryRevision=chunk.topologyRevision=1;chunk.triangleCount=1;chunk.sources={src};
 v.chunks={chunk};
 HybridAoGpuInstance a{};a.id=1;a.geometryId=9;
 auto b=a;b.id=2;b.world[12]=2;v.instances={a,b};
 const auto plan=makeHybridAoNativeOpaquePlan(d,v,1,1u<<20,1000);
 check(plan&&plan->triangles==1&&plan->chunks.size()==1&&plan->instances.size()==2&&
       plan->instances[1].instance.transform[3]==2.f&&
       plan->instances[0].instance.mask==gfx::kAccelMaskOpaque&&
       plan->instances[0].instance.flags==(gfx::kAccelInstanceCullDisable|gfx::kAccelInstanceForceOpaque),
       "native plan deduplicates geometry but preserves every exact instance");
 if(plan){
  check(!makeHybridAoNativeOpaquePlan(d,v,1,plan->stagingBytes-1,1000),"native staging bytes hard cap");
  check(!makeHybridAoNativeOpaquePlan(d,v,1,1u<<20,plan->stagingWork-1),"native staging work hard cap");
 }
 auto bad=v;bad.instances[1].id=1;
 check(!makeHybridAoNativeOpaquePlan(d,bad,1,1u<<20,1000),"duplicate instance refused");
 bad=v;bad.instances[1].world[0]=0;
 check(!makeHybridAoNativeOpaquePlan(d,bad,1,1u<<20,1000),"singular transform refused");
 bad=v;bad.chunks[0].sources[0].submissionFence=2;
 check(!makeHybridAoNativeOpaquePlan(d,bad,1,1u<<20,1000),"stale native source fence refused");
 bad=v;bad.nativeOpaqueCandidate=false;
 check(!makeHybridAoNativeOpaquePlan(d,bad,1,1u<<20,1000),"uncertified native source refused");
 check(!makeHybridAoNativeOpaquePlan(d,v,2,1u<<20,1000),"different view refused");
 for(uint32_t n:{1u,127u,128u,129u,16384u,16385u,4000000u}){
  uint64_t reduction=0;uint32_t aWords=0,bWords=0,pass=0;
  for(uint32_t k=n;;){
   const uint32_t next=(k+127)/128;reduction+=uint64_t(k)+next;
   if(next==1)break;
   auto& capacity=(pass++&1u)?bWords:aWords;
   capacity=std::max(capacity,next);k=next;
  }
  const auto validity=hybridAoNativeValidityLayout(n);
  const auto diagnostic=hybridAoNativeDiagnosticLayout(n);
  const auto assist=hybridAoNativeAssistLayout(n,128);
  check(validity.valid()&&validity.aWords==aWords&&validity.bWords==bWords&&validity.work==reduction&&
        validity.bytes()==4ull*(uint64_t(aWords)+bWords+1),"native global reduction exact capacity");
  check(diagnostic.valid()&&diagnostic.work==2ull*n+reduction&&diagnostic.bytes==64ull*n+32+16ull*(uint64_t(aWords)+bWords),"concordance scratch and work");
  check(assist.valid()&&assist.bytes==96ull*n&&assist.prefixVisits==32&&assist.work==n*(24ull*32+4)+reduction,
        "assist charges worst-case prefix and exact reduction");
 }
 check(!hybridAoNativeAssistLayout(0,128).valid()&&!hybridAoNativeAssistLayout(4000001,128).valid()&&
       !hybridAoNativeAssistLayout(1,7).valid(),"assist ray and visit caps");
 auto& router=d.gpuScopeTimingRouter();
 const auto tag=router.begin(d);check(tag!=0&&router.begin(d)==0,"scoped timestamps reject nested request");
 d.endGpuScope();d.completeScope(77,9);d.completeScope(tag,2);
 router.poll(d);const auto legacy=router.takeLegacy();const auto own=router.take(tag);
 check(legacy.size()==1&&legacy[0].tag==77&&own&&own->milliseconds==2,"scope router preserves independent legacy tags");
 auto canceled=router.begin(d);d.endGpuScope();router.cancel(canceled);d.completeScope(canceled,4);router.poll(d);
 check(!router.take(canceled)&&router.takeLegacy().empty(),"canceled native scope cannot leak to legacy");
 d.refuseScope=true;check(!router.begin(d),"missing timestamps never synthesize a GPU sample");d.refuseScope=false;
 HybridAoNativeAssistTimingKey key{};key.source=41;key.revision=1;key.width=key.height=32;
 key.fullWidth=key.fullHeight=128;key.samples=2;key.maxVisits=128;
 for(unsigned i=0;i<16;++i)key.viewProjection[i]=(i%5==0)?1.f:0.f;
 HybridAoNativeAssistAdaptive adaptive;
 bool sawPreferred=false,sawSoftwareProbe=false,sawSlowDemotion=false;
 for(uint64_t view=1;view<=112;++view){
  d.fence=view+1;d.completed=view;
  check(adaptive.prepare(d,key,view),"adaptive accepts exact timing key");
  const auto report=adaptive.report(key.source,key.revision);
  const bool selected=adaptive.choose(view);
  if(view<=3)check(!selected,"adaptive warms software first");
  if(view<=55){sawPreferred|=report.preferred;sawSoftwareProbe|=report.preferred&&!selected;}
  if(view>75&&sawPreferred&&!report.preferred)sawSlowDemotion=true;
  const auto timingTag=router.begin(d);check(timingTag!=0,"adaptive sample scope available");
  if(timingTag){d.endGpuScope();adaptive.record(d,timingTag,d.fence,view,selected);
    d.completeScope(timingTag,selected?(view<=55?1.0:8.0):2.0);}
 }
 check(sawPreferred&&sawSoftwareProbe&&sawSlowDemotion,"measured improvement promotes, periodic baseline probes and regression demotes");
 ++key.revision;++d.fence;++d.completed;
 check(adaptive.prepare(d,key,113)&&!adaptive.choose(113)&&!adaptive.report(key.source,key.revision).softwareSamples,
       "new scene revision invalidates measured history");
 adaptive.reset(&d);check(router.pending()==0,"adaptive reset cancels outstanding tags");
 d.completed=d.fence;d.destroyBuffer(vb);d.destroyBuffer(ib);
 check(!d.badLifetime,"native plan is CPU-only");
}

template<class Check>void rangeRegression(Check&& check){
 HybridAoArenaRanges<8> a;a.reset(20);
 auto x=a.allocate(4),y=a.allocate(7),z=a.allocate(9);
 check(x&&y&&z&&a.available()==0&&!a.allocate(1),"range allocator exhaustion");
 check(y&&a.release(*y)&&!a.release(*y),"reject duplicate release");
 check(x&&a.release(*x)&&z&&a.release(*z)&&a.available()==20&&a.freeRanges()==1,"coalesce both neighboring ranges");
 for(uint32_t n=1;n<=1024;++n){
  std::vector<uint32_t> roots(n);for(uint32_t i=0;i<n;++i)roots[i]=i;
  auto p=hybridAoGpuTopPlan(roots,{n,n-1},2*n);
  bool ok=p&&p->links.size()==n-1;
  std::vector<uint32_t> sizes(2*n);for(uint32_t i=0;i<n;++i)sizes[i]=1;
  if(p){
   for(auto l:p->links){
    if(l.dst>=sizes.size()||l.left>=l.dst||l.right>=l.dst||l.left==l.right||
       sizes[l.dst]||!sizes[l.left]||!sizes[l.right]){ok=false;break;}
    sizes[l.dst]=sizes[l.left]+sizes[l.right];
   }
   ok=ok&&p->root<sizes.size()&&sizes[p->root]==n;
  }
  check(ok,"TLAS covers each BLAS root exactly once");
 }
 std::vector<uint32_t> duplicate{1,1},overlap{1,2};
 check(!hybridAoGpuTopPlan(duplicate,{3,1},4)&&!hybridAoGpuTopPlan(overlap,{2,1},4),
  "TLAS refuses duplicate or overlapping roots");
}
}

int main(){
 unsigned fails=0,checks=0;
 auto check=[&](bool ok,const char* name){++checks;if(!ok){++fails;std::cerr<<"FAIL "<<name<<'\n';}};
 // Compile the actual composite and DDGI registry in this CPU fixture,
 // not just in the final GameClient translation unit. Quality readback
 // below already exercises valid, stale and malformed GPU ABI samples.
 const auto compositeMsl=compositeMetal();
 const auto compositeGlsl=compositeGLSL(false);
 const auto compositeGuided=compositeGLSL(true);
 check(compositeMsl.find("kernel void cs_main(")!=std::string::npos&&
       compositeMsl.ends_with(std::string(compositeBody)+"}"),"MSL composite includes kernel and complete body");
 check(compositeGlsl.find("void main()")!=std::string::npos&&
       compositeGlsl.ends_with(std::string(compositeBody)+"}"),"GLSL composite includes main and complete body");
 check(compositeGlsl.find("sampler2D t8;")==std::string::npos&&
       compositeGuided.find("sampler2D t8;")!=std::string::npos&&
       compositeGuided.find("sampler2D t9;")!=std::string::npos&&
       compositeGuided.find("?guided(t##k,t8,t9")!=std::string::npos,
       "extended GLSL adds both guidance bindings");
 DdgiViewRegistry emptyRegistry;
 check(emptyRegistry.schedule(1024,0,32,8).empty(),"empty DDGI registry schedules no probes");
 check(DdgiProbe{}.state==uint32_t(DdgiProbeState::Uninitialized)&&sizeof(DdgiProbe)==32,
       "DDGI default state retains uint32 metadata ABI");
 // Every independently generated Metal shader must expose the exact
 // entry point looked up by gfx::MetalDevice::createCompute. No fake
 // pipeline success from a recording backend can hide a missing entry.
 auto metalEntry=[&](const std::string& source){
  const auto kernel=source.find("kernel void ");
  check(kernel!=std::string::npos&&source.compare(kernel,20,"kernel void cs_main(")==0&&
        source.find("kernel void ",kernel+1)==std::string::npos,"one Metal cs_main entry");
 };
 for(const auto& source:{hybridAoCompositeMetal(),hybridAoReceiverMetal(),hybridAoRaysMetal(),
     hybridAoWeightedMetal(),hybridAoGpuGatherMsl(),hybridAoGpuBuildMsl(),hybridAoGpuTopMsl(),
     hybridAoGpuInstanceMsl(),hybridAoGpuAlphaGatherMsl(),hybridAoGpuQualityMsl(),
     hybridAoRigidMotionMetal(),hybridAoTemporalMetal(),hybridAoMetal(),hybridEvidenceConvertMetal(),compositeMetal()})
  metalEntry(source);
 for(auto pass:{HybridAoGpuMortonPass::Keys,HybridAoGpuMortonPass::Merge,HybridAoGpuMortonPass::Scatter,
                HybridAoGpuMortonPass::Compact,HybridAoGpuMortonPass::OrdinalScatter}){
  metalEntry(hybridAoGpuMortonMsl(pass));
  if(pass==HybridAoGpuMortonPass::Merge){
   for(const auto& src:{hybridAoGpuMortonMsl(pass),hybridAoGpuMortonGlsl(pass)}){
    check(src.find(aiverse::spatial::kMortonKeyMergeShader)!=std::string::npos,"shared Morton shader fragment");
    check(src.find("SPATIUM_MORTON_MERGE(i,counts.x,width,inputKeys,outputKeys,offsets.x,offsets.y)")!=std::string::npos,"Morton regional element bases");
   }
  }
 }
 for(bool instanced:{false,true})for(unsigned mode=0;mode<3;++mode)
  metalEntry(hybridAoSoftwareTraceMetal(instanced,mode!=0,mode==2));
 check(!hybridAoGpuTreeLayout(0).valid(),"empty tree refused");
 check(!hybridAoGpuTreeLayout(UINT32_MAX).valid(),"overflow refused");
 for(uint32_t n=1;n<=8192;++n){
  const auto t=hybridAoGpuTreeLayout(n);
  bool ok=t.valid()&&t.triangles==n&&t.leaves<=n&&
    (t.leaves&(t.leaves-1))==0&&t.nodes==2*t.leaves-1&&
    t.bytes==uint64_t(n)*sizeof(SdfGpuTriangle)+uint64_t(t.nodes)*sizeof(SdfGpuNode)&&
    t.work==uint64_t(n)*2+t.nodes;
  uint32_t covered=0;
  for(uint32_t leaf=0;leaf<t.leaves;++leaf){
   const uint32_t q=n/t.leaves,r=n%t.leaves;
   const uint32_t first=leaf*q+std::min(leaf,r),count=q+(leaf<r?1u:0u);
   ok=ok&&first==covered&&count>=1&&count<=8;
   covered+=count;
  }
  uint32_t encoded=0;
  for(uint32_t level=t.leaves;level;level/=2)encoded+=level;
  check(ok&&covered==n&&encoded==t.nodes,"exact heap/leaf coverage");
 }
 for(uint32_t n=1;n<=1025;++n){
  const auto t=hybridAoGpuTreeLayout(n);const auto p=hybridAoGpuMortonPlan(t);
  uint32_t rounds=0;for(uint32_t w=1;w<n;w*=2)++rounds;
  check(p.valid()&&p.bytes==t.bytes+uint64_t(n)*64&&p.refitWork==t.work+n&&
    p.buildWork>p.refitWork&&p.mergeRounds==rounds,"Morton plan");
  check(mergeReference(n),"Morton merge rank coverage/ties");
 }
 check(!hybridAoGpuMortonPlan({}).valid(),"Morton rejects empty tree");
 geometryReadRegression(check);
 ownerRegression(check,aiverse::gfx::Backend::Metal);
 ownerRegression(check,aiverse::gfx::Backend::Vulkan);
 rangeRegression(check);
 nativePlanAndTimingRegression(check,aiverse::gfx::Backend::Metal);
 nativePlanAndTimingRegression(check,aiverse::gfx::Backend::Vulkan);
 regionalRegression(check,aiverse::gfx::Backend::Metal);
 regionalRegression(check,aiverse::gfx::Backend::Vulkan);
 affineRegression(check);
 automaticCaptureRegression(check,aiverse::gfx::Backend::Metal);
 automaticCaptureRegression(check,aiverse::gfx::Backend::Vulkan);
 instanceRegression(check,aiverse::gfx::Backend::Metal);
 instanceRegression(check,aiverse::gfx::Backend::Vulkan);
 mortonScratchRegression(check,aiverse::gfx::Backend::Metal);
 mortonScratchRegression(check,aiverse::gfx::Backend::Vulkan);
 alphaMaterialRegression(check);
 for(auto backend:{aiverse::gfx::Backend::Metal,aiverse::gfx::Backend::Vulkan}){
  alphaCaptureRegression(check,backend);
  transmissionCaptureRegression(check,backend);
  transmissionRegionalRegression(check,backend,false,false);
  transmissionRegionalRegression(check,backend,true,false);
  transmissionRegionalRegression(check,backend,true,true);
  resourceAlphaRegression(check,backend);
  appendAtlasRegression(check,backend,false);
  appendAtlasRegression(check,backend,true);
  alphaRegionalRegression(check,backend,false,false);
  alphaRegionalRegression(check,backend,true,false);
  alphaRegionalRegression(check,backend,true,true);
 }
 qualityRegression(check,aiverse::gfx::Backend::Metal);
 qualityRegression(check,aiverse::gfx::Backend::Vulkan);
 regionalMortonRegression(check,aiverse::gfx::Backend::Metal);
 regionalMortonRegression(check,aiverse::gfx::Backend::Vulkan);
 instanceRegression(check,aiverse::gfx::Backend::Metal,true);
 instanceRegression(check,aiverse::gfx::Backend::Vulkan,true);
 const auto large=hybridAoGpuTreeLayout(4000000);
 check(large.valid()&&large.leaves==524288&&large.nodes==1048575,"portable maximum layout");
 const auto g=hybridAoGpuGatherGlsl(),m=hybridAoGpuGatherMsl();
 const auto bg=hybridAoGpuBuildGlsl(),bm=hybridAoGpuBuildMsl();
 // Structural shader contracts only; real driver compilation and readback
 // parity are covered by the future Metal/Vulkan acceptance fixture.
 for(const auto* src:{&g,&m}){
  check(src->find("ids[k]<counts.w||ids[k]>=ranges.z")!=std::string::npos,"fresh pose range guard");
  check(src->find("triangles[dst]=t;")!=std::string::npos,"invalid triangle written first");
 }
 for(const auto* src:{&bg,&bm}){
  check(src->find("n.lo=vec4(1.0);n.hi=vec4(-1.0)")!=std::string::npos,"invalid bounds sentinel");
  check(src->find("x.lo[k]<=x.hi[k]&&y.lo[k]<=y.hi[k]")!=std::string::npos,"invalid child propagates");
 }
 std::cout<<"Hybrid AO GPU layout "<<(checks-fails)<<"/"<<checks<<" passed\n";
 return fails?1:0;
}
