// LENS / MotionWeave: per-camera LOD hysteresis must never share state.
#include "engine/view/View.h"
#include "engine/view/MotionWeaveSceneOwnedHost.h"
#include "tests/AlwaysCheck.h"
#include <cstdio>
#include <exception>
using namespace aiverse;
namespace aiverse::platform {
bool readContentFile(const std::string&,std::string&){return false;}
}
static void checkSceneGenerations() {
    render::ModelResourceCache cache;
    view::MotionWeaveScenePublication scenes;
    view::MotionWeaveScenePublication::Statistics stats;
    AIVERSE_TEST_CHECK(!scenes.stageScene(0,{},cache,stats));
    AIVERSE_TEST_CHECK(scenes.stageScene(7,{},cache,stats));
    AIVERSE_TEST_CHECK(!scenes.contains(7) && scenes.sceneCount()==0);
    AIVERSE_TEST_CHECK(scenes.commitStaged(7) && !scenes.commitStaged(7));
    AIVERSE_TEST_CHECK(scenes.stageScene(7,{},cache,stats) && scenes.discardStaged(7));
    AIVERSE_TEST_CHECK(scenes.contains(7) && !scenes.commitStaged(7));
    for(uint64_t i=127;i>=8;--i) AIVERSE_TEST_CHECK(scenes.replaceScene(i,{},cache,stats));
    AIVERSE_TEST_CHECK(scenes.sceneCount()==121);
    AIVERSE_TEST_CHECK(scenes.stageScene(400,{},cache,stats));
    const uint64_t active[]={7,127};
    AIVERSE_TEST_CHECK(scenes.unloadAbsent(active)==119 && scenes.sceneCount()==2);
    AIVERSE_TEST_CHECK(!scenes.commitStaged(400) && scenes.contains(127));
    AIVERSE_TEST_CHECK(scenes.unload(7) && !scenes.unload(7));
    scenes.resetAfterRollback();
    AIVERSE_TEST_CHECK(scenes.sceneCount()==0);
}

static void run() {
    checkSceneGenerations();
    View view(0);
    render::Model base,far;
    view::Object object;
    object.id=42;
    object.generation=3;
    object.draw.model=&base;
    object.animationModelGeneration=9;
    object.lodHysteresis=.2f;
    view::ModelLod level;
    level.model=&far;
    level.minDistance=10.f;
    object.lods.push_back(level);
    view.beginPreparedFrame();
    // Camera A enters far LOD at 12; camera B remains near.
    AIVERSE_TEST_CHECK(view.selectCameraLodLevel(object,13.f,101)==1);
    AIVERSE_TEST_CHECK(view.selectCameraLodLevel(object,5.f,202)==0);
    // In the hysteresis band 8..12, each retains its own last choice.
    AIVERSE_TEST_CHECK(view.selectCameraLodLevel(object,10.f,101)==1);
    AIVERSE_TEST_CHECK(view.selectCameraLodLevel(object,10.f,202)==0);
    // Legacy scope zero remains independent.
    AIVERSE_TEST_CHECK(view.selectCameraLodLevel(object,5.f)==0);
    AIVERSE_TEST_CHECK(view.selectCameraLodLevel(object,10.f)==0);
    // Reset camera A only. Object generation is still unchanged.
    view.forgetCameraScope(101);
    AIVERSE_TEST_CHECK(view.selectCameraLodLevel(object,10.f,101)==0);
    AIVERSE_TEST_CHECK(view.selectCameraLodLevel(object,10.f,202)==0);
    // The same packed scope but a new publication resets stale hysteresis.
    AIVERSE_TEST_CHECK(view.selectCameraLodLevel(object,13.f,202)==1);
    object.animationModelGeneration=10;
    AIVERSE_TEST_CHECK(view.selectCameraLodLevel(object,10.f,202)==0);
    // A discarded preparation cannot advance the live camera history.
    auto candidate=view.cloneForPreparation();
    AIVERSE_TEST_CHECK(candidate->selectCameraLodLevel(object,13.f,202)==1);
    AIVERSE_TEST_CHECK(view.selectCameraLodLevel(object,10.f,202)==0);
    AIVERSE_TEST_CHECK(candidate->selectCameraLodLevel(object,10.f,202)==1);
    const uint64_t id=object.id;
    candidate->forgetSources(std::span<const uint64_t>(&id,1));
    AIVERSE_TEST_CHECK(candidate->selectCameraLodLevel(object,10.f,202)==0);
    AIVERSE_TEST_CHECK(view.selectCameraLodLevel(object,13.f,202)==1);
    view.beginPreparedFrame();
    view.beginPreparedFrame();
    AIVERSE_TEST_CHECK(view.selectCameraLodLevel(object,10.f,202)==0);
    view.clear();
}
int main() {
    try {
        run();
    } catch(const std::exception& e) {
        std::fprintf(stderr,"%s\n",e.what());
        return 1;
    }
    return 0;
}
