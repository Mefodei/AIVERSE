#!/usr/bin/env python3
"""Stage an Emscripten web build for a static host (GitHub Pages, any plain HTTPS file server).

  python3 tools/web/stage_static.py <build dir with index.html/js/wasm/data> <output dir> [--part-size 8]

- index.data is split into content-addressed parts (default 8 MiB; GitHub rejects files over 100 MB and
  warns over 50 MB) listed with sizes and SHA-256 integrity in startup.json; unchanged parts stay cached.
- start.js loads the parts in parallel and hands them to the runtime; isolation.js is a service worker that
  adds the COOP/COEP headers threads need when the host cannot send them (one guarded reload).
- _headers (Netlify / Cloudflare Pages) sends real COOP/COEP where supported; .nojekyll keeps GitHub Pages
  from dropping files.
Optional --brotli uses the brotli CLI. Otherwise stdlib only. Prints a JSON summary.
"""
import argparse
import base64
import gzip
import hashlib
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
STATIC = ROOT / "platform" / "web" / "static"


def split_data(data_file, target, part_bytes):
    """Write content-addressed parts of data_file under target/startup and return the manifest."""
    pieces = target / "startup"
    pieces.mkdir(parents=True, exist_ok=True)
    parts, offset = [], 0
    with data_file.open("rb") as stream:
        while chunk := stream.read(part_bytes):
            digest = hashlib.sha256(chunk)
            path = pieces / (digest.hexdigest() + ".bin")
            path.write_bytes(chunk)
            parts.append(dict(path="startup/" + path.name, offset=offset, length=len(chunk),
                              integrity="sha256-" + base64.b64encode(digest.digest()).decode()))
            offset += len(chunk)
    return dict(size=offset, parts=parts)


def stage(player, output, part_mib=8, precompress=False, brotli=False):
    encoder = shutil.which('brotli') if brotli else None
    if brotli and not encoder:
        raise SystemExit('--brotli requires the brotli CLI')
    for name in ("index.html", "index.js", "index.wasm", "index.data"):
        if not (player / name).is_file():
            raise SystemExit(f"missing {name} in the build directory (build the web target first)")
    output.mkdir(parents=True, exist_ok=True)
    for name in ("index.js", "index.wasm"):
        shutil.copy2(player / name, output / name)
    for extra in ("THIRD_PARTY_NOTICES.txt", "shaders.wgslpack"):   # WebGPU pack: fetched only on WebGPU
        if (player / extra).is_file():
            shutil.copy2(player / extra, output / extra)
        elif extra == "shaders.wgslpack":
            (output / extra).unlink(missing_ok=True)
    for path in STATIC.iterdir():
        shutil.copy2(path, output / path.name)
    html, count = re.subn(r'(<script\b[^>]*\bsrc=)(["\']?)index\.js\2', r'\1"start.js"', (player / "index.html").read_text())
    if count != 1:
        raise SystemExit("index.html: expected exactly one <script src=index.js> entry")
    # Raw preloads would fetch an absent archive and bypass the isolation guard.
    html = re.sub(r'<link\b(?=[^>]*\sdata-aiverse-raw(?:\s|=|/?>))[^>]*>', '', html, flags=re.I)
    old = output / "startup"
    if old.is_dir():
        shutil.rmtree(old)
    manifest = split_data(player / "index.data", output, part_mib * 1024 * 1024)
    # Keep the standalone manifest for old loaders. New loaders discover the
    # same parts in the entry document, with no network round trip.
    encoded = json.dumps(manifest, separators=(",", ":")).replace("<", r"\u003c")
    (output / "startup.json").write_text(encoded)
    tag = '<script id="aiverse-startup" type="application/json">' + encoded + '</script>'
    html = re.sub(r'<script\b[^>]*\bsrc="start\.js"', lambda m: tag + m[0], html, count=1)
    (output / "index.html").write_text(html)
    (output / "_headers").write_text("/*\n  Cross-Origin-Opener-Policy: same-origin\n  Cross-Origin-Embedder-Policy: require-corp\n")
    (output / ".nojekyll").write_text("")
    # Optional Brotli and gzip_static sidecars. Keep the original URLs, MIME types,
    # decoded hashes and fallbacks. Never serve a stale sidecar on restage.
    for name in ("index.js", "index.wasm", "shaders.wgslpack", *(p["path"] for p in manifest["parts"])):
        source = output / name
        sidecar = output / (name + ".gz")
        br = output / (name + ".br")
        br.unlink(missing_ok=True)
        if not source.is_file():
            sidecar.unlink(missing_ok=True)
            continue
        if encoder:
            temp = br.with_suffix(".br.tmp")
            try:
                with source.open("rb") as src, temp.open("wb") as target:
                    subprocess.run([encoder, "-q", "10", "-c"], stdin=src, stdout=target, check=True)
                if temp.stat().st_size < source.stat().st_size:
                    temp.replace(br)
            finally:
                temp.unlink(missing_ok=True)
        if not precompress:
            sidecar.unlink(missing_ok=True)
            continue
        with source.open("rb") as src, sidecar.open("wb") as target:
            with gzip.GzipFile(filename="", mode="wb", fileobj=target, compresslevel=6, mtime=0) as encoded:
                shutil.copyfileobj(src, encoded)
        if sidecar.stat().st_size >= source.stat().st_size:
            sidecar.unlink()
    return dict(output=str(output), dataBytes=manifest["size"], parts=len(manifest["parts"]),
                largestPart=max((p["length"] for p in manifest["parts"]), default=0))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("build", type=Path)
    p.add_argument("output", type=Path)
    p.add_argument("--part-size", type=int, default=8, help="part size in MiB (1..48)")
    p.add_argument("--gzip", action="store_true", help="precompress sidecars for servers with gzip_static")
    p.add_argument("--brotli", action="store_true", help="precompress .br variants with the brotli CLI")
    a = p.parse_args()
    if not 1 <= a.part_size <= 48:
        raise SystemExit("--part-size must be 1..48 MiB")
    print(json.dumps(stage(a.build.resolve(), a.output.resolve(), a.part_size, a.gzip, a.brotli)))


if __name__ == "__main__":
    sys.exit(main())
