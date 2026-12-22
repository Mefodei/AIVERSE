// Manual GPU profile. Link the Metal forest test dependencies plus
// aiverse_photo_foliage and aiverse_modeling. No desktop capture.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include "engine/render/Renderer3D.h"
#include "tools/terrain/PhotoFoliage.h"
#include "aiverselib/modeling/ImageMatch.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <cstdio>
#include <sys/resource.h>

using namespace aiverse;
using namespace aiverse::render;

namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

// Synthetic alpha input to the production baker. Reproducible without
// redistributing a photograph or relying on a user's project.
auto makeTree() {
    constexpr int width=256, height=512;
    std::vector<uint8_t> pixels(width*height*4);
    for (int y=0;y<height;++y) for (int x=0;x<width;++x) {
        const int dx=x-width/2, dy=y-175;
        const bool crown=dx*dx*2+dy*dy<27000;
        if (!crown && !(std::abs(dx)<9 && y>170)) continue;
        auto* p=&pixels[(y*width+x)*4];
        p[0]=crown?42:97; p[1]=crown?uint8_t(100+x/3):64;
        p[2]=30; p[3]=255;
    }
    const auto pack=terrain_export::bakePhotoFoliage(
        modeling::encodeRgbaPng(pixels,width,height),{300,48,512,"alpha"});
    bool wind=false;
    auto model=loadModel("plant.glb",[&](const std::string& path,std::string& data) {
        if (path=="plant.glb") data=pack.glb;
        else if (path=="plant.glb.wind.json") {data=pack.wind;wind=true;}
        else return false;
        return true;
    });
    require(model && wind && !model->vertices.empty(),"GLB or wind sidecar missing");
    return model;
}

int measure() {
    std::printf("offscreen=1280x800 instances=35 warmup=20 wind_mps=12 shadows=off\n");
    auto metal=MTLCreateSystemDefaultDevice();
    require(metal!=nil,"Metal device unavailable");
    CAMetalLayer* layer=[CAMetalLayer layer];
    layer.device=metal;
    auto dev=gfx::createMetalDevice((__bridge void*)layer);
    require(bool(dev),"Metal RHI unavailable");
    Renderer3D renderer;
    require(renderer.init(*dev),"renderer init");
    renderer.setShadowQuality(ShadowQuality::Off);
    renderer.lighting.fogDensity=0;
    auto model=makeTree();
    const auto base=metal.currentAllocatedSize;
    require(uploadModel(*dev,*model),"model upload");
    const auto uploaded=metal.currentAllocatedSize;
    constexpr int width=1280,height=800;
    gfx::TextureDesc desc{};
    desc.width=width; desc.height=height; desc.renderTarget=true;
    desc.format=gfx::PixelFormat::RGBA8;
    gfx::PassDesc pass;
    pass.colorTarget=dev->createTexture(desc);
    desc.format=gfx::PixelFormat::Depth;
    pass.depthTarget=dev->createTexture(desc);
    require(pass.colorTarget.valid() && pass.depthTarget.valid(),"targets");
    Camera camera;
    camera.target={0,1.5f,0}; camera.distance=16; camera.pitch=.31f;
    camera.yaw=.1f; camera.zNear=.1f; camera.zFar=100;
    auto& router=dev->gpuTimingRouter();
    const auto subscriber=router.subscribe();
    std::vector<uint8_t> calm;
    constexpr int warmup=20,count=60;
    for (int mode=0;mode<2;++mode) {
        std::vector<double> gpu,wall;
        size_t peak=0;
        for (int i=0;i<warmup+count;++i) @autoreleasepool {
            const auto tag=uint64_t(mode*1000+i+1);
            const auto start=std::chrono::steady_clock::now();
            require(dev->beginOffscreenFrame(),"offscreen frame");
            require(router.request(*dev,subscriber,tag),"GPU timer request");
            renderer.setSceneWind({mode?12.f:0.f,0,i/60.f,.5f,.05f});
            renderer.beginScene(camera,width,height);
            for (int z=-2;z<=2;++z) for (int x=-3;x<=3;++x) {
                ModelDraw draw;
                draw.model=model.get();
                draw.world=mat4::translate({x*2.2f,0,z*2.1f});
                renderer.drawModel(draw);
            }
            renderer.render(pass);
            dev->endPass();
            dev->endFrame();
            require(dev->waitForSubmittedGpuWork() && dev->gpuHealthy(),"frame completion");
            const auto elapsed=std::chrono::steady_clock::now()-start;
            router.poll(*dev);
            const auto values=router.take(subscriber);
            require(values.size()==1 && values[0].tag==tag && values[0].valid &&
                    std::isfinite(values[0].milliseconds) && values[0].milliseconds>0,
                    "invalid completed GPU sample");
            require(renderer.profile().cameraModelTriangles>0,"no visible model");
            if (i>=warmup) {
                gpu.push_back(values[0].milliseconds);
                wall.push_back(std::chrono::duration<double,std::milli>(elapsed).count());
                peak=std::max(peak,size_t(metal.currentAllocatedSize));
            }
        }
        std::vector<uint8_t> image;
        require(dev->readColorRGBA8(pass.colorTarget,image) && image.size()==width*height*4,"readback");
        if (!mode) calm=image;
        else {
            size_t changed=0;
            for (size_t j=0;j<image.size();j+=4)
                if (std::memcmp(&calm[j],&image[j],3)) ++changed;
            require(changed>0,"wind did not alter RGB");
            std::printf("changed_rgb_pixels=%zu\n",changed);
        }
        std::sort(gpu.begin(),gpu.end());
        std::sort(wall.begin(),wall.end());
        const auto median=[](const auto& sorted) {
            return (sorted[(sorted.size()-1)/2]+sorted[sorted.size()/2])/2;
        };
        rusage usage{};
        require(getrusage(RUSAGE_SELF,&usage)==0,"RSS");
        std::printf("mode=%s samples=%zu triangles=%llu gpu_median_ms=%.4f gpu_p95_ms=%.4f "
                    "serialized_frame_median_ms=%.4f sampled_metal_peak_bytes=%zu process_peak_rss_bytes=%ld\n",
                    mode?"wind":"calm",gpu.size(),(unsigned long long)renderer.profile().cameraModelTriangles,
                    median(gpu),gpu[(95*gpu.size()+99)/100-1],median(wall),peak,usage.ru_maxrss);
    }
    std::printf("metal_before_upload_bytes=%zu metal_after_upload_bytes=%zu\n",size_t(base),size_t(uploaded));
    router.unsubscribe(subscriber);
    releaseModel(*dev,*model);
    dev->destroyTexture(pass.colorTarget);
    dev->destroyTexture(pass.depthTarget);
    renderer.shutdown();
    return 0;
}
}

int aiverseMain(int,char**) {
    @autoreleasepool {
        try { return measure(); }
        catch (const std::exception& e) {std::fprintf(stderr,"FAIL %s\n",e.what());return 1;}
    }
}
