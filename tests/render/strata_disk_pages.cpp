// STRATA Stage 15.3 disk-to-GPU index-page contracts.
// Native CTest execution is deferred until the final combined build.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "engine/render/StrataDiskPages.h"
#include "engine/render/GeometryScene.h"
#include "engine/render/StrataIndexResidency.h"
#include "engine/render/StrataView.h"
#include <cassert>
#include <cmath>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <span>
#include <string>
#include <thread>
#include <vector>

using namespace aiverse;
using namespace aiverse::render;
using namespace aiverse::render::strata;

class DiskRecorder final : public gfx::Device {
public:
    gfx::DeviceInfo info_{gfx::Backend::Vulkan,true,false,"STRATA disk recorder"};
    std::string error_;
    uint32_t next_=1, allocations_=0;
    uint64_t transfers_=0, serial_=1, completed_=0;
    bool failUpload_=false;
    std::map<uint32_t,std::vector<uint8_t>> buffers_;
    const gfx::DeviceInfo& info() const override {return info_;}
    const std::string& lastError() const override {return error_;}
    uint64_t frameSerial() const override {return serial_;}
    uint64_t completedFrameSerial() const override {return completed_;}
    gfx::BufferHandle createBuffer(const gfx::BufferDesc& d) override {
        if(!d.size || d.type!=gfx::BufferType::Storage)return {};
        gfx::BufferHandle h{next_++};
        buffers_[h.id].resize(d.size);
        if(d.data)std::memcpy(buffers_[h.id].data(),d.data,d.size);
        ++allocations_;
        return h;
    }
    bool updateSharedBufferChecked(gfx::BufferHandle h,const void* data,
                                   size_t size,size_t offset=0) override {
        if(failUpload_){failUpload_=false;return false;}
        auto it=buffers_.find(h.id);
        if(it==buffers_.end() || !data ||
           offset>it->second.size() || size>it->second.size()-offset)
            return false;
        std::memcpy(it->second.data()+offset,data,size);
        transfers_+=size;
        return true;
    }
    void updateBuffer(gfx::BufferHandle,const void*,size_t,size_t=0) override {
        assert(false && "only checked GPU upload path is allowed");
    }
    void destroyBuffer(gfx::BufferHandle h) override {buffers_.erase(h.id);}
    gfx::TextureHandle createTexture(const gfx::TextureDesc&) override {return {};}
    void updateTexture(gfx::TextureHandle,int,int,int,int,const void*,int) override {}
    void destroyTexture(gfx::TextureHandle) override {}
    gfx::ShaderHandle createShader(const gfx::ShaderDesc&) override{return {};}
    void destroyShader(gfx::ShaderHandle) override {}
    gfx::PipelineHandle createPipeline(const gfx::PipelineDesc&) override{return {};}
    void destroyPipeline(gfx::PipelineHandle) override{}
    void beginFrame(int,int) override{}
    void endFrame() override{}
    void beginPass(const gfx::PassDesc&) override{}
    void endPass() override{}
    void setViewport(const gfx::Rect&) override{}
    void setScissor(const gfx::Rect&) override{}
    void setPipeline(gfx::PipelineHandle) override{}
    void setVertexBuffer(gfx::BufferHandle,size_t=0) override{}
    void setIndexBuffer(gfx::BufferHandle,size_t=0) override{}
    void setTexture(int,gfx::TextureHandle) override{}
    void setUniforms(int,const void*,size_t) override{}
    void draw(uint32_t,uint32_t=0) override{}
    void drawIndexed(uint32_t,uint32_t=0,int32_t=0,uint32_t=1) override{}
};
static ModelAsset makeAsset() {
    ModelAsset source;
    ModelPrimitiveAsset p;
    p.mesh=0;p.primitive=0;p.material=0;
    auto& g=p.geometry;
    g.indices={0,1,2,1,3,2,0,1,2,1,3,2};
    g.roots={0};
    g.nodes.resize(3);
    g.bounds.resize(3);
    g.nodes[0].firstChild=1;
    g.nodes[0].childCount=2;
    g.nodes[0].firstIndex=0;
    g.nodes[0].indexCount=6;
    g.nodes[0].geometricError=1.f;
    g.nodes[1].firstIndex=6;g.nodes[1].indexCount=3;
    g.nodes[2].firstIndex=9;g.nodes[2].indexCount=3;
    for(auto& n:g.nodes){n.resident=true;n.materialGroup=0;}
    for(auto& b:g.bounds)b={{-1.f,-1.f,-1.f},{1.f,1.f,1.f}};
    source.primitives.push_back(std::move(p));
    return source;
}
template<class Pred>
static bool within(Pred&& predicate) {
    for(int i=0;i<4000;++i){
        if(predicate())return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return predicate();
}
static void runDisk() {
    const auto folder=std::filesystem::temp_directory_path() /
        ("strata-stage153-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(folder);
    const auto key=DiskIndexPages::archiveFilename("../models/../../robot.glb");
    assert(key.find('/')==std::string::npos);
    assert(key.find('\\')==std::string::npos);
    const auto path=folder / key;
    const auto source=makeAsset();
    std::string error;
    assert(DiskIndexPages::writeArchive(path.string(),source,&error));
    assert(error.empty());
    const auto length=std::filesystem::file_size(path);

    {
        DiskIndexPages disk;
        assert(!disk.open(path.string(),source,12,16,&error));
        assert(!error.empty()); // 24 bytes required for BOTH siblings
        assert(disk.open(path.string(),source,48,16,&error));
        std::vector<uint32_t> root;
        assert(disk.readRoot(0,0,root,&error));
        assert(root==std::vector<uint32_t>({0,1,2,1,3,2}));
        assert(disk.stats().completedReads==1);
        disk.retainRequested({{0,1},{0,2}});
        assert(disk.request(0,1));
        assert(disk.request(0,1)); // duplicate must not queue twice
        assert(disk.request(0,2));
        assert(within([&] {
            std::vector<uint32_t> a,b;
            return disk.ready(0,1,a) && disk.ready(0,2,b);
        }));
        std::vector<uint32_t> first;
        assert(disk.ready(0,1,first));
        assert(first==std::vector<uint32_t>({0,1,2}));
        assert(disk.stats().requests==2);
        assert(disk.stats().readyBytes==24);
        disk.consume(0,1);
        disk.consume(0,2);
        assert(disk.stats().readyBytes==0);
        disk.retainRequested({{0,1}});
        assert(disk.request(0,1));
        disk.retainRequested({}); // camera moved; drop old prefetch
        assert(within([&]{return disk.stats().queued==0;}));
        assert(disk.stats().readyBytes==0);
        disk.close();
    }

    // Runtime GPU residency uses ARCHIVE roots and the async page bytes.
    {
        // Runtime copy only: the original import asset remains available
        // for subsequent stale-archive and corruption tests.
        auto runtime=makeAsset();
        auto disk=std::make_shared<DiskIndexPages>();
        assert(disk->open(path.string(),runtime,48,16,&error));
        DiskRecorder device;
        IndexResidency cache;
        assert(cache.initialize(device,runtime,48,&error,true,48,disk));
        const auto freed=runtime.primitives[0].geometry.discardCpuIndexPayload();
        assert(freed==12*sizeof(uint32_t));
        assert(runtime.primitives[0].geometry.indices.empty());
        ViewConfig view;
        view.objectToClip=mat4::identity();
        view.width=800;
        view.height=600;
        view.errorThresholdPixels=.01f;
        ViewPlan reference;
        assert(planView(runtime.primitives[0].geometry,view,reference,&error));
        assert(reference.ranges.size()==2);
        assert(cache.incrementalEnabled());
        assert(cache.stats().diskCompletedReads==1);
        assert(cache.resident(0,0) && !cache.resident(0,1));
        const auto handle=cache.buffer();
        assert(cache.update({{0,1,4.f}},&error));
        assert(!cache.resident(0,1)); // IO is nonblocking
        assert(within([&]{
            assert(cache.update({{0,1,4.f}},&error));
            return cache.resident(0,1) && cache.resident(0,2);
        }));
        assert(cache.buffer()==handle && device.allocations_==1);
        assert(cache.span(0,1).firstIndex==6);
        assert(cache.span(0,2).firstIndex==9);
        assert(cache.stats().diskBytesRead==48);
        assert(cache.stats().diskCompletedReads==3);
        assert(cache.stats().diskReadyBytes==0);
        cache.shutdown(device);
        assert(device.buffers_.empty());
        disk->close();
    }

    // Source fingerprint prevents a valid but stale archive from being used.
    {
        auto changed=makeAsset();
        changed.primitives[0].geometry.indices[11]=17;
        DiskIndexPages stale;
        assert(!stale.open(path.string(),changed,48,16,&error));
        assert(!error.empty());
    }

    // Corruption of one leaf must fail checksum without producing any
    // partially verified disk payload, while the original root stays good.
    {
        std::fstream edit(path,std::ios::binary|std::ios::in|std::ios::out);
        assert(edit);
        edit.seekg(std::streamoff(length-1),std::ios::beg);
        char original=0;
        edit.read(&original,1);
        assert(edit);
        edit.seekp(std::streamoff(length-1),std::ios::beg);
        const char corrupted=char(0xff);
        edit.write(&corrupted,1);
        edit.flush();
        assert(edit);
        edit.close();
        DiskIndexPages disk;
        assert(disk.open(path.string(),source,48,16,&error));
        std::vector<uint32_t> root;
        assert(disk.readRoot(0,0,root,&error));
        disk.retainRequested({{0,2}});
        assert(disk.request(0,2));
        assert(within([&]{return disk.failed(0,2);}));
        std::vector<uint32_t> unverified;
        assert(!disk.ready(0,2,unverified));
        assert(disk.stats().failedReads==1);
        // A failed read is not pinned forever: after a short request
        // backoff the page is retried, and a good read clears the failure.
        assert(!disk.request(0,2)); // backoff
        {
            std::fstream repair(path,std::ios::binary|std::ios::in|std::ios::out);
            assert(repair);
            repair.seekp(std::streamoff(length-1),std::ios::beg);
            repair.write(&original,1);
            repair.flush();
            assert(repair);
        }
        bool retried=false;
        for(int i=0;i<8 && !retried;++i)retried=disk.request(0,2);
        assert(retried);
        std::vector<uint32_t> repaired;
        assert(within([&]{return disk.ready(0,2,repaired);}));
        assert(repaired==std::vector<uint32_t>({1,3,2}));
        assert(!disk.failed(0,2));
        assert(disk.stats().failedReads==1);
        disk.consume(0,2);
        // Persistent corruption becomes permanent after bounded retries.
        {
            std::fstream again(path,std::ios::binary|std::ios::in|std::ios::out);
            assert(again);
            again.seekp(std::streamoff(length-1),std::ios::beg);
            again.write(&corrupted,1);
            again.flush();
            assert(again);
        }
        for(int i=0;i<200;++i){
            (void)disk.request(0,2);
            (void)within([&]{return disk.failed(0,2);});
        }
        assert(disk.failed(0,2));
        assert(!disk.request(0,2));
        assert(disk.stats().failedReads==6);
        disk.close();
    }

    // Broken magic rejects the archive at scene load (Legacy fallback).
    {
        std::fstream edit(path,std::ios::binary|std::ios::in|std::ios::out);
        assert(edit);
        edit.seekp(0);
        const char x='?';
        edit.write(&x,1);
        edit.close();
        DiskIndexPages broken;
        assert(!broken.open(path.string(),source,48,16,&error));
    }
    std::filesystem::remove_all(folder);
}
// Mesh pages (archive version 2): every node carries its own vertex records
// and local indices; residency streams both into two fixed GPU arenas and
// rebases indices onto the vertex arena, so no source VB/IB is needed.
static std::vector<ModelVertex> meshVertices() {
    std::vector<ModelVertex> v(4);
    for(size_t i=0;i<v.size();++i){
        v[i].pos={float(i),float(i)*2.f,-float(i)};
        v[i].nrm={0.f,1.f,0.f};
        v[i].uv={float(i)*.25f,1.f-float(i)*.25f};
        v[i].color=0xff8000ffu+uint32_t(i)*0x100u;
    }
    return v;
}
static bool sameRecord(const uint8_t* bytes,const ModelVertex& v) {
    return std::memcmp(bytes,&v,sizeof(ModelVertex))==0;
}
static void runSceneExport() {
    GeometryScene::validate(Json::parse(R"({"version":1,"instances":[],"strata":{"streaming":{"vertexBudgetMB":16}}})"));
    bool refused=false;
    try {
        GeometryScene::validate(Json::parse(R"({"version":1,"instances":[],"strata":{"streaming":{"vertexBudgetMB":1025}}})"));
    } catch (const std::runtime_error&) { refused=true; }
    assert(refused);
    assert(!DiskIndexPages::vertexBudgetBytes(0));
    assert(!DiskIndexPages::vertexBudgetBytes(1025));
    assert(DiskIndexPages::vertexBudgetBytes(2)==2097152);
    const auto folder=std::filesystem::temp_directory_path() /
        ("strata-scene-export-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const std::string key="../triangle.glb";
    Model source;
    source.vertices=meshVertices();
    source.vertices[2].pos={0,0,1};
    source.indices={0,1,2};
    source.materials.resize(1);
    source.meshes.resize(1);
    auto& prim=source.meshes.front().primitives.emplace_back();
    prim.material=0;
    prim.indexCount=prim.vertexCount=3;
    SceneStaging staging;
    std::string error;
    assert(!staging.writeDiskArchives(folder.string(),key,source,&error));
    assert(staging.stage(key,source));
    assert(staging.writeDiskArchives(folder.string(),key,source,&error));
    assert(staging.writeDiskArchives(folder.string()));
    const auto name=DiskIndexPages::meshArchiveFilename(key,source.vertices);
    assert(std::filesystem::path(name).filename()==name);
    DiskIndexPages mesh, legacy;
    const auto& asset=*staging.find(key);
    assert(mesh.open((folder/name).string(),asset,1048576,16,&error) && mesh.meshPages());
    MeshPage page;
    assert(mesh.readRoot(0,asset.primitives.front().geometry.roots.front(),page,&error));
    assert(page.vertices.size()==3 && page.indices.size()==3);
    assert(legacy.open((folder/DiskIndexPages::archiveFilename(key)).string(),asset,1048576,16,&error));
    assert(!legacy.meshPages());
    source.vertices.front().color^=1;
    assert(DiskIndexPages::meshArchiveFilename(key,source.vertices)!=name);
    mesh.close();
    legacy.close();
    std::filesystem::remove_all(folder);
}

static void runMeshPages() {
    const auto folder=std::filesystem::temp_directory_path() /
        ("strata-mesh-pages-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(folder);
    const auto path=folder / DiskIndexPages::archiveFilename("relief.glb");
    const auto source=makeAsset();
    const auto vertices=meshVertices();
    std::string error;

    // First-use relabelling: node 2 {1,3,2} becomes records {v1,v3,v2}.
    MeshPage page;
    const std::vector<uint32_t> leaf{1,3,2};
    assert(buildMeshPage(leaf,vertices,page));
    assert(page.indices==std::vector<uint32_t>({0,1,2}));
    assert(page.vertices.size()==3);
    assert(sameRecord(reinterpret_cast<const uint8_t*>(&page.vertices[1]),vertices[3]));
    const std::vector<uint32_t> missing{0,4,1};
    assert(!buildMeshPage(missing,vertices,page));
    assert(!DiskIndexPages::writeArchive(path.string(),source,&error,
                                         std::span(vertices).first(3)));

    assert(DiskIndexPages::writeArchive(path.string(),source,&error,vertices));
    // Header 40 + 3 directory entries 32 + payload: 4+3+3 records, 12 indices.
    const auto length=std::filesystem::file_size(path);
    assert(length==40+3*32+10*sizeof(ModelVertex)+12*sizeof(uint32_t));
    {
        DiskIndexPages disk;
        // A sibling group needs 2*(3 records + 3 indices) of staging.
        assert(!disk.open(path.string(),source,2*(3*60+12)-1,16,&error));
        assert(disk.open(path.string(),source,2*(3*60+12),16,&error));
        assert(disk.meshPages());
        assert(disk.pageVertices(0,0)==4 && disk.pageVertices(0,2)==3);
        assert(disk.pageVertices(0,9)==0);
        std::vector<uint32_t> indexOnly;
        assert(!disk.readRoot(0,0,indexOnly,&error)); // records would be lost
        MeshPage root;
        assert(disk.readRoot(0,0,root,&error));
        assert(root.indices==std::vector<uint32_t>({0,1,2,1,3,2}));
        assert(root.vertices.size()==4);
        for(size_t i=0;i<4;++i)
            assert(sameRecord(reinterpret_cast<const uint8_t*>(&root.vertices[i]),vertices[i]));
        disk.retainRequested({{0,2}});
        assert(disk.request(0,2));
        MeshPage streamed;
        assert(within([&]{return disk.ready(0,2,streamed);}));
        std::vector<uint32_t> narrow;
        assert(!disk.ready(0,2,narrow)); // mesh archives never give bare indices
        assert(streamed.indices==std::vector<uint32_t>({0,1,2}));
        assert(disk.stats().readyBytes==3*60+12);
        disk.consume(0,2);
        disk.close();
    }

    // Residency: a mesh archive needs a vertex budget and vice versa.
    {
        auto runtime=makeAsset();
        auto disk=std::make_shared<DiskIndexPages>();
        assert(disk->open(path.string(),runtime,1024,16,&error));
        DiskRecorder device;
        IndexResidency refused;
        assert(!refused.initialize(device,runtime,48,&error,true,0,disk));
        assert(!error.empty() && device.buffers_.empty());
        IndexResidency tooSmall; // 4 root records do not fit 3
        assert(!tooSmall.initialize(device,runtime,48,&error,true,0,disk,3*60));
        assert(device.buffers_.empty());
        IndexResidency rootOnly; // children can never be admitted
        assert(rootOnly.initialize(device,runtime,48,&error,true,0,disk,4*60));
        assert(rootOnly.update({{0,1,4.f}},&error));
        assert(!rootOnly.resident(0,1));
        assert(rootOnly.stats().deferredDemands==1);
        rootOnly.shutdown(device);
        assert(device.buffers_.empty());
        disk->close();
    }
    {
        auto runtime=makeAsset();
        auto disk=std::make_shared<DiskIndexPages>();
        assert(disk->open(path.string(),runtime,1024,16,&error));
        DiskRecorder device;
        IndexResidency cache;
        // Index arena of 24 indices: room for re-admission past fenced ranges.
        assert(cache.initialize(device,runtime,96,&error,true,0,disk,16*60));
        assert(cache.meshPages() && cache.stats().meshPages);
        assert(device.allocations_==2);
        const auto indices=cache.buffer(), records=cache.vertexBuffer();
        assert(indices.valid() && records.valid() && indices!=records);
        assert(cache.stats().vertexArenaBytes==16*60);
        assert(cache.stats().activeVertexBytes==4*60);
        assert(cache.vertexSpan(0,0).firstVertex==0 && cache.vertexSpan(0,0).vertexCount==4);
        assert(cache.stats().uploadedBytes==4*60+6*4);
        const auto* ib=reinterpret_cast<const uint32_t*>(device.buffers_[indices.id].data());
        const auto* vb=device.buffers_[records.id].data();
        for(size_t i=0;i<4;++i)assert(sameRecord(vb+i*60,vertices[i]));
        assert(ib[0]==0 && ib[1]==1 && ib[2]==2 && ib[4]==3);

        // Once loaded, the CPU index payload may go; pages still stream.
        (void)runtime.primitives[0].geometry.discardCpuIndexPayload();
        assert(within([&]{
            assert(cache.update({{0,1,4.f}},&error));
            return cache.resident(0,1) && cache.resident(0,2);
        }));
        assert(device.allocations_==2); // both arenas are stable handles
        const auto first=cache.vertexSpan(0,1), second=cache.vertexSpan(0,2);
        assert(first.firstVertex==4 && first.vertexCount==3);
        assert(second.firstVertex==7 && second.vertexCount==3);
        ib=reinterpret_cast<const uint32_t*>(device.buffers_[indices.id].data());
        vb=device.buffers_[records.id].data();
        const auto a=cache.span(0,1), b=cache.span(0,2);
        // Rebased indices address only this page's records.
        assert(ib[a.firstIndex]==4 && ib[a.firstIndex+1]==5 && ib[a.firstIndex+2]==6);
        assert(ib[b.firstIndex]==7 && ib[b.firstIndex+1]==8 && ib[b.firstIndex+2]==9);
        assert(sameRecord(vb+7*60,vertices[1]));
        assert(sameRecord(vb+8*60,vertices[3]));
        assert(sameRecord(vb+9*60,vertices[2]));
        assert(cache.stats().activeVertexBytes==10*60);
        assert(cache.stats().gpuTransferBytes==10*60+12*4);

        // Eviction fences vertex records like index ranges: no reuse
        // until the retiring frame has completed on the GPU.
        device.serial_=5;
        assert(cache.update({},&error));
        assert(!cache.resident(0,1) && !cache.vertexSpan(0,1).valid());
        assert(cache.stats().activeVertexBytes==4*60);
        device.serial_=6;
        assert(within([&]{
            assert(cache.update({{0,1,4.f}},&error));
            return cache.resident(0,1) && cache.resident(0,2);
        }));
        assert(cache.vertexSpan(0,1).firstVertex>=10); // in-flight records kept
        device.serial_=7;
        assert(cache.update({},&error));
        device.completed_=7;
        device.serial_=8;
        assert(within([&]{
            assert(cache.update({{0,1,4.f}},&error));
            return cache.resident(0,1) && cache.resident(0,2);
        }));
        // Completed holes are reused, so the arena does not creep.
        assert(cache.vertexSpan(0,1).firstVertex+3<=16);
        assert(cache.vertexSpan(0,2).firstVertex+3<=16);
        cache.shutdown(device);
        assert(device.buffers_.empty());
        disk->close();
    }

    // A corrupted vertex byte fails the page checksum; the root still loads.
    {
        std::fstream edit(path,std::ios::binary|std::ios::in|std::ios::out);
        assert(edit);
        // Last page: 3 records then 3 indices; flip a byte of record 0.
        const auto at=std::streamoff(length-3*4-3*60);
        edit.seekp(at,std::ios::beg);
        const char corrupted=char(0x7f);
        edit.write(&corrupted,1);
        edit.close();
        DiskIndexPages disk;
        assert(disk.open(path.string(),source,1024,16,&error));
        MeshPage root;
        assert(disk.readRoot(0,0,root,&error));
        disk.retainRequested({{0,2}});
        assert(disk.request(0,2));
        assert(within([&]{return disk.failed(0,2);}));
        MeshPage unverified;
        assert(!disk.ready(0,2,unverified));
        disk.close();
    }
    std::filesystem::remove_all(folder);
}
// Compact mesh pages (archive version 3): one shared grid for positions and
// UVs, 16-bit octahedral normals/tangents, exact tangent w/colour/skin, byte
// planes and zstd where the writer has it. Lossy but crack free.
static ModelAsset gridAsset(uint32_t side,std::vector<ModelVertex>& vertices) {
    vertices.clear();
    for(uint32_t y=0;y<side;++y)for(uint32_t x=0;x<side;++x){
        ModelVertex v;
        const float fx=float(x)*0.37f, fy=float(y)*0.37f;
        const float h=std::sin(fx*0.21f)*std::cos(fy*0.17f)*3.f;
        v.pos={1000.f+fx,h,-500.f+fy};
        const float nx=-std::cos(fx*0.21f)*0.6f, nz=std::sin(fy*0.17f)*0.5f;
        const float l=std::sqrt(nx*nx+1.f+nz*nz);
        v.nrm={nx/l,1.f/l,nz/l};
        v.tangent={1.f,0.f,0.f,(x+y)%7==0 ? -1.f : 1.f};
        v.uv={float(x)/float(side-1),float(y)/float(side-1)};
        v.color=0xff000000u|(x*3u)|(y<<8);
        v.joints[0]=uint8_t(x%5);v.weights[0]=255;
        vertices.push_back(v);
    }
    vertices[5].nrm={0.f,0.f,0.f};   // degenerate data survives as zero
    vertices[6].tangent={0.f,0.f,0.f,0.f};
    ModelAsset source;
    ModelPrimitiveAsset p;
    auto& g=p.geometry;
    std::vector<uint32_t> left,right;
    for(uint32_t y=0;y+1<side;++y)for(uint32_t x=0;x+1<side;++x){
        const uint32_t a=y*side+x, b=a+1, c=a+side, d=c+1;
        auto& half=x<side/2 ? left : right;   // halves share column side/2
        half.insert(half.end(),{a,c,b,b,c,d});
    }
    g.indices=left;
    g.indices.insert(g.indices.end(),right.begin(),right.end());
    g.indices.insert(g.indices.end(),left.begin(),left.end());
    g.indices.insert(g.indices.end(),right.begin(),right.end());
    const uint32_t all=uint32_t(left.size()+right.size());
    g.roots={0};
    g.nodes.resize(3);
    g.bounds.resize(3);
    g.nodes[0].firstChild=1;g.nodes[0].childCount=2;
    g.nodes[0].firstIndex=0;g.nodes[0].indexCount=all;
    g.nodes[0].geometricError=1.f;
    g.nodes[1].firstIndex=all;g.nodes[1].indexCount=uint32_t(left.size());
    g.nodes[2].firstIndex=all+uint32_t(left.size());g.nodes[2].indexCount=uint32_t(right.size());
    for(auto& n:g.nodes){n.resident=true;n.materialGroup=0;}
    for(auto& b:g.bounds)b={{900.f,-5.f,-600.f},{1100.f,5.f,-400.f}};
    source.primitives.push_back(std::move(p));
    return source;
}
static void runCompactPages() {
    const auto folder=std::filesystem::temp_directory_path() /
        ("strata-compact-pages-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(folder);
    const auto rawPath=folder / "raw.strataidx", path=folder / "compact.strataidx";
    std::vector<ModelVertex> vertices;
    const auto source=gridAsset(64,vertices);
    std::string error;
    assert(DiskIndexPages::writeArchive(rawPath.string(),source,&error,vertices));
    assert(DiskIndexPages::writeArchive(path.string(),source,&error,vertices,
                                        MeshPageCodec::Compact));
    const auto rawSize=std::filesystem::file_size(rawPath);
    const auto compactSize=std::filesystem::file_size(path);
    std::printf("compact pages: %llu -> %llu bytes (%.2fx, zstd %s)\n",
                (unsigned long long)rawSize,(unsigned long long)compactSize,
                double(rawSize)/double(compactSize),
                DiskIndexPages::compactCompression() ? "on" : "off");
    assert(compactSize*4<rawSize*3); // byte planes alone already drop 25%
    if(DiskIndexPages::compactCompression())assert(compactSize*3<rawSize);
    {
        std::ifstream in(path,std::ios::binary);
        char head[12]{};
        in.read(head,12);
        assert(std::memcmp(head,"STRIDX03",8)==0 && head[8]==3);
    }

    DiskIndexPages raw, disk;
    assert(raw.open(rawPath.string(),source,1u<<22,16,&error));
    assert(disk.open(path.string(),source,1u<<22,16,&error));
    assert(disk.meshPages());
    assert(disk.pageVertices(0,0)==raw.pageVertices(0,0));
    const double step=200.0/double((1u<<24)-1u); // widest axis: x and z span ~23
    MeshPage exact, root;
    assert(raw.readRoot(0,0,exact,&error));
    assert(disk.readRoot(0,0,root,&error));
    assert(root.indices==exact.indices && root.vertices.size()==exact.vertices.size());
    for(size_t i=0;i<root.vertices.size();++i){
        const auto& a=exact.vertices[i]; const auto& b=root.vertices[i];
        assert(std::abs(a.pos.x-b.pos.x)<=step && std::abs(a.pos.y-b.pos.y)<=step &&
               std::abs(a.pos.z-b.pos.z)<=step);
        assert(std::abs(a.uv.x-b.uv.x)<=1e-6f && std::abs(a.uv.y-b.uv.y)<=1e-6f);
        const float nd=a.nrm.x*b.nrm.x+a.nrm.y*b.nrm.y+a.nrm.z*b.nrm.z;
        const bool zeroNormal=a.nrm.x==0 && a.nrm.y==0 && a.nrm.z==0;
        assert(zeroNormal ? (b.nrm.x==0 && b.nrm.y==0 && b.nrm.z==0) : nd>0.99999f);
        const bool zeroTangent=a.tangent.x==0 && a.tangent.y==0 && a.tangent.z==0;
        assert(zeroTangent ? (b.tangent.x==0 && b.tangent.z==0) :
               std::abs(b.tangent.x-1.f)<1e-6f);
        assert(a.tangent.w==b.tangent.w && a.color==b.color);
        assert(std::memcmp(a.joints,b.joints,4)==0 && std::memcmp(a.weights,b.weights,4)==0);
    }
    // Shared border column: both children decode bit-identical records.
    disk.retainRequested({{0,1},{0,2}});
    assert(disk.request(0,1) && disk.request(0,2));
    MeshPage left,right;
    assert(within([&]{return disk.ready(0,1,left) && disk.ready(0,2,right);}));
    size_t shared=0;
    for(const auto& a:left.vertices)for(const auto& b:right.vertices)
        if(a.uv.x==b.uv.x && a.uv.y==b.uv.y){
            assert(std::memcmp(&a,&b,sizeof(ModelVertex))==0);
            ++shared;
        }
    assert(shared==64); // column side/2, one record per row
    disk.consume(0,1);disk.consume(0,2);
    disk.close();raw.close();

    // Residency streams compact pages like raw ones.
    {
        auto runtime=gridAsset(64,vertices);
        auto pages=std::make_shared<DiskIndexPages>();
        assert(pages->open(path.string(),runtime,1u<<22,16,&error));
        DiskRecorder device;
        IndexResidency cache;
        assert(cache.initialize(device,runtime,1u<<20,&error,true,0,pages,1u<<20));
        assert(cache.meshPages());
        assert(within([&]{
            assert(cache.update({{0,1,4.f},{0,2,4.f}},&error));
            return cache.resident(0,1) && cache.resident(0,2);
        }));
        cache.shutdown(device);
        pages->close();
    }

    // Non-finite positions cannot be put on a grid.
    {
        auto broken=vertices;
        broken[3].pos.y=std::nanf("");
        assert(!DiskIndexPages::writeArchive((folder/"nan.strataidx").string(),source,
                                             &error,broken,MeshPageCodec::Compact));
        assert(!std::filesystem::exists(folder/"nan.strataidx"));
    }
    // A corrupted payload byte fails its page; the root still loads.
    {
        std::fstream edit(path,std::ios::binary|std::ios::in|std::ios::out);
        edit.seekp(std::streamoff(compactSize-20),std::ios::beg);
        const char corrupted=char(0x5a);
        edit.write(&corrupted,1);
        edit.close();
        DiskIndexPages broken;
        assert(broken.open(path.string(),source,1u<<22,16,&error));
        MeshPage again;
        assert(broken.readRoot(0,0,again,&error));
        broken.retainRequested({{0,2}});
        assert(broken.request(0,2));
        assert(within([&]{return broken.failed(0,2);}));
        broken.close();
    }
    // Truncation moves the last page's end: rejected at open or on read.
    {
        std::filesystem::resize_file(path,compactSize-200);
        DiskIndexPages cut;
        if(cut.open(path.string(),source,1u<<22,16,&error)){
            cut.retainRequested({{0,2}});
            assert(cut.request(0,2));
            assert(within([&]{return cut.failed(0,2);}));
            cut.close();
        }
    }
    std::filesystem::remove_all(folder);
}
int main(){runSceneExport();runDisk();runMeshPages();runCompactPages();return 0;}
