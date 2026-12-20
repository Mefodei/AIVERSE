#pragma once
#include "engine/game/GameData.h"
#include "engine/render/Model.h"

namespace aiverse::game {
inline render::mat4 modelPlacement(const UnitType& t,const Json& v,const render::Model& m,bool isShape){
    using namespace render;
    constexpr float kDeg=3.14159265358979f/180.f;
    auto num=[](const Json& j,float fallback){return j.isNumber()?float(j.toDouble(fallback)):fallback;};
    auto vec3=[&](const Json& j,float3 def){
        return j.size()>=3?float3{num(j[0],def.x),num(j[1],def.y),num(j[2],def.z)}:def;
    };
    const auto fwd=v.getStr("forward",isShape?"+x":"+z");
    float yaw = fwd == "+z" ? 90 * kDeg : fwd == "-z" ? -90 * kDeg : fwd == "-x" ? 180 * kDeg : 0;
    yaw += num(v["yaw"], 0) * kDeg;
    const float3 mn = m.boundsMin, mx = m.boundsMax, ext = mx - mn;
    mat4 center;
    if (!isShape && v.getBool("center", true)) center = mat4::translate({-(mn.x + mx.x) * 0.5f, -mn.y, -(mn.z + mx.z) * 0.5f});
    float fit = 1;
    const bool sideways = std::fabs(std::sin(yaw)) > 0.7f;
    if (v.has("height") && ext.y > 1e-5f) fit = num(v["height"], 1) / ext.y;
    else if (!isShape && t.structure && v.getBool("fit", true)) {
        const float ex = sideways ? ext.z : ext.x, ez = sideways ? ext.x : ext.z;
        if (ex > 1e-5f && ez > 1e-5f) fit = std::min(float(t.footprintW) / ex, float(t.footprintH) / ez);
    }
    return mat4::translate(vec3(v["offset"], {0, 0, 0})) * mat4::scale({fit, fit, fit}) * mat4::rotateY(yaw) * center;
}
} // namespace aiverse::game
