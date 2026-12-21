#pragma once
#include "Scene.h"
#include "engine/core/Archive.h"
#include <cmath>

namespace aiverse::physics {

// Host scene handles must be resolved from live entities after a scene rebuild.
// Keep this independent of health, movement, and any fixed lockstep simulation.
struct NexusImpulseLink {
    Entity peer{};
    uint16_t shareBps=0;
};
struct NexusImpulseCursor { uint64_t lastEventId=0; };
enum class NexusImpulseResult { Rejected, Duplicate, Local, Shared };

inline void io(Archive& a,NexusImpulseLink& link) {
    auto next=link;
    uint8_t version=1;
    a(version,next.peer,next.shareBps);
    if(!a.ok() || version!=1 || next.shareBps>10000 || (next.shareBps && !next.peer.valid())) {
        a.fail();
        return;
    }
    if(!a.writing())link=next;
}
inline void io(Archive& a,NexusImpulseCursor& cursor) {
    uint8_t version=1;
    auto id=cursor.lastEventId;
    a(version,id);
    if(!a.ok() || version!=1){a.fail();return;}
    if(!a.writing())cursor.lastEventId=id;
}

inline SystemAccess nexusImpulseAccess() {
    return SystemAccess{}.read<NexusImpulseLink>().writeResource<NexusImpulseCursor>().hasOrderedEffects();
}

// GPU-TWIN: exempt — dispatch of a single validated pre-step host event.
// SIMD: exempt — one ordered interaction between at most two Scene handles.
// Only the Scene owner may call this, outside step and callbacks. Resolve must
// be a pure lookup into that Scene. Declare its component reads separately.
// A transferred impulse never emits a second event, even with reciprocal links.
template<class Resolve>
[[nodiscard]] NexusImpulseResult applyNexusImpulse(aiverse::World& world,Scene& scene,
    Entity target,b3Vec3 impulse,uint64_t eventId,Resolve resolve) {
    using Result=NexusImpulseResult;
    const auto* cursor=world.resourceConst<NexusImpulseCursor>();
    if(!cursor || !eventId)return Result::Rejected;
    if(eventId<=cursor->lastEventId)return Result::Duplicate;
    auto valid=[](float x){return std::isfinite(x) && std::abs(x)<=1e7f;};
    if(!world.alive(target) || !valid(impulse.x) || !valid(impulse.y) || !valid(impulse.z))
        return Result::Rejected;
    const auto primary=resolve(target);
    if(scene.motion(primary)!=Motion::Dynamic)return Result::Rejected;
    const auto* link=world.tryGetConst<NexusImpulseLink>(target);
    BodyHandle peer=kNoBody;
    if(link && link->shareBps) {
        if(link->shareBps>10000 || !link->peer.valid())return Result::Rejected;
        if(link->peer!=target && world.alive(link->peer))peer=resolve(link->peer);
    }
    const bool shared=peer!=primary && scene.motion(peer)==Motion::Dynamic;
    if(shared) {
        const float fraction=float(link->shareBps)/10000.f;
        const b3Vec3 part{impulse.x*fraction,impulse.y*fraction,impulse.z*fraction};
        if(!scene.applyImpulse(peer,part))return Result::Rejected;
        impulse={impulse.x-part.x,impulse.y-part.y,impulse.z-part.z};
    }
    // Both dynamic handles and the component limit were checked before the
    // first write. No scene mutations can interleave these calls.
    if((!shared || link->shareBps<10000) && !scene.applyImpulse(primary,impulse))
        return Result::Rejected;
    world.resource<NexusImpulseCursor>()->lastEventId=eventId;
    return shared?Result::Shared:Result::Local;
}

} // namespace aiverse::physics
