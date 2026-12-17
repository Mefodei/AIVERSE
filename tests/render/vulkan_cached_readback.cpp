// Linux lavapipe-only regression probe for cached readback. Compile this TU with -fno-access-control.
// The device, its transfer operations, allocations, maps and data comparison run on lavapipe.
// Only the second memory-type advertisement and the selected failure are synthetic.
#include "engine/gfx/vulkan/VkDevice.h"
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <algorithm>
using namespace aiverse::gfx;
namespace v = aiverse::gfx::vk;
#define REQUIRE(c) do { if (!(c)) {std::fprintf(stderr, "check failed at %d: %s\n", __LINE__, #c);std::exit(2);} } while(0)
static PFN_vkGetBufferMemoryRequirements getReq;
static PFN_vkAllocateMemory allocate;
static PFN_vkFreeMemory release;
static PFN_vkMapMemory map;
static PFN_vkBindBufferMemory bind;
static VkDeviceMemory special;
enum Case { Real, Threshold, Uncached, Masked, Incoherent, Good, FailAlloc, FailMap };
static Case mode;
static unsigned attempts, maps, frees, ordinaryBinds, specialBinds;
static VkDeviceSize allocationSize;
static void VKAPI_CALL requirements(VkDevice d, VkBuffer b, VkMemoryRequirements* r) {
    getReq(d,b,r);
    REQUIRE(r->memoryTypeBits & 1);
    if (mode!=Real && mode!=Masked) r->memoryTypeBits |= 2;
}
static VkResult VKAPI_CALL checkedAlloc(VkDevice d,const VkMemoryAllocateInfo* ai,const VkAllocationCallbacks* c,VkDeviceMemory* out) {
    if (ai->memoryTypeIndex != 1) return allocate(d,ai,c,out);
    REQUIRE(!special);
    ++attempts;
    allocationSize=ai->allocationSize;
    if (mode==FailAlloc) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    auto real=*ai;
    real.memoryTypeIndex=0;
    auto result=allocate(d,&real,c,out);
    if(result==VK_SUCCESS) special=*out;
    return result;
}
static VkResult VKAPI_CALL checkedMap(VkDevice d,VkDeviceMemory m,VkDeviceSize o,VkDeviceSize n,VkMemoryMapFlags f,void** p) {
    if(m==special) {
        ++maps;
        if(mode==FailMap) return VK_ERROR_MEMORY_MAP_FAILED;
    }
    return map(d,m,o,n,f,p);
}
static void VKAPI_CALL checkedFree(VkDevice d,VkDeviceMemory m,const VkAllocationCallbacks* c) {
    if(m && m==special) { ++frees; special=VK_NULL_HANDLE; }
    release(d,m,c);
}
static VkResult VKAPI_CALL checkedBind(VkDevice d,VkBuffer b,VkDeviceMemory m,VkDeviceSize o) {
    if(m==special) ++specialBinds;
    else ++ordinaryBinds;
    return bind(d,b,m,o);
}
int main() {
    std::string err;
    auto owner=createVulkanDevice(VulkanWindow{}, &err);
    REQUIRE(owner);
    auto& device=static_cast<v::VulkanDevice&>(*owner);
    VkPhysicalDeviceMemoryProperties real{};
    v::vkGetPhysicalDeviceMemoryProperties(device.gpu_,&real);
    REQUIRE(real.memoryTypeCount==1);
    constexpr auto cached=VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    constexpr auto coherent=VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    REQUIRE((real.memoryTypes[0].propertyFlags&(cached|coherent))==(cached|coherent));
    std::printf("lavapipe physical memory count=%u flags=%#x\n",real.memoryTypeCount,real.memoryTypes[0].propertyFlags);
    std::vector<uint32_t> src(256*1024), dst(src.size());
    for(size_t i=0;i<src.size();++i) src[i]=0x1234bcdeu ^ (i*2654435761u);
    auto handle=device.createBuffer({BufferType::Storage,Usage::Dynamic,src.size()*4,src.data()});
    REQUIRE(handle.id);
    device.beginFrame(8,8);
    device.endFrame();
    REQUIRE(device.waitForResourceIdle());
    getReq=v::vkGetBufferMemoryRequirements; v::vkGetBufferMemoryRequirements=requirements;
    allocate=v::vkAllocateMemory; v::vkAllocateMemory=checkedAlloc;
    map=v::vkMapMemory; v::vkMapMemory=checkedMap;
    release=v::vkFreeMemory; v::vkFreeMemory=checkedFree;
    bind=v::vkBindBufferMemory; v::vkBindBufferMemory=checkedBind;
    auto run=[&](Case k,size_t bytes,const char* name) {
        mode=k;
        attempts=maps=frees=ordinaryBinds=specialBinds=0;
        auto& p=device.memory_.props_;
        p=real;
        if(mode!=Real) {
            p.memoryTypeCount=2;
            p.memoryTypes[1]=p.memoryTypes[0];
            p.memoryTypes[0].propertyFlags &= ~cached;
            if(mode==Uncached) p.memoryTypes[1].propertyFlags &= ~cached;
            if(mode==Incoherent) p.memoryTypes[1].propertyFlags &= ~coherent;
        }
        std::fill(dst.begin(),dst.end(),0);
        bool read=device.readBuffer(handle,dst.data(),bytes);
        bool equal=std::equal(src.begin(),src.begin()+bytes/4,dst.begin());
        std::printf("%s bytes=%zu cached-attempts=%u maps=%u frees=%u binds(cached,ordinary)=%u,%u read=%d equal=%d healthy=%d\n",
            name,bytes,attempts,maps,frees,specialBinds,ordinaryBinds,read,equal,device.gpuHealthy());
        REQUIRE(read && equal && device.gpuHealthy());
        REQUIRE(!special && specialBinds+ordinaryBinds==1);
        REQUIRE(attempts==unsigned(mode==Good || mode==FailMap || mode==FailAlloc));
        REQUIRE(maps==unsigned(mode==Good || mode==FailMap));
        REQUIRE(frees==maps);
        REQUIRE(specialBinds==unsigned(mode==Good));
        if(attempts) REQUIRE(allocationSize>=bytes && allocationSize<=(bytes+4096));
    };
    run(Real,1048576,"driver-default");
    run(Threshold,65536,"threshold");
    run(Uncached,1048576,"none-cached");
    run(Masked,1048576,"mask-excluded");
    run(Incoherent,1048576,"noncoherent-cached");
    run(Good,65540,"above-threshold");
    run(Good,1048576,"dedicated");
    run(FailAlloc,1048576,"allocation-failure");
    run(FailMap,1048576,"map-failure");
    run(Good,1048576,"retry");
    v::vkGetBufferMemoryRequirements=getReq;v::vkAllocateMemory=allocate;v::vkMapMemory=map;v::vkFreeMemory=release;v::vkBindBufferMemory=bind;
    device.memory_.props_=real;
    device.destroyBuffer(handle);
}
