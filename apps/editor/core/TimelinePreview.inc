// Workspace adapter for the same tick boundary used by the native replay API.
uint32_t timelineIndex(const Json& value, uint32_t maximum) {
    const double n = value.toDouble(-1);
    if (!value.isNumber() || !(n >= 0 && n <= maximum) || std::floor(n) != n)
        throw std::runtime_error("Invalid timeline index or tick");
    return uint32_t(n);
}

Json timelinePreview(Workspace& ws, const Json& p) {
    if (ws.project.dir.empty()) throw std::runtime_error("Open a project first");
    const Json& plan = p["plan"];
    const auto end = timelineIndex(plan["ticks"], 600);
    const auto& specs = plan["branches"];
    if (!end || !specs.isArray() || !specs.size() || specs.size() > 4 || plan.dump(-1).size() > 131072)
        throw std::runtime_error("Expected 1–600 ticks, 1–4 branches and at most 128 KiB");
    const auto selected = p.has("branch") ? timelineIndex(p["branch"], uint32_t(specs.size()-1)) : 0;
    const auto cursor = p.has("tick") ? timelineIndex(p["tick"], end) : end;
    const auto map = mapForSim(ws.map.toJson(), ws.project.dir);
    const auto rules = ws.project.simRules(map);
    Hasher hash;
    hash.str(rules.dump(-1));
    hash.str(map.dump(-1));
    timeline::Options options{hash.value(), 16u << 20, 10, 6};
    hash.str(plan.dump(-1));
    auto factory = [&] {
        auto sim = std::make_unique<Simulation>(SimConfig{}, std::make_unique<GameCore>());
        sim->setup(rules,map);
        return sim;
    };
    auto initial = factory();
    auto ids = mapEntityIds(*initial, initial->module().as<GameCore>(), map);
    initial.reset();
    std::vector<timeline::Branch> runs;
    Json out = Json::object(), rows = Json::array();
    for (const auto& spec : specs.items()) {
        const auto name = spec.getStr("name");
        if (std::any_of(runs.begin(),runs.end(),[&](auto& b){ return b.name()==name; }))
            throw std::runtime_error("Duplicate branch name");
        const auto start = spec.has("fork") ? timelineIndex(spec["fork"], end) : 0;
        if (runs.empty() && start) throw std::runtime_error("Original must start at zero");
        runs.push_back(runs.empty() ? timeline::Branch(factory,options,name) : runs.front().fork(start,name));
        auto& run = runs.back();
        for (auto key : {"commands","notes"})
            if (spec.has(key) && (!spec[key].isArray() || spec[key].size()>256))
                throw std::runtime_error("Expected up to 256 commands or notes");
        lib::app::Scenario scenario;
        for (const auto& c : spec["commands"].items()) {
            const auto t = timelineIndex(c["tick"],end-1);
            if (t<start) throw std::runtime_error("Command before branch fork");
            if (c.has("player")) (void)timelineIndex(c["player"],255);
            scenario.steps.push_back({t,c.getStr("command"),c.dump(-1)});
        }
        lib::app::ScenarioRunner runner;
        for (uint32_t t=start;t<end;++t) {
            std::vector<Command> inputs;
            std::unique_ptr<Simulation> view;
            auto emit = [&](const lib::app::ScenarioStep& step) {
                if (!view) view=run.at(t);
                SimRefs refs{*view,view->module().as<GameCore>(),ids};
                auto cmd=commandFromJson(refs,Json::parse(step.payload),1);
                cmd.tick=t;
                inputs.push_back(std::move(cmd));
                return true;
            };
            if (!runner.advance(scenario,t,emit,[](const auto&){return std::optional<int64_t>{};}))
                throw std::runtime_error(runner.error);
            if (!run.step(std::move(inputs))) throw std::runtime_error("Simulation not ready");
        }
        for (const auto& n : spec["notes"].items()) {
            if (n.has("bookmark") && n["bookmark"].type()!=Json::Type::Bool)
                throw std::runtime_error("Expected boolean bookmark");
            run.note(timelineIndex(n["tick"],end),n.getStr("text"),n.getBool("bookmark"));
        }
        Json row=Json::object(), sums=Json::array(), journal=Json::array(), frames=Json::array();
        for (auto [tick,sum] : run.recording().checksums) {
            hash.u64(sum);
            sums.push(str(std::to_string(sum)));
        }
        for (const auto& frame : run.checkpoints()) {
            Json f=Json::object();
            f.set("tick",num(frame.tick,0)); f.set("delta",Json::fromBool(frame.delta));
            f.set("bytes",num(frame.bytes.size(),0)); frames.push(f);
        }
        size_t events=0, dropped=0;
        for (const auto& e : run.journal()) {
            if (e.kind=="event" && ++events>512) { ++dropped; continue; }
            Json j=Json::object();
            std::string text=e.text;
            if (e.kind=="event") {
                const std::string label=simEventName(uint16_t(std::stoul(text)));
                if (!label.empty()) text=label;
            }
            j.set("kind",str(e.kind)); j.set("tick",num(e.tick,0));
            j.set("text",str(text)); j.set("bookmark",Json::fromBool(e.bookmark));
            journal.push(j);
        }
        if (auto diff=runs.front().firstDifference(run)) row.set("difference",num(*diff,0));
        if (runs.size()-1==selected) out.set("restored",str(std::to_string(run.at(cursor)->checksum())));
        row.set("name",str(name)); row.set("checksums",sums); row.set("journal",journal);
        row.set("dropped",num(dropped,0)); row.set("frames",frames); row.set("bytes",num(run.retainedBytes(),0));
        rows.push(row);
    }
    const auto digest=std::to_string(hash.value());
    if (p.has("expected") && p.getStr("expected")!=digest)
        throw std::runtime_error("Report differs from current map, rules, inputs or replay");
    out.set("digest",str(digest)); out.set("branches",rows);
    out.set("rate",num(runs.front().recording().tickRate,0));
    out.set("branch",num(selected,0)); out.set("tick",num(cursor,0));
    return out;
}
