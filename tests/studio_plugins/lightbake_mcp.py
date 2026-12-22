"""Exercise first bake and recovery of a missing UV directory via macOS Studio MCP."""
from pathlib import Path
import tempfile, os, time, subprocess, json, shutil, socket, select
from contextlib import ExitStack
import argparse

def main(build):
    exe = build / 'apps/studio-native/AiverseStudioHTML5.app/Contents/MacOS/AiverseStudioHTML5'
    mcp = build / 'aiversemcp'
    assert exe.is_file() and mcp.is_file()

    def stop(p):
        if p.poll() is None:
            p.terminate()
            try:
                p.wait(10)
            except subprocess.TimeoutExpired:
                p.kill()
                p.wait()
    with tempfile.TemporaryDirectory() as tmp, ExitStack() as stack:
        root = Path(tmp)
        link = root / 'link'
        home = root / 'profile'
        home.mkdir()
        engine = Path(__file__).resolve().parents[2]
        project = root / 'game'
        shutil.copytree(engine / 'examples/genres/rts/tower-defense', project)
        path = project / 'maps/start.json'
        doc = json.loads(path.read_text())
        doc['lights'] = [dict(pos=[4, 5], radius=7, intensity=4, height=2, bake='mixed')]
        path.write_text(json.dumps(doc))
        env = dict(os.environ, HOME=str(home), CFFIXED_USER_HOME=str(home), AIVERSE_AGENT_LINK_DIR=str(link), AIVERSE_NO_FOCUS='1', AIVERSE_PACKAGES_OFFLINE='1', AIVERSE_STUDIO_PLUGIN_HOME=str(root / 'plugins'))
        for name in ('AIVERSE_STUDIO_TRUST_FILE', 'AIVERSE_STUDIO_PLUGIN_CATALOG'):
            env.pop(name, None)
        with socket.socket() as s:
            s.bind(('127.0.0.1', 0))
            port = str(s.getsockname()[1])
        log = stack.enter_context((root / 'studio.log').open('w'))
        host = subprocess.Popen([exe, '--no-focus', '--listen', port, '--project', project], env=env, cwd=root, stdout=log, stderr=log)
        stack.callback(stop, host)
        deadline = time.monotonic() + 120
        while not (link / (port + '.token')).is_file():
            assert host.poll() is None and time.monotonic() < deadline, 'host not ready'
            time.sleep(0.25)
        rpc = subprocess.Popen([mcp, '--engine', engine, '--no-editor', '--port', port], cwd=root, env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=log)
        stack.callback(stop, rpc)
        seq = 0

        def request(method, **params):
            nonlocal seq
            seq += 1
            rpc.stdin.write((json.dumps(dict(id=seq, jsonrpc='2.0', method=method, params=params)) + '\n').encode())
            rpc.stdin.flush()
            assert select.select([rpc.stdout], [], [], 60)[0], method
            r = json.loads(rpc.stdout.readline())
            assert r.get('id') == seq and 'result' in r, method
            return r['result']

        def call(name, **args):
            r = request('tools/call', name=name, arguments=args)
            if r.get('isError'):
                raise RuntimeError(name + ' failed')
            return json.loads(r['content'][0]['text'])
        request('initialize', protocolVersion='2025-06-18', capabilities={}, clientInfo={'name': 'bake-qa', 'version': '1'})
        names = {t['name'] for t in request('tools/list')['tools']}
        inventory = json.dumps(call('mcp_registry'))
        for op in ('lightbake_get', 'lightbake_set', 'lightbake_bake', 'lightbake_status'):
            assert op in names and op in inventory, op
        print('registry PASS', flush=True)
        time.sleep(3)
        initial = call('lightbake_get')
        assert not initial['bake']['exists']
        mode = 'indirect' if initial['settings']['mode'] != 'indirect' else 'shadowmask'
        updated = call('lightbake_set', mode=mode, quality='preview')
        assert call('lightbake_get')['settings']['mode'] == mode
        call('undo')
        assert call('lightbake_get')['settings'] == initial['settings']
        call('redo')
        assert call('lightbake_get')['settings'] == updated['settings']
        call('map_save')
        print('settings and history PASS', flush=True)
        assert not list(project.rglob('*.lmuv'))

        def bake(**options):
            assert call('lightbake_bake', **options)['started']
            end = time.monotonic() + 160
            while time.monotonic() < end:
                status = call('lightbake_status')
                if status['state'] == 'idle':
                    assert not status['failed'], 'bake failed'
                    return status
                time.sleep(0.25)
            raise TimeoutError('bake did not finish')

        status = bake(force=True)
        baked = call('lightbake_get')['bake']
        assert baked['exists'] and baked['hash'] == status['bake']['hash'] and (baked['mode'] == mode)
        sidecars = list(project.rglob('house.lmuv'))
        assert sidecars and sidecars[0].stat().st_size > 0
        before = sidecars[0].read_bytes()
        sidecars[0].parent.rename(root / 'saved-uv-folder')
        bake()
        assert sidecars[0].read_bytes() == before
        print('PASS restored missing UV directory', flush=True)
        call('open_game', game=str(project))
        after = call('lightbake_get')
        assert after['settings'] == updated['settings'] and baked['hash'] == after['bake']['hash']
        print('PASS linked Studio preview bake, status, saved hash, reopen', mode)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    main(parser.parse_args().build.resolve())
