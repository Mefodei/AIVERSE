// terrain.groundCover (engine/view/game/GameGroundCover.h): parsing and the deterministic per-cell placement.
#include "engine/view/game/GameGroundCoverConfig.h"
#include "tests/TestCheck.h"
#include <cmath>
#include <vector>

using namespace aiverse;
using namespace aiverse::game;

int main() {
    std::vector<std::string> warnings;
    const Json j = Json::parse(R"({"radius": 24, "chunk": 4, "seed": 7, "bogus": 1,
        "kinds": [{"id": "fern", "model": ["a.glb", "b.glb"], "perCell": {"moss": 0.25, "soil": 2.5}, "scale": [0.5, 2], "maxSlope": 0.4, "sink": 0.02},
                  {"id": "nothing", "perCell": {"moss": 1}},
                  {"id": "nolayers", "model": "c.glb"}]})");
    const GroundCoverConfig c = parseGroundCover(j, &warnings);
    AIVERSE_TEST_CHECK(c.radius == 24 && c.chunk == 4 && c.seed == 7);
    AIVERSE_TEST_CHECK(c.kinds.size() == 1);                 // the kinds without a model / layers are dropped ...
    AIVERSE_TEST_CHECK(warnings.size() == 3);                // ... with a warning each, plus the unknown key
    const auto& k = c.kinds[0];
    AIVERSE_TEST_CHECK(k.models.size() == 2 && k.layerIds.size() == 2 && k.perCell[1] == 2.5f);
    AIVERSE_TEST_CHECK(k.scaleMin == 0.5f && k.scaleMax == 2.f && std::fabs(k.maxSlope - 0.4f) < 1e-6f);

    // Same cell -> same placements; the expected count holds on average; everything inside the cell and the ranges.
    std::vector<GroundCoverPlacement> a, b;
    groundCoverCell(c, 0, 2.5f, 13, -4, a);
    groundCoverCell(c, 0, 2.5f, 13, -4, b);
    AIVERSE_TEST_CHECK(a.size() == b.size() && (a.size() == 2 || a.size() == 3));
    for (size_t i = 0; i < a.size(); ++i)
        AIVERSE_TEST_CHECK(a[i].x == b[i].x && a[i].z == b[i].z && a[i].yaw == b[i].yaw && a[i].model == b[i].model);
    size_t total = 0;
    for (int z = 0; z < 100; ++z)
        for (int x = 0; x < 100; ++x) {
            std::vector<GroundCoverPlacement> p;
            groundCoverCell(c, 0, 0.25f, x, z, p);
            total += p.size();
            for (const auto& g : p)
                AIVERSE_TEST_CHECK(g.x >= 0 && g.x < 1 && g.z >= 0 && g.z < 1 && g.scale >= 0.5f && g.scale <= 2.f && g.model >= 0 && g.model < 2);
        }
    AIVERSE_TEST_CHECK(total > 2300 && total < 2700);        // 10 000 cells x 0.25
    std::vector<GroundCoverPlacement> none;
    groundCoverCell(c, 0, 0.f, 1, 1, none);
    groundCoverCell(c, 5, 1.f, 1, 1, none);                  // unknown kind
    AIVERSE_TEST_CHECK(none.empty());
    return 0;
}
