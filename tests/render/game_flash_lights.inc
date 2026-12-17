#include "engine/view/game/GameFlashLights.h"
TEST(game_flash_entities_keep_order_and_lifetime) {
    game::GameFlashLights live;
    auto spawn = [&](int x, float life) {
        return live.spawn({{float(x), 2, 3}, {1, .5f, .25f}, 4, 8, 1, life, 2});
    };
    const Entity first = spawn(0, 2);
    for (int i = 1; i < 512; ++i) spawn(i, i % 3 == 0 ? 1 : 2);
    const Entity newest = spawn(512, 2);
    CHECK(live.size() == 512 && !live.alive(first) && live.alive(newest));
    CHECK(first.index == newest.index && first.gen != newest.gen);
    auto saved = live;
    int expected = 1;
    live.emit(2, [&](const render::PointLight& l) {
        if (expected % 3 == 0) ++expected;
        CHECK(l.pos.x == float(expected));
        CHECK(l.radius == 3.5f && l.intensity == 2 && l.haloAlpha == .5f && l.halo == 1.6f);
        ++expected;
    });
    CHECK(expected == 513 && live.size() == 342);
    live.emit(3, [&](const render::PointLight&) { CHECK(false); });
    CHECK(live.size() == 0 && !live.alive(newest) && saved.alive(newest));
    saved.emit(-1, [&](const render::PointLight&) { CHECK(false); });
    CHECK(saved.size() == 0 && !saved.alive(newest));
    const auto retired = spawn(1, 1);
    live.clear();
    CHECK(live.size() == 0 && !live.alive(retired));
}
