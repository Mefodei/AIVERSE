// Portable Strata raster contract regression: no GPU compute requirements.
// Recording RHI verifies GLES3 index-only fallback and Vulkan shared pool;
// the native Mac build will compile this target but execution is deferred.
#include "engine/render/StrataPortableRender.h"
#include "engine/render/SunVsmResidentRasterPolicy.h"
#include "engine/render/LumaStrataCasterSource.h"
#include "engine/render/Geometry.h"
#include "engine/render/MacroReliefGpu.h"

#include "../AlwaysCheck.h"
#include <chrono>
#include <cmath>
#include <filesystem>
#include <thread>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

using namespace aiverse;
using namespace aiverse::render;
using namespace aiverse::render::strata;

class Recorder final : public gfx::Device {
public:
    explicit Recorder(gfx::Backend backend, bool mdi)
        : info_{backend,true,false,"Portable Strata recorder"}, mdi_(mdi) {}
    gfx::DeviceInfo info_{};
    bool mdi_=false;
    bool healthy_=true, failNextIndex_=false;
    uint64_t testFrameSerial_=0,testSubmissionFence_=0,testCompletedFence_=0;
    uint32_t next_=1;
    uint32_t draws=0, allocs=0, releases=0;
    std::map<uint32_t,std::vector<uint8_t>> data_;
    std::string error_;
    const gfx::DeviceInfo& info() const override {return info_;}
    uint64_t frameSerial() const override {return testFrameSerial_;}
    uint64_t gpuSubmissionFence() const override {return testSubmissionFence_;}
    uint64_t gpuCompletedFence() const override {return testCompletedFence_;}
    const std::string& lastError() const override {return error_;}
    bool supportsMultiDrawIndirect() const override {return mdi_;}
    bool gpuHealthy() const override {return healthy_;}
    gfx::BufferHandle createBuffer(const gfx::BufferDesc& d) override {
        if(failNextIndex_ && d.type==gfx::BufferType::Index){
            failNextIndex_=false;return {};
        }
        if(!d.size || d.size>32u*1024u*1024u)return {};
        gfx::BufferHandle h{next_++};
        data_[h.id].resize(d.size);
        if(d.data)std::memcpy(data_[h.id].data(),d.data,d.size);
        ++allocs;
        return h;
    }
    void updateBuffer(gfx::BufferHandle h,const void* bytes,size_t length,
                      size_t offset=0) override {
        AIVERSE_TEST_CHECK(data_.count(h.id)&&offset<=data_[h.id].size()&&
               length<=data_[h.id].size()-offset);
        std::memcpy(data_[h.id].data()+offset,bytes,length);
    }
    bool updateSharedBufferChecked(gfx::BufferHandle h,const void* bytes,
                                   size_t length,size_t offset=0) override {
        if(!data_.count(h.id)||!bytes||
           offset>data_[h.id].size()||
           length>data_[h.id].size()-offset)return false;
        updateBuffer(h,bytes,length,offset);return true;
    }
    void destroyBuffer(gfx::BufferHandle h) override {
        if(data_.erase(h.id))++releases;
    }
    bool bufferInfo(gfx::BufferHandle h,gfx::BufferInfo& out)const override{
        const auto it=data_.find(h.id);
        if(it==data_.end())return false;
        out={};out.logicalBytes=it->second.size();return true;
    }
    gfx::TextureHandle createTexture(const gfx::TextureDesc&) override{return {};}
    void updateTexture(gfx::TextureHandle,int,int,int,int,const void*,int) override {}
    void destroyTexture(gfx::TextureHandle) override {}
    gfx::ShaderHandle createShader(const gfx::ShaderDesc&) override{return {};}
    void destroyShader(gfx::ShaderHandle) override {}
    gfx::PipelineHandle createPipeline(const gfx::PipelineDesc&) override{return {};}
    void destroyPipeline(gfx::PipelineHandle) override {}
    void beginFrame(int,int) override {}
    void endFrame() override {}
    void beginPass(const gfx::PassDesc&) override {}
    void endPass() override {}
    void setViewport(const gfx::Rect&) override {}
    void setScissor(const gfx::Rect&) override {}
    void setPipeline(gfx::PipelineHandle) override {}
    void setVertexBuffer(gfx::BufferHandle,size_t=0) override {}
    void setIndexBuffer(gfx::BufferHandle,size_t=0) override {}
    void setTexture(int,gfx::TextureHandle) override {}
    void setUniforms(int,const void*,size_t) override {}
    void draw(uint32_t,uint32_t=0) override {++draws;}
    void drawIndexed(uint32_t,uint32_t=0,int32_t=0,uint32_t=1) override{
        ++draws;
    }
};

static Model makeModel(){
    Model m;
    m.path="portable-rigid";
    m.batching.autoLod=false;
    m.vertices.resize(4);
    m.vertices[0].pos={-.5f,-.5f,.4f};
    m.vertices[1].pos={ .5f,-.5f,.4f};
    m.vertices[2].pos={-.5f, .5f,.4f};
    m.vertices[3].pos={ .5f, .5f,.4f};
    m.indices={0,1,2,1,3,2};
    m.meshes.resize(1);
    Primitive p;
    p.firstVertex=0;p.vertexCount=4;
    p.firstIndex=0;p.indexCount=6;p.material=0;
    m.meshes[0].primitives.push_back(p);
    m.materials.resize(1);
    Node n;n.mesh=0;
    m.nodes.push_back(n);
    m.finalize();
    return m;
}
static ModelAsset makeAsset(){
    ModelAsset a;
    ModelPrimitiveAsset p;
    p.mesh=0;p.primitive=0;p.material=0;
    auto& g=p.geometry;
    g.indices={0,1,2,1,3,2,0,1,2,1,3,2};
    g.roots={0};
    g.nodes.resize(3);
    g.bounds.resize(3);
    g.nodes[0].firstChild=1;
    g.nodes[0].childCount=2;
    g.nodes[0].firstIndex=0;g.nodes[0].indexCount=6;
    g.nodes[0].geometricError=.25f;
    g.nodes[1].firstIndex=6;g.nodes[1].indexCount=3;
    g.nodes[2].firstIndex=9;g.nodes[2].indexCount=3;
    for(uint32_t i=0;i<3;++i){
        g.nodes[i].resident=true;
        g.nodes[i].materialGroup=0;
        g.bounds[i]={{-.5f,-.5f,.2f},{.5f,.5f,.8f}};
    }
    a.primitives.push_back(std::move(p));
    return a;
}
static void testBackend(gfx::Backend backend,bool mdi){
    Recorder dev(backend,mdi);
    Model original=makeModel();
    const auto asset=makeAsset();
    if(mdi)AIVERSE_TEST_CHECK(uploadModelToGeometryPool(dev,original));
    else {
        gfx::BufferDesc v{};v.type=gfx::BufferType::Vertex;
        v.size=original.vertices.size()*sizeof(ModelVertex);
        v.data=original.vertices.data();
        original.vb=dev.createBuffer(v);
        gfx::BufferDesc i{};i.type=gfx::BufferType::Index;
        i.size=original.indices.size()*sizeof(uint32_t);
        i.data=original.indices.data();
        original.ib=dev.createBuffer(i);
        AIVERSE_TEST_CHECK(original.vb.valid()&&original.ib.valid());
    }
    const auto vb=original.vb;
    const auto ib=original.ib;
    const uint32_t initialAllocations=dev.allocs;
    std::string error;
    // Reject malformed import data BEFORE allocating a GPU sidecar:
    // original leaf coverage and parent bounds must remain conservative.
    auto incomplete=makeAsset();
    incomplete.primitives[0].geometry.nodes[1].indexCount=6;
    PortableSource rejected;
    AIVERSE_TEST_CHECK(!rejected.stage(dev,original,incomplete,&error));
    AIVERSE_TEST_CHECK(dev.allocs==initialAllocations);
    auto badBounds=makeAsset();
    badBounds.primitives[0].geometry.bounds[0].min[0]=0.f;
    AIVERSE_TEST_CHECK(!rejected.stage(dev,original,badBounds,&error));
    AIVERSE_TEST_CHECK(dev.allocs==initialAllocations);
    PortableSource staged;
    AIVERSE_TEST_CHECK(staged.stage(dev,original,asset,&error));
    AIVERSE_TEST_CHECK(error.empty());
    AIVERSE_TEST_CHECK(staged.validFor(original));
    AIVERSE_TEST_CHECK(staged.stats().pooledIndices == mdi);
    AIVERSE_TEST_CHECK(staged.stats().dedicatedIndices == !mdi);
    AIVERSE_TEST_CHECK(dev.allocs==initialAllocations+(!mdi?1u:0u));
    AIVERSE_TEST_CHECK(staged.indexBuffer().valid());
    if(mdi)AIVERSE_TEST_CHECK(staged.indexBuffer()==ib);
    else AIVERSE_TEST_CHECK(staged.indexBuffer()!=ib);
    PortablePassView fine{mat4::identity(),800,600,true,.01f};
    PortablePassView coarse{mat4::identity(),800,600,true,10000.f};
    Model renderModel;
    AIVERSE_TEST_CHECK(staged.prepareModel(mat4::identity(),{coarse,fine},false,
                               renderModel,&error));
    AIVERSE_TEST_CHECK(renderModel.vb==vb);
    AIVERSE_TEST_CHECK(renderModel.ib==staged.indexBuffer());
    AIVERSE_TEST_CHECK(renderModel.gpuFirstIndex==staged.firstIndex());
    AIVERSE_TEST_CHECK(renderModel.meshes.size()==1);
    AIVERSE_TEST_CHECK(renderModel.meshes[0].primitives.size()==2);
    AIVERSE_TEST_CHECK(renderModel.materials.size()==original.materials.size());
    {
        const auto fineIndices=staged.preparedCpuIndices(renderModel,0,0);
        AIVERSE_TEST_CHECK(fineIndices.size()==3&&fineIndices.data()==asset.primitives[0].geometry.indices.data()+6);
        std::vector<GeometryClipmapLumaSceneCaster> casters;
        const auto placement=mat4::translate({10,20,30});
        AIVERSE_TEST_CHECK(appendLumaPortableStrataCasters(staged,renderModel,placement,casters,2));
        AIVERSE_TEST_CHECK(casters.size()==2&&casters[0].triangle.a.x==9.5f&&casters[0].triangle.a.y==19.5f);
        AIVERSE_TEST_CHECK(!appendLumaPortableStrataCasters(staged,renderModel,placement,casters,3)&&casters.size()==2);
        // No second selection and no borrowing from an unrelated GPU buffer.
        auto saved=renderModel.ib;renderModel.ib={saved.id+999};
        AIVERSE_TEST_CHECK(!appendLumaPortableStrataCasters(staged,renderModel,placement,casters,4)&&casters.size()==2);
        renderModel.ib=saved;
    }
    AIVERSE_TEST_CHECK(staged.prepareModel(mat4::identity(),{coarse},false,
                               renderModel,&error));
    AIVERSE_TEST_CHECK(renderModel.meshes[0].primitives.size()==1);
    AIVERSE_TEST_CHECK(renderModel.meshes[0].primitives[0].indexCount==6);
    {
        const auto coarseIndices=staged.preparedCpuIndices(renderModel,0,0);
        AIVERSE_TEST_CHECK(coarseIndices.size()==6&&coarseIndices.data()==asset.primitives[0].geometry.indices.data());
        std::vector<GeometryClipmapLumaSceneCaster> casters;
        AIVERSE_TEST_CHECK(appendLumaPortableStrataCasters(staged,renderModel,mat4::identity(),casters,2)&&casters.size()==2);
        auto& p=renderModel.meshes[0].primitives[0];const auto saved=p.firstIndex;
        p.firstIndex=uint32_t(asset.primitives[0].geometry.indices.size()-3);
        AIVERSE_TEST_CHECK(!appendLumaPortableStrataCasters(staged,renderModel,mat4::identity(),casters,4)&&casters.size()==2);
        p.firstIndex=saved;
    }
    AIVERSE_TEST_CHECK(staged.prepareModel(mat4::identity(),{},true,
                               renderModel,&error));
    AIVERSE_TEST_CHECK(renderModel.meshes[0].primitives.size()==2);
    // Independent auxiliary selection must not invalidate the main view's
    // CPU capture, mutate its frontier/debug publication or upload indices.
    {
        staged.setDebugCaptureEnabled(true);
        PortableCpuIndexCapture mainCapture;
        AIVERSE_TEST_CHECK(staged.prepareModel(mat4::identity(),{fine},false,
            renderModel,&error,nullptr,0,nullptr,&mainCapture));
        AIVERSE_TEST_CHECK(mainCapture.valid()&&mainCapture.indexCount()==6);
        const auto primaryIndices=staged.capturedCpuIndices(renderModel,mat4::identity(),mainCapture,0,0);
        AIVERSE_TEST_CHECK(primaryIndices.size()==3);
        const auto primaryFirst=renderModel.meshes[0].primitives[0].firstIndex;
        const auto primaryDebug=staged.debugSelection();
        const auto before=staged.stats();
        const auto allocations=dev.allocs,releases=dev.releases;
        const auto bytes=dev.data_;
        Model auxiliary;
        AIVERSE_TEST_CHECK(staged.prepareResidentViewAlias(mat4::identity(),{coarse},false,auxiliary,&error));
        AIVERSE_TEST_CHECK(auxiliary.vb==renderModel.vb&&auxiliary.ib==renderModel.ib&&
            auxiliary.gpuFirstIndex==renderModel.gpuFirstIndex&&staged.ownsAlias(auxiliary));
        AIVERSE_TEST_CHECK(auxiliary.meshes[0].primitives.size()==1&&
            renderModel.meshes[0].primitives.size()==2&&
            renderModel.meshes[0].primitives[0].firstIndex==primaryFirst);
        AIVERSE_TEST_CHECK(staged.capturedCpuIndices(renderModel,mat4::identity(),mainCapture,0,0).data()==primaryIndices.data());
        AIVERSE_TEST_CHECK(staged.debugSelection().size()==primaryDebug.size());
        for(size_t k=0;k<primaryDebug.size();++k)
            AIVERSE_TEST_CHECK(staged.debugSelection()[k].primitive==primaryDebug[k].primitive&&
                staged.debugSelection()[k].node==primaryDebug[k].node);
        AIVERSE_TEST_CHECK(!auxiliary.macroSurfaceRayStrataAliasCatalog);
        const std::vector<PortablePassView> views{coarse};
        const auto world=mat4::identity();
        AIVERSE_TEST_CHECK(!staged.prepareResidentViewPacket(9,world,views,false,&error));
        dev.testSubmissionFence_=12;dev.testCompletedFence_=11;
        auto packet=staged.prepareResidentViewPacket(9,world,views,false,&error);
        AIVERSE_TEST_CHECK(packet&&packet->view()==9&&packet->fence()==12&&
            packet->matches(dev,9,world,views,false)&&packet->model().ib==auxiliary.ib);
        AIVERSE_TEST_CHECK(!packet->matches(dev,10,world,views,false)&&
            !packet->matches(dev,9,world,views,true)&&
            !packet->matches(dev,9,mat4::translate({1,0,0}),views,false));
        auto changed=views;changed[0].width++;
        AIVERSE_TEST_CHECK(!packet->matches(dev,9,world,changed,false));
        changed=views;changed[0].viewProjection.m[0]=NAN;
        AIVERSE_TEST_CHECK(!staged.prepareResidentViewPacket(9,world,changed,false,&error));
        Recorder foreign(backend,mdi);foreign.testSubmissionFence_=12;
        AIVERSE_TEST_CHECK(!packet->current(foreign));
        const auto originalVB=original.vb;original.vb={originalVB.id+1000};
        AIVERSE_TEST_CHECK(!packet->current(dev));original.vb=originalVB;
        dev.testCompletedFence_=12;AIVERSE_TEST_CHECK(!packet->current(dev));
        dev.testSubmissionFence_=13;AIVERSE_TEST_CHECK(!packet->current(dev));
        packet.reset();
        // Fence completion and CPU detachment are independent conditions.
        // Ticket identity must not alias a later packet at a recycled address.
        ResidentViewPacketPool pool(dev,2),tiny(dev,2,1),foreignPool(foreign,2);
        auto a=staged.prepareResidentViewPacket(9,world,views,false,&error);
        auto b=staged.prepareResidentViewPacket(10,world,views,false,&error);
        auto spare=staged.prepareResidentViewPacket(11,world,views,false,&error);
        AIVERSE_TEST_CHECK(a&&b&&spare&&tiny.adopt(spare)==0&&spare&&
            foreignPool.adopt(spare)==0&&spare);
        const auto first=pool.adopt(a),second=pool.adopt(b);
        AIVERSE_TEST_CHECK(first&&second&&first!=second&&!a&&!b&&pool.size()==2&&
            pool.records()>0&&pool.retainsSource(original));
        AIVERSE_TEST_CHECK(pool.current(first)&&pool.current(second)&&pool.adopt(spare)==0&&spare);
        AIVERSE_TEST_CHECK(pool.markCpuDetached(first)&&!pool.markCpuDetached(first)&&
            !pool.current(first)&&pool.collect()==0);
        dev.testCompletedFence_=13;
        dev.healthy_=false;AIVERSE_TEST_CHECK(pool.collect()==0);dev.healthy_=true;
        AIVERSE_TEST_CHECK(pool.collect()==1&&pool.size()==1&&pool.retainsSource(original)&&
            !pool.current(second)&&pool.collect()==0);
        AIVERSE_TEST_CHECK(pool.markCpuDetached(second)&&pool.collect()==1&&
            pool.empty()&&pool.records()==0&&!pool.retainsSource(original));
        AIVERSE_TEST_CHECK(pool.adopt(spare)==0&&spare);
        spare.reset();dev.testSubmissionFence_=14;
        auto next=staged.prepareResidentViewPacket(9,world,views,false,&error);
        const auto third=pool.adopt(next);
        AIVERSE_TEST_CHECK(third>second&&!pool.current(first)&&pool.current(third));
        AIVERSE_TEST_CHECK(pool.markCpuDetached(third)&&pool.collect()==0);
        dev.testCompletedFence_=14;AIVERSE_TEST_CHECK(pool.collect()==1&&pool.empty());
        dev.testSubmissionFence_=dev.testCompletedFence_=0;
        AIVERSE_TEST_CHECK(!staged.prepareResidentViewAlias(mat4::identity(),{},false,auxiliary,&error));
        AIVERSE_TEST_CHECK(!staged.prepareResidentViewAlias(mat4::identity(),{fine},false,original,&error));
        AIVERSE_TEST_CHECK(auxiliary.meshes[0].primitives.size()==1);
        AIVERSE_TEST_CHECK(staged.stats().drawPreparations==before.drawPreparations&&
            staged.stats().fallbackPreparations==before.fallbackPreparations&&
            staged.stats().selectedClusters==before.selectedClusters&&
            staged.stats().forcedFinest==before.forcedFinest);
        AIVERSE_TEST_CHECK(dev.allocs==allocations&&dev.releases==releases&&dev.data_==bytes);
        AIVERSE_TEST_CHECK(staged.capturedCpuIndices(renderModel,mat4::identity(),mainCapture,0,0).size()==3);
        staged.setDebugCaptureEnabled(false);
    }
    // A source Model can be reuploaded without an explicit revision bump.
    // Dedicated and pooled sidecars must refuse old VB/IB identities and
    // old page offsets, leaving the current output alias unchanged.
    const auto savedVB=original.vb;
    original.vb=gfx::BufferHandle{savedVB.id+1000};
    AIVERSE_TEST_CHECK(!staged.validFor(original));
    AIVERSE_TEST_CHECK(!staged.prepareResidentViewAlias(mat4::identity(),{fine},false,renderModel,&error));
    AIVERSE_TEST_CHECK(!staged.prepareModel(mat4::identity(),{fine},false,
                                renderModel,&error));
    AIVERSE_TEST_CHECK(renderModel.meshes[0].primitives.size()==2);
    original.vb=savedVB;
    const uint32_t savedFirstIndex=original.gpuFirstIndex;
    original.gpuFirstIndex=savedFirstIndex+1;
    AIVERSE_TEST_CHECK(!staged.validFor(original));
    original.gpuFirstIndex=savedFirstIndex;
    AIVERSE_TEST_CHECK(staged.validFor(original));
    // Ownership is device-local: a foreign device's matching numeric handles
    // must not release this staged source. On device loss, fail closed and
    // leave the caller's last prepared alias unchanged for Legacy fallback.
    Recorder foreign(backend,mdi);
    staged.shutdown(foreign);
    AIVERSE_TEST_CHECK(staged.validFor(original));
    AIVERSE_TEST_CHECK(foreign.releases==0);
    dev.healthy_=false;
    AIVERSE_TEST_CHECK(!staged.validFor(original));
    AIVERSE_TEST_CHECK(!staged.prepareModel(mat4::identity(),{fine},false,
                                renderModel,&error));
    AIVERSE_TEST_CHECK(renderModel.meshes[0].primitives.size()==2);
    dev.healthy_=true;
    AIVERSE_TEST_CHECK(staged.validFor(original));
    // A material swap that disables the opaque source is a strict fallback:
    // rejected prepare does not clobber the last valid alias.
    original.materials[0].alpha=AlphaMode::Blend;
    AIVERSE_TEST_CHECK(!staged.prepareModel(mat4::identity(),{fine},false,
                                renderModel,&error));
    AIVERSE_TEST_CHECK(!error.empty());
    AIVERSE_TEST_CHECK(renderModel.meshes[0].primitives.size()==2);
    original.materials[0].alpha=AlphaMode::Opaque;
    original.markMaterialChanged();
    AIVERSE_TEST_CHECK(!staged.validFor(original));
    AIVERSE_TEST_CHECK(!staged.prepareModel(mat4::identity(),{fine},false,
                                renderModel,&error));
    // Renderer consumes the alias and never submits original alongside it.
    dev.drawIndexed(renderModel.meshes[0].primitives[0].indexCount);
    AIVERSE_TEST_CHECK(dev.draws==1);
    renderModel=Model{}; // borrow released before source/page shutdown
    staged.shutdown(dev);
    if(mdi)releaseModelGeometryPool(dev,original);
    else {dev.destroyBuffer(vb);dev.destroyBuffer(ib);}
    AIVERSE_TEST_CHECK(dev.data_.empty());
}
// GeometryScene may already have legacy cluster/occluder metadata before
// staging Strata. It is NOT a second geometry source in the prepared alias:
// legacy stays intact for fallback, while Strata selects its own indices.
static void testLegacyClusteredSource(gfx::Backend backend) {
    Recorder dev(backend,false);
    Model source=makeModel();
    prepareGeometry(source);
    AIVERSE_TEST_CHECK(source.geometry);
    const ModelAsset asset=makeAsset();
    gfx::BufferDesc vb{};
    vb.type=gfx::BufferType::Vertex;
    vb.size=source.vertices.size()*sizeof(ModelVertex);
    vb.data=source.vertices.data();
    source.vb=dev.createBuffer(vb);
    gfx::BufferDesc ib{};
    ib.type=gfx::BufferType::Index;
    ib.size=source.indices.size()*sizeof(uint32_t);
    ib.data=source.indices.data();
    source.ib=dev.createBuffer(ib);
    PortableSource staged;
    std::string error;
    AIVERSE_TEST_CHECK(staged.stage(dev,source,asset,&error));
    AIVERSE_TEST_CHECK(staged.stats().dedicatedIndices);
    Model alias;
    PortablePassView fine{mat4::identity(),640,480,true,.01f};
    AIVERSE_TEST_CHECK(staged.prepareModel(mat4::identity(),{fine},false,alias,&error));
    AIVERSE_TEST_CHECK(!alias.geometry);
    AIVERSE_TEST_CHECK(source.geometry);
    AIVERSE_TEST_CHECK(alias.vb==source.vb);
    AIVERSE_TEST_CHECK(alias.meshes[0].primitives.size()==2);
    {   // Opt-in merge: the two adjacent leaves become ONE primitive that
        // covers exactly the same indices (fewer draws, same geometry).
        const uint32_t first=alias.meshes[0].primitives[0].firstIndex;
        const uint32_t total=alias.meshes[0].primitives[0].indexCount+
                             alias.meshes[0].primitives[1].indexCount;
        const bool adjacent=alias.meshes[0].primitives[0].firstIndex+
            alias.meshes[0].primitives[0].indexCount==alias.meshes[0].primitives[1].firstIndex;
        staged.setMergeAdjacentClusters(true);
        Model merged;
        AIVERSE_TEST_CHECK(staged.prepareModel(mat4::identity(),{fine},false,merged,&error));
        if(adjacent){
            AIVERSE_TEST_CHECK(merged.meshes[0].primitives.size()==1);
            AIVERSE_TEST_CHECK(merged.meshes[0].primitives[0].firstIndex==first);
            AIVERSE_TEST_CHECK(merged.meshes[0].primitives[0].indexCount==total);
            const auto indices=staged.preparedCpuIndices(merged,0,0);
            AIVERSE_TEST_CHECK(indices.size()==total);
            std::vector<GeometryClipmapLumaSceneCaster> casters;
            AIVERSE_TEST_CHECK(appendLumaPortableStrataCasters(staged,merged,mat4::identity(),casters,total/3)&&casters.size()==total/3);
        }else{
            AIVERSE_TEST_CHECK(merged.meshes[0].primitives.size()==2);
        }
        staged.setMergeAdjacentClusters(false);
    }
    alias=Model{};
    staged.shutdown(dev);
    dev.destroyBuffer(source.vb);
    dev.destroyBuffer(source.ib);
    AIVERSE_TEST_CHECK(dev.data_.empty());
}

static void testStreamedPortable(gfx::Backend backend) {
    Recorder dev(backend,false);
    Model source=makeModel();
    const auto asset=makeAsset();
    gfx::BufferDesc desc{};
    desc.type=gfx::BufferType::Vertex;
    desc.size=source.vertices.size()*sizeof(ModelVertex);
    desc.data=source.vertices.data();
    source.vb=dev.createBuffer(desc);
    desc.type=gfx::BufferType::Index;
    desc.size=source.indices.size()*sizeof(uint32_t);
    desc.data=source.indices.data();
    source.ib=dev.createBuffer(desc);
    std::string error;
    PortablePassView fine{mat4::identity(),800,600,true,.01f};
    PortableSource staged;
    // Root requires six uint32 indices = 24 bytes. Insufficient budgets
    // refuse staged Strata, retaining source Legacy geometry unchanged.
    AIVERSE_TEST_CHECK(!staged.stage(dev,source,asset,&error,23));
    AIVERSE_TEST_CHECK(staged.stage(dev,source,asset,&error,48));
    AIVERSE_TEST_CHECK(staged.streamingEnabled());
    Model refusedAuxiliary;
    AIVERSE_TEST_CHECK(!staged.prepareResidentViewAlias(mat4::identity(),{fine},false,refusedAuxiliary,&error));
    AIVERSE_TEST_CHECK(!refusedAuxiliary.vb.valid());
    AIVERSE_TEST_CHECK(staged.stats().residentIndexBytes==24);
    const auto rootBuffer=staged.indexBuffer();
    Model alias;
    PortableCpuIndexCapture capture;
    AIVERSE_TEST_CHECK(staged.prepareModel(mat4::identity(),{fine},false,alias,&error,nullptr,0,nullptr,&capture));
    AIVERSE_TEST_CHECK(capture.valid()&&capture.indexCount()==6);
    std::vector<GeometryClipmapLumaSceneCaster> casters;
    AIVERSE_TEST_CHECK(appendLumaPortableStrataCasters(staged,alias,mat4::identity(),capture,casters,2));
    AIVERSE_TEST_CHECK(casters.size()==2);
    AIVERSE_TEST_CHECK(alias.meshes[0].primitives.size()==1);
    AIVERSE_TEST_CHECK(alias.meshes[0].primitives[0].indexCount==6);
    std::vector<IndexDemand> demands;
    AIVERSE_TEST_CHECK(staged.collectResidencyDemands(mat4::identity(),{fine},false,demands));
    AIVERSE_TEST_CHECK(demands.size()==2);
    // Failure must NOT publish half-loaded children, or destroy root VB/IB.
    dev.failNextIndex_=true;
    AIVERSE_TEST_CHECK(!staged.updateResidency(demands,&error));
    AIVERSE_TEST_CHECK(staged.indexBuffer()==rootBuffer);
    AIVERSE_TEST_CHECK(staged.prepareModel(mat4::identity(),{fine},false,alias,&error));
    AIVERSE_TEST_CHECK(alias.meshes[0].primitives.size()==1);
    AIVERSE_TEST_CHECK(staged.updateResidency(demands,&error));
    AIVERSE_TEST_CHECK(staged.indexBuffer()!=rootBuffer);
    AIVERSE_TEST_CHECK(staged.stats().residentIndexBytes==48);
    casters.clear();
    AIVERSE_TEST_CHECK(!appendLumaPortableStrataCasters(staged,alias,mat4::identity(),capture,casters,2)&&casters.empty());
    AIVERSE_TEST_CHECK(staged.prepareModel(mat4::identity(),{fine},false,alias,&error,nullptr,0,nullptr,&capture));
    AIVERSE_TEST_CHECK(capture.valid()&&capture.indexCount()==6);
    AIVERSE_TEST_CHECK(appendLumaPortableStrataCasters(staged,alias,mat4::identity(),capture,casters,2)&&casters.size()==2);
    AIVERSE_TEST_CHECK(alias.meshes[0].primitives.size()==2);
    AIVERSE_TEST_CHECK(alias.ib==staged.indexBuffer());
    AIVERSE_TEST_CHECK(alias.vb==source.vb);
    AIVERSE_TEST_CHECK(staged.updateResidency({},&error));
    AIVERSE_TEST_CHECK(staged.stats().residentIndexBytes==24);
    AIVERSE_TEST_CHECK(staged.prepareModel(mat4::identity(),{fine},false,alias,&error));
    AIVERSE_TEST_CHECK(alias.meshes[0].primitives.size()==1);
    AIVERSE_TEST_CHECK(dev.data_.size()==3); // source VB+IB and exactly one active sidecar
    alias=Model{}; // renderer must finish before source/sidecar destruction
    staged.shutdown(dev);
    dev.destroyBuffer(source.vb);
    dev.destroyBuffer(source.ib);
    AIVERSE_TEST_CHECK(dev.data_.empty());
}

// End-to-end CPU LOD model alias + stable Metal/Vulkan Storage/INDEX
// page arena. The recording RHI checks the consumed index offsets; a
// real hardware main/shadow/reflection parity run remains deferred.
static void testIncrementalPortable(gfx::Backend backend) {
    Recorder dev(backend,false);
    Model source=makeModel();
    const auto asset=makeAsset();
    gfx::BufferDesc desc{};
    desc.type=gfx::BufferType::Vertex;
    desc.size=source.vertices.size()*sizeof(ModelVertex);
    desc.data=source.vertices.data();
    source.vb=dev.createBuffer(desc);
    desc.type=gfx::BufferType::Index;
    desc.size=source.indices.size()*sizeof(uint32_t);
    desc.data=source.indices.data();
    source.ib=dev.createBuffer(desc);
    PortableSource staged;
    std::string error;
    AIVERSE_TEST_CHECK(staged.stage(dev,source,asset,&error,48,true,24));
    AIVERSE_TEST_CHECK(staged.streamingEnabled());
    AIVERSE_TEST_CHECK(staged.residencyStats() && staged.residencyStats()->incremental);
    const auto indexBuffer=staged.indexBuffer();
    AIVERSE_TEST_CHECK(staged.residencyStats()->arenaBytes==48);
    AIVERSE_TEST_CHECK(staged.residencyStats()->activeBytes==24);
    PortablePassView fine{mat4::identity(),800,600,true,.01f};
    Model alias;
    AIVERSE_TEST_CHECK(staged.prepareModel(mat4::identity(),{fine},false,alias,&error));
    AIVERSE_TEST_CHECK(alias.ib==indexBuffer);
    AIVERSE_TEST_CHECK(alias.meshes[0].primitives.size()==1);
    std::vector<IndexDemand> demands;
    AIVERSE_TEST_CHECK(staged.collectResidencyDemands(mat4::identity(),{fine},false,demands));
    AIVERSE_TEST_CHECK(staged.updateResidency(demands,&error));
    AIVERSE_TEST_CHECK(staged.indexBuffer()==indexBuffer);
    AIVERSE_TEST_CHECK(staged.residencyStats()->activeBytes==48);
    AIVERSE_TEST_CHECK(staged.prepareModel(mat4::identity(),{fine},false,alias,&error));
    AIVERSE_TEST_CHECK(alias.ib==indexBuffer && alias.vb==source.vb);
    AIVERSE_TEST_CHECK(alias.meshes[0].primitives.size()==2);
    AIVERSE_TEST_CHECK(alias.meshes[0].primitives[0].firstIndex==6);
    AIVERSE_TEST_CHECK(alias.meshes[0].primitives[1].firstIndex==9);
    PortableCpuIndexCapture captured;
    AIVERSE_TEST_CHECK(staged.prepareModel(mat4::identity(),{fine},false,alias,&error,nullptr,0,nullptr,&captured));
    AIVERSE_TEST_CHECK(captured.valid());
    const auto leaf=staged.capturedCpuIndices(alias,mat4::identity(),captured,0,1);
    AIVERSE_TEST_CHECK(leaf.size()==3&&leaf[0]==1&&leaf[1]==3&&leaf[2]==2);
    // Unknown frame serial: keep GPU-visible children resident.
    AIVERSE_TEST_CHECK(staged.updateResidency({},&error));
    AIVERSE_TEST_CHECK(staged.residencyStats()->activeBytes==48);
    AIVERSE_TEST_CHECK(staged.residencyStats()->fenceReuseDeferrals>0);
    // Valid serial: retire children without reusing in-flight slots.
    dev.testFrameSerial_=1;
    AIVERSE_TEST_CHECK(staged.updateResidency({},&error));
    AIVERSE_TEST_CHECK(staged.residencyStats()->activeBytes==24);
    AIVERSE_TEST_CHECK(staged.indexBuffer()==indexBuffer);
    AIVERSE_TEST_CHECK(staged.prepareModel(mat4::identity(),{fine},false,alias,&error));
    AIVERSE_TEST_CHECK(alias.meshes[0].primitives.size()==1);
    AIVERSE_TEST_CHECK(alias.meshes[0].primitives[0].firstIndex==0);
    AIVERSE_TEST_CHECK(dev.allocs==3); // source VB, source IB, one stable index arena
    alias=Model{};
    staged.shutdown(dev);
    dev.destroyBuffer(source.vb);
    dev.destroyBuffer(source.ib);
    AIVERSE_TEST_CHECK(dev.data_.empty());
}

static void testStreamedTemporalDemands() {
    Recorder dev(gfx::Backend::Vulkan,false);
    Model model=makeModel();
    const auto asset=makeAsset();
    gfx::BufferDesc desc{};
    desc.type=gfx::BufferType::Vertex;
    desc.size=model.vertices.size()*sizeof(ModelVertex);
    desc.data=model.vertices.data();
    model.vb=dev.createBuffer(desc);
    desc.type=gfx::BufferType::Index;
    desc.size=model.indices.size()*sizeof(uint32_t);
    desc.data=model.indices.data();
    model.ib=dev.createBuffer(desc);
    PortableSource source;
    std::string error;
    AIVERSE_TEST_CHECK(source.stage(dev,model,asset,&error,48));
    AIVERSE_TEST_CHECK(source.streamingEnabled());
    const auto& b=asset.primitives[0].geometry.bounds[0];
    const float projected=geometryErrorPixels(mat4::identity(),
        {b.min[0],b.min[1],b.min[2]},
        {b.max[0],b.max[1],b.max[2]},
        asset.primitives[0].geometry.nodes[0].geometricError,
        800,600,true);
    AIVERSE_TEST_CHECK(std::isfinite(projected) && projected>0);
    PortablePassView pass{mat4::identity(),800,600,true,projected*.95f};
    PortableLodHistory history;
    std::vector<IndexDemand> demands;
    AIVERSE_TEST_CHECK(source.collectResidencyDemands(mat4::identity(),{pass},false,
                                          demands,&history,.2f));
    AIVERSE_TEST_CHECK(demands.size()==2);
    AIVERSE_TEST_CHECK(source.updateResidency(demands,&error));
    Model alias;
    AIVERSE_TEST_CHECK(source.prepareModel(mat4::identity(),{pass},false,alias,
                               &error,&history,.2f));
    AIVERSE_TEST_CHECK(alias.meshes[0].primitives.size()==2);
    pass.errorThresholdPixels=projected*1.08f;
    std::vector<IndexDemand> retained,unstable;
    AIVERSE_TEST_CHECK(source.collectResidencyDemands(mat4::identity(),{pass},false,
                                          retained,&history,.2f));
    AIVERSE_TEST_CHECK(retained.size()==2);
    AIVERSE_TEST_CHECK(retained[0].node!=0 && retained[1].node!=0);
    // Unmodified CPU selection would have requested only the parent,
    // potentially evicting the children this frame still uses.
    AIVERSE_TEST_CHECK(source.collectResidencyDemands(mat4::identity(),{pass},false,
                                          unstable));
    AIVERSE_TEST_CHECK(unstable.size()==1 && unstable[0].node==0);
    AIVERSE_TEST_CHECK(source.updateResidency(retained,&error));
    AIVERSE_TEST_CHECK(source.prepareModel(mat4::identity(),{pass},false,alias,
                               &error,&history,.2f));
    AIVERSE_TEST_CHECK(alias.meshes[0].primitives.size()==2);
    alias=Model{};
    source.shutdown(dev);
    dev.destroyBuffer(model.vb);
    dev.destroyBuffer(model.ib);
    AIVERSE_TEST_CHECK(dev.data_.empty());
}

static void testPortableTemporalHysteresis(gfx::Backend backend) {
    Recorder dev(backend,false);
    Model original=makeModel();
    const ModelAsset asset=makeAsset();
    gfx::BufferDesc desc{};
    desc.type=gfx::BufferType::Vertex;
    desc.size=original.vertices.size()*sizeof(ModelVertex);
    desc.data=original.vertices.data();
    original.vb=dev.createBuffer(desc);
    desc.type=gfx::BufferType::Index;
    desc.size=original.indices.size()*sizeof(uint32_t);
    desc.data=original.indices.data();
    original.ib=dev.createBuffer(desc);
    std::string error;
    PortableSource staged;
    AIVERSE_TEST_CHECK(staged.stage(dev,original,asset,&error));
    PortableLodHistory cameraA,cameraB;
    PortablePassView pass{mat4::identity(),800,600,true,1.f};
    const auto& bounds=asset.primitives[0].geometry.bounds[0];
    const float errorPixels=geometryErrorPixels(
        pass.viewProjection,
        {bounds.min[0],bounds.min[1],bounds.min[2]},
        {bounds.max[0],bounds.max[1],bounds.max[2]},
        asset.primitives[0].geometry.nodes[0].geometricError,
        pass.width,pass.height,pass.clipDepthZeroToOne);
    AIVERSE_TEST_CHECK(std::isfinite(errorPixels) && errorPixels>0.f);
    Model alias;
    auto drawAt=[&](PortableLodHistory& state,float threshold) {
        pass.errorThresholdPixels=errorPixels*threshold;
        AIVERSE_TEST_CHECK(staged.prepareModel(mat4::identity(),{pass},false,
            alias,&error,&state,.2f));
        return alias.meshes[0].primitives.size();
    };
    // Camera A remembers fine frontier when the noisy error crosses
    // the ordinary threshold but NOT the wider coarsening threshold.
    AIVERSE_TEST_CHECK(drawAt(cameraA,.95f)==2);
    AIVERSE_TEST_CHECK(cameraA.states.size()==1);
    AIVERSE_TEST_CHECK(drawAt(cameraA,1.08f)==2);
    AIVERSE_TEST_CHECK(drawAt(cameraA,.99f)==2);
    AIVERSE_TEST_CHECK(drawAt(cameraA,1.30f)==1); // true coarsening threshold
    AIVERSE_TEST_CHECK(drawAt(cameraA,.94f)==1); // true refinement threshold
    AIVERSE_TEST_CHECK(drawAt(cameraA,.70f)==2);
    AIVERSE_TEST_CHECK(staged.stats().hysteresisTransitions>=2);

    // Independent scene instance with same source and pass: cold-start
    // selects coarse despite camera A remaining fine.
    AIVERSE_TEST_CHECK(drawAt(cameraB,1.08f)==1);
    AIVERSE_TEST_CHECK(drawAt(cameraA,1.08f)==2);
    const auto snapshot=cameraA.states;
    const auto previousAlias=alias.meshes[0].primitives.size();

    // Mid-epoch RHI/source loss is transactional: last alias and history
    // are unchanged, so no spurious next-frame LOD oscillation.
    dev.healthy_=false;
    AIVERSE_TEST_CHECK(!staged.prepareModel(mat4::identity(),{pass},false,
        alias,&error,&cameraA,.2f));
    AIVERSE_TEST_CHECK(alias.meshes[0].primitives.size()==previousAlias);
    AIVERSE_TEST_CHECK(cameraA.states==snapshot);
    dev.healthy_=true;

    // A different pass count (main+sun) creates independent camera slots;
    // force-finest reflection resets all retained view histories.
    AIVERSE_TEST_CHECK(staged.prepareModel(mat4::identity(),{pass,pass},false,
        alias,&error,&cameraA,.2f));
    AIVERSE_TEST_CHECK(cameraA.passCount==2 && cameraA.states.size()==2);
    AIVERSE_TEST_CHECK(staged.prepareModel(mat4::identity(),{},true,alias,
        &error,&cameraA,.2f));
    AIVERSE_TEST_CHECK(cameraA.states.empty() && cameraA.source==nullptr);
    AIVERSE_TEST_CHECK(drawAt(cameraA,1.08f)==1); // reset -> true cold start

    // Old direct API remains zero-hysteresis even with a history supplied;
    // disabling the feature invalidates temporal state.
    pass.errorThresholdPixels=errorPixels*.99f;
    AIVERSE_TEST_CHECK(staged.prepareModel(mat4::identity(),{pass},false,
        alias,&error,&cameraA,0.f));
    AIVERSE_TEST_CHECK(alias.meshes[0].primitives.size()==2);
    AIVERSE_TEST_CHECK(cameraA.states.empty());
    alias=Model{};
    staged.shutdown(dev);
    dev.destroyBuffer(original.vb);
    dev.destroyBuffer(original.ib);
    AIVERSE_TEST_CHECK(dev.data_.empty());
}

static void testStreamingFrameTelemetryDelta() {
    IndexResidencyStats before{};
    before.gpuTransferBytes=120;
    before.uploadedBytes=80;
    before.uploads=3;
    before.evictions=1;
    before.deferredDemands=4;
    before.failedUploads=2;
    auto after=before;
    after.gpuTransferBytes=152; // failed transaction may still write bytes
    after.uploadedBytes=80; // no published pages
    after.uploads=3;
    after.evictions=1;
    after.deferredDemands=6;
    after.failedUploads=3;
    auto delta=indexResidencyFrameDelta(before,after);
    AIVERSE_TEST_CHECK(delta.gpuTransferBytes==32 && delta.uploadedBytes==0);
    AIVERSE_TEST_CHECK(delta.promotions==0 && delta.evictions==0);
    AIVERSE_TEST_CHECK(delta.deferredDemands==2 && delta.failedUploads==1);
    const auto unchanged=indexResidencyFrameDelta(after,after);
    AIVERSE_TEST_CHECK(unchanged.gpuTransferBytes==0 && unchanged.failedUploads==0);
    IndexResidencyStats reset{};
    delta=indexResidencyFrameDelta(after,reset);
    AIVERSE_TEST_CHECK(delta.gpuTransferBytes==0 && delta.evictions==0);
    reset.gpuTransferBytes=300;
    reset.uploadedBytes=100;
    reset.uploads=5;
    reset.evictions=2;
    delta=indexResidencyFrameDelta(after,reset);
    AIVERSE_TEST_CHECK(delta.gpuTransferBytes==148 && delta.uploadedBytes==20);
    AIVERSE_TEST_CHECK(delta.promotions==2 && delta.evictions==1);
}

static void testPortableReliefProvenance(){
    Recorder dev(gfx::Backend::Metal,false),foreign(gfx::Backend::Metal,false);
    auto source=std::make_unique<Model>(makeModel());
    gfx::BufferDesc bd{};bd.type=gfx::BufferType::Vertex;bd.size=source->vertices.size()*sizeof(ModelVertex);bd.data=source->vertices.data();
    source->vb=dev.createBuffer(bd);bd.type=gfx::BufferType::Index;bd.size=source->indices.size()*sizeof(uint32_t);bd.data=source->indices.data();
    source->ib=dev.createBuffer(bd);
    auto& mat=source->materials[0];mat.normalTex=0;mat.macroDerivedHeightTex=1;
    mat.macro.mode=macro::MaterialMode::Normal;mat.macro.maxDetail=2;
    auto pixels=std::make_shared<const std::vector<uint8_t>>(16,128);
    source->images.resize(2);auto& normal=source->images[0];auto& height=source->images[1];
    normal.width=normal.height=height.width=height.height=2;
    normal.tex={101};height.tex={102};normal.sourcePixelGeneration=pixels;height.nearest=true;
    height.macroNormalRelief=std::make_shared<const MacroNormalReliefSource>(MacroNormalReliefSource{
        normal.sourcePixelGeneration,mat.normalScale,mat.macro.tileMetresU,mat.macro.tileMetresV,mat.macro.maxDisplacementMetres});
    const auto asset=makeAsset();PortableSource portable;std::string error;
    const PortablePassView pass{mat4::identity(),128,128,true,1000.f};Model alias;
    AIVERSE_TEST_CHECK(portable.stage(dev,*source,asset,&error));
    AIVERSE_TEST_CHECK(portable.prepareModel(mat4::identity(),{pass},false,alias,&error));
    AIVERSE_TEST_CHECK(macro::resolvedHeightReliefTexture(alias,mat,&dev).id==102);
    AIVERSE_TEST_CHECK(!macro::resolvedHeightReliefTexture(alias,mat,&foreign).valid());
    Model fake;fake.images=alias.images;
    AIVERSE_TEST_CHECK(!macro::resolvedHeightReliefTexture(fake,mat,&dev).valid());
    Model changed=alias;changed.images[1].width=3;
    AIVERSE_TEST_CHECK(!macro::resolvedHeightReliefTexture(changed,mat,&dev).valid());
    // Source copies cannot keep the original address epoch alive.
    Model copy=*source;const auto savedMat=mat;
    AIVERSE_TEST_CHECK(!copy.hasPortableImageAlias());
    const auto retainedProof=alias.portableImageAliasProof.lock();
    AIVERSE_TEST_CHECK(retainedProof&&retainedProof->source(&dev)==source.get());
    portable.shutdown(dev);
    AIVERSE_TEST_CHECK(!retainedProof->source(&dev));
    AIVERSE_TEST_CHECK(!macro::resolvedHeightReliefTexture(alias,savedMat,&dev).valid());
    AIVERSE_TEST_CHECK(portable.stage(dev,*source,asset,&error));
    Model current;AIVERSE_TEST_CHECK(portable.prepareModel(mat4::identity(),{pass},false,current,&error));
    AIVERSE_TEST_CHECK(macro::resolvedHeightReliefTexture(current,savedMat,&dev).valid());
    source->markMaterialChanged();AIVERSE_TEST_CHECK(!portable.validFor(*source));
    AIVERSE_TEST_CHECK(!macro::resolvedHeightReliefTexture(current,savedMat,&dev).valid());
    portable.shutdown(dev);AIVERSE_TEST_CHECK(portable.stage(dev,*source,asset,&error));
    AIVERSE_TEST_CHECK(portable.prepareModel(mat4::identity(),{pass},false,current,&error));
    // Diagnostic CPU-only source destruction: manually retire the fake RHI
    // buffers after sidecar shutdown; do not draw from an invalid source.
    const auto vb=source->vb,ib=source->ib;source.reset();
    AIVERSE_TEST_CHECK(!macro::resolvedHeightReliefTexture(current,savedMat,&dev).valid());
    AIVERSE_TEST_CHECK(!portable.prepareModel(mat4::identity(),{pass},false,current,&error));
    portable.shutdown(dev);dev.destroyBuffer(vb);dev.destroyBuffer(ib);
    AIVERSE_TEST_CHECK(dev.data_.empty());
}

static void testCompactedCasterCapture(){
    Recorder dev(gfx::Backend::Metal,false);
    Model source=makeModel();auto asset=makeAsset();
    gfx::BufferDesc desc{};desc.type=gfx::BufferType::Vertex;
    desc.size=source.vertices.size()*sizeof(ModelVertex);desc.data=source.vertices.data();
    source.vb=dev.createBuffer(desc);desc.type=gfx::BufferType::Index;
    desc.size=source.indices.size()*sizeof(uint32_t);desc.data=source.indices.data();
    source.ib=dev.createBuffer(desc);
    PortableSource staged;staged.setCompactSelection(true);
    std::string error;AIVERSE_TEST_CHECK(staged.stage(dev,source,asset,&error));
    AIVERSE_TEST_CHECK(staged.compactSelection());
    Model refusedAuxiliary;
    const PortablePassView auxiliaryPass{mat4::identity(),800,600,true,1.f};
    AIVERSE_TEST_CHECK(!staged.prepareResidentViewAlias(mat4::identity(),{auxiliaryPass},false,refusedAuxiliary,&error));
    AIVERSE_TEST_CHECK(!refusedAuxiliary.vb.valid());
    // The compressed immutable store is the actual compact upload source.
    asset.primitives[0].geometry.indices.clear();
    PortableCompactBuffer compact;
    PortableCpuIndexCapture captured;
    Model alias;
    const PortablePassView fine{mat4::identity(),800,600,true,.01f};
    const auto world=mat4::translate({1,0,0});
    AIVERSE_TEST_CHECK(staged.prepareModel(world,{fine},false,alias,&error,nullptr,0,&compact,&captured));
    AIVERSE_TEST_CHECK(captured.valid()&&captured.indexCount()==6&&compact.uploads==1);
    const auto idx=staged.capturedCpuIndices(alias,world,captured,0,0);
    AIVERSE_TEST_CHECK(idx.size()==6&&idx[0]==0&&idx[4]==3);
    std::vector<GeometryClipmapLumaSceneCaster> casters;
    AIVERSE_TEST_CHECK(appendLumaPortableStrataCasters(staged,alias,world,captured,casters,2)&&casters.size()==2);
    AIVERSE_TEST_CHECK(staged.capturedCpuVertices(alias,mat4::identity(),captured).empty());
    AIVERSE_TEST_CHECK(staged.prepareModel(world,{fine},false,alias,&error,nullptr,0,&compact,&captured));
    AIVERSE_TEST_CHECK(captured.valid()&&compact.uploads==1&&compact.reuses==1);
    // Deliberately invalidate the exact comparison despite same signature.
    compact.verifiedCpuIndices[0]=3;
    AIVERSE_TEST_CHECK(staged.prepareModel(world,{fine},false,alias,&error,nullptr,0,&compact,&captured));
    AIVERSE_TEST_CHECK(captured.valid()&&compact.uploads==2);
    PortableCpuIndexCapture tooSmall(3);
    AIVERSE_TEST_CHECK(staged.prepareModel(world,{fine},false,alias,&error,nullptr,0,&compact,&tooSmall));
    AIVERSE_TEST_CHECK(!tooSmall.valid()&&staged.capturedCpuVertices(alias,world,captured).empty());
    alias=Model{};compact.release(dev);staged.shutdown(dev);
    dev.destroyBuffer(source.vb);dev.destroyBuffer(source.ib);
    AIVERSE_TEST_CHECK(dev.data_.empty());
}
static void testExactResidentReceiverReceipt(){
    for(bool wrongWinding:{false,true}){
        Recorder dev(gfx::Backend::Metal,false);
        Model source=makeModel();source.uploadPrepared=true;
        auto asset=makeAsset();
        if(wrongWinding)std::swap(asset.primitives[0].geometry.indices[6],
                                  asset.primitives[0].geometry.indices[7]);
        PortableSource staged;
        staged.prepareSunVsmLeafProof(source,asset);
        gfx::BufferDesc desc{};desc.type=gfx::BufferType::Vertex;
        desc.size=source.vertices.size()*sizeof(ModelVertex);desc.data=source.vertices.data();
        source.vb=dev.createBuffer(desc);desc.type=gfx::BufferType::Index;
        desc.size=source.indices.size()*sizeof(uint32_t);desc.data=source.indices.data();
        source.ib=dev.createBuffer(desc);
        std::string error;AIVERSE_TEST_CHECK(staged.stage(dev,source,asset,&error));
        dev.testSubmissionFence_=5;dev.testCompletedFence_=4;
        const auto world=mat4::identity();
        const std::vector<PortablePassView> passes{{mat4::identity(),800,600,true,1.f}};
        auto packet=staged.prepareResidentViewPacket(9,world,passes,true,&error);
        AIVERSE_TEST_CHECK(packet&&packet->matches(dev,9,world,passes,true));
        AIVERSE_TEST_CHECK(packet->matchesExactReceiver(dev,source,9,world,world,800,600,true)==!wrongWinding);
        AIVERSE_TEST_CHECK(!packet->matchesExactReceiver(dev,source,10,world,world,800,600,true)&&
            !packet->matchesExactReceiver(dev,source,9,world,world,801,600,true)&&
            !packet->matchesExactReceiver(dev,source,9,world,world,800,600,false));
        auto coarse=staged.prepareResidentViewPacket(9,world,passes,false,&error);
        AIVERSE_TEST_CHECK(coarse&&!coarse->matchesExactReceiver(dev,source,9,world,world,800,600,true));
        // A post-upload call must not replace the live pre-upload proof.
        staged.prepareSunVsmLeafProof(source,asset);
        AIVERSE_TEST_CHECK(packet->matchesExactReceiver(dev,source,9,world,world,800,600,true)==!wrongWinding);
        source.markMaterialChanged();
        AIVERSE_TEST_CHECK(!packet->matchesExactReceiver(dev,source,9,world,world,800,600,true));
        packet.reset();coarse.reset();staged.shutdown(dev);
        dev.destroyBuffer(source.vb);dev.destroyBuffer(source.ib);
        AIVERSE_TEST_CHECK(dev.data_.empty());
    }
}

static void testCoarseResidentReceiverReceipt(){
    for(bool foreignParent:{false,true}){
        Recorder dev(gfx::Backend::Metal,false);
        Model source=makeModel();
        source.vertices.resize(6);
        source.vertices[4].pos={0,0,.4f};
        source.vertices[5].pos={.1f,0,.4f}; // not part of original primitive
        source.indices={0,1,4,1,3,4,3,2,4,2,0,4};
        auto& p=source.meshes[0].primitives[0];
        p.indexCount=12;p.vertexCount=6;source.finalize();source.uploadPrepared=true;
        auto asset=makeAsset();auto& g=asset.primitives[0].geometry;
        g.indices={0,1,2,1,3,2,0,1,4,1,3,4,3,2,4,2,0,4};
        if(foreignParent)g.indices[0]=5;
        g.nodes[1].firstIndex=6;g.nodes[1].indexCount=6;
        g.nodes[2].firstIndex=12;g.nodes[2].indexCount=6;
        PortableSource staged;staged.prepareSunVsmLeafProof(source,asset);
        gfx::BufferDesc desc{};desc.type=gfx::BufferType::Vertex;
        desc.size=source.vertices.size()*sizeof(ModelVertex);desc.data=source.vertices.data();
        source.vb=dev.createBuffer(desc);desc.type=gfx::BufferType::Index;
        desc.size=source.indices.size()*sizeof(uint32_t);desc.data=source.indices.data();
        source.ib=dev.createBuffer(desc);
        std::string error;AIVERSE_TEST_CHECK(staged.stage(dev,source,asset,&error));
        dev.testSubmissionFence_=6;dev.testCompletedFence_=5;
        const auto world=mat4::identity();
        const std::vector<PortablePassView> coarse{{world,800,600,true,10000.f}},
            fine{{world,800,600,true,.01f}};
        auto packet=staged.prepareResidentViewPacket(9,world,coarse,false,&error);
        AIVERSE_TEST_CHECK(packet&&packet->model().meshes[0].primitives.size()==1);
        AIVERSE_TEST_CHECK(packet->matchesCoarseReceiver(dev,source,9,world,world,800,600,true)==!foreignParent);
        AIVERSE_TEST_CHECK(!packet->matchesExactReceiver(dev,source,9,world,world,800,600,true));
        AIVERSE_TEST_CHECK(packet->matchesCoarseReceiverRaster(dev,packet->model(),9,world,800,600,true)==!foreignParent);
        AIVERSE_TEST_CHECK(!packet->matchesCoarseReceiverRaster(dev,source,9,world,800,600,true)&&
            !packet->matchesCoarseReceiverRaster(dev,packet->model(),10,world,800,600,true)&&
            !packet->matchesCoarseReceiverRaster(dev,packet->model(),9,world,801,600,true)&&
            !packet->matchesCoarseReceiverRaster(dev,packet->model(),9,world,800,600,false));
        if(!foreignParent)AIVERSE_TEST_CHECK(packet->originalTriangles()==4&&packet->selectedTriangles()==2);
        auto exact=staged.prepareResidentViewPacket(9,world,fine,true,&error);
        AIVERSE_TEST_CHECK(exact&&exact->matchesExactReceiver(dev,source,9,world,world,800,600,true));
        auto noSaving=staged.prepareResidentViewPacket(9,world,fine,false,&error);
        AIVERSE_TEST_CHECK(noSaving&&!noSaving->matchesCoarseReceiver(dev,source,9,world,world,800,600,true));
        AIVERSE_TEST_CHECK(!packet->matchesCoarseReceiver(dev,source,10,world,world,800,600,true));
        dev.testCompletedFence_=6;
        AIVERSE_TEST_CHECK(!packet->matchesCoarseReceiver(dev,source,9,world,world,800,600,true));
        AIVERSE_TEST_CHECK(!packet->matchesCoarseReceiverRaster(dev,packet->model(),9,world,800,600,true));
        packet.reset();exact.reset();noSaving.reset();staged.shutdown(dev);
        dev.destroyBuffer(source.vb);dev.destroyBuffer(source.ib);
        AIVERSE_TEST_CHECK(dev.data_.empty());
    }
}

static void testResidentBenchmarkPolicy(){
    using S=SunVsmResidentSelection;
    for(bool fixed:{false,true})for(bool checked:{false,true})
        for(bool resident:{false,true})for(bool experiment:{false,true}){
            const auto normal=sunVsmResidentBenchmarkPolicy(fixed,checked,resident,experiment,"","");
            AIVERSE_TEST_CHECK(normal.selection==S::ExactOnly&&!normal.refused);
            const auto diagnostic=sunVsmResidentBenchmarkPolicy(fixed,checked,resident,experiment,"directional","8");
            if(fixed&&checked&&resident&&experiment)
                AIVERSE_TEST_CHECK(diagnostic.selection==S::PreferCoarseDirectional&&!diagnostic.refused&&diagnostic.errorPixels==8.f);
            else AIVERSE_TEST_CHECK(diagnostic.selection==S::ExactOnly&&diagnostic.refused);
        }
    AIVERSE_TEST_CHECK(sunVsmResidentBenchmarkPolicy(true,true,true,true,"conventional","").selection==
        S::PreferCoarseConventional);
    for(auto invalid:{"0","-1","nan","65","1.5","8junk"," 8"})
        AIVERSE_TEST_CHECK(sunVsmResidentBenchmarkPolicy(true,true,true,true,"directional",invalid).refused);
    AIVERSE_TEST_CHECK(sunVsmResidentBenchmarkPolicy(true,true,true,true,"on","8").refused);
    AIVERSE_TEST_CHECK(sunVsmResidentBenchmarkPolicy(true,true,true,true,"off","bad").selection==S::ExactOnly);
}
static void testResidentRasterRoles(){
    using Role=SunVsmResidentRasterRole;
    for(int phase=0;phase<=4;++phase)for(bool main:{false,true})
        for(bool aux:{false,true})for(bool capture:{false,true}){
            const auto allows=[&](Role role){
                return sunVsmResidentRasterAllowed(role,phase,main,aux,capture);
            };
            AIVERSE_TEST_CHECK(allows(Role::Ordinary));
            const bool original=allows(Role::OriginalShadowAndAuxiliary);
            const bool coarse=allows(Role::CameraReceiver);
            AIVERSE_TEST_CHECK(!(original&&coarse));
            if(phase==0)AIVERSE_TEST_CHECK(original&&!coarse);
            else if(phase==1&&main&&(!aux||capture))AIVERSE_TEST_CHECK(!original&&coarse);
            else if(phase==1&&!main&&aux)AIVERSE_TEST_CHECK(original&&!coarse);
            else AIVERSE_TEST_CHECK(!original&&!coarse);
        }
}

static void testResidentRasterPassAccounting(){
    using P=SunVsmResidentRasterPass;using R=SunVsmResidentRasterRole;
    const auto pass=[](int phase,bool main,bool aux,bool far=false,bool probe=false,
                       bool mirror=false,bool material=false,bool surface=false){
        return sunVsmResidentRasterPass(phase,main,aux,far,probe,mirror,material,surface);
    };
    AIVERSE_TEST_CHECK(pass(0,true,false)==P::SunNear);
    AIVERSE_TEST_CHECK(pass(0,true,true,true)==P::SunFar);
    AIVERSE_TEST_CHECK(pass(0,true,true)==P::Spot);
    AIVERSE_TEST_CHECK(pass(0,false,true,false,true)==P::ProbeShadow);
    AIVERSE_TEST_CHECK(pass(1,false,true)==P::WaterReflection);
    AIVERSE_TEST_CHECK(pass(1,false,true,false,false,true)==P::PlanarMirror);
    AIVERSE_TEST_CHECK(pass(1,false,true,false,true)==P::ProbeColour);
    AIVERSE_TEST_CHECK(pass(1,true,false)==P::Camera);
    AIVERSE_TEST_CHECK(pass(1,true,true,false,false,false,true)==P::MaterialReceiver);
    AIVERSE_TEST_CHECK(pass(1,true,true,false,false,false,false,true)==P::SurfaceReceiver);
    AIVERSE_TEST_CHECK(pass(2,true,false)==P::Count&&pass(1,true,true)==P::Count);
    SunVsmResidentRasterStats stats;
    stats.record(R::Ordinary,P::Camera,20);
    stats.record(R::OriginalShadowAndAuxiliary,P::SunNear,4);
    stats.record(R::CameraReceiver,P::Camera,2);
    stats.record(R::CameraReceiver,P::Count,1);
    AIVERSE_TEST_CHECK(stats.originalTriangles[size_t(P::SunNear)]==4&&
        stats.receiverTriangles[size_t(P::Camera)]==2&&
        stats.originalTriangles[size_t(P::Camera)]==0&&stats.unexpectedPasses==1);
}

// Mesh pages: the source keeps no VB/IB at all. Vertex records and indices
// stream from a version 2 archive; the alias binds the vertex arena with
// base vertex 0 and each primitive names its own arena records.
static void testMeshPagePortable(gfx::Backend backend) {
    Recorder dev(backend,false);
    const Model full=makeModel();
    Model source=makeModel();
    std::vector<ModelVertex>().swap(source.vertices);
    std::vector<uint32_t>().swap(source.indices);
    const auto asset=makeAsset();
    const auto folder=std::filesystem::temp_directory_path()/
        ("strata-portable-mesh-"+std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(folder);
    const auto path=(folder/"relief.strataidx").string();
    std::string error;
    AIVERSE_TEST_CHECK(DiskIndexPages::writeArchive(path,asset,&error,full.vertices));
    auto open=[&]{
        auto disk=std::make_shared<DiskIndexPages>();
        AIVERSE_TEST_CHECK(disk->open(path,asset,4096,16,&error));
        return disk;
    };
    {
        PortableSource plain; // no opt-in: a bufferless source is refused
        AIVERSE_TEST_CHECK(!plain.stage(dev,source,asset,&error,96,true,0,open()));
        PortableSource noArchive;
        noArchive.setVertexStreaming(16*60);
        AIVERSE_TEST_CHECK(!noArchive.stage(dev,source,asset,&error,96,true,0,{}));
        AIVERSE_TEST_CHECK(!noArchive.stage(dev,source,asset,&error,0,true,0,open()));
        AIVERSE_TEST_CHECK(dev.data_.empty());
    }
    PortableSource staged;
    staged.setVertexStreaming(16*60);
    AIVERSE_TEST_CHECK(staged.stage(dev,source,asset,&error,96,true,0,open()));
    AIVERSE_TEST_CHECK(staged.vertexStreaming() && staged.stats().streamingVertices);
    AIVERSE_TEST_CHECK(staged.stats().residentVertexBytes==4*60);
    AIVERSE_TEST_CHECK(dev.allocs==2); // index arena + vertex arena, nothing else
    PortablePassView fine{mat4::identity(),800,600,true,.01f};
    Model alias;
    AIVERSE_TEST_CHECK(staged.prepareModel(mat4::identity(),{fine},false,alias,&error));
    AIVERSE_TEST_CHECK(alias.vb.valid() && alias.vb!=alias.ib);
    AIVERSE_TEST_CHECK(alias.ib==staged.indexBuffer() && alias.gpuBaseVertex==0);
    AIVERSE_TEST_CHECK(alias.meshes[0].primitives.size()==1);
    AIVERSE_TEST_CHECK(alias.meshes[0].primitives[0].firstVertex==0 &&
                       alias.meshes[0].primitives[0].vertexCount==4);
    const auto vertexArena=alias.vb;
    std::vector<IndexDemand> demands;
    AIVERSE_TEST_CHECK(staged.collectResidencyDemands(mat4::identity(),{fine},false,demands));
    bool streamed=false;
    for(int i=0;i<4000 && !streamed;++i){
        AIVERSE_TEST_CHECK(staged.updateResidency(demands,&error));
        AIVERSE_TEST_CHECK(staged.prepareModel(mat4::identity(),{fine},false,alias,&error));
        streamed=alias.meshes[0].primitives.size()==2;
        if(!streamed)std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    AIVERSE_TEST_CHECK(streamed);
    AIVERSE_TEST_CHECK(alias.vb==vertexArena && alias.gpuBaseVertex==0);
    const auto& left=alias.meshes[0].primitives[0];
    const auto& right=alias.meshes[0].primitives[1];
    AIVERSE_TEST_CHECK(left.firstVertex==4 && left.vertexCount==3);
    AIVERSE_TEST_CHECK(right.firstVertex==7 && right.vertexCount==3);
    // Every drawn index lands inside its primitive's own records, and the
    // record there is the exact source vertex of the original triangle.
    const auto& ib=dev.data_[alias.ib.id];
    const auto& vb=dev.data_[vertexArena.id];
    for(const auto* prim:{&left,&right})
        for(uint32_t k=0;k<prim->indexCount;++k){
            uint32_t index=0;
            std::memcpy(&index,ib.data()+size_t(prim->firstIndex+k)*4,4);
            AIVERSE_TEST_CHECK(index>=prim->firstVertex &&
                               index<prim->firstVertex+prim->vertexCount);
            const uint32_t original=asset.primitives[0].geometry.indices[
                asset.primitives[0].geometry.nodes[prim==&left?1:2].firstIndex+k];
            AIVERSE_TEST_CHECK(std::memcmp(vb.data()+size_t(index)*60,
                &full.vertices[original],60)==0);
        }
    AIVERSE_TEST_CHECK(staged.stats().residentVertexBytes==10*60);
    // CPU captures read the source arrays, which do not exist here.
    PortableCpuIndexCapture captured;
    AIVERSE_TEST_CHECK(staged.prepareModel(mat4::identity(),{fine},false,alias,&error,nullptr,0,nullptr,&captured));
    AIVERSE_TEST_CHECK(!captured.valid());
    alias=Model{};
    staged.shutdown(dev);
    AIVERSE_TEST_CHECK(dev.data_.empty());
    // The immutable GLES3 path cannot stream: refused, host keeps full geometry.
    Recorder gles(gfx::Backend::GLES3,false);
    PortableSource fallback;
    fallback.setVertexStreaming(16*60);
    AIVERSE_TEST_CHECK(!fallback.stage(gles,source,asset,&error,96,true,0,open()));
    AIVERSE_TEST_CHECK(gles.data_.empty());
    std::filesystem::remove_all(folder);
}
int main(){
    testMeshPagePortable(gfx::Backend::Vulkan);
    testMeshPagePortable(gfx::Backend::Metal);
    testResidentBenchmarkPolicy();
    testResidentRasterPassAccounting();
    testResidentRasterRoles();
    testCoarseResidentReceiverReceipt();
    testExactResidentReceiverReceipt();
    testCompactedCasterCapture();
    testPortableReliefProvenance();
    testStreamingFrameTelemetryDelta();
    testStreamedTemporalDemands();
    testPortableTemporalHysteresis(gfx::Backend::Metal);
    testPortableTemporalHysteresis(gfx::Backend::Vulkan);
    testPortableTemporalHysteresis(gfx::Backend::GLES3);
    testIncrementalPortable(gfx::Backend::Metal);
    testIncrementalPortable(gfx::Backend::Vulkan);
    testStreamedPortable(gfx::Backend::GLES3);
    testStreamedPortable(gfx::Backend::Vulkan);
    testLegacyClusteredSource(gfx::Backend::GLES3);
    testLegacyClusteredSource(gfx::Backend::Vulkan);
    testBackend(gfx::Backend::GLES3,false);
    testBackend(gfx::Backend::Vulkan,true);
    testBackend(gfx::Backend::Metal,true);
    testBackend(gfx::Backend::GL33,false);
    return 0;
}
