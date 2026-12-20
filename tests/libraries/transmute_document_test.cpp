#include "engine/mechanics/TransmuteDocument.h"
#include "tests/AlwaysCheck.h"
#include <limits>

using namespace aiverse;
using namespace aiverse::lib::mechanics::transmute;

int main() {
    BodyConfig cfg;
    AIVERSE_TEST_CHECK(readBodyConfig(Json::parse(R"({"massKg":9,"send":true,"restitution":0.625})"), cfg));
    AIVERSE_TEST_CHECK(cfg.massKg == 9 && cfg.restitution == .625 && cfg.send && !cfg.receive && !cfg.allowCopy);
    const auto original = cfg;
    for (const char* json : {"null", "[]", R"({"massKg":0})", R"({"massKg":10001})",
        R"({"maxMassKg":8,"receive":true})", R"({"restitution":1.2})", R"({"minRestitution":0.75})",
        R"({"credits":-1})", R"({"maxDurationTicks":4294967296})", R"({"cost":2.5})",
        R"({"massKg":2e3})", R"({"massKg":1.2.3})", R"({"massKg":"10"})", R"({"send":1})", R"({"enabled":true})", R"({"minMassKg":10,"maxMassKg":1})"}) {
        AIVERSE_TEST_CHECK(!patchBodyConfig(Json::parse(json), cfg));
        AIVERSE_TEST_CHECK(cfg == original);
    }
    AIVERSE_TEST_CHECK(patchBodyConfig(Json::parse(R"({"massKg":2,"maxMassKg":3,"receive":true,"cost":1,"credits":4294967295,"maxDurationTicks":3})"), cfg));
    AIVERSE_TEST_CHECK(cfg.massKg == 2 && cfg.maxMassKg == 3 && cfg.receive && cfg.send);
    AIVERSE_TEST_CHECK(cfg.credits == UINT32_MAX && cfg.cost == 1 && cfg.maxDurationTicks == 3);
    const auto copy = cfg;
    AIVERSE_TEST_CHECK(readBodyConfig(Json::parse(writeBodyConfig(cfg).dump(-1)),cfg) && cfg == copy);
    cfg.massKg = std::numeric_limits<double>::quiet_NaN();
    AIVERSE_TEST_CHECK(!validBodyConfig(cfg));
    AIVERSE_TEST_CHECK(readBodyConfig(Json::object(), cfg) && cfg == BodyConfig{});
}
