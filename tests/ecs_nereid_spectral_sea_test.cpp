// NEREID spectral sea without a GPU: the shader rewriter, the wave sum on every SIMD path, the manifest, and that a scene which
// does not ask for it is what it was.
#include "engine/render/NereidSeaHeight.h"
#include "engine/render/PortableShader.h"
#include "engine/world/NereidUnderwaterView.h"
#include "engine/world/NereidWaterManifest.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
using namespace aiverse;
namespace sea=aiverse::render::nereidsea;
static void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
static bool has(const std::string& s,const char* part){return s.find(part)!=std::string::npos;}

static void shaders() {
    const std::string vertex="layout(std140) uniform U0 { mat4 uM; vec4 uA,uB[2]; };\nout vec3 vP;\nvoid main(){ vP=uA.xyz; gl_Position=uM*vec4(vP,1.); }\n";
    const std::string fragment=
        "layout(std140) uniform U0 { mat4 uM; vec4 uA,uB[2]; };\nlayout(std140) uniform U2 { ivec4 uK; };\n"
        "uniform highp sampler2D tex0,tex3; uniform highp samplerDepth tex1;\nuniform highp sampler2DArray tex2;\nin vec3 vP;\nlayout(location=0) out vec4 o; layout(location=1) out vec4 p;\n"
        "#define TWO 2.\nvoid pair(vec2 u,out vec3 a,inout float b){ a=vec3(u,atan(u.y,u.x)); b+=mod(b,TWO); }\n"
        "void main(){ vec3 a; float b=1.; pair(vP.xy,a,b); o=texture(tex0,a.xy)+texelFetch(tex1,ivec2(gl_FragCoord.xy),0)+textureLod(tex2,a,1.)+uB[1]*float(uK.x); p=texture(tex3,a.xy); if(b<0.) discard; }\n";
    const std::string g=render::portableGlsl(fragment);
    check(!has(g,"samplerDepth")&&has(g,"uniform highp sampler2D tex0;uniform highp sampler2D tex3;")&&has(g,"uniform highp sampler2D tex1;"),"GLSL: a texture a line");
    check(render::portableGlsl("vec3 uniformly=vec3(1.,2.,3.); layout(std140) uniform U0 { vec4 a,b; };")=="vec3 uniformly=vec3(1.,2.,3.); layout(std140) uniform U0 { vec4 a,b; };","GLSL: the rest is left alone");
    const std::string m=render::portableMsl(vertex,fragment),t=render::portableMsl(vertex,fragment,true);
#if AIVERSE_MSL_SOURCE_KEPT
    check(has(m,"[[buffer(1)]]")&&has(m,"[[buffer(3)]]")&&has(m,"depth2d<float> t1 [[texture(1)]]")&&has(m,"texture2d_array<float> t2")&&has(m,"[[color(1)]]"),"MSL: slots");
    check(has(m,"s.vP=in.vP"),"MSL: what the vertex hands over reaches the fragment");
    check(has(m,"thread float3& a")&&has(m,"thread float& b")&&has(m,"discard_fragment()")&&has(m,"nsAtan(u.y,u.x)")&&!has(m,"vec3 ")&&!has(m,"texelFetch"),"MSL: names");
    check(!has(m,"o.pos.y=-o.pos.y")&&has(t,"o.pos.y=-o.pos.y"),"MSL: rows of a texture");
#endif
}
static void waves() {
    sea::WaveList w;
    for(int i=0;i<1003;++i) {
        const double a=std::fmod(i*2.399963,6.2831853),k=.0005+i*.00031;
        w.add(k*std::cos(a),k*std::sin(a),std::cos(a),std::sin(a),.03+i*.0007,std::fmod(i*.618034,1.),.7/(1+i*.05));
    }
    w.near=401;w.pad();
    check(w.size()==1004&&w.near==404,"padding");
    for(const double e:{0.,-52341.7,1e6})for(const double t:{0.,17.25,1023.9})for(const size_t n:{w.near,w.size()}) {
        const auto a=sea::sumWaves(w,n,e,e*.31-7,t,simd::SimdBackend::Scalar);
        for(const auto b:{simd::SimdBackend::Auto,simd::SimdBackend::Sse2,simd::SimdBackend::Avx2,simd::SimdBackend::Neon,simd::SimdBackend::Wasm128}) {
            const auto c=sea::sumWaves(w,n,e,e*.31-7,t,b);
            check(!std::memcmp(&a,&c,sizeof(a)),"every path gives the bits of the scalar loop");
        }
        double up=0;
        for(size_t i=0;i<n;++i)up+=std::cos(6.283185307179586*(w.kx[i]*e+w.ky[i]*(e*.31-7)-w.pace[i]*t+w.phase[i]))*w.height[i];
        check(std::fabs(up-a.up)<.03,"the quick sine follows the true one");
    }
}
static world::NereidManifest parse(const std::string& body) {
    return world::parseNereidWaterManifest(Json::parse(R"({"nereidWater":{"surfaces":[)"+body+"]}}"));
}
static bool refused(const std::string& body){try{(void)parse(body);return false;}catch(const std::exception&){return true;}}
static void manifest() {
    const std::string ocean=R"({"id":1,"kind":"ocean","shape":"infinite","surfaceY":0,"bottomY":-60)";
    const auto old=parse(ocean+"}").surfaces[0];
    check(!old.waves.enabled&&!parse(ocean+R"(,"waves":{"mode":"sines"}})").surfaces[0].waves.enabled,"off unless asked for");
    const auto s=parse(ocean+R"(,"waves":{"mode":"spectral","wind":12,"direction":90,"swell":0.5,"clarity":1,"gravity":3.7,"seed":9}})").surfaces[0];
    check(s.waves.enabled&&s.waves.wind==12&&s.waves.direction==90&&s.waves.swell==.5f&&s.waves.clarity==1&&std::fabs(s.waves.gravity-3.7f)<1e-3f&&s.waves.seed==9,"keys");
    check(!world::sameNereidSceneSurface(old,s),"a change of the waves is a change of the surface");
    check(refused(ocean+R"(,"waves":{"mode":"fft"}})")&&refused(ocean+R"(,"waves":{"wind":3}})")&&refused(ocean+R"(,"waves":{"mode":"spectral","wind":400}})"),"bad keys");
    check(refused(R"({"id":2,"kind":"lake","shape":"box","center":[0,0,0],"halfExtents":[9,9],"surfaceY":0,"bottomY":-4,"waves":{"mode":"spectral"}})"),"only an infinite body");
    check(refused(ocean+R"(,"waves":{"mode":"spectral"}},)"+std::string(R"({"id":2,"kind":"ocean","shape":"infinite","surfaceY":0,"bottomY":-60,"waves":{"mode":"spectral"}})")),"one sea");
    // Under water the sea draws its own water: nothing is left for the compositor, for the wave mesh all is as it was.
    const Vec3 eye{0_fx,-5_fx,0_fx};
    const auto a=world::sampleNereidUnderwater({old},eye),b=world::sampleNereidUnderwater({s},eye);
    check(a.submerged&&a.surfaceBlend==1&&b.submerged&&b.surfaceBlend==0&&b.absorption==0&&b.transmission==1,"one owner of the water before the eye");
}
int main() try {shaders();waves();manifest();std::puts("nereid spectral sea, CPU: PASS");return 0;}
catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
