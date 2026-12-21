#include <aiverselib/mechanics/portals-rewind/Fold.h>
#include "tests/AlwaysCheck.h"
#include <iostream>
#include <limits>

using namespace aiverse;
using namespace aiverse::lib::mechanics;

namespace {
void movement() {
    Portal a, b;
    a.id = b.link = 3;
    a.link = b.id = 8;
    b.center = {10_fx, {}, {}};
    b.normal = {1_fx, {}, {}};
    b.up = {{}, {}, 1_fx};
    PortalSet set{{a.id, a}, {b.id, b}};
    const FoldSegment segment{{{}, {}, 1_fx}, {{}, {}, -2_fx}};
    FoldBudget rayBudget, actorBudget, shotBudget;
    const auto ray = foldRay(set, 3, segment, 10, rayBudget);
    AIVERSE_TEST_CHECK(ray && ray->start.x == 10_fx && ray->end.x == 12_fx);
    AIVERSE_TEST_CHECK((ray->end - ray->start).length() == 2_fx);
    PortalBody actor{1, segment.end, {{}, {}, -6_fx}, {{}, {}, -1_fx}};
    Vec3 up{{}, 1_fx, {}};

    nav::NavLinkSet links{{42, nav::NavLink{42}}};
    auto& gate = links.at(42);
    auto route = [&] {
        return nav::planWithLinks(links, a.center, b.center, [](Vec3 u, Vec3 v) -> std::optional<Real> {
            if (u == v) return Real{};
            return {};
        });
    };
    Real loadedThrough = 12_fx;
    const auto resident = [&](Vec3 p) { return p.x <= loadedThrough; };
    const auto visible = [&] { return visibleFoldPoint(set, 3, gate, {}, resident); };
    AIVERSE_TEST_CHECK(refreshFoldLink(set, 3, gate, resident) && route() && visible());
    FoldRequest request{1, 3, actor.id, 10, actorBudget, segment};
    auto traveller = actor;
    auto vertical = up;
    FoldBudget traversals;
    auto apply = [&](uint64_t revision) {
        return confirmFoldBody(set, 3, gate, resident, revision, request, 10,
                               segment.start, traveller, vertical, {}, traversals);
    };
    loadedThrough = 9_fx;
    AIVERSE_TEST_CHECK(!apply(1) && !gate.enabled && !route() && !visible());
    loadedThrough = 10_fx;
    AIVERSE_TEST_CHECK(!apply(2) && gate.enabled && route());
    request.revision = 2;
    AIVERSE_TEST_CHECK(!apply(2)); // centre loaded but endpoint outside the resident area
    set.at(8).open = false;
    AIVERSE_TEST_CHECK(!apply(3) && !gate.enabled && !route() && !visible());
    set.at(8).open = true;
    loadedThrough = 12_fx;
    AIVERSE_TEST_CHECK(!apply(4) && traveller.position == actor.position && vertical == up);
    AIVERSE_TEST_CHECK(traveller.velocity == actor.velocity && traversals.used == 0);
    request.revision = 4;
    AIVERSE_TEST_CHECK(apply(4) && gate.enabled && route() && visible() && traveller.position == ray->end);
    AIVERSE_TEST_CHECK(!apply(4) && traversals.used == 1);

    const auto body = foldBody(set, 3, segment.start, actor, up, Real::fromRatio(1, 4), 10, actorBudget);
    AIVERSE_TEST_CHECK(body && actor.velocity.x == 6_fx && actor.facing.x == 1_fx && up.z == 1_fx);
    AIVERSE_TEST_CHECK(policyBounded(actor.position - ray->end, Real{}));
    std::cout << "FOLD endpoint residency, visibility, navigation, stale revision and crossing passed\n";
    ProjectileState projectile{segment.end, {{}, {}, -6_fx}, 12, 1, true};
    const auto shot = foldProjectile(set, 3, segment.start, projectile, {}, 10, shotBudget);
    AIVERSE_TEST_CHECK(shot && policyBounded(projectile.position - actor.position, Real{}));
    AIVERSE_TEST_CHECK(projectile.velocity.x == 6_fx && projectile.age == 12 && projectile.bounces == 1);
    // Compare the body endpoint against the ordinary portal owner away from its anti-sticking skin.
    PortalCooldowns cooldown;
    PortalBody previous{1, segment.start}, incoming{1, segment.end, {{}, {}, -6_fx}, {{}, {}, -1_fx}};
    const auto crossed = crossPortals(set, cooldown, 10, std::span(&previous, 1), std::span(&incoming, 1));
    AIVERSE_TEST_CHECK(crossed && crossed->size() == 1);
    AIVERSE_TEST_CHECK(policyBounded(crossed->front().position - actor.position, Real{}));
    AIVERSE_TEST_CHECK(policyBounded(crossed->front().velocity - actor.velocity, Real{}));

    projectile.position = segment.end;
    const auto saved = save(projectile);
    ProjectileConfig wide;
    wide.radius = 2_fx;
    AIVERSE_TEST_CHECK(!foldProjectile(set, 3, segment.start, projectile, wide, 10, shotBudget));
    AIVERSE_TEST_CHECK(save(projectile) == saved && shotBudget.used == 1);
    set.at(8).open = false;
    AIVERSE_TEST_CHECK(!foldRay(set, 3, segment, 10, rayBudget) && rayBudget.used == 1);
    set.at(8).open = true;
    AIVERSE_TEST_CHECK(!foldRay(set, 3, {segment.end, segment.start}, 10, rayBudget));
    AIVERSE_TEST_CHECK(!foldRay(set, 3, segment, 9, rayBudget));

    const auto angle = Real::fromRatio(1, 8);
    set.at(8).normal = {fxSinTurns(angle), {}, fxCosTurns(angle)};
    set.at(8).up = {{}, 1_fx, {}};
    auto diagonal = incoming;
    Vec3 diagonalUp{{}, 1_fx, {}};
    AIVERSE_TEST_CHECK(foldBody(set, 3, segment.start, diagonal, diagonalUp, {}, 11, actorBudget));
    AIVERSE_TEST_CHECK(fxAbs(diagonal.velocity.length() - 6_fx) <= fold::tolerance);
    AIVERSE_TEST_CHECK(fxAbs(diagonal.facing.lengthSq() - 1_fx) <= fold::tolerance);
    AIVERSE_TEST_CHECK(fxAbs(diagonal.facing.dot(diagonalUp)) <= fold::tolerance);

    // A +Z entry at z=0 and -Z exit at z=2 send the remaining ray
    // through the entry again. No additional device input or elapsed ticks.
    set.at(8).center = {{}, {}, 2_fx};
    set.at(8).normal = {{}, {}, -1_fx};
    set.at(8).up = {{}, 1_fx, {}};
    FoldSegment loop{segment.start, {{}, {}, -32_fx}};
    FoldBudget limit;
    for (unsigned i = 0; i != FoldBudget::limit; ++i) {
        const auto next = foldRay(set, 3, loop, 20, limit);
        AIVERSE_TEST_CHECK(next && next->end.z > loop.end.z && limit.used == i + 1);
        loop = *next;
    }
    AIVERSE_TEST_CHECK(!foldRay(set, 3, loop, 20, limit));
    AIVERSE_TEST_CHECK(limit.used == FoldBudget::limit && limit.tick == 20);
    AIVERSE_TEST_CHECK(foldRay(set, 3, loop, 21, limit) && limit.used == 1);
    std::cout << "FOLD ray, body orientation, projectile, cycle budget and shared portal parity passed\n";
}
} // namespace

int main() {
    movement();

    Portal a, b;
    a.id = b.link = 3;
    a.link = b.id = 8;
    a.center = {5_fx, 1_fx, 2_fx};
    b.center = {14_fx, 0_fx, 8_fx};
    b.normal = {1_fx, {}, {}};
    PortalSet portals{{a.id, a}, {b.id, b}};
    const Vec3 point{Real::fromRatio(1, 2), 1_fx, {}};
    auto mapped = mapFoldPoint(portals, 3, point);
    AIVERSE_TEST_CHECK(mapped && mapped->surface == 8);
    AIVERSE_TEST_CHECK(mapped->world.x == 14_fx && mapped->world.y == 1_fx);
    AIVERSE_TEST_CHECK(mapped->world.z == Real::fromRatio(17, 2));
    AIVERSE_TEST_CHECK(mapped->local.x == -point.x && mapped->local.y == point.y);
    auto verify = [&](Vec3 local) {
        const auto out = mapFoldPoint(portals, 3, local);
        AIVERSE_TEST_CHECK(out);
        const auto back = mapFoldPoint(portals, out->surface, out->local);
        AIVERSE_TEST_CHECK(back && back->surface == 3);
        AIVERSE_TEST_CHECK(policyBounded(back->local - local, Real{}));
        AIVERSE_TEST_CHECK(policyBounded(back->world - (a.center + fromPortalLocal(a, local)), Real{}));
        const auto crossing = portalTransformPoint(a, portals.at(8), back->world);
        AIVERSE_TEST_CHECK(policyBounded(out->world - crossing, fold::tolerance));
    };
    verify({});
    verify({-a.halfWidth, a.halfHeight, {}});
    verify(point);
    const auto eighth = Real::fromRatio(1, 8);
    portals.at(8).normal = {fxSinTurns(eighth), {}, fxCosTurns(eighth)};
    verify(point);
    portals.at(8) = b;
    AIVERSE_TEST_CHECK(!mapFoldPoint(portals, 9, point));
    AIVERSE_TEST_CHECK(!mapFoldPoint(portals, 3, {2_fx, {}, {}}));
    AIVERSE_TEST_CHECK(!mapFoldPoint(portals, 3, {{}, {}, 1_fx}));
    auto reject = [&](Portal invalid) {
        portals.at(8) = invalid;
        AIVERSE_TEST_CHECK(!mapFoldPoint(portals, 3, point));
        AIVERSE_TEST_CHECK(!mapFoldPoint(portals, 8, {}));
        portals.at(8) = b;
    };
    Portal bad = b;
    bad.link = 9; reject(bad);
    bad = b; bad.id = 1; reject(bad);
    bad = b; bad.up = bad.normal; reject(bad);
    bad = b; bad.normal = {}; reject(bad);
    bad = b; bad.halfWidth = {}; reject(bad);
    bad = b; bad.halfHeight = 1_fx; reject(bad);
    bad = b; bad.speedScale = 2_fx; reject(bad);
    bad = b; bad.open = false; reject(bad);
    bad = b; bad.center = a.center; reject(bad);
    bad = b; bad.center.y = kPolicyCoordLimit; reject(bad);
#if AIVERSE_NUMERIC_FLOAT
    bad = b; bad.normal.y = Real::fromDouble(std::numeric_limits<double>::quiet_NaN()); reject(bad);
#endif
    portals.erase(8);
    AIVERSE_TEST_CHECK(!mapFoldPoint(portals, 3, point));
    std::cout << "FOLD local and world round trips, corners, missing, closed and degenerate seams passed\n";
}
