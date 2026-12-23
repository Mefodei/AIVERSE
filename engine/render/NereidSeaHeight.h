#pragma once
// Height of the spectral sea at one place, summed on the CPU from its largest waves: what a boat, a camera or a swimmer rides
// on. The sheets the GPU draws are the same waves (NereidSeaWaves.h); the test compares the two.
//
// Presentation only: floats, never an input of the deterministic simulation. GPU-TWIN: the displacement sheet itself.
// Every backend returns the same bits as the scalar loop: four lanes, summed lane by lane, no contraction.
#include "engine/core/simd/Simd.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace aiverse::render::nereidsea {

/// Waves of one band, the highest first. Lengths are in turns: a wave stands at kx*east + ky*north - pace*seconds + phase.
struct WaveList {
    std::vector<double> kx,ky,dx,dy,pace,phase,height;
    std::size_t near=0;                                     // so many of them move the water sideways enough to matter
    std::size_t size()const{return kx.size();}
    void add(double x,double y,double ux,double uy,double p,double at,double h) {
        kx.push_back(x);ky.push_back(y);dx.push_back(ux);dy.push_back(uy);pace.push_back(p);phase.push_back(at);height.push_back(h);
    }
    void pad(){while(size()%4)add(0,0,0,0,0,0,0);near=std::min((near+3)/4*4,size());}
};
struct WaveSum {double east=0,north=0,up=0;};               // sideways way and height

/// Sine of x turns, |x| below 2^31, to a thousandth: there are thousands of waves to sum.
AIVERSE_SIMD_NO_CONTRACT inline double turnSine(double x) {
    AIVERSE_SIMD_STRICT_FP
    x=x-double(std::int32_t(x));
    if(x>.5)x=x-1;
    if(x<-.5)x=x+1;
    const double a=std::fabs(x),y=8*x-16*x*a,b=std::fabs(y);
    return y*(.775+.225*b);
}

namespace height_detail {
AIVERSE_SIMD_NO_CONTRACT inline WaveSum scalar(const WaveList& w,std::size_t count,double e,double n,double t) {
    AIVERSE_SIMD_STRICT_FP
    double E[4]{},N[4]{},U[4]{};
    for(std::size_t i=0;i<count;++i) {
        const std::size_t l=i&3;
        const double a=((w.kx[i]*e+w.ky[i]*n)-w.pace[i]*t)+w.phase[i];
        const double s=turnSine(a)*w.height[i],c=turnSine(a+.25)*w.height[i];
        E[l]=E[l]-s*w.dx[i];N[l]=N[l]-s*w.dy[i];U[l]=U[l]+c;
    }
    return {(E[0]+E[1])+(E[2]+E[3]),(N[0]+N[1])+(N[2]+N[3]),(U[0]+U[1])+(U[2]+U[3])};
}
#if defined(AIVERSE_SIMD_AVX2)
AIVERSE_SIMD_TARGET_AVX2 inline __m256d sine4(__m256d x) {
    const __m256d sign=_mm256_set1_pd(-0.0),one=_mm256_set1_pd(1),half=_mm256_set1_pd(.5);
    x=_mm256_sub_pd(x,_mm256_cvtepi32_pd(_mm256_cvttpd_epi32(x)));
    x=_mm256_sub_pd(x,_mm256_and_pd(_mm256_cmp_pd(x,half,_CMP_GT_OQ),one));
    x=_mm256_add_pd(x,_mm256_and_pd(_mm256_cmp_pd(x,_mm256_set1_pd(-.5),_CMP_LT_OQ),one));
    const __m256d a=_mm256_andnot_pd(sign,x);
    const __m256d y=_mm256_sub_pd(_mm256_mul_pd(_mm256_set1_pd(8),x),_mm256_mul_pd(_mm256_mul_pd(_mm256_set1_pd(16),x),a));
    return _mm256_mul_pd(y,_mm256_add_pd(_mm256_set1_pd(.775),_mm256_mul_pd(_mm256_set1_pd(.225),_mm256_andnot_pd(sign,y))));
}
AIVERSE_SIMD_TARGET_AVX2 inline WaveSum avx2(const WaveList& w,std::size_t count,double e,double n,double t) {
    const __m256d e4=_mm256_set1_pd(e),n4=_mm256_set1_pd(n),t4=_mm256_set1_pd(t),quarter=_mm256_set1_pd(.25);
    __m256d E=_mm256_setzero_pd(),N=E,U=E;
    for(std::size_t i=0;i<count;i+=4) {
        const __m256d a=_mm256_add_pd(_mm256_sub_pd(_mm256_add_pd(_mm256_mul_pd(_mm256_loadu_pd(&w.kx[i]),e4),_mm256_mul_pd(_mm256_loadu_pd(&w.ky[i]),n4)),
                                                    _mm256_mul_pd(_mm256_loadu_pd(&w.pace[i]),t4)),_mm256_loadu_pd(&w.phase[i]));
        const __m256d h=_mm256_loadu_pd(&w.height[i]),s=_mm256_mul_pd(sine4(a),h),c=_mm256_mul_pd(sine4(_mm256_add_pd(a,quarter)),h);
        E=_mm256_sub_pd(E,_mm256_mul_pd(s,_mm256_loadu_pd(&w.dx[i])));N=_mm256_sub_pd(N,_mm256_mul_pd(s,_mm256_loadu_pd(&w.dy[i])));U=_mm256_add_pd(U,c);
    }
    alignas(32) double a[4],b[4],c[4];_mm256_store_pd(a,E);_mm256_store_pd(b,N);_mm256_store_pd(c,U);
    return {(a[0]+a[1])+(a[2]+a[3]),(b[0]+b[1])+(b[2]+b[3]),(c[0]+c[1])+(c[2]+c[3])};
}
#endif
#if defined(AIVERSE_SIMD_NEON)
AIVERSE_SIMD_NO_CONTRACT inline float64x2_t sine2(float64x2_t x) {
    AIVERSE_SIMD_STRICT_FP
    const float64x2_t one=vdupq_n_f64(1);
    const auto when=[&](uint64x2_t m){return vreinterpretq_f64_u64(vandq_u64(m,vreinterpretq_u64_f64(one)));};
    x=vsubq_f64(x,vcvtq_f64_s64(vcvtq_s64_f64(x)));
    x=vsubq_f64(x,when(vcgtq_f64(x,vdupq_n_f64(.5))));
    x=vaddq_f64(x,when(vcltq_f64(x,vdupq_n_f64(-.5))));
    const float64x2_t y=vsubq_f64(vmulq_f64(vdupq_n_f64(8),x),vmulq_f64(vmulq_f64(vdupq_n_f64(16),x),vabsq_f64(x)));
    return vmulq_f64(y,vaddq_f64(vdupq_n_f64(.775),vmulq_f64(vdupq_n_f64(.225),vabsq_f64(y))));
}
AIVERSE_SIMD_NO_CONTRACT inline WaveSum neon(const WaveList& w,std::size_t count,double e,double n,double t) {
    AIVERSE_SIMD_STRICT_FP
    const float64x2_t e2=vdupq_n_f64(e),n2=vdupq_n_f64(n),t2=vdupq_n_f64(t),quarter=vdupq_n_f64(.25);
    float64x2_t E[2]={vdupq_n_f64(0),vdupq_n_f64(0)},N[2]={E[0],E[0]},U[2]={E[0],E[0]};
    for(std::size_t i=0;i<count;i+=4)for(int l=0;l<2;++l) {
        const std::size_t k=i+std::size_t(l)*2;
        const float64x2_t a=vaddq_f64(vsubq_f64(vaddq_f64(vmulq_f64(vld1q_f64(&w.kx[k]),e2),vmulq_f64(vld1q_f64(&w.ky[k]),n2)),
                                                vmulq_f64(vld1q_f64(&w.pace[k]),t2)),vld1q_f64(&w.phase[k]));
        const float64x2_t h=vld1q_f64(&w.height[k]),s=vmulq_f64(sine2(a),h),c=vmulq_f64(sine2(vaddq_f64(a,quarter)),h);
        E[l]=vsubq_f64(E[l],vmulq_f64(s,vld1q_f64(&w.dx[k])));N[l]=vsubq_f64(N[l],vmulq_f64(s,vld1q_f64(&w.dy[k])));U[l]=vaddq_f64(U[l],c);
    }
    const auto all=[](const float64x2_t* v){return (vgetq_lane_f64(v[0],0)+vgetq_lane_f64(v[0],1))+(vgetq_lane_f64(v[1],0)+vgetq_lane_f64(v[1],1));};
    return {all(E),all(N),all(U)};
}
#endif
} // namespace height_detail

/// Sum of the first `count` waves (a multiple of four) at a place in metres and a moment in seconds.
inline WaveSum sumWaves(const WaveList& w,std::size_t count,double east,double north,double seconds,
                        simd::SimdBackend backend=simd::SimdBackend::Auto) {
    [[maybe_unused]] const auto use=simd::simdResolve(backend);
#if defined(AIVERSE_SIMD_AVX2)
    if(use==simd::SimdBackend::Avx2)return height_detail::avx2(w,count,east,north,seconds);
#endif
#if defined(AIVERSE_SIMD_NEON)
    if(use==simd::SimdBackend::Neon)return height_detail::neon(w,count,east,north,seconds);
#endif
    return height_detail::scalar(w,count,east,north,seconds);
}

} // namespace aiverse::render::nereidsea
