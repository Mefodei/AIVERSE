// Programmable pose graphs. Presentation only; the host owns model/program lifetimes.
#pragma once
#include "Animation.h"
#include "AnimationContacts.h"
#include "graph/GraphExecutionProfile.h"
#include "SurfaceLocomotion.h"
#include "../data/Json.h"
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <functional>

namespace aiverse::render {
struct AnimationRigState;
struct AnimationParameters {
    std::shared_ptr<const AnimationEnvironment> environment;
    std::map<std::string, float> values;
    std::map<std::string, float3> vectors;
    bool set(const std::string& name, float value);
    bool set(const std::string& name, float3 value);
};

// A stateless native operation; shared configuration and per-instance state stay separate.
// Callbacks must not access simulation or retain pose/state references. Worker safety is the host's responsibility.
struct AnimationOperation {
    size_t stateFloats = 0; // bounded to 256 per node, initialized to zero on state entry/reset
    std::function<void(const Model&, const Json&)> validate; // compile-time only; may throw
    void (*update)(const Json&, const AnimationParameters&, float, std::span<float>) noexcept = nullptr;
    void (*evaluate)(const Model&, const Json&, const AnimationParameters&, std::span<const float>, Pose&) noexcept = nullptr;
};
using AnimationOperations = std::map<std::string, std::shared_ptr<const AnimationOperation>>;

// Immutable after compilation. Input references must precede their consumers (a bounded DAG).
class AnimationRig;
class MotionDatabase;
struct MotionPlayback;
class AnimationController;
struct ControllerPlayback;
// Trait implementations are shared and stateless. Callbacks return false to disable a failing instance.
struct AnimationTrait {
    size_t stateFloats = 0;
    std::function<void(const Model&, const Json&)> validate;
    using Update = std::function<bool(const Json&, AnimationParameters&, float, std::span<float>)>;
    using Evaluate = std::function<bool(const Json&, const AnimationParameters&, std::span<const float>, Pose&)>;
    Update preUpdate, postUpdate;
    Evaluate preEvaluate, postEvaluate;
};
using AnimationTraits = std::map<std::string, std::shared_ptr<const AnimationTrait>>;
using AnimationGraphs = std::map<std::string, Json>;

struct AnimationGraphNotify {
    std::string node,name;
    float framePhase=0.f; // 0..1 within last update
    int64_t cycle=0;
};
// Immutable compiled asset. Only the compiler builds nodes and computes capabilities.
struct AnimationGraph {
    enum class Kind { Bind, Clip, Blend, Additive, TwoBoneIK, Native, Stack, Subgraph, Rig, MotionMatching, Controller };
    struct Trait {
        std::shared_ptr<const AnimationTrait> implementation;
        std::shared_ptr<const AnimationRig> rig;
        Json config;
    };
    struct Notify { float time=0.f; std::string name; };
    struct Node {
        std::string id, parameter, target, pole;
        std::vector<Notify> notifies;
        Kind kind = Kind::Bind;
        int a = -1, b = -1, clip = -1, hip = -1, knee = -1, foot = -1;
        float weight = 1, speed = 1;
        bool loop = true;
        // Blend only: a and b are looping clip nodes whose normalized phases are
        // locked (sync group). The pair advances at the weight-blended cycle rate.
        bool sync = false;
        std::vector<uint8_t> mask;
        std::shared_ptr<const AnimationOperation> operation;
        Json config;
        std::vector<Trait> traits;
        std::shared_ptr<const AnimationGraph> subgraph;
        std::map<std::string, std::string> bindings;
        std::shared_ptr<const AnimationRig> rig;
        std::shared_ptr<const MotionDatabase> motion;
        std::shared_ptr<const AnimationController> controller;  // kind "controller" (AnimationController.h)

    };
    struct Condition { std::string parameter, op; float value = 0; };
    struct Transition { int to = 0; float fade = .2f, after = 0; std::vector<Condition> conditions; };
    struct State { std::string id; int output = 0; std::vector<Transition> transitions; std::vector<int> program; };
    static std::shared_ptr<const AnimationGraph> compile(const Model& model, const Json& definition, const AnimationOperations& operations = {}, const AnimationTraits& traits = {}, const AnimationGraphs& graphs = {});
    const std::vector<Node>& nodes() const { return nodes_; }
    const std::vector<State>& states() const { return states_; }
    bool hasContacts() const { return contacts_; }
    const AnimationParameters& defaults() const { return defaults_; }
    int initial() const { return initial_; }
    const Model* model() const { return model_; }
    // True when nothing in the graph can change morph weights (no clip in the
    // model animates them, no native operation/trait, morph-free subgraphs):
    // internal pose copies and blends then skip the 64 per-node morph slots.
    bool morphFree() const { return morphFree_; }
private:
    bool morphFree_ = false;
    friend class AnimationGraphCompiler;
    bool contacts_ = false;
    const Model* model_ = nullptr;
    std::vector<Node> nodes_;
    std::vector<State> states_;
    AnimationParameters defaults_;
    int initial_ = 0;
};

// Value-owned playback for both presentation ECS and standalone preview hosts.
// Sparse child data is defined out of line so a World copy detaches all mutable nodes.
struct GraphNodePlayback;
struct AnimationGraphPlayback {
    AnimationGraphPlayback();
    ~AnimationGraphPlayback();
    AnimationGraphPlayback(const AnimationGraphPlayback&);
    AnimationGraphPlayback& operator=(const AnimationGraphPlayback&);
    AnimationGraphPlayback(AnimationGraphPlayback&&) noexcept;
    AnimationGraphPlayback& operator=(AnimationGraphPlayback&&) noexcept;
    const AnimationGraph* graph() const { return graph_.get(); }
    AnimationParameters& parameters() { return parameters_; }
    const AnimationParameters& parameters() const { return parameters_; }
    const std::vector<AnimationGraphNotify>& notifies() const { return notifies_; }
    float stateTime() const { return time_; }
    bool healthy() const { return healthy_; }
    const std::string& error() const { return error_; }
private:
    friend class AnimationGraphInstance;
    std::shared_ptr<const AnimationGraph> graph_;
    std::optional<graph_profile::Profile> executionProfile_;
    AnimationParameters parameters_;
    int state_ = 0;
    float time_ = 0, fadeTime_ = 0, fadeDuration_ = 0;
    Pose source_, last_, bind_;
    std::vector<Pose> poses_;
    std::vector<mat4> world_;
    std::vector<std::vector<float>> nativeState_;
    std::vector<double> clocks_;
    std::vector<double> unwrappedClocks_;
    std::vector<uint8_t> clipStarted_;
    std::vector<double> syncRate_; // per node: synced clip-seconds per second, <0 = free running
    std::vector<int> syncLeader_;  // per node: phase leader of a synced follower clip, -1 = none
    std::vector<AnimationGraphNotify> notifies_;
    std::vector<GraphNodePlayback> nodes_;
    bool healthy_=true;
    std::string error_;
};

class AnimationGraphInstance {
public:
    AnimationGraphInstance() = default;
    // Independent mutable playback state for owner-thread frame preparation.
    // Shares immutable graph/model/environment assets; never a hot-reload API.
    // Host callbacks must remain read-only outside their supplied state spans.
    std::unique_ptr<AnimationGraphInstance> cloneForPreparation() const;
    AnimationGraphInstance& operator=(const AnimationGraphInstance&) = delete;
    AnimationGraphInstance(AnimationGraphInstance&&) = default;
    AnimationGraphInstance& operator=(AnimationGraphInstance&&) = default;
    void reset(std::shared_ptr<const AnimationGraph> graph) { reset(playback_, std::move(graph)); }
    const AnimationGraph* graph() const { return playback_.graph_.get(); }
    // Explicit owner-thread instrumentation, root program only. Never part of pose state.
    void enableExecutionProfile(bool enabled) { enableExecutionProfile(playback_, enabled); }
    // Explicit selected-owner transfer only; default preparation cloning still disables profiling.
    bool copyExecutionProfileFrom(const AnimationGraphInstance& published) { return copyExecutionProfileFrom(playback_, published.playback_); }
    void beginExecutionTrace() noexcept {beginExecutionTrace(playback_);}
    void resetExecutionProfile() noexcept {resetExecutionProfile(playback_);}
    Json executionProfileReport() const { return executionProfileReport(playback_); }
    AnimationParameters& parameters() { return playback_.parameters_; }
    const AnimationParameters& parameters() const { return playback_.parameters_; }
    // One transition at most per update. Interrupted fades start from the last evaluated pose.
    void update(float dt) { update(playback_, dt); }
    void evaluate(Pose& result) { evaluate(playback_, result); }
    const std::string& state() const { return state(playback_); }
    const std::vector<AnimationGraphNotify>& notifies() const {return playback_.notifies_;}
    float stateTime() const { return playback_.time_; }
    // CPU-only preview clock checkpoint. Explicitly refuses nodes with stateful
    // native/rig/motion/controller/trait data or an unfinished transition fade.
    // The caller must additionally compare its authored graph program key.
    struct PreviewClockSnapshot {
        struct ClipClock {
            std::string nodeId, clipName;
            double duration = 0, clock = 0;
            bool loop = true;
        };
        std::string state;
        float stateTime = 0;
        std::vector<std::string> stateIds;
        std::vector<std::pair<std::string, int>> skeleton;
        std::vector<std::pair<std::string, AnimationGraph::Kind>> nodeKinds;
        std::vector<ClipClock> clips;
    };
    std::optional<PreviewClockSnapshot> snapshotPreviewClocks() const { return snapshotPreviewClocks(playback_); }
    bool restorePreviewClocks(const PreviewClockSnapshot& snapshot) { return restorePreviewClocks(playback_, snapshot); }
    // A named, presentation-only playback position for compatible graph/model
    // hot reload. Does not transfer native operations, contacts, rig solver
    // caches, poses, event queues or authoritative root motion.
    struct PlaybackSnapshot {
        struct Clip {
            std::string node;
            std::string clip;
            float phase=0.f;
            bool loop=true;
        };
        std::string state;
        float stateTime=0.f;
        std::vector<Clip> clips;
    };
    PlaybackSnapshot snapshotPlayback() const { return snapshotPlayback(playback_); }
    // Call after reset(newGraph). Return false without mutating clocks if
    // the old state/clip identities cannot be matched.
    bool restorePlayback(const PlaybackSnapshot& snapshot) { return restorePlayback(playback_, snapshot); }
    // Replace a presentation-only graph while preserving a compatible
    // named state and clip phases. No old rig/model/pose pointers survive.
    // Returns true only if the old clock could be restored. A renamed/
    // incompatible state or clip safely starts the new graph at defaults.
    bool rebindPlayback(std::shared_ptr<const AnimationGraph> graph) { return rebindPlayback(playback_, std::move(graph)); }
    // Scoped, cosmetic-only clip clock seeding for CPU/GPU backend migration.
    // Does not synthesize notifies; only valid clip nodes may be queried.
    std::optional<float> clipTime(const std::string& node) const { return clipTime(playback_, node); }
    bool seekClipNode(const std::string& node,float seconds) { return seekClipNode(playback_, node, seconds); }
    AnimationGraphPlayback* child(const std::string& node) { return child(playback_, node); }
    const MotionPlayback* motion(const std::string& node) const { return motion(playback_, node); }
    const ControllerPlayback* controller(const std::string& node) const { return controller(playback_, node); }
    bool hasContacts() const { return hasContacts(playback_); }
    AnimationContactReport contactReport() const { return contactReport(playback_); }
    SurfaceLocomotionReport locomotionReport() const { return locomotionReport(playback_); }
    bool healthy() const { return playback_.healthy_; }
    const std::string& error() const { return playback_.error_; }
    const AnimationGraphPlayback& playback() const { return playback_; }
    static void beginExecutionTrace(AnimationGraphPlayback& p) noexcept { if(p.executionProfile_)p.executionProfile_->beginTrace(); }
    static void resetExecutionProfile(AnimationGraphPlayback& p) noexcept { if(p.executionProfile_)p.executionProfile_->reset(); }
    static void reset(AnimationGraphPlayback&, std::shared_ptr<const AnimationGraph> graph);
    static void enableExecutionProfile(AnimationGraphPlayback&, bool enabled);
    static bool copyExecutionProfileFrom(AnimationGraphPlayback&, const AnimationGraphPlayback& published);
    static Json executionProfileReport(const AnimationGraphPlayback&);
    static void update(AnimationGraphPlayback&, float dt);
    static void evaluate(AnimationGraphPlayback&, Pose& result);
    static const std::string& state(const AnimationGraphPlayback&);
    static std::optional<PreviewClockSnapshot> snapshotPreviewClocks(const AnimationGraphPlayback&);
    static bool restorePreviewClocks(AnimationGraphPlayback&, const PreviewClockSnapshot& snapshot);
    static PlaybackSnapshot snapshotPlayback(const AnimationGraphPlayback&);
    static bool restorePlayback(AnimationGraphPlayback&, const PlaybackSnapshot& snapshot);
    static bool rebindPlayback(AnimationGraphPlayback&, std::shared_ptr<const AnimationGraph> graph);
    static std::optional<float> clipTime(const AnimationGraphPlayback&, const std::string& node);
    static bool seekClipNode(AnimationGraphPlayback&, const std::string& node,float seconds);
    static AnimationGraphPlayback* child(AnimationGraphPlayback&, const std::string& node);
    static const MotionPlayback* motion(const AnimationGraphPlayback&, const std::string& node);
    static const ControllerPlayback* controller(const AnimationGraphPlayback&, const std::string& node);
    static bool hasContacts(const AnimationGraphPlayback&);
    static AnimationContactReport contactReport(const AnimationGraphPlayback&);
    static SurfaceLocomotionReport locomotionReport(const AnimationGraphPlayback&);
private:
    AnimationGraphPlayback playback_;
    AnimationGraphInstance(const AnimationGraphInstance&) = default;
    static void evaluateCurrent(AnimationGraphPlayback&, Pose& result);
    static void resetNodes(AnimationGraphPlayback&);
    static void bindChild(AnimationGraphPlayback&, size_t node);
    static void traitFailure(AnimationGraphPlayback&, size_t node, size_t trait);
};
} // namespace aiverse::render
