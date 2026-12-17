// NAV: every header-only path search runs on nav::runBestFirstSearch (moved there in SPATIUM stage 45)
// (core graphs, graph A*/Dijkstra/flow/hierarchy/region cache, navigation mesh,
// sidewalk routes, tactics grids and levels, volume navigation). The golden hashes
// below were produced by this same file compiled against the pre-migration headers
// (main b8a7edbe); the migrated headers must reproduce them bit for bit.
// Run with --print to show the hashes.
#include "engine/core/Graphs.h"
#include "engine/mechanics/Traffic.h"
#include "engine/nav/GraphHierarchy.h"
#include "engine/nav/GraphRegionCache.h"
#include "engine/nav/GraphSearch.h"
#include "engine/nav/NavMesh.h"
#include "libraries/include/aiverselib/bots/VolumeNav.h"
#include "libraries/include/aiverselib/mechanics/TacticsLevels.h"
#include <cstdio>
#include <cstring>
#include <map>
#include <vector>

using namespace aiverse;
namespace mech=aiverse::lib::mechanics;

namespace {
struct H {
    uint64_t h=1469598103934665603ull;
    void add(uint64_t v){for(int i=0;i<8;++i){h^=(v>>(8*i))&0xff;h*=1099511628211ull;}}
    void addi(int64_t v){add(uint64_t(v));}
};
struct Rng {
    uint64_t s;explicit Rng(uint64_t seed):s(seed*0x9e3779b97f4a7c15ull+1){}
    uint32_t next(){s^=s<<13;s^=s>>7;s^=s<<17;return uint32_t(s>>11);}
    uint32_t below(uint32_t n){return next()%n;}
};
// Grid graph with random costs and walls (4/8 neighbours), for the graph searches.
struct GridGraph {
    uint32_t w=0,h=0;std::vector<uint8_t> cost;bool diag=false;
    size_t size()const{return cost.size();}
    bool passable(uint32_t n)const{return n<cost.size()&&cost[n]!=0;}
    void neighbors(uint32_t n,std::vector<nav::GraphEdge>& out)const{
        out.clear();
        const int x=int(n%w),y=int(n/w);
        static const int dx[8]={1,-1,0,0,1,1,-1,-1},dy[8]={0,0,1,-1,1,-1,1,-1};
        for(int k=0;k<(diag?8:4);++k){
            const int nx=x+dx[k],ny=y+dy[k];
            if(nx<0||ny<0||nx>=int(w)||ny>=int(h))continue;
            const uint32_t m=uint32_t(ny)*w+uint32_t(nx);
            if(cost[m])out.push_back({m,uint32_t(cost[m])*(k>=4?14u:10u)});
        }
    }
};
GridGraph randomGrid(uint32_t w,uint32_t h,uint64_t seed,bool diag){
    GridGraph g;g.w=w;g.h=h;g.diag=diag;Rng r(seed);g.cost.resize(size_t(w)*h);
    for(auto& c:g.cost)c=r.below(5)==0?0:uint8_t(1+r.below(seed%2?1:4));
    return g;
}
uint64_t graphs(){
    H hh;
    for(uint64_t seed=1;seed<=6;++seed){
        const auto g=randomGrid(40+uint32_t(seed)*7,30,seed,seed%2==0);
        Rng r(seed+100);
        for(int q=0;q<60;++q){
            const uint32_t a=r.below(uint32_t(g.size())),b=r.below(uint32_t(g.size()));
            const auto d=nav::findGraphDijkstra(g,a,b,q%5?100000:200);
            hh.add(d.reached);hh.add(d.cost);for(auto n:d.nodes)hh.add(n);
            const uint32_t w=g.w;
            const auto s=nav::findGraphAStar(g,a,b,q%7?100000:150,[w](uint32_t u,uint32_t v){
                const uint32_t dx=uint32_t(std::abs(int(u%w)-int(v%w))),dy=uint32_t(std::abs(int(u/w)-int(v/w)));return 10*(dx+dy);});
            hh.add(s.reached);hh.add(s.cost);for(auto n:s.nodes)hh.add(n);
            nav::GraphHierarchyStats st;
            const auto hr=nav::findGraphHierarchical(g,a,b,100000,[w](uint32_t n){return uint64_t((n%w)/8)*1000+(n/w)/8;},&st);
            hh.add(hr.reached);hh.add(hr.cost);for(auto n:hr.nodes)hh.add(n);hh.add(st.usedHierarchy);hh.add(st.fallback);
        }
        std::vector<uint32_t> goals{r.below(uint32_t(g.size())),r.below(uint32_t(g.size()))};
        const auto f=nav::buildGraphFlow(g,goals,seed%3?65536:500);
        for(size_t i=0;i<f.values.size();++i){hh.add(f.values[i]);hh.add(f.next[i]);}
        nav::GraphRegionCache cache(65536,4);
        cache.build(g,[w=g.w](uint32_t n){return uint64_t((n%w)/6)*1000+(n/w)/6;});
        for(int q=0;q<30;++q){
            const uint32_t a=r.below(uint32_t(g.size())),b=r.below(uint32_t(g.size()));
            for(const auto& route:{cache.astar(a,b,100000),cache.hpa(a,b,100000),cache.flow(a,b,100000)}){
                hh.add(route.reached);hh.add(route.cost);for(auto n:route.nodes)hh.add(n);
            }
        }
        // core graphs
        lib::WeightedGraph wg(g.size());
        std::vector<nav::GraphEdge> e;
        for(uint32_t n=0;n<g.size();++n){if(!g.passable(n))continue;g.neighbors(n,e);for(auto x:e)wg[n].push_back({x.to,uint64_t(x.cost)});}
        const auto dj=lib::dijkstra(wg,r.below(uint32_t(g.size())));
        for(size_t i=0;dj&&i<dj->distance.size();++i){hh.add(dj->distance[i]);hh.add(dj->parent[i]);}
        std::vector<lib::WeightedSeed> seeds;
        for(int k=0;k<4;++k)seeds.push_back({r.below(uint32_t(g.size())),uint64_t(r.below(30)),uint64_t(k%2?7-k:k)});
        const auto ms=lib::multiSourceDijkstra(wg,seeds,seed%2?lib::kInfiniteCost-1:400);
        for(size_t i=0;ms&&i<ms->distance.size();++i){hh.add(ms->distance[i]);hh.add(ms->sourceId[i]);}
    }
    return hh.h;
}
// Two-storey walkable raster with walls, a ramp and slow areas, for the navigation mesh.
struct Board {
    int32_t w=0,d=0;std::vector<uint8_t> floor0,floor1,area;
    void spans(int32_t x,int32_t z,std::vector<nav::Span>& out)const{
        const size_t i=size_t(z)*size_t(w)+size_t(x);
        if(floor0[i])out.push_back({Real{},uint16_t(area[i])});
        if(floor1[i])out.push_back({Real::fromInt(4),0});
    }
    bool link(int32_t x0,int32_t z0,uint32_t i,int32_t x1,int32_t z1,uint32_t j)const{
        std::vector<nav::Span> a,b;spans(x0,z0,a);spans(x1,z1,b);
        return i<a.size()&&j<b.size()&&a[i].y==b[j].y;
    }
};
uint64_t navmesh(){
    H hh;
    for(uint64_t seed=1;seed<=3;++seed){
        Board b;b.w=70;b.d=50;Rng r(seed*31);
        b.floor0.assign(size_t(b.w)*b.d,1);b.floor1.assign(b.floor0.size(),0);b.area.assign(b.floor0.size(),0);
        for(int k=0;k<70;++k){const int x=int(r.below(uint32_t(b.w))),z=int(r.below(uint32_t(b.d))),len=3+int(r.below(12));
            for(int t=0;t<len;++t){const int xx=k%2?x+t:x,zz=k%2?z:z+t;if(xx<b.w&&zz<b.d)b.floor0[size_t(zz)*size_t(b.w)+size_t(xx)]=0;}}
        for(int z=10;z<20;++z)for(int x=20;x<45;++x){b.floor1[size_t(z)*size_t(b.w)+size_t(x)]=1;}
        for(int z=30;z<45;++z)for(int x=5;x<25;++x)b.area[size_t(z)*size_t(b.w)+size_t(x)]=1;
        nav::Config cfg;cfg.width=b.w;cfg.depth=b.d;cfg.tile=16;
        nav::Mesh mesh;std::string err;if(!mesh.build(b,cfg,&err)){std::printf("navmesh build failed\n");return 0;}
        hh.add(mesh.digest());
        std::vector<Real> areaCost{Real::fromInt(1),Real::fromInt(3)};
        for(int q=0;q<120;++q){
            nav::Query qq;qq.bestCorridor=q%2;qq.maxVisits=q%9?8192:12;qq.areaCost=q%3?&areaCost:nullptr;
            const Vec3 a{Real::fromRatio(int64_t(r.below(uint32_t(b.w*4))),4),Real{},Real::fromRatio(int64_t(r.below(uint32_t(b.d*4))),4)};
            const Vec3 c{Real::fromRatio(int64_t(r.below(uint32_t(b.w*4))),4),Real{},Real::fromRatio(int64_t(r.below(uint32_t(b.d*4))),4)};
            std::vector<Vec3> out;std::vector<uint32_t> corridor;
            hh.add(mesh.findPath(a,c,qq,out,&corridor));hh.add(mesh.lastVisits());
            for(auto& p:out){hh.addi(q16(p.x));hh.addi(q16(p.y));hh.addi(q16(p.z));}
            for(auto id:corridor)hh.add(id);
        }
    }
    return hh.h;
}
uint64_t traffic(){
    H hh;mech::TrafficWalkSearch s;
    for(uint64_t seed=1;seed<=4;++seed){
        const int w=60,h=45;Rng r(seed*7);std::vector<uint8_t> walk(size_t(w)*h);
        for(auto& c:walk)c=r.below(4)!=0;
        for(int q=0;q<80;++q){
            std::vector<int32_t> out;
            // Draw the goal before the start: the hashes were recorded with GCC, which
            // evaluated these call arguments right to left (the order is unspecified).
            const int goal=int(r.below(uint32_t(w*h))),start=int(r.below(uint32_t(w*h)));
            const bool ok=mech::trafficWalkRoute(w,h,walk,start,goal,s,out,q%6?200000:40);
            hh.add(ok);for(auto c:out)hh.addi(c);
        }
    }
    return hh.h;
}
uint64_t tactics(){
    H hh;
    for(uint64_t seed=1;seed<=4;++seed){
        Rng r(seed*13);
        mech::TacticsGrid g;g.shape=seed%2?mech::TacticsShape::Square:mech::TacticsShape::Hex;g.width=24;g.height=20;g.cells.resize(size_t(24*20));
        for(auto& c:g.cells)c.cost=r.below(6)==0?0:uint8_t(1+r.below(3));
        std::vector<uint8_t> occ(g.cells.size());for(auto& o:occ)o=uint8_t(r.below(10)==0?2:r.below(10)==0?1:0);
        for(int q=0;q<20;++q){
            const int32_t s=int32_t(r.below(uint32_t(g.cells.size())));
            const auto reach=mech::tacticsReachable(g,s,int32_t(10+r.below(40)),occ);
            if(!reach){hh.add(99);continue;}
            for(size_t i=0;i<reach->cost.size();++i){hh.addi(reach->cost[i]);hh.addi(reach->parent[i]);}
        }
        mech::LevelBoard b;
        for(int l=0;l<3;++l){
            mech::TacticsGrid lg;lg.width=16;lg.height=12;lg.cells.resize(size_t(16*12));
            for(auto& c:lg.cells)c.cost=r.below(5)==0?0:1;
            b.levels.push_back(lg);b.floor.push_back(std::vector<uint8_t>(lg.cells.size(),uint8_t(l>0)));
        }
        for(int k=0;k<6;++k)b.connectors.push_back({{int32_t(k%2),int32_t(r.below(192))},{int32_t(k%2+1),int32_t(r.below(192))},int32_t(2+r.below(6)),k%3!=0});
        for(int q=0;q<10;++q){
            const mech::LevelCoord s{int32_t(r.below(3)),int32_t(r.below(192))};
            const auto reach=mech::levelReachable(b,s,int32_t(20+r.below(40)),[&](int32_t l,int32_t i){return (l*7+i)%17==3;});
            if(!reach){hh.add(98);continue;}
            for(const auto& [c,v]:reach->cost){hh.addi(c.level);hh.addi(c.index);hh.addi(v);}
            for(const auto& [c,p]:reach->parent){hh.addi(c.level);hh.addi(c.index);hh.addi(p.level);hh.addi(p.index);}
        }
    }
    return hh.h;
}
uint64_t volume(){
    H hh;
    for(uint64_t seed=1;seed<=3;++seed){
        Rng r(seed*17);
        lib::bots::VolumeGrid g;g.nx=20;g.ny=12;g.nz=18;g.cell=Real::fromInt(2);g.blocked.resize(size_t(20*12*18));
        for(auto& c:g.blocked)c=r.below(5)==0;
        for(int q=0;q<40;++q){
            auto pick=[&]{return Vec3{Real::fromRatio(int64_t(r.below(80)),2),Real::fromRatio(int64_t(r.below(48)),2),Real::fromRatio(int64_t(r.below(72)),2)};};
            const Vec3 to=pick(),from=pick();   // goal first, as recorded (see traffic)
            const auto p=lib::bots::findVolumePath(g,from,to,q%5?200000:60,q%2);
            if(!p){hh.add(97);continue;}
            hh.add(p->expanded);hh.add(p->partial);for(auto& v:p->points){hh.addi(q16(v.x));hh.addi(q16(v.y));hh.addi(q16(v.z));}
        }
    }
    return hh.h;
}
} // namespace

int main(int argc,char** argv){
    const bool print=argc>1&&std::strcmp(argv[1],"--print")==0;
    const uint64_t got[5]={graphs(),navmesh(),traffic(),tactics(),volume()};
    const char* names[5]={"graphs","navmesh","traffic","tactics","volume"};
    const uint64_t gold[5]={0x04371951564ce801ull,0xf706b12b4668a14bull,0xdb1de893140b3206ull,0x838f0fe4c65a2b73ull,0xcc85157ff753db2eull};
    int fails=0;
    for(int i=0;i<5;++i){
        if(print)std::printf("%s 0x%016llxull\n",names[i],(unsigned long long)got[i]);
        if(aiverse::kDeterministicSimulation&&got[i]!=gold[i]){++fails;std::fprintf(stderr,"FAIL %s: 0x%016llx != pre-migration 0x%016llx\n",names[i],(unsigned long long)got[i],(unsigned long long)gold[i]);}
    }
    if(fails){std::printf("nav_path_migration: %d FAILURES\n",fails);return 1;}
    std::printf(aiverse::kDeterministicSimulation?"nav_path_migration: all path searches equal the pre-migration code\n":"nav_path_migration: float build ran every search (goldens are deterministic-only)\n");
    return 0;
}
