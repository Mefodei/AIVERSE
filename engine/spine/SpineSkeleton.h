// Spine runtime: a posed skeleton instance, the animation state (tracks, crossfades, queues, events)
// and the draw list a renderer uploads. No GPU and no simulation: presentation only.
//
//   auto data = spine::parseSkeleton(json, atlas);
//   spine::Skeleton sk(data);  spine::AnimationState st(data);
//   st.setAnimation(0, "idle", true);
//   every frame: st.update(dt); st.apply(sk); sk.updateWorldTransform(); sk.buildDrawList(list);
//
// Components keep the copyable data (SkeletonPose, AnimationTracks, DrawList) and presentation systems call the
// free step functions at the end of this file; no object lives per skeleton.
#pragma once
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "SpineData.h"

namespace aiverse::spine {

struct Bone {
    float x = 0, y = 0, rotation = 0, scaleX = 1, scaleY = 1, shearX = 0, shearY = 0;   // local pose
    float ax = 0, ay = 0, arotation = 0, ascaleX = 1, ascaleY = 1, ashearX = 0, ashearY = 0;   // applied
    float a = 1, b = 0, c = 0, d = 1, worldX = 0, worldY = 0;   // world transform
    bool active = true;
};

struct Slot {
    Color color;
    const Attachment* attachment = nullptr;
    std::vector<float> deform;   // empty = setup vertices of the mesh
};

struct DrawVertex { float x, y, u, v; uint32_t color; };   // color: RGBA8 (r in the low byte), straight alpha
struct DrawBatch { int page = 0; BlendMode blend = BlendMode::Normal; uint32_t firstIndex = 0, indexCount = 0; };
struct DrawList {
    std::vector<DrawVertex> vertices;
    std::vector<uint16_t> indices;    // per batch, relative to batch.baseVertex
    std::vector<DrawBatch> batches;
    std::vector<uint32_t> baseVertex; // per batch
    void clear() { vertices.clear(); indices.clear(); batches.clear(); baseVertex.clear(); }
};

// Copyable presentation data. The runtime can temporarily take its buffers without copying them.
struct SkeletonPose {
    const SkeletonData& data() const { return *data_; }
    std::shared_ptr<const SkeletonData> dataPtr() const { return data_; }

    // Root placement (skeleton space: x right, y up) and tint.
    float x = 0, y = 0, scaleX = 1, scaleY = 1;
    Color color;

    std::vector<Bone> bones;
    std::vector<Slot> slots;
    std::vector<int> drawOrder;       // slot indices, back to front
    std::vector<float> ikMix, ikSoftness;
    std::vector<int> ikBend;
    std::vector<uint8_t> ikCompress, ikStretch;
    std::vector<float> tcMix;         // 6 per transform constraint
    std::vector<float> pathPosition, pathSpacing, pathMix;   // per path constraint (mix: rotate, x, y)

private:
    friend class Skeleton;
    std::shared_ptr<const SkeletonData> data_;
    int skin_ = 0;
    std::vector<std::pair<int, int>> constraints_;   // (kind 0 ik / 1 transform / 2 path, index) in update order
    std::vector<std::vector<int>> children_;
};

class Skeleton : public SkeletonPose {
public:
    explicit Skeleton(std::shared_ptr<const SkeletonData> data);
    explicit Skeleton(SkeletonPose&& pose) noexcept : SkeletonPose(std::move(pose)) {}

    bool setSkin(const std::string& name);   // false: no such skin (keeps the current one)
    const std::string& skinName() const;
    const Attachment* attachment(int slot, const std::string& name) const;   // current skin, then default
    void setToSetupPose();
    void setBonesToSetupPose();
    void setSlotsToSetupPose();
    void updateWorldTransform();

    // World positions of a slot's attachment (x, y pairs); false when nothing is drawn.
    bool worldVertices(int slot, std::vector<float>& out) const;
    // World positions of any vertex attachment (mesh, clipping, path) on a slot, drawable or not.
    bool vertexWorld(int slot, const Attachment& a, std::vector<float>& out) const;
    void bounds(float& minX, float& minY, float& maxX, float& maxY) const;
    // Every visible attachment in draw order, merged into batches by page + blend; clipping attachments
    // cut the following slots (up to their end slot) to their polygon.
    void buildDrawList(DrawList& out) const;

    int findBone(const std::string& n) const { return data_->findBone(n); }
    int findSlot(const std::string& n) const { return data_->findSlot(n); }

private:
    void boneWorld(int i, float x, float y, float rot, float sx, float sy, float shx, float shy);
    void updateApplied(int i);
    void updateChildren(int i);
    void applyIk(int c);
    void applyTransform(int c);
    void applyPath(int c);
    void pathPositions(int c, const Attachment& path, int spacesCount, bool tangents, std::vector<float>& spaces,
                       std::vector<float>& out) const;
    void ik1(int bone, float tx, float ty, bool compress, bool stretch, bool uniform, float alpha);
    void ik2(int parent, int child, float tx, float ty, int bend, bool stretch, bool uniform, float softness, float alpha);
    void updateActive();
};

struct TrackEvent {
    enum Type { Start, Complete, End, Event } type = Event;
    int track = 0;
    std::string animation;
    const EventData* data = nullptr;   // Event
    const EventKey* key = nullptr;     // Event
};

// Track data survives frame boundaries. Listeners belong to the runtime only.
struct AnimationTracks {
    float defaultMix = 0.2f;
    float timeScale = 1;

private:
    friend class AnimationState;
    struct Entry { int anim = -1; bool loop = false; float time = 0, last = -1, delay = 0; bool started = false, completed = false; };
    struct Track {
        std::optional<Entry> cur, from;
        float mixTime = 0, mixDuration = 0;
        std::deque<Entry> queue;
        bool fadingOut = false;
    };
    std::shared_ptr<const SkeletonData> data_;
    std::vector<Track> tracks_;
    std::map<std::pair<int, int>, float> mixes_;
};

class AnimationState : public AnimationTracks {
public:
    explicit AnimationState(std::shared_ptr<const SkeletonData> data);
    explicit AnimationState(AnimationTracks&& tracks) noexcept : AnimationTracks(std::move(tracks)) {}
    void setMix(const std::string& from, const std::string& to, float seconds);

    // false: unknown animation (nothing changes)
    bool setAnimation(int track, const std::string& name, bool loop);
    // Plays after the current one: delay <= 0 = when the current one ends (minus the mix), > 0 = seconds after it started.
    bool addAnimation(int track, const std::string& name, bool loop, float delay = 0);
    void setEmptyAnimation(int track, float mix);   // fades the track out
    void clearTrack(int track);
    void clearTracks();
    std::string current(int track) const;          // "" = none
    float trackTime(int track) const;
    bool finished(int track) const;                // non-looping animation reached its end (or empty)

    void update(float dt);
    // Resets the skeleton to the setup pose and applies every track (crossfades included).
    void apply(Skeleton& sk);

    std::function<void(const TrackEvent&)> listener;

private:
    float mixFor(int from, int to) const;
    void start(int ti, Track& t, Entry e);
    void applyAnim(Skeleton& sk, const Animation& a, float time, float alpha, bool attachments) const;
    void fireEvents(int ti, const Entry& e, float from, float to);
};

// Time inside an animation (looping wraps, otherwise clamps).
float animationTime(const Animation& a, float t, bool loop);

// ---- Free step functions over component data (ECS presentation; engine/spine/SpineRender.h SpinePlayback).
// The runtime classes borrow the buffers for the call and always return them, also when the call throws; the
// data keep their addresses, so pools of components are never reallocated by a step.
using TrackListener = std::function<void(const TrackEvent&)>;
// A fresh pose (setup pose, default skin) and empty tracks of `data`.
SkeletonPose makePose(std::shared_ptr<const SkeletonData> data);
AnimationTracks makeTracks(std::shared_ptr<const SkeletonData> data);
// One frame: advance the tracks by dt, apply them to the pose, world transforms, rebuild the draw list.
// listener: the track events of this step only (none is kept in the data).
void stepSkeleton(SkeletonPose& pose, AnimationTracks& tracks, DrawList& list, float dt,
                  const TrackListener& listener = {});
// setAnimation (add = false) or addAnimation (add = true, after `delay`); false: unknown animation, no change.
bool playAnimation(AnimationTracks& tracks, int track, const std::string& name, bool loop, bool add = false,
                   float delay = 0);
bool setPoseSkin(SkeletonPose& pose, const std::string& skin);   // false: no such skin (keeps the current one)
// Bounds to fit: the posed attachments now (exported header bounds are often stale); minX, minY, maxX, maxY.
void poseBounds(SkeletonPose& pose, float out[4]);

} // namespace aiverse::spine
