#pragma once
// Native drawable capture arbitration: one slot per owning device. Cancellation
// of a UI request does not release an already submitted GPU capture.
#include "engine/markup/MarkupFrameKey.h"
#include <atomic>
#include <cstddef>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace aiverse::studio {
// Metal chooses whether a drawable can be copied when it is acquired.
// Cover acquisition through submission, including a refused redraw or early
// return. The backend retains in-flight copies independently of the UI policy.
template<class Device,class Host>
class StudioMarkupDrawable {
public:
    StudioMarkupDrawable(Device& device,const Host& host,bool requested)
        :device_(device),host_(host),temporary_(requested&&!host.uiReadsScreen()) {
        if(temporary_)device_.setScreenReadable(true);
    }
    ~StudioMarkupDrawable(){if(temporary_)device_.setScreenReadable(host_.uiReadsScreen());}
    StudioMarkupDrawable(const StudioMarkupDrawable&)=delete;
    StudioMarkupDrawable& operator=(const StudioMarkupDrawable&)=delete;
private:
    Device& device_;
    const Host& host_;
    bool temporary_;
};

class StudioCaptureSlot {
public:
    struct Ticket { std::atomic<bool> done{false}; };
    using Lease=std::shared_ptr<Ticket>;
    bool busy() const noexcept { return pending_&&!pending_->done.load(std::memory_order_acquire); }
    Lease acquire() {
        if(busy())return {};
        pending_=std::make_shared<Ticket>();return pending_;
    }
    // Callback may execute after the surface or the UI request is gone.
    struct Complete {
        Lease ticket;
        ~Complete(){if(ticket)ticket->done.store(true,std::memory_order_release);}
    };
private:
    Lease pending_; // render-owner access only
};
struct StudioMarkupFrame {
    markup::FrameKey key{};
    std::uint64_t tick=0;
    std::vector<std::uint8_t> rgba;
    static constexpr std::size_t MaxPixels=8388608;
    static bool validKey(markup::FrameKey k) noexcept {
        return k.valid()&&k.width<=4096&&k.height<=4096&&k.width<=MaxPixels/k.height;
    }
};
// Match the immutable producer frame and local ECS world before publishing
// generational owner references. The caller supplies the real ECS alive check.
template<class Owners,class Alive>
bool studioMarkupOwnersCurrent(markup::FrameKey producer,markup::FrameKey current,
                              std::uint64_t world,const Owners& owners,Alive&& alive) {
    if(!current.valid()||producer!=current||!world||owners.empty())return false;
    for(const auto& owner:owners) {
        const auto index=std::uint32_t(owner.entity),generation=std::uint32_t(owner.entity>>32);
        if(owner.world!=world||index==UINT32_MAX||!alive(index,generation))return false;
    }
    return true;
}
class StudioMarkupReadback {
public:
    StudioMarkupReadback(markup::FrameKey key,std::uint64_t tick):key_(key),tick_(tick){}
    void finish(std::uint64_t serial,int w,int h,std::vector<std::uint8_t> pixels) {
        std::lock_guard lock(mutex_);
        if(done_)return;
        done_=true;
        if(!StudioMarkupFrame::validKey(key_)||serial!=key_.serial||w!=int(key_.width)||h!=int(key_.height)||
           pixels.size()!=std::size_t(key_.width)*key_.height*4)return;
        frame_=StudioMarkupFrame{key_,tick_,std::move(pixels)};
    }
    bool ready() const {std::lock_guard lock(mutex_);return done_;}
    std::optional<StudioMarkupFrame> take(std::uint64_t epoch,std::uint64_t tick,bool paused) {
        std::lock_guard lock(mutex_);
        if(!done_||consumed_)return {};
        consumed_=true;
        if(!paused||epoch!=key_.epoch||tick!=tick_){frame_.reset();return {};}
        return std::exchange(frame_,{});
    }
private:
    const markup::FrameKey key_;
    const std::uint64_t tick_;
    mutable std::mutex mutex_;
    bool done_=false,consumed_=false;
    std::optional<StudioMarkupFrame> frame_;
};
} // namespace aiverse::studio
