#pragma once
// Host side of studio.panelInput: one StudioPanelInput per (WebView, panel,
// viewport), JSON sample validation, DOM key codes and the user rebinding
// profile. Panels in the trusted shell (Studio's own and installed packages)
// send normalised device samples and receive resolved InputFlow events.
#include "apps/studio-native/StudioPanelInput.h"
#include "engine/markup/MarkupFrameKey.h"
#include "apps/editor/EditorSpeech.h"
#include "engine/data/Json.h"
#include <algorithm>
#include <cstdint>
#include <map>
#include <iterator>
#include <string>
#include <optional>
#include <tuple>
namespace aiverse::studio {
class StudioPanelInputOwners {
public:
    using View=std::uintptr_t;
    static constexpr size_t maxOwners=64;
    static platform::Key domKey(const std::string& code){
        using K=platform::Key;
        if(code.size()==4&&code.rfind("Key",0)==0&&code[3]>='A'&&code[3]<='Z')return K(int(K::A)+code[3]-'A');
        if(code.size()==6&&code.rfind("Digit",0)==0&&code[5]>='0'&&code[5]<='9')return K(int(K::Num0)+code[5]-'0');
        if(code.size()>=2&&code.size()<=3&&code[0]=='F'){
            int n=0;for(size_t i=1;i<code.size();++i){if(code[i]<'0'||code[i]>'9')return K::Unknown;n=n*10+code[i]-'0';}
            if(n>=1&&n<=12)return K(int(K::F1)+n-1);
        }
        static const std::map<std::string,K> named{{"Escape",K::Escape},{"Backspace",K::Backspace},{"Delete",K::Delete},
            {"Insert",K::Insert},{"ShiftLeft",K::LeftShift},{"ShiftRight",K::RightShift},
            {"ControlLeft",K::LeftCtrl},{"ControlRight",K::RightCtrl},{"MetaLeft",K::LeftSuper},{"MetaRight",K::RightSuper}};
        const auto it=named.find(code);
        return it==named.end()?K::Unknown:it->second;
    }
    static std::string domCode(platform::Key k){
        using K=platform::Key;
        if(k>=K::A&&k<=K::Z)return std::string("Key")+char('A'+int(k)-int(K::A));
        if(k>=K::Num0&&k<=K::Num9)return std::string("Digit")+char('0'+int(k)-int(K::Num0));
        if(k>=K::F1&&k<=K::F12)return "F"+std::to_string(int(k)-int(K::F1)+1);
        switch(k){case K::Escape:return "Escape";case K::Backspace:return "Backspace";case K::Delete:return "Delete";
            case K::Insert:return "Insert";default:return "";}
    }
    static std::string identity(const Json& p,const char* key){
        const auto v=p.getStr(key);
        if(!p[key].isString()||v.empty()||v.size()>96||v.find_first_of("\r\n\t")!=std::string::npos||v.find('\0')!=std::string::npos)
            throw std::invalid_argument(std::string("Invalid panel input ")+key);
        return v;
    }
    static std::vector<StudioPanelInput::Sample> readSamples(const Json& p){
        const auto& samples=p["samples"];
        if(!samples.isArray()||samples.size()>64)throw std::invalid_argument("Invalid panel input batch");
        std::vector<StudioPanelInput::Sample> out;
        for(const auto& item:samples.items()){
            if(!item.isObject()||item["cancel"].type()!=Json::Type::Bool)throw std::invalid_argument("Invalid panel input sample");
            StudioPanelInput::Sample s;s.cancel=item.getBool("cancel");
            if(s.cancel){out.push_back(s);continue;}
            auto number=[&](const char* k,double def)->double{
                if(!item.has(k))return def;
                if(!item[k].isNumber())throw std::invalid_argument("Invalid panel input field");
                return item[k].toDouble();
            };
            const double buttons=number("buttons",0);
            if(!std::isfinite(buttons)||buttons<0||buttons>7||std::floor(buttons)!=buttons)throw std::invalid_argument("Invalid panel buttons");
            s.buttons=unsigned(buttons);
            s.hasPointer=item.has("x")||item.has("y");
            if(s.hasPointer&&(!item["x"].isNumber()||!item["y"].isNumber()))throw std::invalid_argument("Invalid panel pointer");
            s.x=number("x",0);s.y=number("y",0);s.wheel=number("wheel",0);s.seconds=number("seconds",0);
            s.pressure=number("pressure",-1);
            const auto& keys=item["keys"];
            if(item.has("keys")&&(!keys.isArray()||keys.size()>32))throw std::invalid_argument("Invalid panel input keys");
            for(const auto& key:keys.items()){
                const auto code=key.isString()?domKey(key.str()):platform::Key::Unknown;
                if(code==platform::Key::Unknown)continue; // unmapped keys stay with ordinary widgets
                s.keys[size_t(code)]=true;
            }
            out.push_back(s);
        }
        StudioPanelInput::validate(out);
        return out;
    }
    static Json eventsJson(const std::vector<StudioPanelInput::Event>& events){
        Json list=Json::array();
        for(const auto& e:events){
            Json j=Json::object();j.set("kind",Json::string(e.kind));
            j.set("x",Json::number(e.x,3));j.set("y",Json::number(e.y,3));
            if(e.dx!=0||e.dy!=0){j.set("dx",Json::number(e.dx,3));j.set("dy",Json::number(e.dy,3));}
            if(e.amount!=0)j.set("amount",Json::number(e.amount,3));
            if(e.shift)j.set("shift",Json::fromBool(true));
            if(!e.name.empty()){
                j.set("name",Json::string(e.name));
                Json slots=Json::object();
                for(const auto& [k,v]:e.slots)slots.set(k,Json::string(v));
                j.set("slots",std::move(slots));
            }
            list.push(std::move(j));
        }
        return list;
    }
    // A blurred or unfocused WebView never advances a gesture; it cancels it.
    Json handle(View sender,bool focused,const Json& p){
        if(!sender||!p.isObject())throw std::invalid_argument("Panel input requires a trusted WebView");
        const auto panel=identity(p,"panel"),viewport=identity(p,"viewport");
        auto samples=readSamples(p);
        auto& owner=acquire(sender,panel,viewport);
        Json result=Json::object();
        if(!focused){
            result.set("events",eventsJson(owner.input.cancel()));
            result.set("focused",Json::fromBool(false));
            return result;
        }
        result.set("events",eventsJson(owner.input.apply(samples,false,panel=="hierarchy"&&viewport=="commands")));
        if(p.getBool("widgetSelection")){
            result.set("selection",Json::string(owner.input.selectionIntent()));
            owner.input.cancel(); // one-shot owner, no held keys across widgets
        }
        return result;
    }
    // studio.panelInput.voice: grammar registration and one push-to-talk session at a time through the OS recognizer
    // (apps/editor/EditorSpeech.h). The transcript reaches the panel only as InputFlow voice events.
    //   {panel, viewport, action:"grammar", commands:[{id,name,patterns:[...]}]}
    //   {panel, viewport, action:"start", language} / "poll" / "stop" / "cancel"
    Json voice(View sender,bool focused,const Json& p){
        namespace speech=editor::speech;
        if(!sender||!p.isObject())throw std::invalid_argument("Panel input requires a trusted WebView");
        const auto panel=identity(p,"panel"),viewport=identity(p,"viewport");
        const auto action=p.getStr("action");
        auto& owner=acquire(sender,panel,viewport);
        Json reply=Json::object();
        reply.set("supported",Json::fromBool(speech::supported()));
        reply.set("phase",Json::string("idle"));
        reply.set("events",Json::array());
        const auto key=std::make_tuple(sender,panel,viewport);
        if(action=="grammar"){
            std::vector<pfi::VoiceCommand> commands;
            const auto& list=p["commands"];
            if(!list.isArray()||list.size()>64)throw std::invalid_argument("Invalid voice commands");
            for(const auto& c:list.items()){
                pfi::VoiceCommand vc{int(c.getInt("id",-1)),c.getStr("name"),{}};
                if(!c["patterns"].isArray()||c["patterns"].size()>16)throw std::invalid_argument("Invalid voice patterns");
                for(const auto& pat:c["patterns"].items()){
                    if(!pat.isString()||pat.str().size()>200)throw std::invalid_argument("Invalid voice pattern");
                    vc.patterns.push_back(pat.str());
                }
                commands.push_back(std::move(vc));
            }
            owner.input.setVoiceCommands(std::move(commands));
            return reply;
        }
        if(action=="start"){
            if(!speech::supported()){owner.input.voiceUnavailable();throw std::runtime_error("Voice input is not available on this system");}
            if(!focused)throw std::runtime_error("Focus the panel to talk");
            if(voiceOwner_||speech::busy())throw std::runtime_error("Another panel or field is using the microphone");
            if(owner.input.voiceCommands().empty())throw std::runtime_error("The panel has no voice commands");
            voiceOwner_=key;
            std::vector<std::string> vocabulary;
            for(const auto& c:owner.input.voiceCommands())
                for(const auto& pat:c.patterns){
                    std::string w;
                    for(char ch:pat+" "){
                        if(ch==' '){if(!w.empty()&&w.front()!='{')vocabulary.push_back(w);w.clear();}
                        else w+=ch;
                    }
                }
            speech::start(speech::localeForLanguage(p.getStr("language","en")),vocabulary);
        }else if(action!="poll"&&action!="stop"&&action!="cancel"){
            throw std::invalid_argument("Unknown voice action");
        }
        if(!voiceOwner_||*voiceOwner_!=key)return reply;
        if(action=="cancel"||!focused){
            speech::cancel();voiceOwner_.reset();owner.input.voiceCanceled();
            reply.set("phase",Json::string("canceled"));
            return reply;
        }
        if(action=="stop")speech::stop();
        if(speech::busy()){
            reply.set("phase",Json::string(speech::recording()?"listening":speech::listening()?"starting":"finishing"));
            reply.set("text",Json::string(speech::transcript()));
            return reply;
        }
        std::string text;
        speech::takeResult(text);
        voiceOwner_.reset();
        const auto error=speech::error();
        reply.set("phase",Json::string("done"));
        reply.set("text",Json::string(text));
        if(!error.empty()){
            owner.input.voiceUnavailable();
            reply.set("error",Json::string(error));
            return reply;
        }
        auto events=owner.input.heard(text);
        reply.set("matched",Json::fromBool(!events.empty()));
        reply.set("events",eventsJson(events));
        return reply;
    }
    // Profile changes apply to every open panel at once, cancelling held gestures.
    bool applyProfile(const StudioPanelInput::Profile& profile){
        StudioPanelInput probe;
        if(!probe.applyKeyboardProfile(profile))return false;
        profile_=profile;
        for(auto& [key,owner]:owners_)owner.input.applyKeyboardProfile(profile_);
        return true;
    }
    void closeSender(View sender){
        if(voiceOwner_&&std::get<0>(*voiceOwner_)==sender){editor::speech::cancel();voiceOwner_.reset();}
        for(auto it=owners_.begin();it!=owners_.end();)it=std::get<0>(it->first)==sender?owners_.erase(it):std::next(it);
    }
    void cancelAll(){
        if(voiceOwner_){editor::speech::cancel();voiceOwner_.reset();}
        for(auto& [key,owner]:owners_){owner.input.cancel();owner.input.voiceCanceled();}
    }
    size_t size()const{return owners_.size();}
    const StudioPanelInput::Profile& profile()const{return profile_;}
private:
    struct Owner{StudioPanelInput input;uint64_t used=0;};
    std::map<std::tuple<View,std::string,std::string>,Owner> owners_;
    StudioPanelInput::Profile profile_;
    uint64_t clock_=0;
    std::optional<std::tuple<View,std::string,std::string>> voiceOwner_; // the panel holding the microphone
    Owner& acquire(View sender,const std::string& panel,const std::string& viewport){
        const auto key=std::make_tuple(sender,panel,viewport);
        auto it=owners_.find(key);
        if(it==owners_.end()){
            if(owners_.size()>=maxOwners){
                auto oldest=owners_.begin();
                for(auto o=owners_.begin();o!=owners_.end();++o)if(o->second.used<oldest->second.used)oldest=o;
                owners_.erase(oldest);
            }
            it=owners_.try_emplace(key).first;
            if(!profile_.rebindings.empty())it->second.input.applyKeyboardProfile(profile_);
        }
        it->second.used=++clock_;
        return it->second;
    }
};

// Private owner for a currently captured MARKUP surface. Reuses the ordinary
// StudioPanelInput resolver; never admits a second physical action resolver.
class StudioMarkupPanelInput {
public:
    using View=StudioPanelInputOwners::View;
    void start(View sender,std::string lease,const StudioPanelInput::Profile& profile){
        clear();owner_=sender;lease_=std::move(lease);setProfile(profile);
    }
    void clear(){
        if(owner_)(void)input_.cancel();
        owner_=0;lease_.clear();frame_={};needsNeutral_=true;pendingCancel_=false;
    }
    void retire(View sender){if(sender&&sender==owner_)clear();}
    void setProfile(const StudioPanelInput::Profile& profile){
        if(!input_.applyKeyboardProfile(profile))throw std::invalid_argument("Invalid MARKUP panel profile");
        needsNeutral_=true;pendingCancel_=true;
    }
    Json handle(View sender,bool focused,const std::string& lease,markup::FrameKey key,const Json& p){
        if(!owner_||sender!=owner_||lease_.empty()||lease!=lease_||!key.valid()||
           !p["frameEpoch"].isString()||!p["serial"].isString()||
           p.getStr("frameEpoch")!=std::to_string(key.epoch)||p.getStr("serial")!=std::to_string(key.serial))
            throw std::runtime_error("MARKUP drawing view, lease or frame changed");
        const auto samples=StudioPanelInputOwners::readSamples(p);
        if(frame_!=key){
            (void)input_.cancel();frame_=key;needsNeutral_=true;pendingCancel_=true;
        }
        Json result=Json::object();
        if(!focused){
            (void)input_.cancel();needsNeutral_=true;pendingCancel_=true;
            result.set("drawingEvents",Json::array());
            result.set("drawingFocused",Json::fromBool(false));
            return result;
        }
        std::vector<StudioPanelInput::Event> out;
        if(pendingCancel_){out.push_back({"dragCancel",0,0});pendingCancel_=false;}
        std::vector<StudioPanelInput::Sample> admitted;
        for(const auto& sample:samples){
            if(sample.cancel){needsNeutral_=false;admitted.push_back(sample);continue;}
            if(needsNeutral_){
                // A remap/focus/frame transition must not synthesize a press
                // from either a held button or a held keyboard action.
                if(sample.buttons!=0||std::any_of(sample.keys.begin(),sample.keys.end(),[](bool held){return held;}))continue;
                needsNeutral_=false;
            }
            admitted.push_back(sample);
        }
        auto events=input_.apply(admitted,true);
        out.insert(out.end(),std::make_move_iterator(events.begin()),std::make_move_iterator(events.end()));
        result.set("drawingEvents",StudioPanelInputOwners::eventsJson(out));
        return result;
    }
private:
    StudioPanelInput input_;
    View owner_=0;
    std::string lease_;
    markup::FrameKey frame_{};
    bool needsNeutral_=true,pendingCancel_=false;
};
}
