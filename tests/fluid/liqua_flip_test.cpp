#include "engine/fluid/LiquaFlip.h"
#include "engine/fluid/LiquaInstall.h"
#include "engine/fluid/LiquaData.h"
#include "tests/AlwaysCheck.h"
#include <chrono>
#include <cstdio>

using namespace aiverse;
using namespace aiverse::fluid;

template<class S> static BasicLiquaSolver<S> dam() {
    BasicLiquaSolver<S> s;
    BasicLiquaParams<S> p;
    p.h = S::fromRatio(1,8);
    p.boxHi = {S::fromRatio(7,8), S::fromRatio(5,8), S::fromRatio(3,8)};
    AIVERSE_TEST_CHECK(s.configure(p));
    AIVERSE_TEST_CHECK(s.fillBox({}, {S::fromRatio(3,8),S::fromRatio(4,8),S::fromRatio(3,8)}) == 288);
    return s;
}

template<class S> static void reference() {
    auto s = dam<S>();
    const auto original = s.hash();
    FlipWork<S> work;
    AIVERSE_TEST_CHECK(!flipStep(s,work,0) && !flipStep(s,work,65) && original == s.hash());
    auto invalid = s;
    invalid.mutableVelocities().pop_back();
    AIVERSE_TEST_CHECK(!flipStep(invalid,work));
    auto params = s.params();
    params.particleRadius = {};
    invalid = s;
    AIVERSE_TEST_CHECK(invalid.configure(params) && !flipStep(invalid,work));
    params = s.params();
    params.boxHi.x = S::fromRatio(15,16);
    AIVERSE_TEST_CHECK(invalid.configure(params) && !flipStep(invalid,work));
    AIVERSE_TEST_CHECK(flipStep(s,work));
    const auto& g = work.grid;
    const auto gravity = flipAxes(s.constants().gravityDt);
    double before = 0, after = 0;
    for (uint32_t i=0; i<g.count; ++i) {
        if (!work.cells[i].fluid) continue;
        S initial{}, final{};
        for (uint32_t a=0; a<3; ++a) {
            auto face = [&](uint32_t k, int sign) {
                initial += (work.cells[k].face[a]+gravity[a])*S::fromInt(sign);
                final += (work.cells[k].face[a]+flip_detail::change(work,k,a,gravity[a]))*S::fromInt(sign);
            };
            if (g.coord(i,a)+1 < g.size[a]) face(i,1);
            if (g.coord(i,a)) face(i-g.stride[a],-1);
        }
        before += initial.toDouble()*initial.toDouble();
        after += final.toDouble()*final.toDouble();
    }
    AIVERSE_TEST_CHECK(before > 0 && after < before*0.1);
    for (int t=1; t<60; ++t) AIVERSE_TEST_CHECK(flipStep(s,work));
    AIVERSE_TEST_CHECK(s.size() == 288 && original != s.hash());
    S front{};
    for (const auto& pos : s.positions()) {
        auto axes = flipAxes(pos);
        for (uint32_t a=0; a<3; ++a)
            AIVERSE_TEST_CHECK(axes[a] >= flipAxes(s.constants().lo)[a] && axes[a] <= flipAxes(s.constants().hi)[a]);
        front = std::max(front,pos.x);
    }
    AIVERSE_TEST_CHECK(front > S::fromInt(4));
    std::printf("FLIP %s: divergence squared %.7g -> %.7g, 60 steps, 288 particles, front %.3f\n",
        std::is_same_v<S,Fixed> ? "Fixed" : "FloatReal",before,after,front.toDouble());
}

template<class S> static void affineReference() {
    auto s = dam<S>();
    s.setApic(true);
    // Affine shear in x along y, plus a cross term in z. Evaluate interior
    // faces against the analytic value before the pressure correction.
    auto& x = s.mutablePositions();
    for (size_t j=0; j<s.size(); ++j) {
        s.mutableVelocities()[j].x = x[j].y*S::fromRatio(1,2)-x[j].z*S::fromRatio(1,4);
        s.affineAt(j)[1] = S::fromRatio(1,2);
        s.affineAt(j)[2] = -S::fromRatio(1,4);
    }
    FlipWork<S> work;
    AIVERSE_TEST_CHECK(flipStep(s,work));
    const auto face = work.cells[1+7*(1+5)].face[0];
    AIVERSE_TEST_CHECK(std::abs(face.toDouble()-0.375)<1e-8);
    // Constant tangential extension at y=0.25, free shear at y=1.25.
    AIVERSE_TEST_CHECK(s.affineAt(50)[1] == S{});
    AIVERSE_TEST_CHECK(s.affineAt(110)[1] != S{});
    const auto tail = s.affine().back();
    AIVERSE_TEST_CHECK(s.removeParticle(3) && s.affineAt(3)==tail);
    AIVERSE_TEST_CHECK(s.addParticle({}) && s.affine().back()==typename BasicLiquaSolver<S>::Affine{});
    for (int i=1; i<24; ++i) AIVERSE_TEST_CHECK(flipStep(s,work));
    AIVERSE_TEST_CHECK(s.size()==288 && s.affine().size()==288);
    std::printf("APIC %s: analytic shear %.3f, removal, insertion, 24 steps PASS\n",
                std::is_same_v<S,Fixed> ? "Fixed" : "FloatReal",face.toDouble());
}

struct Host final {
    FlipWork<Real> work;
    Entity id;
    std::string name() const { return "flip"; }
    void setup(Simulation& s, const Json&, const Json&) {
        install(s);
        LiquaVolume v;
        v.solver = dam<Real>();
        v.flip = true;
        id = s.world().create();
        s.world().add<LiquaVolume>(id,std::move(v));
    }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    bool serializeState(Simulation&, Archive& a) { return a.ok(); }
};
// Hold the filled volume and kernel length constant. Fewer samples alone
// do not show that the coarser transfer has the same physical accuracy.
template<class S> static void equalVolume() {
    using Clock = std::chrono::steady_clock;
    for (int method=0;method<3;++method) {
        BasicLiquaSolver<S> s;
        BasicLiquaParams<S> p;
        p.h = S::fromRatio(1,8);
        p.boxHi = {S::fromRatio(12,8),S::fromInt(1),S::fromRatio(6,8)};
        p.spacing = S::fromRatio(method ? 5 : 4,8);
        p.particleRadius = p.spacing/2;
        AIVERSE_TEST_CHECK(s.configure(p));
        s.setApic(method==2);
        const auto side = S::fromRatio(5,8);
        const auto count = s.fillBox({},{side,side,side});
        AIVERSE_TEST_CHECK(count==(method ? 512u : 1000u));
        const double dx = (p.spacing*p.h).toDouble();
        AIVERSE_TEST_CHECK(count*dx*dx*dx == 125.0/512);
        FlipWork<S> work;
        const auto advance = [&] {
            if (method) AIVERSE_TEST_CHECK(flipStep(s,work));
            else s.step();
        };
        advance();
        const auto start = Clock::now();
        for (int t=0;t<12;++t) advance();
        const double ms = std::chrono::duration<double,std::milli>(Clock::now()-start).count()/12;
        AIVERSE_TEST_CHECK(s.size()==count);
        double front = 0;
        for (size_t j=0;j<s.size();++j) {
            const auto v = s.worldPosition(j);
            AIVERSE_TEST_CHECK(v.x>=S{} && v.x<=p.boxHi.x && v.y>=S{} && v.y<=p.boxHi.y &&
                               v.z>=S{} && v.z<=p.boxHi.z);
            front = std::max(front,v.x.toDouble());
        }
        AIVERSE_TEST_CHECK(front>0.5);
        std::printf("LIQUA tank %s %s: %u particles, 0.244140625 m3, front %.5f m, %.4f ms/step (12)\n",
            std::is_same_v<S,Fixed> ? "fixed" : "float",method==0 ? "PBF" : method==1 ? "FLIP" : "APIC",
            count,front,ms);
    }
}

int main() {
    equalVolume<Fixed>();
    equalVolume<FloatReal>();
    reference<Fixed>();
    reference<FloatReal>();
    affineReference<Fixed>();
    affineReference<FloatReal>();
    Simulation a(SimConfig{}, std::make_unique<Host>()), b(SimConfig{}, std::make_unique<Host>());
    a.setup(Json::object(),Json::object());
    b.setup(Json::object(),Json::object());
    a.step();
    auto& host = a.module().as<Host>();
    const auto& volume = a.world().get<LiquaVolume>(host.id);
    auto check = dam<Real>();
    AIVERSE_TEST_CHECK(flipStep(check,host.work) && flipStep(check,host.work));
    AIVERSE_TEST_CHECK(volume.steps == 2 && volume.flip && !volume.solverBlocked && check.hash() == volume.solver.hash());
    AIVERSE_TEST_CHECK(b.deserialize(a.serialize()));
    for (int t=0; t<8; ++t) {
        a.step(); b.step();
        AIVERSE_TEST_CHECK(a.checksum() == b.checksum());
    }
    std::string v4;
    Archive writeV4(&v4);
    auto v4volume = volume;
    ioLiquaVolume<4>(writeV4,v4volume);
    Archive readV4(v4);
    ioLiquaVolumeV4(readV4,v4volume);
    AIVERSE_TEST_CHECK(readV4.ok() && v4volume.flip && !v4volume.solver.apic());
    a.world().get<LiquaVolume>(host.id).solver.setApic(true);
    a.step();
    AIVERSE_TEST_CHECK(b.deserialize(a.serialize()));
    for (int t=0; t<5; ++t) {
        a.step(); b.step();
        AIVERSE_TEST_CHECK(a.checksum()==b.checksum());
    }
    AIVERSE_TEST_CHECK(volume.solver.apic() && b.world().get<LiquaVolume>(host.id).solver.apic());
    a.world().get<LiquaVolume>(host.id).solver.setApic(false);
    std::string bytes;
    Archive write(&bytes);
    auto oldVolume = volume;
    ioLiquaVolume<3>(write,oldVolume);
    AIVERSE_TEST_CHECK(write.ok());
    Archive read(bytes);
    oldVolume.solverBlocked = true;
    ioLiquaVolumeV3(read,oldVolume);
    AIVERSE_TEST_CHECK(read.ok() && !oldVolume.flip && !oldVolume.solverBlocked && oldVolume.solver.hash() == volume.solver.hash());
    auto& active = a.world().get<LiquaVolume>(host.id);
    auto config = active.solver.params();
    config.materials[0] = liquaPreset<Real>(LiquaPreset::Oil);
    AIVERSE_TEST_CHECK(active.solver.configure(config));
    const auto priorTicks = active.steps, hash = active.solver.hash();
    a.step();
    AIVERSE_TEST_CHECK(active.solverBlocked && active.steps == priorTicks && hash == active.solver.hash());
    config.materials[0] = liquaPreset<Real>(LiquaPreset::Water);
    AIVERSE_TEST_CHECK(active.solver.configure(config));
    a.step();
    AIVERSE_TEST_CHECK(!active.solverBlocked && active.steps == priorTicks + 2);
    LiquaVolumeDesc d;
    std::string error;
    const auto doc = Json::parse(R"({"id":"jet","solver":"flip","box":{"lo":[0,0,0],"hi":[0.6,0.5,0.4]},
              "fills":[{"lo":[0,0,0],"hi":[0.2,0.4,0.4]}]})");
    AIVERSE_TEST_CHECK(liquaParseVolume(doc,d,error) && d.flip && liquaVolumeJson(d).getStr("solver")=="flip");
    const auto scene = liquaRun(d,6);
    AIVERSE_TEST_CHECK(scene.particles == 256 && scene.steps == 12);
    d.flip = false;
    AIVERSE_TEST_CHECK(liquaRun(d,6).hash != scene.hash);
    auto s = dam<Real>();
    const auto old = s.hash();
    auto params = s.params();
    params.materials[1] = liquaPreset<Real>(LiquaPreset::Lava);
    auto test = s;
    AIVERSE_TEST_CHECK(test.configure(params));
    const auto prior = test.hash();
    AIVERSE_TEST_CHECK(!flipSubstep(host.work)(host.id,test,2,[&](uint32_t t){
        if (t) AIVERSE_TEST_CHECK(test.addParticle({}, {}, 1));
    }));
    AIVERSE_TEST_CHECK(test.removeParticle(288) && test.hash() == prior && s.hash() == old);
    std::puts("liqua flip ECS: scene selection, v3/v4 migration, v5 FLIP/APIC continuation, refused batch rollback and retry PASS");
}
