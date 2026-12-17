#pragma once
// Portable deterministic CPU PBR surface textures for the building style
// grammar. No renderer, platform IO, game or GPU dependency. A project
// texture GUID always overrides the corresponding procedural channel.
#include <array>
#include "engine/core/HashPrimitives.h"
#include <algorithm>
#include <cstdint>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

namespace aiverse::lib::systems {
enum class BuildingSurfaceChannel : uint8_t {
    BaseColor, MetallicRoughness, Normal, Occlusion
};
inline constexpr std::array<BuildingSurfaceChannel,4> kBuildingSurfaceChannels{
    BuildingSurfaceChannel::BaseColor, BuildingSurfaceChannel::MetallicRoughness,
    BuildingSurfaceChannel::Normal, BuildingSurfaceChannel::Occlusion
};
struct BuildingSurfacePixels {
    int width=128,height=128;
    std::vector<uint8_t> rgba;
};
inline constexpr std::array<std::string_view,19> kBuildingSurfacePatterns{
    "stone","brick","wood","metal","concrete","ceramic","fabric","organic",
    "rust","coral","glass","soil","paint","circuit","ice","basalt",
    "shingles","plaster","corrugated"
};
inline bool validBuildingSurfacePattern(std::string_view value) {
    return value.empty() || std::find(
        kBuildingSurfacePatterns.begin(),kBuildingSurfacePatterns.end(),
        value)!=kBuildingSurfacePatterns.end();
}
inline uint32_t buildingSurfaceHash(uint32_t x) {
    x^=x>>16;x*=0x7feb352du;x^=x>>15;x*=0x846ca68bu;
    return x^(x>>16);
}
inline uint32_t buildingSurfacePixelHash(uint32_t seed,int x,int y) {
    return buildingSurfaceHash(seed ^
        uint32_t(x)*0x9e3779b9u ^ uint32_t(y)*0x85ebca6bu);
}
inline uint32_t buildingSurfaceNameSeed(std::string_view name,uint32_t seed) {
    return buildingSurfaceHash(fnv1a32(name,kFnv32Offset^seed));
}
inline float buildingSurfaceSmoothNoise(uint32_t seed,int x,int y,int cell) {
    // Periodic smooth value noise on a 128x128 tile; cell must divide 128.
    const int n=128/cell;
    const int gx0=(x/cell)%n,gy0=(y/cell)%n;
    const int gx1=(gx0+1)%n,gy1=(gy0+1)%n;
    float fx=float(x%cell)/float(cell),fy=float(y%cell)/float(cell);
    fx=fx*fx*(3.f-2.f*fx);fy=fy*fy*(3.f-2.f*fy);
    auto h=[&](int a,int b){return float(buildingSurfacePixelHash(seed,a,b)&1023u)/1023.f;};
    const float top=h(gx0,gy0)*(1.f-fx)+h(gx1,gy0)*fx;
    const float bot=h(gx0,gy1)*(1.f-fx)+h(gx1,gy1)*fx;
    return top*(1.f-fy)+bot*fy;
}
inline int buildingSurfaceHeight(
    std::string_view pattern,int x,int y,uint32_t seed) {
    // Fully tileable procedural patterns: all coordinates wrap to [0,127].
    x=(x%128+128)%128;y=(y%128+128)%128;
    const int coarse=int(buildingSurfacePixelHash(seed,x/8,y/8)&31u);
    const int grain=int(buildingSurfacePixelHash(seed,x,y)&31u)-15;
    const int row=y/16;
    if(pattern=="brick")return (y%16<2||(x+((row&1)?8:0))%16<2)
        ?24:151+coarse+grain/2;
    if(pattern=="stone"){
        // Coursed running-bond ashlar masonry with varied course heights,
        // staggered blocks, subtle hand-chiseled mortar wobble and stone tone.
        static constexpr int kStarts[6]={0,22,42,64,84,106};
        static constexpr int kHeights[6]={22,20,22,20,22,22};
        const float n16=buildingSurfaceSmoothNoise(seed^0x51a0u,x,y,16);
        const float n8=buildingSurfaceSmoothNoise(seed^0x2b71u,x,y,8);
        const int wy=(y+int(std::lround((n8-0.5f)*2.4f))+128)%128;
        int course=5;
        for(int i=0;i<6;++i)if(wy<kStarts[i]+kHeights[i]){course=i;break;}
        const int ly=wy-kStarts[course],ch=kHeights[course];
        const int blockW=(course&1)?32:25; // divides cleanly or wraps neatly
        const int shift=int(buildingSurfacePixelHash(seed^0x913u,course,7)&63u);
        const int wx=(x+shift+int(std::lround((n8-0.5f)*2.0f))+128)%128;
        const int col=(blockW==32)?(wx/32):((wx*5)/128);
        const int cStart=(blockW==32)?(col*32):((col*128)/5);
        const int cEnd=(blockW==32)?((col+1)*32):(((col+1)*128)/5);
        const int lx=wx-cStart,bw=cEnd-cStart;
        const int mortarDist=std::min({ly,ch-1-ly,lx,bw-1-lx});
        if(mortarDist<=0)return 34+grain/4;
        if(mortarDist==1)return 88+int((n16-0.5f)*24.f)+grain/3;
        const int stoneShade=int(buildingSurfacePixelHash(seed^0x4c19u,col,course)%44u)-22;
        const int bevel=(mortarDist==2)?-18:0;
        return std::clamp(162+stoneShade+bevel+int((n16-0.5f)*36.f)+int((n8-0.5f)*22.f)+grain/2,40,248);
    }
    if(pattern=="wood"){
        // Organic timber planks with wavy fiber grain, subtle plank seams and staggered joints.
        const int plank=y/32,ly=y%32;
        const int jointX=int(buildingSurfacePixelHash(seed^0x7711u,plank,3)&127u);
        const int dxJoint=std::min((x-jointX+128)%128,(jointX-x+128)%128);
        if(ly==0||ly==31)return 42+grain/4;
        if(dxJoint==0)return 64+grain/3;
        const float warp=buildingSurfaceSmoothNoise(seed^0x3c9au,x,y,16)*2.6f+
                         buildingSurfaceSmoothNoise(seed^0x91d3u,x,y,8)*1.1f;
        const float ring=std::sin((float(y)*0.5890486f+warp*4.2f)+float(plank)*1.7f);
        const float fine=std::sin(float(y)*1.5707963f+warp*7.5f)*0.35f;
        const int plankShade=int(buildingSurfacePixelHash(seed^0x1f43u,plank,11)%34u)-17;
        const int edgeBevel=(ly==1||ly==30)?-20:0;
        return std::clamp(154+plankShade+edgeBevel+int((ring+fine)*24.f)+grain/3,36,245);
    }
    if(pattern=="shingles"){
        // Overlapping staggered roof tiles / slates: sloped profile per tile,
        // deep bottom overlap shadow line, vertical seams and per-tile variation.
        const int srow=y/16,ly=y%16;
        const int sx=(x+((srow&1)?8:0))%128;
        const int scol=sx/16,lx=sx%16;
        if(ly>=14)return 26+grain/4; // deep under-lip overlap shadow
        if(lx==0)return 54+grain/3;  // gap between neighbouring tiles
        const bool cornerNotch=(ly>=12&&(lx==1||lx==15));
        if(cornerNotch)return 68+grain/3;
        const int tileTone=int(buildingSurfacePixelHash(seed^0x6d3au,scol,srow)%42u)-21;
        const float micro=buildingSurfaceSmoothNoise(seed^0x2e85u,x,y,8);
        // Slope rises smoothly from tucked top edge (ly=0) to proud bottom lip (ly=13).
        const int slope=112+(ly*92)/13;
        return std::clamp(slope+tileTone+int((micro-0.5f)*20.f)+grain/3,24,250);
    }
    if(pattern=="plaster"){
        // Organic troweled lime stucco / daub plaster: multi-octave smooth noise
        // and gentle curved trowel sweeps with matte mineral micro-grain.
        const float n32=buildingSurfaceSmoothNoise(seed^0x12b4u,x,y,32);
        const float n16=buildingSurfaceSmoothNoise(seed^0x58e2u,x,y,16);
        const float n8=buildingSurfaceSmoothNoise(seed^0x9a17u,x,y,8);
        const float swirl=std::sin(float(x)*0.09817477f+n32*4.5f)*std::cos(float(y)*0.09817477f+n16*3.2f);
        const float h=172.f+(n32-0.5f)*38.f+(n16-0.5f)*26.f+(n8-0.5f)*16.f+swirl*12.f+float(grain)*0.35f;
        return std::clamp(int(std::lround(h)),80,248);
    }
    if(pattern=="corrugated"){
        // Trapezoidal corrugated sheet metal (П-образный профлист):
        // crisp periodic vertical ribs (16px pitch = 8 ribs/tile) + horizontal lap seam.
        const int rx=x%16;
        int prof=52;
        if(rx>=3&&rx<=10)prof=212;
        else if(rx==2||rx==11)prof=132;
        const int seam=(y%64<2)?-42:0;
        const float weather=buildingSurfaceSmoothNoise(seed^0x7a3du,x,y,16);
        return std::clamp(prof+seam+int((weather-0.5f)*34.f)+grain/3,22,250);
    }
    if(pattern=="metal")return 188+grain/4-
        ((x%32==2||y%32==2)?21:0)+
        ((x%32-16)*(x%32-16)+(y%32-16)*(y%32-16)<5?23:0);
    if(pattern=="concrete")return 151+coarse+grain;
    if(pattern=="ceramic")return (x%24==0||y%24==0)
        ?35:210+grain/5;
    if(pattern=="fabric")return 139+
        ((x%4<2)?17:-4)+((y%4<2)?14:-2)+grain/4;
    if(pattern=="organic")return 153+
        int(buildingSurfacePixelHash(seed,x/12,y/12)%58u)+grain/3;
    if(pattern=="rust")return 120+
        int(buildingSurfacePixelHash(seed,x/6,y/6)%78u)+grain;
    if(pattern=="coral")return (buildingSurfacePixelHash(
            seed,x/6,y/6)%7u==0u)?55:170+coarse+grain/2;
    if(pattern=="glass")return 239+grain/8-
        ((x%32==0||y%32==0)?12:0);
    if(pattern=="soil")return 115+coarse+grain+
        ((x%29==y%29)?-35:0);
    if(pattern=="paint")return 209+grain/3-
        ((x+y*3)%67<2?38:0);
    if(pattern=="circuit")return ((x%16==3||y%24==7)&&
        (buildingSurfacePixelHash(seed,x/16,y/24)%3u!=0u))
        ?221:120+coarse+grain/4;
    if(pattern=="ice")return 186+coarse+grain/2+
        ((x+y)%41==0?28:0);
    if(pattern=="basalt")return (x%24<2||y%24<2)
        ?65:138+coarse+grain/2;
    return 255;
}
inline bool validBuildingSurfaceResolution(int size){return size==128||size==256||size==512;}
// Periodic bilinear height sampling with fine-scale seeded grain. Preserve
// the material-scale pattern at higher resolution, not nearest-neighbour
// enlargement of the original 128-pixel image.
inline float buildingSurfaceSample(std::string_view pattern,int x,int y,uint32_t seed,int size){
    const float sx=float(x)*128.f/size,sy=float(y)*128.f/size;
    const int ix=int(std::floor(sx)),iy=int(std::floor(sy));
    const float fx=sx-ix,fy=sy-iy;
    auto at=[&](int a,int b){return float(buildingSurfaceHeight(pattern,a,b,seed));};
    const float a=at(ix,iy)*(1-fx)+at(ix+1,iy)*fx;
    const float b=at(ix,iy+1)*(1-fx)+at(ix+1,iy+1)*fx;
    const int xx=(x%size+size)%size,yy=(y%size+size)%size;
    const float grain=float(int(buildingSurfacePixelHash(seed^0xa53c9e1u,xx,yy)&15u)-7);
    return a*(1-fy)+b*fy+grain*.35f;
}
inline BuildingSurfacePixels generateBuildingSurface(
    std::string_view pattern,std::string_view materialName,
    uint32_t seed,BuildingSurfaceChannel channel,int resolution=128) {
    BuildingSurfacePixels result;
    if(!validBuildingSurfacePattern(pattern)||pattern.empty()||!validBuildingSurfaceResolution(resolution)||
       std::find(kBuildingSurfaceChannels.begin(),kBuildingSurfaceChannels.end(),channel)==kBuildingSurfaceChannels.end())return result;
    result.width=result.height=resolution;
    result.rgba.resize(size_t(result.width)*size_t(result.height)*4u);
    seed=buildingSurfaceNameSeed(materialName,seed);
    const auto at=[&](int x,int y){
        return resolution==128?float(buildingSurfaceHeight(pattern,x,y,seed)):buildingSurfaceSample(pattern,x,y,seed,resolution);
    };
    for(int y=0;y<result.height;++y)for(int x=0;x<result.width;++x){
        const size_t index=(size_t(y)*size_t(result.width)+size_t(x))*4u;
        const int height=int(std::lround(at(x,y)));
        uint8_t* p=result.rgba.data()+index;
        if(channel==BuildingSurfaceChannel::BaseColor){
            // Neutral sRGB modulation multiplies authored linear PBR factor
            // in Renderer3D/glTF; not a replacement for the style colour.
            const uint8_t n=uint8_t(std::clamp(172+height/3,0,255));
            p[0]=p[1]=p[2]=n;p[3]=255;
        }else if(channel==BuildingSurfaceChannel::MetallicRoughness){
            p[0]=255; // occlusion is a separate channel
            p[1]=uint8_t(std::clamp(192+(height-128)/4,0,255));
            p[2]=255; // authored metallicFactor controls metalness
            p[3]=255;
        }else if(channel==BuildingSurfaceChannel::Occlusion){
            // Local cavity approximation in material-space, independent of
            // mesh lighting. Sample periodic neighbours at fixed texel distances
            // in the original 128-unit tile so quality does not change scale.
            const int step=resolution/128;
            const float center=at(x,y);
            float cavity=0.f;
            for(int radius:{2,4}){
                const int d=radius*step;
                for(const auto& offset:std::array<std::array<int,2>,4>{{{d,0},{-d,0},{0,d},{0,-d}}})
                    cavity+=std::max(0.f,at(x+offset[0],y+offset[1])-center);
            }
            const auto ao=uint8_t(std::clamp(int(std::lround(255.f-cavity*.22f)),64,255));
            p[0]=p[1]=p[2]=ao;p[3]=255;
        }else {
            const int dx=int(std::lround((at(x+1,y)-at(x-1,y))*resolution/128.f));
            const int dy=int(std::lround((at(x,y+1)-at(x,y-1))*resolution/128.f));
            p[0]=uint8_t(std::clamp(128-dx/3,0,255));
            p[1]=uint8_t(std::clamp(128-dy/3,0,255));
            p[2]=255;p[3]=255;
            if(resolution>128){
                const float nx=-float(dx)/384.f,ny=-float(dy)/384.f;
                const float inv=1.f/std::sqrt(nx*nx+ny*ny+1.f);
                p[0]=uint8_t(std::clamp(int(std::lround((nx*inv*.5f+.5f)*255.f)),0,255));
                p[1]=uint8_t(std::clamp(int(std::lround((ny*inv*.5f+.5f)*255.f)),0,255));
                p[2]=uint8_t(std::clamp(int(std::lround((inv*.5f+.5f)*255.f)),0,255));
            }
        }
    }
    return result;
}

// Crisp UTF-8 Cyrillic (А-Я, Ё) + Latin (A-Z, 0-9, punctuation) 5x7 procedural signage rasterizer.
// Generates deterministic 512x128 PBR sign board textures (dark brushed fascia + bright beveled lettering)
// with zero external font files or GPU dependencies.
namespace buildingSignDetail {
inline std::vector<uint32_t> decodeUtf8Upper(std::string_view s){
    std::vector<uint32_t> out;
    size_t i=0;
    while(i<s.size()){
        const uint8_t b=uint8_t(s[i]);
        uint32_t cp=0;
        if(b<0x80u){cp=b;++i;}
        else if((b&0xE0u)==0xC0u&&i+1<s.size()){
            cp=((uint32_t(b&0x1Fu))<<6)|(uint32_t(uint8_t(s[i+1])&0x3Fu));
            i+=2;
        }else if((b&0xF0u)==0xE0u&&i+2<s.size()){
            cp=((uint32_t(b&0x0Fu))<<12)|((uint32_t(uint8_t(s[i+1])&0x3Fu))<<6)|(uint32_t(uint8_t(s[i+2])&0x3Fu));
            i+=3;
        }else{++i;continue;}
        // Uppercase ASCII a-z and Cyrillic а-я / ё.
        if(cp>='a'&&cp<='z')cp-=32u;
        else if(cp>=0x0430u&&cp<=0x044Fu)cp-=0x20u;
        else if(cp==0x0451u)cp=0x0401u;
        out.push_back(cp);
    }
    return out;
}
inline std::array<uint8_t,7> glyph5x7(uint32_t cp){
    // 5-bit rows (bit 4 = leftmost pixel, bit 0 = rightmost pixel), 7 rows top to bottom.
    switch(cp){
        case 'A': case 0x0410u: return {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}; // A / А
        case 'B': case 0x0412u: return {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}; // B / В
        case 'C': case 0x0421u: return {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}; // C / С
        case 'D':               return {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C};
        case 'E': case 0x0415u: return {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}; // E / Е
        case 0x0401u:           return {0x0A,0x1F,0x10,0x1E,0x10,0x10,0x1F}; // Ё
        case 'F':               return {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10};
        case 'G':               return {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F};
        case 'H': case 0x041Du: return {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}; // H / Н
        case 'I':               return {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E};
        case 'J':               return {0x07,0x02,0x02,0x02,0x12,0x12,0x0C};
        case 'K': case 0x041Au: return {0x11,0x12,0x14,0x18,0x14,0x12,0x11}; // K / К
        case 'L':               return {0x10,0x10,0x10,0x10,0x10,0x10,0x1F};
        case 'M': case 0x041Cu: return {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}; // M / М
        case 'N':               return {0x11,0x19,0x15,0x13,0x11,0x11,0x11};
        case 'O': case 0x041Eu: return {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}; // O / О
        case 'P': case 0x0420u: return {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}; // P / Р
        case 'Q':               return {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D};
        case 'R':               return {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11};
        case 'S':               return {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E};
        case 'T': case 0x0422u: return {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}; // T / Т
        case 'U':               return {0x11,0x11,0x11,0x11,0x11,0x11,0x0E};
        case 'V':               return {0x11,0x11,0x11,0x11,0x11,0x0A,0x04};
        case 'W':               return {0x11,0x11,0x11,0x15,0x15,0x1B,0x11};
        case 'X': case 0x0425u: return {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}; // X / Х
        case 'Y':               return {0x11,0x11,0x0A,0x04,0x04,0x04,0x04};
        case 'Z':               return {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F};
        // Cyrillic-specific letters
        case 0x0411u:           return {0x1F,0x10,0x10,0x1E,0x11,0x11,0x1E}; // Б
        case 0x0413u:           return {0x1F,0x10,0x10,0x10,0x10,0x10,0x10}; // Г
        case 0x0414u:           return {0x06,0x0A,0x0A,0x0A,0x0A,0x1F,0x11}; // Д
        case 0x0416u:           return {0x15,0x15,0x0E,0x04,0x0E,0x15,0x15}; // Ж
        case 0x0417u:           return {0x0E,0x11,0x01,0x06,0x01,0x11,0x0E}; // З
        case 0x0418u:           return {0x11,0x11,0x13,0x15,0x19,0x11,0x11}; // И
        case 0x0419u:           return {0x0E,0x11,0x13,0x15,0x19,0x11,0x11}; // Й
        case 0x041Bu:           return {0x07,0x09,0x09,0x09,0x09,0x09,0x11}; // Л
        case 0x041Fu:           return {0x1F,0x11,0x11,0x11,0x11,0x11,0x11}; // П
        case 0x0423u:           return {0x11,0x11,0x11,0x0F,0x01,0x11,0x0E}; // У
        case 0x0424u:           return {0x04,0x0E,0x15,0x15,0x0E,0x04,0x04}; // Ф
        case 0x0426u:           return {0x12,0x12,0x12,0x12,0x12,0x1F,0x01}; // Ц
        case 0x0427u:           return {0x11,0x11,0x11,0x0F,0x01,0x01,0x01}; // Ч
        case 0x0428u:           return {0x15,0x15,0x15,0x15,0x15,0x15,0x1F}; // Ш
        case 0x0429u:           return {0x15,0x15,0x15,0x15,0x15,0x1F,0x01}; // Щ
        case 0x042Au:           return {0x18,0x08,0x08,0x0E,0x09,0x09,0x0E}; // Ъ
        case 0x042Bu:           return {0x11,0x11,0x11,0x1D,0x13,0x13,0x1D}; // Ы
        case 0x042Cu:           return {0x10,0x10,0x10,0x1E,0x11,0x11,0x1E}; // Ь
        case 0x042Du:           return {0x0E,0x11,0x01,0x07,0x01,0x11,0x0E}; // Э
        case 0x042Eu:           return {0x16,0x15,0x15,0x1D,0x15,0x15,0x16}; // Ю
        case 0x042Fu:           return {0x0F,0x11,0x11,0x0F,0x05,0x09,0x11}; // Я
        // Digits & punctuation
        case '0':               return {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E};
        case '1':               return {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E};
        case '2':               return {0x0E,0x11,0x01,0x06,0x08,0x10,0x1F};
        case '3':               return {0x0E,0x11,0x01,0x06,0x01,0x11,0x0E};
        case '4':               return {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02};
        case '5':               return {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E};
        case '6':               return {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E};
        case '7':               return {0x1F,0x01,0x02,0x04,0x08,0x08,0x08};
        case '8':               return {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E};
        case '9':               return {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C};
        case '-':               return {0x00,0x00,0x00,0x1F,0x00,0x00,0x00};
        case '+':               return {0x00,0x04,0x04,0x1F,0x04,0x04,0x00};
        case '/':               return {0x01,0x02,0x02,0x04,0x08,0x08,0x10};
        case '.':               return {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C};
        case ':':               return {0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00};
        case '!':               return {0x04,0x04,0x04,0x04,0x04,0x00,0x04};
        default:                return {0,0,0,0,0,0,0};
    }
}
} // namespace buildingSignDetail

inline BuildingSurfacePixels generateBuildingSignSurface(
    std::string_view text,uint32_t seed,BuildingSurfaceChannel channel,int width=512,int height=128){
    BuildingSurfacePixels result;
    result.width=width;result.height=height;
    result.rgba.resize(size_t(width)*size_t(height)*4u,255);
    const auto cps=buildingSignDetail::decodeUtf8Upper(text);
    const int nChars=std::max(1,int(cps.size()));
    const int marginX=width/14,marginY=height/6;
    const int availW=width-2*marginX,availH=height-2*marginY;
    const int cellPx=std::max(2,std::min(availW/(nChars*6-1),availH/7));
    const int totalW=(nChars*6-1)*cellPx;
    const int totalH=7*cellPx;
    const int ox=(width-totalW)/2,oy=(height-totalH)/2;

    std::vector<uint8_t> mask(size_t(width)*size_t(height),0);
    // Double border frame around sign panel.
    for(int y=0;y<height;++y)for(int x=0;x<width;++x){
        const bool outer=(x>=6&&x<width-6&&y>=6&&y<height-6)&&(x<11||x>=width-11||y<11||y>=height-11);
        if(outer)mask[size_t(y)*size_t(width)+size_t(x)]=160;
    }
    for(int ci=0;ci<int(cps.size());++ci){
        const auto rows=buildingSignDetail::glyph5x7(cps[size_t(ci)]);
        const int gx0=ox+ci*6*cellPx;
        for(int gy=0;gy<7;++gy){
            const uint8_t bits=rows[size_t(gy)];
            for(int gx=0;gx<5;++gx){
                if(((bits>>(4-gx))&1u)==0u)continue;
                for(int py=0;py<cellPx;++py)for(int px=0;px<cellPx;++px){
                    const int x=gx0+gx*cellPx+px,y=oy+gy*cellPx+py;
                    if(x>=0&&x<width&&y>=0&&y<height)
                        mask[size_t(y)*size_t(width)+size_t(x)]=255;
                }
            }
        }
    }
    auto sampleH=[&](int x,int y)->float{
        x=std::clamp(x,0,width-1);y=std::clamp(y,0,height-1);
        return float(mask[size_t(y)*size_t(width)+size_t(x)]);
    };
    for(int y=0;y<height;++y)for(int x=0;x<width;++x){
        const size_t idx=(size_t(y)*size_t(width)+size_t(x))*4u;
        uint8_t* p=result.rgba.data()+idx;
        const uint8_t m=mask[size_t(y)*size_t(width)+size_t(x)];
        const int grain=int(buildingSurfacePixelHash(seed^0x5194u,x/2,y)&15u)-7;
        if(channel==BuildingSurfaceChannel::BaseColor){
            if(m>=240){
                // Crisp high-contrast warm white illuminated lettering.
                p[0]=248;p[1]=244;p[2]=232;p[3]=255;
            }else if(m>=120){
                // Accent metallic bezel border.
                p[0]=185;p[1]=168;p[2]=132;p[3]=255;
            }else{
                // Deep charcoal architectural sign fascia with subtle horizontal brush.
                const int b=std::clamp(28+grain/2+((y&3)==0?3:0),16,44);
                p[0]=uint8_t(b);p[1]=uint8_t(b+3);p[2]=uint8_t(b+7);p[3]=255;
            }
        }else if(channel==BuildingSurfaceChannel::MetallicRoughness){
            p[0]=255;
            p[1]=uint8_t(m>=240?65:(m>=120?100:185)); // glossy letters, matte board
            p[2]=uint8_t(m>=120?190:60);
            p[3]=255;
        }else if(channel==BuildingSurfaceChannel::Occlusion){
            const uint8_t ao=uint8_t(m>=120?255:225);
            p[0]=p[1]=p[2]=ao;p[3]=255;
        }else{
            const float dx=(sampleH(x+1,y)-sampleH(x-1,y))*0.45f;
            const float dy=(sampleH(x,y+1)-sampleH(x,y-1))*0.45f;
            p[0]=uint8_t(std::clamp(int(std::lround(128.f-dx)),0,255));
            p[1]=uint8_t(std::clamp(int(std::lround(128.f-dy)),0,255));
            p[2]=255;p[3]=255;
        }
    }
    return result;
}
} // namespace aiverse::lib::systems
