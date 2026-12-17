// LIQUA scene data: parse + validate the "liqua" section, JSON round trip, error messages naming the field,
// spawning into a Simulation (emitters, drains, NEREID link) and the deterministic headless preview.
#include "engine/fluid/LiquaData.h"
#include "engine/fluid/LiquaInstall.h"
#include "engine/world/nereid/NereidWaterSystems.h"
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string>

using namespace aiverse;
using namespace aiverse::fluid;

static int failures = 0;
#define CHECK(c, ...) do { if (!(c)) { ++failures; std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const char* kScene = R"({"liqua":{"volumes":[
 {"id":"vessel","box":{"lo":[0,0,0],"hi":[0.8,0.6,0.4]},"h":0.1,"spacing":0.5,"substeps":2,
  "materials":[{"preset":"water"},{"preset":"lava","coolRate":0.3}],
  "fills":[{"lo":[0,0,0],"hi":[0.3,0.3,0.4],"material":0}],
  "emitters":[{"position":[0.7,0.45,0.2],"velocity":[-1,0,0],"radius":0.05,"material":1,"temperature":1150}],
  "drains":[{"lo":[0.0,0.0,0.0],"hi":[0.05,0.05,0.4]}],
  "nereid":true,"render":{"radius":0.03,"resolution":"half","walls":true}},
 {"id":"mud-slide","box":{"lo":[2,0,0],"hi":[3,0.5,0.5]},"materials":[{"preset":"mud"}],
  "fills":[{"lo":[2,0,0],"hi":[2.3,0.3,0.5]}]}
]}})";

static std::string expectError(const std::string& volume) {
    LiquaVolumeDesc d;
    std::string err;
    if (liquaParseVolume(Json::parse(volume), d, err)) return "<accepted>";
    return err;
}

struct Host final {
    std::vector<LiquaSpawned> spawned;
    std::string name() const { return "liqua-data-test"; }
    void setup(Simulation& s, const Json&, const Json& map) {
        install(s);
        lib::nereid::registerNereidWaterPersistence(s);
        installNereidHandover(s);
        installZones(s);
        std::vector<LiquaVolumeDesc> vols;
        std::string err;
        if (!liquaParseSection(map["liqua"], vols, err)) throw std::runtime_error(err);
        for (const auto& d : vols) spawned.push_back(liquaSpawn(s.world(), d, true));
    }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    bool serializeState(Simulation&, Archive& a) { return a.ok(); }
};

int main() {
    try {
        {
            LiquaLook old;
            old.radiusMm = 40;
            for (int version : {1,2,3}) {
                std::string bytes;
                old.resolution = 2; old.walls = 1;
                Archive writer(&bytes);
                old.mesh = true;
                const auto codec = version == 1 ? ioLiquaLookV1 : version == 2 ? ioLiquaLookV2 :
                    static_cast<void(*)(Archive&,LiquaLook&)>(io);
                codec(writer,old);
                LiquaLook loaded;
                loaded.mesh = version != 3;
                Archive reader(bytes);
                codec(reader,loaded);
                CHECK(reader.ok() && loaded.mesh==(version==3) && loaded.radiusMm==40 &&
                      loaded.walls==(version!=1) && loaded.resolution==(version==1?0:2),"look migration v%d",version);
            }
        }
        {
            auto tank = Json::parse(R"({"id":"sluice","box":{"lo":[0,0,0],"hi":[0.6,0.5,0.4]},"gravity":[0,0,0],"fills":[{"lo":[0,0,0],"hi":[0.2,0.2,0.2]}],"flood":{"surfaceId":17,"gridCm":25,"cells":[[0,0,0],[1,0,-2]],"ports":[{"kind":"inflow","x":0,"z":0,"maxCmPerTick":6,"maxIntake":25,"lipCm":25},{"kind":"outflow","x":1,"z":0,"maxCmPerTick":1,"jetCmPerSec":20}]}})");
            LiquaVolumeDesc d, copy;
            std::string err;
            CHECK(liquaParseVolume(tank,d,err) && d.flood,"parse flood");
            const auto json = liquaVolumeJson(d);
            CHECK(liquaParseVolume(json,copy,err) && copy.flood && liquaVolumeJson(copy)==json,"canonical flood round trip");
            World w;
            CHECK(liquaSpawn(w,d,false).volume==kNullEntity && !w.countExisting<LiquaVolume>(),
                  "unbound flood must not spawn a partial volume");
            tank.set("nereid",Json::fromBool(true));
            CHECK(!liquaParseVolume(tank,d,err) && err.find("flood")!=std::string::npos,"double handover");
            tank.set("nereid",Json::fromBool(false));
            auto config = tank["flood"];
            config.set("cells",Json::parse("[[0,0,0],[0,0,0]]"));
            tank.set("flood",config);
            CHECK(!liquaParseVolume(tank,d,err),"duplicate flood cells");
        }
        const Json scene = Json::parse(kScene);
        std::vector<LiquaVolumeDesc> vols;
        std::string err;
        CHECK(liquaParseSection(scene["liqua"], vols, err), "parse: %s", err.c_str());
        CHECK(vols.size() == 2, "two volumes");
        if (vols.size() == 2) {
            const auto& v = vols[0];
            CHECK(v.materialCount == 2 && v.presets[1] == "lava", "materials");
            CHECK(v.params.materials[1].coolRate == Real::fromRatio(3, 10), "override coolRate");
            CHECK(v.params.materials[1].solidifies, "lava preset kept");
            CHECK(v.emitters.size() == 1 && v.drains.size() == 1 && v.nereid, "links");
            // round trip: desc -> json -> desc -> json is stable
            const Json once = liquaVolumeJson(v);
            LiquaVolumeDesc again;
            CHECK(liquaParseVolume(once, again, err), "reparse: %s", err.c_str());
            CHECK(liquaVolumeJson(again) == once, "round trip changed:\n%s\n%s", once.dump().c_str(), liquaVolumeJson(again).dump().c_str());
            CHECK(!once["materials"][size_t(0)].has("viscosity"), "unchanged preset fields are not written");
            CHECK(once["materials"][size_t(1)].has("coolRate"), "override written back");
        }
        // errors name the field
        const std::string base = R"("id":"a","box":{"lo":[0,0,0],"hi":[1,1,1]})";
        const std::pair<std::string, std::string> bad[] = {
            {R"({"id":"bad id","box":{"lo":[0,0,0],"hi":[1,1,1]}})", "id:"},
            {R"({"id":"a","box":{"lo":[0,0],"hi":[1,1,1]}})", "box.lo"},
            {"{" + base + R"(,"materials":[{"preset":"glue"}]})", "materials[0].preset"},
            {"{" + base + R"(,"fills":[{"lo":[0,0,0],"hi":[1,1,1],"material":3}]})", "fills[0].material"},
            {"{" + base + R"(,"emitters":[{"position":[0.5,0.5,0.5],"velocity":[0,0,0]}]})", "emitters[0].velocity"},
            {"{" + base + R"(,"emitters":[{"position":[5,0.5,0.5],"velocity":[1,0,0]}]})", "emitters[0].position"},
            {"{" + base + R"(,"substeps":20})", "substeps"},
            {"{" + base + R"(,"h":-1})", "parameters"},
            {"{" + base + R"(,"render":{"resolution":"huge"}})", "render.resolution"},
            {"{" + base + R"(,"bounds":"sphere"})", "bounds"},
            {"{" + base + R"(,"limit":{"lo":[-5,-5,-5],"hi":[5,5,5]}})", "limit"},
            {"{" + base + R"(,"bounds":"open","limit":{"lo":[0.5,0,0],"hi":[5,5,5]}})", "limit"},
            {"{" + base + R"(,"bounds":"open","render":{"walls":true}})", "render.walls"},
        };
        for (const auto& [text, field] : bad) {
            const std::string e = expectError(text);
            CHECK(e.find(field) != std::string::npos, "expected error about %s, got: %s", field.c_str(), e.c_str());
        }
        Json dup = Json::parse(R"({"volumes":[{"id":"a","box":{"lo":[0,0,0],"hi":[1,1,1]}},{"id":"a","box":{"lo":[0,0,0],"hi":[1,1,1]}}]})");
        CHECK(!liquaParseSection(dup, vols, err) && err.find("duplicate") != std::string::npos, "duplicate id: %s", err.c_str());

        // headless preview: deterministic and meaningful
        CHECK(liquaParseSection(scene["liqua"], vols, err), "reparse section");
        const auto a = liquaRun(vols[0], 30), b = liquaRun(vols[0], 30);
        std::printf("preview vessel 30 ticks: %u particles, emitted %u, drained %u, mean y %.3f, max speed %.2f m/s, mean T %.0f C\n",
                    a.particles, a.emitted, a.drained, a.meanY, a.maxSpeed, a.meanTemp);
        CHECK(a.hash == b.hash && a.particles == b.particles, "preview not deterministic");
        CHECK(a.emitted > 0 && a.drained > 0 && a.steps == 60, "preview emitter/drain/steps");
        CHECK(a.meanTemp > 20, "hot lava stream mixed in");

        CHECK(vols[0].renderResolution == 2 && vols[0].renderWalls && !vols[1].renderWalls, "render resolution / walls");

        // terrain as a boundary (F9b): a slope through the mud-slide container; fills stop at the ground and the
        // mud stays above it while it slides; ground under the container gives no field
        {
            LiquaVolumeDesc mud = vols[1];
            mud.terrain = true;
            auto slope = [](Real x, Real) { return Real::fromRatio(12, 100) - (x - Real::fromInt(2)) * Real::fromRatio(10, 100); };
            mud.sdf = liquaHeightSdf(mud.params, slope);
            CHECK(!mud.sdf.values.empty() && mud.sdf.valid(), "height sdf built");
            LiquaVolume vol;
            CHECK(liquaBuildVolume(mud, vol), "build with sdf");
            auto below = [&](const LiquaSolver& sv) {
                size_t n = 0;
                for (size_t i = 0; i < sv.size(); ++i) {
                    const auto w = sv.worldPosition(i);
                    if (w.y < slope(w.x, w.z) - Real::fromRatio(2, 100)) ++n;
                }
                return n;
            };
            const size_t start = vol.solver.size();
            CHECK(start > 0 && below(vol.solver) == 0, "fill above the ground: %zu particles, %zu below", start, below(vol.solver));
            LiquaVolume flat;
            CHECK(liquaBuildVolume(vols[1], flat) && flat.solver.size() > start, "the ground removed fill particles");
            for (int t = 0; t < 60; ++t) for (uint32_t k = 0; k < vol.substeps; ++k) vol.solver.step();
            double meanX = 0;
            for (size_t i = 0; i < vol.solver.size(); ++i) meanX += vol.solver.worldPosition(i).x.toDouble();
            meanX /= double(std::max<size_t>(vol.solver.size(), 1));
            std::printf("terrain slope: %zu particles, %zu below the ground after 60 ticks, mean x %.3f\n", vol.solver.size(),
                        below(vol.solver), meanX);
            CHECK(below(vol.solver) == 0, "mud went through the ground");
            auto low = [](Real, Real) { return Real::fromInt(-5); };
            CHECK(liquaHeightSdf(mud.params, low).values.empty(), "ground under the container: no field");
        }

        // open bounds (F11): round trip, a slope wider than the box; the liquid runs past the box down the slope, stays
        // above the ground, and what runs off the limit's low end is removed
        {
            const char* text = R"({"id":"spill","box":{"lo":[0,0.5,0],"hi":[0.6,1.0,0.4]},"h":0.1,"spacing":0.5,"terrain":true,
              "bounds":"open","limit":{"lo":[-0.2,-1,-0.2],"hi":[3,2,0.6]},
              "materials":[{"preset":"water"}],"fills":[{"lo":[0,0.55,0],"hi":[0.3,0.8,0.4]}]})";
            LiquaVolumeDesc d;
            CHECK(liquaParseVolume(Json::parse(text), d, err), "open parse: %s", err.c_str());
            CHECK(d.params.open && d.limitAuthored, "open + limit read");
            const Json once = liquaVolumeJson(d);
            LiquaVolumeDesc again;
            CHECK(liquaParseVolume(once, again, err) && liquaVolumeJson(again) == once && once["bounds"].str() == "open",
                  "open round trip: %s", once.dump().c_str());
            auto slope = [](Real x, Real) { return Real::fromRatio(5, 10) - x * Real::fromRatio(25, 100); };   // down to -0.25 at x 3
            d.sdf = liquaHeightSdf(d.params, slope);
            CHECK(d.sdf.valid() && d.sdf.origin.x == d.params.limitLo.x, "open height sdf spans the limit");
            LiquaVolume vol;
            CHECK(liquaBuildVolume(d, vol), "open build");
            double maxX = 0; size_t below = 0;
            uint64_t lost = 0;
            for (int t = 0; t < 240; ++t) {
                for (uint32_t k = 0; k < vol.substeps; ++k) vol.solver.step();
                lost += vol.solver.removeOutsideLimit();
                for (size_t i = 0; i < vol.solver.size(); ++i) {
                    const auto w = vol.solver.worldPosition(i);
                    if (t == 90) maxX = std::max(maxX, w.x.toDouble());
                    if (w.y < slope(w.x, w.z) - Real::fromRatio(3, 100)) ++below;
                }
            }
            std::printf("open slope: %zu particles left, max x %.2f m after 90 ticks (box ends at 0.6), %llu removed at the limit, %zu below the ground\n",
                        vol.solver.size(), maxX, (unsigned long long)lost, below);
            CHECK(maxX > 1.0 && lost > 0, "open: the liquid did not leave its box or the limit");
            CHECK(below == 0, "open: liquid went through the ground");
        }

        // open volume in a Simulation: saved as liqua.volume v2 (open + limit + lost), load continues identically
        {
            const Json openScene = Json::parse(R"({"liqua":{"volumes":[{"id":"puddle","box":{"lo":[0,0,0],"hi":[0.4,0.4,0.4]},
              "h":0.1,"spacing":0.5,"bounds":"open","limit":{"lo":[-1,-0.5,-1],"hi":[1,1,1]},
              "materials":[{"preset":"water"}],"fills":[{"lo":[0,0.1,0],"hi":[0.3,0.35,0.3]}]}]}})");
            auto a = std::make_unique<Simulation>(SimConfig{}, std::make_unique<Host>());
            a->setup(Json::object(), openScene);
            for (int t = 0; t < 30; ++t) a->step();
            const Entity ve = a->module().as<Host>().spawned[0].volume;
            const auto& va = a->world().get<LiquaVolume>(ve);
            CHECK(va.solver.params().open && va.lost > 0, "open puddle fell off the limit: lost %llu", (unsigned long long)va.lost);
            const std::string save = a->serialize();
            auto b = std::make_unique<Simulation>(SimConfig{}, std::make_unique<Host>());
            b->setup(Json::object(), openScene);
            std::string lerr;
            CHECK(b->deserialize(save, &lerr), "open load: %s", lerr.c_str());
            const Entity vb = b->module().as<Host>().spawned[0].volume;
            CHECK(b->world().get<LiquaVolume>(vb).solver.params().open, "open survives save/load");
            for (int t = 0; t < 10; ++t) { a->step(); b->step(); }
            CHECK(a->checksum() == b->checksum(), "open: checksum after load and 10 ticks");
        }

        // particle zone: errors, a still pond keeps its level, a moving zone fills ahead and gives back behind
        {
            CHECK(expectError(R"({"id":"z","box":{"lo":[0,0,0],"hi":[1,1,1]},"zone":{"radius":1}})").find("zone") == 0,
                  "zone without open bounds");
            CHECK(expectError(R"({"id":"z","box":{"lo":[0,0,0],"hi":[1,1,1]},"bounds":"open","zone":{"radius":1},
                "fills":[{"lo":[0,0,0],"hi":[1,1,1]}]})").find("zone") == 0, "zone with fills");
            CHECK(expectError(R"({"id":"z","box":{"lo":[0,0,0],"hi":[1,1,1]},"h":0.2,"bounds":"open","zone":{"radius":0.3}})").find("zone.radius") == 0,
                  "zone radius below 2 h");
            const char* pond = R"({"id":"pond","box":{"lo":[-1,0,-1],"hi":[1,1.2,1]},"h":0.2,"spacing":0.5,"bounds":"open",
              "limit":{"lo":[-5,-2,-5],"hi":[5,4,5]},"materials":[{"preset":"water"}],
              "zone":{"radius":0.8,"depth":0.6,"margin":0.3,"center":[0,0],"level":1.0}})";
            LiquaVolumeDesc d;
            std::string e;
            CHECK(liquaParseVolume(Json::parse(pond), d, e), "zone parse: %s", e.c_str());
            LiquaVolumeDesc rt;
            CHECK(liquaParseVolume(liquaVolumeJson(d), rt, e) && rt.zone && !rt.zoneCamera && rt.zoneDesc.hasLevel &&
                  rt.zoneDesc.radius == d.zoneDesc.radius, "zone round trip: %s", e.c_str());
            const LiquaRunStats st = liquaRun(d, 40);
            CHECK(st.zoneSpawned > 500, "zone filled: %u", st.zoneSpawned);
            CHECK(st.particles * 10 >= st.zoneSpawned * 9, "still pond keeps its water: %u of %u", st.particles, st.zoneSpawned);
            CHECK(st.maxY < 1.15 && st.meanY > 0.4 && st.meanY < 1.0, "pond level: max y %.3f mean y %.3f", st.maxY, st.meanY);
            std::printf("zone pond: %u spawned, %u particles after 40 ticks (%u given back), max y %.3f (level 1.0)\n",
                        st.zoneSpawned, st.particles, st.zoneReturned, st.maxY);
            CHECK(liquaRun(d, 40).hash == st.hash, "zone preview deterministic");
            // moving zone: 0.05 m per tick along x
            LiquaVolume vol;
            CHECK(liquaBuildVolume(d, vol), "zone volume builds");
            LiquaZone z = d.zoneDesc;
            uint64_t first = 0;
            for (int t = 0; t < 30; ++t) {
                if (t) { z.center.x = z.center.x + Real::fromRatio(5, 100); vol.solver.step(); vol.solver.step(); }
                liquaZoneUpdate(vol.solver, z, z.center, liquaZoneWater(nullptr, z, z.center));
                if (!t) first = z.spawned;
            }
            size_t outside = 0;
            const Real reach = z.radius + z.margin;
            for (size_t i = 0; i < vol.solver.size(); ++i) {
                const Vec3 w = vol.solver.worldPosition(i);
                const Real dx = w.x - z.center.x, dz = w.z - z.center.z;
                if (reach * reach < dx * dx + dz * dz) ++outside;
            }
            CHECK(z.spawned > first && z.returned > 0 && outside == 0, "moving zone: spawned %llu (first %llu), returned %llu, outside %zu",
                  (unsigned long long)z.spawned, (unsigned long long)first, (unsigned long long)z.returned, outside);
            CHECK(vol.solver.size() * 10 >= first * 7 && vol.solver.size() * 10 <= first * 13, "moving zone keeps its size: %zu vs %llu",
                  vol.solver.size(), (unsigned long long)first);
            std::printf("zone moving 1.45 m: %zu particles (first fill %llu), spawned %llu, given back %llu\n", vol.solver.size(),
                        (unsigned long long)first, (unsigned long long)z.spawned, (unsigned long long)z.returned);
            // in a Simulation over a NEREID body (no level): fills from the body, save/load continues identically
            const Json zoneScene = Json::parse(std::string(R"({"liqua":{"volumes":[)") +
                R"({"id":"pond","box":{"lo":[-1,0,-1],"hi":[1,1.2,1]},"h":0.2,"spacing":0.5,"bounds":"open",
                "limit":{"lo":[-5,-2,-5],"hi":[5,4,5]},"materials":[{"preset":"water"}],
                "zone":{"radius":0.8,"depth":0.6,"center":[0,0]}}]}})");
            auto makeSim = [&](bool withLake) {
                auto sim = std::make_unique<Simulation>(SimConfig{}, std::make_unique<Host>());
                sim->setup(Json::object(), zoneScene);
                if (!withLake) return sim;   // a load brings the saved lake back
                lib::nereid::WaterBodyComponent lake;
                lake.footprint = lib::nereid::WaterFootprint::Box;
                lake.halfExtents = {Real::fromInt(10), Real::fromInt(10)};
                lake.surfaceY = Real::fromRatio(9, 10);
                lake.bottomY = Real::fromInt(-2);
                sim->world().add<lib::nereid::WaterBodyComponent>(sim->world().create(), lake);
                return sim;
            };
            auto a = makeSim(true);
            for (int t = 0; t < 20; ++t) a->step();
            const Entity ve = a->module().as<Host>().spawned[0].volume;
            const auto& za = a->world().get<LiquaZone>(ve);
            CHECK(za.placed && za.placedTop == Real::fromRatio(9, 10) && za.spawned > 500, "zone filled from the NEREID body: %llu",
                  (unsigned long long)za.spawned);
            const std::string save = a->serialize();
            auto b = makeSim(false);
            std::string lerr;
            CHECK(b->deserialize(save, &lerr), "zone load: %s", lerr.c_str());
            for (int t = 0; t < 5; ++t) { a->step(); b->step(); }
            CHECK(a->checksum() == b->checksum(), "zone: checksum after load and 5 ticks");
        }

        // spawn into a Simulation from the map section
        auto sim = std::make_unique<Simulation>(SimConfig{}, std::make_unique<Host>());
        sim->setup(Json::object(), scene);
        auto& host = sim->module().as<Host>();
        CHECK(host.spawned.size() == 2 && host.spawned[0].links.size() == 3 && host.spawned[1].links.empty(), "spawned entities");
        for (int t = 0; t < 10; ++t) sim->step();
        const auto& vol = sim->world().get<LiquaVolume>(host.spawned[0].volume);
        CHECK(vol.steps == 20, "liqua.step ran: %llu", (unsigned long long)vol.steps);
        const auto& look = sim->world().get<LiquaLook>(host.spawned[0].volume);
        CHECK(look.resolution == 2 && look.walls == 1, "look records resolution and walls");
        if (failures) { std::printf("liqua data: %d failure(s)\n", failures); return 1; }
        std::printf("liqua data: parse, round trip, errors, preview and spawn passed\n");
        return 0;
    } catch (const std::exception& e) {
        std::printf("FAIL %s\n", e.what());
        return 1;
    }
}
