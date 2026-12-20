"""Exercise TRANSMUTE through a real standalone workspace server."""
from pathlib import Path
import json
import shutil
import sys
import tempfile

from workspace_stdio import root, run


def main(binary):
    get, edit = 'transmute_get', 'transmute_set'
    ref = {'entityId': 'entity:0'}
    with tempfile.TemporaryDirectory() as tmp:
        project = Path(tmp) / 'scene'
        shutil.copytree(root / 'tests/checksums/games/triggerlab', project)
        graph = json.loads((root / "examples/native/transmute/ai/transmute.json").read_text())
        folder = project / "ai"
        folder.mkdir(exist_ok=True)
        (folder / "transmute.json").write_text(json.dumps(graph))
        invalid_graph = json.loads(json.dumps(graph))
        invalid_graph["definitions"][0]["nodes"][0]["children"] = [0]
        initial, asset, invalid_tree = run(binary, project, [
            (get, ref), ("ai_graph_get", {"name": "transmute"}),
            ("ai_graph_validate", {"graph": invalid_graph})])
        assert asset["ok"] and asset["original"] == graph
        assert "failure" in invalid_tree or "error" in invalid_tree
        assert initial['present'] is False
        key = dict(ref, map=initial['map'], revision=initial['revision'])
        patch = dict(massKg=8, restitution=0.25, minMassKg=2, send=True, cost=1, credits=2, maxDurationTicks=60)
        invalid, wrong, valid, stale, after, _, undo, _, redo, saved = run(binary, project, [
            (edit, dict(key, patch={'massKg': 2, 'minMassKg': 3})),
            (edit, dict(key, map='another.json', patch=patch)),
            (edit, dict(key, patch=patch)), (edit, dict(key, remove=True)), (get, ref),
            ('undo', {}), (get, ref), ('redo', {}), (get, ref), ('map_save', {})])
        assert all('error' in row or 'failure' in row for row in (invalid, wrong, stale))
        assert valid == after and valid['present'] and valid['revision'] != key['revision']
        assert all(valid['config'][k] == v for k, v in patch.items())
        assert not undo['present'] and redo['config'] == valid['config']
        assert 'error' not in saved and 'failure' not in saved
        loaded, = run(binary, project, [(get, ref)])
        assert loaded['config'] == valid['config']
        key['revision'] = loaded['revision']
        bad, same, removed, saved = run(binary, project, [
            (edit, dict(key, patch={'allowCopy': 1})), (get, ref),
            (edit, dict(key, remove=True)), ('map_save', {})])
        assert ('error' in bad or 'failure' in bad) and same == loaded
        assert not removed['present'] and 'failure' not in saved
        assert not run(binary, project, [(get, ref)])[0]['present']
    print('PASS TRANSMUTE through MCP: validated edits, stale scope, undo/redo, save, reopen, remove')


if __name__ == '__main__':
    main(sys.argv[1])
