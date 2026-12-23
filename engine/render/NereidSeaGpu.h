#pragma once
// Small RHI pieces of the NEREID spectral sea: a place in metres, a full-screen program from one shader body, a pass over own
// textures. Presentation only.
#include "Math3D.h"
#include "PortableShader.h"
#include "engine/gfx/Gfx.h"
#include <cmath>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::render::nereidsea {

/// Metres in the body's own axes, double precision: seas lie on planets 6000 km in radius.
struct Vec {
    double x=0,y=0,z=0;
    Vec operator+(Vec b)const{return {x+b.x,y+b.y,z+b.z};}
    Vec operator-(Vec b)const{return {x-b.x,y-b.y,z-b.z};}
    Vec operator*(double s)const{return {x*s,y*s,z*s};}
};
inline double dot(Vec a,Vec b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline Vec cross(Vec a,Vec b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
inline double length(Vec a){return std::sqrt(dot(a,a));}
inline Vec normalize(Vec a){const double l=length(a);return l>0?a*(1/l):Vec{0,1,0};}
inline float4 pack(Vec v,double w=0){return {float(v.x),float(v.y),float(v.z),float(w)};}
inline constexpr double kPi=3.14159265358979323846;

inline constexpr const char* kFullScreen=
    "out vec2 vUv; void main(){ vUv=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2)); gl_Position=vec4(vUv*2.-1.,0.,1.); }\n";

/// A full-screen shader with its pipeline.
class Program {
public:
    struct Desc {
        std::string fragment;
        int textures=0,uniforms=1;
        std::vector<gfx::PixelFormat> colors{gfx::PixelFormat::RGBA16F};
        gfx::BlendMode blend=gfx::BlendMode::Opaque;
        bool intoTexture=true;                  // false: a pass over the picture the camera sees
    };
    bool init(gfx::Device& dev,const char* label,Desc d) {
        const std::string glsl=portableGlsl(d.fragment),msl=portableMsl(kFullScreen,d.fragment,d.intoTexture);
        gfx::ShaderDesc s;
        s.glslVertex=kFullScreen;s.glslFragment=glsl.c_str();s.msl=msl.c_str();s.textureSlots=d.textures;s.uniformSlots=d.uniforms;s.label=label;
        shader_=dev.createShader(s);
        if(!shader_.valid()){error_=std::string(label)+": "+dev.lastError();return false;}
        gfx::PipelineDesc p;
        p.shader=shader_;p.indexType=gfx::IndexType::None;p.cull=gfx::CullMode::None;p.blend=d.blend;
        p.depthTest=p.depthWrite=false;p.label=label;
        p.colorFormat=d.colors[0];p.colorAttachmentCount=int(d.colors.size());
        for(size_t i=1;i<d.colors.size();++i)p.additionalColorFormats[i-1]=d.colors[i];
        pipeline_=dev.createPipeline(p);
        if(!pipeline_.valid())error_=std::string(label)+": "+dev.lastError();
        return pipeline_.valid();
    }
    void use(gfx::Device& dev)const{dev.setPipeline(pipeline_);}
    void shutdown(gfx::Device& dev) {
        if(pipeline_.valid())dev.destroyPipeline(pipeline_);
        if(shader_.valid())dev.destroyShader(shader_);
        pipeline_={};shader_={};
    }
    bool valid()const{return pipeline_.valid();}
    const std::string& error()const{return error_;}
private:
    std::string error_;
    gfx::ShaderHandle shader_;
    gfx::PipelineHandle pipeline_;
};

/// Opens a pass over textures of its own. The results stay, so the pass waits for its program.
inline bool openTargets(gfx::Device& dev,std::initializer_list<gfx::TextureHandle> colors,int mip=0) {
    gfx::RenderTargetPassDesc d;
    for(const auto t:colors){auto& a=d.colors[size_t(d.colorCount++)];a.texture=t;a.mipLevel=mip;a.clear=false;}
    d.requireLinkedPrograms=true;
    return dev.beginRenderTargets(d);
}
inline void drop(gfx::Device& dev,gfx::TextureHandle& t){if(t.valid())dev.destroyTexture(t);t={};}

} // namespace aiverse::render::nereidsea
