#pragma once
// One shader body for every backend. The text is GLSL ES 3.00 as the GLES, WebGL, Vulkan and WebGPU paths take it; for Metal
// portableMsl() rewrites the same text, so a pass has no second body that could drift from the first.
//
// The rewriter reads declarations at file scope and renames built-ins; it is not a compiler. What a body may use:
//   layout(std140) uniform U<n> { vec4|ivec4|mat4 a,b[5]; };      only these types: their layout is the same in MSL
//   uniform [precision] sampler2D|sampler2DArray|sampler3D|samplerDepth tex<n>[,tex<m>];
//       samplerDepth: a depth texture read without comparison; portableGlsl() turns it into sampler2D for GLSL
//   in / out varyings, layout(location=n) out vec4 name; const T name=...; functions with out / inout parameters; #define, #if
//   gl_VertexID, gl_InstanceID, gl_Position, gl_FragCoord, gl_FragDepth is not supported
// Not inside #if: uniforms, varyings, outputs. A matrix is multiplied by a scalar, never divided by one.
//
// Rows of a picture: a pass that draws into a texture sees texel (x,y) at gl_FragCoord (x+.5,y+.5) on every backend. A full
// screen triangle over such a target sets `intoTexture`, then vUv reads the same rows everywhere too. Pictures the renderer
// has drawn are upside down on Metal (DeviceInfo::renderTargetFlipY): a body asks for them through a uniform of its own.
#include "engine/gfx/MetalShaderSource.h"
#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aiverse::render {

namespace portable_detail {
inline bool word(char c) { return std::isalnum(static_cast<unsigned char>(c))||c=='_'; }
inline std::string trim(std::string_view s) {
    while(!s.empty()&&std::isspace(static_cast<unsigned char>(s.front())))s.remove_prefix(1);
    while(!s.empty()&&std::isspace(static_cast<unsigned char>(s.back())))s.remove_suffix(1);
    return std::string(s);
}
inline std::vector<std::string> words(std::string_view s) {
    std::vector<std::string> out;
    for(size_t i=0;i<s.size();) {
        if(!word(s[i])){++i;continue;}
        size_t j=i;while(j<s.size()&&word(s[j]))++j;
        out.emplace_back(s.substr(i,j-i));i=j;
    }
    return out;
}
inline std::string withoutComments(std::string_view s) {
    std::string out;out.reserve(s.size());
    for(size_t i=0;i<s.size();++i) {
        if(s[i]=='/'&&i+1<s.size()&&s[i+1]=='/') {while(i<s.size()&&s[i]!='\n')++i;if(i<s.size())out+='\n';continue;}
        out+=s[i];
    }
    return out;
}
// Names that differ between the two languages. A number is left alone: 1e5 holds no word.
inline std::string renamed(std::string_view s) {
    static constexpr std::pair<std::string_view,std::string_view> names[]={
        {"vec2","float2"},{"vec3","float3"},{"vec4","float4"},{"ivec2","int2"},{"ivec3","int3"},{"ivec4","int4"},
        {"uvec2","uint2"},{"uvec3","uint3"},{"uvec4","uint4"},{"mat2","float2x2"},{"mat3","float3x3"},{"mat4","float4x4"},
        {"texture","nsTexture"},{"textureLod","nsTextureLod"},{"texelFetch","nsFetch"},{"textureSize","nsSize"},
        {"atan","nsAtan"},{"mod","nsMod"},{"inversesqrt","rsqrt"},{"dFdx","dfdx"},{"dFdy","dfdy"},{"discard","discard_fragment()"},
        {"lessThan","nsLess"},{"greaterThan","nsGreater"},{"highp",""},{"mediump",""},{"lowp",""}};
    std::string out;out.reserve(s.size()+s.size()/8);
    for(size_t i=0;i<s.size();) {
        if(!word(s[i])){out+=s[i++];continue;}
        size_t j=i;while(j<s.size()&&word(s[j]))++j;
        const auto w=s.substr(i,j-i);std::string_view to=w;
        if(!std::isdigit(static_cast<unsigned char>(w[0])))for(const auto& [from,name]:names)if(w==from)to=name;
        out+=to;i=j;
    }
    return out;
}
struct Block {std::string name,members;std::vector<std::string> fields;};
struct Texture {std::string kind,name;int slot=0;};
struct Stage {
    std::vector<Block> blocks;std::vector<Texture> textures;
    std::vector<std::pair<std::string,std::string>> in,out,colors;  // type and name; colors: slot and name
    std::string constants,body;
};
// `T a, b[5]` -> every name with its brackets cut off.
inline std::vector<std::string> fieldNames(const std::string& members) {
    std::vector<std::string> out;size_t from=0;
    while(from<members.size()) {
        const size_t end=members.find(';',from);if(end==std::string::npos)break;
        std::string line=members.substr(from,end-from);from=end+1;
        std::string plain;int depth=0;
        for(char c:line){if(c=='[')++depth;if(!depth)plain+=c;if(c==']')--depth;}
        auto w=words(plain);if(w.empty())continue;
        w.erase(w.begin());                                     // the type
        out.insert(out.end(),w.begin(),w.end());
    }
    return out;
}
inline std::string parameters(std::string head) {
    for(const std::string key:{"inout","out","in"})for(size_t i=0;(i=head.find(key,i))!=std::string::npos;) {
        const size_t end=i+key.size();
        if((i&&word(head[i-1]))||end>=head.size()||word(head[end])){i=end;continue;}
        size_t a=end;while(a<head.size()&&!word(head[a]))++a;
        size_t b=a;while(b<head.size()&&word(head[b]))++b;
        const std::string type=head.substr(a,b-a);
        const std::string to=key=="in"?type:"thread "+type+"&";
        head.replace(i,b-i,to);i+=to.size();
    }
    return head;
}
inline Stage parse(std::string_view source) {
    const std::string s=withoutComments(source);Stage out;
    size_t i=0;
    while(i<s.size()) {
        if(std::isspace(static_cast<unsigned char>(s[i]))){out.body+=s[i++];continue;}
        if(s[i]=='#') {
            size_t j=i;while(j<s.size()&&s[j]!='\n')j+=s[j]=='\\'?2:1;
            out.body+=renamed(std::string_view(s).substr(i,j-i));i=j;continue;
        }
        size_t j=i;int paren=0;
        while(j<s.size()&&(paren||(s[j]!=';'&&s[j]!='{'))){if(s[j]=='(')++paren;if(s[j]==')')--paren;++j;}
        if(j>=s.size())break;
        const std::string head=trim(std::string_view(s).substr(i,j-i));const auto w=words(head);
        if(w.empty()){i=j+1;continue;}
        const auto has=[&](std::string_view name){return std::find(w.begin(),w.end(),name)!=w.end();};
        if(s[j]=='{') {
            size_t k=j+1;int depth=1;while(k<s.size()&&depth){if(s[k]=='{')++depth;if(s[k]=='}')--depth;++k;}
            const std::string inside=s.substr(j+1,k-j-2);
            if(has("uniform")) {
                Block b;b.name=w.back();b.members=renamed(inside);b.fields=fieldNames(inside);out.blocks.push_back(std::move(b));
                while(k<s.size()&&s[k]!=';')++k;
                i=k+1;continue;
            }
            std::string name=renamed(parameters(head));
            if(w.size()==2&&w[0]=="void"&&w[1]=="main")name="void shade()";
            out.body+=name+"{"+renamed(inside)+"}\n";i=k;continue;
        }
        if(w[0]=="precision"){i=j+1;continue;}
        if(w[0]=="uniform") {
            size_t k=1;while(k<w.size()&&w[k].compare(0,7,"sampler"))++k;
            for(size_t n=k+1;n<w.size();++n)out.textures.push_back({w[k],w[n],std::atoi(w[n].c_str()+3)});
        }else if(w[0]=="layout"&&has("out")) {
            out.colors.push_back({w[2],w.back()});
        }else if(w[0]=="in"||w[0]=="out"||w[0]=="flat") {
            const bool flat=w[0]=="flat";
            auto& list=(has("out"))?out.out:out.in;
            list.push_back({renamed(w[w.size()-2])+(flat?" [[flat]]":""),w.back()});
        }else if(w[0]=="const") {
            out.constants+="constant "+renamed(head.substr(5))+";\n";
        }
        i=j+1;
    }
    return out;
}
inline constexpr const char* kPrelude=AIVERSE_MSL_SOURCE(R"(
struct NsTex2{texture2d<float> t;sampler s;};
struct NsTexArray{texture2d_array<float> t;sampler s;};
struct NsTex3{texture3d<float> t;sampler s;};
struct NsTexDepth{depth2d<float> t;sampler s;};
static inline float4 nsTexture(NsTex2 a,float2 p){return a.t.sample(a.s,p);}
static inline float4 nsTexture(NsTexArray a,float3 p){return a.t.sample(a.s,p.xy,uint(max(p.z,0.0f)+0.5f));}
static inline float4 nsTexture(NsTex3 a,float3 p){return a.t.sample(a.s,p);}
static inline float4 nsTextureLod(NsTex2 a,float2 p,float l){return a.t.sample(a.s,p,level(l));}
static inline float4 nsTextureLod(NsTexArray a,float3 p,float l){return a.t.sample(a.s,p.xy,uint(max(p.z,0.0f)+0.5f),level(l));}
static inline float4 nsTextureLod(NsTex3 a,float3 p,float l){return a.t.sample(a.s,p,level(l));}
static inline float4 nsFetch(NsTex2 a,int2 p,int l){return a.t.read(uint2(p),uint(l));}
static inline float4 nsFetch(NsTexArray a,int3 p,int l){return a.t.read(uint2(p.xy),uint(p.z),uint(l));}
static inline float4 nsFetch(NsTexDepth a,int2 p,int l){return float4(a.t.read(uint2(p),uint(l)),0.0f,0.0f,1.0f);}
static inline int2 nsSize(NsTex2 a,int l){return int2(int(a.t.get_width(uint(l))),int(a.t.get_height(uint(l))));}
static inline int2 nsSize(NsTexDepth a,int l){return int2(int(a.t.get_width(uint(l))),int(a.t.get_height(uint(l))));}
static inline float nsAtan(float y,float x){return atan2(y,x);}
static inline float nsAtan(float x){return atan(x);}
static inline float nsMod(float x,float y){return x-y*floor(x/y);}
static inline bool2 nsLess(float2 a,float2 b){return a<b;}
static inline bool3 nsLess(float3 a,float3 b){return a<b;}
static inline bool2 nsGreater(float2 a,float2 b){return a>b;}
static inline bool3 nsGreater(float3 a,float3 b){return a>b;}
)");
inline std::string wrapped(const Stage& s,const char* name,bool vertex) {
    std::string out="struct "+std::string(name)+"{\n";
    for(const auto& b:s.blocks)out+="constant "+std::string(name)+b.name+"* p"+b.name+";\n";
    for(const auto& t:s.textures)out+=(t.kind=="sampler2DArray"?"NsTexArray ":t.kind=="sampler3D"?"NsTex3 ":t.kind=="samplerDepth"?"NsTexDepth ":"NsTex2 ")+t.name+";\n";
    for(const auto& [type,id]:s.in)out+=type.substr(0,type.find(' '))+" "+id+";\n";
    for(const auto& [type,id]:s.out)out+=type.substr(0,type.find(' '))+" "+id+";\n";
    for(const auto& c:s.colors)out+="float4 "+c.second+";\n";
    out+=vertex?"int gl_VertexID,gl_InstanceID;float4 gl_Position;\n":"float4 gl_FragCoord;\n";
    return out+s.body+"};\n";
}
inline std::string bindings(const Stage& s,const char* name,std::string& set) {
    std::string out;
    for(const auto& b:s.blocks) {
        const int slot=std::atoi(b.name.c_str()+1);
        out+=",constant "+std::string(name)+b.name+"& b"+std::to_string(slot)+" [[buffer("+std::to_string(1+slot)+")]]";
        set+="s.p"+b.name+"=&b"+std::to_string(slot)+";";
    }
    for(const auto& t:s.textures) {
        const std::string n=std::to_string(t.slot);
        out+=std::string(",")+(t.kind=="sampler2DArray"?"texture2d_array":t.kind=="sampler3D"?"texture3d":t.kind=="samplerDepth"?"depth2d":"texture2d")+
             "<float> t"+n+" [[texture("+n+")]],sampler s"+n+" [[sampler("+n+")]]";
        set+="s."+t.name+".t=t"+n+";s."+t.name+".s=s"+n+";";
    }
    return out;
}
} // namespace portable_detail

/// GLSL for every backend that takes it. A list of textures becomes a line for each: Vulkan binds a declaration, not a name.
inline std::string portableGlsl(std::string s) {
    using namespace portable_detail;
    for(size_t i=0;(i=s.find("samplerDepth",i))!=std::string::npos;)s.replace(i,12,"sampler2D");
    for(size_t i=0;(i=s.find("uniform",i))!=std::string::npos;) {
        const size_t end=s.find_first_of(";{",i);
        if((i&&word(s[i-1]))||end==std::string::npos||s[end]=='{'||s.find("sampler",i)>end||s.find(',',i)>end){i+=7;continue;}
        const std::string line=s.substr(i,end-i);const size_t comma=line.find(',');
        const std::string first=trim(std::string_view(line).substr(0,comma));
        size_t name=first.size();while(name&&word(first[name-1]))--name;
        std::string out=first;
        for(const auto& w:words(std::string_view(line).substr(comma)))out+=";"+first.substr(0,name)+w;
        s.replace(i,end-i,out);i+=out.size();
    }
    return s;
}
inline std::string portableMsl(const std::string& vertex,const std::string& fragment,bool intoTexture=false) {
#if AIVERSE_MSL_SOURCE_KEPT
    using namespace portable_detail;
    const Stage v=parse(vertex),f=parse(fragment);
    std::string out=std::string("#include <metal_stdlib>\nusing namespace metal;\n")+kPrelude;
    // Structures first: afterwards every field is a macro that reads through the stage's pointer.
    std::vector<std::string> named;std::string macros;
    for(const auto& [stage,prefix]:{std::pair{&v,"V"},std::pair{&f,"F"}})for(const auto& b:stage->blocks) {
        out+="struct "+std::string(prefix)+b.name+"{"+b.members+"};\n";
        for(const auto& field:b.fields)if(std::find(named.begin(),named.end(),field)==named.end()) {
            named.push_back(field);macros+="#define "+field+" (p"+b.name+"->"+field+")\n";
        }
    }
    out+="struct VarOut{float4 pos [[position]];";
    for(const auto& [type,id]:v.out) {
        const size_t cut=type.find(' ');
        out+=type.substr(0,cut)+" "+id+(cut==std::string::npos?"":type.substr(cut))+";";
    }
    out+="};\n"+v.constants;
    if(f.constants!=v.constants)out+=f.constants;
    out+=macros+wrapped(v,"V",true)+wrapped(f,"F",false);
    std::string set;const std::string vb=bindings(v,"V",set);
    out+="vertex VarOut vs_main(uint vid [[vertex_id]],uint iid [[instance_id]]"+vb+"){V s;"+set+
         "s.gl_VertexID=int(vid);s.gl_InstanceID=int(iid);s.shade();VarOut o;o.pos=s.gl_Position;"+(intoTexture?"o.pos.y=-o.pos.y;":"");
    for(const auto& [type,id]:v.out)out+="o."+id+"=s."+id+";";
    out+="return o;}\nstruct ColorOut{";
    for(const auto& [slot,id]:f.colors)out+="float4 "+id+" [[color("+slot+")]];";
    set.clear();const std::string fb=bindings(f,"F",set);
    out+="};\nfragment ColorOut fs_main(VarOut in [[stage_in]]"+fb+"){F s;"+set+"s.gl_FragCoord=in.pos;";
    for(const auto& [type,id]:f.in)out+="s."+id+"=in."+id+";";
    out+="s.shade();ColorOut o;";
    for(const auto& [slot,id]:f.colors)out+="o."+id+"=s."+id+";";
    return out+"return o;}\n";
#else
    (void)vertex;(void)fragment;(void)intoTexture;return {};
#endif
}

} // namespace aiverse::render
