// Include the independent disease Contact first, as in the public library contract.
#include "engine/mechanics/WoundsDisease.h"
#include <aiverselib/mechanics/project/ProjectMechanics.h>
#include "tests/AlwaysCheck.h"
#include <iostream>
#include <set>

namespace {
using namespace aiverse;
namespace m=lib::mechanics;
namespace ma=m::authoring;

void schemaChecks() {
    std::set<std::string> ids;
    for (auto group : ma::groups) for (const auto& spec : group) {
        AIVERSE_TEST_CHECK(ids.emplace(spec.id).second && ma::findSpec(spec.id)==&spec);
        const auto initial=ma::defaults(spec);
        AIVERSE_TEST_CHECK(initial.size()==spec.fields.size());
        AIVERSE_TEST_CHECK(ma::readConfig(spec,Json::object())==initial);
        for (const auto& f : spec.fields) {
            AIVERSE_TEST_CHECK(f.low<=f.initial && f.initial<=f.high);
            auto config=initial;
            auto patch=Json::object();
            for (auto valid : {f.low,f.high}) {
                patch.set(f.key,Json::number(int64_t(valid)));
                AIVERSE_TEST_CHECK(ma::mergeConfig(spec,patch,config) && config.getInt(f.key)==valid);
            }
            const auto prior=config;
            for (auto bad : {Json::number(int64_t(f.low)-1),Json::number(int64_t(f.high)+1),
                             Json::parse("1.2"),Json::string("1"),Json::fromBool(false),Json()}) {
                patch.set(f.key,bad);
                AIVERSE_TEST_CHECK(!ma::mergeConfig(spec,patch,config) && config==prior);
            }
            patch.set(f.key,Json::number(int64_t(f.initial)));
            patch.set("bogus",Json::number(int64_t(0)));
            AIVERSE_TEST_CHECK(!ma::mergeConfig(spec,patch,config) && config==prior);
        }
    }
    AIVERSE_TEST_CHECK(ids.size()==11 && !ma::findSpec("Other"));
}

std::unique_ptr<Simulation> start(const Json& rules,const Json& map) {
    std::vector<game::NativeDefinition> defs{{"project_mechanics",1,ma::createProjectMechanics}};
    auto sim=std::make_unique<Simulation>(SimConfig{41,20,0,true},
                                           std::make_unique<game::GameCore>(std::move(defs)));
    sim->setup(rules,map);
    sim->setAccessAudit(true);
    return sim;
}

bool hit(Simulation& sim, Entity target, uint64_t event) {
    return ma::deliverProjectNexus(sim.world(),target,20_fx,event,[&](Entity e,Real amount) {
        game::hostOf(sim).environmentDamage(sim,e,amount,kNullEntity);
    });
}

void checkWorld(const World& world,const std::vector<Entity>& ids,int strength) {
    AIVERSE_TEST_CHECK(ids.size()==6);
    const auto a=ids[0], b=ids[1], c=ids[2], d=ids[3];
    AIVERSE_TEST_CHECK(world.has<ma::ChronosSource>(a));
    const auto* link=world.tryGetConst<m::NexusDamageLink>(a);
    AIVERSE_TEST_CHECK(link && link->peer==b && link->shareBps==2500);
    AIVERSE_TEST_CHECK(world.has<lib::systems::OathState>(a));
    AIVERSE_TEST_CHECK(world.has<lib::systems::GlyphBook>(a));
    AIVERSE_TEST_CHECK(world.has<society::ForensicFile>(b));
    const auto* magnet=world.tryGetConst<m::polaris::Magnet>(c);
    AIVERSE_TEST_CHECK(magnet && magnet->maxForceN==Real::fromInt(strength));
    AIVERSE_TEST_CHECK(world.has<m::resonance::Resonator>(c));
    AIVERSE_TEST_CHECK(world.has<m::umbra::Projection>(c));
    AIVERSE_TEST_CHECK(world.has<ma::ParallaxPolicy>(d));
    AIVERSE_TEST_CHECK(world.has<m::PalimpsestHistory>(d));
    AIVERSE_TEST_CHECK(world.has<ma::FoldPair>(d));
    AIVERSE_TEST_CHECK(!world.has<m::polaris::Magnet>(ids[4]));
}
}

int main(int argc,char** argv) {
    AIVERSE_TEST_CHECK(argc==2 || argc==3);
    schemaChecks();
    const std::string root=argv[1];
    const auto rules=Json::parseFile(root+"/rules.json");
    const auto map=Json::parseFile(root+"/maps/workshop.json");
    const int strength=argc==3 ? std::stoi(argv[2]) : 75;
    auto first=start(rules,map);
    const auto placed=game::mapPlaced(first->world());
    checkWorld(first->world(),placed,strength);
    auto invalid=map;
    invalid.member("entities").at(3).member("components").member("Fold").set("open",Json::number(int64_t(2)));
    bool rejected=false;
    try { (void)start(rules,invalid); } catch (const std::invalid_argument&) { rejected=true; }
    AIVERSE_TEST_CHECK(rejected);
    auto blank=map;
    for (auto& row : blank.member("entities").itemsMut()) row.erase("components");
    auto legacy=rules;
    legacy.erase("nativeModules");
    legacy.erase("commands");
    AIVERSE_TEST_CHECK(start(rules,blank)->persistentSchemas().size()==start(legacy,blank)->persistentSchemas().size());
    for (int i=0;i<20;++i) first->step();
    // A single environmental hit is split 75/25 and goes through the real damage owner.
    AIVERSE_TEST_CHECK(hit(*first,placed[0],1));
    AIVERSE_TEST_CHECK(first->world().get<game::Unit>(placed[0]).hp==85_fx);
    AIVERSE_TEST_CHECK(first->world().get<game::Unit>(placed[1]).hp==95_fx);
    first->step();
    const auto saved=first->serialize();
    auto second=start(rules,map);
    AIVERSE_TEST_CHECK(!saved.empty() && second->deserialize(saved));
    AIVERSE_TEST_CHECK(first->checksum()==second->checksum());
    checkWorld(second->world(),placed,strength);
    AIVERSE_TEST_CHECK(!hit(*second,placed[0],1));
    AIVERSE_TEST_CHECK(second->world().get<game::Unit>(placed[0]).hp==85_fx);
    AIVERSE_TEST_CHECK(second->world().get<game::Unit>(placed[1]).hp==95_fx);
    auto broken=saved;
    broken.resize(broken.size()/2);
    const auto before=second->checksum();
    AIVERSE_TEST_CHECK(!second->deserialize(broken) && second->checksum()==before);
    // Reverse direction uses the other entity's authored 50/50 policy.
    for (auto* sim : {first.get(),second.get()}) {
        AIVERSE_TEST_CHECK(hit(*sim,placed[1],2));
        AIVERSE_TEST_CHECK(sim->world().get<game::Unit>(placed[0]).hp==75_fx);
        AIVERSE_TEST_CHECK(sim->world().get<game::Unit>(placed[1]).hp==85_fx);
    }
    for (int i=0;i<100;++i) {
        first->step();
        second->step();
        AIVERSE_TEST_CHECK(first->checksum()==second->checksum());
    }
    AIVERSE_TEST_CHECK(first->world().get<lib::systems::OathState>(placed[0]).count==0);
    AIVERSE_TEST_CHECK(first->accessViolations().empty() && second->accessViolations().empty());
    std::cout << "PASS 11 authored mechanics, blank map, invalid field, NEXUS hits, save, duplicate and truncated load, 100 ticks, oath expiry\n";
}
