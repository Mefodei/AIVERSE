// NAV stage 2: off-mesh links in every search. Grid A* (whole and sliced),
// flow fields, HPA*, Theta*, JPS, bidirectional A*, LPA* / D* Lite and graph
// searches with GridLinks are checked against a brute-force Dijkstra over
// cells + link edges; the navigation-mesh route with MeshLinks against its
// geometry; the off-mesh planner moved from nav-links against a verbatim copy
// of the old code. Without links every search must keep its old results
// (nav_search / nav_path_migration cover those). Standalone (headers + Fixed.cpp).
#include "engine/nav/BidirectionalSearch.h"
#include "engine/nav/GraphSearch.h"
#include "engine/nav/GridAnyAngle.h"
#include "engine/nav/GridJumpPoint.h"
#include "engine/nav/IncrementalPath.h"
#include "engine/nav/NavMesh.h"
#include "engine/nav/OffMeshLinks.h"
#include "tests/libraries/nav_links_legacy.h"
#include <cstdio>
#include <cstdlib>
#include <queue>
#include <vector>

using namespace aiverse;
using namespace aiverse::nav;

static int failures=0;
#define CHECK(cond) do{if(!(cond)){++failures;std::fprintf(stderr,"FAIL %s:%d %s\n",__FILE__,__LINE__,#cond);if(failures>30)std::exit(1);}}while(0)

namespace {
struct Rng {
    uint64_t s;explicit Rng(uint64_t seed):s(seed*0x9e3779b97f4a7c15ull+7){}
    uint32_t next(){s^=s<<13;s^=s>>7;s^=s<<17;return uint32_t(s>>11);}
    uint32_t below(uint32_t n){return next()%n;}
};
NavGrid randomGrid(Rng& r,uint32_t w,uint32_t h,uint32_t wallPct,bool weighted){
    NavGrid g(w,h,1);
    for(auto& c:g.cost){const uint32_t roll=r.below(100);c=roll<wallPct?0:uint8_t(weighted?1+r.below(4):1);}
    // walls splitting the map so links matter
    for(uint32_t x=w/3;x<w;x+=w/3)for(uint32_t y=0;y<h;++y)if(r.below(10))g.cost[size_t(y)*w+x]=0;
    return g;
}
uint32_t openCell(Rng& r,const NavGrid& g){for(;;){const uint32_t c=r.below(g.cells());if(g.cost[c])return c;}}
GridLinks randomLinks(Rng& r,const NavGrid& g,uint32_t count){
    std::vector<GridLink> links;
    for(uint32_t i=0;i<count;++i){
        GridLink l;l.from=openCell(r,g);
        do l.to=openCell(r,g);while(l.to==l.from);
        l.cost=5+r.below(60);
        l.bidirectional=r.below(2)==0;
        l.enabled=r.below(6)!=0;
        l.ticks=1+r.below(3);
        links.push_back(l);
    }
    return GridLinks(g.cells(),links);
}
// Ground truth: Dijkstra from `start` over steps + enabled links between open cells.
std::vector<uint32_t> bruteFrom(const NavGrid& g,const GridLinks& L,uint32_t start){
    std::vector<uint32_t> d(g.cells(),kGridInfinity);
    if(!g.cost[start])return d;
    using E=std::pair<uint32_t,uint32_t>;
    std::priority_queue<E,std::vector<E>,std::greater<E>> q;
    d[start]=0;q.push({0,start});
    while(!q.empty()){
        auto [du,u]=q.top();q.pop();
        if(du!=d[u])continue;
        for(int k=0;k<8;++k){uint32_t c=0;const int32_t v=g.step(u,k,c);if(v>=0&&du+c<d[size_t(v)]){d[size_t(v)]=du+c;q.push({du+c,uint32_t(v)});}}
        L.forOut(u,[&](uint32_t e){const auto& l=L.edge(e);if(L.enabled(e)&&g.cost[l.to]&&du+l.cost<d[l.to]){d[l.to]=du+l.cost;q.push({du+l.cost,l.to});}});
    }
    return d;
}
// Every step of the path is a legal grid step or the link it names; returns the cost.
uint32_t legalCost(const NavGrid& g,const GridLinks& L,const std::vector<uint32_t>& cells,const std::vector<uint32_t>& via){
    return gridPathCostLinked(g,cells,via,L);
}
struct GridGraph {
    const NavGrid& g;
    size_t size()const{return g.cells();}
    bool passable(uint32_t n)const{return g.cost[n]!=0;}
    void neighbors(uint32_t u,std::vector<GraphEdge>& out)const{
        out.clear();
        for(int k=0;k<8;++k){uint32_t c=0;const int32_t v=g.step(u,k,c);if(v>=0)out.push_back({uint32_t(v),c});}
    }
};
} // namespace

static void gridSearches(){
    size_t queries=0,viaLinks=0;
    for(int sc=0;sc<24;++sc){
        Rng r(100+sc);
        const bool uniform=sc%3==0;
        const uint32_t W=12+r.below(40),H=10+r.below(30);
        NavGrid g=randomGrid(r,W,H,18,!uniform);
        const GridLinks L=randomLinks(r,g,1+r.below(12));
        for(int qi=0;qi<12;++qi){
            const uint32_t s=openCell(r,g),t=openCell(r,g);
            const auto truth=bruteFrom(g,L,s);
            const uint32_t want=truth[t];
            ++queries;
            // A* (whole and sliced)
            const GridPath a=gridAStar(g,s,t,{},&L);
            CHECK(a.cost==want);
            if(a.found()){CHECK(legalCost(g,L,a.cells,a.viaLink)==want);for(uint32_t v:a.viaLink)viaLinks+=v!=0;}
            GridAStarQuery sq;sq.begin(g,s,t,&L);
            while(!sq.done()){uint32_t b=1+r.below(7);sq.step(b);}
            CHECK(sq.result().cells==a.cells&&sq.result().viaLink==a.viaLink&&sq.result().cost==a.cost);
            // no links: the query equals the original gridAStar exactly
            GridAStarQuery plain;plain.begin(g,s,t);uint32_t big=~0u;plain.step(big);
            const GridPath ref=gridAStar(g,s,t);
            CHECK(plain.result().cells==ref.cells&&plain.result().cost==ref.cost&&plain.result().viaLink.empty());
            // bidirectional
            const auto b=gridBidirectionalAStar(g,s,t,0,&L);
            CHECK(b.cost==want);
            if(b.found())CHECK(legalCost(g,L,b.nodes,b.viaLink)==want);
            // JPS on uniform grids: same cost
            if(uniform){
                const auto j=gridJumpPointSearch(g,s,t,0,&L);
                CHECK(j.uniform&&j.cost==want);
                if(j.found())CHECK(legalCost(g,L,j.cells,j.viaLink)==want);
            }
            // Theta*: found exactly when reachable; segments in line of sight or links
            const auto th=gridThetaStar(g,s,t,0,&L);
            CHECK(th.found()==(want!=kGridInfinity));
            if(th.found()){
                uint64_t len=0;
                for(size_t i=1;i<th.vertices.size();++i){
                    if(th.viaLink[i]){
                        const auto& l=L.link(th.viaLink[i]-1);
                        CHECK(l.enabled&&((l.from==th.vertices[i-1]&&l.to==th.vertices[i])||(l.bidirectional&&l.to==th.vertices[i-1]&&l.from==th.vertices[i])));
                        len+=l.cost;
                    }else{CHECK(gridLineOfSight(g,th.vertices[i-1],th.vertices[i]));len+=gridEuclid(g,th.vertices[i-1],th.vertices[i]);}
                }
                CHECK(len==th.cost);
            }
            // graph search over the grid + links (GraphWithLinks)
            const GridGraph gg{g};
            const auto gr=findGraphDijkstra(withLinks(gg,L),s,t,1u<<30);
            CHECK(gr.reached==(want!=kGridInfinity));
            if(gr.reached)CHECK(gr.cost==want);
        }
        // flow field to one goal: values = brute force reverse distances; following the directions costs exactly the value
        const uint32_t goal=openCell(r,g);
        const auto field=gridIntegrationField(g,{goal},&L);
        const auto dirs=gridFlowDirectionsLinked(g,field,L);
        for(uint32_t x=0;x<g.cells();++x){
            if(!g.cost[x])continue;
            CHECK(field[x]==bruteFrom(g,L,x)[goal]);
            if(field[x]==kGridInfinity||field[x]==0)continue;
            uint32_t at=x;uint64_t sum=0;size_t steps=0;
            while(at!=goal&&steps<=g.cells()){
                const uint32_t d=dirs[at];
                if(d==kGridFlowNone){CHECK(false);break;}
                if(d>=kGridFlowLink){const auto& l=L.edge(d-kGridFlowLink);CHECK(l.from==at&&L.enabled(d-kGridFlowLink));sum+=l.cost;at=l.to;}
                else{uint32_t c=0;const int32_t n=g.step(at,int(d),c);CHECK(n>=0);if(n<0)break;sum+=c;at=uint32_t(n);}
                ++steps;
            }
            CHECK(sum==field[x]);
        }
        // HPA*: found exactly when reachable, legal path
        GridHpa hpa;hpa.build(g,8,true,&L);
        for(int qi=0;qi<6;++qi){
            const uint32_t s=openCell(r,g),t=openCell(r,g);
            const uint32_t want=bruteFrom(g,L,s)[t];
            const auto p=hpa.find(s,t);
            CHECK(p.found()==(want!=kGridInfinity));
            if(p.found()){CHECK(p.cost>=want);CHECK(legalCost(g,L,p.cells,p.viaLink)==p.cost);}
        }
    }
    std::printf("NAV links: %zu grid queries (A*, sliced A*, bidirectional, JPS, Theta*, graph, HPA*, flow) match the brute force; %zu link steps\n",queries,viaLinks);
}

static void incremental(){
    size_t checks=0;
    for(int sc=0;sc<12;++sc){
        Rng r(700+sc);
        const uint32_t W=10+r.below(20),H=8+r.below(16);
        NavGrid g=randomGrid(r,W,H,15,sc%2==0);
        GridLinks L=randomLinks(r,g,1+r.below(8));
        const uint32_t s=openCell(r,g),t=openCell(r,g);
        NavGrid gl=g,gd=g;GridLinks LL=L;
        GridLpaStar lpa;lpa.reset(gl,s,t,&L);
        GridDStarLite dl;dl.reset(gd,s,t,&L);
        uint32_t robot=s;
        for(int step=0;step<10;++step){
            const uint32_t c1=lpa.compute(),c2=dl.compute();
            const uint32_t want=bruteFrom(gl,LL,s)[t],want2=bruteFrom(gd,LL,robot)[t];
            CHECK(c1==want);CHECK(c2==want2);++checks;
            if(c1!=kGridInfinity){const auto p=lpa.path();CHECK(legalCost(gl,LL,p,lpa.pathViaLink())==c1);}
            if(c2!=kGridInfinity){
                const auto p=dl.path();CHECK(legalCost(gd,LL,p,dl.pathViaLink())==c2);
                if(p.size()>1&&r.below(2)){robot=p[1];dl.moveStart(robot);}
            }
            // change a few cells (never the endpoints) and toggle a link
            for(int k=0;k<3;++k){
                const uint32_t c=r.below(g.cells());
                if(c==s||c==t||c==robot)continue;
                const uint8_t v=gl.cost[c]?0:uint8_t(1+r.below(3));
                lpa.setCell(c,v);dl.setCell(c,v);
            }
            const uint32_t li=r.below(uint32_t(LL.linkCount()));const bool on=!LL.link(li).enabled;
            LL.setEnabled(li,on);lpa.setLinkEnabled(li,on);dl.setLinkEnabled(li,on);
        }
    }
    std::printf("NAV links: LPA* / D* Lite repairs with cell changes and link toggles equal fresh Dijkstra (%zu checks)\n",checks);
}

static void meshRoutes(){
    // two platforms (x 0..7 and 12..19) at different heights, a gap between them; links bridge the gap
    struct Two {
        void spans(int32_t x,int32_t z,std::vector<Span>& out)const{
            if(x<8)out.push_back({Real{},uint16_t(z>=6&&z<8&&x<5?1:0)});
            else if(x>=12)out.push_back({Real::fromInt(3),0});
        }
        bool link(int32_t x0,int32_t,uint32_t,int32_t x1,int32_t,uint32_t)const{return (x0<8)==(x1<8)&&(x0>=12)==(x1>=12);}
    } src;
    Config cfg;cfg.width=20;cfg.depth=14;cfg.tile=8;
    Mesh m;std::string err;CHECK(m.build(src,cfg,&err));
    Query q;q.margin=Real::fromRatio(1,4);q.yTolerance=Real::fromInt(1);
    const Vec3 a{Real::fromInt(2),Real{},Real::fromInt(2)},b{Real::fromInt(17),Real::fromInt(3),Real::fromInt(11)};
    Route r;
    CHECK(!m.findRoute(a,b,q,r));   // no link: unreachable
    MeshLink jump;jump.from={Real::fromInt(7)+Real::fromRatio(1,2),Real{},Real::fromInt(10)};jump.to={Real::fromInt(12)+Real::fromRatio(1,2),Real::fromInt(3),Real::fromInt(10)};jump.bidirectional=true;
    MeshLink tele;tele.from={Real::fromInt(1),Real{},Real::fromInt(1)};tele.to={Real::fromInt(18),Real::fromInt(3),Real::fromInt(1)};tele.cost=Real::fromInt(40);
    m.setLinks({jump,tele});
    CHECK(m.findRoute(a,b,q,r));
    CHECK(r.legs.size()==3&&r.legs[1].isLink()&&r.legs[1].link==0&&!r.legs[1].reverse);
    if(r.legs.size()==3){
        CHECK(r.legs[0].points.front()==a&&r.legs[0].points.back()==jump.from);
        CHECK(r.legs[2].points.front()==jump.to&&r.legs[2].points.back()==b);
    }
    Route back;CHECK(m.findRoute(b,a,q,back));
    CHECK(back.legs.size()==3&&back.legs[1].link==0&&back.legs[1].reverse);   // only the two-way jump leads back
    // cheap teleport wins once it is cheaper than walking to the jump
    m.setLinks({jump,[&]{auto t=tele;t.cost=Real::fromInt(1);return t;}()});
    Route t;CHECK(m.findRoute(a,b,q,t));CHECK(t.legs.size()==3&&t.legs[1].link==1);
    m.setLinkEnabled(1,false);CHECK(m.findRoute(a,b,q,t)&&t.legs[1].link==0);
    m.setLinkEnabled(0,false);CHECK(!m.findRoute(a,b,q,t));
    // area filter: area 1 strip (z 6..7 on the left platform) closed for this agent; the walk detours or fails
    m.setLinkEnabled(0,true);
    Query q2=q;q2.areaMask=~0ull^2ull;
    Route f;CHECK(m.findRoute(a,b,q2,f));
    for(uint32_t id:f.corridor)CHECK(m.rect(id).area!=1);
    Route open;CHECK(m.findRoute(a,b,q,open));
    bool crossesStrip=false;for(uint32_t id:open.corridor)crossesStrip|=m.rect(id).area==1;CHECK(crossesStrip);   // without the filter the straight way crosses it
    std::printf("NAV links: navigation-mesh routes over jump / teleport links (one-way, two-way, toggles, area filter)\n");
}

static void movedPlanner(){
    // planWithLinks / stepLinkTraversal moved from nav-links: identical outputs on random inputs
    size_t compared=0;
    for(int sc=0;sc<200;++sc){
        Rng r(5000+sc);
        NavLinkSet now;legacy_nav_links::NavLinkSet old;
        const int n=1+int(r.below(8));
        for(int i=1;i<=n;++i){
            NavLink l;l.id=i;l.from={Real::fromInt(int(r.below(40))),Real{},Real::fromInt(int(r.below(40)))};
            l.to={Real::fromInt(int(r.below(40))),Real::fromInt(int(r.below(4))),Real::fromInt(int(r.below(40)))};
            if(l.from==l.to)l.to.x+=Real::fromInt(1);
            l.kind=LinkKind(r.below(6));l.cost=Real::fromInt(int(r.below(3)));l.bidirectional=r.below(2);l.enabled=r.below(5)!=0;
            l.traverseTicks=1+r.below(40);l.arcHeight=Real::fromInt(int(r.below(3)));
            now[i]=l;
            legacy_nav_links::NavLink o;o.id=l.id;o.from=l.from;o.to=l.to;o.kind=legacy_nav_links::LinkKind(uint8_t(l.kind));o.cost=l.cost;
            o.bidirectional=l.bidirectional;o.enabled=l.enabled;o.traverseTicks=l.traverseTicks;o.arcHeight=l.arcHeight;
            old[i]=o;
        }
        const Real reach=Real::fromInt(int(5+r.below(30)));
        auto mesh=[&](Vec3 p,Vec3 q)->std::optional<Real>{const Real d=(q-p).length();if(d>reach)return std::nullopt;return d;};
        const Vec3 s{Real::fromInt(int(r.below(40))),Real{},Real::fromInt(int(r.below(40)))},t{Real::fromInt(int(r.below(40))),Real{},Real::fromInt(int(r.below(40)))};
        const auto a=planWithLinks(now,s,t,mesh);const auto b=legacy_nav_links::planWithLinks(old,s,t,mesh);
        CHECK(bool(a)==bool(b));
        if(a&&b){
            CHECK(q16(a->cost)==q16(b->cost)&&a->legs.size()==b->legs.size());
            for(size_t i=0;i<a->legs.size()&&i<b->legs.size();++i)
                CHECK(uint8_t(a->legs[i].kind)==uint8_t(b->legs[i].kind)&&a->legs[i].target==b->legs[i].target&&a->legs[i].link==b->legs[i].link&&a->legs[i].reverse==b->legs[i].reverse);
        }
        const int64_t id=1+int64_t(r.below(uint32_t(n)));const bool rev=r.below(2);
        LinkTraversal ta;legacy_nav_links::LinkTraversal tb;
        const bool sa=beginLink(ta,now,id,rev,10),sb=legacy_nav_links::beginLink(tb,old,id,rev,10);
        CHECK(sa==sb);
        for(uint32_t tick=11;sa&&tick<60;++tick){
            const bool door=r.below(3)!=0;
            const auto x=stepLinkTraversal(now,ta,tick,door);const auto y=legacy_nav_links::stepLinkTraversal(old,tb,tick,door);
            CHECK(bool(x)==bool(y));
            if(x&&y)CHECK(x->position==y->position&&x->finished==y->finished&&x->waiting==y->waiting);
            if(!x||x->finished)break;
        }
        ++compared;
    }
    std::printf("NAV links: moved off-mesh planner and traversal equal the legacy nav-links code (%zu cases)\n",compared);
}

int main(){
    gridSearches();
    incremental();
    meshRoutes();
    movedPlanner();
    if(failures){std::fprintf(stderr,"%d failure(s)\n",failures);return 1;}
    std::printf("NAV links PASS\n");
    return 0;
}
