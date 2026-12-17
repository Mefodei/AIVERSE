// RtDeform: pose buffers + the compute pass that writes them (see RtDeform.h).
#include "engine/gfx/MetalShaderSource.h"
#include "RtDeform.h"
#include "Model.h"
#include "RtDeformVisibilityValidation.h"

#include <algorithm>
#include <cstring>
#include <string>

namespace aiverse::render {
namespace {

// Uniform block (std140 == MSL layout: five 16-byte rows).
//   a: source address lo / hi (Vulkan) or source offset in words (Metal, a.x), first vertex, count
//   b: mode, skin / baked params (vec4 index), morph active channels, morph first texel
//   c: morph primitive first vertex, primitive vertex count, original targets, morph texture width
//   d: baked row A, row B, A->B mix, unused
//   e: morph params (vec4 index), unused x3
struct DeformUniforms {
    uint32_t a[4];
    uint32_t b[4];
    uint32_t c[4];
    float d[4];
    uint32_t e[4];
};
static_assert(sizeof(DeformUniforms) == 80);

// ModelVertex = 15 words: pos 0..2, nrm 3..5, uv 6..7, tangent 8..11, colour 12, joints 13, weights 14.
const char* kGlsl = R"(
#if !defined(AIVERSE_DEFORM_STORAGE_SOURCE) && !defined(RTD_CHECKED_VISIBILITY)
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
#endif
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;
#if defined(RTD_CHECKED_VISIBILITY)
layout(set = 0, binding = 14, std430) readonly buffer RtdSrc { uint v[]; } src;
layout(set = 0, binding = 15, std430) buffer RtdStatus { uint status; };
#elif defined( AIVERSE_DEFORM_STORAGE_SOURCE)
layout(set = 0, binding = 14, std430) readonly buffer RtdSrc { uint v[]; } src;
#else
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer RtdSrc { uint v[]; };
#endif
layout(set = 0, binding = 12, std430) writeonly buffer RtdOut { uint o[]; };
layout(set = 0, binding = 13, std430) readonly buffer RtdParams { vec4 P[]; };
layout(set = 0, binding = 4) uniform highp sampler2D bakedTex;
layout(set = 0, binding = 5) uniform highp sampler2D morphTex;
layout(set = 0, binding = 16, std140) uniform RtdU { uvec4 a; uvec4 b; uvec4 c; vec4 d; uvec4 e; } u;
float rtdPick(vec4 v, uint i) { return i == 0u ? v.x : i == 1u ? v.y : i == 2u ? v.z : v.w; }
vec4 rtdBone(int row, int joint, int r) { return texelFetch(bakedTex, ivec2(joint * 3 + r, row), 0); }
void main() {
    uint k = gl_GlobalInvocationID.x;
    if (k >= u.a.w) return;
    uint vi = u.a.z + k;
#if !defined(AIVERSE_DEFORM_STORAGE_SOURCE) && !defined(RTD_CHECKED_VISIBILITY)
    RtdSrc src = RtdSrc(u.a.xy);
#endif
    uint base = vi * 15u;
    uint w[15];
#if defined(RTD_CHECKED_VISIBILITY)
    for (uint i = 0u; i < 15u; ++i) w[i] = src.v[u.a.x + base + i];
    // Before reading any GPU-authored joint index as a parameter offset.
    if ((u.b.x & 3u) != 0u) {
        vec4 jw=unpackUnorm4x8(w[14]);
        uvec4 ji=uvec4(w[13]&255u,(w[13]>>8u)&255u,(w[13]>>16u)&255u,w[13]>>24u);
        for(uint q=0u;q<4u;++q)if(jw[q]>0.0&&ji[q]>=u.e.y){
            atomicOr(status,1u);
            for(uint j=0u;j<15u;++j)o[base+j]=0u;
            return;
        }
    }
#elif defined( AIVERSE_DEFORM_STORAGE_SOURCE)
    for (uint i = 0u; i < 15u; ++i) w[i] = src.v[u.a.x + base + i];
#else
    for (uint i = 0u; i < 15u; ++i) w[i] = src.v[base + i];
#endif
    vec4 p = vec4(uintBitsToFloat(w[0]), uintBitsToFloat(w[1]), uintBitsToFloat(w[2]), 1.0);
    vec3 n = vec3(uintBitsToFloat(w[3]), uintBitsToFloat(w[4]), uintBitsToFloat(w[5]));
    vec3 t = vec3(uintBitsToFloat(w[8]), uintBitsToFloat(w[9]), uintBitsToFloat(w[10]));
    uint mode = u.b.x;
    if ((mode & 4u) != 0u) {   // morph targets first (ModelShaders.h deform())
        int vid = int(vi) - int(u.c.x), cnt = int(u.c.y), nt = int(u.c.z), tb = int(u.b.w), width = max(int(u.c.w), 1);
        for (uint j = 0u; j < u.b.z && j < 64u; ++j) {
            float wt = rtdPick(P[u.e.x + j / 4u], j % 4u);
            int channel = int(rtdPick(P[u.e.x + 16u + j / 4u], j % 4u) + 0.5);
            if (channel < 0 || channel >= nt || wt == 0.0) continue;
            int i = tb + (channel * cnt + vid) * 2;
            p.xyz += wt * texelFetch(morphTex, ivec2(i % width, i / width), 0).xyz;
            n += wt * texelFetch(morphTex, ivec2((i + 1) % width, (i + 1) / width), 0).xyz;
        }
    }
    if ((mode & 3u) != 0u) {   // linear blend skinning: joint palette or baked clips
        vec4 jw = unpackUnorm4x8(w[14]);
        jw /= max(dot(jw, vec4(1.0)), 1e-5);
        uvec4 ji = uvec4(w[13] & 255u, (w[13] >> 8u) & 255u, (w[13] >> 16u) & 255u, w[13] >> 24u);
        vec4 r0 = vec4(0.0), r1 = vec4(0.0), r2 = vec4(0.0);
        int ra = int(u.d.x + 0.5), rb = int(u.d.y + 0.5);
        for (uint q = 0u; q < 4u; ++q) {
            float wq = rtdPick(jw, q);
            if (wq <= 0.0) continue;
            uint slot = ji[q];
            if ((mode & 1u) != 0u) {
                r0 += P[u.b.y + slot * 3u] * wq; r1 += P[u.b.y + slot * 3u + 1u] * wq; r2 += P[u.b.y + slot * 3u + 2u] * wq;
            } else {
                int joint = int(rtdPick(P[u.b.y + slot / 4u], slot % 4u) + 0.5);
                r0 += mix(rtdBone(ra, joint, 0), rtdBone(rb, joint, 0), u.d.z) * wq;
                r1 += mix(rtdBone(ra, joint, 1), rtdBone(rb, joint, 1), u.d.z) * wq;
                r2 += mix(rtdBone(ra, joint, 2), rtdBone(rb, joint, 2), u.d.z) * wq;
            }
        }
        p = vec4(dot(r0, p), dot(r1, p), dot(r2, p), 1.0);
        n = vec3(dot(r0.xyz, n), dot(r1.xyz, n), dot(r2.xyz, n));
        t = vec3(dot(r0.xyz, t), dot(r1.xyz, t), dot(r2.xyz, t));
    }
    if (dot(n, n) > 1e-20) n = normalize(n);
    if (dot(t, t) > 1e-20) t = normalize(t);
#if defined(RTD_CHECKED_VISIBILITY)
    if(any(isnan(p.xyz))||any(isinf(p.xyz))||any(greaterThan(abs(p.xyz),vec3(50000000.0)))){
        atomicOr(status,1u);
        for(uint j=0u;j<15u;++j)o[base+j]=0u;
        return;
    }
#endif
    o[base + 0u] = floatBitsToUint(p.x); o[base + 1u] = floatBitsToUint(p.y); o[base + 2u] = floatBitsToUint(p.z);
    o[base + 3u] = floatBitsToUint(n.x); o[base + 4u] = floatBitsToUint(n.y); o[base + 5u] = floatBitsToUint(n.z);
    o[base + 6u] = w[6]; o[base + 7u] = w[7];
    o[base + 8u] = floatBitsToUint(t.x); o[base + 9u] = floatBitsToUint(t.y); o[base + 10u] = floatBitsToUint(t.z);
    o[base + 11u] = w[11]; o[base + 12u] = w[12]; o[base + 13u] = w[13]; o[base + 14u] = w[14];
}
)";

// Same kernel in MSL (NOT compiled on Linux: verify on a Mac). Bindings: pose out [[buffer(0)]],
// params [[buffer(1)]], source stream [[buffer(2)]] (offset in words in a.x), uniforms
// [[buffer(8)]], baked texture(0), morph texture(1).
const char* kMsl = AIVERSE_MSL_SOURCE(R"(
#include <metal_stdlib>
using namespace metal;
struct RtdU { uint4 a; uint4 b; uint4 c; float4 d; uint4 e; };
static float rtdPick(float4 v, uint i) { return i == 0u ? v.x : i == 1u ? v.y : i == 2u ? v.z : v.w; }
static float4 rtdBone(texture2d<float> tex, int row, int joint, int r) { return tex.read(uint2(uint(joint * 3 + r), uint(row))); }
kernel void cs_main(device uint* o [[buffer(0)]], device const float4* P [[buffer(1)]],
                    device const uint* src [[buffer(2)]],
#if defined(RTD_CHECKED_VISIBILITY)
                    device atomic_uint* status [[buffer(3)]],
#endif
                    constant RtdU& u [[buffer(8)]],
                    texture2d<float> bakedTex [[texture(0)]], texture2d<float> morphTex [[texture(1)]],
                    uint2 gid [[thread_position_in_grid]]) {
    uint k = gid.x;
    if (k >= u.a.w) return;
    uint vi = u.a.z + k;
    uint base = vi * 15u;
    uint w[15];
    for (uint i = 0u; i < 15u; ++i) w[i] = src[u.a.x + base + i];
#if defined(RTD_CHECKED_VISIBILITY)
    // All job-level offsets and texture/parameter spans were checked on
    // the CPU. Per-vertex joint slots are GPU data, so guard BEFORE reads.
    if ((u.b.x & 3u) != 0u) {
        float4 jw=unpack_unorm4x8_to_float(w[14]);
        uint4 ji=uint4(w[13]&255u,(w[13]>>8u)&255u,(w[13]>>16u)&255u,w[13]>>24u);
        for(uint q=0u;q<4u;++q)if(jw[q]>0.f&&ji[q]>=u.e.y){
            atomic_fetch_or_explicit(status,1u,memory_order_relaxed);
            for(uint j=0u;j<15u;++j)o[base+j]=0u;
            return;
        }
    }
#endif
    float4 p = float4(as_type<float>(w[0]), as_type<float>(w[1]), as_type<float>(w[2]), 1.0);
    float3 n = float3(as_type<float>(w[3]), as_type<float>(w[4]), as_type<float>(w[5]));
    float3 t = float3(as_type<float>(w[8]), as_type<float>(w[9]), as_type<float>(w[10]));
    uint mode = u.b.x;
    if ((mode & 4u) != 0u) {
        int vid = int(vi) - int(u.c.x), cnt = int(u.c.y), nt = int(u.c.z), tb = int(u.b.w), width = max(int(u.c.w), 1);
        for (uint j = 0u; j < u.b.z && j < 64u; ++j) {
            float wt = rtdPick(P[u.e.x + j / 4u], j % 4u);
            int channel = int(rtdPick(P[u.e.x + 16u + j / 4u], j % 4u) + 0.5);
            if (channel < 0 || channel >= nt || wt == 0.0) continue;
            int i = tb + (channel * cnt + vid) * 2;
            p.xyz += wt * morphTex.read(uint2(uint(i % width), uint(i / width))).xyz;
            n += wt * morphTex.read(uint2(uint((i + 1) % width), uint((i + 1) / width))).xyz;
        }
    }
    if ((mode & 3u) != 0u) {
        float4 jw = unpack_unorm4x8_to_float(w[14]);
        jw /= max(dot(jw, float4(1.0)), 1e-5);
        uint4 ji = uint4(w[13] & 255u, (w[13] >> 8u) & 255u, (w[13] >> 16u) & 255u, w[13] >> 24u);
        float4 r0 = float4(0.0), r1 = float4(0.0), r2 = float4(0.0);
        int ra = int(u.d.x + 0.5), rb = int(u.d.y + 0.5);
        for (uint q = 0u; q < 4u; ++q) {
            float wq = rtdPick(jw, q);
            if (wq <= 0.0) continue;
            uint slot = ji[q];
            if ((mode & 1u) != 0u) {
                r0 += P[u.b.y + slot * 3u] * wq; r1 += P[u.b.y + slot * 3u + 1u] * wq; r2 += P[u.b.y + slot * 3u + 2u] * wq;
            } else {
                int joint = int(rtdPick(P[u.b.y + slot / 4u], slot % 4u) + 0.5);
                r0 += mix(rtdBone(bakedTex, ra, joint, 0), rtdBone(bakedTex, rb, joint, 0), u.d.z) * wq;
                r1 += mix(rtdBone(bakedTex, ra, joint, 1), rtdBone(bakedTex, rb, joint, 1), u.d.z) * wq;
                r2 += mix(rtdBone(bakedTex, ra, joint, 2), rtdBone(bakedTex, rb, joint, 2), u.d.z) * wq;
            }
        }
        p = float4(dot(r0, p), dot(r1, p), dot(r2, p), 1.0);
        n = float3(dot(r0.xyz, n), dot(r1.xyz, n), dot(r2.xyz, n));
        t = float3(dot(r0.xyz, t), dot(r1.xyz, t), dot(r2.xyz, t));
    }
    if (dot(n, n) > 1e-20) n = normalize(n);
    if (dot(t, t) > 1e-20) t = normalize(t);
#if defined(RTD_CHECKED_VISIBILITY)
    if(!all(isfinite(p.xyz))||any(abs(p.xyz)>float3(50000000.f))){
        atomic_fetch_or_explicit(status,1u,memory_order_relaxed);
        for(uint j=0u;j<15u;++j)o[base+j]=0u;
        return;
    }
#endif
    o[base + 0u] = as_type<uint>(p.x); o[base + 1u] = as_type<uint>(p.y); o[base + 2u] = as_type<uint>(p.z);
    o[base + 3u] = as_type<uint>(n.x); o[base + 4u] = as_type<uint>(n.y); o[base + 5u] = as_type<uint>(n.z);
    o[base + 6u] = w[6]; o[base + 7u] = w[7];
    o[base + 8u] = as_type<uint>(t.x); o[base + 9u] = as_type<uint>(t.y); o[base + 10u] = as_type<uint>(t.z);
    o[base + 11u] = w[11]; o[base + 12u] = w[12]; o[base + 13u] = w[13]; o[base + 14u] = w[14];
}
)");

} // namespace

const char* rtDeformKernelGlsl() { return kGlsl; }
const char* rtDeformKernelMsl() { return kMsl; }
const char* rtDeformStorageKernelGlsl() {
    static const std::string source=std::string("#define AIVERSE_DEFORM_STORAGE_SOURCE 1\n")+kGlsl;
    return source.c_str();
}
const char* rtDeformVisibilityKernelGlsl(){
    static const std::string source=std::string("#define RTD_CHECKED_VISIBILITY 1\n")+kGlsl;
    return source.c_str();
}
const char* rtDeformVisibilityKernelMsl() {
    static const std::string source=std::string("#define RTD_CHECKED_VISIBILITY 1\n")+kMsl;
    return source.c_str();
}

RtDeform::~RtDeform() = default;   // GPU objects are released by releaseAll on the render thread

void RtDeform::beginFrame() {
    jobs_.clear();
    params_.clear();
    paramsUploaded_ = paramsUploadChecked_ = false;
    ++frame_;
    stats_.jobs = stats_.dispatches = stats_.failed = 0;
}

uint32_t RtDeform::addParams(const float* vec4s, uint32_t count) {
    const uint32_t first = uint32_t(params_.size() / 4);
    params_.insert(params_.end(), vec4s, vec4s + size_t(count) * 4);
    paramsUploaded_ = paramsUploadChecked_ = false;
    return first;
}

uint32_t RtDeform::addJob(const RtDeformJob& job) {
    jobs_.push_back(job);
    ++stats_.jobs;
    return uint32_t(jobs_.size() - 1);
}

bool RtDeform::supported(const gfx::Device& dev, bool storageSource) const {
    const auto& info = dev.info();
    if(purpose_==RtDeformPurpose::CheckedVisibility)
        return rtDeformVisibilityBackendSupported(dev);
    return dev.supportsCompute() && (info.backend == gfx::Backend::Metal ||
           (info.backend == gfx::Backend::Vulkan && (storageSource || info.rayTracing))||
           (info.backend == gfx::Backend::GLES3 && storageSource && dev.supportsGlesComputeResources(3,2)));
}

void RtDeform::retire(gfx::Device& dev, Pose& p) {
    const uint64_t fence = dev.gpuSubmissionFence();
    if (p.buffer.valid()) retired_.retire(p.buffer, fence ? fence : dev.gpuCompletedFence() + 1);
    if (budget_ && p.charged) budget_->retire(p.charged, fence ? fence : gfx::GpuAllocationBudget::unknownFence);
    stats_.bufferBytes -= std::min(stats_.bufferBytes, p.charged);
    p = Pose{};
}

gfx::BufferHandle RtDeform::poseBuffer(gfx::Device& dev, uint64_t poseKey, uint32_t vertices) {
    const uint64_t requestedBytes = uint64_t(vertices) * sizeof(ModelVertex);
    const size_t bytes = static_cast<size_t>(requestedBytes);
    if (!vertices || bytes != requestedBytes) return {};
    if(purpose_==RtDeformPurpose::CheckedVisibility&&
       (visibilityDevice_!=&dev||poseKey!=kVisibilityScratchKey||vertices>kRtDeformVisibilityMaxVertices))
        return {};
    if (!budget_) budget_ = dev.acquireGpuAllocationBudget();
    Pose& p = poses_[poseKey];
    p.lastUsed = frame_;
    if (p.buffer.valid() && p.vertices == vertices) return p.buffer;
    if (p.buffer.valid()) retire(dev, p);
    p.lastUsed = frame_;
    if (budget_) {
        budget_->collect(dev.gpuCompletedFence());
        if (!budget_->reserve(bytes)) { error_ = "pose buffer refused by the GPU allocation budget"; return {}; }
    }
    gfx::BufferDesc bd;
    bd.type = gfx::BufferType::Storage;
    bd.size = bytes;
    bd.label = "RtDeform pose";
    p.buffer = dev.createBuffer(bd);
    if (!p.buffer.valid()) {
        if (budget_) budget_->retire(bytes, dev.gpuSubmissionFence());
        error_ = "pose buffer: " + dev.lastError();
        return {};
    }
    p.vertices = vertices;
    p.charged = budget_ ? bytes : 0;
    stats_.bufferBytes += p.charged;
    stats_.buffers = uint32_t(poses_.size());
    return p.buffer;
}

gfx::BufferHandle RtDeform::existingPose(uint64_t poseKey, uint32_t vertices) {
    if(purpose_==RtDeformPurpose::CheckedVisibility)return {}; // no retained pose lease
    auto it = poses_.find(poseKey);
    if (it == poses_.end() || it->second.vertices != vertices) return {};
    it->second.lastUsed = frame_;
    return it->second.buffer;
}

bool RtDeform::ensurePipeline(gfx::Device& dev, bool storageSource) {
    auto& pipeline=storageSource?storageCompute_:compute_;
    auto& failed=storageSource?storagePipelineFailed_:pipelineFailed_;
    if (failed || !supported(dev,storageSource)) return false;
    if (!pipeline.valid()) {
        gfx::ComputeDesc cd;
        const bool checked=purpose_==RtDeformPurpose::CheckedVisibility;
        cd.glsl = checked?rtDeformVisibilityKernelGlsl():storageSource?rtDeformStorageKernelGlsl():kGlsl;
        cd.msl = checked?rtDeformVisibilityKernelMsl():kMsl;
        cd.label = storageSource?"RtDeform storage":"RtDeform";
        cd.vulkanLayout = gfx::VulkanComputeLayout::TextureResources;
        cd.glesPortable=storageSource;cd.glesBufferMask=7u;cd.glesSampledMask=3u;
        pipeline = dev.createCompute(cd);
        if (!pipeline.valid()) {
            failed = true;
            error_ = "deform kernel: " + dev.lastError();
            return false;
        }
    }
    if(dummy_.valid())return true;
    const uint32_t white = 0xFFFFFFFFu;
    gfx::TextureDesc td;
    td.width = td.height = 1;
    td.format = gfx::PixelFormat::RGBA8;
    td.filter = gfx::Filter::Nearest;
    td.data = &white;
    td.label = "RtDeform dummy";
    dummy_ = dev.createTexture(td);
    if(purpose_==RtDeformPurpose::CheckedVisibility&&!dummy_.valid()){
        dev.destroyCompute(compute_);compute_={};return false;
    }
    return dummy_.valid();
}

bool RtDeform::uploadParams(gfx::Device& dev, bool checkedUpload) {
    if (paramsUploaded_&&(!checkedUpload||paramsUploadChecked_)) return paramsBuffer_.valid();
    std::vector<float> zero;
    const std::vector<float>& data = params_.empty() ? (zero.assign(4, 0.0f), zero) : params_;
    const size_t bytes = data.size() * sizeof(float);
    if (!paramsBuffer_.valid() || bytes > paramsCapacity_) {
        if (paramsBuffer_.valid()) retired_.retire(paramsBuffer_, dev.gpuSubmissionFence());
        size_t capacity = 4096;
        while (capacity < bytes) capacity <<= 1;
        gfx::BufferDesc bd;
        bd.type = gfx::BufferType::Storage;
        bd.usage = gfx::Usage::Dynamic;
        bd.snapshotUpdates = true;
        bd.size = capacity;
        bd.label = "RtDeform params";
        paramsBuffer_ = dev.createBuffer(bd);
        paramsCapacity_ = paramsBuffer_.valid() ? capacity : 0;
        if (!paramsBuffer_.valid()) { error_ = "deform params: " + dev.lastError(); return false; }
    }
    if(checkedUpload){
        if(!dev.updateStorageBufferChecked(paramsBuffer_,data.data(),bytes,0))return false;
    }else dev.updateBuffer(paramsBuffer_, data.data(), bytes, 0);
    paramsUploaded_ = true;paramsUploadChecked_=checkedUpload;
    return true;
}

bool RtDeform::dispatch(gfx::Device& dev, uint32_t jobIndex, bool checkedUpload) {
    const RtDeformJob* j = job(jobIndex);
    const auto fail = [&](const char* why) { error_ = why; ++stats_.failed; return false; };
    if (purpose_!=RtDeformPurpose::HardwareRt||!j || !j->source.valid() || !j->vertexCount) return fail("deform job invalid");
    const bool metal=dev.info().backend==gfx::Backend::Metal;
    const bool storageSource=!metal&&j->sourceStorageBindable;
    if(!ensurePipeline(dev,storageSource)){++stats_.failed;return false;}
    const uint64_t endVertex=uint64_t(j->firstVertex)+j->vertexCount;
    if(endVertex>j->bufferVertices||endVertex>UINT32_MAX/15u||
       j->sourceOffset%4||j->sourceOffset/4>UINT32_MAX||
       ((metal||storageSource)&&endVertex*15>UINT32_MAX-j->sourceOffset/4))
        return fail("deform source range invalid");
    gfx::BufferInfo sourceInfo{};
    if(!dev.bufferInfo(j->source,sourceInfo)||
       (dev.info().backend==gfx::Backend::GLES3&&!sourceInfo.computeStorageBindable)||j->sourceOffset>sourceInfo.logicalBytes||
       endVertex*60>sourceInfo.logicalBytes-j->sourceOffset)
        return fail("deform source buffer too small");
    auto it = poses_.find(j->poseKey);
    if (it == poses_.end() || !it->second.buffer.valid() ||
        uint64_t(j->firstVertex) + j->vertexCount > it->second.vertices) return fail("deform job: no pose buffer");
    it->second.lastUsed = frame_;
    if(checkedUpload&&it->second.buffer.id==j->source.id)return fail("deform output aliases source");
    if (!uploadParams(dev,checkedUpload)) return fail("deform params upload failed");
    return encodeJob(dev,*j,it->second.buffer);
}

bool RtDeform::encodeJob(gfx::Device& dev,const RtDeformJob& job,gfx::BufferHandle pose,
                         gfx::BufferHandle status,uint32_t paletteCount) {
    const auto* j=&job;
    const auto fail = [&](const char* why) { error_ = why; ++stats_.failed; return false; };
    DeformUniforms u{};
    const bool metal = dev.info().backend == gfx::Backend::Metal;
    const bool checked=purpose_==RtDeformPurpose::CheckedVisibility;
    const bool storageSource=!metal&&!checked&&j->sourceStorageBindable;
    if (metal||checked||storageSource) {
        u.a[0] = uint32_t(j->sourceOffset / 4);
    } else {
        const uint64_t address = dev.bufferDeviceAddress(j->source);
        if (!address) return fail("deform source has no device address");
        if(j->sourceOffset>UINT64_MAX-address)return fail("deform source address overflow");
        const uint64_t at = address + j->sourceOffset;
        u.a[0] = uint32_t(at & 0xFFFFFFFFull);
        u.a[1] = uint32_t(at >> 32);
    }
    u.a[2] = j->firstVertex;
    u.a[3] = j->vertexCount;
    u.b[0] = j->mode; u.b[1] = j->params; u.b[2] = j->morphActive; u.b[3] = j->morphTexel;
    u.c[0] = j->morphFirstVertex; u.c[1] = j->morphVertexCount; u.c[2] = j->morphTargets; u.c[3] = j->morphTexWidth;
    u.d[0] = j->bakedRowA; u.d[1] = j->bakedRowB; u.d[2] = j->bakedMix;
    u.e[0] = j->morphParams;u.e[1]=paletteCount;
    if (!dev.beginCompute(storageSource?storageCompute_:compute_)) return fail("deform: beginCompute refused");
    dev.setComputeBuffer(0, pose);
    dev.setComputeBuffer(1, paramsBuffer_);
    if (metal||storageSource||checked) {
        if(dev.info().backend==gfx::Backend::Vulkan){
            if(!dev.bindComputeGeometryRead(2,j->source)){
                dev.endCompute();return fail("deform: readonly source binding refused");
            }
        }else dev.setComputeBuffer(2,j->source);
        if(status.valid())dev.setComputeBuffer(3,status);
    }
    dev.setComputeTexture(0, j->bakedTex.valid() ? j->bakedTex : dummy_);
    dev.setComputeTexture(1, j->morphTex.valid() ? j->morphTex : dummy_);
    dev.setComputeUniforms(&u, sizeof u);
    const bool ok = dev.dispatchChecked(j->vertexCount, 1);
    dev.endCompute();
    if (!ok) { error_ = "deform dispatch: " + dev.lastError(); ++stats_.failed; return false; }
    ++stats_.dispatches;
    ++stats_.totalDispatches;
    return true;
}

gfx::BufferHandle RtDeform::dispatchVisibilityPose(gfx::Device& dev,const RtDeformJob& j,
        std::span<const float> params,uint32_t paletteCount,gfx::BufferHandle status,
        gfx::BufferHandle excludedDestination) {
    if(purpose_!=RtDeformPurpose::CheckedVisibility||!supported(dev)||
       (visibilityDevice_&&visibilityDevice_!=&dev)||!dev.gpuHealthy()||
       !dev.canUpdateSharedBuffers()||!dev.frameSerial()||!dev.gpuSubmissionFence()||
       !validateRtDeformVisibilityJob(dev,j,params,paletteCount)||status==j.source||
       status==j.model->vb||status==j.model->ib||
       !rtDeformVisibilityBufferFits(dev,status,sizeof(uint32_t))||
       (excludedDestination.valid()&&(excludedDestination==status||excludedDestination==j.source||
                                      excludedDestination==j.model->vb||excludedDestination==j.model->ib)))
        return {};
    // The visibility owner never exposes persistent poses: a single grow-only
    // model-relative scratch is reused after its ordered consumer.
    const auto old=poses_.find(kVisibilityScratchKey);
    const auto alias=[&](gfx::BufferHandle h){
        return h.valid()&&(h==j.source||h==status||h==excludedDestination||
                           h==j.model->vb||h==j.model->ib);
    };
    if(alias(paramsBuffer_)||(old!=poses_.end()&&alias(old->second.buffer)))return {};
    visibilityDevice_=&dev;
    // Initialization/growth can stage texture transfers or retire a prior
    // pose, even when a later parameter transfer refuses the candidate.
    visibilityFence_=std::max(visibilityFence_,dev.gpuSubmissionFence());
    retired_.collect(dev.gpuCompletedFence(),[&](gfx::BufferHandle h){dev.destroyBuffer(h);});
    if(!ensurePipeline(dev)||!dummy_.valid())return {};
    uint32_t capacity=old==poses_.end()?1u:std::max(1u,old->second.vertices);
    while(capacity<j.bufferVertices)capacity*=2u;
    const auto pose=poseBuffer(dev,kVisibilityScratchKey,capacity);
    if(!pose.valid()||alias(pose)||pose==paramsBuffer_)return {};
    if(!paramsBuffer_.valid()){
        gfx::BufferDesc bd{};
        bd.type=gfx::BufferType::Storage;bd.usage=gfx::Usage::Immutable;
        bd.size=kRtDeformVisibilityMaxParamFloats*sizeof(float);
        bd.label="RtDeform checked visibility parameters";
        paramsBuffer_=dev.createBuffer(bd);
        if(!paramsBuffer_.valid())return {};
        paramsCapacity_=bd.size;
    }
    if(alias(paramsBuffer_)||pose==paramsBuffer_)return {};
    const float zero[4]={};
    const auto payload=params.empty()?std::span<const float>(zero):params;
    // The visibility fence was recorded before initialization and writes.
    if(!dev.updateStorageBufferChecked(paramsBuffer_,payload.data(),payload.size_bytes())||
       !encodeJob(dev,j,pose,status,paletteCount)||!dev.gpuHealthy())return {};
    return pose;
}

bool RtDeform::visibilityCompatible(const gfx::Device& dev)const noexcept{
    return purpose_==RtDeformPurpose::CheckedVisibility&&
           (!visibilityDevice_||visibilityDevice_==&dev)&&
           rtDeformVisibilityBackendSupported(dev)&&dev.gpuHealthy();
}

bool RtDeform::visibilityUsesBuffer(gfx::BufferHandle h)const noexcept{
    if(!h.valid()||purpose_!=RtDeformPurpose::CheckedVisibility)return false;
    if(h==paramsBuffer_)return true;
    for(const auto& entry:poses_)if(h==entry.second.buffer)return true;
    for(const auto& entry:retired_.pending())if(h==entry.handle)return true;
    return false;
}

bool RtDeform::visibilityReleaseReady(const gfx::Device& dev)const noexcept{
    return purpose_!=RtDeformPurpose::CheckedVisibility||
           ((!visibilityDevice_||visibilityDevice_==&dev)&&
            (!visibilityFence_||dev.gpuCompletedFence()>=visibilityFence_));
}

void RtDeform::collect(gfx::Device& dev, uint64_t frame, uint32_t frames) {
    (void)frame;
    if(purpose_==RtDeformPurpose::CheckedVisibility){
        if(visibilityDevice_!=&dev)return;
        // Scratch reuse is grow-only; retired capacities still follow fences.
        retired_.collect(dev.gpuCompletedFence(),[&](gfx::BufferHandle h){dev.destroyBuffer(h);});
        if(budget_)budget_->collect(dev.gpuCompletedFence());
        return;
    }
    retired_.collect(dev.gpuCompletedFence(), [&](gfx::BufferHandle h) { dev.destroyBuffer(h); });
    for (auto it = poses_.begin(); it != poses_.end();) {
        if (it->second.lastUsed + frames < frame_) { retire(dev, it->second); it = poses_.erase(it); }
        else ++it;
    }
    stats_.buffers = uint32_t(poses_.size());
}

void RtDeform::releaseAll(gfx::Device& dev) {
    if(!visibilityReleaseReady(dev))return;
    if(purpose_==RtDeformPurpose::CheckedVisibility){
        // visibilityReleaseReady has proved the last actual visibility
        // fence completed. Do not invent a new/unknown retirement fence
        // for its current scratch reservation when releasing outside a frame.
        for(auto& [key,p]:poses_){
            (void)key;
            if(p.buffer.valid())dev.destroyBuffer(p.buffer);
            if(budget_&&p.charged)budget_->retire(p.charged,0);
        }
        if(budget_)budget_->collect(dev.gpuCompletedFence());
    }else{
        for(auto& [key,p]:poses_){(void)key;retire(dev,p);}
    }
    poses_.clear();
    if(paramsBuffer_.valid()){
        if(purpose_==RtDeformPurpose::CheckedVisibility)dev.destroyBuffer(paramsBuffer_);
        else retired_.retire(paramsBuffer_,dev.gpuSubmissionFence());
    }
    paramsBuffer_={};paramsCapacity_=0;
    // Device destruction is deferred by the backend: hand everything over now.
    retired_.drainAfterGpuIdle([&](gfx::BufferHandle h) { dev.destroyBuffer(h); });
    if (compute_.valid()) dev.destroyCompute(compute_);
    if (storageCompute_.valid()) dev.destroyCompute(storageCompute_);
    if (dummy_.valid()) dev.destroyTexture(dummy_);
    compute_ = {}; storageCompute_ = {}; dummy_ = {};
    pipelineFailed_ = storagePipelineFailed_ = false;
    paramsUploaded_=false;paramsUploadChecked_=false;
    visibilityDevice_=nullptr;visibilityFence_=0;
    if(purpose_==RtDeformPurpose::CheckedVisibility)budget_.reset();
    stats_ = {};
}

} // namespace aiverse::render
