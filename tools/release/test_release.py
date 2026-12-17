#!/usr/bin/env python3
"""Tests of the builds-branch tooling.

    python3 tools/release/test_release.py [path/to/aiversemcp [templates-directory]]

1. index.json (publish_builds.write_index): fake packages for windows / macos / linux, every field checked.
   macOS architecture check (package_engine.check_mac_archs) and the release workflow helpers
   (release_assets.py: tag/version match, release notes, local path scan).
2. With an aiversemcp path: package_engine.py --platform linux from a folder holding only that aiversemcp (a
   tools-only package), unpack it to a temp folder outside the repo and drive the unpacked aiversemcp over
   MCP stdio WITHOUT --engine: tools/list, create_project from a template, map_generate, map_validate,
   map_ascii, rules_schema. The source path compiled into that copy is overwritten with a missing one
   (as on a machine that never had the sources), so it must find the engine next to itself; the
   templates come from the configured package catalog. HOME is a temp folder (recent projects).
"""
import hashlib, json, os, shutil, stat, struct, subprocess, sys, tempfile, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
import publish_builds  # noqa: E402
import package_engine  # noqa: E402
import release_assets  # noqa: E402


def fake_pe(machine):
    head = bytearray(0x100)
    head[:2] = b"MZ"
    struct.pack_into("<I", head, 0x3C, 0x80)
    head[0x80:0x84] = b"PE\0\0"
    struct.pack_into("<H", head, 0x84, machine)
    return bytes(head)


def fake_elf(machine):
    head = bytearray(64)
    head[:4] = b"\x7fELF"
    struct.pack_into("<H", head, 18, machine)
    return bytes(head)


def fake_macho(cpu):
    return b"\xcf\xfa\xed\xfe" + struct.pack("<I", cpu) + bytes(56)


def write_zip(path, files):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with zipfile.ZipFile(path, "w") as z:
        for name, data in files.items():
            z.writestr(name, data)


def test_index():
    with tempfile.TemporaryDirectory(prefix="rts-index-") as work:
        pkgs = {
            "windows/AIVERSE-0.2.0-aaaaaaaa-windows.zip": {
                "AIVERSE/bin/aiversemcp.exe": fake_pe(0x8664), "AIVERSE/bin/aiverse_editor.exe": b"x",
                "AIVERSE/bin/aiverse_headless.exe": fake_pe(0x8664), "AIVERSE/templates/skirmish/game.json": b"{}"},
            "macos/AIVERSE-0.2.0-aaaaaaaa-macos.zip": {
                "AIVERSE/bin/aiversemcp": b"\xca\xfe\xba\xbe" + bytes(60),
                "AIVERSE/bin/AiverseEditor.app/Contents/MacOS/AiverseEditor": b"x"},
            "macos/AIVERSE-0.1.9-bbbbbbbb-macos.zip": {"AIVERSE/bin/aiversemcp": fake_macho(0x0100000C)},
            "linux/AIVERSE-0.2.0-aaaaaaaa-linux.zip": {
                "AIVERSE/bin/aiversemcp": fake_elf(62), "AIVERSE/bin/aiverse_headless": fake_elf(62)},
        }
        studio = "macos/AIVERSE-0.3.0-cccccccc-macos.zip"
        pkgs[studio] = {"AIVERSE/bin/AiverseStudioHTML5.app/Contents/MacOS/AiverseStudioHTML5": fake_macho(0x0100000C),
                       "AIVERSE/bin/AiverseEditor.app/Contents/MacOS/AiverseEditor": b"x"}
        gtk = "linux/AIVERSE-0.3.0-dddddddd-linux.zip"
        pkgs[gtk] = {"AIVERSE/bin/AiverseStudio": fake_elf(183), "AIVERSE/bin/aiverse_editor": b"x"}
        win_studio = "windows/AIVERSE-0.3.0-eeeeeeee-windows.zip"
        pkgs[win_studio] = {"AIVERSE/bin/AiverseStudio.exe": fake_pe(0x8664),
                            "AIVERSE/bin/aiverse_editor.exe": b"x"}
        for rel, files in pkgs.items():
            write_zip(os.path.join(work, rel), files)
        order = list(pkgs)
        idx = publish_builds.write_index(work, order, "owner/repo")
        with open(os.path.join(work, "index.json"), encoding="utf-8") as fh:
            assert json.load(fh) == idx, "index.json differs from the returned index"
        assert idx["schema"] == 1 and idx["repository"] == "owner/repo" and idx["branch"] == "builds", idx
        assert [p["file"] for p in idx["packages"]] == order, "packages keep the newest-first order"
        by = {p["file"]: p for p in idx["packages"]}
        assert by[studio]["editor"] == "AIVERSE/bin/AiverseStudioHTML5.app"
        assert by[gtk]["editor"] == "AIVERSE/bin/AiverseStudio"
        assert by[win_studio]["editor"] == "AIVERSE/bin/AiverseStudio.exe"
        assert [by[key]["arch"] for key in (studio, gtk, win_studio)] == ["arm64", "arm64", "x86_64"]
        w = by[order[0]]
        assert (w["platform"], w["arch"], w["version"], w["commit"]) == ("windows", "x86_64", "0.2.0", "aaaaaaaa"), w
        assert w["rtsmcp"] == "AIVERSE/bin/aiversemcp.exe" and w["editor"] == "AIVERSE/bin/aiverse_editor.exe", w
        assert w["headless"] == "AIVERSE/bin/aiverse_headless.exe" and w["root"] == "AIVERSE", w
        assert w["url"] == "https://raw.githubusercontent.com/owner/repo/builds/" + order[0], w
        data = open(os.path.join(work, order[0]), "rb").read()
        assert w["size"] == len(data) and w["sha256"] == hashlib.sha256(data).hexdigest(), w
        m = by[order[1]]
        assert m["arch"] == "universal" and m["editor"] == "AIVERSE/bin/AiverseEditor.app" and m["headless"] is None, m
        assert by[order[2]]["arch"] == "arm64" and by[order[2]]["version"] == "0.1.9", by[order[2]]
        l = by[order[3]]
        assert l["arch"] == "x86_64" and l["editor"] is None and l["rtsmcp"] == "AIVERSE/bin/aiversemcp", l
    for url, slug in [("https://github.com/chromealex/AIVERSE", "chromealex/AIVERSE"),
                      ("https://github.com/chromealex/AIVERSE.git", "chromealex/AIVERSE"),
                      ("git@github.com:chromealex/AIVERSE.git", "chromealex/AIVERSE")]:
        assert publish_builds.repo_slug(url) == slug, (url, publish_builds.repo_slug(url))
    print("index.json: ok")


def fake_fat(*cpus):
    head = struct.pack(">II", 0xCAFEBABE, len(cpus))
    for cpu in cpus:
        head += struct.pack(">IIIII", cpu, 0, 0x4000 * (1 + len(head)), 0x100, 14)
    return head + bytes(64)


def expect_exit(fn, *args):
    try:
        fn(*args)
    except SystemExit as e:
        return str(e.code)
    raise AssertionError(f"{fn.__name__} did not refuse")


def test_mac_archs():
    arm, x86 = 0x0100000C, 0x01000007
    assert package_engine.macho_archs(fake_macho(arm)) == {"arm64"}
    assert package_engine.macho_archs(fake_macho(x86)) == {"x86_64"}
    assert package_engine.macho_archs(fake_fat(x86, arm)) == {"arm64", "x86_64"}
    assert package_engine.macho_archs(b"\xca\xfe\xba\xbe\x00\x00\x00\x34" + bytes(64)) is None, "a Java class is not Mach-O"
    assert package_engine.macho_archs(fake_elf(62)) is None and package_engine.macho_archs(b"#!/bin/sh\n") is None
    with tempfile.TemporaryDirectory(prefix="rts-macarch-") as tmp:
        app = os.path.join(tmp, "Studio.app", "Contents", "MacOS")
        os.makedirs(app)
        def put(name, data):
            with open(os.path.join(app, name), "wb") as f:
                f.write(data)
        put("Studio", fake_fat(x86, arm))
        put("readme.txt", b"text")
        put("aiversemcp", fake_fat(arm, x86))
        root = [os.path.join(tmp, "Studio.app")]
        assert package_engine.check_mac_archs(root, "universal") == 2
        assert package_engine.check_mac_archs(root, "arm64") == 2
        put("aiversemcp", fake_macho(arm))
        assert "not universal" in expect_exit(package_engine.check_mac_archs, root, "universal")
        assert package_engine.check_mac_archs(root, "arm64") == 2
        put("aiversemcp", fake_macho(x86))   # the 4.0.0 case: cmake under Rosetta, no CMAKE_OSX_ARCHITECTURES
        msg = expect_exit(package_engine.check_mac_archs, root, "arm64")
        assert "aiversemcp: x86_64" in msg and tmp not in msg, msg
        empty = os.path.join(tmp, "empty")
        os.makedirs(empty)
        assert "no Mach-O" in expect_exit(package_engine.check_mac_archs, [empty], "universal")
    print("macOS architectures: ok")


def test_release_assets():
    assert release_assets.check_tag("v4.1.0", "4.1.0") == ""
    assert release_assets.check_tag("v4.1.0-rc.1", "4.1.0") == ""
    assert "does not match" in release_assets.check_tag("v4.0.0", "4.1.0")
    assert "is not v" in release_assets.check_tag("4.1.0", "4.1.0")
    assert "is not v" in release_assets.check_tag("v4.1", "4.1.0")
    assert release_assets.engine_version().count(".") == 2
    releases = {"next": {"version": "4.2.0", "summaryEn": "Next summary."},
                "releases": [{"version": "4.1.0", "summaryEn": "Summary EN.", "summary": "Сводка.",
                              "highlights": [{"title": "Т", "titleEn": "Title", "text": "Текст", "textEn": "Text."},
                                             {"title": "Только русский", "text": "Текст"}]}]}
    with tempfile.TemporaryDirectory(prefix="rts-notes-") as assets:
        for name in ("AIVERSE-4.1.0-0123abcd-macos.zip", "AIVERSE-4.1.0-0123abcd-windows.zip",
                     "AIVERSE-4.1.0-sample-Skirmish-android.apk", "AIVERSE-4.1.0-sample-Skirmish-ios-simulator.zip",
                     "AIVERSE-4.1.0-sample-Skirmish-web.zip", "notes.txt"):
            open(os.path.join(assets, name), "w").close()
        body = release_assets.notes("4.1.0", releases, "0123abcdef9876", assets)
    assert body.startswith("Summary EN.\n"), body
    assert "**Title**\n\nText.\n" in body and "**Только русский**" in body, body
    assert "universal (Apple Silicon and Intel)" in body and "iOS Simulator" in body and "Android (APK" in body, body
    assert "notes.txt" not in body and "Packages are built from 0123abcdef." in body, body
    assert body.rstrip().endswith("(" + release_assets.SITE + ")"), body
    assert release_assets.notes("4.2.0", releases).startswith("Next summary.\n")
    assert release_assets.notes("9.9.9", releases).startswith("AIVERSE 9.9.9.\n")
    with tempfile.TemporaryDirectory(prefix="rts-scan-") as tmp:
        app = os.path.join(tmp, "Game.app")
        os.makedirs(app)
        with open(os.path.join(app, "Game"), "wb") as f:
            f.write(b"\0assert failed in src/engine/core/a.cpp\0")
        release_assets.scan([app], [os.path.join(tmp, "work")])
        with open(os.path.join(app, "Game"), "ab") as f:
            f.write(os.path.join(tmp, "work", "dist", "a.cpp").encode())
        msg = expect_exit(release_assets.scan, [app], [os.path.join(tmp, "work")])
        # "build, home path" when the temporary folder is inside the home folder (the Windows default)
        assert "Game.app/Game: build" in msg and tmp not in msg, msg
    print("release workflow helpers: ok")


def unzip_with_modes(path, dest):
    """zipfile.extractall drops the executable bits package_engine.py stored; restore them."""
    with zipfile.ZipFile(path) as z:
        for info in z.infolist():
            out = z.extract(info, dest)
            mode = (info.external_attr >> 16) & 0o777
            if mode and not info.is_dir():
                os.chmod(out, mode)


def forget_source_dir(src, dst, source_dir):
    """Copy of an executable whose compiled-in AIVERSE_SOURCE_DIR points nowhere (same length, so the
    binary stays valid): what a package built on another machine sees."""
    data = open(src, "rb").read()
    old = source_dir.encode()
    new = ("/nonexistent-rts-src" + "x" * len(old))[:len(old)].encode()
    assert len(old) >= 8 and old in data, f"{source_dir} is not compiled into {src}"
    with open(dst, "wb") as f:
        f.write(data.replace(old, new))
    os.chmod(dst, 0o755)


class Mcp:
    def __init__(self, exe, cwd, home, templates_dir):
        # no --engine: the packaged aiversemcp must find AIVERSE/ next to itself
        env = dict(os.environ, HOME=home, USERPROFILE=home, AIVERSE_TEMPLATES_DIR=templates_dir)
        env.pop("AIVERSE_ENGINE_DIR", None)
        self.p = subprocess.Popen([exe, "--no-editor", "--port", "1"], cwd=cwd, stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, text=True, env=env)
        self.seq = 0

    def request(self, method, params=None):
        self.seq += 1
        self.p.stdin.write(json.dumps({"jsonrpc": "2.0", "id": self.seq, "method": method, "params": params or {}}) + "\n")
        self.p.stdin.flush()
        msg = json.loads(self.p.stdout.readline())
        assert msg.get("id") == self.seq and "error" not in msg, msg
        return msg["result"]

    def call(self, name, args=None):
        r = self.request("tools/call", {"name": name, "arguments": args or {}})
        text = r["content"][0]["text"]
        assert not r.get("isError"), f"{name}: {text}"
        return text

    def close(self):
        self.p.stdin.close()
        assert self.p.wait(timeout=60) == 0


def test_package(aiversemcp, templates_dir):
    with tempfile.TemporaryDirectory(prefix="rts-tools-pkg-") as tmp:
        bin_dir = os.path.join(tmp, "bin")
        os.makedirs(bin_dir)
        forget_source_dir(aiversemcp, os.path.join(bin_dir, "aiversemcp"), ROOT)
        zpath = subprocess.check_output([sys.executable, os.path.join(HERE, "package_engine.py"), "--platform", "linux",
                                         "--bin", bin_dir, "--out", os.path.join(tmp, "dist"),
                                         # a test build (not AIVERSE_PORTABLE_PATHS): the zip is private and deleted below
                                         "--allow-local-paths"], text=True).strip()
        assert os.path.basename(zpath).endswith("-linux.zip"), zpath
        unpacked = os.path.join(tmp, "unpacked")
        unzip_with_modes(zpath, unpacked)
        os.remove(zpath)
        exe = os.path.join(unpacked, "AIVERSE", "bin", "aiversemcp")
        assert os.stat(exe).st_mode & stat.S_IXUSR, "aiversemcp lost its executable bit"
        work, home = os.path.join(tmp, "work"), os.path.join(tmp, "home")
        os.makedirs(work)
        os.makedirs(home)
        catalog = os.path.realpath(templates_dir)
        assert os.path.isfile(os.path.join(catalog, "skirmish", "game.json")), catalog
        mcp = Mcp(exe, work, home, catalog)
        try:
            init = mcp.request("initialize", {"protocolVersion": "2025-06-18"})
            assert init["serverInfo"]["name"] == "aiverse", init
            tools = {t["name"] for t in mcp.request("tools/list")["tools"]}
            for need in ("create_project", "map_generate", "map_validate", "map_ascii", "match_run", "rules_schema"):
                assert need in tools, f"tools/list lacks {need}"
            # Every listed template must resolve inside the installed catalog.
            templates = json.loads(mcp.call("list_projects"))["templates"]
            dirs = [t["dir"] for t in templates if "dir" in t]
            assert dirs and all(os.path.commonpath([catalog, os.path.realpath(d)]) == catalog for d in dirs), dirs
            created = json.loads(mcp.call("create_project", {"name": "Bundle Check", "template": "skirmish",
                                                              "location": os.path.join(tmp, "projects")}))
            assert created.get("ok") and os.path.isfile(os.path.join(created["dir"], "game.json")), created
            mcp.call("map_generate", {"width": 48, "height": 40, "players": 2, "seed": 7})
            valid = json.loads(mcp.call("map_validate"))
            assert not valid.get("errors"), valid
            ascii_map = mcp.call("map_ascii", {"maxWidth": 64})
            assert len(ascii_map.splitlines()) >= 20, ascii_map
            schema = mcp.call("rules_schema")   # reads docs/ from the packaged engine
            assert len(schema) > 1000, schema[:200]
        finally:
            mcp.close()
    print(f"packaged aiversemcp: ok ({len(tools)} tools)")


if __name__ == "__main__":
    test_index()
    test_mac_archs()
    test_release_assets()
    if len(sys.argv) > 1:
        catalog = sys.argv[2] if len(sys.argv) > 2 else os.environ.get("AIVERSE_TEMPLATES_DIR")
        if not catalog:
            catalog = os.path.join(os.environ.get("AIVERSE_PACKAGES_HOME", os.path.expanduser("~/.aiverse/packages")), "templates")
        test_package(os.path.abspath(sys.argv[1]), catalog)
