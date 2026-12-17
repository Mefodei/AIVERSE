#include "../PresentationAccess.h"
#include <aiverselib/animation/AnimationCrowdSystems.h>
#include "../AlwaysCheck.h"
using namespace aiverse;
using namespace aiverse::lib::animation;
namespace aiverse::platform {bool readContentFile(const std::string&,std::string&){return false;}}
int main(){
    // GPU textures require a real Device; validate the opt-in no-GPU guard.
    World world;Entity e=world.create();
    auto& state=world.add<AnimationCrowdComponent>(e);
    world.add<AnimationCrowdSampleComponent>(e);
    WorldAccessAudit audit;
    world.setAccessAudit(&audit);
    stepAnimationCrowd(world,.1f);
    world.setAccessAudit(nullptr);
    AIVERSE_TEST_CHECK(exactPresentationAccess(animationCrowdAccess(),audit));
    AIVERSE_TEST_CHECK(!world.get<AnimationCrowdSampleComponent>(e).valid);
    state.speed=1.f;
    stepAnimationCrowd(world,.1f);
    AIVERSE_TEST_CHECK(!world.get<AnimationCrowdSampleComponent>(e).valid);
    render::Model model;
    model.clips.resize(2);
    model.clips[0].duration=1.f;
    model.clips[1].duration=2.f;
    render::Animator::setModel(state.playback,&model);
    render::Animator::play(state.playback,0,0,{});
    render::Animator::setBlend(state.playback,0,1,.5f);
    World copy=world;
    auto& other=copy.get<AnimationCrowdComponent>(e);
    render::Animator::update(other.playback,.2f);
    const auto sample=render::Animator::baseSample(other.playback);
    AIVERSE_TEST_CHECK(sample.clipA==0 && sample.clipB==1 && sample.timeA>0.f && sample.timeB==2*sample.timeA);
    AIVERSE_TEST_CHECK(render::Animator::baseSample(state.playback).timeA==0.f);
    return 0;
}
