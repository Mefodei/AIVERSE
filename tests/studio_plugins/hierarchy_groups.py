"""Road Circuit WebView check for project_compatibility.py --hierarchy."""

WIDGETS = """
if (args.action === 'hierarchy') {
  const all = selector => [...document.querySelectorAll(selector)];
  const groups = all('.hier__group[data-reference-target=owner]');
  const rows = all('.hier__row[data-id]');
  const owner = groups[0];
  const menu = all('.au-menu__label');
  const flag = name => owner?.querySelector('button[aria-label^="'+name+'"]');
  switch(args.command) {
    case 'group': {
      const select = document.querySelector('.hier__grouping select');
      select.value = 'owner-type';
      select.dispatchEvent(new Event('change', {bubbles:true}));
      break;
    }
    case 'hide': flag('Hide group')?.click(); break;
    case 'lock': flag('Lock group')?.click(); break;
    case 'row':
    case 'open':
      (args.command==='row'?rows[0]:owner).dispatchEvent(new MouseEvent('contextmenu',
        {bubbles:true,cancelable:true,clientX:120,clientY:180}));
      break;
    case 'item':
      menu.find(el => el.textContent === args.label)?.closest('button')?.click();
      break;
  }
  return {groups:groups.length, rows:rows.length, menu:menu.map(el=>el.textContent),
    grouped:!!document.querySelector('.hier__grouping select'),
    inspector:document.querySelector('.insp__meta span')?.textContent||'',
    selected:rows.filter(r=>r.getAttribute('aria-selected')==='true').length,
    hidden:rows.filter(r=>r.classList.contains('is-hidden')).length,
    locked:rows.filter(r=>r.querySelector('[aria-label="Unlock picking"]')).length,
    owner:owner?.querySelector('button[aria-expanded]')?.getAttribute('aria-label')||'',
    canHide:!!flag('Hide group'), canLock:!!flag('Lock group')};
}
"""


def check(call, until, frame):
    def inspect(command='read', label=''):
        return call('reviewer_controls', action='hierarchy', command=command, label=label)

    call('editor_ui', panel='inspector')
    call('editor_ui', panel='hierarchy')
    until(lambda: inspect()['grouped'] and inspect()['rows'] == 5, 'Road Circuit hierarchy')
    inspect('group')
    until(lambda: inspect()['groups'] == 4 and inspect()['canHide'], 'four owner groups')
    inspect('hide')
    until(lambda: inspect()['hidden'] == 2, 'two hidden objects')
    until(lambda: inspect()['canLock'], 'lock control')
    inspect('lock')
    until(lambda: inspect()['locked'] == 2, 'two locked objects')
    frame('hierarchy-flags')
    inspect('open')
    until(lambda: 'Change owner' in inspect()['menu'] and 'Change type' in inspect()['menu'], 'owner menu')
    inspect('item', 'Change owner')
    until(lambda: 'Neutral' in inspect()['menu'], 'owner submenu')
    frame('hierarchy-menu')
    inspect('item', 'Neutral')
    until(lambda: inspect()['hidden'] == 0 and inspect()['locked'] == 0, 'former owner flags released')
    result = inspect()
    assert result['groups'] == 4 and result['rows'] == 5 and 'Neutral' in result['owner'], result
    frame('hierarchy-neutral')
    print('PASS Road Circuit owner group, hide and lock 2/5, assign both to neutral, release previous group flags')
    inspect('row')
    until(lambda: 'Open type in Rules' in inspect()['menu'] and inspect()['inspector'] == 'driver', 'driver Inspector')
    inspect('item', 'Change type')
    until(lambda: any(t.endswith('truck_red') for t in inspect()['menu']), 'truck type submenu')
    inspect('item', next(t for t in inspect()['menu'] if t.endswith('truck_red')))
    until(lambda: inspect()['inspector'] == 'truck_red', 'changed type in Inspector')
    inspect('row')
    until(lambda: 'Select all of this type' in inspect()['menu'], 'type selection menu')
    inspect('item', 'Select all of this type')
    until(lambda: inspect()['selected'] == 2, 'both trucks selected')
    frame('hierarchy-multiselect')
    print('PASS changed driver to truck_red, Inspector refresh, select all 2 matching rows')
