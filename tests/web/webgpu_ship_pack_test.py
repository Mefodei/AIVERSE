"""tools/webgpu/ship_pack.sh: record a pack from a WebGPU copy of the project, ship it, verify the shipped build.

Runs the script with stub `aiversebuild`, `node` and Python-for-packing, so no browser, Emscripten or Tint is
needed. Checks that the recording build is a copy with graphics.web = "webgpu" and the caller's arguments, that
the project's own game.json is left alone, that the pack lands in <project>/webgpu/, and that verify fails on a
stale pack (page reloads on WebGL2) or a missing pack. Exit 77 = skipped (no usable bash).
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "tools/webgpu/ship_pack.sh"


def stub(path, body):
    with open(path, "w", newline="\n") as f:
        f.write("#!/usr/bin/env bash\n" + body)
    path.chmod(0o755)


def setup(tmp):
    bin_dir = tmp / "bin"
    bin_dir.mkdir()
    # aiversebuild --project P --target web --out O [args]: logs the project's graphics and its args.
    stub(bin_dir / "aiversebuild", """
while [ $# -gt 0 ]; do case "$1" in --project) p=$2; shift 2;; --out) o=$2; shift 2;; *) a="$a $1"; shift;; esac; done
"$REALPY" -c 'import json,sys; print(json.dumps(json.load(open(sys.argv[1]))["graphics"]))' "$p/game.json" >> "$LOGDIR/build.log"
echo "args:$a" >> "$LOGDIR/build.log"
mkdir -p "$o/web" && echo '<html></html>' > "$o/web/index.html"
""")
    # node record_misses.mjs: record mode finds nothing new; play mode settles on WebGPU when the pack is there
    # (STALE=1: the pack misses programs, so the page reloads on WebGL2).
    stub(bin_dir / "node", """
echo "$*" >> "$LOGDIR/node.log"
dir=; play=; while [ $# -gt 0 ]; do case "$1" in --dir) dir=$2; shift 2;; --play) play=1; shift 2;; *) shift;; esac; done
if [ -z "$play" ]; then
    echo 'settled: webgpu'
    if [ -s "$dir/shaders.wgslpack" ]; then echo 'misses this run: 0, new pairs written: 0'
    else echo 'misses this run: 1, new pairs written: 1'; fi
    exit 0
fi
if [ -f "$dir/shaders.wgslpack" ] && [ "${STALE:-0}" != 1 ]; then echo 'settled: webgpu'; else echo 'settled: webgl2'; fi
""")
    # Python of record_pack.sh (PYTHON): wgsl_pack.py writes the pack named by --out.
    stub(bin_dir / "packpy", """
case "$*" in *wgsl_pack.py*) while [ $# -gt 0 ]; do [ "$1" = --out ] && echo PACK > "$2"; shift; done;; esac
exit 0
""")
    project = tmp / "game"
    (project / "webgpu").mkdir(parents=True)
    (project / "game.json").write_text(json.dumps({"name": "t", "graphics": "vulkan"}))
    (project / "webgpu" / "shaders.wgslpack").write_text("OLD")   # never reused by the recording copy
    return bin_dir, project


def run(bash, tmp, args, **env_extra):
    env = dict(os.environ, LOGDIR=str(tmp), REALPY=Path(sys.executable).as_posix(), PYTHON=str(tmp / "bin" / "packpy"), **env_extra)
    cmd = [bash, "-c", 'PATH="$PWD/bin:$PATH" exec bash "$0" "$@"', SCRIPT.as_posix(), *args]
    return subprocess.run(cmd, cwd=tmp, env=env, capture_output=True, text=True, timeout=120)


def find_bash():
    candidates = [shutil.which("bash")]
    git = shutil.which("git")
    if os.name == "nt" and git:
        candidates.append(str(Path(git).resolve().parents[1] / "bin" / "bash.exe"))
    for bash in filter(None, candidates):
        try:
            probe = subprocess.run([bash, "-c", 'test -f "$1"', "_", SCRIPT.as_posix()], capture_output=True, timeout=30)
        except (OSError, subprocess.TimeoutExpired):
            continue
        if probe.returncode == 0:
            return bash
    return None


def main():
    bash = find_bash()
    if bash is None:
        print("SKIP: no bash that can see the repository")
        return 77
    failures = []
    with tempfile.TemporaryDirectory() as d:
        tmp = Path(d)
        bin_dir, project = setup(tmp)
        original = (project / "game.json").read_text()
        p = run(bash, tmp, ["record", "bin/aiversebuild", "game", "tint", "tool", "work", "--portable-paths"])
        if p.returncode != 0:
            failures.append(f"record: exit {p.returncode}: {(p.stdout + p.stderr).strip()[-400:]}")
        build_log = (tmp / "build.log").read_text() if (tmp / "build.log").exists() else ""
        if '"web": "webgpu"' not in build_log or '"linux": "vulkan"' not in build_log:
            failures.append(f"record: recording copy lacks graphics.web=webgpu or desktop backends: {build_log!r}")
        if "--portable-paths" not in build_log:
            failures.append("record: caller arguments not passed to aiversebuild")
        if (project / "game.json").read_text() != original:
            failures.append("record: the project's own game.json changed")
        if (project / "webgpu" / "shaders.wgslpack").read_text().strip() != "PACK":
            failures.append("record: pack not written to <project>/webgpu/shaders.wgslpack")
        node_log = (tmp / "node.log").read_text() if (tmp / "node.log").exists() else ""
        if "--mobile 1" not in node_log or "adaptive-fake-ms" not in node_log:
            failures.append("record: phone profile or quality ladder not recorded")

        web = tmp / "shipped"
        web.mkdir()
        (web / "index.html").write_text("<html></html>")
        (web / "shaders.wgslpack").write_text("PACK")
        (tmp / "node.log").write_text("")
        p = run(bash, tmp, ["verify", "shipped", "vwork"])
        if p.returncode != 0:
            failures.append(f"verify: fresh pack failed: {(p.stdout + p.stderr).strip()[-400:]}")
        plays = [l for l in (tmp / "node.log").read_text().splitlines() if "--play 1" in l]
        if len(plays) != 7 or not all("--gfx default" in l for l in plays):
            failures.append(f"verify: expected 7 player runs without ?gfx=, got {len(plays)}")
        if not any("nopack" in l for l in plays):
            failures.append("verify: no WebGL2 fallback run without the pack")
        p = run(bash, tmp, ["verify", "shipped", "vwork"], STALE="1")
        if p.returncode == 0:
            failures.append("verify: a stale pack (reload on WebGL2) passed")
        (web / "shaders.wgslpack").unlink()
        p = run(bash, tmp, ["verify", "shipped", "vwork"])
        if p.returncode == 0:
            failures.append("verify: a build without a pack passed")
    if failures:
        for f in failures:
            print("FAIL:", f)
        return 1
    print("webgpu ship_pack: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
