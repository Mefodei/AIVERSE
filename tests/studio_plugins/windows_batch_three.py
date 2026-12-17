"""Road Circuit actions in the packaged WebView. Only the test profile and its project copy are writable."""

import json

ROUTES = [
    ('spectrafx_gpu_assets', 'fx_functions'), ('spectrafx_vfx_graph', 'fx_graph'),
    ('spectrafx_graph', 'fx_graph'), ('stats', 'stats'), ('studio_camera_bookmarks', 'scene'),
    ('studio_extensions', 'extensions'), ('studio_frame_capture', 'frame_capture'),
    ('studio_snapshot_diff', 'snapshot_diff'), ('terrain', 'terrain'),
    ('texture_resources', 'texture_resources'), ('tiles', 'tiles'), ('tools', 'scene'),
    ('water', 'water'), ('static-geometry', 'static_geometry'), ('lens_cameras', 'actor'),
    ('FpsWindow', 'actor'),
]

WIDGETS = """
if (args.action === 'three') {
  const panel = document.querySelector('[data-panel="' + args.panel + '"]');
  const all = selector => [...(panel?.querySelectorAll(selector) || [])];
  const buttons = all('button,summary');
  const label = el => el.textContent.trim();
  const matches = args.selector ? all(args.selector) : buttons.filter(el => label(el) === args.label);
  const el = matches[0];
  const ready = !!el && !el.matches(':disabled');
  if (args.command === 'click' && ready) el.click();
  if (args.command === 'edit' && ready) {
    Object.getOwnPropertyDescriptor(Object.getPrototypeOf(el), 'value').set.call(el, args.value);
    el.dispatchEvent(new Event('input', {bubbles:true}));
    el.dispatchEvent(new Event('change', {bubbles:true}));
  }
  return {ready, count:matches.length, value:el?.value ?? '', max:el?.max ?? '',
    pressed:el?.getAttribute('aria-pressed'), checked:el?.getAttribute('aria-checked'),
    text:el?.textContent?.trim().slice(0,200) || '', points:el?.getAttribute('points') || '',
    open:!!el?.closest('details')?.open};
}
"""


def prepare(project):
    """Add fixtures to the runner's temporary copy before the migration preview."""
    scene = {'version': 1, 'instances': [{'id': 'probe', 'model': 'quad.obj'}]}
    (project / 'quad.obj').write_text('v -1 -1 0\nv 1 -1 0\nv -1 1 0\nv 1 1 0\nf 1 2 3\nf 2 4 3\n', encoding='utf-8')
    (project / 'geometry.json').write_text(json.dumps(scene), encoding='utf-8')
    left = json.loads((project / 'maps/start.json').read_text(encoding='utf-8'))
    (project / 'invalid-snapshot.json').write_text('{"broken":', encoding='utf-8')
    left.update({f'extra{i}': i for i in range(103)})
    (project / 'comparison.json').write_text(json.dumps(left), encoding='utf-8')


def check(call, until, frame, project):
    def widget(name, command='read', value=''):
        selector = name[1:] if name.startswith('@') else ''
        return call('reviewer_controls', action='three', command=command, panel=target,
                    selector=selector, label=name, value=str(value))

    def wait(name, key='ready', expected=True):
        until(lambda: widget(name)[key] == expected, source + ' ' + name + ' ' + key, timeout=20)

    def click(name):
        wait(name)
        assert widget(name, 'click')['ready'], name

    def edit(name, value):
        wait(name)
        assert widget(name, 'edit', value)['ready'], name
        wait(name, 'value', str(value))

    def toggle(name):
        wait(name)
        before = widget(name)['pressed']
        assert before in ('true', 'false'), name
        click(name)
        wait(name, 'pressed', 'false' if before == 'true' else 'true')
        click(name)
        wait(name, 'pressed', before)

    original_map = (project / 'maps/start.json').read_bytes()
    for source, target in ROUTES:
        request = call('editor_ui', panel=source)['request']

        def done():
            state = call('editor_ui_state')
            if state.get('request') == request and state.get('done'):
                return state
        state = until(done, source, timeout=20)
        assert state.get('ok') and state.get('panel') == target and 'panel' in state['applied'], source

        if target == 'fx_functions':
            route = '@input[aria-label="Event type"]'
            click('Add route')
            edit(route, 23)
            draft = widget('@textarea[aria-label="GPU asset source"]')['value']
            assert '"eventType":23' in ''.join(draft.split())
            click('Discard and reload')
            wait('Add route')
            wait(route, 'count', 0)
        elif source == 'spectrafx_vfx_graph':
            nodes = '@.spectra-canvas__node'
            click('Starter FX')
            wait(nodes, 'count', 3)
            click('Add volume branch')
            until(lambda: widget(nodes)['count'] > 3, 'volume branch')
            branches = widget(nodes)['count']
            wait('Undo')
            frame('batch-three-graph')
        elif source == 'spectrafx_graph':
            wait(nodes, 'count', branches)
            click('Undo')
            wait(nodes, 'count', 3)
            click('Redo')
            wait(nodes, 'count', branches)
            click('Discard')
            wait(nodes, 'count', 0)
        elif target == 'stats':
            plot = '@[aria-label="Scene frame history"] polyline'
            wait(plot)
            points = widget(plot)['points']
            assert points
            until(lambda: widget(plot)['points'] not in ('', points), 'refresh live frame history', timeout=20)
        elif source == 'studio_camera_bookmarks':
            menu = '@button[title^="Camera bookmarks"]'
            click(menu)
            click('@button[title="Store the current view in 1"]')
            wait('@.scene-toolbar__target')
            camera = widget('@.scene-toolbar__target')['text']
            assert camera
            click('@.scene-toolbar__mark button:first-child')
            wait('@.scene-toolbar__marks-menu', 'count', 0)
            click(menu)
            wait('@.scene-toolbar__target', 'text', camera)
            click('@.scene-toolbar__mark button[title="Remove"]')
            wait('@.scene-toolbar__target', 'count', 0)
            click(menu)
        elif target == 'extensions':
            click('Create example')
            extension = project / 'editor/extensions.lua'
            until(lambda: extension.is_file(), 'create Lua extension')
            wait('@[data-lua-widget]')
            original = extension.read_bytes()
            assert original
            click('@button[title="Reload"]')
            wait('@[data-lua-widget]')
            assert extension.read_bytes() == original
        elif target == 'frame_capture':
            click('Start recording')
            count = '@.ptp__meta'
            def has_frames():
                info = widget(count)['text']
                return info.startswith('Recording') and int(info.split('·')[1].split()[0]) > 2

            until(has_frames, 'record frames', timeout=30)
            click('Pause recording')
            scrub = '@input[aria-label="Captured frame"]'
            wait(scrub)
            last = int(widget(scrub)['max'])
            assert last >= 2
            edit(scrub, 0)
            first = widget('@.frame-capture__scrub span')['text']
            edit(scrub, last)
            assert widget('@.frame-capture__scrub span')['text'] != first
            click('Clear')
            wait(scrub, 'count', 0)
            click('Resume live')
            wait('Start recording')
        elif target == 'snapshot_diff':
            left = '@[aria-label="First snapshot"]'
            right = '@[aria-label="Second snapshot"]'
            edit(left, 'maps/start.json')
            edit(right, 'maps/start.json')
            click('Compare')
            wait('@.ptp__ok')
            edit(right, 'invalid-snapshot.json')
            click('Compare')
            wait('@[role="alert"]', 'text', 'invalid-snapshot.json is not JSON')
            edit(right, 'comparison.json')
            click('Compare')
            wait('Copy report')
            wait('@.diff__added', 'text', '+103')
            frame('batch-three-diff')
            click('Next')
            wait('@.ptp__audit tbody tr', 'count', 3)
            click('Previous')
            wait('@.ptp__audit tbody tr', 'count', 100)
            added = widget('@.diff__added')['text'][1:]
            removed = widget('@.diff__removed')['text'][1:]
            click('@button[title="Swap"]')
            wait(left, 'value', 'comparison.json')
            wait(right, 'value', 'maps/start.json')
            click('Compare')
            wait('Copy report')
            assert widget('@.diff__added')['text'][1:] == removed
            assert widget('@.diff__removed')['text'][1:] == added
        elif target in ('terrain', 'tiles', 'water'):
            if target == 'terrain':
                click('Lower')
                wait('Lower', 'checked', 'true')
            if target == 'tiles':
                click('Regions')
                wait('Regions', 'checked', 'true')
                edit('@select:has(option[value="."])', '.')
            toggle('@button[title^="Drag in the Scene"]')
            if target == 'terrain':
                click('Raise')
                wait('Raise', 'checked', 'true')
            if target == 'tiles':
                click('Tiles')
                wait('Tiles', 'checked', 'true')
        elif target == 'texture_resources':
            first = '@button[aria-label^="Inspect texture "]'
            wait(first)
            click(first)
            wait('@[aria-label="Texture subresource"]')
            search = '@[aria-label="Filter textures"]'
            edit(search, 'no_such_texture')
            wait(first, 'count', 0)
            edit(search, '')
            wait(first)
        elif source == 'tools':
            toggle('@button[title^="Snap while dragging"]')
            toggle('@button[title^="Surface snap:"]')
        elif target == 'static_geometry':
            mode = '@[aria-label="Rendering mode for probe"]'
            wait(mode, 'value', 'auto')
            for option, setting in [('lod', False), ('strata', True), ('auto', None)]:
                edit(mode, option)
                wait(mode)
                instance, = json.loads((project / 'geometry.json').read_text(encoding='utf-8'))['instances']
                assert instance['id'] == 'probe' and instance['model'] == 'quad.obj'
                assert instance.get('strata') is setting
            click('Rendering decisions')
            wait('Rendering decisions', 'open', True)
            until(lambda: widget('@.static-geometry dd')['count'] > 0 or
                  'Open Scene' in widget('@.static-geometry details [role="status"]')['text'], 'geometry diagnostic')
            click('Rendering decisions')
            wait('Rendering decisions', 'open', False)
        elif target == 'actor':
            click('New camera' if source == 'lens_cameras' else 'New from Scene')
            wait('Save cameras')
            projection = '@#lens-camera-form select'
            edit(projection, 'ortho')
            until(lambda: 'Orthographic half-height' in widget('@.lens-fields')['text'], 'orthographic view')
            edit(projection, 'perspective')
            edit('@.lens-fields input[type="number"]', 60)
            click('Discard edits')
            wait('Discard edits', 'count', 0)
            wait('New camera')
            wait('Save cameras', 'ready', False)
            wait('@#lens-camera-form fieldset', 'count', 0)
        else:
            raise AssertionError(source)
        assert (project / 'maps/start.json').read_bytes() == original_map, source
        print('PASS Studio action ' + source, flush=True)
