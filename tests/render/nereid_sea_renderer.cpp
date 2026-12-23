// NEREID spectral sea in the production renderer: headless GLES 3 (NEREID_SEA_GLES), Vulkan (NEREID_SEA_VULKAN) or Metal.
//   (no arguments)                               checks: picture above, at the shore and under water, LDR and HDR, heights on the
//                                                CPU against the sheets of the GPU, old scenes untouched
//   --still OUT.ppm X Y Z PITCH YAW [WIDTH HEIGHT SECONDS WIND hdr|ldr|mesh|dry]
//   --bench [WIDTH HEIGHT FRAMES]                whole frames, waited for one by one: no sea, wave mesh, spectral sea
#include "engine/render/Prisma.h"
#include "engine/render/PrismaData.h"
#include "engine/world/NereidSeaScene.h"
#include "engine/world/NereidWaterManifest.h"
#ifdef NEREID_SEA_VULKAN
#include "engine/gfx/vulkan/Vulkan.h"
#endif
#ifdef NEREID_SEA_GLES
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#endif
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

using namespace aiverse;
using namespace aiverse::render;
namespace {
void require(bool ok,const std::string& why){if(!ok)throw std::runtime_error(why);}
#ifdef NEREID_SEA_GLES
struct Context {
    EGLDisplay display=EGL_NO_DISPLAY;
    EGLSurface surface=EGL_NO_SURFACE;
    EGLContext context=EGL_NO_CONTEXT;
    bool init() {
        display=eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if(display==EGL_NO_DISPLAY||!eglInitialize(display,nullptr,nullptr)||
           !eglBindAPI(EGL_OPENGL_ES_API)) return false;
        const EGLint ca[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,0x40,EGL_NONE};
        EGLConfig config=nullptr; EGLint count=0;
        if(!eglChooseConfig(display,ca,&config,1,&count)||count<1) return false;
        const EGLint sa[]={EGL_WIDTH,16,EGL_HEIGHT,16,EGL_NONE};
        surface=eglCreatePbufferSurface(display,config,sa);
        const EGLint attrs[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
        context=eglCreateContext(display,config,EGL_NO_CONTEXT,attrs);
        return surface!=EGL_NO_SURFACE&&context!=EGL_NO_CONTEXT&&
            eglMakeCurrent(display,surface,surface,context);
    }
    ~Context() {
        if(display==EGL_NO_DISPLAY) return;
        eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
        if(context!=EGL_NO_CONTEXT) eglDestroyContext(display,context);
        if(surface!=EGL_NO_SURFACE) eglDestroySurface(display,surface);
        eglTerminate(display);
    }
};
#endif
// Land to the -Z side, a bay, an island; metres.
float ground(float x,float z) {
    const float line=-z-40+18*std::sin(x*.021f)+6*std::sin(x*.063f+1);
    float h=line>0?std::min(line*.06f+line*line*4e-4f,40.f):std::max(line*.035f,-30.f);
    const float i=(x-60)*(x-60)+(z-70)*(z-70);h=std::max(h,13*std::exp(-i*9e-4f)-7);
    return h+.18f*std::sin(x*.31f)*std::sin(z*.27f+x*.1f);
}
Mesh land(gfx::Device& d) {
    MeshBuilder b;constexpr int n=300;constexpr float step=2;
    for(int j=0;j<=n;++j)for(int i=0;i<=n;++i) {
        const float x=(float(i)-n/2)*step,z=(float(j)-n/2)*step,h=ground(x,z);
        const float3 normal=normalize(float3{ground(x-1,z)-ground(x+1,z),2,ground(x,z-1)-ground(x,z+1)});
        b.addVertex({x,h,z},normal,h>2.5f?rgba(92,120,58):rgba(205,186,140));
    }
    for(uint32_t j=0;j<n;++j)for(uint32_t i=0;i<n;++i){const uint32_t a=j*(n+1)+i,c=a+n+1;b.addTriangle(a,c,a+1);b.addTriangle(a+1,c,c+1);}
    return b.upload(d);
}
struct Image {int w=0,h=0;std::vector<uint8_t> p;
    std::array<double,3> mean(double x0,double y0,double x1,double y1)const {
        std::array<double,3> s{};size_t n=0;
        for(int y=int(y0*h);y<int(y1*h);++y)for(int x=int(x0*w);x<int(x1*w);++x,++n)for(size_t c=0;c<3;++c)s[c]+=p[(size_t(y)*size_t(w)+size_t(x))*4+c];
        for(double& v:s)v/=double(std::max<size_t>(n,1));
        return s;
    }};
struct Shot {float3 eye;float pitch=0,yaw=0;int w=320,h=180;double seconds=20;float wind=7;bool hdr=false,sea=true,spectral=true,still=false,inland=false;int bench=0;};

world::NereidManifest water(float wind,bool spectral) {
    std::string s=R"({"nereidWater":{"surfaces":[{"id":1,"kind":"ocean","shape":"infinite","surfaceY":0,"bottomY":-60)";
    if(spectral)s+=",\"waves\":{\"mode\":\"spectral\",\"wind\":"+std::to_string(int(wind))+",\"direction\":200}";
    return world::parseNereidWaterManifest(Json::parse(s+"}]}}"));
}
Image take(gfx::Device& d,const Shot& s) {
    Renderer3D r;Prisma post;world::NereidWaterScene mesh;world::NereidSeaScene sea;
    d.beginFrame(s.w,s.h);
    require(r.init(d),"renderer: "+d.lastError());
    r.setShadowQuality(ShadowQuality::Low);r.setMaterialQuality(MaterialQuality::Medium);
    if(s.hdr) {
        require(post.init(d),"PRISMA: "+d.lastError());post.setQuality(PrismaQuality::High);
        auto ps=parsePrisma(Json::parse(R"({"hdr":"on","effects":[{"type":"bloom","threshold":2,"intensity":0.1}]})"),Json());ps.hdr=HdrMode::On;post.setSettings(ps);
        post.setFixedSamplingSeed(true);
    }
    const Mesh floor=land(d);
    if(s.sea)mesh.setSurfaces(water(s.wind,s.spectral).surfaces);
    sea.setBed([&s](double x,double z,double){return s.inland?50.0:double(ground(float(x),float(z)));});sea.setInstant(!s.inland);sea.setTime(s.seconds);
    const auto colour=[&](gfx::PixelFormat f){gfx::TextureDesc t;t.width=s.w;t.height=s.h;t.format=f;t.renderTarget=true;return d.createTexture(t);};
    const auto target=colour(gfx::PixelFormat::RGBA8),depth=colour(gfx::PixelFormat::Depth);
    Image out;
    double best=1e9,total=0,work=1e9;const int frames=3+s.bench+(s.inland?30:0);
    for(int frame=0;frame<frames;++frame) {
        if(s.bench&&!s.still)sea.setTime(s.seconds+frame/60.0);
        const auto began=std::chrono::steady_clock::now();
        if(frame)d.beginFrame(s.w,s.h);
        Camera cam;cam.zNear=.1f;cam.zFar=600;cam.fovY=.95f;cam.setPose(s.eye,quat::axisAngle({0,1,0},s.yaw)*quat::axisAngle({1,0,0},s.pitch));
        r.beginScene(cam,s.w,s.h);
        r.lighting.sunDir={-.5f,.75f,.55f};r.lighting.fogDensity=.0004f;r.lighting.skyDome=true;r.setPresentationTime(float(s.seconds));
        r.drawMesh(floor,mat4{},{1,1,1,1},kDrawNoCastShadow);
        const auto fixed=[](float v){return fromQ16(int64_t(std::llround(double(v)*kQ16One)));};
        const Vec3 at{fixed(s.eye.x),fixed(s.eye.y),fixed(s.eye.z)};
        const bool drawn=sea.update(d,mesh);
        require(drawn==(s.sea&&s.spectral),"spectral sea "+sea.error());
        mesh.setSpectralDrawn(drawn);mesh.update(d,&at);mesh.draw(r,{},1);sea.draw(r,{},1);
        gfx::PassDesc pass;pass.colorTarget=target;pass.depthTarget=depth;
        r.render(pass,s.hdr?&post:nullptr);
        if(s.hdr)r.resolvePostFx();
        d.endPass();
        if(frame==frames-1)require(d.captureTexture(target,[&](int w,int h,std::vector<uint8_t> p){out.w=w;out.h=h;out.p=std::move(p);}),"capture");
        d.endFrame();
        if(s.bench&&frame>2&&frame<frames-1) {
            work=std::min(work,std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-began).count());
            d.waitIdle();const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-began).count();
            best=std::min(best,ms);total+=ms;
        }
        if(s.sea&&s.spectral)require(mesh.drawStats().surfaces==0,"the mesh of a spectral sea must not be drawn too");
    }
    if(s.inland&&s.sea)require(!sea.sea()->shown(),"no waves are counted where land reaches past the horizon");
#ifdef NEREID_SEA_GLES
    require(glGetError()==GL_NO_ERROR,"GL error");
#endif
    require(d.lastError().empty(),"device: "+d.lastError());
    for(int i=0;i<4&&!out.w;++i){d.waitIdle();d.beginFrame(s.w,s.h);d.endFrame();}      // the picture may arrive a frame later
    require(out.w==s.w&&out.h==s.h,"no picture");
    if(s.bench>1)std::printf("%dx%d %s: mean %.2f ms, best %.2f ms, best without the wait for the GPU %.2f ms\n",s.w,s.h,!s.sea?"no sea":!s.spectral?"wave mesh":s.still?"spectral sea, waves held":s.eye.y<0?"spectral sea, under water":"spectral sea",total/(s.bench-1),best,work);
    d.waitIdle();sea.shutdown(d);mesh.shutdown(d);if(s.hdr)post.shutdown();r.shutdown();d.destroyBuffer(floor.vb);d.destroyBuffer(floor.ib);d.destroyTexture(target);d.destroyTexture(depth);
    return out;
}
void heights(gfx::Device& d) {
    namespace sea=nereidsea;
    sea::SeaWaves w;sea::Program probe;sea::SeaModel m=sea::SeaModel::plane();m.windMS=8;m.heading=.7;
    d.beginFrame(16,16);
    require(w.init(d,256)&&probe.init(d,"probe",{sea::SeaWaves::glsl(0)+"in vec2 vUv; layout(location=0) out vec4 o; void main(){ vec2 q=vec2(0.); vec3 m=vec3(0.); for(int i=0;i<5;i++){ m=seaMove(q,900.,900.,.02); q=-m.xy; } float z=clamp((m.z+8.)/16.,0.,1.)*255.; o=vec4(floor(z)/255.,fract(z),0.,1.); }\n",2,2,{gfx::PixelFormat::RGBA8}}),"waves "+w.error()+probe.error());
    gfx::TextureDesc t;t.width=t.height=4;t.format=gfx::PixelFormat::RGBA8;t.renderTarget=true;const auto one=d.createTexture(t);d.endFrame();
    w.set(m);double worst=0,rms=0;int n=0;
    for(const double time:{3.0,44.0,333.0,1400.0})for(const double x:{0.0,731.5,-52000.0}) {
        const sea::Vec eye{x,m.radius+3,x*.7+11};double got=0;
        d.beginFrame(16,16);w.prepare(d,eye,3,time,true);require(sea::openTargets(d,{one}),"probe pass");
        probe.use(d);w.bind(d,0);d.draw(3);d.endPass();
        bool here=false;
        d.captureTexture(one,[&](int,int,std::vector<uint8_t> p){got=(p[0]+p[1]/255.0)/255*16-8;here=true;});d.endFrame();
        for(int i=0;i<4&&!here;++i){d.waitIdle();d.beginFrame(16,16);d.endFrame();}
        const double own=w.height(eye,900);worst=std::max(worst,std::fabs(own-got));rms+=got*got;++n;
    }
    d.waitIdle();w.shutdown(d);probe.shutdown(d);d.destroyTexture(one);
    std::printf("heights: worst %.3f m of waves %.3f m\n",worst,std::sqrt(rms/n));
    require(worst<.15&&std::sqrt(rms/n)>.1,"CPU and GPU waves differ");
}
void checks(gfx::Device& d) {
    heights(d);
    for(const bool hdr:{false,true}) {
        const std::string mode=hdr?" (HDR)":" (LDR)";
        // Over the open sea, from the beach: water under the horizon, the land above it as it was.
        Shot s;s.hdr=hdr;s.eye={0,4,-20};s.yaw=3.14159f;s.pitch=-.12f;
        const auto open=take(d,s);s.sea=false;const auto dry=take(d,s);s.sea=true;
        const auto w=open.mean(.1,.6,.5,.9),b=dry.mean(.1,.6,.5,.9);
        require(w[1]+w[2]>2*w[0]+16,"open water is green and blue"+mode);
        require(std::fabs(w[0]-b[0])+std::fabs(w[1]-b[1])+std::fabs(w[2]-b[2])>25,"the sea covers the bed"+mode);
        const auto up=open.mean(0,0,1,.3),upDry=dry.mean(0,0,1,.3);
        for(size_t c=0;c<3;++c)require(std::fabs(up[c]-upDry[c])<1.5,"the sky stays"+mode);
        // From above: land untouched, shallow water lighter than deep.
        s.eye={0,60,-30};s.pitch=-1.35f;s.yaw=0;
        const auto top=take(d,s);s.sea=false;const auto topDry=take(d,s);s.sea=true;
        const auto land=top.mean(.1,.0,.9,.05),landDry=topDry.mean(.1,.0,.9,.05);
        for(size_t c=0;c<3;++c)require(std::fabs(land[c]-landDry[c])<4,"the land stays dry"+mode);
        s.eye={0,60,170};s.pitch=-1.4f;const auto deep=take(d,s).mean(.1,.3,.4,.7);
        require(land[0]>deep[0]+20&&deep[1]>deep[0],"deep water is dark and green blue"+mode);
        // Under water: the far bed is lost in blue.
        s.eye={0,-3,40};s.yaw=3.14159f;s.pitch=.05f;const auto below=take(d,s);
        const auto u=below.mean(.2,.5,.8,.7);require(u[2]>u[0]*1.3,"under water it is blue"+mode);
    }
    {Shot s;s.eye={0,60,-30};s.pitch=-1.35f;s.inland=true;const auto with=take(d,s);s.sea=false;const auto without=take(d,s);
     const auto a=with.mean(0,0,1,1),b=without.mean(0,0,1,1);for(size_t c=0;c<3;++c)require(std::fabs(a[c]-b[c])<.5,"far inland the sea changes nothing");}
    // The wave mesh of a scene that did not ask for the spectral sea still draws.
    Shot s;s.eye={0,4,-20};s.yaw=3.14159f;s.pitch=-.12f;s.spectral=false;const auto old=take(d,s);s.sea=false;const auto dry=take(d,s);
    const auto a=old.mean(.1,.6,.5,.9),b=dry.mean(.1,.6,.5,.9);
    require(std::fabs(a[0]-b[0])+std::fabs(a[1]-b[1])+std::fabs(a[2]-b[2])>10,"the wave mesh draws");
}
} // namespace

int aiverseMain(int argc,char** argv) try {
#if defined(NEREID_SEA_GLES)
    Context context;
    if(!context.init()){std::fprintf(stderr,"no GLES 3 context\n");return 77;}
    auto d=gfx::createGLDevice(gfx::Backend::GLES3);
#elif defined(NEREID_SEA_VULKAN)
    std::string error;auto d=gfx::createVulkanDevice(gfx::VulkanWindow{},&error);
    if(!d){std::fprintf(stderr,"no Vulkan: %s\n",error.c_str());return 77;}
#else
    auto d=gfx::createMetalDevice(nullptr);
#endif
    require(bool(d),"device");
    if(argc>1&&!std::strcmp(argv[1],"--bench")) {
        Shot s;s.eye={0,4,-20};s.yaw=3.14159f;s.pitch=-.12f;s.hdr=true;s.w=argc>2?std::atoi(argv[2]):2560;s.h=argc>3?std::atoi(argv[3]):1440;s.bench=argc>4?std::atoi(argv[4]):120;
        std::printf("%s\n",d->info().name.c_str());
        s.sea=false;take(*d,s);s.sea=true;s.spectral=false;take(*d,s);s.spectral=true;s.still=true;take(*d,s);s.still=false;take(*d,s);
        s.eye={-60,-2,60};s.yaw=0;s.pitch=.2f;take(*d,s);
        return 0;
    }
    if(argc>7&&!std::strcmp(argv[1],"--still")) {
        const auto arg=[&](int i,double other){return argc>i?std::atof(argv[i]):other;};
        Shot s;s.eye={float(arg(3,0)),float(arg(4,0)),float(arg(5,0))};s.pitch=float(arg(6,0)*.0174533);s.yaw=float(arg(7,0)*.0174533);
        s.w=int(arg(8,960));s.h=int(arg(9,540));s.seconds=arg(10,20);s.wind=float(arg(11,7));
        const std::string mode=argc>12?argv[12]:"ldr";s.hdr=mode=="hdr";s.spectral=mode!="mesh";s.sea=mode!="dry";
        const auto i=take(*d,s);FILE* f=std::fopen(argv[2],"wb");require(f,"output file");
        std::fprintf(f,"P6 %d %d 255\n",i.w,i.h);for(size_t k=0;k<i.p.size();k+=4)std::fwrite(&i.p[k],1,3,f);
        std::fclose(f);return 0;
    }
    checks(*d);
    std::puts("nereid spectral sea: PASS");return 0;
} catch(const std::exception& e) {std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
