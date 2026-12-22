#include "engine/render/StrataPortableRender.h"
#include <algorithm>
#include <cmath>
#include <cinttypes>
#include <fstream>
#include <map>
#include <array>

// Profile the actual compact archive, portable selector, incremental RHI and
// raster together. This is serialized offscreen latency, not game throughput.
static void renderOrbit(gfx::Device& dev, const std::filesystem::path& folder, const char* input) {
    std::ifstream in(input,std::ios::binary);
    assert(in);
    std::string bytes((std::istreambuf_iterator<char>(in)),{});
    auto loaded=loadGltf("sculpt.glb",bytes,platform::readContentFile,nullptr);
    assert(loaded && loaded->indices.size()==23208 && loaded->meshes.size()==1);
    auto& source=*loaded;
    // The demo carries flat-shaded per-corner attributes. For this
    // position-only pass, share exactly equal positions, preserving every
    // triangle and its winding. No attribute interpolation is measured.
    std::map<std::array<float,3>,uint32_t> ids;
    std::vector<ModelVertex> vertices;
    for(auto& index:source.indices){
        auto pos=source.vertices.at(index).pos;
        auto [it,added]=ids.emplace(std::array<float,3>{pos.x,pos.y,pos.z},uint32_t(ids.size()));
        if(added){
            auto& v=vertices.emplace_back();
            v.pos=pos;
            v.nrm={0,0,1};
        }
        index=it->second;
    }
    // Bake a 3x3 gallery as one rigid source so the test exercises the
    // smallest vertex cap supported by the scene editor (1 MiB).
    auto indices=std::move(source.indices);
    source.indices.clear();
    source.vertices.clear();
    for(int z=-1;z<=1;++z) for(int x=-1;x<=1;++x){
        const auto first=uint32_t(source.vertices.size());
        for(auto v:vertices){
            v.pos.x+=2.25f*x;
            v.pos.z+=2.25f*z;
            source.vertices.push_back(v);
        }
        for(auto index:indices) source.indices.push_back(first+index);
    }
    source.meshes.front().primitives.at(0).indexCount=uint32_t(source.indices.size());
    const auto count=uint32_t(source.vertices.size());
    assert(source.meshes.front().primitives.size()==1);
    source.meshes.front().primitives.front().vertexCount=count;
    SceneStaging staging;
    std::string error;
    assert(staging.stage("sculpt",source));
    assert(staging.writeDiskArchives(folder.string(),"sculpt",source,&error));
    const auto& asset=*staging.find("sculpt");
    const auto& g=asset.primitives.at(0).geometry;
    const auto path=folder/DiskIndexPages::meshArchiveFilename("sculpt",source.vertices);
    std::printf("sculpt triangles=69624 vertices=%u nodes=%zu roots=%zu archive=%" PRIu64 "\n",
                count,g.nodes.size(),g.roots.size(),uint64_t(std::filesystem::file_size(path)));
#ifdef __ANDROID__
    checkRootBuffers(dev,asset,path);
#endif
    constexpr int width=960,height=540,frames=240;
    gfx::TextureDesc td{};
    td.width=width;td.height=height;td.renderTarget=true;td.format=gfx::PixelFormat::RGBA8;
    auto color=dev.createTexture(td);
    td.format=gfx::PixelFormat::Depth;
    auto depth=dev.createTexture(td);
    gfx::ShaderDesc sd{};
    sd.msl=R"MSL(
#include <metal_stdlib>
using namespace metal;
struct In { float3 pos [[attribute(0)]]; };
vertex float4 vs_main(In v [[stage_in]],constant float4x4& m [[buffer(1)]]){return m*float4(v.pos,1);}
fragment float4 fs_main(){return float4(0,1,0,1);}
)MSL";
    sd.glslVertex=R"GLSL(
layout(location=0) in vec3 pos;
layout(std140) uniform U0 {mat4 vp;};
void main(){gl_Position=vp*vec4(pos,1.0);}
)GLSL";
    sd.glslFragment=R"GLSL(
precision highp float;
layout(location=0) out vec4 outputColor;
void main(){outputColor=vec4(0.0,1.0,0.0,1.0);}
)GLSL";
    auto shader=dev.createShader(sd);
    gfx::PipelineDesc pd{};
    pd.shader=shader;pd.cull=gfx::CullMode::None;pd.indexType=gfx::IndexType::UInt32;
    pd.attrs[0]={0,gfx::VertexFormat::Float3,0};pd.attrCount=1;pd.stride=sizeof(ModelVertex);
    auto pipeline=dev.createPipeline(pd);
    assert(shader.valid() && pipeline.valid() && color.valid() && depth.valid());
    gfx::PassDesc pass{};
    pass.colorTarget=color;pass.depthTarget=depth;
    constexpr size_t tight=1024*1024;
    uint64_t baseline=0;
    for(size_t budget:{size_t(8*1024*1024),tight}) {
        auto disk=std::make_shared<DiskIndexPages>();
        assert(disk->open(path.string(),asset,8<<20,512,&error));
        PortableSource src;
        src.setVertexStreaming(budget);
        assert(src.stage(dev,source,asset,&error,8<<20,true,0,disk));
        assert(src.vertexStreaming());
        const auto initial=*src.residencyStats();
        std::printf("budget=%zu rootVB=%" PRIu64 " arenaVB=%" PRIu64 " arenaIB=%" PRIu64 "\n",budget,
            initial.activeVertexBytes,initial.vertexArenaBytes,initial.arenaBytes);
        std::vector<double> times;
        uint64_t peak=0,peakIndex=0,drawn=0;
        size_t samples=0;
        for(int i=0;i<frames;++i)
#ifdef __OBJC__
        @autoreleasepool
#endif
        {
            const float a=6.2831853f*i/frames;
            const float r=8.f+16.f*(1.f-std::cos(4*a));
            const auto matrix=mat4::perspective(.92f,float(width)/height,.1f,80.f,dev.info().clipDepthZeroToOne)*
                mat4::lookAt({r*std::cos(a),.45f*r,r*std::sin(a)},{0,0,0},{0,1,0});
            const std::vector<PortablePassView> views{{matrix,width,height,dev.info().clipDepthZeroToOne,.65f}};
            Model alias;
            std::vector<IndexDemand> demands;
            auto start=std::chrono::steady_clock::now();
            assert(src.collectResidencyDemands(mat4::identity(),views,false,demands));
            assert(src.updateResidency(demands,&error));
            assert(src.prepareModel(mat4::identity(),views,false,alias,&error));
            auto& st=*src.residencyStats();
            assert(st.meshPages && st.activeVertexBytes<=st.vertexArenaBytes && st.vertexArenaBytes<=budget);
            assert(st.activeBytes<=st.arenaBytes && st.arenaBytes<=8<<20);
            assert(!st.failedUploads && !st.diskFailures);
            peak=std::max(peak,st.activeVertexBytes);
            peakIndex=std::max(peakIndex,st.activeBytes);
            dev.beginFrame(width,height);dev.beginPass(pass);dev.setViewport({0,0,width,height});
            dev.setPipeline(pipeline);dev.setVertexBuffer(alias.vb);dev.setIndexBuffer(alias.ib);
            dev.setUniforms(0,&matrix,sizeof(matrix));
            assert(alias.gpuBaseVertex==0 && !alias.meshes.at(0).primitives.empty());
            for(const auto& p:alias.meshes.at(0).primitives){
                dev.drawIndexed(p.indexCount,p.firstIndex);
                drawn+=p.indexCount/3;
            }
            dev.endPass();
            if(i%20==0) assert(dev.readTextureAsync(color,{},[&samples](auto image){
                assert(image.success() && image.pixels.size()==width*height*4);
                size_t covered=0;
                for(size_t j=1;j<image.pixels.size();j+=4) covered+=image.pixels[j]==255;
                assert(covered>200 && covered<width*height);
                ++samples;
            }));
            dev.endFrame();
            assert(dev.waitForResourceIdle() && dev.gpuHealthy());
            times.push_back(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());
        }
        dev.beginFrame(width,height);dev.endFrame();assert(dev.waitForResourceIdle());
        assert(samples==frames/20);
        std::sort(times.begin(),times.end());
        auto st=*src.residencyStats();
        std::printf("frames=%d samples=%zu triangles=%" PRIu64 " peakVB=%" PRIu64 " peakIB=%" PRIu64 " transfer=%" PRIu64 " evictions=%" PRIu64 " deferred=%" PRIu64 " reads=%" PRIu64 " p50=%.3f p95=%.3f max=%.3f ms\n",
            frames,samples,drawn,peak,peakIndex,st.gpuTransferBytes,st.evictions,st.deferredDemands,st.diskCompletedReads,
            times[frames/2-1],times[frames*95/100-1],times.back());
        assert(st.evictions && st.diskCompletedReads>g.roots.size() && peak>initial.activeVertexBytes);
        if(budget==tight) {
            assert(baseline>tight && peak<=tight && st.deferredDemands);
        } else baseline=peak;
        src.shutdown(dev);
        disk->close();
    }
    dev.destroyPipeline(pipeline);dev.destroyShader(shader);
    dev.destroyTexture(color);dev.destroyTexture(depth);
}
