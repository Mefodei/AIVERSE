#include "Lab.h"
#include <aiverselib/mechanics/portals-rewind/ChronosEcs.h>
#include "engine/mechanics/Locomotion.h"

namespace lab {
namespace {
using namespace lib::mechanics;
constexpr uint16_t walk = 45110;
constexpr uint32_t minimumFrames = 120;
struct Runner {
    Real x{};
    MotionState motion{};
    int direction = 0;
};
struct Vault {
    Entity player{}, echo{};
    bool recording = false, waiting = false, missing = false, unlocked = false;
    uint32_t frames = 0;
};
// Recorded actions and the player's next move enter the same motor.
void dispatch(Simulation& sim, const Command& cmd) {
    if (cmd.type != walk || cmd.tick != sim.tick() || cmd.player != 1 ||
        cmd.units.size() != 1 || (cmd.param != -1 && cmd.param != 1)) return;
    auto* actor = sim.world().tryGet<Runner>(cmd.units.front());
    if (actor) actor->direction = int(cmd.param);
}
void direct(Simulation& sim, Entity who, int direction, bool record) {
    Command cmd;
    cmd.tick = sim.tick();
    cmd.player = 1;
    cmd.type = walk;
    cmd.units = {who};
    cmd.param = direction;
    dispatch(sim, cmd);
    if (record) (void)captureChronosAction(sim,cmd);
}
void setup(Simulation& sim) {
    auto& w = sim.world();
    const auto id = w.create(), player = w.create();
    w.add<Vault>(id).player = player;
    w.add<Runner>(player);
    const auto host = SystemAccess::named("lab.actors").write<Vault, Runner>();
    sim.setCommandAccess(chronosCommandAccess().include(host));
    sim.addSystem(SystemAccess::named("lab.record").include(host)
        .include(chronosCommandAccess()).stage("input"), [](Simulation& current) {
            auto& world = current.world();
            world.eachExisting<Vault>([&](Entity, Vault& v) {
                if (!v.recording) return;
                v.frames = uint32_t(world.get<ChronosClip>(v.player).frames.size());
                if (v.waiting && v.frames >= minimumFrames) {
                    const auto copy = spawnChronosDouble(current, v.player, 1, 1);
                    if (!copy.valid()) return;
                    v.echo = copy;
                    world.add<Runner>(copy);
                    world.get<Runner>(v.player) = {};
                    direct(current,v.player,1,false);
                    v.recording = v.waiting = false;
                } else {
                    direct(current,v.player,-1,true);
                }
            });
        });
    addChronosPlayback(sim, dispatch, host);
    sim.addSystem(SystemAccess::named("lab.motor").include(host).stage("motion"),
        [](Simulation& current) {
            auto& world = current.world();
            world.eachExisting<Runner>([&](Entity, Runner& actor) {
                const auto wish = Real::fromInt(actor.direction);
                const auto step = stepMotion({}, actor.motion, {{wish,{}},true}, current.tick(), current.dt());
                if (step) actor.x = fxClamp(actor.x+step->velocity.x*current.dt(),-4_fx,4_fx);
            });
            world.eachExisting<Vault>([&](Entity, Vault& v) {
                const auto* copy = world.tryGetConst<Runner>(v.echo);
                if (copy && copy->x == -4_fx && world.get<Runner>(v.player).x == 4_fx)
                    v.unlocked = true;
            });
        });
    addChronosCleanup(sim, [](Simulation& current, Entity actor) {
        current.world().eachExisting<Vault>([&](Entity, Vault& v) {
            if (v.echo == actor) v.echo = {};
        });
    }, host);
}
void act(Simulation& sim, int action) {
    auto& w = sim.world();
    w.eachExisting<Vault>([&](Entity, Vault& v) {
        if (action && v.recording) {
            v.waiting = true;
            return;
        }
        if (action && !w.has<ChronosClip>(v.player)) {
            v.missing = true;
            return;
        }
        if (w.alive(v.echo)) {
            (void)cancelChronosDouble(sim, v.player, v.echo, 1);
            v.echo = {};
        }
        if (w.has<ChronosClip>(v.player)) w.remove<ChronosClip>(v.player);
        w.get<Runner>(v.player) = {};
        v.recording = beginChronosRecording(sim, v.player, 1);
        v.waiting = action != 0;
        v.missing = v.unlocked = false;
        v.frames = 0;
    });
}
std::string status(const World& world, bool ru) {
    Text text{"Два рычага держат сейф закрытым","Two levers guard the vault"};
    world.eachExistingConst<Vault>([&](Entity, const Vault& v) {
        if (v.missing) text = {"Сначала запишите путь","Record a path first"};
        else if (v.unlocked) text = {"Оба рычага сработали. Сейф открыт","Both levers engaged. Vault open"};
        else if (v.waiting) text = {"Двойник выйдет через мгновение","Double will start shortly"};
        else if (v.recording) text = v.frames < minimumFrames
            ? Text{"Записываем путь к левому рычагу","Recording the walk to the left lever"}
            : Text{"Путь записан. Вызовите двойника","Path recorded. Call the double"};
        else if (v.echo.valid()) text = {"Двойник слева. Вы идёте направо","Double goes left. You go right"};
    });
    return text.get(ru);
}
void draw(const World& world, Canvas& c) {
    world.eachExistingConst<Vault>([&](Entity, const Vault& v) {
        const auto* player = world.tryGetConst<Runner>(v.player);
        const auto* echo = world.tryGetConst<Runner>(v.echo);
        const bool left = player->x == -4_fx || (echo && echo->x == -4_fx);
        const bool right = player->x == 4_fx;
        c.box(0,296,800,87,0x243b53,6);
        for (int i=0;i<20;++i) c.line(40*i,300,40*i+18,378,0x0f2136,3);
        c.box(0,292,800,9,0x6a829b);
        c.box(285,43,230,242,ink,23);
        c.box(275,34,250,242,0x4c6886,21);
        c.box(287,46,226,218,0x1d344c,16);
        c.box(299,58,202,194,0x081726,14);
        if (v.unlocked) {
            for (float row : {185.f,151.f,117.f})
                for (float x : {327.f,380.f,433.f}) {
                    c.box(x,row,46,28,0xb97730,4);
                    c.box(x,row,46,11,amber,4);
                }
            c.box(493,56,24,197,steel,4);
        } else {
            c.disc(400,145,73,0x324d68);
            c.ring(400,145,63,steel,6);
            c.ring(400,145,46,blue,3);
            c.line(400,107,400,183,steel,10);
            c.line(362,145,438,145,steel,10);
            c.disc(400,145,19,ink);
            c.disc(400,145,10,blue);
        }
        for (int i=0;i<2;++i) {
            const float x = i ? 704 : 96;
            const bool down = i ? right : left;
            const auto light = down ? mint : steel;
            c.line(x,141,x,93,light,4);
            c.line(x,93,i ? 525 : 275,93,light,4);
            c.disc(x,93,10,light);
            c.box(x-30,188,60,106,0x385572,8);
            c.box(x-20,198,40,68,ink,6);
            c.line(x,235,x,down ? 260 : 158,light,9);
            c.disc(x,down ? 260 : 158,16,down ? mint : coral);
            c.label(x+ (i?-31:31),49,i ? c.tr("Правый","Right") : c.tr("Левый","Left"),light,24);
        }
        auto robot = [&](const Runner& actor, uint32_t tint) {
            const float x = 400 + float(actor.x.toDouble())*61;
            c.box(x-29,291,58,9,ink,4);
            for (float d : {-11.f,11.f}) c.box(x+d-7,270,14,23,tint,6);
            c.box(x-19,237,38,38,tint,10);
            c.box(x-25,193,50,42,tint,13);
            c.box(x-19,204,38,20,ink,8);
            for (float d : {-8.f,8.f}) c.disc(x+d,214,4,white);
            c.disc(x,255,8,ink);
            c.disc(x,255,4,white);
        };
        if (echo) robot(*echo,violet);
        robot(*player,amber);
        c.box(183,308,434,69,ink,14);
        c.box(214,317,372,10,0x365370,5);
        if (v.frames) c.box(214,317,372.f*std::min(v.frames,minimumFrames)/minimumFrames,10,
                            v.unlocked ? mint : violet,5);
        c.label(400,353,v.unlocked ? c.tr("Сейф открыт","Vault open") :
                v.echo.valid() ? c.tr("Двойник и игрок","Double and player") :
                c.tr("Запись пути","Path recording"),v.unlocked ? mint : white,26);
    });
}
} // namespace
const Exhibit chronos{"chronos", {"Временной двойник","Time double"},
    {"Запишите путь к левому рычагу. Вызовите двойника и идите к правому.",
     "Record the walk to the left lever. Call your double and head right."},
    {"Записать путь","Record path"},{"Вызвать двойника","Call double"},setup,act,status,draw};
} // namespace lab
