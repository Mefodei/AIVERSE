// SYNAPSE N4: NeuralPolicy in a headless simulation.
//
// A genre-free "seek" world: agents move on a plane towards targets placed by the simulation RNG. A scripted
// teacher (PolicyMode::Teacher) is recorded into a SYNDS1 dataset; tools/neural/train_policy.py trains a small MLP
// on it (tests/neural/fixtures/seek_policy.onnx) and quantizes it with a calibration set (seek_policy_q.onnx).
// The test checks:
//   - the recorder writes the rows the teacher produced (and SYNDS1 load round-trips),
//   - the quantized policy runs in the deterministic mode, reaches targets like the teacher, two runs give the same
//     checksum, save / load in the middle of a match continues with identical state,
//   - the float policy is refused in the deterministic mode and runs with deterministic = false.
// Fixtures are regenerated with (dataset recorded on another seed than the checks use):
//   neural_policy_test tests/neural/fixtures --record seek.synds
//   python3 tools/neural/train_policy.py seek.synds --out tests/neural/fixtures/seek_policy.onnx
//       --quantize tests/neural/fixtures/seek_policy_q.onnx   (same command as the line above)
#include "tests/RuntimeAccess.h"
#include "engine/neural/NeuralPolicy.h"
#include "engine/sim/Simulation.h"

#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

using namespace aiverse;
using namespace aiverse::neural;

namespace seek {
struct Seeker {
    Real x{}, y{}, tx{}, ty{};
    uint32_t reached = 0;
};
void io(Archive& a, Seeker& s) { a(s.x, s.y, s.tx, s.ty, s.reached); }
} // namespace seek
using seek::Seeker;

static void check(bool ok, const std::string& why) {
    if (!ok) throw std::runtime_error(why);
}

static const Real kSpeed = Real::fromRatio(1, 4);
static const Real kReach = Real::fromRatio(3, 10);
static const Real kRange = Real::fromInt(4);

struct SeekHost final {
    NeuralPolicyConfig config;
    std::string model;
    PolicyMode mode = PolicyMode::Infer;
    int agents = 16;
    std::shared_ptr<NeuralPolicyRuntime> runtime;

    std::string name() const { return "neural-seek"; }
    static void place(Simulation& s, Seeker& k) {
        k.tx = Real::fromInt(s.rng().range(-10, 10));
        k.ty = Real::fromInt(s.rng().range(-10, 10));
    }
    void setup(Simulation& s, const Json&, const Json&) {
        s.registerPersistentComponent<Seeker>("test.seeker", 1);
        // Observation: offset to the target, clamped to +-kRange and scaled to [-1, 1].
        s.addSystem("seek.observe", [](Simulation& sim) {
            sim.world().each<Seeker, NeuralPolicy>([&](Entity, Seeker& k, NeuralPolicy& p) {
                p.observation = {fxClamp(k.tx - k.x, -kRange, kRange) / kRange, fxClamp(k.ty - k.y, -kRange, kRange) / kRange};
                if (p.mode == PolicyMode::Teacher) {   // scripted bot: full speed towards the target
                    const Real one = Real::fromInt(1);
                    p.action = {fxClamp((k.tx - k.x) / kSpeed, -one, one), fxClamp((k.ty - k.y) / kSpeed, -one, one)};
                }
            });
        });
        runtime = installNeuralPolicy(s, config);
        s.addSystem("seek.move", [](Simulation& sim) {
            sim.world().each<Seeker, NeuralPolicy>([&](Entity, Seeker& k, NeuralPolicy& p) {
                if (p.action.size() < 2) return;
                const Real one = Real::fromInt(1);
                k.x += fxClamp(p.action[0], -one, one) * kSpeed;
                k.y += fxClamp(p.action[1], -one, one) * kSpeed;
                const Real dx = k.tx - k.x, dy = k.ty - k.y;
                p.reward = -(fxAbs(dx) + fxAbs(dy));
                if (fxAbs(dx) < kReach && fxAbs(dy) < kReach) {
                    ++k.reached;
                    ++p.episode;
                    place(sim, k);
                }
            });
        });
        for (int i = 0; i < agents; ++i) {
            Entity e = s.world().create();
            Seeker k;
            k.x = Real::fromInt(s.rng().range(-10, 10));
            k.y = Real::fromInt(s.rng().range(-10, 10));
            place(s, k);
            s.world().add<Seeker>(e, k);
            NeuralPolicy p;
            p.model = model;
            p.mode = mode;
            p.record = config.recorder != nullptr;
            s.world().add<NeuralPolicy>(e, p);
        }
    }
    void applyCommand(Simulation&, const Command&) {}
    void hashState(Simulation&, Hasher&) {}
    int result(Simulation&) { return 0; }
    bool serializeState(Simulation&, Archive& a) { return a.ok(); }
};

struct Run {
    std::unique_ptr<Simulation> sim;
    SeekHost* host = nullptr;
    uint32_t reached() {
        uint32_t n = 0;
        sim->world().each<Seeker>([&](Entity, Seeker& k) { n += k.reached; });
        return n;
    }
};

static Run make(const std::string& model, PolicyMode mode, NeuralPolicyConfig config, uint64_t seed = 7) {
    auto host = std::make_unique<SeekHost>();
    host->model = model;
    host->mode = mode;
    host->config = std::move(config);
    Run r;
    r.host = host.get();
    SimConfig sc;
    sc.seed = seed;
    r.sim = std::make_unique<Simulation>(sc, std::move(host));
    r.sim->setup(Json::object(), Json::object());
    return r;
}

static std::string errorsOf(const NeuralPolicyRuntime& rt) {
    std::string s;
    for (auto& [k, v] : rt.errors()) s += k + ": " + v + "\n";
    return s;
}

int main(int argc, char** argv) {
    try {
        const std::string dir = argc > 1 ? argv[1] : "tests/neural/fixtures";
        const int ticks = 300;

        // Teacher run with recorder.
        NeuralPolicyConfig rec;
        rec.recorder = std::make_shared<NeuralDataset>();
        Run teacher = make("", PolicyMode::Teacher, rec, argc > 3 ? 11 : 7);
        aiverse::runtime_test::traceAccess(*teacher.sim);
        for (int i = 0; i < ticks; ++i) teacher.sim->step();
        aiverse::runtime_test::checkAccess(*teacher.sim, {"neural.policy", "neural.record"});
        const uint32_t teacherReached = teacher.reached();
        check(rec.recorder->rows() == size_t(ticks) * 16, "recorder rows " + std::to_string(rec.recorder->rows()));
        check(rec.recorder->observationSize() == 2 && rec.recorder->actionSize() == 2, "dataset sizes");
        NeuralDataset back;
        std::string err;
        check(NeuralDataset::load(rec.recorder->bytes(), back, err) && back.rows() == rec.recorder->rows(), "SYNDS1 round trip " + err);
        check(back.action(5)[0] == rec.recorder->action(5)[0] && back.tick(17) == rec.recorder->tick(17), "SYNDS1 rows differ");
        if (argc > 3 && std::string(argv[2]) == "--record") {
            check(rec.recorder->save(argv[3], err), err);
            std::cout << "wrote " << rec.recorder->rows() << " rows\n";
            return 0;
        }
        std::cout << "teacher: " << teacherReached << " targets in " << ticks << " ticks, " << rec.recorder->rows() << " rows\n";

        // Quantized policy in the deterministic mode (integer path).
        const std::string qmodel = dir + "/seek_policy_q.onnx", fmodel = dir + "/seek_policy.onnx";
        NeuralPolicyConfig det;
        det.deterministic = true;
        Run a = make(qmodel, PolicyMode::Infer, det), b = make(qmodel, PolicyMode::Infer, det);
        for (int i = 0; i < ticks / 2; ++i) { a.sim->step(); b.sim->step(); }
        check(a.host->runtime->errors().empty(), "quantized policy errors:\n" + errorsOf(*a.host->runtime));
        const std::string save = a.sim->serialize();
        Run c = make(qmodel, PolicyMode::Infer, det);
        check(c.sim->deserialize(save, &err), "load: " + err);
        for (int i = ticks / 2; i < ticks; ++i) { a.sim->step(); b.sim->step(); c.sim->step(); }
        check(a.sim->checksum() == b.sim->checksum(), "two deterministic runs differ");
        check(a.sim->checksum() == c.sim->checksum(), "save / load in the middle changed the match");
        const uint32_t qReached = a.reached();
        std::cout << "quantized policy (deterministic): " << qReached << " targets, " << a.host->runtime->stats().runs
                  << " model runs, " << a.host->runtime->stats().rows << " decisions, match checksum 0x" << std::hex
                  << uint64_t(a.sim->checksum()) << std::dec << " (same on every platform)\n";
        check(qReached * 10 >= teacherReached * 7, "quantized policy reaches too few targets");
        check(a.host->runtime->stats().runs == uint64_t(ticks), "one batched run per tick expected");

        // Float policy: refused in the deterministic mode, runs in the float mode.
        Run d = make(fmodel, PolicyMode::Infer, det);
        d.sim->step();
        check(!d.host->runtime->errors().empty(), "float policy accepted in the deterministic mode");
        std::cout << "deterministic mode refuses the float model: " << d.host->runtime->errors().begin()->second.substr(0, 90) << "...\n";
        NeuralPolicyConfig flt;
        flt.deterministic = false;
        Run f = make(fmodel, PolicyMode::Infer, flt);
        for (int i = 0; i < ticks; ++i) f.sim->step();
        check(f.host->runtime->errors().empty(), "float policy errors:\n" + errorsOf(*f.host->runtime));
        std::cout << "float policy: " << f.reached() << " targets\n";
        check(f.reached() * 10 >= teacherReached * 7, "float policy reaches too few targets");

        // Spread decisions over ticks: period 4 -> a quarter of the rows per run.
        Run g = make(qmodel, PolicyMode::Infer, det);
        int i = 0;
        g.sim->world().each<NeuralPolicy>([&](Entity, NeuralPolicy& p) { p.period = 4; p.phase = uint32_t(i++ % 4); });
        for (int t = 0; t < 8; ++t) g.sim->step();
        check(g.host->runtime->stats().rows == 8 * 4, "period/phase decisions " + std::to_string(g.host->runtime->stats().rows));

        std::cout << "SYNAPSE neural policy test PASS\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "SYNAPSE neural policy test FAIL: " << e.what() << "\n";
        return 1;
    }
}
