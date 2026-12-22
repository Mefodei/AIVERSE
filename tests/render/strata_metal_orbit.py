"""Run three Metal orbits with the pinned demo asset."""
import hashlib
from pathlib import Path
import subprocess
import sys

asset = Path(__file__).resolve().parents[2] / 'demos/model-triplanar/models/sculpt.glb'
if hashlib.sha256(asset.read_bytes()).hexdigest() != '07dc31423e455f7e89f2a0be8758af18ba80c287c68e313d425026882aae68ba':
    raise ValueError('Recheck the benchmark after changing the demo')
for i in range(3):
    print("Sculpt orbit", i+1, flush=True)
    subprocess.run([sys.argv[1], str(asset)], check=True)
