"""Native Studio WebView and GameCore acceptance on a disposable workshop."""
import json
import subprocess

WIDGETS = """
if (args.action === 'workshop') {
  const input = document.querySelector('.insp-field input[aria-label="Maximum force (N)"]');
  if (input && !input.disabled) {
    if (args.command === 'show') input.scrollIntoView({block:'center'});
    if (args.command === 'edit') {
      input.focus();
      Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, 'value').set.call(input, '123');
      input.dispatchEvent(new Event('input',{bubbles:true}));
    }
    if (args.command === 'commit') input.blur();
  }
  return {
    titles: [...document.querySelectorAll('.insp-comp__title')].map(e=>e.textContent.trim()),
    force: input && !input.disabled ? input.value : null
  };
}
"""


def check(call, until, frame, project, consumer):
    def controls(command='inspect'):
        return call('reviewer_controls', action='workshop', command=command)

    file = project / 'maps/workshop.json'
    entities = json.loads(file.read_bytes())['entities']
    call('editor_ui', panel='inspector')
    seen = set()
    for index in (0, 1, 3, 2):
        call('editor_select', kind='entity', index=index)
        expected = {key.upper() for key in entities[index]['components']}
        until(lambda: expected.issubset(controls()['titles']), 'inspector cards for entity ' + str(index))
        seen.update(expected)
    assert len(seen) == 11
    print('PASS 11 live Inspector cards', flush=True)
    ref = dict(entityId='entity:2', componentId='Polaris')
    initial = call('mechanic_get', **ref)
    assert initial['config']['maxForceN'] == 75
    until(lambda: controls('show')['force'] == '75', 'initial magnetic force')
    call('mechanic_set', **ref, map=initial['map'], revision=initial['revision'], patch={'maxForceN': 110})
    until(lambda: controls()['force'] == '110', 'MCP edit in Inspector')
    controls('edit')
    until(lambda: controls()['force'] == '123', 'Inspector draft')
    controls('commit')
    until(lambda: call('mechanic_get', **ref)['config']['maxForceN'] == 123, 'Inspector commit in MCP')
    call('map_save')
    assert json.loads(file.read_bytes())['entities'][2]['components']['Polaris']['maxForceN'] == 123
    controls('show')
    frame('workshop')
    subprocess.run([consumer, project, '123'], check=True, timeout=60)
    print('PASS MCP, Inspector, saved map and GameCore', flush=True)
