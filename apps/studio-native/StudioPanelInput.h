#pragma once
// InputFlow for 2D Studio Web panels (plans, schematics, maps drawn in HTML/SVG
// by Studio or by an installed package). The browser only normalises device
// samples (buttons, panel position, wheel, key codes); this owner resolves
// Select, Drag, Pan, Zoom, Rotate, Delete and Cancel through the canonical
// InputFlow with stable, rebindable mapping IDs. One instance per panel
// viewport; no game, Scene or preview input is touched.
#include "engine/platform/input/InputFlowCore.h"
#include "engine/platform/Platform.h"
#include "engine/platform/EnhancedInputConfig.h"
#include "engine/platform/EnhancedInputAdapter.h"
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
namespace aiverse::studio {
namespace pfi = aiverse::lib::gameplay::inputflow;
class StudioPanelInput {
public:
    using Key=platform::Key;
    using Profile=platform::enhanced_config::Profile;
    static constexpr const char* context="PanelControls";
    // Rebindable keyboard actions: stable IDs persisted in the InputFlow profile.
    static constexpr std::array<uint64_t,7> keyboardIds{101,102,103,104,108,109,110};
    static constexpr std::array<const char*,7> keyboardLabels{"Rotate","Delete","DeleteAlt","Cancel","HierarchyRename","HierarchyFocus","HierarchyDuplicate"};
    static constexpr std::array<Key,7> keyboardDefaults{Key::R,Key::Delete,Key::Backspace,Key::Escape,Key::F2,Key::F,Key::D};
    static constexpr double dragThreshold=4; // panel pixels before a press becomes a drag
    struct Sample {
        unsigned buttons=0;      // DOM mask: primary=1, secondary=2, middle=4
        double x=0,y=0;          // pointer position in panel pixels
        bool hasPointer=false;   // false for keyboard-only samples
        double wheel=0;          // DOM deltaY
        double seconds=0;
        std::array<bool,static_cast<size_t>(Key::Count)> keys{};
        bool cancel=false;       // focus or capture lost
        double pressure=-1;      // pen pressure 0..1 (DOM PointerEvent.pressure for pointerType "pen"); -1 = no pen
    };
    struct Event {
        std::string kind;        // select, dragStart, drag, dragEnd, dragCancel, pan, zoom, hover, rotate, delete, cancel, undo, redo, voice
        double x=0,y=0,dx=0,dy=0,amount=0;
        bool shift=false;
        std::string name{};                        // voice: command name
        std::map<std::string,std::string> slots{}; // voice: matched slots
        bool operator==(const Event&)const=default;
    };
    StudioPanelInput():flow_(std::make_unique<pfi::InputFlow>()),adapter_(*flow_){
        using namespace pfi;
        for(const auto* n:{"Primary","Secondary","Middle","Shift","Command","Rotate","Delete","Cancel","SecondaryRelease","Undo","Redo","HierarchyRename","HierarchyFocus","HierarchyDuplicate"})def({n,ValueType::Boolean});
        for(const auto* n:{"PointerMotion","Pan"})def({n,ValueType::Axis2D});
        def({"Zoom",ValueType::Axis1D});
        def({"Pressure",ValueType::Axis1D});
        InputContext c{context};
        c.bind("Primary",{Device::MouseButton,0},{},{},false);c.mappings.back().id=1;
        c.bind("Secondary",{Device::MouseButton,1},{},{},false);c.mappings.back().id=2;
        c.bind("SecondaryRelease",{Device::MouseButton,1},{},{Trigger::released()},false);c.mappings.back().id=3;
        c.bind("Middle",{Device::MouseButton,2},{},{},false);c.mappings.back().id=4;
        c.bind("PointerMotion",{Device::MouseAxis,0},{},{},false);c.mappings.back().id=5;
        c.bind("PointerMotion",{Device::MouseAxis,1},{Modifier::swapXY()},{},false);c.mappings.back().id=6;
        c.bind("Pan",{Device::MouseAxis,0},{},{Trigger::chord("Middle")},false);c.mappings.back().id=7;
        c.bind("Pan",{Device::MouseAxis,1},{Modifier::swapXY()},{Trigger::chord("Middle")},false);c.mappings.back().id=8;
        c.bind("Zoom",{Device::MouseWheel,1});c.mappings.back().id=9;
        // Pen pressure as an absolute pointer axis (code 2); reported as `amount` on drag events of pen strokes.
        c.bind("Pressure",{Device::MouseAxis,2},{},{},false);c.mappings.back().id=16;
        for(auto k:{Key::LeftShift,Key::RightShift}){
            c.bind("Shift",{Device::Keyboard,int(k)},{},{},false);c.mappings.back().id=k==Key::LeftShift?10:11;
        }
        // Command is Ctrl or the platform Super (Cmd) key; plain actions do not fire with it held.
        const std::array<Key,4> command{Key::LeftCtrl,Key::RightCtrl,Key::LeftSuper,Key::RightSuper};
        for(size_t i=0;i<command.size();++i){
            c.bind("Command",{Device::Keyboard,int(command[i])},{},{},false);c.mappings.back().id=12+i;
        }
        const auto plain=[]{return std::vector<Trigger>{Trigger::pressed(),Trigger::notChord("Command")};};
        c.bind("Rotate",{Device::Keyboard,int(Key::R)},{},plain());c.mappings.back().id=101;
        c.bind("Delete",{Device::Keyboard,int(Key::Delete)},{},plain());c.mappings.back().id=102;
        c.bind("Delete",{Device::Keyboard,int(Key::Backspace)},{},plain());c.mappings.back().id=103;
        c.bind("Undo",{Device::Keyboard,int(Key::Z)},{},{Trigger::pressed(),Trigger::chord("Command"),Trigger::notChord("Shift")});c.mappings.back().id=105;
        c.bind("Redo",{Device::Keyboard,int(Key::Z)},{},{Trigger::pressed(),Trigger::chord("Command"),Trigger::chord("Shift")});c.mappings.back().id=106;
        c.bind("Redo",{Device::Keyboard,int(Key::Y)},{},{Trigger::pressed(),Trigger::chord("Command")});c.mappings.back().id=107;
        c.bind("Cancel",{Device::Keyboard,int(Key::Escape)},{},{Trigger::pressed()});c.mappings.back().id=104;
        c.bind("HierarchyRename",{Device::Keyboard,int(Key::F2)},{},plain(),false);c.mappings.back().id=108;
        c.bind("HierarchyFocus",{Device::Keyboard,int(Key::F)},{},plain(),false);c.mappings.back().id=109;
        c.bind("HierarchyDuplicate",{Device::Keyboard,int(Key::D)},{},{Trigger::pressed(),Trigger::chord("Command")},false);c.mappings.back().id=110;
        if(!flow_->registerContext(std::move(c)))throw std::logic_error("Panel input context");
        flow_->activateContext(context);
    }
    StudioPanelInput(StudioPanelInput&&)=default;
    StudioPanelInput& operator=(StudioPanelInput&&)=delete;

    auto keyboardBindings()const{
        auto keys=keyboardDefaults;
        for(const auto& m:flow_->context(context)->mappings)
            for(size_t i=0;i<keyboardIds.size();++i)
                if(m.id==keyboardIds[i])keys[i]=Key(m.control.code);
        return keys;
    }
    static Profile keyboardProfile(const std::array<Key,7>& keys){
        Profile p;
        for(size_t i=0;i<keys.size();++i)
            if(keys[i]!=keyboardDefaults[i])p.rebindings.push_back({context,keyboardIds[i],{pfi::Device::Keyboard,int(keys[i]),0}});
        return p;
    }
    // Validate and apply as one transaction against the defaults.
    bool applyKeyboardProfile(const Profile& profile){
        std::set<uint64_t> seen;
        auto keys=keyboardDefaults;
        for(const auto& r:profile.rebindings){
            const auto at=std::find(keyboardIds.begin(),keyboardIds.end(),r.mappingId);
            if(r.context!=context||at==keyboardIds.end()||!seen.insert(r.mappingId).second)return false;
            if(r.control.device!=pfi::Device::Keyboard||r.control.deviceIndex!=0||!rebindable(Key(r.control.code)))return false;
            keys[size_t(at-keyboardIds.begin())]=Key(r.control.code);
        }
        // Existing profiles can already bind F/F2 in another panel. Keep them valid.
        // An explicit plain-key binding must be unique within its owner.
        std::set<Key> unique(keys.begin(),keys.begin()+4);
        if(unique.size()!=4)return false;
        if(keys[4]==keys[5])return false;
        for(size_t i=4;i<6;++i)if(seen.contains(keyboardIds[i]) &&
            (keys[i]==keys[1]||keys[i]==keys[2]||keys[i]==keys[3]))return false;
        if(keys[6]==Key::Z||keys[6]==Key::Y||keys[6]==Key::A||keys[6]==Key::F)return false;
        pfi::InputFlow staged=*StudioPanelInput{}.flow_;
        if(!platform::enhanced_config::applyProfile(staged,profile))return false;
        *flow_=std::move(staged);cancel();
        if(!voiceCommands_.empty())setVoiceCommands(std::vector<pfi::VoiceCommand>(voiceCommands_));
        return true;
    }
    // Voice (InputFlow Stage 67): the panel registers its spoken commands; each becomes an Action "Voice:<id>" bound to
    // Device::Voice in a "PanelVoice" context, so contexts, consumption and rebinding apply as for keys.
    static constexpr const char* voiceContext="PanelVoice";
    void setVoiceCommands(std::vector<pfi::VoiceCommand> commands){
        if(commands.size()>64)throw std::invalid_argument("Too many voice commands");
        auto grammar=std::make_unique<pfi::VoiceGrammar>();
        std::string error;
        for(auto& c:commands)if(!grammar->add(c,&error))throw std::invalid_argument(error);
        pfi::InputContext ctx{voiceContext};
        for(auto& c:commands){
            const auto name="Voice:"+std::to_string(c.id);
            flow_->defineAction({name,pfi::ValueType::Axis1D}); // false when it already exists: kept
            ctx.bind(name,{pfi::Device::Voice,c.id,0});
        }
        flow_->deactivateContext(voiceContext);
        if(!flow_->registerContext(std::move(ctx)))throw std::invalid_argument("Voice context rejected");
        flow_->activateContext(voiceContext,0);
        voiceCommands_=std::move(commands);
        voiceGrammar_=std::move(grammar);
        voice_=std::make_unique<pfi::VoiceInput>(*flow_,*voiceGrammar_,0.f,0);
    }
    const std::vector<pfi::VoiceCommand>& voiceCommands()const{return voiceCommands_;}
    // A final transcript from the platform recognizer. Returns the voice events (empty when nothing matched).
    std::vector<Event> heard(const std::string& text){
        std::vector<Event> out;
        if(!voice_||voice_->heard(text,1.f,true)!=pfi::VoiceStatus::Matched)return out;
        for(const auto& e:flow_->update(0)){
            if(e.phase!=pfi::Phase::Triggered||e.action.rfind("Voice:",0)!=0)continue;
            const int id=std::stoi(e.action.substr(6));
            const auto* m=voice_->last(id);
            if(!m)continue;
            Event v{"voice",lastX_,lastY_,0,0,double(e.value.x),false};
            v.name=m->name;v.slots=m->slots;
            out.push_back(std::move(v));
        }
        return out;
    }
    // Microphone missing or refused, or the user aborted: nothing fires.
    void voiceUnavailable(){if(voice_)voice_->unavailable();flow_->update(0);}
    void voiceCanceled(){if(voice_)voice_->canceled();flow_->update(0);}
    static bool rebindable(Key k){
        return (k>=Key::A&&k<=Key::Z)||(k>=Key::Num0&&k<=Key::Num9)||k==Key::Escape||k==Key::Backspace||
               k==Key::Delete||k==Key::Insert||(k>=Key::F1&&k<=Key::F12);
    }
    // Focus, capture or owner loss: no stale button or half-finished drag survives.
    std::vector<Event> cancel(){
        std::vector<Event> out;
        if(dragging_)out.push_back({"dragCancel",lastX_,lastY_});
        adapter_.focusLost();
        for(int i=0;i<3;++i)flow_->setControl({pfi::Device::MouseButton,i},0.f);
        flow_->update(0);
        primary_=false;dragging_=false;travel_=0;hasPosition_=false;pen_=false;pressure_=1;
        return out;
    }
    // The host can query modifiers after an ordinary list widget activation.
    // These are the same effective actions used for canvas gestures.
    const char* selectionIntent() const {
        if(value("Shift").actuated())return value("Command").actuated()?"extend":"range";
        return value("Command").actuated()?"toggle":"replace";
    }
    static void validate(const std::vector<Sample>& samples){
        if(samples.size()>64)throw std::invalid_argument("Panel input batch limit");
        for(const auto& s:samples)
            if(s.buttons>7||!bounded(s.x,65536)||!bounded(s.y,65536)||!bounded(s.wheel,8192)||
               !std::isfinite(s.seconds)||s.seconds<0||s.seconds>1||!std::isfinite(s.pressure)||s.pressure<-1||s.pressure>1)
                throw std::invalid_argument("Invalid panel input sample");
    }
    std::vector<Event> apply(const std::vector<Sample>& samples,bool annotation=false,bool hierarchy=false){
        using namespace pfi;
        validate(samples);
        std::vector<Event> out;
        for(const auto& s:samples){
            if(s.cancel){auto c=cancel();out.insert(out.end(),c.begin(),c.end());continue;}
            for(size_t i=1;i<s.keys.size();++i)flow_->setControl({Device::Keyboard,int(i)},s.keys[i]?1.f:0.f);
            for(int i=0;i<3;++i)flow_->setControl({Device::MouseButton,i},(s.buttons&(1u<<i))?1.f:0.f);
            double dx=0,dy=0;
            if(s.hasPointer){
                if(hasPosition_){dx=s.x-lastX_;dy=s.y-lastY_;}
                lastX_=s.x;lastY_=s.y;hasPosition_=true;
                flow_->addDelta({Device::MouseAxis,0},float(dx));flow_->addDelta({Device::MouseAxis,1},float(dy));
                pen_=s.pressure>=0;
                flow_->setControl({Device::MouseAxis,2},pen_?float(s.pressure):0.f);
            }
            flow_->addDelta({Device::MouseWheel,1},float(s.wheel));
            const char* command=nullptr;
            bool rotate=false,remove=false,escape=false,secondaryUp=false,undo=false,redo=false;
            for(const auto& e:flow_->update(float(s.seconds))){
                if(e.phase!=Phase::Triggered)continue;
                if(e.action=="Rotate")rotate=true;
                else if(e.action=="Delete")remove=true;
                else if(e.action=="Cancel")escape=true;
                else if(e.action=="SecondaryRelease")secondaryUp=true;
                else if(e.action=="Undo")undo=true;
                else if(e.action=="Redo")redo=true;
                else if(hierarchy&&e.action=="HierarchyRename")command="rename";
                else if(hierarchy&&e.action=="HierarchyFocus")command="focus";
                else if(hierarchy&&e.action=="HierarchyDuplicate")command="duplicate";
            }
            const bool shift=value("Shift").actuated();
            const bool primary=value("Primary").actuated(),middle=value("Middle").actuated(),secondary=value("Secondary").actuated();
            auto emit=[&](const char* kind,double x,double y,double ddx=0,double ddy=0,double amount=0){
                out.push_back({kind,x,y,ddx,ddy,amount,shift});
            };
            // Pen strokes: drag events carry the resolved pressure (at least 0.001 so a feather touch stays a pen
            // sample); mouse drags keep amount 0.
            if(pen_&&primary)pressure_=std::max(0.001,double(value("Pressure").x));
            const double strokeAmount=pen_?pressure_:0;
            // Primary: press, drag beyond the threshold, release. A second button aborts the gesture.
            if(primary&&!primary_){
                pressX_=lastX_;pressY_=lastY_;travel_=0;dragging_=false;
                aborted_=middle||secondary||(annotation&&!s.hasPointer);
                // Drawing starts on the semantic press; tiny marks matter.
                if(annotation&&!aborted_){dragging_=true;emit("dragStart",pressX_,pressY_,0,0,strokeAmount);}
            }
            if(primary&&(middle||secondary)&&!aborted_){
                if(dragging_)emit("dragCancel",lastX_,lastY_);
                aborted_=true;dragging_=false;
            }
            if(primary&&!aborted_){
                const auto motion=value("PointerMotion");
                // Travel is measured from the press point: the pointer jump that arrives with the press itself (an
                // instant click whose move, down and up share one frame) is not a drag.
                travel_=std::max(travel_,std::hypot(lastX_-pressX_,lastY_-pressY_));
                if(!dragging_&&travel_>dragThreshold){dragging_=true;emit("dragStart",pressX_,pressY_,0,0,strokeAmount);}
                if(dragging_&&(motion.x!=0||motion.y!=0))emit("drag",lastX_,lastY_,motion.x,motion.y,strokeAmount);
            }
            if(!primary&&primary_&&!aborted_)emit(dragging_?"dragEnd":"select",lastX_,lastY_,0,0,dragging_?strokeAmount:0);
            if(!primary){dragging_=false;aborted_=false;travel_=0;}
            primary_=primary;
            const auto pan=value("Pan");
            if(pan.actuated())emit("pan",lastX_,lastY_,pan.x,pan.y);
            const auto zoom=value("Zoom");
            if(zoom.actuated())emit("zoom",lastX_,lastY_,0,0,zoom.x);
            if(!annotation&&s.hasPointer&&!s.buttons&&(dx!=0||dy!=0)){
                if(!out.empty()&&out.back().kind=="hover")out.back()={"hover",lastX_,lastY_,0,0,0,shift};
                else emit("hover",lastX_,lastY_);
            }
            if(rotate&&!hierarchy)emit("rotate",lastX_,lastY_);
            if(command&&!dragging_&&!remove&&!escape)emit(command,lastX_,lastY_);
            if(undo&&!dragging_)emit("undo",lastX_,lastY_);
            if(redo&&!dragging_)emit("redo",lastX_,lastY_);
            if(remove&&!dragging_)emit("delete",lastX_,lastY_);
            if(escape||(secondaryUp&&!primary)){
                if(dragging_){emit("dragCancel",lastX_,lastY_);dragging_=false;aborted_=true;}
                else emit("cancel",lastX_,lastY_);
            }
        }
        return out;
    }
private:
    std::unique_ptr<pfi::InputFlow> flow_;
    platform::InputFlowAdapter adapter_;
    std::vector<pfi::VoiceCommand> voiceCommands_;
    std::unique_ptr<pfi::VoiceGrammar> voiceGrammar_;
    std::unique_ptr<pfi::VoiceInput> voice_;
    bool primary_=false,dragging_=false,aborted_=false,hasPosition_=false,pen_=false;
    double pressure_=1;
    double travel_=0,pressX_=0,pressY_=0,lastX_=0,lastY_=0;
    void def(pfi::InputAction a){if(!flow_->defineAction(std::move(a)))throw std::logic_error("Panel input action");}
    pfi::Value value(const char* n)const{const auto* s=flow_->state(n);return s&&s->active?s->value:pfi::Value{};}
    static bool bounded(double v,double limit){return std::isfinite(v)&&std::abs(v)<=limit;}
};
}
