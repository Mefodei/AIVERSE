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
void draw(const World& world, Set& s) {
    world.eachExistingConst<Vault>([&](Entity, const Vault& v) {
        const auto* player = world.tryGetConst<Runner>(v.player);
        const auto* echo = world.tryGetConst<Runner>(v.echo);
        const bool left = v.unlocked || player->x == -4_fx || (echo && echo->x == -4_fx);
        const bool right = player->x == 4_fx;
        // The safe: a room of steel behind a round door on a hinge.
        for (float x : {-2.05f, 2.05f}) s.box({x, 1.9f, -3.2f}, {.5f, 3.8f, 2.4f}, slate, 0, .1f);
        s.box({0, 3.75f, -3.2f}, {4.6f, .5f, 2.4f}, slate, 0, .1f);
        s.box({0, .2f, -3.2f}, {4.6f, .4f, 2.4f}, slate, 0, .1f);
        s.box({0, 1.95f, -4.25f}, {4.f, 3.4f, .3f}, ink);
        for (int row = 0; row < 3; ++row) for (int i = 0; i < 6 - row; ++i)
            s.box({-1.2f + .46f * float(i) + .23f * float(row), .53f + .25f * float(row), -3.3f}, {.42f, .24f, .9f}, {gold, .12f, 1, .9f}, 0, .06f);
        const float open = v.unlocked ? 1.75f : 0;
        {
            const Set::Place door(s, Set::at({-1.75f, 2.f, -1.95f}, -open));
            s.rod({1.75f, 0, -.18f}, {1.75f, 0, .18f}, 1.62f, {steel, 0, 1, .7f});
            s.ring({1.75f, 0, .18f}, {0, 0, 1}, 1.45f, .09f, {slate, 0, 1, .6f});
            s.ring({1.75f, 0, .42f}, {0, 0, 1}, .72f, .07f, {v.unlocked ? mint : amber, .15f, 1, .7f});
            for (int i = 0; i < 3; ++i) {
                const float a = float(i) * demo::kPi / 3 + (v.unlocked ? .5f : 0), x = std::cos(a) * .7f, y = std::sin(a) * .7f;
                s.rod({1.75f - x, -y, .42f}, {1.75f + x, y, .42f}, .05f, {white, 0, 1, .7f});
            }
            for (int i = 0; i < 8; ++i) {
                const float a = float(i) * demo::kPi / 4;
                s.ball({1.75f + 1.2f * std::cos(a), 1.2f * std::sin(a), .19f}, .09f, {ink, 0, 1, .6f});
            }
        }
        // Two levers wired to the safe.
        for (int i = 0; i < 2; ++i) {
            const float x = i ? 5.9f : -5.9f, d = i ? 1.f : -1.f;
            const bool down = i ? right : left;
            const Paint light{down ? mint : coral, down ? .8f : .35f};
            s.box({x, .45f, 0}, {.8f, .9f, .9f}, slate, 0, .1f);
            s.box({x, .93f, 0}, {.5f, .1f, .6f}, ink);
            const float lean = down ? 1.15f : -.35f;
            const float3 tip{x - d * std::sin(lean) * .9f, .95f + std::cos(lean) * .9f, 0};
            s.rod({x, .95f, 0}, tip, .06f, {steel, 0, 1, .7f});
            s.ball(tip, .15f, light);
            s.rod({x, .08f, -.45f}, {x, .08f, -2.6f}, .05f, light);
            s.rod({x, .08f, -2.6f}, {d * 2.3f, .08f, -2.6f}, .05f, light);
            s.ball({d * 2.05f, 3.2f, -1.95f}, .16f, light);
        }
        const auto actor = [&](const Runner& who, Paint tint, float z) {
            const float run = float(who.direction) * (std::abs(num(who.x)) < 4 ? 1.f : 0.f);
            s.robot({num(who.x) * 1.2f, 0, z}, run * demo::kPi / 2, tint, run != 0 ? float(s.seconds) * 11 : 0);
        };
        if (echo) actor(*echo, {violet, .25f, .6f}, 1.7f);
        actor(*player, amber, .7f);
        // The recorded path grows on the ground.
        s.box({0, .06f, 2.3f}, {8.2f, .1f, .5f}, ink);
        const float length = 8.f * float(std::min(v.frames, minimumFrames)) / float(minimumFrames);
        s.bar({4.f - length / 2, .13f, 2.3f}, {length, .08f, .34f}, {v.unlocked ? mint : violet, .6f});
    });
}
} // namespace
const Exhibit chronos{"chronos", {"Временной двойник","Time double"},
    {"Запишите путь к левому рычагу. Вызовите двойника и идите к правому.",
     "Record the walk to the left lever. Call your double and head right."},
    {"Записать путь","Record path"},{"Вызвать двойника","Call double"},setup,act,status,draw};
} // namespace lab
