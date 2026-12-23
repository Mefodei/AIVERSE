#pragma once
// NEREID spectral sea, the picture: from orbit down to ripples of a centimetre and from under the water, on a plane or a planet.
//
//   surface   a round grid that goes with the eye, finer towards it, moved by the waves of NereidSeaWaves.h
//   shore     where the ground lies below the sea there is water, to the pixel at any distance. The bed is seen through the
//             water: bent, absorbed colour by colour, with the light the waves gather on it
//   light     mirror of the sky as it stands, glitter of the star from the slopes too small to see (Cox & Munk 1954, Bruneton
//             et al. 2010), the colour of the water below, foam where the surface folds and in the surf
//   below     the same surface seen from under it with the round window of the sky, the water between the eye and what it sees
//
// It knows no scene and no game. The host gives the air, the way its depth is stored, heights of the ground for the shoal
// (SeaHost) and once a frame the eye, the lens and the pictures of the ground (SeaFrame). NereidSeaScene.h is the host of a
// Renderer3D scene. Presentation only.
#include "NereidSeaWaves.h"
#include <array>
#include <chrono>
#include <cstdint>
#include <functional>

namespace aiverse::render::nereidsea {

struct SeaHost {
    /// GLSL (PortableShader.h) `vec3 place(vec3)`, metres from the eye over `unit` to the space of the clip matrix, and `float unplace(float)`, its way back along a ray.
    std::string place="vec3 place(vec3 p){ return p; }\nfloat unplace(float d){ return d; }\n";
    /// GLSL of the air; its textures start at slot `first`, its block is U2. Light in one linear measure:
    ///   vec3 airSun(float r,float mu)                      the star, r from the centre, mu sine of its height
    ///   vec3 airSky(float mu)                              the whole sky on level ground
    ///   void airHaze(vec3 d,float t,out vec3 L,out vec3 T) what t metres of air add and let through
    ///   vec3 seaSky(vec3 d,vec3 s,float at)                the sky along d, y up, star at s, eye `at` metres high
    ///   vec3 seaOut(vec3 L)                                to what the scene pass keeps
    ///   vec3 seaScene(vec3 c)                              and back; only for a host whose `sees` is true
    std::function<std::string(int first)> air;
    std::function<void(gfx::Device&,int first)> bindAir;
    int airTextures=0;
    /// Height of the ground over the radius at a unit direction, seen in steps of so many metres. May change while tiles
    /// arrive. Without it the depth is taken from the pictures: no shoal in the waves themselves.
    std::function<double(Vec direction,double step)> heights;
    /// true: SeaFrame::sheet is the picture of the scene without the sea, in its own light. false: a sheet of the ground, colour and
    /// height over the sea (6e4: nothing there), which works at any distance.
    bool sees=false;
    /// true: `air` also has `vec3 seaLamp(vec3 p,vec3 n)`, what a lamp of the host casts on a surface at p, metres from the eye, and
    /// `vec3 seaLampShine(vec3 p,vec3 n,float k)`, its reflection in water, k the sharpness.
    bool lamp=false;
};

struct SeaFrame {
    Vec eye;                                // metres from the centre, body axes
    Vec x,y,z;                              // axes of the lens in the body's; z points back
    float wide[4]{1,1,0,0};                 // half width and height of the view at one metre, shift of its middle
    mat4 clip;                              // place() of metres from the eye, body axes, to clip
    double zNear=.1,zFar=1000,unit=1;       // of the depth, in units; metres in one
    Vec sun{0,1,0};                         // unit
    double lightKey=0;                      // another number: the light of the air has changed
    double seconds=0;
    int width=1,height=1;
    double reach=0;                         // metres the surface goes on; 0: to behind the horizon
    bool rowsDown=false;                    // pictures of the scene stand on their head (DeviceInfo::renderTargetFlipY)
    gfx::TextureHandle depth,sheet,marks;   // marks, r: small ice, a: 0 where a body floats (it has walls, no bed); may be missing, as the sheet
    static SeaFrame of(const mat4& view,const mat4& proj);
};
/// Lens of a scene whose axes are the body's.
inline SeaFrame SeaFrame::of(const mat4& v,const mat4& p) {
    SeaFrame f;const auto row=[&](int i){return Vec{v.at(i,0),v.at(i,1),v.at(i,2)};};
    f.x=row(0);f.y=row(1);f.z=row(2);
    f.wide[0]=1/p.at(0,0);f.wide[1]=1/p.at(1,1);f.wide[2]=-p.at(0,2);f.wide[3]=-p.at(1,2);
    mat4 turn=v;turn.at(0,3)=turn.at(1,3)=turn.at(2,3)=0;f.clip=p*turn;
    return f;
}

class NereidSea final {
public:
    /// phone: half the points of a wave band and half the sectors of the grid.
    bool init(gfx::Device& dev,SeaHost host,bool phone=false) {
        host_=std::move(host);phone_=phone;
        if (!waves_.init(dev,phone_ ? 128 : 256)) { error_=waves_.error(); return false; }
        gfx::TextureDesc d; d.width=kCells*kLevels; d.height=kCells; d.format=gfx::PixelFormat::R32F; d.filter=gfx::Filter::Nearest; d.label="sea bed"; bed_=dev.createTexture(d);
        d={}; d.width=64; d.height=32; d.mipLevels=5; d.format=gfx::PixelFormat::RGBA16F; d.renderTarget=true; d.label="sea sky"; sky_=dev.createTexture(d);
        d={}; d.width=d.height=512; d.mipLevels=9; d.format=gfx::PixelFormat::RGBA8; d.renderTarget=true; d.repeat=true; d.label="sea foam"; foam_=dev.createTexture(d);
        const std::uint8_t none[4]={0,0,0,255}; d={}; d.width=d.height=1; d.data=none; none_=dev.createTexture(d);
        std::vector<std::uint16_t> k; k.reserve(std::size_t(kRings)*kBlock*6);
        for (int r=0;r<kRings;++r) for (int s=0;s<kBlock;++s) { const int a=r*(kBlock+1)+s, b=a+kBlock+1; for (int i:{a,a+1,b+1,a,b+1,b}) k.push_back(std::uint16_t(i)); }
        gfx::BufferDesc b; b.type=gfx::BufferType::Index; b.size=k.size()*2; b.data=k.data(); b.label="sea grid"; grid_=dev.createBuffer(b);

        const std::string head=host_.place+kLook+SeaWaves::glsl(0)+kBed, pixel=optics(), vertex=head+kVertex, fragment=pixel+kSurface;
        const std::string glsl=portableGlsl(vertex), pixels=portableGlsl(fragment), msl=portableMsl(vertex,fragment);
        gfx::ShaderDesc s; s.glslVertex=glsl.c_str(); s.glslFragment=pixels.c_str(); s.msl=msl.c_str(); s.textureSlots=textures(); s.uniformSlots=3; s.label="sea"; shader_=dev.createShader(s);
        if (!shader_.valid()) { error_="sea: "+dev.lastError(); return false; }
        gfx::PipelineDesc p; p.shader=shader_; p.indexType=gfx::IndexType::UInt16; p.cull=gfx::CullMode::None; p.blend=gfx::BlendMode::Premultiplied; p.label="sea"; pipeline_=dev.createPipeline(p);
        const std::vector<gfx::PixelFormat> scene{gfx::PixelFormat::RGBA8};           // the RHI fits it to the pass
        const auto over=[&](const char* text, gfx::BlendMode blend) { return Program::Desc{pixel+text,textures(),3,scene,blend,false}; };
        if (!pipeline_.valid() || !drawSky_.init(dev,"sea sky",{host_.air(0)+kSky,host_.airTextures,3}) || !drawFoam_.init(dev,"sea foam",{std::string(kNoiseGlsl)+kFoam,0,1,{gfx::PixelFormat::RGBA8}}) ||
            !dim_.init(dev,"sea dims",over(kDim,gfx::BlendMode::Multiply)) || !haze_.init(dev,"sea haze",over(kHaze,gfx::BlendMode::Additive))) {
            error_=drawSky_.error()+drawFoam_.error()+dim_.error()+haze_.error()+dev.lastError(); return false; }
        return true;
    }
    void set(const SeaModel& m){if(m==model_&&set_)return;set_=true;model_=m;waves_.set(m);origin_={};skyFor_=-9;}
    void instant(bool on){instant_=on;}                 // everything at once, for stills
    void setWaveInterval(int frames){waves_.setInterval(frames);}

    /// Metres the surface stands over the still sea at a place (from the body's centre); for the eye and for what floats.
    double heightAt(Vec place) const { return waves_.height(place,-bedAt(place)); }
    /// Height of the bed over the still sea at a place, as far as the shoal knows it.
    double bed(Vec place) const { return bedAt(place); }
    bool under() const { return under_; }
    bool shown() const { return shown_&&foamy_; }
    bool ready() const { return foamy_; }
    /// Water over the eye, m; daylight lost per metre of depth and light lost per metre of a ray, at 620, 545 and 465 nm.
    double depth() const { return over_; }
    /// 0 the sea as it is, 1 water made thin and lit from above, to see a whole wreck in it. A drawing: say so beside the picture.
    void thin(double k) { thin_=std::clamp(k,0.,1.); }
    /// The depth whose light is drawn: depth(), less where the water is thin.
    double litDepth() const { return u_.kd.w; }
    Vec lossDown() const { return {u_.kd.x,u_.kd.y,u_.kd.z}; }
    Vec lossAlong() const { return {u_.lost.x,u_.lost.y,u_.lost.z}; }
    const SeaModel& model() const { return model_; }
    const std::string& error() const { return error_; }

    // For whoever is drawn in the water of this sea after it: the same light, the same loss of it.
    /// Head of a fragment shader: seaCaustic, sunUnder, daylight, waterGlow, lensRay, groundFar, sheetAt, the block U0; output `o`.
    /// It takes the blocks U0, U1, U2 and the texture slots before textures().
    std::string optics() const { return "#define SEA_FRAGMENT\n"+host_.place+kLook+SeaWaves::glsl(0)+kBed+kSheets+host_.air(kOwn)+(host_.lamp ? "" : kNoLamp)+(host_.sees ? kSeen : kGiven)+kLight; }
    int textures() const { return kOwn+host_.airTextures; }
    /// Between prepare() and the end of the frame, while shown().
    void bind(gfx::Device& dev,const SeaFrame& f) const {
        waves_.bind(dev,0); dev.setTexture(2,bed_); dev.setTexture(3,sky_); dev.setTexture(4,foam_);
        dev.setTexture(5,f.depth); dev.setTexture(6,f.sheet.valid() ? f.sheet : none_); dev.setTexture(7,f.marks.valid() ? f.marks : none_);
        bindAir(dev,kOwn); dev.setUniforms(0,&u_,sizeof(u_));
    }

    /// Once a frame, outside any pass. The pictures of `f` need not be there yet: setPictures().
    void prepare(gfx::Device& dev,const SeaFrame& f) {
        shown_=false; if (!pipeline_.valid()) return;
        const double level=model_.radius+model_.level, high=model_.high(f.eye);
        if (high>level*400) return;
        if (!foamy_) foamy_=foam(dev);
        waves_.settle(dev,f.eye); survey(dev,f.eye,high);
        // Far from any shore there is no water to move or to draw: the widest level reaches past the horizon of a kilometre.
        if (high>1000 || high<0 || instant_) dry_=false;
        else if (++count_%16==0) { dry_=true; for (const auto& l:level_) for (const float h:l.height) if (h<=2) { dry_=false; break; } }
        if (dry_) { under_=false; over_=0; return; }
        waves_.prepare(dev,f.eye,std::fabs(high),f.seconds,instant_);
        const double wave=std::fabs(high)<30 ? heightAt(f.eye) : 0;
        under_=high<wave;
        look(f,high,wave);
        sky(dev,f,high);
        shown_=true;
    }
    /// In the pass of the scene, after what is opaque.
    void draw(gfx::Device& dev,const SeaFrame& f) {
        if (!shown()||!f.depth.valid()) return;
        u_.more.x=f.sheet.valid()||host_.sees ? 1.f : 0.f; u_.more.y=f.marks.valid() ? 1.f : 0.f;
        if (under_) for (const Program* p:{&dim_,&haze_}) { p->use(dev); bind(dev,f); dev.draw(3); }
        dev.setPipeline(pipeline_); bind(dev,f); dev.setIndexBuffer(grid_);
        dev.drawIndexed(std::uint32_t(rings_*kBlock*6),0,0,std::uint32_t(drawn_));
    }
    std::uint32_t triangles() const { return shown_ ? std::uint32_t(rings_*kBlock*2*drawn_) : 0; }
    void shutdown(gfx::Device& dev) {
        waves_.shutdown(dev); drop(dev,bed_); drop(dev,sky_); drop(dev,foam_); drop(dev,none_);
        if (grid_.valid()) dev.destroyBuffer(grid_);
        if (pipeline_.valid()) dev.destroyPipeline(pipeline_);
        if (shader_.valid()) dev.destroyShader(shader_);
        grid_={}; pipeline_={}; shader_={}; drawSky_.shutdown(dev); drawFoam_.shutdown(dev); dim_.shutdown(dev); haze_.shutdown(dev);
    }

private:
    static constexpr int kCells=128, kLevels=6, kBlock=32, kRings=1200;       // the bed around the eye: levels of cells 2 m to 2 km; the grid by blocks of sectors
    static constexpr double kFine=2, kHalf=52;                                // metres of the finest cell; cells to the side that are always there
    static double cell(int l) { return kFine*double(1<<2*l); }

    // The bed around the eye. Sheets that repeat, so a step of the eye only asks for what is new; all of it is asked again in turn.
    void survey(gfx::Device& dev, Vec eye, double high) {
        const Vec o=waves_.origin(); const bool moved=dot(o,origin_)<.999999999;
        if (moved) { origin_=o; for (auto& l:level_) l={}; }
        if (high>2e5) return;
        const double e=dot(eye,waves_.east()), n=dot(eye,waves_.north());
        const auto began=std::chrono::steady_clock::now(); bool late=false;
        for (int k=kLevels-1;k>=0;--k) {
            auto& l=level_[std::size_t(k)]; const double c=cell(k);
            if (high>c*600 && k<kLevels-1) continue;                        // cells too small to be seen from here
            const std::int64_t x=std::int64_t(std::floor(e/c))-kCells/2, y=std::int64_t(std::floor(n/c))-kCells/2;
            const bool first=l.height.empty();
            if (first) { l.height.assign(kCells*kCells,0); l.of.assign(kCells*kCells,{INT64_MIN,0}); }
            bool fresh=false;
            const auto ask=[&](std::int64_t i, std::int64_t j, bool exact) {
                const std::size_t at=std::size_t(wrap(j)*kCells+wrap(i));
                const float h=exact || k==kLevels-1 ? sound(double(i)*c,double(j)*c,c) : coarse(k+1,double(i)*c,double(j)*c);
                if (h!=l.height[at]) { l.height[at]=h; fresh=true; } l.of[at]={i,j}; };
            if (l.x!=x || l.y!=y || first) {
                l.x=x; l.y=y;
                for (int j=0;j<kCells;++j) for (int i=0;i<kCells;++i) if (l.of[std::size_t(wrap(y+j)*kCells+wrap(x+i))]!=std::pair{x+i,y+j}) {
                    if (!late && !instant_) late=std::chrono::duration<double>(std::chrono::steady_clock::now()-began).count()>.004;
                    ask(x+i,y+j,!late);
                }
            }
            const int turn=instant_ ? 0 : 256;                                 // tiles of the ground arrive: ask again, a little at a time
            for (int i=0;i<turn;++i) { l.next=(l.next+1)%(kCells*kCells); ask(x+l.next%kCells,y+l.next/kCells,true); }
            if (fresh) { gfx::TextureUploadDesc u; u.x=k*kCells; u.width=u.height=kCells; u.rowPitchBytes=kCells*4; u.slicePitchBytes=kCells*kCells*4; u.data=l.height.data(); dev.updateTextureRegion(bed_,u); }
        }
    }
    static int wrap(std::int64_t i) { return int(((i%kCells)+kCells)%kCells); }
    float sound(double e, double n, double step) const {
        const double R=model_.radius+model_.level, r2=e*e+n*n;
        const Vec p=waves_.east()*e+waves_.north()*n+origin_*(model_.flat ? R : std::sqrt(std::max(R*R-r2,0.0)));
        return float(std::clamp(host_.heights ? host_.heights(model_.flat ? p*(1/model_.radius) : normalize(p),step)-model_.level : -4000.0,-12000.0,12000.0));
    }
    float coarse(int k, double e, double n) const {
        const auto& l=level_[std::size_t(k)]; if (l.height.empty()) return -4000;
        const double c=cell(k), x=e/c, y=n/c, fx=x-std::floor(x), fy=y-std::floor(y); const std::int64_t i=std::int64_t(std::floor(x)), j=std::int64_t(std::floor(y));
        const auto h=[&](int a, int b) { return double(l.height[std::size_t(wrap(j+b)*kCells+wrap(i+a))]); };
        return float((h(0,0)*(1-fx)+h(1,0)*fx)*(1-fy)+(h(0,1)*(1-fx)+h(1,1)*fx)*fy);
    }
    double bedAt(Vec place) const { return coarse(0,dot(place,waves_.east()),dot(place,waves_.north())); }

    void look(const SeaFrame& f, double high, double wave) {
        const double R=model_.radius+model_.level; const Vec up=model_.up(f.eye);
        const Vec a=normalize(waves_.east()-up*dot(waves_.east(),up)), b=cross(up,a);
        std::copy(f.clip.m,f.clip.m+16,u_.clip); std::copy(f.wide,f.wide+4,u_.lens);
        u_.depth={float(f.zNear*f.zFar/(f.zFar-f.zNear)),float(f.zNear/(f.zFar-f.zNear)),0,float(f.unit)};
        u_.x=pack(f.x); u_.y=pack(f.y); u_.z=pack(f.z); u_.rows={f.rowsDown ? 1.f : 0.f,host_.heights ? 0.f : 1.f,0,0};
        const double pixel=2*f.wide[1]/f.height, gap=std::max(std::fabs(high-wave),.02);
        u_.up=pack(up,high); u_.a=pack(a,R); u_.b=pack(b,pixel); u_.sun=pack(f.sun,dot(up,f.sun));
        // Rings: each wider than the last by as much as a sector is wide. They end behind the horizon.
        // The flat ring in the middle stays small, or from orbit it cuts through the planet under its own sea.
        // From orbit the waves are in the shader alone: wide rings and wide sectors keep the horizon round to a tenth of a pixel.
        sectors_=(phone_ ? 256 : 512)>>(gap>3e5 ? 2 : gap>5e4 ? 1 : 0); blocks_=sectors_/kBlock;
        const double ratio=2*kPi/sectors_, first=std::floor(std::log(std::clamp(gap*.12,.03,2e4))/ratio), top=std::max(std::fabs(high),0.0)+12;
        const double last=f.reach>0 ? f.reach : R*std::acos(R/(R+top))+R*std::acos(R/(R+12))*.5; rings_=std::clamp(int(std::ceil(std::log(last)/ratio-first))+1,8,kRings);
        // Sectors the view can see. Close by, a wave carries the water sideways out of its sector, hence the wider margin.
        const Vec look=f.z*-1.0; const double wide=std::atan(std::hypot(f.wide[0]+std::fabs(f.wide[2]),f.wide[1]+std::fabs(f.wide[3])))+.04, tilt=std::asin(std::clamp(dot(look,up),-1.0,1.0));
        int from=0; drawn_=blocks_;
        if (std::fabs(tilt)+wide<kPi/2-.02) {
            const double half=std::asin(std::min(1.0,std::sin(wide)/std::cos(tilt)))+.02+std::atan(1.5/gap), at=std::atan2(dot(look,b),dot(look,a)), one=2*kPi/blocks_;
            from=int(std::floor((at-half)/one)); drawn_=std::min(blocks_,int(std::floor((at+half)/one))-from+1); from=((from%blocks_)+blocks_)%blocks_;
        }
        u_.grid={float(ratio),float(first),float(last),float(from)}; u_.size={float(f.width),float(f.height),float(sectors_),float(rings_)};
        const double e=dot(f.eye,waves_.east()), n=dot(f.eye,waves_.north());
        for (int k=0;k<kLevels;++k) { const double c=cell(k), x=std::floor(e/c), y=std::floor(n/c); u_.bed[k]={float(e/c-x),float(n/c-y),float(wrap(std::int64_t(x))),float(wrap(std::int64_t(y)))}; }
        // Clear ocean and rich coastal water at 620, 545 and 465 nm (Jerlov 1976, Morel 1988, rounded): loss of daylight per metre of depth, loss along a ray.
        // Rich in cold seas and near their shores, clear in the tropics, clear again far below where nothing grows.
        const auto rise=[](double from, double to, double x) { const double t=std::clamp((x-from)/(to-from),0.0,1.0); return t*t*(3-2*t); };
        const double deep=-bedAt(f.eye), lat=model_.flat ? 34 : std::asin(std::clamp(std::fabs(up.y),0.0,1.0))*180/kPi;
        const double grown=model_.clarity>=0 ? 1-std::min(model_.clarity,1.0) : std::min(1.0,.70*rise(28,58,lat)+.30*rise(120,15,deep)*rise(20,40,lat)+.04);
        const double rich=grown*(1-.88*rise(40,220,-high));
        constexpr double clear[2][3]={{.30,.050,.0215},{.36,.082,.043}}, green[2][3]={{.42,.105,.140},{.66,.27,.33}};
        const auto mix=[&](int w, int i) { return float(clear[w][i]+(green[w][i]-clear[w][i])*rich); };
        // Deep down only light of 475 nm is left. An eye sees azure there and not the blue lamp of a screen, so some of the green stays.
        const double over=std::max(wave-high,0.0); const float blue=mix(0,2), way=float(std::max(over,1.0));
        u_.kd={std::min(mix(0,0),blue+3.f/way),std::min(mix(0,1),blue+.55f/way),blue,float(over)}; u_.lost={mix(1,0),mix(1,1),mix(1,2),under_ ? 1.f : 0.f};
        over_=over;
        if (thin_>0) {
            const double k=thin_; const auto to=[&](float a, double b) { return float(std::exp(std::lerp(std::log(std::max(double(a),1e-9)),std::log(b),k))); };
            u_.kd={float(u_.kd.x*(1-k)+1e-5),float(u_.kd.y*(1-k)+1e-5),float(u_.kd.z*(1-k)+1e-5),over>61 ? to(u_.kd.w,61) : u_.kd.w};      // below 60 m no waves play on the bed
            u_.lost={to(u_.lost.x,.0135),to(u_.lost.y,.0068),to(u_.lost.z,.0054),u_.lost.w};
        }
        u_.more={0,0,float(high<2e5 ? 1 : 0),waves_.windy() ? 1.f : 0.f};
        sunHigh_=dot(up,f.sun);
    }
    // The sky around the eye: azimuth from the star across, height up; coarser levels for rougher water.
    void sky(gfx::Device& dev, const SeaFrame& f, double high) {
        const double at=std::min(std::max(high,0.0),3000.0)+2, key=std::round(sunHigh_*4000)*64+std::round(std::log2(at)*8)+f.lightKey;
        if (key==skyFor_) return;
        for (int l=0;l<5;++l) {
            if (!openTargets(dev,{sky_},l)) return;
            drawSky_.use(dev); bindAir(dev,0); const float u[4]={float(sunHigh_),float(at),0,0}; dev.setUniforms(1,u,sizeof(u)); dev.draw(3); dev.endPass();
        }
        skyFor_=key;
    }
    bool foam(gfx::Device& dev) {
        for (int l=0;l<9;++l) { if (!openTargets(dev,{foam_},l)) return false; drawFoam_.use(dev); const float u[4]={float(512>>l),float(std::min(1<<l,8)),0,0}; dev.setUniforms(0,u,sizeof(u)); dev.draw(3); dev.endPass(); }
        return true;
    }

    void bindAir(gfx::Device& dev,int first) const { if (host_.bindAir) host_.bindAir(dev,first); }

    struct Level { std::vector<float> height; std::vector<std::pair<std::int64_t,std::int64_t>> of; std::int64_t x=0, y=0; int next=0; };
    struct { float clip[16]; float lens[4]; float4 x, y, z, depth, up, a, b, sun, grid, size, bed[kLevels], kd, lost, more, rows; } u_{};
    static constexpr int kOwn=8;
    SeaHost host_; bool phone_=false, instant_=false, shown_=false, foamy_=false, under_=false, set_=false;
    int sectors_=512, blocks_=16, rings_=8, drawn_=0; double skyFor_=-9, sunHigh_=0, thin_=0, over_=0; bool dry_=false; int count_=0;      // no water up to the horizon
    SeaModel model_; SeaWaves waves_; Vec origin_{}; std::array<Level,kLevels> level_;
    gfx::TextureHandle bed_, sky_, foam_, none_; gfx::BufferHandle grid_; gfx::ShaderHandle shader_; gfx::PipelineHandle pipeline_;
    Program drawSky_, drawFoam_, dim_, haze_; std::string error_;

    // All places are metres from the eye in the body's axes.
    static constexpr const char* kLook=R"(
layout(std140) uniform U0 { mat4 uClipOf; vec4 uLens,uX,uY,uZ,uClip,uUp,uA,uB,uSun,uGrid,uSize,uBed[6],uKd,uLost,uMore,uRows; };
// up.w: height of the eye over the still sea, a.w: radius of the sea, b.w: a pixel at one metre, sun.w: height of the star, kd.w: water over the eye, lost.w: the eye is under water, rows.x: pictures stand on their head, rows.y: no heights but those of the pictures
vec2 seaRows(vec2 uv){ return uRows.x>0.5?vec2(uv.x,1.-uv.y):uv; }    // between a place in a picture and the same place in the view, y up
vec3 lensRay(vec2 uv){ vec2 s=(uv*2.-1.-uLens.zw)*uLens.xy; return normalize(uX.xyz*s.x+uY.xyz*s.y-uZ.xyz); }
float lensAlong(vec3 d){ return max(-dot(d,uZ.xyz),1e-4); }
// Metres to what the depth of a picture shows along a ray; back: one less depth.
float lensFar(float back,float along){ return back<=0.?1e30:unplace(uClip.x/(back+uClip.y)/along)*uClip.w; }
)";
    static constexpr const char* kBed=R"(
uniform highp sampler2D tex2;
float bedLevel(vec2 q,int l){ float c=2.*exp2(float(2*l)); vec2 u=q/c+uBed[l].xy, f=floor(u); ivec2 i=ivec2(f)+ivec2(uBed[l].zw)+128, o=ivec2(l*128,0); u-=f;
  return mix(mix(texelFetch(tex2,(i&127)+o,0).r,texelFetch(tex2,((i+ivec2(1,0))&127)+o,0).r,u.x),mix(texelFetch(tex2,((i+ivec2(0,1))&127)+o,0).r,texelFetch(tex2,((i+ivec2(1,1))&127)+o,0).r,u.x),u.y); }
// Which level holds a place; its fraction leads over to the next.
float bedOf(vec2 q,float step){ float d=max(abs(q.x),abs(q.y)), a=log2(max(d,1.)/104.)*.5+1., b=log2(max(step,2.)/2.)*.5; return clamp(max(a,b),0.,5.); }
float bedAt(vec2 q,float level){ int l=int(floor(level)); float t=smoothstep(.65,1.,level-float(l)); float h=bedLevel(q,l); return t>0.&&l<5?mix(h,bedLevel(q,l+1),t):h; }
// The bed without its small forms and without the corners of the cells: height, slope east and north.
vec3 bedSoft(vec2 q,float level){ float e=exp2(2.*floor(level)); float a=bedAt(q+vec2(-e,-e),level), b=bedAt(q+vec2(e,-e),level), c=bedAt(q+vec2(-e,e),level), d=bedAt(q+vec2(e,e),level); return vec3((a+b+c+d)*.25,(b+d-a-c)/(4.*e),(c+d-a-b)/(4.*e)); }
)";
    static constexpr const char* kVertex=R"(
out vec3 vStill; out vec3 vPos;
void main(){ int r=gl_VertexID/33, s=gl_VertexID%33+(int(uGrid.w)+gl_InstanceID)*32; float arc=r==0?0.:min(exp((uGrid.y+float(r))*uGrid.x),uGrid.z), az=6.28318531*float(s)/uSize.z;
  float R=uA.w, t=arc/R, h=sin(t*.5); vec3 side=uA.xyz*cos(az)+uB.xyz*sin(az), p=side*(R*sin(t))-uUp.xyz*(uUp.w+2.*R*h*h), up=normalize(uUp.xyz*cos(t)+side*sin(t));
  float l=length(p), space=max(arc*uGrid.x,.02); vec3 m=vec3(0.);
  if(l<2e4&&uMore.z>0.){ vec2 q=seaQ(p); float lv=bedOf(q,space), d=-bedAt(q,lv), dc=d<20.&&space<8.?-bedSoft(q,min(lv+1.,5.)).x:20.; m=seaMove(q,d,dc,space)*smoothstep(2e4,8e3,l); }
  vStill=p; vPos=p+wEast.xyz*m.x+wNorth.xyz*m.y+up*m.z; vec3 g=place(vPos/uClip.w); gl_Position=uClipOf*vec4(g,1.);
  gl_Position.z-=gl_Position.w*8e-7*smoothstep(800.,3000.,l);
  gl_Position.z=min(gl_Position.z,gl_Position.w*.9999995); }     // far away the depth can not tell the sea from its shore, the sheet of the ground does
)";
    static constexpr const char* kSheets=R"(
uniform highp samplerDepth tex5; uniform highp sampler2D tex6; uniform sampler2D tex3,tex4,tex7;
layout(location=0) out vec4 o;
vec3 skyAt(vec3 R,vec3 up,float lod){ float z=dot(R,up); vec3 h=R-up*z, s=uSun.xyz-up*dot(uSun.xyz,up); float a=acos(clamp(dot(h,s)/max(length(h)*length(s),1e-6),-1.,1.))/3.14159265; return textureLod(tex3,vec2(a,sqrt(asin(clamp(z,.0004,1.))/1.5707963)),lod).rgb; }
// How far the ground is that a pixel sees. The depth of a plane is even across the picture, so it is mixed unless an edge runs there.
float groundFar(vec2 uv,vec3 d){ vec2 z=vec2(textureSize(tex5,0)), q=uv*z-.5, f=floor(q); q-=f; vec4 h; for(int i=0;i<4;i++) h[i]=1.-texelFetch(tex5,clamp(ivec2(f)+ivec2(i&1,i>>1),ivec2(0),ivec2(z)-1),0).r;
  float lo=min(min(h.x,h.y),min(h.z,h.w)), hi=max(max(h.x,h.y),max(h.z,h.w)), b=mix(mix(h.x,h.y,q.x),mix(h.z,h.w,q.x),q.y); if(hi>lo*1.15) b=q.y<.5?(q.x<.5?h.x:h.y):(q.x<.5?h.z:h.w); return lensFar(b,lensAlong(d)); }
)";
    // The ground as a sheet of its own: colour, height over the sea.
    static constexpr const char* kGiven=R"(vec4 sheetAt(vec2 uv){ return textureLod(tex6,uv,0.); }
float shoreAt(vec2 uv){ vec2 z=vec2(textureSize(tex6,0)), q=uv*z-.5, f=floor(q); q-=f; vec4 h; for(int i=0;i<4;i++) h[i]=clamp(texelFetch(tex6,clamp(ivec2(f)+ivec2(i&1,i>>1),ivec2(0),ivec2(z)-1),0).a,-60.,60.); return mix(mix(h.x,h.y,q.x),mix(h.z,h.w,q.x),q.y); }
vec3 seaBed(vec3 rgb,vec3 Ed){ return rgb/3.14159*Ed; }
)";
    static constexpr const char* kNoLamp="vec3 seaLamp(vec3 p,vec3 n){ return vec3(0.); }\nvec3 seaLampShine(vec3 p,vec3 n,float k){ return vec3(0.); }\n";
    static constexpr const char* kSeen=R"(
// No sheet of the ground: its height comes from the depth of the picture, its light from the picture, as the air has lit it.
float seenHeight(ivec2 i,ivec2 z){ i=clamp(i,ivec2(0),z-1); vec3 d=lensRay(seaRows((vec2(i)+.5)/vec2(z))); float back=1.-texelFetch(tex5,i,0).r; if(back<=1e-7) return 6e4; float t=lensFar(back,lensAlong(d)), c=dot(d,uUp.xyz)*t; return uUp.w+c+(t*t-c*c)/(2.*uA.w); }
vec4 sheetAt(vec2 uv){ ivec2 z=textureSize(tex5,0); return vec4(textureLod(tex6,uv,0.).rgb,seenHeight(ivec2(uv*vec2(z)),z)); }
float shoreAt(vec2 uv){ ivec2 z=textureSize(tex5,0); vec2 q=uv*vec2(z)-.5, f=floor(q); q-=f; vec4 h; for(int i=0;i<4;i++) h[i]=clamp(seenHeight(ivec2(f)+ivec2(i&1,i>>1),z),-60.,60.); return mix(mix(h.x,h.y,q.x),mix(h.z,h.w,q.x),q.y); }
vec3 seaBed(vec3 rgb,vec3 Ed){ return seaScene(rgb); }
)";
    static constexpr const char* kLight=R"(
// How the waves gather the light at a depth dw under a place of the surface; foot: size of a pixel there.
float seaCaustic(vec2 q,float dw,float foot){ vec2 c0=q, cq=q; float bend=.25*min(dw*2.,7.)*wState.x; vec2 lod=vec2(log2(max(foot*wTurn[2].z,dw*.05+.5)),log2(max(foot*wTurn[3].z,dw*.4+.5))); mat2 G=mat2(1.);
  for(int k=0;k<3;k++) cq=c0+bend*(textureLod(SEA_SLOPE,vec3(seaUv(cq,2),2.),lod.x).xy+textureLod(SEA_SLOPE,vec3(seaUv(cq,3),3.),lod.y).xy);    // where on the surface the light of this place came through
  for(int i=2;i<4;i++){ float l=max(lod[i-2],0.), e=(i==2?58.7:9.31)/170.*exp2(l); vec2 a=textureLod(SEA_SLOPE,vec3(seaUv(cq,i),float(i)),l).xy, b=textureLod(SEA_SLOPE,vec3(seaUv(cq+vec2(e,0.),i),float(i)),l).xy, c=textureLod(SEA_SLOPE,vec3(seaUv(cq+vec2(0.,e),i),float(i)),l).xy; G-=mat2(b-a,c-a)*(bend/e); }
  return .42+.62*min(1./(max(foot*2.,0.)+abs(G[0][0]*G[1][1]-G[0][1]*G[1][0])+.13),5.); }
// The star's light under water, from the body: bent towards the vertical.
vec3 sunUnder(vec3 up){ float mu=dot(up,uSun.xyz); vec3 s=(uSun.xyz-up*mu)*.75; return normalize(s+up*sqrt(max(1.-dot(s,s),.05))); }
vec3 daylight(float r,float mu){ return airSun(r,mu)*max(mu,0.)*.95+airSky(mu); }
// Light the water throws to an eye in it, along a ray: closed form, for daylight that fades with depth. depth: of the water over the eye.
vec3 waterGlow(vec3 d,float t,float depth,vec3 up,vec3 E0){ vec3 E=E0*exp(-uKd.rgb*depth), e=max(uLost.rgb-uKd.rgb*dot(d,up),uLost.rgb*.12), b=uLost.rgb*vec3(.224,.56,.924); float g=.86, c=dot(d,sunUnder(up)), k=1.+g*g-2.*g*c, beam=.78*exp(-depth*.018)*smoothstep(.02,.3,dot(up,uSun.xyz));
  return E*b*(1.+beam*(1.-g*g)/(k*sqrt(k))*.24)*(1.-exp(-e*t))/e*.0796; }
)";
    static constexpr const char* kSurface=R"(
in vec3 vStill; in vec3 vPos;
// From below: the round window of the sky, a mirror of the deep around it.
vec3 fromBelow(vec3 up,vec3 V,vec3 M,float dist,float rough){
  vec3 d=-V, E0=daylight(uA.w,dot(up,uSun.xyz)), r=refract(d,-M,1.333), m=reflect(d,M); m-=up*max(dot(m,up)+.02,0.); vec3 under=waterGlow(normalize(m),1e3,0.,up,E0)*1.15, L=under;
  vec3 side=d-up*dot(d,up); side/=max(length(side),1e-4); L=vec3(0.);                     // slopes too small to see soften the edge of the window
  for(int i=0;i<5;i++){ vec3 N=normalize(M+side*(float(i)-2.)*rough*.8); r=refract(d,-N,1.333); vec3 l=under; if(dot(r,r)>.5){ float ci=max(dot(d,N),0.), ct=dot(r,N), a=(1.333*ci-ct)/(1.333*ci+ct), b=(1.333*ct-ci)/(1.333*ct+ci), F=clamp(.5*(a*a+b*b),0.,1.), cs=max(dot(r,uSun.xyz),0.);
    vec3 S=skyAt(r,up,1.)+airSun(uA.w,dot(up,uSun.xyz))*.3183*(pow(cs,900.)*60.+pow(cs,60.)*2.6+pow(cs,8.)*.3); l=mix(S*1.07,under,F); } L+=l*.2; }
  return L*exp(-uLost.rgb*dist)+waterGlow(d,dist,uKd.w,up,E0); }
void main(){ vec3 vP=vPos, V=-normalize(vPos), up=normalize(uUp.xyz*(uUp.w+uA.w)+vStill); float dist=length(vPos), pix=dist*uB.w; vec2 uv=gl_FragCoord.xy/uSize.xy, q=seaQ(vStill);
  bool below=uLost.w>.5; float mu=dot(up,uSun.xyz), r=uA.w;
  // Near and flat to the water the depth comes from the bed around the eye, from above from the ground's sheet: it is finer there.
  // Where the picture shows no ground (a small island on an endless sea), the bed is the one the host told.
  vec4 sheet=uMore.x>0.?sheetAt(uv):vec4(0.); bool none=sheet.a>5e4; if(none) sheet=vec4(0.,0.,0.,-4e3);
  float far=uMore.x>0.?max(max(smoothstep(4e3,8e3,dist),1.-uMore.z),none?0.:smoothstep(.12,.35,dot(up,V))*smoothstep(80.,300.,dist)):0., dep=4e3, dc=4e3; if(uRows.y>0.5) far=1.; vec2 rise=vec2(0.);
  if(far<1.){ float lv=bedOf(q,pix); dep=-bedAt(q,lv); if(dep<20.&&dist<4e3){ vec3 b=bedSoft(q,min(max(lv,.5)+1.,5.)); dc=-b.x; rise=b.yz; } }
  float nu=max(dot(up,V),.002), shore=uMore.x>0.?shoreAt(uv):-60.; if(uMore.x<=0.) sheet=vec4(.32,.27,.19,-dep); if(far>0.){ dep=mix(dep,-sheet.a,far); vec2 z=3.5/vec2(textureSize(tex6,0)); dc=mix(dc,-.25*(shoreAt(uv+z)+shoreAt(uv-z)+shoreAt(uv+vec2(z.x,-z.y))+shoreAt(uv+vec2(-z.x,z.y))),far); }
  // Shallows calm the waves close by; a pixel of a hundred metres holds open water too, or the sun's path breaks off at every shelf.
  float ice=uMore.y>0.?textureLod(tex7,uv,0.).r:0., still=1.-smoothstep(0.,.35,ice), foam; vec4 sl=seaSlope(q,max(dep,60.*smoothstep(20.,200.,pix)+.02),pix,foam), sf=seaSurf(q,dc,dep); { float near=smoothstep(3.,.6,pix)*(1.-far); sl.xy-=clamp(rise*sf.w,-.7,.7)*near; 
    float face=.12*8.98*sqrt(wNorth.w*max(dc,.02))*max(nu,.05)/pix; foam+=mix(.10*sf.z,sf.y,smoothstep(.5,2.,face))*smoothstep(6.,1.5,pix); }          // fronts thinner than a pixel: their mean sl*=still; foam*=still;
  vec3 M=normalize(up-wEast.xyz*sl.x-wNorth.xyz*sl.y), L;
  if(below){ o=vec4(seaOut(fromBelow(up,V,M,dist,sqrt((sl.z+sl.w)*.5)+.01)),1.); return; }
  // The sheet may have half the points of the picture: from orbit the water reaches one of them over the shore, for the ground leaves it a gap there.
  float cov=1.; if(uMore.x>0.){ float w=clamp(fwidth(shore)*.6,.02,30.); float edge=shore; if(dist>3e4){ vec2 z=1.2/vec2(textureSize(tex6,0)); edge=min(shore,min(min(shoreAt(uv+z),shoreAt(uv-z)),min(shoreAt(uv+vec2(z.x,-z.y)),shoreAt(uv+vec2(-z.x,z.y))))); w=clamp(w,.02,8.); }
    cov=mix(1.,smoothstep(w,-w,edge),smoothstep(500.,2600.,dist)); if(cov<=0.) discard; }
  float var=sl.z+sl.w+1e-5, sg=sqrt(var*.5), nv=dot(M,V); vec3 E=airSun(r,mu), skyE=airSky(mu)+seaLamp(vP,up); float sh=smoothstep(-.02,.02,mu);
  // Seen edge-on, the slopes that lean to the eye fill the view: the mirror looks higher into the sky than flat water would.
  vec3 Vh=V-up*dot(V,up); Vh/=max(length(Vh),1e-4); float lean=var*.5/(max(nv,0.)+sg*.8+1e-4); vec3 W=normalize(M+Vh*(lean+max(.01-nv,0.)*1.1)); nv=clamp(dot(W,V),.004,1.);
  float fr=.02+.98*pow(1.-nv,5.*exp(-2.69*sg))/(1.+22.7*pow(sg,1.5)); vec3 R=reflect(-V,W); R=normalize(R+up*max(0.,.01-dot(R,up))*1.4); vec3 mir=skyAt(R,up,clamp(log2(1.+sg*28.),0.,4.));
  float a2=var+3e-5; vec3 H=normalize(V+uSun.xyz); float ch=max(dot(M,H),1e-3), c2=ch*ch, D=exp(-(1.-c2)/(c2*a2))/(3.14159*a2*c2*c2), ns=max(dot(M,uSun.xyz),0.), F=.02+.98*pow(1.-max(dot(V,H),0.),5.);
  float gl0=max(nu,sg*.75), gs=max(mu,sg*.75); vec3 glit=E*min(F*D*step(0.,dot(M,uSun.xyz)+sg*2.)/(4.*gl0*gs+.004)*max(ns,sg*.35),24.)*sh;
  // Under the surface: the glow of the water itself, and the bed where light still comes back from it.
  vec3 Ed=E*max(mu,0.)*.95+skyE, k=vec3(.34,.055,.022), deepC=vec3(.0028,.0125,.0245)*mix(vec3(1.),vec3(1.5,1.6,.95),smoothstep(120.,8.,dep));
  float swell=dot(vP-vStill,up), crest=clamp((swell+.25)*1.1,0.,1.6)*wState.x; vec3 thin=vec3(.004,.034,.026)*crest*(pow(max(dot(-V,normalize(uSun.xyz-up*mu+1e-4)),0.),3.)*1.1+.12)*(1.-.6*nv);
  vec3 body=(deepC+vec3(.02,.075,.07)*clamp(foam,0.,1.)*.45)/3.14159*Ed+thin*(E+skyE)/3.14159, Lw=body; float film=1.;
  // Bodies afloat (a of the marks is 0: icebergs, undersides of floes) have walls, no bed: the bent ray walks through the picture until it meets one.
  bool solid=uMore.y>0.&&dist<6e3&&sheet.a>-3e3&&sheet.a<4.&&textureLod(tex7,uv,0.).a<.5;
  if(solid){ vec3 Rr=refract(-V,normalize(mix(M,up,mix(.6,1.,smoothstep(20.,400.,dist)))),.75); float t=.12, was=0., hitAt=-1.; vec4 s=vec4(0.);
    for(int i=0;i<20;i++){ vec3 B=vP+Rr*t; vec3 b=vec3(dot(B,uX.xyz),dot(B,uY.xyz),dot(B,uZ.xyz)); vec2 u1=(b.xy/max(-b.z,1e-3)/uLens.xy+uLens.zw)*.5+.5; if(any(lessThan(u1,vec2(0.)))||any(greaterThan(u1,vec2(1.)))) break;
      vec2 u2=seaRows(u1); bool within=textureLod(tex7,u2,0.).a<.5&&length(B)>groundFar(u2,normalize(B)); if(within){ s=sheetAt(u2); hitAt=t; } if(i>13||(within&&i<13)) { if(i<14) i=13; if(within) t=(was+t)*.5; else { was=t; t=hitAt>0.?(t+hitAt)*.5:t; } if(hitAt<0.) break; } else { was=t; t*=1.65; if(t>70.) break; } }
    if(hitAt>0.){ float dv=max(swell-max(s.a,-80.),0.); Lw=seaBed(s.rgb,Ed)*.8*exp(-(k+vec3(0.,.006,.016))*(dv*1.1+hitAt)-.02*hitAt)*smoothstep(60.,8.,hitAt)+body*(1.-exp(-(k*2.+.03)*max(dv,hitAt*.5))); } }
  // A crest in the shallows may stand against the sky: then the picture shows no bed, and sand is taken for it.
  else if(dep<90.||sheet.a>-90.){ float d1=max(dep,0.); vec3 lit=(sheet.a<-3e3?vec3(.32,.27,.19)/3.14159*Ed:seaBed(sheet.rgb,Ed))*exp(-k*2.1*d1), farL=lit+body*(1.-exp(-(k*2.+.03)*d1)); Lw=farL;
    float nearB=smoothstep(2600.,1200.,dist)*uMore.x; if(nearB>0.){ vec3 Rr=refract(-V,M,.75); float ct=max(-dot(Rr,up),.25); vec3 B=vP+Rr*min(max(d1+swell,0.)/ct,60.); vec3 b=vec3(dot(B,uX.xyz),dot(B,uY.xyz),dot(B,uZ.xyz)); vec2 u1=(b.xy/max(-b.z,1e-3)/uLens.xy+uLens.zw)*.5+.5;
      vec2 in1=min(u1,1.-u1); u1=mix(uv,clamp(seaRows(u1),.002,.998),smoothstep(.002,.05,min(in1.x,in1.y)));                     // what lies outside the picture gives way to the bed straight behind
      vec4 s=sheetAt(u1); if(s.a>swell) s=sheet;                      // land before the water, or the sky
      float dv=max(swell-s.a,0.), way=dv/ct; if(s.a<-3e3) nearB=0.; nearB*=smoothstep(3.,1.6,dv/(max(d1+swell,0.)+.4));      // a crest against the sky, or against the far deep, has no bed of its own behind it
      vec2 at=seaQ(vP+Rr*way); vec2 step2=fwidth(at); float foot=clamp(max(step2.x,step2.y)*.7,(dist+way)*uB.w*.5/max(nu,.08),1.), cau=dv>.02&&foot<.35?mix(1.,seaCaustic(at+seaQ(uSun.xyz)*dv*.75,dv,foot),smoothstep(.35,.06,foot)*smoothstep(0.,.25,dv)*exp(-dv*.06)*smoothstep(.02,.2,mu)):1.;
      film=mix(1.,smoothstep(0.,.03+pix*.5,dv),nearB); foam+=smoothstep(.10,.015,dv)*sf.z*.55*nearB; Lw=mix(Lw,seaBed(s.rgb,Ed)*cau*mix(1.,.62,smoothstep(0.,.05,dv))*exp(-k*dv*1.1-(k+.02)*way)+body*(1.-exp(-(k*2.+.03)*dv)),nearB); } }
  L=Lw*(1.-fr)+(mir*fr+glit)*mix(.35,1.,film);
  float fo=min(max(foam,0.),mix(.86,1.,smoothstep(.01,.2,pix))); if(fo>.004){ vec2 p=q+wAt[6].xy*12.; float t1=texture(tex4,p/3.+sl.xy*.03).r, t2=texture(tex4,p.yx/12.+.3).r, t3=texture(tex4,p/.75).g, near=smoothstep(.02,.004,pix), w=mix(t1*.62+t2*.38,(t1*.5+t2*.3)+t3*.28,near), c=smoothstep(.95-fo,1.25-fo*.85,w+.10)*smoothstep(0.,.12,fo); c=mix(c,fo*fo*.8*(.45+t2),smoothstep(.6,3.,pix));
    // Light goes through foam and comes out on its far side.
    vec3 Nf=normalize(mix(up,M,1.3)); float thick=mix(.85,.22+1.05*w*w+.30*t2*t3+.12*t1,smoothstep(.15,.03,pix)); L=mix(L,vec3(.50,.52,.53)*thick*(E*max(dot(Nf,uSun.xyz)*.72+.28,0.)*sh+skyE)/3.14159,c*.94); }
  L=mix(L,vec3(.62,.68,.72)*Ed/3.14159,ice*smoothstep(.5,4.,pix)); L+=seaLampShine(vP,M,clamp(1./var,12.,400.)); vec3 hL,hT; airHaze(-V,dist,hL,hT); L=L*hT+hL;
  o=vec4(seaOut(L)*cov,cov); }
)";
    // The eye under water: what it sees loses its light on the way down to it and on the way to the eye, then the water's own glow.
    static constexpr const char* kDim=R"(
in vec2 vUv;
void main(){ vec3 d=lensRay(vUv); float t=min(groundFar(seaRows(vUv),d),1e4); vec3 p=d*t; float z=max(uKd.w-dot(p,uUp.xyz),0.), foot=t*uB.w, cau=1.; vec3 s=sunUnder(uUp.xyz), n=cross(dFdx(p),dFdy(p)); float face=dot(n,uUp.xyz)/max(length(n),1e-9)*(dot(n,d)>0.?-1.:1.);     // the light net lies on what looks up, not on the underside of a boat or a berg
  if(z>.05&&z<60.&&t<200.) cau=mix(1.,seaCaustic(seaQ(p+s*(z/max(dot(s,uUp.xyz),.35))),z,foot),smoothstep(0.,.4,z)*exp(-z*.05)*smoothstep(.6,.15,foot)*smoothstep(.02,.2,uSun.w)*smoothstep(-.2,.3,face));
  o=vec4(rtsEncodeScene(exp(-uLost.rgb*t-uKd.rgb*z)*cau),1.); }
)";
    static constexpr const char* kHaze=R"(
in vec2 vUv;
void main(){ vec3 d=lensRay(vUv); float t=min(groundFar(seaRows(vUv),d),1e4); o=vec4(seaOut(waterGlow(d,t,uKd.w,uUp.xyz,daylight(uA.w,uSun.w))),1.); }
)";
    static constexpr const char* kSky=R"(
layout(std140) uniform U1 { vec4 uAt; };
in vec2 vUv; layout(location=0) out vec4 o;
void main(){ float mu=uAt.x, az=vUv.x*3.14159265, el=vUv.y*vUv.y*1.5707963; o=vec4(seaSky(vec3(cos(el)*cos(az),sin(el),cos(el)*sin(az)),vec3(sqrt(max(0.,1.-mu*mu)),mu,0.),uAt.y),1.); }
)";
    // Foam: walls between bubbles of three sizes; thin foam keeps only the walls.
    static constexpr const char* kFoam=R"(
layout(std140) uniform U0 { vec4 uAt; };   // side of the level, points of it in one of its own
in vec2 vUv; layout(location=0) out vec4 o; uint h2(ivec2 p,int m,uint s){ p=ivec2((p.x%m+m)%m,(p.y%m+m)%m); return hsh(ivec3(p,m),s); }
vec2 cells(vec2 u,int m,uint s){ vec2 f=u*float(m), c=floor(f); f-=c; float a=9., b=9.; for(int y=-1;y<=1;y++) for(int x=-1;x<=1;x++){ vec3 r=h3(h2(ivec2(c)+ivec2(x,y),m,s)); float d=length(vec2(x,y)+r.xy-f); if(d<a){ b=a; a=d; } else if(d<b) b=d; } return vec2(a,b-a); }
vec2 foam(vec2 v){ vec2 w=vec2(cells(v,5,1u).x,cells(v+.37,5,2u).x)-.4, u=v+w*.035; vec2 a=cells(u,9,3u), b=cells(u+w*.02,23,4u), c=cells(u,61,5u), d=cells(u,130,6u); float l=1.-smoothstep(0.,.30,a.y), m=1.-smoothstep(0.,.34,b.y), n=1.-smoothstep(0.,.45,c.y), e=1.-smoothstep(.0,.5,d.y), big=1.-smoothstep(.1,.8,cells(v,4,7u).x);
  return vec2(clamp(l*.34+m*.27+n*.20+e*.10+big*.22,0.,1.),n*.6+e*.4); }
void main(){ vec2 s=vec2(0.); int k=int(uAt.y); for(int j=0;j<k;j++) for(int i=0;i<k;i++) s+=foam((floor(gl_FragCoord.xy)+(vec2(i,j)+.5)/float(k))/uAt.x); o=vec4(s/float(k*k),0.,1.); }
)";
};

} // namespace aiverse::render::nereidsea
