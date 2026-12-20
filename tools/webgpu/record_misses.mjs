#!/usr/bin/env node
// Records the graphics programs a web build needs on WebGPU (docs/webgpu.md). The WebGPU backend lists every
// program missing from its WGSL pack in Module.aiverseWgslMisses (final Vulkan GLSL of both stages, keyed like
// the pack); this script opens the page with ?gfx=webgpu&wgslrecord=1 (record mode: no WebGL2 switch on a miss) in headless Chromium, waits, and writes the misses into
// a shader corpus (<fnv>.vert.glsl, <fnv>.frag.glsl, <vfnv>-<ffnv>.pair), the input of wgsl_corpus.py.
//
//   node tools/webgpu/record_misses.mjs --dir $WEB_BUILD --corpus $CORPUS [--query '&map=0&spectate'] [--seconds 90]
//
// --check-twins N: require N distinct passing families, a complete summary and no missing shaders.
// --require-adapter <text>: require the reported device name to contain this text in a twin check.
// --channel chrome: use installed Chrome instead of Playwright's bundled Chromium.
// --page <file>: another page of the build (default index.html), e.g. compute-gpu-web.html (W4 twins).
// --until <regex>: stop as soon as a console line matches; --show <regex>: print the matching console lines.
// Compute programs missing from the pack are written as <fnv>.comp.glsl.
// --gfx default: open without ?gfx= (the build's default backend, W5); --gfx webgl2 forces WebGL2.
// --lose-device <s>: destroy the GPUDevice after s seconds; with --play the page must settle on WebGL2.
// --fail-on-miss 1: exit code 1 when the run found programs missing from the pack (pack freshness check).
// --mobile 1: record as a phone (portrait, touch); record_pack.sh MOBILE=1 adds those runs.
// --chrome <a,b>: extra Chromium flags without the dashes, e.g. disable-gpu-watchdog for long kernels on SwiftShader.
// --play 1: open the page as a player would (no record mode): a missing pack or a pack miss must end on WebGL2;
// the last line then names the backend the page settled on ("settled: webgpu" / "settled: webgl2").
//
// Loop: record -> wgsl_corpus.py --glsl-tool -> wgsl_pack.py -> relink with AIVERSE_WEBGPU_PACK -> record again,
// until no misses remain for the scenes you care about.
import fs from 'node:fs';
import http from 'node:http';
import path from 'node:path';
import { createRequire } from 'node:module';
import { twinFailures } from './twin_results.mjs';
import { chromeFlags } from './chrome_flags.mjs';

const args = Object.fromEntries(process.argv.slice(2).reduce((acc, v, i, a) => {
    if (v.startsWith('--')) acc.push([v.slice(2), a[i + 1] && !a[i + 1].startsWith('--') ? a[i + 1] : true]);
    return acc;
}, []));
const verifyTwins = 'check-twins' in args;
if ('require-adapter' in args && (!verifyTwins || typeof args['require-adapter'] !== 'string' || !args['require-adapter'].trim())) {
    console.error('--require-adapter needs a device name and --check-twins');
    process.exit(2);
}
if (verifyTwins) {
    if (typeof args['check-twins'] !== 'string' || !/^[1-9]\d*$/.test(args['check-twins'])) {
        console.error('--check-twins requires a positive family count');
        process.exit(2);
    }
    args.page ??= 'compute-gpu-web.html';
    args.until ??= '^TWINS (?:[0-9]+/|SKIP:)';
    args.show ??= '^TWIN';
}
const dir = args.dir, corpus = args.corpus, page = args.page || 'index.html';
if (!dir || !corpus || !fs.existsSync(path.join(dir, page))) { console.error('usage: --dir <web build> --corpus <dir> [--page index.html]'); process.exit(2); }
fs.mkdirSync(corpus, { recursive: true });
const types = { '.html': 'text/html', '.js': 'text/javascript', '.wasm': 'application/wasm' };
const server = http.createServer((req, res) => {
    const root = path.resolve(dir);   // a relative --dir must match the resolved prefix below, or every file 404s
    const f = path.join(root, path.normalize(decodeURIComponent(req.url.split('?')[0])).replace(/^(\.\.[/\\])+/, ''));
    if (!f.startsWith(root) || !fs.existsSync(f) || fs.statSync(f).isDirectory()) { res.writeHead(404); res.end(); return; }
    res.writeHead(200, { 'content-type': types[path.extname(f)] || 'application/octet-stream',
                         'cross-origin-opener-policy': 'same-origin', 'cross-origin-embedder-policy': 'require-corp' });
    fs.createReadStream(f).pipe(res);
}).listen(0);
await new Promise(r => server.once('listening', r));
const require = createRequire(import.meta.url);
const { chromium } = require('playwright');
const software = process.env.AIVERSE_WEBGPU_SWIFTSHADER === '1';
const browser = await chromium.launch({ channel: args.channel, args: chromeFlags(process.platform, args.chrome, software) });
// --mobile 1: a phone (portrait 412x915, DPR 2.625, touch, coarse pointer): the game picks its mobile/touch tier
// and portrait layout, whose programs a desktop run never compiles (A05s pack misses, W7 follow-up).
const tab = await browser.newPage(args.mobile
    ? { viewport: { width: 412, height: 915 }, deviceScaleFactor: 2.625, isMobile: true, hasTouch: true }
    : { viewport: { width: 1280, height: 720 } });
// --lose-device <s>: destroy the page's GPUDevice after s seconds (device-loss fallback check, W5).
if (args['lose-device']) await tab.addInitScript(ms => {
    const req = GPUAdapter.prototype.requestDevice;
    GPUAdapter.prototype.requestDevice = async function (...a) {
        const dev = await req.apply(this, a);
        setTimeout(() => { console.log('test: destroying the WebGPU device'); dev.destroy(); }, ms);
        return dev;
    };
}, 1000 * Number(args['lose-device']));
// A device loss can navigate away before even the first poll. Keep a single
// validated host-side map across navigations and polls (including older builds).
const seen = new Map();
const key = s => typeof s === 'string' && /^[0-9a-f]{16}$/.test(s);
function remember(m) {
    if (key(m?.c) && typeof m.cs === 'string') seen.set('c' + m.c, { c: m.c, cs: m.cs });
    else if (key(m?.v) && key(m.f) && typeof m.vs === 'string' && typeof m.fs === 'string')
        seen.set(m.v + '-' + m.f, { v: m.v, f: m.f, vs: m.vs, fs: m.fs });
}
if (!args.play) await tab.exposeFunction('aiverseRecordWgslMiss', remember);
const logs = [];
tab.on('console', m => logs.push(m.text()));
tab.on('pageerror', e => logs.push('pageerror: ' + e.message + (args.verbose ? '\n' + e.stack : '')));
await tab.goto(`http://localhost:${server.address().port}/${page}?${args.gfx === 'default' ? '' : 'gfx=' + (typeof args.gfx === 'string' ? args.gfx : 'webgpu')}${args.play ? '' : '&wgslrecord=1'}${args.query || ''}`);
// Poll: a busy page (pipeline builds on a software adapter) may not answer for a while; keep what was seen.
const deadline = Date.now() + 1000 * Number(args.seconds || 90);
let unanswered = 0;
const until = args.until ? new RegExp(args.until) : null;
while (Date.now() < deadline) {
    await new Promise(r => setTimeout(r, until ? 1000 : 5000));
    const got = await Promise.race([
        tab.evaluate(() => (window.Module && Module.aiverseWgslMisses) || []).catch(() => null),
        new Promise(r => setTimeout(() => r(null), 15000))]);
    if (got === null) { ++unanswered; continue; }
    for (const m of got) remember(m);
    if (until && logs.some(l => until.test(l))) break;
}
if (unanswered) console.log(`page did not answer ${unanswered} poll(s) (main thread busy)`);
const misses = [...seen.values()];
const backend = logs.find(l => l.includes('[gfx] WebGPU')) || '(no WebGPU device line)';
let written = 0;
for (const m of misses) {
    if (m.c) {   // compute program: <fnv>.comp.glsl
        const comp = path.join(corpus, `${m.c}.comp.glsl`);
        if (!fs.existsSync(comp)) { fs.writeFileSync(comp, m.cs); ++written; }
        continue;
    }
    const pair = path.join(corpus, `${m.v}-${m.f}.pair`);
    if (fs.existsSync(pair)) continue;
    fs.writeFileSync(path.join(corpus, `${m.v}.vert.glsl`), m.vs);
    fs.writeFileSync(path.join(corpus, `${m.f}.frag.glsl`), m.fs);
    fs.writeFileSync(pair, '');
    ++written;
}
if (args.screenshot) await tab.screenshot({ path: args.screenshot, timeout: 90000 }).catch(e => console.log('screenshot failed:', e.message.split('\n')[0]));
const settled = logs.some(l => /using WebGL2|reloading on WebGL2/.test(l)) ? 'webgl2' :
    logs.some(l => l.includes('[gfx] WebGPU ') && !l.includes('pack')) ? 'webgpu' : 'unknown';
console.log(`${backend}\nmisses this run: ${misses.length}, new pairs written: ${written}\nsettled: ${settled}`);
for (const l of logs.filter(l => /error|Error|WebGPU|abort|Abort/.test(l)).slice(0, 15)) console.log('   ', l.slice(0, 300));
if (args.show) for (const l of logs.filter(l => new RegExp(args.show).test(l))) console.log(l);
if (args.verbose) for (const l of logs.slice(-40)) console.log('  >', l.slice(0, 4000));
await browser.close().catch(() => {});
server.close();
// --fail-on-miss 1: freshness check for CI / before publishing (exit 1 while the pack lacks programs).
const errors = verifyTwins ? twinFailures(logs, Number(args['check-twins']), misses.length, args['require-adapter']) : [];
for (const error of errors) console.error('WebGPU twins:', error);
process.exit(errors.length || (args['fail-on-miss'] && misses.length) ? 1 : 0);
