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
