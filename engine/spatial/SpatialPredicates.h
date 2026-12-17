#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include "engine/core/simd/StrictFp.h"

namespace aiverse::spatial {

// Keep existing exact side-plane behavior distinct from the conservative
// presentation query margin. Both use the same support-point convention.
enum class PlaneBoundary { Exact, Conservative };

template<std::size_t N>
inline std::array<float,3> planeSupportPoint(const std::array<float,4>& plane,
                                             const std::array<float,N>& lo,
                                             const std::array<float,N>& hi) noexcept {
    static_assert(N>=3);
    const float qx=plane[0]>=0?hi[0]:lo[0];
    const float qy=plane[1]>=0?hi[1]:lo[1];
    const float qz=plane[2]>=0?hi[2]:lo[2];
    return {qx,qy,qz};
}

// View compares to its pre-SIMD expression at the boundary, including the
// caller's multiply-add rounding. A box uses its support point and zero limit.
// A sphere uses its center and the signed radius in plane units.
inline bool viewPlaneRejects(const std::array<float,4>& plane,
                             const std::array<float,3>& point,float limit) noexcept {
    return plane[0]*point[0]+plane[1]*point[1]+plane[2]*point[2]+plane[3]<limit;
}

// Strict IEEE evaluation (no FMA contraction): the batch SIMD path in
// SpatialSimd.h reproduces this expression lane by lane, bit for bit.
template<PlaneBoundary Boundary,std::size_t N>
AIVERSE_SIMD_NO_CONTRACT
inline bool planeRejectsAabb(const std::array<float,4>& plane,
                            const std::array<float,N>& lo,
                            const std::array<float,N>& hi) noexcept {
    AIVERSE_SIMD_STRICT_FP
    const auto [qx,qy,qz]=planeSupportPoint(plane,lo,hi);
    if constexpr(Boundary==PlaneBoundary::Exact) {
        return plane[0]*qx+plane[1]*qy+plane[2]*qz+plane[3]<0.f;
    }else{
        const float x=plane[0]*qx,y=plane[1]*qy,z=plane[2]*qz;
        const float margin=(std::abs(x)+std::abs(y)+std::abs(z)+std::abs(plane[3]))*2e-6f+1e-6f;
        return ((x+y)+z)+plane[3]<-margin;
    }
}

// No FMA contraction either (clang contracts by default on arm64), so arm64 and x86 agree.
AIVERSE_SIMD_NO_CONTRACT
inline bool planeRejectsSphere(const std::array<float,4>& plane,
                              const std::array<float,3>& center,
                              float radius,float normalLength) noexcept {
    AIVERSE_SIMD_STRICT_FP
    return plane[0]*center[0]+plane[1]*center[1]+plane[2]*center[2]+plane[3]<
           -radius*normalLength;
}

// Ray/AABB contracts deliberately differ. Direct division preserves the
// runtime GI shader's near-parallel test; the reciprocal policy preserves the
// offline baker's signed-direction floor and far endpoint expansion.
// Neither contract changes caller validation, traversal or triangle tests.
template<class Point>
inline bool rayAabbDirect(const Point& lower,const Point& upper,
                          const Point& origin,const Point& direction,
                          float maxDist,float parallelEpsilon) noexcept {
    float lo=0,hi=maxDist;
    for(std::size_t k=0;k<3;++k){
        const float p=origin[k],d=direction[k],mn=lower[k],mx=upper[k];
        if(std::abs(d)<parallelEpsilon){
            if(p<mn||p>mx)return false;
            continue;
        }
        float t0=(mn-p)/d,t1=(mx-p)/d;
        if(t0>t1)std::swap(t0,t1);
        lo=std::max(lo,t0);
        hi=std::min(hi,t1);
        if(lo>hi)return false;
    }
    return true;
}

template<class Point>
inline std::array<float,3> rayAabbFlooredInverse(const Point& direction,float epsilon) noexcept {
    std::array<float,3> inv{};
    for(std::size_t k=0;k<3;++k)
        inv[k]=1.0f/(std::fabs(direction[k])>epsilon?direction[k]:epsilon);
    return inv;
}

template<class Bounds,class Point>
inline bool rayAabbReciprocal(const Bounds& lower,const Bounds& upper,
                              const Point& origin,const Point& inverse,
                              float maxDist,float farScale,float& nearDist) noexcept {
    float lo=0,hi=maxDist;
    for(std::size_t k=0;k<3;++k){
        float a=(lower[k]-origin[k])*inverse[k],b=(upper[k]-origin[k])*inverse[k];
        if(a>b)std::swap(a,b);
        lo=std::max(lo,a);hi=std::min(hi,b*farScale);
    }
    nearDist=lo;
    return lo<=hi;
}


// Validated presentation picking interval. Preserve caller's original
// reciprocal versus direct arithmetic and initial near/far clipping.
// Unlike the broad-phase predicate above this rejects malformed bounds
// and rays and publishes distances only on success. A zero direction
// inside a box yields the initial interval; the owner validates ray length.
enum class RaySlabArithmetic { Divide, MultiplyInverse };
template<RaySlabArithmetic Arithmetic,class Point>
inline bool rayAabbPickInterval(const Point& lower,const Point& upper,
                                const Point& origin,const Point& direction,
                                float initialNear,float initialFar,float parallelEpsilon,
                                float& nearOut,float& farOut) noexcept {
    float nearT=initialNear,farT=initialFar;
    for(std::size_t k=0;k<3;++k){
        const float mn=lower[k],mx=upper[k],p=origin[k],d=direction[k];
        if(!std::isfinite(mn)||!std::isfinite(mx)||mn>mx||
           !std::isfinite(p)||!std::isfinite(d))return false;
        if(std::abs(d)<parallelEpsilon){
            if(p<mn||p>mx)return false;
            continue;
        }
        float a,b;
        if constexpr(Arithmetic==RaySlabArithmetic::Divide){
            a=(mn-p)/d;b=(mx-p)/d;
        }else{
            const float inv=1.0f/d;
            a=(mn-p)*inv;b=(mx-p)*inv;
        }
        nearT=std::max(nearT,std::min(a,b));
        farT=std::min(farT,std::max(a,b));
        if(nearT>farT)return false;
    }
    nearOut=nearT;farOut=farT;return true;
}

// Even-odd polygon coverage for points with .x/.y. Strict crossing
// convention: do not introduce a boundary epsilon or change coordinate
// arithmetic (vertex differences retain their original scalar type).
template<class Points>
inline bool evenOddContains(const Points& points,double x,double y) noexcept {
    if(points.size()<3)return false;
    bool inside=false;
    for(std::size_t i=0,j=points.size()-1;i<points.size();j=i++){
        const auto a=points[i],p=points[j];
        if((a.y>y)!=(p.y>y)&&x<(p.x-a.x)*(y-a.y)/(p.y-a.y)+a.x)
            inside=!inside;
    }
    return inside;
}

} // namespace aiverse::spatial
