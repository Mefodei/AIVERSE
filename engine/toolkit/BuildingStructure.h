#pragma once
// Structures: a whole building as one armoured hull (unit bases, outposts, depots, landing platforms) rather
// than floors with windows. The style file's `structures` block describes kinds (size, hull height and taper,
// side modules, a superstructure tower, gates, landing legs, thrusters, roof props); `structure` names the
// materials (hull, plates, team-coloured plates, dark parts, pad, glow, beacons, exhaust, slit windows).
// dressStructure() builds the mesh and simple collision boxes for one structure.
//
// Presentation (float), deterministic per kind + style + seed. Front (gates) = -Z; origin = the footprint's
// minimum corner on the ground; quarter-turn yaw as building-gen.
#include "BuildingStyle.h"
namespace aiverse::lib::systems {
// All zero preserves legacy style dimensions. Explicit dimensions are the final envelope,
// including projecting components, props, foundations and gates in the mesh.
struct StructureSize{float width=0,height=0,depth=0;};
struct StyledBuildingLight {std::string id;std::array<float,3> position,color;float intensity=1,range=0;};
struct StyledBuildingLod {uint32_t detailLevel=0;float maxPixels=0;StyledMesh mesh;};
struct BuildingRoomVisualRange {std::string roomId;uint32_t firstVertex=0,vertexCount=0;};
struct StyledStructure{StyledMesh mesh;std::vector<BuildingBox> boxes;std::vector<Vec3> gates;
    StructureSize constructionSize{}; // actual authored body dimensions, before any rigid translation
    StructureSize fitResidual{}; // signed unsatisfied W/H/D after last attempt
    std::string fitError; // empty when successful; intended for Studio diagnostics
    uint32_t fitIterations=0;
    std::vector<StyledBuildingLight> lights;
    std::vector<BuildingRoomVisualRange> roomVisualRanges;
    std::vector<StyledBuildingLod> visualLods; // no collision or gameplay data
};   // gates: ground points in front of each gate
namespace buildingStyleDetail {
using P3=std::array<float,3>;
// Rectangle with cut corners (8 points; 4 when the cut is 0) at height y, counter-clockwise from -Z.
inline std::vector<P3> cutRect(float x0,float z0,float x1,float z1,float c,float y){
    c=std::clamp(c,0.f,std::min(x1-x0,z1-z0)*0.45f);
    if(c<=1e-4f)return {{x0,y,z0},{x1,y,z0},{x1,y,z1},{x0,y,z1}};
    return {{x0+c,y,z0},{x1-c,y,z0},{x1,y,z0+c},{x1,y,z1-c},{x1-c,y,z1},{x0+c,y,z1},{x0,y,z1-c},{x0,y,z0+c}};
}

// Architectural curves: bounded tessellation counts, true 3D shells rather
// than merely adding more rectangular decorations. Coordinates in metres.
// Actual triangle contact, not conservative collision boxes. A tapered
// hull's AABB includes empty space; using it as a bearing surface leaves
// visible gaps. Capture index counts before adding the supported piece.
inline std::vector<size_t> bearingSnapshot(const Mesher& mesh){
    std::vector<size_t> counts;counts.reserve(mesh.perMaterial.size());
    for(const auto& part:mesh.perMaterial)counts.push_back(part.size());
    return counts;
}
inline float bearingSurface(const Mesher& mesh,const std::vector<size_t>& counts,
                            float x,float z,float ceiling){
    float highest=0.f;
    for(size_t p=0;p<counts.size();++p){
        const auto& indices=mesh.perMaterial[p];
        for(size_t i=0;i+2<counts[p];i+=3){
            const auto& a=mesh.v[indices[i]],&b=mesh.v[indices[i+1]],&c=mesh.v[indices[i+2]];
            if(a.nrm[1]<=0.02f&&b.nrm[1]<=0.02f&&c.nrm[1]<=0.02f)continue;
            const float ax=a.pos[0],az=a.pos[2],bx=b.pos[0],bz=b.pos[2],cx=c.pos[0],cz=c.pos[2];
            const float det=(bz-cz)*(ax-cx)+(cx-bx)*(az-cz);
            if(std::abs(det)<1e-7f)continue;
            const float u=((bz-cz)*(x-cx)+(cx-bx)*(z-cz))/det;
            const float v=((cz-az)*(x-cx)+(ax-cx)*(z-cz))/det;
            const float w=1.f-u-v;
            if(u<-.0001f||v<-.0001f||w<-.0001f)continue;
            const float y=u*a.pos[1]+v*b.pos[1]+w*c.pos[1];
            if(y<=ceiling+.025f)highest=std::max(highest,y);
        }
    }
    return highest;
}
inline void addArch(Mesher& m,int material,float cx,float y0,float z0,float width,float height,float depth){
    const float x0=cx-width*0.5f,x1=cx+width*0.5f,z1=z0+depth;
    const float leg=std::clamp(width*0.12f,0.24f,0.85f);
    const float spring=y0+height*0.42f,rise=height*0.58f,rx=width*0.5f;
    m.box(material,x0,y0,z0,x0+leg,spring,z1);
    m.box(material,x1-leg,y0,z0,x1,spring,z1);
    constexpr int segments=12;
    constexpr float pi=3.14159265358979323846f;
    auto arcPoint=[&](float theta,bool inner,float z)->P3{
        const float radial=inner?rx-leg:rx,ry=inner?std::max(0.08f,rise-leg):rise;
        return {cx+radial*std::cos(theta),spring+ry*std::sin(theta),z};
    };
    for(int i=0;i<segments;++i){
        const float a=pi*float(i)/segments,b=pi*float(i+1)/segments;
        std::vector<P3> near={arcPoint(a,false,z0),arcPoint(b,false,z0),
                              arcPoint(b,true,z0),arcPoint(a,true,z0)};
        std::vector<P3> far={arcPoint(a,false,z1),arcPoint(b,false,z1),
                             arcPoint(b,true,z1),arcPoint(a,true,z1)};
        m.prism(material,near,far);
    }
}
inline void addDome(Mesher& m,int material,float cx,float y0,float cz,float width,float height,float depth){
    constexpr int sides=16,bands=7;
    constexpr float pi=3.14159265358979323846f;
    const float rx=width*0.5f,rz=depth*0.5f;
    auto point=[&](int side,int ring)->P3{
        const float phi=2*pi*float(side)/sides;
        const float theta=(pi*0.5f-0.06f)*float(ring)/bands;
        const float radius=std::cos(theta);
        return {cx+rx*radius*std::cos(phi),y0+height*std::sin(theta),
                cz+rz*radius*std::sin(phi)};
    };
    for(int band=0;band<bands;++band)for(int side=0;side<sides;++side){
        const auto a=point(side,band),b=point((side+1)%sides,band),
                   c=point((side+1)%sides,band+1),d=point(side,band+1);
        const float phi=2*pi*(float(side)+0.5f)/sides;
        m.quad(material,{a,b,c,d},
               {std::cos(phi),float(band+1)/bands,std::sin(phi)});
    }
    const P3 apex{cx,y0+height,cz};
    for(int side=0;side<sides;++side){
        const auto a=point(side,bands),b=point((side+1)%sides,bands);
        const float phi=2*pi*(float(side)+0.5f)/sides;
        m.poly(material,{a,b,apex},{std::cos(phi),1.f,std::sin(phi)});
    }
    std::vector<P3> base;
    for(int side=0;side<sides;++side)base.push_back(point(side,0));
    m.poly(material,std::move(base),{0,-1,0});
}
inline void addSweptHull(Mesher& m,int material,float cx,float y0,float cz,float width,float height,float depth){
    constexpr int sides=12,segments=8;
    constexpr float pi=3.14159265358979323846f;
    auto point=[&](int side,int station)->P3{
        const float t=float(station)/segments,a=2*pi*float(side)/sides;
        const float profile=0.72f+0.28f*std::sin(pi*t);
        const float yCentre=y0+height*(0.5f+0.06f*std::sin(2*pi*t));
        return {cx+width*0.5f*profile*std::cos(a),
                yCentre+height*0.48f*profile*std::sin(a),
                cz+depth*t};
    };
    for(int station=0;station<segments;++station)
        for(int side=0;side<sides;++side){
            const auto a=point(side,station),b=point((side+1)%sides,station),
                       c=point((side+1)%sides,station+1),d=point(side,station+1);
            const float phi=2*pi*(float(side)+0.5f)/sides;
            m.quad(material,{a,b,c,d},{std::cos(phi),std::sin(phi),0});
        }
    std::vector<P3> near,far;
    for(int i=0;i<sides;++i){near.push_back(point(i,0));far.push_back(point(i,segments));}
    m.poly(material,std::move(near),{0,0,-1});
    m.poly(material,std::move(far),{0,0,1});
}

// Generic 3D structural beam between two points on a wall/gable plane whose
// outward unit normal is `outward`. Used for diagonal timber knee-braces,
// gable struts, rafters and architectural bracing.
inline void addBeam3D(Mesher& m,int mat,P3 a,P3 b,P3 outward,float width,float depth,float embed=0.02f){
    if(mat<0)return;
    const float dx=b[0]-a[0],dy=b[1]-a[1],dz=b[2]-a[2];
    const float len=std::sqrt(dx*dx+dy*dy+dz*dz);
    if(len<1e-4f)return;
    const P3 dir{dx/len,dy/len,dz/len};
    float nl=std::sqrt(outward[0]*outward[0]+outward[1]*outward[1]+outward[2]*outward[2]);
    if(nl<1e-5f)return;
    const P3 n{outward[0]/nl,outward[1]/nl,outward[2]/nl};
    P3 t{n[1]*dir[2]-n[2]*dir[1],n[2]*dir[0]-n[0]*dir[2],n[0]*dir[1]-n[1]*dir[0]};
    const float tl=std::sqrt(t[0]*t[0]+t[1]*t[1]+t[2]*t[2]);
    if(tl<1e-4f)return;
    t={t[0]/tl,t[1]/tl,t[2]/tl};
    const float hw=width*0.5f;
    auto ring=[&](const P3& p){
        auto v=[&](float tu,float nu)->P3{
            return {p[0]+t[0]*tu+n[0]*nu,p[1]+t[1]*tu+n[1]*nu,p[2]+t[2]*tu+n[2]*nu};
        };
        return std::vector<P3>{v(-hw,-embed),v(hw,-embed),v(hw,depth),v(-hw,depth)};
    };
    m.prism(mat,ring(a),ring(b),true,false);
}

// Wall-local coordinate adapter for the four cardinal facade faces (0=-Z, 1=+X,
// 2=+Z, 3=-X), supporting recessed ground stories via `inset`.
struct ArchWall{
    int side=0;float W=0,D=0,inset=0;
    float span()const{return side%2==0?W:D;}
    P3 outward()const{
        switch(side){case 0:return {0,0,-1};case 1:return {1,0,0};case 2:return {0,0,1};default:return {-1,0,0};}
    }
    P3 pt(float u,float y,float n)const{
        switch(side){
            case 0:return {u,y,inset-n};
            case 1:return {W-inset+n,y,u};
            case 2:return {u,y,D-inset+n};
            default:return {inset-n,y,u};
        }
    }
    void box(Mesher& m,int mat,float u0,float y0,float n0,float u1,float y1,float n1)const{
        switch(side){
            case 0:m.box(mat,u0,y0,inset-n1,u1,y1,inset-n0);break;
            case 1:m.box(mat,W-inset+n0,y0,u0,W-inset+n1,y1,u1);break;
            case 2:m.box(mat,u0,y0,D-inset+n0,u1,y1,D-inset+n1);break;
            default:m.box(mat,inset-n1,y0,u0,inset-n0,y1,u1);break;
        }
    }
    void beam(Mesher& m,int mat,float u0,float y0,float u1,float y1,float width,float depth)const{
        addBeam3D(m,mat,pt(u0,y0,0.f),pt(u1,y1,0.f),outward(),width,depth);
    }
};

// 3D segmented round or Gothic pointed arch crown + recessed tympanum + keystone.
inline void addWallArch(Mesher& m,const ArchWall& w,int frameMat,int recessMat,
                        float u0,float u1,float springY,float riseH,
                        float frameW,float depth,bool pointed,int segs=6){
    if(frameMat<0||u1-u0<0.15f||riseH<0.08f)return;
    const float uc=(u0+u1)*0.5f,hw=(u1-u0)*0.5f;
    constexpr float pi=3.14159265358979323846f;
    auto eval=[&](float t,float radOff,float riseOff)->std::pair<float,float>{
        const float r=hw+radOff,ry=riseH+riseOff;
        if(!pointed){
            const float a=pi*(1.f-t);
            return {uc+std::cos(a)*r,springY+std::sin(a)*ry};
        }
        if(t<=0.5f){
            const float s=t*2.f,om=1.f-s;
            const float p0u=uc-r,p1u=uc-r*0.80f,p2u=uc;
            const float p0y=springY,p1y=springY+ry*0.74f,p2y=springY+ry;
            return {om*om*p0u+2.f*om*s*p1u+s*s*p2u,om*om*p0y+2.f*om*s*p1y+s*s*p2y};
        }else{
            const float s=(t-0.5f)*2.f,om=1.f-s;
            const float p0u=uc,p1u=uc+r*0.80f,p2u=uc+r;
            const float p0y=springY+ry,p1y=springY+ry*0.74f,p2y=springY;
            return {om*om*p0u+2.f*om*s*p1u+s*s*p2u,om*om*p0y+2.f*om*s*p1y+s*s*p2y};
        }
    };
    const int nSeg=(segs%2==0)?segs:segs+1;
    std::vector<P3> tympanum;
    tympanum.reserve(size_t(nSeg+1));
    for(int i=0;i<=nSeg;++i){
        auto [iu,iy]=eval(float(i)/float(nSeg),0.f,0.f);
        tympanum.push_back(w.pt(iu,iy,0.025f));
    }
    if(recessMat>=0&&tympanum.size()>=3)m.poly(recessMat,tympanum,w.outward());
    for(int i=0;i<nSeg;++i){
        const float t0=float(i)/float(nSeg),t1=float(i+1)/float(nSeg);
        auto [i0u,i0y]=eval(t0,0.f,0.f);
        auto [i1u,i1y]=eval(t1,0.f,0.f);
        auto [o0u,o0y]=eval(t0,frameW,frameW*1.12f);
        auto [o1u,o1y]=eval(t1,frameW,frameW*1.12f);
        std::vector<P3> back{w.pt(o0u,o0y,-0.02f),w.pt(o1u,o1y,-0.02f),w.pt(i1u,i1y,-0.02f),w.pt(i0u,i0y,-0.02f)};
        std::vector<P3> front{w.pt(o0u,o0y,depth),w.pt(o1u,o1y,depth),w.pt(i1u,i1y,depth),w.pt(i0u,i0y,depth)};
        m.prism(frameMat,back,front);
    }
    // Proud keystone at the arch apex.
    const float kw=std::clamp(frameW*0.75f,0.06f,0.18f);
    w.box(m,frameMat,uc-kw,springY+riseH-0.02f,-0.01f,uc+kw,springY+riseH+frameW*1.30f,depth+0.045f);
}

// Recessed architectural window with deep shadow reveal, 3D mullions, sill,
// lintel or round/pointed arch crown, and optional paired hinged shutters.
inline void addRecessedWindow(Mesher& m,const ArchWall& w,int frameMat,int darkMat,int glassMat,
                              int shutterMat,int trimMat,float a,float b,float y0,float y1,
                              float maxTopY,float frameW,float frameD,float sillOut,float lintelH,
                              int mulCols,int mulRows,WindowArch arch,bool shutters,
                              float minWallU,float maxWallU,BuildingDetailMode detail=BuildingDetailMode::Standard){
    const float winW=b-a,winH=y1-y0;
    if(winW<0.2f||winH<0.25f)return;
    const float fD=std::max(0.11f,frameD);
    const float fW=std::max(0.07f,frameW);
    const float archRise=(arch!=WindowArch::None)?std::min({winW*0.42f,winH*0.38f,std::max(0.f,maxTopY-y1-fW-0.06f)}):0.f;
    const bool hasArch=archRise>=0.12f;
    // Deep recessed glass plane (cleanly behind the proud frame, proud of wall face).
    const float gN0=0.015f,gN1=0.036f;
    w.box(m,glassMat,a,y0,gN0,b,y1,gN1);
    // Dark inner reveal shadow strip along inside of frame jambs & head.
    if(darkMat>=0){
        const float rT=0.025f;
        w.box(m,darkMat,a,y0,gN1,a+rT,y1,fD-0.015f);
        w.box(m,darkMat,b-rT,y0,gN1,b,y1,fD-0.015f);
        if(!hasArch)w.box(m,darkMat,a,y1-rT,gN1,b,y1,fD-0.015f);
    }
    // Outer stone/timber side jambs.
    w.box(m,frameMat,a-fW,y0-fW*0.4f,-0.02f,a,y1+(hasArch?0.02f:fW),fD);
    w.box(m,frameMat,b,y0-fW*0.4f,-0.02f,b+fW,y1+(hasArch?0.02f:fW),fD);
    // Sill + drip apron below window.
    const float sillD=fD+std::max(0.02f,sillOut);
    const float sillExt=sillOut>0.01f?0.08f:0.f;
    w.box(m,frameMat,a-fW-sillExt,y0-fW*1.05f,-0.02f,b+fW+sillExt,y0,sillD);
    if(sillOut>0.04f)
        w.box(m,trimMat>=0?trimMat:frameMat,a-fW*0.7f,y0-fW*1.65f,-0.01f,b+fW*0.7f,y0-fW*1.05f,fD*0.65f);
    // Head: round/pointed arch OR proud lintel header.
    if(hasArch){
        addWallArch(m,w,frameMat,glassMat,a,b,y1,archRise,fW,fD+0.02f,arch==WindowArch::Pointed,6);
    }else{
        const float lh=std::max(fW,lintelH);
        const float lExt=lintelH>0.01f?0.07f:0.f;
        w.box(m,frameMat,a-fW-lExt,y1,-0.02f,b+fW+lExt,y1+lh,fD+(lintelH>0.01f?0.035f:0.f));
    }
    // 3D Mullions & Transoms in front of recessed glass.
    const int mMat=trimMat>=0?trimMat:frameMat;
    const float barT=std::clamp(std::min(winW,winH)*0.045f,0.032f,0.065f);
    const float barN0=gN1-0.005f,barN1=std::min(fD-0.02f,gN1+0.06f);
    for(int c=1;c<mulCols;++c){
        const float u=a+winW*float(c)/float(mulCols);
        w.box(m,mMat,u-barT*0.5f,y0,barN0,u+barT*0.5f,y1+(hasArch?archRise*0.85f:0.f),barN1);
    }
    for(int r=1;r<mulRows;++r){
        const float yy=y0+winH*float(r)/float(mulRows);
        w.box(m,mMat,a,yy-barT*0.5f,barN0,b,yy+barT*0.5f,barN1);
    }
    // Paired hinged timber shutters with horizontal battens (or 3D louvers in STRATA) flanking the window.
    if(shutters&&shutterMat>=0){
        const float leftAvail=(a-fW)-minWallU;
        const float rightAvail=maxWallU-(b+fW);
        const float shW=std::min({winW*0.46f,leftAvail-0.04f,rightAvail-0.04f});
        if(shW>=0.20f){
            const float shTop=y1-(hasArch?0.02f:0.f);
            const float sN0=0.015f,sN1=0.075f;
            auto drawShutter=[&](float su0,float su1){
                w.box(m,shutterMat,su0,y0,sN0,su1,shTop,sN1);
                if(detail!=BuildingDetailMode::Lod1){
                    const int bMat=darkMat>=0?darkMat:frameMat;
                    w.box(m,bMat,su0+0.02f,y0+winH*0.18f,sN1,su1-0.02f,y0+winH*0.18f+0.06f,sN1+0.022f);
                    w.box(m,bMat,su0+0.02f,shTop-winH*0.18f-0.06f,sN1,su1-0.02f,shTop-winH*0.18f,sN1+0.022f);
                }
                if(detail==BuildingDetailMode::Strata){
                    // Real 3D angled louver slats + frame stiles for STRATA close-ups.
                    const float stW=0.045f;
                    w.box(m,shutterMat,su0,y0,sN1,su0+stW,shTop,sN1+0.018f);
                    w.box(m,shutterMat,su1-stW,y0,sN1,su1,shTop,sN1+0.018f);
                    const int nSlats=std::clamp(int(winH/0.11f),4,18);
                    for(int si=0;si<nSlats;++si){
                        const float sy=y0+0.06f+(shTop-y0-0.12f)*float(si)/float(std::max(1,nSlats-1));
                        w.box(m,shutterMat,su0+stW,sy,sN1-0.004f,su1-stW,sy+0.042f,sN1+0.020f);
                    }
                }
            };
            drawShutter(a-fW-shW,a-fW-0.015f);
            drawShutter(b+fW+0.015f,b+fW+shW);
        }
    }
}

} // namespace buildingStyleDetail
} // namespace aiverse::lib::systems

#include "archon/buildings/StructuralPrimitives.h"
#include "archon/buildings/BuildingSignageBuilder.h"
#include "archon/buildings/CurvedFacadeBuilder.h"

namespace aiverse::lib::systems {
// Raw constructive geometry: preserve absolute thickness/steps/props. The public
// exact-envelope entry point below solves for body proportions by regeneration.
inline StyledStructure dressStructureGeometry(const BuildingStyle& st,const std::string& kindId,uint64_t seed,Vec3 origin={},uint32_t yaw=0,StructureSize body={},BuildingGenerationOptions opts={}){
    using namespace buildingStyleDetail;
    const BuildingDetailMode detail=opts.detail;
    StyledStructure out;const StructureKind* kp=st.structureKind(kindId);const auto& sm=st.structure;
    if(!kp||sm.hull<0||yaw>3)return out;
    const StructureKind& k=*kp;
    const bool custom=body.width!=0||body.height!=0||body.depth!=0;
    if(custom&&(!std::isfinite(body.width)||!std::isfinite(body.height)||!std::isfinite(body.depth)||
        body.width<=0||body.depth<=0||body.height<=0||
        body.width>180.f||body.depth>180.f||body.height>90.f))return out;
    Random g(seed,0x57c7);
    auto u=[&]{return float(g.unit().toDouble());};
    out.mesh.materials=st.materials;
    if(!st.palettes.empty()){const auto& p=st.palettes[g.below(uint32_t(st.palettes.size()))];
        for(const auto& [m,c]:p){if(m<0||size_t(m)>=out.mesh.materials.size())continue;auto& mat=out.mesh.materials[size_t(m)];
            if(mat.emissive[0]+mat.emissive[1]+mat.emissive[2]>0)mat.emissive=c;else mat.color=c;}}
    Mesher m(out.mesh.materials.size());
    const float W=custom?body.width:k.width,D=custom?body.depth:k.depth,Hh=custom?body.height:k.height.pick(g),pad=k.pad;
    out.constructionSize={W,Hh,D};
    const float cut=custom?std::min(k.chamfer,std::min(W,D)*0.22f):k.chamfer;
    const FoundationKind effFoundation=k.foundationKind>=0?FoundationKind(k.foundationKind):st.foundation.kind;
    const PortalKind effPortal=k.portalKind>=0?PortalKind(k.portalKind):st.portal.kind;
    const StructuralSystem effSystem=k.structuralSystem>=0?StructuralSystem(k.structuralSystem):st.engineering.system;
    const float effCantilever=k.cantileverStep>=0.f?k.cantileverStep:st.engineering.cantileverStep;
    const bool isStrata=detail==BuildingDetailMode::Strata;
    const bool isLod1=detail==BuildingDetailMode::Lod1;
    const bool isLod2=detail==BuildingDetailMode::Lod2;
    const bool isLod3=detail==BuildingDetailMode::Lod3;
    const float strataScale=isStrata
        ?(opts.targetTriangles>0?std::clamp(std::sqrt(float(std::clamp(opts.targetTriangles,10000u,2000000u))/90000.f),0.48f,3.2f):1.0f)
        :1.0f;
    const float effFooting=std::clamp(opts.footingDepth>0.f?opts.footingDepth:st.foundation.footingDepth,0.f,8.f);
    const std::string effSignText=!opts.facadeSign.empty()?opts.facadeSign:k.facadeSign;
    const bool effDiagrid=(k.diagridFacade>=0)?(k.diagridFacade!=0):st.engineering.diagridFacade;
    const bool effBillboard=(k.rooftopBillboard>=0)?(k.rooftopBillboard!=0):st.engineering.rooftopBillboard;
    const int signBoardMat=!effSignText.empty()?buildingSignage::appendMaterial(out.mesh.materials,m,effSignText,uint32_t(seed^0x5194u)):-1;
    const float padH=effFoundation==FoundationKind::None?0.f:
        (effFoundation==FoundationKind::Pad?0.35f:st.foundation.height);
    const bool profiled=k.body!=StructureBody::Armour;
    const int archRows=std::clamp(int(Hh/k.facadeStorey),1,18);
    const float effJetty=k.jetty>=0.f?k.jetty:st.facade.jetty;
    const float groundInset=(profiled&&archRows>=2&&effJetty>0.02f&&effSystem!=StructuralSystem::RcFrame&&effSystem!=StructuralSystem::SteelFrame&&effSystem!=StructuralSystem::ScrapFrame)?std::min(effJetty,std::min(W,D)*0.075f):0.f;
    // When solving an explicit envelope, the number of armour plates changes
    // with body dimensions. Keep that decorative RNG on an independent stream,
    // otherwise every size iteration randomly moves major modules/props.
    // Legacy unsized generation retains its original single-stream sequence.
    Random details(seed,0x57c7d37a);
    auto detailU=[&]{return custom?float(details.unit().toDouble()):u();};
    auto plateMat=[&]{return sm.team>=0&&detailU()<k.teamChance?sm.team:(sm.plate>=0?sm.plate:sm.hull);};
    auto addBox=[&](float x0,float y0,float z0,float x1,float y1,float z1){out.boxes.push_back({{Real::fromRatio(int64_t(std::lround(x0*1000)),1000),Real::fromRatio(int64_t(std::lround(y0*1000)),1000),Real::fromRatio(int64_t(std::lround(z0*1000)),1000)},
        {Real::fromRatio(int64_t(std::lround(x1*1000)),1000),Real::fromRatio(int64_t(std::lround(y1*1000)),1000),Real::fromRatio(int64_t(std::lround(z1*1000)),1000)}});};
    // An armoured block: cut-corner plan, walls leaning in by `lean` metres over their height, armour belts
    // (slightly proud, with seams) and a shallow raised roof. Returns the roof rectangle and height.
    struct Top{float x0,z0,x1,z1,y;};
    auto block=[&](float x0,float z0,float x1,float z1,float y0,float h,float c,float lean,uint32_t belts,float rise)->Top{
        float y1=y0+h;
        m.prism(sm.dark,cutRect(x0,z0,x1,z1,c,y0),cutRect(x0+lean,z0+lean,x1-lean,z1-lean,c,y1));
        // Belts of armour plates: one plate per wall face and belt (long faces split in two or three), proud of
        // the wall by a random depth, with dark seams between them.
        for(uint32_t b=0;b<belts;++b){
            float t0=float(b)/float(belts),t1=float(b+1)/float(belts);float gap=0.09f;
            float ya=y0+h*t0+(b?gap/2:0.f),yb=y0+h*t1-(b+1<belts?gap/2:0.f);
            float la=lean*(ya-y0)/h,lb=lean*(yb-y0)/h;
            auto ra=cutRect(x0+la,z0+la,x1-la,z1-la,c,ya),rb=cutRect(x0+lb,z0+lb,x1-lb,z1-lb,c,yb);
            P3 mid{(x0+x1)/2,0,(z0+z1)/2};
            for(size_t e=0;e<ra.size();++e){
                size_t f=(e+1)%ra.size();float len=std::hypot(ra[f][0]-ra[e][0],ra[f][2]-ra[e][2]);
                int pieces=len>9?3:len>4.5f?2:1;
                for(int q=0;q<pieces;++q){
                    float s0=float(q)/float(pieces),s1=float(q+1)/float(pieces);
                    float sh=gap/2/std::max(len,0.1f);s0+=q?sh:sh*0.5f;s1-=q+1<pieces?sh:sh*0.5f;
                    float proud=0.05f+0.1f*detailU();
                    // Outward = away from the plan centre (horizontal), plates sit `proud` outside the wall.
                    auto pt=[&](const std::vector<P3>& r,float t,float off){P3 p{r[e][0]+(r[f][0]-r[e][0])*t,r[e][1],r[e][2]+(r[f][2]-r[e][2])*t};
                        float dx=r[f][2]-r[e][2],dz=-(r[f][0]-r[e][0]);float l=std::hypot(dx,dz);dx/=l;dz/=l;
                        if((p[0]-mid[0])*dx+(p[2]-mid[2])*dz<0){dx=-dx;dz=-dz;}p[0]+=dx*off;p[2]+=dz*off;return p;};
                    int mat=b+1==belts?sm.hull:plateMat();
                    m.prism(mat,{pt(ra,s0,proud),pt(ra,s1,proud),pt(ra,s1,-0.05f),pt(ra,s0,-0.05f)},{pt(rb,s0,proud),pt(rb,s1,proud),pt(rb,s1,-0.05f),pt(rb,s0,-0.05f)});
                }
            }
        }
        // A glowing strip under the roof rim on some blocks.
        if(sm.glow>=0&&detailU()<0.5f){float yl=y1-0.22f,l=lean*(yl-y0)/h-0.2f;m.prism(sm.glow,cutRect(x0+l,z0+l,x1-l,z1-l,c,yl),cutRect(x0+l,z0+l,x1-l,z1-l,c,yl+0.07f),false);}
        // Roof: a dark rim, then a raised armoured deck.
        float r0=lean+0.25f;
        m.prism(sm.hull,cutRect(x0+lean-0.05f,z0+lean-0.05f,x1-lean+0.05f,z1-lean+0.05f,c,y1),cutRect(x0+r0,z0+r0,x1-r0,z1-r0,c,y1+rise*0.4f));
        float r1=r0+std::min(x1-x0,z1-z0)*0.12f;
        m.prism(sm.plate>=0?sm.plate:sm.hull,cutRect(x0+r0,z0+r0,x1-r0,z1-r0,c,y1+rise*0.4f),cutRect(x0+r1,z0+r1,x1-r1,z1-r1,c*0.7f,y1+rise));
        addBox(x0,y0,z0,x1,y1+rise,z1);
        return {x0+r1,z0+r1,x1-r1,z1-r1,y1+rise};
    };
    // 1. Foundation: legacy pad, masonry plinth, monolithic RC slab, bored piles + grade beams, or none.
    // When footingDepth > 0, sub-grade foundation skirts/piles extend cleanly below y=0 so buildings never float on TerraWeave slopes.
    if(effFoundation==FoundationKind::Pad){
        if(sm.pad>=0){
            if(effFooting>0.01f){
                m.prism(sm.pad,cutRect(-pad,-pad,W+pad,D+pad,cut+pad*0.6f,-effFooting),cutRect(-pad,-pad,W+pad,D+pad,cut+pad*0.6f,0.02f));
                addBox(-pad,-effFooting,-pad,W+pad,0.f,D+pad);
            }
            m.prism(sm.pad,cutRect(-pad,-pad,W+pad,D+pad,cut+pad*0.6f,0),cutRect(-pad+0.25f,-pad+0.25f,W+pad-0.25f,D+pad-0.25f,cut+pad*0.6f,padH));
            const float chamfer=std::clamp(cut+pad*.6f,0.f,std::min(W+2*pad-.5f,D+2*pad-.5f)*.45f);
            const float inset=.25f+chamfer*.5f+.23f;
            if(!isLod2&&!isLod3&&st.foundation.beacons&&sm.beacon>=0)for(auto [x,z]:std::initializer_list<std::pair<float,float>>{{-pad+inset,-pad+inset},{W+pad-inset,-pad+inset},{W+pad-inset,D+pad-inset},{-pad+inset,D+pad-inset}}){
                m.box(sm.dark,x-.18f,padH-.02f,z-.18f,x+.18f,padH+.12f,z+.18f);
                m.box(sm.beacon,x-.1f,padH+.10f,z-.1f,x+.1f,padH+.24f,z+.1f);}
        }
    }else if(effFoundation==FoundationKind::Plinth&&padH>0.01f){
        const int fMat=st.foundation.material>=0?st.foundation.material:(sm.pad>=0?sm.pad:(st.base.material>=0?st.base.material:sm.hull));
        const int capMat=st.foundation.capMaterial>=0?st.foundation.capMaterial:fMat;
        const float fo=st.foundation.out;
        const float gx0=groundInset,gx1=W-groundInset,gz0=groundInset,gz1=D-groundInset;
        if(effFooting>0.01f){
            m.box(fMat,gx0-fo-0.06f,-effFooting,gz0-fo-0.06f,gx1+fo+0.06f,0.02f,gz1+fo+0.06f);
            addBox(gx0-fo-0.06f,-effFooting,gz0-fo-0.06f,gx1+fo+0.06f,0.f,gz1+fo+0.06f);
        }
        if(isLod3){
            m.box(fMat,gx0-fo,0.f,gz0-fo,gx1+fo,padH,gz1+fo);
        }else{
            const float footH=std::min(padH*0.32f,0.22f);
            const float capH=std::min(padH*0.24f,0.11f);
            const float bodyTop=std::max(footH+0.01f,padH-capH);
            m.box(fMat,gx0-fo-0.06f,0.f,gz0-fo-0.06f,gx1+fo+0.06f,footH,gz1+fo+0.06f);
            m.box(fMat,gx0-fo,footH,gz0-fo,gx1+fo,bodyTop,gz1+fo);
            m.prism(capMat,cutRect(gx0-fo-0.025f,gz0-fo-0.025f,gx1+fo+0.025f,gz1+fo+0.025f,0,bodyTop),
                    cutRect(gx0-0.01f,gz0-0.01f,gx1+0.01f,gz1+0.01f,0,padH));
        }
        addBox(gx0-fo,0.f,gz0-fo,gx1+fo,padH,gz1+fo);
    }else if(effFoundation==FoundationKind::Slab&&padH>0.01f){
        // Monolithic reinforced-concrete raft slab + perimeter apron blinding.
        const int fMat=st.foundation.material>=0?st.foundation.material:(sm.pad>=0?sm.pad:sm.hull);
        const int capMat=st.foundation.capMaterial>=0?st.foundation.capMaterial:fMat;
        const float fo=std::max(0.20f,st.foundation.out);
        const float apronH=std::min(0.10f,padH*0.25f);
        if(effFooting>0.01f){
            m.box(fMat,-fo,-effFooting,-fo,W+fo,0.02f,D+fo);
            addBox(-fo,-effFooting,-fo,W+fo,0.f,D+fo);
        }
        m.box(capMat,-fo-0.28f,0.f,-fo-0.28f,W+fo+0.28f,apronH,D+fo+0.28f);
        m.box(fMat,-fo,apronH,-fo,W+fo,std::max(apronH+0.02f,padH-0.06f),D+fo);
        m.prism(capMat,cutRect(-fo,-fo,W+fo,D+fo,0,std::max(apronH+0.02f,padH-0.06f)),
                cutRect(-fo+0.05f,-fo+0.05f,W+fo-0.05f,D+fo-0.05f,0,padH));
        addBox(-fo,0.f,-fo,W+fo,padH,D+fo);
    }else if(effFoundation==FoundationKind::Piles&&padH>0.05f){
        // Bored concrete/steel piles on real ARCHON column grid + pile caps + perimeter grade beams (ростверк).
        const int pMat=st.foundation.material>=0?st.foundation.material:(sm.pad>=0?sm.pad:sm.hull);
        const int bmMat=st.foundation.beamMaterial>=0?st.foundation.beamMaterial:(st.foundation.capMaterial>=0?st.foundation.capMaterial:pMat);
        const float r=std::clamp(st.foundation.pileRadius,0.12f,0.65f);
        const float beamH=std::clamp(padH*0.34f,0.22f,0.55f);
        const float beamBot=std::max(0.05f,padH-beamH);
        const int nx=pgsColumnGrid(W,st.engineering.columnGridMin,st.engineering.columnGridMax).first;
        const int nz=pgsColumnGrid(D,st.engineering.columnGridMin,st.engineering.columnGridMax).first;
        const int pSides=isStrata?std::clamp(int(std::round(14.f*strataScale)),10,28):(isLod2||isLod3?6:10);
        const float ins=r*0.65f;
        for(int ix=0;ix<=nx;++ix)for(int iz=0;iz<=nz;++iz){
            const bool perim=(ix==0||ix==nx||iz==0||iz==nz);
            if(!perim&&(isLod2||isLod3))continue;
            const float px=ins+(W-2*ins)*float(ix)/float(nx);
            const float pz=ins+(D-2*ins)*float(iz)/float(nz);
            m.cylinder(pMat,{px,-effFooting,pz},1,r,beamBot+effFooting+0.04f,pSides);
            if(!isLod3){
                const float capR=r*1.32f;
                m.box(bmMat,px-capR,std::max(0.f,beamBot-0.14f),pz-capR,px+capR,beamBot+0.02f,pz+capR);
                if(effFooting<=0.01f)
                    m.box(bmMat,px-capR*1.12f,0.f,pz-capR*1.12f,px+capR*1.12f,0.10f,pz+capR*1.12f);
            }
        }
        // Perimeter grade beams (ростверк) + floor deck slab.
        const float bw=std::max(0.32f,r*1.8f);
        m.box(bmMat,-0.08f,beamBot,-0.08f,W+0.08f,padH,bw);
        m.box(bmMat,-0.08f,beamBot,D-bw,W+0.08f,padH,D+0.08f);
        m.box(bmMat,-0.08f,beamBot,bw,bw,padH,D-bw);
        m.box(bmMat,W-bw,beamBot,bw,W+0.08f,padH,D-bw);
        m.box(bmMat,0.f,padH-0.18f,0.f,W,padH,D);
        addBox(0.f,0.f,0.f,W,padH,D);
    }
    // Precompute front portal horizontal spans so ground-floor windows and
    // corbels stay cleanly clear of entrances while allowing flanking windows.
    std::vector<std::pair<float,float>> doorSpans;
    for(uint32_t i=0;i<k.doors;++i){
        const float nominalWidth=k.doorWidth*k.width;
        const float nominalHeight=k.doorHeight*(k.height.lo+k.height.hi)*0.5f;
        const float dw=std::min(custom?nominalWidth:k.doorWidth*W,(W-2*cut)/float(k.doors)-0.6f);
        const float dh=std::min(custom?nominalHeight:k.doorHeight*Hh,Hh-0.8f);
        if(dw<1.2f||dh<1.5f)break;
        const float cx=cut+(W-2*cut)*(float(i)+0.5f)/float(k.doors);
        doorSpans.push_back({cx-dw*0.5f,cx+dw*0.5f});
    }
    auto nearDoor=[&](float u0,float u1,float margin){
        for(const auto& sp:doorSpans)if(u1>sp.first-margin&&u0<sp.second+margin)return true;
        return false;
    };
    // 2. Main hull.
    const float lean=profiled?0.f:custom?std::min(Hh*k.taper,std::min(W,D)*0.20f):Hh*k.taper;
    // Non-armoured profiles replace the dominant body, not just its colour
    // or a small roof ornament. Gate frames attach to the common solid stem.
    auto architecturalBody=[&]()->Top{
        const float base=padH,wallTop=base+Hh;
        const int wallMat=k.wallMaterial>=0?k.wallMaterial:(st.facade.upperMaterial>=0?st.facade.upperMaterial:sm.hull);
        const int groundMat=k.wallMaterial>=0?k.wallMaterial:(st.facade.groundMaterial>=0?st.facade.groundMaterial:wallMat);
        const int roof=k.roofMaterial>=0?k.roofMaterial:(st.roof>=0?st.roof:(sm.plate>=0?sm.plate:wallMat));
        const int frame=st.window.frame>=0?st.window.frame:sm.dark;
        const int glass=st.window.glass>=0?st.window.glass:sm.window;
        const int glassLit=st.window.lit>=0?st.window.lit:glass;
        const int timberMat=st.facade.timberMaterial>=0?st.facade.timberMaterial:(sm.plate>=0?sm.plate:sm.dark);
        const int corbelMat=st.facade.corbelMaterial>=0?st.facade.corbelMaterial:timberMat;
        const int quoinMat=st.facade.quoinMaterial>=0?st.facade.quoinMaterial:(st.facade.groundMaterial>=0?st.facade.groundMaterial:(st.corners.material>=0?st.corners.material:wallMat));
        const int shutterMat=st.window.shutterMaterial>=0?st.window.shutterMaterial:timberMat;
        const int roofTrimMat=st.roofStyle.trimMaterial>=0?st.roofStyle.trimMaterial:timberMat;
        const int gableMat=k.wallMaterial>=0?k.wallMaterial:(st.roofStyle.gableMaterial>=0?st.roofStyle.gableMaterial:wallMat);
        const int chimneyMat=st.roofStyle.chimneyMaterial>=0?st.roofStyle.chimneyMaterial:(groundMat>=0?groundMat:wallMat);
        const int buttressMat=st.facade.buttressMaterial>=0?st.facade.buttressMaterial:groundMat;
        const bool useTimber=k.timberFrame>=0?(k.timberFrame!=0):st.facade.timberFrame;
        const bool useQuoinsFull=k.quoinsFullHeight>=0?(k.quoinsFullHeight!=0):st.facade.quoinsUpper;
        const bool useButtresses=k.buttresses>=0?(k.buttresses!=0):st.facade.buttresses;
        const bool useBattlements=k.battlements>=0?(k.battlements!=0):st.roofStyle.battlements;
        const bool useChimney=k.chimney>=0?(k.chimney!=0):st.roofStyle.chimney;
        const bool useDormers=k.dormers>=0?(k.dormers!=0):st.roofStyle.dormers;
        const bool useShutters=k.shutters>=0?(k.shutters!=0):st.window.shutters;
        const WindowArch winArch=k.windowArch>=0?WindowArch(k.windowArch):st.window.arch;
        const bool useParapet=k.parapet>=0?(k.parapet!=0):st.roofStyle.parapet;
        const bool v2Windows=st.window.recess>0.f||st.window.sillDepth>0.f||st.window.lintelHeight>0.f||
                             st.window.mullionCols>1||st.window.mullionRows>1||useShutters||winArch!=WindowArch::None;
        const int rows=archRows;
        const float storeyH=Hh/float(rows);
        // Primary wall volume: split ground vs upper storeys when groundMaterial
        // differs or upper storeys overhang (jettying), OR recessed glass lobby
        // behind exposed freestanding structural columns on modern RC frames!
        const auto& eng=st.engineering;
        const int engFrameMat=eng.frameMaterial>=0?eng.frameMaterial:(sm.plate>=0?sm.plate:sm.dark);
        const int engSecMat=eng.secondaryMaterial>=0?eng.secondaryMaterial:sm.dark;
        const int engCladMat=eng.claddingMaterial>=0?eng.claddingMaterial:wallMat;
        const int intFinishMat=st.interior>=0?st.interior:wallMat;
        // Coherent room/storey window lighting: Day = reflective glass everywhere (no random yellow stickers!),
        // EveningZones = whole room/storey zones lit together deterministically, AllLit = warm interior glow.
        auto pickWindowGlass=[&](int row,int side,int col,int cols)->int{
            if(glassLit==glass||glassLit<0)return glass;
            if(opts.windowLighting==WindowLightingMode::Day)return glass;
            if(opts.windowLighting==WindowLightingMode::AllLit)return glassLit;
            // EveningZones: group adjacent windows (2-3 bays) on the same storey into coherent rooms!
            const int zone=col/std::max(2,std::min(3,cols));
            const uint32_t zh=buildingSurfaceHash(uint32_t(seed)^uint32_t(row*97+side*19+zone*7));
            const float zf=float(zh&1023u)/1023.f;
            return (zf<st.window.litChance)?glassLit:glass;
        };
        // Build solid thick structural outer walls + interior finish + intermediate floor slabs & ceiling slab
        // so looking or walking inside ANY preset building never shows see-through back-face-culled walls!
        auto addSolidHollowShell=[&](int extMat,float sx0,float sy0,float sz0,float sx1,float sy1,float sz1,int nStoreys){
            const float sw=sx1-sx0,sd=sz1-sz0,sh=sy1-sy0;
            if(isLod2||isLod3||sw<1.2f||sd<1.2f||sh<0.8f){
                m.box(extMat,sx0,sy0,sz0,sx1,sy1,sz1);
                return;
            }
            const float wt=std::min({0.26f,sw*0.12f,sd*0.12f});
            const float lin=0.03f;
            // Four thick exterior walls (both outward & inward faces emitted cleanly).
            m.box(extMat,sx0,sy0,sz0,sx1,sy1,sz0+wt);
            m.box(extMat,sx0,sy0,sz1-wt,sx1,sy1,sz1);
            m.box(extMat,sx0,sy0,sz0+wt,sx0+wt,sy1,sz1-wt);
            m.box(extMat,sx1-wt,sy0,sz0+wt,sx1,sy1,sz1-wt);
            // Interior wall finish skin + solid floor slabs & ceiling slab.
            const float ix0=sx0+wt,ix1=sx1-wt,iz0=sz0+wt,iz1=sz1-wt;
            if(intFinishMat>=0&&intFinishMat!=extMat&&ix1-ix0>0.4f&&iz1-iz0>0.4f){
                m.box(intFinishMat,ix0,sy0,iz0,ix1,sy1,iz0+lin,32u);
                m.box(intFinishMat,ix0,sy0,iz1-lin,ix1,sy1,iz1,16u);
                m.box(intFinishMat,ix0,sy0,iz0+lin,ix0+lin,sy1,iz1-lin,2u);
                m.box(intFinishMat,ix1-lin,sy0,iz0+lin,ix1,sy1,iz1-lin,1u);
            }
            const float slabT=0.18f;
            m.box(intFinishMat,ix0,sy0,iz0,ix1,sy0+slabT,iz1);
            m.box(intFinishMat,ix0,sy1-slabT,iz0,ix1,sy1,iz1);
            if(nStoreys>=2){
                const float stH=sh/float(nStoreys);
                for(int r=1;r<nStoreys;++r){
                    const float fy=sy0+stH*float(r);
                    m.box(intFinishMat,ix0,fy-slabT*0.5f,iz0,ix1,fy+slabT*0.5f,iz1);
                }
            }
        };
        const bool rcColonnade=(effSystem==StructuralSystem::RcFrame&&rows>=2&&std::min(W,D)>=10.f);
        const float rcLobbyInset=rcColonnade?std::min(1.85f,std::min(W,D)*0.12f):0.f;
        if(rcColonnade){
            const float splitY=base+storeyH;
            const int lobbyGlass=(opts.windowLighting!=WindowLightingMode::Day&&glassLit>=0)?glassLit:glass;
            // Recessed transparent glass lobby core inside freestanding perimeter RC columns!
            addSolidHollowShell(lobbyGlass,rcLobbyInset,base,rcLobbyInset,W-rcLobbyInset,splitY-0.18f,D-rcLobbyInset,1);
            // Recessed bright concrete soffit ceiling under the perimeter colonnade gallery.
            m.box(engFrameMat,0.02f,splitY-0.22f,0.02f,W-0.02f,splitY,D-0.02f);
            // Crisp vertical bronze curtain-wall mullions around the recessed lobby glass atrium.
            if(!isLod2&&!isLod3){
                for(int side=0;side<4;++side){
                    const ArchWall lw{side,W,D,rcLobbyInset};
                    const float lSpan=lw.span()-2.f*rcLobbyInset;
                    const int nm=std::clamp(int(std::round(lSpan/1.85f)),2,16);
                    for(int mi=0;mi<=nm;++mi){
                        const float lu=rcLobbyInset+lSpan*float(mi)/float(nm);
                        lw.box(m,engSecMat,lu-0.045f,base,-0.02f,lu+0.045f,splitY-0.18f,0.07f);
                    }
                    lw.box(m,engSecMat,rcLobbyInset,base+storeyH*0.58f,-0.02f,lw.span()-rcLobbyInset,base+storeyH*0.58f+0.07f,0.06f);
                }
            }
            // Upper glazed/architectural tower stem resting on the deep transfer girder.
            addSolidHollowShell(wallMat,0.f,splitY,0.f,W,wallTop,D,std::max(1,rows-1));
            addBox(0.f,base,0.f,W,wallTop,D);
        }else if(rows>=2&&(groundMat!=wallMat||groundInset>0.01f)){
            const float splitY=base+storeyH;
            addSolidHollowShell(groundMat,groundInset,base,groundInset,W-groundInset,splitY,D-groundInset,1);
            addBox(groundInset,base,groundInset,W-groundInset,splitY,D-groundInset);
            addSolidHollowShell(wallMat,0.f,splitY,0.f,W,wallTop,D,std::max(1,rows-1));
            addBox(0.f,splitY,0.f,W,wallTop,D);
            if(groundInset>0.02f){
                // Jetty bressummer beam + angled timber corbel brackets underneath overhang.
                const float bmH=0.22f,bmOut=0.05f;
                m.box(corbelMat,-bmOut,splitY-0.14f,-bmOut,W+bmOut,splitY+bmH-0.14f,D+bmOut);
                for(int side=0;side<4;++side){
                    const ArchWall gw{side,W,D,groundInset};
                    const float sp=gw.span();
                    const float uStart=groundInset+0.35f,uEnd=sp-groundInset-0.35f;
                    const int count=std::max(2,int(std::round((uEnd-uStart)/1.45f))+1);
                    for(int c=0;c<count;++c){
                        const float u=count==1?(uStart+uEnd)*0.5f:uStart+(uEnd-uStart)*float(c)/float(count-1);
                        if(side==0&&nearDoor(u-0.25f,u+0.25f,0.65f))continue;
                        const float cw=0.14f,ch=std::min(0.54f,storeyH*0.24f);
                        const P3 a0=gw.pt(u-cw*0.5f,splitY-ch,-0.02f),a1=gw.pt(u+cw*0.5f,splitY-ch,-0.02f);
                        const P3 a2=gw.pt(u+cw*0.5f,splitY-0.12f,groundInset+0.02f),a3=gw.pt(u-cw*0.5f,splitY-0.12f,groundInset+0.02f);
                        const P3 b0=gw.pt(u-cw*0.5f,splitY-0.12f,-0.02f),b1=gw.pt(u+cw*0.5f,splitY-0.12f,-0.02f);
                        // Wedge bracket prism: vertical against ground wall, horizontal under jetty, sloped hypotenuse.
                        m.prism(corbelMat,{a0,b0,a3},{a1,b1,a2},true,false);
                    }
                }
            }
        }else{
            const int mainMat=(rows==1&&groundMat!=wallMat)?groundMat:wallMat;
            addSolidHollowShell(mainMat,0,base,0,W,wallTop,D,rows);addBox(0,base,0,W,wallTop,D);
        }
        // Dressed corner quoins (alternating long/short ashlar blocks).
        if(st.facade.quoins&&!isLod2&&!isLod3){
            const bool fullH=useQuoinsFull||rows==1||(groundInset<=0.01f&&!useTimber);
            const float qTop=fullH?wallTop:(base+storeyH);
            const float qi=fullH?0.f:groundInset;
            const float qW=st.facade.quoinWidth,qH=st.facade.quoinHeight,qD=st.facade.quoinDepth;
            const float qShort=qW*0.55f;
            int course=0;
            for(float y=base+0.02f;y+0.12f<qTop;y+=qH+0.03f,++course){
                const float y1=std::min(y+qH,qTop-0.02f);
                const float lx=(course%2==0)?qW:qShort;
                const float lz=(course%2==0)?qShort:qW;
                // Four vertical building corners.
                m.box(quoinMat,qi-qD,y,qi-qD,qi+lx,y1,qi+0.02f);
                m.box(quoinMat,qi-qD,y,qi-qD,qi+0.02f,y1,qi+lz);
                m.box(quoinMat,W-qi-lx,y,qi-qD,W-qi+qD,y1,qi+0.02f);
                m.box(quoinMat,W-qi-0.02f,y,qi-qD,W-qi+qD,y1,qi+lz);
                m.box(quoinMat,qi-qD,y,D-qi-0.02f,qi+lx,y1,D-qi+qD);
                m.box(quoinMat,qi-qD,y,D-qi-lz,qi+0.02f,y1,D-qi+qD);
                m.box(quoinMat,W-qi-lx,y,D-qi-0.02f,W-qi+qD,y1,D-qi+qD);
                m.box(quoinMat,W-qi-0.02f,y,D-qi-lz,W-qi+qD,y1,D-qi+qD);
            }
        }
        // Half-timber framing (posts, horizontal plates, sill girts, and diagonal 3D knee-braces).
        if(useTimber&&!isLod3){
            const float tw=st.facade.timberWidth,td=st.facade.timberDepth;
            for(int row=0;row<rows;++row){
                if(row==0&&!st.facade.timberOnGround&&rows>=2)continue;
                const float rInset=(row==0)?groundInset:0.f;
                const float y0=base+storeyH*float(row),y1=base+storeyH*float(row+1);
                const float winH=std::min(storeyH*0.52f,2.2f);
                const float yWin0=(y0+y1)*0.5f-winH*0.5f;
                const float ySill=std::max(y0+tw*1.4f,yWin0-0.12f);
                for(int side=0;side<4;++side){
                    const ArchWall fw{side,W,D,rInset};
                    const float sp=fw.span(),u0=rInset,u1=sp-rInset;
                    const float usable=u1-u0;
                    const int cols=std::clamp(int(usable/k.facadeBay),1,24);
                    const float bay=usable/float(cols);
                    // Horizontal sill plate, wall plate and window sill rail.
                    if(side!=0||row>0||!k.doors){
                        fw.box(m,timberMat,u0-td,y0,-0.02f,u1+td,y0+tw,td);
                        fw.box(m,timberMat,u0-td,ySill-tw*0.65f,-0.02f,u1+td,ySill,td*0.9f);
                    }
                    fw.box(m,timberMat,u0-td,y1-tw,-0.02f,u1+td,y1,td);
                    // Corner and inter-bay vertical posts.
                    for(int col=0;col<=cols;++col){
                        const float pu=u0+bay*float(col);
                        const float p0=(col==0)?u0-td:((col==cols)?u1-tw:pu-tw*0.5f);
                        const float p1=(col==0)?u0+tw:((col==cols)?u1+td:pu+tw*0.5f);
                        if(side==0&&row==0&&k.doors&&nearDoor(p0,p1,0.55f))continue;
                        fw.box(m,timberMat,p0,y0,-0.02f,p1,y1,td);
                    }
                    // Diagonal 3D knee-braces (in spandrels below sill and clear corner piers).
                    if(st.facade.timberBraces&&!isLod2){
                        const float bw=tw*0.72f,bd=td*0.88f;
                        for(int col=0;col<cols;++col){
                            const float bu0=u0+bay*float(col)+tw*0.5f;
                            const float bu1=u0+bay*float(col+1)-tw*0.5f;
                            if(side==0&&row==0&&k.doors&&nearDoor(bu0,bu1,0.55f))continue;
                            if(bu1-bu0<0.55f)continue;
                            const float mid=(bu0+bu1)*0.5f;
                            // Spandrel V/X braces below windowsill rail (never crosses glass!).
                            if(ySill-tw*0.65f-(y0+tw)>=0.20f){
                                const float by0=y0+tw*0.75f,by1=ySill-tw*0.35f;
                                if(col==0||col+1==cols||(col%2==0)){
                                    fw.beam(m,timberMat,bu0,by0,mid,by1,bw,bd);
                                    fw.beam(m,timberMat,bu1,by0,mid,by1,bw,bd);
                                }else{
                                    fw.beam(m,timberMat,mid,by0,bu0,by1,bw,bd);
                                    fw.beam(m,timberMat,mid,by0,bu1,by1,bw,bd);
                                }
                            }
                            // Upper corner diagonal knee-braces flanking the window opening.
                            const float wSpan=std::min(bay*k.glazingFraction,k.body==StructureBody::Spire?0.8f:3.8f);
                            const float winLeft=mid-wSpan*0.5f-0.20f,winRight=mid+wSpan*0.5f+0.20f;
                            const float pierL=winLeft-bu0,pierR=bu1-winRight;
                            if(col==0&&pierL>=0.34f)
                                fw.beam(m,timberMat,bu0,y1-tw-std::min(0.95f,storeyH*0.32f),bu0+std::min(pierL,0.72f),y1-tw*0.6f,bw,bd);
                            if(col+1==cols&&pierR>=0.34f)
                                fw.beam(m,timberMat,bu1,y1-tw-std::min(0.95f,storeyH*0.32f),bu1-std::min(pierR,0.72f),y1-tw*0.6f,bw,bd);
                        }
                    }
                }
            }
        }
        // Continuous vertical structural pilasters (e.g. modern commercial & classical facades).
        if(st.facade.pilasters&&!isLod3&&effSystem!=StructuralSystem::RcFrame&&effSystem!=StructuralSystem::SteelFrame){
            const int pMat=st.facade.pilasterMaterial>=0?st.facade.pilasterMaterial:frame;
            const float pw=st.facade.pilasterWidth,pd=st.facade.pilasterDepth;
            for(int side=0;side<4;++side){
                const ArchWall fw{side,W,D,0.f};
                const float sp=fw.span();
                const int cols=std::clamp(int(sp/k.facadeBay),1,24);
                for(int col=0;col<=cols;++col){
                    const float pu=sp*float(col)/float(cols);
                    const float p0=(col==0)?-pd*0.5f:((col==cols)?sp-pw*0.6f:pu-pw*0.5f);
                    const float p1=(col==0)?pw*0.6f:((col==cols)?sp+pd*0.5f:pu+pw*0.5f);
                    const float startY=(side==0&&k.doors&&nearDoor(p0,p1,0.45f))?(base+storeyH):base;
                    if(wallTop-startY>0.3f)fw.box(m,pMat,p0,startY,-0.02f,p1,wallTop,pd);
                }
            }
        }
        // Stepped stone wall buttresses (e.g. stone halls, churches, fortifications).
        if(useButtresses&&groundInset<=0.01f&&!isLod3){
            const float bw=st.facade.buttressWidth,bo=st.facade.buttressOut;
            const float hMid=base+Hh*0.44f,hTop=base+Hh*0.82f;
            for(int side=1;side<4;++side){
                const ArchWall fw{side,W,D,0.f};
                const float sp=fw.span();
                const int cols=std::clamp(int(sp/k.facadeBay),2,12);
                for(int col=1;col<cols;++col){
                    const float c=sp*float(col)/float(cols);
                    const float hw=bw*0.5f;
                    fw.box(m,buttressMat,c-hw,base,-0.04f,c+hw,hMid,bo);
                    // Weathered sloped mid-cap.
                    m.prism(buttressMat,
                        {fw.pt(c-hw,hMid,-0.02f),fw.pt(c-hw,hMid,bo),fw.pt(c-hw,hMid+0.34f,bo*0.52f),fw.pt(c-hw,hMid+0.34f,-0.02f)},
                        {fw.pt(c+hw,hMid,-0.02f),fw.pt(c+hw,hMid,bo),fw.pt(c+hw,hMid+0.34f,bo*0.52f),fw.pt(c+hw,hMid+0.34f,-0.02f)});
                    if(hTop>hMid+0.6f){
                        fw.box(m,buttressMat,c-hw*0.86f,hMid+0.34f,-0.04f,c+hw*0.86f,hTop-0.36f,bo*0.52f);
                        m.prism(buttressMat,
                            {fw.pt(c-hw*0.86f,hTop-0.36f,-0.02f),fw.pt(c-hw*0.86f,hTop-0.36f,bo*0.52f),fw.pt(c-hw*0.86f,hTop,0.03f),fw.pt(c-hw*0.86f,hTop,-0.02f)},
                            {fw.pt(c+hw*0.86f,hTop-0.36f,-0.02f),fw.pt(c+hw*0.86f,hTop-0.36f,bo*0.52f),fw.pt(c+hw*0.86f,hTop,0.03f),fw.pt(c+hw*0.86f,hTop,-0.02f)});
                    }
                }
            }
        }
        // Track window & front-door holes per wall so STRATA 3D stone courses,
        // corrugated steel ribs and overlapping scrap sheets never cover openings.
        std::array<std::vector<std::array<float,4>>,4> wallHoles;
        for(const auto& sp:doorSpans){
            const float dhEst=std::min(k.doorHeight*(k.height.lo+k.height.hi)*0.5f,Hh-0.8f);
            wallHoles[0].push_back({sp.first-0.38f,sp.second+0.38f,base,base+dhEst+0.45f});
        }
        const bool isPgsGrid=(effSystem==StructuralSystem::RcFrame||effSystem==StructuralSystem::SteelFrame);
        // Actual façade rhythm: glazing / deep trim on the four faces (skipped on Lod3 silhouette).
        if(!isLod3)for(int row=0;row<rows;++row){
            const float rowBot=base+row*storeyH,rowTop=rowBot+storeyH;
            const float y=(rowBot+rowTop)*0.5f;
            const float h=std::min(storeyH*(v2Windows?0.50f:0.55f),2.4f);
            const float rInset=(row==0)?groundInset:0.f;
            for(int side=0;side<4;++side){
                // Legacy shutter portals skip the whole front ground floor;
                // architectural portals allow flanking ground-floor windows.
                if(side==0&&row==0&&k.doors&&effPortal==PortalKind::Shutter)continue;
                // Recessed RC-frame ground colonnade already exposes a full-height glass lobby behind freestanding columns!
                if(rcColonnade&&row==0)continue;
                // Renaissance curved diagrid facade replaces flat upper front curtain-wall windows cleanly!
                if(effDiagrid&&side==0&&row>0)continue;
                // Steel-frame industrial halls place clerestory ribbon glazing high up (not low rows on sides).
                if(effSystem==StructuralSystem::SteelFrame&&rows>=2&&row==0&&side!=0)continue;
                const ArchWall fw{side,W,D,rInset};
                const float span=fw.span(),uMin=rInset,uMax=span-rInset;
                const float usable=uMax-uMin;
                int cols=std::clamp(int(usable/k.facadeBay),1,24);
                if(isPgsGrid){
                    cols=pgsColumnGrid(usable,eng.columnGridMin,eng.columnGridMax).first;
                }
                const float bayW=usable/float(cols);
                for(int col=0;col<cols;++col){
                    const float centre=uMin+(col+.5f)*bayW;
                    const float maxW=(effSystem==StructuralSystem::RcFrame)?(bayW*0.90f):(isPgsGrid?(bayW*0.84f):(k.body==StructureBody::Spire?.8f:4.2f));
                    const float w=std::min(bayW*k.glazingFraction,maxW);
                    const float a=centre-w*.5f,b=centre+w*.5f;
                    const float y0=(effSystem==StructuralSystem::SteelFrame)?(rowBot+storeyH*0.52f):
                                   (effSystem==StructuralSystem::RcFrame?(rowBot+0.16f):(y-h*.5f));
                    const float y1=(effSystem==StructuralSystem::SteelFrame)?(rowTop-storeyH*0.14f):
                                   (effSystem==StructuralSystem::RcFrame?(rowTop-0.32f):(y+h*.5f));
                    if(side==0&&row==0&&k.doors&&nearDoor(a-0.35f,b+0.35f,0.85f))continue;
                    if(effSystem==StructuralSystem::ScrapFrame&&detailU()<0.38f)continue;
                    wallHoles[size_t(side)].push_back({a-0.18f,b+0.18f,y0-0.18f,y1+0.26f});
                    if(!v2Windows||isLod2){
                        auto panel=[&](int mat,float lo,float hi,float bottom,float upper,float inset,float proud){
                            switch(side){
                              case 0:m.box(mat,lo,bottom,-proud,hi,upper,inset);break;
                              case 1:m.box(mat,W-inset,bottom,lo,W+proud,upper,hi);break;
                              case 2:m.box(mat,lo,bottom,D-inset,hi,upper,D+proud);break;
                              default:m.box(mat,-proud,bottom,lo,inset,upper,hi);break;
                            }
                        };
                        const int paneMat=v2Windows?pickWindowGlass(row,side,col,cols):glass;
                        panel(frame,a-.09f,b+.09f,y0-.09f,y1+.09f,.04f,.10f);
                        panel(paneMat,a,b,y0,y1,.02f,.12f);
                    }else{
                        const int paneMat=pickWindowGlass(row,side,col,cols);
                        const float bayMin=std::max(uMin+0.08f,uMin+col*bayW+0.04f);
                        const float bayMax=std::min(uMax-0.08f,uMin+(col+1)*bayW-0.04f);
                        const int mCols=(effSystem==StructuralSystem::SteelFrame)?std::max(3,st.window.mullionCols):st.window.mullionCols;
                        addRecessedWindow(m,fw,frame,sm.dark,paneMat,shutterMat,timberMat,
                                          a,b,y0,y1,rowTop,st.window.width,st.window.depth,
                                          st.window.sillDepth,st.window.lintelHeight,
                                          mCols,st.window.mullionRows,
                                          winArch,useShutters,bayMin,bayMax,detail);
                        // Spider-glazing 4-arm brackets at curtain-wall pane intersections.
                        if(eng.spiderGlazing&&!isLod1){
                            const int sc=std::max(2,mCols),sr=std::max(2,st.window.mullionRows);
                            for(int ci=1;ci<sc;++ci)for(int ri=1;ri<sr;++ri)
                                addSpiderBracket(m,fw,engSecMat,a+(b-a)*float(ci)/float(sc),y0+(y1-y0)*float(ri)/float(sr),0.045f,isStrata);
                        }
                        // Boarded / barred salvage window grates for scrap-frame shacks.
                        if(effSystem==StructuralSystem::ScrapFrame){
                            fw.beam(m,engFrameMat,a-0.05f,y0+0.12f,b+0.05f,y1-0.18f,0.08f,0.12f);
                            fw.beam(m,engSecMat,a-0.05f,y1-0.14f,b+0.05f,y0+0.16f,0.06f,0.13f);
                        }
                    }
                }
            }
        }
        // --- ARCHON Structural Systems: RcFrame, SteelFrame, ScrapFrame ---
        if(effSystem==StructuralSystem::RcFrame&&!isLod3){
            // Monolithic reinforced-concrete frame: real ARCHON 5.0-6.5m column grid,
            // exposed freestanding ground-floor pilotis colonnade, deep L/10 transfer girder,
            // crisp vertical structural exo-columns, cantilevered glass-railed sky-terraces.
            const float colW=std::clamp(eng.columnBaseSize+float(std::max(0,rows-1))*0.045f,0.36f,0.92f);
            const float colD=colW*0.56f;
            const int colSides=isStrata?std::clamp(int(std::round(20.f*strataScale)),12,36):(isLod2?8:14);
            const float colOff=colW*0.58f;
            auto addPilotisColumn=[&](float px,float pz,float beamH){
                m.cylinder(engFrameMat,{px,base,pz},1,colW*0.46f,storeyH-beamH+0.04f,colSides);
                // Bronze architectural base collar + flared rectangular RC capital under transfer girder.
                m.cylinder(engSecMat,{px,base,pz},1,colW*0.54f,0.16f,colSides);
                m.box(engFrameMat,px-colW*0.56f,base+storeyH-beamH-0.14f,pz-colW*0.56f,
                      px+colW*0.56f,base+storeyH,pz+colW*0.56f);
                if(isStrata){
                    m.cylinder(engSecMat,{px,base+storeyH-beamH-0.18f,pz},1,colW*0.50f,0.06f,colSides);
                }
            };
            const float refSpan=std::max(pgsColumnGrid(W,eng.columnGridMin,eng.columnGridMax).second,
                                         pgsColumnGrid(D,eng.columnGridMin,eng.columnGridMax).second);
            const float refBeamH=std::clamp(refSpan/std::max(4.f,eng.beamSpanRatio),0.40f,1.25f);
            if(rcColonnade){
                // Place the 4 corner pilotis columns once cleanly so adjacent faces never double-stack them.
                addPilotisColumn(colOff,colOff,refBeamH);
                addPilotisColumn(W-colOff,colOff,refBeamH);
                addPilotisColumn(W-colOff,D-colOff,refBeamH);
                addPilotisColumn(colOff,D-colOff,refBeamH);
            }
            for(int side=0;side<4;++side){
                const ArchWall fw{side,W,D,0.f};
                const float sp=fw.span();
                const auto [bays,bayL]=pgsColumnGrid(sp,eng.columnGridMin,eng.columnGridMax);
                const float beamH=std::clamp(bayL/std::max(4.f,eng.beamSpanRatio),0.40f,1.25f);
                // Strictly vertically aligned RC columns from foundation to roof.
                for(int col=0;col<=bays;++col){
                    const float pu=sp*float(col)/float(bays);
                    const float c0=(col==0)?-colD*0.55f:((col==bays)?sp-colW*0.65f:pu-colW*0.5f);
                    const float c1=(col==0)?colW*0.65f:((col==bays)?sp+colD*0.55f:pu+colW*0.5f);
                    if(rcColonnade){
                        // Intermediate freestanding cylindrical concrete pilotis columns along the perimeter.
                        if(col>0&&col<bays){
                            if(!(side==0&&k.doors&&nearDoor(pu-colW,pu+colW,0.45f))){
                                const P3 colPos=fw.pt(pu,base,-colOff);
                                addPilotisColumn(colPos[0],colPos[2],beamH);
                            }
                        }
                        // Crisp vertical structural RC exo-columns on upper storeys aligned over the pilotis!
                        if(wallTop-(base+storeyH)>0.3f){
                            fw.box(m,engFrameMat,c0,base+storeyH,-0.02f,c1,wallTop,colD);
                            if(isStrata)fw.box(m,engSecMat,c0+0.04f,base+storeyH,colD-0.02f,c1-0.04f,wallTop,colD+0.04f);
                        }
                    }else{
                        const float startY=(side==0&&k.doors&&nearDoor(c0,c1,0.35f))?(base+storeyH):base;
                        if(wallTop-startY>0.3f)fw.box(m,engFrameMat,c0,startY,-0.02f,c1,wallTop,colD);
                    }
                }
                // Deep RC transfer girder at 1st floor (h = L/10!) and thin airy floor-slab brows above.
                for(int r=1;r<=rows;++r){
                    const float yTop=base+storeyH*float(r);
                    const float hBeam=(r==1)?beamH:0.24f;
                    const float yBot=std::max(base+0.2f,yTop-hBeam);
                    const float browOut=(r==1)?(colD*1.12f):(colD*1.28f);
                    fw.box(m,engFrameMat,-colD*0.55f,yBot,-0.02f,sp+colD*0.55f,yTop,browOut);
                    // Slim anodized bronze drip fascia along each floor slab brow.
                    if(!isLod2){
                        fw.box(m,engSecMat,-colD*0.55f,yTop-0.06f,browOut-0.02f,sp+colD*0.55f,yTop+0.02f,browOut+0.045f);
                        if(r==1)fw.box(m,engSecMat,-colD*0.55f,yBot-0.04f,browOut-0.04f,sp+colD*0.55f,yBot+0.02f,browOut+0.02f);
                    }
                }
                // STRATA subtle architectural bronze vertical mullion fins + transom shadow-rails scaled by targetTriangles!
                if(isStrata&&rcColonnade){
                    const int mulDiv=std::clamp(int(std::round(float(std::max(3,st.window.mullionCols))*strataScale)),3,14);
                    for(int b=0;b<bays;++b){
                        const float bu0=sp*float(b)/float(bays),bu1=sp*float(b+1)/float(bays);
                        for(int mi=1;mi<mulDiv;++mi){
                            const float fu=bu0+(bu1-bu0)*float(mi)/float(mulDiv);
                            fw.box(m,engSecMat,fu-0.024f,base+storeyH,0.04f,fu+0.024f,wallTop,0.15f);
                        }
                        if(strataScale>0.85f){
                            // Fine horizontal curtain-wall glass clamping transoms & rosette bolts per floor.
                            const int hDiv=std::clamp(int(std::round(2.f*strataScale)),2,8);
                            for(int r=1;r<rows;++r){
                                const float ry0=base+storeyH*float(r)+0.16f,ry1=base+storeyH*float(r+1)-0.32f;
                                for(int hi=1;hi<hDiv;++hi){
                                    const float fy=ry0+(ry1-ry0)*float(hi)/float(hDiv);
                                    fw.box(m,engSecMat,bu0+colW*0.5f,fy-0.018f,0.04f,bu1-colW*0.5f,fy+0.018f,0.11f);
                                    for(int mi=1;mi<mulDiv;++mi){
                                        const float fu=bu0+(bu1-bu0)*float(mi)/float(mulDiv);
                                        fw.box(m,engFrameMat,fu-0.032f,fy-0.032f,0.09f,fu+0.032f,fy+0.032f,0.165f);
                                    }
                                }
                            }
                        }
                    }
                }
            }
            // Sculptural cantilevered RC sky-terrace deck with transparent glass balustrade & bronze handrail.
            if(effCantilever>0.05f&&rows>=2&&!effDiagrid){
                const float cOut=std::min(effCantilever,1.35f);
                const int terraceRow=(rows>=4)?(rows-2):1;
                const float ySlab=base+storeyH*float(terraceRow);
                const float sT=0.28f;
                m.box(engFrameMat,-cOut,ySlab-sT,-cOut,W+cOut,ySlab+0.04f,D+cOut);
                m.box(engSecMat,-cOut-0.02f,ySlab-sT,-cOut-0.02f,W+cOut+0.02f,ySlab-sT+0.07f,D+cOut+0.02f);
                if(!isLod2){
                    const float railH=1.10f;
                    m.box(glass,-cOut+0.04f,ySlab+0.04f,-cOut+0.04f,W+cOut-0.04f,ySlab+railH,-cOut+0.09f);
                    m.box(glass,-cOut+0.04f,ySlab+0.04f,D+cOut-0.09f,W+cOut-0.04f,ySlab+railH,D+cOut-0.04f);
                    m.box(glass,-cOut+0.04f,ySlab+0.04f,-cOut+0.09f,-cOut+0.09f,ySlab+railH,D+cOut-0.09f);
                    m.box(glass,W+cOut-0.09f,ySlab+0.04f,-cOut+0.09f,W+cOut-0.04f,ySlab+railH,D+cOut-0.09f);
                    m.box(engSecMat,-cOut+0.02f,ySlab+railH,-cOut+0.02f,W+cOut-0.02f,ySlab+railH+0.06f,-cOut+0.11f);
                    m.box(engSecMat,-cOut+0.02f,ySlab+railH,D+cOut-0.11f,W+cOut-0.02f,ySlab+railH+0.06f,D+cOut-0.02f);
                    m.box(engSecMat,-cOut+0.02f,ySlab+railH,-cOut+0.02f,-cOut+0.11f,ySlab+railH+0.06f,D+cOut-0.02f);
                    m.box(engSecMat,W+cOut-0.11f,ySlab+railH,-cOut+0.02f,W+cOut-0.02f,ySlab+railH+0.06f,D+cOut-0.02f);
                    // Vertical balustrade stanchion posts along cantilevered edge.
                    const int nPostsX=std::max(3,int(std::round((W+2*cOut)/1.8f)));
                    const int nPostsZ=std::max(3,int(std::round((D+2*cOut)/1.8f)));
                    for(int pi=0;pi<=nPostsX;++pi){
                        const float px=-cOut+0.06f+(W+2*cOut-0.12f)*float(pi)/float(nPostsX);
                        m.box(engSecMat,px-0.03f,ySlab+0.04f,-cOut+0.03f,px+0.03f,ySlab+railH,-cOut+0.10f);
                        m.box(engSecMat,px-0.03f,ySlab+0.04f,D+cOut-0.10f,px+0.03f,ySlab+railH,D+cOut-0.03f);
                    }
                    for(int pi=1;pi<nPostsZ;++pi){
                        const float pz=-cOut+0.06f+(D+2*cOut-0.12f)*float(pi)/float(nPostsZ);
                        m.box(engSecMat,-cOut+0.03f,ySlab+0.04f,pz-0.03f,-cOut+0.10f,ySlab+railH,pz+0.03f);
                        m.box(engSecMat,W+cOut-0.10f,ySlab+0.04f,pz-0.03f,W+cOut-0.03f,ySlab+railH,pz+0.03f);
                    }
                }
            }
            if(effDiagrid&&!isLod3){
                buildingDiagrid::CurvedFacadeBuilder{m,engFrameMat,glass,engSecMat,sm.dark,W,base,wallTop,storeyH,rows,isStrata,isLod2}.build();
            }
        }else if(effSystem==StructuralSystem::SteelFrame&&!isLod3){
            // Industrial steel frame: real 3D I-beam columns on 5.5-6.5m ARCHON grid,
            // steel girts (L/12), vertical X-bracing in end bays, corrugated sheet cladding.
            const float colW=std::clamp(eng.columnBaseSize+float(std::max(0,rows-1))*0.04f,0.26f,0.68f);
            const float colD=colW*0.72f;
            for(int side=0;side<4;++side){
                const ArchWall fw{side,W,D,0.f};
                const float sp=fw.span();
                const auto [bays,bayL]=pgsColumnGrid(sp,eng.columnGridMin,eng.columnGridMax);
                const float girtH=std::clamp(bayL/std::max(6.f,eng.beamSpanRatio),0.18f,0.75f);
                // 3D I-beam columns + bolted baseplates.
                for(int col=0;col<=bays;++col){
                    const float pu=(col==0)?colW*0.5f:((col==bays)?sp-colW*0.5f:sp*float(col)/float(bays));
                    if(side==0&&k.doors&&nearDoor(pu-colW,pu+colW,0.40f))continue;
                    addIBeamColumn(m,fw,engFrameMat,engSecMat,pu,base,wallTop,colW,colD,isStrata);
                }
                // Eave steel girder & mid-height wall girt.
                fw.box(m,engFrameMat,-0.04f,wallTop-girtH,-0.02f,sp+0.04f,wallTop,colD*0.75f);
                if(Hh>=4.8f&&side!=0)
                    fw.box(m,engSecMat,0.f,base+Hh*0.46f,-0.02f,sp,base+Hh*0.46f+girtH*0.55f,colD*0.45f);
                // Vertical steel X-bracing (связи жёсткости) in end structural bays of side walls.
                if(eng.crossBracing&&!isLod2&&bays>=2&&(side==1||side==3)){
                    for(int bc:{0,bays-1}){
                        const float uA=sp*float(bc)/float(bays)+colW*0.55f;
                        const float uB=sp*float(bc+1)/float(bays)-colW*0.55f;
                        if(uB-uA<1.2f)continue;
                        const float yHi=base+Hh*0.46f;
                        fw.beam(m,engSecMat,uA,base+0.15f,uB,yHi,0.11f,colD*0.55f);
                        fw.beam(m,engSecMat,uB,base+0.15f,uA,yHi,0.11f,colD*0.55f);
                        if(isStrata)fw.box(m,engFrameMat,(uA+uB)*0.5f-0.16f,(base+0.15f+yHi)*0.5f-0.16f,0.f,(uA+uB)*0.5f+0.16f,(base+0.15f+yHi)*0.5f+0.16f,colD*0.62f);
                    }
                }
                // Corrugated steel sheet cladding (3D П-profile in STRATA, accent ribs in Standard).
                if(eng.corrugatedCladding&&!isLod2)
                    addCorrugatedRibs(m,fw,engCladMat,0.12f,sp-0.12f,base+0.06f,wallTop-girtH-0.04f,0.01f,isStrata,wallHoles[size_t(side)],strataScale);
            }
        }else if(effSystem==StructuralSystem::ScrapFrame&&!isLod3){
            // Improvised wasteland shack: exposed salvage timber/pipe framing + overlapping tilted corrugated sheets!
            Random scrapRng(seed,0x5c2a9f1u);
            const std::array<int,4> scrapMats{
                wallMat,
                engCladMat>=0?engCladMat:wallMat,
                sm.plate>=0?sm.plate:wallMat,
                st.facade.groundMaterial>=0?st.facade.groundMaterial:engFrameMat
            };
            const float irreg=std::clamp(eng.scrapIrregularity>0.f?eng.scrapIrregularity:0.65f,0.1f,1.f);
            for(int side=0;side<4;++side){
                const ArchWall fw{side,W,D,0.f};
                addScrapWallCladding(m,fw,scrapMats,engFrameMat,0.05f,fw.span()-0.05f,base+0.02f,wallTop-0.02f,
                                     wallHoles[size_t(side)],irreg,isStrata,isLod2,scrapRng,strataScale);
            }
        }
        // STRATA high-poly 3D stone masonry courses on stone walls (medieval houses, halls, watchtowers).
        if(isStrata&&effSystem!=StructuralSystem::RcFrame&&effSystem!=StructuralSystem::SteelFrame&&effSystem!=StructuralSystem::ScrapFrame){
            const bool groundIsStone=(groundMat>=0&&size_t(groundMat)<st.materials.size()&&st.materials[size_t(groundMat)].surfacePattern=="stone");
            const bool upperIsStone=(wallMat>=0&&size_t(wallMat)<st.materials.size()&&st.materials[size_t(wallMat)].surfacePattern=="stone");
            if(groundIsStone){
                const float stoneTop=(upperIsStone||rows==1)?wallTop:(base+storeyH);
                const float sInset=(upperIsStone||rows==1)?0.f:groundInset;
                for(int side=0;side<4;++side){
                    const ArchWall sw{side,W,D,sInset};
                    addStrataStoneCourses(m,sw,groundMat,sInset+0.04f,sw.span()-sInset-0.04f,base+0.02f,stoneTop-0.02f,wallHoles[size_t(side)],seed,strataScale);
                }
            }
        }
        // Whole-body stringcourses between storeys (skipped when timber framing,
        // jetty bressummer beams or ARCHON structural girders already articulate floors).
        const float bandH=std::clamp(k.facadeStorey*.035f,.07f,.22f);
        const float bandOut=std::clamp(k.facadeBay*.025f,.04f,.18f);
        if(!isLod3&&!useTimber&&groundInset<=0.01f&&effSystem!=StructuralSystem::RcFrame&&effSystem!=StructuralSystem::SteelFrame&&effSystem!=StructuralSystem::ScrapFrame){
            for(int row=1;row<rows;++row){
                const float y=base+Hh*row/rows;
                const int material=st.band.material>=0?st.band.material:frame;
                if(!k.doors||y>base+std::min(k.doorHeight*(k.height.lo+k.height.hi)*.5f,Hh-.8f)+.5f)
                    m.box(material,0,y-bandH,-bandOut,W,y+bandH,.045f);
                m.box(material,0,y-bandH,D-.045f,W,y+bandH,D+bandOut);
                m.box(material,-bandOut,y-bandH,0,.045f,y+bandH,D);
                m.box(material,W-.045f,y-bandH,0,W+bandOut,y+bandH,D);
            }
        }
        // Eave cornice molding around wallTop (when configured and not replaced by battlements).
        if(st.facade.corniceMaterial>=0&&!useBattlements){
            const float ch=st.facade.corniceHeight,co=st.facade.corniceOut;
            m.box(st.facade.corniceMaterial,-co*0.5f,wallTop-ch,-co*0.5f,W+co*0.5f,wallTop-ch*0.45f,D+co*0.5f);
            m.box(st.facade.corniceMaterial,-co,wallTop-ch*0.45f,-co,W+co,wallTop+0.02f,D+co);
        }
        auto tier=[&](float x,float z,float w,float d,float y,float h,int mat){
            m.box(mat,x,y,z,x+w,y+h,z+d);addBox(x,y,z,x+w,y+h,z+d);
        };
        auto roofPrism=[&](float x,float z,float w,float d,float y,float h,float inset){
            m.prism(roof,cutRect(x,z,x+w,z+d,0,y),
                cutRect(x+w*inset,z+d*inset,x+w*(1-inset),z+d*(1-inset),0,y+h));
            addBox(x,y,z,x+w,y+h,z+d);
        };
        auto addChimneyStack=[&](float chX,float chZ,float baseY,float topY){
            const float chW=0.96f,chD=0.96f;
            const float x0=chX-chW*0.5f,x1=chX+chW*0.5f,z0=chZ-chD*0.5f,z1=chZ+chD*0.5f;
            // Full continuous masonry chimney flue running from ground floor (base) all the way above roof!
            const float shaftBot=std::min(baseY,base);
            m.box(chimneyMat,x0,shaftBot,z0,x1,topY,z1);
            // Ground-floor fireplace / hearth breast inside floor 0 so interior inspection sees real masonry!
            if(!isLod2&&!isLod3){
                m.box(chimneyMat,x0-0.22f,base,z0-0.18f,x1+0.22f,std::min(base+1.45f,wallTop-0.3f),z1+0.18f);
                m.box(sm.dark,chX-0.34f,base+0.14f,z0-0.20f,chX+0.34f,base+0.92f,z0-0.06f);
            }
            // Stepped brick/stone corbelled crown.
            m.box(chimneyMat,x0-0.08f,topY-0.24f,z0-0.08f,x1+0.08f,topY-0.10f,z1+0.08f);
            m.box(chimneyMat,x0-0.14f,topY-0.10f,z0-0.14f,x1+0.14f,topY+0.05f,z1+0.14f);
            m.box(sm.dark,x0+0.08f,topY+0.03f,z0+0.08f,x1-0.08f,topY+0.08f,z1-0.08f);
            // Twin terracotta/stone chimney pots.
            const float potH=0.32f,potR=0.14f;
            m.cylinder(chimneyMat,{chX-0.20f,topY+0.05f,chZ},1,potR,potH,8);
            m.cylinder(chimneyMat,{chX+0.20f,topY+0.05f,chZ},1,potR,potH,8);
            m.cylinder(sm.dark,{chX-0.20f,topY+0.05f+potH-0.04f,chZ},1,potR*1.18f,0.05f,8);
            m.cylinder(sm.dark,{chX+0.20f,topY+0.05f+potH-0.04f,chZ},1,potR*1.18f,0.05f,8);
        };
        const float cx=W*.5f,cz=D*.5f;
        const float scale=std::min(W,D);
        float rise=std::clamp(Hh*.45f*k.profileRoofScale,.8f,scale*.8f);
        const float eave=st.roofStyle.eaveOverhang;
        const float gableO=st.roofStyle.gableOverhang;
        const float rThick=st.roofStyle.thickness;
        const bool v2Roof=eave>0.f||gableO>0.f||st.roofStyle.bargeboard||st.roofStyle.ridgeBeam||
                          st.roofStyle.rafterTails||st.roofStyle.gableTimber||useChimney||useDormers||
                          useBattlements||useParapet;
        switch(k.body){
          case StructureBody::Gable:{
            if(!v2Roof){
                const float high=wallTop+rise;
                std::vector<P3> a={{0,wallTop,0},{W,wallTop,0},{cx,high,0}};
                auto b=a;for(auto& p:b)p[2]=D;
                m.prism(roof,a,b);addBox(0,wallTop,0,W,high,D);
                return {cx,cz,cx,cz,high};
            }
            const float slopeLen=std::hypot(cx,rise);
            const float thV=rThick*slopeLen/std::max(cx,0.5f);
            const float eaveDrop=eave*(rise/std::max(cx,0.5f));
            const float ridgeTop=wallTop+rise+thV;
            const float z0=-gableO,z1=D+gableO;
            // Solid triangular gable attic wall infill in wall/gable material.
            m.prism(gableMat,{{0,wallTop,0},{W,wallTop,0},{cx,wallTop+rise,0}},
                    {{0,wallTop,D},{W,wallTop,D},{cx,wallTop+rise,D}});
            // Half-timbering, industrial steel roof truss & attic window on both triangular gables.
            const bool doSteelTruss=(effSystem==StructuralSystem::SteelFrame||eng.exposedTrusses)&&!isLod3;
            const bool doGableTimber=(k.timberFrame==0||doSteelTruss||isLod3)?false:(st.roofStyle.gableTimber||useTimber);
            if(doSteelTruss){
                addGableSteelTruss(m,engFrameMat,engSecMat,W,0.f,wallTop,rise,{0,0,-1},isStrata,isLod2);
                addGableSteelTruss(m,engFrameMat,engSecMat,W,D,wallTop,rise,{0,0,1},isStrata,isLod2);
            }else if(doGableTimber||(rise>=2.0f&&W>=6.f&&v2Windows&&!isLod2&&!isLod3)){
                const float tw=st.facade.timberWidth*0.92f,td=st.facade.timberDepth;
                for(int gzSide=0;gzSide<2;++gzSide){
                    const float gz=gzSide==0?0.f:D;
                    const P3 gn=gzSide==0?P3{0,0,-1}:P3{0,0,1};
                    if(doGableTimber){
                        // Horizontal tie-beam, vertical king-post, collar beam and diagonal struts.
                        addBeam3D(m,roofTrimMat,{0,wallTop+tw*0.4f,gz},{W,wallTop+tw*0.4f,gz},gn,tw,td);
                        addBeam3D(m,roofTrimMat,{cx,wallTop,gz},{cx,wallTop+rise-0.10f,gz},gn,tw,td);
                        const float cy=wallTop+rise*0.54f,cHalf=cx*(1.f-0.54f);
                        if(cHalf>0.5f&&!isLod2){
                            addBeam3D(m,roofTrimMat,{cx-cHalf,cy,gz},{cx+cHalf,cy,gz},gn,tw*0.85f,td);
                            addBeam3D(m,roofTrimMat,{cx,wallTop+tw*0.5f,gz},{cx-cHalf*0.88f,cy,gz},gn,tw*0.75f,td*0.9f);
                            addBeam3D(m,roofTrimMat,{cx,wallTop+tw*0.5f,gz},{cx+cHalf*0.88f,cy,gz},gn,tw*0.75f,td*0.9f);
                        }
                    }
                    // Small centered attic window below collar beam.
                    if(rise>=2.0f&&W>=6.f&&!isLod2){
                        const ArchWall gw{gzSide==0?0:2,W,D,0.f};
                        const float aw=std::min(1.1f,W*0.11f),ah=std::min(1.15f,rise*0.36f);
                        const float ay0=wallTop+0.42f;
                        const int gMat=pickWindowGlass(rows,gzSide==0?0:2,0,1);
                        addRecessedWindow(m,gw,frame,sm.dark,gMat,shutterMat,roofTrimMat,
                                          cx-aw*0.5f,cx+aw*0.5f,ay0,ay0+ah,wallTop+rise-0.25f,
                                          0.09f,0.14f,0.06f,0.10f,2,2,winArch,false,0.5f,W-0.5f,detail);
                    }
                }
            }
            // Thick pitched left & right roof slabs meeting cleanly at ridge miter.
            std::vector<P3> lA{{-eave,wallTop-eaveDrop,z0},{-eave,wallTop-eaveDrop+thV,z0},{cx,ridgeTop,z0},{cx,wallTop+rise,z0}};
            auto lB=lA;for(auto& p:lB)p[2]=z1;
            m.prism(roof,lA,lB);
            std::vector<P3> rA{{cx,wallTop+rise,z0},{cx,ridgeTop,z0},{W+eave,wallTop-eaveDrop+thV,z0},{W+eave,wallTop-eaveDrop,z0}};
            auto rB=rA;for(auto& p:rB)p[2]=z1;
            m.prism(roof,rA,rB);
            // STRATA high-poly physical 3D roof tiles or 3D corrugated roof sheets!
            if(isStrata){
                const bool roofIsShingle=(roof>=0&&size_t(roof)<st.materials.size()&&st.materials[size_t(roof)].surfacePattern=="shingles");
                if(roofIsShingle){
                    addStrataRoofTiles(m,roof,-eave,wallTop-eaveDrop+thV,cx,ridgeTop,z0,z1,seed,strataScale);
                    addStrataRoofTiles(m,roof,W+eave,wallTop-eaveDrop+thV,cx,ridgeTop,z0,z1,seed^0x33u,strataScale);
                }else if(eng.corrugatedCladding||effSystem==StructuralSystem::SteelFrame||effSystem==StructuralSystem::ScrapFrame){
                    addStrataCorrugatedRoof(m,roof,-eave,wallTop-eaveDrop+thV,cx,ridgeTop,z0,z1,strataScale);
                    addStrataCorrugatedRoof(m,roof,W+eave,wallTop-eaveDrop+thV,cx,ridgeTop,z0,z1,strataScale);
                }
            }
            // Bargeboards along front/back rakes and timber eave fascia boards.
            if(st.roofStyle.bargeboard&&!isLod2&&!isLod3){
                const float bt=0.07f;
                for(float gz:{z0,z1}){
                    const float zn0=gz<0?gz-bt:gz-0.01f,zn1=gz<0?gz+0.01f:gz+bt;
                    std::vector<P3> blA{{-eave-0.02f,wallTop-eaveDrop-0.04f,zn0},{-eave-0.02f,wallTop-eaveDrop+thV+0.04f,zn0},{cx,ridgeTop+0.04f,zn0},{cx,wallTop+rise-0.04f,zn0}};
                    auto blB=blA;for(auto& p:blB)p[2]=zn1;
                    m.prism(roofTrimMat,blA,blB);
                    std::vector<P3> brA{{cx,wallTop+rise-0.04f,zn0},{cx,ridgeTop+0.04f,zn0},{W+eave+0.02f,wallTop-eaveDrop+thV+0.04f,zn0},{W+eave+0.02f,wallTop-eaveDrop-0.04f,zn0}};
                    auto brB=brA;for(auto& p:brB)p[2]=zn1;
                    m.prism(roofTrimMat,brA,brB);
                }
                m.box(roofTrimMat,-eave-0.04f,wallTop-eaveDrop-0.02f,z0, -eave+0.03f,wallTop-eaveDrop+thV+0.02f,z1);
                m.box(roofTrimMat,W+eave-0.03f,wallTop-eaveDrop-0.02f,z0, W+eave+0.04f,wallTop-eaveDrop+thV+0.02f,z1);
            }
            // Ridge beam + pointed front/back timber gable finials.
            float highestY=ridgeTop;
            if(st.roofStyle.ridgeBeam){
                const float rh=0.16f,rwHalf=0.14f;
                m.box(roofTrimMat,cx-rwHalf,ridgeTop-0.06f,z0-0.06f,cx+rwHalf,ridgeTop+rh,z1+0.06f);
                for(float gz:{z0-0.02f,z1+0.02f}){
                    m.prism(roofTrimMat,cutRect(cx-0.07f,gz-0.07f,cx+0.07f,gz+0.07f,0,ridgeTop+rh-0.02f),
                            cutRect(cx-0.015f,gz-0.015f,cx+0.015f,gz+0.015f,0,ridgeTop+rh+0.42f));
                }
                highestY=ridgeTop+rh+0.42f;
            }
            // Exposed sloped timber rafter tails spaced underneath left & right eaves.
            if(st.roofStyle.rafterTails&&eave>0.18f&&!isLod1&&!isLod2&&!isLod3){
                const int nRaft=std::max(3,int(std::round(D/0.95f))+1);
                for(int ri=0;ri<nRaft;++ri){
                    const float rz=0.25f+(D-0.50f)*float(ri)/float(std::max(1,nRaft-1));
                    const float rw=0.09f,rh=0.13f;
                    const float drop=eaveDrop*0.92f;
                    m.prism(roofTrimMat,
                        {{0.04f,wallTop-rh,rz-rw*0.5f},{0.04f,wallTop+0.02f,rz-rw*0.5f},{-eave+0.06f,wallTop-drop+0.02f,rz-rw*0.5f},{-eave+0.06f,wallTop-drop-rh,rz-rw*0.5f}},
                        {{0.04f,wallTop-rh,rz+rw*0.5f},{0.04f,wallTop+0.02f,rz+rw*0.5f},{-eave+0.06f,wallTop-drop+0.02f,rz+rw*0.5f},{-eave+0.06f,wallTop-drop-rh,rz+rw*0.5f}});
                    m.prism(roofTrimMat,
                        {{W-0.04f,wallTop-rh,rz-rw*0.5f},{W-0.04f,wallTop+0.02f,rz-rw*0.5f},{W+eave-0.06f,wallTop-drop+0.02f,rz-rw*0.5f},{W+eave-0.06f,wallTop-drop-rh,rz-rw*0.5f}},
                        {{W-0.04f,wallTop-rh,rz+rw*0.5f},{W-0.04f,wallTop+0.02f,rz+rw*0.5f},{W+eave-0.06f,wallTop-drop+0.02f,rz+rw*0.5f},{W+eave-0.06f,wallTop-drop-rh,rz+rw*0.5f}});
                }
            }
            // Gabled dormer windows projecting from left & right roof slopes (strictly below main ridge).
            if(useDormers&&!isLod2&&!isLod3&&D>=7.0f&&rise>=2.1f&&cx>=3.2f){
                const int dCount=(D>=13.5f)?2:1;
                const float dmW=std::min(1.65f,D*0.18f);
                const float dmH=std::min(1.45f,rise*0.36f);
                const float dmRise=dmW*0.42f;
                const float xFront=cx*0.24f;
                const float dmBaseY=wallTop+rise*0.24f;
                const float dmPeakY=dmBaseY+dmH+dmRise;
                if(dmPeakY<wallTop+rise-0.18f){
                    const float xBack=std::min(cx-0.10f,cx*((dmPeakY-wallTop)/rise)+0.20f);
                    for(int di=0;di<dCount;++di){
                        const float dzC=(dCount==1)?cz:(D*(di==0?0.30f:0.70f));
                        for(int dSide=0;dSide<2;++dSide){
                            const bool left=(dSide==0);
                            const float xf=left?xFront:(W-xFront);
                            const float xb=left?xBack:(W-xBack);
                            const float bx0=std::min(xf,xb),bx1=std::max(xf,xb);
                            const float bz0=dzC-dmW*0.5f,bz1=dzC+dmW*0.5f;
                            m.box(gableMat,bx0,dmBaseY-0.15f,bz0,bx1,dmBaseY+dmH,bz1);
                            // Dormer triangular front gable + overhanging mini-gable roof.
                            const float dOver=0.22f,dSideOver=0.18f,dSlab=0.12f;
                            const float rx0=left?(xf-dOver):(xb-0.10f);
                            const float rx1=left?(xb+0.10f):(xf+dOver);
                            const float dropZ=dSideOver*(dmRise/(dmW*0.5f));
                            m.prism(gableMat,{{bx0,dmBaseY+dmH,bz0},{bx0,dmBaseY+dmH,bz1},{bx0,dmPeakY,dzC}},
                                    {{bx1,dmBaseY+dmH,bz0},{bx1,dmBaseY+dmH,bz1},{bx1,dmPeakY,dzC}});
                            m.prism(roof,
                                {{rx0,dmBaseY+dmH-dropZ,bz0-dSideOver},{rx0,dmBaseY+dmH-dropZ+dSlab,bz0-dSideOver},{rx0,dmPeakY+dSlab,dzC},{rx0,dmPeakY,dzC}},
                                {{rx1,dmBaseY+dmH-dropZ,bz0-dSideOver},{rx1,dmBaseY+dmH-dropZ+dSlab,bz0-dSideOver},{rx1,dmPeakY+dSlab,dzC},{rx1,dmPeakY,dzC}});
                            m.prism(roof,
                                {{rx0,dmPeakY,dzC},{rx0,dmPeakY+dSlab,dzC},{rx0,dmBaseY+dmH-dropZ+dSlab,bz1+dSideOver},{rx0,dmBaseY+dmH-dropZ,bz1+dSideOver}},
                                {{rx1,dmPeakY,dzC},{rx1,dmPeakY+dSlab,dzC},{rx1,dmBaseY+dmH-dropZ+dSlab,bz1+dSideOver},{rx1,dmBaseY+dmH-dropZ,bz1+dSideOver}});
                            if(st.roofStyle.bargeboard){
                                const float bxTrim0=left?(rx0-0.04f):(rx1-0.02f),bxTrim1=left?(rx0+0.02f):(rx1+0.04f);
                                m.prism(roofTrimMat,
                                    {{bxTrim0,dmBaseY+dmH-dropZ-0.02f,bz0-dSideOver-0.02f},{bxTrim0,dmBaseY+dmH-dropZ+dSlab+0.02f,bz0-dSideOver-0.02f},{bxTrim0,dmPeakY+dSlab+0.02f,dzC},{bxTrim0,dmPeakY-0.02f,dzC}},
                                    {{bxTrim1,dmBaseY+dmH-dropZ-0.02f,bz0-dSideOver-0.02f},{bxTrim1,dmBaseY+dmH-dropZ+dSlab+0.02f,bz0-dSideOver-0.02f},{bxTrim1,dmPeakY+dSlab+0.02f,dzC},{bxTrim1,dmPeakY-0.02f,dzC}});
                                m.prism(roofTrimMat,
                                    {{bxTrim0,dmPeakY-0.02f,dzC},{bxTrim0,dmPeakY+dSlab+0.02f,dzC},{bxTrim0,dmBaseY+dmH-dropZ+dSlab+0.02f,bz1+dSideOver+0.02f},{bxTrim0,dmBaseY+dmH-dropZ-0.02f,bz1+dSideOver+0.02f}},
                                    {{bxTrim1,dmPeakY-0.02f,dzC},{bxTrim1,dmPeakY+dSlab+0.02f,dzC},{bxTrim1,dmBaseY+dmH-dropZ+dSlab+0.02f,bz1+dSideOver+0.02f},{bxTrim1,dmBaseY+dmH-dropZ-0.02f,bz1+dSideOver+0.02f}});
                            }
                            // Dormer front window (recessed with 2x2 mullions).
                            const ArchWall dwWall{left?3:1,W,D,xFront};
                            const float ww=dmW*0.54f,wh=dmH*0.64f;
                            const int gMat=pickWindowGlass(rows,left?3:1,di,dCount);
                            addRecessedWindow(m,dwWall,frame,sm.dark,gMat,shutterMat,roofTrimMat,
                                              dzC-ww*0.5f,dzC+ww*0.5f,dmBaseY+0.20f,dmBaseY+0.20f+wh,
                                              dmBaseY+dmH,0.08f,0.12f,0.06f,0.08f,2,2,WindowArch::None,false,bz0,bz1);
                        }
                    }
                }
            }
            // Brick/stone hearth chimney rising cleanly above the ridge.
            if(useChimney&&W>=5.f&&D>=5.f){
                const float chX=cx+std::min(cx*0.40f,cx-0.75f);
                const float chZ=std::clamp(D*0.74f,1.2f,D-1.2f);
                const float chTop=ridgeTop+0.88f;
                addChimneyStack(chX,chZ,wallTop-0.25f,chTop);
                highestY=std::max(highestY,chTop+0.37f);
            }
            addBox(0,wallTop,0,W,ridgeTop,D);
            return {cx,cz,cx,cz,highestY};}
          case StructureBody::Shed:{
            if(!v2Roof){
                const float high=wallTop+rise,low=wallTop+.12f;
                std::vector<P3> a={{0,wallTop,0},{W,wallTop,0},{W,low,0},{0,high,0}};
                auto b=a;for(auto& p:b)p[2]=D;
                m.prism(roof,a,b);addBox(0,wallTop,0,W,high,D);
                return {cx,cz,cx,cz,high};
            }
            const float lowY=wallTop+0.15f,highY=wallTop+rise;
            const float slope=(highY-lowY)/std::max(W,0.5f);
            const float thV=rThick*std::hypot(W,highY-lowY)/std::max(W,0.5f);
            const float z0=-gableO,z1=D+gableO;
            // Side infill wall wedge.
            m.prism(gableMat,{{0,wallTop,0},{W,wallTop,0},{W,lowY,0},{0,highY,0}},
                    {{0,wallTop,D},{W,wallTop,D},{W,lowY,D},{0,highY,D}});
            // Thick overhanging sloped shed roof slab.
            std::vector<P3> sA{{-eave,highY+eave*slope,z0},{-eave,highY+eave*slope+thV,z0},{W+eave,lowY-eave*slope+thV,z0},{W+eave,lowY-eave*slope,z0}};
            auto sB=sA;for(auto& p:sB)p[2]=z1;
            m.prism(roof,sA,sB);
            if(isStrata){
                const bool roofIsShingle=(roof>=0&&size_t(roof)<st.materials.size()&&st.materials[size_t(roof)].surfacePattern=="shingles");
                if(roofIsShingle)addStrataRoofTiles(m,roof,W+eave,lowY-eave*slope+thV,-eave,highY+eave*slope+thV,z0,z1,seed,strataScale);
                else if(eng.corrugatedCladding||effSystem==StructuralSystem::SteelFrame||effSystem==StructuralSystem::ScrapFrame)
                    addStrataCorrugatedRoof(m,roof,W+eave,lowY-eave*slope+thV,-eave,highY+eave*slope+thV,z0,z1,strataScale);
            }
            if(st.roofStyle.bargeboard&&!isLod2&&!isLod3){
                m.box(roofTrimMat,-eave-0.04f,highY+eave*slope-0.02f,z0,-eave+0.03f,highY+eave*slope+thV+0.02f,z1);
                m.box(roofTrimMat,W+eave-0.03f,lowY-eave*slope-0.02f,z0,W+eave+0.04f,lowY-eave*slope+thV+0.02f,z1);
            }
            float highestY=highY+eave*slope+thV;
            if(effSystem==StructuralSystem::ScrapFrame&&W>=4.f&&D>=4.f){
                // Salvaged iron stovepipe chimney (труба-буржуйка) connected all the way down to a floor-0 potbelly stove!
                const float chX=W*0.26f,chZ=D*0.70f,chH=1.55f;
                const float pipeY=highY-chX*slope+thV;
                const float stoveTop=base+0.92f;
                // Continuous vertical iron flue from stove top straight through roof to rain cap!
                m.cylinder(engSecMat,{chX,stoveTop,chZ},1,0.14f,pipeY+chH-stoveTop,isLod2||isLod3?6:10);
                // Cast-iron potbelly stove (буржуйка) on a steel fireproof hearth plate with solidly seated legs & firebox!
                if(!isLod2&&!isLod3){
                    m.box(engFrameMat,chX-0.54f,base,chZ-0.58f,chX+0.54f,base+0.03f,chZ+0.50f); // fireproof sheet-metal hearth
                    m.cylinder(engSecMat,{chX,base+0.18f,chZ},1,0.34f,0.76f,10);
                    m.cylinder(engFrameMat,{chX,base+0.90f,chZ},1,0.37f,0.06f,10);
                    m.box(sm.dark,chX-0.16f,base+0.34f,chZ-0.37f,chX+0.16f,base+0.68f,chZ-0.28f); // firebox door
                    m.box(engFrameMat,chX-0.20f,base+0.26f,chZ-0.44f,chX+0.20f,base+0.31f,chZ-0.31f); // ash lip
                    for(float lx:{-0.21f,0.21f})for(float lz:{-0.21f,0.21f})
                        m.box(engFrameMat,chX+lx-0.045f,base+0.025f,chZ+lz-0.045f,chX+lx+0.045f,base+0.25f,chZ+lz+0.045f);
                }
                m.cylinder(engSecMat,{chX,pipeY+chH-0.12f,chZ},1,0.22f,0.08f,isLod2||isLod3?6:10);
                m.prism(engFrameMat,cutRect(chX-0.30f,chZ-0.30f,chX+0.30f,chZ+0.30f,0.08f,pipeY+chH+0.12f),
                        cutRect(chX-0.05f,chZ-0.05f,chX+0.05f,chZ+0.05f,0,pipeY+chH+0.32f));
                highestY=std::max(highestY,pipeY+chH+0.32f);
            }else if(useChimney&&W>=5.f&&D>=5.f){
                const float chX=std::clamp(W*0.24f,1.0f,W-1.0f);
                const float chZ=std::clamp(D*0.72f,1.0f,D-1.0f);
                const float chTop=highestY+0.95f;
                addChimneyStack(chX,chZ,wallTop-0.25f,chTop);
                highestY=chTop+0.37f;
            }
            addBox(0,wallTop,0,W,highY+thV,D);
            return {cx,cz,cx,cz,highestY};}
          case StructureBody::Spire:
          case StructureBody::Pyramid:{
            rise=std::clamp(Hh*(k.body==StructureBody::Spire?.9f:.62f)*k.profileRoofScale,1.f,scale);
            if(useBattlements){
                // Fortified stone machicolation corbels + overhanging walkway + crenellated battlements.
                const float corbOut=0.34f,corbH=0.52f;
                for(int side=0;side<4;++side){
                    const ArchWall bw{side,W,D,0.f};
                    const float sp=bw.span();
                    const int nCorb=std::max(3,int(std::round(sp/1.15f)));
                    for(int ci=0;ci<nCorb;++ci){
                        const float cu=(float(ci)+0.5f)*sp/float(nCorb);
                        bw.box(m,groundMat,cu-0.14f,wallTop-corbH,-0.02f,cu+0.14f,wallTop-corbH*0.45f,corbOut*0.55f);
                        bw.box(m,groundMat,cu-0.16f,wallTop-corbH*0.45f,-0.02f,cu+0.16f,wallTop,corbOut);
                    }
                }
                const float deckTop=wallTop+0.24f;
                m.box(groundMat,-corbOut,wallTop,-corbOut,W+corbOut,deckTop,D+corbOut);
                // Continuous breastwork + alternating crenellated merlons with coping caps.
                const float pT=0.36f,breastTop=deckTop+0.46f,merlonTop=breastTop+0.68f;
                const float px0=-corbOut,px1=W+corbOut,pz0=-corbOut,pz1=D+corbOut;
                m.box(groundMat,px0,deckTop,pz0,px1,breastTop,pz0+pT);
                m.box(groundMat,px0,deckTop,pz1-pT,px1,breastTop,pz1);
                m.box(groundMat,px0,deckTop,pz0+pT,px0+pT,breastTop,pz1-pT);
                m.box(groundMat,px1-pT,deckTop,pz0+pT,px1,breastTop,pz1-pT);
                auto addMerlonRow=[&](bool alongX,float fixedPos,float uStart,float uEnd){
                    const float len=uEnd-uStart;
                    const int nM=std::max(3,int(std::round(len/1.55f)));
                    const float step=len/float(nM);
                    for(int mi=0;mi<nM;++mi){
                        const float m0=uStart+step*float(mi)+(mi==0?0.f:step*0.18f);
                        const float m1=uStart+step*float(mi+1)-(mi+1==nM?0.f:step*0.18f);
                        if(alongX){
                            m.box(groundMat,m0,breastTop,fixedPos,m1,merlonTop,fixedPos+pT);
                            m.box(quoinMat,m0-0.04f,merlonTop,fixedPos-0.04f,m1+0.04f,merlonTop+0.08f,fixedPos+pT+0.04f);
                        }else{
                            m.box(groundMat,fixedPos,breastTop,m0,fixedPos+pT,merlonTop,m1);
                            m.box(quoinMat,fixedPos-0.04f,merlonTop,m0-0.04f,fixedPos+pT+0.04f,merlonTop+0.08f,m1+0.04f);
                        }
                    }
                };
                addMerlonRow(true,pz0,px0,px1);
                addMerlonRow(true,pz1-pT,px0,px1);
                addMerlonRow(false,px0,pz0+pT,pz1-pT);
                addMerlonRow(false,px1-pT,pz0+pT,pz1-pT);
                // Steep spire/pyramidal roof rising cleanly from inside the battlements + finial.
                const float rIn=0.22f;
                roofPrism(rIn,rIn,W-2*rIn,D-2*rIn,deckTop+0.20f,rise,.48f);
                const float spireTop=deckTop+0.20f+rise;
                m.cylinder(sm.dark,{cx,spireTop-0.08f,cz},1,0.07f,0.72f,8);
                return {cx,cz,cx,cz,spireTop+0.64f};
            }
            if(!v2Roof){
                roofPrism(0,0,W,D,wallTop,rise,.48f);
                return {cx,cz,cx,cz,wallTop+rise};
            }
            // Overhanging pyramidal/hip roof with solid soffit eaves and apex finial.
            const float eDrop=eave*(rise/std::max(scale*0.5f,0.5f));
            const float eY=wallTop-eDrop;
            m.prism(roof,cutRect(-eave,-eave,W+eave,D+eave,0,eY),
                    cutRect(cx-0.14f,cz-0.14f,cx+0.14f,cz+0.14f,0,wallTop+rise));
            if(st.roofStyle.bargeboard){
                m.box(roofTrimMat,-eave-0.03f,eY-0.04f,-eave-0.03f,W+eave+0.03f,eY+0.12f,-eave+0.04f);
                m.box(roofTrimMat,-eave-0.03f,eY-0.04f,D+eave-0.04f,W+eave+0.03f,eY+0.12f,D+eave+0.03f);
                m.box(roofTrimMat,-eave-0.03f,eY-0.04f,-eave, -eave+0.04f,eY+0.12f,D+eave);
                m.box(roofTrimMat,W+eave-0.04f,eY-0.04f,-eave,W+eave+0.03f,eY+0.12f,D+eave);
            }
            float highestY=wallTop+rise;
            if(st.roofStyle.ridgeBeam){
                m.cylinder(roofTrimMat,{cx,wallTop+rise-0.05f,cz},1,0.09f,0.58f,8);
                highestY=wallTop+rise+0.53f;
            }
            if(useChimney&&W>=6.f&&D>=6.f){
                const float chTop=highestY+0.55f;
                addChimneyStack(cx+W*0.18f,cz+D*0.18f,wallTop-0.2f,chTop);
                highestY=std::max(highestY,chTop+0.37f);
            }
            addBox(0,wallTop,0,W,wallTop+rise,D);
            return {cx,cz,cx,cz,highestY};}
          case StructureBody::Barrel:
          case StructureBody::Greenhouse:{
            std::vector<P3> a;constexpr float pi=3.14159265358979323846f;
            const float ex=(v2Roof&&k.body==StructureBody::Barrel)?eave*0.5f:0.f;
            const float gz0=(v2Roof&&k.body==StructureBody::Barrel)?-gableO:0.f;
            const float gz1=(v2Roof&&k.body==StructureBody::Barrel)?D+gableO:D;
            for(int q=0;q<=16;++q){float t=pi*float(q)/16.f;
                a.push_back({cx+(cx+ex)*std::cos(t),wallTop+rise*std::sin(t),gz0});}
            auto b=a;for(auto& p:b)p[2]=gz1;
            m.prism(k.body==StructureBody::Greenhouse&&glass>=0?glass:roof,a,b);
            if(v2Roof&&k.body==StructureBody::Barrel){
                // Arched end tympanum walls + proud structural ribs.
                std::vector<P3> endFront,endBack;
                for(int q=0;q<=12;++q){float t=pi*float(q)/12.f;
                    endFront.push_back({cx+cx*std::cos(t),wallTop+rise*0.97f*std::sin(t),0.02f});
                    endBack.push_back({cx+cx*std::cos(t),wallTop+rise*0.97f*std::sin(t),D-0.02f});}
                m.poly(gableMat,endFront,{0,0,-1});
                m.poly(gableMat,endBack,{0,0,1});
                if(st.roofStyle.bargeboard){
                    const int ribs=std::max(2,int(std::round(D/3.2f)));
                    for(int ri=0;ri<=ribs;++ri){
                        const float rz=gz0+(gz1-gz0)*float(ri)/float(ribs);
                        std::vector<P3> ra;
                        for(int q=0;q<=16;++q){float t=pi*float(q)/16.f;
                            ra.push_back({cx+(cx+ex+0.06f)*std::cos(t),wallTop+(rise+0.06f)*std::sin(t),rz-0.08f});}
                        auto rb=ra;for(auto& p:rb)p[2]=rz+0.08f;
                        m.prism(roofTrimMat,ra,rb,false);
                    }
                }
            }
            addBox(0,wallTop,0,W,wallTop+rise,D);
            return {cx,cz,cx,cz,wallTop+rise};}
          case StructureBody::Dome:
          case StructureBody::Bulb:{
            rise=std::clamp(Hh*.82f*k.profileRoofScale,1.f,scale*.85f);
            // Large pressure shell / organic bulb, directly seated on the stem.
            addDome(m,k.body==StructureBody::Dome&&glass>=0?glass:roof,cx,wallTop,cz,W,rise,D);
            addBox(0,wallTop,0,W,wallTop+rise,D);
            if(k.body==StructureBody::Bulb){
                const float r=scale*.105f;
                m.cylinder(frame,{cx,wallTop+rise-.12f,cz},1,r,rise*.35f,12);
                addBox(cx-r,wallTop+rise-.12f,cz-r,cx+r,wallTop+rise+rise*.35f,cz+r);
            }
            return {cx,cz,cx,cz,wallTop+rise};}
          case StructureBody::Ziggurat:
          case StructureBody::Terrace:
          case StructureBody::Stacked:{
            const int levels=k.body==StructureBody::Ziggurat?4:k.body==StructureBody::Stacked?3:2;
            const float stepH=rise/levels;
            for(int n=0;n<levels;++n){
                const float f=1.f-.17f*float(n+1);
                const float w=W*f,d=D*f;
                const float x=k.body==StructureBody::Stacked?W*(1-f)*.2f:W*(1-f)*.5f;
                tier(x,D*(1-f)*.5f,w,d,wallTop+n*stepH,stepH,n%2?wallMat:roof);
            }
            return {cx,cz,cx,cz,wallTop+rise};}
          case StructureBody::Pagoda:{
            const float stepH=rise/3.f;
            for(int n=0;n<3;++n){
                const float f=1.f-.23f*n,w=W*f,d=D*f,x=(W-w)*.5f,z=(D-d)*.5f,y=wallTop+n*stepH;
                const float stem=stepH*.55f;
                tier(x+w*.16f,z+d*.16f,w*.68f,d*.68f,y,stem,wallMat);
                roofPrism(x,z,w,d,y+stem,stepH-stem,.20f);
                // Next tier is narrower and its base overlaps the roof cap.
            }
            return {cx,cz,cx,cz,wallTop+rise};}
          case StructureBody::Facet:
            roofPrism(0,0,W,D,wallTop,rise,.28f);
            return {cx,cz,cx,cz,wallTop+rise};
          case StructureBody::Flat:
          case StructureBody::Armour:{
            tier(0,0,W,D,wallTop,.25f,roof);
            if(useParapet){
                const int pMat=st.roofStyle.parapetMaterial>=0?st.roofStyle.parapetMaterial:wallMat;
                const int cMat=st.roofStyle.copingMaterial>=0?st.roofStyle.copingMaterial:roofTrimMat;
                const float pH=st.roofStyle.parapetHeight,pT=0.32f,y0=wallTop+0.25f,y1=y0+pH;
                m.box(pMat,0,y0,0,W,y1,pT);
                m.box(pMat,0,y0,D-pT,W,y1,D);
                m.box(pMat,0,y0,pT,pT,y1,D-pT);
                m.box(pMat,W-pT,y0,pT,W,y1,D-pT);
                // Crisp metallic/stone coping cap around the parapet top.
                const float cO=0.04f,cH=0.07f;
                m.box(cMat,-cO,y1,-cO,W+cO,y1+cH,pT+cO);
                m.box(cMat,-cO,y1,D-pT-cO,W+cO,y1+cH,D+cO);
                m.box(cMat,-cO,y1,pT+cO,pT+cO,y1+cH,D-pT-cO);
                m.box(cMat,W-pT-cO,y1,pT+cO,W+cO,y1+cH,D-pT-cO);
                // Setback glazed architectural sky-pavilion / penthouse with floating cantilevered roof canopy!
                // Omitted when a rooftop steel-truss billboard owns the roofline so the space-frame truss stands unobstructed.
                if(effSystem==StructuralSystem::RcFrame&&!effBillboard&&!isLod3&&W>=10.f&&D>=10.f){
                    const float pW=W*0.60f,pD=D*0.52f,pH2=std::min(storeyH*0.90f,3.1f);
                    const float px0=(W-pW)*0.5f,pz0=(D-pD)*0.55f;
                    const float canOut=0.80f;
                    const int pGlass=(opts.windowLighting!=WindowLightingMode::Day&&glassLit>=0)?glassLit:glass;
                    m.box(pGlass,px0,y0,pz0,px0+pW,y0+pH2,pz0+pD);
                    m.box(engFrameMat,px0-canOut,y0+pH2,pz0-canOut,px0+pW+canOut,y0+pH2+0.26f,pz0+pD+canOut);
                    m.box(engSecMat,px0-canOut-0.02f,y0+pH2+0.20f,pz0-canOut-0.02f,px0+pW+canOut+0.02f,y0+pH2+0.28f,pz0+pD+canOut+0.02f);
                    if(!isLod2){
                        for(float sx:{px0,px0+pW*0.33f,px0+pW*0.67f,px0+pW})for(float sz:{pz0,pz0+pD})
                            m.box(engSecMat,sx-0.07f,y0,sz-0.07f,sx+0.07f,y0+pH2,sz+0.07f);
                        // Slender exterior canopy support columns at the floating overhang corners.
                        for(float sx:{px0-canOut+0.18f,px0+pW+canOut-0.18f})for(float sz:{pz0-canOut+0.18f,pz0+pD+canOut-0.18f})
                            m.cylinder(engSecMat,{sx,y0,sz},1,0.075f,pH2,isStrata?12:8);
                        if(isStrata){
                            // Architectural rooftop pergola louvers along the floating canopy soffit.
                            const int nLouv=std::clamp(int(pW/0.35f),6,60);
                            for(int li=0;li<=nLouv;++li){
                                const float lx=px0-canOut+0.12f+(pW+2*canOut-0.24f)*float(li)/float(nLouv);
                                m.box(engSecMat,lx-0.025f,y0+pH2-0.08f,pz0-canOut+0.08f,lx+0.025f,y0+pH2,pz0+0.02f);
                            }
                        }
                    }
                    addBox(px0,y0,pz0,px0+pW,y0+pH2+0.28f,pz0+pD);
                }
                return {pT+0.15f,pT+0.15f,W-pT-0.15f,D-pT-0.15f,y0};
            }
            return {0,0,W,D,wallTop+.25f};}
        }
        return {cx,cz,cx,cz,wallTop};
    };
    auto top=profiled?architecturalBody():block(0,0,W,D,padH,Hh,cut,lean,k.bands,k.roofRise);
    // Data-chosen silhouettes: a function changes the large shapes, not just the roof props.
    const float rw=top.x1-top.x0,rd=top.z1-top.z0;
    const float bayWidth=rw*0.37f,bayInsetZ=rd*0.08f;
    // A compact, explicitly sized roof can still carry both bays. Dropping
    // them mid-fit frees their footprint for much taller optional stacks.
    const bool compactBays=!profiled&&custom&&k.massing==StructureMassing::TwinBay&&
        std::min(bayWidth,rd-2.f*bayInsetZ)>=1.f;
    const bool roofMassingFits=(rw>2.5f&&rd>2.5f)||compactBays;
    if(!profiled&&roofMassingFits){
        switch(k.massing){
            case StructureMassing::Bastion: break;
            case StructureMassing::Spire:{
                const float w=rw*0.38f,d=rd*0.40f,x=top.x0+(rw-w)*0.5f,z=top.z0+(rd-d)*0.5f;
                auto cap=block(x,z,x+w,z+d,top.y,Hh*0.66f,std::min(cut,0.8f),std::min(w,d)*0.07f,3,k.roofRise*0.3f);
                if(sm.beacon>=0)m.box(sm.beacon,(cap.x0+cap.x1)*0.5f-0.15f,cap.y,(cap.z0+cap.z1)*0.5f-0.15f,
                    (cap.x0+cap.x1)*0.5f+0.15f,cap.y+0.24f,(cap.z0+cap.z1)*0.5f+0.15f);
                break;}
            case StructureMassing::TwinBay:{
                const float w=bayWidth,z=top.z0+bayInsetZ,z1=top.z1-bayInsetZ;
                for(int side=0;side<2;++side){
                    const float x=top.x0+rw*(side?0.56f:0.07f);
                    block(x,z,x+w,z1,top.y,Hh*0.22f,std::min(cut*0.3f,0.5f),
                          std::min(w,z1-z)*0.025f,2,k.roofRise*0.25f);
                }
                break;}
            case StructureMassing::Terraced:{
                const float w=rw*0.72f,d=rd*0.66f,x=top.x0+rw*0.17f,z=top.z0+rd*0.26f;
                auto tier=block(x,z,x+w,z+d,top.y,Hh*0.23f,std::min(cut,0.6f),std::min(w,d)*0.045f,2,k.roofRise*0.2f);
                const float tw=(tier.x1-tier.x0)*0.57f,td=(tier.z1-tier.z0)*0.58f;
                const float tx=tier.x0+(tier.x1-tier.x0-tw)*0.5f,tz=tier.z0+(tier.z1-tier.z0-td)*0.5f;
                block(tx,tz,tx+tw,tz+td,tier.y,Hh*0.15f,0.3f,std::min(tw,td)*0.03f,1,k.roofRise*0.15f);
                break;}
        }
    }
    // 3. Side modules (left / right / back), lower, overlapping the hull.
    uint32_t modules=k.modulesMin+(k.modulesMax>k.modulesMin?g.below(k.modulesMax-k.modulesMin+1):0);
    std::vector<Top> moduleTops;
    for(uint32_t i=0;i<modules;++i){
        uint32_t side=g.below(3);   // 0 = -X, 1 = +X, 2 = +Z (the front stays clear for the gates)
        float mw=k.moduleWidth.pick(g)*W,md=k.moduleDepth.pick(g)*D,mh=k.moduleHeight.pick(g)*Hh;
        float x0,z0,x1,z1;
        if(side==2){float c=W*(0.2f+0.6f*u());x0=c-md/2;x1=c+md/2;z0=D-lean-0.6f;z1=D+mw;}
        else{float c=D*(0.25f+0.5f*u());z0=c-md/2;z1=c+md/2;if(side==0){x0=-mw;x1=lean+0.6f;}else{x0=W-lean-0.6f;x1=W+mw;}}
        moduleTops.push_back(block(x0,z0,x1,z1,padH,mh,std::min(cut*0.6f,0.9f),mh*k.taper,std::max(1u,k.bands-1),k.roofRise*0.5f));
        // A hatch light on the module's outer face.
        if(sm.glow>=0){float hy=padH+mh*0.55f;
            if(side==2)m.box(sm.glow,(x0+x1)/2-0.5f,hy,z1-0.02f-mh*k.taper*0.55f,(x0+x1)/2+0.5f,hy+0.1f,z1+0.04f-mh*k.taper*0.55f);
            else{float xo=side==0?x0+mh*k.taper*0.55f:x1-mh*k.taper*0.55f;m.box(sm.glow,xo-0.04f,hy,(z0+z1)/2-0.5f,xo+0.04f,hy+0.1f,(z0+z1)/2+0.5f);}}
    }
    // 4. Front portals / gates: shutter, timber-arch, storefront, industrial, or scrap.
    for(uint32_t i=0;i<k.doors;++i){
        const float nominalWidth=k.doorWidth*k.width;
        const float nominalHeight=k.doorHeight*(k.height.lo+k.height.hi)*0.5f;
        float dw=std::min(custom?nominalWidth:k.doorWidth*W,(W-2*cut)/float(k.doors)-0.6f);
        float dh=std::min(custom?nominalHeight:k.doorHeight*Hh,Hh-0.8f);
        if(dw<1.2f||dh<1.5f)break;
        float cx=cut+(W-2*cut)*(float(i)+0.5f)/float(k.doors),x0=cx-dw/2,x1=cx+dw/2,y0=padH,y1=padH+dh;
        if(isLod3){
            out.gates.push_back({Real::fromRatio(int64_t(std::lround(cx*1000)),1000),Real{},Real::fromRatio(int64_t(std::lround(-2.5f*1000)),1000)});
            continue;
        }
        if(effPortal==PortalKind::Shutter){
            float fr=0.35f,front=-0.45f,back=lean*(dh/Hh)+0.3f;
            m.box(sm.hull,x0-fr,y0,front,x0,y1+fr,back);m.box(sm.hull,x1,y0,front,x1+fr,y1+fr,back);m.box(sm.hull,x0-fr,y1,front,x1+fr,y1+fr*1.6f,back);
            m.box(sm.dark,x0,y0,front+0.25f,x1,y1,back);                                  // recessed door leaf
            for(float y=y0+0.35f;y<y1-0.2f;y+=0.45f)m.box(plateMat()==sm.team?sm.team:sm.hull,x0+0.12f,y,front+0.18f,x1-0.12f,y+0.2f,front+0.26f);   // slats
            if(sm.glow>=0)m.box(sm.glow,x0,y1+0.08f,front-0.03f,x1,y1+0.2f,front);
            if(st.hazard.material>=0){
                m.box(st.hazard.back,x0-fr,y1+fr*0.25f,front-0.02f,x1+fr,y1+fr*1.45f,front);
                float sw=st.hazard.stripe,hh=fr*1.1f;
                for(float x=x0-fr+0.05f;x+sw+hh<=x1+fr-0.05f;x+=sw*2)
                    m.quad(st.hazard.material,{P3{x,y1+fr*0.3f,front-0.025f},P3{x+sw,y1+fr*0.3f,front-0.025f},P3{x+sw+hh,y1+fr*1.4f,front-0.025f},P3{x+hh,y1+fr*1.4f,front-0.025f}},{0,0,-1});
            }
            // Ramp down from the pad to the ground.
            m.prism(sm.hull,{P3{x0,0,front},P3{x0,padH,front},P3{x0,0,front-2.2f}},{P3{x1,0,front},P3{x1,padH,front},P3{x1,0,front-2.2f}});
            out.gates.push_back({Real::fromRatio(int64_t(std::lround(cx*1000)),1000),Real{},Real::fromRatio(int64_t(std::lround((front-3.0f)*1000)),1000)});
        }else if(effPortal==PortalKind::TimberArch){
            const int frameMat=st.portal.frame>=0?st.portal.frame:(st.facade.groundMaterial>=0?st.facade.groundMaterial:(st.door.frame>=0?st.door.frame:sm.hull));
            const int leafMat=st.portal.leaf>=0?st.portal.leaf:(sm.plate>=0?sm.plate:sm.dark);
            const int canopyMat=st.portal.canopy>=0?st.portal.canopy:(k.roofMaterial>=0?k.roofMaterial:(st.roof>=0?st.roof:leafMat));
            const int stepMat=st.portal.steps>=0?st.portal.steps:(st.foundation.material>=0?st.foundation.material:frameMat);
            const int ironMat=st.portal.accent>=0?st.portal.accent:sm.dark;
            const int trimMat=st.facade.timberMaterial>=0?st.facade.timberMaterial:leafMat;
            const ArchWall fw{0,W,D,groundInset};
            const float fr=0.26f,fD=0.24f;
            const float springY=y0+dh*0.66f,archRise=dh*0.34f;
            // Stone/timber jamb pilasters + 8-segment pointed stone arch surround + keystone.
            fw.box(m,frameMat,x0-fr,y0,-0.04f,x0,springY+0.02f,fD);
            fw.box(m,frameMat,x1,y0,-0.04f,x1+fr,springY+0.02f,fD);
            addWallArch(m,fw,frameMat,leafMat,x0,x1,springY,archRise,fr,fD,true,8);
            // Deeply recessed planked oak double door leaves + vertical plank battens + iron strap hinges.
            fw.box(m,leafMat,x0,y0,0.015f,x1,springY+0.02f,0.08f);
            fw.box(m,ironMat,cx-0.03f,y0,0.075f,cx+0.03f,y1-0.05f,0.105f); // center meeting stile
            const int planks=std::clamp(int(std::round(dw/0.30f)),4,10);
            for(int pi=1;pi<planks;++pi){
                const float px=x0+dw*float(pi)/float(planks);
                fw.box(m,ironMat,px-0.014f,y0+0.04f,0.075f,px+0.014f,springY,0.092f);
            }
            for(float hy:{y0+dh*0.18f,y0+dh*0.52f}){
                fw.box(m,ironMat,x0+0.03f,hy,0.08f,x0+dw*0.36f,hy+0.08f,0.115f);
                fw.box(m,ironMat,x1-dw*0.36f,hy,0.08f,x1-0.03f,hy+0.08f,0.115f);
            }
            // Iron door handles/rings.
            fw.box(m,ironMat,cx-0.16f,y0+dh*0.38f,0.09f,cx-0.09f,y0+dh*0.38f+0.13f,0.15f);
            fw.box(m,ironMat,cx+0.09f,y0+dh*0.38f,0.09f,cx+0.16f,y0+dh*0.38f+0.13f,0.15f);
            // Stone threshold steps descending cleanly from padH to y=0 (Blondel risers <= 165mm, footings grounded to -effFooting).
            float frontExtent=0.f;
            if(st.portal.hasSteps&&padH>0.08f){
                const int nSteps=std::clamp(int(std::ceil(padH/0.165f)),2,10);
                const float riser=padH/float(nSteps);
                const float tread=std::clamp(0.62f-2.f*riser,0.26f,0.34f);
                const float totalRun=float(nSteps)*tread;
                const float baseZ=std::min(0.f,groundInset-st.foundation.out);
                for(int si=0;si<nSteps;++si){
                    const float sh0=(si+1==nSteps)?(-effFooting):(padH*float(nSteps-1-si)/float(nSteps));
                    const float sh1=padH*float(nSteps-si)/float(nSteps);
                    const float szFront=baseZ-totalRun*float(si+1)/float(nSteps);
                    m.box(stepMat,x0-0.24f,sh0,szFront,x1+0.24f,sh1,groundInset+0.02f);
                }
                // Flanking low stone cheek-blocks beside the steps anchored down to -effFooting.
                m.box(stepMat,x0-0.44f,-effFooting,baseZ-totalRun,x0-0.24f,padH+0.14f,groundInset+0.02f);
                m.box(stepMat,x1+0.24f,-effFooting,baseZ-totalRun,x1+0.44f,padH+0.14f,groundInset+0.02f);
                frontExtent=std::max(frontExtent,-(baseZ-totalRun));
            }
            // Gabled timber porch hood projecting to z = -porchDepth (smooth wrt rows!).
            if(st.portal.hasPorch&&st.portal.porchDepth>0.25f){
                const float pFrontZ=-st.portal.porchDepth;
                const float pBackZ=groundInset+0.06f;
                const float maxSide=std::min(0.45f,((W-2*cut)/float(k.doors)-dw)*0.32f);
                const float px0=x0-fr-maxSide,px1=x1+fr+maxSide;
                const float peY=y1+0.10f,pRise=std::min(0.75f,(px1-px0)*0.24f),pSlab=0.12f;
                // Miniature porch gable roof slabs + bargeboard front trim.
                m.prism(canopyMat,
                    {{px0,peY,pFrontZ},{px0,peY+pSlab,pFrontZ},{cx,peY+pRise+pSlab,pFrontZ},{cx,peY+pRise,pFrontZ}},
                    {{px0,peY,pBackZ},{px0,peY+pSlab,pBackZ},{cx,peY+pRise+pSlab,pBackZ},{cx,peY+pRise,pBackZ}});
                m.prism(canopyMat,
                    {{cx,peY+pRise,pFrontZ},{cx,peY+pRise+pSlab,pFrontZ},{px1,peY+pSlab,pFrontZ},{px1,peY,pFrontZ}},
                    {{cx,peY+pRise,pBackZ},{cx,peY+pRise+pSlab,pBackZ},{px1,peY+pSlab,pBackZ},{px1,peY,pBackZ}});
                m.prism(trimMat,{{px0+0.12f,peY,pFrontZ+0.06f},{px1-0.12f,peY,pFrontZ+0.06f},{cx,peY+pRise,pFrontZ+0.06f}},
                        {{px0+0.12f,peY,pBackZ},{px1-0.12f,peY,pBackZ},{cx,peY+pRise,pBackZ}});
                // Timber corner porch posts grounded down to -effFooting.
                const float postW=0.16f,postZ=pFrontZ+0.16f;
                const float postBaseY=-effFooting;
                m.box(trimMat,px0+0.10f,postBaseY,postZ,px0+0.10f+postW,peY+0.04f,postZ+postW);
                m.box(trimMat,px1-0.10f-postW,postBaseY,postZ,px1-0.10f,peY+0.04f,postZ+postW);
                // Timber tie-beam + small knee-braces between posts and canopy.
                m.box(trimMat,px0+0.10f,peY-0.12f,postZ,px1-0.10f,peY+0.04f,postZ+postW);
                frontExtent=std::max(frontExtent,st.portal.porchDepth);
            }
            out.gates.push_back({Real::fromRatio(int64_t(std::lround(cx*1000)),1000),Real{},Real::fromRatio(int64_t(std::lround((-frontExtent-1.2f)*1000)),1000)});
        }else if(effPortal==PortalKind::Storefront){ // PortalKind::Storefront (modern glazed entrance + cantilevered awning + steps)
            const int frameMat=st.portal.frame>=0?st.portal.frame:(st.door.frame>=0?st.door.frame:sm.dark);
            const int glassMat=st.window.glass>=0?st.window.glass:(sm.window>=0?sm.window:sm.dark);
            const int canopyMat=st.portal.canopy>=0?st.portal.canopy:(st.door.canopy>=0?st.door.canopy:frameMat);
            const int stepMat=st.portal.steps>=0?st.portal.steps:(st.foundation.material>=0?st.foundation.material:sm.hull);
            const int barMat=st.portal.accent>=0?st.portal.accent:(sm.plate>=0?sm.plate:frameMat);
            const ArchWall fw{0,W,D,groundInset};
            const float fr=0.16f,fD=0.22f;
            // Sleek metallic surround + recessed glass doors + transom + horizontal push bars.
            fw.box(m,frameMat,x0-fr,y0,-0.02f,x0,y1+fr,fD);
            fw.box(m,frameMat,x1,y0,-0.02f,x1+fr,y1+fr,fD);
            fw.box(m,frameMat,x0-fr,y1,-0.02f,x1+fr,y1+fr,fD);
            fw.box(m,glassMat,x0,y0,0.015f,x1,y1,0.045f);
            // When the RC ground-floor lobby is recessed behind freestanding pilotis columns,
            // enclose the projecting entrance as a crisp glazed glass vestibule connecting cleanly to the lobby!
            const bool rcVestibule=(effSystem==StructuralSystem::RcFrame&&archRows>=2&&std::min(W,D)>=10.f);
            if(rcVestibule){
                const float vestZ=std::min(1.85f,std::min(W,D)*0.12f)+0.06f;
                const int vGlass=(opts.windowLighting!=WindowLightingMode::Day&&st.window.lit>=0)?st.window.lit:glassMat;
                m.box(vGlass,x0-0.02f,y0,0.02f,x0+0.04f,y1,vestZ);
                m.box(vGlass,x1-0.04f,y0,0.02f,x1+0.02f,y1,vestZ);
                m.box(frameMat,x0-fr,y1,-0.02f,x1+fr,y1+fr,vestZ);
                m.box(frameMat,x0-fr,y0,vestZ-0.12f,x0,y1+fr,vestZ);
                m.box(frameMat,x1,y0,vestZ-0.12f,x1+fr,y1+fr,vestZ);
            }
            const float transomY=y0+dh*0.76f;
            fw.box(m,frameMat,x0,transomY-0.045f,0.04f,x1,transomY+0.045f,0.12f);
            fw.box(m,frameMat,cx-0.045f,y0,0.04f,cx+0.045f,y1,0.12f);
            fw.box(m,barMat,x0+0.16f,y0+1.02f,0.05f,cx-0.12f,y0+1.09f,0.13f);
            fw.box(m,barMat,cx+0.12f,y0+1.02f,0.05f,x1-0.16f,y0+1.09f,0.13f);
            float frontExtent=fD;
            if(st.portal.hasSteps&&padH>0.06f){
                const int nSteps=std::clamp(int(std::ceil(padH/0.165f)),2,10);
                const float riser=padH/float(nSteps);
                const float tread=std::clamp(0.62f-2.f*riser,0.26f,0.34f);
                const float totalRun=float(nSteps)*tread;
                const float baseZ=std::min(0.f,groundInset-st.foundation.out);
                for(int si=0;si<nSteps;++si){
                    const float sh0=(si+1==nSteps)?(-effFooting):(padH*float(nSteps-1-si)/float(nSteps));
                    const float sh1=padH*float(nSteps-si)/float(nSteps);
                    m.box(stepMat,x0-0.35f,sh0,baseZ-totalRun*float(si+1)/float(nSteps),x1+0.35f,sh1,groundInset+0.02f);
                }
                frontExtent=std::max(frontExtent,-(baseZ-totalRun));
            }
            if(st.portal.hasPorch&&st.portal.porchDepth>0.25f&&!effDiagrid&&effCantilever<=0.05f){
                const float pFrontZ=-st.portal.porchDepth;
                const float cy0=y1+fr,cy1=cy0+0.16f;
                m.box(canopyMat,x0-0.45f,cy0,pFrontZ,x1+0.45f,cy1,groundInset+0.04f);
                // Tension rods tying canopy back into wall above.
                addBeam3D(m,barMat,{x0-0.25f,cy1-0.02f,pFrontZ+0.15f},{x0-0.25f,cy1+0.68f,groundInset},{0,0,-1},0.05f,0.05f,0.01f);
                addBeam3D(m,barMat,{x1+0.25f,cy1-0.02f,pFrontZ+0.15f},{x1+0.25f,cy1+0.68f,groundInset},{0,0,-1},0.05f,0.05f,0.01f);
                frontExtent=std::max(frontExtent,st.portal.porchDepth);
            }
            out.gates.push_back({Real::fromRatio(int64_t(std::lround(cx*1000)),1000),Real{},Real::fromRatio(int64_t(std::lround((-frontExtent-1.2f)*1000)),1000)});
        }else if(effPortal==PortalKind::Industrial){
            // Heavy industrial loading-bay rolling shutter with steel I-beam frame, bumper bollards & hood.
            const int frameMat=st.portal.frame>=0?st.portal.frame:(st.engineering.frameMaterial>=0?st.engineering.frameMaterial:sm.dark);
            const int leafMat=st.portal.leaf>=0?st.portal.leaf:(sm.plate>=0?sm.plate:sm.hull);
            const int canopyMat=st.portal.canopy>=0?st.portal.canopy:frameMat;
            const int accMat=st.portal.accent>=0?st.portal.accent:(st.hazard.material>=0?st.hazard.material:frameMat);
            const ArchWall fw{0,W,D,0.f};
            const float fr=0.24f,fD=0.28f;
            addIBeamColumn(m,fw,frameMat,accMat,x0-fr*0.5f,y0,y1+fr*1.4f,fr,fD,isStrata);
            addIBeamColumn(m,fw,frameMat,accMat,x1+fr*0.5f,y0,y1+fr*1.4f,fr,fD,isStrata);
            fw.box(m,frameMat,x0-fr,y1,-0.02f,x1+fr,y1+fr*1.6f,fD);
            fw.box(m,leafMat,x0,y0,0.02f,x1,y1,0.08f);
            // Horizontal rolling-shutter stiffening ribs.
            const float slatStep=isStrata?0.18f:0.36f;
            for(float sy=y0+0.22f;sy<y1-0.12f;sy+=slatStep)
                fw.box(m,sm.dark,x0+0.04f,sy,0.075f,x1-0.04f,sy+0.055f,0.11f);
            float frontExtent=fD;
            // Protective steel bumper bollards flanking the bay opening.
            if(!isLod2){
                m.cylinder(accMat,{x0-fr-0.25f,0.f,-0.55f},1,0.11f,padH+1.05f,isStrata?12:8);
                m.cylinder(accMat,{x1+fr+0.25f,0.f,-0.55f},1,0.11f,padH+1.05f,isStrata?12:8);
                frontExtent=std::max(frontExtent,0.70f);
            }
            if(st.portal.hasSteps&&padH>0.06f){
                const float rRun=std::min(1.35f,padH*2.2f);
                m.prism(st.portal.steps>=0?st.portal.steps:sm.hull,
                    {P3{x0-0.15f,0,0},P3{x0-0.15f,padH,0},P3{x0-0.15f,0,-rRun}},
                    {P3{x1+0.15f,0,0},P3{x1+0.15f,padH,0},P3{x1+0.15f,0,-rRun}});
                frontExtent=std::max(frontExtent,rRun);
            }
            if(st.portal.hasPorch&&st.portal.porchDepth>0.25f){
                const float pZ=-st.portal.porchDepth;
                m.prism(canopyMat,
                    {{x0-fr-0.35f,y1+fr*1.5f,0.04f},{x0-fr-0.35f,y1+fr*2.2f,0.04f},{x0-fr-0.35f,y1+fr*1.55f,pZ},{x0-fr-0.35f,y1+fr*1.35f,pZ}},
                    {{x1+fr+0.35f,y1+fr*1.5f,0.04f},{x1+fr+0.35f,y1+fr*2.2f,0.04f},{x1+fr+0.35f,y1+fr*1.55f,pZ},{x1+fr+0.35f,y1+fr*1.35f,pZ}});
                frontExtent=std::max(frontExtent,st.portal.porchDepth);
            }
            out.gates.push_back({Real::fromRatio(int64_t(std::lround(cx*1000)),1000),Real{},Real::fromRatio(int64_t(std::lround((-frontExtent-1.2f)*1000)),1000)});
        }else{ // PortalKind::Scrap (wasteland salvage timber/corrugated shack entrance + propped lean-to awning)
            const int frameMat=st.portal.frame>=0?st.portal.frame:(st.engineering.frameMaterial>=0?st.engineering.frameMaterial:sm.dark);
            const int leafMat=st.portal.leaf>=0?st.portal.leaf:(sm.plate>=0?sm.plate:sm.hull);
            const int canopyMat=st.portal.canopy>=0?st.portal.canopy:(st.roof>=0?st.roof:leafMat);
            const int stepMat=st.portal.steps>=0?st.portal.steps:frameMat;
            const int accMat=st.portal.accent>=0?st.portal.accent:sm.dark;
            const ArchWall fw{0,W,D,0.f};
            const float fr=0.18f,fD=0.20f;
            fw.box(m,frameMat,x0-fr,y0,-0.02f,x0,y1+fr,fD);
            fw.box(m,frameMat,x1,y0,-0.02f,x1+fr,y1+fr,fD);
            fw.box(m,frameMat,x0-fr-0.12f,y1,-0.02f,x1+fr+0.12f,y1+fr*1.25f,fD+0.04f);
            // Patched corrugated + plank scrap door with diagonal wooden brace.
            fw.box(m,leafMat,x0,y0,0.02f,x1,y1,0.08f);
            fw.beam(m,frameMat,x0+0.08f,y0+0.12f,x1-0.08f,y1-0.12f,0.12f,0.11f);
            fw.box(m,accMat,x0+0.04f,y0+dh*0.24f,0.08f,x0+dw*0.42f,y0+dh*0.24f+0.08f,0.12f);
            fw.box(m,accMat,x0+0.04f,y0+dh*0.72f,0.08f,x0+dw*0.42f,y0+dh*0.72f+0.08f,0.12f);
            float frontExtent=fD;
            const bool hasLanding=st.portal.hasSteps&&padH>0.06f;
            const float deckD=hasLanding?0.85f:0.f;
            const float px0=x0-0.42f,px1=x1+0.42f;
            if(hasLanding){
                // Raised weathered timber entrance landing platform anchored on grounded corner posts!
                m.box(stepMat,px0,padH-0.14f,-deckD,px1,padH,0.04f);
                m.box(frameMat,px0-0.04f,padH-0.22f,-deckD,px0+0.08f,padH-0.12f,0.04f);
                m.box(frameMat,px1-0.08f,padH-0.22f,-deckD,px1+0.04f,padH-0.12f,0.04f);
                m.box(frameMat,px0+0.04f,-effFooting,-deckD+0.04f,px0+0.18f,padH-0.12f,-deckD+0.18f);
                m.box(frameMat,px1-0.18f,-effFooting,-deckD+0.04f,px1-0.04f,padH-0.12f,-deckD+0.18f);
                // Side guardrails along the elevated timber porch deck.
                m.box(frameMat,px0+0.04f,padH+0.88f,-deckD+0.04f,px0+0.12f,padH+0.96f,0.02f);
                m.box(frameMat,px1-0.12f,padH+0.88f,-deckD+0.04f,px1-0.04f,padH+0.96f,0.02f);
                // Blondel entry stair steps descending cleanly from the front of the timber landing to grade y=0!
                const int nSteps=std::clamp(int(std::ceil(padH/0.165f)),2,10);
                const float riser=padH/float(nSteps);
                const float tread=std::clamp(0.62f-2.f*riser,0.26f,0.34f);
                const float totalRun=float(nSteps)*tread;
                const float stairStart=-deckD;
                for(int si=0;si<nSteps;++si){
                    const float sy=padH-riser*float(si);
                    const float sz0=stairStart-totalRun*float(si+1)/float(nSteps);
                    const float sz1=stairStart-totalRun*float(si)/float(nSteps);
                    m.box(stepMat,x0-0.18f,sy-0.08f,sz0,x1+0.18f,sy,sz1+0.04f);
                }
                // Solid sloped timber side stringers + rustic stair handrails down to grade!
                addBeam3D(m,frameMat,{x0-0.16f,-0.02f,stairStart-totalRun},{x0-0.16f,padH-0.06f,stairStart+0.04f},{1,0,0},0.16f,0.09f);
                addBeam3D(m,frameMat,{x1+0.16f,-0.02f,stairStart-totalRun},{x1+0.16f,padH-0.06f,stairStart+0.04f},{1,0,0},0.16f,0.09f);
                // Foot newel posts + sloped rustic timber handrails.
                m.box(frameMat,x0-0.20f,-effFooting,stairStart-totalRun-0.04f,x0-0.12f,0.94f,stairStart-totalRun+0.04f);
                m.box(frameMat,x1+0.12f,-effFooting,stairStart-totalRun-0.04f,x1+0.20f,0.94f,stairStart-totalRun+0.04f);
                addBeam3D(m,frameMat,{x0-0.16f,0.92f,stairStart-totalRun},{x0-0.16f,padH+0.92f,stairStart+0.02f},{0,1,0},0.06f,0.06f,0.01f);
                addBeam3D(m,frameMat,{x1+0.16f,0.92f,stairStart-totalRun},{x1+0.16f,padH+0.92f,stairStart+0.02f},{0,1,0},0.06f,0.06f,0.01f);
                if(effFooting>0.01f){
                    m.box(frameMat,x0-0.24f,-effFooting,stairStart-totalRun-0.08f,x1+0.24f,0.04f,stairStart-totalRun+0.16f);
                }
                frontExtent=std::max(frontExtent,deckD+totalRun);
            }
            if(st.portal.hasPorch&&st.portal.porchDepth>0.25f){
                const float pDepth=hasLanding?std::max(st.portal.porchDepth,deckD+0.22f):st.portal.porchDepth;
                const float pZ=-pDepth;
                const float postZ=hasLanding?(-deckD+0.12f):(pZ+0.18f);
                const float postBot=hasLanding?(padH-0.10f):(-effFooting);
                // Tilted corrugated scrap lean-to awning propped on two steel pipe posts anchored squarely onto porch corners!
                m.prism(canopyMat,
                    {{px0-0.06f,y1+0.50f,0.06f},{px0-0.06f,y1+0.58f,0.06f},{px0-0.06f,y1+0.18f,pZ},{px0-0.06f,y1+0.10f,pZ}},
                    {{px1+0.06f,y1+0.42f,0.06f},{px1+0.06f,y1+0.50f,0.06f},{px1+0.06f,y1+0.10f,pZ},{px1+0.06f,y1+0.02f,pZ}});
                m.cylinder(accMat,{px0+0.12f,postBot,postZ},1,0.065f,y1+0.22f-postBot,8);
                m.cylinder(accMat,{px1-0.12f,postBot,postZ},1,0.065f,y1+0.14f-postBot,8);
                frontExtent=std::max(frontExtent,pDepth);
            }
            out.gates.push_back({Real::fromRatio(int64_t(std::lround(cx*1000)),1000),Real{},Real::fromRatio(int64_t(std::lround((-frontExtent-1.2f)*1000)),1000)});
        }
    }
    // 4b. Readable Cyrillic/Latin facade signage & cantilevered steel-truss rooftop billboards!
    if(signBoardMat>=0&&!isLod3){
        const int sFrameMat=st.engineering.secondaryMaterial>=0?st.engineering.secondaryMaterial:sm.dark;
        buildingSignage::mountOnStructure(m,signBoardMat,sFrameMat,W,padH,Hh,effBillboard,effDiagrid,k.body,isLod2);
    }
    // 5. Landing legs on the four cut corners: an angled strut, a piston and a foot.
    if(k.legs){
        for(auto [cx,cz,sx,sz]:std::initializer_list<std::array<float,4>>{{0,0,-1,-1},{W,0,1,-1},{W,D,1,1},{0,D,-1,1}}){
            float c=std::min(cut,std::min(W,D)*0.45f),hy=padH+Hh*0.62f,reach=2.4f,s=0.38f;
            // Corner face midpoint at hy (the hull leans in by lean * 0.5 there).
            float l=lean*0.5f;float ax=cx-sx*(c/2+l*0.7f),az=cz-sz*(c/2+l*0.7f);
            float bx=ax+sx*reach,bz=az+sz*reach;
            auto sq=[&](float x,float y,float z,float r){return std::vector<P3>{{x-r,y,z-r},{x+r,y,z-r},{x+r,y,z+r},{x-r,y,z+r}};};
            m.prism(sm.hull,sq(ax,hy,az,s),sq(bx,padH*0.5f+0.3f,bz,s*0.9f));
            m.cylinder(sm.dark,{bx,0.0f,bz},1,s*0.55f,padH*0.5f+0.4f+Hh*0.12f,8);
            m.prism(sm.dark,cutRect(bx-0.7f,bz-0.7f,bx+0.7f,bz+0.7f,0.25f,0),cutRect(bx-0.55f,bz-0.55f,bx+0.55f,bz+0.55f,0.2f,0.3f));
            if(sm.beacon>=0)m.box(sm.beacon,ax-0.09f,hy+s,az-0.09f,ax+0.09f,hy+s+0.14f,az+0.09f);
        }
    }
    // 5b. Vent grilles on the side walls: a dark recess with slats, at mid height.
    for(uint32_t side=0;!profiled&&side<2;++side){
        uint32_t n=1+g.below(2);
        for(uint32_t i=0;i<n;++i){
            float zc=D*(0.3f+0.4f*(float(i)+0.5f)/float(n)),vy=padH+Hh*(0.35f+0.15f*u()),vh=0.9f,vw=1.6f;
            float l=lean*(vy+vh/2-padH)/Hh;float x=side?W-l:l;float sx=side?1.f:-1.f;
            const float inner=x-sx*(lean*vh/(2.f*Hh)+.06f);
            m.box(sm.dark,std::min(inner,x+sx*0.2f),vy,zc-vw/2,std::max(inner,x+sx*0.2f),vy+vh,zc+vw/2);
            for(float y=vy+0.12f;y<vy+vh-0.1f;y+=0.2f)m.box(sm.hull,std::min(x+sx*0.18f,x+sx*0.26f),y,zc-vw/2+0.08f,std::max(x+sx*0.18f,x+sx*0.26f),y+0.07f,zc+vw/2-0.08f);
        }
    }
    // 6. Thrusters on the back: nozzles leaning out of the rear wall with glowing throats.
    for(uint32_t i=0;i<k.thrusters;++i){
        float r=std::min(0.9f,W*0.07f),cx=W*(float(i)+0.5f)/float(k.thrusters),cy=padH+Hh*0.42f,zb=D-lean*0.42f;
        m.cylinder(sm.dark,{cx,cy,zb-0.3f},2,r*1.15f,0.5f,12);
        m.cylinder(sm.hull,{cx,cy,zb+0.2f},2,r,0.9f,12,false);
        m.cylinder(sm.hull,{cx,cy,zb+1.1f},2,r*1.12f,0.25f,12);
        if(sm.exhaust>=0)m.cylinder(sm.exhaust,{cx,cy,zb+1.3f},2,r*0.8f,0.08f,12);
    }
    // 7. Superstructure: a smaller armoured tower on the roof with a glowing window slit.
    std::vector<std::array<float,4>> taken;
    // Architecture occupies roof area before placing optional props. Otherwise
    // industrial tanks/dishes could spawn through the generated silhouette.
    if(roofMassingFits){
        if(k.massing==StructureMassing::Spire)
            taken.push_back({top.x0+rw*0.31f,top.z0+rd*0.30f,top.x0+rw*0.69f,top.z0+rd*0.70f});
        else if(k.massing==StructureMassing::TwinBay){
            for(int side=0;side<2;++side){
                const float x=top.x0+rw*(side?0.56f:0.07f);
                taken.push_back({x,top.z0+bayInsetZ,x+bayWidth,top.z1-bayInsetZ});
            }
        }else if(k.massing==StructureMassing::Terraced)
            taken.push_back({top.x0+rw*0.17f,top.z0+rd*0.26f,
                             top.x0+rw*0.89f,top.z0+rd*0.92f});
    }
    if(profiled&&effSystem==StructuralSystem::RcFrame&&k.body==StructureBody::Flat&&W>=10.f&&D>=10.f){
        const float pW=W*0.60f,pD=D*0.52f;
        const float px0=(W-pW)*0.5f,pz0=(D-pD)*0.55f;
        taken.push_back({px0-0.95f,pz0-0.95f,px0+pW+0.95f,pz0+pD+0.95f});
    }
    if(!profiled&&k.massing!=StructureMassing::Spire&&k.towerChance>0&&u()<k.towerChance){
        float tw=k.towerWidth.pick(g)*W,td=k.towerDepth.pick(g)*D,th=k.towerHeight.pick(g);
        tw=std::min(tw,top.x1-top.x0);td=std::min(td,top.z1-top.z0);
        float tx=top.x0+(top.x1-top.x0-tw)*(u()<0.5f?0.1f:0.9f),tz=top.z0+(top.z1-top.z0-td)*0.15f;
        auto t=block(tx,tz,tx+tw,tz+td,top.y,th,0.5f,th*0.12f,2,0.3f);
        if(sm.window>=0){float wy=top.y+th*0.6f,l=th*0.12f*0.6f;m.box(sm.window,tx+0.4f+l,wy,tz+l-0.03f,tx+tw-0.4f-l,wy+0.28f,tz+l+0.05f);}
        taken.push_back({tx-0.3f,tz-0.3f,tx+tw+0.3f,tz+td+0.3f});
        if(sm.beacon>=0)m.box(sm.beacon,(t.x0+t.x1)/2-0.12f,t.y,(t.z0+t.z1)/2-0.12f,(t.x0+t.x1)/2+0.12f,t.y+0.2f,(t.z0+t.z1)/2+0.12f);
    }
    // 7b. Bounded, data-authored large-scale geometry. Layout coordinates are
    // relative to the footprint and height; the material belongs to the style.
    // This grammar is independent of the setting and gameplay role.
    for(const StructureForm& form:k.forms)for(uint32_t i=0;i<form.repeat;++i){
        if(u()>form.chance)continue;
        const float cx=(form.x+form.stepX*float(i))*W;
        const float cz=(form.z+form.stepZ*float(i))*D;
        const float fw=form.width*W,fd=form.depth*D,fh=form.height*Hh;
        const float x0=cx-fw*0.5f,x1=cx+fw*0.5f,z0=cz-fd*0.5f,z1=cz+fd*0.5f;
        const float y0=padH+form.level*Hh,y1=y0+fh;
        if(fw<0.35f||fd<0.35f||fh<0.3f)continue;
        // Validate the shape *before* adding any supports. An omitted primitive
        // must not leave a phantom leg or collision box in the scene.
        const bool validShape=
            (form.kind==StructureForm::Kind::Pod && fw>=1.5f&&fd>=1.5f)||
            (form.kind==StructureForm::Kind::Silo)||
            (form.kind==StructureForm::Kind::Pylon)||
            (form.kind==StructureForm::Kind::Arch && fw>=3.5f&&fh>=2.8f)||
            (form.kind==StructureForm::Kind::Dome && fw>=1.5f&&fd>=1.5f&&fh>=0.8f)||
            (form.kind==StructureForm::Kind::SweptHull && fw>=1.5f&&fd>=2.5f&&fh>=1.2f)||
            (form.kind==StructureForm::Kind::Gantry &&
                fw>2.8f*std::max(0.15f,std::min(fw*0.16f,0.75f)) &&
                fh>2.f*std::max(0.18f,std::min(fh*0.20f,0.85f)));
        if(!validShape)continue;
        const int material=form.material;
        // Freeze the previously existing architectural solids. The form's own
        // AABB cannot act as evidence that its *underside* is supported.
        const auto bearingFaces=bearingSnapshot(m);
        switch(form.kind){
        case StructureForm::Kind::Pod:{
            // Cut-corner wing, possibly protruding past the main hull.
            if(fw<1.5f||fd<1.5f)break;
            const float chamfer=std::min({cut*0.45f,fw*0.15f,fd*0.15f});
            const float inset=std::min(fw,fd)*form.taper;
            m.prism(material,cutRect(x0,z0,x1,z1,chamfer,y0),
                    cutRect(x0+inset,z0+inset,x1-inset,z1-inset,chamfer*0.8f,y1));
            addBox(x0,y0,z0,x1,y1,z1);
            break;}
        case StructureForm::Kind::Silo:{
            // Round reactor, storage silo or coolant vessel.
            const float radius=std::min(fw,fd)*0.46f;
            m.cylinder(material,{cx,y0,cz},1,radius,fh,16);
            if(sm.dark>=0)
                m.cylinder(sm.dark,{cx,y0+fh*0.78f,cz},1,radius*1.06f,
                           std::max(0.08f,fh*0.055f),16);
            addBox(cx-radius,y0,cz-radius,cx+radius,y1,cz+radius);
            break;}
        case StructureForm::Kind::Pylon:{
            // Four-sided tapered support with a light at its apex.
            const float inset=std::min(fw,fd)*form.taper;
            const float bevel=std::min({fw*0.2f,fd*0.2f,0.8f});
            m.prism(material,cutRect(x0,z0,x1,z1,bevel,y0),
                    cutRect(x0+inset,z0+inset,x1-inset,z1-inset,
                            bevel*0.45f,y1));
            addBox(x0,y0,z0,x1,y1,z1);
            if(sm.beacon>=0)
                m.box(sm.beacon,cx-fw*0.12f,y1,cz-fd*0.12f,
                      cx+fw*0.12f,y1+0.15f,cz+fd*0.12f);
            break;}
        case StructureForm::Kind::Arch:{
            // Free-standing curved portal. AABB collision is deliberately split
            // along each 12-piece arc, leaving the middle of the passage free.
            if(fw<3.5f||fh<2.8f)break;
            addArch(m,material,cx,y0,z0,fw,fh,fd);
            const float leg=std::clamp(fw*0.12f,0.24f,0.85f);
            const float spring=y0+fh*0.42f,rx=fw*0.5f,rise=fh*0.58f;
            addBox(x0,y0,z0,x0+leg,spring,z1);
            addBox(x1-leg,y0,z0,x1,spring,z1);
            constexpr int seg=12;
            constexpr float pi=3.14159265358979323846f;
            for(int q=0;q<seg;++q){
                const float a=pi*float(q)/seg,b=pi*float(q+1)/seg;
                const float cornersX[]={cx+rx*std::cos(a),cx+rx*std::cos(b),
                    cx+(rx-leg)*std::cos(a),cx+(rx-leg)*std::cos(b)};
                const float cornersY[]={spring+rise*std::sin(a),spring+rise*std::sin(b),
                    spring+(rise-leg)*std::sin(a),spring+(rise-leg)*std::sin(b)};
                const auto [minX,maxX]=std::minmax_element(std::begin(cornersX),std::end(cornersX));
                const auto [minY,maxY]=std::minmax_element(std::begin(cornersY),std::end(cornersY));
                addBox(*minX,*minY,z0,*maxX,*maxY,z1);
            }
            break;}
        case StructureForm::Kind::Dome:{
            if(fw<1.5f||fd<1.5f||fh<0.8f)break;
            addDome(m,material,cx,y0,cz,fw,fh,fd);
            addBox(x0,y0,z0,x1,y1,z1); // conservative for non-walkable roof
            break;}
        case StructureForm::Kind::SweptHull:{
            if(fw<1.5f||fd<2.5f||fh<1.2f)break;
            addSweptHull(m,material,cx,y0,z0,fw,fh,fd);
            addBox(x0,y0,z0,x1,y1,z1); // conservative closed body
            break;}
        case StructureForm::Kind::Gantry:{
            // A portal built from two uprights and a crossbeam; unlike a
            // solid block, its centre is empty also in coarse collision.
            const float leg=std::max(0.15f,std::min(fw*0.16f,0.75f));
            const float beam=std::max(0.18f,std::min(fh*0.20f,0.85f));
            if(fw<=leg*2.8f||fh<=beam*2.f)break;
            m.box(material,x0,y0,z0,x0+leg,y1,z1);
            m.box(material,x1-leg,y0,z0,x1,y1,z1);
            m.box(material,x0+leg,y1-beam,z0,x1-leg,y1,z1);
            addBox(x0,y0,z0,x0+leg,y1,z1);
            addBox(x1-leg,y0,z0,x1,y1,z1);
            addBox(x0+leg,y1-beam,z0,x1-leg,y1,z1);
            if(sm.glow>=0)
                m.box(sm.glow,x0+leg,y1-beam-0.10f,z0-0.08f,
                      x1-leg,y1-beam,z0+0.02f);
            break;}
        }
        // Structural bearing for exterior/elevated modules. Relative 'level'
        // can place a silo, pod, portal or curved hull outside the roof/footprint
        // with no connection to the ground. For each load point, stop at the
        // highest pre-existing solid below it, otherwise build a grounded leg.
        // This also adds a coarse collider so physics agrees with the mesh.
        auto bearing=[&](float px,float pz,float contactY){
            // Sample the visible roof/facade triangles rather than the broad
            // physics proxy. Extend both ends slightly to ensure overlap.
            const float supportY=bearingSurface(m,bearingFaces,px,pz,contactY);
            if(contactY-supportY<0.035f)return;
            const float radius=std::clamp(std::min(fw,fd)*0.075f,0.15f,0.48f);
            const float bottom=std::max(0.f,supportY-0.04f),topY=contactY+0.055f;
            m.box(material,px-radius,bottom,pz-radius,px+radius,topY,pz+radius);
            addBox(px-radius,bottom,pz-radius,px+radius,topY,pz+radius);
        };
        // Never block a portal's centre: support only the two uprights.
        // Side attachments receive corner/edge support without filling
        // the open space beneath them with an oversized rectangular slab.
        const float halfX=fw*0.30f,halfZ=fd*0.30f;
        switch(form.kind){
          case StructureForm::Kind::Arch:{
            const float leg=std::clamp(fw*0.12f,0.24f,0.85f);
            bearing(x0+leg*.5f,cz,y0);
            bearing(x1-leg*.5f,cz,y0);
            break;}
          case StructureForm::Kind::Gantry:{
            const float leg=std::max(0.15f,std::min(fw*0.16f,0.75f));
            bearing(x0+leg*.5f,cz,y0);
            bearing(x1-leg*.5f,cz,y0);
            break;}
          case StructureForm::Kind::Silo:{
            const float r=std::min(fw,fd)*0.27f;
            bearing(cx-r,cz,y0);bearing(cx+r,cz,y0);
            bearing(cx,cz-r,y0);bearing(cx,cz+r,y0);
            break;}
          case StructureForm::Kind::Pylon:
            bearing(cx,cz,y0);
            break;
          case StructureForm::Kind::Pod:
          case StructureForm::Kind::Dome:
            bearing(cx-halfX,cz-halfZ,y0);
            bearing(cx+halfX,cz-halfZ,y0);
            bearing(cx-halfX,cz+halfZ,y0);
            bearing(cx+halfX,cz+halfZ,y0);
            break;
          case StructureForm::Kind::SweptHull:
            // The swept hull's bottom is curved and varies by station.
            // At its central axis the lowest ring vertex is exactly known.
            for(int station:{2,4,6}){
                constexpr float pi=3.14159265358979323846f;
                const float t=float(station)/8.f;
                const float profile=.72f+.28f*std::sin(pi*t);
                const float contact=y0+fh*(.5f+.06f*std::sin(2*pi*t)-.48f*profile);
                bearing(cx,z0+fd*t,contact);
            }
            break;
        }
        // Large authored modules keep random roof props clear of their
        // footprint whenever they intersect the rooftop elevation.
        if(y1>=top.y-0.15f)
            taken.push_back({x0-0.15f,z0-0.15f,x1+0.15f,z1+0.15f});
    }
    // 8. Roof props on the main deck (and module roofs for small ones).
    auto freeAt=[&](float x0,float z0,float x1,float z1){for(const auto& r:taken)if(x0<r[2]&&r[0]<x1&&z0<r[3]&&r[1]<z1)return false;return true;};
    auto place=[&](const Top& t,float sx,float sz,std::array<float,4>& at){
        const bool fits=sx<=t.x1-t.x0&&sz<=t.z1-t.z0;
        if(!custom&&!fits)return false;
        bool accepted=false;
        for(int tries=0;tries<14;++tries){
            // For explicitly sized models, consume the complete deterministic
            // candidate stream regardless of which try first fits. Otherwise
            // a one-centimetre body adjustment changes *all later* props and
            // destabilizes exact W/H/D fitting. Preserve the old fast path
            // for unsized legacy models.
            const float x=t.x0+(t.x1-t.x0-sx)*u();
            const float z=t.z0+(t.z1-t.z0-sz)*u();
            if(fits&&!accepted&&freeAt(x-0.2f,z-0.2f,x+sx+0.2f,z+sz+0.2f)){
                at={x,z,x+sx,z+sz};
                accepted=true;
                if(!custom){taken.push_back(at);return true;}
            }
        }
        if(accepted)taken.push_back(at);
        return accepted;
    };
    for(const auto& p:k.props){
        uint32_t n=p.min+(p.max>p.min?g.below(p.max-p.min+1):0);
        for(uint32_t i=0;i<n;++i){
            float sx=p.x.pick(g),sy=p.y.pick(g),sz=p.z.pick(g);bool round=p.kind!=BuildingStyleProp::Box&&p.kind!=BuildingStyleProp::Mast;
            Top t=top;if(!moduleTops.empty()&&u()<0.35f)t=moduleTops[g.below(uint32_t(moduleTops.size()))];
            std::array<float,4> at{};if(!place(t,round?sx:std::max(sx,0.3f),round?sx:std::max(sz,0.3f),at))continue;
            float cx=(at[0]+at[2])/2,cz=(at[1]+at[3])/2,y=t.y,r=sx/2;bool tip=p.tip.material>=0&&u()<p.tip.chance;
            switch(p.kind){
                case BuildingStyleProp::Tank:
                    m.box(p.material,cx-r*0.8f,y,cz-r*0.8f,cx+r*0.8f,y+0.25f,cz+r*0.8f);m.cylinder(p.material,{cx,y+0.25f,cz},1,r,sy,12);
                    m.cylinder(p.material,{cx,y+0.25f+sy*0.3f,cz},1,r*1.06f,0.12f,12);m.cylinder(p.material,{cx,y+0.25f+sy,cz},1,r*0.55f,0.2f,10);
                    if(tip)m.cylinder(p.tip.material,{cx,y+0.25f+sy*0.6f,cz},1,r*1.03f,p.tip.height,12,false);break;
                case BuildingStyleProp::Stack:
                    m.box(p.material,cx-r*1.4f,y,cz-r*1.4f,cx+r*1.4f,y+0.5f,cz+r*1.4f);m.cylinder(p.material,{cx,y+0.5f,cz},1,r,sy,10);
                    m.cylinder(p.material,{cx,y+0.5f+sy-0.3f,cz},1,r*1.15f,0.3f,10);if(tip)m.cylinder(p.tip.material,{cx,y+0.5f+sy,cz},1,r*0.85f,p.tip.height,10);break;
                case BuildingStyleProp::Dish:{
                    float ym=y+sy;m.box(p.material,cx-0.12f,y,cz-0.12f,cx+0.12f,ym,cz+0.12f);m.box(p.material,cx-0.5f,y,cz-0.5f,cx+0.5f,y+0.3f,cz+0.5f);
                    std::vector<P3> lo,hi;for(int q=0;q<14;++q){float a=6.2831853f*float(q)/14.f;lo.push_back({cx+std::cos(a)*r*0.25f,ym,cz+std::sin(a)*r*0.25f});hi.push_back({cx+std::cos(a)*r,ym+r*0.35f,cz+std::sin(a)*r});}
                    m.prism(p.material,lo,hi);m.box(p.material,cx-0.05f,ym,cz-0.05f,cx+0.05f,ym+r*0.9f,cz+0.05f);
                    if(tip)m.box(p.tip.material,cx-0.09f,ym+r*0.9f,cz-0.09f,cx+0.09f,ym+r*0.9f+p.tip.height,cz+0.09f);break;}
                case BuildingStyleProp::Mast:
                    m.box(p.material,cx-sx/2,y,cz-sz/2,cx+sx/2,y+sy,cz+sz/2);
                    if(tip){float q=std::max(sx,sz)*1.6f;m.box(p.tip.material,cx-q/2,y+sy,cz-q/2,cx+q/2,y+sy+p.tip.height,cz+q/2);}break;
                default:
                    m.prism(p.material,cutRect(at[0],at[1],at[2],at[3],std::min(sx,sz)*0.15f,y),cutRect(at[0]+0.08f,at[1]+0.08f,at[2]-0.08f,at[3]-0.08f,std::min(sx,sz)*0.12f,y+sy));
                    if(tip)m.box(p.tip.material,at[0]+sx*0.2f,y+sy,at[1]+sz*0.2f,at[2]-sx*0.2f,y+sy+p.tip.height,at[3]-sz*0.2f);break;
            }
        }
    }
    // Into world space (quarter-turn yaw about the footprint, then the origin), like dressBuilding.
    auto ox=float(origin.x.toDouble()),oy=float(origin.y.toDouble()),oz=float(origin.z.toDouble());bool first=true;
    for(auto& s:m.v){
        float x=s.pos[0],z=s.pos[2],nx=s.nrm[0],nz=s.nrm[2];
        switch(yaw){case 1:s.pos[0]=D-z;s.pos[2]=x;s.nrm[0]=-nz;s.nrm[2]=nx;break;case 2:s.pos[0]=W-x;s.pos[2]=D-z;s.nrm[0]=-nx;s.nrm[2]=-nz;break;
            case 3:s.pos[0]=z;s.pos[2]=W-x;s.nrm[0]=nz;s.nrm[2]=-nx;break;default:break;}
        s.pos[0]+=ox;s.pos[1]+=oy;s.pos[2]+=oz;
        for(int q=0;q<3;++q){if(first||s.pos[q]<out.mesh.boundsMin[q])out.mesh.boundsMin[q]=s.pos[q];if(first||s.pos[q]>out.mesh.boundsMax[q])out.mesh.boundsMax[q]=s.pos[q];}
        first=false;
    }
    auto Wf=Real::fromRatio(int64_t(std::lround(W*1000)),1000),Df=Real::fromRatio(int64_t(std::lround(D*1000)),1000);
    for(auto& b:out.boxes){auto p=buildingDetail::turn(b.min,yaw,Wf,Df)+origin,q=buildingDetail::turn(b.max,yaw,Wf,Df)+origin;
        b={{fxMin(p.x,q.x),fxMin(p.y,q.y),fxMin(p.z,q.z)},{fxMax(p.x,q.x),fxMax(p.y,q.y),fxMax(p.z,q.z)}};}
    for(auto& gp:out.gates)gp=buildingDetail::turn(gp,yaw,Wf,Df)+origin;
    out.mesh.vertices=std::move(m.v);
    for(size_t i=0;i<m.perMaterial.size();++i)if(!m.perMaterial[i].empty())out.mesh.parts.push_back({int(i),std::move(m.perMaterial[i])});
    return out;
}

// Backwards-compatible overload accepting a bare BuildingDetailMode.
inline StyledStructure dressStructureGeometry(const BuildingStyle& st,const std::string& kindId,uint64_t seed,Vec3 origin,uint32_t yaw,StructureSize body,BuildingDetailMode detail){
    return dressStructureGeometry(st,kindId,seed,origin,yaw,body,BuildingGenerationOptions{detail,0,0.f});
}

// The requested Width/Height/Depth are bounds on the complete finished mesh.
// Solve the *construction* dimensions, never scale the output geometry.
// Door leaves, hazard strips, support thicknesses and roof props therefore
// retain their world-space dimensions. Unachievable requests fail explicitly.
inline StyledStructure dressStructure(const BuildingStyle& st,const std::string& kindId,
                                     uint64_t seed,Vec3 origin={},uint32_t yaw=0,
                                     StructureSize size={},BuildingGenerationOptions opts={}){
    StyledStructure empty;
    const auto* kind=st.structureKind(kindId);
    if(!kind||yaw>3){empty.fitError="Unknown function or invalid orientation";return empty;}
    const float effFooting=std::clamp(opts.footingDepth>0.f?opts.footingDepth:st.foundation.footingDepth,0.f,8.f);
    if(size.width==0&&size.height==0&&size.depth==0)
        return dressStructureGeometry(st,kindId,seed,origin,yaw,{},opts);
    if(opts.detail!=BuildingDetailMode::Standard||effFooting>0.01f){
        // Solve exact above-ground constructive envelope once in Standard mode (<3 ms, footing=0),
        // then generate STRATA / LOD1-3 / sub-grade footing skirt at identical constructionSize
        // and ground-grade translation so all LODs, STRATA and TerraWeave slopes align cleanly!
        BuildingGenerationOptions refOpts{BuildingDetailMode::Standard,0,0.f,opts.windowLighting,opts.facadeSign};
        BuildingStyle refStyle=st;
        refStyle.foundation.footingDepth=0.f;
        auto ref=dressStructure(refStyle,kindId,seed,origin,yaw,size,refOpts);
        if(ref.mesh.vertices.empty())return ref;
        auto rawRef=dressStructureGeometry(refStyle,kindId,seed,{},yaw,ref.constructionSize,refOpts);
        auto out=dressStructureGeometry(st,kindId,seed,{},yaw,ref.constructionSize,opts);
        if(out.mesh.vertices.empty())return out;
        const float shift[3]={
            ref.mesh.boundsMin[0]-rawRef.mesh.boundsMin[0],
            ref.mesh.boundsMin[1]-rawRef.mesh.boundsMin[1],
            ref.mesh.boundsMin[2]-rawRef.mesh.boundsMin[2]
        };
        for(auto& v:out.mesh.vertices)for(int a=0;a<3;++a)v.pos[a]+=shift[a];
        for(int a=0;a<3;++a){out.mesh.boundsMin[a]+=shift[a];out.mesh.boundsMax[a]+=shift[a];}
        if(effFooting>0.01f){
            const Vec3 fShift{
                Real::fromRatio(int64_t(std::llround(double(shift[0])*1000.0)),1000),
                Real::fromRatio(int64_t(std::llround(double(shift[1])*1000.0)),1000),
                Real::fromRatio(int64_t(std::llround(double(shift[2])*1000.0)),1000)
            };
            for(auto& b:out.boxes){b.min+=fShift;b.max+=fShift;}
        }else{
            out.boxes=std::move(ref.boxes);
        }
        out.gates=std::move(ref.gates);
        out.fitIterations=ref.fitIterations;
        return out;
    }
    if(!std::isfinite(size.width)||!std::isfinite(size.height)||!std::isfinite(size.depth)||
       size.width<std::max(8.f,float(kind->doors)*4.f+4.f)||size.width>160.f||
       size.depth<8.f||size.depth>160.f||size.height<5.f||size.height>80.f){
        empty.fitError="Requested envelope outside allowed size range";
        return empty;
    }

    // The hull occupies less than the final bounds: legs, side modules,
    // chimneys, pylons, towers and foundations project out of the body.
    StructureSize body{std::max(5.f,size.width*0.78f),
                       std::max(2.6f,size.height*0.62f),
                       std::max(5.f,size.depth*0.78f)};
    const float targets[3]={yaw%2?size.depth:size.width,size.height,
                            yaw%2?size.width:size.depth};
    constexpr float tolerance=0.0015f;
    const BuildingGenerationOptions fitOpts{BuildingDetailMode::Standard,0,0.f,opts.windowLighting,opts.facadeSign};
    for(int attempt=0;attempt<32;++attempt){
        auto result=dressStructureGeometry(st,kindId,seed,{},yaw,body,fitOpts);
        if(result.mesh.vertices.empty()){
            empty.fitError="No valid raw architecture for the current body dimensions";
            empty.constructionSize=body;empty.fitIterations=unsigned(attempt+1);
            return empty;
        }
        float delta[3]{};
        bool aligned=true;
        for(int i=0;i<3;++i){
            const float extent=result.mesh.boundsMax[i]-result.mesh.boundsMin[i];
            if(extent<=0.f||!std::isfinite(extent)){
                empty.fitError="Degenerate generated geometry";
                return empty;
            }
            delta[i]=targets[i]-extent;
            aligned&=std::abs(delta[i])<=tolerance;
        }
        empty.fitResidual={yaw%2?delta[2]:delta[0],delta[1],yaw%2?delta[0]:delta[2]};
        empty.constructionSize=body;empty.fitIterations=unsigned(attempt+1);
        if(aligned){
            // A minimum practical gate aperture. Use *unscaled* dimensions;
            // a 12-metre envelope cannot magically compress a five-metre
            // industrial door without a physically different door design.
            if(kind->doors){
                const float cut=std::min(kind->chamfer,std::min(body.width,body.depth)*0.22f);
                const float dw=std::min(kind->doorWidth*kind->width,
                         (body.width-2*cut)/float(kind->doors)-0.6f);
                const float dh=std::min(kind->doorHeight*(kind->height.lo+kind->height.hi)*0.5f,
                         body.height-0.8f);
                if(dw<1.6f||dh<2.1f){empty.fitError="Requested size reduces gate clearance below 1.6 by 2.1 metres";return empty;}
            }
            const float translation[3]={
                float(origin.x.toDouble())-result.mesh.boundsMin[0],
                float(origin.y.toDouble())-result.mesh.boundsMin[1],
                float(origin.z.toDouble())-result.mesh.boundsMin[2]
            };
            // Rigid translation only; no alteration of vertex normals or UVs.
            for(auto& v:result.mesh.vertices)
                for(int a=0;a<3;++a)v.pos[a]+=translation[a];
            const Vec3 shift{
                Real::fromRatio(int64_t(std::llround(double(translation[0])*1000.0)),1000),
                Real::fromRatio(int64_t(std::llround(double(translation[1])*1000.0)),1000),
                Real::fromRatio(int64_t(std::llround(double(translation[2])*1000.0)),1000)
            };
            for(auto& box:result.boxes){box.min+=shift;box.max+=shift;}
            for(auto& gate:result.gates)gate+=shift;
            for(int i=0;i<3;++i){
                result.mesh.boundsMin[i]+=translation[i];
                result.mesh.boundsMax[i]+=translation[i];
            }
            result.fitIterations=unsigned(attempt+1);
            return result;
        }
        // Damped constructive fit: the XZ volume depends mainly on its base
        // footprint, with weak cross-axis and protruding module effects.
        // Damping preserves stability around seeded small-prop placement.
        const float xdelta=yaw%2?delta[2]:delta[0];
        const float zdelta=yaw%2?delta[0]:delta[2];
        body.width=std::clamp(body.width+xdelta*0.72f,4.f,180.f);
        body.depth=std::clamp(body.depth+zdelta*0.72f,4.f,180.f);
        body.height=std::clamp(body.height+delta[1]*0.58f,2.4f,90.f);
    }
    empty.fitError="Unable to fit full envelope without deforming geometry";
    return empty; // impossible envelope, discontinuous seeded layout or no convergence
}
// Backwards-compatible overload accepting a bare BuildingDetailMode.
inline StyledStructure dressStructure(const BuildingStyle& st,const std::string& kindId,
                                     uint64_t seed,Vec3 origin,uint32_t yaw,
                                     StructureSize size,BuildingDetailMode detail){
    return dressStructure(st,kindId,seed,origin,yaw,size,BuildingGenerationOptions{detail,0,0.f});
}

// Semantic LOD1..LOD3 chain for dressStructure() presets: packed into base.visualLods
// so BuildingGlbWriter::addSemanticLods() emits ONE unified .glb with shared textures
// and extras.aiverseLods (never used for STRATA single-LOD0 assets).
inline void generateStructureVisualLods(const BuildingStyle& st,const std::string& kindId,
                                        uint64_t seed,Vec3 origin,uint32_t yaw,
                                        StructureSize size,StyledStructure& base,
                                        BuildingGenerationOptions opts={}){
    if(base.mesh.vertices.empty())return;
    base.visualLods.clear();
    size_t previous=base.mesh.triangles();
    constexpr std::array<std::pair<BuildingDetailMode,float>,3> levels{{
        {BuildingDetailMode::Lod1,220.f},
        {BuildingDetailMode::Lod2,100.f},
        {BuildingDetailMode::Lod3,45.f}
    }};
    uint32_t emittedLevel=1;
    for(const auto& [mode,maxPx]:levels){
        BuildingGenerationOptions lodOpts{mode,0,opts.footingDepth,opts.windowLighting,opts.facadeSign};
        auto cand=dressStructure(st,kindId,seed,origin,yaw,size,lodOpts);
        if(cand.mesh.vertices.empty()||!cand.mesh.triangles()||
           cand.mesh.triangles()>=previous||cand.mesh.materials!=base.mesh.materials)continue;
        previous=cand.mesh.triangles();
        base.visualLods.push_back({emittedLevel++,maxPx,std::move(cand.mesh)});
    }
}
}
