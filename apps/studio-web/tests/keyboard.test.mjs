import test from 'node:test';
import assert from 'node:assert/strict';
import { keyLabels, shortcutKey } from '../src/keyboard.ts';

test('shortcuts use the physical key, independent of keyboard layout', () => {
  assert.equal(shortcutKey({ code: 'KeyW', key: 'ц' }), 'w');
  assert.equal(shortcutKey({ code: 'KeyF', key: 'а' }), 'f');
  assert.equal(shortcutKey({ code: 'KeyZ', key: 'Я' }), 'z');
  assert.equal(shortcutKey({ code: 'Digit1', key: '!' }), '1');
  assert.equal(shortcutKey({ code: 'ArrowDown', key: 'ArrowDown' }), 'arrowdown');
  assert.equal(shortcutKey({ code: 'Home', key: 'Home' }), 'home');
  assert.equal(shortcutKey({ key: 'Delete' }), 'delete');
});

test('key hints name the keys of the platform', () => {
  const labels = text => [keyLabels(text, 'MacIntel'), keyLabels(text, 'Win32')];
  assert.deepEqual(labels('Step one tick (⌥⌘P)'), ['Step one tick (⌥⌘P)', 'Step one tick (Ctrl+Alt+P)']);
  assert.equal(keyLabels('⌘1…⌘7', 'Linux x86_64'), 'Ctrl+1…Ctrl+7');
  assert.equal(keyLabels('(⌥1…9 go, ⌥⇧1…9 store)', 'Win32'), '(Alt+1…9 go, Alt+Shift+1…9 store)');
  assert.equal(keyLabels('(⌘P) · ⌥-click, ⌘↩', 'Win32'), '(Ctrl+P) · Alt-click, Ctrl+Enter');
});
