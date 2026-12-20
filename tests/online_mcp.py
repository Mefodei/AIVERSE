"""online_* operations through the standalone MCP server (aiversemcp) on a copied game: the game.json online block
(validation, https rule, read-back, removal), the reference server configuration written from the project (lockstep
queues refused without an explicit deterministic numeric mode, boards, the meta service file), read-back, path
confinement, and the written config accepted by tools/online/server.py's own validator.
Usage: online_mcp.py MCP ENGINE"""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

server, engine = sys.argv[1:3]
sys.path.insert(0, str(Path(engine) / 'tools/online'))
import server as online_server  # noqa: E402  (tools/online/server.py)


def call(name, **params):
    return "tools/call", {"name": name, "arguments": params}


def run(project, requests):
    requests = [("initialize", {"protocolVersion": "2024-11-05", "capabilities": {}, "clientInfo": {"name": "online", "version": "1"}}),
                ("tools/list", {})] + requests
    lines = [json.dumps(dict(jsonrpc="2.0", id=i, method=m, params=p)) for i, (m, p) in enumerate(requests)]
    proc = subprocess.run([server, "--no-editor", "--engine", engine, "--port", "0", "--game", str(project)],
                          input="\n".join(lines) + "\n", capture_output=True, text=True, encoding="utf-8", check=True, timeout=120)
    replies = {r["id"]: r["result"] for r in map(json.loads, (l for l in proc.stdout.splitlines() if l.startswith("{"))) if "id" in r}
    tools = {t["name"] for t in replies[1]["tools"]}
    want = {"online_project_get", "online_project_set", "online_server_config_set", "online_server_config_get", "online_rooms_get", "online_rooms_set"}
    assert want <= tools, sorted(t for t in tools if t.startswith("online"))
    return [replies[i] for i in range(2, len(requests))]


def payload(reply):
    assert not reply.get("isError"), reply
    return json.loads(reply["content"][0]["text"])


def error(reply):
    assert reply.get("isError"), reply
    return reply["content"][0]["text"]


queue = {"id": "duel", "mode": "lockstep", "teams": 2, "teamSize": 1, "board": "rating",
         "servers": [{"address": "play.example.com:27017", "control": "10.0.0.5:27018"}],
         "map": {"file": "maps/duel.json", "dataHash": "1f", "slotTeams": [1, 2]}}
boards = [{"id": "rating", "update": "latest"}, {"id": "arcade", "update": "best", "clientScores": True}]
templates = os.environ.get("AIVERSE_TEMPLATES_DIR") or str(Path.home() / ".aiverse/packages/templates")
with tempfile.TemporaryDirectory() as tmp:
    project = Path(tmp) / "game"
    shutil.copytree(Path(templates) / "skirmish", project)
    r = run(project, [
        call("online_project_get"),
        call("online_project_set", url="http://play.example.com"),
        call("online_project_set", url="https://play.example.com", protocol=4, map="duel", autoJoin=False),
        call("online_project_get"),
        call("online_server_config_set", queues=[queue], leaderboards=boards),
        call("lockstep_project_set", mode="lockstep", setDeterministic=True),
        call("online_server_config_set", queues=[queue, dict(queue, id="coop", mode="authoritative", board="", servers=[])],
             leaderboards=boards, saves={"slots": 4, "maxBytes": 65536}, parties={"maxSize": 4},
             voice={"relays": ["voice.example.com:27030"], "ticketMinutes": 120}),
        call("online_server_config_get"),
        call("online_server_config_set", queues=[dict(queue, board="missing")], leaderboards=boards),
        call("online_server_config_set", queues=[], leaderboards=[], dir="../outside"),
        call("online_project_set", url=""),
        call("online_project_get"),
        call("online_server_config_set", queues=[], leaderboards=[], voice={"relays": ["voice.example.com:27030"]}),
    ])
    game = json.loads((project / "game.json").read_text(encoding="utf-8"))
    first = payload(r[0])
    assert first["ok"] and not first["configured"], first
    assert "https" in error(r[1])                                                   # ok=false: refused, nothing saved
    after = payload(r[3])
    assert after["configured"] and after["online"] == {"url": "https://play.example.com", "protocol": 4, "map": "duel", "autoJoin": False}, after
    assert after["compatibilityKey"].startswith(game.get("version", "0") + "|protocol:4|map:duel"), after
    assert "lockstep" in error(r[4]) and "deterministic" in error(r[4])            # refused before the mode is explicit
    written = payload(r[6])
    assert written["ok"] and written["queues"] == 2 and written["leaderboards"] == 2 and "serve --config online/online.json" in written["serve"], written
    got = payload(r[7])
    cfg = got["config"]
    assert cfg["game"] == game["id"] and cfg["saves"] == {"slots": 4, "maxBytes": 65536}
    assert cfg["queues"][0]["allocate"]["map"]["slotTeams"] == [1, 2] and cfg["queues"][1]["mode"] == "authoritative"
    assert got["metaConfig"]["boards"] == {"rating": {"update": "latest"}, "arcade": {"update": "best"}}, got["metaConfig"]
    assert cfg["parties"] == {"maxSize": 4} and cfg["voice"] == {"relays": ["voice.example.com:27030"], "ticketMinutes": 120}, cfg
    assert "--voice-tool aiverse_voicerelay" in written["serve"], written
    online_server.parse_config(cfg)                                                  # the reference server accepts it
    assert "board missing" in error(r[8])
    assert "escapes" in error(r[9]) or "project-relative" in error(r[9])
    assert payload(r[11])["configured"] is False
    assert game.get("online", {}) == {}
    assert "voice needs parties" in error(r[12])
    # Narrow lobby edits must preserve queues, voice, custom limits and the meta service.
    initial = payload(run(project, [call("online_rooms_get")])[0])
    assert initial["maxSize"] == 4 and not initial["publicRooms"] and initial["revision"]
    assert initial["queues"][0] == {"id": "duel", "mode": "lockstep", "teams": 2, "teamSize": 1, "external": True, "managed": False}
    def rooms(size, public, revision=initial["revision"]):
        return call("online_rooms_set", maxSize=size, publicRooms=public, expectedRevision=revision)
    edits = run(project, [rooms(65, True), rooms(3.5, True), rooms(4, "yes"), rooms(6, True),
                          rooms(2, False), call("online_rooms_get"), call("online_server_config_get")])
    for failed in edits[:3]:
        assert failed.get("isError")
    saved = payload(edits[3])
    assert saved["maxSize"] == 6 and saved["publicRooms"] and saved["revision"] != initial["revision"]
    assert "changed" in error(edits[4])
    assert payload(edits[5]) == saved
    assert payload(edits[6]) == dict(got, config=dict(cfg, parties={"maxSize": 6, "publicRooms": True}))
    assert online_server.parse_config(payload(edits[6])["config"])["publicRooms"]
    closed = payload(run(project, [rooms(4, False, saved["revision"])])[0])
    assert closed["publicRooms"] is False
    assert payload(run(project, [call("online_rooms_get")])[0]) == closed
    def host(q):
        return call("online_rooms_set", queueId=q, managed=True, expectedRevision=closed["revision"])
    changes = run(project, [host("duel"), host("missing"), host("coop"), host("coop"), call("online_server_config_get")])
    assert changes[0].get("isError") and changes[1].get("isError") and changes[3].get("isError")
    assert payload(changes[2])["queues"][1]["managed"]
    assert online_server.parse_config(payload(changes[4])["config"])["queues"]["coop"]["managed"]
    print("PASS Studio managed queue routing and external server conflict")
    node = dict(id="east",recovery=True,region="us-east",address="play.example.com:27017",control="control.example.com:27018",drain=False)
    args = run(project, [call("online_server_config_set", queues=[dict(queue,servers=[])], leaderboards=boards),
                         call("online_rooms_get")])
    revision = payload(args[1])["revision"]
    def fleet(nodes):
        return call("online_rooms_set", queueId="duel", fleet=nodes, expectedRevision=revision)
    replies = run(project, [fleet([node,node]),fleet([dict(node,control="bad")]),fleet([node]),
                            fleet([]),call("online_server_config_get"),call("online_fleet_status")])
    assert replies[0].get("isError") and replies[1].get("isError") and replies[3].get("isError")
    assert payload(replies[2])["queues"][0]["fleet"] == [node]
    assert online_server.parse_config(payload(replies[4])["config"])["queues"]["duel"]["fleet"] == [node]
    assert not payload(replies[5])["fresh"]
    telemetry=project/"online"/"fleet-status.json"
    snapshot={"schema":1,"at":int(time.time()*1000),"nodes":[dict(node,queue="duel",running=1,capacity=4,state="ready",worker="running",cpuTenths=123,rssKiB=4096,checkpoints=1,recovering=2)]}
    telemetry.write_text(json.dumps(snapshot))
    current=payload(run(project,[call("online_fleet_status")])[0])
    assert current["fresh"] and current["nodes"][0]["running"]==1 and "control" not in current["nodes"][0]
    assert current["nodes"][0]["cpuTenths"]==123 and current["nodes"][0]["rssKiB"]==4096
    assert current["nodes"][0]["checkpoints"]==1 and current["nodes"][0]["recovering"]==2
    print("PASS Studio recovery journal counters")
    snapshot["at"]-=30000
    telemetry.write_text(json.dumps(snapshot))
    assert not payload(run(project,[call("online_fleet_status")])[0])["fresh"]
    print("PASS Studio fleet registration, duplicate rejection, revision guard and missing telemetry")
    fresh = Path(tmp) / "new-game"
    fresh.mkdir()
    (fresh / "game.json").write_text('{"name":"Lobby","id":"lobby","rules":"rules.json"}')
    (fresh / "rules.json").write_text('{"types":{"unit":{}}}')
    empty = payload(run(fresh, [call("online_rooms_get")])[0])
    assert empty["maxSize"] == 0 and not empty["queues"]
    assert payload(run(fresh, [rooms(3, True, empty["revision"])])[0])["maxSize"] == 3
    assert online_server.parse_config(json.loads((fresh / "online/online.json").read_text(encoding="utf-8")))["publicRooms"]
    print("PASS Studio lobby settings: fresh project, revision conflict, read-back and config preservation")
    print("online_mcp: ok (project block, https rule, lockstep refusal, parties and voice, config written and accepted by server.py)")
