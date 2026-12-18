// Spine portraits as presentation components (ECS-only E7): SpinePlayback data stepped by free functions.
// GPU-free; links aiverse_spine only. The case itself is tests/render/spine_playback.inc.
#include "engine/core/ECS.h"
#include "engine/spine/SpineSkeleton.h"
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace aiverse;

namespace {
int g_failed = 0, g_checks = 0;
std::vector<std::pair<const char*, void (*)()>>& cases() { static std::vector<std::pair<const char*, void (*)()>> c; return c; }
struct Reg { Reg(const char* n, void (*f)()) { cases().push_back({n, f}); } };
} // namespace
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_failed; std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define TEST(name) static void name(); static Reg reg_##name(#name, name); static void name()

namespace ckit {
static std::string readText(const std::string& rel) {
    std::ifstream f(std::string(AIVERSE_SOURCE_DIR) + "/" + rel, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
static std::shared_ptr<spine::SkeletonData> mini() {
    auto atlas = std::make_shared<spine::Atlas>(spine::parseAtlas(readText("tests/data/spine/mini.atlas")));
    return spine::parseSkeleton(readText("tests/data/spine/mini.json"), atlas);
}
} // namespace ckit

#include "render/spine_playback.inc"

int main() {
    for (const auto& [name, run] : cases()) {
        std::printf("%s\n", name);
        run();
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
