#pragma once
// Motion Director: the extension point between a sequence of constraints and the clip that satisfies them.
//
// A registered operation receives the sequence (prompt segments, root path and timing, key poses, effector targets,
// reference clips, duration, fps, seed) and the target skeleton, and returns a skeleton clip plus how well each
// constraint was met. The built-in "director.stub" provider (StubMotionProvider.h) does this with interpolation and
// the engine IK; a learned text-to-motion model plugs in later as another provider (native, out-of-process or remote)
// without changes to the document, the editor or the bake path.
//
// Threading: generateMotion() runs synchronously on the caller's thread. Editors call it from a background job and use
// MotionProgress for progress and cancellation; a provider must poll `cancelled()` between frames or batches.
#include "MotionSequence.h"
#include "../../render/Animation.h"
#include <algorithm>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace aiverse::animation::director {

struct ProviderCapabilities {
    bool prompts = false;            // uses prompt text
    bool rootPath = false;           // follows the root trajectory
    bool keyPoses = false;           // honours key poses
    bool effectors = false;          // honours effector targets
    bool referenceClips = false;     // uses reference clips as motion style/base
    bool deterministic = false;      // same request + seed -> same clip, bit for bit on one machine
    bool remote = false;             // runs out of process or over the network (editor shows it as such)
};

struct ProviderInfo {
    std::string id;                  // stable id stored in sequences, e.g. "director.stub"
    std::string name;                // display name
    std::string version;
    ProviderCapabilities capabilities;
};

struct MotionRequest {
    const MotionSequence* sequence = nullptr;
    const render::Model* skeleton = nullptr;          // target skeleton: bind pose, hierarchy, clips
    // Humanoid role -> bone path or name (HumanoidProfile). Empty: the provider asks suggestRoles, if set.
    std::map<std::string, std::string> roles;
    // Optional role suggestion from bone names. The engine does not depend on libraries/: hosts (editor ops, tests)
    // plug in lib::animation::suggestHumanoidRoles here.
    std::function<std::map<std::string, std::string>(const render::Model&)> suggestRoles;
    // Clip lookup for reference clips and key poses that sample a clip. Default: skeleton->clips by name.
    std::function<const render::AnimClip*(const std::string&)> clip;
};

class MotionProgress {
public:
    void cancel() { cancel_.store(true, std::memory_order_relaxed); }
    bool cancelled() const { return cancel_.load(std::memory_order_relaxed); }
    void set(float fraction) { fraction_.store(std::clamp(fraction, 0.f, 1.f), std::memory_order_relaxed); }
    float fraction() const { return fraction_.load(std::memory_order_relaxed); }
private:
    std::atomic<bool> cancel_{false};
    std::atomic<float> fraction_{0.f};
};

struct ConstraintReport {
    std::string kind;                // "effector", "keyPose", "root"
    std::string id;                  // track / key pose id
    float time = 0;
    float error = 0;                 // metres for positions, radians for poses
    bool met = false;                // error within the provider's tolerance
};

struct MotionResult {
    bool ok = false;
    bool cancelled = false;
    std::string error;
    render::AnimClip clip;           // node indices refer to the request skeleton
    std::vector<SequenceNotify> notifies;
    std::vector<ConstraintReport> constraints;
    std::vector<SequenceDiagnostic> diagnostics;
    float maxEffectorError = 0, maxKeyPoseError = 0, maxRootError = 0;
};

// Host operations are registered once per id. A request never owns a provider.
// SIMD: exempt — registry control and locking.
// GPU-TWIN: exempt — registry control and locking.
using MotionGenerate = std::function<MotionResult(const MotionRequest&, MotionProgress*)>;

// Providers by id. Thread-safe; the built-in registry is filled by registerBuiltinMotionProviders()
// (StubMotionProvider.h) and by plugins.
class MotionProviderRegistry {
public:
    bool add(ProviderInfo info, MotionGenerate generate) {
        if (info.id.empty() || !generate) return false;
        const auto id = info.id;
        std::lock_guard lock(mutex_);
        return providers_.try_emplace(id, Entry{std::move(info), std::move(generate)}).second;
    }
    bool remove(const std::string& id) {
        std::lock_guard lock(mutex_);
        return providers_.erase(id) > 0;
    }
    MotionGenerate find(const std::string& id) const {
        std::lock_guard lock(mutex_);
        auto it = providers_.find(id);
        return it == providers_.end() ? MotionGenerate{} : it->second.generate;
    }
    std::vector<ProviderInfo> list() const {
        std::lock_guard lock(mutex_);
        std::vector<ProviderInfo> out;
        for (const auto& [id, entry] : providers_) out.push_back(entry.info);
        return out;
    }
    static MotionProviderRegistry& global() { static MotionProviderRegistry r; return r; }
private:
    mutable std::mutex mutex_;
    struct Entry {
        ProviderInfo info;
        MotionGenerate generate;
    };
    std::map<std::string, Entry> providers_;
};

// Validates the request and dispatches to the provider named by the sequence.
inline MotionResult generateMotion(const MotionRequest& request, MotionProgress* progress = nullptr,
                                   const MotionProviderRegistry& registry = MotionProviderRegistry::global()) {
    MotionResult r;
    if (!request.sequence || !request.skeleton) { r.error = "request needs a sequence and a skeleton"; return r; }
    r.diagnostics = validate(*request.sequence);
    if (!r.diagnostics.empty()) { r.error = "sequence is invalid: " + r.diagnostics.front().path + " " + r.diagnostics.front().message; return r; }
    auto provider = registry.find(request.sequence->provider);
    if (!provider) { r.error = "unknown motion provider '" + request.sequence->provider + "'"; return r; }
    return provider(request, progress);
}

} // namespace aiverse::animation::director
