// LivePatch Stage 36: mobile hot relaunch and preview parity, in one process.
// The "old build" runs the generated pulse module v1 and records a preview trace of the data equivalent of the edit
// (native:pulse with amount doubled) from the paused snapshot; the trace leaves no trace in the state or the log.
// It writes a relaunch bundle. The "rebuilt build" links module v2 (the C++ form of the edit: twice the amount per
// pulse), restores the bundle through Simulation::deserialize at the same tick and compares the same ticks.
#include "engine/agent_bridge/ProposalAuth.h"
#include "engine/livepatch/NativeParity.h"
#include "engine/livepatch/Relaunch.h"
#include "engine/data/JsonCompose.h"
#include <iostream>
#include <memory>
#include <string>

std::unique_ptr<aiverse::game::NativeModule> createPulseModule();
std::unique_ptr<aiverse::game::NativeModule> createPulseModuleV2();

using namespace aiverse;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::cerr << "FAIL: " << what << '\n'; ++failures; }
}
const std::string kPatch(32, 'c'), kBuild(40, 'a'), kProject(64, 'b');
}

int main() {
    const std::string base = std::string(AIVERSE_TEMPLATES_DIR) + "/mushrooms/";
    Json rules, map;
    try {
        rules = readComposedJson(base + "rules.json", fileReader());
        map = Json::parseFile(base + "maps/duel.json");
    } catch (const std::exception& ex) {
        std::cerr << "FAIL: template game not available: " << ex.what() << '\n';
        return 1;
    }
    Json modules = Json::array();
    modules.push(Json::parse(R"({"id":"pulse","config":{"period":10,"amount":2,"unit":"mushroom"}})"));
    rules.set("nativeModules", std::move(modules));
    auto make = [&](game::NativeFactory factory) {
        const std::vector<game::NativeDefinition> defs{{"pulse", 1, factory}};
        auto sim = std::make_unique<Simulation>(SimConfig{5, 20, 0, true}, std::make_unique<game::GameCore>(defs));
        sim->setup(rules, map);
        return sim;
    };

    // ---- old build: v1, paused at tick 25.
    auto a = make(&createPulseModule);
    for (int i = 0; i < 25; ++i) a->step();
    const uint64_t c0 = a->checksum(), s0 = a->stateChecksum();
    const auto log0 = a->executedCommands().size();
    (void)s0;

    std::string why;
    const std::string preview = R"({"period":10,"amount":4,"unit":"mushroom"})";
    auto probes = livepatch::nativeStateProbes(*a, "pulse");
    check(!probes.empty() && probes.size() <= livepatch::kParityMaxProbes, "native state probes for pulse");
    auto trace = livepatch::recordParityTrace(*a, 30, probes, livepatch::previewReload("native:pulse", preview), &why);
    check(trace.has_value(), "preview trace recorded");
    check(a->checksum() == c0 && a->tick() == 25 && a->executedCommands().size() == log0 &&
          !a->liveDataChanged("native:pulse"), "preview trace is never persisted (state, tick and log restored)");
    check(!livepatch::recordParityTrace(*a, 5, probes, livepatch::previewReload("native:pulse", R"({"period":0})"), &why) &&
          a->checksum() == c0, "refused preview leaves the snapshot");
    check(!livepatch::recordParityTrace(*a, 0, probes, nullptr) &&
          !livepatch::recordParityTrace(*a, livepatch::kParityMaxTicks + 1, probes, nullptr), "tick bounds");
    if (!trace) return 1;
    trace->target = "native:pulse";
    trace->payloadSha256 = std::string(64, 'd');

    // ---- relaunch bundle.
    livepatch::RelaunchBundle bundle{kPatch, kBuild, kProject, a->tick(), c0, a->stateChecksum(), a->serialize(), trace};
    check(livepatch::relaunchSnapshotPortable(*a), "plain snapshot is portable");
    auto bytes = livepatch::encodeRelaunch(bundle, &why);
    check(bytes.has_value(), "bundle encodes");
    if (!bytes) return 1;
    auto decoded = livepatch::decodeRelaunch(*bytes, &why);
    check(decoded && decoded->save == bundle.save && decoded->tick == 25 && decoded->checksum == c0 &&
          decoded->preview && decoded->preview->state == trace->state && decoded->preview->values == trace->values &&
          decoded->preview->probes == trace->probes, "bundle round trip");
    {
        auto tampered = *bytes; tampered.back() ^= 1;
        check(!livepatch::decodeRelaunch(tampered), "tampered save refused");
        auto magic = *bytes; magic[0] = 'X';
        check(!livepatch::decodeRelaunch(magic), "wrong magic refused");
        check(!livepatch::decodeRelaunch(bytes->substr(0, bytes->size() - 1)), "truncated bundle refused");
        auto other = bundle; other.preview->tick = 24;
        check(!livepatch::encodeRelaunch(other), "preview from another tick refused");
        other = bundle; other.buildSha = "nothex";
        check(!livepatch::encodeRelaunch(other), "invalid identity refused");
    }

    // ---- rebuilt build: v2 compiled in, restored at the same tick.
    auto b = make(&createPulseModuleV2);
    check(b->deserialize(decoded->save, &why), "rebuilt build loads the snapshot");
    check(livepatch::relaunchRestored(*b, *decoded, &why), "same tick and state hash after restore");
    const uint64_t cb = b->checksum();
    const Json report = livepatch::relaunchParity(*b, *decoded, livepatch::nativeStateProbes(*b, "pulse"), &why);
    check(report.getBool("restored") && report.getBool("comparable"), "parity comparable");
    check(b->checksum() == cb && b->tick() == 25, "rebuilt build stays paused at the restored tick");
    bool pulseEqual = false, amountDiffers = false;
    for (const auto& p : report["equalProbes"].items()) if (p.str() == "native:pulse/pulse") pulseEqual = true;
    for (const auto& d : report["differences"].items())
        if (d.getStr("probe") == "native:pulse/cfg.amount" && d.getInt("preview") == q16(Real::fromInt(4)) &&
            d.getInt("build") == q16(Real::fromInt(2))) amountDiffers = true;
    check(pulseEqual, "C++ pulse logic equals the data preview over 30 ticks");
    check(amountDiffers && report["differences"].size() == 1, "only the preview parameter differs");
    check(!report.getBool("equal") && !report.getBool("stateEqual"), "report is honest: state hash differs by the preview config");

    // ---- same code, no preview: full parity.
    auto plain = livepatch::recordParityTrace(*a, 30, probes, nullptr, &why);
    check(plain.has_value(), "no-preview trace");
    if (plain) {
        auto same = bundle; same.preview = *plain;
        auto c = make(&createPulseModule);
        check(c->deserialize(same.save, &why), "same build loads the snapshot");
        const Json r2 = livepatch::relaunchParity(*c, same, livepatch::nativeStateProbes(*c, "pulse"));
        check(r2.getBool("equal") && r2.getBool("stateEqual"), "same code from the same snapshot is in parity");
        // A different build without the preview: v2 diverges from v1 at the first pulse (tick 30).
        auto d = make(&createPulseModuleV2);
        check(d->deserialize(same.save, &why), "rebuilt build loads the snapshot again");
        const Json r3 = livepatch::relaunchParity(*d, same, livepatch::nativeStateProbes(*d, "pulse"));
        check(!r3.getBool("equal") && r3["firstStateDivergence"].integer(0) > 25 &&
              r3["firstStateDivergence"].integer(0) <= 36, "changed logic diverges at its first pulse");
    }
    {
        auto none = bundle; none.preview.reset();
        auto e = make(&createPulseModuleV2);
        check(e->deserialize(none.save, &why), "load without preview");
        const Json r4 = livepatch::relaunchParity(*e, none, {});
        check(r4.getBool("restored") && !r4.getBool("comparable"), "no preview trace: restored but not comparable");
    }

    // ---- a snapshot with a desktop code swap is not portable until it is swapped back to static.
    {
        auto& core = a->module().as<game::GameCore>();
        const std::string hash(64, 'e');
        check(core.native().offerCode("pulse", hash, std::shared_ptr<game::NativeModule>(createPulseModuleV2()), &why),
              "v2 offered as a code version");
        check(a->applyLiveData("code:pulse", R"({"code":")" + hash + R"("})", &why) == LiveEditResult::Ok, "swap");
        check(!livepatch::relaunchSnapshotPortable(*a, &why), "swapped snapshot refused");
        check(a->applyLiveData("code:pulse", R"({"code":"static"})", &why) == LiveEditResult::Ok &&
              livepatch::relaunchSnapshotPortable(*a), "swapped back to static: portable");
    }

    // ---- owner options travel with the proposal and are covered by its MAC.
    {
        using namespace agent_bridge;
        const std::string payload = R"({"period":10,"amount":4})";
        const auto hash = pack::sha256(payload.data(), payload.size());
        const livepatch::Scope scope{kBuild, kProject, std::string(32, '5'), 7};
        AuthenticatedProposal p{{scope, kPatch, pack::toHex(hash.data(), hash.size()), 0, 25, livepatch::Kind::Logic,
                                 "native:pulse"}, std::string(32, '1'), {}, 0,
                                std::vector<std::uint8_t>(payload.begin(), payload.end()), {"preview", "relaunch"}};
        const std::string token(64, 'f');
        const auto now = std::uint64_t(std::time(nullptr));
        p.expires = now + 90;
        const auto message = proposalAuthMessage(p);
        check(message.size() > 25 && message.substr(message.size() - 25) == "\noptions:preview,relaunch",
              "options are the MAC's last line (same text as tools/agent_bridge/store.py)");
        const auto mac = meta::enc::hmacSha256(token, message);
        p.mac = pack::toHex(mac.data(), mac.size());
        check(verifyProposal(p, token, now), "proposal with options verifies");
        auto t = p; t.options = {"preview"};
        check(!verifyProposal(t, token, now), "removing an option breaks the MAC");
        t = p; t.options = {"relaunch", "preview"};
        check(!verifyProposal(t, token, now), "non-canonical options refused");
        t = p; t.envelope.kind = livepatch::Kind::Material;
        check(!verifyProposal(t, token, now), "options only on Logic proposals");
        t = p; t.options.clear();
        check(proposalAuthMessage(t).find("options") == std::string::npos, "no options: Stage 1-35 message unchanged");
    }

    if (failures) { std::cerr << failures << " failure(s)\n"; return 1; }
    std::cout << "livepatch_relaunch: all checks passed\n";
    return 0;
}
