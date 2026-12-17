// Sectioned overlay animation, reusable across any game and cinematics.
// Local animation tracks only: never authoritatively commits damage/movement.
#pragma once
#include "AnimationPlayback.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace aiverse::lib::animation {
struct MontageSection {
    std::string name;
    int clip=-1;
    float begin=0, end=0; // source-clip seconds
    int next=-1; // -1: stop; >=0: section index (may loop)
    std::vector<AnimationNotifyKey> notifies; // source-clip seconds
};
struct MontageDefinition {
    const render::Model* model=nullptr; // host guarantees lifetime
    std::string slot;
    int maskRoot=-1; // -1 full body, otherwise subtree mask
    float blendIn=0.1f, blendOut=0.1f;
    std::vector<MontageSection> sections;
    std::vector<uint8_t> mask;

    static std::shared_ptr<const MontageDefinition> compile(MontageDefinition d) {
        if (!d.model || d.slot.empty() || d.slot.size()>128 ||
            d.sections.empty() || d.sections.size()>128 ||
            d.blendIn<0 || d.blendOut<0 ||
            !std::isfinite(d.blendIn) || !std::isfinite(d.blendOut))
            throw std::invalid_argument("montage: invalid definition");
        std::set<std::string> names;
        for (const auto& sec:d.sections) {
            if (sec.name.empty() || !names.insert(sec.name).second ||
                sec.clip<0 || size_t(sec.clip)>=d.model->clips.size() ||
                !std::isfinite(sec.begin) || !std::isfinite(sec.end) ||
                sec.begin<0 || sec.end<=sec.begin ||
                sec.end>d.model->clips[size_t(sec.clip)].duration ||
                sec.next < -1 || sec.next>=int(d.sections.size()))
                throw std::invalid_argument("montage: invalid section");
            for (const auto& key:sec.notifies)
                if (key.name.empty() || !std::isfinite(key.time) ||
                    key.time<sec.begin || key.time>sec.end)
                    throw std::invalid_argument("montage: invalid notify");
        }
        if (d.maskRoot>=int(d.model->nodes.size()))
            throw std::invalid_argument("montage: invalid bone mask");
        if (d.maskRoot>=0) d.mask=render::subtreeMask(*d.model,d.maskRoot);
        return std::make_shared<const MontageDefinition>(std::move(d));
    }
};
struct MontagePlayback {
    std::shared_ptr<const MontageDefinition> definition_;
    int section_=-1;
    float time_=0,speed_=1;
    bool enter_=false,active_=false;
    std::vector<AnimationNotifyEvent> events_;
    std::string error_;
};

class MontagePlayer {
    MontagePlayback playback_;
public:
    bool play(std::shared_ptr<const MontageDefinition> definition, int section=0, float speed=1.f) {
        return play(playback_, std::move(definition), section, speed);
    }
    void stop() { stop(playback_); }
    bool active() const { return active(playback_); }
    int section() const { return section(playback_); }
    float time() const { return time(playback_); }
    const std::string& slot() const { return slot(playback_); }
    const std::string& error() const { return error(playback_); }
    const std::vector<AnimationNotifyEvent>& events() const { return events(playback_); }
    void update(float dt) { update(playback_, dt); }
    bool apply(const render::Model& model,render::Pose& pose) const { return apply(playback_, model, pose); }

    // Reusing the same slot should be enforced by the owning ECS adapter.
    static bool play(MontagePlayback& data, std::shared_ptr<const MontageDefinition> definition,
              int section=0, float speed=1.f) {
        if (!definition || section<0 ||
            section>=int(definition->sections.size()) ||
            !(speed>0) || !std::isfinite(speed)) return false;
        data.definition_=std::move(definition);
        data.section_=section;
        data.time_=data.definition_->sections[size_t(section)].begin;
        data.speed_=speed;
        data.enter_=true;
        data.active_=true;
        data.events_.clear();
        data.error_.clear();
        return true;
    }
    static void stop(MontagePlayback& data) {data.active_=false;data.events_.clear();}
    static bool active(const MontagePlayback& data) {return data.active_;}
    static int section(const MontagePlayback& data) {return data.active_?data.section_:-1;}
    static float time(const MontagePlayback& data) {return data.time_;}
    static const std::string& slot(const MontagePlayback& data) {
        static const std::string empty;
        return data.definition_?data.definition_->slot:empty;
    }
    static const std::string& error(const MontagePlayback& data) {return data.error_;}
    static const std::vector<AnimationNotifyEvent>& events(const MontagePlayback& data) {return data.events_;}
    static void update(MontagePlayback& data, float dt) {
        data.events_.clear();
        if (!data.active_ || !std::isfinite(dt) || dt<=0) return;
        float remaining=dt*data.speed_;
        if (!std::isfinite(remaining)) { stop(data); data.error_="invalid playback time"; return; }
        for (int transitions=0;data.active_ && remaining>0; ++transitions) {
            if (transitions>=64) {
                stop(data);data.error_="section transition budget exceeded";return;
            }
            const auto& sec=data.definition_->sections[size_t(data.section_)];
            const float step=std::min(remaining,std::max(0.f,sec.end-data.time_));
            const float from=data.enter_?std::nextafter(data.time_,-INFINITY):data.time_;
            const auto crossings=clipNotifies(sec.notifies,
                data.definition_->model->clips[size_t(sec.clip)].duration,
                from,double(data.time_+step),false,4096-data.events_.size());
            if (!crossings) {stop(data);data.error_="notify overflow";return;}
            for (const auto& ev:*crossings) data.events_.push_back(ev);
            data.enter_=false;
            data.time_+=step;
            remaining-=step;
            if (data.time_+1.e-6f<sec.end) break;
            if (sec.next<0) {data.active_=false; break;}
            data.section_=sec.next;
            data.time_=data.definition_->sections[size_t(data.section_)].begin;
            data.enter_=true;
        }
    }
    // Override blending of the played clip's channels into the graph pose.
    // Skipped if clip finished/asset incompatible. Must execute after graph
    // evaluation and BEFORE skeletal palette preparation.
    static bool apply(const MontagePlayback& data, const render::Model& model,render::Pose& pose) {
        if (!data.active_ || !data.definition_ || data.definition_->model!=&model ||
            pose.size()!=model.nodes.size()) return false;
        const auto& sec=data.definition_->sections[size_t(data.section_)];
        float weight=1.f;
        if (data.definition_->blendIn>0)
            weight=std::min(weight,(data.time_-sec.begin)/data.definition_->blendIn);
        if (sec.next<0 && data.definition_->blendOut>0)
            weight=std::min(weight,(sec.end-data.time_)/data.definition_->blendOut);
        weight=std::clamp(weight,0.f,1.f);
        if (weight<=0) return false;
        const auto* mask=data.definition_->mask.empty()?nullptr:&data.definition_->mask;
        render::sampleClip(model.clips[size_t(sec.clip)],data.time_,pose,weight,mask);
        return true;
    }
};
} // namespace aiverse::lib::animation
