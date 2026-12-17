// SPATIUM stage 43 parity: the voxel picking ray (VoxelQuery voxelRaycast)
// now walks cells through spatial::walkFixedGridRay. The legacy private Fixed
// DDA is copied verbatim below (world access replaced by a cell predicate) and
// must agree bit-for-bit: same cells, entered axis/face, t and stop result.
#include "engine/core/Fixed.h"
#include "engine/spatial/FixedGridRay.h"
#include <array>
#include <cstdio>
#include <random>
#include <vector>

using namespace aiverse;

struct Step{std::array<std::int32_t,3> cell,before;int axis,dir;std::int64_t t;};
static bool operator==(const Step& a,const Step& b){
    return a.cell==b.cell&&a.before==b.before&&a.axis==b.axis&&a.dir==b.dir&&a.t==b.t;
}

// Legacy walk from engine/toolkit/voxel/VoxelQuery.h before stage 43.
template<class Solid>
static bool legacyWalk(const std::array<Real,3>& start,const std::array<Real,3>& delta,int maxSteps,Solid solid,std::vector<Step>& steps){
    std::array<std::int32_t,3> cell{static_cast<std::int32_t>(start[0].floorInt()),static_cast<std::int32_t>(start[1].floorInt()),static_cast<std::int32_t>(start[2].floorInt())};
    const Real huge=fromQ16(std::int64_t(1)<<46);
    int step[3];Real tMax[3],tDelta[3];
    for(int a=0;a<3;++a){auto d=delta[a];auto s=start[a];auto c=cell[a];
        if(d == Real{}){step[a]=0;tMax[a]=huge;tDelta[a]=huge;continue;}
        step[a]=d > Real{}?1:-1;auto ad=fxAbs(d);tDelta[a]=1_fx/ad;
        auto boundary=d > Real{}?Real::fromInt(c+1)-s:s-Real::fromInt(c);tMax[a]=boundary/ad;}
    for(int i=0;i<maxSteps;++i){
        int a=tMax[0]<=tMax[1]?(tMax[0]<=tMax[2]?0:2):(tMax[1]<=tMax[2]?1:2);
        if(tMax[a]>1_fx)return false;
        auto before=cell;cell[a]+=step[a];auto t=tMax[a];tMax[a]+=tDelta[a];
        steps.push_back({cell,before,a,step[a],q16(t)});
        if(solid(cell))return true;
    }
    return false;
}

int main(){
    int failures=0;
    std::mt19937 rng(43);
    auto fx=[&](int range){return fromQ16(std::int64_t(rng()%unsigned(range*2*65536))-std::int64_t(range)*65536);};
    for(int trial=0;trial<20000;++trial){
        // Every fourth ray starts and moves on exact cell boundaries (tie cases).
        const bool lattice=trial%4==0;
        std::array<Real,3> start{},delta{};
        for(int a=0;a<3;++a){
            start[a]=lattice?Real::fromInt(int(rng()%20)-10):fx(10);
            delta[a]=lattice?Real::fromInt(int(rng()%13)-6):(rng()%5==0?Real{}:fx(30));
        }
        const unsigned salt=rng();
        auto solid=[salt](const std::array<std::int32_t,3>& c){
            const unsigned h=unsigned(c[0])*73856093u^unsigned(c[1])*19349663u^unsigned(c[2])*83492791u^salt;
            return h%11u==0;
        };
        const int maxSteps=trial%7==0?3:1024;
        std::vector<Step> legacy,now;
        const bool a=legacyWalk(start,delta,maxSteps,solid,legacy);
        const bool b=spatial::walkFixedGridRay<Real>(start,delta,maxSteps,
            [&](const std::array<std::int32_t,3>& cell,const std::array<std::int32_t,3>& before,int axis,int dir,Real t){
                now.push_back({cell,before,axis,dir,q16(t)});return solid(cell);
            });
        if(a!=b||legacy!=now){
            if(++failures<5)std::fprintf(stderr,"FAIL trial %d: stop %d/%d steps %zu/%zu\n",trial,int(a),int(b),legacy.size(),now.size());
        }
    }
    if(failures){std::fprintf(stderr,"spatium_migrations_voxel: %d failure(s)\n",failures);return 1;}
    std::puts("spatium_migrations_voxel: fixed-point grid walk bit-identical (20000 rays)");
    return 0;
}
