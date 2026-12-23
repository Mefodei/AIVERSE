#include "Lab.h"
#include <aiverselib/mechanics/Parallax.h>

namespace lab {
namespace {
using namespace lib::mechanics;
struct Gap {
    world::SpatialWorld space{};
    nav::NavLink route{19};
    bool denied = false;
    bool spans() const {
        return route.enabled && route.from.x <= -2_fx && route.to.x >= 2_fx &&
               route.from.z == 8_fx && route.to.z == 8_fx;
    }
};
void setup(Simulation& sim) {
    auto& w = sim.world();
    const auto plank = w.create();
    auto& gap = w.add<Gap>(plank);
    auto& prop = w.add<CarryableDef>(plank);
    prop.id = 1;
    prop.collider = 11;
    prop.half = {1_fx, Real::fromRatio(1,4), Real::fromRatio(1,2)};
    const auto& pose = w.add<CarryObjectPose>(plank, CarryObjectPose{1, {{}, prop.half.y, 4_fx}});
    gap.route.enabled = false;
    gap.route.bidirectional = true;
    gap.space.add({prop.collider, physBox(pose.position, prop.half)});
    gap.space.add({2, {{-1_fx,-1_fx,3_fx},{1_fx,{},5_fx}}});
    const Real half = Real::fromRatio(1,2);
    gap.space.add({3, {{-half,-2_fx,7_fx},{half,{},9_fx}}});
    gap.space.add({4, {{-4_fx,-2_fx,7_fx},{-2_fx,1_fx,9_fx}}});
    gap.space.add({5, {{2_fx,-2_fx,7_fx},{4_fx,1_fx,9_fx}}});
    sim.setCommandAccess(SystemAccess::named("lab.plank")
        .write<Gap, CarryableDef, CarryObjectPose>().hasOrderedEffects());
}
void act(Simulation& sim, int action) {
    auto& w = sim.world();
    w.eachExisting<Gap>([&](Entity id, Gap& gap) {
        const auto* prop = w.tryGetConst<CarryableDef>(id);
        const auto* pose = w.tryGetConst<CarryObjectPose>(id);
        if (!prop || !pose) return;
        const Real depth = action ? 4_fx : 8_fx;
        if (pose->position.z == depth) return;
        ParallaxView from, to;
        from.eye.y = pose->position.y;
        to.eye.y = depth / 16_fx;
        const auto gen = gap.space.colliderGeneration(prop->collider);
        const auto review = checkParallaxPlacement(gap.space, gen, *prop, *pose, from, to, depth);
        if (!review.placement) {
            gap.denied = true;
            return;
        }
        const ParallaxRequest request{id, gen, review.support, review.supportGeneration, depth};
        const auto placed = confirmParallaxPlacement(w, gap.space, request, from, to, {},
            ParallaxMass::KeepDensity, gap.route, [](const World& world, Entity e) {
                return world.has<Gap>(e) && world.has<CarryObjectPose>(e);
            });
        gap.denied = !placed.placement;
    });
}
std::string status(const World& world, bool ru) {
    Text text{"Доска на ближней опоре. Прохода нет", "Board on near stand. Gap open"};
    world.eachExistingConst<Gap>([&](Entity, const Gap& gap) {
        if (gap.denied) text = {"Нельзя поставить доску", "Placement refused"};
        else if (gap.spans()) text = {"Доска стала вдвое длиннее. Мост готов", "Twice the length. Bridge complete"};
    });
    return text.get(ru);
}
void draw(const World& world, Set& s) {
    world.eachExistingConst<Gap>([&](Entity id, const Gap& gap) {
        const auto& prop = *world.tryGetConst<CarryableDef>(id);
        const auto& pose = *world.tryGetConst<CarryObjectPose>(id);
        const bool ready = gap.spans();
        const Paint light{ready ? mint : amber, .6f};
        // The world of the mechanic: the eye at depth 0, the near stand at 4 m, the gap at 8 m.
        const auto at = [](float x, float y, float depth) { return float3{x, y + 1.2f, 4.2f - depth}; };
        for (float a : {0.f, 2.1f, 4.2f}) s.rod(at(0, -.15f, 0), {.5f * std::sin(a), 0, 4.2f + .5f * std::cos(a)}, .04f, ink);
        s.box(at(0, 0, -.1f), {.5f, .36f, .55f}, {ink, 0, 1, .6f}, 0, .06f);
        s.rod(at(0, 0, .15f), at(0, 0, .36f), .13f, {steel, 0, 1, .9f});
        s.ball(at(0, 0, .34f), .1f, {blue, .6f});
        // The near stand.
        s.box({0, .55f, .2f}, {2.2f, 1.1f, 1.7f}, slate, 0, .08f);
        s.box({0, 1.13f, .2f}, {2.4f, .12f, 1.9f}, steel);
        // Two ledges over a pit and a pillar in the middle.
        for (float side : {-1.f, 1.f}) {
            s.box({side * 3.6f, 1.1f, -3.8f}, {3.2f, 2.2f, 2.2f}, slate, 0, .08f);
            s.box({side * 3.6f, 2.21f, -3.8f}, {3.3f, .06f, 2.3f}, {blue, .08f});
            s.rod({side * 4.8f, 2.2f, -4.6f}, {side * 4.8f, 3.3f, -4.6f}, .06f, ink);
            s.ball({side * 4.8f, 3.4f, -4.6f}, .18f, light);
        }
        s.box({0, .04f, -3.8f}, {3.9f, .06f, 2.2f}, {0x1d2733, 0, 1, .6f});
        s.box({0, .6f, -3.8f}, {1.f, 1.2f, 1.6f}, stone);
        // Sight lines through the ends of the board: the same angle at both depths.
        const float half = num(prop.half.x), y = num(pose.position.y), depth = num(pose.position.z), thick = num(prop.half.y);
        const bool far = depth > 6;
        const float lift = far ? 1.04f : 0; // ledges stand on the ground of the place, so the view is raised with them
        for (float side : {-1.f, 1.f}) for (int i = 0; i < 16; ++i) {
            const float a = .4f + float(i) * .5f;
            const auto on = [&](float d) { return at(side * d * .25f, y * d / depth + lift * d / 8, d); };
            s.rod(on(a), on(a + .25f), .014f, {amber, .8f, .8f});
        }
        const float3 board = at(0, y + lift, depth);
        const float k = thick / .25f; // the board grows with the distance
        s.bar(board, {half * 2, thick * 2, num(prop.half.z) * 2}, {gold, .04f});
        for (int i = 1; i < 5; ++i) s.bar({board.x - half + half * .4f * float(i), board.y, board.z}, {.03f * k, thick * 2 + .012f, num(prop.half.z) * 2 + .012f}, wood);
        for (float side : {-1.f, 1.f}) s.bar({board.x + side * half * .93f, board.y, board.z}, {.07f * k, thick * 2 + .02f, num(prop.half.z) * 2 + .02f}, ink);
        // Weights beside the stand show the mass at constant density.
        const int kilos = std::max(1, int(prop.mass.toInt()));
        for (int i = 0; i < std::min(kilos, 16); ++i)
            s.rod({2.4f + .5f * float(i % 4), .28f * float(i / 4), 2.2f}, {2.4f + .5f * float(i % 4), .28f * float(i / 4) + .25f, 2.2f}, .2f, {i < 1 ? amber : steel, 0, 1, .7f});
    });
}
} // namespace
const Exhibit parallax{"parallax", {"Мост в перспективе","Perspective bridge"},
    {"Перенесите доску вдвое дальше. Сохраните видимый размер и сравните массу.",
     "Move the board twice as far. Keep its apparent size and compare mass."},
    {"Положить дальше","Place farther"},{"Вернуть ближе","Bring closer"},setup,act,status,draw};
} // namespace lab
