"""Persist a Place field policy through the same file operations as Studio."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

from ui_sprites_mcp import call


def verify(binary, engine, player):
    with tempfile.TemporaryDirectory() as temp:
        game = Path(temp)
        (game / "game.json").write_text('{"name":"Replica","rules":"rules.json"}')
        (game / "rules.json").write_text('{"types":{"unit":{}}}')
        name = "place/arena.json"
        scene = game / name
        scene.parent.mkdir()
        original = (Path(engine) / "examples" / name).read_text()
        scene.write_bytes(original.encode())
        read = ("game_file_read", {"path": name})
        reply, = call(binary, engine, game, [read])
        assert json.loads(reply["content"][0]["text"])["text"] == original
        doc = json.loads(original)
        doc["network"] = {"snapshotRate":15,"bytesPerSecond":32000,"maxSnapshotBytes":4096}
        doc["replication"][1]["initial"] = 3
        assert doc["place"]["bodyPredictionRadius"] == 8
        doc["place"]["bodyPredictionRadius"] = 12
        doc["place"]["push"]["lagCompensationMs"] = 150
        stream = doc["worldReplication"][0]
        assert stream["fracture"] and stream["target"] == "gate"
        stream.update(deformation="sprite", plant={"speciesId":1,"key":"18446744073709551615"})
        fields = {r["key"]: r for r in doc["replication"]}
        assert fields["Pose.position"]["binding"] == "LocalTransform.position"
        assert fields["Pose.position"]["visual"] == "box"
        fields["Pose.position"].update(visual="prefab", prefab="mill", clip="Run", speed=0.8, loop=True, fade=0.2, radius=18, priority=2)
        doc["prefabs"] = [{"id":"mill","parts":[{"model":"network/mill.gltf"}]}]
        doc["rpc"] = [{"name":"openGate","event":"gateChanged","target":"gate","field":"Gate.open","cooldownTicks":30,"burst":2}]
        asset = game / "content/network/mill.gltf"
        asset.parent.mkdir(parents=True)
        asset.write_bytes((Path(engine) / "examples/content/network/mill.gltf").read_bytes())
        fields["Pose.position"]["initial"] = [5.5, 2, -3]
        fields["Gate.open"]["initial"] = True
        fields["Gate.speed"]["initial"] = 2.75
        fields["Gate.label"]["initial"] = "West gate"
        fields["Pose.orientation"]["initial"] = [0, 1, 0, 1]
        assert fields["Gate.label"].pop("prediction") is True
        fields["Gate.speed"].update(write="owner", prediction=True)
        updated = json.dumps(doc)
        save = ("game_file_write", {"path": name, "text": updated, "expectedText": original})
        stale = ("game_file_write", {"path": name, "text": original, "expectedText": original})
        saved, rejected = call(binary, engine, game, [save, stale])
        assert not saved.get("isError") and rejected.get("isError")
        reopened, = call(binary, engine, game, [read])
        assert json.loads(reopened["content"][0]["text"])["text"] == updated
        subprocess.run([sys.executable, "-B", str(Path(engine) / "tests/place/studio_group.py"),
                        player, str(scene)], check=True, timeout=120)
        print("PASS MCP policy save, stale write rejection, reopen and launch")


if __name__ == "__main__":
    verify(*sys.argv[1:])
