"""Native stdio MCP acceptance for world persistence and retained job receipts."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import time

server, engine = sys.argv[1:]
with tempfile.TemporaryDirectory(prefix="aiverse-world-mcp-") as tmp:
    root = Path(tmp)
    (root / "game.json").write_text(json.dumps({"name":"World persistence fixture","module":"actor","rules":"rules.json","maps":[{"name":"Map","file":"map.json"}]}))
    (root / "rules.json").write_text(json.dumps({"actor":{"tickRate":60,"maxPlayers":2,"mode":"deathmatch"},"regionOwnership":{}}))
    (root / "map.json").write_text(json.dumps({"players":[{"team":1},{"team":2}],"spawns":[[4,2,4],[8,2,4]],"colliders":[]}))
    proc = subprocess.Popen([server,"--no-editor","--port","0","--engine",engine],stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
    timer = threading.Timer(110,proc.kill)
    timer.start()
    seq = 0
    def request(method, params):
        global seq
        seq += 1
        proc.stdin.write(json.dumps({"jsonrpc":"2.0","id":seq,"method":method,"params":params})+"\n")
        proc.stdin.flush()
        line = proc.stdout.readline()
        assert line, "MCP exited or timed out"
        response = json.loads(line)
        assert response.get("id")==seq and "error" not in response, response
        return response["result"]
    def call(name,error=False,**args):
        result=request("tools/call",{"name":name,"arguments":args})
        assert bool(result.get("isError"))==error,result
        return json.loads(result["content"][0]["text"])
    def job(op, **args):
        ticket=call("world_job_start",operation=op,params=args)["id"]
        assert call("world_job_status")["id"]==ticket
        call("world_job_start",error=True,operation="world_save_list",params={})
        deadline=time.monotonic()+60
        while True:
            state=call("world_job_status",id=ticket)
            if state["state"]!="running":
                break
            assert time.monotonic()<deadline,state
            time.sleep(.02)
        assert state["state"]=="succeeded",state
        assert call("world_job_status",id=ticket)["result"]==state["result"]
        assert call("world_job_release",id=ticket)["released"]
        return state["result"]
    try:
        request("initialize",{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"world-test","version":"1"}})
        names={x["name"] for x in request("tools/list",{})["tools"]}
        required={"world_save_"+s for s in ("list","create","status","page","checkpoint","backups","retention_preview","retention_apply","fork")}
        required|={"world_job_"+s for s in ("start","status","cancel","release")}
        required|={"world_simulation_lod_"+s for s in ("get","validate","set")}
        required|={"world_region_residency_"+s for s in ("get","validate","set")}
        assert required<=names, required-names
        assert call("open_game",game=tmp).get("ok")
        assert call("world_save_list")["worlds"]==[]
        world="00000000000000000000000000000001"
        fork="00000000000000000000000000000002"
        args={"world":world,"seed":"1"}
        created=job("world_save_create",**args)
        assert created["generation"]=="1" and created["live"]==2,created
        assert job("world_save_status",**args)["revision"]==created["revision"]
        page=job("world_save_page",**args,bootstrap=True,expectedRevision=created["revision"],after="0",limit="100")
        assert len(page["records"])==2 and not page["resetRequired"],page
        checkpoint=job("world_save_checkpoint",**args,retainRevisions="0")
        assert checkpoint["generation"]=="2",checkpoint
        assert checkpoint["handoff"]=={"worldId":world,"seed":"1","minimumTick":0}
        assert job("world_save_status",**args)["handoff"]==checkpoint["handoff"]
        print("PASS authority handoff metadata from verified checkpoint")
        catalog=job("world_save_backups",**args,verify=True)
        assert catalog["complete"] and all(b["status"]=="recoverable" for b in catalog["backups"]),catalog
        assert job("world_save_fork",**args,generation="1",newWorld=fork)["ok"]
        assert job("world_save_status",world=fork,seed="1")["live"]==2
        plan=job("world_save_retention_preview",**args,keepPrevious="0",maxBytes="0")
        assert plan["valid"] and plan["removeGenerations"]==["1"],plan
        refused=job("world_save_retention_apply",**args,keepPrevious="0",maxBytes="0",expectedGenerations=["999"])
        assert not refused["ok"] and not refused["removed"],refused
        result=job("world_save_retention_apply",**args,keepPrevious="0",maxBytes="0",expectedGenerations=plan["removeGenerations"])
        assert result["ok"] and result["removed"]==["1"],result
        assert set(call("world_save_list")["worlds"])=={world,fork}
        pools=call("world_save_pool_status")
        assert not pools["pools"]
        if pools["available"]:
            import os
            import signal
            import socket
            def free_pair(used):
                for _ in range(50):
                    with socket.socket(type=socket.SOCK_DGRAM) as udp, socket.socket() as tcp:
                        udp.bind(("127.0.0.1",0))
                        port=udp.getsockname()[1]
                        if port>=65535 or any(abs(port-n)<2 for n in used):
                            continue
                        try:
                            tcp.bind(("127.0.0.1",port+1))
                            return port
                        except OSError:
                            pass
                raise AssertionError("no loopback port pair")
            first=free_pair([])
            second=free_pair([first])
            launch=dict(**args,minimumTick=0,primary=first,standby=second)
            pool=call("world_save_pool_start",**launch)
            call("world_save_pool_start",error=True,**launch)
            call("world_save_pool_start",error=True,**dict(launch,world=fork))
            call("world_save_pool_stop",error=True,id="unknown")
            def monitor(predicate,timeout=15):
                deadline=time.monotonic()+timeout
                while True:
                    pair=next(p for p in call("world_save_pool_status")["pools"] if p["id"]==pool["id"])
                    if predicate(*pair["workers"]):
                        return pair["workers"]
                    assert time.monotonic()<deadline,pair
                    time.sleep(.1)
            owner,spare=monitor(lambda a,b:a["state"]=="active" and a["tick"]>0 and b["state"]=="standby")
            assert owner["pid"]>1 and spare["pid"]>1
            os.kill(owner["pid"],signal.SIGKILL)
            spare2,owner2=monitor(lambda a,b:b["state"]=="active" and b["tick"]>owner["tick"] and a["state"]=="standby")
            assert owner2["pid"]==spare["pid"] and spare2["starts"]==2
            call("world_save_pool_restart",id=pool["id"],port=second)
            owner3,spare3=monitor(lambda a,b:a["state"]=="active" and a["tick"]>owner2["tick"] and b["state"]=="standby")
            assert spare3["starts"]==2 and owner3["pid"]==spare2["pid"]
            assert spare3["pid"]>1
            os.kill(spare3["pid"],signal.SIGSTOP)
            live,replacement=monitor(lambda a,b:b["state"]=="standby" and b["starts"]>spare3["starts"],25)
            assert live["pid"]==owner3["pid"] and live["tick"]>owner3["tick"] and replacement["reason"]=="timeout"
            print("PASS authority pool frozen standby replacement without owner interruption")
            call("world_save_pool_stop",id=pool["id"])
            monitor(lambda a,b:a["state"]==b["state"]=="stopped" and not a["pid"] and not b["pid"])
            assert job("world_save_status",**args)["tick"]>=owner3["tick"]
            print("PASS authority pool crash promotion, reserve replacement, operator restart, stop and offline reopen")
            pool=call("world_save_pool_start",**dict(launch,seed="2"))
            monitor(lambda a,b:a["state"]=="failed",40)
            call("world_save_pool_stop",id=pool["id"])
            monitor(lambda a,b:a["state"]==b["state"]=="stopped")
            print("PASS authority pool repeated startup failure limit")
        initial=call("world_simulation_lod_get")
        assert not initial["authored"] and not initial["enabled"]
        keys=("enabled","hotCells","warmCells","warmTicks","coldTicks")
        old={k:initial[k] for k in keys}
        config=dict(enabled=True,hotCells=1,warmCells=3,warmTicks=4,coldTicks=16)
        assert call("world_simulation_lod_validate",config=config)==config
        for invalid in (dict(coldTicks=0),dict(hotCells=20,warmCells=1),dict(warmTicks=1.5)):
            call("world_simulation_lod_validate",error=True,config=invalid)
        assert call("world_simulation_lod_set",expected=old,config=config)["requiresRestart"]
        call("world_simulation_lod_set",error=True,expected=old,config=old)
        assert call("open_game",game=tmp).get("ok")
        saved=call("world_simulation_lod_get")
        assert saved["authored"] and {k:saved[k] for k in keys}==config
        residency=call("world_region_residency_get")
        assert not residency["enabled"] and residency["requiresRestart"],residency
        rkeys=("enabled","radius","maxTransitionsPerTick")
        rold={k:residency[k] for k in rkeys}
        rconfig=dict(enabled=True,radius=3,maxTransitionsPerTick=2)
        assert call("world_region_residency_validate",config=rconfig)==rconfig
        for invalid in (dict(radius=0),dict(radius=65),dict(maxTransitionsPerTick=17),dict(speed=1),dict(enabled=1)):
            call("world_region_residency_validate",error=True,config=invalid)
        assert call("world_region_residency_set",expected=rold,config=rconfig)["ownership"]
        call("world_region_residency_set",error=True,expected=rold,config=rold)
        assert call("open_game",game=tmp).get("ok")
        rsaved=call("world_region_residency_get")
        assert rsaved["ownership"] and {k:rsaved[k] for k in rkeys}==rconfig,rsaved
        proc.stdin.close()
        assert proc.wait(timeout=10)==0
        print("World persistence MCP stdio: PASS")
    finally:
        timer.cancel()
        if proc.poll() is None:
            proc.kill()
        proc.wait()
