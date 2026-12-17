import assert from 'node:assert/strict';
import { twinFailures } from '../../tools/webgpu/twin_results.mjs';

const noise = 'TWIN noise PASS 34 ms';
const grid = 'TWIN grid-fields PASS 201 ms';
const summary = 'TWINS 2/2 passed, 0 skipped';
const full = ['TWINS device: GPU', noise, 'TWIN noise   max error 0', grid, summary];
assert.deepEqual(twinFailures(full, 2, 0), []);
for (const lines of [
    [], [noise, grid], [summary], [noise, grid, summary, summary],
    [noise, grid, 'TWINS 2/2 passed, 1 skipped'], [noise, grid, 'TWINS 1/2 passed, 0 skipped'],
    [noise, grid, 'TWINS 2/3 passed, 0 skipped'], [noise, noise, summary], [noise, summary, grid],
    [noise, 'TWIN grid-fields FAIL mismatch', summary], [noise, 'TWIN grid-fields SKIP', summary],
    [noise, 'TWIN grid-fields PASSING', summary], ['TWINS SKIP: no WebGPU in this browser'],
    [...full, 'pageerror: type incompatibility when transforming from/to JS'],
    [...full, 'pageerror: device lost']
]) assert.ok(twinFailures(lines, 2, 0).length, JSON.stringify(lines));
assert.ok(twinFailures(full, 2, 1).length);
assert.ok(twinFailures(full, 3, 0).length);
assert.ok(twinFailures(['TWINS 0/0 passed, 0 skipped'], 0, 0).length);
const metal = ['TWINS device: WebGPU apple metal-3', noise, grid, summary];
assert.deepEqual(twinFailures(metal, 2, 0, 'Metal'), []);
assert.ok(twinFailures(['TWINS device: WebGPU google swiftshader', noise, grid, summary], 2, 0, 'Metal').length);
assert.ok(twinFailures([noise, grid, summary], 2, 0, 'Metal').length);
console.log('WebGPU twin result checks passed');
