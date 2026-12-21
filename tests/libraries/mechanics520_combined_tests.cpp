// One translation unit and one ECS world for all eleven opt-in mechanics.
// The host is deliberately headless. No additional event or physics owner.
#include "tests/AlwaysCheck.h"
#include "aiverselib/mechanics/portals-rewind/ChronosEcs.h"
#include "aiverselib/mechanics/portals-rewind/Palimpsest.h"
#include "aiverselib/mechanics/portals-rewind/Fold.h"
#include "aiverselib/mechanics/Parallax.h"
#include "aiverselib/systems/OathInventory.h"
#include "aiverselib/systems/Glyph.h"
#include "aiverselib/world/SocietyForensics.h"
#include "engine/game/GateLock.h"
#include "engine/mechanics/EcsDamageSystems.h"
#include "engine/mechanics/EcsLocomotionSystems.h"
#include "engine/mechanics/UmbraSupport.h"
#include "engine/physics/NexusImpulse.h"
#include "engine/physics/PolarisBox3D.h"
#include "engine/world/ResonanceLinks.h"
#include <iostream>

using namespace aiverse;
namespace m=lib::mechanics;
namespace s=lib::systems;
namespace p=physics;

static void replay(World& w, Entity hero, Entity peer) {
    auto& clip=w.add<m::ChronosClip>(hero);
    clip.source=hero;
    clip.player=1;
    clip.tickRate=20;
    Command hit;
    hit.player=1;
    hit.type=40000;
    hit.units={hero};
    hit.target=peer;
    AIVERSE_TEST_CHECK(m::recordChronos(clip,w,0,&hit));
    AIVERSE_TEST_CHECK(m::startChronos(clip,w,w.create(),1));
    const auto replayed=m::stepChronos(clip,w,1);
    AIVERSE_TEST_CHECK(replayed.proposal && replayed.proposal->target==peer);
    w.add<m::HitPointsComponent>(hero);
    w.add<m::HitPointsComponent>(peer);
    w.add<m::NexusDamageLink>(peer,m::NexusDamageLink{hero,2500});
    w.setResource<m::NexusDamageCursor>();
    w.setResource<m::DamageQueue>();
    // Same host event identity on delivery retry, independent of the actor.
    auto deliver=[&](const Command& action){
        return m::routeNexusDamage(w,{action.target,action.units.front(),7,20},11,4);
    };
    AIVERSE_TEST_CHECK(deliver(hit)==m::NexusDelivery::Queued);
    AIVERSE_TEST_CHECK(deliver(*replayed.proposal)==m::NexusDelivery::DuplicateOrStale);
    const auto& parts=w.resourceConst<m::DamageQueue>()->pending;
    AIVERSE_TEST_CHECK(parts.size()==2 && parts[0].amount==15 && parts[1].amount==5);
}

static void permission(World& w,Entity hero,Entity peer) {
    auto& oath=w.add<s::OathState>(hero);
    AIVERSE_TEST_CHECK(s::acceptOath(oath,{1,0,10,{},0,2,1,7},0,0,0));
    const auto gate=w.create();
    w.add<s::GlyphBook>(hero,s::GlyphBook{1,1});
    constexpr s::GlyphVocabulary words{1,{1,2}};
    AIVERSE_TEST_CHECK(s::observeGlyph(w,hero,words,1,1,1));
    AIVERSE_TEST_CHECK(s::observeGlyph(w,hero,words,2,2,2));
    auto unlock=[&] {
        return s::glyphCommand(w,hero,1,words,{1,2},{1,2,s::BuiltinInteraction::ToggleLock,2},
            gate,kNullEntity,[&](Entity e,const Command& c) {
                return c.param==2 && s::oathRewardTags(*w.tryGetConst<s::OathState>(e))==1;
            });
    };
    AIVERSE_TEST_CHECK(unlock());
    const s::OathEvent use{s::OathAction::Use,s::OathOutcome::Committed,2};
    AIVERSE_TEST_CHECK(s::settleOaths(w.get<s::OathState>(hero),1,{&use,1}));
    AIVERSE_TEST_CHECK(!unlock());
    const auto item=w.create(),cell=w.create();
    w.add<society::ForensicFile>(item);
    w.add<imprint::Cell>(cell).sampledTick=1;
    w.add<society::Person>(hero).knowledge=1;
    w.add<society::Person>(peer);
    AIVERSE_TEST_CHECK(society::recordCustody(w,item,{1,1,hero,peer,hero,cell}));
    AIVERSE_TEST_CHECK(society::recordClaim(w,item,{1,1,hero,peer}));
    AIVERSE_TEST_CHECK(society::investigate(w,item,hero,peer,1));
    AIVERSE_TEST_CHECK(!society::investigate(w,item,peer,peer,1));
}

static void geometry(World& w, Entity hero) {
    const auto bridge=w.create();
    m::StructurePiece anchor;
    anchor.id=1;
    anchor.anchored=true;
    anchor.box={{},{2_fx,1_fx,2_fx}};
    AIVERSE_TEST_CHECK(m::addPiece(w.add<m::StructureState>(bridge),anchor));
    auto& history=w.add<m::PalimpsestHistory>(bridge,m::PalimpsestHistory{bridge,1,12});
    AIVERSE_TEST_CHECK(history.record(w,bridge,1));
    AIVERSE_TEST_CHECK(m::stateKind(history)!=m::stateKind(w.get<m::ChronosClip>(hero)));
    m::Portal a,b;
    a.id=b.link=3;
    b.id=a.link=8;
    b.center={10_fx,{},{}};
    b.normal={1_fx,{},{}};
    b.up={{},{},1_fx};
    m::FoldBudget budget;
    const auto ray=m::foldRay({{3,a},{8,b}},3,{{{},{},1_fx},{{},{},-2_fx}},10,budget);
    AIVERSE_TEST_CHECK(ray && ray->end.x==12_fx);
    m::CarryableDef prop;
    prop.id=7;
    prop.half={1_fx,1_fx,1_fx};
    const auto pose=m::previewParallax(prop,{7,{{},{},4_fx}},{},{},8_fx);
    AIVERSE_TEST_CHECK(pose && pose->scale==2_fx);
    m::umbra::Projection shadow;
    shadow.source={{},2_fx,{}};
    shadow.caster={{{{},1_fx,{}},{1_fx,1_fx,{}},{{},1_fx,1_fx}}};
    const auto contour=m::umbra::project(shadow);
    AIVERSE_TEST_CHECK(contour && contour->at(1).x==2_fx);
}

static void physical(World& w,Entity hero,Entity peer) {
    using namespace m::polaris;
    const auto pulse=m::resonance::advance(m::resonance::Drive{1_fx,1_fx},
        m::resonance::Resonator{1_fx,1_fx,1_fx,1_fx},Real{});
    AIVERSE_TEST_CHECK(pulse.crossed);
    p::SceneConfig config;
    config.gravity={};
    p::Scene scene(config);
    p::BodyDesc box;
    box.density=1;
    box.linearDamping=0;
    box.position={-1,0,0};
    const auto left=scene.create(box);
    box.position={1,0,0};
    const auto right=scene.create(box);
    w.add<Magnet>(hero,Magnet{Pole::North,pulse.level,4_fx,60_fx});
    w.add<Magnet>(peer,Magnet{Pole::South,pulse.level,4_fx,60_fx});
    w.setResource<p::PolarisPass>();
    const std::array<p::PolarisBinding,2> bindings{{{hero,left},{peer,right}}};
    const auto report=p::applyPolaris(w,scene,0,bindings);
    AIVERSE_TEST_CHECK(report && report->impulses==2);
    w.setResource<p::NexusImpulseCursor>();
    w.add<p::NexusImpulseLink>(hero,p::NexusImpulseLink{peer,2500});
    const auto outcome=p::applyNexusImpulse(w,scene,hero,{0,4,0},11,
        [&](Entity e){return e==hero?left:right;});
    AIVERSE_TEST_CHECK(outcome==p::NexusImpulseResult::Shared);
    scene.step();
    AIVERSE_TEST_CHECK(scene.tick()==1 && scene.linearVelocity(left).x>0 && scene.linearVelocity(right).x<0);
    AIVERSE_TEST_CHECK(std::abs(scene.linearVelocity(left).y-3)<1e-5f &&
                       std::abs(scene.linearVelocity(right).y-1)<1e-5f);
}

int main() {
    World w;
    const auto hero=w.create(),peer=w.create();
    replay(w,hero,peer);
    permission(w,hero,peer);
    geometry(w,hero);
    physical(w,hero,peer);
    std::cout<<"PASS 11 mechanics in one ECS world and one Box3D step\n";
}
