// Planets (docs/planets.md §3): the map `world` block, placement on cube-sphere bodies, movement on surfaces
// and orbit shells, vision over the sphere (horizon included), interplanetary transit. Flat maps never get
// here: every entry point is guarded by the planet surface binding.
#include "DeformationCollision.h"
#include "engine/game/MapZone.h"
#include "Internal.h"
#include "PlanetSurfaceState.h"
#include "engine/world/PlanetTerrainWater.h"
#include "PlanetSeaVolume.h"
#include "PlanetSeaGrid.h"
#include "engine/world/nereid/NereidSphereDrift.h"
#include "engine/core/FixedMath.h"
#include "engine/world/nereid/NereidSphereInteractions.h"
#include <algorithm>
#include <stdexcept>

namespace aiverse::game {
using namespace detail;

namespace {
BodyKind parseKind(const std::string& k, const std::string& where) {
    if (k == "planet") return BodyKind::Planet;
    if (k == "moon") return BodyKind::Moon;
    if (k == "star") return BodyKind::Star;
    if (k == "plane") throw std::runtime_error(where + ": kind 'plane' is implicit (a map without a world block)");
    throw std::runtime_error(where + ": unknown kind '" + k + "' (planet, moon, star)");
}
} // namespace

const Surface* GameCore::surface(Simulation& sim) const {
    // Existing tick systems already declare the grid owner. Avoid an undeclared
    // resource read here by using the binding installed by bindPlanetSurface.
    const auto* gs = sim.world().resourceConst<GameState>();
    return gs ? gs->grid.surf.get() : nullptr;
}

uint32_t GameCore::minimumSaveVersion(const Simulation& sim) const {
    if(systems_)return systems_->minimumSaveVersion(sim);
    const auto* gs=sim.world().resourceConst<GameState>();
    if(gs && !gs->waves.empty())return 21;
    if((gs && !gs->regions.empty()) || sim.world().resourceConst<MapZoneIndex>())return 20;
    if(hasNativeCooldowns(sim.world()))return 19;   // native commands without a Lua script stream
    if(usesGameplayData(sim.world()))return 18;   // gameplay data written by game code (SpeedModifier ... UpgradeModifier)
    if(rules_->movement.pipelinedAvoidance)return 17;   // Mobile::plan (pipelined ORCA velocity)
    if(rules_->fog.memory)return 16;   // fog memory records / orders on remembered targets
    if(rules_->movement.asyncPaths)return 14;   // waiting unit path requests (Mobile::pathWait, GameState::pathSeq)
    bool provenance=false;
    sim.world().eachExistingConst<Projectile>([&](Entity,const Projectile& p) {
        provenance |= p.program.origin != projectile::FlightOrigin::Unknown;
    });
    if(provenance)return 13;
    return planetSurfaceState(sim.world()).revision?12u:0u;
}
bool GameCore::stagePlanetTerrain(World& staged,const Surface& expected,
        uint64_t expectedRevision,const Surface& candidate) const {
    const auto* current=staged.resourceConst<GameState>();
    if(systems_||!current||!current->grid.hf||planetSurfaceState(staged).surface.get()!=&expected||
       current->grid.surf.get()!=&expected||planetSurfaceState(staged).revision!=expectedRevision||
       expectedRevision==UINT64_MAX||candidate.tab!=expected.tab||
       candidate.corners==expected.corners||
       !validPlanetSurfaceCorners(expected,candidate.corners))return false;
    // Only the corner payload is accepted; all topology and body data are
    // inherited from the canonical source, never from untrusted candidate.
    auto next=std::make_shared<Surface>(expected);
    next->corners=candidate.corners;
    if(!reconcilePlanetSeaVolumes(staged,expected,*next))return false;
    auto* gs=staged.resource<GameState>();
    bindPlanetSurface(staged,*gs,std::move(next),expectedRevision+1);
    gs->grid.enableSphereHeights(rules_->levelHeight);
    if(!refreshPlanetSeaGrid(staged,*gs->grid.surf,gs->grid))return false;
    gs->grid.invalidateSphereTerrain();
    gs->visionToken=0;
    laneNetwork(staged).lanesDirty=true;
    return true;
}
bool GameCore::reconcilePlanetGroundUnits(World& staged,const Surface& previous,
        const std::vector<uint64_t>& preservePose) const {
    const auto* gs=staged.resourceConst<GameState>();
    if(systems_||!gs||!gs->grid.surf||gs->grid.surf->tab!=previous.tab||
       !std::is_sorted(preservePose.begin(),preservePose.end()))return false;
    const auto next=gs->grid.surf;
    struct Move {Entity entity;Vec3 position;};
    std::vector<Move> moves;
    staged.eachExistingConst<Unit>([&](Entity e,const Unit& u){
        if(std::binary_search(preservePose.begin(),preservePose.end(),e.packed())||
           u.type>=rules_->types.size()||u.hp <= Real{}||
           (u.flags&(kUnitOffMap|kUnitInTransit|kUnitPossessed)))return;
        const auto& type=rules_->types[u.type];
        if(type.layer&(kLayerAir|kLayerOrbit))return;
        const auto* tr=staged.tryGetConst<Transform>(e);
        const auto* authored=staged.tryGetConst<AuthoredPose>(e);
        if(!tr||(authored&&authored->hasY)||!Surface::onSphere(tr->pos))return;
        const int body=previous.bodyAt(tr->pos);
        if(!previous.bodies[size_t(body)].hasSurface())return;
        if((type.layer&kLayerNaval)&&gs->grid.liveSeaRadius(body)>Real{}){
            const auto pos=placePlanetNaval(*next,gs->grid,tr->pos);
            if(pos!=tr->pos)moves.push_back({e,pos});
            return;
        }
        if(!(type.layer&(kLayerGround|kLayerSandOnly))||(type.layer&kLayerNaval))return;
        // Only terrain-attached units are moved. Preserve their radial
        // offset and avoid teleporting arbitrary airborne owner states.
        const auto oldHeight=previous.heightAt(tr->pos);
        const auto newHeight=next->heightAt(tr->pos);
        if(oldHeight==newHeight||fxAbs(previous.altitude(tr->pos)-oldHeight)>Real::fromRatio(1,8))return;
        moves.push_back({e,tr->pos+previous.up(tr->pos)*(newHeight-oldHeight)});
    });
    // Float numeric mode: map positions with whole face coordinates sit exactly on cell borders, and a radial move
    // re-rounds the direction to either side. Pull such a point toward its old cell centre by a few nanoradians so
    // the move stays radial in effect and keeps its cell (the deterministic mode keeps its exact arithmetic).
    if constexpr(!kDeterministicSimulation){
        for(auto& move:moves){
            const auto old=staged.tryGetConst<Transform>(move.entity)->pos;
            const int cell=next->cellAt(old),body=next->bodyAt(old);
            if(cell<0||next->cellAt(move.position)==cell)continue;
            const Vec3 o=Surface::anchor(body),toward=next->cellDir(cell);
            const Real r=(move.position-o).length();
            Vec3 d=fxNormalize(move.position-o);
            for(int i=0;i<12&&next->cellAt(o+d*r)!=cell;++i)d=fxNormalize(d+toward*realFromDouble(1e-9*double(1<<(2*i))));
            move.position=o+d*r;
        }
    }
    // Validate before writing. Angular position, body and spatial bucket
    // must remain stable; movement along a radius is not a new grid cell.
    for(const auto& move:moves){
        const auto old=staged.tryGetConst<Transform>(move.entity)->pos;
        if(next->bodyAt(old)!=next->bodyAt(move.position)||
           next->cellAt(old)!=next->cellAt(move.position)||
           next->bucketOf(old)!=next->bucketOf(move.position))return false;
    }
    for(const auto& move:moves)staged.get<Transform>(move.entity).pos=move.position;
    return true;
}
int GameCore::bodyOf(Simulation& sim, Vec3 p) const {
    const Surface* s = surface(sim);
    return s ? s->bodyAt(p) : 0;
}

Vec3 GameCore::bodyWorldPosition(Simulation& sim, int body, uint32_t tick) const {
    const Surface* s = surface(sim);
    if (!s) return {};
    return s->bodyPosition(body, Real::fromRatio(int64_t(tick), int64_t(sim.tickRate())));
}

Vec3 GameCore::worldPosition(Simulation& sim, Entity e, uint32_t tick) const {
    World& w = sim.world();
    auto* tr = w.tryGet<Transform>(e);
    if (!tr) return {};
    const Surface* s = surface(sim);
    if (!s) return tr->pos;
    if (auto* t = w.tryGet<Transit>(e)) {
        const uint32_t span = std::max<uint32_t>(1, t->arrive - t->depart);
        const uint32_t k = std::min(span, tick > t->depart ? tick - t->depart : 0);
        return t->fromWorld + (t->toWorld - t->fromWorld) * Real::fromRatio(int64_t(k), int64_t(span));
    }
    const int b = s->bodyAt(tr->pos);
    return bodyWorldPosition(sim, b, tick) + (tr->pos - Surface::anchor(b));
}

uint8_t GameCore::cellVision(Simulation& sim, uint8_t player, int body, int face, int x, int y) const {
    const Surface* s = surface(sim);
    if (!s || body < 0 || size_t(body) >= s->bodies.size() || player >= game::sideCount<game::SideVision>(sim.world())) return 0;
    const BodyDef& b = s->bodies[size_t(body)];
    if (!b.hasSurface() || face < 0 || face > 5 || x < 0 || y < 0 || x >= b.faceSize || y >= b.faceSize) return 0;
    if (player == 0) return 2;
    return game::sideOf<game::SideVision>(sim.world(), player).cells[size_t(s->gridCell(body, face, x, y))];
}

Vec3 GameCore::lift(Simulation& sim, Vec3 p, Real h) const {
    const Surface* s = surface(sim);
    if (!s) { p.y = groundHeight(sim, p) + h; return p; }
    if (!Surface::onSphere(p)) return p;
    // airborne / orbit positions keep their altitude; ground positions go to the surface + h
    if (s->altitude(p) > s->heightAt(p) + Real::fromInt(1)) return p;
    return s->project(p, h);
}

Vec3 GameCore::mapPos(Simulation& sim, const Json& p) const {
    const Surface* s = surface(sim);
    if (!p.isObject()) {
        Vec3 v{p[0].fx(), Real{}, p[p.size() >= 3 ? 2 : 1].fx()};
        if (s) throw std::runtime_error("map position: planet maps place things with {\"body\", \"face\", \"x\", \"y\"}");
        return v;
    }
    if (!s) throw std::runtime_error("map position {body, face, x, y}: the map has no world block");
    int b = p["body"].isString() ? s->findBody(p.getStr("body")) : int(p["body"].integer(s->startBody));
    if (b < 0 || size_t(b) >= s->bodies.size()) throw std::runtime_error("map position: unknown body '" + p.getStr("body") + "'");
    const BodyDef& bd = s->bodies[size_t(b)];
    if (!bd.hasSurface()) throw std::runtime_error("map position: body '" + bd.id + "' has no surface");
    const int face = int(p.getInt("face", 0));
    if (face < 0 || face > 5) throw std::runtime_error("map position: face must be 0..5");
    const Real n = Real::fromInt(bd.faceSize);
    const Real a = fxClamp(p.getFx("x"), Real{}, n), c = fxClamp(p.getFx("y"), Real{}, n);
    return Surface::anchor(b) + s->facePoint(b, face, a, c);
}

void GameCore::setupWorld(Simulation& sim, const Json& map) {
    GameState& gs = state(sim);
    MapGrid& g = gs.grid;
    const Json& wj = map["world"];
    auto surf = std::make_shared<Surface>();
    std::vector<std::string> parents;
    const auto& items = wj["bodies"].items();
    if (items.empty()) throw std::runtime_error("map world: no bodies");
    if (int(items.size()) > Surface::kMaxBodies) throw std::runtime_error("map world: at most " + std::to_string(Surface::kMaxBodies) + " bodies");
    for (const Json& bj : items) {
        BodyDef b;
        b.id = bj.getStr("id", "body" + std::to_string(surf->bodies.size()));
        const std::string where = "map world body '" + b.id + "'";
        if (surf->findBody(b.id) >= 0) throw std::runtime_error(where + ": defined twice");
        b.kind = parseKind(bj.getStr("kind", "planet"), where);
        b.radius = bj.getFx("radius", Real::fromInt(32));
        if (b.radius < Real::fromInt(2) || b.radius > Real::fromInt(1200)) throw std::runtime_error(where + ": radius must be 2..1200");
        b.faceSize = b.kind == BodyKind::Star ? 0 : int(bj.getInt("faceSize", 0));
        if (b.kind != BodyKind::Star && (b.faceSize < 2 || b.faceSize > 512)) throw std::runtime_error(where + ": faceSize must be 2..512");
        b.seaLevel = bj.getFx("seaLevel");
        b.orbitAltitude = bj.getFx("orbitAltitude", b.radius * Real::fromRatio(15, 100));
        if (b.orbitAltitude <= Real{} || b.radius + b.orbitAltitude > Real::fromInt(1500)) throw std::runtime_error(where + ": orbitAltitude must be > 0 (radius + altitude <= 1500)");
        const Json& o = bj["orbit"];
        parents.push_back(o.isObject() ? o.getStr("around") : "");
        if (o.isObject()) {
            b.orbitRadius = o.getFx("radius");
            b.orbitPeriod = o.getFx("period");
            b.orbitPhase = o.getFx("phase");
            if (b.orbitPeriod <= Real{}) throw std::runtime_error(where + ": orbit.period must be > 0 (seconds)");
        }
        if (bj["pos"].isArray()) b.pos = {bj["pos"][0].fx(), bj["pos"][1].fx(), bj["pos"][2].fx()};
        surf->bodies.push_back(b);
    }
    for (size_t i = 0; i < parents.size(); ++i) {
        if (parents[i].empty()) continue;
        const int p = surf->findBody(parents[i]);
        if (p < 0 || p >= int(i)) throw std::runtime_error("map world body '" + surf->bodies[i].id + "': orbit.around '" + parents[i] + "' must name an earlier body");
        surf->bodies[i].parent = p;
    }
    surf->startBody = -1;
    if (wj.has("start")) {
        surf->startBody = surf->findBody(wj.getStr("start"));
        if (surf->startBody < 0) throw std::runtime_error("map world: unknown start body '" + wj.getStr("start") + "'");
    }
    for (size_t i = 0; i < surf->bodies.size() && surf->startBody < 0; ++i) if (surf->bodies[i].hasSurface()) surf->startBody = int(i);
    if (surf->startBody < 0) throw std::runtime_error("map world: no body with a surface");
    surf->build();
    if (surf->W * surf->H > 6 * 512 * 512 * 2) throw std::runtime_error("map world: too many cells (at most 3.1M)");
    // corners per body (terrain.corners or terrain.cornersFile -> cornersBlob)
    for (size_t bi = 0; bi < surf->bodies.size(); ++bi) {
        const BodyDef& b = surf->bodies[bi];
        if (!b.hasSurface()) continue;
        const Json& t = items[bi]["terrain"];
        const size_t n = size_t(6) * size_t(b.faceSize + 1) * size_t(b.faceSize + 1);
        std::vector<int16_t> c(n, 0);
        if (t["corners"].size() > 0) {
            if (t["corners"].size() != n) throw std::runtime_error("map world body '" + b.id + "': terrain.corners needs 6*(faceSize+1)^2 = " + std::to_string(n) + " values");
            for (size_t i = 0; i < n; ++i) c[i] = int16_t(t["corners"][i].integer());
        } else if (t.has("cornersFile")) {
            std::string err;
            if (!decodeCorners(t, 6 * (b.faceSize + 1) - 1, b.faceSize, c, &err)) throw std::runtime_error("map world body '" + b.id + "': " + err);
        }
        // seam corners are stored on 2-3 faces: average the duplicates (tools write them equal)
        const spatial::CubeSphere& cs = surf->cubeOf(int(bi));
        const int N = b.faceSize, S = (N + 1) * (N + 1);
        for (int f = 0; f < 6; ++f)
            for (int j = 0; j <= N; ++j)
                for (int i = 0; i <= N; ++i) {
                    if (i != 0 && j != 0 && i != N && j != N) continue;
                    int ids[3];
                    const int k = cs.cornerDuplicates(f, i, j, ids);
                    if (ids[0] != cs.cornerId(f, i, j)) continue;
                    int64_t sum = 0;
                    for (int m = 0; m < k; ++m) sum += c[size_t(ids[m])];
                    const int16_t v = int16_t(sum >= 0 ? (sum + k / 2) / k : -((-sum + k / 2) / k));
                    for (int m = 0; m < k; ++m) c[size_t(ids[m])] = v;
                }
        std::copy(c.begin(), c.end(), surf->corners.begin() + long(b.cornerBase));
        (void)S;
    }
    g.init(surf->W, surf->H);
    std::fill(g.flags.begin(), g.flags.end(), uint8_t(0));   // void cells of smaller bodies: never passable
    for (size_t bi = 0; bi < surf->bodies.size(); ++bi) {
        const BodyDef& b = surf->bodies[bi];
        if (!b.hasSurface()) continue;
        const int N = b.faceSize;
        const Json& faces = items[bi]["terrain"]["faces"];
        if (faces.size() != 0 && faces.size() != 6) throw std::runtime_error("map world body '" + b.id + "': terrain.faces needs 6 faces");
        for (int f = 0; f < 6; ++f) {
            const Json& fj = faces.size() ? faces[size_t(f)] : Json();
            const Json& rows = fj["rows"];
            const Json& levels = fj["levels"];
            for (int y = 0; y < N; ++y) {
                const std::string row = y < int(rows.size()) ? rows[size_t(y)].str() : std::string();
                const std::string lv = y < int(levels.size()) ? levels[size_t(y)].str() : std::string();
                for (int x = 0; x < N; ++x) {
                    const size_t i = size_t(surf->gridCell(int(bi), f, x, y));
                    const char ch = x < int(row.size()) ? row[size_t(x)] : '.';
                    const int dk = rules_->findDiggable(ch);
                    if (dk >= 0) { g.flags[i] = 0; g.dig[i] = uint8_t(dk + 1); g.digHp[i] = rules_->diggables[size_t(dk)].hardness; }
                    else g.flags[i] = cellFlagsFromChar(ch);
                    if (x < int(lv.size()) && lv[size_t(x)] >= '0' && lv[size_t(x)] <= '9') g.level[i] = int8_t(lv[size_t(x)] - '0');
                }
            }
            // resource fields per face: "fields": {"metal": ["..19.."]} digits 1..9 of fieldCellMax
            for (auto& [rid, fr] : fj["fields"].members()) {
                const int ri = rules_->findResource(rid);
                if (ri < 0) throw std::runtime_error("map world body '" + b.id + "' fields: unknown resource '" + rid + "'");
                const ResourceDef& rd = rules_->resources[size_t(ri)];
                for (int y = 0; y < N && y < int(fr.size()); ++y) {
                    const std::string row = fr[size_t(y)].str();
                    for (int x = 0; x < N && x < int(row.size()); ++x) {
                        if (row[size_t(x)] < '1' || row[size_t(x)] > '9') continue;
                        const size_t i = size_t(surf->gridCell(int(bi), f, x, y));
                        if (!(g.flags[i] & kCellGround)) continue;
                        g.fieldRes[i] = int16_t(ri);
                        g.fieldAmt[i] = rd.fieldCellMax * (row[size_t(x)] - '0') / 9;
                    }
                }
            }
        }
    }
    if (rules_->terrain.model == TerrainModel::Flat) std::fill(g.level.begin(), g.level.end(), int8_t(0));
    // NEREID seas (opt-in per body, "nereid": true | {...}): one WaterSphereComponent entity per sea, so
    // probes on units (native modules, scripts) get radial depth, buoyancy and the current. Maps without the
    // key register nothing (saves and checksums unchanged).
    std::vector<uint8_t> drift(items.size());
    bool anyDrift = false;
    for (size_t i = 0; i < items.size(); ++i) {
        const auto& sea = items[i]["nereid"];
        if (!sea.isObject() || !sea.has("drift")) continue;
        if (sea["drift"].type() != Json::Type::Bool)
            throw std::runtime_error("map world body nereid.drift must be boolean");
        drift[i] = sea.getBool("drift");
        anyDrift |= drift[i] != 0;
    }
    bool nereid = false, conservedSea = false;
    for (size_t bi = 0; bi < surf->bodies.size(); ++bi) {
        const Json& nj = items[bi]["nereid"];
        if (!(nj.isObject() || nj.boolean(false))) continue;
        const BodyDef& b = surf->bodies[bi];
        const std::string where = "map world body '" + b.id + "' nereid";
        if (!b.hasSurface()) throw std::runtime_error(where + ": a star has no sea");
        if (!nereid) {
            namespace nw = aiverse::lib::nereid;
            nw::registerNereidWaterPersistence(sim);
            nw::registerNereidBuoyancyPersistence(sim);
            nw::registerNereidSphereWaterPersistence(sim);
            if (anyDrift) {
                sim.registerPersistentComponent<nw::WaterDrifterComponent>("nereid.water_drifter", 1);
                // Immutable map choice. Read the live sea and restored terrain each tick,
                // before updating probes, so a wake observes the advected position.
                sim.addSystem(SystemAccess::named("nereid.sphere.drift")
                    .read<Mobile, Unit, nw::WaterDrifterComponent, nw::WaterSphereComponent, nw::WaterSphereWavesComponent>()
                    .readResource<GameState, RulesConfig>()
                    .write<Transform>(), [drift](Simulation& s) {
                    auto& world = s.world();
                    const auto& gs = *world.resourceConst<GameState>();
                    const auto& rules = *gameRules(world);
                    const auto& surface = *gs.grid.surf;
                    const auto& grid = gs.grid;
                    const Real seconds = s.dt() * Real::fromInt(s.tick());
                    auto advance = [&](Transform& tr) {
                        const int b = planetWaterBody(surface, tr.pos);
                        if (b < 0 || size_t(b) >= drift.size() || !drift[size_t(b)]) return;
                        const auto center = Surface::anchor(b);
                        const int from = grid.cellOf(tr.pos);
                        if (from < 0 || !grid.passable(from % grid.w, from / grid.w, kLayerNaval)) return;
                        auto sample = [&](Vec3 p) {
                            return grid.hf ? samplePlanetTerrainWater(world, surface, p, seconds)
                                           : nw::sampleSphereWaterFiltered(world, p, seconds, &center);
                        };
                        const auto water = sample(tr.pos);
                        tr.pos = nw::advectSphereCurrent(tr.pos, center, water, s.dt(), [&](Vec3 next) {
                            if (planetWaterBody(surface, next) != b) return false;
                            const int to = grid.cellOf(next);
                            if (to < 0 || !grid.canMoveCells(from, to, kLayerNaval)) return false;
                            const auto dest = sample(next);
                            return dest.found && dest.body == water.body && dest.floorRadius < dest.surfaceRadius;
                        });
                    };
                    world.eachExistingConst<Mobile>([&](Entity e, const Mobile&) {
                        const auto* u = world.tryGetConst<Unit>(e);
                        if (!u || u->hp <= Real{} || (u->flags & (kUnitOffMap | kUnitInTransit | kUnitPossessed |
                            kUnitUnderConstruction)) || rules.types[u->type].layer != kLayerNaval) return;
                        if (auto* tr = world.tryGet<Transform>(e)) advance(*tr);
                    });
                    world.eachExistingConst<nw::WaterDrifterComponent>([&](Entity e, const nw::WaterDrifterComponent& d) {
                        if (!d.enabled || world.has<Unit>(e)) return;
                        if (auto* tr = world.tryGet<Transform>(e)) advance(*tr);
                    });
                });
            }
            nw::addWaterProbeFromTransformSystem(sim, "nereid.sphere.probe");
            // Heightfield planets sample the live canonical terrain after
            // each edit/rollback. Non-heightfield and standalone hosts keep
            // the original shell policy.
            nw::SphereWaterSampler sampler;
            if(rules_->terrain.heightfield())sampler=[](const World& read,Vec3 position,Real seconds){
                const auto* state=read.resourceConst<GameState>();
                return state&&state->grid.surf?samplePlanetTerrainWater(read,*state->grid.surf,position,seconds):
                    nw::SphereWaterSample{};
            };
            SystemAccess samplerAccess;
            if (sampler) samplerAccess.readResource<GameState>()
                .read<nw::WaterSphereComponent, nw::WaterSphereWavesComponent>();
            nw::addSphereWaterSamplingSystem(sim, "nereid.sphere.sample", std::move(sampler), samplerAccess);
            nw::addSphereWaterBuoyancySystem(sim, "nereid.sphere.buoyancy");
            nw::registerNereidInteractionPersistence(sim);
            nw::registerNereidSphereInteractionPersistence(sim);
            nw::addSphereWaterInteractionSystem(sim, "nereid.sphere.interaction");
            nereid = true;
        }
        const auto seas=lib::nereid::spawnWaterSpheres(sim.world(),
            {lib::nereid::waterSphereFromJson(nj, Surface::anchor(int(bi)), b.radius + b.seaLevel, where)});
        if(nj.isObject()&&nj.getBool("conserveVolume")){
            if(!rules_->terrain.heightfield())
                throw std::runtime_error(where+": conserveVolume requires heightfield terrain");
            if(!conservedSea){registerPlanetSeaVolumePersistence(sim);conservedSea=true;}
            if(!initializePlanetSeaVolume(sim.world(),*surf,seas.front()))
                throw std::runtime_error(where+": invalid conserved sea (wet volume, <=128 face size, no gameplay waves)");
        }
    }
    std::shared_ptr<const Surface> cs = surf;
    sim.world().resource<PlanetSurfaceState>()->authoredSurface = cs;
    bindPlanetSurface(sim.world(), gs, cs, 0);
    if (rules_->terrain.heightfield()) {
        const TerrainRules& tr = rules_->terrain;
        g.slopeLimit[0] = MapGrid::slopeUnits(tr.maxSlopeGround);
        g.sandLimit = MapGrid::slopeUnits(tr.maxSlopeSand < Real{} ? tr.maxSlopeGround : tr.maxSlopeSand);
        g.buildLimit = MapGrid::slopeUnits(tr.buildSlope);
        for (size_t k = 0; k < tr.slopeClasses.size() && k < 15; ++k) g.slopeLimit[k + 1] = MapGrid::slopeUnits(tr.slopeClasses[k]);
        g.enableSphereHeights(rules_->levelHeight);
    }
    if(conservedSea){
        if(!refreshPlanetSeaGrid(sim.world(),*cs,g))throw std::runtime_error("invalid conserved sea grid");
        sim.addStateRestoredHook([](Simulation& restored){
            auto* state=restored.world().resource<GameState>();
            if(state&&state->grid.surf&&!refreshPlanetSeaGrid(restored.world(),*state->grid.surf,state->grid))
                throw std::runtime_error("invalid restored conserved sea grid");
        });
    }
}

// ================================================================= movement on spheres

void GameCore::moveSphere(Simulation& sim) {
    World& w = sim.world();
    GameState& gs = state(sim);
    MapGrid& g = gs.grid;
    const Surface& S = *gs.grid.surf;
    const Real dt = sim.dt();
    auto place = [&](const UnitType& t, Vec3 p) {   // keep a position on its layer
        if (t.layer & kLayerOrbit) return S.toShell(p, S.bodies[size_t(S.bodyAt(p))].shellRadius());
        if((t.layer&kLayerNaval)&&!(t.layer&kLayerAir)&&g.liveSeaRadius(S.bodyAt(p))>Real{})return placePlanetNaval(S,g,p);
        return S.project(p);
    };
    // 1) path following on the tangent plane, re-projected onto the surface / shell every step
    w.each<Mobile, Unit, Transform>([&](Entity e, Mobile& m, Unit& u, Transform& tr) {
        if (!m.moving || m.pathWait || (u.flags & (kUnitInHand | kUnitPossessed))) return;
        auto* b = w.tryGet<Buffs>(e);
        if (b && b->stunUntil > sim.tick()) return;
        if (rules_->advancedEffects && (statusFlags(sim, e) & (kStStun | kStRoot))) return;
        const UnitType& t = rules_->types[u.type];
        if (m.goalRadius > Real{} && dist2D(tr.pos, m.goal) <= m.goalRadius) { m.moving = false; m.path.clear(); return; }
        Real step = stat(sim, e, Stat::Speed) * dt;
        const bool free = (t.layer & kLayerAir) != 0;
        while (m.pathPos < m.path.size() && step > Real{}) {
            const Vec3 wp = m.path[m.pathPos];
            Vec3 d = S.tangent(tr.pos, wp - tr.pos);
            Real len = dist2D(tr.pos, wp);
            const Real dl = d.length();
            if (dl > Real{} && g.hf && !free) {          // uphill slower, downhill faster
                const Vec3 ahead = S.project(tr.pos + d * (kHalf / dl));
                const Real climb = (S.heightAt(ahead) - S.heightAt(tr.pos)) * 2;
                const Real f = climb > Real{} ? kOne - rules_->terrain.uphillSpeed * climb : kOne - rules_->terrain.downhillSpeed * climb;
                step = step * fxClamp(f, Real::fromRatio(1, 4), Real::fromInt(2));
            }
            Vec3 next = len <= step || dl == Real{} ? place(t, wp) : place(t, tr.pos + d * (step / dl));
            if (!free) {
                const int c0 = g.cellOf(tr.pos), c1 = g.cellOf(next);
                if((t.layer&kLayerNaval)&&g.liveSeaRadius(S.bodyAt(tr.pos))>Real{}&&
                   c0!=c1&&(c1<0||!g.passable(c1%g.w,c1/g.w,t.pathLayer))){m.stuck+=dt;break;}
                if (c0 != c1 && c0 >= 0 && g.passable(c0 % g.w, c0 / g.w, t.pathLayer) && !g.canMoveCells(c0, c1, t.pathLayer)) {
                    // flow-field followers slide along the wall (the move split on the face axes); others stop as before
                    bool slid = false;
                    if (m.flow && dl > Real{}) {
                        Vec3 east, south;
                        S.frame(tr.pos, east, south);
                        const Vec3 mv = d * (fxMin(step, len) / dl);
                        for (const Vec3 axis : {east, south}) {
                            const Vec3 np = place(t, tr.pos + axis * mv.dot(axis));
                            const int cn = g.cellOf(np);
                            if (cn == c0 || g.canMoveCells(c0, cn, t.pathLayer)) { tr.pos = np; slid = true; break; }
                        }
                    }
                    m.stuck += dt;
                    if (slid) m.stuck -= dt / 2;
                    break;
                }
            }
            if (dl > Real{}) u.facing = d / dl;
            if (len <= step) { tr.pos = next; step -= len; ++m.pathPos; }
            else { tr.pos = next; step = Real{}; }
        }
        if (m.pathPos >= m.path.size()) { m.moving = false; m.path.clear(); }
        if (m.stuck > kOne) {
            m.stuck = Real{};
            // on a flow field: re-sample it (crowds clear by themselves; the field already holds the way around the
            // obstacles). Only a unit stuck over and over (a new wall the field can't see yet) falls back to A*.
            if (m.flow && ++m.flowStuck < 6) { m.path.clear(); m.pathPos = 0; m.path.push_back(m.goal); }
            else {
            m.flow = false;
            unitPath(sim, e, m, t, tr.pos, 40000, MapGrid::clearanceFor(t.radius), true, 0);
            m.moving = !m.path.empty() || m.pathWait;
            }
        }
    });
    // 2) separation of overlapping units on the same layer (tangent plane)
    if (rules_->movement.separation) {
    struct Push { Entity e; Vec3 d; };
    std::vector<Push> pushes;
    w.each<Mobile, Unit, Transform>([&](Entity e, Mobile& m, Unit& u, Transform& tr) {
        if (u.flags & kUnitInHand) return;
        const UnitType& t = rules_->types[u.type];
        Vec3 acc{};
        bool any = false;
        gs.hash.query(tr.pos, contactSpan(w,t.radius * 2 + kOne,t.radius), [&](Entity o) {
            if (o == e) return;
            auto* ou = w.tryGet<Unit>(o);
            if (!ou || !w.has<Mobile>(o) || (ou->flags & kUnitInHand)) return;
            const UnitType& ot = rules_->types[ou->type];
            if (((ot.layer ^ t.layer) & kLayerOrbit) || !(ot.layer & t.layer)) return;
            Vec3 d = S.tangent(tr.pos, tr.pos - w.get<Transform>(o).pos);
            Real len = d.length();
            const Real overlap = deformationContact(w,*rules_,e,&S).radius(d*Real::fromInt(-1),t.radius)
                         + deformationContact(w,*rules_,o,&S).radius(d,ot.radius) - len - Real::fromRatio(3, 100);
            if (overlap <= Real{}) return;
            if (len == Real{}) {
                Vec3 east, south;
                S.frame(tr.pos, east, south);
                d = e.index < o.index ? east : east * Real::fromInt(-1);
                len = kOne;
            }
            const Real share = (m.moving ? Real::fromRatio(2, 3) : Real::fromRatio(1, 3));
            acc += d * (overlap * share / len);
            any = true;
        });
        if (!any) return;
        const Real maxPush = t.speed * dt / 2 + Real::fromRatio(1, 50);
        const Real len = acc.length();
        if (len > maxPush) acc = acc * (maxPush / len);
        pushes.push_back({e, acc});
    });
    for (auto& p : pushes) {
        Transform& tr = w.get<Transform>(p.e);
        const UnitType& t = rules_->types[w.get<Unit>(p.e).type];
        const Vec3 np = place(t, tr.pos + p.d);
        if (!(t.layer & kLayerAir)) {
            const int c0 = g.cellOf(tr.pos), c1 = g.cellOf(np);
            if((t.layer&kLayerNaval)&&g.liveSeaRadius(S.bodyAt(tr.pos))>Real{}&&
               c0!=c1&&(c1<0||!g.passable(c1%g.w,c1/g.w,t.pathLayer)))continue;
            if (c0 != c1 && !g.canMoveCells(c0, c1, t.pathLayer) && c0 >= 0 && g.passable(c0 % g.w, c0 / g.w, t.pathLayer)) continue;
        }
        tr.pos = np;
    }
    }
}

// ================================================================= interplanetary transit

bool GameCore::canTransit(Simulation& sim, Entity e, int body) const {
    World& w = sim.world();
    const Surface* S = surface(sim);
    if (!S || body < 0 || size_t(body) >= S->bodies.size() || !S->bodies[size_t(body)].hasSurface()) return false;
    auto* u = w.tryGet<Unit>(e);
    if (!u || u->hp <= Real{} || (u->flags & (kUnitInHand | kUnitUnderConstruction)) || !w.has<Mobile>(e)) return false;
    if (!(rules_->types[u->type].layer & kLayerOrbit)) return false;
    return S->bodyAt(w.get<Transform>(e).pos) != body;
}

void GameCore::applyTransit(Simulation& sim, const Command& cmd) {
    World& w = sim.world();
    const Surface* S = surface(sim);
    if (!S || cmd.param < 0 || cmd.param >= int64_t(S->bodies.size())) return;
    const int to = int(cmd.param);
    for (Entity e : cmd.units) {
        if (!w.alive(e) || !w.has<Owner>(e) || w.get<Owner>(e).player != cmd.player || !canTransit(sim, e, to)) continue;
        Transform& tr = w.get<Transform>(e);
        const UnitType& t = rules_->types[w.get<Unit>(e).type];
        const int from = S->bodyAt(tr.pos);
        const uint32_t now = sim.tick();
        Transit tx;
        tx.from = int16_t(from); tx.to = int16_t(to); tx.depart = now;
        tx.fromWorld = bodyWorldPosition(sim, from, now) + (tr.pos - Surface::anchor(from));
        // arrive on the side of the target shell that faces the departure point (positions at departure)
        const Vec3 tc = bodyWorldPosition(sim, to, now);
        Vec3 dir = fxNormalize(tx.fromWorld - tc);
        if (dir.lengthSq() == Real{}) dir = {kOne, Real{}, Real{}};
        tx.arrival = dir * S->bodies[size_t(to)].shellRadius();
        tx.toWorld = tc + tx.arrival;
        const Real speed = fxMax(t.transitSpeed, Real::fromRatio(1, 10));
        const Real secs = (tx.toWorld - tx.fromWorld).length() / speed;
        tx.arrive = now + std::max<uint32_t>(1, uint32_t((secs * int64_t(sim.tickRate())).toInt()));
        stopMoving(sim, e);
        if (auto* ord = w.tryGet<Orders>(e)) ord->queue.clear();
        if (auto* c = w.tryGet<Combat>(e)) c->target = kNullEntity;
        w.get<Unit>(e).flags |= uint8_t(kUnitInHand | kUnitInTransit);
        if (w.has<Transit>(e)) w.get<Transit>(e) = tx; else w.add<Transit>(e, tx);
        sim.emit({kEvTransitStart, cmd.player, e, kNullEntity, to, tr.pos});
    }
}

void sysTransit(Simulation& sim) {
    World& w = sim.world();
    std::vector<Entity> arrived;
    w.each<Transit>([&](Entity e, Transit& t) { if (sim.tick() >= t.arrive) arrived.push_back(e); });
    for (Entity e : arrived) {
        const Transit t = w.get<Transit>(e);
        w.remove<Transit>(e);
        if (!w.has<Unit>(e)) continue;
        Unit& u = w.get<Unit>(e);
        u.flags &= uint8_t(~(kUnitInHand | kUnitInTransit));
        Transform& tr = w.get<Transform>(e);
        tr.pos = Surface::anchor(t.to) + t.arrival;
        tr.prevPos = tr.pos;
        sim.emit({kEvTransitEnd, w.get<Owner>(e).player, e, kNullEntity, t.to, tr.pos});
    }
}

void GameCore::hashWorld(Simulation& sim, Hasher& h) {
    World& w = sim.world();
    const Surface& S = *state(sim).grid.surf;
    h.u32(uint32_t(S.bodies.size()));
    for (auto& b : S.bodies) { h.u32(uint32_t(b.faceSize)); h.fx(b.radius); h.fx(b.orbitPeriod); }
    for (size_t i = 0; i < S.corners.size(); i += 17) h.i32(S.corners[i]);
    const auto& planet = planetSurfaceState(w);
    if(planet.revision){
        h.str("game.planet.terrain.v1");h.u64(planet.revision);
        h.u64(planetSurfaceRecipeHash(*planet.authoredSurface));
        h.u64(uint64_t(S.corners.size()));
        for(auto corner:S.corners)h.i32(corner);
    }
    w.each<Transit>([&](Entity e, Transit& t) { h.u64(e.packed()); h.i32(t.from); h.i32(t.to); h.u32(t.depart); h.u32(t.arrive); h.v3(t.arrival); });
}

} // namespace aiverse::game
