// NEREID spectral sea of a WorldScene: the host that gives engine/render/NereidSea.h the camera, light and opaque picture of a
// Renderer3D scene. Opt-in per infinite body (NereidSceneSurface::waves). Presentation only: buoyancy, currents and queries keep
// the authored surface of the ECS body.
#pragma once
#include "engine/gfx/GpuTier.h"
#include "engine/render/NereidSea.h"
#include "engine/world/NereidWaterScene.h"
#include <functional>
#include <memory>
#include <string>

namespace aiverse::world {

class NereidSeaScene final {
public:
    /// Height of the ground in world metres at x, z, seen in steps of so many metres: the shoal and the surf before the picture
    /// shows them. Without it both come from the depth of the picture.
    using Bed=std::function<double(double x,double z,double step)>;
    void setBed(Bed bed){bed_=std::move(bed);renew_=true;}
    bool hasBed()const{return bool(bed_);}
    void advance(float seconds){if(std::isfinite(seconds)&&seconds>0)seconds_+=seconds;}
    void setTime(double seconds){if(std::isfinite(seconds))seconds_=seconds;}
    /// Everything at once, for a still.
    void setInstant(bool on){instant_=on;}

    /// Scene thread, outside a pass. true: the sea draws this frame; false: there is none or the device can not, keep the mesh.
    bool update(gfx::Device& device,const NereidWaterScene& water,float lift=0) {
        std::optional<NereidSceneSurface> found;
        water.forEachSource([&](const NereidSceneSurface& s){if(!found&&s.waves.enabled&&s.body.enabled)found=s;});
        if(!found||failed_){active_=false;return false;}
        if(renew_&&sea_)shutdown(device);
        if(!sea_) {
            renew_=false;level_=0;
            auto sea=std::make_shared<render::nereidsea::NereidSea>();
            const bool weak=gfx::isWeakMobileGpu(device.info().name);
            if(!sea->init(device,host(),weak)){error_=sea->error();sea->shutdown(device);failed_=true;active_=false;return false;}
            if(weak)sea->setWaveInterval(2);
            sea_=std::move(sea);
        }
        device_=&device;level_=found->body.surfaceY.toDouble()+lift;
        auto m=render::nereidsea::SeaModel::plane();
        const double to=double(found->waves.direction)*render::nereidsea::kPi/180;
        m.windMS=found->waves.wind;m.swell=found->waves.swell;m.clarity=found->waves.clarity;m.gravity=found->waves.gravity;m.seed=found->waves.seed;
        m.heading=std::atan2(std::cos(to),std::sin(to));        // the waves count from +Z to +X
        sea_->instant(instant_);sea_->set(m);
        active_=missed_<30&&!ortho_;                            // a renderer that takes no picture of the opaque scene; a map seen without perspective
        return active_;
    }
    /// After the scene is begun and before it is rendered.
    void draw(render::Renderer3D& renderer,Cell origin,int cellSize) {
        ortho_=renderer.camera().ortho;
        if(!active_||!sea_||!device_||ortho_)return;
        using namespace render;
        const auto lens=[this,&renderer,origin,cellSize] {
            const int w=std::max(renderer.sceneWidth(),1),h=std::max(renderer.sceneHeight(),1);
            const auto& camera=renderer.camera();const auto at=renderer.cameraPos();
            auto f=nereidsea::SeaFrame::of(camera.view(),camera.proj(float(w)/float(h),renderer.clipDepthZeroToOne()));
            f.clip=renderer.viewProj()*mat4::translate(at);     // with the jitter of a temporal resolve
            const double cell=cellSize;
            f.eye={double(at.x)+double(origin.x)*cell,1e9+double(at.y)+double(origin.y)*cell-level_,double(at.z)+double(origin.z)*cell};
            const auto& l=renderer.lighting;const auto s=normalize(l.sunDir);
            f.sun={s.x,s.y,s.z};f.zNear=camera.zNear;f.zFar=camera.zFar;f.seconds=seconds_;f.width=w;f.height=h;
            f.reach=std::max(2e4,60*std::fabs(f.eye.y-1e9));f.rowsDown=rowsDown_;
            f.lightKey=l.fogColor.x+7*l.fogColor.y+49*l.fogColor.z+343*l.zenithColor.x+2401*l.zenithColor.y+16807*l.zenithColor.z+
                       .1*l.zenithHeight+.01*l.sunGlow;
            return f;
        };
        Air air;const auto& l=renderer.lighting;
        const auto put=[](float3 c,float w){return float4{c.x,c.y,c.z,w};};
        air.sun=put(l.sunColor,l.sunIntensity);air.sky=put(l.skyColor,l.tonemap?1.f:0.f);air.fog=put(l.fogColor,l.fogDensity);
        air.zenith=put(l.skyDome?l.zenithColor:l.skyColor,std::max(l.zenithHeight,.01f));air.glow=put(l.sunGlowColor,l.skyDome?l.sunGlow:0.f);
        *air_=air;
        gfx::Device& device=*device_;
        rowsDown_=device.info().renderTargetFlipY;
        sea_->prepare(device,lens());
        renderer.requestOpaqueCapture();
        renderer.drawCustom([this,sea=sea_,rp=&renderer,f=lens()](gfx::Device& d)mutable {
            f.sheet=rp->opaqueCaptureColor();f.depth=rp->opaqueCaptureDepth();
            if(!f.sheet.valid()||!f.depth.valid()){++missed_;return;}
            missed_=0;sea->draw(d,f);
        });
    }
    /// Metres the drawn surface stands over the still sea at a world place. Presentation: cameras, spray, sounds.
    double heightAt(double x,double z)const{return active_&&sea_?sea_->heightAt({x,1e9,z}):0;}
    bool active()const{return active_;}
    const std::string& error()const{return error_;}
    const render::nereidsea::NereidSea* sea()const{return sea_.get();}
    void shutdown(gfx::Device& device){if(sea_)sea_->shutdown(device);sea_.reset();device_=nullptr;active_=false;}

private:
    struct Air {render::float4 sun,sky,fog,zenith,glow;};
    render::nereidsea::SeaHost host()const {
        render::nereidsea::SeaHost h;h.sees=true;
        h.air=[](int){return std::string(R"(
layout(std140) uniform U2 { vec4 wSun,wSky,wFog,wZenith,wGlow; };   // colours for a display; w: strength of the star, tone, density, height of the zenith, glow
// A surface lit by this light keeps colour * light / pi, as the lit shaders keep colour * light.
vec3 airSun(float r,float mu){ return rtsDecodeScene(wSun.rgb)*wSun.w*3.14159; }
// The display colour of an ambient light is deeper than daylight: foam in the shade would turn violet.
vec3 airSky(float mu){ vec3 c=rtsDecodeScene(wSky.rgb); return mix(c,vec3(dot(c,vec3(.3,.6,.1))),.45)*3.14159; }
void airHaze(vec3 d,float t,out vec3 L,out vec3 T){ float k=exp(-t*wFog.w); T=vec3(k); L=rtsDecodeScene(wFog.rgb)*(1.-k); }
vec3 seaSky(vec3 d,vec3 s,float at){ float c=max(dot(d,s),0.); return mix(rtsDecodeScene(wFog.rgb),rtsDecodeScene(wZenith.rgb),smoothstep(0.,wZenith.w,d.y))+rtsDecodeScene(wGlow.rgb)*(wGlow.w*.39*pow(c,52.)); }
vec3 seaOut(vec3 L){ return rtsEncodeScene(rtsToneScene(L,wSky.w>0.5)); }
vec3 seaScene(vec3 c){
#if AIVERSE_HDR
  return c;
#else
  c*=c; if(wSky.w<0.5) return c; vec3 y=min(c,vec3(.98)), a=2.51-2.43*y, b=.03-.59*y; return (sqrt(b*b+.56*y*a)-b)/(2.*a);
#endif
}
)");};
        h.bindAir=[air=air_](gfx::Device& d,int){d.setUniforms(2,air.get(),sizeof(Air));};
        if(bed_)h.heights=[this](render::nereidsea::Vec at,double step){return bed_(at.x*1e9,at.z*1e9,step)-level_;};
        return h;
    }
    Bed bed_;bool renew_=false,failed_=false,active_=false,instant_=false,rowsDown_=false,ortho_=false;int missed_=0;gfx::Device* device_=nullptr;
    double seconds_=0,level_=0;std::string error_;
    std::shared_ptr<Air> air_=std::make_shared<Air>();
    std::shared_ptr<render::nereidsea::NereidSea> sea_;
};

} // namespace aiverse::world
