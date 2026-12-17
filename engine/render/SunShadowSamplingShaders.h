// One virtual-shadow comparison/filter body for GLSL and MSL. Explicit
// opt-in source injection for native lit-mesh and model variants; ordinary
// shader source, sampler ABI and GLES/WebGL permutations remain unchanged.
// Host must supply current-frame verified atlas/table and the appended U1
// tail (after the existing 25 reflection-probe rows). No implicit activation.
#pragma once
#include "SunShadowSampling.h"
#include "SunShadowSelectionShaders.h"
#include <string>
#include <string_view>

namespace aiverse::render::sun_vsm_sampling_shader {
inline constexpr char glslStruct[]=R"(
struct SunVsmSampleU {
    vec4 right,up,towardsSun,depthRange,source,layoutInfo;
    vec4 windows[8];
};
)";
inline constexpr char metalStruct[]=R"(
struct SunVsmSampleU {
    float4 right,up,towardsSun,depthRange,source,layoutInfo;
    float4 windows[8];
};
)";
inline constexpr char body[]=R"(
VSM_FN int vsmPageSlot(VSM_U,ivec2 page,int level,VSM_TEXTURES){
    vec4 win=u.windows[level];
    vec2 localPage=vec2(page)-win.xy;
    if(VSM_WINDOW_MISS(localPage))return -1;
    ivec2 wrapped=(page%128+128)%128;
    ivec4 entry=ivec4(floor(VSM_TABLE(wrapped,level)*255.0+.5));
    int slot=entry.x+256*entry.y;
    if(entry.w<128||entry.z!=0||slot<0||slot>=int(u.layoutInfo.z))return -1;
    return slot;
}
VSM_FN float vsmStoredDepth(VSM_U,ivec2 local,int slot,VSM_TEXTURES){
    int columns=int(u.layoutInfo.x),rows=int(u.layoutInfo.y);
    if(columns<1||rows<1)return -1.0;
    int topRow=slot/columns;
    ivec2 physical=ivec2((slot%columns)*128+local.x,
        u.layoutInfo.w>.5?topRow*128+127-local.y:(rows-1-topRow)*128+local.y);
    float z=VSM_ATLAS(physical);
    return z>=0.0&&z<=1.0?z:-1.0;
}
VSM_FN vec2 vsmReceiverGradient(VSM_U,vec3 normal){
    float range=u.depthRange.y-u.depthRange.x;
    float nz=dot(normal,u.towardsSun.xyz);
    if(abs(nz)<1.e-7||range<=0.0)return vec2(0.0);
    vec2 gradient=vec2(dot(normal,u.right.xyz),dot(normal,u.up.xyz))/nz/range;
    // Same physical receiver-plane bound as shadowAtSurfaceNear:
    // no more than 2m of depth per metre in the light plane.
    float slopeLimit=2.0/range;
    float slope=length(gradient);
    if(!VSM_FINITE(vec2(slope,range)))return vec2(0.0);
    if(slope>slopeLimit)gradient*=slopeLimit/slope;
    return gradient;
}
VSM_FN float vsmFilterLevel(VSM_U,vec2 q,float d,vec2 gradient,int level,VSM_FILTER_TEXTURES){
    // A mismatched frame packet must never sample only half a split shadow.
#if defined(VSM_SPLIT_LAYER)
    if(u.source.w!=1.0)return -1.0;
#else
    if(u.source.w!=0.0)return -1.0;
#endif
    vec4 win=u.windows[level];
    if(VSM_OUTSIDE(floor(VSM_DIV(q,win.z))-win.xy)||!(d>=0.0&&d<=1.0))return -1.0;
    vec2 center=VSM_DIV(q,win.w)-.5;
    // Keep absolute texel arithmetic within the float half-texel precision
    // envelope before converting to signed integer coordinates. Distant
    // levels outside this envelope retry coarser or use the cascade.
    if(!VSM_FINITE(center)||abs(center.x)>4194300.0||abs(center.y)>4194300.0)return -1.0;
    ivec2 base=ivec2(floor(center));
    float result=0.0,weight=0.0;
    // A 4x4 footprint spans at most 2x2 pages. Cache translations only
    // inside this filter attempt, never across levels, pixels or frames.
    // Floor signed absolute coordinates once; offsets from origin are >=0.
    ivec2 first=base-ivec2(1);
    ivec2 origin=ivec2(floor(vec2(first)/128.0));
    ivec2 firstLocal=first-origin*128;
    ivec4 slots=ivec4(-2);
#if defined(VSM_SPLIT_LAYER)
    ivec4 dynamicSlots=ivec4(-2);
#endif
    // Keep tap order, weights and per-texel depth checks unchanged.
    // Zero-weight taps do not require a page. No mixing fallback per tap.
    // GLSL division is not correctly rounded (NVIDIA Vulkan), so such a tap can get a tiny positive weight.
    for(int y=-1;y<=2;++y)for(int x=-1;x<=2;++x){
        ivec2 texel=base+ivec2(x,y);
        vec2 delta=vec2(texel)-center;
        vec2 w=max(vec2(0.0),2.0-abs(delta));
        float a=w.x*w.y;
        if(a<=1.e-4)continue;
        ivec2 local=firstLocal+ivec2(x+1,y+1);
        ivec2 offset=local/128;
        int key=offset.x+2*offset.y;
        int slot=slots[key];
        if(slot==-2){
            slot=vsmPageSlot(u,origin+offset,level,atlas,table);
            if(slot<0)return -1.0;
            slots[key]=slot;
        }
        float z=vsmStoredDepth(u,local-offset*128,slot,atlas,table);
        if(z<0.0)return -1.0;
#if defined(VSM_SPLIT_LAYER)
        int ds=dynamicSlots[key];
        if(ds==-2){
            ds=vsmPageSlot(u,origin+offset,level,dynamicAtlas,dynamicTable);
            if(ds<0)return -1.0;
            dynamicSlots[key]=ds;
        }
        float dz=vsmStoredDepth(u,local-offset*128,ds,dynamicAtlas,dynamicTable);
        if(dz<0.0)return -1.0;
        z=min(z,dz); // union before comparison and PCF, never after
#endif
        float compare=d+dot(gradient,delta*win.w);
        result+=step(compare,z)*a;weight+=a;
    }
    return weight>0.0?result/weight:-1.0;
}
VSM_FN float sunVsmVisibility(VSM_U,vec3 world,vec3 normal,float distanceToEye,
                             float footprint,VSM_FILTER_TEXTURES){
    if(u.depthRange.w<.5||!VSM_FINITE(vec4(world,footprint))||
       !VSM_FINITE(vec4(normal,distanceToEye)))return -1.0;
    float nlen=length(normal);
    float range=u.depthRange.y-u.depthRange.x;
    if(!(nlen>1.e-7&&range>0.0))return -1.0;
    normal/=nlen;
    vec3 q=vsmLight(world,u.right.xyz,u.up.xyz,u.towardsSun.xyz);
    if(q.z<u.depthRange.x||q.z>u.depthRange.y)return -1.0;
    int selected=vsmChooseLevel(q.xy,distanceToEye,footprint,u.windows);
    if(selected<0)return -1.0;
    vec2 gradient=vsmReceiverGradient(u,normal);
    float k=1.0-clamp(dot(normal,u.towardsSun.xyz),0.0,1.0);
    // Bound attempts to desired level plus two coarser complete filters.
    for(int retry=0;retry<3;++retry){
        int l=selected+retry;
        if(l>=8)break;
        float texel=u.windows[l].w;
        vec3 p=vsmLight(world+normal*(texel*u.depthRange.z*(.35+k)),
                        u.right.xyz,u.up.xyz,u.towardsSun.xyz);
        float d=(u.depthRange.y-p.z)/range-.25*texel/range;
        float visibility=vsmFilterLevel(u,p.xy,d,gradient,l,VSM_FILTER_ARGS);
        if(visibility>=0.0)return visibility;
    }
    return -1.0;
}
// Exactly the same equal-depth neighbour footprint used by feedback. Use
// the current receiver clip position rather than derivatives across a
// silhouette or another virtual page. No derivative in miss branches.
VSM_FN float sunVsmFootprint(VSM_U,vec3 world,VSM_MAT vp,VSM_MAT inv){
    if(any(VSM_SMALL_SOURCE(u.source.xy)))return -1.0;
    vec4 c=vp*vec4(world,1.0);
    if(!vsmWorldValid(c))return -1.0;
    vec3 ndc=c.xyz/c.w;
    vec2 uv=ndc.xy*.5+.5;
    float depth=u.source.z>.5?ndc.z:ndc.z*.5+.5;
    if(!(depth>=0.0&&depth<1.0))return -1.0;
    vec4 h=vsmWorld(inv,uv,depth,u.source.z);
    vec4 hx=vsmWorld(inv,uv+vec2(1.0/u.source.x,0.0),depth,u.source.z);
    vec4 hy=vsmWorld(inv,uv+vec2(0.0,1.0/u.source.y),depth,u.source.z);
    if(!vsmWorldValid(h)||!vsmWorldValid(hx)||!vsmWorldValid(hy))return -1.0;
    vec2 q=vsmLight(h.xyz/h.w,u.right.xyz,u.up.xyz,u.towardsSun.xyz).xy;
    vec2 qx=vsmLight(hx.xyz/hx.w,u.right.xyz,u.up.xyz,u.towardsSun.xyz).xy;
    vec2 qy=vsmLight(hy.xyz/hy.w,u.right.xyz,u.up.xyz,u.towardsSun.xyz).xy;
    return max(length(qx-q),length(qy-q));
}
)";
inline std::string glslHelpers(bool dualCap=false){
    std::string s=R"(
#define VSM_FN
#define VSM_MAT mat4
#define VSM_WINDOWS vec4 windows[8]
#define VSM_FINITE(v) (!any(isnan(v))&&!any(isinf(v)))
#define VSM_OUTSIDE(v) (any(lessThan(v,vec2(1.0)))||any(greaterThanEqual(v,vec2(127.0))))
#define VSM_WINDOW_MISS(v) (any(lessThan(v,vec2(0.0)))||any(greaterThanEqual(v,vec2(128.0))))
#define VSM_SMALL_SOURCE(v) lessThan(v,vec2(1.0))
#define VSM_U SunVsmSampleU u
#define VSM_TEXTURES highp sampler2D atlas,highp sampler2DArray table
#define VSM_TABLE(p,l) texelFetch(table,ivec3(p,l),0)
#define VSM_ATLAS(p) texelFetch(atlas,p,0).r
#define VSM_DIV(a,b) ((a)/(b))
)";
    s+=dualCap?R"(
#define VSM_SPLIT_LAYER 1
#define VSM_FILTER_TEXTURES VSM_TEXTURES,highp sampler2D dynamicAtlas,highp sampler2DArray dynamicTable
#define VSM_FILTER_ARGS atlas,table,dynamicAtlas,dynamicTable
)":R"(
#define VSM_FILTER_TEXTURES VSM_TEXTURES
#define VSM_FILTER_ARGS atlas,table
)";
    s+=sun_vsm_selection_shader::source;s+=body;
    s+=R"(
#undef VSM_FN
#undef VSM_MAT
#undef VSM_WINDOWS
#undef VSM_FINITE
#undef VSM_OUTSIDE
#undef VSM_WINDOW_MISS
#undef VSM_SMALL_SOURCE
#undef VSM_U
#undef VSM_TEXTURES
#undef VSM_FILTER_TEXTURES
#undef VSM_FILTER_ARGS
#undef VSM_SPLIT_LAYER
#undef VSM_TABLE
#undef VSM_ATLAS
#undef VSM_DIV
)";
    return s;
}
inline std::string metalHelpers(bool dualCap=false){
    std::string s=R"(
#define vec2 float2
#define vec3 float3
#define vec4 float4
#define ivec2 int2
#define ivec4 int4
#define VSM_FN inline
#define VSM_MAT float4x4
#define VSM_WINDOWS constant float4* windows
#define VSM_FINITE(v) all(isfinite(v))
#define VSM_OUTSIDE(v) (any((v)<float2(1.0))||any((v)>=float2(127.0)))
#define VSM_WINDOW_MISS(v) (any((v)<float2(0.0))||any((v)>=float2(128.0)))
#define VSM_SMALL_SOURCE(v) ((v)<float2(1.0))
#define VSM_U constant SunVsmSampleU& u
#define VSM_TEXTURES depth2d<float> atlas,texture2d_array<float,access::read> table
#define VSM_TABLE(p,l) table.read(uint2(p),uint(l),0)
#define VSM_ATLAS(p) atlas.sample(sunVsmNearest,(float2(p)+.5)/(u.layoutInfo.xy*128.0),metal::level(0))
constexpr sampler sunVsmNearest(coord::normalized,address::clamp_to_edge,filter::nearest);
// MSL '/' is not correctly rounded; texel centres must match GLSL exactly,
// or a zero-weight PCF tap across a page edge demands a missing page.
#define VSM_DIV(a,b) metal::precise::divide(a,b)
)";
    s+=dualCap?R"(
#define VSM_SPLIT_LAYER 1
#define VSM_FILTER_TEXTURES VSM_TEXTURES,depth2d<float> dynamicAtlas,texture2d_array<float,access::read> dynamicTable
#define VSM_FILTER_ARGS atlas,table,dynamicAtlas,dynamicTable
)":R"(
#define VSM_FILTER_TEXTURES VSM_TEXTURES
#define VSM_FILTER_ARGS atlas,table
)";
    s+=sun_vsm_selection_shader::source;s+=body;
    s+=R"(
#undef VSM_FN
#undef VSM_MAT
#undef VSM_WINDOWS
#undef VSM_FINITE
#undef VSM_OUTSIDE
#undef VSM_WINDOW_MISS
#undef VSM_SMALL_SOURCE
#undef VSM_U
#undef VSM_TEXTURES
#undef VSM_FILTER_TEXTURES
#undef VSM_FILTER_ARGS
#undef VSM_SPLIT_LAYER
#undef VSM_TABLE
#undef VSM_ATLAS
#undef VSM_DIV
#undef vec2
#undef vec3
#undef vec4
#undef ivec2
#undef ivec4
)";
    return s;
}
inline bool once(std::string& s,std::string_view from,std::string_view to){
    const auto pos=s.find(from);
    if(pos==std::string::npos||s.find(from,pos+from.size())!=std::string::npos)return false;
    s.replace(pos,from.size(),to);return true;
}
// Web builds carry no MSL (Renderer3DModels buildMsl): a Metal edit on an empty source is a no-op, never a
// refusal, so WebGPU gets the same GLSL receiver variants as Vulkan.
inline bool onceMsl(std::string& m,std::string_view from,std::string_view to){return m.empty()||once(m,from,to);}
// Exactly one model sun-shadow call, at the ordinary or MACRO-refined
// receiver position, becomes the VSM call with the same arguments.
inline bool onceModelShadowCall(std::string& s,bool metal){
    if(metal&&s.empty())return true;
    const char* positions[]={metal?"in.wpos":"v_wpos","macroHit.position"};
    std::string found,to;size_t count=0;
    for(const char* position:positions)for(const char* displaced:{"false","true"}){
        const std::string args=metal?
            std::string("f, ")+position+", shadowNormal, in.pos.xy, tex0, s0, m.emissive.w, tex24, "+displaced+", thin > 0.0f":
            std::string(position)+", shadowNormal, m_emissive.w, "+displaced+", thin > 0.0";
        const std::string from="shadowCascadeAt("+args+")";
        for(size_t pos=s.find(from);pos!=std::string::npos;pos=s.find(from,pos+from.size())){
            ++count;found=from;to="sunVsmCascadeAt("+args+(metal?", tex25, tex26)":")");
        }
    }
    return count==1&&once(s,found,to);
}
inline bool extendFrame(std::string& s,bool model,bool metal){
    if(metal&&s.empty())return true;
    const std::string far=metal?"float4 sunFar; };":"vec4 u_sunFar; };";
    const std::string base=metal?"float4 sunFar; float4 vsmProbePadding[25]; SunVsmSampleU vsm; };":
        "vec4 u_sunFar; vec4 u_vsmProbePadding[25]; SunVsmSampleU u_vsm; };";
    if(!once(s,far,base))return false;
    if(model){
        const std::string probes=metal?"float4 reflectionProbe[25]; };":"vec4 u_reflectionProbe[25]; };";
        const std::string tail=metal?"float4 reflectionProbe[25]; SunVsmSampleU vsm; };":
            "vec4 u_reflectionProbe[25]; SunVsmSampleU u_vsm; };";
        if(!once(s,probes,tail))return false;
    }
    s.insert(0,metal?std::string("#include <metal_stdlib>\nusing namespace metal;\n")+metalStruct:glslStruct);
    return true;
}
inline constexpr char glslCascadeAnchor[]=
    "float shadowCascadeAt(vec3 wpos, vec3 n, float diffusion) { return shadowCascadeAt(wpos, n, diffusion, false, false); }\n";
inline constexpr char metalCascadeAnchor[]=
    "static float shadowCascadeAt(constant U1& f, float3 wpos, float3 n, float2 fragCoord, depth2d<float> sm, sampler ss, float diffusion, depth2d<float> fm) { return shadowCascadeAt(f, wpos, n, fragCoord, sm, ss, diffusion, fm, false, false); }\n";

// The ordinary near/far result is evaluated first in these reference
// variants: do not introduce a nonuniform branch around its derivatives.
// Optimizing that fallback is a later measured production task. Displaced
// and thin-sheet receivers retain the conventional path for now.
inline bool injectReceiverVariant(std::string& vs,std::string& fs,std::string& msl,bool model,bool dualCap=false){
    std::string v=vs,g=fs,m=msl;
    if(!extendFrame(v,model,false)||!extendFrame(g,model,false)||!extendFrame(m,model,true))return false;
    std::string gw=std::string(glslCascadeAnchor)+glslHelpers(dualCap)+R"(
uniform highp sampler2D tex25;
uniform highp sampler2DArray tex26;
float sunVsmCascadeAt(vec3 wpos,vec3 n,float diffusion,bool displacedPlane,bool thinSheet){
    float fallback=shadowCascadeAt(wpos,n,diffusion,displacedPlane,thinSheet);
    if(u_quality.y<.5||u_vsm.depthRange.w<.5||displacedPlane||thinSheet||diffusion>0.0)return fallback;
    float footprint=sunVsmFootprint(u_vsm,wpos,u_viewProj,u_invViewProj);
    float v=sunVsmVisibility(u_vsm,wpos,n,length(wpos-u_camPos.xyz),footprint,tex25,tex26);
    return v>=0.0?v:fallback;
}
float sunVsmCascadeAt(vec3 wpos,vec3 n,float diffusion){
    return sunVsmCascadeAt(wpos,n,diffusion,false,false);
}
)";
    std::string mw=std::string(metalCascadeAnchor)+metalHelpers(dualCap)+R"(
static float sunVsmCascadeAt(constant U1& f,float3 wpos,float3 n,float2 fragCoord,
    depth2d<float> sm,sampler ss,float diffusion,depth2d<float> fm,bool displacedPlane,bool thinSheet,
    depth2d<float> atlas,texture2d_array<float,access::read> table){
    float fallback=shadowCascadeAt(f,wpos,n,fragCoord,sm,ss,diffusion,fm,displacedPlane,thinSheet);
    if(f.quality.y<.5||f.vsm.depthRange.w<.5||displacedPlane||thinSheet||diffusion>0.0)return fallback;
    float footprint=sunVsmFootprint(f.vsm,wpos,f.viewProj,f.invViewProj);
    float v=sunVsmVisibility(f.vsm,wpos,n,length(wpos-f.camPos.xyz),footprint,atlas,table);
    return v>=0.0?v:fallback;
}
)";
    if(dualCap){
        if(!once(gw,"uniform highp sampler2DArray tex26;","uniform highp sampler2DArray tex26;\nuniform highp sampler2D tex27;\nuniform highp sampler2DArray tex28;")||
           !once(gw,"footprint,tex25,tex26);","footprint,tex25,tex26,tex27,tex28);")||
           !once(mw,"depth2d<float> atlas,texture2d_array<float,access::read> table){",
                    "depth2d<float> atlas,texture2d_array<float,access::read> table,depth2d<float> dynamicAtlas,texture2d_array<float,access::read> dynamicTable){")||
           !once(mw,"footprint,atlas,table);","footprint,atlas,table,dynamicAtlas,dynamicTable);"))return false;
    }
    if(!once(g,glslCascadeAnchor,gw)||!onceMsl(m,metalCascadeAnchor,mw))return false;
    // Native direct argument path only. ICB/mesh-stage promotion needs its
    // own table binding/validation and is forbidden for this permutation.
    if(!m.empty())m.insert(0,"#if defined(AIVERSE_ICB_PBR) || defined(AIVERSE_MESH_STAGE)\n#error VSM direct receiver variant only\n#endif\n");
    const std::string nativeArgs="depth2d<float> tex24 [[texture(24)]],\n"
        "                        depth2d<float> tex25 [[texture(25)]],\n"
        "                        texture2d_array<float,access::read> tex26 [[texture(26)]]";
    if(!onceMsl(m,"depth2d<float> tex24 [[texture(24)]]",nativeArgs))return false;
    if(model){
        // MACRO appearance/relief variants move the receiver to the refined
        // hit (macroHit.position) and analytic grains mark a displaced plane;
        // sunVsmCascadeAt keeps the conventional result for displaced planes.
        if(!onceModelShadowCall(g,false)||!onceModelShadowCall(m,true))return false;
    }else{
        // Two branches of the lit mesh (mobile single-compare is never
        // admitted by the host, but keep the injected source complete).
        const std::string from="shadowCascadeAt(v_wpos, n, 0.0)";
        const std::string to="sunVsmCascadeAt(v_wpos, n, 0.0)";
        const auto first=g.find(from),second=first==std::string::npos?first:g.find(from,first+from.size());
        if(second==std::string::npos||g.find(from,second+from.size())!=std::string::npos)return false;
        g.replace(second,from.size(),to);g.replace(first,from.size(),to);
        if(!onceMsl(m,"texture2d<float> hf, sampler hs, depth2d<float> fm) {\n    return u.params.z",
            "texture2d<float> hf, sampler hs, depth2d<float> fm, depth2d<float> atlas, texture2d_array<float,access::read> table) {\n    return u.params.z")||
           !onceMsl(m,"shadowCascadeAt(f, wpos, n, fragCoord, sm, ss, 0.0, fm)",
            "sunVsmCascadeAt(f, wpos, n, fragCoord, sm, ss, 0.0, fm, false, false, atlas, table)")||
           !onceMsl(m,"shadowFactor(u, f, in.wpos, n, in.pos.xy, tex0, s0, tex3, s3, tex24)",
            "shadowFactor(u, f, in.wpos, n, in.pos.xy, tex0, s0, tex3, s3, tex24, tex25, tex26)"))return false;
    }
    if(dualCap){
        if(!onceMsl(m,"texture2d_array<float,access::read> tex26 [[texture(26)]]",
                   "texture2d_array<float,access::read> tex26 [[texture(26)]],\n"
                   "depth2d<float> tex27 [[texture(27)]],\n"
                   "texture2d_array<float,access::read> tex28 [[texture(28)]]"))return false;
        if(model){
            if(!onceMsl(m,"thin > 0.0f, tex25, tex26)","thin > 0.0f, tex25, tex26, tex27, tex28)"))return false;
        }else{
            if(!onceMsl(m,"texture2d_array<float,access::read> table) {\n    return u.params.z",
                       "texture2d_array<float,access::read> table, depth2d<float> dynamicAtlas, texture2d_array<float,access::read> dynamicTable) {\n    return u.params.z")||
               !onceMsl(m,"false, false, atlas, table)","false, false, atlas, table, dynamicAtlas, dynamicTable)")||
               !onceMsl(m,"tex3, s3, tex24, tex25, tex26)","tex3, s3, tex24, tex25, tex26, tex27, tex28)"))return false;
        }
    }
    vs.swap(v);fs.swap(g);msl.swap(m);return true;
}
// Native terrain keeps its ordinary near-map fallback (not the model
// cascade) and existing terrainShadow/cloud/material composition.
inline bool injectTerrainReceiverVariant(std::string& vs,std::string& fs,std::string& msl,bool split){
    std::string v=vs,g=fs,m=msl;
    if(!extendFrame(v,false,false)||!extendFrame(g,false,false)||!extendFrame(m,false,true))return false;
    const std::string ga="float shadowAt(vec3 wpos, vec3 n) { return shadowAtSurface(wpos, n, 0.0); }\n";
    const std::string ma="float shadowAt(constant U1& f, float3 wpos, float3 n, float2 fragCoord, depth2d<float> sm, sampler ss) { return shadowAtSurface(f, wpos, n, fragCoord, sm, ss, 0.0); }\n";
    std::string gw=ga+glslHelpers(split)+R"(
uniform highp sampler2D tex25;
uniform highp sampler2DArray tex26;
float sunVsmTerrainAt(vec3 wpos,vec3 n){
    float fallback=shadowAt(wpos,n);
    if(u_quality.y<.5||u_vsm.depthRange.w<.5)return fallback;
    float footprint=sunVsmFootprint(u_vsm,wpos,u_viewProj,u_invViewProj);
    float v=sunVsmVisibility(u_vsm,wpos,n,length(wpos-u_camPos.xyz),footprint,tex25,tex26);
    return v>=0.0?v:fallback;
}
)";
    std::string mw=ma+metalHelpers(split)+R"(
static float sunVsmTerrainAt(constant U1& f,float3 wpos,float3 n,float2 fragCoord,
    depth2d<float> sm,sampler ss,depth2d<float> atlas,texture2d_array<float,access::read> table){
    float fallback=shadowAt(f,wpos,n,fragCoord,sm,ss);
    if(f.quality.y<.5||f.vsm.depthRange.w<.5)return fallback;
    float footprint=sunVsmFootprint(f.vsm,wpos,f.viewProj,f.invViewProj);
    float v=sunVsmVisibility(f.vsm,wpos,n,length(wpos-f.camPos.xyz),footprint,atlas,table);
    return v>=0.0?v:fallback;
}
)";
    std::string args="depth2d<float> tex25 [[texture(25)]], texture2d_array<float,access::read> tex26 [[texture(26)]]";
    std::string call="sunVsmTerrainAt(f, in.wpos, n, in.pos.xy, tex0, s0, tex25, tex26)";
    if(split){
        if(!once(gw,"uniform highp sampler2DArray tex26;","uniform highp sampler2DArray tex26;\nuniform highp sampler2D tex27;\nuniform highp sampler2DArray tex28;")||
           !once(gw,"footprint,tex25,tex26);","footprint,tex25,tex26,tex27,tex28);")||
           !once(mw,"texture2d_array<float,access::read> table){","texture2d_array<float,access::read> table,depth2d<float> dynamicAtlas,texture2d_array<float,access::read> dynamicTable){")||
           !once(mw,"footprint,atlas,table);","footprint,atlas,table,dynamicAtlas,dynamicTable);"))return false;
        args+=", depth2d<float> tex27 [[texture(27)]], texture2d_array<float,access::read> tex28 [[texture(28)]]";
        call="sunVsmTerrainAt(f, in.wpos, n, in.pos.xy, tex0, s0, tex25, tex26, tex27, tex28)";
    }
    if(!once(g,ga,gw)||!onceMsl(m,ma,mw)||
       !once(g,"? shadowAt(v_wpos, n) :","? sunVsmTerrainAt(v_wpos, n) :")||
       !once(g,"min(shadowAt(v_wpos, n), terrainShadow","min(sunVsmTerrainAt(v_wpos, n), terrainShadow")||
       !onceMsl(m,"depth2d<float> tex0 [[texture(0)]], sampler s0 [[sampler(0)]],",
                "depth2d<float> tex0 [[texture(0)]], sampler s0 [[sampler(0)]], "+args+",")||
       !onceMsl(m,"shadowAt(f, in.wpos, n, in.pos.xy, tex0, s0)",call))return false;
    vs.swap(v);fs.swap(g);msl.swap(m);return true;
}
} // namespace aiverse::render::sun_vsm_sampling_shader
