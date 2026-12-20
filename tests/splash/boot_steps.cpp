// splash::Boot multi-frame steps (Hooks::stepUntil / stepProgress / overlayFades) on the headless CPU device:
// a step that needs several frames is called again until it finishes, the bar takes its real share,
// steps run in order, the game frame and the overlay run through the fade, Off runs every step in init.
#include "engine/gfx/Gfx.h"
#include "engine/splash/SplashBoot.h"
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>
using namespace aiverse;
#define CHECK(x) do{if(!(x))throw std::runtime_error(std::string(__FILE__)+":"+std::to_string(__LINE__)+": " #x);}while(false)
int main(){
    try{
        auto dev=gfx::createCpuDevice();
        const Json block=Json::parse(R"({"base":"engine","minSeconds":0,"fadeOut":0.5})");
        auto noFiles=[](const std::string&,std::string&){return false;};   // logo images missing: background + bar only
        for(int hz : {30,60,120}) {
            splash::SplashScreen baseline, fast;
            const auto spec=Json::parse(R"({"minSeconds":3,"logos":[{"image":"first.png"},{"image":"second.png"}]})");
            // The CPU device has no splash shader. As in Boot, exercise the
            // parsed layers and the update clock without drawing.
            for(auto* bar : {&baseline,&fast})
                CHECK(bar->init(*dev,spec,noFiles) || bar->error()=="splash shader: missing native CPU shader implementation");
            const double dt=1.0/hz;
            for(auto* bar : {&baseline,&fast}) {
                bar->setProgress(0.9f);
                bar->update(dt,true);
                CHECK(!bar->imagesLoaded());
                bar->finishProgress();
                CHECK(bar->shownProgress()<1);
                for(int i=0;i<hz;++i)bar->update(dt,true);
                CHECK(bar->imagesLoaded() && bar->shownProgress()<0.91f);
                bar->setProgress(1);
                bar->update(dt,true);
            }
            int frames=0;
            while(baseline.shownProgress()<0.98f && frames<hz){baseline.update(dt,true);++frames;}
            fast.finishProgress();
            CHECK(frames>0 && frames<hz && fast.shownProgress()==1 && !fast.readyToLeave(true));
            std::printf("map progress at %d Hz: %d extra frames before, 0 after (90 to 100 percent)\n",hz,frames);
        }
        for(auto mode:{splash::Boot::Mode::Full,splash::Boot::Mode::LoadingOnly}){
            splash::Boot boot;
            std::vector<int> calls;int step1=0,frames=0,afterLoad=0,overlays=0;float lastOpacity=2,lastShown=0;bool fadeOverlay=false;
            splash::Boot::Hooks h;
            h.steps=3;
            h.stepUntil=[&](gfx::Device&,int i){calls.push_back(i);if(i==1)return ++step1>=4;return true;};
            h.stepProgress=[&](int i){return i==1?float(step1)/4.f:0.f;};
            h.weight=[](int i){return i==1?2.f:1.f;};
            h.frame=[&](gfx::Device&,double){++frames;};
            h.afterLoad=[&]{++afterLoad;};
            h.overlayFades=true;
            h.overlay=[&](gfx::Device&,double,float shown,int){
                ++overlays;CHECK(shown>=lastShown-1e-6f);lastShown=shown;
                CHECK(boot.opacity()<=lastOpacity+1e-6f);lastOpacity=boot.opacity();
                if(boot.fading())fadeOverlay=true;};
            boot.init(*dev,block,mode,noFiles,std::move(h));
            CHECK(boot.booting()&&boot.loading()&&boot.step()==-1);
            int n=0;
            for(;boot.booting()&&n<2000;++n){dev->beginFrame(64,64);boot.frame(*dev,1.0/60.0);dev->endFrame();}
            CHECK(n<2000);
            // step 0 once, step 1 four calls (three unfinished), step 2 once; in order
            CHECK((calls==std::vector<int>{0,1,1,1,1,2}));
            CHECK(afterLoad==1&&frames>0&&fadeOverlay&&overlays>6);
            CHECK(boot.opacity()==0.f&&!boot.loading());
            std::printf("mode %d: %d frames, %d game frames under the fade, %d overlays\n",int(mode),n,frames,overlays);
        }
        {   // Context restore reuses the same boot object after shutdown.
            splash::Boot boot;
            for (int generation = 0; generation < 2; ++generation) {
                int steps = 0, frames = 0, loaded = 0;
                splash::Boot::Hooks h;
                h.steps = 2;
                h.step = [&](gfx::Device&, int i) { CHECK(i == steps); ++steps; };
                h.afterLoad = [&] { CHECK(steps == 2); ++loaded; };
                h.frame = [&](gfx::Device&, double) { CHECK(loaded == 1); ++frames; };
                boot.init(*dev,block,splash::Boot::Mode::LoadingOnly,noFiles,std::move(h));
                CHECK(boot.loading() && boot.step() == -1 && boot.shownProgress() == 0);
                for(int i=0; i<300 && boot.booting(); ++i){
                    dev->beginFrame(64,64); boot.frame(*dev,1.0/60.0); dev->endFrame();
                }
                CHECK(loaded == 1 && frames > 0 && !boot.booting());
                boot.shutdown();
            }
        }
        {   // progress: the unfinished step's share counts (weights 1, 2, 1: after step 0 and half of step 1 -> 0.5)
            splash::Boot boot;int step1=0;float seen=0;
            splash::Boot::Hooks h;h.steps=3;
            h.stepUntil=[&](gfx::Device&,int i){if(i==1)return ++step1>=1000;return true;};
            h.stepProgress=[&](int){return 0.5f;};
            h.weight=[](int i){return i==1?2.f:1.f;};
            h.overlay=[&](gfx::Device&,double,float shown,int){seen=shown;};
            boot.init(*dev,block,splash::Boot::Mode::Full,noFiles,std::move(h));
            for(int k=0;k<300;++k){dev->beginFrame(64,64);boot.frame(*dev,1.0/60.0);dev->endFrame();}
            CHECK(boot.loading()&&boot.step()==1);
            CHECK(seen>0.45f&&seen<=0.5f+1e-4f);   // shown bar eases to 0.25 + 0.5 * 0.5 = 0.5, never past it
            std::printf("partial step progress shown %.3f\n",double(seen));
        }
        {   // Off: every step (including the multi-call one) finishes inside init
            splash::Boot boot;int step1=0;std::vector<int> calls;
            splash::Boot::Hooks h;h.steps=2;
            h.stepUntil=[&](gfx::Device&,int i){calls.push_back(i);return i!=0||++step1>=3;};
            boot.init(*dev,block,splash::Boot::Mode::Off,noFiles,std::move(h));
            CHECK(!boot.booting()&&(calls==std::vector<int>{0,0,0,1}));
        }
        std::puts("splash boot steps: ok");
        return 0;
    }catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}
