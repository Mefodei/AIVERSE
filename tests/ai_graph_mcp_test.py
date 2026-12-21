"""Native AI graph authoring over the built stdio MCP server."""
import copy
import json
import shutil
from pathlib import Path
import subprocess
import sys
import tempfile

server, engine, *consumers = sys.argv[1:]
with tempfile.TemporaryDirectory(prefix="aiverse-ai-mcp-") as directory:
    root = Path(directory)
    (root / "game.json").write_text('{"name":"AI MCP test","rules":"rules.json"}')
    (root / "rules.json").write_text('{"types":{"unit":{}}}')
    graph = {"schema": 1, "tickCredits": 128, "definitions": [
        {"id": 1, "kind": "tree", "workBudget": 128,
         "actions": [{"id": 1, "cost": 1, "set": "9223372036854775808"}],
         "nodes": [{"kind": "intent", "action": 1}]}
    ]}
    with subprocess.Popen([server, "--no-editor", "--engine", engine, "--port", "0"],
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          text=True) as process:
        sequence = 0

        def request(method, params):
            global sequence
            sequence += 1
            process.stdin.write(json.dumps({"jsonrpc": "2.0", "id": sequence,
                                            "method": method, "params": params}) + "\n")
            process.stdin.flush()
            response = json.loads(process.stdout.readline())
            assert response.get("id") == sequence and "result" in response, response
            return response["result"]

        def call(tool, /, expect_error=False, **args):
            # Positional-only: tool arguments may themselves be called "name".
            result = request("tools/call", {"name": tool, "arguments": args})
            assert bool(result.get("isError")) == expect_error, result
            return json.loads(result["content"][0]["text"])

        request("initialize", {})
        names = {item["name"] for item in request("tools/list", {})["tools"]}
        assert {"ai_graph_list", "ai_graph_get", "ai_graph_validate",
                "ai_graph_catalog", "ai_graph_set"} <= names
        assert call("open_game", game=directory)["ok"]
        listing = call("ai_graph_list")
        assert listing["graphs"] == []
        lifetime = listing["projectLifetime"]
        assert call("ai_graph_catalog")["kinds"] == ["goap", "htn", "tree"]
        domains = {d["domain"]: d for d in call("graph_catalog")["domains"]}
        assert domains["ai"]["concurrency"] == "expected-project-lifetime"
        assert call("graph_list", domain="ai")["result"]["graphs"] == []
        profile = {"id": 1, "traits": [900, 500, 100, 500, 500, 520],
                   "recoveryPerTick": 1, "memory": {"capacity": 32, "decayInterval": 1000, "decayPerInterval": 1}}
        graph["livingProfiles"] = [profile]
        assert call("ai_graph_catalog")["livingProfiles"]["setupOnly"] is True
        canonical = call("ai_graph_validate", graph=graph)["graph"]
        assert canonical["livingProfiles"] == [profile]
        assert canonical["definitions"][0]["actions"][0]["set"] == "9223372036854775808"
        assert call("graph_validate", domain="ai", graph=graph)["result"]["graph"] == canonical
        assert call("graph_dependencies", domain="ai", graph=graph)["result"]["edges"][0]["kind"] == "intent-action"
        assert not (root / "ai").exists()
        call("ai_graph_validate", expect_error=True, text='{"schema":1,"schema":1,"definitions":[]}')
        call("ai_graph_set", expect_error=True, name="../escape", graph=graph,
             expected=None, expectedProjectLifetime=lifetime)
        call("ai_graph_set", expect_error=True, name="guard", graph=graph,
             expected=None, expectedProjectLifetime="wrong")
        assert not (root / "ai").exists()
        saved = call("ai_graph_set", name="fixture", text=json.dumps(graph),
                     expected=None, expectedProjectLifetime=lifetime)
        assert saved["graph"] == canonical
        asset = root / "ai/fixture.json"
        original_bytes = asset.read_bytes()
        original = call("ai_graph_get", name="fixture")["original"]
        assert original == canonical
        call("ai_graph_set", expect_error=True, name="fixture", graph=graph,
             expected=None, expectedProjectLifetime=lifetime)
        invalid = copy.deepcopy(canonical)
        invalid["definitions"][0]["nodes"][0]["action"] = 999
        call("ai_graph_set", expect_error=True, name="fixture", graph=invalid,
             expected=original, expectedProjectLifetime=lifetime)
        assert asset.read_bytes() == original_bytes
        updated = copy.deepcopy(canonical)
        updated["definitions"][0]["actions"][0]["cost"] = 2
        malformed = copy.deepcopy(canonical)
        malformed["livingProfiles"][0]["traits"][0] = 1001
        call("ai_graph_set", expect_error=True, name="fixture", graph=malformed,
             expected=original, expectedProjectLifetime=lifetime)
        assert asset.read_bytes() == original_bytes
        edited = call("graph_edit", domain="ai", graph=original, edits=[{"action":"replaceDefinition","definition":1,"value":updated["definitions"][0]}])["result"]
        assert edited["valid"] and not edited["saved"] and edited["graph"] == updated
        assert asset.read_bytes() == original_bytes
        updated["livingProfiles"][0]["traits"][0] = 800
        call("graph_save", domain="ai", name="fixture", graph=updated, expected=original,
             expectedProjectLifetime=lifetime)
        assert call("graph_get", domain="ai", name="fixture")["result"]["graph"] == updated
        current_bytes = asset.read_bytes()
        call("ai_graph_set", expect_error=True, name="fixture", graph=graph,
             expected=original, expectedProjectLifetime=lifetime)
        assert asset.read_bytes() == current_bytes
        assert call("open_game", game=directory)["ok"]
        new_lifetime = call("ai_graph_list")["projectLifetime"]
        assert new_lifetime != lifetime
        call("ai_graph_set", expect_error=True, name="fixture", graph=graph,
             expected=updated, expectedProjectLifetime=lifetime)
        assert call("ai_graph_get", name="fixture")["graph"] == updated
        if consumers:
            # Exercise the actual Workshop selector and pass the saved asset
            # to the same GameCore command consumer used by the replay test.
            project = root / "workshop"
            shutil.copytree(Path(engine) / "examples/native/mechanics520", project)
            assert call("open_game", game=str(project))["ok"]
            project_id = call("ai_graph_list")["projectLifetime"]
            loaded = call("ai_graph_get", name="workshop")
            graph = loaded["original"]
            assert len(graph["definitions"][0]["actions"]) == 19
            guard = dict(name="workshop", expected=graph, expectedProjectLifetime=project_id)
            cyclic = copy.deepcopy(graph)
            cyclic["definitions"][0]["nodes"][0]["children"][0] = 0
            call("ai_graph_set", expect_error=True, graph=cyclic, **guard)
            assert call("ai_graph_get", name="workshop")["original"] == graph
            edited = copy.deepcopy(graph)
            order = edited["definitions"][0]["nodes"][0]["children"]
            order[0], order[1] = order[1], order[0]
            saved = call("ai_graph_set", graph=edited, **guard)["graph"]
            call("ai_graph_set", expect_error=True, graph=graph, **guard)
            assert call("open_game", game=str(project))["ok"]
            assert call("ai_graph_get", name="workshop")["graph"] == saved
            subprocess.run([consumers[0], project, "--priority", "chronos_echo"], check=True, timeout=20)
            print("PASS Workshop priority edit, cycle and stale refusal, reopen and native selection")
        process.stdin.close()
        assert process.wait(timeout=10) == 0
print("PASS AI graph stdio MCP: discovery, validation, guarded create/update, stale refusal, reopen")
