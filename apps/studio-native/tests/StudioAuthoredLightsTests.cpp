#include "apps/studio-native/StudioAuthoredLights.h"
#include "apps/editor/core/LightBakeCapture.h"
#include "tests/TestCheck.h"
#include <iostream>
using namespace aiverse;
int main() {
    editor::MapDoc doc;
    doc.data.extra=Json::parse(R"({"lighting":{"time":0.5},"lights":[
      {"x":5,"z":3,"height":2,"radius":7,"intensity":3,"shadowMode":"hybrid","color":[0.1,0.5,0.9]},
      {"x":1,"z":1,"nightOnly":true},
      {"x":2,"z":2,"type":"spot","shadowMode":"off","angle":50,"pitch":30,"yaw":45}
    ]})");
    auto lights=studio::studioAuthoredLights(doc);
    AIVERSE_TEST_CHECK(lights.size()==2); // night-only hidden at noon
    AIVERSE_TEST_CHECK(lights[0].pos.x==5 && lights[0].pos.y==2);
    AIVERSE_TEST_CHECK(lights[0].radius==7 && lights[0].intensity==3);
    AIVERSE_TEST_CHECK(lights[0].color.z>.8f);
    AIVERSE_TEST_CHECK(lights[1].spot());
    AIVERSE_TEST_CHECK(lights[0].shadowMode==render::ShadowVisibilityMode::Hybrid&&lights[1].shadowMode==render::ShadowVisibilityMode::Off);
    auto environment = [&] { return studio::studioMapEnvironment(doc,studio::previewDocumentDay(doc)); };
    const auto original = environment().sunDir;
    AIVERSE_TEST_CHECK(original.x == render::Lighting{}.sunDir.x);
    auto& block = doc.data.extra.member("lighting");
    block.set("sunDir", Json::parse(R"([0.6,1,-0.2])"));
    const auto noon = environment().sunDir;
    AIVERSE_TEST_CHECK(std::abs(noon.x/noon.y-.6f) < .001f && std::abs(noon.z/noon.y+.2f) < .001f);
    block.set("time", Json::number(.25,3));
    AIVERSE_TEST_CHECK(environment().sunDir.z < noon.z);
    block.set("sunDir", Json::parse(R"([1,"invalid",2])"));
    AIVERSE_TEST_CHECK(environment().sunDir.z == original.z);
    doc.data.extra.member("lighting").set("time",Json::number(.9,3));
    lights=studio::studioAuthoredLights(doc);
    AIVERSE_TEST_CHECK(lights.size()==3);
    // FPS authoring reads FPS JSON rather than discarded MapDoc.extra.
    doc.data.extra = Json::parse(R"({"lights":[{"x":9,"z":8,"height":3,"radius":4}]})"); doc.data.worldSpace = true;
    const auto fps=studio::studioAuthoredLights(doc);
    AIVERSE_TEST_CHECK(fps.size()==1 && fps[0].pos.x==9 && fps[0].pos.y==3);
    doc.data.extra=Json::parse(R"({"lights":[null,{"pos":[5,8]},{"x":4,"bake":"baked"}]})");
    const auto filtered=studio::studioAuthoredLights(doc,1.5f,3,true);
    AIVERSE_TEST_CHECK(filtered.size()==1 && filtered[0].key==2 && filtered[0].pos.x==5 && filtered[0].pos.z==8);
    bake::CapturedBake capture;
    editor::captureBakeEnvironment(capture,render::Lighting{},doc.data.extra["lights"],0,0,
                                   [](float,float){ return 0.f; },false);
    AIVERSE_TEST_CHECK(capture.lights.size()==1 && capture.lights[0].bakedOnly && capture.lights[0].pos.x==4);
    auto many=Json::array();for(size_t i=0;i<1500;++i)many.push(Json::parse(R"({"radius":4,"intensity":1})"));
    doc.data.extra.set("lights",many);
    AIVERSE_TEST_CHECK(studio::studioAuthoredLights(doc).size()==render::LightSystem::kMaxLights);
    AIVERSE_TEST_CHECK(studio::studioAuthoredLights(doc,1.5f,4096).size()==1500);
    std::cout<<"Studio authored lights PASS\n";
}
