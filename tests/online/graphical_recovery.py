"""Manual Mac acceptance: two real AiverseGame processes and a regional relay failure."""
import argparse
import json
import os
from pathlib import Path
import shutil
import socket
import sqlite3
import subprocess
import sys
import tempfile
import time
from contextlib import ExitStack, closing

from online_backend_test import ROOT, free_port, wait_port
import workshop_recovery


def run(build, out, stack, profile=None, seed=51000, max_seconds=None, min_tick=60, workshop=False, standard=False):
    client = build / 'AiverseGame.app/Contents/MacOS/AiverseGame'
    game = out/'game'
    if workshop:
        level = workshop_recovery.prepare(ROOT, game)
    else:
        level = 'maps/range.json'
        shutil.copytree(ROOT/'demos/selection-targeting', game)
        # The stock client has no project-specific oak selection extension.
        rules = json.loads((game/'rules.json').read_text())
        del rules['nativeModules'], rules['commands']
        (game/'rules.json').write_text(json.dumps(rules))
    (game/'engine').symlink_to(ROOT/'engine/assets', target_is_directory=True)
    (game/'ui').mkdir(exist_ok=True)
    port = free_port()
    manifest = json.loads((game/'game.json').read_text())
    manifest['online'] = dict(url=f'http://127.0.0.1:{port}', protocol=3, map='duel', autoJoin=True)
    (game/'game.json').write_text(json.dumps(manifest))
    (game/'ui/main.lua').write_text("""
local joins = {}
game.on("online", function(e)
    if e.event == "matched" then
        table.insert(joins, {match=e.match, slot=e.slot, team=e.team, tick=e.restoreTick})
        storage.save("joins", joins)
    elseif e.event == "joinFailed" then storage.save("failure", {step="join"}) end
end)
game.on("battleFailed", function(e) storage.save("failure", {step="battle", reason=e.reason}) end)
online.signIn(function(r)
    if not r.ok then storage.save("failure", {step="login", code=r.code}) return end
    online.queue("duel", function(q)
        if not q.ok then storage.save("failure", {step="queue", code=q.code}) end
    end)
end)
""" + (workshop_recovery.PROBE if workshop else ""))

    def launch(name, argv, **env):
        log = stack.enter_context((out/(name+'.log')).open('wb'))
        p = subprocess.Popen(argv, stdout=log, stderr=subprocess.STDOUT, env=dict(os.environ, **env))
        def stop():
            if p.poll() is None:
                p.kill()
                p.wait()
        stack.callback(stop)
        return p

    keys = []
    for name in ('server', 'control'):
        path = out/(name+'.key')
        path.write_bytes(subprocess.check_output([build/'aiverse_battle', 'keygen']))
        path.chmod(0o600)
        stack.callback(path.unlink, missing_ok=True)
        keys.extend(['--'+name+'-key-file', path])
    nodes, relays, links = [], [], []
    for i in range(2):
        udp, tcp = free_port(socket.SOCK_DGRAM), free_port()
        public = udp
        if profile:
            link = subprocess.Popen([build/'aiverse_online_tests', '--recovery-link', profile,
                                     str(udp), str(seed + 100*i)], stdout=subprocess.PIPE, text=True)
            stack.enter_context(link)
            stack.callback(link.terminate)
            public = int(link.stdout.readline())
            links.append(link)
        address = f'127.0.0.1:{public}'
        node = dict(id=f'relay{i}', address=address, control=f'127.0.0.1:{tcp}',
                    region=('east', 'west')[i], recovery=True)
        nodes.append(node)
        p = launch(node['id'], [build/'aiverse_server', '--loopback', '--udp-port', '0', '--ws-port', '0',
                   '--hosted-only', '--battle-port', str(udp), '--public-address', address,
                   '--control-port', str(tcp), *keys])
        wait_port(tcp, p, node['id'])
        relays.append(p)
    if workshop:
        alloc = json.loads((game / 'online/allocate.json').read_text())
        assert alloc['gameId'] == manifest['id'] and alloc['mapId'] == 'duel'
    else:
        alloc = dict(gameId=manifest['id'], mapId='duel', tickRate=20, joinTimeoutMs=30000)
    alloc['map'] = dict(file=level, dataHash='1f', slotTeams=[1, 2])
    queue = dict(id='duel', mode='lockstep', teams=2, teamSize=1, fleet=nodes, allocate=alloc)
    config = out/'online.json'
    config.write_text(json.dumps(dict(schema=1, game=manifest['id'], queues=[queue])))
    db = out/'online.sqlite'
    online = launch('online', [sys.executable, '-B', ROOT/'tools/online/server.py', '--db', db,
                    'serve', *([] if standard else ['--fast-recovery']), '--config', config,
                    '--port', str(port), '--battle-tool', build/'aiverse_battle', *keys])
    wait_port(port, online, 'Online')
    conn = stack.enter_context(closing(sqlite3.connect(f'{db.as_uri()}?mode=ro', uri=True)))
    players = []
    for name in ('a', 'b'):
        save = out/name
        save.mkdir()
        players.append(launch(name, [client, '--project', game, '--size', '640x400'],
                              AIVERSE_UI_SAVE_DIR=str(save), AIVERSE_BACKGROUND='1', AIVERSE_FRAME_TRACE='1'))
    print('started two graphical clients', flush=True)
    def frames(name):
        return (out/(name+'.log')).read_bytes().count(b'[mac-frame] avg/120')

    first_new = None

    def checkpoint(previous=None):
        nonlocal first_new
        end = time.monotonic()+80
        last = None
        resumed_frames = None
        milestones = set()
        while time.monotonic() < end:
            time.sleep(.05)
            for name, p in zip(('a','b'), players):
                assert p.poll() is None, (name, p.returncode)
                failure = out/name/'failure.json'
                assert not failure.exists(), (name, failure.read_text())
            row = conn.execute("SELECT m.id,m.server,r.checkpoint FROM matches m JOIN online_recovery r "
                               "ON m.id=r.match_id WHERE m.state='running'").fetchone()
            assert not conn.execute("SELECT 1 FROM matches WHERE state='void'").fetchone(), 'void match'
            if not row or not row[2]:
                continue
            mid, server, raw = row
            cp = json.loads(raw)
            assert cp['matchId'] == mid
            if previous:
                assert mid == previous[0] and cp['seed'] == previous[3]['seed'], 'match changed'
                if server == previous[1]:
                    continue
                assert server == nodes[1-primary]['address'], 'unexpected spare'
                for key in ('spare', 'a', 'b'):
                    if key in milestones:
                        continue
                    if key != 'spare' and b'[battle] resumed from tick ' not in (out/(key+'.log')).read_bytes():
                        continue
                    milestones.add(key)
                    print(key, 'ready seconds', round(time.monotonic() - stopped, 3), flush=True)
            if previous:
                events = [json.loads((out/n/'joins.json').read_text()) for n in ('a', 'b')]
                if any(len(j) < 2 for j in events):
                    continue
                restore = events[0][1]['tick']
                assert all(len(j) == 2 and all(e['match'] == mid for e in j) and
                           all(j[0][k] == j[1][k] for k in ('slot','team')) for j in events), 'seat changed'
                assert restore == events[1][1]['tick'] and restore >= previous[2], (
                    'restore ticks', restore, events[1][1]['tick'], 'agreed', previous[2])
                # The address changes before the first new checkpoint is written.
                if cp['tick'] <= restore:
                    continue
                if first_new is None:
                    first_new = time.monotonic() - stopped
                    print('first fresh checkpoint seconds', round(first_new, 3), flush=True)
                if resumed_frames is None:
                    resumed_frames = [frames(n) for n in ('a', 'b')]
            if last != cp['tick']:
                assert last is None or cp['tick'] > last, 'journal moved backwards'
                print('agreed tick', cp['tick'], 'checksum', cp['hash'], flush=True)
                last = cp['tick']
            if previous:
                if cp['tick'] < restore+60 or not all(frames(n) > k for n, k in zip(('a','b'), resumed_frames)):
                    continue
                if workshop and not all(workshop_recovery.observed(out, n, 2, (75, 95), restore+45) for n in ('a','b')):
                    continue
            elif cp['tick'] < min_tick or not all(frames(n) for n in ('a','b')):
                continue
            elif workshop and not all(workshop_recovery.observed(out, n, 1, (90, 100)) for n in ('a','b')):
                continue
            return mid, server, cp['tick'], cp
        raise AssertionError('no advancing checkpoint')
    before = checkpoint()
    primary = next(i for i, n in enumerate(nodes) if n['address'] == before[1])
    stopped = time.monotonic()
    relays[primary].kill()
    relays[primary].wait()
    print('primary stopped', flush=True)
    after = checkpoint(before)
    assert before[0] == after[0] and before[3]['seed'] == after[3]['seed']
    assert after[1] == nodes[1-primary]['address']
    seats = []
    for name in ('a','b'):
        joins = json.loads((out/name/'joins.json').read_text())
        assert len(joins) == 2 and joins[0]['tick'] == 0 and joins[1]['tick'] >= before[2]
        assert all(j['match'] == before[0] for j in joins)
        assert all(joins[0][k] == joins[1][k] for k in ('slot','team'))
        trace = (out/(name+'.log')).read_text(errors='replace').splitlines()
        starts = [int(s.split()[-1]) for s in trace if s.startswith('[battle] resumed from tick ')]
        assert starts == [joins[1]['tick']], (name, 'local snapshot not used', starts)
        print(name, 'local simulation start', starts[0], flush=True)
        seats.append(joins[1]['slot'])
        print(name, 'slot', seats[-1], 'restore tick', joins[1]['tick'], flush=True)
    assert sorted(seats) == [1,2]
    if workshop:
        workshop_recovery.verify(build, out, before[3], after[3])
    for i, link in enumerate(links):
        link.terminate()
        rows = [list(map(int, line.split())) for line in link.communicate(timeout=5)[0].splitlines()]
        assert link.returncode == 0 and sum(replies > 0 for _, _, replies in rows) >= 2
        sent = sum(r[0] for r in rows)
        dropped = sum(r[1] for r in rows)
        print(profile, 'relay', i, 'dropped', dropped, 'of', sent, flush=True)
        if profile in ('3g', 'bad'):
            assert 0 < dropped < sent, 'loss profile must exercise actual drops on each relay'
    if max_seconds is not None:
        assert first_new is not None and first_new <= max_seconds, (profile, first_new, max_seconds)
    print('PASS both Metal clients rendered before and after autoJoin')
    print('PASS same match and seed on spare, two distinct seats, advancing checksums')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('--profile', choices=('lan', 'wifi', '4g', '3g', 'bad'))
    parser.add_argument('--seed', type=int, default=51000)
    parser.add_argument('--max-seconds', type=float)
    parser.add_argument('--min-tick', type=int, default=60, help='earliest agreed tick for primary failure')
    parser.add_argument('--workshop', action='store_true', help='use the native Workshop build and verify commands')
    parser.add_argument('--standard', action='store_true', help='use default Online leases')
    args = parser.parse_args()
    build = args.build.resolve()
    if not __debug__:
        sys.exit('Run without -O so assertions are enabled')
    with tempfile.TemporaryDirectory(prefix='graphic-recovery-', dir=build) as temp, ExitStack() as stack:
        run(build, Path(temp), stack, args.profile, args.seed, args.max_seconds, args.min_tick, args.workshop, args.standard)
