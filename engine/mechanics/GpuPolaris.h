#pragma once
#include "Polaris.h"
#include "engine/compute/GpuReal.h"
#include "engine/spatial/GpuComputeKernel.h"
#include <array>

namespace aiverse::lib::mechanics::polaris {

namespace detail {
inline std::string source(bool metal, bool exact) {
    return spatial::gpuKernelSource(metal, {{"uint", "pairs"}, {"uint", "forces", false}},
        "uvec4 count;", compute::gpuRealFunctions(exact) + R"S(
RT polarComponent(RT x, RT scale, RT signedLimit) {
    RT magnitude = rMul(rAbs(x), scale);
    if (rLt(x,rZero()) != rLt(signedLimit,rZero())) return rNeg(magnitude);
    return magnitude;
}
)S", R"S(
if (i >= p.count.x) return;
uint k = 7u * i;
RT r = LDR(pairs,k+3u);
RT limitN = LDR(pairs,k+4u);
R3 u = mk3(rDiv(LDR(pairs,k),r),rDiv(LDR(pairs,k+1u),r),rDiv(LDR(pairs,k+2u),r));
RT envelope = rSub(rDiv(rInt(8191),rInt(8192)),r3Dot(u,u));
R3 result = mk3(rZero(),rZero(),rZero());
if (rLt(rZero(),envelope)) {
    RT strength = rMul(rAbs(limitN),rMul(LDR(pairs,k+5u),LDR(pairs,k+6u)));
    RT gain = rMul(strength,rAdd(envelope,envelope));
    result = mk3(polarComponent(u.x,gain,limitN),polarComponent(u.y,gain,limitN),polarComponent(u.z,gain,limitN));
}
ST3(forces,i,result);
)S");
}
} // namespace detail

// Caller owns storage and CPU fallback. Upload via appendPair only. Each result
// occupies three gpuReal values. Keep both buffers alive until the consumer fence.
template<class S = Real> class GpuPolaris {
    spatial::GpuKernelSet kernel_;
public:
    static void appendPair(std::vector<uint32_t>& words, const BasicMagnet<S>& a,
                           const BasicMagnet<S>& b, BasicVec3<S> delta) {
        const auto p = detail::prepare(a, b, delta);
        for (auto v : {p.delta.x, p.delta.y, p.delta.z, p.radius, p.signedLimit, p.responseA, p.responseB})
            compute::gpuRealAppend(words, v);
    }

    bool initialize(gfx::Device& d) {
        constexpr bool exact = compute::kGpuRealDeterministic<S>;
        return spatial::gpuKernelSupported(d, 2) && kernel_.initialize(d,
            {{detail::source(true, exact), detail::source(false, exact), 2}}, "POLARIS pairs");
    }
    void shutdown(gfx::Device& d) { kernel_.shutdown(d); }

    bool dispatch(gfx::Device& d, uint32_t count, gfx::BufferHandle pairs, gfx::BufferHandle forces) {
        using spatial::gpu_query_detail::bufferFits;
        constexpr size_t bytes = sizeof(uint32_t) * compute::kGpuRealWords<S>;
        if (!count || count > spatial::kMaxGpuQueryEntries || !kernel_.ready(d) || !d.frameSerial()
            || !spatial::gpuBuffersDistinct({pairs, forces})
            || !bufferFits(d, pairs, count * 7 * bytes) || !bufferFits(d, forces, count * 3 * bytes)) return false;
        alignas(16) std::array<uint32_t, 4> params{count};
        return kernel_.encode(d, 0, {pairs, forces}, params.data(), sizeof params, count);
    }
};
} // namespace aiverse::lib::mechanics::polaris
