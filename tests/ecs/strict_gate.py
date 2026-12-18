from pathlib import Path
import subprocess
import sys
import tempfile

checker = Path(__file__).resolve().parents[2] / "tools/ecs/check_ecs.py"


def run(root, *args):
    return subprocess.run([sys.executable, str(checker), str(root), *args],
                          capture_output=True, text=True)


with tempfile.TemporaryDirectory() as folder:
    root = Path(folder)
    source = root / "engine/game/Fixture.cpp"
    source.parent.mkdir(parents=True)
    source.write_text("sim.addSystem(SystemAccess::named(\"tick\"), step);\n")
    clean = run(root)
    assert clean.returncode == 0 and "zero findings" in clean.stdout, clean
    for category, code in {
        "undeclared_system": 'sim.addSystem("tick", step);',
        "component_object": "struct BadComponent { std::function<void()> run; };",
        "entity_store": "std::vector<int> data; // indexed by entity",
        "entity_map": "std::map<Entity, int> values;",
        "virtual_sim": "struct Bad { virtual void tick() = 0; };",
        "captured_host": "void Host::setup(Simulation& sim) { sim.addSystem(SystemAccess::named(\"t\"), [this](Simulation& s) { tick(s); }); }",
        "gamestate_list": "struct GameState { std::vector<Entity> ok; struct Item { int x; }; std::vector<Item> items; };",
    }.items():
        source.write_text(code + "\n")
        for options in [(), ("--report",)]:
            result = run(root, *options)
            assert result.returncode == 1 and category in result.stdout, result
        print("Rejected", category)
    # Qualified, pmr and multimap spellings of an entity-keyed map are the same debt.
    for code in ("std::unordered_map<aiverse::ecs::Entity, int> values;",
                 "std::pmr::map<::aiverse::Entity, int> values;",
                 "std::multimap<Entity, int> values;"):
        source.write_text(code + "\n")
        result = run(root)
        assert result.returncode == 1 and "entity_map" in result.stdout, (code, result)
    # Every capture of the host or everything, in any registration; captureless and value captures pass.
    for code in ('sim.insertSystem(0, SystemAccess::named("c"), [this](Simulation& s) { clock(s); });',
                 'sim.addSystem(declared, [=](Simulation& s) { step(s); });',
                 'sim.addSystem(declared, [&, n](Simulation& s) { step(s, n); });',
                 'sim.addSystem(declared, [self = *this, *this](Simulation& s) { step(s); });',
                 'sim.wrapSystems([this](const std::string& n, Fn f) -> Fn { return f; });'):
        source.write_text(code + "\n")
        result = run(root)
        assert result.returncode == 1 and "captured_host" in result.stdout, (code, result)
    source.write_text('sim.addSystem(declared, [n = count, &rows](Simulation& s) { step(s, n, rows[0]); });\n'
                      'sim.addSystem(declared, [](Simulation& s) { hostOf(s).tick(s); });\n'
                      'sim.addSystem(declared, sysTick);\n')
    clean = run(root)
    assert clean.returncode == 0, clean
    # GameState keeps scalars, handles and derived grids; records belong in resources or on entities.
    source.write_text("struct GameState { std::vector<int64_t> heights; std::vector<Real> score; "
                      "std::vector<aiverse::Entity> regions; std::map<std::string, int> names; MapGrid grid; "
                      "bool ready() const { std::vector<Lane> scratch; return scratch.empty(); } };\n")
    clean = run(root)
    assert clean.returncode == 0, clean
    for code in ("struct GameState { std::vector<Lane> lanes; };",
                 "struct GameState { std::map<int, RoomZone> rooms; };",
                 "struct GameState { std::deque<std::pair<int, int>> queue; };"):
        source.write_text(code + "\n")
        result = run(root)
        assert result.returncode == 1 and "gamestate_list" in result.stdout, (code, result)
    print("Rejected captured hosts and GameState record lists")
    view = root / "engine/view/Fixture.cpp"
    view.parent.mkdir()
    view.write_text("std::unordered_multimap<std::uint64_t, int> looks;\n")
    result = run(root)
    assert result.returncode == 1 and "entity_map" in result.stdout, result
    view.unlink()
    print("Rejected qualified entity maps")
    source.unlink()
    hidden = root / "engine/experiments/Fixture.cpp"
    hidden.parent.mkdir()
    hidden.write_text("std::map<Entity, int> values;\n")
    result = run(root)
    assert result.returncode == 1 and "entity_map" in result.stdout, result
    for option in ("--init", "--lower"):
        assert run(root, option).returncode != 0
    assert not (root / "tools/ecs/ecs_debt.json").exists()
print("PASS strict ECS gate")
