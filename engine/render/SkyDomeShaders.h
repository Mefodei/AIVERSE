// Gradient sky dome (Renderer3D::drawSkyDome): one full-screen triangle drawn first in the main pass, behind all
// geometry, instead of the flat clear colour. The view ray comes from the inverse view-projection; the colour runs
// from the fog colour at the horizon to the zenith colour, plus two additive sun glow lobes and an optional disc.
// Colours arrive as display values (like Lighting::fogColor) and go through the scene colour contract
// (rtsDecodeScene -> rtsToneScene -> rtsEncodeScene), so the horizon matches fully fogged geometry exactly.
// U0: mat4 inv (inverse view-projection); vec4 cam (xyz eye, w clip depth to unproject);
//     vec4 sun (xyz towards the sun, w tonemap); vec4 horizon (rgb fog colour, w zenith height);
//     vec4 zenith (rgb, w disc 0/1); vec4 glow (rgb, w intensity)
#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "WebShaderSource.h"

namespace aiverse::render::sky_dome {

AIVERSE_WEB_CONSTEXPR_SHADER_SOURCE(kVertex,
    R"(
layout(location = 0) in vec2 a_pos;
out vec2 v_ndc;
void main() {
    v_ndc = a_pos;
    gl_Position = vec4(a_pos, 0.0, 1.0);
}
)");

AIVERSE_WEB_CONSTEXPR_SHADER_SOURCE(kFragment,
    R"(
layout(std140) uniform U0 { mat4 u_inv; vec4 u_cam; vec4 u_sun; vec4 u_horizon; vec4 u_zenith; vec4 u_glow; };
in vec2 v_ndc;
out vec4 o_color;
void main() {
    vec4 w = u_inv * vec4(v_ndc, u_cam.w, 1.0);
    vec3 d = normalize(w.xyz / w.w - u_cam.xyz);
    float s = max(dot(d, u_sun.xyz), 0.0);
    vec3 c = mix(rtsDecodeScene(u_horizon.rgb), rtsDecodeScene(u_zenith.rgb), smoothstep(0.0, u_horizon.w, d.y));
    c += rtsDecodeScene(u_glow.rgb) * (u_glow.w * (0.39 * pow(s, 52.0) + 0.69 * pow(s, 1200.0)));
    if (u_zenith.w > 0.5) c = mix(c, rtsDecodeScene(vec3(1.0, 0.998, 0.908)), smoothstep(0.999847, 0.999896, s) * min(u_glow.w, 1.0));
    o_color = vec4(rtsEncodeScene(rtsToneScene(c, u_sun.w > 0.5)), 1.0);
}
)");

inline constexpr const char* kMetal = AIVERSE_MSL_SOURCE(R"(
struct VIn { float2 pos [[attribute(0)]]; };
struct VOut { float4 position [[position]]; float2 ndc; };
struct U0 { float4x4 inv; float4 cam; float4 sun; float4 horizon; float4 zenith; float4 glow; };
vertex VOut vs_main(VIn in [[stage_in]]) {
    VOut out;
    out.position = float4(in.pos, 0.0, 1.0);
    out.ndc = in.pos;
    return out;
}
fragment float4 fs_main(VOut in [[stage_in]], constant U0& u [[buffer(1)]]) {
    float4 w = u.inv * float4(in.ndc, u.cam.w, 1.0);
    float3 d = normalize(w.xyz / w.w - u.cam.xyz);
    float s = max(dot(d, u.sun.xyz), 0.0);
    float3 c = mix(rtsDecodeScene(u.horizon.rgb), rtsDecodeScene(u.zenith.rgb), smoothstep(0.0, u.horizon.w, d.y));
    c += rtsDecodeScene(u.glow.rgb) * (u.glow.w * (0.39 * pow(s, 52.0) + 0.69 * pow(s, 1200.0)));
    if (u.zenith.w > 0.5) c = mix(c, rtsDecodeScene(float3(1.0, 0.998, 0.908)), smoothstep(0.999847, 0.999896, s) * min(u.glow.w, 1.0));
    return float4(rtsEncodeScene(rtsToneScene(c, u.sun.w > 0.5)), 1.0);
}
)");
} // namespace aiverse::render::sky_dome
