#!/usr/bin/env python3
"""Local web server for AIVERSE web builds: COOP/COEP headers (threads need cross-origin isolation),
revalidated caching, wasm MIME type and automatic negotiation of staged --gzip and --brotli files.

  python3 tools/web/serve.py <dir> [--port 8000] [--no-isolation]

--no-isolation leaves the headers out, like GitHub Pages, to test a staged build's service worker.
"""
import argparse
import functools
import http.server
import os
from pathlib import Path


def representation(path, header):
    weights = {}
    for part in header.lower().split(","):
        name, _, params = part.strip().partition(";")
        try:
            q = 1 if not params else (float(params.strip()[2:]) if params.strip().startswith("q=") else 0)
        except ValueError:
            q = 0
        weights[name.strip()] = q if 0 < q <= 1 else 0
    wildcard = weights.get("*", 0)
    # Prefer Brotli on a tie, then gzip, then the original file.
    identity = weights.get("identity", 0 if weights.get("*") == 0 else None)
    mtime = path.stat().st_mtime_ns
    choices = [(weights.get(name, wildcard), name, suffix) for name, suffix in (("br", ".br"), ("gzip", ".gz"))]
    for q, name, suffix in sorted(choices, key=lambda item: -item[0]):
        if q and (identity is None or q >= identity):
            variant = path.with_name(path.name + suffix)
            if variant.is_file() and variant.stat().st_mtime_ns >= mtime:
                return variant, name
    return (path, None) if identity != 0 else (None, None)


class Handler(http.server.SimpleHTTPRequestHandler):
    # Chrome ignores our ETag validators on HTTP/1.0 and redownloads the player.
    protocol_version = "HTTP/1.1"
    isolation = True
    extensions_map = {**http.server.SimpleHTTPRequestHandler.extensions_map, ".wasm": "application/wasm"}

    def send_head(self):
        path = Path(self.translate_path(self.path))
        if not path.is_file() or path.suffix in (".gz", ".br"):
            return super().send_head()

        # Keep the original URL and MIME so streaming WebAssembly and integrity
        # checks operate on the decoded representation. Never use an older copy.
        source, encoding = representation(path, self.headers.get("Accept-Encoding", ""))
        if source is None:
            self.send_error(406)
            return None
        stream = source.open("rb")
        try:
            stat = os.fstat(stream.fileno())
            tag = f'"{stat.st_ino:x}-{stat.st_mtime_ns:x}-{stat.st_size:x}-{encoding}"'
            cached = tag in [v.strip() for v in self.headers.get("If-None-Match", "").split(",")]
            self.send_response(304 if cached else 200)
            self.send_header("Vary", "Accept-Encoding")
            self.send_header("ETag", tag)
            if not cached:
                self.send_header("Content-Type", self.guess_type(str(path)))
                self.send_header("Content-Length", str(stat.st_size))
                if encoding:
                    self.send_header("Content-Encoding", encoding)
            self.end_headers()
            if not cached:
                return stream
        except Exception:
            stream.close()
            raise
        stream.close()
        return None

    def end_headers(self):
        if self.isolation:
            self.send_header("Cross-Origin-Opener-Policy", "same-origin")
            self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        self.send_header("Cache-Control", "no-cache")
        super().end_headers()


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("dir")
    p.add_argument("--port", type=int, default=8000)
    p.add_argument("--bind", default="127.0.0.1")
    p.add_argument("--no-isolation", action="store_true")
    a = p.parse_args()
    Handler.isolation = not a.no_isolation
    server = http.server.ThreadingHTTPServer((a.bind, a.port), functools.partial(Handler, directory=a.dir))
    print(f"serving {a.dir} on http://{a.bind}:{a.port}/ (COOP/COEP {'on' if Handler.isolation else 'off'})")
    server.serve_forever()


if __name__ == "__main__":
    main()
