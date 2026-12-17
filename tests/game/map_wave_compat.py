"""Cross-version scripted-wave smoke test with real pre-wave and current headless builds.

Run with a deterministic E5.2 runner (v9, v20), the E5.3 runner and a
scratch directory on the build volume. No installed game is needed.
"""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile


def fixture(root):
    def write(name, data):
        (root / name).write_text(json.dumps(data), encoding="utf-8")

    (root / "maps").mkdir()
    write("game.json", {
        "name": "Wave check", "id": "org.aiverse.waves-test", "module": "game",
        "version": "1.0.0", "build": 1, "sourceLanguage": "en", "languages": ["en"],
        "rules": "rules.json", "maps": [{"file": "maps/valley.json", "title": "Wave test"}],
    })
    write("rules.json", {
        "victory": {"mode": "survive", "seconds": 10},
        "types": {"hall": {"structure": {"footprint": [2, 2]}}, "runner": {"move": {"speed": 2}}},
    })
    data = {
        "size": [24, 8], "terrain": {"rows": ["." * 24] * 8},
        "players": [{"name": "A", "team": 1}, {"name": "B", "team": 2, "waves": True}],
        "entities": [{"type": "hall", "owner": 1, "pos": [3, 3]}, {"type": "hall", "owner": 2, "pos": [21, 3]}],
        "waves": [
            {"time": 0, "every": 2, "repeats": 2, "player": 2, "at": [16, 4], "spread": 0,
             "spawn": [{"type": "runner", "count": 1}], "route": [[12, 3], [6, 3]]},
            {"time": 5, "player": 2, "at": [18, 6], "spread": 0, "spawn": [{"type": "runner", "count": 1}]},
        ],
    }
    write("maps/plain.json", data)
    data["areas"] = {"Gate": [10, 2, 4, 2]}
    data["regions"] = {"rows": ["AAAAAAAAAAAABBBBBBBBBBBB"]}
    data["waves"][0]["route"] = ["Gate", [6, 3]]
    write("maps/valley.json", data)


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def verify(root, previous, current, name, version):
    def run(runner, *args):
        process = subprocess.run([runner, *args], capture_output=True, text=True, timeout=60)
        require(process.returncode == 0, f"{name} runner failed with status {process.returncode}")
        return process.stdout

    common = ["--project", root, "--map", f"maps/{name}.json", "--quiet", "--seed", "1"]
    old, new, first, second, replay = (root / f"{name}.{ext}" for ext in ("old", "new", "first", "second", "rpl"))
    log = run(previous, *common, "--save", old, "--save-at", "1")
    require("Events: spawned=4 " in log, "old game did not spawn four units")
    require(int.from_bytes(old.read_bytes()[4:8], "little") == version, "wrong source save format")
    require(old.read_bytes()[:4] == b"AVS5", "need a pre-wave AVS5 writer")
    broken = root / f"{name}.broken"
    payload = old.read_bytes()
    for bad in (b"RTSV" + payload[4:], payload[:-1], payload + b"x",
                payload[:-1] + bytes([payload[-1] ^ 1])):
        broken.write_bytes(bad)
        result = subprocess.run([current, *common, "--load", broken], capture_output=True, timeout=60)
        require(result.returncode == 2 and b"Load failed" in result.stderr + result.stdout,
                f"{name} invalid archive was not cleanly rejected")
    log = run(current, *common, "--load", old, "--save", new, "--save-at", "2", "--checksum-log", first)
    require("Events: spawned=3 " in log, "restored wave repeated or skipped")
    require(int.from_bytes(new.read_bytes()[4:8], "little") == 21, "wrong upgraded save format")
    run(current, *common, "--load", new, "--checksum-log", second)
    # The second resume starts one simulated second later. Logs have one row per second.
    rows = second.read_text().splitlines()[1:]
    require(len(rows) >= 8 and rows == first.read_text().splitlines()[2:], "different v21 continuation")
    log = run(current, *common, "--record", replay, "--verify-restore-at", "1", "--verify-restore-ticks", "100")
    for mode in ("snapshot", "serialized", "fresh serialized"):
        require(f"Restore OK ({mode}): 100 per-tick checks" in log, f"failed {mode} restore")
    require("Replay OK:" in run(current, "--replay", replay), "replay mismatch")
    print(f"{name} v{version} -> v21, three remaining spawns, {len(rows)} matching rows, restore and replay OK")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("previous", type=Path)
    parser.add_argument("current", type=Path)
    parser.add_argument("scratch", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(dir=args.scratch) as directory:
        root = Path(directory)
        fixture(root)
        for name, version in (("plain", 9), ("valley", 20)):
            verify(root, args.previous.resolve(), args.current.resolve(), name, version)


if __name__ == "__main__":
    main()
