"""Exercise mechanics against the standalone workspace and a linked GameCore consumer."""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from workspace_stdio import root, run


def failed(row):
    return "error" in row or "failure" in row


def main(binary, consumer):
    get, edit = "mechanic_get", "mechanic_set"
    with tempfile.TemporaryDirectory() as tmp:
        project = Path(tmp) / "workspace"
        shutil.copytree(root / "tests/checksums/games/triggerlab", project)
        catalog, = run(binary, project, [("mechanic_list", {})])
        ids = {item["componentId"] for item in catalog["mechanics"]}
        assert ids == {"Chronos", "Palimpsest", "Fold", "Parallax", "Polaris", "Resonance",
                       "Umbra", "Nexus", "Oath", "Forensics", "Glyph"}
        for item in catalog["mechanics"]:
            component = item["componentId"]
            ref = {"entityId": "entity:0", "componentId": component}
            initial, = run(binary, project, [(get, ref)])
            assert not initial["present"] and initial["config"] == item["defaults"]
            scope = dict(ref, map=initial["map"], revision=initial["revision"])
            fields = item["fields"]
            patch = {key: f["maximum"] if f["maximum"] != initial["config"][key] else f["minimum"]
                     for key, f in fields.items()}
            key = next(iter(fields))
            invalid = [dict(scope, patch={key: value}) for value in (True, 1.5, "1", fields[key]["maximum"] + 1)]
            invalid += [dict(scope, patch={}), dict(scope, patch={"other": 1}),
                        dict(scope, map="different.json", patch=patch), dict(scope, remove=True)]
            replies = run(binary, project, [(edit, args) for args in invalid] + [
                (edit, dict(scope, patch=patch)), (edit, dict(scope, remove=True)), (get, ref),
                ("undo", {}), (get, ref), ("redo", {}), (get, ref), ("map_save", {})])
            assert all(failed(r) for r in replies[:len(invalid)])
            valid, stale, after, _, undo, _, redo, saved = replies[len(invalid):]
            assert valid == after and valid["present"] and valid["config"] == patch and failed(stale)
            assert not undo["present"] and redo["config"] == patch and not failed(saved)
            loaded, = run(binary, project, [(get, ref)])
            assert loaded["present"] and loaded["config"] == patch
            scope.update(map=loaded["map"], revision=loaded["revision"])
            same, bad, removed, saved = run(binary, project, [
                (edit, dict(scope, patch=patch)), (edit, dict(scope, patch=patch, remove=True)),
                (edit, dict(scope, remove=True)), ("map_save", {})])
            assert same == loaded and failed(bad) and not removed["present"] and not failed(saved)
            assert not run(binary, project, [(get, ref)])[0]["present"]
            print("PASS", component, "bounds, stale edits, history, save/reopen and removal", flush=True)

        # The same file is consumed by a real project with the linked native module.
        workshop = Path(tmp) / "workshop"
        shutil.copytree(root / "examples/native/mechanics520", workshop)
        ref = {"entityId": "entity:2", "componentId": "Polaris"}
        initial, = run(binary, workshop, [(get, ref)])
        assert initial["config"]["maxForceN"] == 75
        edit_args = dict(ref, map=initial["map"], revision=initial["revision"], patch={"maxForceN": 123})
        changed, saved = run(binary, workshop, [(edit, edit_args), ("map_save", {})])
        assert changed["config"]["maxForceN"] == 123 and not failed(saved)
        assert run(binary, workshop, [(get, ref)])[0]["config"] == changed["config"]
        subprocess.run([consumer, str(workshop), "123"], check=True, timeout=60)
        print("PASS MCP to GameCore through the saved workshop map")


if __name__ == "__main__":
    main(*sys.argv[1:])
