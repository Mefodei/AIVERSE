"""Exercise UI sprites through the real stdio host, including no-clobber and traversal checks."""
import base64
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def call(binary, engine, root, operations):
    requests = [{"jsonrpc":"2.0", "id":0, "method":"initialize", "params":{}}]
    for index, (name, args) in enumerate([("open_game", {"game":str(root)}), *operations], 1):
        requests.append({"jsonrpc":"2.0", "id":index, "method":"tools/call",
                         "params":{"name":name, "arguments":args}})
    result = subprocess.run([binary, "--engine", engine, "--no-editor", "--port", "0"],
                            input="".join(json.dumps(r)+"\n" for r in requests),
                            text=True, capture_output=True, timeout=60, check=True)
    replies = {r["id"]:r["result"] for r in map(json.loads, result.stdout.splitlines())}
    assert not replies[1].get("isError")
    return [replies[i] for i in range(2,len(requests))]


def verify_patch_export(pack, parts):
    expected = {"sprites.png", "sprites.rcss", "sprites.json", "patch.png"}
    assert (pack/"patch.png").read_bytes().startswith(b"\x89PNG\r\n\x1a\n")
    assert "patch.png" in (pack/"sprites.rcss").read_text()
    for key, part in parts.items():
        assert part["file"] == f"part-{key}.png"
        assert (pack/part["file"]).read_bytes().startswith(b"\x89PNG\r\n\x1a\n")
        expected.add(part["file"])
    assert {p.name for p in pack.iterdir()} == expected


def verify_frame(binary, engine, game):
    component = dict(kind="frame", width=412, height=197, border="#3344ff",
                     surface="#112234", transparent=True, horizontal="round", vertical="repeat",
                     centerMode="mirror")
    recipe = dict(style="illustrated", variant=1, seed=42, component=component)
    pack = game/"ui/sprites/frame"
    preview, = call(binary, engine, game, [("ui_sprites_preview", recipe)])
    assert not preview.get("isError") and not pack.exists()
    png, info = preview["content"]
    metadata = json.loads(info["text"])
    parts = metadata["parts"]
    assert len(parts) == 17
    assert parts["top-west"]["mode"] == "round-x"
    assert parts["left-north"]["mode"] == "repeat-y"
    assert parts["center"]["file"] == "part-center.png" and parts["center"]["mode"] == "hidden"
    pixels = base64.b64decode(png["data"])
    assert struct.unpack_from(">II", pixels, 16) == (412, 197)

    invalid = [dict(kind="unknown"), dict(width=4097), dict(height=0), dict(width=3.5),
               dict(border="#3344fg"), dict(surface="red"), dict(transparent="true"),
               dict(horizontal="invalid"), dict(vertical=1), dict(centerMode="hidden")]
    create = "ui_sprites_create"
    saved, *errors = call(binary, engine, game, [
        (create, dict(recipe, name="frame")),
        *[(create, dict(recipe, name="bad", component=dict(component, **change))) for change in invalid],
        (create, dict(recipe, name="bad", component=None)),
        (create, dict(recipe, name="bad", scale=2, component=dict(component, width=2049)))])
    assert not saved.get("isError") and all(r.get("isError") for r in errors)
    assert not (game/"ui/sprites/bad").exists()
    created = json.loads(saved["content"][0]["text"])
    assert created.pop("stylesheet") == "ui/sprites/frame/sprites.rcss"
    assert created == metadata == json.loads((pack/"sprites.json").read_text())
    assert (pack/"sprites.png").read_bytes() == pixels
    verify_patch_export(pack, parts)
    css = (pack/"sprites.rcss").read_text()
    assert "patch(kit-frame-outer, kit-frame-inner, round, repeat, hidden, kit-frame-crest, kit-frame-fill)" in css
    print("PASS modular frame preview, 17 part PNGs, exact export and option validation")


def verify_button(binary, engine, game):
    component = dict(kind="button", width=265, height=81, horizontal="stretch",
                     vertical="repeat", centerMode="mirror")
    recipe = dict(style="modern", component=component)
    create = "ui_sprites_create"
    preview, saved, checkbox, invalid = call(binary, engine, game, [
        ("ui_sprites_preview", recipe), (create, dict(recipe, name="button")),
        (create, dict(style="flat", name="check", component=dict(kind="checkbox"))),
        (create, dict(style="flat", name="bad", component=dict(kind="checkbox", horizontal="repeat")))])
    assert not any(r.get("isError") for r in (preview, saved, checkbox))
    assert invalid.get("isError") and not (game/"ui/sprites/bad").exists()
    assert not (game/"ui/sprites/check/patch.png").exists()
    pack = game/"ui/sprites/button"
    png, info = preview["content"]
    assert (pack/"sprites.png").read_bytes() == base64.b64decode(png["data"])
    metadata = json.loads(info["text"])
    assert metadata == json.loads((pack/"sprites.json").read_text())
    parts = metadata["parts"]
    assert len(parts) == 9
    assert parts["top-face"]["mode"] == "fit"
    assert parts["middle-left"]["mode"] == "repeat-y"
    assert parts["middle-face"]["mode"] == "mirror-xy"
    verify_patch_export(pack, parts)
    print("PASS mixed button modes, 9 part PNGs, patch export and checkbox exclusion")


def verify_object_deformation(binary, engine, game):
    op = "object_deformation_preview"
    recipe = dict(box3dMeshPairs=True, box3dMeshCCD=True, box3dRestitution=.75, box3dMeshImpactLimit=7, box3dMeshImpactPolicy="continue", box3dMesh=True, box3dDynamic=True, box3dMass=2, box3dInertia=3, box3dGravity=0, collision=True, byHealth=True, points=[dict(x=-1, radius=.8, dx=0, dy=0, dz=-1, strength=.3)],
                  interiors=[dict(node="left", x=-1, threshold=.2), dict(node="right", x=1, threshold=.2)])
    calls = [(op, dict(recipe=recipe, hp=hp)) for hp in [1, .5, 0]]
    calls.extend((op, dict(recipe=bad)) for bad in [
        dict(points=[dict(radius=0)]), dict(points=[dict(strength=-1)]),
        dict(interiors=[dict(node="")]), dict(interiors=[dict(node="left", threshold=-1)])])
    replies = call(binary, engine, game, calls + [("rules_set", dict(path="types.unit.view.deformation", value=recipe))])
    assert all(r.get("isError") for r in replies[3:-1])
    assert not replies[-1].get("isError"), replies[-1]
    for i, reply in enumerate(replies[:3]):
        result = json.loads(reply["content"][0]["text"])
        assert [row["visible"] for row in result["interiors"]] == [i == 2, False]
    stored, = call(binary, engine, game, [("rules_get", dict(path="types.unit.view.deformation"))])
    assert json.loads(stored["content"][0]["text"])["value"] == recipe
    print("PASS 3D local interior thresholds, invalid controls and persisted recipe")


def verify_deformation(binary, engine, game):
    op = "sprite_deformation_preview"
    recipe = dict(x=.5, y=0, radius=.45, dx=0, dy=1, byHealth=True)
    pair = [dict(x=.25, y=.25, radius=.2, dx=1, dy=0),
            dict(x=.75, y=.75, radius=.2, dx=0, dy=-1)]
    dense = pair * 512 + [dict(x=.239, y=.291, radius=.3, dx=-.3, dy=.5)]
    sprite = dict(sheet="sprites/plate.png", mode="upright", size=[2,2], deformation=dict(points=pair, byHealth=True, columns=20, rows=5, box3dMeshPairs=True, box3dMeshCCD=True, box3dRestitution=.25, box3dMeshImpactLimit=32, box3dMeshImpactPolicy="continue", box3dMesh=True, box3dDynamic=True, box3dMass=2, box3dInertia=3, box3dGravity=0, collision=True))
    ops = [(op, dict(recipe=recipe, hp=hp)) for hp in [1, .5, 0]]
    ops += [(op, dict(recipe=dict(recipe, x=x))) for x in [0, 1]]
    ops += [(op, dict(recipe=dict(points=controls, byHealth=True), hp=hp))
            for controls, hp in [(pair, 0), (dense, 0), (dense, .5), (dense, 1)]]
    ops += [(op, dict(recipe=dict(recipe, **bad))) for bad in [
        dict(columns=1), dict(rows=49), dict(rows=4.5), dict(columns="20"), dict(rows=None), dict(columns=False),
        dict(radius=0), dict(y=-1), dict(dx=2), dict(byHealth=1), dict(radius="large"),
        dict(points=[]), dict(points=True), dict(points=pair+[None]), dict(points=pair+[dict(x=2)])]]
    replies = call(binary, engine, game, ops + [
        ("rules_set", dict(path="types.unit.sprite", value=sprite))])
    assert all(not r.get("isError") for r in replies[:9])
    assert all(r.get("isError") for r in replies[9:-1])
    assert not replies[-1].get("isError"), replies[-1]
    full, half, dent, left, right = [json.loads(r["content"][0]["text"]) for r in replies[:5]]
    multi, crowded, fading, intact = [json.loads(r["content"][0]["text"]) for r in replies[5:9]]
    assert multi["points"][29][2] > .25 and multi["points"][87][3] < .75
    assert multi["points"][58][2:] == [.5, .5]
    assert intact == full
    assert crowded["points"][29][2] > fading["points"][29][2] > .25
    for mesh in [full, half, dent, left, right, multi, crowded, fading, intact]:
        points, indices = mesh["points"], mesh["indices"]
        assert len(points) == 117 and len(indices) == 576
        assert [p[:2] for p in points] == [p[:2] for p in full["points"]]
        for i in range(0, len(indices), 3):
            a, b, c = [points[index][2:] for index in indices[i:i+3]]
            assert (b[0]-a[0])*(c[1]-a[1]) > (b[1]-a[1])*(c[0]-a[0])
    assert all(p[:2] == p[2:] for p in full["points"])
    assert abs(dent["points"][6][3]-.198) < .0001
    assert abs(half["points"][6][3]-.099) < .0001
    assert left["points"][0][3] > 0 and left["points"][12][3] == 0
    assert right["points"][12][3] > 0 and right["points"][0][3] == 0
    sizes = [{}, dict(rows=3), dict(columns=7), dict(columns=2, rows=2), dict(columns=20, rows=5),
             dict(columns=48, rows=2), dict(columns=2, rows=48), dict(columns=48, rows=48)]
    grids = call(binary, engine, game, [(op, dict(recipe=dict(points=pair, **size))) for size in sizes])
    for size, reply in zip(sizes, grids):
        assert not reply.get("isError"), reply
        mesh = json.loads(reply["content"][0]["text"])
        width, height = size.get("columns", 12), size.get("rows", 8)
        assert (mesh["columns"], mesh["rows"]) == (width, height)
        points, indices = mesh["points"], mesh["indices"]
        assert len(points) == (width + 1) * (height + 1)
        assert len(indices) == width * height * 6 and set(indices) == set(range(len(points)))
        for i, (u, v, _, _) in enumerate(points):
            row, col = divmod(i, width + 1)
            assert abs(u - col / width) < 1e-6 and abs(v - row / height) < 1e-6
        for i in range(0, len(indices), 3):
            a, b, c = [points[index][2:] for index in indices[i:i+3]]
            assert (b[0]-a[0])*(c[1]-a[1]) > (b[1]-a[1])*(c[0]-a[0])
    print("PASS sprite grids 2-48, independent axes, default grid, row-major UVs, winding and invalid sizes")
    reopened, = call(binary, engine, game, [("rules_get", dict(path="types.unit.sprite"))])
    assert json.loads(reopened["content"][0]["text"])["value"] == sprite
    print("PASS sprite deformation 1025 controls, topology, UV, damage, HP, invalid inputs and reopen")


def verify(binary, engine):
    with tempfile.TemporaryDirectory() as temp:
        game = Path(temp)
        (game/"game.json").write_text('{"name":"Sprites","rules":"rules.json"}')
        (game/"rules.json").write_text('{"types":{"unit":{}}}')
        verify_object_deformation(binary, engine, game)
        verify_deformation(binary, engine, game)
        recipe = dict(style="pixel", accent="#288BBB", scale=2)
        create = "ui_sprites_create"
        result = call(binary, engine, game, [
            ("ui_sprites_preview", recipe), (create, dict(recipe, name="demo")),
            (create, dict(style="relic", name="demo")), (create, dict(recipe, name="../escape")),
            (create, dict(recipe, name="bad", scale=1.5)), (create, dict(recipe, name="bad", accent="red")),
            (create, dict(recipe, name="bad", style="missing"))])
        assert all(r.get("isError") for r in result[2:])
        png, meta = result[0]["content"]
        pack = game/"ui/sprites/demo"
        assert not (pack/"patch.png").exists()
        assert (pack/"sprites.png").read_bytes() == base64.b64decode(png["data"])
        saved = json.loads((pack/"sprites.json").read_text())
        assert saved == json.loads(meta["text"]) and len(saved["sprites"]) == 19
        assert json.loads(result[1]["content"][0]["text"])["stylesheet"] == "ui/sprites/demo/sprites.rcss"
        assert sorted(p.name for p in (game/"ui/sprites").iterdir()) == ["demo"]
        assert not (game/"ui/escape").exists()
        reopened = call(binary, engine, game, [("game_file_read", {"path":"ui/sprites/demo/sprites.rcss"})])
        assert "ninepatch(kit-button" in reopened[0]["content"][0]["text"]
        preview = call(binary, engine, game, [("ui_sprites_preview", {"style":"auto"})])[0]
        png, info = preview["content"]
        meta = json.loads(info["text"])
        assert 0 <= meta["seed"] <= 4294967295 and "design" in meta
        result = call(binary, engine, game, [
            (create, dict(style="auto", seed=meta["seed"], name="replay")),
            *[(create, dict(style="auto", seed=seed, name="bad")) for seed in (-1, 2**32, 0.5, "23", None)],
            (create, dict(style="pixel", seed=123, name="bad"))])
        assert not result[0].get("isError") and all(r.get("isError") for r in result[1:])
        assert not (game/"ui/sprites/bad").exists()
        replay = game/"ui/sprites/replay"
        assert json.loads((replay/"sprites.json").read_text()) == meta
        assert (replay/"sprites.png").read_bytes() == base64.b64decode(png["data"])
        print("PASS automatic preview and exact seed replay across independent MCP processes")
        painted = dict(style="illustrated", variant=26, seed=17, expanded=True)
        result = call(binary, engine, game, [
            ("ui_sprites_preview", painted), (create, dict(painted, name="painted")),
            (create, dict(painted, expanded=1, name="bad")),
            *[(create, dict(painted, variant=v, name="bad")) for v in (0, 101, 2.5, "12", None)]])
        png, info = result[0]["content"]
        meta = json.loads(info["text"])
        assert meta["variant"] == 26 and meta["expanded"] and len(meta["sprites"]) == 59 and "kit-orb" in meta["sprites"]
        assert (game/"ui/sprites/painted/sprites.png").read_bytes() == base64.b64decode(png["data"])
        assert all(r.get("isError") for r in result[2:]) and not (game/"ui/sprites/bad").exists()
        print("PASS illustrated 50-resource export and expanded option type checks")
        verify_frame(binary, engine, game)
        verify_button(binary, engine, game)
        if sys.platform != "win32":
            (game/"ui/sprites").rename(game/"saved")
            (game/"ui/sprites").symlink_to(game/"saved", target_is_directory=True)
            refused = call(binary, engine, game, [(create, dict(recipe, name="redirect"))])
            assert refused[0]["isError"] and not (game/"saved/redirect").exists()
        print("PASS sprite preview, saved bytes, reopen, duplicate and invalid input checks")


if __name__ == "__main__":
    verify(*sys.argv[1:])
