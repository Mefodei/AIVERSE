#pragma once
#include <array>
#include <atomic>
#include <limits>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace aiverse::fx {
// Presentation multipliers only. No particle, instance, emitter clock,
// collision, or definition mutation. Values are absolute multipliers.
struct LiveFxAppearance {
    std::array<float,4> tint{1,1,1,1};
    float size=1;
    friend bool operator==(const LiveFxAppearance&,const LiveFxAppearance&)=default;
    bool valid()const noexcept {
        for(float c:tint)if(!std::isfinite(c)||c<0||c>1)return false;
        return std::isfinite(size)&&size>=0.25f&&size<=4.f;
    }
};
struct LiveFxTarget {
    int effect=-1;
    std::uint64_t publication=0,version=0;
    LiveFxAppearance appearance;
    std::uint32_t particles=0;
    std::string name;
    std::uint32_t cells=0; // gas volume targets; never a particle count
    bool sourceOnly=false; // logical graph source; exact live count unavailable
};
// Independent GPU presentation owner identity, never reused across host recreation.
struct LiveGpuFxAppearanceData {
    std::uint64_t publication_=0,version_=1;
    LiveFxAppearance value_{};
};
class LiveGpuFxAppearanceState {
    LiveGpuFxAppearanceData state_{};
public:
    void activate() noexcept {activate(state_);}
    static void activate(LiveGpuFxAppearanceData& data) noexcept {
        data={};
        auto n=serial_.load(std::memory_order_relaxed);
        while(n!=std::numeric_limits<std::uint64_t>::max()) {
            if(serial_.compare_exchange_weak(n,n+1,std::memory_order_relaxed)) {
                data.publication_=n+1;return;
            }
        }
    }
    void reset() noexcept {state_={};}
    std::uint64_t publication()const noexcept{return state_.publication_;}
    std::uint64_t version()const noexcept{return state_.version_;}
    const LiveFxAppearance& value()const noexcept{return state_.value_;}
    bool publish(std::uint64_t publication,std::uint64_t version,const LiveFxAppearance& value) noexcept {
        return publish(state_,publication,version,value);
    }
    static bool publish(LiveGpuFxAppearanceData& data,std::uint64_t publication,std::uint64_t version,const LiveFxAppearance& value) noexcept {
        auto& [publication_,version_,value_]=data;
        if(!publication_||publication!=publication_||version!=version_||
           version_==std::numeric_limits<std::uint64_t>::max()||!value.valid())return false;
        value_=value;++version_;return true;
    }
private:
    inline static std::atomic<std::uint64_t> serial_{0};

};
} // namespace aiverse::fx
