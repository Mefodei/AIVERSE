"""Run against the built standalone Workspace and a disposable copy of skirmish."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def hero_fixture(game):
    """Two equal starting heroes. The project grants 50 HP and one armor per level."""
    path = game / "rules.json"
    rules = path.read_text().replace('"noStructures"', '"noUnits"', 1)
    definition = dict(levels=[100, 300], perLevel=[dict(stat="maxHp", add=50), dict(stat="armor", add=1)])
    path.write_text(rules.replace('"footman": {', '"footman": {"hero":' + json.dumps(definition) + ',', 1))
    arena = dict(name="Progression", size=[24, 24], players=[dict(name="A", team=1), dict(name="B", team=2)],
                 entities=[dict(type="footman", owner=i, pos=[10+i, 12]) for i in [1, 2]])
    (game / "maps/valley.json").write_text(json.dumps(arena))
    return game


def wave_fixture(game):
    path = game / "rules.json"
    rules = path.read_text().replace('"footman": {','"footman": {"bounty":{"gold":10},',1)
    path.write_text(rules)
    path = game / "maps/valley.json"
    arena = json.loads(path.read_bytes())
    # Different sides make selecting the first entity in both legs observable.
    arena["waves"] = [dict(player=i, time=start, every=interval, repeats=2, at=[8, 8],
                           spawn=[dict(type="footman",count=count)])
                      for i, start, interval, count in [(1, 12, 24, 8), (2, 10, 20, 4)]]
    path.write_text(json.dumps(arena))
    return game


def verify(server, engine, game, *, full=False, heroes=False, waves=False):
    snapshot = game.parent / "difficulty-snapshot.json"
    proc = subprocess.Popen([server, "--no-editor", "--engine", engine, "--port", "0", "--game", str(game)],
                            env=dict(os.environ,AIVERSE_DIFFICULTY_REPORT=str(snapshot.resolve())),
                            stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, encoding="utf-8")

    def call(name, fail=False, **args):
        request = dict(jsonrpc="2.0", id=1, method="tools/call", params={"name": name, "arguments": args})
        print(json.dumps(request), file=proc.stdin, flush=True)
        for line in proc.stdout:
            if not line.startswith("{"):
                continue
            reply = json.loads(line)
            if reply.get("id") != 1:
                continue
            result = reply["result"]
            text = result["content"][0]["text"]
            assert bool(result.get("isError")) == fail, (name, text[:180])
            return text if fail else json.loads(text)
        raise AssertionError("MCP closed")

    try:
        path = game / "game.json"
        original = path.read_bytes()
        if waves:
            args = dict(profile="average", seed=1, previewOnly=True)
            grid = dict(thinkTicks=[6, 12], waveCountPercent=[75], waveIntervalPercent=[150], rewardPercent=[120])
            result = call("balance_curve_trial", **args, tuning=grid, preset="variant1")
            expected = dict(thinkTicks=6, firstWaveTime=15, firstWaveInterval=30, firstWaveSize=3,
                            firstBountyType="footman", firstBountyValue=12)
            mirrored = dict(expected, firstWaveTime=18, firstWaveInterval=36, firstWaveSize=6)
            assert result["checks"] == [expected, mirrored], result
            control = call("balance_curve_trial", **args, tuning=dict(thinkTicks=[6,12]), preset="variant2")
            baseline = dict(expected,thinkTicks=12,firstWaveTime=10,firstWaveInterval=20,firstWaveSize=4,firstBountyValue=10)
            original_first = dict(baseline, firstWaveTime=12, firstWaveInterval=24, firstWaveSize=8)
            assert control["checks"] == [baseline, original_first], control
            print("PASS mirrored opponent timing, wave count, bounty and isolated control")
            return
        if heroes:
            args = dict(profile="average", preset="normal", seed=7, seconds=100)
            def trial(**options):
                return call("balance_curve_trial", **args, **options)
            for value in (0, 4, 256, True, 2.5):
                trial(heroLevel=value, previewOnly=True, fail=True)
            plain = trial(previewOnly=True)
            boosted = trial(heroLevel=3, previewOnly=True)
            assert boosted["outcomes"] == [] and len(boosted["heroes"]) == 2
            assert plain["heroes"] == trial(previewOnly=True)["heroes"]
            for side in range(2):
                start, = plain["heroes"][side]
                end, = boosted["heroes"][side]
                assert start["level"] == 1 and start["xp"] == 0
                assert end["level"] == 3 and end["xp"] == 300
                assert end["initialMaxHp"] == start["maxHp"] == 420
                assert end["maxHp"] == end["hp"] == 520 and end["armor"] == start["armor"]+2, end
            base = trial(heroLevel=1)
            measured = trial(heroLevel=3)
            assert measured["heroes"] == boosted["heroes"]
            print("Hero paired outcomes", base["outcomes"], measured["outcomes"], flush=True)
            assert base["outcomes"] == ["draw", "draw"]
            assert measured["outcomes"] == ["win", "win"]
            assert plain["heroes"] == trial(previewOnly=True)["heroes"]
            tuning = dict(hpPercent=[70, 150])
            variants = call("balance_curve_catalog", tuning=tuning)["settings"]
            assert list(variants) == ["variant1", "variant2"]
            for variant, hp, result in (("variant1", 70, "win"), ("variant2", 150, "loss")):
                pair = call("balance_curve_trial", **dict(args, tuning=tuning, preset=variant))
                assert pair["settings"]["hpPercent"] == hp and pair["outcomes"] == [result]*2, pair
                print("Tuned opponent HP", hp, pair["outcomes"], flush=True)
            assert path.read_bytes() == original
            return
        spec = dict(curve=[[1, .2], [4, .8]], maxStep=1, presets=[
            dict(id="gentle", losses=2, matches=10), dict(id="expert", losses=8, matches=10)])
        initial = call("balance_curve_get")
        catalog = call("balance_curve_catalog")
        assert len(catalog["templates"]) == len(catalog["profiles"]) == 10
        assert all(len(t["values"]) == 11 and t["descriptionRu"] and t["descriptionEn"] for t in catalog["templates"])
        for policy in [None, dict(mode="bad"), dict(mode="smart", weights=[1]*5),
                       dict(mode="level", step=True), dict(mode="rating", excluded=[5])]:
            call("balance_curve_preview", fail=True, spec=dict(spec, policy=policy))
        spec["policy"] = dict(mode="power", excluded=[4])
        obs = dict(powerPercent=150)
        def probe(**kw):
            return call("balance_curve_evaluate", **dict(dict(spec=spec, level=1, observation=obs), **kw))
        build = {key: [100, 100] for key in ("equipment", "skills", "team", "economy", "form")}
        build["equipment"] = [150, 100]
        assert probe(observation=dict(build=build))["powerPercent"] == 115
        probe(observation=dict(build=build, powerPercent=50), fail=True)
        probe(observation=dict(build=dict(build, skills=[10, 0])), fail=True)
        first = probe()
        assert first["target"] == 250 and first["preset"] == "gentle"
        assert probe(state=first["state"], checkpoint=2)["target"] == 300
        assert probe(level=4)["offset"] == 0
        assert probe(observation=dict(obs, ranked=True))["preset"] is None
        probe(state=first["state"], fail=True)
        probe(observation=dict(games=1, wins=2), fail=True)
        samples = [dict(id="a", losses=20, matches=100), dict(id="b", losses=24, matches=100)]
        assert probe(spec=dict(spec, presets=samples))["preset"] == "b"
        call("balance_curve_trial", fail=True, profile="unknown", preset="easy")
        call("balance_curve_trial", fail=True, profile="average", preset="variant1",
             tuning=dict(waveCountPercent=[80,120]), previewOnly=True)
        call("balance_curve_trial", fail=True, profile="average", preset="normal", heroLevel=2, previewOnly=True)
        revisions = set()
        for preset in catalog["opponents"]:
            # CTest covers both starts, all three opponents and the timeout path.
            # The extended suite allows matches to reach a decisive outcome.
            trial = call("balance_curve_trial", profile="average", preset=preset, seed=7, seconds=900 if full else 1)
            if not full:
                assert trial["outcomes"] == ["timeout", "timeout"]
            assert len(trial["outcomes"]) == 2 and set(trial["outcomes"]) <= {"win","loss","timeout","draw"}
            revisions.add(trial["revision"])
            print("Mirrored", preset, trial["outcomes"], flush=True)
        assert len(revisions) == 1
        example = Path(engine) / "examples/libraries/app/difficulty-profiles.json"
        campaign = json.loads(example.read_bytes())
        demo = json.loads((example.parent / "difficulty-search.json").read_bytes())
        heat = call("balance_curve_preview", spec=demo)
        assert set(p["heat"] for p in heat["levels"]) == {"target","near","hard","easy","sensitive"}
        assert heat["tuning"] == demo["tuning"] and heat["levels"][7]["comparisonLevel"] == 3
        plan = call("balance_curve_preview", spec=campaign)["levels"]
        assert [p["profile"] for p in plan] == ["novice"]*3 + ["average"]*5 + ["expert"]*3
        assert [p["heroLevel"] for p in plan] == [1]*3 + [2]*5 + [3]*3
        assert probe(spec=campaign, level=11)["excluded"]
        assert probe(spec=campaign, level=6, observation=dict(wins=9, games=10))["offset"] == 15
        params = dict(expectedVersion=initial["version"], spec=spec)
        report = call("balance_curve_preview", spec=spec)
        assert [x["preset"] for x in report["levels"]] == ["gentle"]*2 + ["expert"]*2
        call("balance_curve_set", fail=True, **dict(params, spec=dict(spec, curve=[[2, 1]])))
        call("balance_curve_set", fail=True, **dict(params, spec=dict(spec, seeds=[1])))
        assert path.read_bytes() == original
        saved = call("balance_curve_set", **params)
        assert call("balance_curve_evaluate", level=1, observation=obs) == first
        assert saved == call("balance_curve_get") and saved["spec"] == spec
        assert json.loads(path.read_bytes())["difficultyCurve"]["presets"] == ["gentle"]*2 + ["expert"]*2
        call("balance_curve_set", fail=True, **params)
        for direction, state in (("undo", initial), ("redo", saved)):
            history = call("project_history_status")
            call("project_history_step", direction=direction, expectedVersion=history["version"])
            assert call("balance_curve_get") == state
        band = dict(presets=spec["presets"], rules=[[.1, .3], [.7, .9]])
        assert call("balance_curve_preview", spec=band)["allInRange"]
        assert len(call("balance_curve_preview", spec=dict(band, rules=band["rules"]*512))["levels"]) == 1024
        targets = dict(curve=spec["curve"], presets=[], policy=spec["policy"])
        report = call("balance_curve_preview", spec=targets)
        assert report["targetsOnly"] and all(r["preset"] is None for r in report["levels"])
        draft = call("balance_curve_set", spec=targets, expectedVersion=saved["version"])
        assert draft["presets"] == [] and call("balance_curve_get")["spec"] == targets
        assert call("balance_curve_evaluate", level=1, observation=obs)["target"] == 250
        saved_campaign = call("balance_curve_set", spec=campaign, expectedVersion=draft["version"])
        assert call("balance_curve_get")["spec"] == campaign
        grid = dict(hpPercent=[70, 150], thinkTicks=[10, 6])
        settings = call("balance_curve_catalog", tuning=grid)["settings"]
        assert [p["hpPercent"] for p in settings.values()] == [70,150,150,70]
        for invalid in [dict(hpPercent=[120]),dict(hpPercent=[80,80]),dict(other=[10,30]),
                        dict(hpPercent=[9,110]),dict(thinkTicks=list(range(1,34)))]:
            call("balance_curve_catalog", tuning=invalid, fail=True)
        series = dict(curve=[[1,.1],[4,.9]], tuning=grid, presets=[
            dict(id=key, matches=20, losses=lost) for key,lost in zip(settings,[2,7,12,18])])
        call("balance_curve_preview", spec=dict(series,presets=series["presets"][::-1]), fail=True)
        tuned = call("balance_curve_set", spec=series, expectedVersion=saved_campaign["version"])
        assert tuned["settings"] == settings and tuned == call("balance_curve_get")
        assert call("balance_curve_evaluate",level=4,observation={})["settings"] == settings["variant4"]
        assert "settings" not in call("balance_curve_evaluate",level=4,observation=dict(ranked=True))
        forecast = dict(players=200, cost=2, initial=4, reward=1, maxAttempts=3)
        alternative = dict(spec, forecast=forecast)
        before = call("balance_curve_study", spec=alternative, source="measured")
        assert before["levels"][0]["rate"] == .2 and before["forecast"]["players"] == 200
        call("balance_curve_preview", spec=dict(spec,forecast={"maxAttempts":True}), fail=True)
        def change(doc, action, **opts):
            return call("balance_curve_experiment", action=action, expectedVersion=doc["version"], **opts)
        start = dict(id="campaign_01", percentB=40, spec=alternative)
        change(tuned,"start",**dict(start,percentB=100),fail=True)
        change(tuned,"start",**dict(start,spec=targets),fail=True)
        active = change(tuned,"start",**start)
        assert call("balance_curve_get")==active
        change(tuned,"promote",fail=True)
        call("balance_curve_set",fail=True,spec=spec,expectedVersion=active["version"])
        assert call("balance_curve_evaluate",level=1,arm="A",observation={})["preset"]=="variant1"
        assert call("balance_curve_evaluate",level=1,arm="B",observation={})["preset"]=="gentle"
        assert call("balance_curve_evaluate",level=1,arm="B",observation=dict(ranked=True))["preset"] is None
        example = json.loads((Path(engine)/"examples/libraries/app/difficulty-study.json").read_bytes())
        payload = dict(example,expectedVersion=active["version"],source="B")
        remote = dict(server=True,source="B",expectedVersion=active["version"])
        call("balance_curve_study",fail=True,**remote)
        for extra in (dict(rows=[]),dict(spec=alternative),dict(experimentId="campaign_01"),
                      dict(expectedVersion=tuned["version"]),dict(path="other")):
            call("balance_curve_study",fail=True,**dict(remote,**extra))
        fixture = os.environ.get("AIVERSE_TEST_DIFFICULTY_REPORT")
        if fixture:
            snapshot.write_bytes(subprocess.check_output([fixture,str(path)]))
            actual = call("balance_curve_study",**remote)
            assert actual["capturedAt"] > 0 and len(actual["levels"]) == 4
            for stage in actual["levels"]:
                assert sum(r["players"] for r in stage["observed"].values()) == 400
            assert "synthetic-" not in snapshot.read_text()
            previous = json.loads(snapshot.read_bytes())
            assert call("balance_curve_study",**remote)==actual
            for bad in (dict(plan="wrong"),dict(gameId="other"),dict(capturedAt=1),dict(experimentId="stale"),
                        dict(privateId="SECRET"),dict(rows=[dict(previous["rows"][0],playerId="SECRET")])):
                snapshot.write_text(json.dumps(dict(previous,**bad)))
                error = call("balance_curve_study",fail=True,**remote)
                assert "SECRET" not in error
            snapshot.write_text(json.dumps(previous))
            print("PASS native Meta to Workspace snapshot, 400 players, repeated reads, scope and freshness")
        study = call("balance_curve_study",**payload)
        assert study["levels"][0]["observed"]["A"]["signal"]=="ease"
        assert study["levels"][0]["rate"]==.1 and study["levels"][0]["observed"]["B"]["signal"]=="hold"
        for patch in (dict(experimentId="other"),dict(rows=[]),dict(spec=alternative),
                      dict(rows=[dict(payload["rows"][0],playerId="unexpected")])):
            call("balance_curve_study",fail=True,**dict(payload,**patch))
        assert change(active,"rollback")==tuned
        active=change(tuned,"start",**start)
        promoted=change(active,"promote")
        call("balance_curve_study",fail=True,server=True,expectedVersion=promoted["version"])
        assert promoted["canRollback"] and promoted["spec"]==alternative
        assert call("balance_curve_study",source="measured")==before
        call("balance_curve_evaluate",level=1,arm="B",observation={},fail=True)
        assert change(promoted,"rollback")==tuned
        active=change(tuned,"start",**start)
        final=change(change(active,"promote"),"finish")
        change(final,"rollback",fail=True)
        tuned=call("balance_curve_set",spec=series,expectedVersion=final["version"])
        print("PASS campaign forecast, aggregate validation, A/B, ranked exclusion, promotion and both rollbacks")
        path.write_bytes(path.read_bytes() + b"\n")
        external = path.read_bytes()
        call("balance_curve_set", fail=True, expectedVersion=tuned["version"], spec=band)
        assert path.read_bytes() == external
        print("PASS curve and rules, 1024 levels, validation, save, undo/redo, stale and external conflicts")
    finally:
        proc.stdin.close()
        proc.wait(timeout=20)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(os.environ.get("AIVERSE_TEMPLATES_DIR") or Path.home() / ".aiverse/packages/templates")
        verify(*sys.argv[1:3], shutil.copytree(root / "skirmish", Path(tmp) / "game"),
               full="--full" in sys.argv[3:])
        verify(*sys.argv[1:3], hero_fixture(shutil.copytree(root / "skirmish", Path(tmp) / "heroes")), heroes=True)
        arena = hero_fixture(shutil.copytree(root / "skirmish", Path(tmp) / "waves"))
        verify(*sys.argv[1:3], wave_fixture(arena), waves=True)
