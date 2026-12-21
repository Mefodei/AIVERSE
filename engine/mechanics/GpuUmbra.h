#pragma once
#include "UmbraSupport.h"
#include "engine/compute/GpuReal.h"
#include "engine/spatial/GpuComputeKernel.h"

namespace aiverse::lib::mechanics::umbra {
namespace detail {
inline std::string source(bool metal, bool exact) {
    return spatial::gpuKernelSource(metal, {{"uint","triangles"},{"uint","vertices",false}},
        "uvec4 count;", compute::gpuRealFunctions(exact) + R"S(
RT umbCross(R3 a, R3 b) { return rSub(rMul(a.x,b.y),rMul(a.y,b.x)); }
bool umbEdge(R3 a, R3 b, R3 foot, RT radius, bool rev) {
    R3 d = r3Sub(b,a);
    RT side = umbCross(d,r3Sub(foot,a));
    if (rev) side = rNeg(side);
    return !rLt(side,rMul(rAdd(rAbs(d.x),rAbs(d.y)),radius));
}
bool umbFits(R3 a, R3 b, R3 c, R3 foot, RT radius, bool rev) {
    return umbEdge(a,b,foot,radius,rev) && umbEdge(b,c,foot,radius,rev) && umbEdge(c,a,foot,radius,rev);
}
)S", R"S(
if (i >= p.count.x) return;
if (p.count.y != 0u) {
    uint n = 15u * i;
#define UMB_POINT(j) mk3(LDR(triangles,n+(j)),LDR(triangles,n+(j)+1u),rZero())
    R3 a = UMB_POINT(0u), b = UMB_POINT(2u), c = UMB_POINT(4u);
    R3 x = UMB_POINT(6u), y = UMB_POINT(8u), z = UMB_POINT(10u);
    R3 foot = UMB_POINT(12u);
#undef UMB_POINT
    RT radius = LDR(triangles,n+14u);
    R3 e = r3Sub(b,a), f = r3Sub(c,a), rel = r3Sub(foot,a);
    RT area = umbCross(e,f);
    bool rev = rLt(area,rZero());
    R3 result = mk3(rZero(),rZero(),rZero());
    if (rLt(umbCross(r3Sub(y,x),r3Sub(z,x)),rZero()) == rev && umbFits(a,b,c,foot,radius,rev)) {
        RT u = rDiv(umbCross(rel,f),area), v = rDiv(umbCross(e,rel),area);
        R3 d = r3Sub(x,a);
        R3 delta = r3Add(r3Add(d,r3Scale(r3Sub(r3Sub(y,b),d),u)),r3Scale(r3Sub(r3Sub(z,c),d),v));
        if (umbFits(x,y,z,r3Add(foot,delta),radius,rev)) result = mk3(delta.x,delta.y,rOne());
    }
    ST3(vertices,i,result);
    return;
}
uint k = 12u * i;
RT lx = LDR(triangles,k);
RT lz = LDR(triangles,k+1u);
RT height = LDR(triangles,k+2u);
for (uint j=0u; j<3u; ++j) {
    uint start = k+3u+j*3u;
    RT scale = rDiv(height,LDR(triangles,start+2u));
    RT x = rAdd(lx,rMul(LDR(triangles,start),scale));
    RT z = rAdd(lz,rMul(LDR(triangles,start+1u),scale));
    STR(vertices,i*6u+j*2u,x);
    STR(vertices,i*6u+j*2u+1u,z);
}
)S");
}
} // namespace detail

template<class S = Real> class GpuUmbra {
    spatial::GpuKernelSet kernel_;
public:
    // Preserve small offsets before float packing. A rejected primitive appends nothing.
    static bool append(std::vector<uint32_t>& words, const BasicProjection<S>& p) {
        if (!valid(p)) return false;
        using compute::gpuRealAppend;
        gpuRealAppend(words,p.source.x);
        gpuRealAppend(words,p.source.z);
        gpuRealAppend(words,p.source.y - p.receiverY);
        for (auto v : p.caster) {
            gpuRealAppend(words,v.x - p.source.x);
            gpuRealAppend(words,v.z - p.source.z);
            gpuRealAppend(words,p.source.y - v.y);
        }
        return true;
    }
    static bool appendSupport(std::vector<uint32_t>& words, const BasicSupport<S>& s) {
        if (!valid(s)) return false;
        const auto appendPoint = [&](BasicVec2<S> v) {
            compute::gpuRealAppend(words,v.x);
            compute::gpuRealAppend(words,v.y);
        };
        for (auto v : s.before) appendPoint(v);
        for (auto v : s.after) appendPoint(v);
        appendPoint(s.foot);
        compute::gpuRealAppend(words,s.halfWidth);
        return true;
    }
    bool initialize(gfx::Device& d) {
        constexpr bool exact = compute::kGpuRealDeterministic<S>;
        return spatial::gpuKernelSupported(d,2) && kernel_.initialize(d,
            {{detail::source(true,exact),detail::source(false,exact),2}}, "UMBRA triangles");
    }
    void shutdown(gfx::Device& d) { kernel_.shutdown(d); }
    // Complete each output with checkedContour before host use.
    bool dispatch(gfx::Device& d, uint32_t count, gfx::BufferHandle triangles, gfx::BufferHandle vertices) {
        return encode(d,count,triangles,vertices,false);
    }
    bool dispatchSupport(gfx::Device& d, uint32_t count, gfx::BufferHandle contacts, gfx::BufferHandle result) {
        return encode(d,count,contacts,result,true);
    }
private:
    bool encode(gfx::Device& d, uint32_t count, gfx::BufferHandle triangles, gfx::BufferHandle vertices, bool support) {
        using spatial::gpu_query_detail::bufferFits;
        constexpr size_t bytes = sizeof(uint32_t) * compute::kGpuRealWords<S>;
        if (!count || count > spatial::kMaxGpuQueryEntries || !kernel_.ready(d) || !d.frameSerial()
            || !spatial::gpuBuffersDistinct({triangles,vertices})
            || !bufferFits(d,triangles,count * (support ? 15 : 12) * bytes) || !bufferFits(d,vertices,count * (support ? 3 : 6) * bytes)) return false;
        alignas(16) std::array<uint32_t,4> params{count,uint32_t(support)};
        return kernel_.encode(d,0,{triangles,vertices},params.data(),sizeof params,count);
    }
};
} // namespace aiverse::lib::mechanics::umbra
