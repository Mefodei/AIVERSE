#pragma once
#include "engine/world/TerraWeaveEcsAuthority.h"
#include "engine/world/TerraWeaveForestEcology.h"
#include <algorithm>
#include <optional>

namespace aiverse::net::replica {

// GPU-TWIN: exempt - reliable I/O for one identified rooted plant.
// Root data can arrive before the first ecology evaluation. A dead plant
// can also leave an ecology record after its root has been removed.
struct PlantReplica {
    terraweave::ForestEcologyPlantState state{};
    bool evaluated=false, rooted=false, fallen=false;
    terraweave::PlantHabit habit=terraweave::PlantHabit::Tree;
    terraweave::PlantEnvironment environment{};

    static std::string capture(const World& world,uint32_t speciesId,uint64_t key) {
        if (!speciesId || !key) return {};
        const terraweave::AnchoredPlantId id{speciesId,key};
        PlantReplica sample;
        sample.state.id=id;
        if (auto* forest=world.resourceConst<terraweave::ForestEcologyResource>()) {
            const auto& plants=forest->plants;
            const auto it=std::lower_bound(plants.begin(),plants.end(),id,
                [](const auto& plant,auto sought){return plant.id<sought;});
            if (it!=plants.end() && it->id==id) {
                sample.evaluated=true;
                sample.state=*it;
            }
        }
        if (auto* authority=world.resourceConst<terraweave::TerraWeaveAuthorityResource>()) {
            // RootSupportRegistry emits snapshots in species/key order.
            const auto& roots=authority->rooted;
            auto identity=[](const auto& plant) {
                return terraweave::AnchoredPlantId{plant.anchor.speciesId,plant.anchor.plantKey};
            };
            const auto it=std::lower_bound(roots.begin(),roots.end(),id,
                [&](const auto& plant,auto sought){return identity(plant)<sought;});
            if (it!=roots.end() && identity(*it)==id) {
                sample.rooted=true;
                sample.fallen=it->fallen;
                sample.habit=it->anchor.roots.habit;
                sample.environment=it->environment;
            }
        }
        return sample.valid()?sample.encode():std::string{};
    }

    static std::optional<PlantReplica> decode(const std::string& bytes) {
        if (bytes.empty() || bytes.size()>4096) return {};
        Archive reader(bytes);
        PlantReplica sample;
        sample.transfer(reader);
        // Archive reads nonzero boolean bytes as true. Require canonical flags.
        if (!reader.ok() || reader.remaining() || !sample.valid() || sample.encode()!=bytes) return {};
        return sample;
    }

private:
    bool valid() const {
        if ((!rooted && !evaluated) || !state.id.speciesId || !state.id.key) return false;
        if (rooted && (habit>terraweave::PlantHabit::Grass ||
            environment.lightPermille>1000 || environment.waterPermille>1000 ||
            environment.nutrientsPermille>1000)) return false;
        if (evaluated) {
            terraweave::ForestEcologyResource one;
            one.version=2;
            one.plants.push_back(state);
            try { terraweave::validateForestEcologyResource(one); }
            catch (const std::invalid_argument&) { return false; }
        }
        return true;
    }
    void transfer(Archive& a) {
        uint8_t version=1;
        a(version,evaluated,rooted);
        if (!a.ok() || version!=1) { a.fail(); return; }
        if (evaluated) {
            auto& g=state.lineage;
            a(state,g.parentKey,g.generation,g.maturityFactor,g.waterFactor,g.established);
        } else a(state.id.speciesId,state.id.key);
        if (rooted) a(habit,environment,fallen);
    }
    std::string encode() {
        std::string bytes;
        Archive writer(&bytes);
        transfer(writer);
        return writer.ok() && bytes.size()<=4096 ? bytes : std::string{};
    }
};
} // namespace aiverse::net::replica
