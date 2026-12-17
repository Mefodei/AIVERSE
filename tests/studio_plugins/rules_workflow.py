"""Rules panel acceptance on the temporary project used by project_compatibility."""
import json

WIDGETS = """
if (args.action === 'rules') {
  const section = document.querySelector('.rules__section select');
  const box = document.querySelector('.rules__rawbox');
  const input = box?.querySelector('textarea');
  const [save, discard] = box?.querySelectorAll('button') ?? [];
  if (args.section && section && !section.disabled) {
    section.value = args.section;
    section.dispatchEvent(new Event('change', {bubbles:true}));
  }
  if (args.text !== undefined && input && !input.disabled) {
    Object.getOwnPropertyDescriptor(HTMLTextAreaElement.prototype, 'value').set.call(input, args.text);
    input.dispatchEvent(new Event('input', {bubbles:true}));
  }
  if (args.save) save?.click();
  if (args.discard) discard?.click();
  return {section:section?.value, ready:!!section && !section.disabled, text:input?.value,
          invalid:input?.getAttribute('aria-invalid') === 'true',
          canSave:!!save && !save.disabled, canDiscard:!!discard && !discard.disabled};
}
"""


def check(call, until, project):
    def widget(**fields):
        return call('reviewer_controls', action='rules', **fields)

    def select(section):
        until(lambda: widget()['ready'], 'Rules navigation')
        widget(section=section)

        def loaded():
            row = widget()
            if row.get('section') == section and row.get('text') and not row['canSave']:
                return row['text']
        return json.loads(until(loaded, 'Rules ' + section))

    def saved(field, value):
        widget(text=json.dumps(value))
        until(lambda: widget()['canSave'], 'editable ' + field)
        widget(save=True)
        until(lambda: widget()['ready'] and not widget()['canSave'], 'saved ' + field)
        return json.loads(path.read_text(encoding='utf-8'))

    path = project / 'rules.json'
    before = path.read_bytes()
    call('editor_ui', panel='rules')
    original = select('global')
    assert 'types' not in original and 'triggers' not in original
    widget(text='{')
    until(lambda: widget()['invalid'], 'invalid Rules JSON')
    state = widget()
    assert not state['canSave'] and state['canDiscard']
    widget(discard=True)
    until(lambda: widget().get('text') and not widget()['invalid'] and widget()['ready'], 'discard draft')
    assert path.read_bytes() == before
    assert saved('global', dict(original, supplyCap=123))['supplyCap'] == 123
    triggers = select('triggers')
    assert isinstance(triggers, list)
    triggers.append({'id': 'grant', 'event': {'type': 'start'}, 'forEachPlayer': True,
                     'actions': [{'type': 'give', 'resource': 'credits', 'amount': 7}]})
    assert saved('triggers', triggers)['triggers'] == triggers
    assert isinstance(select('damageTable'), dict)
    damage = {'strike': {'plate': 0.75}}
    assert saved('damageTable', damage)['damageTable'] == damage
    document = select('document')
    assert 'driver' in document['types'] and document['supplyCap'] == 123
    assert document['damageTable'] == damage and document['triggers'] == triggers
    result = saved('document', dict(document, supplyCap=124))
    assert result['supplyCap'] == 124 and result['types'] == document['types']
    assert select('global')['supplyCap'] == 124
    print('PASS Rules invalid draft, discard, globals, triggers, damage table and full document')
