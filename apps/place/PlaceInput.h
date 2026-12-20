#pragma once
#include "engine/platform/EnhancedInputAdapter.h"
#include <stdexcept>

namespace aiverse::place {
namespace placeFlow = lib::gameplay::inputflow;

// Per-window presentation input. Only resolved controls reach the simulation.
class PlaceInput {
public:
    struct Actions {
        bool capture=false, release=false, push=false, spawn=false;
        float lookX=0, lookY=0, wheel=0;
    };
    PlaceInput():adapter_(flow_) {
        using namespace placeFlow;
        using K=platform::Key;
        for(auto name:{"Capture","Release","Push","Spawn","Run","Jump"})
            define(name,ValueType::Boolean);
        define("Look",ValueType::Axis2D);
        define("Move",ValueType::Axis2D);
        define("Zoom",ValueType::Axis1D);
        InputContext view{"Place.View"}, game{"Place.Game"};
        view.bind("Capture",{Device::MouseButton,0},{},{Trigger::pressed()});
        view.bind("Zoom",{Device::MouseWheel,1});
        auto key=[](K k){return Control{Device::Keyboard,int(k)};};
        game.bind("Move",key(K::W),{Modifier::swapXY()});
        game.bind("Move",key(K::S),{Modifier::swapXY(),Modifier::negate()});
        game.bind("Move",key(K::A),{Modifier::negate()});
        game.bind("Move",key(K::D));
        game.bind("Jump",key(K::Space));
        game.bind("Run",key(K::LeftShift));
        game.bind("Run",key(K::RightShift));
        game.bind("Push",key(K::E),{},{Trigger::pressed()});
        game.bind("Spawn",key(K::F),{},{Trigger::pressed()});
        game.bind("Release",key(K::Escape),{},{Trigger::pressed()});
        game.bind("Look",{Device::MouseAxis,0});
        game.bind("Look",{Device::MouseAxis,1},{Modifier::swapXY()});
        for(auto* context:{&view,&game}){
            std::uint64_t id=0;
            for(auto& mapping:context->mappings)mapping.id=++id;
            if(!flow_.registerContext(std::move(*context)))throw std::logic_error("Place input context");
        }
        flow_.activateContext("Place.View");
    }
    PlaceInput(const PlaceInput&)=delete;
    PlaceInput& operator=(const PlaceInput&)=delete;
    placeFlow::InputFlow& system(){return flow_;}
    bool captured() const {return captured_;}
    void capture(bool enabled) {
        if(enabled==captured_)return;
        adapter_.focusLost();
        captured_=enabled;
        if(enabled)flow_.activateContext("Place.Game");
        else flow_.deactivateContext("Place.Game");
    }
    Actions event(const platform::Event& e) {
        using E=platform::EventType;
        if(e.type==E::FocusLost){
            focused_=false;
            adapter_.focusLost();
            capture(false);
            return {.release=true};
        }
        if(e.type==E::FocusGained)focused_=true;
        if(!focused_||(e.type==E::KeyDown&&e.repeat))return {};
        adapter_.onEvent(e);
        flow_.update(0);
        auto look=value("Look");
        return {!captured_&&triggered("Capture"),triggered("Release"),triggered("Push"),triggered("Spawn"),
                look.x,look.y,value("Zoom").x};
    }
    placeFlow::Value movement()const{return value("Move");}
    bool jump()const{return triggered("Jump");}
    bool run()const{return triggered("Run");}
private:
    void define(const char* name,placeFlow::ValueType type){
        if(!flow_.defineAction({name,type}))throw std::logic_error("Place input action");
    }
    placeFlow::Value value(const char* name)const{
        auto state=flow_.state(name);
        return state&&state->triggered?state->value:placeFlow::Value{};
    }
    bool triggered(const char* name)const{
        auto state=flow_.state(name);
        return state&&state->triggered;
    }
    placeFlow::InputFlow flow_;
    platform::InputFlowAdapter adapter_;
    bool captured_=false,focused_=true;
};
}
