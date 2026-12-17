#pragma once
#include "engine/render/Math3D.h"
#include "engine/sim/SystemAccess.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <functional>
#include <span>
#include <vector>
#include <array>

namespace aiverse::cloth {
using Vec = render::float3;
// Presentation-only XPBD. Units: metres, kg, seconds. No lockstep simulation dependency.
struct Settings {
    int cells=24, substeps=2, iterations=4;
    float width=3, height=3, mass=0.3f;
    float stretchCompliance=1e-7f, bendCompliance=0.002f;
    float damping=1.5f, thickness=0.02f;
};
struct Edge { uint32_t a,b; float rest,compliance; bool bend; };
class Grid {
public:
    explicit Grid(Settings settings);
    const Settings settings;
    std::vector<Vec> rest;
    std::vector<Edge> edges;
};
struct Capsule { Vec a,b; float radius=0.5f; }; // a==b is a sphere; cloth-local coordinates
struct Environment {
    Vec gravity{0,-9.81f,0}, wind{0,0,3}; // wind is a prescribed acceleration, not aerodynamic flow
    float floor=-3.2f;
    std::span<const Capsule> capsules; // at most 32; invalid colliders are ignored
};
struct SleepSettings {
    bool enabled=true;
    float speedThreshold=.01f, displacementThreshold=.0005f, quietSeconds=.5f;
    bool operator==(const SleepSettings&)const=default;
};
// Presentation-world component. The grid is immutable and shared. No
// borrowed collider memory or native solver pointers survive a frame.
struct ClothState {
    explicit ClothState(std::shared_ptr<const Grid> grid,Vec origin={});
    bool sleeping()const{return sleeping_;} // GPU status arrives asynchronously
    const SleepSettings& sleepSettings()const{return sleep_;}
    const Grid& grid()const{return *grid_;}
    std::span<const Vec> positions()const{return externalState_?std::span<const Vec>{}:std::span<const Vec>(p_);}
    bool cpuStateAvailable()const{return !externalState_;}
    Vec origin()const{return origin_;}
    float windScale=1; // finite host-supplied gust multiplier
    bool active=true; // host-controlled culling; inactive cloth freezes (no hidden catch-up)
private:
    friend class Cloth;
    friend class Renderer;
    friend class TemporalLod;
    friend class Batch;
    friend class GpuSolver;
    SleepSettings sleep_;
    bool sleeping_=false, wakePending_=true, forceNext_=false, inputValid_=false, wasActive_=true;
    // CPU: quiet duration. GPU proxy: elapsed since wake, guarding shared sleep histories.
    float quietTime_=0, motionSpeed2_=0, lastWindScale_=1;
    uint64_t sleepRevision_=1;
    Environment lastEnvironment_;
    size_t lastCapsuleCount_=0;
    std::array<Capsule,32> lastCapsules_{};
    bool externalState_=false;
    uint64_t fingerprint_=0;
    bool fingerprintValid_=false;
    std::shared_ptr<const uint8_t> proofOwner_;
    uint64_t proofId_=0;
    std::shared_ptr<const Grid> grid_;
    Vec origin_,pinOffset_{};
    std::vector<Vec> p_,previous_,velocity_;
    std::vector<float> lambda_,weights_;
};

// Compatibility facade for the existing standalone batch and GPU APIs.
class Cloth : public ClothState {
public:
    explicit Cloth(std::shared_ptr<const Grid> grid, Vec origin={});
    void reset();
    void wake(); // explicit touch/impulse notification; also forces the next LOD update
    bool setSleepSettings(SleepSettings);
    void step(float dt,const Environment& environment);
    void movePins(Vec offset); // local offset of the pinned top edge
    float maxStretch()const;
    bool healthy()const;
    static void stepState(ClothState&,float,const Environment&);
private:
    friend class Renderer;
    friend class TemporalLod;
    friend class Batch;
    friend class GpuSolver;
    void recordStep(float,const Environment&);
    void prepareSleep(const Environment&);
    void observeMotion(float dt,float speed2);
    uint64_t fingerprint();
    bool sameState(const Cloth&) const;
    static void wakeState(ClothState&);
    static void prepareState(ClothState&,const Environment&);
    static void observeState(ClothState&,float,float);
    static void recordState(ClothState&,float,const Environment&);
    static uint64_t stateFingerprint(ClothState&);
};
struct ClothSystem {
    static SystemAccess access(){
        return SystemAccess::named("cloth.step").write<ClothState>().stage("presentation");
    }
    static void step(World& presentation,float dt,const Environment& env){
        presentation.eachExisting<ClothState>([&](Entity,ClothState& state){
            Cloth::stepState(state,dt,env);
        });
    }
};
// Persistent workers distribute whole cloths. Scratch capacity grows only with object count.
// Owner thread calls step(); do not mutate cloths until it returns. Web always uses one worker.
class Batch {
public:
    struct Stats {size_t activeObjects=0, simulatedObjects=0, copiedObjects=0, deferredObjects=0, sleepingObjects=0;};
    explicit Batch(int workers=1,bool shareIdentical=false);
    ~Batch();
    Batch(const Batch&)=delete;
    Batch& operator=(const Batch&)=delete;
    void step(std::span<Cloth> cloths,float dt,const Environment& environment);
    // Per-object inputs are in each cloth's local coordinates. Empty = use common environment.
    void step(std::span<Cloth> cloths,float dt,const Environment& common,std::span<const Environment> perObject);
    // One dt per object; zero defers that object without changing its state.
    void stepScheduled(std::span<Cloth> cloths,std::span<const float> steps,const Environment& common,
                       std::span<const Environment> perObject={});
    void setSharing(bool enabled);
    Stats stats()const;
    std::span<const size_t> representatives()const; // valid until next step; one source index per object
    int workers()const;
private:
    friend class TemporalLod;
    friend class GpuSolver;
    using Executor=std::function<bool(std::span<Cloth>,std::span<const size_t>,std::span<const size_t>,std::span<const float>,const Environment&,std::span<const Environment>)>;
    void prepareSleep(std::span<Cloth>,const Environment&,std::span<const Environment>);
    std::function<void()> beforeStep_;
    void setExecutor(Executor);
    bool hasExecutor()const;
    void run(std::span<Cloth>,float,const Environment&,std::span<const Environment>,std::span<const float>,bool execute=true);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
