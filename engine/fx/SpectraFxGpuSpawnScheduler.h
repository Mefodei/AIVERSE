// SpectraFX GPU emitter scheduler. Presentation-only, independent of the game,
// ECS authority and graphics backends. The caller provides a safe-point spawn
// callback; failed GPU allocations are dropped rather than replayed later.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include "../render/Math3D.h"
#include "ParticleSystem.h"
#include "FxSpawnBasis.h"
#include "FxLiveEmission.h"
#include <optional>

namespace aiverse::fx {

struct SpectraFxGpuSpawnSettings {
    float particlesPerSecond=0;
    float particlesPerMeter=0;
    uint32_t startupBurst=0;
    float lifetime=1;
    float speed=1;
    float spread=0;
    uint32_t seed=1;
    // Each frame's burst/rate emission is capped before GPU allocation.
    uint32_t maxSpawnsPerFrame=256;
    FxShape shape=FxShape::Point;
    float radius=0;
};

struct SpectraFxGpuSpawnStats {
    uint64_t requested=0,accepted=0,dropped=0;
};

struct SpectraFxGpuSpawnState {
    SpectraFxGpuSpawnSettings settings_{};
    LiveSpawnEmissionData liveRevision_{};
    SpectraFxGpuSpawnStats stats_{};
    render::float3 previous_{};
    double rateCarry_=0,distanceCarry_=0;
    uint32_t rng_=1;
    bool started_=false;
};

// Standalone callers own one value. Arena systems pass the live component
// directly to the same functions, including RNG and fractional carries.
class SpectraFxGpuSpawnScheduler {
    SpectraFxGpuSpawnState state_{};
public:
    // Constructor does not perform actual GPU uploads.
    bool configure(const SpectraFxGpuSpawnSettings& settings) {return configureState(state_,settings);}
    static bool configureState(SpectraFxGpuSpawnState& state,const SpectraFxGpuSpawnSettings& settings) {
        switch(settings.shape) {
        case FxShape::Point:
            if(settings.radius!=0) return false;
            break;
        case FxShape::Ring: case FxShape::Disc: case FxShape::Sphere:
            if(!std::isfinite(settings.radius) || settings.radius<=0) return false;
            break;
        default: return false;
        }
        if(!std::isfinite(settings.particlesPerSecond) ||
           !std::isfinite(settings.particlesPerMeter) ||
           !std::isfinite(settings.lifetime) || !std::isfinite(settings.speed) ||
           !std::isfinite(settings.spread) ||
           settings.particlesPerSecond<0 || settings.particlesPerSecond>100000 ||
           settings.particlesPerMeter<0 || settings.particlesPerMeter>100000 ||
           settings.lifetime<=0 || settings.lifetime>3600 ||
           settings.speed<0 || settings.speed>10000 ||
           settings.spread<0 || settings.spread>1 ||
           settings.maxSpawnsPerFrame==0 || settings.maxSpawnsPerFrame>65536)
            return false;
        state.settings_=settings;
        resetState(state);
        LiveSpawnEmissionRevision::activate(state.liveRevision_);
        return true;
    }
    void reset() {resetState(state_);}
    static void resetState(SpectraFxGpuSpawnState& state) {
        auto& [settings_,liveRevision_,stats_,previous_,rateCarry_,distanceCarry_,rng_,started_]=state;
        liveRevision_={};
        rateCarry_=distanceCarry_=0;
        rng_=settings_.seed ? settings_.seed : 1u;
        started_=false;
        previous_={};
        stats_={};
    }
    LiveSpawnEmission liveEmissionValue()const noexcept {return emissionValue(state_);}
    static LiveSpawnEmission emissionValue(const SpectraFxGpuSpawnState& state) noexcept {
        const auto& settings_=state.settings_;
        return {settings_.particlesPerSecond,settings_.particlesPerMeter,settings_.lifetime,settings_.speed,settings_.spread};
    }
    std::optional<LiveSpawnEmissionTarget> liveEmissionTarget(std::string name)const {
        return emissionTarget(state_,std::move(name));
    }
    static std::optional<LiveSpawnEmissionTarget> emissionTarget(const SpectraFxGpuSpawnState& state,std::string name){
        const auto& revision=state.liveRevision_;
        if(!revision.publication_||!emissionValue(state).valid())return {};
        return LiveSpawnEmissionTarget{revision.publication_,revision.version_,emissionValue(state),std::move(name)};
    }
    bool publishLiveEmission(uint64_t publication,uint64_t version,const LiveSpawnEmission& value)noexcept{
        return publishEmission(state_,publication,version,value);
    }
    static bool publishEmission(SpectraFxGpuSpawnState& state,uint64_t publication,uint64_t version,const LiveSpawnEmission& value)noexcept{
        if(!value.valid()||!LiveSpawnEmissionRevision::advance(state.liveRevision_,publication,version))return false;
        auto& settings_=state.settings_;
        // Never call configure/reset here. Carries (fractional particle
        // units), RNG, previous pose, started flag and counters stay intact.
        settings_.particlesPerSecond=value.particlesPerSecond;
        settings_.particlesPerMeter=value.particlesPerMeter;
        settings_.lifetime=value.particleLifetime;
        settings_.speed=value.particleSpeed;
        settings_.spread=value.spread;
        return true;
    }
    void invalidateLiveEmission()noexcept{state_.liveRevision_={};}
    void pauseDistanceTracking(render::float3 pos) {
        state_.previous_=pos;
        state_.started_=true;
    }

    template<class Emit>
    bool tick(float dt,render::float3 position,render::float3 direction,
              float spawnScale,Emit&& emit) {
        return tickState(state_,dt,position,direction,spawnScale,std::forward<Emit>(emit));
    }
    template<class Emit>
    static bool tickState(SpectraFxGpuSpawnState& state,float dt,render::float3 position,
                          render::float3 direction,float spawnScale,Emit&& emit) {
        auto& [settings_,liveRevision_,stats_,previous_,rateCarry_,distanceCarry_,rng_,started_]=state;
        if(!std::isfinite(dt) || dt<0 || dt>0.1f ||
           !finite(position) || !finite(direction) ||
           !std::isfinite(spawnScale) || spawnScale<0 || spawnScale>1)
            return false;
        const render::float3 start=started_ ? previous_ : position;
        const bool first=!started_;
        previous_=position;
        started_=true;
        float distance=0;
        if(!first) {
            const float dx=position.x-start.x,dy=position.y-start.y,dz=position.z-start.z;
            distance=std::sqrt(dx*dx+dy*dy+dz*dz);
        }
        if(!std::isfinite(distance)) return false;

        const double rate=rateCarry_+double(dt)*settings_.particlesPerSecond*spawnScale;
        const double length=distanceCarry_+double(distance)*settings_.particlesPerMeter*spawnScale;
        const uint32_t rateCount=uint32_t(std::min(65536.0,std::floor(rate)));
        const uint32_t distanceCount=uint32_t(std::min(65536.0,std::floor(length)));
        rateCarry_=rate-std::floor(rate);
        distanceCarry_=length-std::floor(length);
        // Initial burst fires only on the first valid tick; no startup
        // teleport can accidentally generate an enormous distance burst.
        const uint64_t burst=first ? uint64_t(std::floor(double(settings_.startupBurst)*spawnScale)) : 0;
        const uint64_t desired=uint64_t(rateCount)+distanceCount+burst;
        const uint32_t capped=uint32_t(std::min<uint64_t>(desired,settings_.maxSpawnsPerFrame));
        stats_.requested+=desired;
        stats_.dropped+=desired-capped;
        const float lengthSquared=direction.x*direction.x+
                                  direction.y*direction.y+direction.z*direction.z;
        render::float3 dir{0,1,0};
        if(lengthSquared>1e-12f) {
            const float inv=1/std::sqrt(lengthSquared);
            dir={direction.x*inv,direction.y*inv,direction.z*inv};
        }
        render::float3 tangent{},bitangent{};
        if(capped && (settings_.shape==FxShape::Disc || settings_.shape==FxShape::Ring))
            detail::basisFrom(dir,tangent,bitangent);
        for(uint32_t i=0;i<capped;++i) {
            // Rate and burst spawn at the current location; distance-born
            // particles interpolate along the last movement segment.
            render::float3 spawnPosition=position;
            if(i>=burst+rateCount && distanceCount) {
                const float t=(float(i-burst-rateCount)+0.5f)/float(distanceCount);
                spawnPosition={start.x+(position.x-start.x)*t,
                               start.y+(position.y-start.y)*t,
                               start.z+(position.z-start.z)*t};
            }
            // Sample once before either backend receives the seed. Point
            // effects consume exactly the original RNG sequence.
            if(settings_.shape!=FxShape::Point) {
                const float angle=6.283185307179586f*random01(rng_);
                const float x=std::cos(angle),z=std::sin(angle);
                if(settings_.shape==FxShape::Sphere) {
                    const float y=2*random01(rng_)-1;
                    const float ring=std::sqrt(std::max(0.0f,1-y*y));
                    const float r=settings_.radius*std::cbrt(random01(rng_));
                    spawnPosition=spawnPosition+render::float3{x*ring,y,z*ring}*r;
                } else {
                    const float r=settings_.shape==FxShape::Disc
                        ? settings_.radius*std::sqrt(random01(rng_)) : settings_.radius;
                    spawnPosition=spawnPosition+(tangent*x+bitangent*z)*r;
                }
            }
            const float jitter=settings_.spread;
            const render::float3 velocity={
                settings_.speed*(dir.x+jitter*(random01(rng_)*2-1)),
                settings_.speed*(dir.y+jitter*(random01(rng_)*2-1)),
                settings_.speed*(dir.z+jitter*(random01(rng_)*2-1))
            };
            if(emit(spawnPosition,velocity,settings_.lifetime)) ++stats_.accepted;
            else ++stats_.dropped;
        }
        return true;
    }

    const SpectraFxGpuSpawnStats& stats() const {return state_.stats_;}
    const SpectraFxGpuSpawnSettings& settings() const {return state_.settings_;}

private:
    static bool finite(render::float3 v) {
        return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);
    }
    static float random01(uint32_t& rng_) {
        rng_^=rng_<<13; rng_^=rng_>>17; rng_^=rng_<<5;
        return float(rng_&0x00ffffffu)/16777216.0f;
    }

};

inline float spectraFxSpawnQualityScale(FxQuality quality) {
    switch(quality) {
    case FxQuality::Off: return 0;
    case FxQuality::Low: return 0.4f;
    case FxQuality::Medium: return 0.7f;
    case FxQuality::High: return 1.0f;
    }
    return 0;
}

} // namespace aiverse::fx
