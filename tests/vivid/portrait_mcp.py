"""Project-local character look round trip against a real standalone MCP host."""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

exe, root = sys.argv[1:]
with tempfile.TemporaryDirectory() as tmp:
    project = Path(tmp) / "fixture"
    shutil.copytree(Path(root) / "tests/checksums/games/triggerlab", project)
    guid = "abcdef0123456789abcdef0123456789"
    look = dict(name="Portrait", hairstyle=guid, materials={"Eyebrows__coverage_core": "hair",
                "Top": "hair", "Beard": "hair", "Incisors": "teeth", "Tongue": "oral"},
                values={"skinGen.seed": 173, "skinGen.amount": .75, "skinGen.tone": .54, "portrait.age": 34, "portrait.lockGray": 1, "hair.gray": .7518,
                        "brows.gray": .05, "beard.gray": .1, "skin.wrinkles": .4,
                        "eyes.scleraDetail": .3, "mouth.wetness": .6})
    face = dict(version=1, meshes=["Head"], identities={"iris":.65,"sol":.35}, values={"noseTip": .02, "chinWidth": -.08},
                landmarks=[dict(radius=.2, weight=1, **{"from":[.5,.5,.8], "to":[.5,.5,.9]})])
    body = {"body."+key: 1.02+i*.01 for i,key in enumerate(
        ("kneeLine","hipLine","neck","neckDepth","thighs","thighDepth","calves","calfDepth"))}
    shaped = dict(name="Sculpt", base="Portrait", modelGuid=guid, face=face, values={"body.hipDepth":1.1, **body})
    actor = dict(name="Actor", modelGuid=guid, face=dict(face, meshes=["VividHead"]),
                 materials={"Skin":"skin","Eyes":"eyes","Outfit":"cloth","Hair":"hair"},
                 values={"eyes.bakedIris":0, "eyes.pupilSize":.05, "eyes.lidShadow":.83, "brows.fibreDetail":.88, "eyes.tearFilm":.79, "eyes.irisTexture":.94,
                         "eyes.corneaIor":1.376, "eyes.depth":.006, "skin.pores":.46,"skin.complexion":.58,"skin.vividLips":.64, "hair.variation":.42, "hair.diffuseDetail":.9})
    calls = [("human_look_schema", {}), ("human_look_save", look),
             ("human_look_save", dict(look, overwrite=True, hairstyle="../bad")),
             ("human_look_get", {"name": "Portrait"}), ("human_look_save", shaped),
             ("human_look_save", dict(shaped, overwrite=True, face=dict(face, values={"noseTip": .2}))),
             ("human_look_get", {"name":"Sculpt"}), ("human_look_save", dict(name="Copy", base="Sculpt")),
             ("human_look_save", dict(look, overwrite=True, values={"skinGen.seed": 3.5})),
             ("human_look_get", {"name":"Portrait"}), ("human_look_save", actor),
             ("human_look_get", {"name":"Actor"}),
             ("human_look_save", dict(name="Tailored", measurements=dict(sourceCm=160,heightCm=180,kneeCm=52,hipCm=98))),
             ("human_look_save", dict(name="Tailored", overwrite=True, measurements=dict(sourceCm=160,heightCm=180,kneeCm=87,hipCm=98))),
             ("human_look_get", {"name":"Tailored"}),
             ("human_look_get", {"name":"Tailored","sourceCm":160}),
             ("human_look_get", {"name":"Tailored","sourceCm":0}),
             ("human_look_get", {"name":"Tailored","sourceCm":80})]
    messages = [("initialize", {"protocolVersion": "2024-11-05", "capabilities": {},
                                "clientInfo": {"name": "portrait", "version": "1"}}), ("tools/list", {})]
    messages += [("tools/call", {"name": name, "arguments": args}) for name, args in calls]
    lines = [json.dumps(dict(id=i, jsonrpc="2.0", method=m, params=p)) for i, (m, p) in enumerate(messages)]
    lines.insert(1, '{"jsonrpc":"2.0","method":"notifications/initialized","params":{}}')
    run = subprocess.run([exe, "--engine", root, "--game", str(project), "--port", "0", "--no-editor"],
                         input="\n".join(lines)+"\n", text=True, capture_output=True, timeout=120, check=True)
    replies = {r["id"]: r for r in map(json.loads, run.stdout.splitlines()) if "id" in r}
    assert {name for name, _ in calls} <= {t["name"] for t in replies[1]["result"]["tools"]}
    def payload(i):
        return json.loads(replies[i]["result"]["content"][0]["text"])
    assert set(look["values"]) <= {f["key"] for f in payload(2)["schema"]}
    assert "error" in replies[4] or replies[4]["result"]["isError"]
    assert {"noseTip","chinWidth","noseBridge","browForward"} <= {f["key"] for f in payload(2)["faceSchema"]}
    assert "error" in replies[7] or replies[7]["result"]["isError"]
    for i in [6,8,9]:
        assert payload(i)["face"] == face and payload(i)["modelGuid"] == guid
        assert abs(payload(i)["look"]["values"]["body.hipDepth"]-1.1)<.00001
        for key, value in body.items():
            assert abs(payload(i)["look"]["values"][key]-value)<.00001
    assert "error" in replies[10] or replies[10]["result"]["isError"]
    assert set(body) <= {f["key"] for f in payload(2)["schema"]}
    assert "error" in replies[15] or replies[15]["result"]["isError"]
    assert "measurements" not in payload(16)
    assert "error" in replies[18] or replies[18]["result"]["isError"]
    for i, scale in [(17,1), (19,.5)]:
        assert payload(i)["look"] == payload(16)["look"]
        for key, value in dict(sourceCm=160,heightCm=180,kneeCm=52,hipCm=98).items():
            assert abs(payload(i)["measurements"][key]-value*scale)<.001
    fitted = payload(16)["look"]["values"]
    assert fitted == payload(14)["look"]["values"]
    assert abs(fitted["body.height"]-1.125)<1e-5 and abs(fitted["body.kneeLine"]-52/(180*.28))<1e-5
    saved = payload(5)["look"]
    assert payload(11)["look"] == saved
    assert saved == payload(3)["look"] and saved["hairstyle"] == guid
    assert saved["materials"]["Eyebrows__coverage_core"] == "brows" and saved["materials"]["Beard"] == "beard"
    for key, value in look["values"].items():
        assert abs(saved["values"][key] - value) < .00001
    assert payload(12)["ok"] and payload(13)["ok"]
    for field in ("face","modelGuid","look"):
        assert payload(12)[field] == payload(13)[field]
    assert payload(13)["face"] == actor["face"]
    assert payload(13)["look"]["materials"] == actor["materials"]
    for key, value in actor["values"].items():
        assert abs(payload(13)["look"]["values"][key] - value) < .00001
    print("VIVID portrait schema, legacy roles, save, invalid overwrite and reopen passed")
