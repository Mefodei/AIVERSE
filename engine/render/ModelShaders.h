// Model shaders (GLSL ES 3.00 + MSL), compiled as permutations: the renderer prepends
//   #define AIVERSE_INST n    instances per draw (1, or the backend batch limit)
//   #define SKINNED      GPU skinning from a joint palette in U3 (80 joints, 4 influences)
//   #define BAKED        GPU skinning from baked clips: joint matrices in tex7, rows per instance
//   #define MORPH        morph targets: deltas in tex8, weights in U4
//   #define NORMALMAP    tangent-space normal map (tex3) with vertex tangents
//   #define ALPHAMASK    alpha test against the material cutoff
//   #define OUTLINE      selection outline: hull extruded along normals, flat colour
//   #define LIGHTMAP     baked lightmap (BakedShaders.h): uv2 from the joints attribute (unorm16 pair), page in tex7,
//                        shadow mask in tex8, GI block in U4, Inst.anim = uv2 scale / offset (never with SKINNED/BAKED/MORPH)
//   #define PROBES       light probes for dynamic objects: probe texture tex8 read per vertex, GI block in U4 (never with MORPH)
//   #define AIVERSE_GIQ 1|2  baked lighting tier (1 nearest probe, 2 trilinear)
//   #define AIVERSE_Q 0|1|2  material quality: 0 Blinn-Phong, factors only (weak GPUs)
//                        1 GGX + metallic-roughness / emissive textures + normal maps
//                        2 + occlusion texture
// Uniforms (std140 / MSL layouts match):
//   U0 per draw:  Inst inst[AIVERSE_INST]: mat4 model; vec4 tint (rgb multiply, a opacity);
//                 vec4 team (rgb team colour / outline colour, a hit flash);
//                 vec4 draw (x receive shadow, y dissolve 0..1, z outline width, w team glow: emission = team * w
//                 on team-coloured surfaces);
//                 vec4 anim (x baked row A, y baked row B, z A->B mix)
//                 vec4 lod (x incoming coverage, y outgoing flag); 144 bytes per instance
//   U1 per frame: as the lit shader (Shaders.h)
//   U2 material:  vec4 base; vec4 emissive (rgb, linear, premultiplied by strength);
//                 emissive.w: received sun-shadow diffusion radius in world units (0 = legacy).
//                 vec4 pbr (metallic, roughness, normalScale, occlusionStrength);
//                 vec4 misc (alphaCutoff, teamMode, teamStrength, flags: bit0 vertex RGB/alpha, bit1 alpha is local AO);
//                 vec4 uv0 (offset.xy, scale.xy); vec4 uv1 (rotation, unlit, SSS strength/scale for PBR or fixed shade ambient/diffuse for unlit);
//                 vec4 light (PBR: SSS color.rgb, w = floor: thin transmission*255, fract: SSS max transmitted world depth; unlit: fixed light direction.xyz and enabled.w);
//   U3 skin:      SKINNED vec4 joints[240] (3 rows of a 3x4 matrix per joint);
//                 BAKED   vec4 palette[20] (palette slot -> skin joint, 4 per vec4)
//   U4 morph:     vec4 w[16] (up to 64 active weights), vec4 channel[16] (source IDs);
//                 vec4 info (first texel, first vertex, vertex count, original targets);
//                 vec4 info2 (texture width, active channels, unused, unused)
// Textures: tex0 shadow map, tex1 base colour (sRGB), tex2 metallic-roughness (G rough, B metal),
//           tex3 normal, tex4 occlusion (R), tex5 emissive (sRGB), tex6 team mask (R),
//           tex7 baked joints (RGBA32F), tex8 morph deltas (RGBA32F)
// Dynamic lights (LightShaders.h): U5 light block, tex9 light map. Traced terrain shadows: tex10 height field.
#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "Shaders.h"
#include "BakedShaders.h"
#include "GiDynamicShaders.h"
#include "ReflectionProbeShaders.h"
#include "ModelEnvironmentShaders.h"
#include "WebShaderSource.h"

#include <string>

namespace aiverse::render::shaders {

#define AIVERSE_GLSL_MODEL_BLOCKS \
    "#if !defined(AIVERSE_INST)\n#define AIVERSE_INST 1\n#endif\n" \
    "struct Inst { mat4 model; vec4 tint; vec4 team; vec4 draw; vec4 anim; vec4 lod; };\n" \
    "layout(std140) uniform U0 { Inst u_inst[AIVERSE_INST]; };\n" \
    "#if defined(GL_ES) && defined(AIVERSE_OPAQUE_UNLIT) && AIVERSE_INST == 1\n#define AIVERSE_DRAW_UNIFORMS 1\n#endif\n" \
    AIVERSE_GLSL_MODEL_FRAME \
    "layout(std140) uniform U2 { vec4 m_base; vec4 m_emissive; vec4 m_pbr; vec4 m_misc; vec4 m_uv0; vec4 m_uv1; vec4 m_light; vec4 m_reveal; vec4 m_revealAxis; vec4 m_eyeOptics; };\n" \
    "#if defined(SKINNED)\n" \
    "layout(std140) uniform U3 { vec4 u_joints[240]; };\n" \
    "#elif defined(BAKED)\n" \
    "layout(std140) uniform U3 { vec4 u_palette[20]; };\n" \
    "#elif defined(MATERIAL_PALETTE)\n" \
    "layout(std140) uniform U3 { vec4 u_materials[128]; };\n" \
    "#endif\n" \
    "#if defined(MORPH)\n" \
    "layout(std140) uniform U4 { vec4 u_morphW[16]; vec4 u_morphChannel[16]; vec4 u_morphInfo; vec4 u_morphInfo2; };\n" \
    "#elif defined(LIGHTMAP) || defined(PROBES)\n" \
    AIVERSE_GLSL_GI_BLOCK \
    "#endif\n"

// Vertex deformation shared by the colour and shadow vertex shaders: morph, then skin.
#define AIVERSE_GLSL_MODEL_DEFORM \
    "// D3D11 (ANGLE/fxc) crashes the GPU process on v[i/4][i%4] with a dynamic i:\n" \
    "// select the component explicitly instead.\n" \
    "float aivVecPick(vec4 v, int i) { return i == 0 ? v.x : i == 1 ? v.y : i == 2 ? v.z : v.w; }\n" \
    "#if defined(BAKED)\n" \
    "uniform highp sampler2D tex7;\n" \
    "vec4 boneRow(int row, int joint, int r) { return texelFetch(tex7, ivec2(joint * 3 + r, row), 0); }\n" \
    "#endif\n" \
    "#if defined(MORPH)\n" \
    "uniform highp sampler2D tex8;\n" \
    "vec4 morphTexel(int i) { int w = int(u_morphInfo2.x); return texelFetch(tex8, ivec2(i % w, i / w), 0); }\n" \
    "#endif\n" \
    "void deform(Inst I, inout vec4 p, inout vec3 n, inout vec3 t) {\n" \
    "#if defined(MORPH)\n" \
    "    int vid = gl_VertexID - int(u_morphInfo.y), cnt = int(u_morphInfo.z), nt = int(u_morphInfo.w), base = int(u_morphInfo.x);\n" \
    "    for (int k = 0; k < 64; ++k) {\n" \
    "        if (k >= int(u_morphInfo2.y)) break;\n" \
    "        float wt = aivVecPick(u_morphW[k / 4], k % 4);\n" \
    "        int channel = int(aivVecPick(u_morphChannel[k / 4], k % 4) + 0.5);\n" \
    "        if (channel < 0 || channel >= nt) continue;\n" \
    "        if (wt == 0.0) continue;\n" \
    "        int i = base + (channel * cnt + vid) * 2;\n" \
    "        p.xyz += wt * morphTexel(i).xyz;\n" \
    "        n += wt * morphTexel(i + 1).xyz;\n" \
    "    }\n" \
    "#endif\n" \
    "#if defined(SKINNED) || defined(BAKED)\n" \
    "    vec4 w = a_weights / max(dot(a_weights, vec4(1.0)), 1e-5);\n" \
    "    vec4 r0 = vec4(0.0), r1 = vec4(0.0), r2 = vec4(0.0);\n" \
    "    for (int k = 0; k < 4; ++k) {\n" \
    "        if (w[k] <= 0.0) continue;\n" \
    "        int slot = int(a_joints[k] + 0.5);\n" \
    "#if defined(SKINNED)\n" \
    "        r0 += u_joints[slot * 3] * w[k]; r1 += u_joints[slot * 3 + 1] * w[k]; r2 += u_joints[slot * 3 + 2] * w[k];\n" \
    "#else\n" \
    "        int joint = int(aivVecPick(u_palette[slot / 4], slot % 4) + 0.5);\n" \
    "        int ra = int(I.anim.x + 0.5), rb = int(I.anim.y + 0.5);\n" \
    "        r0 += mix(boneRow(ra, joint, 0), boneRow(rb, joint, 0), I.anim.z) * w[k];\n" \
    "        r1 += mix(boneRow(ra, joint, 1), boneRow(rb, joint, 1), I.anim.z) * w[k];\n" \
    "        r2 += mix(boneRow(ra, joint, 2), boneRow(rb, joint, 2), I.anim.z) * w[k];\n" \
    "#endif\n" \
    "    }\n" \
    "    p = vec4(dot(r0, p), dot(r1, p), dot(r2, p), 1.0);\n" \
    "    n = vec3(dot(r0.xyz, n), dot(r1.xyz, n), dot(r2.xyz, n));\n" \
    "    t = vec3(dot(r0.xyz, t), dot(r1.xyz, t), dot(r2.xyz, t));\n" \
    "#endif\n" \
    "}\n" \
    "vec2 uvTransform(vec2 uv0) {\n" \
    "    float c = cos(m_uv1.x), s = sin(m_uv1.x);\n" \
    "    vec2 uv = uv0 * m_uv0.zw;\n" \
    "    return vec2(c * uv.x + s * uv.y, -s * uv.x + c * uv.y) + m_uv0.xy;\n" \
    "}\n"

#define AIVERSE_GLSL_MODEL_ATTRIBS \
    "layout(location = 0) in vec3 a_pos;\n" \
    "layout(location = 1) in vec3 a_nrm;\n" \
    "layout(location = 2) in vec2 a_uv;\n" \
    "layout(location = 3) in vec4 a_tan;\n" \
    "layout(location = 4) in vec4 a_col;\n" \
    "#if defined(SKINNED) || defined(BAKED)\n" \
    "layout(location = 5) in vec4 a_joints;\n" \
    "#endif\n" \
    "#if defined(SKINNED) || defined(BAKED) || defined(MATERIAL_PALETTE)\n" \
    "layout(location = 6) in vec4 a_weights;\n" \
    "#endif\n" \
    "#if defined(LIGHTMAP) && !defined(SKINNED) && !defined(BAKED)\n" \
    "layout(location = 5) in vec4 a_lmuv;\n" \
    "#endif\n" \
    "#if AIVERSE_INST > 1\n#if defined(LODFADE) && defined(AIVERSE_VULKAN)\n#define INSTANCE u_inst[gl_InstanceID>=256 ? ((gl_InstanceID-256)>>6) : gl_InstanceID]\n#else\n#define INSTANCE u_inst[gl_InstanceID]\n#endif\n#else\n#define INSTANCE u_inst[0]\n#endif\n"

// ---------------------------------------------------------------- GLSL

AIVERSE_WEB_ANCHORED_SHADER_SOURCE(kModelVS, "// SG_VERTEX",
    AIVERSE_GLSL_MODEL_BLOCKS AIVERSE_GLSL_MODEL_ATTRIBS AIVERSE_GLSL_MODEL_DEFORM
    "#if defined(PROBES)\n" AIVERSE_GLSL_PROBES "#endif\n"
    R"(
#if defined(LIGHTMAP)
out vec2 v_uv2;
#endif
#if defined(PROBES)
out vec3 v_gia; out vec3 v_gibx; out vec3 v_giby; out vec3 v_gibz;
#endif
out vec3 v_wpos;
out vec3 v_opos;
out vec3 v_nrm;
out vec2 v_uv;
out vec4 v_col;
out vec4 v_tan;
#ifndef AIVERSE_DRAW_UNIFORMS
flat out vec4 v_tint;
flat out vec4 v_team;
flat out vec4 v_draw;
flat out vec4 v_lod;
#endif
#if defined(MATERIAL_PALETTE)
flat out int v_material;
#endif
void main() {
    Inst I = INSTANCE;
    vec4 p = vec4(a_pos, 1.0);
    vec3 n = a_nrm, t = a_tan.xyz;
    deform(I, p, n, t);
    // SG_VERTEX
    v_opos = p.xyz;
    // normal matrix = cofactor of the upper 3x3 (inverse transpose up to scale)
    vec3 c0 = I.model[0].xyz, c1 = I.model[1].xyz, c2 = I.model[2].xyz;
    mat3 cof = mat3(cross(c1, c2), cross(c2, c0), cross(c0, c1));
    float sgn = dot(c0, cross(c1, c2)) < 0.0 ? -1.0 : 1.0;
    vec4 wp = I.model * p;
    v_nrm = cof * n * sgn;
#if defined(OUTLINE) && !defined(SELECTION_MASK)
    wp.xyz += normalize(v_nrm) * I.draw.z;
#endif
    v_wpos = wp.xyz;
    v_tan = vec4(mat3(I.model) * t, a_tan.w);
    v_uv = uvTransform(a_uv);
    v_col = a_col;
#if defined(MATERIAL_PALETTE)
#if defined(MATERIAL_INSTANCE_PALETTE)
    // Each indirect command selects its own full-float PBR palette slot;
    // node transforms and primitive geometry remain separate (no mesh merge).
    v_material = int(I.lod.z + 0.5);
#else
    v_material = int(a_weights.x * 255.0 + 0.5);
#endif
#endif
#ifndef AIVERSE_DRAW_UNIFORMS
    v_tint = I.tint; v_team = I.team; v_draw = I.draw; v_lod = I.lod;
#if defined(AIVERSE_VULKAN) && defined(LODFADE)
    // The Vulkan GLSL translator maps gl_InstanceID to gl_InstanceIndex.
    // Only indirect pairs supply a nonzero tag. Direct fallback keeps U0.
    int coverageId=gl_InstanceID>=256 ? (gl_InstanceID & 63) : (AIVERSE_INST==1 ? gl_InstanceID : 0);
    if (coverageId>=1 && coverageId<=34) {
        bool nearPart=coverageId<18;
        v_lod.xy=vec2(float(coverageId-(nearPart?1:18))/16.0,nearPart?1.0:0.0);
    }
#endif
#endif
#if defined(LIGHTMAP)
    v_uv2 = vec2(a_lmuv.x + a_lmuv.y * 256.0, a_lmuv.z + a_lmuv.w * 256.0) * (1.0 / 65535.0) * I.anim.xy + I.anim.zw;
#endif
#if defined(PROBES)
    probeAt(wp.xyz, v_gia, v_gibx, v_giby, v_gibz);
#endif
    gl_Position = u_viewProj * wp;
}
)");

// These are source ABI, not removable documentation. Shader Graph and
// Subsurface use SG_*, MACRO particle mix uses Actor aperture, and MACRO
// slab transmission / GBuffer indirect diffuse use the inline lit marker.
inline constexpr std::array<std::string_view,4> kModelFragmentCommentAnchors{
    "// SG_COLOR",
    "// SG_SURFACE",
    "// Actor aperture: dissolve only fragments strictly closer than the actor.",
    "// lit material"
};

AIVERSE_WEB_ANCHORED_SHADER_SOURCE(kModelFS, kModelFragmentCommentAnchors,
    "#define AIVERSE_MODEL_SSR 1\n" AIVERSE_GLSL_MODEL_BLOCKS AIVERSE_GLSL_SHADOW AIVERSE_GLSL_LIGHTS_AT("U5", "tex9") AIVERSE_GLSL_TRACE_AT("tex10") AIVERSE_GLSL_SSR_AT("tex11", "tex12") AIVERSE_GLSL_DYNAMIC_GI
    R"(
uniform mediump sampler2D tex1;
#if defined(VIRTUAL_ALPHA_MASK)
uniform mediump sampler2D tex15;
#endif
uniform mediump sampler2D tex2;
uniform mediump sampler2D tex3;
uniform mediump sampler2D tex4;
uniform mediump sampler2D tex5;
uniform mediump sampler2D tex6;
#if defined(AIVERSE_MODEL_ENVIRONMENT)
uniform highp sampler2D tex13;
layout(std140) uniform U6 { vec4 u_environment; };
)" AIVERSE_GLSL_ENVIRONMENT_BAND R"(#endif
)" AIVERSE_GLSL_REFLECTION_PROBES R"(
#if defined(LIGHTMAP)
uniform mediump sampler2D tex7;
uniform mediump sampler2D tex8;
in vec2 v_uv2;
#endif
#if defined(PROBES)
in vec3 v_gia; in vec3 v_gibx; in vec3 v_giby; in vec3 v_gibz;
#endif
in vec3 v_wpos;
in vec3 v_opos;
in vec3 v_nrm;
in vec2 v_uv;
in vec4 v_col;
in vec4 v_tan;
// A single opaque Unlit draw already has these four constants in U0.
// Batches must carry the selected instance through the vertex stage.
#ifdef AIVERSE_DRAW_UNIFORMS
#define v_tint u_inst[0].tint
#define v_team u_inst[0].team
#define v_draw u_inst[0].draw
#define v_lod u_inst[0].lod
#else
flat in vec4 v_tint;
flat in vec4 v_team;
flat in vec4 v_draw;
flat in vec4 v_lod;
#endif
#if defined(MATERIAL_PALETTE)
flat in int v_material;
#define PALETTE_BASE u_materials[v_material * 2]
#define PALETTE_PBR u_materials[v_material * 2 + 1].xy
#else
#define PALETTE_BASE m_base
#define PALETTE_PBR m_pbr.xy
#endif
out vec4 o_color;

vec3 toLinear(vec3 c) { return AIVERSE_HDR != 0 ? rtsSrgbDecode(c) : c * (c * (c * 0.305306011 + 0.682171111) + 0.012522878); }
vec3 toSrgb(vec3 c) { return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c)); }
float luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
float hash3(vec3 p) { p = fract(p * 0.3183099 + 0.1); p *= 17.0; return fract(p.x * p.y * p.z * (p.x + p.y + p.z)); }
float modelNoise3(vec3 x) {
    vec3 i = floor(x), f = fract(x);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(hash3(i), hash3(i + vec3(1, 0, 0)), f.x), mix(hash3(i + vec3(0, 1, 0)), hash3(i + vec3(1, 1, 0)), f.x), f.y),
               mix(mix(hash3(i + vec3(0, 0, 1)), hash3(i + vec3(1, 0, 1)), f.x), mix(hash3(i + vec3(0, 1, 1)), hash3(i + vec3(1, 1, 1)), f.x), f.y), f.z);
}
// VIVID hair: Marschner's three lobes in Kajiya-Kay form along the strand tangent T. R (white, shifted
// toward the root), TRT (pigment-coloured, shifted toward the tip, broader), TT (forward scattering through
// the strand when the light is behind the hair). `facing` fades R/TRT on the far side of the groom.
vec3 vividHair(vec3 T, vec3 n, vec3 L, vec3 V, vec3 base, float width) {
    vec3 H = normalize(L + V);
    vec3 t1 = normalize(T + n * 0.10), t2 = normalize(T - n * 0.14);
    float c1 = dot(t1, H), c2 = dot(t2, H);
    float s1 = sqrt(max(1.0 - c1 * c1, 0.0)), s2 = sqrt(max(1.0 - c2 * c2, 0.0));
    float e1 = mix(60.0, 280.0, 1.0 - width), e2 = mix(14.0, 64.0, 1.0 - width);
    vec3 hue = base / max(max(base.r, base.g), max(base.b, 1e-4));
    float facing = smoothstep(-0.2, 0.4, dot(n, L));
    float tl = dot(T, L);
    vec3 r = vec3(pow(s1, e1) * 0.16) + mix(vec3(1.0), hue, 0.6) * pow(s2, e2) * 0.07;
    vec3 tt = mix(base, hue, 0.5) * pow(max(dot(-L, V), 0.0), 6.0) * sqrt(max(1.0 - tl * tl, 0.0)) * 0.45;
    return r * facing + tt;
}
// Kajiya-Kay diffuse of a strand (lit wherever the light crosses it), blended with a half-wrapped card
// normal so a card does not go dark edge-on: the groom reads as a volume, not as sheets.
float vividHairDiffuse(vec3 T, vec3 n, vec3 L) {
    float tl = dot(T, L);
    return mix(max((dot(n, L) + 0.5) / 1.5, 0.0), sqrt(max(1.0 - tl * tl, 0.0)) * 0.8, 0.45);
}

void main() {
#if defined(STUDIO_DEBUG_VIEW)
#if STUDIO_DEBUG_VIEW == 2
    o_color = vec4(normalize(v_nrm) * .5 + .5, 1.0); return;
#elif STUDIO_DEBUG_VIEW == 3
    o_color = vec4(fract(v_uv), 0.0, 1.0); return;
#elif STUDIO_DEBUG_VIEW == 4
    float depthView = clamp(length(u_camPos.xyz - v_wpos) / 100.0, 0.0, 1.0);
    o_color = vec4(vec3(depthView), 1.0); return;
#elif STUDIO_DEBUG_VIEW == 5
    o_color = vec4(PALETTE_BASE.rgb * texture(tex1, v_uv).rgb, 1.0); return;
#elif STUDIO_DEBUG_VIEW == 6
    o_color = vec4(vec3(PALETTE_PBR.y), 1.0); return;
#elif STUDIO_DEBUG_VIEW == 7
    o_color = vec4(vec3(PALETTE_PBR.x), 1.0); return;
#elif STUDIO_DEBUG_VIEW == 8
    o_color = vec4(m_emissive.rgb, 1.0); return;
#elif STUDIO_DEBUG_VIEW == 9
    o_color = vec4(fract(abs(v_wpos) * .05), 1.0); return;
#endif
#endif
#if defined(DRAW_CALL_VIEW)
    o_color = vec4(rtsEncodeScene(v_tint.rgb), 1.0);
    return;
#endif
#if defined(LODFADE)
    ivec2 lp=ivec2(floor(gl_FragCoord.xy)) & ivec2(3);
    int rank=((lp.x & 1) ^ (lp.y & 1))*8+(lp.y & 1)*4+((lp.x>>1) ^ (lp.y>>1))*2+(lp.y>>1);
    float noise=(float(rank)+0.5)/16.0;
    if(v_lod.y>0.5 ? noise<v_lod.x : noise>=v_lod.x)discard;
#endif
#if defined(STUDIO_DEBUG_VIEW)
#if STUDIO_DEBUG_VIEW == 10
    // LOD levels: instance tint = selected LOD colour, lit from the camera; after the
    // LOD dither so a transition shows both levels' colours.
    float lodLight = 0.3 + 0.7 * abs(dot(normalize(v_nrm), normalize(u_camPos.xyz - v_wpos)));
    o_color = vec4(rtsEncodeScene(v_tint.rgb * lodLight), 1.0); return;
#endif
#endif
#if defined(OUTLINE)
#if defined(ALPHAMASK)
    // Mask pass uses original geometry and must exclude discarded foliage,
    // grills and other cutout surfaces from the selection silhouette.
#if defined(VIRTUAL_ALPHA_MASK)
    if (texture(tex15, v_uv).r * PALETTE_BASE.a < m_misc.x) discard;
#else
    if (texture(tex1, v_uv).a * PALETTE_BASE.a < m_misc.x) discard;
#endif
#endif
    o_color = vec4(rtsEncodeScene(v_team.rgb), v_tint.a);
#else
    float edge = 0.0;
#if !defined(AIVERSE_OPAQUE_UNLIT)
    // Actor aperture: dissolve only fragments strictly closer than the actor.
    if (m_reveal.w > 0.0) {
        vec3 delta = v_wpos - m_reveal.xyz;
        float depth = dot(delta, m_revealAxis.xyz);
        float radius = m_reveal.w * max(0.01, 1.0-depth*m_revealAxis.w);
        float radial = length(delta - m_revealAxis.xyz * depth);
        float coverage = (1.0-smoothstep(radius*0.48, radius, radial))*smoothstep(0.04,0.24,depth);
        ivec2 ap = ivec2(gl_FragCoord.xy) & ivec2(3);
        int rank = ((ap.x & 1) ^ (ap.y & 1))*8+(ap.y & 1)*4+((ap.x>>1) ^ (ap.y>>1))*2+(ap.y>>1);
        if (coverage > (float(rank)+0.5)/16.0) discard;
    }
    if (v_draw.y > 0.0) { // dissolve (spawn / death / construction), noise fixed to the object
        float nz = modelNoise3(v_opos * 7.0) * 0.7 + modelNoise3(v_opos * 19.0) * 0.3;
        if (nz < v_draw.y) discard;
        edge = 1.0 - smoothstep(0.0, 0.06, nz - v_draw.y);
    }
#endif
    vec2 opticalUv = v_uv;
#if AIVERSE_Q >= 1 && !defined(AIVERSE_OPAQUE_UNLIT)
    if (m_uv1.y > 2.5 && m_uv1.y < 3.5 && m_eyeOptics.z > 0.0) {
        vec3 on = normalize(v_nrm);
        vec3 ot = normalize(v_tan.xyz - on * dot(on, v_tan.xyz));
        vec3 ob = cross(on, ot) * v_tan.w;
        vec3 ov = normalize(u_camPos.xyz - v_wpos);
        vec3 ray = refract(-ov, on, 1.0 / clamp(m_uv1.z, 1.0, 2.0));
        float er = length(v_uv - m_eyeOptics.xy) / m_eyeOptics.z;
        float mask = 1.0 - smoothstep(0.8, 1.0, er);
        // The anterior chamber is deepest at the pupil (corneal dome over a flat iris).
        opticalUv += vec2(dot(ray,ot),dot(ray,ob)) *
                     (mask * m_eyeOptics.w * (1.25 - 0.5 * min(er * er, 1.0)) / max(0.35, -dot(ray,on)));
    }
#endif
    vec4 tb = texture(tex1, opticalUv);
#if defined(VIRTUAL_ALPHA_MASK)
    tb.a = texture(tex15, v_uv).r;
#endif
    vec4 base = PALETTE_BASE * vec4(mod(m_misc.w,32.0)>=16.0?clamp(tb.rgb,vec3(0.0),vec3(1.0)):toLinear(tb.rgb), tb.a);
    if (mod(m_misc.w,2.0) > 0.5) base *= vec4(v_col.rgb, mod(m_misc.w,8.0) > 1.5 ? 1.0 : v_col.a);
    int teamMode = int(m_misc.y + 0.5);
    float teamW = 0.0;   // how much of the team colour this point shows (team glow)
    if (teamMode == 1) {
        base.rgb = mix(base.rgb, base.rgb * v_team.rgb, m_misc.z);
        teamW = m_misc.z;
    } else if (teamMode > 1) {
        float m = 0.0, k = 1.0;
        if (teamMode == 2) { m = texture(tex6, v_uv).r; k = min(0.5 + luma(base.rgb) * 1.5, 1.0); }
        else if (teamMode == 3) { m = 1.0 - tb.a; base.a = PALETTE_BASE.a; }
        else { m = 1.0 - v_col.a; base.a = PALETTE_BASE.a * tb.a; k = min(0.5 + luma(base.rgb) * 1.5, 1.0); } // vertex RGB shades the team colour (voxel remap ramps)
        teamW = clamp(m * m_misc.z, 0.0, 1.0);
        base.rgb = mix(base.rgb, v_team.rgb * k, teamW);
    }
    // SG_COLOR
    base.rgb *= v_tint.rgb;
#if !defined(AIVERSE_OPAQUE_UNLIT)
    float eyeR = -1.0;   // VIVID eye: distance from the iris centre in iris radii
#if AIVERSE_Q >= 1
    if (m_uv1.y > 2.5 && m_uv1.y < 3.5 && m_eyeOptics.z > 0.0) {
        // Sclera: faint vessels (iso-lines of a noise in polar coordinates, denser toward the corners) and
        // a warm subsurface tint; band-limited by the pixel footprint so they never sparkle.
        vec2 ed = (v_uv - m_eyeOptics.xy) / m_eyeOptics.z;
        eyeR = length(ed);
        float sclera = smoothstep(1.1, 1.5, eyeR);
        float ang = atan(ed.y, ed.x);
        float vn = modelNoise3(vec3(cos(ang) * 4.0, sin(ang) * 4.0, eyeR * 2.2)) * 0.65 + modelNoise3(vec3(cos(ang) * 11.0, sin(ang) * 11.0, eyeR * 5.0)) * 0.35;
        float fw = fwidth(vn);
        float vein = (1.0 - smoothstep(0.0, 0.018 + fw, abs(vn - 0.5))) * 0.018 / (0.018 + fw);
        float veinMask = sclera * smoothstep(1.3, 2.2, eyeR) * clamp(m_uv1.w, 0.3, 1.0);
        base.rgb = mix(base.rgb, base.rgb * vec3(0.86, 0.42, 0.38), vein * veinMask * 0.6);
        base.rgb *= mix(vec3(1.0), vec3(1.0, 0.95, 0.92), sclera);
    }
#endif
    // VIVID hair cards: 2 = procedural strands across the card (object space, perpendicular to the strand
    // tangent: cards exported without a coverage map), 4 = procedural lashes in the lash atlas layout (UV
    // bands, strands along v). Smooth coverage, band-limited by the pixel footprint, so the alpha-tested
    // draw and its blended fringe (MU2 misc.x < 0) agree and distant strands fade instead of flickering.
    if (m_uv1.y > 3.5 && m_uv1.y < 4.5 && m_uv1.z > 1.5) {
        float cover;
        if (m_uv1.z > 5.5) {
            // Fitted hair: the card spans 0.2425 in U. When it is narrower
            // than four pixels, let the paired fringe take over gradually.
            // The cap has its own continuous UVs below the strand tiles.
            float cardFootprint = max(fwidth(v_uv.x), 0.0001);
            float strandArea = min(1.0, 0.060625 / cardFootprint);
            cover = mix(strandArea, 1.0, smoothstep(0.93, 0.95, v_uv.y));
        } else if (m_uv1.z > 3.5) {
            float across = v_uv.x * 210.0, cell = floor(across), band = fract(v_uv.y * 6.0);
            float h = fract(sin(cell * 12.9898 + floor(v_uv.y * 6.0) * 4.1) * 43758.5453);
            float len = 0.35 + 0.5 * fract(h * 7.31), t = clamp((band - 0.08) / len, 0.0, 1.0);
            float x = fract(across + t * t * (h - 0.5) * 0.8) - 0.5;
            float fw = max(fwidth(across), 1e-4), halfW = 0.10 * (1.0 - 0.7 * t);
            float strand = 1.0 - smoothstep(halfW, halfW + fw, abs(x));
            cover = strand * step(0.3, h) * step(band, 0.08 + len) * step(0.08, band);
            cover = mix(cover, 0.25, smoothstep(0.5, 1.5, fw));
        } else {
            vec3 sn = normalize(v_nrm), st = normalize(v_tan.xyz);
            vec3 sb = normalize(cross(sn, st) + vec3(1e-6));
            float across = dot(v_opos, sb) * 650.0, along = dot(v_opos, st) * 35.0;
            float cell = floor(across);
            float h = fract(sin(cell * 12.9898 + floor(along + fract(sin(cell) * 43.7) * 3.0) * 78.233) * 43758.5453);
            float fw = max(fwidth(across), 1e-4);
            float strand = 1.0 - smoothstep(0.35, 0.35 + fw, abs(fract(across) - 0.5));
            cover = mix(strand * step(0.22, h), 0.3, smoothstep(0.35, 1.0, fw));   // far: below the cutoff, i.e. a translucent fringe
        }
        base.a *= cover;
    }
#if defined(ALPHAMASK)
    if (base.a < m_misc.x) discard;
    base.a = 1.0;
#else
    // Hair-card fringe: the blended second draw of an alpha-tested card covers only what the cutoff
    // removed (the opaque draw owns the rest), so strands, brows and lashes end softly, not in steps.
    if (m_misc.x < 0.0) {
        float cut = -m_misc.x;
        if (base.a >= cut) discard;
        base.a = smoothstep(0.0, 1.0, base.a / cut);
    }
#endif
#endif
    vec3 n = normalize(v_nrm);
    if (!gl_FrontFacing) n = -n;
    vec3 shadowNormal = n;
#if defined(NORMALMAP) && AIVERSE_Q >= 1
    {
        vec3 t = normalize(v_tan.xyz - n * dot(n, v_tan.xyz));
        vec3 b = cross(n, t) * v_tan.w;
        // Subpixel normal weave needs a wider footprint before nonlinear lighting.
        // Magnified texels retain the original gradients and detail.
        vec2 dx = dFdx(v_uv), dy = dFdy(v_uv), size = vec2(textureSize(tex3, 0));
        float footprint2 = max(dot(dx * size, dx * size), dot(dy * size, dy * size));
        float normalFilter = 1.0 + 3.0 * clamp((footprint2 - 1.0) / 3.0, 0.0, 1.0);
        vec3 tn = textureGrad(tex3, v_uv, dx * normalFilter, dy * normalFilter).xyz * 2.0 - 1.0;
        if(mod(m_misc.w,64.0)>=32.0)tn.z=sqrt(max(0.0,1.0-dot(tn.xy,tn.xy)));
        tn.xy *= m_pbr.z;
        n = normalize(t * tn.x + b * tn.y + n * tn.z);
    }
#endif
#if !defined(AIVERSE_OPAQUE_UNLIT)
    // Seasonal snow coat (Lighting::snowCoat, MU2.eyeOptics = amount, strength, -2, -2 on PBR materials): upward
    // faces and green foliage take powder, broken by wind drifts and crystals fixed to the world.
    if (m_eyeOptics.z == -2.0 && m_eyeOptics.w == -2.0 && m_eyeOptics.x > 0.0) {
        float green = sqrt(max(base.g, 0.0));
        float snowMask = smoothstep(0.04, 0.69, n.y + green * 0.62 - 0.23);
#if defined(ALPHAMASK)
        snowMask = max(snowMask, 0.68 * smoothstep(0.045, 0.27, green));   // foliage cards hold snow on any facing
#endif
        float wind = 0.5 + 0.24 * sin(0.91 * v_wpos.x + 0.54 * v_wpos.z) + 0.16 * sin(v_wpos.z * 2.31 - v_wpos.x * 1.6);
        float crystals = modelNoise3(v_wpos * 1.73);
        float deposit = m_eyeOptics.x + 0.29 * (wind - 0.5) + 0.42 * (crystals - 0.5);
        float coat = smoothstep(0.02, 0.81, deposit) * smoothstep(0.0, 0.16, m_eyeOptics.x);
        vec3 powder = toLinear(clamp(vec3(0.754, 0.848, 0.926) * (0.88 + 0.21 * crystals + 0.13 * green), 0.0, 1.0));
        base.rgb = mix(base.rgb, powder, clamp(snowMask * coat * m_eyeOptics.y, 0.0, 1.0));
    }
#endif
)" R"(    float metallic = PALETTE_PBR.x, rough = PALETTE_PBR.y, ao = 1.0;
    vec3 emis = m_emissive.rgb;
#if AIVERSE_Q >= 1
    vec4 mr = texture(tex2, v_uv);
    rough *= mr.g;
    metallic *= mr.b;
    vec3 emissiveSample=texture(tex5,v_uv).rgb;
    emis *= mod(m_misc.w,16.0)>=8.0?max(emissiveSample,vec3(0.0)):toLinear(emissiveSample);
#endif
#if AIVERSE_Q >= 2
    ao = mix(1.0, texture(tex4, v_uv).r, m_pbr.w);
#endif
    // SG_SURFACE
)" R"(#if defined(LUMAWEAVE_SURFACE)
    // Opt-in linear signed world normal from the SAME PBR shading path,
    // including tangent normal map and Shader Graph perturbations. W is
    // roughness; an independent depth pass rejects mismatched occluders.
    if(m_uv1.y > 0.5 && m_uv1.y < 1.5) discard; // unlit only; VIVID skin/eye/hair (2..4) stay
    o_color=vec4(normalize(n),clamp(rough,0.045,1.0));
    return;
#endif
#if defined(LUMAWEAVE_MATERIAL)
    // HDR side-channel: exact material diffuse base + metallic, not the
    // already-illuminated scene color. Respect alpha mask, tint, PBR textures
    // and Shader Graph overrides applied above. No legacy direct or GI term.
    if(m_uv1.y > 0.5 && m_uv1.y < 1.5) discard; // unlit only; VIVID skin/eye/hair (2..4) stay
    o_color=vec4(clamp(base.rgb,vec3(0.0),vec3(1.0)),clamp(metallic,0.0,1.0));
    return;
#endif
    // Unlit still uses graph outputs, fixed shading and the common colour finish.
    vec3 col;
#if defined(AIVERSE_OPAQUE_UNLIT)
    col = base.rgb;
#else
    if (m_uv1.y > 0.5 && m_uv1.y < 1.5) {
        col = m_light.w > 0.5 ? base.rgb * (m_uv1.z + m_uv1.w * clamp(dot(normalize(v_nrm), m_light.xyz), 0.0, 1.0)) : base.rgb;
    } else {
    ao *= mod(m_misc.w,8.0) > 1.5 ? (mod(m_misc.w,8.0) > 3.5 && !gl_FrontFacing ? v_col.r : v_col.a) : 1.0;   // +4: back-face AO in red
    if (eyeR > 0.0) ao *= mix(1.0, 0.6, smoothstep(1.4, 2.4, eyeR));   // eyeball toward the lids and corners
    rough = clamp(rough, 0.045, 1.0);
    // Specular anti-aliasing (Kaplanyan & Hoffman 2016): widen GGX alpha^2 by the screen-space
    // variance of the shading normal. Flat surfaces are unchanged; sub-pixel curvature (cloth
    // seams, collars, normal-mapped weave) no longer sparkles or shimmers frame to frame.
    { vec3 dnx = dFdx(n), dny = dFdy(n);
      float a2 = rough*rough*rough*rough + min(0.5*(dot(dnx,dnx)+dot(dny,dny)), 0.18);
      rough = sqrt(sqrt(clamp(a2, 0.0, 1.0))); }
    metallic = clamp(metallic, 0.0, 1.0);

    vec3 L = normalize(u_sunDir.xyz);
    vec3 V = normalize(u_camPos.xyz - v_wpos);
    float ndl = max(dot(n, L), 0.0);
    float ndv = max(dot(n, V), 1e-4);
    // Optional thin diffuse sheet: split incident diffuse energy between
    // reflection and opposite-hemisphere transmission. No emissive shortcut.
    float thin = m_uv1.y > 0.5 ? 0.0 : clamp(floor(m_light.w)/255.0,0.0,1.0)*(1.0-metallic);
    float sssDepth = fract(m_light.w);
    float backNdl = max(-dot(n,L),0.0);
    if(thin>0.0 && dot(shadowNormal,L)<0.0) shadowNormal=-shadowNormal;
    // VIVID skin / eye / hair wrap light past the terminator: their shadow is looked up there too (the
    // former 1.0 lit back-facing skin and hair through walls and roofs by the sun).
    bool vividWrap = m_uv1.y > 1.5 && m_uv1.y < 4.5;
    float sh = ((ndl > 0.0 || thin*backNdl>0.0 || vividWrap) && v_draw.x > 0.5) ? min(shadowCascadeAt(v_wpos, shadowNormal, m_emissive.w, false, thin > 0.0), terrainShadow(v_wpos)) : 1.0;
    sh *= cloudShade(v_wpos);
    vec3 sun = rtsDecodeScene(u_sunColor.rgb) * u_sunDir.w;
    vec3 sky = rtsDecodeScene(u_skyColor.rgb), ground = rtsDecodeScene(u_groundColor.rgb);
    vec3 dd,ds;float ambientVisibility;dynLight(v_wpos,n,V,rough,dd,ds,ambientVisibility,ao);
    sky*=ambientVisibility;ground*=ambientVisibility;
    vec3 amb = mix(ground, sky, n.y * 0.5 + 0.5);
#if defined(AIVERSE_MODEL_ENVIRONMENT)
    amb=environmentBand(n,4.0)*ambientVisibility;
#endif
    float giOcc = 1.0;   // specular occlusion from the baked light
    int giMode = 0;
#if defined(PROBES)
    if (u_gi[0].w > 0.5) {
        vec3 pa = u_gi[1].w * max(v_gia + v_gibx * n.x + v_giby * n.y + v_gibz * n.z, vec3(0.0));
        giOcc = clamp(luma(pa) / max(luma(amb), 1e-4), 0.0, 1.0);
        amb = pa;
    }
#endif
#if defined(LIGHTMAP)
    vec4 lmS = texture(tex7, v_uv2);
    vec3 lm = lmS.rgb * lmS.a * u_gi[1].w;
    giMode = int(u_gi[2].w + 0.5);
    vec3 bakedDir = vec3(0.0);
    float bakedWeight = 0.0;
    if (giMode == 2 || u_gi[0].w > 0.5) {
        vec4 aux = texture(tex8, v_uv2);
        if (giMode == 2) sh = min(sh, aux.r);
        if (u_gi[0].w > 0.5) {
            vec3 moment = (aux.gba * 255.0 - 128.0) / 127.0;
            bakedWeight = min(length(moment), 1.0);
            bakedDir = moment / max(length(moment), 0.0001);
            float ratio = (1.0 + dot(n,bakedDir)) / max(1.0 + dot(shadowNormal,bakedDir), 0.25);
            lm *= mix(1.0, clamp(ratio,0.0,2.0), bakedWeight);
        }
    }
    giOcc = clamp(luma(lm) / max(luma(amb), 1e-4), 0.0, 1.0);
    amb = lm;
#endif
    vec3 diff = base.rgb * (1.0 - metallic);
    vec3 F0 = mix(vec3(0.04), base.rgb, metallic);
    // VIVID hair (4) and cloth (5): their own lobes below replace most of the plastic GGX lobe.
    // Skin (2): dielectric F0 0.028 (IOR 1.4); its dual-lobe specular is added in the skin branch.
    bool vividSkin = m_uv1.y > 1.5 && m_uv1.y < 2.5, vividHairModel = m_uv1.y > 3.5 && m_uv1.y < 4.5;
    float vividSpec = m_uv1.y > 3.5 && m_uv1.y < 5.5 ? (m_uv1.y > 4.5 ? 0.45 : 0.25) : (vividSkin ? 0.35 : 1.0);
    F0 *= vividSpec;
    if (vividSkin) F0 = vec3(0.028);
    vec3 H = normalize(L + V);
    float ndh = max(dot(n, H), 0.0);
#if AIVERSE_Q == 0
    float a2 = rough * rough * rough * rough;
    float e = clamp(2.0 / a2 - 2.0, 1.0, 512.0);
    vec3 spec = F0 * pow(ndh, e) * (e + 8.0) * 0.125 * ndl;
    vec3 ambSpec = F0 * amb * (1.0 - rough) * 0.5;
#else
    float a = rough * rough, a2 = a * a;
    float d = ndh * ndh * (a2 - 1.0) + 1.0;
    float D = a2 / (3.14159265 * d * d);
    float k = (rough + 1.0) * (rough + 1.0) * 0.125;
    float vis = 0.25 / ((ndl * (1.0 - k) + k) * (ndv * (1.0 - k) + k));
    vec3 F = F0 + (1.0 - F0) * pow(1.0 - max(dot(L, H), 0.0), 5.0);
    vec3 spec = D * vis * F * ndl * 3.14159265;   // lights use the "no 1/pi" convention of the lit shader
    vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022), c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    // VIVID skin: pores and the oily film scatter the environment; reflected rooms (probes, sky) read
    // as a blurred sheen, never a mirror image on the face (owner 2026-12-01). Direct lobes keep rough.
    float envRough = vividSkin ? max(rough, 0.65) : rough;
    vec4 r = envRough * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * ndv)) * r.x + r.y;
    vec2 AB = vec2(-1.04, 1.04) * a004 + r.zw;
    vec3 R = reflect(-V, n);
    vec3 env = mix(mix(ground, sky, clamp(R.y * 0.5 + 0.5, 0.0, 1.0)), amb, envRough);
#if defined(AIVERSE_MODEL_ENVIRONMENT)
    // GGX prefilter bands use perceptual roughness (0, 1/3, 2/3, 1).
    float band=clamp(envRough,0.0,1.0)*3.0,lo=floor(band);
    env=mix(environmentBand(R,lo),environmentBand(R,min(lo+1.0,3.0)),fract(band))*ambientVisibility;
    AB=environmentBrdf(ndv,envRough,AB);
#endif
#if defined(AIVERSE_REFLECTION_PROBES)
    // Local box-projected probe (ReflectionProbes.h) replaces the environment where it covers the pixel.
    float probeTotal;
    vec3 probeSpec = reflectionProbeSpecular(v_wpos, R, envRough, probeTotal);
    if (probeTotal > 0.0) {
        // Normalization by the local diffuse light (as UE's reflection captures): the probe keeps the room as
        // it was at bake time - its lamps, emissive panels and strips, the sun through the door - while this
        // pixel may be in a dark corner, a room whose lights were switched off, or lit by emissive surfaces
        // that only the probe sees. Its specular is scaled by (light arriving here) / (light the probe holds
        // around n), never brightened: matte walls stop looking like wet metal.
        float probeN; vec3 probeDiffuse = reflectionProbeSpecular(v_wpos, n, 1.0, probeN);
        vec3 hereE = amb + dd + sun * ndl * sh;
#if defined(DYNAMIC_GI)
        hereE += dynamicGiAt(v_wpos, n);
#endif
        probeSpec *= clamp(luma(hereE) / max(luma(probeDiffuse), 1e-4), 0.0, 1.0);
        env = mix(env, probeSpec, probeTotal);
    }
#endif
    vec3 ambSpec = env * (F0 * AB.x + AB.y);
#endif
#if defined(LIGHTMAP)
    if (bakedWeight > 0.01) {
        vec3 hBaked = bakedDir + V;
        float nh = max(dot(n,hBaked) / max(length(hBaked),0.0001),0.0);
        float gloss = 1.0 - rough;
        ambSpec += F0 * lm * (bakedWeight * gloss * max(dot(n,bakedDir),0.0)
            * pow(min(nh,1.0), 2.0 + 126.0*gloss*gloss));
    }
#endif
    vec3 direct = sun * ndl * sh;
    if(thin>0.0) direct = sun * ((1.0-thin)*ndl+thin*backNdl) * sh;
#if defined(LIGHTMAP)
    if (giMode == 3) { amb = max(lm - sun * ndl * (1.0 - sh), min(lm, u_gi[3].rgb)); direct = vec3(0.0); }   // subtractive
#endif
#if defined(AIVERSE_REFLECTION_PROBES) && AIVERSE_Q > 0
    ambSpec *= probeTotal > 0.0 ? mix(giOcc, 1.0, probeTotal) : giOcc;   // the probe saw its occluders
#else
    ambSpec *= giOcc;
#endif
    col = diff * (amb * ao + direct) + sun * spec * sh + ambSpec * ao;
#if defined(DYNAMIC_GI)
    // Add INDIRECT diffuse only: no extra sun, specular or baked base.
    col += diff * dynamicGiAt(v_wpos,n) * ao;
#endif
    if (m_uv1.z > 0.0 && m_uv1.y < 0.5) {
        float wrap = clamp(m_uv1.w, 0.0, 1.0);
        float wrapped = max((dot(n, L) + wrap) / (1.0 + wrap), 0.0);
        float back = pow(max(dot(-n, L), 0.0), mix(8.0, 2.0, wrap));
        float transmission = 1.0;
        if (sssDepth > 0.0) {
            transmission = 0.0;
            if (back > 0.0 && v_draw.x > 0.5 && u_quality.y > 0.5) {
                vec4 lp = u_lightViewProj * vec4(v_wpos, 1.0);
                vec3 p = lp.xyz / lp.w;
                vec2 uv = p.xy * 0.5 + 0.5;
                if (u_shadow.x > 0.5) uv.y = 1.0 - uv.y;
                float d = p.z * u_shadow.y + u_shadow.z;
                if (uv.x > 0.0 && uv.x < 1.0 && uv.y > 0.0 && uv.y < 1.0 && d > 0.0 && d < 1.0) {
                    float entry = sunDepth(uv);
                    float depthPerWorld = length(vec3(u_lightViewProj[0].z, u_lightViewProj[1].z, u_lightViewProj[2].z)) * u_shadow.y;
                    float path = (d - entry) / max(depthPerWorld, 1e-6);
                    if (entry < 0.9999 && path > 0.0001 && path < sssDepth)
                        transmission = exp(-3.0 * path / sssDepth);
                }
            }
        }
        float scatter = (max(wrapped - ndl, 0.0) * sh + back * wrap * 0.5 * transmission) * m_uv1.z;
        col += diff * m_light.rgb * sun * scatter * ao;
    }
#if AIVERSE_HDR && AIVERSE_Q > 0
    if (u_trace2.w > 1.5 && m_uv1.y < 0.5 && rough < 0.8) {
        // SSR replaces the environment/probe specular where it hits (same split-sum weight);
        // a miss (hit 0) keeps ambSpec, rough lobes fade back to it.
        // Trace along a softened normal: pixel-scale normal-map detail would scatter neighbouring rays
        // (speckled reflections); the removed detail widens the glossy cone instead.
        vec3 ng = dot(shadowNormal, n) < 0.0 ? -shadowNormal : shadowNormal;
        vec3 nt = normalize(mix(ng, n, 0.35));
        float roughT = max(rough, min(2.0 * length(n - nt), 0.6));
        float hit; vec3 reflected = ssrTrace(v_wpos + n * 0.02, nt, V, roughT, hit);
        hit *= 1.0 - smoothstep(0.45, 0.8, rough);
        col += (reflected * (F0 * AB.x + AB.y) - ambSpec) * ao * hit;
    }
#endif
    // Rim keeps silhouettes readable from the top-down camera. Not on VIVID humans (2..5): with normal maps the
    // shading normal turns away from the viewer at folds and silhouettes (ndv -> 0) and the rim lit those
    // pixels at full strength - bright dots along collars, seams and hems on light garments.
    if (m_uv1.y < 1.5) col += amb * ao * base.rgb * pow(1.0 - ndv, 3.0) * 0.25;
    { col += diff * dd + (F0 + 0.15 * vividSpec * (1.0 - rough) * (1.0 - metallic)) * ds * (vividHairModel ? 0.35 : 1.0); }   // point lights + light reflections (Lights.h)
    // VIVID: opt-in multi-lobe approximation, shared by all model passes.
    // PBR/unlit materials retain exactly their former paths (0 / 1).
    if (vividSkin) { // human skin
        // Scattering: the legacy wrap below, or - with a subsurface block (MetaHuman skin, the "skin" preset
        // scaled by the look) - the SUBSURFACE permutation (SubsurfaceShaders.h) in its place.
        float scatter = clamp(m_uv1.z, 0.0, 1.0);
        float wrapN = clamp((dot(n, L) + 0.45 * scatter) / (1.0 + 0.45 * scatter), 0.0, 1.0);
        float transmitted = pow(max(dot(-n, L), 0.0), 3.0);
        col += sun * sh * (base.rgb * max(wrapN - ndl, 0.0) * scatter * 0.65
                         + base.rgb * vec3(0.65, 0.19, 0.12) * transmitted * scatter * 0.12);
#if AIVERSE_Q >= 1
        // Dual-lobe specular (a sharper oily lobe, 15 %, more with wetness), as production skin shaders.
        float aS = max(rough * 0.55, 0.03); aS *= aS; float a2S = aS * aS, dS = ndh * ndh * (a2S - 1.0) + 1.0;
        col += sun * sh * (a2S / (3.14159265 * dS * dS)) * vis * F * ndl * 3.14159265 * (0.15 + 0.35 * clamp(m_uv1.w, 0.0, 1.0));
#else
        col += sun * spec * sh * clamp(m_uv1.w, 0.0, 1.0) * 0.12;
#endif
    } else if (m_uv1.y > 2.5 && m_uv1.y < 3.5) { // iris/cornea wet film
        float tear = clamp(m_uv1.w, 0.0, 1.0);
        float cornealIor = clamp(m_uv1.z, 1.0, 2.0);
        float iorF0 = pow((cornealIor - 1.0) / (cornealIor + 1.0), 2.0);
        // Schlick grazing response for the wet dielectric coat. Keep the
)" R"(        // existing analytic highlight as the finite-cost mobile fallback.
        float coatFresnel = iorF0 + (1.0 - iorF0) * pow(1.0 - clamp(ndv, 0.0, 1.0), 5.0);
        float cornealGlint = pow(max(ndh, 0.0), 96.0) * (1.0 - rough);
        col += sun * sh * vec3(cornealGlint) *
               (0.15 + 0.68 * tear) * (0.25 + 4.0 * coatFresnel);
        if (m_eyeOptics.z > 0.0) {
            // A smooth wet dielectric coat over a diffuse iris, not a broad
            // specular lobe added to the existing PBR lobe twice.
            // Add pixel variance to the wet film before normalizing its lobe.
            // Beyond the limbus the uneven conjunctiva spreads the tear
            // reflection. A wider normalized lobe avoids a second hard glint.
            // eyeR stays negative on the low quality path.
            float conjunctiva = smoothstep(0.68, 1.10, eyeR);
            float filmPower = mix(105.0, 820.0, tear) * mix(1.0, 0.18, rough);
            filmPower *= mix(1.0 + 0.9 * tear, 0.12, conjunctiva);
            float footprint = max(length(dFdx(n)), length(dFdy(n)));
            float exponent = 1.0 / (1.0 / filmPower + footprint * footprint * 0.25);
            float glint = pow(ndh, exponent) * (exponent + 8.0) * 0.125 * ndl;
            vec3 coatDs = vec3(0.0);
#if AIVERSE_Q >= 1
            // Reflect actual finite lights. dynLight's ds also contains broad
            // grid/environment energy and must not be promoted to a corneal glint.
            for (int i=0;i<8;++i) {
                if(i>=int(l_info.x))break;
                vec3 delta=l_pos[i].xyz-v_wpos;
                float distance2=dot(delta,delta);
                vec3 eyeL=delta*inversesqrt(max(distance2,1e-6));
                float attenuation=clamp(1.0-distance2/max(l_pos[i].w*l_pos[i].w,1e-6),0.0,1.0);
                attenuation*=attenuation;
                if(l_spot[i].w>-1.5) {
                    float cone=smoothstep(l_spot[i].w,l_col[i].w,dot(-eyeL,l_spot[i].xyz));
                    attenuation*=cone*cone;
                }
                float halfLength2=max(dot(eyeL+V,eyeL+V),1e-6);
                float lobe=pow(clamp(dot(n,eyeL+V)/sqrt(halfLength2),0.0,1.0),exponent);
                coatDs+=l_col[i].rgb*(attenuation*lobe*(exponent+8.0)*0.125*max(dot(n,eyeL),0.0));
            }
#endif
            vec3 coatEnv = mix(ground, sky, clamp(reflect(-V,n).y * 0.5 + 0.5, 0.0, 1.0));
#if AIVERSE_Q >= 1
            coatEnv = mix(env, coatEnv, 0.25);   // the room (environment / probes) in the wet cornea
#endif
            // Caustic: the cornea focuses light onto the iris on the side AWAY from the light.
            vec3 caustic = vec3(0.0);
            if (eyeR >= 0.0 && eyeR < 1.0) {
                vec3 on = normalize(v_nrm);
                vec3 ot = normalize(v_tan.xyz - on * dot(on, v_tan.xyz)), ob = cross(on, ot) * v_tan.w;
                vec2 ed = (v_uv - m_eyeOptics.xy) / m_eyeOptics.z;
                vec3 Lk; vec3 Ck = keyLight(v_wpos, on, Lk);
                vec2 ls = vec2(dot(L, ot), dot(L, ob)), lk = vec2(dot(Lk, ot), dot(Lk, ob));
                float iris = (1.0 - smoothstep(0.75, 1.0, eyeR)) * smoothstep(0.15, 0.4, eyeR);
                caustic = (sun * sh * clamp(-dot(ls, ed), 0.0, 1.0) * max(dot(on, L), 0.0) +
                           Ck * clamp(-dot(lk, ed), 0.0, 1.0) * max(dot(on, Lk), 0.0)) * iris * 1.4;
            }
            // Suppress the broad direct reflection where conjunctival
            // microfolds mask the light. Retain the room reflection.
            float filmVisibility = 1.0 - 0.74 * conjunctiva;
            col = base.rgb * (amb * ao + direct + dd + caustic) * (1.0 - coatFresnel)
                + (sun * sh * glint + coatDs) * coatFresnel * filmVisibility
                + coatEnv * coatFresnel * ao;   // finite lights already contributed to coatDs
        }
    } else if (vividHairModel) { // hair: Marschner R / TRT / TT lobes + Kajiya-Kay diffuse along the strand
        vec3 strandT = normalize(v_tan.xyz);
        float width = clamp(m_uv1.w, 0.0, 1.0);
        float hairStrength = clamp(m_uv1.z - 2.0 * floor(m_uv1.z * 0.5), 0.0, 1.0);   // +2 / +4: procedural coverage modes
        if (m_uv1.z > 5.5) {
            // Preserve the atlas's longitudinal pigment variation in the
            // reflection, too. Otherwise an entire ribbon glints uniformly.
            float fiberLight = smoothstep(0.12, 0.62, tb.r);
            hairStrength *= 0.42 + 0.58 * fiberLight;
        }
        vec3 Lk; vec3 Ck = keyLight(v_wpos, n, Lk);
        col += diff * (sun * sh * (vividHairDiffuse(strandT, n, L) - ndl) + Ck * (vividHairDiffuse(strandT, n, Lk) - max(dot(n, Lk), 0.0)));
        col += (sun * sh * vividHair(strandT, n, L, V, base.rgb, width) + Ck * vividHair(strandT, n, Lk, V, base.rgb, width)) * hairStrength;
        col = max(col, vec3(0.0));
    } else if (m_uv1.y > 4.5 && m_uv1.y < 5.5) { // cloth: Charlie sheen, Ashikhmin visibility
        float sheenRough = clamp(m_uv1.w, 0.07, 1.0);
        float invA = 1.0 / (sheenRough * sheenRough);
        float sin2h = max(1.0 - ndh * ndh, 0.0078125);
        float sheenD = (2.0 + invA) * pow(sin2h, invA * 0.5) / 6.2831853;
        float sheenV = 1.0 / (4.0 * (ndl + ndv - ndl * ndv) + 1e-4);
        vec3 sheenColor = mix(base.rgb, vec3(1.0), 0.35) * clamp(m_uv1.z, 0.0, 1.0);
        col += sun * sh * sheenColor * (sheenD * sheenV * ndl * 3.14159265);
        // Ambient sheen from the interpolated (geometric) normal: smooth at folds, no normal-map dots.
        float ndvGeo = clamp(abs(dot(normalize(v_nrm), V)), 0.0, 1.0);
        col += amb * ao * sheenColor * pow(1.0 - ndvGeo, 4.0) * 0.25;
    }
    } // lit material
#endif
    uint flashRGB = uint(max(v_lod.w - 1.0, 0.0));
    vec3 flashColor = v_lod.w > 0.0 ? vec3((flashRGB >> 16u) & 255u, (flashRGB >> 8u) & 255u, flashRGB & 255u) / 255.0 : vec3(1.0, 0.85, 0.7);
    col += emis * (1.0 + nightGlow()) + v_team.a * flashColor + edge * vec3(1.0, 0.45, 0.12) * 3.0 + v_team.rgb * (v_draw.w * teamW);
    float dist = length(u_camPos.xyz - v_wpos);
    col = mix(col, rtsDecodeScene(u_fog.rgb), 1.0 - exp(-dist * u_fog.w));
    col = rtsToneScene(col, u_skyColor.w > 0.5);
    o_color = vec4(AIVERSE_HDR != 0 ? col : (u_groundColor.w > 1.5 ? toSrgb(col) : sqrt(col)), base.a * v_tint.a);
#endif
}
)");

AIVERSE_WEB_ANCHORED_SHADER_SOURCE(kModelShadowVS, "// SG_VERTEX",
    AIVERSE_GLSL_MODEL_BLOCKS AIVERSE_GLSL_MODEL_ATTRIBS AIVERSE_GLSL_MODEL_DEFORM
    R"(
out vec2 v_uv;
out vec3 v_wpos; out vec3 v_opos; out vec3 v_nrm; out vec4 v_col;
flat out vec4 v_lod;
void main() {
    Inst I = INSTANCE;
    vec4 p = vec4(a_pos, 1.0);
    vec3 n = a_nrm, t = a_tan.xyz;
    deform(I, p, n, t);
    // SG_VERTEX
    v_uv = uvTransform(a_uv); v_lod=I.lod;
    v_wpos = (I.model*p).xyz; v_opos=p.xyz; v_col=a_col;
    vec3 c0=I.model[0].xyz,c1=I.model[1].xyz,c2=I.model[2].xyz;
    v_nrm=mat3(cross(c1,c2),cross(c2,c0),cross(c0,c1))*n*(dot(c0,cross(c1,c2))<0.0?-1.0:1.0);
    gl_Position = u_lightViewProj * (I.model * p);
}
)");

AIVERSE_WEB_ANCHORED_SHADER_SOURCE(kModelShadowFS, "// SG_COLOR",
    AIVERSE_GLSL_MODEL_BLOCKS
    R"(
uniform mediump sampler2D tex1;
#if defined(VIRTUAL_ALPHA_MASK)
uniform mediump sampler2D tex15;
#endif
in vec2 v_uv;
in vec3 v_wpos; in vec3 v_opos; in vec3 v_nrm; in vec4 v_col;
flat in vec4 v_lod;
void main() {
#if defined(LODFADE)
    ivec2 lp=ivec2(floor(gl_FragCoord.xy)) & ivec2(3);
    int rank=((lp.x & 1) ^ (lp.y & 1))*8+(lp.y & 1)*4+((lp.x>>1) ^ (lp.y>>1))*2+(lp.y>>1);
    float noise=(float(rank)+0.5)/16.0;
    if(v_lod.y>0.5 ? noise<v_lod.x : noise>=v_lod.x)discard;
#endif
#if defined(ALPHAMASK)
    vec4 base = m_base * texture(tex1, v_uv);
#if defined(VIRTUAL_ALPHA_MASK)
    base.a = m_base.a * texture(tex15, v_uv).r;
#endif
    // SG_COLOR
    if (base.a < m_misc.x) discard;
#endif
}
)");

// ---------------------------------------------------------------- MSL

#define AIVERSE_MSL_MODEL_BLOCKS AIVERSE_MSL_SOURCE( \
    "#include <metal_stdlib>\nusing namespace metal;\n" \
    "#if !defined(AIVERSE_INST)\n#define AIVERSE_INST 1\n#endif\n" \
    "struct Inst { float4x4 model; float4 tint; float4 team; float4 draw; float4 anim; float4 lod; };\n" \
    "struct MU0 { Inst inst[AIVERSE_INST]; };\n" \
    AIVERSE_MSL_MODEL_FRAME \
    "struct MU2 { float4 base; float4 emissive; float4 pbr; float4 misc; float4 uv0; float4 uv1; float4 light; float4 reveal; float4 revealAxis; float4 eyeOptics; };\n" \
    "struct MU3 { float4 v[240]; };\n" \
    "struct MU4 { float4 w[16]; float4 channel[16]; float4 info; float4 info2; };\n" \
    AIVERSE_MSL_GI_BLOCK)

// Vertex inputs, argument list and deformation shared by the colour and shadow vertex functions.
#define AIVERSE_MSL_MODEL_VERTEX AIVERSE_MSL_SOURCE( \
    "struct VIn {\n" \
    "    float3 pos [[attribute(0)]];\n" \
    "    float3 nrm [[attribute(1)]];\n" \
    "    float2 uv [[attribute(2)]];\n" \
    "    float4 tan [[attribute(3)]];\n" \
    "    float4 col [[attribute(4)]];\n" \
    "#if defined(SKINNED) || defined(BAKED)\n" \
    "    uchar4 joints [[attribute(5)]];\n" \
    "#endif\n" \
    "#if defined(SKINNED) || defined(BAKED) || defined(MATERIAL_PALETTE)\n" \
    "    float4 weights [[attribute(6)]];\n" \
    "#endif\n" \
    "#if defined(LIGHTMAP) && !defined(SKINNED) && !defined(BAKED)\n" \
    "    uchar4 lmuv [[attribute(5)]];\n" \
    "#endif\n" \
    "};\n" \
    "#if defined(LIGHTMAP) || defined(PROBES)\n#define GI_VARG , constant MU4G& gi [[buffer(5)]]\n#else\n#define GI_VARG\n#endif\n" \
    "#if defined(PROBES)\n#define PROBE_VARG , texture2d<float> tex8 [[texture(8)]]\n#else\n#define PROBE_VARG\n#endif\n" \
    "#if defined(LIGHTMAP)\n#define GI_FARGS , constant MU4G& gi [[buffer(5)]], texture2d<float> tex7 [[texture(7)]], sampler s7 [[sampler(7)]], texture2d<float> tex8 [[texture(8)]], sampler s8 [[sampler(8)]]\n" \
    "#elif defined(PROBES)\n#define GI_FARGS , constant MU4G& gi [[buffer(5)]]\n#else\n#define GI_FARGS\n#endif\n" \
    "#if defined(SKINNED) || defined(BAKED)\n#define SKIN_ARG , constant MU3& sk [[buffer(4)]]\n#else\n#define SKIN_ARG\n#endif\n" \
    "#if defined(BAKED)\n#define BAKED_ARG , texture2d<float> tex7 [[texture(7)]]\n#else\n#define BAKED_ARG\n#endif\n" \
    "#if defined(MORPH)\n#define MORPH_ARG , constant MU4& mo [[buffer(5)]], texture2d<float> tex8 [[texture(8)]]\n#else\n#define MORPH_ARG\n#endif\n" \
    "#if defined(GPU_INSTANCE_BUFFER)\n" \
    "#define INSTANCE_ARG device const Inst* gpuInstances [[buffer(1)]]\n" \
    "#define INSTANCE gpuInstances[iid]\n" \
    "#else\n" \
    "#define INSTANCE_ARG constant MU0& u [[buffer(1)]]\n" \
    "#if AIVERSE_INST > 1\n#if defined(LODFADE)\n#define INSTANCE u.inst[iid>=256u ? ((iid-256u)>>6u) : iid]\n#else\n#define INSTANCE u.inst[iid]\n#endif\n#else\n#define INSTANCE u.inst[0]\n#endif\n" \
    "#endif\n" \
    "#define VERTEX_ARGS VIn in [[stage_in]], uint iid [[instance_id]], uint vid [[vertex_id]], INSTANCE_ARG, " \
    "constant U1& f [[buffer(2)]], constant MU2& m [[buffer(3)]] SKIN_ARG BAKED_ARG MORPH_ARG GI_VARG PROBE_VARG\n" \
    "#if defined(SKINNED) || defined(BAKED)\n#define SKIN_PASS , sk\n#else\n#define SKIN_PASS\n#endif\n" \
    "#if defined(BAKED)\n#define BAKED_PASS , tex7\n#else\n#define BAKED_PASS\n#endif\n" \
    "#if defined(MORPH)\n#define MORPH_PASS , mo, tex8\n#else\n#define MORPH_PASS\n#endif\n" \
    "#define DEFORM_PARAMS VIn in, uint vid, Inst I SKIN_ARG_P BAKED_ARG_P MORPH_ARG_P\n" \
    "#if defined(SKINNED) || defined(BAKED)\n#define SKIN_ARG_P , constant MU3& sk\n#else\n#define SKIN_ARG_P\n#endif\n" \
    "#if defined(BAKED)\n#define BAKED_ARG_P , texture2d<float> tex7\n#else\n#define BAKED_ARG_P\n#endif\n" \
    "#if defined(MORPH)\n#define MORPH_ARG_P , constant MU4& mo, texture2d<float> tex8\n#else\n#define MORPH_ARG_P\n#endif\n" \
    "struct Deformed { float4 p; float3 n; float3 t; };\n" \
    "static Deformed deform(DEFORM_PARAMS) {\n" \
    "    Deformed d; d.p = float4(in.pos, 1.0); d.n = in.nrm; d.t = in.tan.xyz;\n" \
    "#if defined(MORPH)\n" \
    "    int w = int(mo.info2.x), cnt = int(mo.info.z), nt = int(mo.info.w), base = int(mo.info.x);\n" \
    "    int lv = int(vid) - int(mo.info.y);\n" \
    "    for (int k = 0; k < 64; ++k) {\n" \
    "        if (k >= int(mo.info2.y)) break;\n" \
    "        float wt = mo.w[k / 4][k % 4];\n" \
    "        int channel = int(mo.channel[k / 4][k % 4] + 0.5);\n" \
    "        if (channel < 0 || channel >= nt) continue;\n" \
    "        if (wt == 0.0) continue;\n" \
    "        int i = base + (channel * cnt + lv) * 2;\n" \
    "        d.p.xyz += wt * tex8.read(uint2(i % w, i / w)).xyz;\n" \
    "        d.n += wt * tex8.read(uint2((i + 1) % w, (i + 1) / w)).xyz;\n" \
    "    }\n" \
    "#endif\n" \
    "#if defined(SKINNED) || defined(BAKED)\n" \
    "    float4 wv = in.weights / max(dot(in.weights, float4(1.0)), 1e-5);\n" \
    "    float4 r0 = float4(0.0), r1 = float4(0.0), r2 = float4(0.0);\n" \
    "    for (int k = 0; k < 4; ++k) {\n" \
    "        if (wv[k] <= 0.0) continue;\n" \
    "        int slot = int(in.joints[k]);\n" \
    "#if defined(SKINNED)\n" \
    "        r0 += sk.v[slot * 3] * wv[k]; r1 += sk.v[slot * 3 + 1] * wv[k]; r2 += sk.v[slot * 3 + 2] * wv[k];\n" \
    "#else\n" \
    "        uint joint = uint(sk.v[slot / 4][slot % 4] + 0.5);\n" \
    "        uint ra = uint(I.anim.x + 0.5), rb = uint(I.anim.y + 0.5);\n" \
    "        r0 += mix(tex7.read(uint2(joint * 3, ra)), tex7.read(uint2(joint * 3, rb)), I.anim.z) * wv[k];\n" \
    "        r1 += mix(tex7.read(uint2(joint * 3 + 1, ra)), tex7.read(uint2(joint * 3 + 1, rb)), I.anim.z) * wv[k];\n" \
    "        r2 += mix(tex7.read(uint2(joint * 3 + 2, ra)), tex7.read(uint2(joint * 3 + 2, rb)), I.anim.z) * wv[k];\n" \
    "#endif\n" \
    "    }\n" \
    "    d.p = float4(dot(r0, d.p), dot(r1, d.p), dot(r2, d.p), 1.0);\n" \
    "    d.n = float3(dot(r0.xyz, d.n), dot(r1.xyz, d.n), dot(r2.xyz, d.n));\n" \
    "    d.t = float3(dot(r0.xyz, d.t), dot(r1.xyz, d.t), dot(r2.xyz, d.t));\n" \
    "#endif\n" \
    "    return d;\n" \
    "}\n" \
    "static float2 uvTransform(constant MU2& m, float2 uv0) {\n" \
    "    float c = cos(m.uv1.x), s = sin(m.uv1.x);\n" \
    "    float2 uv = uv0 * m.uv0.zw;\n" \
    "    return float2(c * uv.x + s * uv.y, -s * uv.x + c * uv.y) + m.uv0.xy;\n" \
    "}\n" \
    "// INSTANCE already defined in GPU_INSTANCE_BUFFER / MU0 branch above.\n")

// The Metal model shader is longer than 65536 bytes, the longest string literal C++ compilers must support
// (clang -Woverlength-strings under -Wpedantic). It is written as three literals, each below that limit (and each raw
// piece below the MSVC 16380-byte limit, tools/msvc/check_string_limits.py), joined once at first use: kModelMSL is
// exactly the former single literal (same text, same const char* interface).
#if defined(__EMSCRIPTEN__)
// WebGL has no Metal backend. Preserve non-null source interfaces without
// retaining the colour and shadow shader payload or initializing it at startup.
inline constexpr const char* kModelMSLPart0 = "";
inline constexpr const char* kModelMSLPart1 = "";
inline constexpr const char* kModelMSLPart2 = "";
inline const std::string& modelMslText() {
    static const std::string text;
    return text;
}
inline constexpr const char* kModelMSL = "";
inline constexpr const char* kModelShadowMSL = "";
#else
inline const char* kModelMSLPart0 =
    "#define AIVERSE_MODEL_SSR 1\n" AIVERSE_MSL_MODEL_BLOCKS AIVERSE_MSL_SHADOW AIVERSE_MSL_LIGHTS AIVERSE_MSL_TRACE AIVERSE_MSL_SSR AIVERSE_MSL_MODEL_VERTEX AIVERSE_MSL_DYNAMIC_GI
    "#if defined(PROBES)\n" AIVERSE_MSL_PROBES "#endif\n";
inline const char* kModelMSLPart1 =
    R"(
struct VOut {
    float4 pos [[position]];
    float3 wpos; float3 opos; float3 nrm; float2 uv; float4 col; float4 tan;
    float4 tint [[flat]]; float4 team [[flat]]; float4 draw [[flat]]; float4 lod [[flat]];
#if defined(MATERIAL_PALETTE)
    uint material [[flat]];
#endif
#if defined(LIGHTMAP)
    float2 uv2;
#endif
#if defined(PROBES)
    float3 gia; float3 gibx; float3 giby; float3 gibz;
#endif
};

#if defined(AIVERSE_MESH_STAGE)
struct MeshFrame { float4x4 viewProj; };
static VOut meshVertex(VIn in, uint vid, uint iid, constant MU0& u, constant MeshFrame& f, constant MU2& m) {
#else
vertex VOut vs_main(VERTEX_ARGS) {
#endif
    Inst I = INSTANCE;
    Deformed d = deform(in, vid, I SKIN_PASS BAKED_PASS MORPH_PASS);
    // SG_VERTEX
    VOut o;
    float3 c0 = I.model[0].xyz, c1 = I.model[1].xyz, c2 = I.model[2].xyz;
    float3x3 cof = float3x3(cross(c1, c2), cross(c2, c0), cross(c0, c1));
    float sgn = dot(c0, cross(c1, c2)) < 0.0 ? -1.0 : 1.0;
    float4 wp = I.model * d.p;
    o.opos = d.p.xyz;
    o.nrm = cof * d.n * sgn;
#if defined(OUTLINE) && !defined(SELECTION_MASK)
    wp.xyz += normalize(o.nrm) * I.draw.z;
#endif
    o.wpos = wp.xyz;
    o.tan = float4((I.model * float4(d.t, 0.0)).xyz, in.tan.w);
    o.uv = uvTransform(m, in.uv);
    o.col = in.col;
#if defined(MATERIAL_PALETTE)
#if defined(MATERIAL_INSTANCE_PALETTE)
    o.material = uint(I.lod.z + 0.5);
#else
    o.material = uint(in.weights.x * 255.0 + 0.5);
#endif
#endif
    o.tint = I.tint; o.team = I.team; o.draw = I.draw; o.lod = I.lod;
#if defined(LODFADE) && !defined(GPU_INSTANCE_BUFFER)
    // Ordinary instanced draws keep their CPU-authored mask. A grouped
    // indirect draw can retry with one MU0 and the same low coverage bits.
    uint tag=iid>=256u ? (iid & 63u) : (AIVERSE_INST==1 ? iid : 0u);
    if (tag >= 1u && tag <= 34u) {
        const bool nearPart = tag < 18u;
        o.lod.xy = float2(float(tag - (nearPart ? 1u : 18u))/16.0f, nearPart ? 1.0f : 0.0f);
    }
#endif
#if defined(LIGHTMAP)
    o.uv2 = float2(float(in.lmuv.x) + float(in.lmuv.y) * 256.0, float(in.lmuv.z) + float(in.lmuv.w) * 256.0) * (1.0 / 65535.0) * I.anim.xy + I.anim.zw;
#endif
#if defined(PROBES)
    probeAt(gi, tex8, wp.xyz, o.gia, o.gibx, o.giby, o.gibz);
#endif
    o.pos = f.viewProj * wp;
    return o;
}
#if defined(AIVERSE_MESH_STAGE)
// Consume the selected STRATA index stream directly, including merged parent
// ranges. Cooked groups emit one vertex per remap entry. Old archives
// and noncontiguous spans emit up to 21 triangles (63 unshared vertices).
struct MeshInput {
    packed_float3 pos, nrm;
    packed_float2 uv;
    packed_float4 tan;
    uchar4 col, joints, weights;
};
static_assert(sizeof(MeshInput)==60, "ModelVertex ABI");
struct MeshDraw {
#if AIVERSE_INST > 1
    Inst reserved;
#else
    MU0 u;
#endif
    MeshFrame f;
    MU2 m;
};
// Rigid draws already bind MU0 at fragment slot 1.
// Avoid writing the same four flat vectors for every vertex in the group.
struct MeshVaryings {
    float4 pos [[position]];
    float3 wpos; float3 opos; float3 nrm; float2 uv; float4 col; float4 tan;
#if AIVERSE_INST > 1
    uint instanceID [[flat]];
#endif
};
[[mesh]] void mesh_main(
    mesh<MeshVaryings, void, 64, 124, topology::triangle> output,
    device const MeshInput* vertices [[buffer(0)]],
    device const uint* indices [[buffer(1)]],
    constant MeshDraw& draw [[buffer(2)]],
    constant uint4& range [[buffer(3)]],
#if AIVERSE_INST > 1
    constant MU0& instances [[buffer(4)]],
#endif
    uint2 grid [[threadgroup_position_in_grid]],
    uint lane [[thread_index_in_threadgroup]]) {
    const uint group=grid.x;
    const bool table = range.w != 0;
    uint start = group * 63;
    uint n = min(63u, range.x - start);
    uint nt = n / 3;
    if (table) {
        uint header = 4*(range.z+group);
        start = indices[header];
        uint triangles = indices[header+1];
        n = indices[header+2];
        nt = indices[header+3];
        for (uint t=lane;t<nt;t+=32) {
            uint packed = indices[triangles+t];
            for (uint k=0;k<3;++k) output.set_index(3*t+k,(packed>>(8*k))&255u);
        }
    }
    if (!lane) output.set_primitive_count(nt);
    for (uint i=lane; i<n; i+=32) {
        uint vid = indices[start+i] + range.y;
        MeshInput v = vertices[vid];
        VIn input;
        input.pos=v.pos; input.nrm=v.nrm; input.uv=v.uv; input.tan=v.tan;
        input.col=float4(v.col)*(1.0f/255.0f);
#if AIVERSE_INST > 1
        VOut o = meshVertex(input,vid,grid.y,instances,draw.f,draw.m);
        output.set_vertex(i, MeshVaryings{o.pos,o.wpos,o.opos,o.nrm,o.uv,o.col,o.tan,grid.y});
#else
        VOut o = meshVertex(input,vid,0,draw.u,draw.f,draw.m);
        output.set_vertex(i, MeshVaryings{o.pos,o.wpos,o.opos,o.nrm,o.uv,o.col,o.tan});
#endif
        if (!table) output.set_index(i,i);
    }
}
#endif

static float3 toLinear(float3 c) { return AIVERSE_HDR != 0 ? rtsSrgbDecode(c) : c * (c * (c * 0.305306011 + 0.682171111) + 0.012522878); }
static float3 toSrgb(float3 c) { return mix(c * 12.92, 1.055 * pow(c, float3(1.0 / 2.4)) - 0.055, step(float3(0.0031308), c)); }
static float luma(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }
static float hash3(float3 p) { p = fract(p * 0.3183099 + 0.1); p *= 17.0; return fract(p.x * p.y * p.z * (p.x + p.y + p.z)); }
static float modelNoise3(float3 x) {
    float3 i = floor(x), fr = fract(x);
    fr = fr * fr * (3.0 - 2.0 * fr);
    return mix(mix(mix(hash3(i), hash3(i + float3(1, 0, 0)), fr.x), mix(hash3(i + float3(0, 1, 0)), hash3(i + float3(1, 1, 0)), fr.x), fr.y),
               mix(mix(hash3(i + float3(0, 0, 1)), hash3(i + float3(1, 0, 1)), fr.x), mix(hash3(i + float3(0, 1, 1)), hash3(i + float3(1, 1, 1)), fr.x), fr.y), fr.z);
}
// VIVID hair lobes and strand diffuse: identical to the GLSL vividHair / vividHairDiffuse.
static float3 vividHair(float3 T, float3 n, float3 L, float3 V, float3 base, float width) {
    float3 H = normalize(L + V);
    float3 t1 = normalize(T + n * 0.10f), t2 = normalize(T - n * 0.14f);
    float c1 = dot(t1, H), c2 = dot(t2, H);
    float s1 = sqrt(max(1.0f - c1 * c1, 0.0f)), s2 = sqrt(max(1.0f - c2 * c2, 0.0f));
    float e1 = mix(60.0f, 280.0f, 1.0f - width), e2 = mix(14.0f, 64.0f, 1.0f - width);
    float3 hue = base / max(max(base.r, base.g), max(base.b, 1e-4f));
    float facing = smoothstep(-0.2f, 0.4f, dot(n, L));
    float tl = dot(T, L);
    float3 r = float3(pow(s1, e1) * 0.16f) + mix(float3(1.0f), hue, 0.6f) * pow(s2, e2) * 0.07f;
    float3 tt = mix(base, hue, 0.5f) * pow(max(dot(-L, V), 0.0f), 6.0f) * sqrt(max(1.0f - tl * tl, 0.0f)) * 0.45f;
    return r * facing + tt;
}
static float vividHairDiffuse(float3 T, float3 n, float3 L) {
    float tl = dot(T, L);
    return mix(max((dot(n, L) + 0.5f) / 1.5f, 0.0f), sqrt(max(1.0f - tl * tl, 0.0f)) * 0.8f, 0.45f);
}

)" R"(#if defined(AIVERSE_ICB_PBR)
struct IcbPbrTextures {
    depth2d<float> tex0 [[id(0)]];
    sampler s0 [[id(1)]];
    texture2d<float> tex1 [[id(2)]];
    sampler s1 [[id(3)]];
    texture2d<float> tex2 [[id(4)]];
    sampler s2 [[id(5)]];
    texture2d<float> tex3 [[id(6)]];
    sampler s3 [[id(7)]];
    texture2d<float> tex4 [[id(8)]];
    sampler s4 [[id(9)]];
    texture2d<float> tex5 [[id(10)]];
    sampler s5 [[id(11)]];
    texture2d<float> tex6 [[id(12)]];
    sampler s6 [[id(13)]];
    texture2d<float> tex9 [[id(18)]];
    sampler s9 [[id(19)]];
    texture2d<float> tex10 [[id(20)]];
    sampler s10 [[id(21)]];
    texture2d<float> tex11 [[id(22)]];
    sampler s11 [[id(23)]];
    depth2d<float> tex12 [[id(24)]];
    sampler s12 [[id(25)]];
#if defined(DYNAMIC_GI) || defined(AIVERSE_MACRO_MDI_HEIGHT)
    texture2d<float> tex13 [[id(26)]];
#endif
#if defined(AIVERSE_SG_ICB_GRAPH)
    // Fragment-only graph source slots 13..16 use the same 2*slot IDs
    // as the standard PBR argument table; source tex16 uses a constexpr
    // sampler because Metal has only 16 dynamic fragment sampler slots.
#if AIVERSE_SG_TEXTURE_COUNT >= 1
    texture2d<float> tex13 [[id(26)]];
    sampler s13 [[id(27)]];
#endif
#if AIVERSE_SG_TEXTURE_COUNT >= 2
    texture2d<float> tex14 [[id(28)]];
    sampler s14 [[id(29)]];
#endif
#if AIVERSE_SG_TEXTURE_COUNT >= 3
    texture2d<float> tex15 [[id(30)]];
    sampler s15 [[id(31)]];
#endif
#if AIVERSE_SG_TEXTURE_COUNT >= 4
    texture2d<float> tex16 [[id(32)]];
#endif
#if defined(AIVERSE_MODEL_VT)
    // The graph VT atlas/page table immediately follow the graph's
    // N sources. Neither requires another dynamic Metal sampler.
#if AIVERSE_SG_TEXTURE_COUNT == 0
    texture2d_array<float, access::sample> tex13 [[id(26)]];
    texture2d_array<float, access::read> tex14 [[id(28)]];
#elif AIVERSE_SG_TEXTURE_COUNT == 1
    texture2d_array<float, access::sample> tex14 [[id(28)]];
    texture2d_array<float, access::read> tex15 [[id(30)]];
#elif AIVERSE_SG_TEXTURE_COUNT == 2
    texture2d_array<float, access::sample> tex15 [[id(30)]];
    texture2d_array<float, access::read> tex16 [[id(32)]];
#elif AIVERSE_SG_TEXTURE_COUNT == 3
    texture2d_array<float, access::sample> tex16 [[id(32)]];
    texture2d_array<float, access::read> tex17 [[id(34)]];
#elif AIVERSE_SG_TEXTURE_COUNT == 4
    texture2d_array<float, access::sample> tex17 [[id(34)]];
    texture2d_array<float, access::read> tex18 [[id(36)]];
#endif
#endif
#else
#if defined(AIVERSE_MODEL_VT)
    texture2d_array<float, access::sample> tex13 [[id(26)]];
    texture2d_array<float, access::read> tex14 [[id(28)]];
#endif
#if defined(VIRTUAL_ALPHA_MASK)
    texture2d<float> tex15 [[id(30)]];
    sampler s15 [[id(31)]];
#endif
#endif
    // Metal argument IDs must increase across all enabled texture variants.
    depth2d<float> tex24 [[id(48)]];   // far sun cascade (Renderer3D::kSunFarShadowSlot)
};
#endif

#if defined(AIVERSE_MODEL_ENVIRONMENT)
)" AIVERSE_MSL_ENVIRONMENT_BAND R"(#endif
)" AIVERSE_MSL_REFLECTION_PROBES R"(
// The material injectors require one unique fragment entry anchor.
fragment float4 fs_main(
#if !defined(AIVERSE_MESH_STAGE)
                        VOut in [[stage_in]],
#else
                        MeshVaryings v [[stage_in]], constant MU0& meshU [[buffer(1)]],
#endif
                        bool frontFacing [[front_facing]],
                        constant U1& f [[buffer(2)]], constant MU2& sourceMaterial [[buffer(3)]],
                        constant LightU& lu [[buffer(6)]],
#if defined(MATERIAL_PALETTE)
                        constant float4* materials [[buffer(4)]],
#endif
#if defined(AIVERSE_ICB_PBR)
                        constant IcbPbrTextures& icbTextures [[buffer(8)]]
#else
                        depth2d<float> tex0 [[texture(0)]], sampler s0 [[sampler(0)]],
                        texture2d<float> tex1 [[texture(1)]], sampler s1 [[sampler(1)]],
                        texture2d<float> tex2 [[texture(2)]], sampler s2 [[sampler(2)]],
                        texture2d<float> tex3 [[texture(3)]], sampler s3 [[sampler(3)]],
                        texture2d<float> tex4 [[texture(4)]], sampler s4 [[sampler(4)]],
                        texture2d<float> tex5 [[texture(5)]], sampler s5 [[sampler(5)]],
                        texture2d<float> tex6 [[texture(6)]], sampler s6 [[sampler(6)]],
                        texture2d<float> tex9 [[texture(9)]], sampler s9 [[sampler(9)]],
                        texture2d<float> tex10 [[texture(10)]], sampler s10 [[sampler(10)]],
                        texture2d<float> tex11 [[texture(11)]], sampler s11 [[sampler(11)]],
                        depth2d<float> tex12 [[texture(12)]], sampler s12 [[sampler(12)]],
                        depth2d<float> tex24 [[texture(24)]]
#endif
#if defined(DYNAMIC_GI)
                        , constant GiDynamicU& dgi [[buffer(DYNAMIC_GI_BUFFER)]]
#if !defined(AIVERSE_ICB_PBR)
                        , texture2d<float> DYNAMIC_GI_TEXTURE [[texture(DYNAMIC_GI_SLOT)]]
#endif
#endif
                        GI_FARGS
#if defined(AIVERSE_MODEL_ENVIRONMENT)
                        , constant float4& environment [[buffer(7)]], texture2d<float> tex13 [[texture(13)]], sampler s13 [[sampler(13)]]
#endif
#if defined(AIVERSE_REFLECTION_PROBES) && !defined(AIVERSE_ICB_PBR)
                        , texture2d<float> reflectionProbeAtlas [[texture(REFLECTION_PROBE_SLOT)]]
#endif
#if defined(VIRTUAL_ALPHA_MASK) && !defined(AIVERSE_ICB_PBR)
                        , texture2d<float> tex15 [[texture(15)]],
                          sampler s15 [[sampler(15)]]
#endif
                        ) {
#if defined(AIVERSE_ICB_PBR)
#if defined(VIRTUAL_ALPHA_MASK)
#define tex15 icbTextures.tex15
#define s15 icbTextures.s15
#endif
#define tex0 icbTextures.tex0
#define tex24 icbTextures.tex24
#define s0 icbTextures.s0
#define tex1 icbTextures.tex1
#define s1 icbTextures.s1
#define tex2 icbTextures.tex2
#define s2 icbTextures.s2
#define tex3 icbTextures.tex3
#define s3 icbTextures.s3
)" R"(#define tex4 icbTextures.tex4
#define s4 icbTextures.s4
#define tex5 icbTextures.tex5
#define s5 icbTextures.s5
#define tex6 icbTextures.tex6
#define s6 icbTextures.s6
#define tex9 icbTextures.tex9
#define s9 icbTextures.s9
#define tex10 icbTextures.tex10
#define s10 icbTextures.s10
#define tex11 icbTextures.tex11
#define s11 icbTextures.s11
#define tex12 icbTextures.tex12
#define s12 icbTextures.s12
#if defined(DYNAMIC_GI) || defined(AIVERSE_MACRO_MDI_HEIGHT)
#define tex13 icbTextures.tex13
#endif
#endif
#if defined(AIVERSE_MESH_STAGE)
#if AIVERSE_INST > 1
    constant Inst& instance = meshU.inst[v.instanceID];
#else
    constant Inst& instance = meshU.inst[0];
#endif
    VOut in{v.pos,v.wpos,v.opos,v.nrm,v.uv,v.col,v.tan,instance.tint,instance.team,instance.draw,instance.lod};
#endif
#if defined(STUDIO_DEBUG_VIEW)
#if STUDIO_DEBUG_VIEW == 2
    return float4(normalize(in.nrm) * .5 + .5, 1.0);
#elif STUDIO_DEBUG_VIEW == 3
    return float4(fract(in.uv), 0.0, 1.0);
#elif STUDIO_DEBUG_VIEW == 4
    float depthView = clamp(length(f.camPos.xyz - in.wpos) / 100.0, 0.0, 1.0);
    return float4(float3(depthView), 1.0);
#elif STUDIO_DEBUG_VIEW == 5
    return float4(sourceMaterial.base.rgb * tex1.sample(s1, in.uv).rgb, 1.0);
#elif STUDIO_DEBUG_VIEW == 6
    return float4(float3(sourceMaterial.pbr.y), 1.0);
#elif STUDIO_DEBUG_VIEW == 7
    return float4(float3(sourceMaterial.pbr.x), 1.0);
#elif STUDIO_DEBUG_VIEW == 8
    return float4(sourceMaterial.emissive.rgb, 1.0);
#elif STUDIO_DEBUG_VIEW == 9
    return float4(fract(abs(in.wpos) * .05), 1.0);
#endif
#endif
#if defined(DRAW_CALL_VIEW)
    return float4(rtsEncodeScene(in.tint.rgb), 1.0);
#endif
    MU2 m = sourceMaterial;
#if defined(MATERIAL_PALETTE)
    m.base = materials[in.material * 2];
    m.pbr.xy = materials[in.material * 2 + 1].xy;
#endif
#if defined(LODFADE)
    uint2 lp=uint2(in.pos.xy) & uint2(3);
    uint rank=((lp.x & 1u) ^ (lp.y & 1u))*8u+(lp.y & 1u)*4u+((lp.x>>1u) ^ (lp.y>>1u))*2u+(lp.y>>1u);
    float noise=(float(rank)+0.5)/16.0;
    if(in.lod.y>0.5 ? noise<in.lod.x : noise>=in.lod.x)discard_fragment();
#endif
#if defined(STUDIO_DEBUG_VIEW)
#if STUDIO_DEBUG_VIEW == 10
    float lodLight = 0.3 + 0.7 * abs(dot(normalize(in.nrm), normalize(f.camPos.xyz - in.wpos)));
    return float4(rtsEncodeScene(in.tint.rgb * lodLight), 1.0);
#endif
#endif
#if defined(OUTLINE)
#if defined(ALPHAMASK)
#if defined(VIRTUAL_ALPHA_MASK)
    if (tex15.sample(s15, in.uv).r * m.base.a < m.misc.x)
        discard_fragment();
#else
    if (tex1.sample(s1, in.uv).a * m.base.a < m.misc.x)
        discard_fragment();
#endif
#endif
    return float4(rtsEncodeScene(in.team.rgb), in.tint.a);
#else
    float edge = 0.0;
#if !defined(AIVERSE_OPAQUE_UNLIT)
    // Actor aperture: dissolve only fragments strictly closer than the actor.
    if (m.reveal.w > 0.0) {
        float3 delta = in.wpos - m.reveal.xyz;
        float depth = dot(delta, m.revealAxis.xyz);
        float radius = m.reveal.w * max(0.01, 1.0-depth*m.revealAxis.w);
        float radial = length(delta - m.revealAxis.xyz * depth);
        float coverage = (1.0-smoothstep(radius*0.48, radius, radial))*smoothstep(0.04,0.24,depth);
        uint2 ap = uint2(in.pos.xy) & uint2(3);
        uint rank = ((ap.x & 1u) ^ (ap.y & 1u))*8u+(ap.y & 1u)*4u+((ap.x>>1u) ^ (ap.y>>1u))*2u+(ap.y>>1u);
        if (coverage > (float(rank)+0.5)/16.0) discard_fragment();
    }
    if (in.draw.y > 0.0) {
        float nz = modelNoise3(in.opos * 7.0) * 0.7 + modelNoise3(in.opos * 19.0) * 0.3;
        if (nz < in.draw.y) discard_fragment();
        edge = 1.0 - smoothstep(0.0, 0.06, nz - in.draw.y);
    }
#endif
    float2 opticalUv = in.uv;
#if AIVERSE_Q >= 1 && !defined(AIVERSE_OPAQUE_UNLIT)
    if (m.uv1.y > 2.5 && m.uv1.y < 3.5 && m.eyeOptics.z > 0.0) {
        float3 on = normalize(in.nrm);
        float3 ot = normalize(in.tan.xyz - on * dot(on, in.tan.xyz));
        float3 ob = cross(on, ot) * in.tan.w;
        float3 ov = normalize(f.camPos.xyz - in.wpos);
        float3 ray = refract(-ov, on, 1.0 / clamp(m.uv1.z, 1.0, 2.0));
        float er = length(in.uv - m.eyeOptics.xy) / m.eyeOptics.z;
        float mask = 1.0 - smoothstep(0.8, 1.0, er);
        // The anterior chamber is deepest at the pupil (corneal dome over a flat iris).
        opticalUv += float2(dot(ray,ot),dot(ray,ob)) *
                     (mask * m.eyeOptics.w * (1.25 - 0.5 * min(er * er, 1.0)) / max(0.35, -dot(ray,on)));
    }
#endif
    float4 tb = tex1.sample(s1, opticalUv);
#if defined(VIRTUAL_ALPHA_MASK)
    tb.a = tex15.sample(s15, in.uv).r;
#endif
    float4 base = m.base * float4(fmod(m.misc.w,32.0f)>=16.0f?clamp(tb.rgb,float3(0.0f),float3(1.0f)):toLinear(tb.rgb), tb.a);
    if (fmod(m.misc.w,2.0) > 0.5) base *= float4(in.col.rgb, fmod(m.misc.w,8.0f) > 1.5 ? 1.0 : in.col.a);
    int teamMode = int(m.misc.y + 0.5);
    float teamW = 0.0;
    if (teamMode == 1) {
        base.rgb = mix(base.rgb, base.rgb * in.team.rgb, m.misc.z);
        teamW = m.misc.z;
    } else if (teamMode > 1) {
        float tm = 0.0, k = 1.0;
        if (teamMode == 2) { tm = tex6.sample(s6, in.uv).r; k = min(0.5 + luma(base.rgb) * 1.5, 1.0); }
        else if (teamMode == 3) { tm = 1.0 - tb.a; base.a = m.base.a; }
        else { tm = 1.0 - in.col.a; base.a = m.base.a * tb.a; k = min(0.5 + luma(base.rgb) * 1.5, 1.0); }
        teamW = clamp(tm * m.misc.z, 0.0, 1.0);
        base.rgb = mix(base.rgb, in.team.rgb * k, teamW);
    }
    // SG_COLOR
    base.rgb *= in.tint.rgb;
#if !defined(AIVERSE_OPAQUE_UNLIT)
    float eyeR = -1.0f;   // VIVID eye: distance from the iris centre in iris radii (GLSL notes)
#if AIVERSE_Q >= 1
    if (m.uv1.y > 2.5 && m.uv1.y < 3.5 && m.eyeOptics.z > 0.0) {
        float2 ed = (in.uv - m.eyeOptics.xy) / m.eyeOptics.z;
        eyeR = length(ed);
        float sclera = smoothstep(1.1f, 1.5f, eyeR);
        float ang = atan2(ed.y, ed.x);
        float vn = modelNoise3(float3(cos(ang) * 4.0f, sin(ang) * 4.0f, eyeR * 2.2f)) * 0.65f + modelNoise3(float3(cos(ang) * 11.0f, sin(ang) * 11.0f, eyeR * 5.0f)) * 0.35f;
        float fw = fwidth(vn);
        float vein = (1.0f - smoothstep(0.0f, 0.018f + fw, abs(vn - 0.5f))) * 0.018f / (0.018f + fw);
        float veinMask = sclera * smoothstep(1.3f, 2.2f, eyeR) * clamp(m.uv1.w, 0.3f, 1.0f);
        base.rgb = mix(base.rgb, base.rgb * float3(0.86f, 0.42f, 0.38f), vein * veinMask * 0.6f);
        base.rgb *= mix(float3(1.0f), float3(1.0f, 0.95f, 0.92f), sclera);
    }
#endif
    // Procedural hair-card coverage (2 strands, 4 lashes) shared by the alpha-tested draw and its fringe.
    if (m.uv1.y > 3.5 && m.uv1.y < 4.5 && m.uv1.z > 1.5) {
        float cover;
        if (m.uv1.z > 5.5) {
            // Fitted hair: the card spans 0.2425 in U. When it is narrower
            // than four pixels, let the paired fringe take over gradually.
            // The cap has its own continuous UVs below the strand tiles.
            float cardFootprint = max(fwidth(in.uv.x), 0.0001f);
            float strandArea = min(1.0f, 0.060625f / cardFootprint);
            cover = mix(strandArea, 1.0f, smoothstep(0.93f, 0.95f, in.uv.y));
        } else if (m.uv1.z > 3.5) {
            float across = in.uv.x * 210.0f, cell = floor(across), band = fract(in.uv.y * 6.0f);
            float h = fract(sin(cell * 12.9898f + floor(in.uv.y * 6.0f) * 4.1f) * 43758.5453f);
            float len = 0.35f + 0.5f * fract(h * 7.31f), t = clamp((band - 0.08f) / len, 0.0f, 1.0f);
            float x = fract(across + t * t * (h - 0.5f) * 0.8f) - 0.5f;
            float fw = max(fwidth(across), 1e-4f), halfW = 0.10f * (1.0f - 0.7f * t);
            float strand = 1.0f - smoothstep(halfW, halfW + fw, abs(x));
            cover = strand * step(0.3f, h) * step(band, 0.08f + len) * step(0.08f, band);
            cover = mix(cover, 0.25f, smoothstep(0.5f, 1.5f, fw));
        } else {
            float3 sn = normalize(in.nrm), st = normalize(in.tan.xyz);
            float3 sb = normalize(cross(sn, st) + float3(1e-6));
            float across = dot(in.opos, sb) * 650.0f, along = dot(in.opos, st) * 35.0f;
            float cell = floor(across);
            float h = fract(sin(cell * 12.9898f + floor(along + fract(sin(cell) * 43.7f) * 3.0f) * 78.233f) * 43758.5453f);
            float fw = max(fwidth(across), 1e-4f);
            float strand = 1.0f - smoothstep(0.35f, 0.35f + fw, abs(fract(across) - 0.5f));
            cover = mix(strand * step(0.22f, h), 0.3f, smoothstep(0.35f, 1.0f, fw));
        }
        base.a *= cover;
    }
#if defined(ALPHAMASK)
    if (base.a < m.misc.x) discard_fragment();
    base.a = 1.0;
#else
    if (m.misc.x < 0.0) {   // hair-card fringe (GLSL notes)
        float cut = -m.misc.x;
        if (base.a >= cut) discard_fragment();
        base.a = smoothstep(0.0f, 1.0f, base.a / cut);
    }
#endif
#endif
    float3 n = normalize(in.nrm);
    if (!frontFacing) n = -n;
    float3 shadowNormal = n;
#if defined(NORMALMAP) && AIVERSE_Q >= 1
    {
        float3 t = normalize(in.tan.xyz - n * dot(n, in.tan.xyz));
        float3 b = cross(n, t) * in.tan.w;
        float2 dx = dfdx(in.uv), dy = dfdy(in.uv), size = float2(tex3.get_width(), tex3.get_height());
        float footprint2 = max(dot(dx * size, dx * size), dot(dy * size, dy * size));
        float normalFilter = 1.0 + 3.0 * clamp((footprint2 - 1.0) / 3.0, 0.0, 1.0);
        float3 tn = tex3.sample(s3, in.uv, gradient2d(dx * normalFilter, dy * normalFilter)).xyz * 2.0 - 1.0;
        if(fmod(m.misc.w,64.0f)>=32.0f)tn.z=sqrt(max(0.0f,1.0f-dot(tn.xy,tn.xy)));
        tn.xy *= m.pbr.z;
        n = normalize(t * tn.x + b * tn.y + n * tn.z);
    }
#endif
#if !defined(AIVERSE_OPAQUE_UNLIT)
    if (m.eyeOptics.z == -2.0 && m.eyeOptics.w == -2.0 && m.eyeOptics.x > 0.0) {   // seasonal snow coat (GLSL twin)
        float green = sqrt(max(base.g, 0.0));
        float snowMask = smoothstep(0.04, 0.69, n.y + green * 0.62 - 0.23);
#if defined(ALPHAMASK)
        snowMask = max(snowMask, 0.68 * smoothstep(0.045, 0.27, green));
#endif
        float wind = 0.5 + 0.24 * sin(0.91 * in.wpos.x + 0.54 * in.wpos.z) + 0.16 * sin(in.wpos.z * 2.31 - in.wpos.x * 1.6);
        float crystals = modelNoise3(in.wpos * 1.73);
        float deposit = m.eyeOptics.x + 0.29 * (wind - 0.5) + 0.42 * (crystals - 0.5);
        float coat = smoothstep(0.02, 0.81, deposit) * smoothstep(0.0, 0.16, m.eyeOptics.x);
        float3 powder = toLinear(clamp(float3(0.754, 0.848, 0.926) * (0.88 + 0.21 * crystals + 0.13 * green), 0.0, 1.0));
        base.rgb = mix(base.rgb, powder, clamp(snowMask * coat * m.eyeOptics.y, 0.0, 1.0));
    }
#endif
)" R"(    float metallic = m.pbr.x, rough = m.pbr.y, ao = 1.0;
    float3 emis = m.emissive.rgb;
#if AIVERSE_Q >= 1
    float4 mr = tex2.sample(s2, in.uv);
    rough *= mr.g;
    metallic *= mr.b;
    float3 emissiveSample=tex5.sample(s5,in.uv).rgb;
    emis *= fmod(m.misc.w,16.0f)>=8.0f?max(emissiveSample,float3(0.0f)):toLinear(emissiveSample);
#endif
#if AIVERSE_Q >= 2
    ao = mix(1.0, tex4.sample(s4, in.uv).r, m.pbr.w);
#endif
    // SG_SURFACE
#if defined(LUMAWEAVE_SURFACE)
    // World-space signed normal.xyz and physically bounded roughness.w.
    // Input has passed the same AlphaMask, normal map and PBR processing
    // as the visible model, without applying any existing direct/indirect GI.
    if(m.uv1.y > 0.5 && m.uv1.y < 1.5) discard_fragment(); // unlit only; VIVID skin/eye/hair stay
    return float4(normalize(n),clamp(rough,0.045f,1.0f));
#endif
#if defined(LUMAWEAVE_MATERIAL)
    // Real linear material receiver for external direct lighting. The
    // compute result is multiplied by the physically correct diffuse color.
    if(m.uv1.y > 0.5 && m.uv1.y < 1.5) discard_fragment(); // unlit only; VIVID skin/eye/hair stay
    return float4(clamp(base.rgb,float3(0.0),float3(1.0)),clamp(metallic,0.0f,1.0f));
#endif
    // Unlit still uses graph outputs, fixed shading and the common colour finish.
    float3 col;
#if defined(AIVERSE_OPAQUE_UNLIT)
    col = base.rgb;
#else
    if (m.uv1.y > 0.5 && m.uv1.y < 1.5) {
        col = m.light.w > 0.5 ? base.rgb * (m.uv1.z + m.uv1.w * clamp(dot(normalize(in.nrm), m.light.xyz), 0.0, 1.0)) : base.rgb;
    } else {
    ao *= fmod(m.misc.w,8.0f) > 1.5 ? (fmod(m.misc.w,8.0f) > 3.5 && !frontFacing ? in.col.r : in.col.a) : 1.0;   // +4: back-face AO in red
    if (eyeR > 0.0f) ao *= mix(1.0f, 0.6f, smoothstep(1.4f, 2.4f, eyeR));
    rough = clamp(rough, 0.045, 1.0);
    // Specular anti-aliasing (Kaplanyan & Hoffman 2016), as in the GLSL path.
    { float3 dnx = dfdx(n), dny = dfdy(n);
      float a2 = rough*rough*rough*rough + min(0.5f*(dot(dnx,dnx)+dot(dny,dny)), 0.18f);
      rough = sqrt(sqrt(clamp(a2, 0.0f, 1.0f))); }
    metallic = clamp(metallic, 0.0, 1.0);

    float3 L = normalize(f.sunDir.xyz);
    float3 V = normalize(f.camPos.xyz - in.wpos);
    float ndl = max(dot(n, L), 0.0);
    float ndv = max(dot(n, V), 1e-4);
    // Optional thin diffuse sheet: split incident diffuse energy between
)";
inline const char* kModelMSLPart2 =
    R"(    // reflection and opposite-hemisphere transmission. No emissive shortcut.
    float thin = m.uv1.y > 0.5 ? 0.0 : clamp(floor(m.light.w)/255.0f,0.0f,1.0f)*(1.0f-metallic);
    float sssDepth = fract(m.light.w);
    float backNdl = max(-dot(n,L),0.0);
    if(thin>0.0 && dot(shadowNormal,L)<0.0) shadowNormal=-shadowNormal;
    bool vividWrap = m.uv1.y > 1.5 && m.uv1.y < 4.5;   // GLSL notes
    float sh = ((ndl > 0.0 || thin*backNdl>0.0 || vividWrap) && in.draw.x > 0.5) ? min(shadowCascadeAt(f, in.wpos, shadowNormal, in.pos.xy, tex0, s0, m.emissive.w, tex24, false, thin > 0.0f), terrainShadow(f, tex10, s10, in.wpos)) : 1.0;
    sh *= cloudShade(lu, in.wpos);
    float3 sun = rtsDecodeScene(f.sunColor.rgb) * f.sunDir.w;
    float3 sky = rtsDecodeScene(f.skyColor.rgb), ground = rtsDecodeScene(f.groundColor.rgb);
    float3 dd,ds;float ambientVisibility;dynLight(lu,tex9,s9,in.wpos,n,V,rough,dd,ds,ambientVisibility,ao);
    sky*=ambientVisibility;ground*=ambientVisibility;
    float3 amb = mix(ground, sky, n.y * 0.5 + 0.5);
#if defined(AIVERSE_MODEL_ENVIRONMENT)
    amb=environmentBand(tex13,s13,environment,n,4.0f)*ambientVisibility;
#endif
    float giOcc = 1.0;
    int giMode = 0;
#if defined(PROBES)
    if (gi.gi[0].w > 0.5) {
        float3 pa = gi.gi[1].w * max(in.gia + in.gibx * n.x + in.giby * n.y + in.gibz * n.z, float3(0.0));
        giOcc = clamp(luma(pa) / max(luma(amb), 1e-4), 0.0, 1.0);
        amb = pa;
    }
#endif
#if defined(LIGHTMAP)
    float4 lmS = tex7.sample(s7, in.uv2);
    float3 lm = lmS.rgb * lmS.a * gi.gi[1].w;
    giMode = int(gi.gi[2].w + 0.5);
    float3 bakedDir = float3(0.0);
    float bakedWeight = 0.0;
    if (giMode == 2 || gi.gi[0].w > 0.5) {
        float4 aux = tex8.sample(s8, in.uv2);
        if (giMode == 2) sh = min(sh, aux.r);
        if (gi.gi[0].w > 0.5) {
            float3 moment = (aux.gba * 255.0 - 128.0) / 127.0;
            bakedWeight = min(length(moment), 1.0);
            bakedDir = moment / max(length(moment), 0.0001);
            float ratio = (1.0 + dot(n,bakedDir)) / max(1.0 + dot(shadowNormal,bakedDir), 0.25);
            lm *= mix(1.0, clamp(ratio,0.0,2.0), bakedWeight);
        }
    }
    giOcc = clamp(luma(lm) / max(luma(amb), 1e-4), 0.0, 1.0);
    amb = lm;
#endif
    float3 diff = base.rgb * (1.0 - metallic);
    float3 F0 = mix(float3(0.04), base.rgb, metallic);
    bool vividSkin = m.uv1.y > 1.5 && m.uv1.y < 2.5, vividHairModel = m.uv1.y > 3.5 && m.uv1.y < 4.5;
    float vividSpec = m.uv1.y > 3.5 && m.uv1.y < 5.5 ? (m.uv1.y > 4.5 ? 0.45 : 0.25) : (vividSkin ? 0.35 : 1.0);
    F0 *= vividSpec;
    if (vividSkin) F0 = float3(0.028);
    float3 H = normalize(L + V);
    float ndh = max(dot(n, H), 0.0);
#if AIVERSE_Q == 0
    float a2 = rough * rough * rough * rough;
    float e = clamp(2.0 / a2 - 2.0, 1.0, 512.0);
    float3 spec = F0 * pow(ndh, e) * (e + 8.0) * 0.125 * ndl;
    float3 ambSpec = F0 * amb * (1.0 - rough) * 0.5;
#else
    float a = rough * rough, a2 = a * a;
    float d = ndh * ndh * (a2 - 1.0) + 1.0;
    float D = a2 / (3.14159265 * d * d);
    float k = (rough + 1.0) * (rough + 1.0) * 0.125;
    float vis = 0.25 / ((ndl * (1.0 - k) + k) * (ndv * (1.0 - k) + k));
    float3 F = F0 + (1.0 - F0) * pow(1.0 - max(dot(L, H), 0.0), 5.0);
    float3 spec = D * vis * F * ndl * 3.14159265;
    float4 c0 = float4(-1.0, -0.0275, -0.572, 0.022), c1 = float4(1.0, 0.0425, 1.04, -0.04);
    float envRough = vividSkin ? max(rough, 0.65) : rough;   // VIVID skin: blurred sheen (GLSL note)
    float4 r = envRough * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * ndv)) * r.x + r.y;
    float2 AB = float2(-1.04, 1.04) * a004 + r.zw;
    float3 R = reflect(-V, n);
    float3 env = mix(mix(ground, sky, clamp(R.y * 0.5 + 0.5, 0.0, 1.0)), amb, envRough);
#if defined(AIVERSE_MODEL_ENVIRONMENT)
    // GGX prefilter bands use perceptual roughness (0, 1/3, 2/3, 1).
    float band=clamp(envRough,0.0f,1.0f)*3.0f,lo=floor(band);
    env=mix(environmentBand(tex13,s13,environment,R,lo),environmentBand(tex13,s13,environment,R,min(lo+1.0f,3.0f)),fract(band))*ambientVisibility;
    AB=environmentBrdf(tex13,s13,ndv,envRough,AB);
#endif
#if defined(AIVERSE_REFLECTION_PROBES) && !defined(AIVERSE_ICB_PBR)
    // Local box-projected probe (ReflectionProbes.h) replaces the environment where it covers the pixel.
    float probeTotal;
    float3 probeSpec = reflectionProbeSpecular(f, reflectionProbeAtlas, in.wpos, R, envRough, probeTotal);
    if (probeTotal > 0.0) {
        // GLSL twin: probe specular normalized by the local diffuse light, never brightened.
        float probeN; float3 probeDiffuse = reflectionProbeSpecular(f, reflectionProbeAtlas, in.wpos, n, 1.0, probeN);
        float3 hereE = amb + dd + sun * ndl * sh;
#if defined(DYNAMIC_GI)
        hereE += dynamicGiAt(DYNAMIC_GI_TEXTURE,dgi,in.wpos,n);
#endif
        probeSpec *= clamp(luma(hereE) / max(luma(probeDiffuse), 1e-4), 0.0, 1.0);
        env = mix(env, probeSpec, probeTotal);
    }
#endif
    float3 ambSpec = env * (F0 * AB.x + AB.y);
#endif
#if defined(LIGHTMAP)
    if (bakedWeight > 0.01) {
        float3 hBaked = bakedDir + V;
        float nh = max(dot(n,hBaked) / max(length(hBaked),0.0001),0.0);
        float gloss = 1.0 - rough;
        ambSpec += F0 * lm * (bakedWeight * gloss * max(dot(n,bakedDir),0.0)
            * pow(min(nh,1.0), 2.0 + 126.0*gloss*gloss));
    }
#endif
    float3 direct = sun * ndl * sh;
    if(thin>0.0) direct = sun * ((1.0-thin)*ndl+thin*backNdl) * sh;
#if defined(LIGHTMAP)
    if (giMode == 3) { amb = max(lm - sun * ndl * (1.0 - sh), min(lm, gi.gi[3].rgb)); direct = float3(0.0); }
#endif
#if defined(AIVERSE_REFLECTION_PROBES) && !defined(AIVERSE_ICB_PBR) && AIVERSE_Q > 0
    ambSpec *= probeTotal > 0.0 ? mix(giOcc, 1.0, probeTotal) : giOcc;   // the probe saw its occluders
#else
    ambSpec *= giOcc;
#endif
    col = diff * (amb * ao + direct) + sun * spec * sh + ambSpec * ao;
#if defined(DYNAMIC_GI)
    col += diff * dynamicGiAt(DYNAMIC_GI_TEXTURE,dgi,in.wpos,n) * ao;
#endif
    if (m.uv1.z > 0.0 && m.uv1.y < 0.5) {
        float wrap = clamp(m.uv1.w, 0.0f, 1.0f);
        float wrapped = max((dot(n, L) + wrap) / (1.0f + wrap), 0.0f);
        float back = pow(max(dot(-n, L), 0.0f), mix(8.0f, 2.0f, wrap));
        float transmission = 1.0f;
        if (sssDepth > 0.0f) {
            transmission = 0.0f;
            if (back > 0.0f && in.draw.x > 0.5f && f.quality.y > 0.5f) {
                float4 lp = f.lightViewProj * float4(in.wpos, 1.0f);
                float3 p = lp.xyz / lp.w;
                float2 uv = p.xy * 0.5f + 0.5f;
                if (f.shadow.x > 0.5f) uv.y = 1.0f - uv.y;
                float d = p.z * f.shadow.y + f.shadow.z;
                if (uv.x > 0.0f && uv.x < 1.0f && uv.y > 0.0f && uv.y < 1.0f && d > 0.0f && d < 1.0f) {
                    float entry = sunDepth(tex0, uv);
                    float depthPerWorld = length(float3(f.lightViewProj[0].z, f.lightViewProj[1].z, f.lightViewProj[2].z)) * f.shadow.y;
                    float path = (d - entry) / max(depthPerWorld, 1e-6f);
                    if (entry < 0.9999f && path > 0.0001f && path < sssDepth)
                        transmission = exp(-3.0f * path / sssDepth);
                }
            }
        }
        float scatter = (max(wrapped - ndl, 0.0f) * sh + back * wrap * 0.5f * transmission) * m.uv1.z;
        col += diff * m.light.rgb * sun * scatter * ao;
    }
#if AIVERSE_HDR && AIVERSE_Q > 0
    if (f.trace2.w > 1.5 && m.uv1.y < 0.5 && rough < 0.8) {
        float3 ng = dot(shadowNormal, n) < 0.0f ? -shadowNormal : shadowNormal;
        float3 nt = normalize(mix(ng, n, 0.35f));
        float roughT = max(rough, min(2.0f * length(n - nt), 0.6f));
        float hit; float3 reflected = ssrTrace(f, tex11, s11, tex12, s12, in.wpos + n * 0.02f, nt, V, roughT, hit);
        hit *= 1.0f - smoothstep(0.45f, 0.8f, rough);
        col += (reflected * (F0 * AB.x + AB.y) - ambSpec) * ao * hit;
    }
#endif
    if (m.uv1.y < 1.5) col += amb * ao * base.rgb * pow(1.0 - ndv, 3.0) * 0.25;   // not on VIVID humans (GLSL note)
    { col += diff * dd + (F0 + 0.15 * vividSpec * (1.0 - rough) * (1.0 - metallic)) * ds * (vividHairModel ? 0.35 : 1.0); }
    // VIVID opt-in human BRDF lobes, matched to GLSL numerically.
    if (vividSkin) {   // human skin (GLSL notes: legacy wrap or the SUBSURFACE permutation)
        float scatter = clamp(m.uv1.z, 0.0, 1.0);
        float wrapN = clamp((dot(n, L) + 0.45 * scatter) / (1.0 + 0.45 * scatter), 0.0, 1.0);
        float transmitted = pow(max(dot(-n, L), 0.0), 3.0);
        col += sun * sh * (base.rgb * max(wrapN - ndl, 0.0) * scatter * 0.65
                         + base.rgb * float3(0.65, 0.19, 0.12) * transmitted * scatter * 0.12);
#if AIVERSE_Q >= 1
        float aS = max(rough * 0.55f, 0.03f); aS *= aS; float a2S = aS * aS, dS = ndh * ndh * (a2S - 1.0f) + 1.0f;
        col += sun * sh * (a2S / (3.14159265f * dS * dS)) * vis * F * ndl * 3.14159265f * (0.15f + 0.35f * clamp(m.uv1.w, 0.0f, 1.0f));
#else
        col += sun * spec * sh * clamp(m.uv1.w, 0.0, 1.0) * 0.12;
#endif
    } else if (m.uv1.y > 2.5 && m.uv1.y < 3.5) {
        float tear = clamp(m.uv1.w, 0.0, 1.0);
        float cornealIor = clamp(m.uv1.z, 1.0, 2.0);
        float iorF0 = pow((cornealIor - 1.0) / (cornealIor + 1.0), 2.0);
        // Matched GLSL dielectric Fresnel; no platform-specific extra lobe.
        float coatFresnel = iorF0 + (1.0 - iorF0) * pow(1.0 - clamp(ndv, 0.0, 1.0), 5.0);
        float cornealGlint = pow(max(ndh, 0.0), 96.0) * (1.0 - rough);
        col += sun * sh * float3(cornealGlint) *
               (0.15 + 0.68 * tear) * (0.25 + 4.0 * coatFresnel);
        if (m.eyeOptics.z > 0.0) {
            // A smooth wet dielectric coat over a diffuse iris, not a broad
            // specular lobe added to the existing PBR lobe twice.
            // Add pixel variance to the wet film before normalizing its lobe.
            // Beyond the limbus the uneven conjunctiva spreads the tear
            // reflection. A wider normalized lobe avoids a second hard glint.
            // eyeR stays negative on the low quality path.
            float conjunctiva = smoothstep(0.68, 1.10, eyeR);
            float filmPower = mix(105.0, 820.0, tear) * mix(1.0, 0.18, rough);
            filmPower *= mix(1.0 + 0.9 * tear, 0.12, conjunctiva);
            float footprint = max(length(dfdx(n)), length(dfdy(n)));
            float exponent = 1.0 / (1.0 / filmPower + footprint * footprint * 0.25);
            float glint = pow(ndh, exponent) * (exponent + 8.0) * 0.125 * ndl;
            float3 coatDs = float3(0.0);
#if AIVERSE_Q >= 1
            // Reflect actual finite lights. dynLight's ds also contains broad
            // grid/environment energy and must not be promoted to a corneal glint.
            for (int i=0;i<8;++i) {
                if(i>=int(lu.info.x))break;
                float3 delta=lu.pos[i].xyz-in.wpos;
                float distance2=dot(delta,delta);
                float3 eyeL=delta*rsqrt(max(distance2,1e-6));
                float attenuation=clamp(1.0-distance2/max(lu.pos[i].w*lu.pos[i].w,1e-6),0.0,1.0);
                attenuation*=attenuation;
                if(lu.spot[i].w>-1.5) {
                    float cone=smoothstep(lu.spot[i].w,lu.col[i].w,dot(-eyeL,lu.spot[i].xyz));
                    attenuation*=cone*cone;
                }
                float halfLength2=max(dot(eyeL+V,eyeL+V),1e-6);
                float lobe=pow(clamp(dot(n,eyeL+V)/sqrt(halfLength2),0.0,1.0),exponent);
                coatDs+=lu.col[i].rgb*(attenuation*lobe*(exponent+8.0)*0.125*max(dot(n,eyeL),0.0));
            }
#endif
            float3 coatEnv = mix(ground, sky, clamp(reflect(-V,n).y * 0.5 + 0.5, 0.0, 1.0));
#if AIVERSE_Q >= 1
            coatEnv = mix(env, coatEnv, 0.25f);
#endif
            float3 caustic = float3(0.0f);   // corneal caustic on the iris away from the light (GLSL notes)
            if (eyeR >= 0.0f && eyeR < 1.0f) {
                float3 on = normalize(in.nrm);
                float3 ot = normalize(in.tan.xyz - on * dot(on, in.tan.xyz)), ob = cross(on, ot) * in.tan.w;
                float2 ed = (in.uv - m.eyeOptics.xy) / m.eyeOptics.z;
                float3 Lk; float3 Ck = keyLight(lu, tex9, in.wpos, on, Lk);
                float2 ls = float2(dot(L, ot), dot(L, ob)), lk = float2(dot(Lk, ot), dot(Lk, ob));
                float iris = (1.0f - smoothstep(0.75f, 1.0f, eyeR)) * smoothstep(0.15f, 0.4f, eyeR);
                caustic = (sun * sh * clamp(-dot(ls, ed), 0.0f, 1.0f) * max(dot(on, L), 0.0f) +
                           Ck * clamp(-dot(lk, ed), 0.0f, 1.0f) * max(dot(on, Lk), 0.0f)) * iris * 1.4f;
            }
            // Suppress the broad direct reflection where conjunctival
            // microfolds mask the light. Retain the room reflection.
            float filmVisibility = 1.0 - 0.74 * conjunctiva;
            col = base.rgb * (amb * ao + direct + dd + caustic) * (1.0 - coatFresnel)
                + (sun * sh * glint + coatDs) * coatFresnel * filmVisibility
                + coatEnv * coatFresnel * ao;   // finite lights already contributed to coatDs
        }
    } else if (vividHairModel) {   // hair: same lobes as GLSL
        float3 strandT = normalize(in.tan.xyz);
        float width = clamp(m.uv1.w, 0.0f, 1.0f);
        float hairStrength = clamp(m.uv1.z - 2.0f * floor(m.uv1.z * 0.5f), 0.0f, 1.0f);
        if (m.uv1.z > 5.5) {
            // Preserve the atlas's longitudinal pigment variation in the
            // reflection, too. Otherwise an entire ribbon glints uniformly.
            float fiberLight = smoothstep(0.12f, 0.62f, tb.r);
            hairStrength *= 0.42 + 0.58 * fiberLight;
        }
        float3 Lk; float3 Ck = keyLight(lu, tex9, in.wpos, n, Lk);
        col += diff * (sun * sh * (vividHairDiffuse(strandT, n, L) - ndl) + Ck * (vividHairDiffuse(strandT, n, Lk) - max(dot(n, Lk), 0.0f)));
        col += (sun * sh * vividHair(strandT, n, L, V, base.rgb, width) + Ck * vividHair(strandT, n, Lk, V, base.rgb, width)) * hairStrength;
        col = max(col, float3(0.0f));
    } else if (m.uv1.y > 4.5 && m.uv1.y < 5.5) { // cloth: same Charlie sheen as GLSL
        float sheenRough = clamp(m.uv1.w, 0.07, 1.0);
        float invA = 1.0 / (sheenRough * sheenRough);
        float sin2h = max(1.0 - ndh * ndh, 0.0078125);
        float sheenD = (2.0 + invA) * pow(sin2h, invA * 0.5) / 6.2831853;
        float sheenV = 1.0 / (4.0 * (ndl + ndv - ndl * ndv) + 1e-4);
        float3 sheenColor = mix(base.rgb, float3(1.0), 0.35) * clamp(m.uv1.z, 0.0, 1.0);
        col += sun * sh * sheenColor * (sheenD * sheenV * ndl * 3.14159265);
        float ndvGeo = clamp(abs(dot(normalize(in.nrm), V)), 0.0, 1.0);
        col += amb * ao * sheenColor * pow(1.0 - ndvGeo, 4.0) * 0.25;
    }
    } // lit material
#endif
    uint flashRGB = uint(max(in.lod.w - 1.0, 0.0));
    float3 flashColor = in.lod.w > 0.0 ? float3((flashRGB >> 16u) & 255u, (flashRGB >> 8u) & 255u, flashRGB & 255u) / 255.0 : float3(1.0, 0.85, 0.7);
    col += emis * (1.0 + lu.info.w) + in.team.a * flashColor + edge * float3(1.0, 0.45, 0.12) * 3.0 + in.team.rgb * (in.draw.w * teamW);
    float dist = length(f.camPos.xyz - in.wpos);
    col = mix(col, rtsDecodeScene(f.fog.rgb), 1.0 - exp(-dist * f.fog.w));
    col = rtsToneScene(col, f.skyColor.w > 0.5);
    return float4(AIVERSE_HDR != 0 ? col : (f.groundColor.w > 1.5 ? toSrgb(col) : sqrt(col)), base.a * in.tint.a);
#endif
}
)";
inline const std::string& modelMslText() {
    static const std::string text = std::string(kModelMSLPart0) + kModelMSLPart1 + kModelMSLPart2;
    return text;
}
inline const char* kModelMSL = modelMslText().c_str();

inline const char* kModelShadowMSL =
    AIVERSE_MSL_MODEL_BLOCKS AIVERSE_MSL_MODEL_VERTEX
    R"(
struct VOut { float4 pos [[position]]; float2 uv; float3 wpos; float3 opos; float3 nrm; float4 col; float4 lod [[flat]]; };
vertex VOut vs_main(VERTEX_ARGS) {
    Inst I = INSTANCE;
    Deformed d = deform(in, vid, I SKIN_PASS BAKED_PASS MORPH_PASS);
    // SG_VERTEX
    VOut o;
    o.uv = uvTransform(m, in.uv);
    o.lod=I.lod; o.wpos=(I.model*d.p).xyz; o.opos=d.p.xyz; o.col=in.col;
    float3 c0=I.model[0].xyz,c1=I.model[1].xyz,c2=I.model[2].xyz;
    o.nrm=float3x3(cross(c1,c2),cross(c2,c0),cross(c0,c1))*d.n*(dot(c0,cross(c1,c2))<0.0?-1.0:1.0);
    o.pos = f.lightViewProj * (I.model * d.p);
    return o;
}
#if defined(ALPHAMASK) || defined(LODFADE)
fragment void fs_main(VOut in [[stage_in]], constant MU2& m [[buffer(3)]], constant U1& f [[buffer(2)]],
                      texture2d<float> tex1 [[texture(1)]], sampler s1 [[sampler(1)]]
#if defined(VIRTUAL_ALPHA_MASK)
                      , texture2d<float> tex15 [[texture(15)]],
                        sampler s15 [[sampler(15)]]
#endif
                      ) {
#if defined(LODFADE)
    uint2 lp=uint2(in.pos.xy) & uint2(3);
    uint rank=((lp.x & 1u) ^ (lp.y & 1u))*8u+(lp.y & 1u)*4u+((lp.x>>1u) ^ (lp.y>>1u))*2u+(lp.y>>1u);
    float noise=(float(rank)+0.5)/16.0;
    if(in.lod.y>0.5 ? noise<in.lod.x : noise>=in.lod.x)discard_fragment();
#endif
#if defined(ALPHAMASK)
    float4 base = m.base * tex1.sample(s1, in.uv);
#if defined(VIRTUAL_ALPHA_MASK)
    base.a = m.base.a * tex15.sample(s15, in.uv).r;
#endif
    // SG_COLOR
    if (base.a < m.misc.x) discard_fragment();
#endif
}
#endif
)";

#endif

} // namespace aiverse::render::shaders
