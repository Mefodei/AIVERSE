#pragma once
#include "GpuQueryTypes.h"
#if defined(__ARM_NEON) || defined(__ARM_NEON__) || defined(_M_ARM64)
#include <arm_neon.h>
#elif defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP>=2)
#include <emmintrin.h>
#endif

namespace aiverse::spatial {
enum class SpatialSimdBackend { Scalar, Sse2, Neon };
inline constexpr SpatialSimdBackend spatialSimdBackend() noexcept {
#if defined(__ARM_NEON) || defined(__ARM_NEON__) || defined(_M_ARM64)
    return SpatialSimdBackend::Neon;
#elif defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP>=2)
    return SpatialSimdBackend::Sse2;
#else
    return SpatialSimdBackend::Scalar;
#endif
}
// Inputs must be validated XYZ bounds. Ignore padding lane (including NaN).
// This SIMD helper accelerates a float presentation AABB test, not integer
// lockstep simulation and not yet a multi-node SoA traversal.
inline bool spatialAabbOverlap(const GpuBounds& a,const GpuBounds& b) noexcept {
#if defined(__ARM_NEON) || defined(__ARM_NEON__) || defined(_M_ARM64)
    const auto outside=vorrq_u32(vcltq_f32(vld1q_f32(a.hi.data()),vld1q_f32(b.lo.data())),
                                vcltq_f32(vld1q_f32(b.hi.data()),vld1q_f32(a.lo.data())));
    return (vgetq_lane_u32(outside,0)|vgetq_lane_u32(outside,1)|vgetq_lane_u32(outside,2))==0;
#elif defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP>=2)
    const auto outside=_mm_or_ps(_mm_cmplt_ps(_mm_loadu_ps(a.hi.data()),_mm_loadu_ps(b.lo.data())),
                                 _mm_cmplt_ps(_mm_loadu_ps(b.hi.data()),_mm_loadu_ps(a.lo.data())));
    return (_mm_movemask_ps(outside)&7)==0;
#else
    for(size_t i=0;i<3;++i)
        if(a.hi[i]<b.lo[i]||b.hi[i]<a.lo[i])return false;
    return true;
#endif
}
inline bool spatialVisibleSimd(const GpuBounds& b,const GpuQueryParams& p) {
    if(!validGpuBounds(b))return true;
    if(p.info[1]==uint32_t(QueryMode::Aabb))return spatialAabbOverlap(b,p.box);
    return gpuQueryVisible(b,p);
}
} // namespace aiverse::spatial

// ---------------------------------------------------------------------------
// Batch presentation query (docs/simd.md, docs/spatium.md): the flat scan of
// many bounds against one query. Per element the result is bit for bit the
// scalar oracle: kSpatialQueryVisible == gpuQueryVisible(b,p) and
// kSpatialQueryInvalid == !validGpuBounds(b). Four boxes per step (SSE2, NEON,
// WASM SIMD128), eight with AVX2; the frustum test repeats the conservative
// support-point expression of planeRejectsAabb with the same IEEE operations
// in the same order and no contraction. GPU twin: GpuQuery.h (same oracle).
// ---------------------------------------------------------------------------
#include "engine/core/simd/Simd.h"
#include <bit>
#include <span>
#include <vector>
namespace aiverse::spatial {
inline constexpr uint8_t kSpatialQueryVisible=1u,kSpatialQueryInvalid=2u;
namespace spatial_simd_detail {
using aiverse::simd::SimdBackend;
inline uint8_t scalarFlags(const GpuBounds& b,const GpuQueryParams& p) {
    const bool valid=validGpuBounds(b);
    return uint8_t((!valid||gpuQueryVisible(b,p)?kSpatialQueryVisible:0u)|(valid?0u:kSpatialQueryInvalid));
}
// Per-plane constants shared by every vector path.
struct PlaneSetup { float p[4]; float a3; bool hiX,hiY,hiZ; };
inline uint32_t planeSetup(const GpuQueryParams& p,PlaneSetup out[6]) {
    const uint32_t n=p.info[2]<6u?p.info[2]:6u;
    for(uint32_t i=0;i<n;++i){
        const auto& q=p.planes[i];
        out[i]={{q[0],q[1],q[2],q[3]},std::abs(q[3]),q[0]>=0,q[1]>=0,q[2]>=0};
    }
    return n;
}

// Four-lane float operations. One struct per backend, identical semantics:
// IEEE single precision, ordered comparisons (false on NaN), all-ones masks.
#if defined(AIVERSE_SIMD_SSE2)
struct OpsSse2 {
    using F=__m128;
    static F splat(float v){return _mm_set1_ps(v);}
    static void load4(const GpuBounds* b,F& lx,F& ly,F& lz,F& hx,F& hy,F& hz){
        F l0=_mm_load_ps(b[0].lo.data()),l1=_mm_load_ps(b[1].lo.data()),l2=_mm_load_ps(b[2].lo.data()),l3=_mm_load_ps(b[3].lo.data());
        F h0=_mm_load_ps(b[0].hi.data()),h1=_mm_load_ps(b[1].hi.data()),h2=_mm_load_ps(b[2].hi.data()),h3=_mm_load_ps(b[3].hi.data());
        _MM_TRANSPOSE4_PS(l0,l1,l2,l3); _MM_TRANSPOSE4_PS(h0,h1,h2,h3);
        lx=l0;ly=l1;lz=l2;hx=h0;hy=h1;hz=h2;
    }
    static F add(F a,F b){return _mm_add_ps(a,b);}
    static F mul(F a,F b){return _mm_mul_ps(a,b);}
    static F abs(F a){return _mm_andnot_ps(_mm_set1_ps(-0.f),a);}
    static F neg(F a){return _mm_xor_ps(_mm_set1_ps(-0.f),a);}
    static F le(F a,F b){return _mm_cmple_ps(a,b);}
    static F lt(F a,F b){return _mm_cmplt_ps(a,b);}
    static F band(F a,F b){return _mm_and_ps(a,b);}
    static F bor(F a,F b){return _mm_or_ps(a,b);}
    static F bnot(F a){return _mm_xor_ps(a,_mm_castsi128_ps(_mm_set1_epi32(-1)));}
    static uint32_t bits(F m){return uint32_t(_mm_movemask_ps(m));}
};
#endif
#if defined(AIVERSE_SIMD_NEON)
struct OpsNeon {
    using F=float32x4_t;
    static F splat(float v){return vdupq_n_f32(v);}
    static void load4(const GpuBounds* b,F& lx,F& ly,F& lz,F& hx,F& hy,F& hz){
        // GpuBounds is {lo[4],hi[4]}: a stride-4 de-interleave of boxes 0,1
        // gives [lo0,hi0,lo1,hi1] per axis; even lanes are lo, odd are hi.
        const float* f=b[0].lo.data();
        const float32x4x4_t a=vld4q_f32(f),c=vld4q_f32(f+16);
        lx=vuzp1q_f32(a.val[0],c.val[0]);hx=vuzp2q_f32(a.val[0],c.val[0]);
        ly=vuzp1q_f32(a.val[1],c.val[1]);hy=vuzp2q_f32(a.val[1],c.val[1]);
        lz=vuzp1q_f32(a.val[2],c.val[2]);hz=vuzp2q_f32(a.val[2],c.val[2]);
    }
    static F add(F a,F b){return vaddq_f32(a,b);}
    static F mul(F a,F b){return vmulq_f32(a,b);}
    static F abs(F a){return vabsq_f32(a);}
    static F neg(F a){return vnegq_f32(a);}
    static F le(F a,F b){return vreinterpretq_f32_u32(vcleq_f32(a,b));}
    static F lt(F a,F b){return vreinterpretq_f32_u32(vcltq_f32(a,b));}
    static F band(F a,F b){return vreinterpretq_f32_u32(vandq_u32(vreinterpretq_u32_f32(a),vreinterpretq_u32_f32(b)));}
    static F bor(F a,F b){return vreinterpretq_f32_u32(vorrq_u32(vreinterpretq_u32_f32(a),vreinterpretq_u32_f32(b)));}
    static F bnot(F a){return vreinterpretq_f32_u32(vmvnq_u32(vreinterpretq_u32_f32(a)));}
    static uint32_t bits(F m){
        static const uint32_t w[4]={1u,2u,4u,8u};
        return vaddvq_u32(vandq_u32(vreinterpretq_u32_f32(m),vld1q_u32(w)));
    }
};
#endif
#if defined(AIVERSE_SIMD_WASM128)
struct OpsWasm {
    using F=v128_t;
    static F splat(float v){return wasm_f32x4_splat(v);}
    static void load4(const GpuBounds* b,F& lx,F& ly,F& lz,F& hx,F& hy,F& hz){
        auto tr=[](F r0,F r1,F r2,F r3,F& x,F& y,F& z){
            const F t0=wasm_i32x4_shuffle(r0,r1,0,4,1,5),t1=wasm_i32x4_shuffle(r2,r3,0,4,1,5);
            const F t2=wasm_i32x4_shuffle(r0,r1,2,6,3,7),t3=wasm_i32x4_shuffle(r2,r3,2,6,3,7);
            x=wasm_i32x4_shuffle(t0,t1,0,1,4,5);y=wasm_i32x4_shuffle(t0,t1,2,3,6,7);
            z=wasm_i32x4_shuffle(t2,t3,0,1,4,5);
        };
        tr(wasm_v128_load(b[0].lo.data()),wasm_v128_load(b[1].lo.data()),wasm_v128_load(b[2].lo.data()),wasm_v128_load(b[3].lo.data()),lx,ly,lz);
        tr(wasm_v128_load(b[0].hi.data()),wasm_v128_load(b[1].hi.data()),wasm_v128_load(b[2].hi.data()),wasm_v128_load(b[3].hi.data()),hx,hy,hz);
    }
    static F add(F a,F b){return wasm_f32x4_add(a,b);}
    static F mul(F a,F b){return wasm_f32x4_mul(a,b);}
    static F abs(F a){return wasm_f32x4_abs(a);}
    static F neg(F a){return wasm_f32x4_neg(a);}
    static F le(F a,F b){return wasm_f32x4_le(a,b);}
    static F lt(F a,F b){return wasm_f32x4_lt(a,b);}
    static F band(F a,F b){return wasm_v128_and(a,b);}
    static F bor(F a,F b){return wasm_v128_or(a,b);}
    static F bnot(F a){return wasm_v128_not(a);}
    static uint32_t bits(F m){return uint32_t(wasm_i32x4_bitmask(m));}
};
#endif

// One step of four boxes; returns 4 visible bits and 4 invalid bits.
template<class O>
AIVERSE_SIMD_NO_CONTRACT
inline void step4(const GpuBounds* b,const GpuQueryParams& p,const PlaneSetup* planes,uint32_t planeCount,
                  uint32_t& visible,uint32_t& invalid){
    AIVERSE_SIMD_STRICT_FP
    using F=typename O::F;
    F lx,ly,lz,hx,hy,hz; O::load4(b,lx,ly,lz,hx,hy,hz);
    const F lim=O::splat(kGpuCoordinateLimit);
    // validGpuBounds: |lo|<=L && |hi|<=L && lo<=hi on x,y,z (NaN -> invalid)
    F ok=O::band(O::band(O::le(O::abs(lx),lim),O::le(O::abs(hx),lim)),O::le(lx,hx));
    ok=O::band(ok,O::band(O::band(O::le(O::abs(ly),lim),O::le(O::abs(hy),lim)),O::le(ly,hy)));
    ok=O::band(ok,O::band(O::band(O::le(O::abs(lz),lim),O::le(O::abs(hz),lim)),O::le(lz,hz)));
    F reject;
    if(p.info[1]==uint32_t(QueryMode::Aabb)){
        reject=O::bor(O::bor(O::lt(hx,O::splat(p.box.lo[0])),O::lt(O::splat(p.box.hi[0]),lx)),
                      O::bor(O::lt(hy,O::splat(p.box.lo[1])),O::lt(O::splat(p.box.hi[1]),ly)));
        reject=O::bor(reject,O::bor(O::lt(hz,O::splat(p.box.lo[2])),O::lt(O::splat(p.box.hi[2]),lz)));
    }else{
        reject=O::band(lim,O::bnot(lim)); // all false
        const F c2=O::splat(2e-6f),c1=O::splat(1e-6f);
        for(uint32_t i=0;i<planeCount;++i){
            const PlaneSetup& s=planes[i];
            const F x=O::mul(O::splat(s.p[0]),s.hiX?hx:lx);
            const F y=O::mul(O::splat(s.p[1]),s.hiY?hy:ly);
            const F z=O::mul(O::splat(s.p[2]),s.hiZ?hz:lz);
            const F margin=O::add(O::mul(O::add(O::add(O::add(O::abs(x),O::abs(y)),O::abs(z)),O::splat(s.a3)),c2),c1);
            const F d=O::add(O::add(O::add(x,y),z),O::splat(s.p[3]));
            reject=O::bor(reject,O::lt(d,O::neg(margin)));
        }
    }
    const uint32_t okBits=O::bits(ok);
    invalid=~okBits&15u;
    visible=(~O::bits(reject)|invalid)&15u;
}

#if defined(AIVERSE_SIMD_AVX2)
// Eight boxes per step: two four-box transposes joined into 256-bit lanes.
// Helpers are named functions, not lambdas: a lambda does not inherit the
// target attribute.
AIVERSE_SIMD_TARGET_AVX2 inline __m256 avxRow(const GpuBounds* q,int i,bool hi){
    return _mm256_set_m128(_mm_load_ps(hi?q[i+4].hi.data():q[i+4].lo.data()),
                           _mm_load_ps(hi?q[i].hi.data():q[i].lo.data()));
}
AIVERSE_SIMD_TARGET_AVX2 inline void avxTranspose(const GpuBounds* q,bool hi,__m256& x,__m256& y,__m256& z){
    const __m256 r0=avxRow(q,0,hi),r1=avxRow(q,1,hi),r2=avxRow(q,2,hi),r3=avxRow(q,3,hi);
    const __m256 t0=_mm256_unpacklo_ps(r0,r1),t1=_mm256_unpacklo_ps(r2,r3);
    const __m256 t2=_mm256_unpackhi_ps(r0,r1),t3=_mm256_unpackhi_ps(r2,r3);
    x=_mm256_shuffle_ps(t0,t1,_MM_SHUFFLE(1,0,1,0));
    y=_mm256_shuffle_ps(t0,t1,_MM_SHUFFLE(3,2,3,2));
    z=_mm256_shuffle_ps(t2,t3,_MM_SHUFFLE(1,0,1,0));
}
AIVERSE_SIMD_TARGET_AVX2 inline __m256 avxAbs(__m256 v){return _mm256_andnot_ps(_mm256_set1_ps(-0.f),v);}
AIVERSE_SIMD_TARGET_AVX2 inline __m256 avxLe(__m256 a,__m256 c){return _mm256_cmp_ps(a,c,_CMP_LE_OQ);}
AIVERSE_SIMD_TARGET_AVX2 inline __m256 avxLt(__m256 a,__m256 c){return _mm256_cmp_ps(a,c,_CMP_LT_OQ);}
AIVERSE_SIMD_TARGET_AVX2 inline __m256 avxAxisOk(__m256 lo,__m256 hi,__m256 lim){
    return _mm256_and_ps(_mm256_and_ps(avxLe(avxAbs(lo),lim),avxLe(avxAbs(hi),lim)),avxLe(lo,hi));
}
AIVERSE_SIMD_TARGET_AVX2 AIVERSE_SIMD_NO_CONTRACT
inline void step8Avx2(const GpuBounds* b,const GpuQueryParams& p,const PlaneSetup* planes,uint32_t planeCount,
                      uint32_t& visible,uint32_t& invalid){
    AIVERSE_SIMD_STRICT_FP
    __m256 lx,ly,lz,hx,hy,hz; avxTranspose(b,false,lx,ly,lz); avxTranspose(b,true,hx,hy,hz);
    const __m256 lim=_mm256_set1_ps(kGpuCoordinateLimit);
    const __m256 ok=_mm256_and_ps(_mm256_and_ps(avxAxisOk(lx,hx,lim),avxAxisOk(ly,hy,lim)),avxAxisOk(lz,hz,lim));
    // Masks go to integer registers where they are computed. Kept in __m256 until the end of the function, MSVC without
    // /arch:AVX2 reads them back after its vzeroupper and pays an SSE/AVX transition penalty on every call.
    const uint32_t okBits=uint32_t(_mm256_movemask_ps(ok));
    uint32_t rejectBits=0;
    if(p.info[1]==uint32_t(QueryMode::Aabb)){
        __m256 reject=_mm256_or_ps(_mm256_or_ps(avxLt(hx,_mm256_set1_ps(p.box.lo[0])),avxLt(_mm256_set1_ps(p.box.hi[0]),lx)),
                                   _mm256_or_ps(avxLt(hy,_mm256_set1_ps(p.box.lo[1])),avxLt(_mm256_set1_ps(p.box.hi[1]),ly)));
        reject=_mm256_or_ps(reject,_mm256_or_ps(avxLt(hz,_mm256_set1_ps(p.box.lo[2])),avxLt(_mm256_set1_ps(p.box.hi[2]),lz)));
        rejectBits=uint32_t(_mm256_movemask_ps(reject));
    }else{
        const __m256 c2=_mm256_set1_ps(2e-6f),c1=_mm256_set1_ps(1e-6f),sign=_mm256_set1_ps(-0.f);
        for(uint32_t i=0;i<planeCount;++i){
            const PlaneSetup& s=planes[i];
            const __m256 x=_mm256_mul_ps(_mm256_set1_ps(s.p[0]),s.hiX?hx:lx);
            const __m256 y=_mm256_mul_ps(_mm256_set1_ps(s.p[1]),s.hiY?hy:ly);
            const __m256 z=_mm256_mul_ps(_mm256_set1_ps(s.p[2]),s.hiZ?hz:lz);
            const __m256 margin=_mm256_add_ps(_mm256_mul_ps(_mm256_add_ps(_mm256_add_ps(_mm256_add_ps(avxAbs(x),avxAbs(y)),avxAbs(z)),
                                                                          _mm256_set1_ps(s.a3)),c2),c1);
            const __m256 d=_mm256_add_ps(_mm256_add_ps(_mm256_add_ps(x,y),z),_mm256_set1_ps(s.p[3]));
            rejectBits|=uint32_t(_mm256_movemask_ps(avxLt(d,_mm256_xor_ps(sign,margin))));
        }
    }
    invalid=~okBits&255u;
    visible=(~rejectBits|invalid)&255u;
}
#endif

template<class Sink>
inline void run(std::span<const GpuBounds> bounds,const GpuQueryParams& p,SimdBackend backend,Sink&& sink){
    const SimdBackend be=aiverse::simd::simdResolve(backend);
    PlaneSetup planes[6]; const uint32_t planeCount=planeSetup(p,planes);
    size_t i=0; const size_t n=bounds.size();
    uint32_t vis=0,inv=0;
    switch(be){
#if defined(AIVERSE_SIMD_AVX2)
    case SimdBackend::Avx2:
        for(;i+8<=n;i+=8){step8Avx2(bounds.data()+i,p,planes,planeCount,vis,inv);sink(i,8u,vis,inv);}
        [[fallthrough]];
#endif
#if defined(AIVERSE_SIMD_SSE2)
    case SimdBackend::Sse2:
        for(;i+4<=n;i+=4){step4<OpsSse2>(bounds.data()+i,p,planes,planeCount,vis,inv);sink(i,4u,vis,inv);}
        break;
#endif
#if defined(AIVERSE_SIMD_NEON)
    case SimdBackend::Neon:
        for(;i+4<=n;i+=4){step4<OpsNeon>(bounds.data()+i,p,planes,planeCount,vis,inv);sink(i,4u,vis,inv);}
        break;
#endif
#if defined(AIVERSE_SIMD_WASM128)
    case SimdBackend::Wasm128:
        for(;i+4<=n;i+=4){step4<OpsWasm>(bounds.data()+i,p,planes,planeCount,vis,inv);sink(i,4u,vis,inv);}
        break;
#endif
    default: break;
    }
    for(;i<n;++i){
        const uint8_t f=scalarFlags(bounds[i],p);
        sink(i,1u,uint32_t(f&kSpatialQueryVisible),uint32_t((f&kSpatialQueryInvalid)?1u:0u));
    }
}
} // namespace spatial_simd_detail

// flags[i] = kSpatialQueryVisible | kSpatialQueryInvalid per bound (flags.size() >= bounds.size()).
inline void spatialQueryFlags(std::span<const GpuBounds> bounds,const GpuQueryParams& p,std::span<uint8_t> flags,
                              aiverse::simd::SimdBackend backend=aiverse::simd::SimdBackend::Auto){
    spatial_simd_detail::run(bounds,p,backend,[&](size_t at,uint32_t lanes,uint32_t vis,uint32_t inv){
        for(uint32_t l=0;l<lanes;++l)
            flags[at+l]=uint8_t(((vis>>l)&1u)*kSpatialQueryVisible|((inv>>l)&1u)*kSpatialQueryInvalid);
    });
}
// Appends the indices of visible bounds (ascending) to `out`; returns the number of invalid bounds (fail open).
inline uint32_t spatialQueryCollect(std::span<const GpuBounds> bounds,const GpuQueryParams& p,std::vector<uint32_t>& out,
                                    aiverse::simd::SimdBackend backend=aiverse::simd::SimdBackend::Auto){
    uint32_t invalid=0;
    spatial_simd_detail::run(bounds,p,backend,[&](size_t at,uint32_t lanes,uint32_t vis,uint32_t inv){
        invalid+=uint32_t(std::popcount(inv));
        while(vis){
            const uint32_t l=uint32_t(std::countr_zero(vis)); vis&=vis-1u;
            out.push_back(uint32_t(at+l));
        }
        (void)lanes;
    });
    return invalid;
}
} // namespace aiverse::spatial
