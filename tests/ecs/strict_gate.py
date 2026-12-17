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
    }.items():
        source.write_text(code + "\n")
        for options in [(), ("--report",)]:
            result = run(root, *options)
            assert result.returncode == 1 and category in result.stdout, result
        print("Rejected", category)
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
