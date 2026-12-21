// A second native host. Both real and replayed actions use the same motor
// and the same exclusive lever owner. Only the player can open the vault.
namespace vault {
struct Walker {
    Vec3 position{};
    MotionState motion;
    Vec2 wish{};
    uint8_t owner = 1;
};
struct Lock {
    Entity left{}, right{};
    uint32_t openedAt = UINT32_MAX;
};
void io(Archive& ar, Walker& w) { ar(w.position, w.motion, w.wish, w.owner); }
void io(Archive& ar, Lock& v) { ar(v.left, v.right, v.openedAt); }
constexpr uint16_t move = 45110, grip = 45111, open = 45112, spawn = 45113;

struct VaultHost {
    std::string name() const { return "chronos-vault"; }
    void setup(Simulation& sim, const Json&, const Json&) {
        sim.registerPersistentComponent<ChronosAdmission>("chronos.admission");
        sim.registerPersistentComponent<Walker>("vault.walker");
        sim.registerPersistentComponent<Lock>("vault.lock");
        const auto actions = SystemAccess::named("vault.controls").write<Lock, Walker>().read<ChronosClip>();
        sim.setCommandAccess(chronosCommandAccess().write<ChronosAdmission>().include(actions));
        addChronosPlayback(sim, apply, actions);
        sim.addSystem(SystemAccess::named("vault.motor").write<Walker>().stage("motion"),
            [](Simulation& current) {
                current.world().eachExisting<Walker>([&](Entity, Walker& walker) {
                    const auto step = stepMotion({}, walker.motion, {walker.wish, true},
                                                 current.tick(), current.dt());
                    AIVERSE_TEST_CHECK(step);
                    walker.position += step->velocity * current.dt();
                    walker.wish = {};
                });
            });
        addChronosCleanup(sim, release, SystemAccess::named("vault.release").write<Lock>());
    }
    static void release(Simulation& sim, Entity who) {
        sim.world().eachExisting<Lock>([&](Entity, Lock& v) {
            if (v.left == who) v.left = {};
            if (v.right == who) v.right = {};
        });
    }
    static bool apply(Simulation& sim, const Command& cmd) {
        if (cmd.units.size() != 1 || cmd.player != 1 || cmd.tick != sim.tick()) return false;
        auto& world = sim.world();
        const auto who = cmd.units.front();
        auto* walker = world.tryGet<Walker>(who);
        auto* lock = world.tryGet<Lock>(cmd.target);
        if (!walker || !lock) return false;
        if (cmd.type == move) {
            walker->wish = {1_fx, {}};
            return true;
        }
        if (cmd.type == grip && (cmd.param == 0 || cmd.param == 1)) {
            auto& handle = cmd.param == 0 ? lock->left : lock->right;
            if (handle.valid() || walker->position.x <= Real{}) return false;
            handle = who;
            return true;
        }
        const auto* clip = world.tryGetConst<ChronosClip>(who);
        if (cmd.type != open || !clip || clip->actor.valid() || lock->openedAt != UINT32_MAX ||
            lock->right != who || !world.alive(lock->left) || lock->left == who) return false;
        lock->openedAt = sim.tick();
        return true;
    }
    void applyCommand(Simulation& sim, const Command& cmd) {
        if (cmd.type == spawn) {
            const auto actor = confirmChronosSpawn(sim, cmd, spawn, 2,
                [](const World& world, Entity source, uint8_t player) {
                    const auto* walker = world.tryGetConst<Walker>(source);
                    return walker && walker->owner == player;
                });
            if (actor.valid()) sim.world().add<Walker>(actor);
            return;
        }
        if (apply(sim, cmd) && cmd.type != open) (void)captureChronosAction(sim, cmd);
    }
    void hashState(Simulation&, Hasher&) {}
    bool serializeState(Simulation&, Archive& a) { return a.ok(); }
    int result(Simulation&) { return 0; }
};

void delayedSpawn() {
    SimConfig cfg;
    cfg.inputDelayTicks = 2;
    Simulation sim(cfg, std::make_unique<VaultHost>());
    setup(sim);
    const auto source = sim.world().create();
    sim.world().add<Walker>(source);
    sim.world().add<ChronosAdmission>(source);
    AIVERSE_TEST_CHECK(beginChronosRecording(sim, source, 1));
    auto count = [](Simulation& current) {
        size_t actors = 0;
        current.world().eachExistingConst<ChronosClip>([&](Entity, const ChronosClip& c) {
            if (c.actor.valid()) ++actors;
        });
        return actors;
    };
    for (int i = 0; i < 6; ++i) sim.step();
    auto request = chronosSpawnRequest(spawn, 1, source, sim.tick(), 1);
    sim.submit(request);
    sim.step();
    sim.world().get<Walker>(source).owner = 2;
    sim.step();
    sim.step();
    AIVERSE_TEST_CHECK(count(sim) == 0 && !sim.world().get<ChronosAdmission>(source).accepted);
    sim.world().get<Walker>(source).owner = 1;
    sim.submit(request); // stale issued tick
    sim.submit(chronosSpawnRequest(spawn, 1, source, sim.tick(), 2)); // missing serial 1
    auto malformed = chronosSpawnRequest(spawn, 1, source, sim.tick(), 1);
    malformed.args.push_back(1);
    sim.submit(malformed);
    for (int i = 0; i < 3; ++i) sim.step();
    AIVERSE_TEST_CHECK(count(sim) == 0);
    request = chronosSpawnRequest(spawn, 1, source, sim.tick(), 1);
    sim.submit(request);
    sim.submit(request);
    sim.step();
    Simulation loaded(cfg, std::make_unique<VaultHost>());
    setup(loaded);
    AIVERSE_TEST_CHECK(loaded.deserialize(sim.serialize()));
    for (auto* run : {&sim, &loaded}) {
        run->step();
        AIVERSE_TEST_CHECK(count(*run) == 0);
        run->step();
        AIVERSE_TEST_CHECK(count(*run) == 1 && run->world().get<ChronosAdmission>(source).accepted == 1);
        AIVERSE_TEST_CHECK(run->accessViolations().empty());
    }
    AIVERSE_TEST_CHECK(sim.checksum() == loaded.checksum());
    Simulation resumed(cfg, std::make_unique<VaultHost>());
    setup(resumed);
    AIVERSE_TEST_CHECK(resumed.deserialize(loaded.serialize()));
    resumed.submit(chronosSpawnRequest(spawn, 1, source, resumed.tick(), 1));
    for (int i = 0; i < 3; ++i) resumed.step();
    AIVERSE_TEST_CHECK(count(resumed) == 1);
    resumed.submit(chronosSpawnRequest(spawn, 1, source, resumed.tick(), 2));
    for (int i = 0; i < 3; ++i) resumed.step();
    AIVERSE_TEST_CHECK(count(resumed) == 2 && resumed.accessViolations().empty());
    std::cout << "CHRONOS delayed authority, pending restore and persistent replay protection passed\n";
}

void exercise() {
    delayedSpawn();
    SimConfig cfg;
    cfg.inputDelayTicks = 0;
    Simulation sim(cfg, std::make_unique<VaultHost>());
    setup(sim);
    auto& w = sim.world();
    const auto source = w.create(), vault = w.create();
    w.add<Walker>(source);
    w.add<Lock>(vault);
    AIVERSE_TEST_CHECK(beginChronosRecording(sim, source, 1));
    for (int i = 0; i != 4; ++i) issue(sim, source, vault, move);
    const auto walked = w.get<Walker>(source).position.x;
    AIVERSE_TEST_CHECK(walked > Real{});
    issue(sim, source, vault, grip);
    for (int i = 0; i != 4; ++i) sim.step();
    VaultHost::release(sim, source);
    const auto a = spawnChronosDouble(sim, source, 1, 2);
    const auto b = spawnChronosDouble(sim, source, 1, 2);
    AIVERSE_TEST_CHECK(w.alive(a) && w.alive(b) && a.packed() < b.packed());
    AIVERSE_TEST_CHECK(!beginChronosRecording(sim, b, 1));
    AIVERSE_TEST_CHECK(!spawnChronosDouble(sim, source, 1, 2).valid());
    w.add<Walker>(a);
    w.add<Walker>(b);
    // Deliberately invert dense order before the contention tick.
    auto copy = w.get<ChronosClip>(a);
    w.remove<ChronosClip>(a);
    w.add<ChronosClip>(a, std::move(copy));
    for (int i = 0; i != 4; ++i) sim.step();
    AIVERSE_TEST_CHECK(w.get<Walker>(a).position.x == walked && w.get<Walker>(b).position.x == walked);
    SimSnapshot contest;
    sim.saveState(contest);
    issue(sim, source, vault, grip);
    AIVERSE_TEST_CHECK(w.get<Lock>(vault).left == source);
    sim.loadState(contest);
    sim.step();
    AIVERSE_TEST_CHECK(w.get<Lock>(vault).left == a);
    SimSnapshot held;
    sim.saveState(held);
    AIVERSE_TEST_CHECK(!cancelChronosDouble(sim, source, a, 2));
    AIVERSE_TEST_CHECK(!cancelChronosDouble(sim, b, a, 1));
    AIVERSE_TEST_CHECK(cancelChronosDouble(sim, source, a, 1));
    AIVERSE_TEST_CHECK(!cancelChronosDouble(sim, source, a, 1));
    sim.step();
    AIVERSE_TEST_CHECK(!w.alive(a) && w.alive(b) && !w.get<Lock>(vault).left.valid());
    sim.loadState(held);
    const auto bytes = sim.serialize();
    Simulation restored(cfg, std::make_unique<VaultHost>());
    setup(restored);
    AIVERSE_TEST_CHECK(!bytes.empty() && restored.deserialize(bytes));
    const auto expectedTick = sim.tick() + 1;
    for (auto* run : {&sim, &restored}) {
        Command c;
        c.type = grip;
        c.player = 1;
        c.units = {source};
        c.target = vault;
        c.param = 1;
        c.tick = run->tick();
        run->submit(c);
        run->step();
        issue(*run, source, vault, open);
        AIVERSE_TEST_CHECK(run->world().get<Lock>(vault).openedAt == expectedTick);
        run->step();
        run->step();
        const auto& lock = run->world().get<Lock>(vault);
        AIVERSE_TEST_CHECK(!lock.left.valid() && lock.right == source);
        AIVERSE_TEST_CHECK(!run->world().alive(a) && !run->world().alive(b));
        AIVERSE_TEST_CHECK(run->accessViolations().empty());
    }
    AIVERSE_TEST_CHECK(sim.checksum() == restored.checksum());
    std::cout << "CHRONOS second host, motion, deterministic contention, cancellation and vault reload passed\n";
}
} // namespace vault
