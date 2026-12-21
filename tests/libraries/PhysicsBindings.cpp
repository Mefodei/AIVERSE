#include "tests/AlwaysCheck.h"
#include "aiverselib/mechanics/project/PhysicsBindings.h"
#include <iostream>

using namespace aiverse;
using namespace lib::mechanics;
using namespace lib::mechanics::authoring;

namespace {
struct Host {
    std::string name() const { return "physics-bindings"; }
    void setup(Simulation& sim, const Json&, const Json& map) {
        const Spec unrelated{"Other","Other","",{}};
        std::vector<Binding> bindings;
        for (const auto& object : map.items()) {
            const auto e = sim.world().create();
            bindings.push_back({e,&unrelated,{}});
            for (const auto& spec : physicsSpecs)
                if (object.has(spec.id)) bindings.push_back({e,&spec,object[spec.id]});
        }
        bindings.push_back({{},&physicsSpecs[0],Json::object()});
        bindings.push_back({{},nullptr,{}});
        installPhysics(sim,bindings);
        installPhysics(sim,bindings); // repeated setup batch cannot duplicate a schema
    }
    void applyCommand(Simulation&, const Command&) {}
    int result(Simulation&) { return 0; }
    void hashState(Simulation&, Hasher&) {}
    bool serializeState(Simulation&, Archive& ar) { return ar.ok(); }
};

void selection() {
    for (const auto& spec : physicsSpecs) {
        Simulation sim({},std::make_unique<Host>());
        Json objects = Json::array();
        objects.push(Json::object()).set(spec.id,Json::object());
        sim.setup(Json::object(),objects);
        AIVERSE_TEST_CHECK(sim.persistentSchemas().size() == 1);
    }
    Simulation sim({},std::make_unique<Host>());
    sim.setup(Json::object(),Json::parse(R"([{},{"Polaris":{"pole":2}},
        {"Resonance":{"dampingPct":0}},{"Umbra":{"lightHeightCm":1}},
        {"Polaris":{"radiusCm":9223372036854775808}},{"Umbra":{"lightXcm":1.5}}])"));
    AIVERSE_TEST_CHECK(sim.persistentSchemas().empty());
    AIVERSE_TEST_CHECK(!sim.world().readPool<polaris::Magnet>());
    AIVERSE_TEST_CHECK(!sim.world().readPool<resonance::Resonator>());
    AIVERSE_TEST_CHECK(!sim.world().readPool<umbra::Projection>());
}

template<class T>
void rejectInvalidPayload(T value) {
    std::string bytes;
    Archive write(&bytes);
    write(value);
    AIVERSE_TEST_CHECK(write.ok() && !bytes.empty());
    T restored{};
    Archive read(bytes);
    read(restored);
    AIVERSE_TEST_CHECK(!read.ok());
}

void payloads() {
    polaris::Magnet magnet;
    magnet.pole = static_cast<polaris::Pole>(2);
    rejectInvalidPayload(magnet);
    resonance::Resonator body;
    body.threshold = 0_fx;
    rejectInvalidPayload(body);
    umbra::Projection plate;
    plate.source.y = 4_fx;
    plate.caster.fill({1_fx,1_fx,1_fx});
    rejectInvalidPayload(plate);
}

Json corners() {
    Json map = Json::array();
    for (unsigned mask=0; mask<16; ++mask) {
        auto row = Json::object();
        for (const auto& spec : physicsSpecs) {
            AIVERSE_TEST_CHECK(spec.fields.size() == 4);
            auto settings = Json::object();
            unsigned i=0;
            for (const auto& field : spec.fields) {
                AIVERSE_TEST_CHECK(field.low <= field.initial && field.initial <= field.high);
                settings.set(field.key,Json::number(int64_t((mask & (1u<<i)) ? field.high : field.low)));
                ++i;
            }
            row.set(spec.id,std::move(settings));
        }
        map.push(std::move(row));
    }
    return map;
}

void checkOwners(const World& world, const Json& map) {
    const auto* magnets = world.readPool<polaris::Magnet>();
    AIVERSE_TEST_CHECK(magnets && magnets->size() == map.size());
    for (size_t i=0; i<map.size(); ++i) {
        const auto entity = magnets->entityAt(i);
        const auto& m = magnets->dataAt(i);
        const auto& p = map[i]["Polaris"];
        AIVERSE_TEST_CHECK(polaris::valid(m));
        AIVERSE_TEST_CHECK(int(m.pole) == p.getInt("pole"));
        AIVERSE_TEST_CHECK(m.susceptibility == Real::fromRatio(p.getInt("susceptibilityPct"),100));
        AIVERSE_TEST_CHECK(m.radiusM == Real::fromRatio(p.getInt("radiusCm"),100));
        AIVERSE_TEST_CHECK(m.maxForceN == Real::fromInt(p.getInt("maxForceN")));
        auto peer = m;
        peer.pole = polaris::Pole::North;
        const auto pull = polaris::force(m,peer,{m.radiusM/2_fx,{},{}});
        if (m.susceptibility == 0_fx) AIVERSE_TEST_CHECK(pull == Vec3{});
        else AIVERSE_TEST_CHECK(m.pole == peer.pole ? pull.x < 0_fx : pull.x > 0_fx);
        AIVERSE_TEST_CHECK(fxAbs(pull.x) <= m.maxForceN);

        const auto* body = world.tryGetConst<resonance::Resonator>(entity);
        const auto& r = map[i]["Resonance"];
        AIVERSE_TEST_CHECK(body && body->naturalHz == Real::fromInt(r.getInt("naturalHz")));
        AIVERSE_TEST_CHECK(body->halfWidthHz == Real::fromInt(r.getInt("halfWidthHz")));
        AIVERSE_TEST_CHECK(body->damping == Real::fromRatio(r.getInt("dampingPct"),100));
        AIVERSE_TEST_CHECK(body->threshold == Real::fromRatio(r.getInt("thresholdPct"),100));
        const auto hit = resonance::advance(resonance::Drive{body->naturalHz,1_fx},*body,0_fx);
        AIVERSE_TEST_CHECK(hit.level == body->damping && hit.crossed == (hit.level >= body->threshold));
        const auto offHz = body->naturalHz == 1_fx ? 20000_fx : 1_fx;
        const auto off = resonance::advance(resonance::Drive{offHz,1_fx},*body,0_fx);
        AIVERSE_TEST_CHECK(off.level >= 0_fx && off.level < hit.level);

        const auto* plate = world.tryGetConst<umbra::Projection>(entity);
        const auto& u = map[i]["Umbra"];
        AIVERSE_TEST_CHECK(plate && plate->source.x == Real::fromRatio(u.getInt("lightXcm"),100));
        AIVERSE_TEST_CHECK(plate->source.y == Real::fromRatio(u.getInt("lightHeightCm"),100));
        AIVERSE_TEST_CHECK(plate->caster[0].y == Real::fromRatio(u.getInt("casterHeightCm"),100));
        AIVERSE_TEST_CHECK(plate->caster[1].x == Real::fromRatio(u.getInt("halfWidthCm"),100));
        const auto shape = umbra::project(*plate);
        AIVERSE_TEST_CHECK(shape && (*shape)[0].x < (*shape)[1].x && (*shape)[0].y < (*shape)[2].y);
    }
}
} // namespace

int main() {
    selection();
    payloads();
    const auto map = corners();
    Simulation source({},std::make_unique<Host>()), restored({},std::make_unique<Host>());
    source.setup(Json::object(),map);
    AIVERSE_TEST_CHECK(source.persistentSchemas().size() == 3);
    checkOwners(source.world(),map);
    source.step();
    const auto bytes = source.serialize();
    AIVERSE_TEST_CHECK(!bytes.empty());
    // Start with a different value in every pool. A no-op load cannot pass.
    restored.setup(Json::object(),Json::parse(R"([{"Polaris":{},"Resonance":{},"Umbra":{}}])"));
    const auto before = restored.serialize();
    AIVERSE_TEST_CHECK(!restored.deserialize(bytes.substr(0,bytes.size()-1)));
    AIVERSE_TEST_CHECK(restored.serialize() == before);
    AIVERSE_TEST_CHECK(restored.deserialize(bytes));
    AIVERSE_TEST_CHECK(restored.tick() == source.tick() && restored.serialize() == bytes);
    AIVERSE_TEST_CHECK(restored.checksum() == source.checksum());
    checkOwners(restored.world(),map);
    std::cout << "Physics map bindings passed: 3 schemas, 16 boundary combinations each, "
                 "owner calls, atomic failed load and exact round trip\n";
}
