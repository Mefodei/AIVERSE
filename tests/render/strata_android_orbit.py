"""One physical Android USB device. Run an isolated, offscreen Vulkan test."""
import hashlib
import io
from pathlib import Path
import re
import subprocess
import sys
import tarfile

binary = Path(sys.argv[1]).read_bytes()
asset = (Path(__file__).resolve().parents[2] / 'demos/model-triplanar/models/sculpt.glb').read_bytes()
if hashlib.sha256(asset).hexdigest() != '07dc31423e455f7e89f2a0be8758af18ba80c287c68e313d425026882aae68ba':
    raise ValueError('Recheck gallery benchmark input')
if not binary.startswith(b'\x7fELF') or int.from_bytes(binary[18:20], 'little') != 183:
    raise ValueError('Expected an arm64 ELF test executable')
if re.search(rb'/(?:Users|Volumes|home|private|tmp)/', binary):
    raise ValueError('Check compiler prefix maps before transfer')
payload = io.BytesIO()
with tarfile.open(fileobj=payload, mode='w') as archive:
    for name, data, mode in [('orbit', binary, 0o700), ('sculpt.glb', asset, 0o600)]:
        entry = tarfile.TarInfo(name)
        entry.mode = mode
        entry.size = len(data)
        archive.addfile(entry, io.BytesIO(data))
# adb -d refuses an ambiguous USB target. No screen, APK or global settings.
script = r"""
set -eu
umask 077
test "$(getprop ro.kernel.qemu)" != 1
test "$(getprop ro.product.cpu.abi)" = arm64-v8a
work=$(mktemp -d "${TMPDIR:?}/strata.XXXXXXXX")
trap 'cd / && rm -rf -- "$work" && test ! -e "$work" && echo CLEAN' EXIT
cd "$work"
export HOME="$work" TMPDIR="$work" XDG_CACHE_HOME="$work"
tar xf -
./orbit
"""
run = subprocess.run(['adb', '-d', 'shell', '-T', script], input=payload.getvalue(), capture_output=True)
rows = run.stdout.decode('utf-8', 'replace').splitlines()
for line in rows:
    if line.startswith(('PASS physical Vulkan', 'sculpt triangles=', 'budget=', 'frames=', 'PASS Vulkan compact', 'CLEAN')):
        print(line)
if run.returncode or 'CLEAN' not in rows or sum(s.startswith('frames=240 samples=12 ') for s in rows) != 2:
    raise SystemExit(f'Android orbit did not complete (status {run.returncode})')
