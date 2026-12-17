"""Ground cover uses the same Workspace operation for read, replace and clear."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

from terrain_season_mcp import fixture


def verify(server, engine, game, source):
    fixture(game)
    target = game / source
    data = json.loads(target.read_text())
    baseline = {"seed": 1, "kinds": [{"id": "bad", "model": "fern.glb"}]}
    data["terrain"]["groundCover"] = baseline
    target.write_text(json.dumps(data))
    if source == "rules.json":
        manifest = game / "game.json"
        config = json.loads(manifest.read_text())
        del config["terrain"]
        manifest.write_text(json.dumps(config))
    proc = subprocess.Popen([server, "--no-editor", "--port", "0", "--engine", engine, "--game", str(game)],
                            stdin=subprocess.PIPE, stdout=subprocess.PIPE, encoding="utf-8")

    def call(op="terrain_ground_cover", **params):
        request = dict(jsonrpc="2.0", id=1, method="tools/call", params={"name": op, "arguments": params})
        print(json.dumps(request), file=proc.stdin, flush=True)
        for line in proc.stdout:
            if line.startswith("{"):
                reply = json.loads(line)["result"]
                assert not reply.get("isError"), op
                return json.loads(reply["content"][0]["text"])
        raise AssertionError("MCP exited before replying")

    def history():
        return call("project_history_status")["version"]

    try:
        version = history()
        before = call()
        assert before["source"] == source and before["cover"] == baseline
        assert before["warnings"] and not before["kinds"] and history() == version
        season = call("terrain_season_get")
        cover = {"radius": 12.5, "chunk": 4, "seed": 9, "kinds": [
            {"id": "fern", "model": ["a.glb", "b.glb"], "perCell": {"moss": 0.25, "sand": 0.5},
             "castShadow": True, "scale": [0.5, 2], "maxSlope": 0.7, "sink": 0.1}]}
        after = call(cover=cover)
        assert after["ok"] and not after["warnings"] and after["cover"] == cover
        assert after["kinds"] == [{"id": "fern", "models": 2, "perCell": cover["kinds"][0]["perCell"]}]
        assert json.loads(target.read_text())["terrain"]["groundCover"] == cover
        for direction, state in [("undo", before), ("redo", after)]:
            call("project_history_step", direction=direction, expectedVersion=history())
            assert call() == state
        call("open_game", game=str(game))
        assert call() == after and call("terrain_season_get") == season
        assert call(cover=None)["cover"] is None
        call("open_game", game=str(game))
        assert call()["cover"] is None and call("terrain_season_get") == season
        print("PASS ground cover", source, "warnings, read without edit, variants, undo/redo, clear, reopen, season preserved")
    finally:
        proc.stdin.close()
        proc.wait(timeout=15)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="ground-cover-") as root:
        for name in ("game.json", "rules.json"):
            verify(sys.argv[1], sys.argv[2], Path(root) / name.split(".")[0], name)
