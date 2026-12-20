"""One operator-configured battle slot. Expose the loopback control port via a private tunnel."""
import argparse
import hashlib
import hmac
import json
import os
from pathlib import Path
import signal
import socketserver
import subprocess
import time

from server import BattlePool, MAX_BODY, control_call, now_ms, read_key, fleet_nodes


# GPU-TWIN: exempt — process supervision, signed control I/O and operator telemetry.
# SIMD: exempt — bounded network and process lifecycle control.
class Slot:
    def __init__(self, pool, public, local):
        self.pool, self.public, self.local = pool, public, local
        self.udp, self.port = pool.ports[0]
        self.paused = False
        self.idle_since = None
        self.retry_at = 0
        self.metrics = {}
        self.sample_after = 0
        self.saved = []

    def live(self):
        child = self.pool.children.get(self.port)
        if child is not None and child.poll() is not None:
            self.pool.stop(self.port)
            self.retry_at = time.monotonic() + 2
            child = None
        return child

    def rpc(self, op, **extra):
        return control_call(self.pool.key, self.pool.address(self.port),
                            dict(op=op, **extra), timeout=.6, correlate=True)

    def start(self):
        if self.paused or time.monotonic() < self.retry_at:
            raise ValueError('worker unavailable')
        if not self.live():
            self.pool.launch(self.udp, self.port, public=self.public, loopback=self.local)
            self.idle_since = time.monotonic()
            self.sample_after = 0
        deadline = time.monotonic() + 1
        while self.live():
            try:
                if self.rpc('status').get('ok'):
                    return
            except OSError:
                pass
            if time.monotonic() >= deadline:
                break
            time.sleep(.025)
        raise ValueError('worker starting')

    def measure(self, proc):
        if time.monotonic() >= self.sample_after:
            self.sample_after = time.monotonic()+2
            self.metrics = {}
            try:
                fields = subprocess.check_output(
                    ['ps', '-p', str(proc.pid), '-o', 'pcpu=,rss='], text=True, timeout=.4,
                    stderr=subprocess.DEVNULL, env=dict(os.environ, LC_ALL='C')).split()
                cpu, rss = fields
                self.metrics = dict(cpuTenths=round(float(cpu)*10), rssKiB=int(rss))
            except (OSError, ValueError, subprocess.SubprocessError):
                pass
        return self.metrics

    def status(self):
        child = self.live()
        if not child:
            return dict(ok=True, worker='paused' if self.paused else 'idle', running=0,
                        capacity=self.pool.capacity, clients=0, matches=[])
        result = self.rpc('status')
        if result.get('ok'):
            result.update(self.measure(child), worker='draining' if self.paused else 'running')
        return result

    def maintain(self):
        if not self.live():
            return
        try:
            state = self.rpc('status')
            if not state.get('ok') or state.get('running') != 0 or state.get('clients') != 0:
                self.idle_since = None
                return
            now = time.monotonic()
            if self.idle_since is None:
                self.idle_since = now
            if self.paused or now-self.idle_since >= self.pool.idle:
                # A completed match may still have an unread final report.
                if not self.saved:
                    pending = self.rpc('reports')
                    if not pending.get('ok'):
                        return
                    self.saved = pending.get('reports', [])
                elif state.get('matches'):
                    return
                self.pool.stop(self.port)
        except (OSError, ValueError):
            self.idle_since = None

    def dispatch(self, req):
        op = req['op']
        if op == 'worker-stop':
            self.paused = True
            self.maintain()
        elif op == 'worker-start':
            self.paused = False
            self.start()
        elif op == 'worker-auto':
            self.paused = False
        elif op in ('allocate', 'allocate-leased'):
            if not isinstance(req.get('match'), dict):
                raise ValueError('missing allocation')
            self.start()
            self.idle_since = None
            fields = {k: req[k] for k in ('match', 'owner', 'until', 'checkpoint') if k in req}
            return self.rpc(op, **fields)
        elif op == 'renew' and self.live():
            return self.rpc(op, matchId=req.get('matchId'), owner=req.get('owner'), until=req.get('until'))
        elif op == 'reports':
            if self.saved:
                result, self.saved = self.saved, []
                return dict(ok=True, reports=result)
            return self.rpc(op) if self.live() else dict(ok=True, reports=[])
        elif op == 'release' and self.live():
            return self.rpc(op, matchId=req.get('matchId'))
        elif op != 'status':
            raise ValueError('unsupported operation')
        return self.status()


class Handler(socketserver.StreamRequestHandler):
    timeout = 2

    def handle(self):
        line = self.rfile.readline(MAX_BODY+1)
        if len(line) > MAX_BODY or not line.endswith(b'\n'):
            return
        signature, _, raw = line[:-1].partition(b' ')
        key = self.server.key
        if not hmac.compare_digest(signature, hashlib.blake2b(raw, key=key, digest_size=32).hexdigest().encode()):
            return
        try:
            req = json.loads(raw)
            if not isinstance(req, dict) or 'ok' in req or not isinstance(req.get('op'), str):
                return
            nonce = req.get('nonce')
            now = now_ms()
            if not isinstance(nonce, str) or not 1 <= len(nonce) <= 64 or abs(int(req['ts'])-now) > 30000:
                return
            seen = self.server.seen
            if nonce in seen:
                return
            if len(seen) >= 4096:
                self.server.seen = seen = {n: expiry for n, expiry in seen.items() if expiry >= now}
                if len(seen) >= 4096:
                    return
            seen[nonce] = int(req['ts'])+30000
        except (KeyError, TypeError, ValueError, RecursionError, OverflowError):
            return
        try:
            result = self.server.slot.dispatch(req)
        except (ValueError, OSError, subprocess.SubprocessError):
            result = dict(ok=False, error='worker unavailable or request refused')
        result.update(op=req['op'], nonce=nonce, ts=str(now_ms()))
        body = json.dumps(result, separators=(',', ':')).encode()
        mac = hashlib.blake2b(body, key=key, digest_size=32).hexdigest()
        self.wfile.write(mac.encode()+b' '+body+b'\n')


class Agent(socketserver.TCPServer):
    allow_reuse_address = True

    def service_actions(self):
        if time.monotonic() >= self.next_check:
            self.next_check = time.monotonic()+1
            self.slot.maintain()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--control-key-file', type=Path, required=True)
    parser.add_argument('--port', type=int, required=True)
    parser.add_argument('--command', choices=['status','worker-start','worker-stop','worker-auto'])
    parser.add_argument('--worker-binary', type=Path)
    parser.add_argument('--server-key-file', type=Path)
    parser.add_argument('--worker-key-file', type=Path)
    parser.add_argument('--worker-port', type=int)
    parser.add_argument('--battle-port', type=int)
    parser.add_argument('--public-address')
    parser.add_argument('--loopback', action='store_true')
    parser.add_argument('--capacity', type=int, default=4)
    parser.add_argument('--idle', type=int, default=60)
    args = parser.parse_args()
    key = read_key(args.control_key_file)
    if not 1024 <= args.port <= 65535:
        parser.error('expected an unprivileged control port')
    if args.command:
        result = control_call(key, BattlePool.address(args.port), {'op':args.command}, correlate=True)
        print(json.dumps({k:v for k,v in result.items() if k not in ('matches','nonce')}))
        return 0 if result.get('ok') else 1
    if not all((args.worker_binary,args.worker_key_file,args.server_key_file,args.worker_port,
                args.battle_port,args.public_address)) or args.port in (args.worker_port,args.battle_port):
        parser.error('supply worker binary, worker and game keys, public address and distinct ports')
    fleet_nodes([dict(id='agent', address=args.public_address, control=BattlePool.address(args.port))])
    pool = BattlePool(args.worker_binary,args.server_key_file,args.worker_key_file,
                      [(args.battle_port,args.worker_port)],args.capacity,args.idle)
    if len({key,pool.key,read_key(args.server_key_file)}) != 3:
        parser.error('provide separate controller, worker and ticket keys')
    def shutdown(*_):
        raise SystemExit(0)
    signal.signal(signal.SIGTERM, shutdown)
    with Agent(('127.0.0.1',args.port),Handler) as host:
        host.slot = Slot(pool,args.public_address,args.loopback)
        host.next_check = 0
        host.seen, host.key = {}, key
        try:
            host.serve_forever(poll_interval=.2)
        finally:
            pool.close()


if __name__ == '__main__':
    raise SystemExit(main())
