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
void draw(const World& world, Canvas& c) {
    world.eachExistingConst<Courier>([&](Entity, const Courier& actor) {
        const auto& hall = *world.tryGetConst<Hall>(actor.hall);
        const auto seam = hall.link.from.x < 5_fx ? 1 : 2;
        const bool open = visibleFoldPoint(hall.seams, seam, hall.link, {},
            [&](Vec3 p) { return hall.resident(p); }).has_value();
        const bool inB = actor.body.position.x > 5_fx;
        const uint32_t light = open ? mint : coral;
        for (int i=0; i<2; ++i) {
            const float x = 33+390*i;
            const auto trim = i ? violet : blue;
            c.box(x+6,76,335,284,0x071120,22);
            c.box(x,68,335,284,0x293d5d,22);
            c.box(x+7,75,321,270,i ? 0x221f41 : 0x112a40,17);
            for (float j : {60.f,120.f,180.f,240.f}) {
                c.line(x+10,75+j,x+325,75+j,0x30405a,2);
                c.line(x+j+16,78,x+j+16,340,0x30405a,2);
            }
            c.label(x+167,35,i ? c.tr("Зал Б","Hall B") : c.tr("Зал А","Hall A"),trim,28);
            for (float dx : {20.f,283.f}) {
                for (float y : {87.f,300.f}) {
                    c.box(x+dx,y+4,32,32,ink,6);
                    c.box(x+dx,y,32,32,0x4c6383,6);
                    c.disc(x+dx+16,y+16,6,trim);
                }
            }
        }
        for (int i=0; i<2; ++i) {
            auto bar = [&](float offset, float length, float thickness, uint32_t color) {
                if (i) c.box(471-thickness/2,210+offset,thickness,length,color,5);
                else c.box(200+offset,116-thickness/2,length,thickness,color,5);
            };
            bar(-76,152,34,ink);
            bar(-71,142,24,open ? (i ? 0x695a9a : 0x225f86) : 0x783c4a);
            bar(-67,134,9,light);
            for (int j=-3;j<=3;++j) bar(j*20-2,4,13,white);
        }
        for (int i=0;i<6;++i) {
            c.box(197,152+i*24,6,12,steel,3);
            c.box(503+i*28,207,12,6,steel,3);
        }
        const float f = 1.f-float(actor.arrival)/20.f;
        const float x = inB ? 471+151*f : 200;
        const float y = inB ? 210 : 116+157*f;
        c.disc(x+5,y+7,30,ink);
        c.ring(x,y,36,light,4);
        c.disc(x,y,28,amber);
        c.disc(x-6,y-9,11,0xffdb94);
        const float dx = float(actor.body.facing.x.toDouble()), dy = float(actor.body.facing.z.toDouble());
        for (float sign : {-1.f,1.f})
            c.line(x+15*dx,y+15*dy,x-9*dx+sign*11*dy,y-9*dy-sign*11*dx,ink,6);
        c.label(400,378,open ? c.tr("Поворот на 90°","90° turn") : c.tr("Переход закрыт","Gate closed"),light,24);
    });
}
} // namespace
const Exhibit fold{"fold", {"Складка пространства","Folded space"},
    {"Пройдите через шов. Отключите зал Б и попробуйте пройти снова.",
     "Cross the seam. Switch hall B off and try again."},
    {"Пройти через шов","Cross seam"},{"Вкл. / выкл. зал Б","Toggle hall B"},setup,act,status,draw};
} // namespace lab
