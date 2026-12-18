"""MCP tools that the removed ImGui editor served, now hosted by HTML5 Studio (studio/imgui-editor-removal).

Runs a disposable copy of a catalog template in a real Studio with a linked stdio aiversemcp and calls every
ported tool: device_list, device_set, play_units, play_command, region_ownership_diagnostics, the four
graph_*_owner_* hooks (through graph_live_snapshot / graph_live_watch / graph_live_profile / graph_gpu_profile),
view_lighting, fx_preview, material_preview, shader_graph_preview, shader_graph_preview_status and
animation_assets_open. Without --studio it checks the standalone refusal only.

    python3 tests/studio_plugins/editor_tool_ports.py --mcp $BUILD/aiversemcp --template $TEMPLATES/skirmish \
        [--studio $BUILD/apps/studio-native/AiverseStudio] [--frames $OUT]

Linux needs a display (Xvfb) and a Vulkan driver (Mesa lavapipe works). The test uses widget-level panel
actions through editor_ui, never physical keyboard or pointer input.
"""
import argparse
import base64
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from contextlib import ExitStack

LINKED = ('play_units', 'play_command', 'region_ownership_diagnostics', 'device_set', 'animation_assets_open',
          'fx_preview', 'material_preview', 'shader_graph_preview', 'shader_graph_preview_status', 'view_lighting')
OWNERS = ('graph_live_owner_snapshot', 'graph_live_owner_watch', 'graph_live_owner_profile', 'graph_gpu_owner_profile')


def stop(process):
    if process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=8)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


def until(check, label, timeout=90):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        result = check()
        if result:
            return result
        time.sleep(.35)
    raise RuntimeError('Timed out waiting for ' + label)


class Mcp:
    def __init__(self, process):
        self.process, self.seq = process, 0

    def request(self, method, **params):
        self.seq += 1
        self.process.stdin.write((json.dumps(dict(id=self.seq, jsonrpc='2.0', method=method, params=params)) + '\n').encode())
        self.process.stdin.flush()
        line = self.process.stdout.readline()
        if not line:
            raise RuntimeError('aiversemcp closed the session during ' + method)
        reply = json.loads(line)
        assert reply.get('id') == self.seq and 'result' in reply, method
        return reply['result']

    def raw(self, tool, **arguments):
        return self.request('tools/call', name=tool, arguments=arguments)

    def call(self, tool, **arguments):
        reply = self.raw(tool, **arguments)
        text = reply['content'][0].get('text', '')
        if reply.get('isError'):
            raise RuntimeError(tool + ': ' + text)
        return json.loads(text)

    def refused(self, tool, needle, **arguments):
        reply = self.raw(tool, **arguments)
        text = ' '.join(item.get('text', '') for item in reply.get('content', []))
        assert reply.get('isError') and needle in text, (tool, text[:300])
        return text


def start_mcp(binary, engine, port=None, game=None, env=None, log=subprocess.DEVNULL):
    cmd = [str(binary), '--engine', str(engine), '--no-editor']
    if port:
        cmd += ['--port', port]
    if game:
        cmd += ['--game', str(game)]
    process = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=log, env=env)
    mcp = Mcp(process)
    info = mcp.request('initialize', protocolVersion='2024-11-05', capabilities={},
                       clientInfo={'name': 'editor-tool-ports', 'version': '1'})
    assert info['serverInfo']['apiVersion'] == '5.0'
    return process, mcp


def standalone(args, project, engine, log):
    process, mcp = start_mcp(args.mcp, engine, game=project, log=log)
    try:
        tools = {t['name']: t for t in mcp.call('mcp_registry')['tools']}
        for name in LINKED:
            assert tools[name]['studioLinkOnly'], name
            mcp.refused(name, 'Requires an authenticated HTML5 Studio agent link')
        for name in OWNERS:
            assert name not in tools, name   # owner hooks exist only while a live host serves them
        assert not tools['device_list']['studioLinkOnly']
        phones = mcp.call('device_list', filter='iphone')['devices']
        assert phones and all('iphone' in (d['id'] + d['name'] + d['group']).lower() for d in phones)
        assert {'safePortrait', 'safeLandscape', 'cutout', 'touch', 'gpuTier', 'points', 'pixels'} <= set(phones[0])
        print(f'PASS standalone: {len(LINKED)} Studio tools refuse, device_list lists {len(phones)} iPhone presets', flush=True)
        # Prepare authored content for the panel tools (format 5, a material and a shader graph).
        migrated = mcp.call('project_migrate', dryRun=False)
        assert 'error' not in migrated, migrated
        mcp.call('material_set', name='port_steel', material={'color': [0.5, 0.6, 0.7], 'metallic': 0.8, 'roughness': 0.35})
        mcp.call('shader_graph_create', name='port_tint', domain='material')
        effects = [e['name'] for e in mcp.call('fx_list')['effects']]
        assert effects, 'the template has no particle effects'
        return effects[0], phones[0]['id']
    finally:
        stop(process)


def linked(args, project, engine, effect, phone, work, log, stack):
    home = work / 'profile'
    home.mkdir()
    link = work / 'link'
    env = dict(os.environ, HOME=str(home), XDG_CONFIG_HOME=str(home / 'config'), XDG_CACHE_HOME=str(home / 'cache'),
               XDG_DATA_HOME=str(home / 'data'), AIVERSE_PACKAGES_OFFLINE='1', AIVERSE_AGENT_LINK_DIR=str(link),
               AIVERSE_STUDIO_PLUGIN_HOME=str(work / 'plugins'), AIVERSE_NO_FOCUS='1', AIVERSE_AUDIO='off')
    with socket.socket() as sock:
        sock.bind(('127.0.0.1', 0))
        port = str(sock.getsockname()[1])
    host = subprocess.Popen([str(args.studio), '--no-focus', '--listen', port, '--project', str(project)],
                            env=env, cwd=work, stdout=log, stderr=log)
    stack.callback(stop, host)

    def listening():
        if host.poll() is not None:
            raise RuntimeError('Studio stopped before listening')
        return (link / (port + '.token')).is_file()
    until(listening, 'Studio', 240)
    process, mcp = start_mcp(args.mcp, engine, port=port, env=env, log=log)
    stack.callback(stop, process)
    tools = {t['name']: t for t in mcp.request('tools/list')['tools']}
    registry = {t['name']: t for t in mcp.call('mcp_registry')['tools']}
    # tools/list is the local registry (LINKED appear link-only there); the owner hooks are internal to the
    # live host and reached through graph_live_snapshot / _watch / _profile / graph_gpu_profile.
    for name in LINKED:
        assert name in tools, ('tools/list', name)
    for name in LINKED + OWNERS:
        assert registry[name]['guiOnly'] and not registry[name].get('studioLinkOnly'), name
    print(f'PASS linked registry: {len(LINKED) + len(OWNERS)} ported tools listed and served by Studio (guiOnly, not link-refused)', flush=True)
    until(lambda: _windows(mcp), 'Studio layout')

    def frame(name):
        if not args.frames:
            return
        time.sleep(.8)
        reply = mcp.raw('view_screenshot', window='all')
        assert reply['content'][0]['type'] == 'image', 'Studio capture failed'
        args.frames.mkdir(parents=True, exist_ok=True)
        (args.frames / (name + '.png')).write_bytes(base64.b64decode(reply['content'][0]['data']))

    def ui(reply, label, timeout=60):
        request = reply['request']

        def done():
            state = mcp.call('editor_ui_state')
            return state if state.get('request') == request and state.get('done') else None
        state = until(done, label, timeout)
        assert state.get('ok'), (label, state.get('error'))
        return state

    # Panel tools (editor_ui actions performed by the panels themselves).
    state = ui(mcp.call('animation_assets_open'), 'Animation Assets')
    assert state['panel'] == 'anim_assets' and 'panel' in state['applied']
    print('PASS animation_assets_open -> anim_assets', flush=True)
    state = ui(mcp.call('fx_preview', effect=effect, loop=True, speed=0.5, quality='high'), 'fx_preview')
    assert state['action'] == 'fx_preview' and state['state'] == {'effect': effect, 'previewing': True}, state
    frame('fx_preview')
    mcp.refused('fx_preview', 'ImGui editor option', effect=effect, freeze=True)
    mcp.refused('fx_preview', 'not found', effect='no_such_effect')
    state = ui(mcp.call('fx_preview', stop=True), 'fx_preview stop')
    assert state['state']['previewing'] is False
    print(f'PASS fx_preview plays {effect} in Effects, refuses legacy options and unknown effects, stops', flush=True)
    state = ui(mcp.call('material_preview', material='port_steel'), 'material_preview')
    assert state['state'] == {'material': 'port_steel', 'previewing': True}, state
    frame('material_preview')
    mcp.refused('material_preview', 'unknown material', material='no_such_material')
    print('PASS material_preview shows port_steel in Materials and refuses an unknown material', flush=True)
    state = ui(mcp.call('shader_graph_preview', name='port_tint'), 'shader_graph_preview')
    assert state['state']['name'] == 'port_tint' and state['state']['previewing'], state
    status = until(lambda: (lambda s: s if s['ready'] else None)(mcp.call('shader_graph_preview_status')),
                   'shader preview status', 60)
    assert status['previewGraph'] and status['panel']['action'] == 'shader_graph_preview', status
    frame('shader_graph_preview')
    mcp.refused('shader_graph_preview', 'name', name='')
    print('PASS shader_graph_preview opens port_tint; status reports the native preview ready', flush=True)
    state = ui(mcp.call('view_lighting', time=0.2, clouds=0.4, storm=0.1), 'view_lighting')
    assert state['state'] == {'preview': True, 'time': 0.2, 'clouds': 0.4, 'storm': 0.1}, state
    frame('view_lighting')
    mcp.refused('view_lighting', 'between 0 and 1', time=2)
    state = ui(mcp.call('view_lighting', off=True), 'view_lighting off')
    assert state['state'] == {'preview': False}
    print('PASS view_lighting previews weather in Lighting and turns off', flush=True)

    # Game window tools.
    framed = mcp.call('device_set', device=phone, orientation='portrait', safeArea=True)
    assert framed['device']['id'] == phone and not framed['device']['landscape'] and framed['device']['safeArea']
    kept = mcp.call('device_set', orientation='landscape')
    assert kept['device']['id'] == phone and kept['device']['landscape'] and kept['device']['safeArea']
    mcp.refused('device_set', 'unknown device', device='no_such_phone')
    print(f'PASS device_set frames the Game window as {phone} and keeps omitted keys', flush=True)
    assert not mcp.call('region_ownership_diagnostics')['available']
    mcp.refused('play_units', 'no play-test running')
    mcp.call('device_set', device='none')
    mcp.call('play_start', human=1)
    until(lambda: mcp.call('play_status').get('playing'), 'match', 240)
    units = until(lambda: (lambda r: r if r['units'] else None)(mcp.call('play_units')), 'live units', 60)
    own = [u for u in units['units'] if u.get('owner') == 1] or units['units']
    filtered = mcp.call('play_units', owner=own[0]['owner'], type=own[0]['type'], limit=3)
    assert filtered['units'] and all(u['type'] == own[0]['type'] for u in filtered['units']) and len(filtered['units']) <= 3
    mcp.refused('play_units', 'unknown type', type='no_such_type')
    ordered = mcp.call('play_command', command='stop', units=[own[0]['id']])
    assert ordered['ok'] and ordered['units'] == 1 and ordered['player'] >= 1, ordered
    print(f"PASS play_units lists {units['total']} live objects; play_command issued stop at tick {ordered['tick']}", flush=True)
    regions = mcp.call('region_ownership_diagnostics')
    assert 'available' in regions and regions.get('epoch'), regions
    snapshot = mcp.call('graph_live_snapshot', domain='spectrafx')
    assert snapshot['available'] and snapshot['scope'] == 'studio-game-particle-system', snapshot
    entity = str(own[0]['id'])
    animated = mcp.call('graph_live_snapshot', domain='motionweave', entity=entity)
    assert 'available' in animated and animated['domain'] == 'motionweave', animated
    profile = mcp.call('graph_live_profile', action='read', entity=entity)
    assert isinstance(profile, dict)
    assert mcp.call('graph_live_watch', action='status')['running'] is False
    capture = mcp.call('graph_gpu_profile', action='start')
    time.sleep(1.5)
    report = mcp.call('graph_gpu_profile', action='read')
    mcp.call('graph_gpu_profile', action='stop')
    assert capture.get('scope') == 'studio-game-window' and isinstance(report, dict), (capture, report)
    print('PASS graph owners: spectrafx snapshot, motionweave snapshot/profile, watch status, GPU scope capture '
          f"(samples={len(report.get('samples', []))})", flush=True)
    frame('play')
    mcp.call('play_stop')
    until(lambda: not mcp.call('play_status').get('playing', False), 'stop')
    mcp.refused('play_command', 'no play-test running', command='stop', units=[own[0]['id']])
    print('PASS play_command refuses after play_stop', flush=True)


def _windows(mcp):
    try:
        return mcp.call('editor_windows')['windows']
    except RuntimeError:
        return None


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--mcp', type=Path, required=True)
    parser.add_argument('--template', type=Path, required=True, help='Catalog template with maps and fx (skirmish)')
    parser.add_argument('--studio', type=Path)
    parser.add_argument('--frames', type=Path, help='Store view_screenshot captures here')
    parser.add_argument('--log', type=Path)
    args = parser.parse_args()
    engine = Path(__file__).resolve().parents[2]
    with tempfile.TemporaryDirectory(prefix='aiverse-tool-ports-') as tmp, ExitStack() as stack:
        work = Path(tmp)
        log = stack.enter_context(open(args.log, 'wb')) if args.log else subprocess.DEVNULL
        project = work / 'project'
        shutil.copytree(args.template, project, ignore=shutil.ignore_patterns('.git', '.aiverse-cache', 'Builds', 'build'))
        effect, phone = standalone(args, project, engine, log)
        if args.studio:
            linked(args, project, engine, effect, phone, work, log, stack)
    print('PASS editor tool ports', flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
