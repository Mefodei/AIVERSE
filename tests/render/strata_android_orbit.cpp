// Offscreen NDK runner. Use a private, empty scratch directory as cwd.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "engine/gfx/vulkan/Vulkan.h"
#include "engine/render/StrataDiskPages.h"
#include "engine/render/StrataIndexResidency.h"
#include <cassert>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <cstdio>

namespace aiverse::platform {
bool readContentFile(const std::string&,std::string& out){out.clear();return false;}
}
using namespace aiverse;
using namespace aiverse::render;
using namespace aiverse::render::strata;

// Compare physical vertex and rebased index data with each decoded root.
static void checkRootBuffers(gfx::Device& dev,const ModelAsset& asset,const std::filesystem::path& path) {
    auto disk=std::make_shared<DiskIndexPages>();
    std::string error;
    assert(disk->open(path.string(),asset,8<<20,512,&error));
    IndexResidency cache;
    assert(cache.initialize(dev,asset,8<<20,&error,true,0,disk,1<<20));
    assert(cache.meshPages());
    dev.beginFrame(32,32);
    dev.endFrame();
    assert(dev.waitForResourceIdle() && dev.gpuHealthy());
    std::vector<ModelVertex> vertices(cache.stats().vertexArenaBytes/sizeof(ModelVertex));
    std::vector<uint32_t> indices(cache.stats().arenaBytes/sizeof(uint32_t));
    assert(dev.readBuffer(cache.vertexBuffer(),vertices.data(),vertices.size()*sizeof(ModelVertex)));
    assert(dev.readBuffer(cache.buffer(),indices.data(),indices.size()*sizeof(uint32_t)));
    const auto& roots=asset.primitives.at(0).geometry.roots;
    assert(!roots.empty());
    for(auto root:roots){
        MeshPage page;
        assert(disk->readRoot(0,root,page,&error));
        auto vb=cache.vertexSpan(0,root);
        auto ib=cache.span(0,root);
        assert(vb.valid() && vb.vertexCount==page.vertices.size());
        assert(ib.valid() && ib.indexCount==page.indices.size());
        assert(size_t(vb.firstVertex)+vb.vertexCount<=vertices.size());
        assert(!std::memcmp(vertices.data()+vb.firstVertex,page.vertices.data(),vb.vertexCount*sizeof(ModelVertex)));
        for(size_t i=0;i<page.indices.size();++i)
            assert(indices.at(ib.firstIndex+i)==vb.firstVertex+page.indices[i]);
    }
    std::printf("PASS Vulkan compact root buffers=%zu\n",roots.size());
    cache.shutdown(dev);
    disk->close();
}

#include "strata_metal_orbit.inc"

int main(){
    std::setvbuf(stdout,nullptr,_IONBF,0);
    std::string error;
    auto dev=gfx::createVulkanDevice(gfx::VulkanWindow{},&error);
    if(!dev || dev->info().backend!=gfx::Backend::Vulkan ||
        dev->info().executionKind!=gfx::GpuExecutionKind::Physical)return 2;
    std::puts("PASS physical Vulkan device");
    const auto folder=std::filesystem::path("archives");
    if(!std::filesystem::create_directory(folder))return 3;
    renderOrbit(*dev,folder,"sculpt.glb");
    std::puts("PASS Vulkan compact scene and raster readback");
}
