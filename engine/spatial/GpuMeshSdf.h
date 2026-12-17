#pragma once
#include "GpuComputeKernel.h"
#include "MeshSdf.h"

namespace aiverse::spatial {

// GPU twin of MeshSdf / SdfVolume (SPATIUM stage 45).
//  bake:   one thread per grid point walks the uploaded FloatBoxHierarchy
//          (same stack order and pruning as MeshSdf::query), takes the
//          closest triangle with the same float closest-point code and signs
//          it with the closest feature's pseudonormal;
//  sample: trilinear samples of a baked volume at arbitrary points.
// Parity: same float formulas; values agree to float rounding (a few ulps of
// the distance) and the sign agrees except within rounding of the surface.
struct alignas(16) GpuSdfParams {
    std::array<uint32_t,4> dims{};   // nx, ny, nz, points (sample) | nodes (bake)
    std::array<float,4> origin{};    // xyz, h
    std::array<uint32_t,4> range{};  // bake: first sample, end sample (0 = all), unused, unused
};
struct GpuMeshSdfBuffers {
    gfx::BufferHandle nodes;      // GpuBoxNode
    gfx::BufferHandle order;      // uint
    gfx::BufferHandle triangles;  // MeshSdfTriangle
    gfx::BufferHandle values;     // float per grid point
};

namespace gpu_sdf_detail {
inline constexpr char kDecl[]=R"S(
struct BoxNode { vec4 lo,hi; uvec4 info; };
struct Tri { vec4 a,b,c,nFace,nAB,nBC,nCA,nA,nB,nC; };
float nodeD2(BoxNode n,vec3 p){vec3 c=clamp(p,n.lo.xyz,n.hi.xyz);vec3 d=p-c;return d.x*d.x+d.y*d.y+d.z*d.z;}
vec3 closestTri(vec3 p,vec3 a,vec3 b,vec3 c,OUT(uint) feature){
    vec3 ab=b-a,ac=c-a,ap=p-a;
    float d1=dot(ab,ap),d2=dot(ac,ap);
    if(d1<=0.0&&d2<=0.0){feature=4u;return a;}
    vec3 bp=p-b;float d3=dot(ab,bp),d4=dot(ac,bp);
    if(d3>=0.0&&d4<=d3){feature=5u;return b;}
    float vc=d1*d4-d3*d2;
    if(vc<=0.0&&d1>=0.0&&d3<=0.0){float v=d1/(d1-d3);feature=1u;return a+ab*v;}
    vec3 cp=p-c;float d5=dot(ab,cp),d6=dot(ac,cp);
    if(d6>=0.0&&d5<=d6){feature=6u;return c;}
    float vb=d5*d2-d1*d6;
    if(vb<=0.0&&d2>=0.0&&d6<=0.0){float w=d2/(d2-d6);feature=3u;return a+ac*w;}
    float va=d3*d6-d5*d4;
    if(va<=0.0&&(d4-d3)>=0.0&&(d5-d6)>=0.0){float w=(d4-d3)/((d4-d3)+(d5-d6));feature=2u;return b+(c-b)*w;}
    float den=1.0/(va+vb+vc),v=vb*den,w=vc*den;
    feature=0u;return a+ab*v+ac*w;
}
)S";
inline constexpr char kBake[]=R"S(
    uint total=p.dims.x*p.dims.y*p.dims.z;
    uint g=i+p.range.x,end=p.range.y>0u?min(p.range.y,total):total;
    if(g>=end)return;
    uint ix=g%p.dims.x,iy=(g/p.dims.x)%p.dims.y,iz=g/(p.dims.x*p.dims.y);
    vec3 q=p.origin.xyz+vec3(p.origin.w*float(ix),p.origin.w*float(iy),p.origin.w*float(iz));
    float best=3.4e38;uint bestT=0xffffffffu,bestF=0u;vec3 bestQ=vec3(0.0);
    // Keep the near node in a register. Pushing both children after a pop can
    // revisit a stale parent on lavapipe. Only deferred siblings need the stack.
    uint stack[64];uint top=0u,current=0u;
    while(p.dims.w>0u){
        BoxNode n=nodes[current];
        if(nodeD2(n,q)<=best){
            if(n.info.z==0xffffffffu){
                for(uint j=n.info.x;j<n.info.x+n.info.y;++j){
                    uint t=order[j];Tri T=tris[t];
                    uint f;vec3 c=closestTri(q,T.a.xyz,T.b.xyz,T.c.xyz,f);
                    vec3 d=q-c;float d2=d.x*d.x+d.y*d.y+d.z*d.z;
                    if(d2<best||(d2==best&&t<bestT)){best=d2;bestT=t;bestF=f;bestQ=c;}
                }
            }else{
                if(top+2u>64u)break;
                float dl=nodeD2(nodes[n.info.z],q),dr=nodeD2(nodes[n.info.w],q);
                stack[top]=dl<=dr?n.info.w:n.info.z;
                current=dl<=dr?n.info.z:n.info.w;
                ++top;
                continue;
            }
        }
        if(top==0u)break;
        --top;current=stack[top];
    }
    if(bestT==0xffffffffu){values[g]=3.4e38;return;}
    Tri T=tris[bestT];
    vec4 nrm=bestF==0u?T.nFace:bestF==1u?T.nAB:bestF==2u?T.nBC:bestF==3u?T.nCA:bestF==4u?T.nA:bestF==5u?T.nB:T.nC;
    float s=dot(q-bestQ,nrm.xyz);
    values[g]=s<0.0?-sqrt(best):sqrt(best);
)S";
inline constexpr char kSample[]=R"S(
    if(i>=p.dims.w)return;
    vec3 q=pts[i].xyz;
    uvec3 n=p.dims.xyz;
    float f[3];uint i0[3];
    for(int a=0;a<3;++a){
        float g=clamp((q[a]-p.origin[a])/p.origin.w,0.0,float(n[a]-1u));
        i0[a]=min(uint(g),n[a]>1u?n[a]-2u:0u);f[a]=n[a]>1u?g-float(i0[a]):0.0;
    }
    float c[8];
    for(uint k=0u;k<8u;++k){
        uint x=min(i0[0]+(k&1u),n.x-1u),y=min(i0[1]+((k>>1u)&1u),n.y-1u),z=min(i0[2]+(k>>2u),n.z-1u);
        c[k]=vol[(z*n.y+y)*n.x+x];
    }
    float x00=c[0]+(c[1]-c[0])*f[0],x10=c[2]+(c[3]-c[2])*f[0],x01=c[4]+(c[5]-c[4])*f[0],x11=c[6]+(c[7]-c[6])*f[0];
    float y0=x00+(x10-x00)*f[1],y1=x01+(x11-x01)*f[1];
    outv[i]=y0+(y1-y0)*f[2];
)S";
inline std::vector<GpuKernelSet::Source> sources(){
    const std::string params="uvec4 dims; vec4 origin; uvec4 range;";
    auto both=[&](std::initializer_list<GpuKernelBinding> b,const char* d,const char* body,uint32_t n){
        return GpuKernelSet::Source{gpuKernelSource(true,b,params,d,body),gpuKernelSource(false,b,params,d,body),n};
    };
    return {both({{"BoxNode","nodes"},{"uint","order"},{"Tri","tris"},{"float","values",false}},kDecl,kBake,4),
            both({{"float","vol"},{"vec4","pts"},{"float","outv",false}},"",kSample,3)};
}
} // namespace gpu_sdf_detail

class GpuMeshSdf {
    GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d){return gpuKernelSupported(d,4);}
    bool initialize(gfx::Device& d){
        if(!supported(d))return false;
        return set_.initialize(d,gpu_sdf_detail::sources(),"SPATIUM GPU mesh SDF");
    }
    // Bakes the volume described by p (dims.w = node count, origin.w = spacing).
    bool bake(gfx::Device& d,const GpuMeshSdfBuffers& b,const GpuSdfParams& p,uint32_t triangles){
        const uint64_t n=uint64_t(p.dims[0])*p.dims[1]*p.dims[2];
        if(!set_.ready(d)||!d.frameSerial()||!n||n>kMaxGpuQueryEntries||!p.dims[3]||!triangles||!(p.origin[3]>0))return false;
        if(!gpuBuffersDistinct({b.nodes,b.order,b.triangles,b.values}))return false;
        using gpu_query_detail::bufferFits;
        if(!bufferFits(d,b.nodes,size_t(p.dims[3])*sizeof(GpuBoxNode))||!bufferFits(d,b.order,size_t(triangles)*4)||
           !bufferFits(d,b.triangles,size_t(triangles)*sizeof(MeshSdfTriangle))||!bufferFits(d,b.values,size_t(n)*4))return false;
        // p.range picks [first, end) of the samples (end 0 = all); one dispatch thread per sample in it.
        const uint64_t first=p.range[0],end=p.range[1]?std::min<uint64_t>(p.range[1],n):n;
        if(first>=end)return false;
        return set_.encode(d,0,{b.nodes,b.order,b.triangles,b.values},&p,sizeof p,uint32_t(end-first));
    }
    // Trilinear samples: points float4 (xyz), out float; p.dims.w = point count.
    bool sample(gfx::Device& d,gfx::BufferHandle volume,gfx::BufferHandle points,gfx::BufferHandle out,const GpuSdfParams& p){
        if(!set_.ready(d)||!d.frameSerial()||!p.dims[0]||!p.dims[1]||!p.dims[2]||!p.dims[3]||!(p.origin[3]>0)||
           !gpuBuffersDistinct({volume,points,out}))return false;
        return set_.encode(d,1,{volume,points,out},&p,sizeof p,p.dims[3]);
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};

} // namespace aiverse::spatial
