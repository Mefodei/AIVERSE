"""Capture the native Workshop with real client commands, without editing the project."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

PLAY = """
local phase = 0
view.on_frame(function()
  local function find(name) return game.units{type=name,owner=1}[1] end
  local runner, stand, gate = find("runner"), find("stand"), find("gate")
  local portal, witness = find("portal"), find("witness")
  if not (runner and stand and gate and portal and witness) then return end
  local t = game.tick()
  if phase == 0 and t >= 1 then
    view.send("nexus_pulse",{units={runner}})
    view.send("forensics_interview",{units={runner},target=witness})
    view.send("glyph_learn",{units={runner},target=gate})
    view.send("chronos_move",{units={runner},destination={x=6,z=4}})
    phase = 1
  elseif phase == 1 and t >= 9 then
    view.send("palimpsest_break",{units={portal}})
    view.send("parallax_far",{units={portal}})
    view.send("fold_toggle",{units={portal}})
    view.send("resonance_drive",{units={stand},frequency=160})
    phase = 2
  elseif phase == 2 and t >= 22 then
    view.send("chronos_echo",{units={runner}})
    view.send("polaris_engage",{units={stand},target=runner})
    phase = 3
  end
end)
"""

SHADOW = """
local sent = false
view.on_frame(function()
  if sent or game.tick() < 1 then return end
  local stand = game.units{type="stand",owner=1}[1]
  local runner = game.units{type="runner",owner=1}[1]
  if not (stand and runner) then return end
  view.send("umbra_pin",{units={stand},target=runner})
  view.send("oath_equip",{units={runner}})
  sent = true
end)
"""


def capture(client, output, mode, frames):
    output.mkdir(parents=True, exist_ok=True)
    source = Path(__file__).resolve().parents[2] / "examples/native/mechanics520"
    with tempfile.TemporaryDirectory(dir=output) as temp:
        project = Path(temp) / "workshop"
        shutil.copytree(source, project)
        if mode != "idle":
            rules = project / "rules.json"
            data = json.loads(rules.read_text())
            data.setdefault("viewScripts", []).append("capture.lua")
            rules.write_text(json.dumps(data))
            (project / "capture.lua").write_text(PLAY if mode == "active" else SHADOW)
        frame = Path(temp) / "frame.ppm"
        env = dict(os.environ, AIVERSE_NO_FOCUS="1", AIVERSE_BACKGROUND="1", AIVERSE_AUDIO="off",
                   AIVERSE_SPLASH="off", AIVERSE_EXIT_AFTER_FRAMES=str(frames), AIVERSE_SCREENSHOT=str(frame))
        with (output / (mode + ".log")).open("wb") as log:
            subprocess.run([client, "--project", project, "--map", "0", "--lang", "en", "--size", "1440x880"],
                           env=env, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=180)
        if frame.stat().st_size < 1440 * 880 * 3:
            raise RuntimeError("Incomplete Workshop capture")
        frame.replace(output / (mode + ".ppm"))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("client", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("mode", choices=["idle", "active", "shadow"])
    parser.add_argument("--frames", type=int, default=97)
    args = parser.parse_args()
    capture(args.client.resolve(), args.output.resolve(), args.mode, args.frames)
