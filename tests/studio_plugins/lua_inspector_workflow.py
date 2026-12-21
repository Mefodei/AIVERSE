"""Exercise Lua inspector controls in a disposable Road Circuit project."""
WIDGETS = r"""
if (args.action === 'inspectLua') {
  const all = selector => [...document.querySelectorAll(selector)];
  const rows = all('.hier__row[data-id]');
  const section = all('section').find(el => el.querySelector(':scope > header > h3')?.textContent?.trim() === 'Lua');
  const buttons = [...(section?.querySelectorAll('button') ?? [])];
  const btn = name => buttons.find(b => b.textContent.trim() === name);
  const area = section?.querySelector('textarea');
  const range = section?.querySelector('input[type=range]');
  const number = section?.querySelector('input[type=number]');
  const set = (input, value) => {
    const proto = input instanceof HTMLTextAreaElement ? HTMLTextAreaElement.prototype : HTMLInputElement.prototype;
    Object.getOwnPropertyDescriptor(proto,'value').set.call(input,value);
    input.dispatchEvent(new Event('input',{bubbles:true}));
    input.dispatchEvent(new Event('change',{bubbles:true}));
  };
  if (args.command==='select' && rows[0]) rows[0].click();
  if (args.command==='show') section?.scrollIntoView({block:'center'});
  if (args.command==='health' && range) set(range,'43');
  if (args.command==='palette' && area) set(area,area.value.replace("kind='slider'", "kind='color',key='tint',label='Tint'},{kind='slider'"));
  const color=section?.querySelector('input[type=color]');
  if(args.command==='tint' && color)set(color,'#0080ff');
  if (args.command==='click')btn(args.label)?.click();
  const values = [...(section?.querySelectorAll('input[type=number]')??[])].map(e=>Number(e.value));
  return {rows:rows.length,selected:rows.filter(r=>r.getAttribute('aria-selected')==='true').length,
    section:!!section,editing:!!area,example:!!area?.value.includes('function inspector(ctx)'),tinted:!!area?.value.includes('Tint'),
    buttons:buttons.map(b=>b.textContent.trim()).filter(Boolean),canSave:!!btn('Save')&&!btn('Save').disabled,
    health:range?.value??'',number:number?.value??'',color:color?.value??'',values,
    alertText:section?.querySelector('[role=alert]')?.textContent?.slice(0,100) || '',
    overflow: Math.max(document.documentElement.scrollHeight-innerHeight,document.documentElement.scrollWidth-innerWidth)};
}
"""
def check(call,until,frame,project,desktop=None):
    def inspect(command='read',label=''):
        return call('reviewer_controls',action='inspectLua',command=command,label=label)
    def wait(check,desc):
        return until(lambda: check(inspect()), desc)
    call('editor_ui',panel='inspector')
    if desktop is not None:
        # A background WebView rejects hierarchy selection through InputFlow.
        desktop.hierarchy(call, select_only=True)
    else:
        call('editor_ui',panel='hierarchy')
        wait(lambda s:s['rows']==5,'road objects')
        inspect('select')
    wait(lambda s:s['selected']==1,'one selected road object')
    wait(lambda s:'Edit Lua' in s['buttons'],'editable Lua inspector')
    print('PASS Road Circuit selected, Edit Lua visible',flush=True)
    inspect('click','Edit Lua')
    wait(lambda s:s['example'] and s['canSave'],'project template')
    inspect('show')
    frame('lua-template')
    inspect('click','Save')
    wait(lambda s:'Reset Health' in s['buttons'] and not s['editing'],'template saved')
    files=list((project/'editor/inspectors').glob('*.lua'))
    assert len(files)==1 and "function inspector(ctx)" in files[0].read_text(encoding='utf-8')
    print('PASS template authoring, native journal, reload',flush=True)
    inspect('click','Reset Health')
    wait(lambda s:s.get('health')=='100' and s.get('number')=='100','Lua action')
    inspect('health')
    wait(lambda s:s.get('health')=='43' and s.get('number')=='43','slider commit')
    print('PASS Lua action 100 and range edit 43',flush=True)
    inspect('click','Edit Lua')
    wait(lambda s:s['example'],'reopen')
    inspect('palette')
    wait(lambda s:s['tinted'] and s['canSave'],'palette source')
    inspect('click','Save')
    wait(lambda s:bool(s.get('color')) and not s['editing'],'palette saved')
    assert "kind='color'" in files[0].read_text(encoding='utf-8')
    inspect('tint')
    wait(lambda s:s.get('color')=='#0080ff' and s['values'][:4]==[0,0.502,1,1],'RGBA commit')
    inspect('show')
    frame('lua-controls')
    state=inspect()
    print('PASS RGBA #0080ff and alpha 1, inspector edit, root overflow px',state['overflow'],flush=True)
    assert state['overflow']<=0 and not state['alertText']
    inspect('click','Edit Lua')
    wait(lambda s:s['tinted'],'third open')
    external=files[0].read_bytes()+b'\n-- external edit\n'
    files[0].write_bytes(external)
    inspect('palette')
    wait(lambda s:s['canSave'],'draft after external change')
    inspect('click','Save')
    wait(lambda s:'changed' in s['alertText'] and s['editing'],'conflict')
    assert files[0].read_bytes()==external
    print('PASS concurrent external file preserved, unsaved draft retained',flush=True)
