// Exercise the actual EM_ASM miss callbacks across navigation before the first poll.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const root = new URL('../../', import.meta.url);
const source = fs.readFileSync(new URL('engine/gfx/webgpu/GfxWebGPU.cpp', root), 'utf8');
const callbacks = [...source.matchAll(/EM_ASM\(\{\s*(Module\.aiverseWgslMisses = [\s\S]*?)\n\s*\},/g)].map(m => m[1]);
assert.equal(callbacks.length, 2);
// Check the C macro boundary too. Braces alone do not protect commas in EM_ASM.
const preprocessed = spawnSync('c++', ['-E', '-P', '-x', 'c++', '-'], {
    input: '#define EM_ASM(code, ...) code\n' + callbacks.map(body =>
        'EM_ASM({' + body + '}, args)').join('\n'), encoding: 'utf8'
});
assert.equal(preprocessed.status, 0, preprocessed.stderr);
assert.equal(preprocessed.stdout.replace(/\s/g, ''),
    callbacks.map(body => '{' + body + '}').join('').replace(/\s/g, ''));
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'wgsl-reload-'));
try {
    const v = '2dd17bd37064c54f', f = '63ba3a7abc1602fc', c = '1234567890abcdef';
    fs.writeFileSync(path.join(work, 'index.html'), `<script>
        var Module = {};
        function UTF8ToString(value) { return value; }
        if (location.search.includes('wgslrecord=1')) {
            (function($0,$1){${callbacks[0]}})('${c}', 'compute');
            (function($0,$1,$2,$3){${callbacks[1]}})('${v}', '${f}', 'vertex', 'fragment');
            console.warn('AIVERSE: WebGPU device lost; reloading on WebGL2');
            location.replace('?gfx=webgl2');
        } else console.log('reload complete');
    </script>`);
    const args = [fileURLToPath(new URL('tools/webgpu/record_misses.mjs', root)),
        '--dir', work, '--corpus', work, '--until', 'reload complete', '--seconds', '8'];
    const run = spawnSync(process.execPath, args, { encoding: 'utf8', timeout: 30000 });
    assert.equal(run.status, 0, run.stderr);
    assert.match(run.stdout, /settled: webgl2/);
    assert.match(run.stdout, /misses this run: 2, new pairs written: 2/);
    for (const [file, text] of [[v + '.vert.glsl', 'vertex'], [f + '.frag.glsl', 'fragment'],
                                [c + '.comp.glsl', 'compute'], [v + '-' + f + '.pair', '']])
        assert.equal(fs.readFileSync(path.join(work, file), 'utf8'), text);
    console.log('WebGPU reload retained both callbacks and reported fallback');
    // A device banner can precede compilation by several poll intervals.
    const script = fs.readFileSync(new URL('tools/webgpu/record_twins.sh', root), 'utf8');
    const until = script.match(/--until '([^']+)'/)[1];
    fs.writeFileSync(path.join(work, 'compute-gpu-web.html'), `<script>
        var Module = {};
        console.log('TWINS device: delayed');
        setTimeout(() => {
            Module.aiverseWgslMisses = [{ c: '${v}', cs: 'late' }];
            console.log('TWINS 0/1 passed, 0 skipped');
        }, 1600);
    </script>`);
    const late = spawnSync(process.execPath, [...args, '--page', 'compute-gpu-web.html',
        '--until', until], { encoding: 'utf8', timeout: 30000 });
    assert.equal(late.status, 0, late.stderr);
    assert.match(late.stdout, /misses this run: 1, new pairs written: 1/);
    assert.equal(fs.readFileSync(path.join(work, v + '.comp.glsl'), 'utf8'), 'late');
    console.log('TWINS device banner did not end shader recording');
} finally {
    fs.rmSync(work, { recursive: true, force: true });
}
