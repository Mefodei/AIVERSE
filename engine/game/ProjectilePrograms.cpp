#include "DeformationCollision.h"
#include "ProjectileEvents.h"
// Ordered projectile programs on flat maps and planetary surfaces. All structural ECS edits occur outside world.each.
#include "Internal.h"
#include "engine/mechanics/EcsOrderedImpactSystems.h"
#include "ProjectileWalls.h"
#include "../core/FixedMath.h"
#include <algorithm>
#include <optional>

namespace aiverse::game {
using namespace detail;
namespace {
Vec3 direction(Vec3 v) { v.y = Real{}; return fxNormalize(v); }


// Distance along a swept disk, including contacts whose centres are beyond the endpoint.
std::optional<Real> diskHit(Vec3 from, Vec3 dir, Real length, Vec3 centre, Real radius, bool spatial=false) {
    auto offset = spatial ? centre-from : flat(centre - from);
    Real along = offset.dot(dir), square = offset.dot(offset), rr = radius * radius;
    if (square <= rr) return Real{};
    Real perpendicular = fxMax(Real{}, square - along * along);
    if (perpendicular > rr) return {};
    Real enter = along - fxSqrt(rr - perpendicular);
    if (enter < Real{} || enter > length) return {};
    return enter;
}
// Slab test against an expanded terrain cell; conservative square footprint at corners.
std::optional<Real> boxHit(Vec3 from, Vec3 delta, int x, int z, Real radius) {
    Real enter{}, leave = kOne;
    auto axis = [&](Real p, Real d, int cell) {
        Real lo = Real::fromInt(cell) - radius, hi = Real::fromInt(cell + 1) + radius;
        if (!q16(d)) return p >= lo && p <= hi;
        Real a = (lo-p)/d, b = (hi-p)/d;
        if (a > b) std::swap(a,b);
        enter = fxMax(enter,a); leave = fxMin(leave,b);
        return enter <= leave;
    };
    if (!axis(from.x,delta.x,x) || !axis(from.z,delta.z,z)) return {};
    return enter;
}
std::optional<Real> wallHit(const MapGrid& g, Vec3 from, Vec3 dir, Real length, Real radius) {
    std::optional<Real> best;
    // At most one world unit per broad-phase slice; no bounding rectangle quadratic in travel.
    Real offset{};
    while (offset < length) {
        Real part = fxMin(kOne,length-offset);
        Vec3 a = from + dir*offset, delta = dir*part, b = a+delta;
        int x0 = int((fxMin(a.x,b.x)-radius).floorInt()), x1 = int((fxMax(a.x,b.x)+radius).floorInt());
        int z0 = int((fxMin(a.z,b.z)-radius).floorInt()), z1 = int((fxMax(a.z,b.z)+radius).floorInt());
        for (int z=z0; z<=z1; ++z) for (int x=x0; x<=x1; ++x) {
            bool solid = !g.inside(x,z);
            if (!solid) {
                auto i = size_t(g.index(x,z));
                solid = !(g.flags[i] & (kCellGround|kCellWater)) || (!g.dig.empty() && g.dig[i]);
            }
            if (!solid) continue;
            if (auto t=boxHit(a,delta,x,z,radius)) {
                Real d=offset+part*(*t);
                if (!best || d<*best) best=d;
            }
        }
        if (best) return best;
        offset+=part;
    }
    return best;
}
}

const ProjectileFlight* GameCore::projectileFlight(const Projectile& p) const {
    if (p.effList >= 0) {
        if (size_t(p.effList)>=rules_->payloads.size() || p.effIndex<0 || size_t(p.effIndex)>=rules_->payloads[size_t(p.effList)].size()) return nullptr;
        return &rules_->payloads[size_t(p.effList)][size_t(p.effIndex)].delivery.flight;
    }
    if (p.weapon <= -2) {   // bullet perks (rules "progression"): the weapon's program + the shooter's bullet modifiers
        const auto* pg = rules_->progression.get();
        const int v = -2 - p.weapon;
        if (!pg || size_t(v) >= pg->variants.size() || pg->variants[size_t(v)].type != p.sourceType) return nullptr;
        return &pg->variants[size_t(v)].flight;
    }
    if (p.sourceType>=rules_->types.size() || p.weapon<0 || size_t(p.weapon)>=rules_->types[p.sourceType].weapons.size()) return nullptr;
    return &rules_->types[p.sourceType].weapons[size_t(p.weapon)].flight;
}
const WeaponDef* GameCore::projectileWeapon(const Projectile& p) const {
    if (p.sourceType >= rules_->types.size()) return nullptr;
    int weapon = p.weapon;
    if (weapon <= -2) {
        const auto* pg = rules_->progression.get();
        const int v = -2 - weapon;
        if (!pg || size_t(v) >= pg->variants.size()) return nullptr;
        weapon = pg->variants[size_t(v)].weapon;
    }
    const auto& ws = rules_->types[p.sourceType].weapons;
    return weapon >= 0 && size_t(weapon) < ws.size() ? &ws[size_t(weapon)] : nullptr;
}
void GameCore::bakeProjectileProgram(Projectile& p, const ProjectileFlight& f) const {
    projectile::bake(p.program,p.speed,f);
}
void GameCore::initProjectileProgram(Simulation& sim, Projectile& p, Vec3 start) const {
    p.start=start;
    const auto* f=projectileFlight(p);
    if (!f || !f->enabled) return;
    const auto* surface=sim.world().resource<GameState>()->grid.surf.get();
    Vec3 toward=surface ? fxNormalize(surface->tangent(start,p.aim-start)) : direction(p.aim-start);
    projectile::initialize(p.program,p.speed,*f,toward);
    if (f->arc) {
        const World& world=sim.world();
        const auto* targetTransform=world.tryGetConst<Transform>(p.target);
        if (world.alive(p.target) && world.has<Unit>(p.target) && targetTransform)
            p.aim=lift(sim,targetTransform->pos,Real::fromRatio(6,10));
        else p.aim=lift(sim,p.aim,Real::fromRatio(6,10));
        const Real distance=surface ? surface->groundDist(start,p.aim) : dist2D(start,p.aim);
        const auto arc=projectile::fitTargetArc(*f,distance,p.speed);
        p.total=arc.duration; p.travel=arc.peak;
        projectile::initializeArcBallisticFallback(p.program,arc);
    } else if(p.effList>=0) {
        const auto& d=rules_->payloads[size_t(p.effList)][size_t(p.effIndex)].delivery;
        if(d.arc) {
            const Real distance=surface ? surface->groundDist(start,p.aim) : dist2D(start,p.aim);
            const Real duration=fxMax(Real::fromRatio(1,10),distance/p.speed);
            p.program.gravity=8_fx*d.arcHeight/(duration*duration);
            p.program.verticalSpeed=4_fx*d.arcHeight/duration;
            p.program.ballistic=true;
        }
    }
}

void sysProjectilePrograms(Simulation& sim, const std::vector<Entity>& projectiles) {
    GameCore& core = hostOf(sim);
    if (projectiles.empty()) return;
    auto& w=sim.world(); auto& gs=*w.resource<GameState>();
    const Rules& rules = *gameRules(w);
    struct Spawn { Projectile p; Vec3 at; };
    std::vector<Spawn> spawns;
    const auto* surface=gs.grid.surf.get();
    Real maxRadius=Real::fromRatio(6,10);
    for (const auto& t:rules.types) maxRadius=fxMax(maxRadius,t.radius);
    for (Entity entity:projectiles) {
        if (!w.alive(entity) || !w.has<Projectile>(entity)) continue;
        Projectile p=w.get<Projectile>(entity); // effects/spawns may reallocate every component pool
        const auto* def=core.projectileFlight(p);
        if (!def || !def->enabled || p.program.remaining.size()!=def->modifiers.size()) { w.destroyLater(entity); continue; }
        const auto& f=*def; auto& s=p.program;
        Vec3 position=w.get<Transform>(entity).pos, previous=position;
        const bool spatial=surface || s.ballistic;
        bool fitted=f.arc && p.total > Real{};
        const projectile::FittedArc arc{p.total,p.travel};
        auto up=[&](Vec3 at){return surface ? surface->up(at) : Vec3{Real{},1_fx,Real{}};};
        auto toward=[&](Vec3 at,Vec3 to){return surface ? fxNormalize(surface->tangent(at,to-at)) : direction(to-at);};
        auto distance=[&](Vec3 a,Vec3 b){return surface ? surface->groundDist(a,b) : dist2D(a,b);};
        auto centreOf=[&](Entity e){return core.lift(sim,w.get<Transform>(e).pos,Real::fromRatio(6,10));};
        auto endpoint=[&](Vec3 at,Real dt){
            if (fitted) {
                if (dt>=arc.duration-s.age) return p.aim;
                const auto step=projectile::targetArcStep(arc,s.age,dt);
                Vec3 next=at+(p.aim-at)*step.fraction;
                if (surface) {
                    const auto body=surface->bodyAt(at);
                    const Real altitude=surface->altitude(at)+
                        (surface->altitude(p.aim)-surface->altitude(at))*step.fraction+step.heightCorrection;
                    next=surface->toShell(next,surface->bodies[size_t(body)].radius+altitude);
                } else next.y+=step.heightCorrection;
                return next;
            }
            Vec3 next=at+projectile::displacement(s,p.speed,up(at),dt);
            if(surface) {
                const auto body=surface->bodyAt(at);
                const auto altitude=surface->altitude(at)+s.verticalSpeed*dt-s.gravity*dt*dt/2;
                next=surface->toShell(next,surface->bodies[size_t(body)].radius+altitude);
            }
            return next;
        };
        auto transport=[&](Vec3 at,Real dt){
            s.verticalSpeed-=s.gravity*dt;
            if(surface)s.direction=fxNormalize(surface->tangent(at,s.direction));
        };
        auto terrain=[&](Vec3 at,Vec3 dir,Real length)->std::optional<Real>{
            if(!f.blockTerrain)return {};
            if(!surface&&!s.ballistic)return wallHit(gs.grid,at,dir,length,s.radius);
            auto blocked=[&](Vec3 q){
                if(surface) {
                    if(surface->bodyAt(q)!=surface->bodyAt(previous))return true;
                    const int c=surface->cellAt(q);
                    if(c<0)return true;
                    if(!(gs.grid.flags[size_t(c)]&(kCellGround|kCellWater)) || (!gs.grid.dig.empty()&&gs.grid.dig[size_t(c)]))return true;
                    return surface->altitude(q)-s.radius<=surface->heightAt(q);
                }
                return q.y<=s.radius+(gs.grid.hf?gs.grid.surfaceHeight(q.x,q.z):Real{});
            };
            auto wall=surface ? std::optional<Real>{} : wallHit(gs.grid,at,dir,length,s.radius);
            if(blocked(at))return Real{};
            if(!blocked(at+dir*length))return wall;
            Real lo{},hi=length;
            for(int n=0;n<16&&q16(hi)-q16(lo)>1;++n){auto mid=(lo+hi)/2;if(blocked(at+dir*mid))hi=mid;else lo=mid;}
            return wall ? fxMin(*wall,hi) : hi;
        };
        bool alive=true;
        if (s.lifetimeLeft<=Real{} || s.distanceLeft<=Real{} ||
            (!fitted && s.direction.lengthSq()==Real{})) alive=false;
        if (fitted && surface && surface->bodyAt(position)!=surface->bodyAt(p.aim)) alive=false;
        auto eligible = [&](Entity target) {
            if (target==p.source || !w.alive(target) || !w.has<Unit>(target) || !w.has<Transform>(target) || !w.has<Owner>(target) || seen(s,target)) return false;
            if(surface && surface->bodyAt(w.get<Transform>(target).pos)!=surface->bodyAt(position))return false;
            const auto& u=w.get<Unit>(target);
            if (u.hp<=Real{} || (f.arc && (u.flags & kUnitOffMap))) return false;
            if (p.effList>=0) return core.filterOk(sim,rules.payloads[size_t(p.effList)][size_t(p.effIndex)].filter,target,p.owner,p.source);
            const uint8_t owner=w.get<Owner>(target).player;
            // kLayerHitsNeutral (arsenal free fire): passive neutral bodies (parked cars) stop the shot too
            const bool foe=core.hostile(sim,p.owner,owner) || ((p.layers&kLayerHitsNeutral) && owner==0 && !rules.types[u.type].invulnerable);
            const auto& tt = rules.types[u.type];
            const auto* wd = core.projectileWeapon(p);
            return foe && layerHit(p.layers,tt.layer) && (!wd || targetTagsMatch(tt.tags, wd->targetTags, wd->ignoreTags));
        };
        // Split preserves the source prefix; only children activate the remaining suffix.
        auto split = [&](size_t i, Vec3 at) {
            projectile::split(s,p.speed,f,i,up(at),[&](projectile::Branch branch){
                Projectile child=p;child.program=std::move(branch.state);child.speed=branch.speed;
                child.target=kNullEntity;child.start=at;child.aim=at+child.program.direction*child.program.distanceLeft;
                if (f.arc) { child.total={}; child.travel={}; }
                spawns.push_back({std::move(child),at});
            });
        };
        auto contact = [&](Vec3 at) {
            auto branch=projectile::contact(s,p.speed,f,[&](size_t i){split(i,at);},[&](Real radius)->std::optional<projectile::Target>{
                Entity next;Real best=radius;
                gs.hash.query(at,radius+maxRadius,[&](Entity candidate){
                    if(!eligible(candidate))return;
                    Real d=distance(at,w.get<Transform>(candidate).pos);
                    if(d>radius)return;
                    // Curved shots may clear intervening terrain; actual sweeps remain authoritative.
                    if(!spatial&&terrain(at,toward(at,centreOf(candidate)),d))return;
                    if(!next.valid()||d<best||(d==best&&candidate.index<next.index)){next=candidate;best=d;}
                });
                if(!next.valid())return {};
                return projectile::Target{next,toward(at,centreOf(next))};
            });
            if(!branch)return false;
            Projectile child=p;child.program=std::move(branch->state);child.speed=branch->speed;
            child.target=branch->target;child.start=at;child.aim=centreOf(child.target);
            if (f.arc) { child.total={}; child.travel={}; }
            spawns.push_back({std::move(child),at});return true;
        };
        auto impact = [&](const Projectile& shot, Entity target, Vec3 at) {
            const auto& ps=shot.program;
            if (shot.effList>=0) {
                const auto& e=rules.payloads[size_t(shot.effList)][size_t(shot.effIndex)];
                EffectCtx ctx; ctx.caster=shot.source; ctx.owner=shot.owner; ctx.sourceType=shot.sourceType;
                ctx.target=target; ctx.point=flat(at); ctx.origin=shot.start; ctx.scale=shot.scale*ps.damageScale;
                sim.emit({kEvImpact,shot.owner,target,shot.source,e.payload,at});
                core.applyPayload(sim,e.payload,ctx);
            } else {
                // Programmed weapon impacts share the same ordered resolver as
                // standard unit shots. Preserve the program's *immediate* on-hit
                // payload and index-sorted splash (not the ordinary shot's
                // deferred payload or spatial-query iteration order).
                const WeaponDef* wd=core.projectileWeapon(shot);
                const Real damage=shot.damage*ps.damageScale;
                lib::mechanics::resolveOrderedProjectileImpact(
                    {entity,shot.source,target,at,damage,shot.splash},
                    [&](Entity victim) {
                        core.dealDamage(sim,victim,damage,shot.damageType,shot.source,shot.owner,wd);
                    },
                    [&](Entity victim) {
                        if (shot.onHit>=0 && w.alive(victim)) {
                            EffectCtx ctx; ctx.caster=shot.source; ctx.owner=shot.owner; ctx.sourceType=shot.sourceType;
                            ctx.target=victim; ctx.point=flat(at); ctx.origin=shot.start; ctx.scale=ps.damageScale;
                            core.applyPayload(sim,shot.onHit,ctx);
                        }
                    },
                    [&](Vec3 centre,Real radius,auto&& visit) {
                        std::vector<Entity> splash;
                        gs.hash.query(centre,radius,[&](Entity candidate) {
                            if (candidate!=target && eligible(candidate) &&
                                distance(centre,w.get<Transform>(candidate).pos)<=radius)
                                splash.push_back(candidate);
                        });
                        std::sort(splash.begin(),splash.end(),
                                  [](Entity a,Entity b){return a.index<b.index;});
                        for (Entity candidate:splash)visit(candidate);
                    },
                    [](Entity) {return true;}, // query already applied unit filters
                    [&](Entity victim) {
                        core.dealDamage(sim,victim,damage,shot.damageType,shot.source,shot.owner,wd);
                    });
            }
        };
        bool spent=false;   // the flight ended at a wall or at its range without a direct hit
        bool arcLanded=false;
        auto landArc=[&] {
            // A fitted endpoint is reached only if the sweep was not blocked.
            // A non-homing target that has moved away is not magically hit.
            Entity victim=kNullEntity;
            if (eligible(p.target) && projectile::magnitude(centreOf(p.target)-position)<=
                s.radius+fxMax(Real::fromRatio(6,10),rules.types[w.get<Unit>(p.target).type].radius))
                victim=p.target;
            if (victim.valid() && s.hit.size()<256) s.hit.push_back(victim);
            impact(p,victim,position);
            arcLanded=true; alive=false;
        };
        Real timeLeft=fxMin(sim.dt(),s.lifetimeLeft);
        while (alive && timeLeft>Real{}) {
            // Stop exactly at the next timed Split so children start at its actual location.
            if (fitted && s.age>=arc.duration) { landArc(); break; }
            Real slice=projectile::sliceTime(s,p.speed,timeLeft,spatial);
            if (fitted) slice=fxMin(slice,arc.duration-s.age);
            if(surface) slice=fxMin(slice,fxMax(fromQ16(1),surface->cellSize(surface->bodyAt(position))/4/(p.speed+fxAbs(s.verticalSpeed)+1_fx)));
            for (size_t i=0;i<s.cursor;++i) {
                const auto& m=f.modifiers[i];
                if (m.kind!=ProjectileModKind::Split || !m.timed || (s.consumed & (1u<<i))) continue;
                if (s.age>=m.after) split(i,position);
                else slice=fxMin(slice,m.after-s.age);
            }
            if (f.homing && eligible(p.target)) {
                const Vec3 aim=centreOf(p.target);
                Vec3 heading=toward(position,aim);
                if (heading.lengthSq()>Real{}) s.direction=heading;
                if (fitted) p.aim=aim;
            }
            if (fitted) {
                // A moving target can require a larger horizontal velocity.
                // Use bounded chords even during catch-up guidance.
                const Real left=arc.duration-s.age;
                const Real speed=distance(position,p.aim)/left;
                slice=fxMin(slice,projectile::sliceTime(s,fxMax(p.speed,speed),slice,true));
                // Endpoint guidance also changes altitude; bound the actual
                // chord, not just the horizontal speed estimate.
                for (int n=0;n<16 && q16(slice)>1 &&
                    projectile::magnitude(endpoint(position,slice)-position)>Real::fromRatio(1,4);++n)
                    slice=fxMax(fromQ16(1),slice/2);
            }
            Vec3 delta=endpoint(position,slice)-position;
            Real fullLength=spatial?projectile::magnitude(delta):p.speed*slice,length=fxMin(s.distanceLeft,fullLength);
            if (length<=Real{}) {
                position+=delta;transport(position,slice);
                s.lifetimeLeft=fxMax(Real{},s.lifetimeLeft-slice);s.age+=slice;timeLeft-=slice;
                if (fitted && s.age>=arc.duration) { position=p.aim; landArc(); }
                else if(s.lifetimeLeft<=Real{})alive=false;
                continue;
            }
            Vec3 heading=spatial?projectile::unit(delta):s.direction;
            auto wall=terrain(position,heading,length);
            const auto* shotWeapon=core.projectileWeapon(p);
            auto building=shotWeapon&&shotWeapon->hitsWalls?projectileWall(w,rules,position,heading,length,s.radius):WallContact{};
            if(building.distance&&(!wall||*building.distance<=*wall))wall=building.distance;
            else building={};
            struct Hit { Real distance; Entity target; };
            std::vector<Hit> hits;
            Vec3 centre=position+heading*(length/2);
            gs.hash.query(centre,length/2+s.radius+contactSpan(w,maxRadius),[&](Entity t) {
                if (!eligible(t)) return;
                const Vec3 origin=spatial?centreOf(t):w.get<Transform>(t).pos;
                const auto contact=deformationContact(w,rules,t,surface);
                const Real base=fxMax(spatial?Real::fromRatio(6,10):Real{},rules.types[w.get<Unit>(t).type].radius);
                auto d=diskHit(position,heading,length,origin,s.radius+(contact?base*2:base),spatial);
                if(d&&contact)d=sweptDeformation(contact,spatial?position-origin:flat(position-origin),
                                                 heading,length,base,s.radius,*d);
                if (d && (!wall || *d<*wall)) hits.push_back({*d,t}); // wall wins an exact tie
            });
            std::sort(hits.begin(),hits.end(),[](const Hit& a,const Hit& b){return a.distance!=b.distance ? a.distance<b.distance : a.target.index<b.target.index;});
            // Resolve only the first contact, then re-query: a suffix may change radius/speed,
            // and an impact payload may teleport, spawn or kill another candidate.
            if (!hits.empty()) {
                const auto hit=hits.front();
                Real elapsed=fxMin(slice,slice*(hit.distance/fullLength));
                position+=heading*hit.distance;
                transport(position,elapsed);
                s.distanceLeft=fxMax(Real{},s.distanceLeft-hit.distance);
                s.lifetimeLeft=fxMax(Real{},s.lifetimeLeft-elapsed); s.age+=elapsed; timeLeft-=elapsed;
                if (s.hit.size()>=256) { alive=false; break; }
                s.hit.push_back(hit.target);
                Projectile shot=p;
                bool replaced=contact(position);
                if(shotWeapon&&!shotWeapon->wrecksTag.empty()&&w.has<Unit>(hit.target)&&
                   (rules.types[w.get<Unit>(hit.target).type].tags&rules.tagMask(shotWeapon->wrecksTag)))
                    shot.damage=fxMax(shot.damage,w.get<Unit>(hit.target).hp*100+Real::fromInt(1000));
                impact(shot,hit.target,position);
                if (replaced) { alive=false; break; }
                bool pass=projectile::pass(s,f);
                if (!pass || s.distanceLeft<=Real{} || s.lifetimeLeft<=Real{}) { alive=false; break; }
                if (fitted) { fitted=false; p.total={}; p.travel={}; }
                continue;
            }
            if(building.distance){
                const auto key="building_rocket_"+std::to_string(building.entity.packed())+"_";
                triggerState(w).vars[key+"pending"]=kOne;
                triggerState(w).vars[key+"x"]=position.x+heading.x*(*building.distance);
                triggerState(w).vars[key+"z"]=position.z+heading.z*(*building.distance);
            }
            Real finish=wall ? *wall : length;
            position+=(!wall&&finish==fullLength)?delta:heading*finish;
            transport(position,slice);
            s.distanceLeft=fxMax(Real{},s.distanceLeft-finish);
            s.lifetimeLeft=fxMax(Real{},s.lifetimeLeft-slice); s.age+=slice; timeLeft-=slice;
            if (fitted && !wall && finish==fullLength && s.age>=arc.duration) {
                position=p.aim; landArc();
            } else if (wall || s.distanceLeft<=Real{} || s.lifetimeLeft<=Real{}) { alive=false; spent=true; }
            if (alive) for (size_t i=0;i<s.cursor;++i) {
                const auto& m=f.modifiers[i];
                if (m.kind==ProjectileModKind::Split && m.timed && !(s.consumed&(1u<<i)) && s.age>=m.after) split(i,position);
            }
        }
        // free fire (arsenal, kLayerFreeFire): a splash weapon goes off where its flight ends (a rocket into a wall)
        if (!arcLanded && spent && p.effList<0 && p.splash>Real{} && (p.layers&kLayerFreeFire) && p.sourceType<rules.types.size() && p.weapon>=0) {
            const auto& wd=rules.types[p.sourceType].weapons[size_t(p.weapon)];
            std::vector<Entity> splash;
            gs.hash.query(position,p.splash+maxRadius,[&](Entity t) {
                if (eligible(t) && distance(position,w.get<Transform>(t).pos)<=p.splash) splash.push_back(t);
            });
            std::sort(splash.begin(),splash.end(),[](Entity a,Entity b){return a.index<b.index;});
            for (Entity t:splash) core.dealDamage(sim,t,p.damage*s.damageScale,p.damageType,p.source,p.owner,&wd);
        }
        if (!alive && (arcLanded || spent || p.splash>Real{}) && p.effList<0 && (p.layers&kLayerFreeFire) && p.weapon>=0)
            sim.emit({kEvShotEnd,p.owner,p.source,kNullEntity,int64_t(p.weapon),position});   // sparks at the wall, the rocket's blast (fx / audio "end")
        if (w.alive(entity) && w.has<Projectile>(entity)) {
            w.get<Projectile>(entity)=std::move(p);
            auto& tr=w.get<Transform>(entity); tr.prevPos=previous; tr.pos=position;
            if (!alive) {
                sim.emit(projectileFinishedEvent(entity, w.get<Projectile>(entity), position));
                w.destroyLater(entity);
            }
        }
    }
    // New projectiles never get a second movement update in their birth tick.
    for (auto& spawn:spawns) {
        Entity e=w.create();
        w.add<Transform>(e,Transform{spawn.at,spawn.at,Real{}});
        w.add<Owner>(e,Owner{spawn.p.owner});
        w.add<Projectile>(e,std::move(spawn.p));
        const auto& p=w.get<Projectile>(e);
        sim.emit({kEvProjectileLaunch,p.owner,e,p.source,p.effList,spawn.at});
    }
}
}
