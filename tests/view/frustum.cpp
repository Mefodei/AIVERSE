#include "engine/view/Frustum.h"
#include "../AlwaysCheck.h"
#include "engine/core/simd/StrictFp.h"
#include <cmath>
#include <limits>
using namespace aiverse;
// Preserve the exact old View side-plane predicate, including edge
// equality, normalized planes and fail-open unordered comparisons. The
// references are unfused like the engine predicates (GCC fuses a*b+c on
// AArch64 otherwise and the comparison flips at plane edges).
AIVERSE_SIMD_NO_CONTRACT static bool legacyBox(const view::SideFrustum& f,render::float3 mn,render::float3 mx){
    AIVERSE_SIMD_STRICT_FP
    for(const auto& plane:f.planes){
        const render::float3 q{plane.x>=0?mx.x:mn.x,
            plane.y>=0?mx.y:mn.y,plane.z>=0?mx.z:mn.z};
        if(plane.x*q.x+plane.y*q.y+plane.z*q.z+plane.w<0.f)return false;
    }
    return true;
}
AIVERSE_SIMD_NO_CONTRACT static bool legacySphere(const view::SideFrustum& f,render::float3 c,float radius){
    AIVERSE_SIMD_STRICT_FP
    if(!std::isfinite(radius)||radius<0.f)return false;
    for(size_t i=0;i<f.planes.size();++i){
        const auto& plane=f.planes[i];
        if(plane.x*c.x+plane.y*c.y+plane.z*c.z+plane.w<
            -radius*f.normalLengths[i])return false;
    }
    return true;
}
int main() {
    const render::mat4 identity{};
    const auto a=view::SideFrustum::fromViewProjection(identity);
    AIVERSE_TEST_CHECK(a.visibleAABB({-.5f,-.5f,-1},{.5f,.5f,1}));
    AIVERSE_TEST_CHECK(!a.visibleAABB({2,0,0},{3,1,1}));
    AIVERSE_TEST_CHECK(!a.visibleAABB({-3,0,0},{-2,1,1}));
    const auto s=view::SideFrustum::fromViewProjection(identity,true);
    AIVERSE_TEST_CHECK(s.normalLengths[0]>0.999f && s.normalLengths[0]<1.001f);
    AIVERSE_TEST_CHECK(s.visibleSphere({0,0,0},.2f));
    AIVERSE_TEST_CHECK(!s.visibleSphere({3,0,0},.5f));
    AIVERSE_TEST_CHECK(s.visibleSphere({1.15f,0,0},.2f));
    AIVERSE_TEST_CHECK(!s.visibleSphere({0,3,0},.5f));
    render::mat4 skew=identity;
    skew.at(0,1)=.3f;skew.at(1,2)=-.25f;skew.at(3,2)=.1f;
    const auto oblique=view::SideFrustum::fromViewProjection(skew);
    const auto obliqueNormalized=view::SideFrustum::fromViewProjection(skew,true);
    for(const auto& f:{a,s,oblique,obliqueNormalized}){
        for(int x=-30;x<=30;++x)for(int y=-30;y<=30;++y){
            const render::float3 mn{float(x)*.1f,float(y)*.1f,-.5f};
            const render::float3 mx{mn.x+.3f,mn.y+.2f,.5f};
            AIVERSE_TEST_CHECK(f.visibleAABB(mn,mx)==legacyBox(f,mn,mx));
            for(float radius:{0.f,.2f,1.f,-1.f,std::numeric_limits<float>::quiet_NaN()})
                AIVERSE_TEST_CHECK(f.visibleSphere(mn,radius)==legacySphere(f,mn,radius));
        }
        const float nan=std::numeric_limits<float>::quiet_NaN();
        const render::float3 mn{nan,0,0},mx{nan,1,1};
        AIVERSE_TEST_CHECK(f.visibleAABB(mn,mx)==legacyBox(f,mn,mx));
    }

}
