# WebGPU checks on 2e637dacc697dcd2fecf6e49f842f3b5bc3be539

Release Emscripten 6.0.13, SIMD enabled, aiverse_compute_gpu_web. Chrome selected Apple Metal. The existing Skirmish pack covered 18/21 groups. SPATIUM SDF bake, SHATTER load and LIQUA FLIP needed new compute programs. Each missing FLIP variant stopped its group before later kernels could be requested. Four iterations of record_misses.mjs, wgsl_corpus.py with Tint and the GLSL translator, then wgsl_pack.py --base-pack against the original pack produced 21/21, no skips and zero missing programs. The clean confirmation below checked all 270 original mappings byte for byte and six additional programs. The release game and other adapters require separate tests.

Reproduction uses the staged twins page, original current.wgslpack and cumulative twin-misses corpus under WEBNEW. Run the following as bash "$WEBNEW/confirm.sh". The output and digests are recorded in docs/evidence/webgpu-647-chrome-metal.json.

```bash
set -euo pipefail
python3.12 -B - <<'PY'
from tools.webgpu.wgsl_pack import read_base
from pathlib import Path
import os,hashlib
w=Path(os.environ["WEBNEW"])
m,a=read_base(w/'current.wgslpack')
n,b=read_base(w/'twins/shaders.wgslpack')
assert all([m[i] for i in v]==[n[i] for i in b[k]] for k,v in a.items())
assert len(b)-len(a)==len(list((w/'twin-misses').glob('*.comp.glsl')))==6
print('Retained',len(a),'mappings and added 6 new compute programs')
for file in ['compute-gpu-web.wasm','shaders.wgslpack']:
 print(file,hashlib.sha256((w/'twins'/file).read_bytes()).hexdigest())
PY
node tools/webgpu/record_misses.mjs --dir "$WEBNEW/twins" --corpus "$WEBNEW/recheck-misses" --channel chrome --check-twins 21 --require-adapter metal --query '&log=1' --until "^TWINS [0-9]|pageerror" --seconds 240 >"$WEBNEW/confirm.log" 2>&1
grep -E '^TWINS|^TWIN [^ ]+ PASS|misses this run|LIQUA flood|LIQUA mesh|D3Q19| APIC | FLIP ' "$WEBNEW/confirm.log"
grep -q 'TWINS 21/21 passed, 0 skipped' "$WEBNEW/confirm.log"
grep -q 'misses this run: 0' "$WEBNEW/confirm.log"
```

## Combined Skirmish pack

Local Release build of aiverse_client and aiverse_compute_gpu_web on 2e637dacc697dcd2fecf6e49f842f3b5bc3be539. Staged via tools/web/stage_static.py. The first map 0 spectate run with adaptive-fake-ms=40 found 17 new graphics pairs on desktop and ten more in portrait touch emulation. Translated the corpus with the GLSL tool and Tint. All 27 pairs translated. Combined these with the 276 previously verified mappings via tools/webgpu/wgsl_pack.py. Both menu and map were rescanned with tools/webgpu/record_misses.mjs --channel chrome, then both map profiles ran with --gfx default --play 1 --fail-on-miss 1 --seconds 60. The same combined pack passed --check-twins 21 --require-adapter metal. A phone viewport in Chrome does not certify physical Android. The static package remains local.

The following validation script checks the resulting files and browser logs under WEBNEW. Run as bash "$WEBNEW/validate.sh". The test log is docs/evidence/webgpu-647-skirmish.log.txt.

```bash
set -euo pipefail
python3.12 -B - <<'PY'
from tools.webgpu.wgsl_pack import read_base
from pathlib import Path
import os,json,re,hashlib
w=Path(os.environ['WEBNEW'])
m,a=read_base(w/'current.wgslpack')
n,b=read_base(w/'static/shaders.wgslpack')
assert all([m[i] for i in v]==[n[i] for i in b[k]] for k,v in a.items())
assert len(a)==270 and len(b)==303
assert len(list((w/'game-misses').glob('*.pair')))==27
assert (w/'combined/shaders.wgslpack').read_bytes()==(w/'static/shaders.wgslpack').read_bytes()
for p in (w/'static').rglob('*'):
 if not p.is_file():continue
 raw=p.read_bytes()
 clean=raw.replace(b'/'+b'home'+b'/web_user"',b'VIRTUAL_HOME"')
 if re.search(rb'/(?:Users|Volumes|private/var|home)/',clean) or any(os.fsencode(v) in raw for v in (os.getcwd(),str(Path.home()),os.environ['WEBNEW'])):raise ValueError(p.name)
for f in ['index.wasm','shaders.wgslpack']:
 print(f,hashlib.sha256((w/'static'/f).read_bytes()).hexdigest())
print('Preserved all 270 mappings, added six compute and 27 graphics programs')
for prof in ['desktop','mobile']:
 for scene in ['menu','ladder','play']:
  s=(w/(('play-'+prof) if scene=='play' else (prof+'-'+scene+'-2'))).with_suffix('.log').read_text()
  assert 'settled: webgpu' in s and 'misses this run: 0,' in s
  assert 'pageerror:' not in s and 'reloading on WebGL2' not in s
  if scene!='menu':assert 'screen=playing' in s and 'shadows 1 lights 1 materials 0' in s
  print(prof,scene,'WebGPU, no missing program')
s=(w/'combined.log').read_text()
assert 'TWINS 21/21 passed, 0 skipped' in s and 'misses this run: 0,' in s
print('Chrome Metal, 21/21 groups passed, 0 skipped')
PY
```

## Model snow Linux evidence

At e4ba49ebeccd525c64f910c29f39f64b8913edbd the two sky-dome-snow-coat-linux reports for GLES and Vulkan supersede the original Taiga report for batch grouping on 2e637dacc6. Both Mesa software runs matched the independent draws in both orders. The manifest still requires platform and publication checks.
