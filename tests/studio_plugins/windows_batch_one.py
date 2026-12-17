"""Fifteen WebView2 workflows on a disposable pre-migration road_race copy."""
WIDGETS = r"""
if (args.action === 'one') {
  const all = selector => [...document.querySelectorAll(selector)].filter(e=>e.getClientRects().length);
  const el = selector => all(selector)[0];
  const button = (selector, label) => all(selector+' button').find(b=>b.textContent.trim()===label);
  const enabled = node => !!node && !node.matches(':disabled');
  const controls = {}, state = {};
  const view = args.view;
  switch (view) {
    case 'agent':
      controls.draft=el('.agent__composer textarea');
      state.oversize=all('.agent__error').some(n=>n.textContent.includes('20,000'));
      state.canSend=enabled(button('.agent__composer','Send'));
      state.length=controls.draft?.value.length;
      break;
    case 'animation_assets':
      controls.model=el('.avatar-source input[placeholder="content/character.gltf"]');
      controls.suggest=button('.avatar-source','Suggest mappings');
      state.rejected=!!el('.avatar-page [role=alert]');
      state.mappings=all('.avatar-mapping input').length;
      break;
    case 'animation_graph':
    case 'animation_rig': {
      const root='.anim-editor[aria-label="'+(view==='animation_graph'?'Animation Graph':'Animation Rig')+'"]';
      controls.name=el(root+' input[aria-label="New graph name"]');
      controls.create=button(root,'Create graph');
      controls.model=el(root+' input[placeholder="content/model.glb"]');
      controls.undo=button(root,'Undo');
      controls.redo=button(root,'Redo');
      controls.node=button(root,'Add rig node');
      controls.unit=button(root,'Add operation');
      state.units=all(root+' .rig-unit').length;
      state.graph=el(root+' [aria-label="Animation graph asset"]')?.value;
      state.failed=!!el(root+' [role=alert]');
      break;
    }
    case 'assets':
      controls.open=el('[aria-label="Create content folder"]');
      controls.folder=el('[aria-label="New content folder name"]');
      controls.create=button('.studio-assets-create-folder','Create');
      controls.cancel=button('.studio-assets-create-folder','Cancel');
      break;
    case 'animation_attachments':
      controls.add=button('.attachment-form','Attachment');
      controls.child=el('.attachment-form [aria-label="Child model"]');
      controls.revert=button('.attachment-page','Revert');
      state.children=all('.attachment-form [aria-label="Child model"]').length;
      break;
    case 'branding':
      controls.color=el('.brand-settings input[aria-label="Opaque icon background"]');
      controls.swatch=el('.brand-settings input[type=color]');
      controls.discard=button('.brand-actions','Discard edits & reload');
      controls.save=button('.brand-actions','Save icon settings');
      break;
    case 'build':
      controls.pack=el('#build-compression');
      controls.apply=button('aside','Apply compression');
      state.level=controls.pack?.getAttribute('aria-valuetext');
      break;
    case 'console':
      controls.errors=el('.console__level[aria-label="error"]');
      controls.every=el('.console__level[aria-label="All"]');
      controls.query=el('[aria-label="Filter log"]');
      state.rows=all('.console__list .log-row').length;
      state.other=all('.console__list .log-row:not(.log-error)').length;
      break;
    case 'fields':
      for(const mode of ['set','add','max','erase'])
        controls[mode]=button('.tbrush__chips[aria-label="Mode"]',mode);
      state.value=all('.tbrush label').some(l=>l.querySelector('span')?.textContent==='Value');
      break;
    case 'fog':
      for(const [key,label] of [['full','Full'],['explored','Explored'],['none','No fog']])
        controls[key]=button('.ptp__seg',label);
      state.mode=controls.full?.closest('.ptp__scroll')?.querySelector('.ptp__hint')?.textContent;
      break;
    case 'actor':
      controls.create=button('.lens-actions','New camera');
      controls.cancel=button('.lens-actions','Discard edits');
      controls.save=button('.lens-actions','Save cameras');
      state.count=el('.lens-camera-picker select')?.options.length || 0;
      break;
    case 'effects':
      controls.text=el('.effects-files textarea[aria-label="Effect source"]');
      controls.save=button('.effects-files','Save file');
      controls.discard=button('.effects-files','Discard and reload');
      state.rejected=!!el('.effects-files [role=alert]');
      break;
    case 'generate':
      controls.seed=el('.map-generator input[inputmode=numeric]');
      controls.bake=button('.map-generator','Generate map');
      controls.players=el('.map-generator input[type=range]');
      state.count=el('.map-generator output')?.textContent;
      state.invalid=!!el('.map-generator')?.textContent.includes('Enter a seed between');
      break;
    case 'project_import':
      [controls.source,controls.dest]=all('.project-port input');
      controls.scale=el('.port-options input');
      controls.scan=button('.project-port','Scan project');
      controls.convert=button('.project-port','Import project');
      state.scanned=!!el('.port-counts') && el('.project-port').textContent.toLowerCase().includes('godot');
      break;
  }
  for(const [key,node] of Object.entries(controls)){
    state[key]=enabled(node);
    if (!node) continue;
    if (node.matches('input,textarea') && !['source','dest','draft'].includes(key))
      state[key+'Value']=node.value;
    if (node.matches('[aria-pressed=true],[aria-checked=true],.is-on'))state.selected=key;
  }
  if(args.control){
    const node=controls[args.control];
    if(!enabled(node)) return {accepted:false};
    if(args.text!==undefined){
      const proto=node.tagName==='TEXTAREA'?HTMLTextAreaElement.prototype:HTMLInputElement.prototype;
      Object.getOwnPropertyDescriptor(proto,'value').set.call(node,args.text);
      node.dispatchEvent(new Event('input',{bubbles:true}));
    }else node.click();
    return {accepted:true};
  }
  return state;
}
"""


def check(call, until, frame, project):
    def read(**kw):
        return call('reviewer_controls', action='one', view=view, **kw)

    def wait(**expected):
        def ready():
            current = read()
            return current if all(current.get(k) == v for k,v in expected.items()) else None
        return until(ready, view + ' ' + ','.join(expected))

    def open_panel(identity, **expected):
        nonlocal view
        view = identity
        request = call('editor_ui', panel=view)['request']
        until(lambda: (s := call('editor_ui_state')).get('request') == request and s.get('done')
              and s.get('ok') and 'panel' in s['applied'], view)
        return wait(**expected)

    def act(key, text=None):
        params = {} if text is None else {'text': text}
        assert read(control=key, **params)['accepted'], (view,key)

    view = ''
    open_panel('agent', draft=True, length=0)
    act('draft', 'é' * 10001)
    wait(oversize=True, canSend=False, length=10001)
    act('draft', '')
    wait(oversize=False, canSend=False, length=0)
    print('PASS agent UTF-8 draft limit and clear, no request sent')

    open_panel('animation_assets', model=True, suggest=False)
    act('model', 'content/absent-skeleton.gltf')
    wait(suggest=True)
    act('suggest')
    wait(rejected=True, mappings=0, model=True)
    act('model', '')
    wait(suggest=False, modelValue='')
    print('PASS animation_assets missing skeleton rejected, draft cleared')

    for name in ['animation_graph','animation_rig']:
        open_panel(name, name=True)
        act('name', 'bad/name')
        wait(create=False, nameValue='bad/name')
        act('name', 'verify_'+name)
        wait(create=True)
        act('create')
        start=wait(graph='verify_'+name, model=True, failed=False)
        if name == 'animation_graph':
            act('model', 'content/preview-only.glb')
            wait(undo=True, modelValue='content/preview-only.glb')
            act('undo')
            wait(redo=True, modelValue=start['modelValue'])
        else:
            wait(node=True)
            act('node')
            wait(unit=True)
            previous=read()['units']
            act('unit')
            wait(units=previous+1, undo=True)
            act('undo')
            wait(units=previous, redo=True, undo=True)
            act('undo')
            wait(units=start['units'], redo=True)
        print('PASS', name, 'reject unsafe name, create graph, draft edit and undo')

    open_panel('assets', open=True)
    act('open')
    wait(folder=True, create=False)
    act('folder','cancel-folder')
    wait(create=True, cancel=True)
    act('cancel')
    wait(folder=False)
    assert not (project/'content'/'cancel-folder').exists()
    print('PASS assets folder validation and cancel without creation')

    state=open_panel('animation_attachments', add=True)
    act('add')
    wait(children=state['children']+1, child=True, revert=True)
    act('child','content/preview-child.glb')
    wait(childValue='content/preview-child.glb')
    act('revert')
    wait(add=True, children=state['children'], revert=False)
    print('PASS animation_attachments child model draft reverted')

    state=open_panel('branding', color=True)
    act('color','#3060ab')
    wait(swatchValue='#3060ab', save=True, discard=True)
    act('discard')
    wait(colorValue=state['colorValue'], save=False, discard=False)
    print('PASS branding color swatch and discard')

    state=open_panel('build', pack=True)
    level='8' if state['packValue']!='8' else '11'
    act('pack',level)
    wait(packValue=level, level=level, apply=True)
    act('pack',state['packValue'])
    wait(packValue=state['packValue'], level=state['level'], apply=False)
    print('PASS build compression draft and original setting restored')

    open_panel('console', errors=True, every=True)
    act('errors')
    wait(selected='errors', other=0)
    act('query','unmatched-log-line-47')
    wait(queryValue='unmatched-log-line-47', rows=0)
    act('query','')
    act('every')
    wait(selected='every', queryValue='')
    print('PASS console errors and text filter reset')

    state=open_panel('fields', erase=True, add=True)
    act('erase')
    wait(selected='erase', value=False)
    act('set')
    wait(selected='set', value=True)
    act(state['selected'])
    wait(selected=state['selected'])
    print('PASS fields erase and set modes, value editor and restore')

    state=open_panel('fog', full=True, explored=True)
    target='full' if state['selected']!='full' else 'explored'
    act(target)
    assert wait(selected=target)['mode'] != state['mode']
    act(state['selected'])
    wait(selected=state['selected'], mode=state['mode'])
    print('PASS fog mode readback and restore')

    state=open_panel('actor', create=True)
    act('create')
    wait(count=state['count']+1, save=True, cancel=True)
    act('cancel')
    wait(create=True, count=state['count'], save=False, cancel=False)
    print('PASS actor lens record draft and discard')

    state=open_panel('effects', text=True)
    path=project/'fx'/'fx.json'
    original=path.read_bytes() if path.exists() else None
    act('text','{"broken":')
    wait(save=True)
    act('save')
    wait(rejected=True, discard=True, text=True)
    assert (path.read_bytes() if path.exists() else None) == original
    act('discard')
    wait(textValue=state['textValue'], text=True, rejected=False, save=False)
    print('PASS effects malformed event file rejected, persisted source unchanged, reload')

    state=open_panel('generate', bake=True)
    act('seed','99999999999999999999')
    wait(seedValue='99999999999999999999')
    act('bake')
    wait(invalid=True)
    act('seed',state['seedValue'])
    players='2' if state['count']!='2' else '3'
    act('players',players)
    wait(count=players)
    act('players',state['count'])
    wait(count=state['count'], seedValue=state['seedValue'])
    print('PASS generate rejected overflowing seed, player count and seed restored')

    source=project.parent/'test-godot'
    source.mkdir()
    (source/'project.godot').write_text('config_version=5\n[application]\nconfig/name="Test"\n',encoding='utf-8')
    dest=project.parent/'test-output'
    open_panel('project_import', source=True, scan=False)
    act('source',str(source))
    wait(scan=True)
    act('scan')
    wait(scanned=True, dest=True)
    act('dest',str(dest))
    wait(convert=True)
    act('scale','0')
    wait(convert=False, scaleValue='0')
    act('scale','1')
    wait(convert=True)
    act('source','')
    wait(scanned=False, convert=False, scan=False)
    act('dest','')
    assert not dest.exists()
    print('PASS project_import Godot scan, invalid scale, source invalidation, no conversion')
