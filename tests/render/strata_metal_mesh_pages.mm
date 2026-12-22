// Exercise compact scene archives through a real Metal device and blit readback.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "engine/render/StrataDiskPages.h"
#include "engine/render/StrataIndexResidency.h"
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <cassert>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <cstdio>
#include <thread>

namespace aiverse::platform {
bool readContentFile(const std::string&,std::string& out){out.clear();return false;}
}
using namespace aiverse;
using namespace aiverse::render;
using namespace aiverse::render::strata;

// Render the same square at root and leaf resolution. Both child pages
// must be reloaded after every eviction, including their rebased indices.
static void renderPressure(gfx::Device& dev, const std::filesystem::path& folder) {
    ModelAsset asset;
    auto& g=asset.primitives.emplace_back().geometry;
    g.indices={0,1,2,1,3,2,0,1,2,1,3,2};
    g.roots={0};
    g.nodes.resize(3);
    g.bounds.resize(3);
    g.nodes[0].firstChild=1;
    g.nodes[0].childCount=2;
    g.nodes[0].indexCount=6;
    g.nodes[0].geometricError=1.f;
    g.nodes[1].firstIndex=6;
    g.nodes[2].firstIndex=9;
    g.nodes[1].indexCount=g.nodes[2].indexCount=3;
    for(auto& n:g.nodes){n.resident=true;n.materialGroup=0;}
    for(auto& b:g.bounds)b={{-1.f,-1.f,-1.f},{1.f,1.f,1.f}};
    std::vector<ModelVertex> vertices(4);
    for(int i=0;i<4;++i){
        vertices[i].pos={(i&1)?.5f:-.5f,(i&2)?.5f:-.5f,0.f};
        vertices[i].nrm={0,0,1};
    }
    const auto path=(folder/"pressure.strataidx").string();
    std::string error;
    assert(DiskIndexPages::writeArchive(path,asset,&error,vertices,MeshPageCodec::Compact));
    auto disk=std::make_shared<DiskIndexPages>();
    assert(disk->open(path,asset,4096,16,&error));
    IndexResidency cache;
    assert(cache.initialize(dev,asset,48,&error,true,0,disk,10*sizeof(ModelVertex)));
    const auto vb=cache.vertexBuffer(),ib=cache.buffer();
    gfx::TextureDesc td{};
    td.width=td.height=32;
    td.renderTarget=true;
    td.format=gfx::PixelFormat::RGBA8;
    auto color=dev.createTexture(td);
    td.format=gfx::PixelFormat::Depth;
    auto depth=dev.createTexture(td);
    gfx::ShaderDesc sd{};
    sd.msl=R"MSL(
#include <metal_stdlib>
using namespace metal;
struct In { float3 pos [[attribute(0)]]; };
vertex float4 vs_main(In v [[stage_in]]){return float4(v.pos.xy,.5,1);}
fragment float4 fs_main(){return float4(0,1,0,1);}
)MSL";
    auto shader=dev.createShader(sd);
    gfx::PipelineDesc pd{};
    pd.shader=shader;
    pd.cull=gfx::CullMode::None;
    pd.indexType=gfx::IndexType::UInt32;
    pd.attrs[0]={0,gfx::VertexFormat::Float3,0};
    pd.attrCount=1;
    pd.stride=sizeof(ModelVertex);
    auto pipeline=dev.createPipeline(pd);
    assert(shader.valid() && pipeline.valid() && color.valid() && depth.valid());
    gfx::PassDesc pass{};
    pass.colorTarget=color;
    pass.depthTarget=depth;
    constexpr int frames=64;
    std::vector<gfx::TextureReadbackResult> images(frames);
    for(int i=0;i<frames;++i){
        const bool fine=i%2;
        if(fine){
            for(int wait=0;wait<2000 && !cache.resident(0,1);++wait){
                assert(cache.update({{0,1,4.f}},&error));
                if(!cache.resident(0,1))std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }else assert(cache.update({},&error));
        assert(cache.resident(0,0) && cache.resident(0,1)==fine && cache.resident(0,2)==fine);
        assert(cache.vertexBuffer()==vb && cache.buffer()==ib);
        assert(cache.stats().activeVertexBytes==(fine?10:4)*sizeof(ModelVertex));
        assert(cache.stats().activeBytes==(fine?48:24));
        dev.beginFrame(32,32);
        dev.beginPass(pass);
        dev.setViewport({0,0,32,32});
        dev.setPipeline(pipeline);
        dev.setVertexBuffer(vb);
        dev.setIndexBuffer(ib);
        for(int node=fine?1:0;node<=(fine?2:0);++node){
            auto span=cache.span(0,node);
            dev.drawIndexed(span.indexCount,span.firstIndex);
        }
        dev.endPass();
        assert(dev.readTextureAsync(color,{},[&images,i](auto result){images[i]=std::move(result);}));
        dev.endFrame();
        assert(dev.waitForResourceIdle() && dev.gpuHealthy());
    }
    dev.beginFrame(32,32);
    dev.endFrame();
    assert(dev.waitForResourceIdle());
    for(const auto& image:images){
        assert(image.success() && image.pixels.size()==32*32*4);
        assert(image.pixels==images.front().pixels);
        for(int y=0;y<32;++y)for(int x=0;x<32;++x)
            assert((image.pixels[(32*y+x)*4+1]==255)==(x>=8 && x<24 && y>=8 && y<24));
    }
    assert(cache.stats().evictions==62 && !cache.stats().failedUploads && !cache.stats().diskFailures);
    std::puts("PASS Metal compact pages: 64 matching raster frames, 62 evictions in 648 arena bytes");
    dev.destroyPipeline(pipeline);
    dev.destroyShader(shader);
    dev.destroyTexture(color);
    dev.destroyTexture(depth);
    cache.shutdown(dev);
    disk->close();
}

#include "strata_metal_orbit.inc"

int main(int argc, char** argv) {
    @autoreleasepool {
        auto layer=[CAMetalLayer layer];
        layer.device=MTLCreateSystemDefaultDevice();
        if(!layer.device)return 2;
        layer.drawableSize=CGSizeMake(32,32);
        auto dev=gfx::createMetalDevice((__bridge void*)layer);
        if(!dev)return 2;
        Model source;
        source.vertices.resize(3);
        source.vertices[0].pos={0,0,0};
        source.vertices[1].pos={1,0,0};
        source.vertices[2].pos={0,1,0};
        for(auto& v:source.vertices)v.nrm={0,0,1};
        source.indices={0,1,2};
        source.materials.resize(1);
        source.meshes.resize(1);
        auto& prim=source.meshes.front().primitives.emplace_back();
        prim.material=0;
        prim.indexCount=prim.vertexCount=3;
        const auto folder=std::filesystem::temp_directory_path() /
            ("strata-metal-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        SceneStaging staging;
        std::string error;
        assert(staging.stage("plane",source));
        assert(staging.writeDiskArchives(folder.string(),"plane",source,&error));
        auto asset=*staging.find("plane");
        auto disk=std::make_shared<DiskIndexPages>();
        const auto path=folder/DiskIndexPages::meshArchiveFilename("plane",source.vertices);
        assert(disk->open(path.string(),asset,1048576,16,&error));
        MeshPage expected;
        assert(disk->readRoot(0,asset.primitives.front().geometry.roots.front(),expected,&error));
        IndexResidency cache;
        assert(cache.initialize(*dev,asset,1048576,&error,true,0,disk,1048576));
        assert(cache.meshPages() && cache.stats().activeVertexBytes==3*sizeof(ModelVertex));
        std::vector<ModelVertex> vertices(3);
        std::vector<uint32_t> indices(3);
        assert(dev->readBuffer(cache.vertexBuffer(),vertices.data(),vertices.size()*sizeof(ModelVertex)));
        assert(dev->readBuffer(cache.buffer(),indices.data(),indices.size()*sizeof(uint32_t)));
        assert(indices==expected.indices && expected.vertices.size()==vertices.size());
        assert(!std::memcmp(vertices.data(),expected.vertices.data(),vertices.size()*sizeof(ModelVertex)));
        cache.shutdown(*dev);
        disk->close();
        renderPressure(*dev,folder);
        if(argc==2) {
            std::printf("Metal device %s\n",layer.device.name.UTF8String);
            renderOrbit(*dev,folder,argv[1]);
        } else assert(argc==1);
        std::filesystem::remove_all(folder);
        std::puts("PASS compact STRATA root on Metal, vertex and index bytes match decoded records");
    }
}
