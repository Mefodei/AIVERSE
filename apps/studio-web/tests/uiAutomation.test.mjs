import test from 'node:test';
import assert from 'node:assert/strict';
import { parseUiAutomation, pickOption, sameName, isModelDropdown, registerUiAction, uiActionHandler, runUiAutomation } from '../src/uiAutomation.ts';

test('editor_ui payloads are validated before any DOM work', () => {
  assert.deepEqual(parseUiAutomation({ request: 3, panel: 'modeling', view: 'Workbench', model: 'robot' }),
    { request: 3, panel: 'modeling', view: 'Workbench', model: 'robot' });
  assert.deepEqual(parseUiAutomation({ request: 4, choose: [{ label: 'Licence', value: 'CC0-1.0' }, { label: 'Pack', value: '' }] }),
    { request: 4, choose: [{ label: 'Licence', value: 'CC0-1.0' }, { label: 'Pack', value: '' }] });
  for (const bad of [null, 'x', {}, { request: 0 }, { request: 1.5 }, { request: 1, panel: '' }, { request: 1, view: 7 },
    { request: 1, choose: {} }, { request: 1, choose: [{ label: '', value: 'a' }] }, { request: 1, choose: [{ label: 'a' }] },
    { request: 1, model: 'x'.repeat(201) }, { request: 1, choose: Array.from({ length: 17 }, () => ({ label: 'a', value: 'b' })) }])
    assert.equal(parseUiAutomation(bad), null, JSON.stringify(bad));
});

test('names match the way a person reads them', () => {
  assert.ok(sameName('  Model   asset ', 'model asset'));
  assert.ok(!sameName('Model', 'Model asset'));
  assert.ok(isModelDropdown('Model') && isModelDropdown('Model asset') && !isModelDropdown('Model pack'));
});

test('an option is chosen by value first, then by visible text', () => {
  const options = [{ value: '', label: 'Choose model' }, { value: 'robot', label: 'Robot (v2)' }, { value: 'Robot (v2)', label: 'Other' }];
  assert.equal(pickOption(options, 'robot'), 'robot');
  assert.equal(pickOption(options, 'Robot (v2)'), 'Robot (v2)');
  assert.equal(pickOption(options, 'choose MODEL'), '');
  assert.equal(pickOption(options, 'missing'), null);
});

test('agent tool actions are validated like the rest of the request', () => {
  assert.deepEqual(parseUiAutomation({ request: 5, panel: 'effects', action: { tool: 'fx_preview', args: { effect: 'blast', loop: true } } }),
    { request: 5, panel: 'effects', action: { tool: 'fx_preview', args: { effect: 'blast', loop: true } } });
  assert.deepEqual(parseUiAutomation({ request: 6, action: { tool: 'view_lighting' } }),
    { request: 6, action: { tool: 'view_lighting', args: {} } });
  for (const action of [null, 'fx_preview', {}, { tool: '' }, { tool: 'Fx' }, { tool: 'fx preview' }, { tool: 'x'.repeat(65) },
    { tool: 'fx_preview', args: [] }, { tool: 'fx_preview', args: 'a' }, { tool: 'fx_preview', args: { text: 'x'.repeat(300 * 1024) } }])
    assert.equal(parseUiAutomation({ request: 1, action }), null, JSON.stringify(action)?.slice(0, 80));
});

test('a mounted panel serves its tool until it unmounts', () => {
  const first = () => 'first', second = () => 'second';
  const dropFirst = registerUiAction('material_preview', first);
  assert.equal(uiActionHandler('material_preview'), first);
  const dropSecond = registerUiAction('material_preview', second);
  dropFirst(); // a stale cleanup does not remove the newer panel
  assert.equal(uiActionHandler('material_preview'), second);
  dropSecond();
  assert.equal(uiActionHandler('material_preview'), undefined);
});

test('editor_ui runs the action and reports its state or its refusal', async () => {
  globalThis.document ??= { querySelectorAll: () => [] };
  const host = { window: 'main', showPanel: () => true };
  const drop = registerUiAction('view_lighting', args => ({ preview: true, time: args.time }));
  const ok = await runUiAutomation({ request: 7, action: { tool: 'view_lighting', args: { time: 0.25 } } }, host, 200);
  assert.equal(ok.ok, true);
  assert.deepEqual(ok.applied, ['action:view_lighting']);
  assert.equal(ok.action, 'view_lighting');
  assert.deepEqual(ok.state, { preview: true, time: 0.25 });
  drop();
  const refused = registerUiAction('fx_preview', () => { throw Error('Save or discard the Effects panel edits first'); });
  const bad = await runUiAutomation({ request: 8, action: { tool: 'fx_preview', args: {} } }, host, 200);
  assert.equal(bad.ok, false);
  assert.equal(bad.error, 'Save or discard the Effects panel edits first');
  assert.equal(bad.action, 'fx_preview');
  refused();
  const missing = await runUiAutomation({ request: 9, action: { tool: 'fx_preview', args: {} } }, host, 120);
  assert.equal(missing.ok, false);
  assert.match(missing.error, /No fx_preview handler/);
});
