"""Authority handoff acceptance. Two project copies, one shared durable world."""
import json
from pathlib import Path
import re
import socket
import subprocess
import sys
import tempfile
import time
from contextlib import ExitStack


def port():
    with socket.socket(type=socket.SOCK_DGRAM) as udp, socket.socket() as tcp:
        udp.bind(('127.0.0.1', 0))
        number = udp.getsockname()[1]
        if number == 65535:
            return port()
        try:
            tcp.bind(('127.0.0.1', number + 1))
        except OSError:
            return port()
        return number


def wait_for(proc, log, marker):
    until = time.monotonic() + 15
    while marker not in log.read_text():
        if proc.poll() is not None or time.monotonic() > until:
            raise RuntimeError('missing server state ' + marker)
        time.sleep(.01)


def result(log):
    m = re.search(r'ticks=(\d+) checksum=(\d+)', log.read_text())
    assert m, 'no final checksum'
    return m.groups()


with tempfile.TemporaryDirectory() as tmp, ExitStack() as stack:
    root = Path(tmp)
    world = root / 'shared'
    for name in ['a', 'b']:
        project = root / name
        project.mkdir()
        (project / 'rules.json').write_text(json.dumps({
            'actor': {'tickRate': 60, 'maxPlayers': 2, 'mode': 'deathmatch'}, 'regionOwnership': {}}))
        (project / 'map.json').write_text(json.dumps({
            'players': [{'team': 1}, {'team': 2}], 'spawns': [[4, 2, 4], [8, 2, 4]], 'colliders': []}))

    def stop(p):
        if p.poll() is None:
            p.kill()
            p.wait()

    ports = {}

    def run(label, *args, host='a', directory=world, seed='18446744073709551615', uid='1'*32):
        log = root / (label + '.log')
        ports[label] = str(port())
        cmd = [sys.argv[1], '--loopback', '--project', str(root / host), '--port', ports[label],
               '--world-id', uid, '--world-dir', str(directory), '--world-seed', seed, *args]
        with log.open('w') as stream:
            p = subprocess.Popen(cmd, stdout=stream, stderr=subprocess.STDOUT)
        stack.callback(stop, p)
        return p, log

    def refuse(label, *args, **kwargs):
        p, log = run(label, *args, **kwargs)
        assert p.wait(timeout=45) != 0 and 'FPS authority:' not in log.read_text(), label

    def checkpoint(directory):
        # Checkpoints order components by stable world ID. Simulation::checksum()
        # also includes process-local ECS entity handles, which can be remapped.
        records = list(directory.glob('checkpoint-*.bin'))
        return max(records, key=lambda p: int(p.stem.split('-')[1])).read_bytes()

    standby = ['--world-standby-seconds', '10']
    refuse('missing', *standby)
    assert not world.exists()
    baseline, ref = run('continuous', '--world-handoff-tick', '150', directory=root / 'reference')
    owner, src = run('owner', '--world-handoff-tick', '96', '--world-checkpoint-ticks', '32', '--world-async')
    wait_for(owner, src, 'FPS authority:')
    spare, dst = run('standby', *standby, '--world-min-tick', '96', '--world-handoff-tick', '150', host='b')
    wait_for(spare, dst, 'Standby waiting')
    assert owner.poll() is None and 'FPS authority:' not in dst.read_text()
    assert owner.wait(timeout=15) == 0 and 'Handoff checkpoint committed at tick 96' in src.read_text()
    assert spare.wait(timeout=15) == 0 and 'recovered at tick 96' in dst.read_text()
    assert baseline.wait(timeout=15) == 0 and result(ref)[0] == result(dst)[0] == '150'
    expected = checkpoint(root / 'reference')
    assert expected == checkpoint(world), 'handoff diverged from continuous authority'
    print('PASS authority handoff at tick 96, byte-identical durable state at tick 150')
    refuse('stale', *standby, '--world-min-tick', '151')
    refuse('seed', *standby, seed='1')
    refuse('uuid', *standby, uid='2'*32)
    print('PASS missing world, stale tick, wrong seed and wrong UUID refused before bind')
    crash_dir = root / 'crash'
    active, log = run('crash', '--world-checkpoint-ticks', '12', directory=crash_dir)
    wait_for(active, log, 'FPS authority:')
    takeover, recovered = run('takeover', *standby, '--world-handoff-tick', '150', directory=crash_dir, host='b')
    wait_for(takeover, recovered, 'Standby waiting')
    time.sleep(.45)
    stop(active)
    assert takeover.wait(timeout=15) == 0
    tick = re.search(r'recovered at tick (\d+)', recovered.read_text())
    assert tick and int(tick[1]) > 0 and result(recovered)[0] == '150' and checkpoint(crash_dir) == expected
    print('PASS authority crash recovery from disk at tick', tick[1], 'with byte-identical durable state')

    # A real UDP peer stays alive through loss of the authority and a failed redial.
    live = root / 'live'
    active, log = run('primary', '--world-checkpoint-ticks', '12', directory=live)
    wait_for(active, log, 'FPS authority:')
    backup, log = run('backup', *standby, directory=live, host='b')
    wait_for(backup, log, 'Standby waiting')
    out = root / 'peer.log'
    with out.open('w') as stream:
        peer = subprocess.Popen([sys.argv[2], str(root / 'a'), ports['primary'], ports['backup']],
                                stdout=stream, stderr=subprocess.STDOUT)
    stack.callback(stop, peer)
    wait_for(peer, out, 'Primary confirmed')
    stop(active)
    wait_for(backup, log, 'FPS authority:')
    assert peer.wait(timeout=20) == 0 and 'Standby confirmed' in out.read_text(), out.read_text()
    print('PASS authority automatic UDP failover after primary loss and failed dial', out.read_text().splitlines()[-1])
