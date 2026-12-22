#include "engine/render/SunShadowCascadeSettings.h"
#include "engine/render/SunShadowFit.h"
#include <iostream>
#include <stdexcept>

using aiverse::Json;
using aiverse::render::parseSunShadowCascadeSettings;
static void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
int main() {
    try {
        using namespace aiverse::render;
        SunShadowFit fit{{-.12f,-.02f,-.12f},{.12f,.02f,.12f}};
        SunShadowFit aerial;
        const float3 light{1,.2f,.3f};
        require(aerial.setSurvey({}, {0,-.2f,1},light,2100.f),"survey receiver");
        const auto level=aerial;
        require(aerial.setSurvey({}, {0,-.8f,.3f},light,2100.f) &&
                length(level.lo-aerial.lo)<.001f && length(level.hi-aerial.hi)<.001f &&
                aerial.lo.z < -2100.f && aerial.hi.z > 3100.f,"survey drift on pitch");
        require(!aerial.setSurvey({}, {0,-1,0},light,1.f) &&
                !aerial.setSurvey({}, {1,0,0},{},1.f) && aerial.lo.x==level.lo.x,
                "invalid survey changed fit");
        const auto pose=mat4::translate({1,0,-2})*mat4::rotateZ(.35f);
        require(fit.includeCaster({-2,0,-2},{2,3,2},pose),"caster rejected");
        require(fit.lo.x<-1.8f && fit.hi.x>2.8f && fit.hi.y>3.4f &&
                fit.lo.z<=-4 && fit.hi.z>=.12f,"tilted bounds or receiver clipped");
        fit.sunward=40000.f;
        require(fit.validDepth(),"distant terrain excluded");
        fit.sunward=40001.f;
        require(!fit.validDepth(),"unbounded depth");
        const auto old=fit;
        require(!fit.includeCaster({1,1,1},{0,0,0},pose) &&
                fit.lo.x==old.lo.x && fit.hi.y==old.hi.y,"invalid bounds mutated fit");
        require(std::abs(SunShadowFit::inspectionNear(.617f,.02f)-.012f)<1e-6f &&
                std::abs(SunShadowFit::inspectionNear(.02f,.005f)-.003f)<1e-6f &&
                std::abs(SunShadowFit::inspectionNear(.01f,.02f)-.006f)<1e-6f,
                "inspection near plane must respect foreground clearance and radius");
        for (float units : {1.f,128.f}) {
            const double n = SunShadowFit::inspectionNear(.02f*units,.02f*units);
            const double z = 6000.*units, f = 8192.*units;
            // Perspective depth difference from the far plane in D24 steps.
            const double steps = 16777215. * n * (f-z) / ((f-n)*z);
            require(steps > 8. && steps < 10., "inspection D24 far depth separation");
        }
        const auto empty = parseSunShadowCascadeSettings(Json{});
        require(empty.radius == 0 && empty.size == 4096 && empty.refresh == 1, "legacy defaults");
        const auto project = Json::parse(R"({"sunShadowCascade":450,"sunShadowCascadeSize":8192,"sunShadowCascadeRefresh":4})");
        const auto original = parseSunShadowCascadeSettings(project);
        require(original.radius == 450 && original.size == 8192 && original.refresh == 4, "project values");
        const auto map = parseSunShadowCascadeSettings(project, Json::parse(R"({"sunShadowCascade":0,"sunShadowCascadeRefresh":1})"));
        require(map.radius == 0 && map.size == 8192 && map.refresh == 1, "per-key map override including explicit off");
        for (const char* invalid : {
                 R"({"sunShadowCascade":-1})",
                 R"({"sunShadowCascade":20001})",
                 R"({"sunShadowCascade":"450"})",
                 R"({"sunShadowCascadeSize":1024})",
                 R"({"sunShadowCascadeRefresh":1.5})",
                 R"({"sunShadowCascadeRefresh":17})",
                 R"({"sunShadowCascadeRefresh":null})"}) {
            bool rejected = false;
            try { (void)parseSunShadowCascadeSettings(project, Json::parse(invalid)); }
            catch (const std::runtime_error&) { rejected = true; }
            require(rejected, invalid);
        }
        using namespace aiverse::render;
        const auto defaults=parseSunVsmSettings(Json{});
        require(!defaults.enabled()&&defaults.pageJobs==32,"VSM stays opt-in");
        const auto vsmProject=Json::parse(R"({"sunVsmMode":"split","sunVsmPageJobs":16})");
        const auto inherited=parseSunVsmSettings(vsmProject);
        require(inherited.enabled()&&inherited.split()&&inherited.pageJobs==16,"split project");
        const auto overrideMode=parseSunVsmSettings(vsmProject,Json::parse(R"({"sunVsmMode":"off"})"));
        require(!overrideMode.enabled()&&overrideMode.pageJobs==16,"explicit map off");
        const auto overrideBudget=parseSunVsmSettings(vsmProject,Json::parse(R"({"sunVsmPageJobs":0})"));
        require(overrideBudget.split()&&overrideBudget.pageJobs==0,"explicit zero budget");
        require(!parseSunVsmSettings(Json::parse(R"({"sunVsmMode":"auto"})")).split(),"auto chooses combined");
        for(const char* invalid:{
            R"({"sunVsmMode":null})",R"({"sunVsmMode":true})",R"({"sunVsmMode":"vsm"})",
            R"({"sunVsmPageJobs":-1})",R"({"sunVsmPageJobs":33})",
            R"({"sunVsmPageJobs":8.5})",R"({"sunVsmPageJobs":"8"})",R"({"sunVsmPageJobs":null})"}){
            bool rejected=false;
            try{(void)parseSunVsmSettings(vsmProject,Json::parse(invalid));}
            catch(const std::runtime_error&){rejected=true;}
            require(rejected,invalid);
        }
        std::cout << "sun shadow cascade and VSM settings PASS\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
