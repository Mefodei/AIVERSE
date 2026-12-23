"""Isolated Studio 5.0 acceptance with real stdio MCP. Use --studio for the native WebView run."""
import argparse
import base64
import errno
import hashlib
import json
import os
import re
from pathlib import Path
import shutil
import socket
import sys
import subprocess
import tempfile
import time
from contextlib import ExitStack

ROOT = Path(__file__).resolve().parents[2]

# Only loaded by the temporary profile. Use the actual Studio controls, with
# no synthetic device input for the migration dialog, SpectraFX or Game.
WIDGETS = """
  const q = s => document.querySelector(s);
  if (args.action === 'inspect') q('.tour__close')?.click();
  if (args.action === 'fx') {
    const button = [...document.querySelectorAll('.spectra-di__actions button')]
      .find(b => b.textContent.trim() === 'Starter FX');
    const stage = q('.spectra-native__stage .spectra-native__surface');
    if (args.command === 'create' && button && !button.disabled) button.click();
    if (args.command === 'show' && stage) stage.scrollIntoView({block:'center',inline:'center',behavior:'instant'});
    const load = [...document.querySelectorAll('.spectra-native__toolbar button')]
      .find(b => b.textContent.trim() === 'Load graph');
    if (args.command === 'load' && load && !load.disabled) load.click();
    const rect = stage?.getBoundingClientRect();
    return {visible: document.visibilityState === 'visible', found:!!load,
      width: Math.round(rect?.width || 0), height: Math.round(rect?.height || 0),
      load: !!load && !load.disabled, starter: !!button && !button.disabled, preview: !!stage};
  }
  if (args.action === 'device') {
    const choices = [...document.querySelectorAll('.game-device-row')];
    const orientations = [...document.querySelectorAll('.studio-game__orientation button')];
    const phone = choices.find(b => b.querySelector('span')?.textContent === 'iPhone 14 Pro / 15 / 15 Pro / 16');
    const free = choices.find(b => b.querySelector('span')?.textContent === 'Free size');
    const picker = q('.studio-game__devices button[aria-haspopup=dialog]');
    const safe = q('.studio-game__devices input[type=checkbox]');
    const target = {choose: picker, phone, free, safe}[args.command] ||
      orientations.find(b => b.textContent.trim() === args.command);
    const surface = q('.studio-game__surface');
    const dims = surface?.getBoundingClientRect();
    const state = {ready: !!picker && !picker.disabled, accepted: !!target && !target.disabled,
      framed: !!surface?.classList.contains('studio-game__surface--device'),
      width: dims?.width, height: dims?.height, safe: safe?.checked,
      insets: [...document.querySelectorAll('.studio-game__insets dd')].map(e => parseInt(e.textContent, 10))};
    if (args.command && state.accepted) target.click();
    return state;
  }
  if (args.action === 'scroll') {
    const panel = q('[data-panel="project"] .au-panel__body');
    const bar = q('.studio-statusbar');
    const bootstrap = q('body > iframe.plugin-window__frame[hidden]');
    if (!panel || !bar || !bootstrap || !panel.clientHeight) return {ready:false};
    const top = panel.scrollTop;
    const max = panel.scrollHeight - panel.clientHeight;
    panel.scrollTop = Math.min(42, max);
    window.scrollTo(120, 120);
    const root = document.scrollingElement;
    const result = {ready:true, width:innerWidth, height:innerHeight,
      docWidth:root.scrollWidth, docHeight:root.scrollHeight,
      x:window.scrollX, y:window.scrollY, bottom:bar.getBoundingClientRect().bottom,
      max, offset:panel.scrollTop, hidden:getComputedStyle(bootstrap).display === 'none' && !bootstrap.offsetHeight};
    panel.scrollTop = top;
    window.scrollTo(0, 0);
    return result;
  }
  if (args.action === 'game') {
    const buttons = [...document.querySelectorAll('.header-game-controls button')];
    const button = name => buttons.find(b => b.getAttribute('aria-label') === name);
    const rows = [...document.querySelectorAll('.live-hier__row[role=option]')];
    const target = args.command === 'Live' ? q('.live__switch button:last-of-type') :
      args.command === 'Select' ? rows[0] : button(args.command);
    if (args.command && target && !target.disabled) setTimeout(() => target.click(), 200);
    const text = q('.studio-game .au-panel__footer')?.textContent || '';
    const clock = /(Paused|Running) · tick ([0-9]+)/.exec(text);
    const surface = q('.studio-game__surface')?.getBoundingClientRect();
    const alert = q('.error-banner, .studio-game [role=alert]')?.textContent || '';
    // Only fixed classifications may leave the disposable desktop.
    const reason = ['vulkan','adapter','device','shader','project','module','map','player','rules','asset',
      'network','manifest','pack','load','content','renderer','backend','missing','failed','invalid']
      .filter(word => alert.toLowerCase().includes(word));
    return {accepted: !!target && !target.disabled,
      visible: !!surface && surface.width > 0 && surface.height > 0,
      phase: clock?.[1] || /Loading|Stopped|Project menu/.exec(text)?.[0] || 'unknown',
      issue: alert ? reason.join('-') || 'other' : '',
      toolbar: buttons.filter(b => !b.disabled).map(b => b.getAttribute('aria-label')),
      paused: clock?.[1] === 'Paused', tick: Number(clock?.[2] ?? -1),
      rows: rows.length, inspected: !!q('.live-hier__row.is-selected') && !!q('.live-insp'),
      edit: !!q('.hier__row[data-id]')};
  }
  const dialog = q('dialog.project-migration[open]');
  const check = dialog?.querySelector('input[type=checkbox]');
  const apply = dialog?.querySelector('.au-button--primary');
  const review = [...(dialog?.querySelectorAll('button') ?? [])].find(b =>
    ['Review again','Проверить заново'].includes(b.textContent.trim()));
  if (args.action === 'later') dialog?.querySelector('[data-dialog-autofocus]')?.click();
  const migration = q('[data-project-migration]');
  const reopenAccepted = args.action === 'reopen' && !!migration && !migration.disabled;
  if (reopenAccepted) migration.click();
  if (args.action === 'confirm') check?.click();
  // Let the test operation return its ticket before the native reopen suspends page RPC.
  if (args.action === 'apply') setTimeout(() => apply?.click(), 800);
  if (args.action === 'review') review?.click();
  return {visible: !!dialog, canReopen: !!migration, reopenAccepted,
    checkbox: !!check, confirmed: !!check?.checked, disabled: !!apply?.disabled,
    conflict: !!dialog?.querySelector('[role=alert]')};
"""


def package(home, key, trust, minimum, widgets=WIDGETS):
    folder = home / key
    folder.mkdir(parents=True)
    name = key.replace('-', '_') + '_version'
    operations = [{'name': name, 'description': 'Read negotiated API version'}]
    script = """export function activate(studio) {
  studio.ops.register('%s', () => ({api:studio.apiVersion, engine:studio.engineApiVersion}));
""" % name
    if key == 'reviewer':
        operations.append({'name': 'reviewer_controls', 'description': 'Exercise migration controls'})
        script += '  studio.ops.register("reviewer_controls", args => {' + widgets + '});\n'
    data = (script + '}\n').encode()
    (folder / 'index.js').write_bytes(data)
    manifest = dict(id=key, version='1.0.0', abi='aiverse-studio-plugin-1', trust=trust,
                    permissions=[], entry={'ui': 'index.js'}, contributes={'ops': operations},
                    files={'index.js': hashlib.sha256(data).hexdigest()})
    if minimum is not None:
        manifest['minApiVersion'] = minimum
    (folder / 'plugin.json').write_text(json.dumps(manifest), encoding='utf-8')


def stop(process):
    if process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=8)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


def until(check, label, timeout=70):
    # The first Scene frame on a software renderer blocks Studio inside a single call for 45-85 s. Such a call answers
    # with the state from before the frame, so its time does not count, and the condition is read again. A Studio that
    # stays blocked still fails, after four times the limit at most.
    start = time.monotonic()
    deadline = start + timeout
    while time.monotonic() < min(deadline, start + 4 * timeout):
        asked = time.monotonic()
        result = check()
        if result:
            return result
        blocked = time.monotonic() - asked
        if blocked > 5:
            print(f'Studio answered after {blocked:.0f} s while waiting for {label}', flush=True)
            deadline += blocked
        time.sleep(.35)
    raise RuntimeError('Timed out waiting for ' + label)


def run(args, work, stack):
    home = work / 'profile'
    home.mkdir()
    plugins = work / 'plugins'
    link = work / 'link'
    env = dict(os.environ, HOME=str(home), USERPROFILE=str(home), CFFIXED_USER_HOME=str(home),
               XDG_CONFIG_HOME=str(home / 'config'), XDG_CACHE_HOME=str(home / 'cache'), XDG_DATA_HOME=str(home / 'data'),
               WEBVIEW2_USER_DATA_FOLDER=str(home / 'WebView2'), AIVERSE_PACKAGES_OFFLINE='1',
               AIVERSE_AGENT_LINK_DIR=str(link), AIVERSE_STUDIO_PLUGIN_HOME=str(plugins), AIVERSE_NO_FOCUS='1')
    env.pop('AIVERSE_STUDIO_PLUGIN_CATALOG', None)
    env.pop('AIVERSE_STUDIO_TRUST_FILE', None)
    catalog = work / 'templates'
    catalog.mkdir()
    env['AIVERSE_TEMPLATES_DIR'] = str(catalog)
    # A sibling of the catalog is writable even if it shares the directory prefix.
    project = work / 'templates-copy'
    if args.template:
        shutil.copytree(args.template, project, symlinks=True,
                        ignore=shutil.ignore_patterns('.git', '.aiverse-cache', 'Builds', 'build'))
        if any(path.is_symlink() for path in project.rglob('*')):
            raise ValueError('Use a regular project template without symbolic links')
        assert not list(project.glob('*.aiverse')) and not list(project.glob('*.rtsproj'))
    else:
        project.mkdir()
        (project / 'game.json').write_text('{"name":"Harbor","module":"game","rules":"rules.json"}')
        (project / 'rules.json').write_text('{"types":{"unit":{"health":{"max":100}}}}')
        file = project / 'Harbor.aiverse'
        file.write_text('{"name":"Harbor","format":1,"manifest":"game.json"}')
        cmake = project / 'CMakeLists.txt'
        original_links = 'target_link_libraries(harbor aiverse_fps AIVERSE::fps_bots AIVERSE::lib_battle_royale)'
        cmake.write_text(original_links)
        inputs = project / 'input'
        inputs.mkdir()
        actions = inputs / 'actions.json'
        bindings = inputs / 'player.json'
        actions.write_text('{"version":1,"actions":[],"contexts":[{"name":"FPS","mappings":[]}]}')
        bindings.write_text('{"version":1,"rebindings":[{"context":"FPS","id":3,"control":{"device":"keyboard","code":"A"}}]}')

    def snapshot(*, skip_estimate=False):
        # Build opens an automatic size estimate in a fresh scratch tree.
        # Only the panel walk can start it. Always compare every authored file.
        files = {}
        for folder, dirs, names in os.walk(project):
            base = Path(folder)
            if base == project and '.aiverse-cache' in dirs:
                dirs.remove('.aiverse-cache')
            if skip_estimate and base == project / 'Builds/.temp' and 'estimate' in dirs:
                dirs.remove('estimate')
            for name in names:
                path = base / name
                files[path.relative_to(project).as_posix()] = path.read_bytes()
        return files

    if args.panel_batch:
        import importlib
        batch = importlib.import_module('windows_batch_' + args.panel_batch)
        if hasattr(batch, 'prepare'):
            batch.prepare(project)
    before = snapshot()
    conflict = project / 'district.json'
    widgets = WIDGETS
    if args.mechanics_workshop:
        import mechanics_workshop
        widgets = mechanics_workshop.WIDGETS + widgets
    if args.panel_batch:
        widgets = batch.WIDGETS + widgets
    if args.windows_physical:
        import windows_physical
        env.pop('AIVERSE_NO_FOCUS', None)
        widgets = windows_physical.WIDGETS + widgets
    if args.lua_inspector:
        import lua_inspector_workflow
        widgets = lua_inspector_workflow.WIDGETS + widgets
    if args.rules:
        import rules_workflow
        widgets = rules_workflow.WIDGETS + widgets
    if args.hierarchy:
        import hierarchy_groups
        widgets = hierarchy_groups.WIDGETS + widgets
    package(plugins, 'reviewer', 'trusted', '5.0', widgets)
    package(plugins, 'legacy', 'trusted', None)
    package(plugins, 'sandbox', 'sandboxed', '5.0')
    package(plugins, 'future', 'trusted', '99.0')
    package(plugins, 'next-minor', 'trusted', '5.1')
    package(plugins, 'old-major', 'sandboxed', '4.9')
    with socket.socket() as sock:
        sock.bind(('127.0.0.1', 0))
        port = str(sock.getsockname()[1])
    log = stack.enter_context(open(args.log, 'wb')) if args.log else subprocess.DEVNULL
    if args.studio:
        if args.require_lavapipe:
            sys.path.insert(0, str(ROOT / 'tools/studio'))
            from validate_staged_vulkan import HASHES, ICD, hosted_driver, verify
            for name in HASHES:
                verify(name, (args.studio.parent / name).read_bytes())
            env = {k:v for k,v in env.items() if not k.startswith('VK_') and k != 'AIVERSE_STUDIO_OPENGL'}
            env.update(VK_DRIVER_FILES=str(args.studio.parent / ICD), VK_LOADER_LAYERS_DISABLE='~implicit~')
            stack.enter_context(hosted_driver(args.studio.parent))
            env['AIVERSE_STUDIO_VERIFY_VULKAN'] = '1'
        presence = [] if args.windows_physical else ['--no-focus']
        host = subprocess.Popen([args.studio, *presence, '--listen', port, '--project', str(project)],
                                env=env, cwd=work, stdout=log, stderr=log)
        stack.callback(stop, host)

        def listening():
            if host.poll() is not None:
                raise RuntimeError('Studio stopped before listening')
            return (link / (port + '.token')).is_file()
        # Cold package verification can delay the first process launch on busy CI hosts.
        until(listening, 'Studio', 240)
    engine = ROOT
    if args.packaged:
        engine = work / 'empty-engine'
        engine.mkdir()
    cmd = [args.mcp, '--engine', str(engine), '--no-editor', '--port', port]
    if not args.studio:
        cmd.extend(['--game', str(project)])
    rpc = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=log, cwd=work, env=env)
    stack.callback(stop, rpc)
    seq = 0

    def request(method, **params):
        nonlocal seq
        seq += 1
        line = json.dumps(dict(id=seq, jsonrpc='2.0', method=method, params=params))
        rpc.stdin.write((line + '\n').encode())
        rpc.stdin.flush()
        result = json.loads(rpc.stdout.readline())
        assert result.get('id') == seq and 'result' in result, method
        return result['result']

    def reads_only(arguments):
        action, command = arguments.get('action'), arguments.get('command')
        if action in ('inspect', 'device', 'game', 'physical'):
            return command is None
        if action in ('two', 'three', 'camera', 'inspectLua'):
            return command in ('read', '')
        return action in ('one', 'rules') and not set(arguments) - {'action', 'view'}

    def call(name, **arguments):
        reply = request('tools/call', name=name, arguments=arguments)
        # Software rendering can occupy the UI thread during the first Scene frame or a device resize.
        # Only repeat an idempotent snapshot whose plugin ticket expired.
        # Never resend button presses, simulation steps or arbitrary RPCs.
        if reply.get('isError') and args.studio and name == 'reviewer_controls' and reads_only(arguments):
            text = reply['content'][0]['text']
            if ('reviewer_controls: the reviewer plugin did not answer in time' in text or
                    'reviewer_controls did not finish in time' in text):
                print('Expired read-only snapshot, requesting current state once', flush=True)
                reply = request('tools/call', name=name, arguments=arguments)
        if reply.get('isError'):
            reason = (reply.get('content') or [{}])[0].get('text', '')[:300]
            raise RuntimeError('MCP rejected ' + name + ': ' + reason)
        return json.loads(reply['content'][0]['text'])

    def frame(name):
        if not args.frames:
            return
        time.sleep(.6)  # let the native window present the settled dialog before capture
        reply = request('tools/call', name='view_screenshot', arguments={'window': 'all'})
        assert reply['content'][0]['type'] == 'image', 'Studio capture failed'
        args.frames.mkdir(parents=True, exist_ok=True)
        (args.frames / (name + '.png')).write_bytes(base64.b64decode(reply['content'][0]['data']))

    assert request('initialize', protocolVersion='2024-11-05', capabilities={},
                   clientInfo={'name': 'studio-acceptance', 'version': '1'})['serverInfo']['apiVersion'] == '5.0'
    operations = {tool['name'] for tool in request('tools/list')['tools']}
    assert {'project_migrate', 'studio_plugin_runtime', 'studio_plugins_status'} <= operations
    registry = call('mcp_registry', prefix='project_migrate')
    operation, = registry['tools']
    assert operation['name'] == 'project_migrate' and not operation['guiOnly']
    assert operation['inputSchema']['properties']['dryRun']['type'] == 'boolean'
    manager = call('studio_plugins_status')
    assert manager['plugins'] and manager['signing'] is True
    print('PASS offline Plugin Manager catalog and signing over MCP', flush=True)

    def plugins_by_id():
        return {p['id']: p for p in call('studio_plugin_runtime')['plugins']}

    if args.studio:
        required = ('legacy', 'reviewer', 'sandbox')
        previous = None

        def active():
            nonlocal previous
            runtime = plugins_by_id()
            # Admission and the first page report arrive separately. Keep plugin errors and paths out of CI logs.
            states = {}
            for key in required:
                plugin = runtime[key]
                state = plugin.get('page', {}).get('state')
                if state not in ('running', 'failed', 'skipped', 'off'):
                    state = 'awaiting-page' if plugin['ready'] else 'unavailable'
                states[key] = state
            if states != previous:
                print('Studio activation', ' '.join(f'{key}={value}' for key, value in states.items()), flush=True)
                previous = states
            return all(state == 'running' for state in states.values())

        until(active, 'linked Studio activation')
    listing = plugins_by_id()
    assert listing['reviewer']['engineApiVersion'] == '5.0' and listing['reviewer']['minApiVersion'] == '5.0'
    assert listing['sandbox']['ready'] and listing['legacy']['ready'] and 'minApiVersion' not in listing['legacy']
    for key, version in [('future', '99.0'), ('next-minor', '5.1'), ('old-major', '4.9')]:
        rejected = listing[key]
        assert not rejected['ready'] and version in rejected['reason'], key
        assert rejected.get('page', {}).get('state') != 'running', key
    print('PASS MCP initialization, plugin admission and incompatible minimum rejection', flush=True)
    if args.studio:
        for name, api in [('reviewer', '5.0'), ('legacy', 1), ('sandbox', '5.0')]:
            assert call(name + '_version') == {'api': api, 'engine': '5.0'}, name
        print('PASS linked WebView plugin activation and negotiated APIs', flush=True)

        def controls(action='inspect'):
            return call('reviewer_controls', action=action)
        until(lambda: controls()['checkbox'], 'legacy preview')
        assert controls()['disabled'] and not controls()['confirmed']
        frame('review')
        controls('later')
        until(lambda: not controls()['visible'], 'Later')
        assert snapshot() == before, 'Later modified project files'
        if args.mechanics_workshop:
            mechanics_workshop.check(call, until, frame, project, args.mechanics_workshop)
            return
        if args.windows_physical:
            desktop = windows_physical.Desktop(
                host, until, require_focus=not (args.fx or args.window_inventory))
        if args.panel_batch:
            if args.panel_batch == 'camera':
                batch.check(call, until, desktop, project)
                assert snapshot() == before, 'Effect preview changed the project'
                return
            batch.check(call, until, frame, project)
            return
        if args.window_inventory:
            sys.path.insert(0, str(ROOT / 'tools/studio'))
            from migration_audit import verify_windows
            verify_windows(ROOT, call, until)
            after = snapshot(skip_estimate=True)
            assert before == after, 'Studio panel activation changed authored project files'
            print('PASS Studio panel activation, authored project files unchanged', flush=True)
            return
        if args.lua_inspector:
            lua_inspector_workflow.check(call, until, frame, project, desktop if args.windows_physical else None)
            return
        if args.hierarchy:
            if args.windows_physical:
                desktop.hierarchy(call)
                assert snapshot() == before, 'Hierarchy interaction modified authored files'
            hierarchy_groups.check(call, until, frame)
            return
        call('editor_ui', panel='project')
        until(lambda: controls()['canReopen'], 'Project panel')
        if args.rules:
            def scroll_probe():
                state = controls('scroll')
                return state if state['ready'] else None
            scroll = until(scroll_probe, 'Project panel and hidden plugin bootstrap')
            assert scroll['hidden'] and scroll['x'] == scroll['y'] == 0, scroll
            assert scroll['docWidth'] == scroll['width'] and scroll['docHeight'] == scroll['height'], scroll
            assert abs(scroll['bottom'] - scroll['height']) < 1, scroll
            assert scroll['max'] <= 0 or scroll['offset'] > 0, scroll
            print('PASS Studio document bounds, status bar and Project scroll', scroll, flush=True)
        until(lambda: controls('reopen')['reopenAccepted'], 'enabled Project migration control')
        until(lambda: controls()['checkbox'], 'reopen from Project panel')

    preview = call('project_migrate')
    assert preview['dryRun'] and not preview['applied'] and not preview['errors']
    assert preview['fromFormat'] == 4 and preview['toFormat'] == 5 and preview['apiVersion'] == '5.0'
    assert any('saves and replays' in note for note in preview['notices'])
    if args.template:
        descriptor, = [c['file'] for c in preview['changes'] if c['step'] == 'project-file']
        assert Path(descriptor).name == descriptor and descriptor.endswith('.aiverse')
        file = project / descriptor
        direct = args.template.name in {'perk_arena', 'boss_arena', 'topdown_arena', 'road_race'}
        expected = ({('direct-control', 'game.json'), ('direct-control', 'rules.json')} if direct else
                    {('actor-mode', 'rules.json'), ('actor-royale', 'rules/royale.json')})
        assert {(c['step'], c['file']) for c in preview['changes']} == expected | {('project-file', descriptor)}
    else:
        assert len(preview['changes']) == 6
        assert {c['file'] for c in preview['changes'] if c['step'] == 'input-context'} == {
            'input/actions.json', 'input/player.json'}
    for value in ['true', 0, None] + ([False] if args.studio else []):
        refusal = request('tools/call', name='project_migrate', arguments={'dryRun': value})
        assert refusal.get('isError'), 'Unreviewed migration request was accepted'
    assert snapshot() == before, 'Preview modified project files'
    print('PASS API 5.0 preview, notices and refusal of invalid writes', flush=True)
    assert not conflict.exists()
    conflict.write_text('{"royale":{},"lastStanding":{}}')
    if args.studio:
        controls('confirm')
        until(lambda: not controls()['disabled'], 'confirmation')
        controls('apply')
        until(lambda: controls()['conflict'], 'stale preview rejection')
        controls('review')
        until(lambda: controls()['conflict'] and not controls()['checkbox'], 'conflict review')
        frame('conflict')
    else:
        failed = call('project_migrate', dryRun=False)
        assert failed['errors'] and not failed['applied']
    conflict.unlink()
    assert snapshot() == before, 'Conflict modified project files'
    if args.studio:
        controls('review')
        until(lambda: controls()['checkbox'], 'clean preview')
        assert not controls()['confirmed'] and controls()['disabled']
        controls('confirm')
        until(lambda: not controls()['disabled'], 'renewed confirmation')
        frame('confirm')
        controls('apply')
        until(lambda: file.is_file() and json.loads(file.read_text())['format'] == 5, 'atomic apply')
        until(lambda: not controls()['visible'] and not controls()['canReopen'], 'close after apply')
        until(lambda: call('project_migrate')['fromFormat'] == 5, 'project reopen')
    else:
        assert call('project_migrate', dryRun=False)['applied']
    assert json.loads(file.read_text())['format'] == 5
    after = snapshot()
    assert before.keys() <= after.keys()
    assert {name for name, data in after.items() if before.get(name) != data} == {
        c['file'] for c in preview['changes']}
    if args.template and direct:
        for name in ('game.json', 'rules.json'):
            converted, count = re.subn(rb'"topDown"(?=\s*:)', b'"directControl"', before[name])
            assert count == 1 and after[name] == converted
        print(f'PASS {args.template.name} copy, exact control keys and new descriptor')
    elif args.template:
        assert b'"lastStanding"' in after['rules.json'] and b'"battleRoyale"' not in after['rules.json']
        assert b'"lastStanding"' in after['rules/royale.json'] and b'"royale"' not in after['rules/royale.json']
        print(f'PASS catalog copy, {len(before)} files, two rule edits and one new descriptor')
    else:
        assert cmake.read_text() == 'target_link_libraries(harbor aiverse_actor AIVERSE::combatant_bots AIVERSE::lib_last_standing)'
        assert json.loads(actions.read_text())['contexts'][0]['name'] == 'Character'
        assert json.loads(bindings.read_text())['rebindings'][0]['context'] == 'Character'
    repeat = call('project_migrate')
    assert repeat['fromFormat'] == 5 and not repeat['changes'] and not repeat['errors']
    assert snapshot() == after
    print('PASS migration preview, conflict without writes, confirmed update and idempotence')
    if args.rules:
        rules_workflow.check(call, until, project)
    if args.fx:
        def fx_widget(command=None):
            return call('reviewer_controls', action='fx', command=command)

        def fx(action, **params):
            return call('fx_graph_preview', action=action, **params)

        call('editor_ui', panel='fx_graph')
        until(lambda: fx_widget()['starter'], 'SpectraFX library')
        fx_widget('create')
        until(lambda: fx_widget()['preview'], 'Starter FX')
        # The toolbar may be taller than the viewport. Center the actual
        # drawable again if graph layout changed after the first commit.
        def drawable_ready():
            state = fx_widget('show')
            if state['load'] and state['visible']:
                return True
            return False
        try:
            until(drawable_ready, 'graph ready for preview')
        except RuntimeError:
            print('SpectraFX viewport', fx_widget(), flush=True)
            raise
        fx_widget('load')
        until(lambda: fx('status')['ready'], 'native SpectraFX preview')
        fx('pause')
        invalid = request('tools/call', name='fx_graph_preview', arguments={
            'action': 'load', 'graph': {'version': 1}})
        assert invalid.get('isError') and 'version-2' in json.loads(invalid['content'][0]['text'])['error']
        # The default starter can use the full CPU path. Request the deterministic GPU sprite subset.
        graph = {
            'version': 2,
            'nodes': [{'id': 'spawn', 'type': 'Spawn', 'properties': {'burst': 5}},
                      {'id': 'init', 'type': 'Initialize',
                       'properties': {'life': 0.8, 'speed': 2, 'size': 0.35, 'spread': 0,
                                      'gravity': [0, -5, 0], 'drag': 0.2}},
                      {'id': 'out', 'type': 'SpriteOutput', 'properties': {
                          'texture': 'builtin:soft', 'blend': 'additive', 'align': 'camera'}}],
            'links': [{'from': 'spawn', 'to': 'init'}, {'from': 'init', 'to': 'out'}],
            'outputs': ['out']}
        status = fx('load', graph=graph, play=False)
        assert status['ready'] and status['gpu']
        generation = status['generation']
        fx('step', expectedGeneration=generation)
        until(lambda: fx('status')['tick'] > status['tick'], 'step particles')
        def capture_frame(label):
            capture = fx('capture', maxSide=256, expectedGeneration=generation)['capture']
            deadline = time.monotonic() + 15
            while capture['pending'] and time.monotonic() < deadline:
                time.sleep(.2)
                capture = fx('captureStatus')['capture']
            assert capture['ready'] and capture['mime'] == 'image/jpeg'
            assert 0 < min(capture['width'], capture['height']) <= max(capture['width'], capture['height']) <= 256
            image = base64.b64decode(capture['image'].split(',', 1)[1], validate=True)
            assert image.startswith(b'\xff\xd8') and image.endswith(b'\xff\xd9')
            assert capture['provenance']['generation'] == generation and capture['provenance']['gpu']
            if args.require_lavapipe:
                assert status['backend'] == capture['provenance']['backend'] == 'Vulkan GPU'
            if args.fx_frames:
                args.fx_frames.mkdir(parents=True, exist_ok=True)
                (args.fx_frames / (label + '.jpg')).write_bytes(image)
            print('PASS SpectraFX GPU capture', label, status['backend'], capture['width'], capture['height'], len(image))
            return image

        first = capture_frame('step')
        if args.fx_frames:
            for _ in range(10):
                fx('step', expectedGeneration=generation)
            until(lambda: fx('status')['tick'] >= status['tick'] + 11, 'advanced particles')
            assert capture_frame('advanced') != first, 'FX preview did not change after ten steps'
        fx('stop')
        assert snapshot() == after
    if args.play:
        # Exercise only visible Studio widgets. A control can issue an
        # expensive host request, so acknowledge the click asynchronously.
        def game(command=None):
            return call('reviewer_controls', action='game', command=command)

        def click(command):
            assert game(command)['accepted'], command

        def available(command):
            previous = None
            def ready():
                nonlocal previous
                state = game()
                if command in state['toolbar']:
                    return True
                current = (state['visible'], state['phase'], state['issue'], 'Stop' in state['toolbar'])
                if current != previous:
                    print('Game waiting for', command, 'surface, phase, issue, stop', current, flush=True)
                    previous = current
                return False
            until(ready, command, 120)

        call('editor_ui', panel='hierarchy')
        until(lambda: game()['edit'], 'map hierarchy')
        # Wait for the migrated dock layout and native surface before starting
        # the map. A queued click on a detached toolbar never reaches the host.
        call('editor_ui', panel='game')
        until(lambda: game()['visible'], 'Game surface')
        available('Play')
        click('Play')
        available('Pause')
        until(lambda: call('play_status')['playing'], 'running saved map')
        click('Pause')
        available('Step one tick')
        # The toolbar and Game footer refresh independently. Step may already be
        # enabled while the footer still reports the last running tick.
        def paused_game():
            state = game()
            return state if state['paused'] and state['tick'] >= 0 else None

        tick = until(paused_game, 'paused Game tick')['tick']
        click('Step one tick')
        until(lambda: (state := paused_game()) and state['tick'] == tick + 1, 'one simulation tick')
        print('PASS paused Game tick', tick, '->', tick + 1)
        call('editor_ui', panel='hierarchy')
        def device(command=None):
            return call('reviewer_controls', action='device', command=command)

        def change(command):
            until(lambda: device(command)['accepted'], 'device control ' + command)

        def oriented(portrait):
            state = device()
            return state['ready'] and state['framed'] and min(state['width'], state['height']) > 0 and (
                state['height'] > state['width'] if portrait else state['width'] > state['height']
            ) and state['insets'] == ([59, 0, 34, 0] if portrait else [0, 59, 21, 59])

        change('choose')
        change('phone')
        until(lambda: device()['framed'], 'framed phone')
        change('Portrait')
        until(lambda: oriented(True), 'portrait viewport and safe insets')
        frame('portrait')
        if args.windows_physical:
            desktop.game(True)
        change('Landscape')
        until(lambda: oriented(False), 'landscape viewport and safe insets')
        frame('landscape')
        if args.windows_physical:
            desktop.game(False)
        before_safe = device()['safe']
        for expected in [not before_safe, before_safe]:
            change('safe')
            until(lambda: device()['safe'] == expected, 'safe area toggle')
        change('choose')
        change('free')
        until(lambda: not device()['framed'], 'free viewport')
        assert paused_game()['tick'] == tick + 1
        print('PASS device chooser, portrait and landscape insets, safe area and free viewport')
        click('Live')
        until(lambda: game()['rows'] > 0, 'live hierarchy rows')
        # Other tools can occupy the Inspector dock after a panel change.
        call('editor_ui', panel='inspector')
        call('editor_ui', panel='hierarchy')
        until(lambda: game()['rows'] > 0, 'live hierarchy with Inspector open')
        click('Select')
        until(lambda: game()['inspected'], 'live Inspector selection')
        frame('play')
        click('Resume')
        available('Pause')
        until(lambda: game()['tick'] > tick + 1, 'running Game tick')
        click('Stop')
        available('Play')
        until(lambda: not call('play_status')['playing'] and game()['edit'], 'return to map')
        assert snapshot() == after, 'Play changed authored data'
        print('PASS migrated map, Play, Pause, single tick, live selection and Inspector, Resume, Stop')
    if args.require_lavapipe:
        from validate_staged_vulkan import check_host
        receipt = args.studio.parent / ('vk-surface-' + str(host.pid) + '.log')
        check_host(receipt.read_bytes(), args.play)
    if not args.studio:
        # This is a second disposable fixture inside the isolated catalog.
        installed = catalog / 'sample'
        installed.mkdir()
        (installed / 'game.json').write_text('{"name":"Sample","module":"game","rules":"rules.json"}')
        (installed / 'rules.json').write_text('{"types":{"unit":{"health":{"max":100}}}}')
        call('open_game', game=str(installed))
        assert call('project_migrate')['fromFormat'] == 4
        refusal = request('tools/call', name='project_migrate', arguments={'dryRun': False})
        assert refusal.get('isError') and not list(installed.glob('*.aiverse'))
        print('PASS installed template preview only')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--mcp', type=Path, required=True)
    parser.add_argument('--studio', type=Path)
    parser.add_argument('--template', type=Path, help='Use a disposable copy of the pre-5.0 catalog template')
    parser.add_argument('--packaged', action='store_true', help='Run MCP without a source tree fallback')
    parser.add_argument('--window-inventory', action='store_true', help='Activate every legacy window through Studio MCP')
    parser.add_argument('--play', action='store_true', help='Verify the migrated map in Game and Live Hierarchy')
    parser.add_argument('--frames', type=Path)
    parser.add_argument('--log', type=Path)
    parser.add_argument('--require-lavapipe', action='store_true',
                        help='Require the isolated Windows Vulkan loader, driver and active surface')
    parser.add_argument('--fx-frames', type=Path, help='Store only the native FX viewport JPEGs locally')
    parser.add_argument('--fx', action='store_true', help='Verify native GPU readback in SpectraFX Graph')
    parser.add_argument('--rules', action='store_true', help='Verify Rules editing in a migrated Road Circuit copy')
    parser.add_argument('--hierarchy', action='store_true', help='Exercise owner and type groups on Road Circuit only')
    parser.add_argument('--lua-inspector', action='store_true', help='Author a custom Lua inspector in Road Circuit')
    parser.add_argument('--windows-physical', action='store_true',
                        help='Use real Windows input on a disposable GitHub-hosted desktop only')
    parser.add_argument('--panel-batch', choices=('one', 'two', 'three', 'camera'),
                        help='Exercise Windows panel workflows on a disposable Road Circuit copy')
    parser.add_argument('--mechanics-workshop', type=Path, metavar='CONSUMER',
                        help='Exercise the Workshop inspector and load its saved map with the GameCore test binary')
    options = parser.parse_args()
    if options.mechanics_workshop:
        if (not options.studio or options.template or options.panel_batch or options.lua_inspector
                or options.hierarchy or options.window_inventory or options.play or options.fx
                or options.rules or options.windows_physical):
            parser.error('--mechanics-workshop requires --studio as a separate scenario')
        options.template = ROOT / 'examples/native/mechanics520'
        options.mechanics_workshop = options.mechanics_workshop.resolve()
    if options.panel_batch and (not options.studio or not options.template or options.template.name != 'road_race'
                                or options.lua_inspector or options.hierarchy or options.window_inventory
                                or options.play or options.fx or options.rules
                                or options.windows_physical != (options.panel_batch == 'camera')):
        parser.error('--panel-batch requires --studio and road_race as a separate scenario')
    if options.windows_physical:
        import windows_physical
        if not windows_physical.allowed() or not options.packaged or not (options.play or options.hierarchy or options.lua_inspector or options.fx or options.window_inventory or options.panel_batch == 'camera'):
            parser.error('--windows-physical requires packaged --play, --hierarchy, --lua-inspector, --window-inventory, --fx or --panel-batch camera on hosted Windows')
    if options.lua_inspector and (not options.studio or not options.template or options.template.name != 'road_race'
                                  or options.hierarchy or options.window_inventory or options.play or options.fx or options.rules):
        parser.error('--lua-inspector requires --studio and road_race as a separate scenario')
    if options.window_inventory and (not options.studio or not options.template or options.play or options.fx):
        parser.error('--window-inventory requires --studio and --template, without --play or --fx')
    if options.rules and (not options.studio or not options.template or options.template.name != 'road_race'
                          or options.hierarchy or options.window_inventory or options.play or options.fx):
        parser.error('--rules requires --studio and road_race as a separate scenario')
    if options.hierarchy and options.window_inventory:
        parser.error("--hierarchy and --window-inventory are separate scenarios")
    if options.hierarchy and (not options.studio or not options.template or options.template.name != 'road_race'
                              or options.fx or options.play):
        parser.error('--hierarchy requires --studio and road_race, and excludes --fx and --play')
    if options.require_lavapipe and (os.name != 'nt' or not options.packaged or not (options.play or options.fx)):
        parser.error('--require-lavapipe requires the packaged Windows Play or FX scenario')
    if options.fx_frames and not options.fx:
        parser.error('--fx-frames requires --fx')
    if options.fx and not options.studio:
        parser.error('--fx requires --studio')
    if options.play and (not options.studio or not options.template or options.template.name != 'topdown_arena'):
        parser.error('--play requires --studio and the topdown_arena catalog template')
    if not __debug__:
        parser.error('Studio compatibility tests require Python assertions')
    options.mcp = options.mcp.resolve()
    if options.studio:
        options.studio = options.studio.resolve()
    folder = Path(tempfile.mkdtemp(prefix='studio-compat-')).resolve()
    try:
        with ExitStack() as cleanup:
            run(options, folder, cleanup)
    finally:
        # WebKit can flush a last profile entry and WebView2 can briefly hold a profile file open.
        for attempt in range(30):
            try:
                shutil.rmtree(folder)
                break
            except OSError as error:
                busy = error.errno == errno.ENOTEMPTY or getattr(error, 'winerror', None) in (5, 32, 145)
                if not busy or attempt == 29:
                    raise
                time.sleep(.2)
