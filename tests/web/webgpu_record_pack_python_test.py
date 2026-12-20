"""tools/webgpu/record_pack.sh picks a Python that runs (Windows: python3 missing or the Store stub).

Runs the recorder with stub `node`, `python3` (exits 9009 like the Microsoft Store alias) and `python`
(logs its arguments), so no browser, Tint or real corpus is needed. Exit 77 = skipped (no usable bash).
"""
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "tools/webgpu/record_pack.sh"


def stub(bin_dir, name, body):
    path = bin_dir / name
    with open(path, "w", newline="\n") as f:
        f.write("#!/usr/bin/env bash\n" + body)
    path.chmod(0o755)


def run(bash, tmp, python_body, backend="webgpu"):
    bin_dir = tmp / "bin"
    shutil.rmtree(bin_dir, ignore_errors=True)
    bin_dir.mkdir()
    log = tmp / "python.log"
    log.write_text("")
    stub(bin_dir, "node", f"echo 'settled: {backend}'\necho 'misses this run: 0, programs: 0'\n")
    stub(bin_dir, "python3", "echo 'Python was not found' >&2\nexit 9009\n")
    stub(bin_dir, "py", "exit 9009\n")  # hide a real Windows launcher
    if python_body is not None:
        stub(bin_dir, "python", python_body.replace("@LOG@", "python.log"))
    env = dict(os.environ)
    env.pop("PYTHON", None)
    (tmp / "build").mkdir(exist_ok=True)
    # Run from tmp with relative paths; stubs go first on PATH inside bash (its own PATH form on Windows).
    cmd = [bash, "-c", 'PATH="$PWD/bin:$PATH" exec bash "$0" build corpus tint tool ""', SCRIPT.as_posix()]
    p = subprocess.run(cmd, cwd=tmp, env=env, capture_output=True, text=True, timeout=60)
    return p, log.read_text()


def find_bash():
    candidates = [shutil.which("bash")]
    git = shutil.which("git")
    if os.name == "nt" and git:  # PATH may list the WSL bash first; Git Bash sits next to git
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
        (tmp / "corpus").mkdir()
        (tmp / "corpus" / "recorded.pair").touch()
        # 1. python3 is the Store stub, python works: both steps must run through python.
        p, log = run(bash, tmp, 'echo "$*" >> @LOG@\n')
        if p.returncode != 0:
            failures.append(f"stub python3 + working python: exit {p.returncode}: {p.stderr.strip()[-300:]}")
        for step in ("wgsl_corpus.py", "wgsl_pack.py"):
            if step not in log:
                failures.append(f"stub python3 + working python: {step} not run through python")
        p, log = run(bash, tmp, 'echo "$*" >> @LOG@\n', backend='webgl2')
        if not p.returncode or 'WebGPU unavailable' not in p.stderr or 'wgsl_corpus.py' in log:
            failures.append("a stale corpus must not hide a WebGL fallback")
        (tmp / "corpus" / "recorded.pair").unlink()
        p, log = run(bash, tmp, 'echo "$*" >> @LOG@\n')
        if not p.returncode or 'no shaders observed' not in p.stderr or 'wgsl_corpus.py' in log:
            failures.append("empty capture must stop before translation")
        # 2. No interpreter runs: fail with a clear message, not silently.
        p, log = run(bash, tmp, "exit 9009\n")
        if p.returncode == 0:
            failures.append("no working python: script exited 0")
        elif "no working Python" not in p.stderr:
            failures.append(f"no working python: no clear message: {p.stderr.strip()[-300:]}")
    if failures:
        for f in failures:
            print("FAIL:", f)
        return 1
    print("webgpu record_pack python: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
