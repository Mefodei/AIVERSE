#include "Lab.h"
#include <aiverselib/mechanics/portals-rewind/Fold.h>

namespace lab {
namespace {
using namespace lib::mechanics;
struct Hall {
    PortalSet seams;
    nav::NavLink link{9};
    uint64_t revision = 1;
    bool loaded = true;
    bool resident(Vec3 p) const { return loaded || p.x < 5_fx; }
};
struct Courier {
    PortalBody body{1, {{}, {}, 2_fx}, {}, {{}, {}, -1_fx}};
    Vec3 up{{}, 1_fx, {}};
    FoldBudget budget;
    Entity hall;
    uint32_t arrival = 0;
    bool blocked = false;
};
void setup(Simulation& sim) {
    auto& w = sim.world();
    const auto scene = w.create(), actor = w.create();
    auto& hall = w.add<Hall>(scene);
    auto& a = hall.seams[1];
    auto& b = hall.seams[2];
    a.id = b.link = 1;
    b.id = a.link = 2;
    b.center = {10_fx, {}, {}};
    b.normal = {1_fx, {}, {}};
    (void)refreshFoldLink(hall.seams, 1, hall.link, [&](Vec3 p) { return hall.resident(p); });
    w.add<Courier>(actor).hall = scene;
    sim.setCommandAccess(SystemAccess::named("lab.fold").write<Courier, Hall>().hasOrderedEffects());
    sim.addSystem(SystemAccess::named("lab.arrival").write<Courier>().stage("motion"),
        [](Simulation& current) {
            current.world().eachExisting<Courier>([](Entity, Courier& c) {
                if (c.arrival) --c.arrival;
            });
        });
}
void act(Simulation& sim, int action) {
    auto& w = sim.world();
    w.eachExisting<Courier>([&](Entity, Courier& c) {
        auto& hall = w.get<Hall>(c.hall);
        const auto resident = [&](Vec3 p) { return hall.resident(p); };
        const int64_t seam = c.body.position.x < 5_fx ? 1 : 2;
        if (action) {
            hall.loaded = !hall.loaded;
            ++hall.revision;
            (void)refreshFoldLink(hall.seams, seam, hall.link, resident);
            c.blocked = false;
            return;
        }
        const Vec3 start = c.body.position;
        auto incoming = c.body;
        incoming.facing = hall.seams.at(seam).normal * -1_fx;
        incoming.velocity = incoming.facing * 6_fx;
        incoming.position = start + incoming.facing * 4_fx;
        const FoldRequest move{hall.revision, seam, incoming.id, sim.tick(), c.budget,
                               {start, incoming.position}};
        const auto path = confirmFoldBody(hall.seams, seam, hall.link, resident, hall.revision,
            move, sim.tick(), start, incoming, c.up, Real::fromRatio(1,4), c.budget);
        c.blocked = !path;
        if (path) {
            c.body = incoming;
            c.arrival = 20;
        }
    });
}
std::string status(const World& world, bool ru) {
    Text text{"Курьер у входа А", "Courier at gate A"};
    world.eachExistingConst<Courier>([&](Entity, const Courier& c) {
        const auto& hall = *world.tryGetConst<Hall>(c.hall);
        if (c.blocked) text = {"Переход отклонён. Курьер на месте", "Crossing denied. Courier stayed put"};
        else if (!hall.link.enabled) text = {"Зал Б недоступен. Проход закрыт", "Hall B unavailable. Gate closed"};
        else if (c.body.position.x > 5_fx) text = {"Зал Б. Направление изменилось на 90°", "Hall B. Heading turned 90 degrees"};
        else if (c.budget.used) text = {"Курьер вернулся в зал А", "Courier returned to hall A"};
    });
    return text.get(ru);
}
void draw(const World& world, Set& s) {
    world.eachExistingConst<Courier>([&](Entity, const Courier& actor) {
        const auto& hall = *world.tryGetConst<Hall>(actor.hall);
        const auto seam = hall.link.from.x < 5_fx ? 1 : 2;
        const bool open = visibleFoldPoint(hall.seams, seam, hall.link, {},
            [&](Vec3 p) { return hall.resident(p); }).has_value();
        const bool inB = actor.body.position.x > 5_fx;
        const Paint light{open ? mint : coral, .7f};
        // Two halls that touch only through the seam. The gate of B is turned by 90 degrees.
        const float3 gate[]{{-3.7f, 0, -2.5f}, {1.6f, 0, 0}};
        const float yaw[]{0, demo::kPi / 2};
        for (int i = 0; i < 2; ++i) {
            const float x = i ? 3.9f : -3.7f;
            const uint32_t trim = i ? violet : blue;
            const float fade = i && !hall.loaded ? .22f : 1; // an unloaded hall is only an outline
            s.box({x, .1f, 0}, {5.6f, .2f, 6.4f}, {i ? 0x4a4478u : 0x35587au, 0, fade}, 0, .06f);
            for (float dx : {-2.5f, 2.5f}) for (float z : {-2.9f, 2.9f}) {
                s.rod({x + dx, .2f, z}, {x + dx, 2.7f, z}, .2f, {stone, 0, fade});
                s.box({x + dx, 2.8f, z}, {.6f, .22f, .6f}, {trim, .1f, fade});
            }
            for (float z : {-1.6f, 0.f, 1.6f}) s.bar({x, .215f, z}, {5.2f, .03f, .05f}, {trim, .3f, fade});
            for (float dx : {-1.6f, 0.f, 1.6f}) s.bar({x + dx, .215f, 0}, {.05f, .03f, 6.f}, {trim, .3f, fade});
            const Set::Place here(s, Set::at(gate[i], yaw[i]));
            s.ring({0, 1.75f, 0}, {0, 0, 1}, 1.55f, .15f, {trim, .15f, fade, .7f});
            s.ring({0, 1.75f, 0}, {0, 0, 1}, 1.36f, .06f, {light.rgb, .8f, fade});
            s.rod({0, 1.75f, -.015f}, {0, 1.75f, .015f}, 1.34f, {open ? mint : coral, .35f, open ? .30f : .7f, .9f});
            if (open) for (int j = 0; j < 3; ++j) s.ring({0, 1.75f, .02f}, {0, 0, 1}, .15f + (float(j) + s.beat(.5f)) * .4f, .02f, {white, .8f, .5f});
        }
        // The courier leaves one gate and appears from the other, already turned.
        const float f = 1.f - float(actor.arrival) / 20.f;
        const float3 from = gate[inB ? 1 : 0], to = inB ? float3{4.4f, 0, 0} : float3{-3.7f, 0, .6f};
        const float dx = num(actor.body.facing.x), dz = num(actor.body.facing.z);
        const float3 at{from.x + (to.x - from.x) * f, .2f, from.z + (to.z - from.z) * f};
        s.robot(at, std::atan2(dx, dz), amber, actor.arrival ? float(actor.arrival) * .6f : 0, 1.05f);
        if (actor.blocked) { // refused at the seam
            s.ring({at.x, .25f, at.z}, {0, 1, 0}, .85f, .05f, {coral, .9f});
            for (float side : {-1.f, 1.f}) s.rod({at.x - .28f * side, 2.45f, at.z}, {at.x + .28f * side, 3.f, at.z}, .06f, {coral, .9f});
        }
        s.arrow({at.x + dx * .8f, .3f, at.z + dz * .8f}, {at.x + dx * 1.9f, .3f, at.z + dz * 1.9f}, .06f, {amber, .7f});
    });
}
} // namespace
const Exhibit fold{"fold", {"Складка пространства","Folded space"},
    {"Пройдите через шов. Отключите зал Б и попробуйте пройти снова.",
     "Cross the seam. Switch hall B off and try again."},
    {"Пройти через шов","Cross seam"},{"Вкл. / выкл. зал Б","Toggle hall B"},setup,act,status,draw};
} // namespace lab
