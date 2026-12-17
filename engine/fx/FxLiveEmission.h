#pragma once
#include <cmath>
#include <atomic>
#include <limits>
#include <cstdint>
#include <string>
namespace aiverse::fx {
// Future births only. Absolute values, independent of render appearance.
// No program replacement, burst replay, RNG or scheduler reset.
struct LiveGraphEmission {
    float burstsPerSecond=0,particleLifetime=1,particleSpeed=1;
    friend bool operator==(const LiveGraphEmission&,const LiveGraphEmission&)=default;
    bool valid()const noexcept {
        return std::isfinite(burstsPerSecond)&&burstsPerSecond>=0&&burstsPerSecond<=120&&
            std::isfinite(particleLifetime)&&particleLifetime>=.01f&&particleLifetime<=60.f&&
            std::isfinite(particleSpeed)&&particleSpeed>=0&&particleSpeed<=500.f;
    }
};
struct LiveGraphEmissionTarget {
    uint64_t publication=0,version=0;
    LiveGraphEmission value{};
    std::string name;
};
// Scheduler-native particle rates are not graph bursts. Keep a distinct
// address and value schema, using the existing scheduler's authored bounds.
struct LiveSpawnEmission {
    float particlesPerSecond=0,particlesPerMeter=0,particleLifetime=1,particleSpeed=1,spread=0;
    friend bool operator==(const LiveSpawnEmission&,const LiveSpawnEmission&)=default;
    bool valid()const noexcept {
        return std::isfinite(particlesPerSecond)&&particlesPerSecond>=0&&particlesPerSecond<=100000&&
            std::isfinite(particlesPerMeter)&&particlesPerMeter>=0&&particlesPerMeter<=100000&&
            std::isfinite(particleLifetime)&&particleLifetime>0&&particleLifetime<=3600&&
            std::isfinite(particleSpeed)&&particleSpeed>=0&&particleSpeed<=10000&&
            std::isfinite(spread)&&spread>=0&&spread<=1;
    }
};
struct LiveSpawnEmissionTarget {
    uint64_t publication=0,version=0;
    LiveSpawnEmission value{};
    std::string name;
};
// Separate address namespace (spawn-effect) with process-monotonic identity.
// A successful edit changes only the revision and the scheduler settings.
struct LiveSpawnEmissionData {
    uint64_t publication_=0,version_=1;
};
class LiveSpawnEmissionRevision {
    LiveSpawnEmissionData state_{};
public:
    void activate() noexcept {activate(state_);}
    static void activate(LiveSpawnEmissionData& data) noexcept {
        data={};
        auto n=serial_.load(std::memory_order_relaxed);
        while(n!=std::numeric_limits<uint64_t>::max()){
            if(serial_.compare_exchange_weak(n,n+1,std::memory_order_relaxed)){
                data.publication_=n+1;return;
            }
        }
    }
    void reset() noexcept {state_={};}
    uint64_t publication()const noexcept{return state_.publication_;}
    uint64_t version()const noexcept{return state_.version_;}
    bool advance(uint64_t publication,uint64_t version)noexcept{
        return advance(state_,publication,version);
    }
    static bool advance(LiveSpawnEmissionData& data,uint64_t publication,uint64_t version)noexcept{
        auto& [publication_,version_]=data;
        if(!publication_||publication!=publication_||version!=version_||
           version_==std::numeric_limits<uint64_t>::max())return false;
        ++version_;return true;
    }
private:
    inline static std::atomic<uint64_t> serial_{0};

};
} // namespace aiverse::fx
