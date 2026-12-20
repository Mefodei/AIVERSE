#include <map>
#include "HumanMaterials.h"
#include "HumanAppearance.h"
#include "engine/render/Subsurface.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "HumanAppearanceBake.h"

namespace aiverse::vivid {
namespace {
Json vector4(float a,float b,float c,float d=1.0f) {
    auto x=Json::array();
    for(float v:{a,b,c,d})x.push(Json::number(double(v),6));
    return x;
}
struct Nodes {
    Json graph=Json::object(), list=Json::array();
    int serial=0;
    std::string add(const char* op,
                    std::initializer_list<std::string> inputs={},
                    Json value={}) {
        const std::string name="h"+std::to_string(serial++);
        auto item=Json::object();
        item.set("id",Json::string(name));
        item.set("op",Json::string(op));
        if(inputs.size()) {
            auto source=Json::array();
            for(const auto& input:inputs)source.push(Json::string(input));
            item.set("inputs",std::move(source));
        }
        if(!value.isNull())item.set("value",std::move(value));
        list.push(std::move(item));
        return name;
    }
    // Identical constants share one node. Layered makeup may use the material extension.
    std::map<std::string,std::string> constants;
    std::string cached(Json value) {
        const auto key=value.dump();
        if(auto it=constants.find(key);it!=constants.end())return it->second;
        return constants[key]=add("constant",{},std::move(value));
    }
    std::string constant(float scalar) {return cached(Json::number(double(scalar),6));}
    std::string color(const std::array<float,3>& rgb) {return cached(vector4(rgb[0],rgb[1],rgb[2]));}
    std::string vec(float a,float b,float c,float d) {return cached(vector4(a,b,c,d));}
    std::string scalarOp(const char* op,std::string input) {
        return add(op,{std::move(input)});
    }
    std::string binary(const char* op,std::string a,std::string b) {
        return add(op,{std::move(a),std::move(b)});
    }
    std::string ternary(const char* op,std::string a,std::string b,std::string c) {
        return add(op,{std::move(a),std::move(b),std::move(c)});
    }
    std::shared_ptr<const render::graph::Program> finish(
        const std::string& output, const std::string& roughness,
        bool high=false) {
        graph.set("version",Json::number(std::int64_t(1)));
        graph.set("domain",Json::string("material"));
        if(list.size()>128)graph.set("nodeBudget",Json::number(int64_t(192)));
        graph.set("nodes",std::move(list));
        if(high)graph.set("minQuality",Json::string("high"));
        auto outs=Json::object();
        outs.set("color",Json::string(output));
        if(!roughness.empty())outs.set("roughness",Json::string(roughness));
        graph.set("outputs",std::move(outs));
        return std::make_shared<const render::graph::Program>(
            render::graph::compile(graph,"material"));
    }
};
render::Material basic(const char* name,std::array<float,3> color,float rough) {
    render::Material m;
    m.name=name;
    m.baseColor={color[0],color[1],color[2],1.0f};
    m.roughness=rough;
    m.metallic=0;
    m.vertexColors=false;
    return m;
}
std::shared_ptr<const render::graph::Program> skinGraph(const HumanSkin& d) {
    Nodes g;
    const auto input=g.add("input");
    const auto uv=g.add("uv");
    const auto normal=g.add("normal");
    const auto view=g.add("viewDirection");
    std::array<float,3> pigment;
    for(int i=0;i<3;++i)
        pigment[std::size_t(i)]=std::clamp(d.melaninColor[std::size_t(i)]*
                    (1.04f-d.melanin*0.22f),0.02f,1.0f);
    const auto base=g.binary("multiply",input,g.color(pigment));
    const auto poreFreq=g.constant(42.0f+85.0f*d.poreScale);
    const auto poreUv=g.binary("multiply",uv,poreFreq);
    const auto noise=g.scalarOp("gradientNoise",poreUv);
    const auto poreOffset=g.binary("subtract",noise,g.constant(0.5f));
    const auto pore=g.binary("multiply",poreOffset,g.constant(0.06f*d.poreScale));
    const auto wrinkleUv=g.binary("multiply",uv,
                                  g.constant(20.0f+60.0f*d.wrinkleStrength));
    const auto wrinkleNoise=g.scalarOp("gradientNoise",wrinkleUv);
    const auto wrinkle=g.binary("multiply",
                     g.binary("subtract",wrinkleNoise,g.constant(0.5f)),
                     g.constant(0.085f*d.wrinkleStrength));
    const auto skinNoise=g.binary("multiply",base,
             g.binary("add",g.constant(1.0f),g.binary("add",pore,wrinkle)));
    const auto fresnel=g.ternary("fresnel",normal,view,g.constant(2.4f));
    const auto blood=g.color({0.17f*d.hemoglobin,
                             0.035f*d.hemoglobin,0.023f*d.hemoglobin});
    // Broad hemoglobin tint at grazing angles plus shallow diffuse warmth.
    // This is an artist-controlled surface approximation, not screen-space SSS.
    const auto scatter=g.binary("multiply",fresnel,
                    g.binary("multiply",blood,g.constant(d.scatteringMm/6.0f)));
    const auto shallow=g.binary("multiply",blood,
        g.constant(std::clamp(d.scatteringMm/6.0f,0.0f,1.0f)*0.12f));
    const auto skinColor=g.scalarOp("clamp",g.binary("add",skinNoise,
                                    g.binary("add",scatter,shallow)));
    const auto finalRoughness=g.constant(std::clamp(
            d.roughness*(1.0f-0.55f*d.oiliness-0.22f*d.wetness),0.04f,1.0f));
    return g.finish(skinColor,finalRoughness);
}
std::shared_ptr<const render::graph::Program> irisGraph(const HumanEyes& d) {
    Nodes g;
    const auto uv=g.add("uv");
    const auto origin=g.add("constant",{},vector4(0.5f,0.5f,0,0));
    const auto radius=g.scalarOp("length3",g.binary("subtract",uv,origin));
    const auto pupilRadius=std::max(0.02f,d.irisRadius*d.pupil*0.5f);
    const auto irisRadius=std::max(0.10f,d.irisRadius*0.49f);
    const auto irisMask=g.scalarOp("oneMinus",
        g.ternary("smoothstep",g.constant(irisRadius-0.012f),
                  g.constant(irisRadius+0.012f),radius));
    const auto pupilMask=g.scalarOp("oneMinus",
        g.ternary("smoothstep",g.constant(pupilRadius-0.01f),
                  g.constant(pupilRadius+0.01f),radius));
    const auto pupil=g.color({0.008f,0.009f,0.012f});
    const auto sclera=g.color({0.92f,0.89f-d.scleraRedness*0.12f,
                              0.86f-d.scleraRedness*0.18f});
    const auto fibreNoise=g.scalarOp("gradientNoise",
                       g.binary("multiply",uv,g.constant(85.0f)));
    // Layered iris: fine radial fibers plus a lower-frequency crypt band.
    // The radial term is centered on the actual pupil UV rather than
    // absolute UV, preventing the texture from drifting with iris scaling.
    const auto radialUv=g.binary("subtract",uv,origin);
    const auto radialNoise=g.scalarOp("gradientNoise",
        g.binary("multiply",radialUv,
                 g.add("constant",{},vector4(108.0f,108.0f,0,0))));
    const auto cryptNoise=g.scalarOp("gradientNoise",
        g.binary("multiply",radialUv,g.constant(24.0f)));
    const auto fiberVariation=g.binary("add",g.constant(0.72f),
        g.binary("add",g.binary("multiply",fibreNoise,g.constant(0.20f)),
            g.binary("add",g.binary("multiply",radialNoise,g.constant(0.14f)),
                          g.binary("multiply",cryptNoise,g.constant(0.10f)))));
    const auto irisColor=g.binary("multiply",g.color(d.irisColor),fiberVariation);
    const auto iris=g.ternary("mix",sclera,irisColor,irisMask);
    const auto eye=g.ternary("mix",iris,pupil,pupilMask);
    const auto limbalOuter=g.scalarOp("oneMinus",
        g.ternary("smoothstep",g.constant(irisRadius-0.055f),
                  g.constant(irisRadius-0.015f),radius));
    const auto limbal=g.binary("subtract",irisMask,limbalOuter);
    const auto darkening=g.binary("multiply",limbal,
                          g.constant(0.25f*d.limbus));
    const auto result=g.scalarOp("clamp",
                   g.binary("multiply",eye,
                       g.binary("subtract",g.constant(1.0f),darkening)));
    return g.finish(result,g.constant(0.19f),true);
}
std::shared_ptr<const render::graph::Program> hairGraph(const HumanGroom& d) {
    Nodes g;
    const auto uv=g.add("uv");
    const auto strands=g.scalarOp("gradientNoise",
        g.binary("multiply",uv,g.add("constant",{},
                                   vector4(65.0f,6.0f,0,0))));
    const auto variation=g.binary("add",g.constant(0.62f),
        g.binary("multiply",strands,g.constant(0.45f)));
    const auto facing=g.ternary("fresnel",g.add("normal"),
                        g.add("viewDirection"),g.constant(4.0f));
    // A second longitudinal low-frequency modulation softens the repeated
    // glints on cards while retaining the dedicated renderer Hair BRDF.
    const auto longitudinal=g.scalarOp("gradientNoise",
        g.binary("multiply",uv,
                 g.add("constant",{},vector4(3.0f,17.0f,0,0))));
    const auto glint=g.binary("multiply",facing,
        g.binary("add",g.constant(0.10f),
            g.binary("multiply",longitudinal,g.constant(0.16f))));
    const auto highlight=g.binary("add",variation,glint);
    const auto melaninDarkening=g.constant(1.0f-0.38f*d.melanin);
    const auto color=g.scalarOp("clamp",g.binary("multiply",
             g.binary("multiply",g.color(d.color),melaninDarkening),highlight));
    // Keep sampled coverage through both colour and shadow graph evaluation.
    // Procedural RGB must not turn imported alpha-masked cards opaque.
    const auto covered=g.binary("setAlpha",color,g.scalarOp("alpha",g.add("input")));
    return g.finish(covered,g.constant(std::clamp(d.roughness,0.05f,1.0f)));
}
// Mobile/medium-specific graphs share the full ShaderGraph compiler, while
// reducing nodes rather than hiding costly effects behind a runtime branch.
std::shared_ptr<const render::graph::Program> compactSkinGraph(
        const HumanSkin& d,HumanMaterialQuality quality) {
    Nodes g;
    std::array<float,3> pigment{};
    for(int i=0;i<3;++i)
        pigment[std::size_t(i)]=std::clamp(d.melaninColor[std::size_t(i)]*
                    (1.04f-d.melanin*0.22f),0.02f,1.0f);
    const auto base=g.binary("multiply",g.add("input"),g.color(pigment));
    const auto rough=g.constant(std::clamp(
        d.roughness*(1.0f-0.55f*d.oiliness-0.22f*d.wetness),0.04f,1.0f));
    if(quality==HumanMaterialQuality::Low)return g.finish(base,rough);
    const auto fresnel=g.ternary("fresnel",g.add("normal"),
                                g.add("viewDirection"),g.constant(2.4f));
    const auto blood=g.color({0.17f*d.hemoglobin,
                             0.035f*d.hemoglobin,0.023f*d.hemoglobin});
    const auto scatter=g.binary("multiply",fresnel,
        g.binary("multiply",blood,g.constant(d.scatteringMm/8.0f)));
    return g.finish(g.scalarOp("clamp",g.binary("add",base,scatter)),rough);
}
std::shared_ptr<const render::graph::Program> compactIrisGraph(
        const HumanEyes& d,HumanMaterialQuality quality) {
    Nodes g;
    const auto uv=g.add("uv");
    const auto center=g.add("constant",{},vector4(0.5f,0.5f,0,0));
    const auto radius=g.scalarOp("length3",g.binary("subtract",uv,center));
    const auto irisRadius=std::max(0.10f,d.irisRadius*0.49f);
    const auto pupilRadius=std::max(0.02f,d.irisRadius*d.pupil*0.5f);
    const auto irisMask=g.scalarOp("oneMinus",g.ternary("smoothstep",
        g.constant(irisRadius-0.012f),g.constant(irisRadius+0.012f),radius));
    const auto pupilMask=g.scalarOp("oneMinus",g.ternary("smoothstep",
        g.constant(pupilRadius-0.010f),g.constant(pupilRadius+0.010f),radius));
    const auto sclera=g.color({0.92f,0.89f-d.scleraRedness*0.12f,
                              0.86f-d.scleraRedness*0.18f});
    auto iris=g.color(d.irisColor);
    if(quality==HumanMaterialQuality::Medium) {
        const auto grain=g.scalarOp("gradientNoise",
            g.binary("multiply",uv,g.constant(43.0f)));
        iris=g.binary("multiply",iris,
            g.binary("add",g.constant(0.86f),
                         g.binary("multiply",grain,g.constant(0.20f))));
    }
    const auto colored=g.ternary("mix",sclera,iris,irisMask);
    const auto eye=g.ternary("mix",colored,
                               g.color({0.008f,0.009f,0.012f}),pupilMask);
    return g.finish(eye,g.constant(0.19f));
}
std::shared_ptr<const render::graph::Program> compactHairGraph(
        const HumanGroom& d,HumanMaterialQuality quality) {
    Nodes g;
    const auto darkness=g.constant(1.0f-0.38f*d.melanin);
    auto color=g.binary("multiply",g.color(d.color),darkness);
    if(quality==HumanMaterialQuality::Medium) {
        const auto grain=g.scalarOp("gradientNoise",
            g.binary("multiply",g.add("uv"),
                g.add("constant",{},vector4(65.0f,6.0f,0,0))));
        color=g.binary("multiply",color,g.binary("add",
            g.constant(0.75f),g.binary("multiply",grain,g.constant(0.30f))));
    }
    // Keep sampled coverage through both colour and shadow graph evaluation.
    // Procedural RGB must not turn imported alpha-masked cards opaque.
    const auto covered=g.binary("setAlpha",color,g.scalarOp("alpha",g.add("input")));
    return g.finish(covered,g.constant(std::clamp(d.roughness,0.05f,1.0f)));
}
void enforceGraphBudget(const render::Material& material,
                        HumanMaterialQuality quality) {
    if(!material.shaderGraph)return;
    const auto budget=humanMaterialBudget(quality);
    if(material.shaderGraph->nodes>budget.maxNodes ||
       material.shaderGraph->samples>budget.maxSamples)
        throw std::runtime_error("VIVID material graph exceeded quality budget");
}
} // namespace

render::Material humanMaterial(HumanSurface surface,const HumanDNA& dna,
                               HumanMaterialQuality quality) {
    dna.validate();
    render::Material m;
    switch(surface) {
    case HumanSurface::Skin:
        m=basic("VIVID skin",dna.skin.melaninColor,dna.skin.roughness);
        m.shaderGraph=quality==HumanMaterialQuality::High
            ?skinGraph(dna.skin):compactSkinGraph(dna.skin,quality);
        m.shading=render::ShadingModel::Skin;
        m.humanProfile={dna.skin.scatteringMm/6.0f,dna.skin.wetness};
        // Skin scattering: the universal subsurface block, preset "skin" (engine/assets/materials/
        // subsurface-presets.json) scaled by the authored scattering distance.
        m.subsurface=render::scaledSubsurface(render::subsurfacePreset("skin"),
            std::clamp(dna.skin.scatteringMm/6.0f,0.0f,1.0f));
        m.roughness=std::clamp(dna.skin.roughness-dna.skin.oiliness*0.23f,0.04f,1.0f);
        break;
    case HumanSurface::Iris:
        m=basic("VIVID layered iris",dna.eyes.irisColor,0.19f);
        m.shaderGraph=quality==HumanMaterialQuality::High
            ?irisGraph(dna.eyes):compactIrisGraph(dna.eyes,quality);
        m.shading=render::ShadingModel::Eye;
        m.humanProfile={dna.eyes.corneaIor,dna.eyes.tearFilm};
        break;
    case HumanSurface::Sclera:
        // The sclera is not pure white. Small blood-vessel absorption is
        // driven by authored DNA and must affect the actual PBR material.
        m=basic("VIVID sclera",{
            0.92f,
            std::clamp(0.89f-0.12f*dna.eyes.scleraRedness,0.0f,1.0f),
            std::clamp(0.86f-0.18f*dna.eyes.scleraRedness,0.0f,1.0f)},0.24f);
        break;
    case HumanSurface::Cornea:
        m=basic("VIVID cornea",{1.0f,1.0f,1.0f},0.04f);
        m.alpha=render::AlphaMode::Blend;
        m.baseColor.w=std::clamp(0.07f+0.09f*dna.eyes.tearFilm,0.01f,0.22f);
        m.castShadow=false;
        m.doubleSided=true;
        m.shading=render::ShadingModel::Eye;
        m.humanProfile={dna.eyes.corneaIor,dna.eyes.tearFilm};
        break;
    case HumanSurface::Hair:
        m=basic("VIVID groom",dna.groom.color,dna.groom.roughness);
        m.shaderGraph=quality==HumanMaterialQuality::High
            ?hairGraph(dna.groom):compactHairGraph(dna.groom,quality);
        m.shading=render::ShadingModel::Hair;
        m.humanProfile={0.65f+dna.groom.clump*0.30f,dna.groom.roughness};
        m.doubleSided=true;
        break;
    case HumanSurface::Eyelash:
        m=basic("VIVID eyelash",dna.groom.color,0.52f);
        m.doubleSided=true;
        m.shading=render::ShadingModel::Hair;
        m.humanProfile={0.35f,0.55f};
        break;
    case HumanSurface::Teeth:
        m=basic("VIVID teeth",{0.88f,0.83f,0.72f},0.25f);
        break;
    }
    if(quality==HumanMaterialQuality::Low &&
       (surface==HumanSurface::Skin || surface==HumanSurface::Iris ||
        surface==HumanSurface::Cornea || surface==HumanSurface::Hair ||
        surface==HumanSurface::Eyelash))
        m.shading=render::ShadingModel::Pbr;
    enforceGraphBudget(m,quality);
    return m;
}
render::Material humanMaterial(HumanSurface surface,const HumanDNA& dna) {
    return humanMaterial(surface,dna,HumanMaterialQuality::High);
}
render::Material humanMaterialFromSource(HumanSurface surface,
                                        const HumanDNA& dna,
                                        const render::Material& source,
                                        HumanMaterialQuality quality) {
    auto dst=humanMaterial(surface,dna,quality);
    // The imported texture array remains in the owning render::Model; its
    // integer indices are still valid after remapping the material factors.
    dst.baseTex=source.baseTex;
    dst.mrTex=source.mrTex;
    dst.normalTex=source.normalTex;
    dst.occlusionTex=source.occlusionTex;
    dst.emissiveTex=source.emissiveTex;
    dst.teamTex=source.teamTex;
    dst.normalScale=source.normalScale;
    dst.occlusionStrength=source.occlusionStrength;
    dst.uvScale=source.uvScale;
    dst.uvOffset=source.uvOffset;
    dst.uvRotation=source.uvRotation;
    dst.emissive=source.emissive;
    dst.emissiveStrength=source.emissiveStrength;
    dst.name=source.name;
    if(surface==HumanSurface::Hair || surface==HumanSurface::Eyelash) {
        dst.doubleSided=true;
        dst.alpha=source.alpha;   // preserve artist alpha-masked hair cards
        dst.alphaCutoff=source.alphaCutoff;
        dst.transparent=source.transparent;
        dst.baseColor.w=source.baseColor.w;
    }
    // Cornea always retains the DNA tear-film transparent material; imported
    // alpha modes do not turn the corneal shell into an opaque depth writer.
    return dst;
}

render::Material humanMaterialFromSource(HumanSurface surface,
                                        const HumanDNA& dna,
                                        const render::Material& source) {
    return humanMaterialFromSource(surface,dna,source,
                                   HumanMaterialQuality::High);
}
HumanSurfaceMaterials humanMaterials(const HumanDNA& dna,
                                     HumanMaterialQuality quality) {
    return {humanMaterial(HumanSurface::Skin,dna,quality),
            humanMaterial(HumanSurface::Iris,dna,quality),
            humanMaterial(HumanSurface::Sclera,dna,quality),
            humanMaterial(HumanSurface::Cornea,dna,quality),
            humanMaterial(HumanSurface::Hair,dna,quality),
            humanMaterial(HumanSurface::Eyelash,dna,quality),
            humanMaterial(HumanSurface::Teeth,dna,quality)};
}
HumanSurfaceMaterials humanMaterials(const HumanDNA& dna) {
    return humanMaterials(dna,HumanMaterialQuality::High);
}

static void appearanceImpl(render::Model& model,const HumanAppearance& look,int bakeSize) {
    // Validate the entire recipe and all mappings before modifying the candidate.
    (void)HumanAppearance::fromJson(look.toJson());
    for(const auto& [name,role]:look.materials)
        if(model.findMaterial(name)<0)throw std::invalid_argument("Appearance material missing: "+name);
    auto materials=model.materials;
    const bool library=std::any_of(model.meshes.begin(),model.meshes.end(),
        [](const auto& mesh){return mesh.name=="VividHead";});
    for(const auto& [name,role]:look.materials) {
        const bool portrait=library && name=="Skin" && role=="skin";
        auto& m=materials[std::size_t(model.findMaterial(name))];
        const auto value=[&](const char* key){return look.get(key);};
        Nodes g;
        const auto input=g.add("input"),uv=g.add("uv");
        auto alpha=g.scalarOp("alpha",input),color=input;
        float rough=.65f;
        std::string surfaceRoughness;
        auto c=[&](float x){return g.constant(x);};
        auto mul=[&](std::string a,std::string b){return g.binary("multiply",a,b);};
        auto add=[&](std::string a,std::string b){return g.binary("add",a,b);};
        auto sub=[&](std::string a,std::string b){return g.binary("subtract",a,b);};
        auto mix=[&](std::string a,std::string b,std::string t){return g.ternary("mix",a,b,t);};
        auto rgb=[&](const char* a,const char* b,const char* d){return g.color({value(a),value(b),value(d)});};
        auto smooth=[&](float a,float b,std::string x){return g.ternary("smoothstep",c(a),c(b),x);};
        m.shading=render::ShadingModel::Pbr; // imported PBR, no extra fixed glint lobes
        m.metallic=0;
        if(role=="skin" || role=="cloth") {
            const bool skin=role=="skin";
            const std::string group=skin?"skin.":"cloth.";
            rough=look.get(group+"roughness");
            if(skin)rough=std::clamp(rough-value("skin.oiliness")*.2f-value("skin.wetness")*.3f,.15f,1.f);
            m.normalScale=look.get(group+"normal");
            // Accentuate authored fine creases without imposing a face UV layout on body skin.
            if(skin)m.normalScale=std::min(2.f,m.normalScale*(1.f+.55f*value("skin.wrinkles")));
            auto luminance=g.binary("dot3",input,g.color({.2126f,.7152f,.0722f}));
            color=mix(luminance,input,c(look.get(group+"saturation")));
            color=mul(color,c(std::exp2(look.get(group+"exposure"))));
            if(!skin) {
                color=mul(color,rgb("cloth.tintR","cloth.tintG","cloth.tintB"));
                // Fabric: sheen lobe (Charlie) + damped GGX instead of a plastic highlight.
                m.shading=render::ShadingModel::Cloth;
                m.humanProfile={value("cloth.sheen"),value("cloth.sheenRoughness")};
            }
            if(skin) {
                // VIVID skin BRDF (dual specular, F0 0.028) and the universal subsurface block for scattering:
                // preset "skin" scaled by the look, in volume mode so thin parts (ears, nostrils, lids) transmit
                // light with Beer-Lambert per channel. Mean free path in real units: the preset's red path
                // scaled by skin.scatterMm; melanin (epidermis) shortens green / blue, haemoglobin (dermis)
                // absorbs green / blue.
                // Baked (portable) looks stay PBR; the subsurface block is plain material data and stays.
                if(!bakeSize){m.shading=render::ShadingModel::Skin;m.humanProfile={value("skin.scatter"),value("skin.wetness")};}
                auto sss=render::scaledSubsurface(render::subsurfacePreset("skin"),value("skin.scatter"));
                const float k=value("skin.scatterMm")/(1000.f*std::max(sss.mfp.x,1e-6f)),mel=value("skin.melanin"),hb=value("skin.hemoglobin");
                sss.mfp={sss.mfp.x*k,sss.mfp.y*k*(1-.35f*mel)*(1-.3f*hb),sss.mfp.z*k*(1-.5f*mel)*(1-.15f*hb)};
                sss.thickness=value("skin.transmission");
                if(sss.thickness>0)sss.mode=render::SubsurfaceMode::Volume;
                if(const char* dbg=std::getenv("AIVERSE_DEBUG_SSS")){if(dbg[0]=='l')sss.localLights=false;if(dbg[0]=='n')sss.mode=render::SubsurfaceMode::None;if(dbg[0]=='b')sss.backlight=0;}
                m.subsurface=sss;
                m.occlusionStrength=value("skin.cavity");
                color=mix(g.color({.45f,.3f,.22f}),color,c(value("skin.texture")));
                color=add(mul(sub(color,c(.18f)),c(value("skin.contrast")+.08f*value("skin.wrinkles"))),c(.18f));
                color=mul(color,rgb("skin.tintR","skin.tintG","skin.tintB"));
                color=mul(color,g.color({1.f+value("skin.redness")*.4f,1.f-value("skin.redness")*.18f,1.f-value("skin.redness")*.2f}));
                const float amount=value("skinGen.amount");
                auto skinDetail=[&](std::string base,const std::string& coords,float gain,float density,float poreGain) {
                    const auto noise=g.scalarOp("gradientNoise",mul(coords,c(value("skin.freckleScale"))));
                    const auto freckles=smooth(1.f-density*.45f,1.f,noise);
                    base=mul(base,sub(c(1),mul(freckles,c(gain))));
                    const auto pores=g.scalarOp("gradientNoise",mul(coords,c(value("skin.poreScale"))));
                    return mul(base,add(c(1),mul(sub(pores,c(.5f)),c(poreGain))));
                };
                const auto original=skinDetail(color,uv,value("skin.freckles")*value("skin.freckleTone"),
                                               value("skin.freckleDensity"),.12f*value("skin.pores"));
                if(amount>0) {
                    // Integer mixing happens once per recipe. Only the resulting UV offset
                    // enters the material graph, shared between live shading and the baker.
                    uint32_t bits=uint32_t(value("skinGen.seed"))+0x9e3779b9u;
                    bits^=bits>>16;bits*=0x7feb352du;bits^=bits>>15;bits*=0x846ca68bu;bits^=bits>>16;
                    const auto shifted=add(uv,g.vec(float(bits&65535u)/65536.f,float(bits>>16)/65536.f,0,0));
                    const float depth=value("skinGen.tone"),warm=value("skinGen.warmth");
                    const auto pigment=g.color({.74f*std::exp(-2.38f*depth)*(1+.09f*warm),
                                                .47f*std::exp(-2.82f*depth)*(1+.025f*warm),
                                                .36f*std::exp(-2.93f*depth)*(1-.16f*warm)});
                    // Preserve painted shading and features, including lips and brows.
                    // Flat materials can generate a base without an authored colour map.
                    auto generated=pigment;
                    if(m.baseTex>=0)generated=mul(pigment,add(c(.58f),mul(color,c(2.f))));
                    auto pattern=[&](float scale){
                        return sub(g.scalarOp("gradientNoise",mul(shifted,c(scale))),c(.5f));
                    };
                    const auto broad=add(pattern(7.f),mul(pattern(29.f),c(.45f)));
                    generated=mul(generated,add(c(1),mul(broad,c(.75f*value("skinGen.variation")))));
                    const float flush=value("skinGen.flush");
                    generated=mul(generated,add(c(1),mul(pattern(14.f),g.color({.48f*flush,-.35f*flush,-.32f*flush}))));
                    const float spots=value("skinGen.freckles");
                    generated=skinDetail(generated,shifted,.83f*spots,.48f+.47f*spots,.32f*value("skinGen.pores"));
                    color=mix(original,generated,c(amount));
                    rough=std::lerp(rough,.78f-.41f*value("skinGen.sheen"),amount);
                } else color=original;
                // Makeup layers: soft UV ellipses (mask 1 inside, 0 outside).
                auto ellipse=[&](float u,float v,float w,float h){
                    const auto d=g.scalarOp("length3",mul(sub(uv,g.vec(u,v,0,1)),g.vec(1.f/w,1.f/h,0,0)));
                    return sub(c(1),smooth(.55f,1.f,d));};
                // Preserve the source undertone. Warm and cool patches vary at
                // two scales independently of the optional skin generator.
                if(const float gain=value("skin.complexion");gain>0) {
                    const auto patch=[&](float scale) {
                        return sub(g.scalarOp("gradientNoise",mul(uv,c(scale))),c(.5f));
                    };
                    color=mul(color,add(c(1),mul(add(patch(26),mul(c(.5f),patch(87))),
                        g.color({.24f*gain,-.13f*gain,-.17f*gain}))));
                }
                // In the shared VIVID atlas U increases down the face. Never
                // paint lips at these coordinates on an unrelated import.
                if(const float gain=value("skin.vividLips");portrait && gain>0) {
                    const auto lips=ellipse(.906f,.51684f,.016f,.024f);
                    color=mul(color,add(c(1),mul(lips,g.color({.15f*gain,-.34f*gain,-.24f*gain}))));
                }
                const float fu=value("makeup.faceU");
                if(value("makeup.stubble")>0) {
                    const float sz=value("makeup.stubbleSize");
                    const auto dots=g.binary("step",c(1.f-value("makeup.stubbleDensity")*.5f),g.scalarOp("gradientNoise",mul(uv,c(900))));
                    color=mul(color,sub(c(1),mul(mul(dots,ellipse(fu,value("makeup.stubbleV"),sz*1.4f,sz)),c(value("makeup.stubble")*.65f))));
                }
                if(value("makeup.shadow")>0) {
                    const float off=value("makeup.shadowOffset"),v=value("makeup.shadowV"),w=value("makeup.shadowW"),h=value("makeup.shadowH");
                    const auto m2=g.scalarOp("clamp",add(ellipse(fu-off,v,w,h),ellipse(fu+off,v,w,h)));
                    color=mix(color,mul(color,rgb("makeup.shadowR","makeup.shadowG","makeup.shadowB")),mul(m2,c(value("makeup.shadow"))));
                }
                if(value("makeup.blush")>0) {
                    const float off=value("makeup.blushOffset"),v=value("makeup.blushV"),r=value("makeup.blushSize");
                    const auto m2=g.scalarOp("clamp",add(ellipse(fu-off,v,r,r),ellipse(fu+off,v,r,r)));
                    color=mix(color,mul(color,mul(rgb("makeup.blushR","makeup.blushG","makeup.blushB"),c(1.5f))),mul(m2,c(value("makeup.blush")*.6f)));
                }
                if(value("makeup.lips")>0)
                    color=mix(color,rgb("makeup.lipR","makeup.lipG","makeup.lipB"),mul(ellipse(fu,value("makeup.lipV"),value("makeup.lipW"),value("makeup.lipH")),c(value("makeup.lips")*.85f)));
            }
        } else if(role=="teeth"||role=="oral") {
            const bool enamel=role=="teeth";
            rough=enamel?.46f:.48f-.30f*value("mouth.wetness");
            // Retain the source colour and cavity map, including mixed teeth/gum atlases.
            if(enamel && library && name=="Teeth" && m.baseTex>=0) {
                // VividActors packs gums and enamel together. The generated
                // linear cavity tint (.40, .34, .30) is already in input.
                // Keep red gum tissue and recessed dark texels in shadow.
                const auto r=g.scalarOp("red",input),green=g.scalarOp("green",input);
                const auto neutral=smooth(.001f,.022f,sub(green,mul(r,c(.39f))));
                const auto exposed=mul(neutral,smooth(.012f,.066f,green));
                const auto ivory=mul(input,g.color({2.38f,2.58f,2.66f}));
                color=mix(input,mul(ivory,c(value("mouth.enamel"))),exposed);
                rough=.38f;
            } else if(enamel)color=mul(input,c(value("mouth.enamel")));
        } else if(role=="brows"||role=="beard") {
            rough=.76f;
            m.baseColor={1,1,1,m.baseColor.w};
            const float mel=look.get(role+".melanin"),gray=look.get(role+".gray");
            const auto pigment=g.color({std::exp(-4.6f*mel),std::exp(-6.f*mel),std::exp(-7.f*mel)});
            const auto seed=g.scalarOp(value("hair.attributeAtlas")>.5f?"blue":"green",input);
            color=mix(pigment,c(.48f),smooth(.98f-gray,1.02f-gray,seed));
            if(gray==0)color=pigment;
            if(gray==1)color=c(.48f);
            if(library && name=="Brows" && role=="brows" && value("brows.fibreDetail")>0) {
                // Some authored brows contain only alpha. Preserve those strands
                // even when the RGB channels are black, and thin sparse edges.
                const auto strength=c(value("brows.fibreDetail"));
                const auto ink=add(mul(alpha,c(.68f)),mul(smooth(0,.027f,seed),c(.32f)));
                const auto tone=add(c(.47f),mul(ink,c(.83f)));
                color=mul(color,mix(c(1),tone,strength));
                alpha=mix(alpha,mul(alpha,smooth(.12f,.91f,alpha)),strength);
                if(m.alpha==render::AlphaMode::Mask)m.alphaCutoff=.44f;
            }
            alpha=g.scalarOp("clamp",mul(alpha,c(look.get(role+".coverage"))));
            if(!bakeSize){m.shading=render::ShadingModel::Hair;m.humanProfile={.08f,.65f};}
        } else if(role=="hair") {
            rough=value("hair.roughness");
            // Prepared companion atlas stores linear root position and strand seed
            // in sRGB-encoded R/G, coverage in A. No arbitrary UV-root guess.
            m.baseColor={1,1,1,m.baseColor.w};
            // MetaHuman attribute atlas (R = A = coverage, G = card depth, B = strand seed): no root channel;
            // the depth darkens strands deep in the card (cheap self-shadowing / occlusion).
            const bool atlas=value("hair.attributeAtlas")>.5f;
            // Diffuse cards encode colour, not per-strand root offsets or random IDs.
            const float detail=atlas?0.f:value("hair.diffuseDetail");
            const auto root=atlas||detail>0?c(1):g.scalarOp("red",input);
            const auto seed=g.scalarOp(atlas?"blue":"green",input);
            const float mel=value("hair.melanin"),red=value("hair.redness");
            const auto pigment=g.color({std::exp(-4.6f*mel),std::exp(-6.f*mel)*(1-.55f*red),std::exp(-7.f*mel)*(1-.75f*red)});
            color=mul(pigment,rgb("hair.dyeR","hair.dyeG","hair.dyeB"));
            color=mul(color,add(c(1.f-value("hair.variation")*.5f),mul(seed,c(value("hair.variation")))));
            const float fraction=value("hair.gray");
            const auto gray=fraction<=0?c(0):fraction>=1?c(1):smooth(.98f-fraction,1.02f-fraction,seed);
            color=mix(color,c(value("hair.grayLightness")),gray);
            color=mul(color,sub(c(1),mul(sub(c(1),root),c(value("hair.rootDarkening")))));
            const auto tips=mul(smooth(value("hair.ombreStart"),value("hair.ombreStart")+value("hair.ombreSoftness"),root),c(value("hair.ombre")));
            color=mix(color,rgb("hair.tipR","hair.tipG","hair.tipB"),tips);
            if(detail>0) {
                // Preserve the painted variation on dark cards as well as light ones.
                const auto lum=g.binary("dot3",input,g.color({.2126f,.7152f,.0722f}));
                const auto shade=g.ternary("clampRange",add(c(.42f),mul(lum,c(5.f))),c(.42f),c(2.5f));
                color=mul(color,mix(c(1),shade,c(detail)));
            }
            const auto strands=g.binary("step",c(1.00001f-value("hair.highlights")),g.scalarOp("fract",mul(seed,c(7.13f))));
            color=mix(color,rgb("hair.tipR","hair.tipG","hair.tipB"),mul(strands,c(value("hair.highlightStrength"))));
            if(atlas)color=mul(color,add(c(1.f-value("hair.depthShade")),mul(g.scalarOp("green",input),c(value("hair.depthShade")))));
            // Ease only sparse edge texels. Keep dense coverage and the core threshold intact.
            alpha=mul(alpha,mix(c(.65f),c(1),smooth(0.f,value("hair.cutoff"),alpha)));
            alpha=g.scalarOp("clamp",mul(alpha,c(value("hair.coverage"))));
            if(m.alpha==render::AlphaMode::Mask)m.alphaCutoff=value("hair.cutoff");
            // Anisotropic strand highlights along the vertex tangent (cards: orientMetaHumanCardTangents).
            m.shading=render::ShadingModel::Hair;
            // +2 on the strength: the shader cuts procedural strands into cards whose texture has no coverage.
            m.humanProfile={value("hair.shine")+(value("hair.strandCoverage")>.5f?2.f:0.f),value("hair.shineWidth")};
        } else if(role=="lashes") {
            rough=value("lashes.roughness");
            alpha=g.scalarOp("clamp",mul(alpha,c(value("lashes.coverage"))));
            // Lashes are strands: hair lobes; an alpha-tested core (the package step masks lash cards) whose
            // soft edge is the fringe twin (HumanHairFringe.h). +4: procedural lashes for cards without coverage.
            if(!bakeSize) {
                m.shading=render::ShadingModel::Hair;
                m.humanProfile={.2f+(value("lashes.procedural")>.5f?4.f:0.f),.6f};
            }
            if(m.alpha==render::AlphaMode::Mask)m.alphaCutoff=value("lashes.cutoff");
        } else if(role=="eyes") {
            rough=value("eyes.roughness");
            m.shading=render::ShadingModel::Eye;
            m.humanProfile={value("eyes.corneaIor"),value("eyes.tearFilm")};
            const bool right=name.find("Right")!=std::string::npos || name.find("right")!=std::string::npos || name.find("EyeR_")!=std::string::npos;
            // irisUvScale: radius units per material-UV unit (exports whose iris texture is tiled by a
            // KHR_texture_transform measure the iris in source-mesh UV: scale = 1 / uvScale).
            const float uvScale=value("eyes.irisUvScale");
            m.eyeOptics={value(right?"eyes.rightU":"eyes.leftU"),value("eyes.centerV"),value("eyes.irisSize")/uvScale,value("eyes.depth")};
            const auto center=g.add("constant",{},vector4(m.eyeOptics.x,m.eyeOptics.y,0,1));
            const auto radius=mul(g.scalarOp("length3",sub(uv,center)),c(uvScale));
            const float ir=value("eyes.irisSize"),pr=value("eyes.pupilSize");
            const auto iris=smooth(ir-.006f,ir+.006f,radius);
            const auto pupil=smooth(pr-.004f,pr+.004f,radius);
            const auto detail=g.binary("dot3",input,g.color({.2126f,.7152f,.0722f}));
            // Iris fibres: the texture's luminance around its mid grey (x2), not saturated (x10 clipped
            // every exported iris map to one flat value).
            const auto texture=mix(c(1),g.ternary("clampRange",mul(detail,c(2)),c(.15f),c(2.2f)),c(value("eyes.irisTexture")));
            auto fibres=texture;
            const bool editableEye=library && name=="Eyes" && value("eyes.bakedIris")<.5f;
            std::string lidMargin;
            if(editableEye) {
                // Sample on the unit circle so striations follow the pupil at every radius.
                // Keep the painted pupil out of the procedural iris when constricting it.
                const auto delta=sub(uv,center);
                const auto direction=g.binary("divide",mul(delta,c(uvScale)),add(radius,c(.0001f)));
                // Coarse bundles remain visible on a 25–45 pixel iris. Break
                // them into finer rays towards the limbus without a UV seam.
                const auto radial=mul(delta,c(uvScale/ir));
                const auto bundles=g.scalarOp("gradientNoise",add(mul(direction,c(6)),mul(radial,c(1.7f))));
                const auto strands=g.scalarOp("gradientNoise",add(mul(direction,c(14)),mul(radial,c(3))));
                const auto crypts=g.scalarOp("gradientNoise",add(mul(direction,c(3)),mul(radial,c(6))));
                const auto relief=add(mul(sub(bundles,c(.5f)),c(1.45f)),
                                      mul(sub(strands,c(.5f)),add(c(.40f),mul(crypts,c(1.35f)))));
                const auto pigment=g.ternary("clampRange",add(c(1),relief),c(.28f),c(1.85f));
                // Place the irregular collarette between the edited pupil
                // and limbus, preserving the artist's chosen outer pigment.
                const auto edge=add(radius,mul(sub(crypts,c(.5f)),c(.43f*ir)));
                const float span=std::max(.001f,ir-pr);
                const auto band=mul(smooth(pr,pr+.009f,radius),
                                    sub(c(1),smooth(pr+.23f*span,pr+.47f*span,edge)));
                const auto warm=mix(c(1),g.color({1.34f,1.05f,.79f}),band);
                fibres=mix(c(1),mul(pigment,warm),c(value("eyes.irisTexture")));
                // Lower meniscus in the shared portrait UV layout. Only the wet band
                // narrows the reflection lobe. Leave the source alpha untouched.
                const auto x=g.scalarOp("red",delta),y=g.scalarOp("green",delta);
                const auto v=add(y,mul(mul(x,x),c(1.65f)));
                const auto rim=mul(smooth(.063f,.073f,v),sub(c(1),smooth(.073f,.082f,v)));
                // A broader transition surrounds the narrow wet highlight.
                // Fade it towards the pupil so the iris keeps its pigment.
                lidMargin=mul(smooth(.040f,.076f,v),smooth(ir*.91f,ir*1.15f,radius));
                const auto wet=mul(rim,c(value("eyes.tearFilm")));
                surfaceRoughness=mix(c(rough),c(.08f),wet);
            }
            color=mul(rgb("eyes.irisR","eyes.irisG","eyes.irisB"),fibres);
            color=mul(color,sub(c(1),mul(smooth(ir-value("eyes.limbusWidth"),ir,radius),c(value("eyes.limbus")))));
            const float light=value("eyes.scleraLightness"),red=value("eyes.redness");
            const auto white=g.color({light,light*(1-.3f*red),light*(1-.4f*red)});
            auto sclera=mix(white,mul(white,input),c(value("eyes.scleraDetail")));
            if(editableEye) {
                // Local conjunctival tint rather than a uniform cast. The
                // central exposed sclera stays brighter than the canthi.
                const auto ends=smooth(ir*1.19f,ir*2.05f,radius);
                // Narrow contour bands through a warped field suggest the
                // fine branching vessels near the corners. Fade towards the
                // iris and keep the same smooth transition in baked maps.
                const auto local=mul(sub(uv,center),c(uvScale));
                const auto field=g.scalarOp("gradientNoise",mul(local,c(16)));
                const auto fine=g.scalarOp("gradientNoise",mul(local,c(39)));
                const auto warp=add(field,mul(sub(fine,c(.5f)),c(.35f)));
                const auto vessel=mul(smooth(.42f,.49f,warp),sub(c(1),smooth(.49f,.56f,warp)));
                const auto tintDetail=add(mul(sub(field,c(.5f)),c(2.2f)),mul(vessel,c(1.85f)));
                const auto variation=mul(tintDetail,c(value("eyes.scleraDetail")));
                const auto contact=g.ternary("clampRange",add(mix(ends,c(1),lidMargin),
                    mul(variation,smooth(ir,ir*1.4f,radius))),c(0),c(1.24f));
                const auto tint=g.color({1.f+.36f*red,1.f-.77f*red,1.f-.63f*red});
                sclera=mix(sclera,mul(sclera,tint),contact);
            }
            color=mix(color,sclera,iris);
            color=mix(c(.003f),color,pupil);
            // Painted iris/sclera (baked MetaHuman eye maps): the texture itself, sampled through the
            // shader's corneal refraction offset, with a soft limbal ring.
            const auto painted=mul(input,sub(c(1),mul(mul(smooth(ir-value("eyes.limbusWidth")*2.f,ir,radius),
                                                          sub(c(1),smooth(ir,ir+value("eyes.limbusWidth")*2.f,radius))),c(value("eyes.limbus")*.6f))));
            color=mix(color,painted,c(value("eyes.bakedIris")));
            if(library && name=="Eyes" && value("eyes.lidShadow")>0) {
                // Soft ocular occlusion beneath the upper lid. Positive V points
                // down on both canonicalised islands. Leave corneal glints free.
                const auto delta=sub(uv,center);
                const auto x=g.scalarOp("red",delta),y=g.scalarOp("green",delta);
                const auto arch=sub(y,mul(mul(x,x),c(1.8f)));
                const auto shade=mix(c(.17f),c(1),smooth(-.076f,.037f,arch));
                // Fade the exposed sclera into the socket around both canthi.
                // The margin starts outside the iris and follows its edited size.
                // The renderer already applies ambient occlusion at the
                // corners. Keep the painted-eye response unchanged.
                const auto corners=mix(c(1),c(editableEye ? .79f : .47f),smooth(ir*1.06f,ir*1.95f,radius));
                auto occlusion=mul(shade,corners);
                if(editableEye) {
                    // Diffuse contact on the lower sclera. Reuse the meniscus
                    // curve so the wet reflection remains above the shadow.
                    occlusion=mul(occlusion,mix(c(1),c(.42f),lidMargin));
                }
                color=mul(color,mix(c(1),occlusion,c(value("eyes.lidShadow"))));
            }
        }
        m.roughness=rough;
        // SG_SURFACE assigns roughness after PBR sampling. Leave that output
        // unset for mapped skin so the native factor multiplies the atlas.
        const bool mapped=portrait && m.mrTex>=0;
        if(mapped && m.normalTex>=0)
            m.normalScale=std::min(2.f,m.normalScale*(.35f+value("skin.pores")));
        m.shaderGraph=g.finish(g.binary("setAlpha",g.scalarOp("clamp",color),alpha),mapped?std::string{}:surfaceRoughness.empty()?c(rough):surfaceRoughness);
        if(bakeSize)detail::bakeMaterial(model,m,g.graph,bakeSize);
    }
    model.materials=std::move(materials);
    model.markMaterialChanged();
}

void applyHumanAppearance(render::Model& model,const HumanAppearance& look) {appearanceImpl(model,look,0);}
void bakeHumanAppearance(render::Model& model,const HumanAppearance& look,int size) {
    if(size<16||size>4096)throw std::invalid_argument("Bake resolution must be 16..4096");
    appearanceImpl(model,look,size);
}

// GPU-TWIN: exempt — authoring conversion for three reference landmarks.
// SIMD: exempt — constant-size scalar authoring controls.
HumanBodyMeasurements measureHumanBody(const HumanAppearance& look,float sourceCm) {
    if(!std::isfinite(sourceCm)||sourceCm<=0||sourceCm>1000)
        throw std::invalid_argument("Invalid source height");
    const float h=sourceCm*look.get("body.height"), legs=look.get("body.legs");
    return {sourceCm,h*(1.f+(legs-1.f)*.52f+(look.get("body.torso")-1.f)*.34f),
            h*legs*.28f*look.get("body.kneeLine"),h*legs*.52f*look.get("body.hipLine")};
}

void fitHumanBody(HumanAppearance& look,HumanBodyMeasurements m) {
    if(!std::isfinite(m.heightCm)||!std::isfinite(m.kneeCm)||!std::isfinite(m.hipCm)||
       !(m.heightCm>m.hipCm&&m.hipCm>m.kneeCm&&m.kneeCm>0))
        throw std::invalid_argument("Expected knee < hip < stature above the floor");
    auto next=look;
    next.values["body.height"]=next.values["body.hipLine"]=next.values["body.kneeLine"]=1;
    const auto base=measureHumanBody(next,m.sourceCm);
    const float scale=m.heightCm/base.heightCm;
    auto set=[&](const char* key,float value) {
        for(const auto& f:appearanceFields)if(std::string_view(key)==f.key&&value>=f.min-1e-6f&&value<=f.max+1e-6f) {
            next.values[key]=std::clamp(value,f.min,f.max);
            return;
        }
        throw std::invalid_argument(std::string("Measurements exceed ")+key+" range");
    };
    set("body.height",scale);
    set("body.kneeLine",m.kneeCm/(scale*base.kneeCm));
    set("body.hipLine",m.hipCm/(scale*base.hipCm));
    look=std::move(next);
}

void applyHumanBody(const render::Model& model,const HumanAppearance& look,
                    std::span<render::mat4> world) {
    if(world.size()!=model.nodes.size())throw std::invalid_argument("Body pose size mismatch");
    bool changed=false;
    for(const auto& f:appearanceFields)if(std::string_view(f.key).starts_with("body.")&&look.get(f.key)!=1.f)changed=true;
    if(!changed)return;
    const auto a=model.boundsMin,b=model.boundsMax;
    const float h=b.y-a.y;if(!(h>1e-5f))throw std::invalid_argument("Body bounds have no height");
    const float cx=(a.x+b.x)*.5f,cz=(a.z+b.z)*.5f;
    // Piecewise linear offsets keep feet, upper chest and crown anchored.
    const float legs=look.get("body.legs");
    const float knee=(look.get("body.kneeLine")-1)*.28f*legs;
    const float hip=(look.get("body.hipLine")-1)*.52f*legs;
    const float neck=look.get("body.neck")-1, neckZ=look.get("body.neckDepth")-1;
    const float thighs=look.get("body.thighs")-1, thighsZ=look.get("body.thighDepth")-1;
    const float calves=look.get("body.calves")-1, calvesZ=look.get("body.calfDepth")-1;
    const bool local=neck||neckZ||thighs||thighsZ||calves||calvesZ;
    auto field=[&](render::float3 p) {
        const float y=std::clamp((p.y-a.y)/h,0.f,1.f);
        auto bell=[&](float center,float width){const float d=(y-center)/width;return std::exp(-d*d);};
        const float n=local?bell(.865f,.028f):0.f;
        const float t=local?bell(.39f,.075f):0.f;
        const float c=local?bell(.17f,.065f):0.f;
        const float width=look.get("body.width")*(1+(look.get("body.hips")-1)*bell(.49f,.10f)
          +(look.get("body.waist")-1)*bell(.61f,.07f)+(look.get("body.chest")-1)*bell(.73f,.08f)
          +(look.get("body.shoulders")-1)*bell(.82f,.06f)+(look.get("body.head")-1)*bell(.94f,.06f)+neck*n+thighs*t+calves*c);
        const float yp=(p.y-a.y)/h;
        const float shift=y<.28f?knee*y/.28f:y<.52f?std::lerp(knee,hip,(y-.28f)/.24f)
                          :hip*std::clamp((.86f-y)/.34f,0.f,1.f);
        const float shapedY=yp+shift+(legs-1)*std::min(yp,.52f)
          +(look.get("body.torso")-1)*std::clamp(yp-.52f,0.f,.34f);
        return render::float3{cx+(p.x-cx)*width,a.y+h*shapedY*look.get("body.height"),
          cz+(p.z-cz)*look.get("body.depth")*(1+(look.get("body.head")-1)*bell(.94f,.06f)
            +(look.get("body.chestDepth")-1)*bell(.73f,.08f)
            +(look.get("body.waistDepth")-1)*bell(.61f,.07f)
            +(look.get("body.hipDepth")-1)*bell(.49f,.10f)+neckZ*n+thighsZ*t+calvesZ*c)};
    };
    // Warp only actual skin joints (not mesh owner nodes as well: that would
    // apply deformation twice). All duplicate clothing skeletons are included.
    std::vector<bool> joint(world.size(),false);
    for(const auto& skin:model.skins)for(int j:skin.joints)if(j>=0&&size_t(j)<joint.size())joint[size_t(j)]=true;
    const float eps=h*.0001f;
    for(size_t i=0;i<world.size();++i) {
        const auto& node=model.nodes[i];
        const bool rigid=node.mesh>=0 && node.skin<0 && size_t(node.mesh)<model.meshes.size();
        if(!joint[i]&&!rigid)continue;
        render::float3 local{};
        if(rigid) {
            const auto& mesh=model.meshes[size_t(node.mesh)];
            local={(mesh.boundsMin.x+mesh.boundsMax.x)*.5f,(mesh.boundsMin.y+mesh.boundsMax.y)*.5f,(mesh.boundsMin.z+mesh.boundsMax.z)*.5f};
        }
        auto& m=world[i];
        const render::float3 p{m.m[12]+m.m[0]*local.x+m.m[4]*local.y+m.m[8]*local.z,
            m.m[13]+m.m[1]*local.x+m.m[5]*local.y+m.m[9]*local.z,
            m.m[14]+m.m[2]*local.x+m.m[6]*local.y+m.m[10]*local.z};
        const auto q=field(p);
        for(int axis=0;axis<3;++axis) {
            const render::float3 d{m.m[axis*4],m.m[axis*4+1],m.m[axis*4+2]};
            const auto r=field({p.x+d.x*eps,p.y+d.y*eps,p.z+d.z*eps});
            m.m[axis*4]=(r.x-q.x)/eps;m.m[axis*4+1]=(r.y-q.y)/eps;m.m[axis*4+2]=(r.z-q.z)/eps;
        }
        m.m[12]=q.x-m.m[0]*local.x-m.m[4]*local.y-m.m[8]*local.z;
        m.m[13]=q.y-m.m[1]*local.x-m.m[5]*local.y-m.m[9]*local.z;
        m.m[14]=q.z-m.m[2]*local.x-m.m[6]*local.y-m.m[10]*local.z;
    }
}
} // namespace aiverse::vivid
