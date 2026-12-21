#!/usr/bin/env python3
"""Online backend end to end: the reference server (tools/online/server.py) with the meta service, a real battle server
(aiverse_server --battle-port --control-port) behind its matchmaker, and the C++ client (aiverse_online_tests).
Also checks the server's HTTP surface directly: config validation, body limits, auth throttle, battle report collection
through a signed control channel, and authority-only endpoints.

Parties: join codes, leader-only queueing, party seating on one team, a member dropping out takes the party out of the
queue, voice tickets from aiverse_voicerelay, schema migration 1 -> 3.

Usage: online_backend_test.py --client aiverse_online_tests --battle aiverse_battle --server aiverse_server --meta aiverse_meta_service
       --voice aiverse_voicerelay
"""
import argparse
import base64
import hashlib
import io
import json
import os
import socket
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from concurrent.futures import Future
from contextlib import ExitStack, closing
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/online'))
import server as online  # noqa: E402  (tools/online/server.py)


def free_port(kind=socket.SOCK_STREAM):
    with socket.socket(socket.AF_INET, kind) as s:
        s.bind(('127.0.0.1', 0))
        return s.getsockname()[1]


def http(url, method='GET', body=None, token=None, raw=None, ctype='application/json'):
    data = raw if raw is not None else (json.dumps(body).encode() if body is not None else None)
    req = urllib.request.Request(url, data=data, method=method)
    if data is not None:
        req.add_header('Content-Type', ctype)
    if token:
        req.add_header('Authorization', 'Bearer ' + token)
    try:
        with urllib.request.urlopen(req, timeout=20) as r:
            return r.status, json.loads(r.read() or b'{}')
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b'{}')


def wait_port(port, proc, what):
    for _ in range(400):
        if proc.poll() is not None:
            raise SystemExit('%s exited early: %s' % (what, proc.stdout.read() if proc.stdout else ''))
        try:
            with socket.create_connection(('127.0.0.1', port), timeout=0.2):
                return
        except OSError:
            time.sleep(0.05)
    raise SystemExit('%s did not listen on %d' % (what, port))


def check(cond, what):
    if not cond:
        raise SystemExit('FAIL: ' + what)


def rejected_body_checks():
    # A reset on close depends on socket timing. Check the unread bytes directly.
    handler = online.handler(None)
    for method in ('POST', 'PUT'):
        for size, status, unread in ((2, 415, b'next'), (online.MAX_BODY + 1, 413, b'{}next')):
            req = handler.__new__(handler)
            req.headers = {'Content-Length': str(size), 'Content-Type': 'text/plain'}
            req.rfile = io.BytesIO(b'{}next')
            replies = []
            req.send = lambda code, body: replies.append(code)
            with socket.socket() as req.connection:
                req.handle_any(method)
            check(replies == [status], 'one response for rejected body')
            check(req.rfile.read() == unread, 'consume only the bounded body on 415')


def checkpoint_order_checks():
    # Deliver completed renewals through the same memory and journal path as a real relay.
    supervisor = online.Online.__new__(online.Online)
    supervisor.lease_ms, supervisor.renew_ms = 6000, 1000
    supervisor.recovering = {}
    lease = dict(owner='fixture', sent=online.now_ms()+60000)
    entry = dict(allocation=dict(seed=42, compatKey='workshop'), lease=lease)
    supervisor.hosted = {'m': entry}
    with closing(sqlite3.connect(':memory:')) as db:
        supervisor.db = db
        db.execute('CREATE TABLE matches(id TEXT, control TEXT, state TEXT)')
        db.execute("INSERT INTO matches VALUES ('m', 'local', 'running')")
        db.execute('CREATE TABLE online_recovery(match_id TEXT, checkpoint TEXT, captured_ms INTEGER)')
        db.execute("INSERT INTO online_recovery(match_id) VALUES ('m')")

        def deliver(cp):
            job = Future()
            job.set_result(dict(ok=True, owner=lease['owner'], until=str(lease['sent']), checkpoint=cp))
            lease['job'] = job
            supervisor.maintain_leases()
            raw, captured = db.execute('SELECT checkpoint, captured_ms FROM online_recovery').fetchone()
            check((json.loads(raw) if raw else None) == entry.get('checkpoint'), 'journal and memory agree')
            check(captured == (entry['captured_ms'] if raw else None), 'journal age matches snapshot')

        base = dict(entry['allocation'], matchId='m', ok=True, hash='60', history='aabb', tick=60)
        deliver(dict(base, tick=20, hash='20', history='aa'))
        deliver(base.copy())
        age = entry['captured'], entry['captured_ms']
        changes = db.total_changes
        for tick in (20, 60):
            deliver(dict(base, tick=tick, hash='20', history='aa'))
            check(entry['checkpoint'] == base, 'keep newest agreement on reordered and duplicate delivery')
            check((entry['captured'], entry['captured_ms']) == age, 'do not refresh checkpoint age')
            check(db.total_changes == changes, 'do not rewrite stale checkpoint')
        deliver(dict(ok=False, error='no agreed checkpoint'))
        check('checkpoint' not in entry, 'revocation still clears recovery')
        deliver(base.copy())
        check('checkpoint' not in entry, 'old delivery cannot revive revoked history')
        advanced = dict(base, tick=80, hash='80', history='aabbcc')
        deliver(advanced)
        check(entry['checkpoint'] == advanced, 'fresh progress resumes recovery')
        entry['restore'] = (80, '80')
        deliver(dict(ok=False, error='no agreed checkpoint'))
        deliver(base.copy())
        check(entry['checkpoint'] == advanced, 'spare retains confirmed restore prefix')
        deliver(dict(ok=False, error='checkpoint too large'))
        check('checkpoint' not in entry, 'oversize revokes even after a restore')
    print('PASS checkpoint order, duplicate, age, revocation, progress and spare')


def config_checks():
    online.parse_config({'schema': 1, 'queues': [{'id': 'q', 'mode': 'lockstep'}]})
    for bad in ({'schema': 2}, {'nope': 1}, {'queues': [{'id': 'q', 'mode': 'peer'}]},
                {'queues': [{'id': 'q', 'board': 'missing'}]}, {'queues': [{'id': 'q', 'teams': 0}]},
                {'saves': {'maxBytes': 1 << 30}}, {'queues': [{'id': 'q'}, {'id': 'q'}]},
                {'parties': {'publicRooms': 'yes'}}, {'parties': {'maxSize': 1}}, {'parties': {'size': 4}}, {'voice': {'relays': ['127.0.0.1:1']}},
                {'parties': {}, 'voice': {'relays': []}}, {'parties': {}, 'voice': {'relays': ['nohost']}}):
        try:
            online.parse_config(bad)
        except online.ConfigError:
            continue
        raise SystemExit('FAIL: config accepted %r' % bad)
    r = {'a': 1500.0, 'b': 1500.0}
    new = online.elo_teams(r, {'a': 1, 'b': 2}, 1)
    check(round(new['a']) == 1516 and round(new['b']) == 1484, 'elo 1v1')
    new = online.elo_teams(r, {'a': 1, 'b': 2}, -1)
    check(new == r, 'elo draw between equals')
    check(online.check_password('pass word 1', online.hash_password('pass word 1')) and
          not online.check_password('pass word 2', online.hash_password('pass word 1')), 'scrypt')


class FakeControl(threading.Thread):
    """A battle server control port that answers "reports" with one finished match (signed like BattleControl.cpp)."""
    def __init__(self, key, reports):
        super().__init__(daemon=True)
        self.key, self.reports = key, reports
        self.sock = socket.socket()
        self.sock.bind(('127.0.0.1', 0))
        self.sock.listen(4)
        self.port = self.sock.getsockname()[1]
        self.seen = []

    def run(self):
        while True:
            conn, _ = self.sock.accept()
            with conn:
                line = b''
                while b'\n' not in line:
                    line += conn.recv(65536)
                text = line.split(b'\n')[0].decode()
                body = text[65:]
                ok = hashlib.blake2b(body.encode(), key=self.key, digest_size=32).hexdigest() == text[:64]
                req = json.loads(body)
                self.seen.append((ok, req['op']))
                reply = {'ok': ok, 'op': req['op'], 'nonce': req['nonce'], 'ts': str(int(time.time() * 1000))}
                if req['op'] == 'reports':
                    reply['reports'], self.reports = self.reports, []
                answer = json.dumps(reply)
                mac = hashlib.blake2b(answer.encode(), key=self.key, digest_size=32).hexdigest()
                conn.sendall((mac + ' ' + answer + '\n').encode())


def agent_checks(tmp, cfg, a, connect):
    key = online.read_key(tmp / 'control.key')
    nodes, agents, fleet = [], [], None
    private = tmp / 'agent-worker.key'
    private.write_bytes(os.urandom(32).hex().encode())
    os.chmod(private, 0o600)
    used = set()

    def port(kind=socket.SOCK_STREAM):
        n = free_port(kind)
        while n in used:
            n = free_port(kind)
        used.add(n)
        return n

    def rpc(i, op, **args):
        return online.control_call(key, nodes[i]['control'], dict(op=op, **args), correlate=True)

    def wait(test):
        deadline = time.monotonic()+12
        while not test():
            assert time.monotonic() < deadline, 'agent timeout'
            time.sleep(.1)

    try:
        for i in range(2):
            udp, tcp, internal = port(socket.SOCK_DGRAM), port(), port()
            node = dict(id='slot%d' % i, address='127.0.0.1:%d' % udp, control='127.0.0.1:%d' % tcp)
            nodes.append(node)
            proc = subprocess.Popen([sys.executable, '-B', str(ROOT/'tools/online/worker_agent.py'),
                '--worker-binary', a.server, '--control-key-file', str(tmp/'control.key'),
                '--worker-key-file', str(private), '--server-key-file', str(tmp/'server.key'),
                '--battle-port', str(udp), '--port', str(tcp), '--worker-port', str(internal),
                '--public-address', node['address'], '--loopback', '--capacity', '2', '--idle', '2'],
                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            agents.append(proc)
            wait_port(tcp, proc, 'worker agent')
            assert rpc(i, 'status')['worker'] == 'idle'
        try:
            online.control_call(online.read_key(private), nodes[0]['control'], {'op':'worker-start'})
            raise AssertionError('wrong key accepted')
        except OSError:
            pass
        assert rpc(0, 'status')['worker']=='idle'
        assert not rpc(0, 'unknown')['ok']
        queue = dict(cfg['queues'][0], managed=False, servers=[], fleet=nodes)
        svc = online.Online(connect(tmp/'agents.sqlite'), online.parse_config(dict(cfg, queues=[queue])),
                            None, a.battle, tmp/'server.key', key)
        fleet = svc.fleet

        def ready():
            fleet.poll()
            return len(fleet.candidates('duel'))==2

        wait(ready)
        matches = []
        for i in range(6):
            user = svc.guest({'device':'s%031d' % i}, None)[1]
            result = svc.queue_join({'queue':'duel','compatibilityKey':'1.0|protocol:3|map:duel'},user['token'])[1]
            if i%2:
                assert result['server']==nodes[i//4]['address'] and result['ticket']
                matches.append(result['match'])
                if i==3:
                    assert rpc(1,'status')['worker']=='idle'
        assert rpc(0,'status')['running']==2 and rpc(1,'status')['running']==1
        status = fleet.probe(nodes[1]['control'])
        assert status['worker']=='running'
        if sys.platform in ('darwin','linux'):
            assert status['rssKiB']>0 and status['cpuTenths']>=0
        assert rpc(0,'worker-stop')['worker']=='draining'
        assert rpc(0,'status')['running']==2
        for i, mid in enumerate(matches):
            assert rpc(i//2,'release',matchId=mid)['ok']
        wait(lambda:rpc(0,'status')['worker']=='paused' and rpc(1,'status')['worker']=='idle')
        assert rpc(0,'worker-start')['worker']=='running'
        assert rpc(0,'worker-stop')['worker']=='paused'
        assert rpc(0,'worker-auto')['worker']=='idle'
        print('PASS agents signed demand, warm capacity, overflow, CPU/RAM, drain, idle retirement and restart')
    finally:
        if fleet:
            fleet.close()
        for proc in agents:
            if proc.poll() is None:
                proc.terminate()
            proc.wait(timeout=8)


def fleet_checks(tmp, cfg, a, connect):
    nodes, processes = [], []
    path = tmp / 'fleet-config.json'
    fleet = None
    try:
        for i in range(2):
            udp, tcp = free_port(socket.SOCK_DGRAM), free_port()
            node = dict(id='host%d' % i, region='zone%d' % i, address='127.0.0.1:%d' % udp, control='127.0.0.1:%d' % tcp)
            nodes.append(node)
            proc = subprocess.Popen([a.server, '--udp-port', '0', '--ws-port', '0', '--hosted-only', '--loopback',
                                     '--quiet', '--battle-port', str(udp), '--server-key-file', str(tmp / 'server.key'),
                                     '--control-port', str(tcp), '--control-key-file', str(tmp / 'control.key'),
                                     '--max-matches', str(2+2*i), '--public-address', node['address']],
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            processes.append(proc)
            wait_port(tcp, proc, 'registered server')
        queue = dict(cfg['queues'][0], managed=False, servers=[], fleet=nodes)
        config = dict(cfg, queues=[queue])
        path.write_text(json.dumps(config))
        parsed = online.parse_config(config)
        assert 'control' not in json.dumps(online.public_config(parsed))
        db = connect(tmp / 'fleet.sqlite')
        svc = online.Online(db, parsed, None, a.battle, tmp / 'server.key',
                            online.read_key(tmp / 'control.key'), fleet_path=path)
        fleet = svc.fleet

        def wait_ready(count):
            until = time.monotonic()+8
            while time.monotonic() < until:
                fleet.poll()
                if len(fleet.candidates('duel')) == count:
                    return
                time.sleep(.05)
            raise AssertionError('unexpected fleet capacity')

        def match(i):
            for j in (2*i, 2*i+1):
                guest = svc.guest({'device': 'f%031d' % j}, None)[1]
                if i == 0:
                    fleet.record_latency(guest['account'], 'duel', reports[j])
                result = svc.queue_join({'queue':'duel','compatibilityKey':'1.0|protocol:3|map:duel'},guest['token'])[1]
            return result

        wait_ready(2)
        public = fleet.probes('duel')
        assert len(public) == 2 and 'control' not in json.dumps(public)
        reports = [[dict(n, ms=ms) for n, ms in zip(public, times)] for times in ((5, 65), (110, 65))]
        for bad in ([dict(public[0], ms=True)], [dict(public[0], ms=-1)],
                    [dict(public[0], address='fake:1', ms=1)], [reports[0][0]]*2):
            try:
                fleet.record_latency('test', 'duel', bad)
                raise AssertionError('accepted invalid measurement')
            except online.ApiError:
                pass
        def first():
            return fleet.candidates('duel', ['a', 'b'])[0]['id']
        fleet.record_latency('b', 'duel', reports[1])
        assert first() == 'host0'  # no report for a
        fleet.record_latency('a', 'duel', reports[0])
        assert first() == 'host1'  # lower worst ping despite higher average
        fleet.latencies['b','duel'] = (time.monotonic()-61, fleet.latencies['b','duel'][1])
        assert first() == 'host0'
        assert match(0)['server'] == nodes[1]['address']
        assert match(1)['server'] == nodes[0]['address']
        for player in ('a', 'b'):
            fleet.record_latency(player, 'duel', [dict(n, ms=ms) for n, ms in zip(public, (15, 20))])
        assert first() == 'host1'  # a 5 ms gain cannot justify 25% more load
        print('PASS regional group latency, stale fallback, endpoint validation and load')
        assert match(2)['server'] == nodes[1]['address']  # 1/4 beats 1/2
        svc.collect_reports()
        assert len(fleet.reports) == 2
        for task in fleet.reports.values():
            assert task.result(timeout=3)['ok']
        svc.collect_reports()
        assert not fleet.reports
        print('PASS fleet asynchronous signed report collection')
        nodes[0]['drain'] = True
        path.write_text(json.dumps(config))
        wait_ready(1)
        assert match(3)['server'] == nodes[1]['address']
        assert svc.running_on(nodes[0]['control']) == 1
        processes[1].kill()
        processes[1].wait(timeout=5)
        wait_ready(0)
        assert match(4)['state'] == 'waiting'
        nodes[0]['drain'] = False
        path.write_text(json.dumps(config))
        wait_ready(1)
        svc.matchmake()
        assert svc.running_on(nodes[0]['control']) == 2 and not fleet.candidates('duel')
        path.write_text('{')
        fleet.refresh_at = 0
        fleet.poll()
        assert not fleet.valid and not fleet.candidates('duel')
        status = json.loads((tmp/'fleet-status.json').read_text())
        assert len(status['nodes']) == 2 and 'control' not in json.dumps(status)
        print('PASS fleet signed status, fractional placement, drain, outage, resume, capacity and invalid reload')
    finally:
        if fleet:
            fleet.close()
        for proc in processes:
            if proc.poll() is None:
                proc.kill()
            proc.wait(timeout=5)


def regional_recovery(tmp, cfg, a, connect):
    key = online.read_key(tmp/'control.key')
    nodes, procs, fleet = [], [], None
    api = None

    def wait_for(test, timeout=20):
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            svc.matchmake()
            if test():
                return
            time.sleep(.08)
        raise AssertionError('regional recovery timed out')

    try:
        # Primary is a dedicated relay. The other region has a cold agent.
        for i in range(2):
            udp, tcp = free_port(socket.SOCK_DGRAM), free_port()
            node = dict(id='relay%d' % i, address='127.0.0.1:%d' % udp, control='127.0.0.1:%d' % tcp,
                        region=('east', 'west')[i], recovery=True)
            nodes.append(node)
            common = ['--loopback', '--battle-port', str(udp), '--public-address', node['address'],
                      '--server-key-file', str(tmp/'server.key'), '--control-key-file', str(tmp/'control.key')]
            if not i:
                cmd = [a.server, '--udp-port', '0', '--ws-port', '0', '--hosted-only', '--control-port', str(tcp)]
            else:
                internal = free_port()
                while internal == tcp:
                    internal = free_port()
                cmd = [sys.executable, '-B', str(ROOT/'tools/online/worker_agent.py'), '--worker-binary', a.server,
                       '--port', str(tcp), '--worker-port', str(internal), '--worker-key-file', str(tmp/'agent-worker.key')]
            procs.append(subprocess.Popen(cmd+common, stdout=subprocess.PIPE, stderr=subprocess.STDOUT))
            wait_port(tcp, procs[-1], 'regional host')
        queue = dict(cfg['queues'][0], managed=False, servers=[], fleet=nodes)
        db = connect(tmp/'regional.sqlite')
        svc = online.Online(db, online.parse_config(dict(cfg, queues=[queue])), None, a.battle, tmp/'server.key', key,
                            fast_recovery=True)
        fleet = svc.fleet
        wait_for(lambda: len(fleet.candidates('duel')) == 2)
        users = [svc.guest({'device':'r%031d' % i}, None)[1] for i in range(2)]
        api = online.OnlineHTTPServer(('127.0.0.1', 0), online.handler(svc))
        api.timeout = .05
        url = 'http://127.0.0.1:%d' % api.server_port
        ready = tmp/'regional-ready'
        with subprocess.Popen([a.client, '--regional-peers', str(ready), url], stdin=subprocess.PIPE, text=True) as peers:
            try:
                # Supply guest sessions only. Both tickets and the restore metadata must come over HTTP.
                print(users[0]['token'], users[1]['token'], file=peers.stdin, flush=True)

                def serve_until(test, timeout=18):
                    end = time.monotonic() + timeout
                    while not test():
                        if peers.poll() is not None:
                            assert test(), peers.returncode
                            return
                        assert time.monotonic() < end, 'regional OnlineHost timeout'
                        api.handle_request()
                        svc.matchmake()

                # Ticket creation may launch a process per player. It must not
                # spend the short initial lease before either peer can join.
                startup = []
                original_issue, original_lease = svc.issue_tickets, svc.new_lease

                def issue(*args, **kwargs):
                    tickets = original_issue(*args, **kwargs)
                    startup.append('issued')
                    return tickets

                def lease():
                    startup.append('leased')
                    return original_lease()

                svc.issue_tickets, svc.new_lease = issue, lease
                try:
                    serve_until(ready.exists)
                finally:
                    svc.issue_tickets, svc.new_lease = original_issue, original_lease
                assert startup == ['issued', 'leased'], startup
                requests = [db.execute('SELECT id FROM match_requests WHERE account=?',
                                       (u['account'],)).fetchone()[0] for u in users]

                def state(i):
                    return svc.request_state(users[i]['account'], requests[i])[1]

                old = state(0)
                mid = old['match']
                assert old['managedLockstep'] and old['server'] == nodes[0]['address']
                entry = svc.hosted[mid]
                assert not online.control_call(key, nodes[0]['control'], dict(op='renew', owner='wrong', matchId=mid,
                                               until=str(online.now_ms()+6500)))['ok']
                wait_for(lambda: 'checkpoint' in entry)
                # The relay saw the first renewal, but the supervisor did not
                # receive its response. A retry must not move the fence.
                delivered, deadlines = online.control_call, []

                def drop_renewal(key, addr, message, **kwargs):
                    reply = delivered(key, addr, message, **kwargs)
                    if message['op'] == 'renew' and reply.get('ok'):
                        deadlines.append(int(message['until']))
                        if len(deadlines) == 1:
                            raise OSError('lost renewal reply')
                    return reply

                online.control_call = drop_renewal
                try:
                    wait_for(lambda: len(deadlines) >= 2, timeout=3)
                finally:
                    online.control_call = delivered
                assert deadlines[0] == deadlines[1]
                persisted = db.execute('SELECT fence_ms FROM online_recovery WHERE match_id=?', (mid,)).fetchone()[0]
                assert persisted == entry['lease']['sent'] + 1000
                print('PASS repeated signed renewal without extending a lost reply fence')
                assert db.execute('SELECT captured_ms FROM online_recovery WHERE match_id=?', (mid,)).fetchone()[0] > 0
                procs[0].kill()
                procs[0].wait(timeout=5)
                fence = entry['lease']['sent'] + 1000
                # Simulate an Online restart with a fresh connection, then restart
                # again during recovery. Neither restart can shorten the fence or
                # reset the time available for obtaining a spare.
                # A slow process start can outlast the short lease fence. Keep
                # the spare drained across both restarts until the test explicitly
                # enables restore and installs the lost-acknowledgement hook.
                restart_queue = dict(queue, fleet=[nodes[0], dict(nodes[1], drain=True)])
                restart_config = dict(cfg, queues=[restart_queue])
                for restart in range(2):
                    fleet.close()
                    db.close()
                    if restart:
                        path = tmp/'restart.json'
                        path.write_text(json.dumps(restart_config))
                        port = free_port()
                        cmd = [sys.executable, '-B', str(ROOT/'tools/online/server.py'), '--db',
                               str(tmp/'regional.sqlite'), 'serve', '--config', str(path), '--port', str(port),
                               '--battle-tool', a.battle, '--server-key-file', str(tmp/'server.key'),
                               '--control-key-file', str(tmp/'control.key')]
                        with subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as supervisor:
                            try:
                                wait_port(port, supervisor, 'restart supervisor')
                                url = 'http://127.0.0.1:%d/v1/match/requests/%s' % (port, requests[0])
                                status, request = http(url, token=users[0]['token'])
                                assert status == 200 and request['state'] == 'waiting' and 'ticket' not in request
                                snapshot = json.loads((tmp/'fleet-status.json').read_text())
                                assert any(n['id']=='relay0' and n['recovering']==1 for n in snapshot['nodes'])
                            finally:
                                supervisor.kill()
                                supervisor.wait(timeout=5)
                        print('PASS Online process killed during recovery with waiting clients')
                    db = connect(tmp/'regional.sqlite')
                    svc = online.Online(db, online.parse_config(restart_config), None, a.battle,
                                        tmp/'server.key', key)
                    fleet = svc.fleet
                    entry = svc.hosted[mid]
                    assert mid in svc.recovering and 'ticket' not in state(0) and state(1)['state'] == 'waiting'
                    saved = db.execute('SELECT fence_ms,deadline_ms FROM online_recovery WHERE match_id=?',
                                       (mid,)).fetchone()
                    if restart:
                        assert saved == original and saved[0] == fence
                    original = saved
                    spare = fleet.queues['duel'][1]
                    wait_for(lambda: fleet.view(spare, time.monotonic())['state'] == 'draining')
                    assert not fleet.candidates('duel')
                    assert state(0)['state'] == 'waiting'
                print('PASS durable checkpoint across two Online restarts with original lease fence')
                assert spare['drain']
                api.RequestHandlerClass = online.handler(svc)
                # Keep the spare drained through a complete host polling interval even on slow restarts.
                until = max(fence, online.now_ms() + 2500)
                serve_until(lambda: online.now_ms() >= until)
                assert state(0)['state'] == 'waiting'
                fleet.queues['duel'][1]['drain'] = False
                deliver, attempts = online.control_call, []

                def drop_restore(key, addr, message, **kwargs):
                    reply = deliver(key, addr, message, **kwargs)
                    if message['op'] == 'allocate-leased' and reply.get('ok'):
                        attempts.append(addr)
                        raise OSError('lost cold host acknowledgement')
                    return reply

                online.control_call = drop_restore
                try:
                    wait_for(lambda: state(0)['state'] == 'matched')
                finally:
                    online.control_call = deliver
                assert attempts == [nodes[1]['control']]
                print('PASS regional lost allocation reply reconciled with a single lease')
                resumed = state(0)
                assert resumed['match'] == mid and resumed['server'] == nodes[1]['address']
                assert resumed['ticket'] != old['ticket'] and resumed['restoreTick'] >= 20
                assert resumed['team'] == old['team'] and resumed['slot'] == old['slot']
                serve_until(lambda: peers.poll() is not None)
                assert peers.returncode == 0, peers.returncode
                print('PASS two OnlineHost autoJoin callbacks via original HTTP requests')
                print('PASS regional crash, drain, cold agent restore, fresh tickets and two ECS peers')
            finally:
                if peers.poll() is None:
                    peers.kill()
        # Isolate a still-running worker from the supervisor. A late renewal cannot restart it.
        lease = entry['lease']
        target = nodes[1]['control']
        time.sleep(max(0, (lease['sent']-online.now_ms())/1000)+.3)
        assert online.control_call(key, target, dict(op='status'))['running'] == 0
        assert not online.control_call(key, target, dict(op='renew', matchId=mid, owner=lease['owner'],
                                                        until=str(online.now_ms()+6000)))['ok']
        assert not online.control_call(key, target, dict(op='reports'))['reports']
        assert not db.execute('SELECT COUNT(*) FROM ratings').fetchone()[0]
        print('PASS expired lease fences old relay without rating or late renewal')
        db.execute('UPDATE online_recovery SET checkpoint=? WHERE match_id=?', ('broken', mid))
        db.commit()
        restarted = online.Online(db, svc.cfg, None, a.battle, tmp/'server.key', key)
        try:
            assert state(0)['state'] == 'expired' and 'ticket' not in state(0)
            assert restarted.apply_result(mid, 1)['state'] == 'void'
            assert not db.execute('SELECT 1 FROM online_recovery').fetchone()
        finally:
            restarted.fleet.close()
        print('PASS malformed checkpoint expires orphan requests and removes journal')
    finally:
        if api:
            api.server_close()
        if fleet:
            fleet.close()
        for proc in procs:
            if proc.poll() is None:
                proc.terminate()
                proc.wait(timeout=6)


def worker_checks(tmp, cfg, a, connect):
    ports = [(free_port(socket.SOCK_DGRAM), free_port()) for _ in range(2)]
    while len({p for pair in ports for p in pair}) != 4:
        ports = [(free_port(socket.SOCK_DGRAM), free_port()) for _ in range(2)]
    queue = dict(cfg['queues'][0], managed=True, servers=[])
    db = connect(tmp / 'pool.sqlite')
    pool = online.BattlePool(a.server, tmp / 'server.key', tmp / 'control.key', ports, capacity=1, idle=1)
    svc = online.Online(db, online.parse_config(dict(cfg, queues=[queue])), None, a.battle,
                        tmp / 'server.key', pool.key, pool=pool)
    users = [svc.guest({'device': 'w%031d' % i}, None)[1] for i in range(6)]
    reqs = []

    def join(i):
        reqs.append(svc.queue_join({'queue': 'duel', 'compatibilityKey': '1.0|protocol:3|map:duel'},
                                   users[i]['token'])[1]['request'])

    def wait(i):
        end = time.monotonic() + 12
        while time.monotonic() < end:
            reply = svc.queue_poll(users[i]['token'], reqs[i])[1]
            if reply['state'] == 'matched':
                return reply
            time.sleep(.1)
        raise AssertionError('managed match allocation timeout')

    try:
        join(0)
        check(not pool.children, 'no processes before demand')
        join(1)
        first = wait(0)
        check(len(pool.children) == 1, 'one worker per initial demand')
        join(2)
        join(3)
        second = wait(2)
        check(second['server'] != first['server'], 'overflow uses next worker')
        join(4)
        join(5)
        check(len(pool.children) == 2 and svc.request_state(users[4]['account'], reqs[4])[1]['state'] == 'waiting',
              'capacity bounds queue')
        for i in (4, 5):
            svc.queue_cancel(users[i]['token'], reqs[i])
        worker = pool.children[ports[0][1]]
        worker.kill()
        worker.wait(timeout=5)
        pool.maintain(svc)
        pending = svc.request_state(users[0]['account'], reqs[0])[1]
        check(pending['state'] == 'waiting' and 'ticket' not in pending, 'stale ticket withdrawn')
        check(svc.apply_result(first['match'], 1)['state'] == 'void', 'late result cannot rate lost match')
        replacement = wait(0)
        check(replacement['match'] != first['match'] and replacement['ticket'] != first['ticket'], 'fresh allocation')
        check(wait(1)['match'] == replacement['match'] and wait(2)['match'] == second['match'], 'unaffected match preserved')
        check(not db.execute('SELECT COUNT(*) FROM ratings').fetchone()[0], 'no phantom rating')
        for match in (second, replacement):
            svc.apply_result(match['match'], 0, valid=False)
        pool.maintain(svc)
        time.sleep(1.1)
        pool.maintain(svc)
        check(not pool.children, 'idle pool scales to zero')
        # Reuse the now-empty pool. Two authenticated clients play through a real process switch.
        reqs.clear()
        join(0)
        join(1)
        old = wait(0)
        ready = tmp / 'peers-ready'
        with subprocess.Popen([a.client, '--recovery-peers', str(ready)], stdin=subprocess.PIPE, text=True) as peers:
            try:
                print(old['ticket'], wait(1)['ticket'], file=peers.stdin, flush=True)
                until = time.monotonic() + 16
                while time.monotonic() < until and peers.poll() is None:
                    if ready.exists():
                        svc.checkpoint_matches()
                        if 'checkpoint' in svc.hosted[old['match']]:
                            break
                    time.sleep(.05)
                check(peers.poll() is None and 'checkpoint' in svc.hosted[old['match']], 'peers did not checkpoint, exit=%s ready=%s' % (peers.poll(), ready.exists()))
                saved = svc.hosted[old['match']]
                captured = saved['captured']
                svc.checkpoint_matches()
                check(saved['captured'] == captured, 'unchanged agreement must not refresh checkpoint age')
                proc = next(iter(pool.children.values()))
                proc.kill()
                proc.wait(timeout=5)
                pool.maintain(svc)
                # A scheduling delay can outlast the dead process backoff.
                # Prefer the spare even if both port pairs are eligible again.
                pool.retry.clear()
                # A mismatched seed or damaged log must not reserve a seat. Drop the
                # first successful restore reply and reconcile via signed status.
                deliver = online.control_call
                attempts = []

                def lossy(key, addr, message, **kwargs):
                    if 'checkpoint' not in message:
                        return deliver(key, addr, message, **kwargs)
                    cp = message['checkpoint']
                    attempts.append(addr)
                    for invalid in [dict(cp, seed='0'), dict(cp, history='ff')]:
                        rejected = deliver(key, addr, dict(message, checkpoint=invalid))
                        check(not rejected.get('ok'), 'invalid checkpoint accepted')
                    reply = deliver(key, addr, message)
                    check(reply.get('ok'), 'restore rejected')
                    # Make the worker appear idle before the next signed status
                    # poll. A pending restore must survive even a slow tick.
                    port = int(addr.rpartition(':')[2])
                    spare = pool.children[port]
                    pool.unused[port] = time.monotonic() - pool.idle - 1
                    pool.maintain(svc)
                    check(pool.children.get(port) is spare and port not in pool.unused,
                          'idle shutdown during unresolved recovery')
                    raise OSError('simulated dropped allocation reply')

                online.control_call = lossy
                try:
                    resumed = wait(0)
                finally:
                    online.control_call = deliver
                check(len(attempts) == 1, 'allocation repeated after lost reply')
                print('online checkpoint: invalid seed and history refused, lost reply reconciled: ok')
                check(resumed['match'] == old['match'] and resumed['server'] != old['server'], 'same match on spare')
                check(resumed['ticket'] != old['ticket'] and resumed['restoreTick'] >= 20, 'checkpoint ticket')
                print(resumed['restoreTick'], resumed['restoreHash'], resumed['ticket'], wait(1)['ticket'],
                      file=peers.stdin, flush=True)
                check(peers.wait(timeout=18) == 0, 'peer continuation failed: %s' % peers.returncode)
                print('online checkpoint: two secure peers, spare worker, ECS snapshot and replay agree: ok')
            finally:
                if peers.poll() is None:
                    peers.kill()
        print('online managed workers: demand, capacity, crash, fresh tickets, idle shutdown: ok')
    finally:
        pool.close()
        db.close()


def room_checks(tmp, cfg, connect):
    clock = [1_000_000]
    svc = online.Online(connect(tmp / 'rooms.sqlite'), online.parse_config(cfg), clock=lambda: clock[0])
    t = [svc.guest({'device': 'r%031d' % i}, None)[1] for i in range(4)]
    compat = '1.0|protocol:3|map:squad'

    def action(i, name, **body):
        return online.route(svc, 'POST', '/v1/party/' + name, body, t[i]['token'])[1]

    def denied(status, i, name, **body):
        try:
            action(i, name, **body)
        except online.ApiError as ex:
            check(ex.status == status, 'unexpected status %d' % ex.status)
        else:
            raise SystemExit('FAIL: unexpected success ' + name)

    def rooms():
        return action(2, 'browse', compatibilityKey=compat, queue='squad')['rooms']

    svc.party_create({'compatibilityKey': compat}, t[0]['token'])
    check(not rooms(), 'private parties are hidden')
    first = action(0, 'listing', queue='squad')['listing']['room']
    check(set(rooms()[0]) == {'room', 'display', 'size', 'capacity', 'queue'}, 'public fields only')
    check(not action(2, 'browse', compatibilityKey='other', queue='squad')['rooms'], 'build filter')
    denied(404, 2, 'enter', room=first, compatibilityKey='other')
    clock[0] += 20000
    online.route(svc, 'GET', '/v1/party', {}, t[0]['token'])
    clock[0] += 20000
    check(rooms()[0]['room'] == first, 'leader renewed listing')
    clock[0] += 10001
    denied(404, 2, 'enter', room=first, compatibilityKey=compat)
    check(not rooms(), 'expired')
    stale = action(0, 'listing', queue='squad')['listing']['room']
    action(0, 'listing', queue='')
    denied(404, 2, 'enter', room=stale, compatibilityKey=compat)
    room = action(0, 'listing', queue='squad')['listing']['room']
    entered = action(1, 'enter', room=room, compatibilityKey=compat)
    check(len(entered['members']) == 2 and not rooms(), 'capacity matches team size')
    denied(403, 1, 'listing', queue='')
    denied(404, 2, 'enter', room=room, compatibilityKey=compat)
    action(0, 'promote', account=t[1]['account'])
    check('listing' not in svc.party_state(t[1]['account'])[1], 'leader change closes listing')
    action(0, 'leave')
    room = action(1, 'listing', queue='squad')['listing']['room']
    action(0, 'enter', room=room, compatibilityKey=compat)
    join = {'queue':'squad', 'compatibilityKey':compat}
    check(svc.queue_join(join, t[1]['token'])[1]['state'] == 'waiting', 'queued party')
    denied(409, 1, 'listing', queue='squad')
    denied(404, 2, 'enter', room=room, compatibilityKey=compat)
    svc.queue_join(join, t[2]['token'])
    check(svc.queue_join(join, t[3]['token'])[1]['state'] == 'matched', 'matched discovered room')
    denied(409, 1, 'listing', queue='squad')
    check(not online.parse_config({'parties': {}})['publicRooms'], 'discovery off by default')
    print('online rooms: ok')


def party_checks(tmp, cfg, voice_tool, connect):
    """Party matchmaking in process with a controllable clock: seating, member drop-out, leadership, voice tickets."""
    clock = [1_000_000]
    svc = online.Online(connect(tmp / 'parties.sqlite'), online.parse_config(cfg), clock=lambda: clock[0],
                        voice_tool=voice_tool, voice_key_file=tmp / 'relay.key')
    compat = '1.0|protocol:3|map:squad'
    t = [svc.guest({'device': 'p%031d' % i}, None)[1] for i in range(6)]
    acc = [x['account'] for x in t]
    # Ratings where snake seating (1, 2, 2, 1) would split the party; party seating must keep it together.
    for i, value in enumerate([1600, 1590, 1500, 1490, 1500, 1500]):
        svc.db.execute('INSERT INTO ratings VALUES(?,?,?,?)', ('squad', acc[i], value, 10))
    party = svc.party_create({'compatibilityKey': compat}, t[0]['token'])[1]
    svc.party_join({'code': party['code'], 'compatibilityKey': compat}, t[1]['token'])
    lead = svc.queue_join({'queue': 'squad', 'compatibilityKey': compat}, t[0]['token'])[1]
    check(lead['state'] == 'waiting', 'party waits for opponents')
    member = svc.party_state(acc[1])[1]['request']
    check(member['state'] == 'waiting' and member['queue'] == 'squad', 'member sees the party request')
    solos = [svc.queue_join({'queue': 'squad', 'compatibilityKey': compat}, t[i]['token'])[1] for i in (2, 3)]
    check(solos[-1]['state'] == 'matched', 'party + 2 solos make a 2v2: %r' % solos[-1])
    seats = {a: svc.request_state(a, svc.db.execute("SELECT id FROM match_requests WHERE account=? ORDER BY queued DESC LIMIT 1",
                                                     (a,)).fetchone()[0])[1]['team'] for a in acc[:4]}
    check(seats[acc[0]] == seats[acc[1]] and seats[acc[2]] == seats[acc[3]] and seats[acc[0]] != seats[acc[2]],
          'party on one team %r' % seats)
    # A member who stops polling takes the party out of the queue (the leader keeps polling).
    clock[0] += 1000
    svc.queue_join({'queue': 'squad', 'compatibilityKey': compat}, t[0]['token'])
    rid = svc.party_state(acc[0])[1]['request']['request']
    for _ in range(4):
        clock[0] += 10_000
        state = svc.queue_poll(t[0]['token'], rid)[1]['state']
    check(state == 'expired', 'party expires with its silent member: %s' % state)
    # Leadership passes to the oldest member; the last one out closes the party.
    clock[0] += 1000
    svc.party_join({'code': party['code'], 'compatibilityKey': compat}, t[4]['token'])
    svc.party_leave({}, t[0]['token'])
    check(svc.party_state(acc[1])[1]['leader'] == acc[1], 'leadership passes on')
    try:
        svc.party_kick({'account': acc[1]}, t[4]['token'])
        raise SystemExit('FAIL: a member kicked the leader')
    except online.ApiError as e:
        check(e.status == 403, 'kick is leader-only')
    full = svc.party_join({'code': party['code']}, t[5]['token'])[1]
    check(len(full['members']) == 3, 'third member')
    try:
        svc.party_join({'code': party['code']}, t[0]['token'])
        raise SystemExit('FAIL: a full party accepted a member')
    except online.ApiError as e:
        check(e.code == 'party_full', 'party size limit')
    v1 = svc.party_voice({}, t[1]['token'])[1]
    v2 = svc.party_voice({}, t[5]['token'])[1]
    check(v1['room'] == v2['room'] and v1['relay'] == v2['relay'] and v1['ticket'] != v2['ticket'], 'voice tickets for one room')
    for x in (1, 4, 5):
        svc.party_leave({}, t[x]['token'])
    check(svc.db.execute('SELECT COUNT(*) FROM parties').fetchone()[0] == 0, 'empty party closed')
    # Without "voice" (or without the relay key) the server says why.
    quiet = {k: v for k, v in cfg.items() if k != 'voice'}
    svc2 = online.Online(connect(tmp / 'quiet.sqlite'), online.parse_config(quiet))
    g = svc2.guest({'device': 'q' * 32}, None)[1]
    svc2.party_create({}, g['token'])
    try:
        svc2.party_voice({}, g['token'])
        raise SystemExit('FAIL: voice ticket without voice config')
    except online.ApiError as e:
        check(e.code == 'disabled', 'voice off')
    # Schema 1 databases gain parties and the recovery journal in place.
    old = tmp / 'schema1.sqlite'
    with closing(online.meta_server.database(old)) as db:
        db.execute('CREATE TABLE online_schema (version INTEGER PRIMARY KEY)')
        db.executescript((online.ROOT / 'tools/online/db/001_online.sql').read_text(encoding='utf-8'))
        db.execute('INSERT INTO online_schema VALUES(1)')
        db.commit()
    db = connect(old)
    check(db.execute('SELECT MAX(version) FROM online_schema').fetchone()[0] == 3 and
          'fence_ms' in [r[1] for r in db.execute('PRAGMA table_info(online_recovery)')] and
          'party' in [r[1] for r in db.execute('PRAGMA table_info(match_requests)')], 'migration 1 -> 3')
    print('online parties (in process): ok')


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--client', required=True)
    p.add_argument('--battle', required=True)
    p.add_argument('--server', required=True)
    p.add_argument('--meta', required=True)
    p.add_argument('--voice', required=True)
    a = p.parse_args()
    rejected_body_checks()
    checkpoint_order_checks()
    config_checks()
    procs = []
    with tempfile.TemporaryDirectory() as tmp, ExitStack() as databases:
        # SQLite's transaction context leaves the handle open. Windows needs it closed before cleanup.
        def connect(path):
            return databases.enter_context(closing(online.database(path)))

        tmp = Path(tmp)
        for name in ('server.key', 'control.key'):
            (tmp / name).write_text(subprocess.run([a.battle, 'keygen'], capture_output=True, text=True, check=True).stdout)
            os.chmod(tmp / name, 0o600)
        (tmp / 'relay.key').write_text(subprocess.run([a.voice, 'keygen'], capture_output=True, text=True, check=True).stdout)
        os.chmod(tmp / 'relay.key', 0o600)
        relay_port = free_port(socket.SOCK_DGRAM)
        battle_port, control_port, http_port = free_port(socket.SOCK_DGRAM), free_port(), free_port()
        meta_cfg = tmp / 'service.json'
        meta_cfg.write_text(json.dumps({'version': 1, 'economy': {}, 'boards': {'rating': {'update': 'latest'}, 'arcade': {'update': 'best'}}}))
        cfg = {
            'schema': 1, 'game': 'org.aiverse.online-test',
            'saves': {'slots': 4, 'maxBytes': 65536},
            'leaderboards': {'rating': {}, 'arcade': {'clientScores': True}},
            'queues': [{'id': 'duel', 'mode': 'lockstep', 'teams': 2, 'teamSize': 1, 'board': 'rating',
                        'servers': [{'address': '127.0.0.1:%d' % battle_port, 'control': '127.0.0.1:%d' % control_port}],
                        'allocate': {'gameId': 'org.aiverse.online-test', 'mapId': 'duel', 'tickRate': 20, 'joinTimeoutMs': 30000,
                                     'map': {'file': 'maps/duel.json', 'dataHash': '1f', 'slotTeams': [1, 2]}}},
                       {'id': 'squad', 'mode': 'authoritative', 'teams': 2, 'teamSize': 2}],
            'parties': {'maxSize': 3, 'publicRooms': True},
            'voice': {'relays': ['127.0.0.1:%d' % relay_port], 'ticketMinutes': 60},
        }
        regional = dict(cfg['queues'][0], id='regional', servers=[],
                        fleet=[dict(cfg['queues'][0]['servers'][0], id='local', region='test')])
        (tmp / 'online.json').write_text(json.dumps(dict(cfg, queues=cfg['queues']+[regional])))
        (tmp / 'player').mkdir()
        db = tmp / 'online.sqlite'
        tool = [sys.executable, str(ROOT / 'tools/online/server.py'), '--db', str(db)]
        subprocess.run(tool + ['init', '--config', str(tmp / 'online.json')], check=True, capture_output=True)
        authority = subprocess.run(tool + ['authority', 'test-battle'], check=True, capture_output=True, text=True).stdout.strip()
        try:
            bs = subprocess.Popen([a.server, '--udp-port', '0', '--ws-port', '0', '--hosted-only', '--loopback', '--quiet',
                                   '--battle-port', str(battle_port), '--server-key-file', str(tmp / 'server.key'),
                                   '--control-port', str(control_port), '--control-key-file', str(tmp / 'control.key'),
                                   '--max-matches', '4', '--public-address', '127.0.0.1:%d' % battle_port],
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            procs.append(bs)
            wait_port(control_port, bs, 'aiverse_server')
            srv = subprocess.Popen(tool + ['serve', '--config', str(tmp / 'online.json'), '--port', str(http_port),
                                           '--meta-binary', a.meta, '--meta-config', str(meta_cfg),
                                           '--battle-tool', a.battle, '--server-key-file', str(tmp / 'server.key'),
                                           '--control-key-file', str(tmp / 'control.key'),
                                           '--voice-tool', a.voice, '--voice-key-file', str(tmp / 'relay.key')],
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            procs.append(srv)
            wait_port(http_port, srv, 'online server')
            url = 'http://127.0.0.1:%d' % http_port

            check(http(url + '/v1/match/probes/regional')[0] == 401, 'probe discovery needs a session')
            # HTTP surface
            st, health = http(url + '/v1/health')
            check(st == 200 and health['leaderboards'] and health['battles'] and health['parties'] and health['voice'], 'health %r' % health)
            st, pub = http(url + '/v1/config')
            check(st == 200 and pub['queues'][0] == {'id': 'duel', 'mode': 'lockstep', 'teams': 2, 'teamSize': 1} and
                  'servers' not in json.dumps(pub), 'public config hides servers')
            check(http(url + '/v1/saves')[0] == 401, 'saves need a session')
            check(http(url + '/v1/auth/guest', 'POST', raw=b'not json')[0] == 400, 'invalid JSON')
            check(http(url + '/v1/auth/guest', 'POST', raw=b'{}', ctype='text/plain')[0] == 415, 'content type')
            st, g = http(url + '/v1/auth/guest', 'POST', {'device': 'x' * 32})
            check(st == 200 and g['guest'], 'guest')
            big = base64.b64encode(b'z' * 70000).decode()
            st, e = http(url + '/v1/saves/a', 'PUT', {'data': big, 'numericMode': 'float'}, g['token'])
            check(st == 413 and e['code'] == 'too_large', 'save size limit')
            st, e = http(url + '/v1/saves/a', 'PUT', {'data': 'AAAA', 'numericMode': 'fixed'}, g['token'])
            check(st == 400, 'numeric mode must be named')
            check(http(url + '/v1/saves/..%2f..', 'GET', token=g['token'])[0] in (400, 404), 'slot names')
            for i in range(4):
                check(http(url + '/v1/saves/s%d' % i, 'PUT', {'data': 'AAAA', 'numericMode': 'float'}, g['token'])[0] == 200, 'slot %d' % i)
            st, e = http(url + '/v1/saves/s9', 'PUT', {'data': 'AAAA', 'numericMode': 'float'}, g['token'])
            check(st == 409 and e['code'] == 'slots_full', 'slot count')
            check(http(url + '/v1/match/1/result', 'POST', {'winner': 1}, g['token'])[0] == 403, 'results need authority')
            check(http(url + '/v1/leaderboards/arcade/scores', 'POST', {'score': 1, 'operation': 'x', 'account': g['account']}, authority)[0] == 200,
                  'authority score')
            st, r = http(url + '/v1/auth/register', 'POST', {'name': 'throttle-me', 'password': 'long enough 1'})
            check(st == 200, 'register')
            check(http(url + '/v1/auth/register', 'POST', {'name': 'THROTTLE-me', 'password': 'long enough 1'})[0] == 409, 'names are case-insensitive')
            codes = [http(url + '/v1/auth/login', 'POST', {'name': 'throttle-me', 'password': 'wrong one %d' % i})[0] for i in range(6)]
            check(codes == [401] * 5 + [429], 'login throttle %r' % codes)
            st, rpc = http(url + '/rpc', 'POST', {'service': 'meta', 'action': 'view', 'operation': '', 'arguments': {}}, g['token'])
            check(st == 200 and rpc.get('code') == 0 and 'state' not in rpc, '/rpc through the online session')

            # C++ client end to end (accounts, saves, real battle allocation + tickets, results, leaderboard, meta)
            out = subprocess.run([a.client, '--url', url, '--authority', authority, '--server-key-file', str(tmp / 'server.key'),
                                  '--queue', 'duel', '--storage', str(tmp / 'player'), '--voice-key-file', str(tmp / 'relay.key')],
                                 capture_output=True, text=True, timeout=180)
            sys.stdout.write(out.stdout)
            sys.stderr.write(out.stderr)
            check(out.returncode == 0, 'C++ client end to end')
            # The battle server holds the allocated match (signed control channel accepted the online server's request).
            key = bytes.fromhex((tmp / 'control.key').read_text().strip())
            status = online.control_call(key, '127.0.0.1:%d' % control_port, {'op': 'status'})
            check(status.get('ok') and any(m.get('expected') == 2 for m in status.get('matches', [])), 'battle server allocation %r' % status)
        finally:
            for pr in procs:
                pr.terminate()
                try:
                    pr.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    pr.kill()
                    pr.wait()

        # Battle reports -> ratings, through a signed control channel (in process, a fake control port with one report).
        db2 = connect(tmp / 'reports.sqlite')
        fake = FakeControl(bytes.fromhex((tmp / 'control.key').read_text().strip()), [])
        fake.start()
        cfg['queues'][0]['servers'] = [{'address': '127.0.0.1:1', 'control': '127.0.0.1:%d' % fake.port}]
        svc = online.Online(db2, online.parse_config(cfg), None, a.battle, tmp / 'server.key', bytes.fromhex((tmp / 'control.key').read_text().strip()))
        tokens = [svc.guest({'device': 'd%031d' % i}, None)[1] for i in range(2)]
        compat = '1.0|protocol:3|map:duel'
        reqs = [svc.queue_join({'queue': 'duel', 'compatibilityKey': compat}, t['token'])[1] for t in tokens]
        check(reqs[1]['state'] == 'matched' and fake.seen == [(True, 'allocate')], 'fake allocate %r' % fake.seen)
        match = reqs[1]['match']
        fake.reports = [{'matchId': match, 'result': 2, 'consensus': True, 'desync': False, 'aborted': False, 'players': []}]
        svc.collect_reports()
        team2 = [t['account'] for t, r in zip(tokens, [svc.request_state(t['account'], q['request'])[1] for t, q in zip(tokens, reqs)]) if r['team'] == 2][0]
        check(round(svc.rating('duel', team2)[0]) == 1516, 'report rated the match')
        svc.collect_reports()   # nothing new, the match is rated once
        check(svc.rating('duel', team2)[1] == 1, 'rated once')
        # A desynced report voids the match instead of rating it.
        reqs = [svc.queue_join({'queue': 'duel', 'compatibilityKey': compat}, t['token'])[1] for t in tokens]
        fake.reports = [{'matchId': reqs[1]['match'], 'result': 1, 'consensus': True, 'desync': True, 'aborted': False}]
        svc.collect_reports()
        check(db2.execute('SELECT state FROM matches WHERE id=?', (reqs[1]['match'],)).fetchone()[0] == 'void', 'desync voids')
        agent_checks(tmp, cfg, a, connect)
        fleet_checks(tmp, cfg, a, connect)
        regional_recovery(tmp, cfg, a, connect)
        worker_checks(tmp, cfg, a, connect)
        room_checks(tmp, cfg, connect)
        party_checks(tmp, cfg, a.voice, connect)
    print('online_backend: ok')


if __name__ == '__main__':
    main()
