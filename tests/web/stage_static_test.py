#!/usr/bin/env python3
"""tools/web/stage_static.py: parts reassemble to index.data with matching integrity, the entry script is
swapped for start.js, the isolation worker and host files are staged, a missing build file fails."""
import base64, gzip, hashlib, json, os, re, shutil, subprocess, sys, tempfile
from pathlib import Path

root = Path(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).resolve().parents[2])
tool = root / "tools" / "web" / "stage_static.py"
with tempfile.TemporaryDirectory() as tmp:
    build, out = Path(tmp) / "build", Path(tmp) / "site"
    build.mkdir()
    data = os.urandom(5 * 1024 * 1024 + 123)
    (build / "index.data").write_bytes(data)
    (build / "index.wasm").write_bytes(b"\0asm")
    (build / "index.js").write_text("// runtime")
    template = build / "shell.html"
    template.write_text('<html><head><link rel="icon" href="icon.png"></head><body><script async src="index.js"></script></body></html>')
    script = build / "shell.cmake"
    script.write_text('include("cmake/WebPlayerShell.cmake")\naiverse_web_player_shell("$ENV{PLAYER}/shell.html" "$ENV{PLAYER}/index.html")')
    subprocess.run(["cmake", "-P", str(script)], cwd=root, env={**os.environ,"PLAYER":build.as_posix()}, check=True)
    raw = (build / "index.html").read_text()
    assert raw.count("data-aiverse-raw") == 2 and 'href="index.wasm"' in raw and 'href="index.data"' in raw
    r = subprocess.run([sys.executable, str(tool), str(build), str(out), "--part-size", "2"], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    summary = json.loads(r.stdout)
    assert summary["parts"] == 3 and summary["dataBytes"] == len(data), summary
    manifest = json.loads((out / "startup.json").read_text())
    html = (out / "index.html").read_text()
    assert "data-aiverse-raw" not in html and "index.data" not in html and "index.wasm" not in html and "icon.png" in html
    tag = re.search(r'<script id="aiverse-startup" type="application/json">(.*?)</script>', html)
    assert tag and json.loads(tag[1]) == manifest and tag.start() < html.index('src="start.js"')
    joined = b""
    for p in manifest["parts"]:
        chunk = (out / p["path"]).read_bytes()
        assert len(chunk) == p["length"] and p["offset"] == len(joined)
        assert p["integrity"] == "sha256-" + base64.b64encode(hashlib.sha256(chunk).digest()).decode()
        joined += chunk
    assert joined == data
    assert 'src="start.js"' in html and "index.js" not in html, html
    for name in ("start.js", "isolation.js", "index.js", "index.wasm", "_headers", ".nojekyll"):
        assert (out / name).exists(), name
    assert "Cross-Origin-Embedder-Policy" in (out / "_headers").read_text()
    # Test the original URLs alongside compressed variants and restaging into an existing directory.
    (build / "index.data").write_bytes(b"X" * 2048)
    (build / "index.wasm").write_bytes(b"\0asm" * 1024)
    (build / "shaders.wgslpack").write_bytes(b"abc" * 1024)
    (build / "index.js").write_bytes(b"// pack\n" * 1024)
    cmd = [sys.executable, str(tool), str(build), str(out)]
    subprocess.run([*cmd, "--gzip"], capture_output=True, check=True)
    part = json.loads((out / "startup.json").read_text())["parts"][0]["path"]
    for file in ("index.js", "index.wasm", "shaders.wgslpack", part):
        packed = (out / (file + ".gz")).read_bytes()
        assert gzip.decompress(packed) == (out / file).read_bytes()
    if shutil.which("brotli"):
        subprocess.run([*cmd, "--gzip", "--brotli"], capture_output=True, check=True)
        for file in ("index.js", "index.wasm", "shaders.wgslpack", part):
            decoded = subprocess.check_output(["brotli", "-dc", str(out / (file + ".br"))])
            assert decoded == (out / file).read_bytes() and (out / (file + ".gz")).is_file()
    (build / "shaders.wgslpack").unlink()
    subprocess.run(cmd, capture_output=True, check=True)
    assert not list(out.rglob("*.gz")) and not list(out.rglob("*.br"))
    assert not (out / "shaders.wgslpack").exists()
    (build / "index.data").unlink()
    r = subprocess.run([sys.executable, str(tool), str(build), str(out)], capture_output=True, text=True)
    assert r.returncode != 0 and "index.data" in (r.stderr + r.stdout)
print("stage_static passed")
