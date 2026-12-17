"""Second Windows panel group for the disposable Road Circuit acceptance project."""

import json


def prepare(project):
    """Seed authoring-only data missing from the stock racing template."""
    rules = project / 'rules.json'
    text = rules.read_text(encoding='utf-8')
    assert '"raid"' not in text and '"driver"' in text
    # The catalog template is JSONC. Insert at the root and retain its comments.
    start = text.index('{', text.index('\n'))
    rules.write_text(text[:start + 1] + '"raid":{"raiders":["driver"],"duration":120},' + text[start + 1:],
                     encoding='utf-8')
    model = project / 'models/source/panel_probe.model.json'
    model.parent.mkdir(exist_ok=True, parents=True)
    clip = dict(id='lift', channels=[dict(node='box', path='translation', interpolation='linear',
                                         times=[0, 1], values=[[0, 0, 0], [0, 1, 0]])])
    doc = dict(version=1, parameters={}, materials=[dict(id='default')], skins=[], graph=None,
               nodes=[dict(id='root'), dict(id='box', parent='root', material='default',
                                             geometry=dict(kind='box', size=[1, 1, 1]))], clips=[clip])
    assert not model.exists()
    model.write_text(json.dumps(dict(revision=1, document=doc, undo=[], redo=[])), encoding='utf-8')
    script = project / 'scripts/panel_probe.lua'
    script.parent.mkdir(exist_ok=True)
    assert not script.exists()
    script.write_text('local absent = "images/panel_missing.png"\nlocal present = "models/vehicles/truck_red.glb"\n',
                      encoding='utf-8')


WIDGETS = """
if (args.action === 'two') {
  const panel = document.querySelector('[data-panel="'+args.panel+'"]');
  if (!panel) return {ready:false};
  const shown = el => el.getClientRects().length && !el.closest('[inert]');
  const nodes = css => [...panel.querySelectorAll(css)].filter(shown);
  const label = el => el.innerText?.trim() || el.getAttribute('aria-label') || el.title;
  const buttons = nodes('button,summary,[role="tab"]');
  const matches = args.css ? nodes(args.css) : [];
  const target = args.css ? matches[0] : buttons.find(el => label(el)===args.label);
  if (args.command==='click' || args.command==='edit') {
    if (!target || target.matches(':disabled')) return {accepted:false};
    if (args.command==='click') target.click();
    else {
      const proto=target instanceof HTMLSelectElement ? HTMLSelectElement.prototype :
                  target instanceof HTMLTextAreaElement ? HTMLTextAreaElement.prototype : HTMLInputElement.prototype;
      Object.getOwnPropertyDescriptor(proto,'value').set.call(target,args.value);
      target.dispatchEvent(new Event(target instanceof HTMLSelectElement?'change':'input',{bubbles:true}));
    }
    return {accepted:true};
  }
  const input = args.css ? target : null;
  return {ready:true, count:matches.length, present:!!target, enabled:!!target&&!target.matches(':disabled'),
          value:input?.value??'', checked:input?.checked??false, content:input?.textContent?.trim().slice(0,200)||'',
          tick:panel.querySelector('.physis-diagnostics output')?.textContent||'',
          selected:target?.getAttribute('aria-checked')==='true'||target?.classList.contains('is-on')||false,
          text:panel.innerText.slice(0,3200)};
}
"""


def check(call, until, frame, project):
    current = ''

    def ui(label='', css='', command='read', value=''):
        return call('reviewer_controls', action='two', panel=current, command=command,
                    label=label, css=css, value=value)

    def wait(test, detail):
        return until(test, current + ' ' + detail)

    def open_panel(panel):
        nonlocal current
        current = panel
        call('editor_ui', panel=panel)
        wait(lambda: ui()['ready'], 'activation')

    def enabled(label):
        return ui(label).get('enabled')

    def click(label='', css=''):
        wait(lambda: ui(label, css).get('enabled'), 'available ' + (label or css))
        assert ui(label, css, 'click')['accepted'], current

    def value(css):
        return ui(css=css).get('value', '')

    def edit(css, text):
        wait(lambda: ui(css=css).get('enabled'), 'editable ' + css)
        assert ui('', css, 'edit', text)['accepted'], current
        wait(lambda: value(css) == text, 'input ' + css)

    def done(detail):
        frame('two-' + current)
        print('PASS Studio ' + current + ' ' + detail, flush=True)

    def input_panel():
        open_panel('input')
        click('Use FPS defaults')
        action = 'input[aria-label="Action name"]'
        wait(lambda: value(action) == 'Move' and enabled('Save'), 'FPS actions')
        count = ui(css=action)['count']
        click('Action')
        wait(lambda: ui(css=action)['count'] == count + 1 and enabled('Revert'), 'draft action')
        edit(action, 'DriveProbe')
        click('Revert')
        wait(lambda: not ui(css=action)['present'] and not enabled('Save'), 'restore empty bindings')
        assert not (project / 'input/actions.json').exists()
        done('loaded FPS actions, added and renamed actions, reverted draft')

    def lightbake():
        open_panel('lightbake')
        wait(lambda: value('#bake-samples'), 'sampling settings')
        original = value('#bake-samples')
        edit('#bake-samples', '32' if original != '32' else '64')
        wait(lambda: enabled('Apply settings') and not enabled('Bake lighting'), 'dirty settings gate')
        edit('#bake-samples', original)
        done('edited sample count and restored value without starting a bake')

    def lighting():
        open_panel('lighting')
        click('Add at center')
        wait(lambda: 'Point #1' in ui()['text'], 'first map light')
        click('Delete light')
        click('Cancel')
        wait(lambda: enabled('Delete light') and 'Point #1' in ui()['text'], 'cancel light deletion')
        click('Delete light')
        click('Confirm delete')
        wait(lambda: not ui('Delete light')['present'] and 'Point #1' not in ui()['text'], 'remove added light')
        done('added map light, cancelled delete and confirmed removal')

    def materials():
        open_panel('materials')
        click('+ New material')
        edit('[aria-label="New material name"]', 'probe_metal')
        edit('[aria-label="Material preset"]', 'metal')
        wait(lambda: enabled('Create and save'), 'valid metal preset')
        click('Cancel new material')
        wait(lambda: enabled('+ New material') and not ui('Create and save')['present'], 'cancel new material')
        done('prepared a metal material and cancelled creation')

    def animation():
        open_panel('animation')
        click('box.translation key 2 at 1 s')
        wait(lambda: value('[aria-label="Clip time"]') == '1' and 'Key 2' in ui()['text'], 'seek to key 2')
        click('side')
        wait(lambda: ui('side')['selected'], 'side projection')
        click('To start')
        wait(lambda: value('[aria-label="Clip time"]') == '0', 'rewind')
        done('loaded a real clip, selected key 2, switched projection and rewound')

    def models():
        open_panel('models')
        edit('input[placeholder="content/models/tree.glb"]', 'models/vehicles/truck_red.glb')
        click('Analyze model')
        wait(lambda: ui(css='svg[aria-label^="Baked atlas"] image')['present'], 'native impostor atlas')
        wait(lambda: 'triangles' in ui()['text'], 'impostor statistics')
        done('analyzed the truck and displayed the baked impostor atlas')

    def modeling():
        open_panel('modeling')
        selector = 'select[aria-label="Model asset"]'
        source = project / 'models/source/panel_probe.model.json'
        saved = source.read_bytes()
        wait(lambda: 'panel_probe' in ui(css=selector)['content'], 'available source model')
        edit(selector, 'panel_probe')
        click('Add volume CSG part')
        wait(lambda: enabled('Undo') and enabled('Discard'), 'volume draft')
        click('Undo')
        wait(lambda: enabled('Redo') and not enabled('Undo'), 'undo volume')
        click('Redo')
        click('Discard')
        wait(lambda: not enabled('Discard') and not enabled('Save'), 'discard volume')
        assert source.read_bytes() == saved
        done('added a CSG part, undid and redid the edit, discarded it')

    def overlays():
        open_panel('overlays')
        choice = '[aria-label="Preview overlays"] input'
        wait(lambda: ui(css=choice)['present'], 'overlay catalog')
        original = ui(css=choice)['checked']
        click(css=choice)
        wait(lambda: ui(css=choice)['checked'] != original, 'toggle selection overlay')
        click(css=choice)
        wait(lambda: ui(css=choice)['checked'] == original, 'restore selection overlay')
        done('toggled and restored selection preview')

    def physis():
        open_panel('physis')
        click('Create demo')
        before = wait(lambda: ui()['tick'], 'first diagnostic tick')
        click('Step 1 tick')
        wait(lambda: ui()['tick'] == 'Tick ' + str(int(before.split()[-1]) + 1), 'exactly one tick')
        click('Reset demo')
        wait(lambda: ui()['tick'] == before, 'reset isolated field')
        done('stepped the isolated field and reset it')

    def postfx():
        open_panel('postfx')
        click('This map')
        wait(lambda: ui('This map')['selected'] and 'override this map' in ui()['text'], 'map chain')
        click('Show')
        click('Hide')
        click('Game')
        wait(lambda: ui('Game')['selected'] and 'in the game yet' in ui()['text'], 'game chain')
        done('switched effect chains, opened and closed the catalog')

    def audit():
        open_panel('asset_audit')
        click('Scan references')
        wait(lambda: 'images/panel_missing.png' in ui()['text'], 'missing Lua image')
        report = ui()['text']
        assert 'scripts/panel_probe.lua' in report and 'truck_red.glb' not in report
        done('found missing Lua reference and kept a valid sibling out of the report')

    def raid():
        open_panel('raid')
        edit('.raid-page input[name=id]', 'north_gate')
        edit('.raid-page input[name=x]', '16')
        edit('.raid-page input[name=z]', '21')
        click('Add point')
        wait(lambda: 'north_gate' in ui()['text'], 'extraction point')
        edit('.raid-page input[name=id]', 'north_gate')
        edit('.raid-page input[name=x]', '10')
        edit('.raid-page input[name=z]', '20')
        click('Add point')
        wait(lambda: 'unique extraction point ID' in ui()['text'], 'duplicate point rejection')
        done('created extraction point and rejected a duplicate')

    def roads():
        open_panel('roads')
        wait(lambda: value('#road-node'), 'network')
        before = value('#road-y')
        edit('#road-y', '2')
        wait(lambda: enabled('Apply position'), 'height draft')
        edit('#road-y', before)
        wait(lambda: not enabled('Apply position'), 'unchanged height')
        click('New segment')
        edit('#road-type', 'avenue_4')
        assert not enabled('Create segment')
        click('Cancel')
        wait(lambda: enabled('New segment') and '14 nodes · 14 segments' in ui()['text'], 'cancel new road')
        done('reverted height and cancelled incomplete four-lane segment')

    def scripts():
        open_panel('scripts')
        click(css='.ptp__file')
        wait(lambda: 'panel_missing.png' in value('textarea[aria-label="Lua source"]'), 'Lua source')
        click('New script')
        edit('[aria-label="Script path"]', 'scripts/cancelled.lua')
        click('Cancel')
        wait(lambda: not ui('Create script')['present'], 'cancel script')
        assert not (project / 'scripts/cancelled.lua').exists()
        done('opened a Lua source and cancelled a new script')

    def shader():
        open_panel('shader_graph')
        click('New graph')
        edit('.graph-asset-form input', 'panel_probe')
        click('Create graph')
        click('Validate')
        wait(lambda: 'Compiled:' in ui()['text'], 'compile saved shader graph')
        click('Graph settings')
        domain = '.graph-bindings select'
        edit(domain, 'particle')
        click('Undo')
        wait(lambda: value(domain) == 'material', 'undo domain')
        click('Redo')
        wait(lambda: value(domain) == 'particle', 'redo domain')
        click('Discard')
        wait(lambda: value(domain) == 'material' and not enabled('Save graph'), 'restore saved graph')
        done('created and compiled material graph and checked draft domain undo, redo and discard')

    for scenario in (input_panel, lightbake, lighting, materials, animation, models, modeling, overlays,
                     physis, postfx, audit, raid, roads, scripts, shader):
        scenario()
