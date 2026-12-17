// SYNAPSE N4: NeuralPolicy system and SYNDS1 dataset. The per-element math runs in NeuralSession (CPU reference or
// GPU twin of NeuralOps.h); this file is scheduling, batching and file I/O, outside the GPU twin rule.
#include "engine/neural/NeuralPolicy.h"

#include "engine/neural/OnnxReader.h"
#include "engine/sim/Simulation.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <fstream>

namespace aiverse::neural {

// ---- runtime ---------------------------------------------------------------------------------------------------

NeuralPolicyRuntime::Model* NeuralPolicyRuntime::model(const std::string& path) {
    auto it = models_.find(path);
    if (it != models_.end()) return it->second.ok ? &it->second : nullptr;
    Model& m = models_[path];
    std::string error;
    const std::string file = config_.resolve ? config_.resolve(path) : path;
    if (!loadOnnxFile(file, m.graph, error)) { errors_[path] = "load: " + error; return nullptr; }
    if (m.graph.inputs.size() != 1 || m.graph.outputs.empty()) {
        errors_[path] = "a policy model needs exactly one input and at least one output";
        return nullptr;
    }
    const Shape& in = m.graph.inputs[0].shape;
    if (in.empty() || in.back() <= 0) { errors_[path] = "input needs a known last (observation) dimension"; return nullptr; }
    m.obs = uint32_t(in.back());
    m.dynamicBatch = in.size() >= 2 && in[0] < 0;
    NeuralSession* s = session(path, m, 1);
    if (!s) return nullptr;
    const Shape* out = s->outputShape(m.graph.outputs[0].name);
    if (!out || out->empty()) { errors_[path] = "output has no shape"; return nullptr; }
    m.act = uint32_t(out->back());
    if (elementCount(*out) != m.act) { errors_[path] = "output must hold one action row per batch row"; return nullptr; }
    m.ok = true;
    return &m;
}

NeuralSession* NeuralPolicyRuntime::session(const std::string& path, Model& m, uint32_t batch) {
    auto it = m.sessions.find(batch);
    if (it != m.sessions.end()) return it->second.get();
    SessionOptions opt;
    opt.backend = config_.backend;
    opt.device = config_.device;
    opt.profiler = config_.profiler;
    opt.deterministic = config_.deterministic;
    if (m.dynamicBatch) {
        Shape in = m.graph.inputs[0].shape;
        in[0] = batch;
        opt.inputShapes.push_back({m.graph.inputs[0].name, in});
    }
    auto s = std::make_unique<NeuralSession>();
    std::string error;
    if (!s->create(m.graph, opt, error)) {
        errors_[path] = config_.deterministic
            ? error + " (deterministic mode runs only quantized models: tools/neural/train_policy.py --quantize)"
            : error;
        return nullptr;
    }
    return (m.sessions[batch] = std::move(s)).get();
}

bool NeuralPolicyRuntime::describe(const std::string& path, uint32_t& observation, uint32_t& action) {
    Model* m = model(path);
    observation = m ? m->obs : 0;
    action = m ? m->act : 0;
    return m != nullptr;
}

void NeuralPolicyRuntime::step(World& world, uint32_t tick) {
    struct Row { Entity e; NeuralPolicy* p; };
    std::map<std::string, std::vector<Row>> groups;
    world.each<NeuralPolicy>([&](Entity e, NeuralPolicy& p) {
        if (p.mode == PolicyMode::Infer && !p.model.empty() && p.due(tick)) groups[p.model].push_back({e, &p});
    });
    for (auto& [path, rows] : groups) {
        Model* m = model(path);
        if (!m) continue;
        std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.e.index < b.e.index; });
        const uint32_t cap = m->dynamicBatch ? std::max<uint32_t>(1, config_.maxBatch) : 1;
        for (size_t begin = 0; begin < rows.size(); begin += cap) {
            const uint32_t n = uint32_t(std::min<size_t>(cap, rows.size() - begin));
            uint32_t batch = 1;
            while (batch < n) batch <<= 1;
            if (!m->dynamicBatch) batch = 1;
            NeuralSession* s = session(path, *m, batch);
            if (!s) break;
            std::span<float> in = s->input(m->graph.inputs[0].name);
            std::fill(in.begin(), in.end(), 0.0f);
            for (uint32_t r = 0; r < n; ++r) {
                const std::vector<Real>& obs = rows[begin + r].p->observation;
                if (obs.size() != m->obs && !errors_.count(path))
                    errors_[path] = "observation size " + std::to_string(obs.size()) + " != model input " + std::to_string(m->obs);
                const size_t k = std::min<size_t>(obs.size(), m->obs);
                for (size_t i = 0; i < k; ++i) in[size_t(r) * m->obs + i] = policyFloat(obs[i]);
            }
            if (!s->run()) { errors_[path] = "run: " + s->lastError(); break; }
            std::span<const float> out = s->output(m->graph.outputs[0].name);
            for (uint32_t r = 0; r < n; ++r) {
                NeuralPolicy& p = *rows[begin + r].p;
                p.action.resize(m->act);
                int32_t best = -1;
                float bestValue = 0.0f;
                for (uint32_t i = 0; i < m->act; ++i) {
                    const float v = out[size_t(r) * m->act + i];
                    p.action[i] = policyReal(v);
                    if (best < 0 || v > bestValue) { best = int32_t(i); bestValue = v; }
                }
                p.choice = best;
            }
            ++stats_.runs;
            stats_.rows += n;
        }
    }
}

void NeuralPolicyRuntime::record(World& world, uint32_t tick) {
    if (!config_.recorder) return;
    std::vector<std::pair<Entity, const NeuralPolicy*>> rows;
    world.eachExistingConst<NeuralPolicy>([&](Entity e, const NeuralPolicy& p) {
        if (p.record && p.mode != PolicyMode::Off && p.due(tick) && !p.observation.empty() && !p.action.empty())
            rows.push_back({e, &p});
    });
    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.first.index < b.first.index; });
    std::vector<float> obs, act;
    for (auto& [e, p] : rows) {
        obs.clear();
        act.clear();
        for (Real v : p->observation) obs.push_back(policyFloat(v));
        for (Real v : p->action) act.push_back(policyFloat(v));
        if (config_.recorder->add(tick, e.index, p->episode, policyFloat(p->reward), obs, act)) ++stats_.recorded;
        else errors_["<recorder>"] = "rows of one dataset need the same observation and action sizes";
    }
}

std::shared_ptr<NeuralPolicyRuntime> installNeuralPolicy(Simulation& sim, NeuralPolicyConfig config) {
    auto runtime = std::make_shared<NeuralPolicyRuntime>(std::move(config));
    sim.registerPersistentComponent<NeuralPolicy>("neural.policy", 1);
    sim.addSystem(SystemAccess::named("neural.policy").write<NeuralPolicy>().hasOrderedEffects(), [runtime](Simulation& s) { runtime->step(s.world(), s.tick()); });
    if (runtime->config().recorder)
        sim.addSystem(SystemAccess::named("neural.record").read<NeuralPolicy>().hasOrderedEffects(), [runtime](Simulation& s) { runtime->record(s.world(), s.tick()); });
    return runtime;
}

} // namespace aiverse::neural
