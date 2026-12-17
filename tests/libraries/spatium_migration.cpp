#include "engine/spatial/AdaptiveSpatial.h"
#include "engine/spatial/SpatialTree.h"
#include "engine/spatial/GpuQueryTypes.h"
#include "engine/core/simd/StrictFp.h"
#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>

using namespace aiverse::lib::algorithms;
using namespace aiverse::spatial;
static void check(bool ok){if(!ok){std::cerr<<"SPATIUM migration parity failure\n";std::exit(1);}}
// The previous plane formulas, evaluated like the engine predicates: no FMA contraction (clang contracts a*b+c by
// default on arm64, the predicates never do), so the comparison holds on every architecture.
AIVERSE_SIMD_NO_CONTRACT static bool referenceExact(const std::array<float,4>& plane,float qx,float qy,float qz){
    AIVERSE_SIMD_STRICT_FP
    return plane[0]*qx+plane[1]*qy+plane[2]*qz+plane[3]<0.f;
}
AIVERSE_SIMD_NO_CONTRACT static bool referenceConservative(const std::array<float,4>& plane,float qx,float qy,float qz){
    AIVERSE_SIMD_STRICT_FP
    const float a=plane[0]*qx,b=plane[1]*qy,d=plane[2]*qz;
    const float margin=(std::abs(a)+std::abs(b)+std::abs(d)+std::abs(plane[3]))*2e-6f+1e-6f;
    return ((a+b)+d)+plane[3]<-margin;
}
AIVERSE_SIMD_NO_CONTRACT static bool referenceSphere(const std::array<float,4>& plane,const std::array<float,3>& c,float radius,float length){
    AIVERSE_SIMD_STRICT_FP
    return plane[0]*c[0]+plane[1]*c[1]+plane[2]*c[2]+plane[3]<-radius*length;
}
int main(){
    using Index=AdaptiveSpatial2D<size_t>;
    // Same conversion as EVOLVE: authoritative half-open cm extents become
    // inclusive index bounds; overlapping regions keep snapshot ordinal order.
    struct Region {int64_t x0,z0,x1,z1;};
    const std::vector<Region> zones{{-20,-20,1,1},{0,0,20,20},{-10,-10,10,10},
                                    {-20,-20,-10,10},{20,0,21,1}};
    std::vector<Index::Entry> entries;
    for(size_t i=0;i<zones.size();++i){
        const auto& z=zones[i];
        entries.push_back({i,{{z.x0,z.z0},{z.x1-1,z.z1-1}}});
    }
    Index index;Index::Config c;c.backend=Index::Backend::Bvh;
    index.build(entries,c);
    Bvh2D<size_t> legacy;legacy.build(entries);
    check(index.backend()==Index::Backend::Bvh);
    size_t integerQueries=0;
    for(int64_t x=-22;x<=22;++x)for(int64_t z=-22;z<=22;++z){
        std::vector<size_t> actual,old,expected;
        index.queryPoint({x,z},actual);legacy.queryPoint({x,z},old);
        for(size_t i=0;i<zones.size();++i){
            const auto& a=zones[i];
            if(x>=a.x0&&x<a.x1&&z>=a.z0&&z<a.z1)expected.push_back(i);
        }
        check(actual==old&&actual==expected);++integerQueries;
    }
    // A pinned tree build rejects invalid input without destroying its
    // already-published index (the old BVH did its own validation).
    auto invalid=entries;invalid.push_back(entries.front());
    bool rejected=false;
    try{index.build(invalid,c);}catch(const std::invalid_argument&){rejected=true;}
    check(rejected&&index.size()==entries.size());
    std::vector<size_t> hit;
    index.queryPoint({0,0},hit);check(hit==std::vector<size_t>({0,1,2}));
    Quadtree<size_t> tree({{-100,-100},{100,100}});
    tree.upsert(1,{{-1,-1},{1,1}});
    tree.query({{0,0},{0,0}},hit);check(hit==std::vector<size_t>{1});
    tree.clear();check(tree.size()==0);
    // Compare the shared exact and conservative plane policies to their
    // previous formulas. Near-plane semantics intentionally remain distinct.
    size_t planeQueries=0;
    const std::array<std::array<float,4>,5> planes{{{1,0,0,1},{-1,0,0,1},
        {.3f,-.7f,.4f,.1f},{0,0,0,0},{std::numeric_limits<float>::quiet_NaN(),0,0,1}}};
    for(const auto& plane:planes){
        for(int x=-50;x<=50;++x)for(int y=-50;y<=50;++y){
            const std::array<float,3> lo{float(x)*.1f,float(y)*.1f,-.5f};
            const std::array<float,3> hi{lo[0]+.3f,lo[1]+.2f,.5f};
            const float qx=plane[0]>=0?hi[0]:lo[0];
            const float qy=plane[1]>=0?hi[1]:lo[1];
            const float qz=plane[2]>=0?hi[2]:lo[2];
            const bool exact=referenceExact(plane,qx,qy,qz);
            const bool conservative=referenceConservative(plane,qx,qy,qz);
            check(planeRejectsAabb<PlaneBoundary::Exact>(plane,lo,hi)==exact);
            check(planeRejectsAabb<PlaneBoundary::Conservative>(plane,lo,hi)==conservative);
            for(float radius:{0.f,.2f,1.f}){
                const float length=std::sqrt(plane[0]*plane[0]+plane[1]*plane[1]+plane[2]*plane[2]);
                const bool sphere=referenceSphere(plane,lo,radius,length);
                check(planeRejectsSphere(plane,lo,radius,length)==sphere);
            }
            ++planeQueries;
        }
    }
    const std::array<float,4> p{-1,0,0,1};
    const std::array<float,3> lo{1.0000001f,0,0},hi{2,1,1};
    check(planeRejectsAabb<PlaneBoundary::Exact>(p,lo,hi));
    check(!planeRejectsAabb<PlaneBoundary::Conservative>(p,lo,hi));
    GpuQueryParams q{};q.info={1,uint32_t(QueryMode::Frustum),1,0};q.planes[0]=p;
    check(gpuQueryVisible({{lo[0],0,0,0},{2,1,1,0}},q));
    std::cout<<"SPATIUM migration CPU parity PASS integerQueries="<<integerQueries
             <<" planeQueries="<<planeQueries<<"\n";
}
