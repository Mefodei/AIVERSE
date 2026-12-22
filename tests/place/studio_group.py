"""Launch real isolated loopback Place groups. Use --windows for graphical clients."""
import argparse
import contextlib
import pathlib
import socket
import sys
import subprocess
import tempfile
import time

def wait_for(process, predicate, label, timeout=40):
    until = time.monotonic() + timeout
    while time.monotonic() < until:
        if process.poll() is not None:
            raise RuntimeError(f"{label} exited with code {process.returncode}")
        if predicate():
            return
        time.sleep(0.05)
    raise RuntimeError(f"timeout waiting for {label}")

@contextlib.contextmanager
def group(args):
    with tempfile.TemporaryDirectory(prefix="place group ") as root:
        path = pathlib.Path(root)
        command = [args.binary, "studio", "--scene", args.scene, "--control", root]
        if not args.windows:
            command.append("--headless")
        process = subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            wait_for(process, (path / "ready").exists, "two authenticated peers")
            port = int((path / "ready").read_text())
            assert 0 < port <= 65535
            assert not list(path.glob("ticket*"))
            ids = [(path / f"joined{i}").read_text() for i in [1, 2]]
            assert ids[0] != ids[1] and all(int(x) > 0 for x in ids)
            if args.windows:
                time.sleep(2)
                assert process.poll() is None
            yield process, path, port, ids
        finally:
            (path / "stop").touch()
            try:
                code = process.wait(10)
            except subprocess.TimeoutExpired:
                process.terminate()
                process.wait(5)
                raise
            if sys.exc_info()[0] is None:
                assert code == 0 and not (path / "error").exists()
                assert not (path / "profile").exists() and not (path / "profile.tmp").exists()
                assert not list(path.glob("client[12]*")) and not list(path.glob("profile[12]*"))
                assert not (path / "network").exists() and not (path / "network.tmp").exists()
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
            probe.bind(("127.0.0.1", port))

def network(process, path, after=0, expected=None):
    def sample():
        nonlocal snapshot
        try:
            raw = (path / "network").read_bytes()
        except (FileNotFoundError, PermissionError):
            return False
        assert len(raw) <= 512 and raw.endswith(b"\n") and set(raw) <= set(b"0123456789 \n")
        header, *rows = raw.splitlines()
        version, tick, micros, limited, count = map(int, header.split())
        assert version == 2 and count == len(rows) - 1 <= 2
        traffic = tuple(map(int, rows.pop().split()))
        profile, sent, dropped, delivered, duplicated = traffic
        assert profile in range(6) and dropped <= sent + duplicated and delivered <= sent + duplicated
        if expected is not None and profile != expected:
            return False
        peers = {}
        for row in rows:
            slot, snapshots, size, reliable, starved, relevant, budget = map(int, row.split())
            assert 0 < slot <= 255 and slot not in peers
            peers[slot] = (snapshots, size, reliable, starved)
        if tick <= after or count != 2 or not all(p[0] and p[1] for p in peers.values()):
            return False
        snapshot = tick, peers, traffic
        return True

    snapshot = None
    wait_for(process, sample, "active peer traffic", timeout=10)
    return snapshot

def change_profile(session, name, index):
    process, path, _, _ = session
    before, _, previous = network(process, path)
    tmp = path / "profile.tmp"
    tmp.write_bytes((name + "\n").encode("ascii"))
    tmp.replace(path / "profile")
    tick, _, actual = network(process, path, before, index)
    assert all(a <= b for a, b in zip(previous[1:], actual[1:]))
    return tick, actual

def simulate(session):
    process, path, port, ids = session
    _, _, initial = network(process, path)
    assert initial[0] == 0
    for i, name in enumerate(("lan", "wifi", "4g", "3g", "bad"), 1):
        tick, traffic = change_profile(session, name, i)
    # Loss must be produced by this profile, not inherited from the earlier ones.
    for _ in range(8):
        tick, _, current = network(process, path, tick, 5)
        if current[2] > traffic[2] and current[3] > traffic[3]:
            break
    assert current[2] > traffic[2] and current[3] > traffic[3]
    change_profile(session, "invalid", 5)
    tick, restored = change_profile(session, "off", 0)
    _, _, clean = network(process, path, tick, 0)
    assert clean[2] == restored[2] and clean[3] > restored[3]
    assert int((path / "ready").read_text()) == port
    assert [(path / f"joined{i}").read_text() for i in [1, 2]] == ids
    print("PASS live profile changes, measured loss and recovery on the same connection group")

def individual_links(session):
    process, path, _, _ = session
    def select(client, name):
        tmp = path / f"profile{client}.tmp"
        tmp.write_bytes((name + "\n").encode("ascii"))
        tmp.replace(path / f"profile{client}")

    def sample(client):
        # Place atomically replaces each client snapshot every 100 ms. A
        # concurrent replacement can deny a Windows open or leave a gap.
        # Wait only for this read, including callers that index it directly.
        deadline = time.monotonic() + 1
        while True:
            try:
                raw = (path / f"client{client}").read_text()
                break
            except (FileNotFoundError, PermissionError) as error:
                if sys.platform != "win32":
                    if isinstance(error, FileNotFoundError):
                        return []
                    raise
                if process.poll() is not None or time.monotonic() >= deadline:
                    raise
                time.sleep(0.05)
        values = list(map(int, raw.split()))
        assert len(values) == 8 and min(values) >= 0
        return values

    select(1, "bad")
    select(2, "lan")
    wait_for(process, lambda: sample(1)[:1] == [5] and sample(2)[:1] == [1], "independent profiles")
    before = sample(1)[2]
    wait_for(process, lambda: sample(1)[2] > before, "client 1 loss")
    assert sample(2)[2] == 0 and network(process, path)[2][0] == 0
    select(1, "off")
    wait_for(process, lambda: sample(1)[0] == 0, "client 1 recovery")
    reconnect(session)
    assert sample(2)[0] == 1 and sample(1)[0] == 0
    print("PASS independent client loss, profile recovery and reconnect")

def reconnect(session):
    process, path, port, ids = session
    tick, peers, traffic = network(process, path)
    later, current, _ = network(process, path, tick)
    assert peers.keys() == current.keys()
    for slot, previous in peers.items():
        assert all(a <= b for a, b in zip(previous, current[slot]))
    first = (path / "joined1").stat().st_mtime_ns
    (path / "reconnect").touch()
    wait_for(process, lambda: not (path / "reconnect").exists() and (path / "ready").exists(), "resume")
    assert int((path / "ready").read_text()) == port
    network(process, path, later, traffic[0])
    assert (path / "joined1").stat().st_mtime_ns == first
    assert [(path / f"joined{i}").read_text() for i in [1, 2]] == ids

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("binary")
    parser.add_argument("scene")
    parser.add_argument("--windows", action="store_true")
    args = parser.parse_args()
    with group(args) as primary:
        if not args.windows:
            with group(args) as second:
                assert second[2] != primary[2]
                change_profile(second, "wifi", 2)
                assert network(primary[0], primary[1])[2][0] == 0
                reconnect(second)
            print("PASS concurrent Place groups on separate ports, independent stop")
        simulate(primary)
        individual_links(primary)
    print("PASS two clients, same character after reconnect, server port released")

if __name__ == "__main__":
    main()
