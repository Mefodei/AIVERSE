// TerraWeave Stage65: budgeted deterministic tree/shrub ecology.
// Uses existing RootAnchor/PlantEnvironment and Arbor forest presentation.
// Does not allocate an ECS entity for cosmetic trees or for grass blades.
// NEREID owns water; the host supplies light/moisture/nutrient snapshots.
// Dead != fallen != harvested. Recruitment creates NEW stable plant IDs.
#pragma once
#include "engine/world/TerraWeaveRootEvents.h"
#include "engine/core/Archive.h"
#include "engine/spatial/SortedCellGrid.h"
#include <algorithm>
#include <cstddef>
#include <compare>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

namespace aiverse::terraweave {

struct ForestEcologySpecies {
    uint32_t speciesId=0;
    uint64_t matureTicks=120000;
    uint64_t lifespanTicks=2400000;
    uint64_t seedIntervalTicks=24000;
    uint64_t shadeDeathTicks=240000;
    uint64_t floodDeathTicks=80000; // continuous flooded exposure
    uint64_t droughtDeathTicks=240000;
    uint32_t shadeTolerancePermille=240;
    uint32_t floodTolerancePermille=450; // 0..1000 tolerated immersion
    uint32_t minSoilWaterPermille=150;
    uint32_t crownRadiusFactorPermille=3000; // multiplier of root radius
    uint32_t seedSpreadCm=700;
    uint32_t inheritancePermille=0; // zero keeps the original lifecycle
    uint32_t variationPermille=0;   // founder and per-birth deviation
};

inline void validateForestEcologySpecies(const ForestEcologySpecies& s) {
    if(!s.speciesId || !s.matureTicks || !s.lifespanTicks ||
       s.matureTicks>=s.lifespanTicks ||
       s.lifespanTicks>1000000000000ull ||
       !s.seedIntervalTicks || s.seedIntervalTicks>1000000000000ull ||
       !s.shadeDeathTicks || s.shadeDeathTicks>1000000000000ull ||
       !s.floodDeathTicks || s.floodDeathTicks>1000000000000ull ||
       !s.droughtDeathTicks || s.droughtDeathTicks>1000000000000ull ||
       s.shadeTolerancePermille>1000 ||
       s.floodTolerancePermille>1000 ||
       s.minSoilWaterPermille>1000 ||
       s.crownRadiusFactorPermille<100 || s.crownRadiusFactorPermille>10000 ||
       s.inheritancePermille>1000 || s.variationPermille>500 ||
       s.seedSpreadCm<50 || s.seedSpreadCm>20000)
        throw std::invalid_argument("TerraWeave invalid forest ecology species");
}

struct ForestEcologySettings {
    uint32_t intervalTicks=32;      // process bounded slice every N sim ticks
    uint32_t maxPlantsPerStep=256;  // <=1024 expensive shade/light checks
    uint32_t maxTrackedPlants=65536;// only interactable rooted subset
    uint32_t maxRecruitsPerStep=8;   // <=64 authoritative saplings/tick slice
    uint32_t minimumSoilWaterPermille=250;
    uint32_t minimumSoilNutrientsPermille=250;
};

inline void validateForestEcologySettings(const ForestEcologySettings& s) {
    if(!s.intervalTicks || s.intervalTicks>100000 ||
       !s.maxPlantsPerStep || s.maxPlantsPerStep>1024 ||
       !s.maxTrackedPlants || s.maxTrackedPlants>262144 ||
       !s.maxRecruitsPerStep || s.maxRecruitsPerStep>64 ||
       s.minimumSoilWaterPermille>1000 ||
       s.minimumSoilNutrientsPermille>1000)
        throw std::invalid_argument("TerraWeave invalid forest ecology settings");
}

struct ForestLineage {
    uint64_t parentKey=0;
    uint32_t generation=0;
    uint32_t maturityFactor=1000,waterFactor=1000;
    bool established=false;
    bool operator==(const ForestLineage&) const = default;
};

struct ForestEcologyPlantState {
    AnchoredPlantId id{};
    uint64_t lastEvaluatedTick=0;
    uint64_t shadeStressTicks=0;
    uint64_t floodStressTicks=0,droughtStressTicks=0;
    uint64_t lastSeedEpoch=0;
    bool dead=false;
    bool recruited=false; // new procedural-age sapling, not an old scatter tree
    ForestLineage lineage{};
};

// GPU-TWIN: exempt — discrete founder and accepted birth events only.
// Keep the site penalty out of the genes inherited by the next generation.
inline ForestLineage forestLineage(const ForestEcologySpecies& s,AnchoredPlantId id,
                                   const ForestEcologyPlantState* parent) {
    const auto gene=[&](uint32_t inherited,uint64_t salt){
        const auto hash=detail::mix64(id.key^(uint64_t(id.speciesId)<<32)^salt);
        const int mutation=int(hash%(2*s.variationPermille+1))-int(s.variationPermille);
        const int bias=(int(inherited)-1000)*int(s.inheritancePermille)/1000;
        return uint32_t(std::clamp(1000+bias+mutation,500,1500));
    };
    ForestLineage result;
    if(parent){
        if(parent->lineage.generation==UINT32_MAX)
            throw std::overflow_error("TerraWeave forest generation");
        result.parentKey=parent->id.key;
        result.generation=parent->lineage.generation+1;
    }
    result.maturityFactor=gene(parent?parent->lineage.maturityFactor:1000,0x67726f77);
    result.waterFactor=gene(parent?parent->lineage.waterFactor:1000,0x77617472);
    return result;
}

struct ForestEcologyResource {
    uint32_t version=1;
    uint64_t initialTick=0;
    uint64_t lastStepTick=0;
    uint64_t cursor=0;        // next rooted plant in stable species/key order
    uint64_t revision=0;
    bool initialized=false;
    std::vector<ForestEcologyPlantState> plants; // sorted by id
};

inline void validateForestEcologyResource(const ForestEcologyResource& state) {
    if((state.version!=1 && state.version!=2) || state.plants.size()>262144u ||
       (state.initialized && state.lastStepTick<state.initialTick))
        throw std::invalid_argument("TerraWeave invalid forest ecology resource");
    AnchoredPlantId last{};
    bool started=false;
    for(const auto& item:state.plants) {
        const auto& g=item.lineage;
        if((state.version==1 && g!=ForestLineage{}) ||
           g.maturityFactor<500 || g.maturityFactor>1500 ||
           g.waterFactor<500 || g.waterFactor>1500 ||
           bool(g.parentKey)!=bool(g.generation) || g.parentKey==item.id.key ||
           (g.parentKey && !item.recruited))
            throw std::invalid_argument("TerraWeave malformed forest lineage");
        if(!item.id.key || !item.id.speciesId ||
           (started && !(last<item.id)) ||
           (state.initialized && item.lastEvaluatedTick>state.lastStepTick))
            throw std::invalid_argument("TerraWeave malformed forest ecology record");
        started=true;last=item.id;
    }
}
inline void io(Archive& a,ForestEcologyPlantState& p) {
    a(p.id.speciesId,p.id.key,p.lastEvaluatedTick,
      p.shadeStressTicks,p.floodStressTicks,p.droughtStressTicks,
      p.lastSeedEpoch,p.dead,p.recruited);
}
inline void io(Archive& a,ForestEcologyResource& state) {
    a(state.version,state.initialTick,state.lastStepTick,
      state.cursor,state.revision,state.initialized);
    if(state.version!=1 && state.version!=2){a.fail();return;}
    uint32_t count=a.count(state.plants.size(),state.version==2?75:54);
    if(!a.ok() || count>262144u){a.fail();return;}
    if(!a.writing())state.plants.assign(count,{});
    for(auto& p:state.plants) {
        if(!a.ok())break;
        a(p);
        if(state.version==2){
            auto& g=p.lineage;
            a(g.parentKey,g.generation,g.maturityFactor,g.waterFactor,g.established);
        }
    }
    if(!a.writing() && a.ok()) {
        try{validateForestEcologyResource(state);}
        catch(const std::exception&){a.fail();}
    }
}

// A canopy bucket is 32m; each tree/shrub contributes to only the buckets
// intersecting a capped circular crown (radius <=20m). Expensive reads
// touch nearby indices rather than scanning millions of forest instances.
class ForestEcologyCanopyIndex {
public:
    explicit ForestEcologyCanopyIndex(
            const std::vector<AnchoredPlant>& plants,
            const std::map<uint32_t,ForestEcologySpecies>& traits,
            const std::map<AnchoredPlantId,ForestEcologyPlantState>& states) {
        if(plants.size()>262144u)
            throw std::length_error("TerraWeave canopy index population limit");
        entries_.reserve(plants.size());
        std::vector<lib::algorithms::BvhEntry<2,uint32_t>> rows;
        rows.reserve(plants.size());
        for(const auto& p:plants) {
            if(p.fallen)continue;
            const AnchoredPlantId id{p.anchor.speciesId,p.anchor.plantKey};
            const auto trait=traits.find(id.speciesId);
            if(trait==traits.end())continue;
            if(const auto state=states.find(id);
               state!=states.end() && state->second.dead)continue;
            const uint32_t maturity=plantAppearance(p.environment).sizePermille;
            const int64_t radius=std::clamp<int64_t>(
                int64_t(p.anchor.roots.radiusCm)*
                trait->second.crownRadiusFactorPermille*
                maturity/1000000ll,60,2000);
            if(radius<=0)continue;
            const size_t index=entries_.size();
            const int64_t estimatedHeight=std::clamp<int64_t>(
                int64_t(p.anchor.roots.radiusCm)*
                (p.anchor.roots.habit==PlantHabit::Tree?8ll:3ll)*
                maturity/1000ll,
                p.anchor.roots.habit==PlantHabit::Tree?150ll:40ll,
                30000ll);
            const int64_t canopyTop=
                int64_t(p.anchor.plantedHeightCm)+estimatedHeight;
            entries_.push_back({id,p.anchor.xCm,p.anchor.zCm,
                                radius,canopyTop,
                                p.anchor.roots.habit});
            rows.push_back({uint32_t(index),
                {{p.anchor.xCm-radius,p.anchor.zCm-radius},
                 {p.anchor.xCm+radius,p.anchor.zCm+radius}}});
        }
        // SPATIUM sorted-cell snapshot over the crown boxes (ids are entry
        // indices, so cell members come in insertion order). A crown radius
        // <= 20m touches at most 3x3 cells of 32m.
        grid_.build(rows,kCellCm,16);
        // Never throw inside the authoritative tick: a bucket that holds more
        // than kMaxCrownsPerBucket crowns is marked saturated and only its
        // first crowns in stable (species,key) order are read.
        grid_.visitOccupiedCells([&](const auto& cell,size_t count){
            if(count>kMaxCrownsPerBucket)saturated_.insert({cell[0],cell[1]});
        });
    }
    uint32_t lightAt(const AnchoredPlant& subject,
                     uint32_t baseSunPermille)const{
        if(baseSunPermille>1000)
            throw std::invalid_argument("TerraWeave canopy sun range");
        uint32_t blocked=0;
        const AnchoredPlantId subjectId{
            subject.anchor.speciesId,subject.anchor.plantKey};
        visitBucket(detail::floorDiv(subject.anchor.xCm,kCellCm),
                    detail::floorDiv(subject.anchor.zCm,kCellCm),
                    [&](const Entry& crown){
            if(crown.id==subjectId)return;
            // Canopies of older/larger neighbours suppress understory light.
            // For an equally tall tree the overlap is weaker than for a
            // tall neighbour above a seedling. No float/trig or frame clocks.
            const int64_t dx=crown.x-subject.anchor.xCm;
            const int64_t dz=crown.z-subject.anchor.zCm;
            const uint64_t r2=uint64_t(crown.radius)*crown.radius;
            const uint64_t dist2=uint64_t(dx*dx+dz*dz);
            if(dist2>=r2)return;
            const uint32_t closeness=uint32_t(
                (r2-dist2)*1000u/r2);
            const uint32_t canopyStrength=
                crown.habit==PlantHabit::Tree?650u:300u;
            const int64_t subjectTop=
                int64_t(subject.anchor.plantedHeightCm)+
                int64_t(subject.anchor.roots.radiusCm)*
                (subject.anchor.roots.habit==PlantHabit::Tree?6ll:2ll);
            const uint32_t tall=crown.canopyTopCm>=subjectTop?
                1000u:300u;
            const uint32_t attenuation=uint32_t(
                uint64_t(closeness)*canopyStrength*tall/1000000ull);
            blocked=std::min<uint32_t>(900,blocked+attenuation);
        });
        return uint32_t(uint64_t(baseSunPermille)*(1000-blocked)/1000);
    }
    static constexpr size_t kMaxCrownsPerBucket=2048u;
    bool saturated(int64_t x,int64_t z)const {
        return saturated_.contains(std::pair{
            detail::floorDiv(x,kCellCm),detail::floorDiv(z,kCellCm)});
    }
    bool occupied(int64_t x,int64_t z,uint32_t spacingCm=120)const {
        const auto bin=std::pair{
            detail::floorDiv(x,kCellCm),detail::floorDiv(z,kCellCm)};
        // An overcrowded bucket is treated as fully occupied (no recruits).
        if(saturated_.contains(bin))return true;
        const int64_t minimum=int64_t(spacingCm);
        bool hit=false;
        for(int64_t bz=bin.second-1;bz<=bin.second+1&&!hit;++bz)
            for(int64_t bx=bin.first-1;bx<=bin.first+1&&!hit;++bx)
                visitBucket(bx,bz,[&](const Entry& crown){
                    const int64_t dx=crown.x-x,dz=crown.z-z;
                    if(dx*dx+dz*dz<minimum*minimum)hit=true;
                });
        return hit;
    }
private:
    struct Entry {
        AnchoredPlantId id{};
        int64_t x=0,z=0,radius=0;
        int64_t canopyTopCm=0;
        PlantHabit habit=PlantHabit::Tree;
    };
    static constexpr int64_t kCellCm=3200;
    // Reads the first kMaxCrownsPerBucket members of one bucket in entry order.
    template<class Fn>
    void visitBucket(int64_t bx,int64_t bz,Fn&& fn)const{
        size_t seen=0;
        grid_.visitCellMembers({bx,bz},[&](uint32_t index){
            if(seen++>=kMaxCrownsPerBucket)return false;
            fn(entries_[index]);
            return true;
        });
    }
    std::vector<Entry> entries_;
    lib::algorithms::SortedCellGrid<2,uint32_t> grid_;
    std::set<std::pair<int64_t,int64_t>> saturated_;
};

struct ForestEcologyClimate {
    uint32_t sunPermille=1000;   // PHYSIS / canopy base illumination
    uint32_t floodedPermille=0;  // submerged root zone from NEREID
    uint32_t waterPermille=1000; // NEREID soil water or existing state
    uint32_t nutrientsPermille=1000;
};
using ForestEcologyClimateSampler=
    std::function<ForestEcologyClimate(const AnchoredPlant&)>;
using ForestEcologySoilSampler=SoilHeightSampler;

struct ForestEcologyDeath {
    AnchoredPlantId id{};
    uint64_t tick=0;
};
struct ForestEcologyBirth {
    AnchoredPlantId id{},parent{};
    int64_t xCm=0,zCm=0;
    uint64_t tick=0;
};
struct ForestEcologyResult {
    size_t processed=0;
    std::vector<AnchoredPlantId> changed;
    std::vector<ForestEcologyDeath> died;
    std::vector<ForestEcologyBirth> born;
    bool populationChanged=false;
    uint64_t revision=0;
};

// Optional coordinate policy. The shared lifecycle owns age, stress,
// mortality, seed attempts, identities and budgets. Geometry owns only
// canopy queries and a candidate root placement. No persistent callbacks.
struct ForestEcologyGeometry {
    std::function<uint32_t(const AnchoredPlant&,uint32_t)> light;
    std::function<std::optional<RootAnchor>(const AnchoredPlant&,AnchoredPlantId,int64_t,int64_t)> recruit;
    bool allowGrassClumps=false; // mapped aggregate patches only, no individual blades
};

// Plants must be a stable, rooted, interactable subset. O(N) index creation
// occurs once PER ECOLOGY PERIOD (not each rendered frame); the costly shade,
// health, seed and death evaluation is capped at maxPlantsPerStep.
// The entire operation stages new resource/roots before a single commit.
// World-level harvest/Box3D body removal is NOT performed here.
inline ForestEcologyResult advanceForestEcology(
        ForestEcologyResource& forest,
        std::vector<AnchoredPlant>& rooted,
        uint64_t completedTick,
        const std::vector<ForestEcologySpecies>& species,
        const ForestEcologySoilSampler& soilHeight,
        ForestEcologyClimateSampler climate={},
        ForestEcologySettings cfg={},const ForestEcologyGeometry* geometry=nullptr) {
    validateForestEcologySettings(cfg);
    validateForestEcologyResource(forest);
    if((geometry?(!geometry->light||!geometry->recruit):!soilHeight) || rooted.size()>cfg.maxTrackedPlants ||
       forest.plants.size()>cfg.maxTrackedPlants ||
       (forest.initialized && completedTick<forest.lastStepTick))
        throw std::invalid_argument("TerraWeave forest ecology budget/tick");
    std::map<uint32_t,ForestEcologySpecies> traits;
    for(const auto& entry:species) {
        validateForestEcologySpecies(entry);
        if(!traits.emplace(entry.speciesId,entry).second)
            throw std::invalid_argument("TerraWeave duplicate ecology species");
    }
    if(traits.size()>64)
        throw std::length_error("TerraWeave ecology species budget");

    ForestEcologyResource next=forest;
    if(!next.initialized){
        next.initialized=true;
        next.initialTick=next.lastStepTick=completedTick;
        forest=std::move(next);
        return {};
    }
    if(completedTick-next.lastStepTick<cfg.intervalTicks)return {};
    next.lastStepTick=completedTick;

    std::vector<AnchoredPlant> plants=rooted;
    const auto byId=[](const auto& a,const auto& b){
        return AnchoredPlantId{a.anchor.speciesId,a.anchor.plantKey}<
               AnchoredPlantId{b.anchor.speciesId,b.anchor.plantKey};
    };
    // The committed population is kept sorted, so the common case is O(N).
    if(!std::is_sorted(plants.begin(),plants.end(),byId))
        std::sort(plants.begin(),plants.end(),byId);
    for(size_t i=0;i<plants.size();++i){
        const auto& p=plants[i];
        if(!p.anchor.speciesId || !p.anchor.plantKey ||
           (p.anchor.roots.habit==PlantHabit::Grass &&
            (!geometry || !geometry->allowGrassClumps || p.fallen ||
             p.anchor.roots!=defaultRootProfile(PlantHabit::Grass))) ||
           (i && p.anchor.speciesId==plants[i-1].anchor.speciesId &&
            p.anchor.plantKey==plants[i-1].anchor.plantKey))
            throw std::invalid_argument("TerraWeave invalid rooted ecology population");
        (void)plantAppearance(p.environment);
    }
    std::map<AnchoredPlantId,ForestEcologyPlantState> histories;
    for(const auto& record:next.plants)
        histories.emplace(record.id,record);
    std::optional<ForestEcologyCanopyIndex> canopy;
    if(!geometry)canopy.emplace(plants,traits,histories);
    ForestEcologyResult result;
    if(plants.empty()){
        next.cursor=0;next.plants.clear();
        forest=std::move(next);return result;
    }
    std::set<AnchoredPlantId> occupiedIds;
    for(const auto& p:plants)
        occupiedIds.insert({p.anchor.speciesId,p.anchor.plantKey});
    // A plant without a history record has not been seen by a previous
    // ecology step. Until the first step every plant counts from initialTick
    // (it was present at initialization). Afterwards histories are created
    // for the WHOLE population at each step (below), so a missing record
    // means the plant was rooted after the previous step: it must not age
    // or accumulate stress retroactively from initialTick.
    const uint64_t firstSeenTick=
        next.revision==0?next.initialTick:completedTick;
    const size_t start=size_t(next.cursor%plants.size());
    const size_t count=std::min<size_t>(cfg.maxPlantsPerStep,plants.size());
    result.processed=count;
    std::vector<AnchoredPlant> seedlings;
    seedlings.reserve(cfg.maxRecruitsPerStep);
    const uint64_t ageLimit=1000000000000ull;
    for(size_t offset=0;offset<count;++offset){
        AnchoredPlant& plant=plants[(start+offset)%plants.size()];
        const AnchoredPlantId id{
            plant.anchor.speciesId,plant.anchor.plantKey};
        const auto tr=traits.find(id.speciesId);
        if(tr==traits.end() || plant.fallen)continue;
        ForestEcologyPlantState& history=histories[id];
        if(!history.id.key)history={id,firstSeenTick,0,0,0,0,false,false};
        if(history.dead)continue;
        const uint64_t dt=completedTick-history.lastEvaluatedTick;
        history.lastEvaluatedTick=completedTick;
        const ForestEcologySpecies& policy=tr->second;
        ForestEcologyClimate environment=climate?
            climate(plant):ForestEcologyClimate{
                1000u,0u,plant.environment.waterPermille,
                plant.environment.nutrientsPermille};
        if(environment.sunPermille>1000 ||
           environment.floodedPermille>1000 ||
           environment.waterPermille>1000 ||
           environment.nutrientsPermille>1000)
            throw std::invalid_argument("TerraWeave forest climate range");
        const uint32_t availableLight=geometry?geometry->light(plant,environment.sunPermille):
            canopy->lightAt(plant,environment.sunPermille);
        if(availableLight>environment.sunPermille)throw std::invalid_argument("TerraWeave invalid canopy light");
        const PlantEnvironment before=plant.environment;
        auto& env=plant.environment;
        auto& genes=history.lineage;
        if(policy.inheritancePermille && !genes.established){
            // GPU-TWIN: exempt — one-time establishment decision at first site sample.
            next.version=2;
            if(!genes.parentKey)genes=forestLineage(policy,id,nullptr);
            const auto resources=std::min({availableLight,environment.waterPermille,
                                           environment.nutrientsPermille});
            const auto ticks=policy.matureTicks*genes.maturityFactor*(2000-resources);
            const auto maturity=std::clamp<uint64_t>((ticks+999999)/1000000,1,policy.lifespanTicks-1);
            // Preserve authored adults, including implicit mature legacy trees.
            if(!env.matureTicks)env.ageTicks=std::max(env.ageTicks,policy.matureTicks);
            env.matureTicks=env.ageTicks>=env.matureTicks?std::min(env.ageTicks,maturity):maturity;
            genes.established=true;
        }
        if(env.matureTicks==0){
            // Legacy authoring defined matureTicks==0 as already mature.
            // Opting such a tree into ecology must not unexpectedly shrink
            // it to a tiny seedling on its first processed tick. Explicit
            // seedling records always carry a nonzero matureTicks value.
            env.ageTicks=std::max(env.ageTicks,policy.matureTicks);
            env.matureTicks=policy.matureTicks;
        }
        if(env.lifespanTicks==0)env.lifespanTicks=policy.lifespanTicks;
        env.ageTicks=std::min<uint64_t>(
            ageLimit,env.ageTicks+std::min<uint64_t>(
                dt,ageLimit-env.ageTicks));
        env.lightPermille=availableLight;
        env.waterPermille=environment.waterPermille;
        env.nutrientsPermille=environment.nutrientsPermille;
        (void)plantAppearance(env);
        if(availableLight<policy.shadeTolerancePermille){
            history.shadeStressTicks=std::min<uint64_t>(
                ageLimit,history.shadeStressTicks+
                std::min<uint64_t>(dt,ageLimit-history.shadeStressTicks));
        }else{
            history.shadeStressTicks=history.shadeStressTicks>dt?
                history.shadeStressTicks-dt:0;
        }
        const auto stressStep=[dt,ageLimit](uint64_t previous,
                                             bool stressed)->uint64_t{
            if(stressed)
                return std::min<uint64_t>(ageLimit,previous+
                    std::min<uint64_t>(dt,ageLimit-previous));
            return previous>dt?previous-dt:0ull;
        };
        history.floodStressTicks=stressStep(history.floodStressTicks,
            environment.floodedPermille>policy.floodTolerancePermille);
        history.droughtStressTicks=stressStep(history.droughtStressTicks,
            environment.waterPermille<std::min(1000u,policy.minSoilWaterPermille*
                (policy.inheritancePermille?genes.waterFactor:1000u)/1000));
        if(env.ageTicks>=policy.lifespanTicks ||
           history.shadeStressTicks>=policy.shadeDeathTicks ||
           history.floodStressTicks>=policy.floodDeathTicks ||
           history.droughtStressTicks>=policy.droughtDeathTicks) {
            history.dead=true;
            result.died.push_back({id,completedTick});
        }else if(env.ageTicks>=(policy.inheritancePermille?env.matureTicks:policy.matureTicks) &&
                 availableLight>=policy.shadeTolerancePermille &&
                 env.waterPermille>=cfg.minimumSoilWaterPermille &&
                 env.nutrientsPermille>=cfg.minimumSoilNutrientsPermille &&
                 seedlings.size()<cfg.maxRecruitsPerStep &&
                 plants.size()+seedlings.size()<cfg.maxTrackedPlants) {
            const uint64_t epoch=completedTick/policy.seedIntervalTicks;
            if(epoch && epoch>history.lastSeedEpoch){
                history.lastSeedEpoch=epoch; // one deterministic attempt/epoch
                const uint64_t hash=detail::mix64(
                    id.key ^ (uint64_t(id.speciesId)<<32) ^
                    (epoch*0x9e3779b97f4a7c15ull));
                const int64_t spread=policy.seedSpreadCm;
                const int64_t dx=int64_t(hash%uint64_t(2*spread+1))-spread;
                const int64_t dz=int64_t((hash>>31)%uint64_t(2*spread+1))-spread;
                const uint64_t newKey=detail::mix64(hash ^ 0x736565646c696e67ull);
                const AnchoredPlantId child{id.speciesId,newKey?newKey:1ull};
                std::optional<RootAnchor> placement;
                if(!occupiedIds.contains(child)){
                    if(geometry)placement=geometry->recruit(plant,child,dx,dz);
                    else {
                        const int64_t px=plant.anchor.xCm+dx,pz=plant.anchor.zCm+dz;
                        constexpr int64_t margin=20000;
                        if(px>-kWorldLimitCm+margin&&px<kWorldLimitCm-margin&&
                           pz>-kWorldLimitCm+margin&&pz<kWorldLimitCm-margin&&
                           !canopy->occupied(px,pz)&&
                           !std::any_of(seedlings.begin(),seedlings.end(),[&](const AnchoredPlant& s){
                               const int64_t x=s.anchor.xCm-px,z=s.anchor.zCm-pz;
                               return x*x+z*z<120ll*120ll;
                           })){
                            if(const auto height=soilHeight(px,pz)){
                                auto anchor=plant.anchor;anchor.plantKey=child.key;
                                anchor.xCm=px;anchor.zCm=pz;anchor.plantedHeightCm=*height;
                                placement=anchor;
                            }
                        }
                    }
                }
                if(placement){
                    if(placement->speciesId!=child.speciesId||placement->plantKey!=child.key||
                       placement->roots!=plant.anchor.roots)
                        throw std::invalid_argument("TerraWeave invalid recruit identity/profile");
                    AnchoredPlant newborn;newborn.anchor=*placement;
                    newborn.environment={0,policy.matureTicks,policy.lifespanTicks,availableLight,
                        env.waterPermille,env.nutrientsPermille};
                    ForestEcologyPlantState record{child,completedTick,0,0,0,0,false,true};
                    if(policy.inheritancePermille)record.lineage=forestLineage(policy,child,&history);
                    histories.insert_or_assign(child,record);
                    seedlings.push_back(newborn);occupiedIds.insert(child);
                    result.born.push_back({child,id,placement->xCm,placement->zCm,completedTick});
                }
            }
        }
        if(before!=plant.environment || history.dead)
            result.changed.push_back(id);
    }
    // Remember WHICH plant is next; inserting sorted recruits shifts indices.
    const AnchoredPlant& following=plants[(start+count)%plants.size()];
    const AnchoredPlantId nextId{following.anchor.speciesId,
                                 following.anchor.plantKey};
    next.cursor=(start+count)%plants.size();
    result.populationChanged=!seedlings.empty();
    // Every tracked plant now has a history stamped no later than this
    // step (see firstSeenTick above).
    for(const auto& p:plants){
        const AnchoredPlantId id{p.anchor.speciesId,p.anchor.plantKey};
        if(!histories.contains(id))
            histories.emplace(id,ForestEcologyPlantState{
                id,firstSeenTick,0,0,0,0,false,false});
    }
    for(auto& child:seedlings)
        plants.push_back(std::move(child));
    if(!seedlings.empty()){
        std::sort(plants.begin(),plants.end(),byId);
        const auto at=std::lower_bound(plants.begin(),plants.end(),nextId,
            [](const AnchoredPlant& p,const AnchoredPlantId& id){
                return AnchoredPlantId{p.anchor.speciesId,p.anchor.plantKey}<id;
            });
        next.cursor=uint64_t(at-plants.begin())%plants.size();
    }
    next.plants.clear();
    next.plants.reserve(histories.size());
    for(const auto& [id,record]:histories) {
        if(occupiedIds.contains(id))next.plants.push_back(record);
    }
    std::sort(next.plants.begin(),next.plants.end(),
        [](const auto& a,const auto& b){return a.id<b.id;});
    if(next.revision==UINT64_MAX)
        throw std::overflow_error("TerraWeave forest ecology revision overflow");
    ++next.revision;
    result.revision=next.revision;
    validateForestEcologyResource(next);
    forest=std::move(next);
    rooted=std::move(plants);
    return result;
}

} // namespace aiverse::terraweave
