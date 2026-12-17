// Diagnostic selection only. This fixture owns a headless device and never submits a draw.
#include "engine/render/StrataSpatialSnapshotGpu.h"
#include "engine/render/GlobalGeometryPool.h"
#include "tests/AlwaysCheck.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>
#include <vector>
#ifdef AIVERSE_WITH_VULKAN
#include "engine/gfx/vulkan/Vulkan.h"
#endif

namespace {
using namespace aiverse;
using namespace aiverse::render;
using namespace aiverse::render::strata;
using Clock = std::chrono::steady_clock;
using Route = spatial::MortonSnapshotRoute;
constexpr unsigned repeats = 15;
constexpr char key[] = "prefilter";
struct Times {
    std::vector<double> cpu, gpu;
    void print(unsigned count, unsigned visible, const char* name) {
        AIVERSE_TEST_CHECK(cpu.size() == repeats && gpu.size() == repeats);
        std::sort(cpu.begin(), cpu.end());
        std::sort(gpu.begin(), gpu.end());
        std::printf("instances=%u visible=%u route=%s n=%u cpu_us=%.2f gpu_us=%.2f\n",
                    count, visible, name, repeats, cpu[repeats/2], gpu[repeats/2]);
    }
};

struct BenchmarkScene {
    Model model;
    ModelAsset asset;
    GpuMetadataScene metadata;
    GpuMetadataScene::IndexBinding binding;
    GpuClusterCulling plain;

    void stage(gfx::Device& d) {
        model.vertices.resize(3);
        model.vertices[0].pos={-.1f,-.1f,.4f};
        model.vertices[1].pos={ .1f,-.1f,.4f};
        model.vertices[2].pos={0,.1f,.4f};
        model.indices={0,1,2};
        model.nodes.resize(1);
        model.nodes[0].mesh=0;
        model.order={0};
        model.bindWorld={mat4::identity()};
        model.meshes.resize(1);
        model.materials.resize(1);
        aiverse::render::Primitive original;
        original.indexCount=original.vertexCount=3;
        original.material=0;
        model.meshes[0].primitives.push_back(original);
        ModelPrimitiveAsset part{};
        part.mesh=part.primitive=part.material=0;
        auto& geometry=part.geometry;
        geometry.indices={0,1,2};
        geometry.roots={0};
        geometry.nodes.resize(1);
        geometry.nodes[0].resident=true;
        geometry.nodes[0].indexCount=3;
        geometry.nodes[0].materialGroup=0;
        geometry.bounds.push_back({{-.1f,-.1f,.2f},{.1f,.1f,.8f}});
        geometry.seamCertified=asset.sourceSeamsCertified=true;
        asset.primitives.push_back(std::move(part));
        AIVERSE_TEST_CHECK(uploadModelToGeometryPool(d,model));
        AIVERSE_TEST_CHECK(metadata.stage(d,key,model,asset));
        AIVERSE_TEST_CHECK(metadata.indexBinding(key,model,binding) && binding.valid());
    }

    void measure(gfx::Device& d, unsigned count, unsigned visible) {
        std::vector<GpuSceneInstance> instances;
        // Interleave on- and off-screen instances instead of handing the BVH a sorted roster.
        for (unsigned i=0; i<count; ++i) {
            unsigned j=(i*127)%count;
            float x=float(j%32)*.05f-.775f+(j<visible ? 0.f : 4.f);
            float y=float((j/32)%32)*.05f-.775f;
            instances.push_back(makeGpuSceneInstance(mat4::translate({x,y,0}),0,i+1));
        }
        GpuPassConfig pass{};
        pass.viewProjection=mat4::identity();
        pass.width=1280;
        pass.height=720;
        pass.clipDepthZeroToOne=d.info().clipDepthZeroToOne;
        pass.errorThresholdPixels=1;
        pass.maxOutputClusters=count;
        SpatialSnapshotGpuLimits limits{count,16u*1024u*1024u,UINT64_MAX};
        SpatialSnapshotGpu rebuild(limits), reuse(limits);
        const auto handle=metadata.find(key,model);
        std::array<Times,3> times;
        auto& router=d.gpuScopeTimingRouter();
        // Warm all three snapshot slots and the shader caches. Rotate the first route each round.
        constexpr unsigned warmup=6;
        for (unsigned round=0; round<warmup+repeats; ++round) {
            for (unsigned step=0; step<3; ++step) {
                unsigned route=(round+step)%3;
                auto& snapshots=route==1 ? rebuild : reuse;
                if (route==1) rebuild.invalidate();
                AIVERSE_TEST_CHECK(d.beginOffscreenFrame());
                GpuSelectionSubmission out;
                const uint64_t tag=router.begin(d);
                AIVERSE_TEST_CHECK(tag);
                auto start=Clock::now();
                bool ok=route==0 ? plain.dispatch(d,handle,instances,pass,d.frameSerial(),out) :
                    snapshots.dispatch(d,metadata,key,model,asset,instances,pass,1,1,true,out);
                double cpu=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
                d.endGpuScope();
                AIVERSE_TEST_CHECK(ok && out.valid() && out.spatialPrefilterApplied==(route!=0));
                if (route && round>=warmup)
                    AIVERSE_TEST_CHECK(out.spatialMaintenance==(route==1 ? Route::Rebuild : Route::Reuse));

                // Staging copies and CPU parity checks are deliberately outside the timing scope.
                auto result=std::make_shared<std::optional<GpuSelectionReadback>>();
                auto accept=[result](GpuSelectionReadback r){*result=std::move(r);};
                AIVERSE_TEST_CHECK(route==0 ? plain.requestReadback(d,out,accept) :
                                   snapshots.requestReadback(d,out,accept));
                d.endFrame();
                std::optional<gfx::GpuTimingRouter::Sample> gpu;
                for (int drain=0; drain<12 && (!*result || !gpu); ++drain) {
                    AIVERSE_TEST_CHECK(d.waitForSubmittedGpuWork() && d.gpuHealthy());
                    AIVERSE_TEST_CHECK(d.beginOffscreenFrame());
                    router.poll(d);
                    if (!gpu) gpu=router.take(tag);
                    d.endFrame();
                }
                AIVERSE_TEST_CHECK(*result && gpu);
                AIVERSE_TEST_CHECK(compareGpuSelection(asset,instances,pass,binding.firstIndex,**result));
                AIVERSE_TEST_CHECK((*result)->counters.produced==visible);
                if (round<warmup) continue;
                AIVERSE_TEST_CHECK(gpu->valid && std::isfinite(gpu->milliseconds) && gpu->milliseconds>0);
                times[route].cpu.push_back(cpu);
                times[route].gpu.push_back(gpu->milliseconds*1000);
            }
        }
        AIVERSE_TEST_CHECK(d.waitForSubmittedGpuWork() && rebuild.shutdown(d) && reuse.shutdown(d));
        times[0].print(count,visible,"plain");
        times[1].print(count,visible,"rebuild");
        times[2].print(count,visible,"reuse");
    }
};
}

int runStrataSpatialBenchmark(aiverse::gfx::Device& device) {
    auto& d=device;
    AIVERSE_TEST_CHECK(d.info().executionKind==aiverse::gfx::GpuExecutionKind::Physical);
    AIVERSE_TEST_CHECK(d.supportsCompute() && d.supportsMultiDrawIndirect());
    BenchmarkScene scene;
    AIVERSE_TEST_CHECK(d.beginOffscreenFrame());
    scene.stage(d);
    d.endFrame();
    AIVERSE_TEST_CHECK(d.waitForSubmittedGpuWork());
    for (unsigned n : {256u,1024u})
        for (unsigned visible : {n,n/2,n/8,0u}) scene.measure(d,n,visible);
    scene.plain.shutdown(d);
    scene.metadata.shutdown(d);
    releaseModelGeometryPool(d,scene.model);
    return 0;
}

#ifdef AIVERSE_WITH_VULKAN
int main() {
    std::string error;
    auto d=aiverse::gfx::createVulkanDevice(aiverse::gfx::VulkanWindow{},&error);
    if (!d) {std::fprintf(stderr,"%s\n",error.c_str());return 1;}
    return runStrataSpatialBenchmark(*d);
}
#endif
