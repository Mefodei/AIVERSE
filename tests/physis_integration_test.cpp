#include "engine/world/nereid/NereidMapWaterLevel.h"
#include "engine/physis/PhysisIntegration.h"
#include <memory>
#include <cstdio>
#include <stdexcept>

using namespace aiverse;
using namespace aiverse::physis;
namespace {
int failures=0;
#define CHECK(c) do { if(!(c)){std::printf("PHYSIS SIM FAIL %s:%d %s\n",__FILE__,__LINE__,#c);++failures;} } while(0)
class GenericHost final {
    FloodMode floodMode_ = FloodMode::LocalShallow;
    bool extended_ = false;
    bool externalSnowIce_ = false;
public:
    explicit GenericHost(FloodMode floodMode = FloodMode::LocalShallow, bool extended = false, bool externalSnowIce = false)
        : floodMode_(floodMode), extended_(extended), externalSnowIce_(externalSnowIce) {}
    std::string name() const { return "physis-generic-host"; }
    void setup(Simulation& simulation, const Json&, const Json&) {
        InstallOptions options;
        options.externalSnowIce = externalSnowIce_;
        options.climate.width=2;
        options.climate.height=1;
        options.climate.seed=123;
        options.enableDisasters=true;
        options.floodMode=floodMode_;
        options.enableWindZones=extended_;
        options.enableGravityFields=extended_;
        options.enableStorms=extended_;
        options.enableForces=extended_;
        install(simulation, options);
        (void)ignite(simulation.world(),0,0,Real::fromInt(1));
    }
    void applyCommand(Simulation&,const Command&) {}
    void hashState(Simulation&,Hasher&) {}
    int result(Simulation&) { return 0; }
    bool serializeState(Simulation&,Archive& archive) { return archive.ok(); }
};
std::unique_ptr<Simulation> make(FloodMode floodMode = FloodMode::LocalShallow,
                                  bool extended = false, bool externalSnowIce = false) {
    auto sim=std::make_unique<Simulation>(
        SimConfig{},std::make_unique<GenericHost>(floodMode,extended,externalSnowIce));
    sim->setup(Json::object(),Json::object());
    return sim;
}
void externalSeasonSave() {
    auto source = make(FloodMode::LocalShallow, false, true);
    auto restored = make(FloodMode::LocalShallow, false, true);
    const auto snow = Real::fromRatio(3, 4), ice = Real::fromRatio(1, 2);
    writeSnowIce(source->world(), snow, Real{});
    CHECK(writeSnowIce(source->world(), 1, 0, Real{}, ice));
    source->step();
    lib::nereid::setMapWaterRise(source->world(), ice);
    std::string error;
    CHECK(restored->deserialize(source->serialize(), &error));
    CHECK(restored->checksum() == source->checksum());
    CHECK(lib::nereid::mapWaterRise(restored->world()) == Real{});
    for (int tick = 0; tick < 2; ++tick) {
        Sample land{}, lake{};
        CHECK(sample(restored->world(), 0, 0, land) && sample(restored->world(), 1, 0, lake));
        CHECK(land.surface.snowpack == snow && land.surface.ice == Real{});
        CHECK(lake.surface.snowpack == Real{} && lake.surface.ice == ice);
        // The writer reconstructs the derived water level from its saved cause.
        lib::nereid::setMapWaterRise(restored->world(), lake.surface.ice);
        CHECK(lib::nereid::mapWaterRise(restored->world()) == ice);
        restored->step();
        source->step();
        CHECK(restored->checksum() == source->checksum());
    }
    CHECK(writeSnowIce(restored->world(), 1, 0, Real{}, Real{}));
}

void serializationAndHost() {
    auto one=make(),two=make();
    for(int i=0;i<10;++i){one->step();two->step();}
    CHECK(one->world().resourceConst<State>()->tick==10);
    CHECK(one->checksum()==two->checksum());
    const auto save=one->serialize();
    const auto checksum=one->checksum();
    const auto before=one->world().resourceConst<DisasterState>()->lastProcessedTick;
    CHECK(before==10);
    auto loaded=make();
    std::string error;
    CHECK(loaded->deserialize(save,&error));
    CHECK(loaded->checksum()==checksum);
    CHECK(loaded->world().resourceConst<State>()->tick==10);
    CHECK(loaded->world().resourceConst<DisasterState>()->lastProcessedTick==10);
    HazardCell restored{},original{};
    CHECK(hazardAt(one->world(),0,0,original));
    CHECK(hazardAt(loaded->world(),0,0,restored));
    CHECK(restored.fire==original.fire);
    int samples=0;
    forEachPresentationCell(static_cast<const World&>(loaded->world()),
        [&](const PresentationCell& p){CHECK(p.hasHazards);++samples;});
    CHECK(samples==2);
    // Both peers continue the same deterministic world after file persistence.
    one->step();loaded->step();
    CHECK(one->checksum()==loaded->checksum());
}
void externalAuthorityHostAndPersistence() {
    auto one=make(FloodMode::ExternalAuthority);
    auto two=make(FloodMode::ExternalAuthority);
    one->world().get<HazardCell>(cellAt(one->world(),0,0)).waterDepth=Real::fromInt(3);
    two->world().get<HazardCell>(cellAt(two->world(),0,0)).waterDepth=Real::fromInt(3);
    for (int i=0; i<4; ++i) { one->step(); two->step(); }
    CHECK(one->checksum()==two->checksum());
    HazardCell h{};
    CHECK(hazardAt(one->world(),0,0,h));
    CHECK(h.waterDepth==Real{});
    CHECK(h.fire>Real{});
    auto saved=one->serialize();
    auto restored=make(FloodMode::ExternalAuthority);
    std::string error;
    CHECK(restored->deserialize(saved,&error));
    CHECK(restored->checksum()==one->checksum());
    one->step(); restored->step();
    CHECK(restored->checksum()==one->checksum());
}

void optionalSchemaCompatibility() {
    auto baseline=make(FloodMode::LocalShallow);
    auto extended=make(FloodMode::LocalShallow,true);
    CHECK(baseline->persistentEcs().componentCount()==8);
    CHECK(extended->persistentEcs().componentCount()==14);
    for (int i=0;i<3;++i) { baseline->step(); extended->step(); }
    const auto baselineSave=baseline->serialize();
    const auto extendedSave=extended->serialize();
    auto baselinePeer=make();
    auto extendedPeer=make(FloodMode::LocalShallow,true);
    std::string error;
    CHECK(baselinePeer->deserialize(baselineSave,&error));
    CHECK(baselinePeer->checksum()==baseline->checksum());
    CHECK(extendedPeer->deserialize(extendedSave,&error));
    CHECK(extendedPeer->checksum()==extended->checksum());
    // Strict persistence manifests intentionally reject cross-option saves.
    error.clear();
    CHECK(!extendedPeer->deserialize(baselineSave,&error));
    CHECK(!error.empty());
}

void snapshot() {
    auto s=make();
    s->step();
    SimSnapshot snapshot;
    s->saveState(snapshot);
    const auto expected=s->checksum();
    s->step();s->step();
    s->loadState(snapshot);
    CHECK(s->checksum()==expected);
    CHECK(s->world().resourceConst<State>()->tick==1);
}
}
int main(){
    externalSeasonSave();
    serializationAndHost();
    snapshot();
    externalAuthorityHostAndPersistence();
    optionalSchemaCompatibility();
    std::printf("PHYSIS integration: %s\n",failures?"FAIL":"PASS");
    return failures?1:0;
}
