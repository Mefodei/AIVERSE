import test from 'node:test';
import assert from 'node:assert/strict';
import { fileURLToPath } from 'node:url';
import {
  applyMenuContributions, contributeMenuItem, contributeSlot, contributionRevision, disposeOwner,
  overrideMenuItem, overridePart, ownerLabel, ownerPartChanges, partChanges, partPlan, setOwnerLabel, slotContributions,
  subscribeContributions
} from '../src/contributions.ts';
import { knownPart, knownSlot, STUDIO_SLOTS } from '../src/studioSurfaces.ts';

const noop = () => {};
const builtin = () => [{
  id: 'edit', label: 'Edit', items: () => [
    { id: 'undo', label: 'Undo', onSelect: noop },
    { id: 'dup', label: 'Duplicate', onSelect: noop },
    { id: 'del', label: 'Delete', disabled: false, onSelect: noop },
    { id: 'look', label: 'Appearance', onSelect: noop, children: [{ id: 'dark', label: 'Dark theme', onSelect: noop }] },
  ],
}];
const ids = menus => menus[0].items().map(i => i.id);

test('plugins add items to menus and submenus in the requested place', () => {
  const ran = [];
  const a = contributeMenuItem('vision-sdk', 'edit', { id: 'review', label: 'Review', after: 'undo', run: () => ran.push('review') });
  const b = contributeMenuItem('vision-sdk', 'edit', { id: 'last', label: 'Last', run: noop });
  const c = contributeMenuItem('vision-sdk', 'edit/look', { id: 'contrast', label: 'High contrast', before: 'dark', checked: () => true, run: noop });
  const menus = applyMenuContributions(builtin());
  assert.deepEqual(ids(menus), ['undo', 'vision-sdk:review', 'dup', 'del', 'look', 'vision-sdk:last']);
  const look = menus[0].items().find(i => i.id === 'look');
  assert.deepEqual(look.children.map(i => i.id), ['vision-sdk:contrast', 'dark']);
  assert.equal(look.children[0].checked, true);
  menus[0].items()[1].onSelect();
  assert.deepEqual(ran, ['review']);
  for (const d of [a, b, c]) d.dispose();
  assert.deepEqual(ids(applyMenuContributions(builtin())), ['undo', 'dup', 'del', 'look']);
});

test('plugins rename, disable and hide built-in items but cannot enable them', () => {
  const o1 = overrideMenuItem('vision-sdk', 'edit/dup', { label: 'Clone' });
  const o2 = overrideMenuItem('vision-sdk', 'edit/undo', { hidden: true });
  const o3 = overrideMenuItem('vision-sdk', 'edit/del', { disabled: true });
  const o4 = overrideMenuItem('vision-sdk', 'edit/look/dark', { hidden: true });
  let items = applyMenuContributions(builtin())[0].items();
  assert.deepEqual(items.map(i => i.id), ['dup', 'del', 'look']);
  assert.equal(items[0].label, 'Clone');
  assert.equal(items[1].disabled, true);
  assert.deepEqual(items[2].children, []);
  for (const d of [o1, o2, o3, o4]) d.dispose();
  const disabled = [{ id: 'edit', label: 'Edit', items: () => [{ id: 'del', label: 'Delete', disabled: true, onSelect: noop }] }];
  const o5 = overrideMenuItem('vision-sdk', 'edit/del', { disabled: false });
  items = applyMenuContributions(disabled)[0].items();
  assert.equal(items[0].disabled, true);
  o5.dispose();
});

test('slots keep order, and disposing an owner removes all of its contributions', () => {
  contributeSlot('vision-sdk', 'inspector.sections', { id: 'b', order: 2, render: () => 'B' });
  contributeSlot('studio', 'inspector.sections', { id: 'a', order: 1, render: () => 'A' });
  contributeMenuItem('vision-sdk', 'edit', { id: 'x', label: 'X', run: noop });
  overrideMenuItem('vision-sdk', 'edit/undo', { hidden: true });
  assert.deepEqual(slotContributions('inspector.sections').map(e => e.key), ['studio:a', 'vision-sdk:b']);
  let calls = 0;
  const stop = subscribeContributions(() => calls++);
  const before = contributionRevision();
  disposeOwner('vision-sdk');
  assert.equal(calls, 1);
  assert.ok(contributionRevision() > before);
  assert.deepEqual(slotContributions('inspector.sections').map(e => e.key), ['studio:a']);
  assert.deepEqual(ids(applyMenuContributions(builtin())), ['undo', 'dup', 'del', 'look']);
  disposeOwner('studio');
  disposeOwner('vision-sdk');
  assert.equal(calls, 2);
  stop();
});

test('invalid owners, ids and duplicates are rejected', () => {
  assert.throws(() => contributeMenuItem('Vision', 'edit', { id: 'a', label: 'A', run: noop }), /owner/);
  assert.throws(() => contributeMenuItem('vision-sdk', '../edit', { id: 'a', label: 'A', run: noop }), /menu path/);
  assert.throws(() => contributeMenuItem('vision-sdk', 'edit', { id: 'a b', label: 'A', run: noop }), /item id/);
  assert.throws(() => contributeMenuItem('vision-sdk', 'edit', { id: 'a', label: '', run: noop }), /label/);
  assert.throws(() => overrideMenuItem('vision-sdk', 'edit', { hidden: true }), /item path/);
  assert.throws(() => contributeSlot('vision-sdk', 'bad slot', { id: 'a', render: noop }), /slot id/);
  const d = contributeMenuItem('vision-sdk', 'edit', { id: 'a', label: 'A', run: noop });
  assert.throws(() => contributeMenuItem('vision-sdk', 'edit', { id: 'a', label: 'A', run: noop }), /Duplicate/);
  d.dispose();
  d.dispose();
});

test('parts: wraps compose inner-first by order, the last replace wins, hide wins over all', () => {
  const wrapA = overridePart('vision-sdk', 'inspector.component', { id: 'a', order: 5, wrap: (p, inner) => ['a', inner] });
  const wrapB = overridePart('hospital-sdk', 'inspector.component', { id: 'b', order: 1, wrap: (p, inner) => ['b', inner] });
  const r1 = overridePart('vision-sdk', 'inspector.component', { id: 'r1', replace: () => 'r1' });
  const r2 = overridePart('hospital-sdk', 'inspector.component', { id: 'r2', replace: (p, original) => ['r2', original] });
  let plan = partPlan('inspector.component');
  assert.equal(plan.hidden, false);
  assert.equal(plan.replace.key, 'hospital-sdk:r2');
  assert.deepEqual(plan.wraps.map(w => w.key), ['hospital-sdk:b', 'vision-sdk:a']);
  const hide = overridePart('vision-sdk', 'inspector.component', { id: 'h', hidden: true });
  assert.equal(partPlan('inspector.component').hidden, true);
  hide.dispose();
  disposeOwner('hospital-sdk');
  plan = partPlan('inspector.component');
  assert.equal(plan.replace.key, 'vision-sdk:r1');
  assert.deepEqual(plan.wraps.map(w => w.key), ['vision-sdk:a']);
  wrapA.dispose(); r1.dispose(); wrapB.dispose(); r2.dispose();
  assert.deepEqual(partPlan('inspector.component'), { hidden: false, wraps: [] });
});

test('parts: unknown or protected parts, bad overrides and duplicates are refused', () => {
  assert.throws(() => overridePart('vision-sdk', 'nope.part', { id: 'x', hidden: true }), /Unknown Studio part/);
  assert.throws(() => overridePart('vision-sdk', 'window.plugin_manager', { id: 'x', hidden: true }), /cannot be changed/);
  assert.throws(() => overridePart('vision-sdk', 'statusbar', { id: 'x' }), /exactly one/);
  assert.throws(() => overridePart('vision-sdk', 'statusbar', { id: 'x', hidden: true, wrap: () => null }), /exactly one/);
  const d = overridePart('vision-sdk', 'window.console', { id: 'x', hidden: true });
  assert.throws(() => overridePart('vision-sdk', 'window.console', { id: 'x', hidden: true }), /Duplicate/);
  d.dispose();
  assert.ok(knownPart('window.facial_rig') && knownPart('hierarchy.toolbar') && !knownPart('window.'));
  assert.ok(knownSlot('inspector.sections').frames && !knownSlot('hierarchy.row').frames);
  assert.equal(new Set(STUDIO_SLOTS.map(s => s.id)).size, STUDIO_SLOTS.length);
});

test('every catalogued slot and part is placed in a built-in window', async () => {
  const { readFileSync, readdirSync } = await import('node:fs');
  const files = [];
  const walk = dir => { for (const e of readdirSync(dir, { withFileTypes: true })) {
    const p = dir + '/' + e.name;
    if (e.isDirectory()) walk(p); else if (p.endsWith('.tsx')) files.push(readFileSync(p, 'utf8'));
  } };
  walk(fileURLToPath(new URL('../src', import.meta.url)));   // .pathname gives /C:/... on Windows
  const all = files.join('\n');
  const { STUDIO_PARTS } = await import('../src/studioSurfaces.ts');
  for (const s of STUDIO_SLOTS) assert.ok(all.includes('slot="' + s.id + '"'), 'slot not placed: ' + s.id);
  for (const p of STUDIO_PARTS) if (p.id !== 'window.<kind>') assert.ok(all.includes('part="' + p.id + '"'), 'part not placed: ' + p.id);
  assert.ok(all.includes("part={'window.'+panel}"));
});

test('part changes and owner labels name the plugin behind a replaced or wrapped window', () => {
  assert.equal(ownerLabel('human-creator'), 'human-creator');
  setOwnerLabel('human-creator', 'Human Creator 0.1.0');
  const r = overridePart('human-creator', 'window.console', { id: 'replace', replace: () => 'mine' });
  const w = overridePart('vision-sdk', 'window.console', { id: 'wrap', wrap: (p, inner) => inner });
  const h = overridePart('human-creator', 'window.inspector', { id: 'hide', hidden: true });
  assert.deepEqual(partChanges('window.console').map(c => c.owner + ':' + c.change).sort(),
    ['human-creator:replace', 'vision-sdk:wrap']);
  assert.deepEqual(ownerPartChanges('human-creator'),
    [{ part: 'window.console', change: 'replace' }, { part: 'window.inspector', change: 'hide' }]);
  assert.equal(ownerLabel('human-creator'), 'Human Creator 0.1.0');
  disposeOwner('human-creator');
  assert.deepEqual(ownerPartChanges('human-creator'), []);
  assert.deepEqual(partChanges('window.console').map(c => c.change), ['wrap']);
  w.dispose(); r.dispose(); h.dispose();
  assert.deepEqual(partChanges('window.console'), []);
});
