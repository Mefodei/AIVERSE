"""Preview staged and raw web builds on an ephemeral loopback port."""
import functools
import gzip
import http.client
import http.server
import os
from pathlib import Path
import sys
import tempfile
import threading

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/web"))
from serve import Handler


def request(encoding, etag="", method="GET"):
    conn = http.client.HTTPConnection(*server.server_address, timeout=5)
    try:
        conn.request(method, "/index.wasm?v=1", headers={"Accept-Encoding": encoding, "If-None-Match": etag})
        response = conn.getresponse()
        assert response.version == 11  # Chrome revalidates ETags on HTTP/1.1
        assert response.getheader("Cross-Origin-Embedder-Policy") == "require-corp"
        assert response.getheader("Cross-Origin-Opener-Policy") == "same-origin"
        assert response.getheader("Vary") == "Accept-Encoding"
        assert response.getheader("Cache-Control") == "no-cache"
        return response.status, response.headers, response.read()
    finally:
        conn.close()


with tempfile.TemporaryDirectory() as root:
    src = Path(root) / "index.wasm"
    data = b"wasm" * 1000
    src.write_bytes(data)
    packed = src.with_suffix(".wasm.gz")
    with http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(Handler, directory=root)) as server:
        thread = threading.Thread(target=server.serve_forever)
        thread.start()
        try:
            assert request("gzip")[2] == data
            packed.write_bytes(gzip.compress(data))
            status, headers, body = request("br, gzip")
            assert status == 200 and headers["Content-Type"] == "application/wasm"
            assert headers["Content-Encoding"] == "gzip" and gzip.decompress(body) == data
            assert len(body) == int(headers["Content-Length"]) < len(data)
            tag = headers["ETag"]
            status, _, body = request("gzip", tag)
            assert status == 304 and body == b""
            for value in ("identity", "br", "*, gzip;q=0", "gzip;q=bad"):
                status, plain, body = request(value, tag)
                assert status == 200 and body == data and "Content-Encoding" not in plain
            assert request("gzip", method="HEAD")[2] == b""
            br = src.with_suffix(".wasm.br")
            br.write_bytes(b"br fixture")
            status, headers, body = request("br, gzip", tag)
            assert status == 200 and headers["Content-Encoding"] == "br" and body == br.read_bytes()
            assert request("gzip;q=1, br;q=0.2")[1]["Content-Encoding"] == "gzip"
            assert request("*, br;q=0")[1]["Content-Encoding"] == "gzip"
            assert request("br;q=0, gzip;q=0")[2] == data
            assert request("identity;q=1, br;q=0.2")[2] == data
            assert request("br", headers["ETag"])[0] == 304
            os.utime(br, (1, 1))
            src.write_bytes(b"next")
            os.utime(packed, (1, 1))
            assert request("gzip", tag)[2] == b"next"
        finally:
            server.shutdown()
            thread.join()
print("web preview HTTP/1.1, Brotli, gzip, cache validation, raw fallback and rebuild passed")
