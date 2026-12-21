#pragma once
#include "polaris_gpu_fixture.h"
#include "engine/spatial/GpuQuery.h"
#include "spatium_gpu_grid_fixture.h"
#include "spatium_gpu_wide_fixture.h"
#include "spatium_gpu_morton_fixture.h"
#include "spatium_gpu_maintenance_fixture.h"
#include "spatium_gpu_temporal_fixture.h"
#include "spatium_gpu_neighbor_fixture.h"
#include "spatium_gpu_hzb_fixture.h"
#include "resonance_gpu_fixture.h"
#include "spatium_gpu_ray_fixture.h"
#include "spatium_gpu_lights_fixture.h"
#include "spatium_gpu_jfa_fixture.h"
#include "spatium_gpu_ploc_fixture.h"
#include "spatium_gpu_cwbvh_fixture.h"
#include "spatium_gpu45_fixture.h"
#include "spatium_gpu47_fixture.h"
#include "spatium_gpu48_fixture.h"
#include "spatium_gpu49_fixture.h"
#include "umbra_gpu_fixture.h"
#include <algorithm>
#include <cstdlib>
#include <array>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

namespace aiverse::spatial::test {
inline void require(bool ok,const char* why,const gfx::Device& d) {
    if(!ok)throw std::runtime_error(std::string(why)+": "+d.lastError());
}
inline int run(gfx::Device& d) {
    try {
        if (const char* only = std::getenv("AIVERSE_SPATIUM_GPU_ONLY"); !only || std::string(only) == "resonance") {
            lib::mechanics::resonance::test::run<Fixed>(d);
            lib::mechanics::resonance::test::run<FloatReal>(d);
            if (only) return 0;
        }
        // AIVERSE_SPATIUM_GPU_ONLY=45, 47, 48 or 49 runs only that stage's fixtures (local iteration).
        if(const char* only=std::getenv("AIVERSE_SPATIUM_GPU_ONLY");only&&std::string(only)=="45"){
            test45::runStage45(d);
            return 0;
        }
        if(const char* only=std::getenv("AIVERSE_SPATIUM_GPU_ONLY");only&&std::string(only)=="47"){
            test47::runStage47(d);
            return 0;
        }
        if (const char* only = std::getenv("AIVERSE_SPATIUM_GPU_ONLY"); !only || std::string(only) == "umbra") {
            lib::mechanics::umbra::test::run<Fixed>(d);
            lib::mechanics::umbra::test::run<FloatReal>(d);
            if (only) return 0;
        }
        if(const char* only=std::getenv("AIVERSE_SPATIUM_GPU_ONLY");only&&std::string(only)=="48"){
            test48::runStage48(d);
            return 0;
        }
        if(const char* only=std::getenv("AIVERSE_SPATIUM_GPU_ONLY");only&&std::string(only)=="49"){
            test49::runStage49(d);
            return 0;
        }
        if (const char* only = std::getenv("AIVERSE_SPATIUM_GPU_ONLY"); !only || std::string(only) == "polaris") {
            lib::mechanics::polaris::test::run<Fixed>(d);
            lib::mechanics::polaris::test::run<FloatReal>(d);
            if (only) return 0;
        }
        GpuFlatQuery query;
        require(query.initialize(d),"compile query kernels",d);
        std::array<GpuBounds,129> rows{};
        for(uint32_t i=0;i<rows.size();++i) {
            float x=float(int(i%17)-8);
            rows[i]={{x,-.5f,-.5f,0},{x+.5f,.5f,.5f,0}};
        }
        rows[0]={{2,0,0,0},{1,1,1,0}};
        rows[64].lo[0]=std::numeric_limits<float>::quiet_NaN();
        rows[128]={{1,0,0,0},{2,1,1,0}};
        d.beginFrame(8,8);
        auto allocate=[&](size_t size,const void* data=nullptr){
            gfx::BufferDesc bd{};
            bd.type=gfx::BufferType::Storage;bd.size=size;bd.data=data;
            auto h=d.createBuffer(bd);
            require(h.valid(),"allocate storage buffer",d);
            return h;
        };
        GpuQueryBuffers b{allocate(sizeof(rows),rows.data()),
                          allocate(rows.size()*sizeof(uint32_t)),
                          allocate(sizeof(GpuQueryCounters))};
        auto small=allocate(sizeof(uint32_t));
        GpuQueryParams p{};
        p.info[0]=uint32_t(rows.size());
        p.box={{-1,-1,-1,0},{1,1,1,0}};
        for(int pass=0;pass<4;++pass) {
            if(pass)d.beginFrame(8,8);
            if(pass==1) {
                p.info[1]=uint32_t(QueryMode::Frustum);p.info[2]=6;
                p.planes={{{1,0,0,1},{-1,0,0,1},{0,1,0,1},
                           {0,-1,0,1},{0,0,1,1},{0,0,-1,1}}};
            } else if(pass==2) {
                // All valid rows outside a distant inward plane.
                p.info[2]=1;p.planes[0]={1,0,0,-100};
            } else if(pass==3) {
                p.info[0]=0;
            }
            if(pass==0){
                require(!query.dispatch(d,{b.bounds,small,b.counters},p),
                    "undersized output rejected",d);
                require(!query.dispatch(d,{b.bounds,b.bounds,b.counters},p),
                    "alias rejected",d);
            }
            const auto used=pass==3?GpuQueryBuffers{{},{},b.counters}:b;
            require(query.dispatch(d,used,p),"encode query",d);
            d.endFrame();
            require(d.waitForSubmittedGpuWork()&&d.gpuHealthy(),"GPU completion",d);
            GpuQueryCounters counters{};
            require(d.readBuffer(b.counters,&counters,sizeof counters),"read diagnostic counters",d);
            std::vector<uint32_t> expected;
            uint32_t invalid=0;
            for(uint32_t i=0;i<p.info[0];++i) {
                if(!validGpuBounds(rows[i]))++invalid;
                if(gpuQueryVisible(rows[i],p))expected.push_back(i);
            }
            require(counters.produced==expected.size()&&counters.invalidBounds==invalid&&
                    counters.reserved0==0&&counters.reserved1==0,"counter parity/reset",d);
            std::vector<uint32_t> actual(rows.size());
            if(counters.produced) {
                require(d.readBuffer(b.indices,actual.data(),actual.size()*sizeof(uint32_t)),
                        "read diagnostic indices",d);
                actual.resize(counters.produced);
                std::sort(actual.begin(),actual.end());
                require(actual==expected,"unordered GPU compaction parity",d);
            }
        }
        query.shutdown(d);
        for(auto h:{b.bounds,b.indices,b.counters,small})d.destroyBuffer(h);
        std::cout<<"SPATIUM native GPU AABB/frustum parity PASS\n";
        runGrid(d);
        runWide(d);
        runMorton(d);
        runMaintenance(d);
        runTemporal(d);
        runNeighbor(d);
        runHzb(d);
        runRays(d);
        runClusteredLights(d);
        runJumpFlood(d);
        ploc(d);
        cwbvh(d);
        test45::runStage45(d);
        test47::runStage47(d);
        test48::runStage48(d);
        test49::runStage49(d);
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<"SPATIUM native GPU FAIL: "<<e.what()<<'\n';
        return 1;
    }
}
} // namespace aiverse::spatial::test
