#!/usr/bin/env python3
"""Reference online backend for AIVERSE games: accounts, cloud saves, leaderboards and matchmaking.

One HTTP/JSON endpoint over SQLite, like the protected-build key server (tools/protected_build/key_server.py):
use it for local work and small projects, and as the protocol reference for a production backend
(docs/online-backend.md). It composes what the engine already has instead of re-implementing it:

  - leaderboards, profiles, chat and the rest of the meta game: the C++ meta service through the meta
    reference host (tools/meta/server.py, `Host.dispatch`); one session token works for /v1 and /rpc;
  - match tickets: `aiverse_battle ticket` (engine/net/MatchTicket.h, XChaCha20-Poly1305 sealed for the
    battle servers' key);
  - hosted battles: the battle servers' signed control port (engine/net/server/BattleControl.h:
    allocate / reports), so matches run on `aiverse_server --battle-port ... --control-port ...`;
  - party voice: `aiverse_voicerelay ticket` (engine/voice/VoiceRelayServer.h issueVoiceTicket), tickets for the
    party's room on the standalone voice relay.

What it adds: accounts (guest by device secret, name + password with scrypt, guest -> name linking),
cloud saves (slots, revision compare-and-swap, the numeric-mode mark of the build that wrote the save) and
an HTTP matchmaker (queues by compatibility key and rating, lockstep queues refuse float builds, battle
allocation, tickets, result reports -> Elo ratings -> meta leaderboard), and parties: join codes, the leader queues
the whole party (seated on one team, one build for all), a voice room per party.

    python3 tools/online/server.py --db online.sqlite init --config online.json
    python3 tools/online/server.py --db online.sqlite authority battle-eu1        # trusted credential
    python3 tools/online/server.py --db online.sqlite serve --config online.json \
        [--meta-binary aiverse_meta_service --meta-config service.json] \
        [--battle-tool aiverse_battle --server-key-file server.key --control-key-file control.key] \
        [--voice-tool aiverse_voicerelay --voice-key-file relay.key]

It binds 127.0.0.1. Internet deployment needs TLS in front (reverse proxy), rate limits per address,
backups and monitoring; see docs/online-backend.md. Request bodies, tokens and tickets are never logged.
"""
import argparse
import tempfile
from concurrent.futures import ThreadPoolExecutor
import base64
import hashlib
import hmac
import importlib.util
import json
import random
import re
import secrets
import socket
import sqlite3
import signal
import subprocess
import time
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlsplit

ROOT = Path(__file__).resolve().parents[2]
SCHEMA = 3
MIGRATIONS = ('001_online.sql', '002_parties.sql', '003_recovery.sql')   # tools/online/db, applied in order
CODE_ALPHABET = 'ABCDEFGHJKLMNPQRSTUVWXYZ23456789'   # party join codes: no 0/O or 1/I
NAME = re.compile(r'^[A-Za-z0-9_.-]{3,32}$')
SLOT = re.compile(r'^[A-Za-z0-9_.-]{1,64}$')
ID = re.compile(r'^[A-Za-z0-9_.:-]{1,64}$')
NUMERIC_MODES = ('float', 'deterministic')
MAX_BODY = 4 << 20


def load_meta_module():
    """tools/meta/server.py by path (this file is also called server.py)."""
    spec = importlib.util.spec_from_file_location('aiverse_meta_server', ROOT / 'tools/meta/server.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


meta_server = load_meta_module()
token_hash = meta_server.token_hash


def now_ms():
    return int(time.time() * 1000)


def database(path):
    """The meta schema (sessions, snapshot) plus the online tables, each with its own version row."""
    db = meta_server.database(path)
    try:
        db.execute('BEGIN IMMEDIATE')
        db.execute('CREATE TABLE IF NOT EXISTS online_schema (version INTEGER PRIMARY KEY)')
        version = db.execute('SELECT COALESCE(MAX(version),0) FROM online_schema').fetchone()[0]
        if version > SCHEMA:
            raise ValueError('online database schema is newer than this server')
        for number, name in enumerate(MIGRATIONS, 1):
            if version >= number:
                continue
            statement = ''
            for line in (ROOT / 'tools/online/db' / name).read_text().splitlines():
                statement += line + '\n'
                if sqlite3.complete_statement(statement):
                    db.execute(statement)
                    statement = ''
            db.execute('INSERT INTO online_schema VALUES(?)', (number,))
        db.commit()
    except Exception:
        db.rollback()
        db.close()
        raise
    return db


# ---------------------------------------------------------------------------------------------------------------
# Configuration


class ConfigError(ValueError):
    pass


# GPU-TWIN: exempt — signed control I/O, host scheduling and operator telemetry.
def fleet_nodes(nodes):
    if not isinstance(nodes, list) or len(nodes) > 16:
        raise ConfigError('expected up to 16 fleet nodes per queue')
    result = []
    for node in nodes:
        if (not isinstance(node, dict) or set(node) - {'id', 'address', 'control', 'drain', 'region', 'recovery'}
                or not isinstance(node.get('recovery', False), bool)
                or ('region' in node and (not isinstance(node['region'], str) or not ID.fullmatch(node['region'])))
                or not isinstance(node.get('id'), str) or not ID.fullmatch(node['id'])
                or not isinstance(node.get('drain', False), bool)):
            raise ConfigError('invalid fleet node')
        for field in ('address', 'control'):
            value = node.get(field)
            if (not isinstance(value, str) or not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9.-]{0,252}:[1-9][0-9]{0,4}', value)
                    or int(value.rsplit(':', 1)[1]) > 65535):
                raise ConfigError('invalid fleet endpoint')
        if any(node[k] == old[k] for old in result for k in ('id', 'address', 'control')):
            raise ConfigError('duplicate fleet node or endpoint')
        result.append(dict(node, drain=node.get('drain', False)))
    return result


class BattleFleet:
    """Only the main service thread mutates placement state. Probe threads never touch SQLite."""
    def __init__(self, cfg, key, path=None):
        self.cfg, self.key, self.path = cfg, key, path
        self.queues = {k: q['fleet'] for k, q in cfg['queues'].items() if 'fleet' in q}
        self.workers = ThreadPoolExecutor(max_workers=8)
        self.pending, self.samples, self.next_probe = {}, {}, {}
        self.renewals = ThreadPoolExecutor(max_workers=8)
        self.latencies = {}
        self.reports = {}
        self.report_workers = ThreadPoolExecutor(max_workers=4)
        self.refresh_at = 0
        self.valid = True

    def close(self):
        self.workers.shutdown(wait=True)
        self.report_workers.shutdown(wait=True)
        self.renewals.shutdown(wait=True)

    def reports_for(self, control):
        # Reading reports consumes them. Keep one outstanding call per host.
        job = self.reports.get(control)
        if job is not None:
            if not job.done():
                return None
            del self.reports[control]
            return job.result()
        if len(self.reports) < 32:
            self.reports[control] = self.report_workers.submit(
                control_call, self.key, control, {'op': 'reports'}, timeout=1.5, correlate=True)
        return None

    def probe(self, control):
        start = time.monotonic()
        r = control_call(self.key, control, {'op': 'status'}, timeout=1.0, correlate=True)
        if not r.get('ok') or any(type(r.get(k)) is not int or not 0 <= r[k] <= 2147483647
                                  for k in ('capacity', 'running', 'clients')) or not r['capacity']:
            raise ValueError('bad capacity reply')
        sample = dict(at=start, latencyMs=round((time.monotonic()-start)*1000),
                      running=r['running'], capacity=r['capacity'], clients=r['clients'])
        if 'worker' in r:
            if r['worker'] not in ('running', 'paused', 'idle', 'draining'):
                raise ValueError('bad worker state')
            sample['worker'] = r['worker']
            for field in ('cpuTenths', 'rssKiB'):
                value = r.get(field, -1)
                sample[field] = value if type(value) is int and -1 <= value < 2**53 else -1
        return sample

    def reload(self):
        # Only node edits for queues opted in at startup are live.
        if self.path is None:
            return
        try:
            fresh = parse_config(json.loads(self.path.read_text(encoding='utf-8')))
            if fresh['game'] != self.cfg['game']:
                raise ConfigError('game changed')
            self.queues = {k: fresh['queues'][k]['fleet'] for k in self.queues}
            self.valid = True
        except (ValueError, KeyError, TypeError, OSError, AttributeError, OverflowError):
            self.valid = False

    def view(self, node, now):
        sample = self.samples.get(node['control'])
        row = dict(id=node['id'], state='offline', capacity=0, running=0, clients=0, latencyMs=0)
        if not self.valid:
            row.update(state='config-error')
        elif sample and now-sample['at'] < 5:
            row.update({k: sample[k] for k in ('capacity', 'running', 'clients', 'latencyMs')})
            if 'worker' in sample:
                row.update({k:sample[k] for k in ('worker','cpuTenths','rssKiB')})
            row['state'] = ('draining' if node['drain'] or sample.get('worker') in ('paused','draining') else
                            'full' if row['running'] >= row['capacity'] else 'ready')
        return row

    def poll(self, db=None):
        now = time.monotonic()
        refresh = now >= self.refresh_at
        if refresh:
            self.reload()
            self.refresh_at = now+1
        controls = {n['control'] for nodes in self.queues.values() for n in nodes}
        for control, job in list(self.pending.items()):
            if job.done():
                del self.pending[control]
                try:
                    self.samples[control] = job.result()
                except (OSError, ValueError, TypeError, AttributeError):
                    self.samples.pop(control, None)
        if not refresh:
            return
        for control in (set(self.next_probe) | set(self.samples))-controls:
            self.next_probe.pop(control, None)
            self.samples.pop(control, None)
        for control in sorted(controls):
            if (self.valid and control not in self.pending and len(self.pending) < 32
                    and now >= self.next_probe.get(control, 0)):
                self.pending[control] = self.workers.submit(self.probe, control)
                self.next_probe[control] = now+1
        if self.path:
            counts = {}
            if db is not None:
                for qid, endpoint, fresh, pending in db.execute("""
                        SELECT m.queue,r.previous_control,
                               SUM(m.state='running' AND r.captured_ms BETWEEN ? AND ?),
                               SUM(m.state='recovering')
                        FROM online_recovery r JOIN matches m ON m.id=r.match_id
                        GROUP BY m.queue,r.previous_control""", (now_ms()-15000, now_ms())):
                    counts[qid, endpoint] = (fresh or 0, pending)
            rows = []
            for qid, nodes in self.queues.items():
                for node in nodes:
                    row = dict(queue=qid, **self.view(node, now))
                    if db is not None:
                        row['checkpoints'], row['recovering'] = counts.get((qid, node['control']), (0, 0))
                    rows.append(row)
            path = self.path.with_name('fleet-status.json')
            if path == self.path:
                return
            try:
                with tempfile.NamedTemporaryFile(mode='w', dir=path.parent, delete=False) as out:
                    json.dump(dict(schema=1, at=now_ms(), nodes=rows), out)
                try:
                    Path(out.name).replace(path)
                finally:
                    Path(out.name).unlink(missing_ok=True)
            except OSError:
                pass  # read-only deployments can still serve matches

    def probes(self, queue):
        if not isinstance(queue, str) or queue not in self.queues:
            raise ApiError(404, 'missing', 'unknown fleet queue')
        return [dict(id=n['id'], address=n['address'], region=n['region'])
                for n in self.queues[queue] if self.valid and n.get('region') and not n['drain']]

    def record_latency(self, account, queue, samples):
        known = {n['id']: n for n in self.probes(queue)}
        if not isinstance(samples, list) or len(samples) > len(known):
            raise ApiError(400, 'invalid', 'expected fleet measurements')
        measured = {}
        for sample in samples:
            if not isinstance(sample, dict) or type(sample.get('ms')) is not int or not 0 <= sample['ms'] <= 999:
                raise ApiError(400, 'invalid', 'invalid ping')
            node = known.get(str(sample.get('id')))
            if not node or sample != dict(node, ms=sample['ms']) or node['id'] in measured:
                raise ApiError(400, 'invalid', 'unexpected game endpoint')
            measured[node['id']] = (node['address'], node['region'], sample['ms'])
        key = (account, queue)
        self.latencies.pop(key, None)
        if measured:
            if len(self.latencies) >= 8192:
                del self.latencies[next(iter(self.latencies))]
            self.latencies[key] = (time.monotonic(), measured)
        return {'accepted': len(measured)}

    def candidates(self, queue, accounts=()):
        eligible = []
        for n in self.queues[queue]:
            row = self.view(n, time.monotonic())
            if row['state'] == 'ready':
                # Fill warm capacity before asking an idle agent to start another process.
                eligible.append((row.get('worker') == 'idle', row['running']/row['capacity'],
                                 row['running'], n['id'], n))
        # Only compare hosts measured by every human. Never treat a missing ping as zero.
        now = time.monotonic()
        reports = [self.latencies.get((a, queue)) for a in accounts]
        if not all(report and now - report[0] < 60 for report in reports):
            reports = []

        def rank(entry):
            idle, load, running, name, node = entry
            values = []
            for _, report in reports:
                sample = report.get(name)
                if not sample or sample[:2] != (node['address'], node.get('region')):
                    values = []
                    break
                values.append(sample[2])
            score = max(values) + 40 * load if values else float('inf')
            return idle, score, sum(values), load, running, name

        return [entry[-1] for entry in sorted(eligible, key=rank)]

    def allocated(self, control):
        # A probe sent before allocation may still report the old count.
        sample = self.samples.get(control)
        if sample:
            sample['running'] += 1
            if sample.get('worker') == 'idle':
                sample['worker'] = 'running'
        self.pending.pop(control, None)


def parse_config(data):
    """Validates online.json (docs/online-backend.md#server-configuration). Returns a normalized dict."""
    if not isinstance(data, dict) or data.get('schema', 1) != 1:
        raise ConfigError('online config: expected an object with "schema": 1')
    known = {'schema', 'game', 'sessions', 'accounts', 'saves', 'leaderboards', 'queues', 'parties', 'voice'}
    extra = set(data) - known
    if extra:
        raise ConfigError('online config: unknown keys ' + ', '.join(sorted(extra)))
    cfg = {
        'game': str(data.get('game', '')),
        'sessionDays': int(data.get('sessions', {}).get('days', 30)),
        'guest': bool(data.get('accounts', {}).get('guest', True)),
        'passwords': bool(data.get('accounts', {}).get('passwords', True)),
        'slots': int(data.get('saves', {}).get('slots', 8)),
        'maxSaveBytes': int(data.get('saves', {}).get('maxBytes', 1 << 20)),
        'leaderboards': {},
        'queues': {},
        'publicRooms': False,
        'partySize': 0,       # 0: parties off
        'voiceRelays': [],    # "host:port" of aiverse_voicerelay instances (party voice)
        'voiceMinutes': 240,
    }
    parties = data.get('parties')
    if parties is not None:
        if not isinstance(parties, dict) or set(parties) - {'maxSize', 'publicRooms'}:
            raise ConfigError('parties: {"maxSize": 4, "publicRooms": false}')
        cfg['publicRooms'] = parties.get('publicRooms', False)
        if not isinstance(cfg['publicRooms'], bool):
            raise ConfigError('parties.publicRooms must be boolean')
        cfg['partySize'] = int(parties.get('maxSize', 4))
        if not 2 <= cfg['partySize'] <= 64:
            raise ConfigError('parties.maxSize must be 2..64')
    voice = data.get('voice')
    if voice is not None:
        if not isinstance(voice, dict) or set(voice) - {'relays', 'ticketMinutes'}:
            raise ConfigError('voice: {"relays": ["host:port"], "ticketMinutes": 240}')
        relays = voice.get('relays') or []
        if not isinstance(relays, list) or not relays or not all(isinstance(r, str) and ':' in r for r in relays):
            raise ConfigError('voice.relays: one or more "host:port" of aiverse_voicerelay')
        cfg['voiceRelays'] = list(relays)
        cfg['voiceMinutes'] = int(voice.get('ticketMinutes', 240))
        if not 1 <= cfg['voiceMinutes'] <= 24 * 60:
            raise ConfigError('voice.ticketMinutes must be 1..1440')
        if not cfg['partySize']:
            raise ConfigError('voice needs "parties" (party voice rooms)')
    if not 1 <= cfg['sessionDays'] <= 365:
        raise ConfigError('sessions.days must be 1..365')
    if not 1 <= cfg['slots'] <= 256 or not 1 <= cfg['maxSaveBytes'] <= (MAX_BODY * 3) // 4 - 4096:
        raise ConfigError('saves.slots must be 1..256 and saves.maxBytes 1..%d' % ((MAX_BODY * 3) // 4 - 4096))
    for board, spec in (data.get('leaderboards') or {}).items():
        if not ID.match(board) or not isinstance(spec, dict) or set(spec) - {'clientScores'}:
            raise ConfigError('leaderboards: {"<id>": {"clientScores": false}}')
        cfg['leaderboards'][board] = {'clientScores': bool(spec.get('clientScores', False))}
    for q in data.get('queues') or []:
        keys = {'id', 'mode', 'teams', 'teamSize', 'ratingRange', 'ratingWidenPerSec', 'botFillSec', 'ticketSeconds',
                'queueTimeoutSec', 'board', 'servers', 'allocate', 'managed', 'fleet'}
        if not isinstance(q, dict) or set(q) - keys or not ID.match(str(q.get('id', ''))):
            raise ConfigError('queues: unknown keys or bad id in %r' % (q.get('id') if isinstance(q, dict) else q))
        queue = {
            'id': q['id'],
            'mode': q.get('mode', 'lockstep'),
            'teams': int(q.get('teams', 2)),
            'teamSize': int(q.get('teamSize', 1)),
            'ratingRange': float(q.get('ratingRange', 200)),
            'ratingWidenPerSec': float(q.get('ratingWidenPerSec', 10)),
            'botFillSec': int(q.get('botFillSec', 0)),
            'ticketSeconds': int(q.get('ticketSeconds', 600)),
            'queueTimeoutSec': int(q.get('queueTimeoutSec', 300)),
            'board': q.get('board') or '',
            'managed': q.get('managed', False),
            'servers': [],
            'allocate': q.get('allocate') or {},
        }
        if not isinstance(queue['managed'], bool) or (queue['managed'] and q.get('servers')):
            raise ConfigError('managed must be boolean and cannot enable hosting with external servers')
        if queue['mode'] not in ('lockstep', 'authoritative'):
            raise ConfigError('queue %s: mode must be "lockstep" or "authoritative"' % queue['id'])
        if not (1 <= queue['teams'] <= 16 and 1 <= queue['teamSize'] <= 64 and queue['teams'] * queue['teamSize'] <= 64):
            raise ConfigError('queue %s: teams 1..16, teamSize 1..64, at most 64 players' % queue['id'])
        if queue['board'] and queue['board'] not in cfg['leaderboards']:
            raise ConfigError('queue %s: board %s is not in leaderboards' % (queue['id'], queue['board']))
        if not isinstance(queue['allocate'], dict):
            raise ConfigError('queue %s: allocate must be an object (BattleControl allocate fields)' % queue['id'])
        if 'fleet' in q:
            if queue['mode'] != 'lockstep' or queue['managed'] or q.get('servers'):
                raise ConfigError('fleet requires a dedicated lockstep queue')
            queue['fleet'] = fleet_nodes(q['fleet'])
        for s in q.get('servers') or []:
            if not isinstance(s, dict) or set(s) - {'address', 'control'} or ':' not in str(s.get('address', '')):
                raise ConfigError('queue %s: servers: [{"address": "host:port", "control": "host:port"}]' % queue['id'])
            queue['servers'].append({'address': s['address'], 'control': s.get('control', '')})
        if queue['id'] in cfg['queues']:
            raise ConfigError('queue %s defined twice' % queue['id'])
        cfg['queues'][queue['id']] = queue
    if sum(len(q.get('fleet', [])) for q in cfg['queues'].values()) > 32:
        raise ConfigError('maximum 32 fleet registrations across queues')
    return cfg


def public_config(cfg):
    return {
        'schema': 1, 'game': cfg['game'],
        'accounts': {'guest': cfg['guest'], 'passwords': cfg['passwords']},
        'saves': {'slots': cfg['slots'], 'maxBytes': cfg['maxSaveBytes']},
        'leaderboards': sorted(cfg['leaderboards']),
        'queues': [{'id': q['id'], 'mode': q['mode'], 'teams': q['teams'], 'teamSize': q['teamSize']}
                   for q in cfg['queues'].values()],
        'parties': {'maxSize': cfg['partySize'], 'publicRooms': cfg['publicRooms']} if cfg['partySize'] else None,
        'voice': bool(cfg['voiceRelays']),
    }


# ---------------------------------------------------------------------------------------------------------------
# Passwords and ratings


def hash_password(password, salt=None):
    salt = salt or secrets.token_bytes(16)
    digest = hashlib.scrypt(password.encode(), salt=salt, n=1 << 14, r=8, p=1, dklen=32)
    return 'scrypt$16384$8$1$%s$%s' % (salt.hex(), digest.hex())


def check_password(password, stored):
    try:
        kind, n, r, p, salt, digest = stored.split('$')
        if kind != 'scrypt':
            return False
        got = hashlib.scrypt(password.encode(), salt=bytes.fromhex(salt), n=int(n), r=int(r), p=int(p), dklen=32)
        return hmac.compare_digest(got.hex(), digest)
    except (ValueError, AttributeError):
        return False


def elo_teams(ratings, teams, winner, k=32.0):
    """Team Elo (the formula of engine/meta/Rating.h elo()): each team plays every other team with its average rating.
    winner: winning team number, -1 draw. Returns {account: new rating}."""
    team_ids = sorted(set(teams.values()))
    avg = {t: sum(ratings[a] for a in teams if teams[a] == t) / max(1, sum(1 for a in teams if teams[a] == t)) for t in team_ids}
    delta = {t: 0.0 for t in team_ids}
    for t in team_ids:
        for o in team_ids:
            if o == t:
                continue
            expected = 1.0 / (1.0 + 10 ** ((avg[o] - avg[t]) / 400.0))
            score = 0.5 if winner == -1 else (1.0 if winner == t else 0.0 if winner == o else 0.5)
            delta[t] += k * (score - expected) / max(1, len(team_ids) - 1)
    return {a: ratings[a] + delta[teams[a]] for a in teams}


# ---------------------------------------------------------------------------------------------------------------
# Battle servers: signed control lines (engine/net/server/BattleControl.h) and tickets (aiverse_battle ticket)


def control_call(key, address, request, timeout=5.0, correlate=False):
    """One signed control request: "<hex keyed BLAKE2b-256> <json>\\n" -> verified JSON reply."""
    request = dict(request, ts=str(now_ms()), nonce=secrets.token_hex(12))
    body = json.dumps(request, separators=(',', ':'))
    mac = hashlib.blake2b(body.encode(), key=key, digest_size=32).hexdigest()
    host, _, port = address.rpartition(':')
    with socket.create_connection((host.strip('[]'), int(port)), timeout=timeout) as s:
        s.sendall((mac + ' ' + body + '\n').encode())
        data = b''
        deadline = time.monotonic()+timeout
        while b'\n' not in data:
            remaining = deadline-time.monotonic()
            if remaining <= 0 or len(data) > MAX_BODY:
                raise OSError('battle response limit')
            s.settimeout(remaining)
            chunk = s.recv(65536)
            if not chunk:
                break
            data += chunk
    line = data.split(b'\n', 1)[0].decode()
    if len(line) < 66 or line[64] != ' ':
        raise OSError('battle server control: no signed answer')
    answer = line[65:]
    want = hashlib.blake2b(answer.encode(), key=key, digest_size=32).hexdigest()
    if not hmac.compare_digest(want, line[:64]):
        raise OSError('battle server control: bad signature')
    reply = json.loads(answer)
    if not isinstance(reply, dict) or (correlate and reply.get('ok') and
            (reply.get('nonce') != request['nonce'] or reply.get('op') != request['op'])):
        raise OSError('mismatched battle control response')
    return reply


# ---------------------------------------------------------------------------------------------------------------
# The service


class ApiError(Exception):
    def __init__(self, status, code, detail, extra=None):
        super().__init__(detail)
        self.status, self.code, self.detail, self.extra = status, code, detail, extra or {}


# GPU-TWIN: exempt — process supervision, signed control I/O and queue lifecycle.
class BattlePool:
    """Local hosted-only processes. Only the operator supplies executables and keys."""
    def __init__(self, binary, server_key, control_key, ports, capacity=4, idle=60):
        self.binary = str(Path(binary).resolve())
        self.keys = str(server_key), str(control_key)
        self.key = read_key(Path(control_key))
        if not Path(self.binary).is_file() or not 1 <= capacity <= 64 or not 1 <= idle <= 86400:
            raise ConfigError('invalid worker binary, capacity or idle timeout')
        flat = [p for pair in ports for p in pair]
        if not 1 <= len(ports) <= 16 or len(set(flat)) != len(flat) or any(not 1024 <= p <= 65535 for p in flat):
            raise ConfigError('use 1..16 distinct worker port pairs in 1024..65535')
        self.ports, self.capacity, self.idle = ports, capacity, idle
        self.children = {}
        self.retry = {}
        self.unused = {}
        self.starting = {}

    @staticmethod
    def address(port):
        return '127.0.0.1:%d' % port

    def stop(self, port):
        proc = self.children[port]
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=2)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
        del self.children[port]
        self.starting.pop(port, None)
        self.unused.pop(port, None)

    def close(self, online=None):
        ports = list(self.children)
        for port in ports:
            self.stop(port)
        if online:
            # Process-local checkpoints cannot outlive this supervisor.
            online.hosted.clear()
            with online.db:
                online.db.execute("UPDATE match_requests SET state='expired',ticket=NULL WHERE match IN "
                                  "(SELECT id FROM matches WHERE state='recovering' AND id NOT IN "
                                  "(SELECT match_id FROM online_recovery))")
                online.db.execute("UPDATE matches SET state='void' WHERE state='recovering' "
                                  "AND id NOT IN (SELECT match_id FROM online_recovery)")
            online.recovering.clear()
            for port in ports:
                online.worker_lost(self.address(port))

    def maintain(self, online):
        now = time.monotonic()
        # A restore can succeed before its reply is lost. Until signed status
        # resolves it, this worker has no running row but may own a live match.
        pending = {entry['pending']['control'] for mid in online.recovering
                   if (entry := online.hosted.get(mid)) and 'pending' in entry and 'lease' not in entry}
        for port, proc in list(self.children.items()):
            control = self.address(port)
            if proc.poll() is not None:
                online.worker_lost(control)
                self.stop(port)
                self.retry[port] = now + 2
            elif control in pending or online.running_on(control):
                self.unused.pop(port, None)
            elif now - self.unused.setdefault(port, now) >= self.idle:
                self.stop(port)

    def launch(self, udp, port, *, public=None, loopback=True):
        # Never adopt another service already listening on a configured port.
        with socket.socket() as tcp, socket.socket(type=socket.SOCK_DGRAM) as data:
            tcp.bind(('127.0.0.1', port))
            data.bind(('127.0.0.1', udp))
        self.children[port] = subprocess.Popen([
            self.binary, '--udp-port', '0', '--ws-port', '0', '--hosted-only', '--quiet',
            *(['--loopback'] if loopback else ['--control-loopback']),
            '--battle-port', str(udp), '--server-key-file', self.keys[0],
            '--control-port', str(port), '--control-key-file', self.keys[1],
            '--max-matches', str(self.capacity), '--public-address', public or self.address(udp)],
            stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.starting[port] = self.unused[port] = time.monotonic()

    def candidates(self, online, *, previous=None):
        # Prefer the least loaded live worker. Launch at most one more per allocation.
        live = []
        for udp, port in self.ports:
            if port in self.children and self.children[port].poll() is None:
                control = self.address(port)
                try:
                    status = control_call(self.key, control, {'op': 'status'}, timeout=0.25)
                except (ValueError, OSError):
                    continue
                if port in self.starting:
                    # A newly bound worker cannot contain allocations from an earlier supervisor.
                    if online.running_on(control):
                        online.worker_lost(control)
                    self.starting.pop(port)
                load = max(online.running_on(control), int(status.get('running', self.capacity)))
                if load < self.capacity:
                    live.append((control == previous, load, port, udp))
        for _, _, port, udp in sorted(live):
            yield dict(address=self.address(udp), control=self.address(port))
        if any(time.monotonic() - started < 1 for started in self.starting.values()):
            return
        # Backoff may already have expired when a busy supervisor resumes.
        # Try other ports first, but still allow a single-worker pool to restart.
        for udp, port in sorted(self.ports, key=lambda pair: self.address(pair[1]) == previous):
            if port in self.children or time.monotonic() < self.retry.get(port, 0):
                continue
            try:
                self.launch(udp, port)
            except OSError:
                self.retry[port] = time.monotonic() + 2
                continue
            # Next poll allocates after the signed control listener becomes ready.
            return


class Online:
    def __init__(self, db, cfg, meta=None, battle_tool=None, server_key_file=None, control_key=None, clock=None,
                 voice_tool=None, voice_key_file=None, pool=None, fleet_path=None, fast_recovery=False):
        self.lease_ms = 1450 if fast_recovery else 6000
        self.renew_ms = 200 if fast_recovery else 1000
        self.fast_recovery = fast_recovery
        self.pool = pool
        self.fleet = None
        if any('fleet' in q for q in cfg['queues'].values()):
            if not (control_key and battle_tool and server_key_file):
                raise ConfigError('fleet queues require signed battle control and ticket issuance')
            self.fleet = BattleFleet(cfg, control_key, fleet_path)
        if any(q['managed'] for q in cfg['queues'].values()):
            if not (pool and control_key == pool.key and battle_tool and server_key_file):
                raise ConfigError('managed queues require a worker pool, battle tool and matching keys')
            controls = {pool.address(port) for _, port in pool.ports}
            if any(s['control'] in controls for q in cfg['queues'].values() for s in q['servers']):
                raise ConfigError('worker control ports overlap external servers')
        self.db, self.cfg, self.meta = db, cfg, meta
        self.voice_tool = str(voice_tool) if voice_tool else None
        self.voice_key_file = str(voice_key_file) if voice_key_file else None
        self.battle_tool = str(battle_tool) if battle_tool else None
        self.server_key_file = str(server_key_file) if server_key_file else None
        self.control_key = control_key
        self.clock = clock or now_ms
        self.failures = {}       # login name -> [unix ms of recent failures]
        self.profiles = set()    # accounts known to have a meta profile
        self.last_tick = 0
        self.rooms = {}
        self.hosted = {}
        self.recovering = {}
        self.resume_journal()

    # -- sessions -----------------------------------------------------------------------------------------------

    def issue_session(self, account, authority=False, days=None):
        token = secrets.token_urlsafe(32)
        expires = int(time.time()) + (days or self.cfg['sessionDays']) * 86400
        self.db.execute('INSERT INTO sessions VALUES(?,?,?,?)', (token_hash(token), account, int(authority), expires))
        return token, expires

    def principal(self, token, required=True):
        if token:
            row = self.db.execute('SELECT player,authority FROM sessions WHERE hash=? AND expires>?',
                                  (token_hash(token), int(time.time()))).fetchone()
            if row:
                return {'account': row[0], 'authority': bool(row[1])}
        if required:
            raise ApiError(401, 'session', 'session expired or unknown; sign in again')
        return None

    def account_reply(self, account, token=None, expires=None):
        row = self.db.execute('SELECT id,name,display,device IS NOT NULL AND name IS NULL,created FROM accounts WHERE id=?',
                              (account,)).fetchone()
        out = {'account': row[0], 'name': row[1], 'display': row[2], 'guest': bool(row[3]), 'created': row[4]}
        if token:
            out.update(token=token, expires=expires)
        return out

    # -- accounts -----------------------------------------------------------------------------------------------

    def guest(self, body, _):
        if not self.cfg['guest']:
            raise ApiError(403, 'disabled', 'guest accounts are off on this server')
        device = body.get('device')
        if not isinstance(device, str) or not 16 <= len(device) <= 256:
            raise ApiError(400, 'invalid', 'device: a random secret of 16..256 characters kept on the device')
        digest = token_hash('device:' + device)
        row = self.db.execute('SELECT id FROM accounts WHERE device=?', (digest,)).fetchone()
        if row:
            account = row[0]
        else:
            account = 'u_' + secrets.token_hex(8)
            self.db.execute('INSERT INTO accounts(id,name,display,password,device,created) VALUES(?,?,?,?,?,?)',
                            (account, None, 'Guest-' + account[2:8], None, digest, int(time.time())))
        token, expires = self.issue_session(account)
        self.db.commit()
        return 200, self.account_reply(account, token, expires)

    def _check_name_password(self, body):
        if not self.cfg['passwords']:
            raise ApiError(403, 'disabled', 'name and password accounts are off on this server')
        name, password = body.get('name'), body.get('password')
        if not isinstance(name, str) or not NAME.match(name):
            raise ApiError(400, 'invalid', 'name: 3..32 of A-Z a-z 0-9 _ . -')
        if not isinstance(password, str) or not 8 <= len(password) <= 256:
            raise ApiError(400, 'invalid', 'password: 8..256 characters')
        return name, password

    def register(self, body, token):
        name, password = self._check_name_password(body)
        if self.db.execute('SELECT 1 FROM accounts WHERE lower(name)=lower(?)', (name,)).fetchone():
            raise ApiError(409, 'name_taken', 'this name is taken')
        me = self.principal(token, required=False)
        stored = hash_password(password)
        if me and not me['authority']:
            row = self.db.execute('SELECT name FROM accounts WHERE id=?', (me['account'],)).fetchone()
            if row is None:
                raise ApiError(401, 'session', 'session expired or unknown; sign in again')
            if row[0] is not None:
                raise ApiError(409, 'already_named', 'this account already has a name')
            # Link: the guest keeps its id, saves and ratings; the device secret stops being a credential.
            self.db.execute('UPDATE accounts SET name=?,display=?,password=?,device=NULL WHERE id=?',
                            (name, name, stored, me['account']))
            account = me['account']
        else:
            account = 'u_' + secrets.token_hex(8)
            self.db.execute('INSERT INTO accounts(id,name,display,password,device,created) VALUES(?,?,?,?,?,?)',
                            (account, name, name, stored, None, int(time.time())))
        token, expires = self.issue_session(account)
        self.db.commit()
        return 200, self.account_reply(account, token, expires)

    def login(self, body, _):
        name, password = self._check_name_password(body)
        key, now = name.lower(), self.clock()
        recent = [t for t in self.failures.get(key, []) if now - t < 300000]
        if len(recent) >= 5:
            raise ApiError(429, 'throttled', 'too many failed sign-ins; wait a few minutes')
        row = self.db.execute('SELECT id,password FROM accounts WHERE lower(name)=lower(?)', (name,)).fetchone()
        if not row or not check_password(password, row[1] or ''):
            self.failures[key] = recent + [now]
            raise ApiError(401, 'credentials', 'wrong name or password')
        self.failures.pop(key, None)
        token, expires = self.issue_session(row[0])
        self.db.commit()
        return 200, self.account_reply(row[0], token, expires)

    def logout(self, _, token):
        self.principal(token)
        self.db.execute('DELETE FROM sessions WHERE hash=?', (token_hash(token),))
        self.db.commit()
        return 200, {'ok': True}

    def me(self, token):
        p = self.principal(token)
        if p['authority']:
            return 200, {'account': p['account'], 'authority': True}
        return 200, self.account_reply(p['account'])

    def player(self, token):
        p = self.principal(token)
        if p['authority']:
            raise ApiError(403, 'denied', 'a server credential has no player data')
        return p['account']

    # -- cloud saves --------------------------------------------------------------------------------------------

    @staticmethod
    def save_meta(row):
        return {'slot': row[0], 'revision': row[1], 'size': row[2], 'sha256': row[3], 'numericMode': row[4],
                'format': row[5], 'build': row[6], 'label': row[7], 'updated': row[8]}

    SAVE_COLUMNS = 'slot,revision,length(data),sha256,numeric_mode,format,build,label,updated'

    def saves(self, token):
        account = self.player(token)
        rows = self.db.execute('SELECT %s FROM saves WHERE account=? ORDER BY slot' % self.SAVE_COLUMNS, (account,)).fetchall()
        return 200, {'slots': self.cfg['slots'], 'maxBytes': self.cfg['maxSaveBytes'], 'saves': [self.save_meta(r) for r in rows]}

    def save_get(self, token, slot):
        account = self.player(token)
        row = self.db.execute('SELECT %s,data FROM saves WHERE account=? AND slot=?' % self.SAVE_COLUMNS, (account, slot)).fetchone()
        if not row:
            raise ApiError(404, 'missing', 'no save in slot ' + slot)
        out = self.save_meta(row)
        out['data'] = base64.b64encode(row[9]).decode()
        return 200, out

    def save_put(self, body, token, slot):
        account = self.player(token)
        try:
            data = base64.b64decode(body.get('data', ''), validate=True)
        except (ValueError, TypeError):
            raise ApiError(400, 'invalid', 'data: base64 bytes of the save')
        if not data or len(data) > self.cfg['maxSaveBytes']:
            raise ApiError(413, 'too_large', 'a save holds 1..%d bytes' % self.cfg['maxSaveBytes'])
        mode = body.get('numericMode')
        if mode not in NUMERIC_MODES:
            raise ApiError(400, 'invalid', 'numericMode: "float" or "deterministic" (the build that wrote the save)')
        expected, fmt = body.get('revision', 0), body.get('format', 0)
        build, label = str(body.get('build', ''))[:128], str(body.get('label', ''))[:128]
        if not isinstance(expected, int) or expected < 0 or not isinstance(fmt, int) or fmt < 0:
            raise ApiError(400, 'invalid', 'revision and format: nonnegative integers')
        self.db.execute('BEGIN IMMEDIATE')
        try:
            row = self.db.execute('SELECT %s FROM saves WHERE account=? AND slot=?' % self.SAVE_COLUMNS, (account, slot)).fetchone()
            current = row[1] if row else 0
            if current != expected:
                raise ApiError(409, 'conflict', 'the slot changed on another device (revision %d, you sent %d)' % (current, expected),
                               {'current': self.save_meta(row) if row else None})
            if not row and self.db.execute('SELECT COUNT(*) FROM saves WHERE account=?', (account,)).fetchone()[0] >= self.cfg['slots']:
                raise ApiError(409, 'slots_full', 'all %d save slots are used' % self.cfg['slots'])
            values = (current + 1, data, hashlib.sha256(data).hexdigest(), mode, fmt, build, label, int(time.time()))
            if row:
                self.db.execute('UPDATE saves SET revision=?,data=?,sha256=?,numeric_mode=?,format=?,build=?,label=?,updated=? '
                                'WHERE account=? AND slot=?', values + (account, slot))
            else:
                self.db.execute('INSERT INTO saves(revision,data,sha256,numeric_mode,format,build,label,updated,account,slot) '
                                'VALUES(?,?,?,?,?,?,?,?,?,?)', values + (account, slot))
            self.db.commit()
        except Exception:
            self.db.rollback()
            raise
        row = self.db.execute('SELECT %s FROM saves WHERE account=? AND slot=?' % self.SAVE_COLUMNS, (account, slot)).fetchone()
        return 200, self.save_meta(row)

    def save_delete(self, token, slot, query):
        account = self.player(token)
        row = self.db.execute('SELECT revision FROM saves WHERE account=? AND slot=?', (account, slot)).fetchone()
        if not row:
            raise ApiError(404, 'missing', 'no save in slot ' + slot)
        expected = query.get('revision', [''])[0]
        if expected and expected != str(row[0]):
            raise ApiError(409, 'conflict', 'the slot changed on another device (revision %d)' % row[0])
        self.db.execute('DELETE FROM saves WHERE account=? AND slot=?', (account, slot))
        self.db.commit()
        return 200, {'ok': True}

    # -- leaderboards (meta service) ----------------------------------------------------------------------------

    def need_meta(self):
        if not self.meta:
            raise ApiError(501, 'unavailable', 'leaderboards need the meta service: serve --meta-binary B --meta-config C')

    def ensure_profile(self, account):
        """Meta profiles are created once per account (the meta service refuses boards and views without one)."""
        if account in self.profiles or account.startswith('server:'):
            return
        status, reply = self.meta.dispatch(account, False, {'service': 'profile', 'action': 'create',
                                                            'operation': 'aiverse-online-profile', 'arguments': {}})
        if status != 200 or reply.get('code', 2) not in (0, 1, 7):   # Ok, Duplicate, Conflict (created through /rpc)
            raise ApiError(502, 'meta', reply.get('detail', 'meta service unavailable'))
        self.profiles.add(account)

    def board_submit(self, board, account, score, operation):
        self.need_meta()
        self.ensure_profile(account)
        status, reply = self.meta.dispatch(account, True, {'service': 'board', 'action': 'submit', 'operation': operation,
                                                           'arguments': {'id': board, 'score': int(score)}})
        if status != 200 or reply.get('code', 2) not in (0, 1):
            raise ApiError(502 if status != 200 else 400, 'meta', reply.get('detail', 'meta service refused the score'))
        return reply

    def leaderboard(self, token, board, query):
        p = self.principal(token)
        if board not in self.cfg['leaderboards']:
            raise ApiError(404, 'missing', 'no leaderboard ' + board)
        self.need_meta()
        self.ensure_profile(p['account'])
        status, reply = self.meta.dispatch(p['account'], False, {'service': 'meta', 'action': 'view', 'operation': '', 'arguments': {}})
        if status != 200 or reply.get('code', 2) != 0:
            raise ApiError(502, 'meta', reply.get('detail', 'meta service unavailable'))
        try:
            limit = max(1, min(100, int(query.get('limit', ['50'])[0])))
        except ValueError:
            limit = 50
        rows = (reply.get('data', {}).get('boards', {}) or {}).get(board, [])[:limit]
        names = {}
        for r in rows:
            got = self.db.execute('SELECT display FROM accounts WHERE id=?', (r.get('player'),)).fetchone()
            names[r.get('player')] = got[0] if got else r.get('player')
        entries = [{'rank': r.get('rank'), 'account': r.get('player'), 'display': names[r.get('player')], 'score': r.get('score')}
                   for r in rows]
        mine = next((e for e in entries if e['account'] == p['account']), None)
        return 200, {'board': board, 'entries': entries, 'me': mine}

    def score(self, body, token, board):
        p = self.principal(token)
        spec = self.cfg['leaderboards'].get(board)
        if spec is None:
            raise ApiError(404, 'missing', 'no leaderboard ' + board)
        score, operation = body.get('score'), body.get('operation')
        if not isinstance(score, int) or not isinstance(operation, str) or not 1 <= len(operation) <= 128:
            raise ApiError(400, 'invalid', 'score: integer; operation: a unique id of 1..128 characters (retries reuse it)')
        if p['authority']:
            account = body.get('account')
            if not isinstance(account, str) or not self.db.execute('SELECT 1 FROM accounts WHERE id=?', (account,)).fetchone():
                raise ApiError(400, 'invalid', 'account: the player the score belongs to')
        elif spec['clientScores']:
            account = p['account']   # explicitly allowed by the game's config: the client is trusted with its own score
        else:
            raise ApiError(403, 'denied', 'scores on %s come from a game server (authority credential)' % board)
        reply = self.board_submit(board, account, score, operation)
        return 200, {'ok': True, 'duplicate': reply.get('code') == 1}

    def rpc(self, body, token):
        """The meta service's /rpc with this server's sessions (profiles, economy, chat, friends ...)."""
        self.need_meta()
        p = self.principal(token)
        if not isinstance(body, dict) or set(body) - {'service', 'action', 'operation', 'arguments'}:
            raise ApiError(400, 'invalid', 'invalid request')
        request = {'service': str(body.get('service', '')), 'action': str(body.get('action', '')),
                   'operation': str(body.get('operation', '')), 'arguments': body.get('arguments', {})}
        if not isinstance(request['arguments'], dict):
            raise ApiError(400, 'invalid', 'arguments must be object')
        if not p['authority']:
            self.ensure_profile(p['account'])
        return self.meta.dispatch(p['account'], p['authority'], request)

    # -- parties ------------------------------------------------------------------------------------------------
    # A party is a group of players who queue together (seated on one team) and share a voice room on the
    # standalone voice relay (engine/voice/VoiceRelayServer.h). Members join with a code the leader shares.

    def need_parties(self):
        if not self.cfg['partySize']:
            raise ApiError(403, 'disabled', 'parties are off on this server (online.json "parties")')

    def party_of(self, account):
        row = self.db.execute('SELECT party FROM party_members WHERE account=?', (account,)).fetchone()
        return row[0] if row else None

    # Listings are short-lived presence, never recovered from the party database.
    # This server processes one request at a time. Both entry paths use _join_party.
    def _rooms_enabled(self):
        if not self.cfg['publicRooms']:
            raise ApiError(403, 'disabled', 'public room discovery is off')

    def _listing(self, pid):
        room = self.rooms.get(pid)
        if room and self.clock() >= room['expires']:
            del self.rooms[pid]
            return None
        return room

    def _room_queue(self, qid, compat):
        queue = self.cfg['queues'].get(qid) if isinstance(qid, str) else None
        if not queue:
            raise ApiError(404, 'missing', 'unknown room queue')
        if not compat:
            raise ApiError(409, 'party_not_ready', 'a compatible build is required')
        if queue['mode'] == 'lockstep' and '|numeric:float' in compat:
            raise ApiError(422, 'numeric_mode', 'this queue requires a deterministic build')
        return min(queue['teamSize'], self.cfg['partySize'])

    def party_listing(self, body, token):
        self._rooms_enabled()
        account, pid = self._leader(token)
        qid = body.get('queue')
        if qid == '':
            self.rooms.pop(pid, None)
            return self.party_state(account)
        state = self.party_state(account)[1]
        if state.get('request'):
            raise ApiError(409, 'party_busy', 'this party has an active match request')
        builds = [r[0] for r in self.db.execute('SELECT compat FROM party_members WHERE party=?', (pid,))]
        if len(set(builds)) != 1:
            raise ApiError(409, 'party_not_ready', 'members must have the same build')
        capacity = self._room_queue(qid, builds[0])
        if len(builds) >= capacity:
            raise ApiError(409, 'party_full', 'no free team seats')
        self.rooms = {p: r for p, r in self.rooms.items() if r['expires'] > self.clock()}
        self.rooms[pid] = dict(room=secrets.token_hex(16), queue=qid, compat=builds[0],
                               capacity=capacity, expires=self.clock() + 30000)
        return self.party_state(account)

    def _room(self, pid, compat):
        listing = self._listing(pid)
        if not listing or listing['compat'] != compat:
            return None
        members = self.db.execute('SELECT m.compat,a.display,m.account=p.leader FROM party_members m '
                                  'JOIN parties p ON m.party=p.id JOIN accounts a ON m.account=a.id '
                                  'WHERE m.party=? ORDER BY 3 DESC', (pid,)).fetchall()
        if (not members or len(members) >= listing['capacity'] or
                any(m[0] != compat for m in members)):
            return None
        return dict(room=listing['room'], queue=listing['queue'], display=members[0][1],
                    size=len(members), capacity=listing['capacity'])

    def party_browse(self, body, token):
        self._rooms_enabled()
        mine = self.party_of(self.player(token))
        compat = self._compat(body)
        qid = body.get('queue')
        self._room_queue(qid, compat)
        rooms = []
        for pid, row in list(self.rooms.items()):
            if pid != mine and row['queue'] == qid:
                room = self._room(pid, compat)
                if room:
                    rooms.append(room)
                    if len(rooms) == 50:
                        break
        return 200, {'rooms': rooms}

    def party_enter(self, body, token):
        self._rooms_enabled()
        account = self.player(token)
        compat = self._compat(body)
        room = body.get('room')
        pid = next((p for p, r in self.rooms.items() if r['room'] == room), None)
        if not pid or not self._room(pid, compat):
            raise ApiError(404, 'missing', 'no compatible open seat in this room')
        return self._join_party(account, pid, compat)

    def party_state(self, account):
        pid = self.party_of(account)
        if not pid:
            return 200, {'party': None}
        leader, code, created = self.db.execute('SELECT leader,code,created FROM parties WHERE id=?', (pid,)).fetchone()
        members = [{'account': r[0], 'display': r[1], 'leader': r[0] == leader, 'ready': r[2] is not None}
                   for r in self.db.execute('SELECT m.account,a.display,m.compat FROM party_members m JOIN accounts a ON a.id=m.account '
                                            'WHERE m.party=? ORDER BY m.joined,m.account', (pid,))]
        out = {'party': pid, 'leader': leader, 'code': code, 'created': created, 'maxSize': self.cfg['partySize'],
               'members': members, 'voice': bool(self.cfg['voiceRelays'])}
        row = self.db.execute("SELECT id,queue,state,match FROM match_requests WHERE account=? AND party LIKE ? "
                              "ORDER BY queued DESC, rowid DESC LIMIT 1", (account, pid + '/%')).fetchone()
        if row and row[2] in ('waiting', 'matched'):
            fresh = True
            if row[2] == 'matched':
                m = self.db.execute('SELECT created FROM matches WHERE id=?', (row[3],)).fetchone()
                queue = self.cfg['queues'].get(row[1])
                fresh = bool(m and queue and self.clock() - m[0] < queue['ticketSeconds'] * 1000)
            if fresh:
                out['request'] = {'request': row[0], 'queue': row[1], 'state': row[2]}
        listing = self._listing(pid)
        if listing:
            if leader == account:
                listing['expires'] = self.clock() + 30000
            out['listing'] = {k: listing[k] for k in ('room', 'queue')}
        return 200, out

    def _compat(self, body):
        compat = body.get('compatibilityKey')
        if compat is not None and (not isinstance(compat, str) or not 1 <= len(compat) <= 256):
            raise ApiError(400, 'invalid', 'compatibilityKey: engine/net/MatchTicket.h compatibilityKey() of this build')
        return compat

    def _cancel_party_requests(self, pid):
        self.db.execute("UPDATE match_requests SET state='cancelled' WHERE party LIKE ? AND state='waiting'", (pid + '/%',))

    def _leave_party(self, account):
        pid = self.party_of(account)
        if not pid:
            return
        self.rooms.pop(pid, None)
        self._cancel_party_requests(pid)   # a queued party cannot play without one of its members
        self.db.execute('DELETE FROM party_members WHERE account=?', (account,))
        rest = self.db.execute('SELECT account FROM party_members WHERE party=? ORDER BY joined,account', (pid,)).fetchall()
        if not rest:
            self.db.execute('DELETE FROM parties WHERE id=?', (pid,))
        elif self.db.execute('SELECT leader FROM parties WHERE id=?', (pid,)).fetchone()[0] == account:
            self.db.execute('UPDATE parties SET leader=? WHERE id=?', (rest[0][0], pid))

    def _new_code(self):
        rng = random.SystemRandom()
        while True:
            code = ''.join(rng.choice(CODE_ALPHABET) for _ in range(8))
            if not self.db.execute('SELECT 1 FROM parties WHERE code=?', (code,)).fetchone():
                return code

    def party_create(self, body, token):
        self.need_parties()
        account = self.player(token)
        compat = self._compat(body)
        self._leave_party(account)
        self.db.execute("UPDATE match_requests SET state='cancelled' WHERE account=? AND state='waiting'", (account,))
        pid = 'p_' + secrets.token_hex(8)
        t = self.clock()
        self.db.execute('INSERT INTO parties VALUES(?,?,?,?,?)',
                        (pid, account, self._new_code(), random.SystemRandom().randrange(1, 1 << 53), t))
        self.db.execute('INSERT INTO party_members VALUES(?,?,?,?)', (account, pid, t, compat))
        self.db.commit()
        return self.party_state(account)

    def party_join(self, body, token):
        self.need_parties()
        account = self.player(token)
        code = body.get('code')
        if not isinstance(code, str) or not 4 <= len(code) <= 16:
            raise ApiError(400, 'invalid', 'code: the party code its leader shares')
        compat = self._compat(body)
        row = self.db.execute('SELECT id FROM parties WHERE code=?', (code.strip().upper(),)).fetchone()
        if not row:
            raise ApiError(404, 'missing', 'no party with this code (it may have been changed or the party closed)')
        return self._join_party(account, row[0], compat)

    def _join_party(self, account, pid, compat):
        if self.party_of(account) == pid:
            self.db.execute('UPDATE party_members SET compat=? WHERE account=?', (compat, account))
            self.db.commit()
            return self.party_state(account)
        size = self.db.execute('SELECT COUNT(*) FROM party_members WHERE party=?', (pid,)).fetchone()[0]
        if size >= self.cfg['partySize']:
            raise ApiError(409, 'party_full', 'the party is full (%d players)' % self.cfg['partySize'])
        if self.db.execute("SELECT 1 FROM match_requests WHERE party LIKE ? AND state='waiting'", (pid + '/%',)).fetchone():
            raise ApiError(409, 'party_busy', 'the party is in a matchmaking queue; join after it leaves the queue')
        self._leave_party(account)
        self.db.execute("UPDATE match_requests SET state='cancelled' WHERE account=? AND state='waiting'", (account,))
        self.db.execute('INSERT INTO party_members VALUES(?,?,?,?)', (account, pid, self.clock(), compat))
        self.db.commit()
        return self.party_state(account)

    def party_ready(self, body, token):
        self.need_parties()
        account = self.player(token)
        if not self.party_of(account):
            raise ApiError(404, 'missing', 'not in a party')
        self.db.execute('UPDATE party_members SET compat=? WHERE account=?', (self._compat(body), account))
        self.db.commit()
        return self.party_state(account)

    def party_leave(self, _, token):
        account = self.player(token)
        self._leave_party(account)
        self.db.commit()
        return 200, {'party': None}

    def _leader(self, token):
        self.need_parties()
        account = self.player(token)
        pid = self.party_of(account)
        if not pid:
            raise ApiError(404, 'missing', 'not in a party')
        if self.db.execute('SELECT leader FROM parties WHERE id=?', (pid,)).fetchone()[0] != account:
            raise ApiError(403, 'denied', 'only the party leader can do this')
        return account, pid

    def party_kick(self, body, token):
        account, pid = self._leader(token)
        target = body.get('account')
        if not isinstance(target, str) or target == account or self.party_of(target) != pid:
            raise ApiError(404, 'missing', 'account: another member of your party')
        self._leave_party(target)
        self.db.commit()
        return self.party_state(account)

    def party_promote(self, body, token):
        account, pid = self._leader(token)
        target = body.get('account')
        if not isinstance(target, str) or self.party_of(target) != pid:
            raise ApiError(404, 'missing', 'account: a member of your party')
        self.rooms.pop(pid, None)
        self.db.execute('UPDATE parties SET leader=? WHERE id=?', (target, pid))
        self.db.commit()
        return self.party_state(account)

    def party_code(self, _, token):
        account, pid = self._leader(token)
        self.db.execute('UPDATE parties SET code=? WHERE id=?', (self._new_code(), pid))
        self.db.commit()
        return self.party_state(account)

    def party_voice(self, _, token):
        """A voice ticket for the party's room on the voice relay (aiverse_voicerelay ticket: a match ticket sealed for
        the relay's key with voiceCompatHash(), so a battle server never accepts it and vice versa)."""
        self.need_parties()
        account = self.player(token)
        pid = self.party_of(account)
        if not pid:
            raise ApiError(404, 'missing', 'not in a party')
        if not self.cfg['voiceRelays']:
            raise ApiError(403, 'disabled', 'voice is off on this server (online.json "voice")')
        if not (self.voice_tool and self.voice_key_file):
            raise ApiError(503, 'unavailable', 'voice tickets need serve --voice-tool aiverse_voicerelay --voice-key-file K')
        room = self.db.execute('SELECT voice_room FROM parties WHERE id=?', (pid,)).fetchone()[0]
        relay = self.cfg['voiceRelays'][room % len(self.cfg['voiceRelays'])]   # every member lands on the same relay
        out = subprocess.run([self.voice_tool, 'ticket', '--key-file', self.voice_key_file, '--room', str(room),
                              '--player', account, '--team', '1', '--address', relay,
                              '--ttl-min', str(self.cfg['voiceMinutes'])], capture_output=True, text=True, timeout=10)
        if out.returncode != 0 or not out.stdout.strip():
            raise ApiError(503, 'unavailable', 'aiverse_voicerelay ticket failed')
        return 200, {'party': pid, 'room': str(room), 'relay': relay, 'ticket': out.stdout.strip(),
                     'expiresInSec': self.cfg['voiceMinutes'] * 60}

    # -- matchmaking --------------------------------------------------------------------------------------------

    def rating(self, queue, account):
        row = self.db.execute('SELECT value,games FROM ratings WHERE queue=? AND account=?', (queue, account)).fetchone()
        return (row[0], row[1]) if row else (1500.0, 0)

    def queue_join(self, body, token):
        account = self.player(token)
        qid, compat = body.get('queue'), body.get('compatibilityKey')
        queue = self.cfg['queues'].get(qid)
        if queue is None:
            raise ApiError(404, 'missing', 'no queue %r' % qid)
        if not isinstance(compat, str) or not 1 <= len(compat) <= 256:
            raise ApiError(400, 'invalid', 'compatibilityKey: engine/net/MatchTicket.h compatibilityKey() of this build')
        if queue['mode'] == 'lockstep' and '|numeric:float' in compat:
            # engine/net/LockstepMode.h: lockstep re-runs the simulation on every machine; float results differ.
            raise ApiError(422, 'numeric_mode', 'queue %s is lockstep and needs a deterministic (fixed point) build; '
                                                'this build is float' % qid)
        pid = self.party_of(account) if self.cfg['partySize'] else None
        members = [account]
        if pid:
            # The leader queues the whole party; every member's build must have the leader's compatibility key.
            leader = self.db.execute('SELECT leader FROM parties WHERE id=?', (pid,)).fetchone()[0]
            if leader != account:
                raise ApiError(403, 'denied', 'only the party leader queues the party (or leave the party to queue alone)')
            rows = self.db.execute('SELECT m.account,m.compat,a.display FROM party_members m JOIN accounts a ON a.id=m.account '
                                   'WHERE m.party=? ORDER BY m.joined,m.account', (pid,)).fetchall()
            if len(rows) > queue['teamSize']:
                raise ApiError(422, 'party_too_large', 'queue %s seats %d per team; the party has %d players'
                               % (qid, queue['teamSize'], len(rows)))
            self.db.execute('UPDATE party_members SET compat=? WHERE account=?', (compat, account))
            behind = [{'account': r[0], 'display': r[2]} for r in rows if r[0] != account and r[1] != compat]
            if behind:
                raise ApiError(409, 'party_not_ready', 'every member needs the same build, map and numeric mode as the leader',
                               {'members': behind})
            self.rooms.pop(pid, None)
            members = [r[0] for r in rows]
            self._cancel_party_requests(pid)
        batch = pid + '/' + secrets.token_hex(6) if pid else None
        t = self.clock()
        mine = None
        for member in members:
            self.db.execute("UPDATE match_requests SET state='cancelled' WHERE account=? AND state='waiting'", (member,))
            rid = 'mq_' + secrets.token_hex(10)
            if member == account:
                mine = rid
            self.db.execute('INSERT INTO match_requests(id,account,queue,compat,state,queued,polled,party) VALUES(?,?,?,?,?,?,?,?)',
                            (rid, member, qid, compat, 'waiting', t, t, batch))
        self.db.commit()
        self.matchmake()
        return self.request_state(account, mine)

    def request_state(self, account, rid):
        row = self.db.execute('SELECT id,queue,state,queued,match,slot,team,ticket FROM match_requests WHERE id=? AND account=?',
                              (rid, account)).fetchone()
        if not row:
            raise ApiError(404, 'missing', 'no such match request')
        out = {'request': row[0], 'queue': row[1], 'state': row[2], 'waitedSec': (self.clock() - row[3]) // 1000}
        if row[2] == 'waiting':
            out['inQueue'] = self.db.execute("SELECT COUNT(*) FROM match_requests WHERE queue=? AND state='waiting'", (row[1],)).fetchone()[0]
        if row[2] == 'matched':
            m = self.db.execute('SELECT server,players FROM matches WHERE id=?', (row[4],)).fetchone()
            out.update(match=row[4], slot=row[5], team=row[6], server=m[0] if m else '',
                       players=[{'slot': p['slot'], 'team': p['team'], 'display': p['display']} for p in json.loads(m[1])] if m else [])
            if row[4] in self.hosted:
                out['managedLockstep'] = True
                entry = self.hosted[row[4]]
                if row[4] in self.recovering:
                    out['state'] = 'waiting'
                elif 'restore' in entry:
                    out['restoreTick'], out['restoreHash'] = entry['restore']
            if row[7]:
                out['ticket'] = row[7]
        return 200, out

    def queue_poll(self, token, rid):
        account = self.player(token)
        self.db.execute("UPDATE match_requests SET polled=? WHERE id=? AND account=? AND state='waiting'", (self.clock(), rid, account))
        self.db.commit()
        self.matchmake()
        return self.request_state(account, rid)

    def queue_cancel(self, token, rid):
        account = self.player(token)
        row = self.db.execute("SELECT party FROM match_requests WHERE id=? AND account=?", (rid, account)).fetchone()
        cur = self.db.execute("UPDATE match_requests SET state='cancelled' WHERE id=? AND account=? AND state='waiting'", (rid, account))
        if cur.rowcount and row and row[0]:   # any member leaving the queue takes the party out of it
            self.db.execute("UPDATE match_requests SET state='cancelled' WHERE party=? AND state='waiting'", (row[0],))
        self.db.commit()
        if not cur.rowcount:
            return self.request_state(account, rid)
        return 200, {'request': rid, 'state': 'cancelled'}

    def my_rating(self, token, qid):
        account = self.player(token)
        if qid not in self.cfg['queues']:
            raise ApiError(404, 'missing', 'no queue %r' % qid)
        value, games = self.rating(qid, account)
        return 200, {'queue': qid, 'rating': round(value), 'games': games}

    @staticmethod
    def pack(sizes, teams, team_size):
        """Seats units (a party or a solo player) on teams, biggest first; None when they do not fit."""
        free = [team_size] * teams
        for size in sorted(sizes, reverse=True):
            best = max(range(teams), key=lambda i: (free[i], -i))
            if free[best] < size:
                return None
            free[best] -= size
        return free

    def running_on(self, control):
        return self.db.execute("SELECT COUNT(*) FROM matches WHERE control=? AND state='running'", (control,)).fetchone()[0]

    # The supervisor keeps only signed relay data, never a client-provided world.
    # GPU-TWIN: exempt — SQLite recovery journal and remote lease coordination.
    def persist_fence(self, mid, until):
        # Record the outer bound BEFORE sending anything that can extend a
        # relay's authority. A lost reply or process crash cannot shorten it.
        with self.db:
            row = self.db.execute("UPDATE online_recovery SET fence_ms=max(fence_ms,?) WHERE match_id=?",
                                  (until + 1000, mid))
            if row.rowcount != 1:
                raise sqlite3.IntegrityError('missing lease journal')

    def persist_checkpoint(self, mid, entry):
        cp = entry.get('checkpoint')
        with self.db:
            self.db.execute("UPDATE online_recovery SET checkpoint=?,captured_ms=? WHERE match_id=?",
                            (json.dumps(cp, separators=(',', ':')) if cp else None,
                             entry.get('captured_ms') if cp else None, mid))

    def resume_journal(self):
        # SQLite is trusted like the account and ticket tables. Never take
        # destination addresses from storage: only current fleet members qualify.
        now = now_ms()
        rows = self.db.execute("""
            SELECT m.id,m.queue,m.compat,m.players,r.allocation,r.game,r.previous_control,
                   r.previous_server,r.region,r.fence_ms,r.deadline_ms,r.checkpoint,r.captured_ms
            FROM matches m LEFT JOIN online_recovery r ON r.match_id=m.id
            WHERE m.state='recovering' OR (m.state='running' AND
                  (r.match_id IS NOT NULL OR m.result='{"lease":true}'))
        """)
        with self.db:
            for mid, qid, compat, seats, raw, game, control, server, region, fence, deadline, data, at in rows:
                try:
                    if not self.fleet or qid not in self.fleet.queues or game != self.cfg['game']:
                        raise ValueError('incompatible queue')
                    if (not data or type(at) is not int or not 0 < at <= now or type(fence) is not int
                            or not 0 < fence <= now + 8000):
                        raise ValueError('missing checkpoint or clock moved backwards')
                    if deadline is None:
                        if now - at > 15000:
                            raise ValueError('stale checkpoint')
                        deadline = now + 60000
                    if type(deadline) is not int or not now < deadline <= now + 60000:
                        raise ValueError('expired recovery')
                    alloc, players, cp = json.loads(raw), json.loads(seats), json.loads(data)
                    queue = self.cfg['queues'][qid]
                    expected = dict(queue['allocate'], matchId=mid, compatKey=compat,
                                    seed=alloc['seed'], players=alloc['players'])
                    if alloc != expected or len(alloc['players']) != queue['teams'] * queue['teamSize']:
                        raise ValueError('allocation changed')
                    humans = [(p['playerId'], p['slot'], p['team']) for p in alloc['players'] if not p.get('bot')]
                    if not humans or humans != [(p['account'], p['slot'], p['team']) for p in players]:
                        raise ValueError('inconsistent roster')
                    entry = dict(queue=qid, allocation=alloc, players=players, lease={}, region=region,
                                 lost=control, old_address=server, fence_ms=fence)
                    self.accept_checkpoint(mid, entry, cp)
                    if ('checkpoint' not in entry or not re.fullmatch('[a-fA-F0-9]+', cp['history'])
                            or len(cp['history']) % 2 or not re.fullmatch('[0-9]{1,20}', cp['hash'])):
                        raise ValueError('invalid checkpoint')
                except (KeyError, TypeError, ValueError, AttributeError, RecursionError):
                    self.db.execute("UPDATE match_requests SET state='expired',ticket=NULL WHERE match=?", (mid,))
                    self.db.execute("UPDATE matches SET state='void',result=NULL WHERE id=?", (mid,))
                    continue
                entry['captured_ms'] = at
                entry['captured'] = time.monotonic() - (now - at)/1000
                self.db.execute("UPDATE matches SET state='recovering',server='',control='' WHERE id=?", (mid,))
                self.db.execute("UPDATE match_requests SET ticket=NULL WHERE match=?", (mid,))
                self.db.execute("UPDATE online_recovery SET deadline_ms=? WHERE match_id=?", (deadline, mid))
                self.hosted[mid] = entry
                self.recovering[mid] = time.monotonic() + (deadline - now)/1000

    def checkpoint_matches(self):
        for mid, entry in list(self.hosted.items()):
            if mid in self.recovering or 'lease' in entry:
                continue
            row = self.db.execute("SELECT control FROM matches WHERE id=? AND state='running'", (mid,)).fetchone()
            if not row:
                self.hosted.pop(mid, None)
                continue
            try:
                cp = control_call(self.control_key, row[0], {'op': 'checkpoint', 'matchId': mid}, timeout=.25)
            except (OSError, ValueError):
                continue
            self.accept_checkpoint(mid, entry, cp)

    @staticmethod
    def accept_checkpoint(mid, entry, cp):
        alloc = entry['allocation']
        if (isinstance(cp, dict) and cp.get('ok') and cp.get('matchId') == mid and cp.get('seed') == alloc['seed']
                and cp.get('compatKey') == alloc['compatKey'] and type(cp.get('tick')) is int
                and 0 < cp['tick'] <= 1000000 and isinstance(cp.get('hash'), str)
                and isinstance(cp.get('history'), str)
                and len(cp.get('history', '')) <= 800000):
            # A repeated or delayed renewal must not rewind the journal, extend
            # freshness, or resurrect an explicitly withdrawn agreement.
            if cp['tick'] <= entry.get('last_agreed_tick', 0):
                return
            entry['last_agreed_tick'] = cp['tick']
            entry['captured'] = time.monotonic()
            entry['captured_ms'] = now_ms()
            entry['checkpoint'] = cp
        elif 'restore' not in entry or not isinstance(cp, dict) or cp.get('error') == 'checkpoint too large':
            entry.pop('checkpoint', None)

    # A renewal may reach the relay even if its answer is lost. Fence the latest
    # deadline ever sent, but only keep sending while a confirmed lease is live.
    def maintain_leases(self):
        for mid, entry in list(self.hosted.items()):
            if 'lease' not in entry or mid in self.recovering:
                continue
            row = self.db.execute("SELECT control FROM matches WHERE id=? AND state='running'", (mid,)).fetchone()
            if not row:
                del self.hosted[mid]
                continue
            lease = entry['lease']
            now = now_ms()
            job = lease.get('job')
            if job and job.done():
                lease.pop('job')
                try:
                    reply = job.result()
                except (OSError, ValueError):
                    reply = {}
                if (reply.get('ok') and reply.get('owner') == lease['owner']
                        and reply.get('until') == str(lease['sent'])):
                    lease['confirmed'] = lease['sent']
                    previous = entry.get('checkpoint', {}).get('tick')
                    self.accept_checkpoint(mid, entry, reply.get('checkpoint', {}))
                    if previous != entry.get('checkpoint', {}).get('tick'):
                        self.persist_checkpoint(mid, entry)
            if now >= lease['sent'] + 1000:
                self.worker_lost(row[0], mid)
            elif (now < lease['confirmed'] and 'job' not in lease
                  and now >= lease.get('next_renew', lease['sent'] - self.lease_ms + self.renew_ms)):
                # A failed RPC may have reached the worker. Never push the fence
                # farther on a blind retry. Retransmit the recorded deadline.
                if not self.fast_recovery or lease['confirmed'] == lease['sent']:
                    self.persist_fence(mid, now + self.lease_ms)
                    lease['sent'] = now + self.lease_ms
                lease['next_renew'] = now + self.renew_ms
                message = dict(op='renew', owner=lease['owner'], until=str(lease['sent']), matchId=mid)
                lease['job'] = self.fleet.renewals.submit(control_call, self.control_key, row[0],
                                                         message, timeout=1, correlate=True)

    def new_lease(self):
        until = now_ms() + self.lease_ms
        return dict(owner=secrets.token_hex(16), sent=until, confirmed=until)

    def allocate_leased(self, endpoint, allocation, lease, **extra):
        request = dict(op='allocate-leased', match=allocation, owner=lease['owner'],
                       until=str(lease['sent']), **extra)
        reply = control_call(self.control_key, endpoint, request, timeout=1.5, correlate=True)
        if (not reply.get('ok') or reply.get('owner') != lease['owner']
                or reply.get('until') != request['until'] or reply.get('matchId') != allocation['matchId']
                or now_ms() >= lease['sent']):
            raise OSError('unconfirmed recovery allocation')
        return reply

    def restore_matches(self):
        for mid, deadline in list(self.recovering.items()):
            entry = self.hosted[mid]
            cp = entry['checkpoint']
            if time.monotonic() >= deadline:
                with self.db:
                    self.db.execute("UPDATE matches SET state='void' WHERE id=? AND state='recovering'", (mid,))
                    self.db.execute("UPDATE match_requests SET state='expired',ticket=NULL WHERE match=?", (mid,))
                del self.recovering[mid], self.hosted[mid]
                continue
            if now_ms() < entry.get('fence_ms', 0):
                continue
            alloc = entry['allocation']
            queue = self.cfg['queues'][entry['queue']]
            pending = entry.get('pending')
            remote = 'lease' in entry
            if remote and pending:
                # Never place another copy after an ambiguous reply until its lease is fenced.
                attempt = entry['attempt']
                now = now_ms()
                if now >= attempt['sent'] + 1000:
                    entry.pop('pending')
                    entry.pop('attempt')
                    pending = None
                elif now < attempt['confirmed'] and now + self.lease_ms > attempt['sent'] and not attempt.get('checked'):
                    # Only the relay holding this particular lease can acknowledge a renewal.
                    self.persist_fence(mid, now + self.lease_ms)
                    attempt['checked'] = True
                    attempt['sent'] = now + self.lease_ms
                    try:
                        reply = control_call(self.control_key, pending['control'],
                                             dict(op='renew', owner=attempt['owner'], matchId=mid,
                                                  until=str(attempt['sent'])), timeout=1, correlate=True)
                    except (OSError, ValueError):
                        continue
                    if (not reply.get('ok') or reply.get('owner') != attempt['owner']
                            or reply.get('until') != str(attempt['sent'])):
                        continue
                    attempt['confirmed'] = attempt['sent']
                    attempt['verified'] = True
                elif not attempt.get('verified') or now >= attempt['confirmed']:
                    continue
            if pending and not remote:
                # A dropped allocation reply may already have reserved the last seat.
                # Resolve that ambiguity through signed status before allocating again.
                port = int(pending['control'].rpartition(':')[2])
                if port not in self.pool.children:
                    entry.pop('pending')
                    continue
                try:
                    status = control_call(self.control_key, pending['control'], {'op': 'status'}, timeout=.25)
                except (OSError, ValueError):
                    continue
                if not any(m.get('matchId') == mid for m in status.get('matches', [])):
                    entry.pop('pending')
                    continue
            if remote and pending:
                targets = [pending]
            elif remote:
                targets = self.fleet.candidates(entry['queue'], [p['account'] for p in entry['players']])
                targets = [n for n in targets if n.get('recovery') and n['control'] != entry['lost']
                           and n['address'] != entry['old_address']]
                if entry.get('region'):
                    targets.sort(key=lambda n: not n.get('region') or n['region'] == entry['region'])
            else:
                targets = [pending] if pending else self.pool.candidates(self, previous=entry.get('lost'))
            for worker in targets:
                endpoint = worker['control']
                try:
                    tickets = self.issue_tickets(queue, mid, alloc['compatKey'], entry['players'], worker['address'])
                    # Pin an ambiguous allocation to one endpoint. A lost reply must not create two matches.
                    if remote:
                        if not pending:
                            entry['pending'] = worker
                            entry['attempt'] = self.new_lease()
                            self.persist_fence(mid, entry['attempt']['sent'])
                            self.allocate_leased(endpoint, alloc, entry['attempt'], checkpoint=cp)
                        elif now_ms() >= entry['attempt']['confirmed']:
                            break
                        self.fleet.allocated(endpoint)
                        entry['lease'] = entry.pop('attempt')
                        entry['region'] = worker.get('region')
                    elif not pending:
                        entry['pending'] = worker
                        reply = control_call(self.control_key, endpoint,
                                             {'op': 'allocate', 'match': alloc, 'checkpoint': cp})
                        if not reply.get('ok'):
                            entry.pop('pending', None)
                            continue
                except (OSError, ValueError, subprocess.SubprocessError, ApiError):
                    if entry.get('pending'):
                        break
                    continue
                with self.db:
                    self.db.execute("UPDATE matches SET state='running',server=?,control=?,created=? WHERE id=?",
                                    (worker['address'], endpoint, self.clock(), mid))
                    if remote:
                        self.db.execute("UPDATE online_recovery SET previous_control=?,previous_server=?,region=?,"
                                        "deadline_ms=NULL WHERE match_id=?",
                                        (endpoint, worker['address'], entry['region'], mid))
                    for account, ticket in tickets.items():
                        self.db.execute("UPDATE match_requests SET ticket=? WHERE match=? AND account=?",
                                        (ticket, mid, account))
                entry['restore'] = cp['tick'], cp['hash']
                entry.pop('pending', None)
                del self.recovering[mid]
                break

    def worker_lost(self, control, leased_mid=None):
        # Reuse request identities, never a lost match or its tickets. A changed party must opt in again.
        t = self.clock()
        with self.db:
            for mid, qid in self.db.execute("SELECT id,queue FROM matches WHERE control=? AND state='running'",
                                             (control,)).fetchall():
                if leased_mid is not None:
                    if mid != leased_mid:
                        continue
                elif not self.cfg['queues'].get(qid, {}).get('managed'):
                    continue
                entry = self.hosted.get(mid)
                max_age = 15 if leased_mid else 5
                if entry and 'checkpoint' in entry and time.monotonic() - entry['captured'] <= max_age:
                    if leased_mid:
                        self.db.execute("UPDATE online_recovery SET deadline_ms=? WHERE match_id=?",
                                        (now_ms()+60000, mid))
                        entry['old_address'] = self.db.execute('SELECT server FROM matches WHERE id=?', (mid,)).fetchone()[0]
                    entry['lost'] = control
                    self.db.execute("UPDATE matches SET state='recovering',server='',control='' WHERE id=?", (mid,))
                    self.db.execute("UPDATE match_requests SET ticket=NULL WHERE match=?", (mid,))
                    self.recovering[mid] = time.monotonic() + 60
                    continue
                self.hosted.pop(mid, None)
                rows = self.db.execute("SELECT rowid,account,party,compat FROM match_requests WHERE match=?", (mid,)).fetchall()
                self.db.execute("UPDATE matches SET state='void',result=? WHERE id=?",
                                (json.dumps({'reason': 'worker_exit'}), mid))
                self.db.execute("UPDATE match_requests SET state='expired',match=NULL,slot=NULL,team=NULL,ticket=NULL WHERE match=?", (mid,))
                for rowid, account, batch, compat in rows:
                    if self.db.execute('SELECT 1 FROM match_requests WHERE account=? AND rowid>?', (account, rowid)).fetchone():
                        continue
                    pid = batch.split('/')[0] if batch else None
                    if self.party_of(account) != pid:
                        continue
                    if pid:
                        members = set(self.db.execute('SELECT account,compat FROM party_members WHERE party=?', (pid,)))
                        if members != {(a, c) for _, a, b, c in rows if b == batch}:
                            continue
                        if self.db.execute("SELECT 1 FROM match_requests WHERE party LIKE ? AND rowid>?",
                                           (pid + '/%', max(i for i, _, b, _ in rows if b == batch))).fetchone():
                            continue
                        self.rooms.pop(pid, None)
                    self.db.execute("UPDATE match_requests SET state='waiting',queued=?,polled=? WHERE rowid=?", (t, t, rowid))

    def matchmake(self):
        if self.fleet:
            self.fleet.poll(self.db)
            self.maintain_leases()
        if self.pool:
            self.pool.maintain(self)
        if self.recovering:
            self.restore_matches()
        t = self.clock()
        for queue in self.cfg['queues'].values():
            # Expire requests whose client stopped polling (30 s) or that waited past the queue timeout.
            self.db.execute("UPDATE match_requests SET state='expired' WHERE queue=? AND state='waiting' AND (polled<? OR queued<?)",
                            (queue['id'], t - 30000, t - queue['queueTimeoutSec'] * 1000))
            # A party whose member dropped out (expired / cancelled) leaves the queue as a whole.
            self.db.execute("UPDATE match_requests SET state='expired' WHERE queue=? AND state='waiting' AND party IS NOT NULL AND party IN "
                            "(SELECT party FROM match_requests WHERE queue=? AND party IS NOT NULL AND state IN ('expired','cancelled'))",
                            (queue['id'], queue['id']))
            rows = self.db.execute("SELECT id,account,compat,queued,party FROM match_requests WHERE queue=? AND state='waiting' "
                                   "ORDER BY queued,id", (queue['id'],)).fetchall()
            units, index = [], {}
            for r in rows:   # a unit is one solo request or every request of one party batch
                key = r[4] or r[0]
                if key not in index:
                    index[key] = len(units)
                    units.append([])
                units[index[key]].append(r)
            need = queue['teams'] * queue['teamSize']
            used = set()

            def strength(unit):
                return sum(self.rating(queue['id'], r[1])[0] for r in unit) / len(unit)

            for ai, anchor in enumerate(units):
                if ai in used:
                    continue
                waited = (t - anchor[0][3]) / 1000.0
                window = queue['ratingRange'] + queue['ratingWidenPerSec'] * waited
                base = strength(anchor)
                chosen = [ai]
                if self.pack([len(anchor)], queue['teams'], queue['teamSize']) is None:
                    continue
                size = len(anchor)
                for oi, other in enumerate(units):
                    if size == need:
                        break
                    if oi in used or oi in chosen or other[0][2] != anchor[0][2]:
                        continue   # same compatibility key only: identical build, protocol, map and numeric mode
                    if abs(strength(other) - base) > window:
                        continue
                    if self.pack([len(units[i]) for i in chosen] + [len(other)], queue['teams'], queue['teamSize']) is None:
                        continue
                    chosen.append(oi)
                    size += len(other)
                if size < need and not (queue['botFillSec'] and waited >= queue['botFillSec']):
                    continue
                if self.start_match(queue, [units[i] for i in chosen]):
                    used.update(chosen)
        self.db.commit()

    def start_match(self, queue, units):
        match_id = str(random.SystemRandom().randrange(1, 1 << 53))
        group = [r for unit in units for r in unit]
        compat = group[0][2]
        rating = {g[1]: self.rating(queue['id'], g[1])[0] for g in group}
        seats = {}
        if all(len(u) == 1 for u in units):
            rated = sorted(group, key=lambda g: -rating[g[1]])
            for i, g in enumerate(rated):   # strongest first, snake order over teams (1,2,2,1,...) like Matchmaker.cpp
                rnd, pos = divmod(i, queue['teams'])
                seats[g[0]] = (pos if rnd % 2 == 0 else queue['teams'] - 1 - pos) + 1
        else:
            # Parties stay together: biggest and strongest units first, each to the weakest team it fits on.
            free, total = [queue['teamSize']] * queue['teams'], [0.0] * queue['teams']
            for unit in sorted(units, key=lambda u: (-len(u), -sum(rating[r[1]] for r in u))):
                team = min((i for i in range(queue['teams']) if free[i] >= len(unit)), key=lambda i: (total[i], i))
                free[team] -= len(unit)
                total[team] += sum(rating[r[1]] for r in unit)
                for r in unit:
                    seats[r[0]] = team + 1
        players, slot = [], 0
        for g in group:
            display = self.db.execute('SELECT display FROM accounts WHERE id=?', (g[1],)).fetchone()[0]
            players.append({'request': g[0], 'account': g[1], 'team': seats[g[0]], 'display': display})
        players.sort(key=lambda p: (p['team'], p['account']))
        for p in players:
            slot += 1
            p['slot'] = slot
        bots = []
        for team in range(1, queue['teams'] + 1):   # bots fill each team up to its size
            for _ in range(queue['teamSize'] - sum(1 for p in players if p['team'] == team)):
                bots.append({'slot': slot + 1 + len(bots), 'team': team, 'bot': True})
        server, control = '', ''
        lease = tickets = None
        remote = 'fleet' in queue
        if remote or queue['managed'] or queue['servers']:
            allocation = dict(queue['allocate'])
            allocation.update(matchId=match_id, compatKey=compat, seed=str(random.SystemRandom().randrange(1, 1 << 53)),
                              players=[{'playerId': p['account'], 'slot': p['slot'], 'team': p['team'], 'name': p['display']} for p in players] + bots)
            targets = self.pool.candidates(self) if queue['managed'] else queue['servers']
            if remote:
                targets = self.fleet.candidates(queue['id'], [p['account'] for p in players])
            for s in targets:
                if not s['control'] or not self.control_key:
                    server = s['address']   # pre-allocated / self-seating server: tickets only
                    break
                # Ticket creation may start a subprocess per player. Prepare
                # the complete batch before starting the short regional lease.
                # Publish nothing until this exact relay confirms allocation.
                if remote and s.get('recovery') and self.fast_recovery:
                    tickets = self.issue_tickets(queue, match_id, compat, players, s['address'])
                try:
                    options = dict(timeout=1.5, correlate=True) if remote else {}
                    if remote and s.get('recovery'):
                        lease = self.new_lease()
                        reply = self.allocate_leased(s['control'], allocation, lease)
                    else:
                        reply = control_call(self.control_key, s['control'], {'op': 'allocate', 'match': allocation}, **options)
                except (OSError, ValueError):
                    if remote:
                        self.fleet.samples.pop(s['control'], None)
                        return False  # ambiguous acknowledgement, do not send this ID to another host
                    continue
                if reply.get('ok'):
                    if remote:
                        if str(reply.get('matchId')) != match_id:
                            return False
                        self.fleet.allocated(s['control'])
                        server, control = s['address'], s['control']
                        break
                    server, control = reply.get('server') or s['address'], s['control']
                    break
            if not server:
                return False   # every battle server is full or down: the group stays queued
        if tickets is None:
            tickets = self.issue_tickets(queue, match_id, compat, players, server)
        if (queue['managed'] or lease) and queue['mode'] == 'lockstep':
            self.hosted[match_id] = dict(allocation=allocation, players=players, queue=queue['id'])
        self.db.execute('INSERT INTO matches(id,queue,compat,server,control,players,created,state) VALUES(?,?,?,?,?,?,?,?)',
                        (match_id, queue['id'], compat, server, control,
                         json.dumps([{k: p[k] for k in ('account', 'slot', 'team', 'display')} for p in players]), self.clock(), 'running'))
        if lease:
            self.hosted[match_id].update(lease=lease, region=s.get('region'))
            self.db.execute("INSERT INTO online_recovery(match_id,allocation,game,previous_control,"
                            "previous_server,region,fence_ms) VALUES(?,?,?,?,?,?,?)",
                            (match_id, json.dumps(allocation), self.cfg['game'], control, server,
                             s.get('region'), lease['sent'] + 1000))
        for p in players:
            self.db.execute("UPDATE match_requests SET state='matched',match=?,slot=?,team=?,ticket=? WHERE id=?",
                            (match_id, p['slot'], p['team'], tickets.get(p['account']), p['request']))
        return True

    def issue_tickets(self, queue, match_id, compat, players, server):
        tickets = {}
        if server:
            if not (self.battle_tool and self.server_key_file):
                raise ApiError(503, 'unavailable', 'tickets need serve --battle-tool aiverse_battle --server-key-file K')
            def issue(p):
                out = subprocess.run([self.battle_tool, 'ticket', '--key-file', self.server_key_file, '--match', match_id,
                                      '--player', p['account'], '--slot', str(p['slot']), '--compat', compat,
                                      '--ttl', str(queue['ticketSeconds']), '--server', server],
                                     capture_output=True, text=True, timeout=10)
                if out.returncode != 0 or not out.stdout.strip():
                    raise ApiError(503, 'unavailable', 'aiverse_battle ticket failed')
                return p['account'], out.stdout.strip()

            # During fast failover only, overlap independent signing subprocesses.
            # Keep database access on the supervisor, outside the pool. Finish
            # the entire batch before allocating the spare or exposing any ticket.
            if self.fast_recovery and match_id in self.recovering and len(players) > 1:
                with ThreadPoolExecutor(max_workers=2) as workers:
                    tickets = dict(workers.map(issue, players))
            else:
                tickets = dict(map(issue, players))
        return tickets

    def apply_result(self, match_id, winner, valid=True):
        """Rates a finished match once (team Elo) and submits the new ratings to the queue's leaderboard."""
        row = self.db.execute('SELECT queue,players,state FROM matches WHERE id=?', (match_id,)).fetchone()
        if not row:
            raise ApiError(404, 'missing', 'no such match')
        if row[2] != 'running':
            return {'match': match_id, 'state': row[2], 'duplicate': True}
        queue = self.cfg['queues'].get(row[0])
        players = json.loads(row[1])
        if not valid or queue is None:
            self.db.execute("UPDATE matches SET state='void',result=? WHERE id=?", (json.dumps({'winner': winner}), match_id))
            self.db.commit()
            return {'match': match_id, 'state': 'void'}
        teams = {p['account']: p['team'] for p in players}
        old = {a: self.rating(queue['id'], a) for a in teams}
        new = elo_teams({a: old[a][0] for a in teams}, teams, winner)
        for a, value in new.items():
            self.db.execute('INSERT INTO ratings VALUES(?,?,?,?) ON CONFLICT(queue,account) DO UPDATE SET value=excluded.value,games=excluded.games',
                            (queue['id'], a, value, old[a][1] + 1))
        result = {'winner': winner, 'ratings': {a: round(v) for a, v in new.items()}}
        self.db.execute("UPDATE matches SET state='rated',result=? WHERE id=?", (json.dumps(result), match_id))
        self.db.commit()
        if queue['board'] and self.meta:
            for a, value in new.items():
                try:
                    self.board_submit(queue['board'], a, round(value), 'match-%s-%s' % (match_id, a))
                except ApiError:
                    pass   # the rating is stored; the board catches up on the player's next rated match
        return dict(result, match=match_id, state='rated')

    def match_result(self, body, token, match_id):
        p = self.principal(token)
        if not p['authority']:
            raise ApiError(403, 'denied', 'match results come from a game server (authority credential)')
        winner = body.get('winner')
        if not isinstance(winner, int) or winner < -1:
            raise ApiError(400, 'invalid', 'winner: the winning team number, -1 for a draw, 0 for no result')
        return 200, self.apply_result(match_id, winner, valid=winner != 0)

    def collect_reports(self):
        """Pulls MatchReports from the battle servers this server allocated on (BattleControl op "reports")."""
        if not self.control_key:
            return
        controls, remote = set(), set()
        for control, queue in self.db.execute("SELECT DISTINCT control,queue FROM matches WHERE state='running' AND control!=''"):
            controls.add(control)
            if self.fleet and queue in self.fleet.queues:
                remote.add(control)
        if self.fleet:
            for control in set(self.fleet.reports)-controls:
                if self.fleet.reports[control].done():
                    del self.fleet.reports[control]
        for control in controls:
            try:
                if control in remote:
                    reply = self.fleet.reports_for(control)
                    if reply is None or not reply.get('ok'):
                        continue
                else:
                    reply = control_call(self.control_key, control, {'op': 'reports'})
            except (OSError, ValueError):
                continue
            for report in reply.get('reports', []) or []:
                mid = str(report.get('matchId', ''))
                if not self.db.execute("SELECT 1 FROM matches WHERE id=? AND state='running' AND control=?", (mid, control)).fetchone():
                    continue
                trusted = (report.get('consensus') or report.get('verified')) and not report.get('desync') and not report.get('aborted')
                winner = int(report.get('result', 0))
                self.apply_result(mid, winner, valid=bool(trusted) and winner != 0)

    def tick(self):
        t = self.clock()
        if t - self.last_tick < 1000:
            # Progress the short leases between the regular matchmaking/report sweeps.
            if self.fast_recovery and self.fleet and self.hosted:
                try:
                    self.maintain_leases()
                    if self.recovering:
                        self.restore_matches()
                except (ApiError, sqlite3.Error):
                    self.db.rollback()
            return
        self.last_tick = t
        try:
            self.matchmake()
            self.collect_reports()
            if self.pool:
                self.checkpoint_matches()
        except (ApiError, sqlite3.Error):
            self.db.rollback()


# ---------------------------------------------------------------------------------------------------------------
# HTTP


def route(online, method, path, body, token):
    url = urlsplit(path)
    parts = [p for p in url.path.split('/') if p]
    query = parse_qs(url.query)
    if method == 'GET' and parts == ['v1', 'health']:
        return 200, {'ok': True, 'game': online.cfg['game'], 'leaderboards': online.meta is not None,
                     'battles': bool(online.battle_tool and online.server_key_file),
                     'parties': bool(online.cfg['partySize']),
                     'voice': bool(online.cfg['voiceRelays'] and online.voice_tool and online.voice_key_file)}
    if method == 'GET' and parts == ['v1', 'config']:
        return 200, public_config(online.cfg)
    if method == 'POST' and parts == ['rpc']:
        return online.rpc(body, token)
    if len(parts) < 2 or parts[0] != 'v1':
        raise ApiError(404, 'missing', 'not found')
    p = parts[1:]
    if method == 'POST' and p == ['auth', 'guest']:
        return online.guest(body, token)
    if method == 'POST' and p == ['auth', 'register']:
        return online.register(body, token)
    if method == 'POST' and p == ['auth', 'login']:
        return online.login(body, token)
    if method == 'POST' and p == ['auth', 'logout']:
        return online.logout(body, token)
    if method == 'GET' and p == ['me']:
        return online.me(token)
    if p == ['saves'] and method == 'GET':
        return online.saves(token)
    if len(p) == 2 and p[0] == 'saves':
        if not SLOT.match(p[1]):
            raise ApiError(400, 'invalid', 'slot: 1..64 of A-Z a-z 0-9 _ . -')
        if method == 'GET':
            return online.save_get(token, p[1])
        if method == 'PUT':
            return online.save_put(body, token, p[1])
        if method == 'DELETE':
            return online.save_delete(token, p[1], query)
    if len(p) == 2 and p[0] == 'leaderboards' and method == 'GET':
        return online.leaderboard(token, p[1], query)
    if len(p) == 3 and p[0] == 'leaderboards' and p[2] == 'scores' and method == 'POST':
        return online.score(body, token, p[1])
    if method == 'GET' and len(p) == 3 and p[:2] == ['match', 'probes']:
        online.player(token)
        if not online.fleet:
            raise ApiError(404, 'missing', 'no fleet')
        return 200, {'nodes': online.fleet.probes(p[2])}
    if method == 'POST' and p == ['match', 'latency']:
        account = online.player(token)
        if not online.fleet:
            raise ApiError(404, 'missing', 'no fleet')
        return 200, online.fleet.record_latency(account, body.get('queue'), body.get('samples'))
    if method == 'POST' and p == ['match', 'queue']:
        return online.queue_join(body, token)
    if len(p) == 3 and p[:2] == ['match', 'requests'] and method == 'GET':
        return online.queue_poll(token, p[2])
    if len(p) == 3 and p[:2] == ['match', 'requests'] and method == 'DELETE':
        return online.queue_cancel(token, p[2])
    if len(p) == 3 and p[0] == 'match' and p[2] == 'result' and method == 'POST':
        return online.match_result(body, token, p[1])
    if p == ['party'] and method == 'GET':
        online.need_parties()
        return online.party_state(online.player(token))
    if p == ['party'] and method == 'POST':
        return online.party_create(body, token)
    if len(p) == 2 and p[0] == 'party' and method == 'POST':
        action = {'listing': online.party_listing, 'browse': online.party_browse, 'enter': online.party_enter,
                  'join': online.party_join, 'ready': online.party_ready, 'leave': online.party_leave,
                  'kick': online.party_kick, 'promote': online.party_promote, 'code': online.party_code,
                  'voice': online.party_voice}.get(p[1])
        if action:
            return action(body, token)
    if len(p) == 2 and p[0] == 'ratings' and method == 'GET':
        return online.my_rating(token, p[1])
    raise ApiError(404, 'missing', 'not found')


def handler(online, public_origin=None):
    class Handler(BaseHTTPRequestHandler):
        server_version = 'aiverse-online/1'

        def send(self, status, body):
            data = json.dumps(body, ensure_ascii=False).encode()
            self.send_response(status)
            self.send_header('Content-Type', 'application/json; charset=utf-8')
            self.send_header('Content-Length', str(len(data)))
            self.send_header('Cache-Control', 'no-store')
            self.send_header('X-Content-Type-Options', 'nosniff')
            self.end_headers()
            self.wfile.write(data)

        def handle_any(self, method):
            origin = self.headers.get('Origin')
            if origin and origin != (public_origin or 'http://' + self.headers.get('Host', '')):
                return self.send(403, {'code': 'origin', 'detail': 'origin'})   # no permissive CORS
            body = {}
            if method in ('POST', 'PUT'):
                try:
                    size = int(self.headers.get('Content-Length', '0'))
                except ValueError:
                    size = -1
                if not 0 <= size <= MAX_BODY:
                    return self.send(413, {'code': 'too_large', 'detail': 'request size'})
                if size:
                    if self.headers.get('Content-Type', '').split(';')[0].strip() != 'application/json':
                        self.send(415, {'code': 'invalid', 'detail': 'expected application/json'})
                        # Closing with unread bytes can reset the connection on Windows
                        # before the client receives the status. Limit both bytes and time
                        # on this single-threaded server, even for an incomplete upload.
                        self.close_connection = True
                        deadline = time.monotonic() + 1.0
                        try:
                            while size:
                                remaining = deadline - time.monotonic()
                                if remaining <= 0:
                                    break
                                self.connection.settimeout(remaining)
                                chunk = self.rfile.read1(min(size, 65536))
                                if not chunk:
                                    break
                                size -= len(chunk)
                        except OSError:
                            pass  # The response was already sent.
                        return
                    try:
                        body = json.loads(self.rfile.read(size))
                    except (ValueError, UnicodeError):
                        return self.send(400, {'code': 'invalid', 'detail': 'invalid JSON'})
                if not isinstance(body, dict):
                    return self.send(400, {'code': 'invalid', 'detail': 'expected a JSON object'})
            auth = self.headers.get('Authorization', '')
            token = auth[7:] if auth.startswith('Bearer ') else ''
            try:
                status, reply = route(online, method, self.path, body, token)
            except ApiError as e:
                if online.db.in_transaction:
                    online.db.rollback()
                status, reply = e.status, dict(e.extra, code=e.code, detail=e.detail)
            except (sqlite3.Error, OSError, subprocess.SubprocessError):
                online.db.rollback()
                status, reply = 503, {'code': 'unavailable', 'detail': 'service unavailable; retry'}
            self.send(status, reply)

        def do_GET(self):  # noqa: N802 (http.server API)
            self.handle_any('GET')

        def do_POST(self):  # noqa: N802
            self.handle_any('POST')

        def do_PUT(self):  # noqa: N802
            self.handle_any('PUT')

        def do_DELETE(self):  # noqa: N802
            self.handle_any('DELETE')

        def log_message(self, fmt, *args):
            pass   # never log request bodies, tokens or tickets
    return Handler


class OnlineHTTPServer(HTTPServer):
    online = None

    def service_actions(self):
        if self.online:
            self.online.tick()   # matchmaking widening, bot fill and battle reports between requests


def read_key(path):
    text = Path(path).read_text().strip()
    key = bytes.fromhex(text)
    if len(key) != 32:
        raise ValueError('%s: expected 64 hex digits (aiverse_battle keygen)' % path)
    return key


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--db', type=Path, required=True)
    sub = p.add_subparsers(dest='command', required=True)
    init = sub.add_parser('init', help='create or migrate the database and check a config')
    init.add_argument('--config', type=Path)
    auth = sub.add_parser('authority', help='issue a trusted server credential (battle/game servers, tools); never ship it to players')
    auth.add_argument('name')
    auth.add_argument('--days', type=int, default=30)
    revoke = sub.add_parser('revoke', help='revoke every session of an account or server credential')
    revoke.add_argument('account')
    serve = sub.add_parser('serve')
    serve.add_argument('--config', type=Path, required=True)
    serve.add_argument('--port', type=int, default=8780)
    serve.add_argument('--public-origin', help='exact browser origin behind a TLS proxy, e.g. https://game.example')
    serve.add_argument('--meta-binary', type=Path, help='aiverse_meta_service (leaderboards and /rpc)')
    serve.add_argument('--meta-config', type=Path, help='meta service definition (service.json / service.generated.json)')
    serve.add_argument('--worker-binary', type=Path, help='local aiverse_server for managed queues')
    serve.add_argument('--worker-count', type=int, default=2)
    serve.add_argument('--worker-port', type=int, default=28000, help='first UDP port, paired with TCP port +1')
    serve.add_argument('--worker-capacity', type=int, default=4)
    serve.add_argument('--worker-idle', type=int, default=60, help='idle lifetime in seconds')
    serve.add_argument('--fast-recovery', action='store_true',
                       help='short leases for low-latency recovery fleets with synchronized clocks')
    serve.add_argument('--battle-tool', type=Path, help='aiverse_battle (match tickets)')
    serve.add_argument('--server-key-file', type=Path, help='key shared with the battle servers (aiverse_battle keygen)')
    serve.add_argument('--control-key-file', type=Path, help='battle servers\' control key')
    serve.add_argument('--voice-tool', type=Path, help='aiverse_voicerelay (party voice tickets)')
    serve.add_argument('--voice-key-file', type=Path, help='key shared with the voice relays (aiverse_voicerelay keygen)')
    args = p.parse_args()
    db = database(args.db)
    if args.command == 'init':
        if args.config:
            parse_config(json.loads(args.config.read_text(encoding='utf-8')))
        print('online database ready (schema %d)' % SCHEMA)
    elif args.command == 'authority':
        if not ID.match(args.name) or not 1 <= args.days <= 365:
            p.error('name: 1..64 of A-Z a-z 0-9 _ . : -; days 1..365')
        token = secrets.token_urlsafe(32)
        db.execute('INSERT INTO sessions VALUES(?,?,?,?)', (token_hash(token), 'server:' + args.name, 1, int(time.time()) + args.days * 86400))
        db.commit()
        print(token)
    elif args.command == 'revoke':
        db.execute('DELETE FROM sessions WHERE player=?', (args.account,))
        db.commit()
    else:
        cfg = parse_config(json.loads(args.config.read_text(encoding='utf-8')))
        meta = None
        if args.meta_binary:
            if not args.meta_config:
                p.error('--meta-binary needs --meta-config')
            meta = meta_server.Host(db, args.meta_binary.resolve(), args.meta_config.resolve())
        pool = None
        if any(q['managed'] for q in cfg['queues'].values()):
            if not (args.worker_binary and args.server_key_file and args.control_key_file and args.battle_tool):
                p.error('managed queues require --worker-binary, --battle-tool, --server-key-file and --control-key-file')
            if not 1 <= args.worker_count <= 16:
                p.error('--worker-count must be 1..16')
            read_key(args.server_key_file)
            ports = [(args.worker_port + 2*i, args.worker_port + 2*i + 1) for i in range(args.worker_count)]
            pool = BattlePool(args.worker_binary, args.server_key_file, args.control_key_file, ports,
                              args.worker_capacity, args.worker_idle)
        online = Online(db, cfg, meta, args.battle_tool and args.battle_tool.resolve(), args.server_key_file,
                        read_key(args.control_key_file) if args.control_key_file else None,
                        voice_tool=args.voice_tool and args.voice_tool.resolve(), voice_key_file=args.voice_key_file, pool=pool, fleet_path=args.config,
                        fast_recovery=args.fast_recovery)
        server = OnlineHTTPServer(('127.0.0.1', args.port), handler(online, args.public_origin))
        server.online = online
        print('Online backend: http://127.0.0.1:%d' % server.server_port, flush=True)
        def shutdown(*_):
            raise SystemExit(0)

        if pool or online.fleet:
            signal.signal(signal.SIGTERM, shutdown)
        try:
            server.serve_forever(poll_interval=0.05 if args.fast_recovery else 0.25)
        finally:
            server.server_close()
            if online.fleet:
                online.fleet.close()
            if pool:
                pool.close(online)


if __name__ == '__main__':
    main()
