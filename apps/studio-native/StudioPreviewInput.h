#pragma once
#include "StudioPreviewSessions.h"
#include "StudioNavigationProfile.h"
#include "StudioNavigationDeviceInput.h"
#include "engine/platform/input/InputFlowCore.h"
#include "engine/platform/Platform.h"
#include "engine/platform/EnhancedInputConfig.h"
#include "engine/platform/EnhancedInputAdapter.h"
#include <memory>
#include <array>
#include <vector>
#include <optional>
#include <stdexcept>
#include <string_view>
namespace aiverse::studio {
namespace pi = aiverse::lib::gameplay::inputflow;
// One InputFlow owner per private preview; no game or main Scene input.
class StudioPreviewInput {
public:
    using Camera=StudioPreviewSessions::Camera;
    using Key=platform::Key;
    using Profile=platform::enhanced_config::Profile;
    static constexpr std::array<uint64_t,7> keyboardIds{101,102,103,104,105,106,107};
    static constexpr std::array<const char*,7> keyboardLabels{"Forward","Backward","Left","Right","Up","Down","Focus"};
    static constexpr std::array<Key,7> keyboardDefaults{Key::W,Key::S,Key::A,Key::D,Key::E,Key::Q,Key::F};
    using Touch=StudioNavigationTouch;
    using Pad=StudioNavigationPad;
    struct Sample {
        unsigned buttons=0; // DOM mask: left=1, right=2, middle=4
        std::array<bool,static_cast<size_t>(Key::Count)> keys{};
        double dx=0,dy=0,wheel=0,height=2,seconds=0;
        bool cancel=false;
        std::optional<Touch> touch;
        std::optional<Pad> pad;
        bool nativePad=false; // host-only fallback request; never raw device data
        bool resetPad=false;  // host-selected source/controller transition
    };
    struct Result {Camera camera;bool focus=false;std::optional<size_t> pickSample;};
    StudioPreviewInput():flow_(std::make_unique<pi::InputFlow>()),adapter_(*flow_){
        using namespace pi;
        for(const auto* n:{"Left","Right","Middle","Shift","Focus","Select","Finger0","Finger1","TouchSelect0","TouchSelect1","PadFocus"})def({n,ValueType::Boolean});
        for(const auto* n:{"Pan","Orbit","Look","PointerMotion","TouchPan","TouchOrbit","TouchMotion","PadLook"})def({n,ValueType::Axis2D});
        def({"Zoom",ValueType::Axis1D});def({"TouchZoom",ValueType::Axis1D});def({"PadZoom",ValueType::Axis1D});
        def({"PadMove",ValueType::Axis3D,{Modifier::normalize()}});
        def({"Move",ValueType::Axis3D,{Modifier::normalize()}});
        InputContext common{"PreviewControls"};
        common.bind("Left",{Device::MouseButton,0},{},{},false);common.mappings.back().id=1;
        common.bind("Select",{Device::MouseButton,0},{},{Trigger::released()},false);common.mappings.back().id=2;
        common.bind("PointerMotion",{Device::MouseAxis,0},{},{},false);common.mappings.back().id=3;
        common.bind("PointerMotion",{Device::MouseAxis,1},{Modifier::swapXY()},{},false);common.mappings.back().id=4;
        common.bind("Right",{Device::MouseButton,1},{},{},false);common.mappings.back().id=5;
        common.bind("Middle",{Device::MouseButton,2},{},{},false);common.mappings.back().id=6;
        for(auto k:{Key::LeftShift,Key::RightShift}){
            common.bind("Shift",{Device::Keyboard,int(k)},{},{},false);
            common.mappings.back().id=k==Key::LeftShift?7:8;
        }
        common.bind("Focus",{Device::Keyboard,int(Key::F)},{},{Trigger::pressed()});common.mappings.back().id=107;
        common.bind("Zoom",{Device::MouseWheel,1});common.mappings.back().id=9;
        common.bind("Move",{Device::Keyboard,int(Key::D)});common.mappings.back().id=104;
        common.bind("Move",{Device::Keyboard,int(Key::A)},{Modifier::negate()});common.mappings.back().id=103;
        common.bind("Move",{Device::Keyboard,int(Key::E)},{Modifier::swapXY()});common.mappings.back().id=105;
        common.bind("Move",{Device::Keyboard,int(Key::Q)},{Modifier::negate(),Modifier::swapXY()});common.mappings.back().id=106;
        Modifier z;z.kind=ModifierKind::Swizzle;z.swizzle={1,2,0};
        common.bind("Move",{Device::Keyboard,int(Key::W)},{z});common.mappings.back().id=101;
        common.bind("Move",{Device::Keyboard,int(Key::S)},{Modifier::negate(),z});common.mappings.back().id=102;
        // Shared InputFlowAdapter owns touch slot assignment, pinch and
        // centroid deltas. No duplicated touch recognizer in the SDK/host.
        for(int slot=0;slot<2;++slot){
            const auto finger=slot?"Finger1":"Finger0";
            const auto select=slot?"TouchSelect1":"TouchSelect0";
            const uint64_t id=301+slot*4;
            common.bind(finger,{Device::Touch,0,slot},{},{},false);common.mappings.back().id=id;
            common.bind(select,{Device::Touch,0,slot},{},{Trigger::released()},false);common.mappings.back().id=id+1;
            common.bind("TouchMotion",{Device::Touch,1,slot},{},{},false);common.mappings.back().id=id+2;
            common.bind("TouchMotion",{Device::Touch,2,slot},{Modifier::swapXY()},{},false);common.mappings.back().id=id+3;
        }
        common.bind("TouchPan",{Device::Touch,4,0});common.mappings.back().id=309;
        common.bind("TouchPan",{Device::Touch,5,0},{Modifier::swapXY()});common.mappings.back().id=310;
        common.bind("TouchZoom",{Device::Touch,3,0},{Modifier::negate()});common.mappings.back().id=311;
        bindStudioNavigationPad(common);
        install(std::move(common));
        for(bool ortho:{false,true}){
            InputContext ctx{ortho?"PreviewOrtho":"PreviewPerspective"};
            auto axes=[&](uint64_t id,const char* n,std::vector<Trigger> gates){
                ctx.bind(n,{Device::MouseAxis,0},{},gates,false);ctx.mappings.back().id=id;
                ctx.bind(n,{Device::MouseAxis,1},{Modifier::swapXY()},gates,false);ctx.mappings.back().id=id+1;
            };
            axes(201,"Pan",{Trigger::chord("Middle")});
            std::vector<Trigger> left{Trigger::chord("Left"),Trigger::notChord("Middle")};
            if(ortho)axes(203,"Pan",left);
            else{
                auto pan=left;pan.push_back(Trigger::chord("Shift"));axes(203,"Pan",pan);
                left.push_back(Trigger::notChord("Shift"));axes(205,"Orbit",left);
            }
            axes(207,"Look",{Trigger::chord("Right"),Trigger::notChord("Left"),Trigger::notChord("Middle")});
            for(int slot=0;slot<2;++slot){
                const auto action=ortho?"TouchPan":"TouchOrbit";
                const std::vector<Trigger> gates{Trigger::chord(slot?"Finger1":"Finger0"),Trigger::notChord(slot?"Finger0":"Finger1")};
                ctx.bind(action,{Device::Touch,1,slot},{},gates,false);ctx.mappings.back().id=321+slot*2;
                ctx.bind(action,{Device::Touch,2,slot},{Modifier::swapXY()},gates,false);ctx.mappings.back().id=322+slot*2;
            }
            install(std::move(ctx));
        }
        // The small FX camera has no pan, fly or selection. Drags on any
        // supported button orbit, with the shared navigation profile as keys.
        def({"OrbitStep",ValueType::Axis2D});
        InputContext fx{"PreviewOrbitOnly"};
        for(const auto* button:{"Left","Right","Middle"}){
            std::vector<Trigger> gates{Trigger::chord(button)};
            if(button!=std::string_view("Left"))gates.push_back(Trigger::notChord("Left"));
            if(button==std::string_view("Middle"))gates.push_back(Trigger::notChord("Right"));
            fx.bind("Orbit",{Device::MouseAxis,0},{},gates,false);
            fx.bind("Orbit",{Device::MouseAxis,1},{Modifier::swapXY()},gates,false);
        }
        fx.bind("OrbitStep",{Device::Keyboard,int(Key::Left)},{Modifier::negate()});
        fx.bind("OrbitStep",{Device::Keyboard,int(Key::Right)});
        fx.bind("OrbitStep",{Device::Keyboard,int(Key::Up)},{Modifier::swapXY()});
        fx.bind("OrbitStep",{Device::Keyboard,int(Key::Down)},{Modifier::negate(),Modifier::swapXY()});
        fx.bind("Zoom",{Device::Keyboard,int(Key::Equal)});
        fx.bind("Zoom",{Device::Keyboard,int(Key::Minus)},{Modifier::negate()});
        install(std::move(fx));
        flow_->activateContext("PreviewControls");
    }
    StudioPreviewInput(StudioPreviewInput&&)=default;
    StudioPreviewInput& operator=(StudioPreviewInput&&)=delete;
    // Stable keyboard and device IDs are persisted in the canonical InputFlow profile.
    std::array<Key,7> keyboardBindings()const{
        auto keys=keyboardDefaults;
        const auto* context=flow_->context("PreviewControls");
        for(const auto& m:context->mappings)
            for(size_t i=0;i<keyboardIds.size();++i)
                if(m.id==keyboardIds[i])keys[i]=Key(m.control.code);
        return keys;
    }
    static Profile keyboardProfile(const std::array<Key,7>& keys){
        Profile p;
        for(size_t i=0;i<keys.size();++i)
            if(keys[i]!=keyboardDefaults[i])p.rebindings.push_back({"PreviewControls",keyboardIds[i],{pi::Device::Keyboard,int(keys[i]),0}});
        return p;
    }
    const StudioNavigationDevices& deviceBindings()const{return devices_;}
    static Profile navigationProfile(const std::array<Key,7>& keys,const StudioNavigationDevices& devices){
        auto p=keyboardProfile(keys);devices.appendProfile(p);return p;
    }
    bool applyKeyboardProfile(const Profile& profile){
        for(const auto& r:profile.rebindings)if(std::find(keyboardIds.begin(),keyboardIds.end(),r.mappingId)==keyboardIds.end())return false;
        return applyNavigationProfile(profile);
    }
    bool applyNavigationProfile(const Profile& profile){
        using namespace pi;
        auto keys=keyboardDefaults;
        std::set<uint64_t> seen;StudioNavigationDeviceDecoder decoder;
        for(const auto& r:profile.rebindings){
            if(r.context!="PreviewControls"||!seen.insert(r.mappingId).second)return false;
            const auto at=std::find(keyboardIds.begin(),keyboardIds.end(),r.mappingId);
            if(at==keyboardIds.end()){if(!decoder.add(r))return false;continue;}
            if(r.control.device!=Device::Keyboard||r.control.deviceIndex!=0||
               r.control.code<int(Key::A)||r.control.code>int(Key::Z))return false;
            keys[size_t(at-keyboardIds.begin())]=Key(r.control.code);
        }
        if(!decoder.finish())return false;
        std::set<Key> unique;
        for(auto key:keys)if(!unique.insert(key).second)return false;
        // Apply against defaults, not the previous profile; removed overrides
        // restore their default keys. Validate/commit as a complete transaction.
        InputFlow staged=*StudioPreviewInput{}.flow_;
        if(!platform::enhanced_config::applyProfile(staged,profile))return false;
        *flow_=std::move(staged);devices_=decoder.devices;cancel();return true;
    }
    void cancelPad(){Pad{}.feed(*flow_,padReady_);}
    void cancelSelection(){selectArmed_=false;touchArmed_=false;}
    void cancel(){
        adapter_.focusLost();contacts_.clear();padReady_=false;
        pointerHeld_=false;touchHeld_=false;multiTouch_=false;cancelSelection();travel_=touchTravel_=0;
    }
    static void validateSamples(const std::vector<Sample>& samples){
        if(samples.size()>64)throw std::invalid_argument("Preview input batch limit");
        for(const auto& s:samples)if(s.buttons>7||!bounded(s.dx,4096)||!bounded(s.dy,4096)||!bounded(s.wheel,8192)||
            !std::isfinite(s.height)||s.height<2||s.height>16384||!std::isfinite(s.seconds)||s.seconds<0||s.seconds>.1)
            throw std::invalid_argument("Invalid preview input sample");
        for(const auto& s:samples){
            if(s.touch&&(!bounded(s.touch->x,32768)||!bounded(s.touch->y,32768)||s.touch->id<0||s.touch->id>2147483647))
                throw std::invalid_argument("Invalid preview touch");
            if(s.pad){
                for(auto axis:s.pad->axes)if(!bounded(axis,1))throw std::invalid_argument("Invalid preview pad axis");
                for(auto button:s.pad->buttons)if(!std::isfinite(button)||button<0||button>1)throw std::invalid_argument("Invalid preview pad button");
            }
        }
    }
    // Each FX surface uses a separate owner. The host samples only while
    // captured or focused. A sample is a complete impulse, never a held key.
    struct OrbitStep { double x=0,y=0,zoom=0; };
    OrbitStep orbitStep(const Sample& s) {
        using namespace pi;
        validateSamples({s});
        if(s.cancel){cancel();return {};}
        flow_->activateContext("PreviewOrbitOnly");
        for(size_t i=1;i<s.keys.size();++i)
            flow_->setControl({Device::Keyboard,int(i)},s.keys[i]?1.f:0.f);
        for(int i=0;i<3;++i)
            flow_->setControl({Device::MouseButton,i},(s.buttons&(1u<<i))?1.f:0.f);
        flow_->addDelta({Device::MouseAxis,0},float(s.dx));
        flow_->addDelta({Device::MouseAxis,1},float(s.dy));
        flow_->addDelta({Device::MouseWheel,1},float(s.wheel));
        flow_->update(0.f);
        const auto drag=value("Orbit"),step=value("OrbitStep"),move=value("Move");
        const OrbitStep out{drag.x+12.*(step.x+move.x),drag.y+12.*(step.y+move.y),
                            value("Zoom").x+move.z};
        cancel();
        flow_->deactivateContext("PreviewOrbitOnly");
        return out;
    }
    Result apply(Camera c,const std::vector<Sample>& samples){
        using namespace pi;
        validateSamples(samples);
        flow_->deactivateContext(c.ortho?"PreviewPerspective":"PreviewOrtho");
        flow_->activateContext(c.ortho?"PreviewOrtho":"PreviewPerspective");
        const Camera initial=c;
        bool focus=false;std::optional<size_t> pickSample;
        for(size_t i=0;i<samples.size();++i){
            const auto& s=samples[i];
            if(s.cancel){cancel();focus=false;pickSample.reset();continue;}
            for(size_t i=1;i<s.keys.size();++i)flow_->setControl({Device::Keyboard,int(i)},s.keys[i]?1.f:0.f);
            for(int i=0;i<3;++i)flow_->setControl({Device::MouseButton,i},(s.buttons&(1u<<i))?1.f:0.f);
            flow_->addDelta({Device::MouseAxis,0},float(s.dx));flow_->addDelta({Device::MouseAxis,1},float(s.dy));
            flow_->addDelta({Device::MouseWheel,1},float(s.wheel));
            if(s.touch)feedTouch(*s.touch);
            if(s.resetPad)cancelPad();
            if(s.pad)feedPad(*s.pad);
            bool selectStart=false,selectRelease=false,touchStart=false,touchRelease=false;
            for(const auto& event:flow_->update(float(s.seconds))){
                if((event.action=="Focus"||event.action=="PadFocus")&&event.phase==Phase::Triggered)focus=true;
                if(event.action=="TouchSelect0"||event.action=="TouchSelect1"){
                    if(event.phase==Phase::Started)touchStart=true;
                    if(event.phase==Phase::Triggered)touchRelease=true;
                }
                if(event.action=="Select"&&event.phase==Phase::Started)selectStart=true;
                if(event.action=="Select"&&event.phase==Phase::Triggered)selectRelease=true;
            }
            const bool left=value("Left").actuated(),middle=value("Middle").actuated(),right=value("Right").actuated();
            const bool held=left||middle||right,shift=value("Shift").actuated();
            const auto motion=value("PointerMotion");
            if(held&&!pointerHeld_)travel_=0;
            if(held||pointerHeld_)travel_=std::min(5.,travel_+std::hypot(double(motion.x),double(motion.y)));
            const bool anyTouch=value("Finger0").actuated()||value("Finger1").actuated()||touchHeld_;
            if(selectStart)selectArmed_=left&&!middle&&!right&&!shift&&travel_<=4&&!anyTouch;
            if(shift||middle||right||travel_>4||anyTouch)selectArmed_=false;
            if(selectRelease){if(selectArmed_)pickSample=i;selectArmed_=false;}
            const bool dragging=held&&travel_>4;
            pointerHeld_=held;
            if(!held)travel_=0;
            const bool finger0=value("Finger0").actuated(),finger1=value("Finger1").actuated();
            const bool touchDown=finger0||finger1;
            const auto touchMotion=value("TouchMotion");
            if(touchDown&&!touchHeld_){touchTravel_=0;multiTouch_=false;}
            if(finger0&&finger1)multiTouch_=true;
            if(touchDown||touchHeld_)touchTravel_=std::min(5.,touchTravel_+std::hypot(double(touchMotion.x),double(touchMotion.y)));
            if(touchStart)touchArmed_=touchDown&&!multiTouch_&&touchTravel_<=4&&!held;
            if(multiTouch_||touchTravel_>4||held)touchArmed_=false;
            if(touchRelease&&touchArmed_&&!pointerHeld_){pickSample=i;touchArmed_=false;}
            const bool touchDragging=touchDown&&(multiTouch_||touchTravel_>4);
            touchHeld_=touchDown;
            if(!touchDown){touchTravel_=0;multiTouch_=false;touchArmed_=false;}
            auto pan=dragging?value("Pan"):pi::Value{},orbit=dragging?value("Orbit"):pi::Value{},
                look=dragging?value("Look"):pi::Value{},move=value("Move"),zoom=value("Zoom");
            if(touchDragging){pan+=value("TouchPan");orbit+=value("TouchOrbit");}
            const auto touchZoom=value("TouchZoom");
            zoom.x+=touchZoom.x*3.f;
            const auto padLook=s.pad?value("PadLook"):pi::Value{},padMove=s.pad?value("PadMove"):pi::Value{},padZoom=s.pad?value("PadZoom"):pi::Value{};
            look.x+=padLook.x*float(s.seconds)*300.f;
            look.y+=padLook.y*float(s.seconds)*300.f;
            move+=padMove;
            move=pi::applyModifiers(move,std::array{pi::Modifier::normalize()});
            zoom.x+=padZoom.x*float(s.seconds)*1000.f;
            if(look.actuated()){
                const auto old=offset(c);c.yaw=wrap(c.yaw-look.x*.35);c.pitch=std::clamp(c.pitch+look.y*.35,-89.,89.);
                const auto now=offset(c);c.x+=old[0]-now[0];c.y+=old[1]-now[1];c.z+=old[2]-now[2];
            }
            if(orbit.actuated()){c.yaw=wrap(c.yaw-orbit.x*.35);c.pitch=std::clamp(c.pitch-orbit.y*.35,-89.,89.);}
            const double yaw=c.yaw*rad,pitch=c.pitch*rad,cy=std::cos(yaw),sy=std::sin(yaw),cp=std::cos(pitch),sp=std::sin(pitch);
            if(pan.actuated()){
                const double speed=2*c.distance*std::tan(.75/2)/s.height,x=-pan.x*speed,y=pan.y*speed;
                c.x+=cy*x-sy*sp*y;c.y+=cp*y;c.z+=-sy*x-cy*sp*y;
            }
            if(move.actuated()){
                const double speed=std::max(.5,c.distance*.75)*s.seconds*(value("Shift").actuated()?3:1);
                c.x+=speed*(cy*move.x-sy*cp*move.z);c.y+=speed*(move.y-sp*move.z);c.z+=speed*(-sy*move.x-cy*cp*move.z);
            }
            if(zoom.actuated())c.distance=std::clamp(c.distance*std::exp(std::clamp(zoom.x*.0015,-2.,2.)),.1,1e6);
            c.x=std::clamp(c.x,-1e6,1e6);c.y=std::clamp(c.y,-1e6,1e6);c.z=std::clamp(c.z,-1e6,1e6);
        }
        // A click is valid only on the exact camera that was displayed. Any
        // navigation or focus in this batch invalidates the candidate.
        if(c!=initial||focus)pickSample.reset();
        return {c,focus,pickSample};
    }
private:
    // The adapter stores a reference. Heap-stable ownership keeps it valid
    // when the session binding is moved into the host map.
    StudioNavigationDevices devices_{};
    std::unique_ptr<pi::InputFlow> flow_;
    platform::InputFlowAdapter adapter_;
    std::set<int64_t> contacts_;
    bool touchHeld_=false,multiTouch_=false,touchArmed_=false,padReady_=false;
    double touchTravel_=0;
    void feedTouch(const Touch& t){
        using E=platform::EventType;
        if(t.phase==Touch::Phase::Cancel){
            adapter_.cancelTouch();contacts_.clear();touchHeld_=false;multiTouch_=false;touchArmed_=false;touchTravel_=0;return;
        }
        if(t.phase==Touch::Phase::Begin){
            if(contacts_.size()>=2||!contacts_.insert(t.id).second){touchArmed_=false;return;}
        }else if(!contacts_.contains(t.id))return;
        platform::Event e;
        e.type=t.phase==Touch::Phase::Begin?E::TouchBegin:t.phase==Touch::Phase::Move?E::TouchMove:E::TouchEnd;
        e.touchId=t.id;e.x=float(t.x);e.y=float(t.y);adapter_.onEvent(e);
        if(t.phase==Touch::Phase::End)contacts_.erase(t.id);
    }
    void feedPad(const Pad& p){p.feed(*flow_,padReady_);}
    bool pointerHeld_=false,selectArmed_=false;
    double travel_=0;
    static constexpr double rad=3.14159265358979323846/180;
    void def(pi::InputAction a){if(!flow_->defineAction(std::move(a)))throw std::logic_error("Preview input action");}
    void install(pi::InputContext c){if(!flow_->registerContext(std::move(c)))throw std::logic_error("Preview input context");}
    pi::Value value(const char* n)const{const auto* s=flow_->state(n);return s&&s->active?s->value:pi::Value{};}
    static bool bounded(double v,double limit){return std::isfinite(v)&&std::abs(v)<=limit;}
    static double wrap(double v){return std::fmod(std::fmod(v,360.)+360.,360.);}
    static std::array<double,3> offset(const Camera& c){
        const double yaw=c.yaw*rad,pitch=c.pitch*rad,cp=std::cos(pitch);
        return {std::sin(yaw)*cp*c.distance,std::sin(pitch)*c.distance,std::cos(yaw)*cp*c.distance};
    }
};
}
