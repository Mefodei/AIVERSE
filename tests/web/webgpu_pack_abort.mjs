#!/usr/bin/env node
// WebGPU web fallback regression (docs/webgpu.md, "A file next to index.html"): when the page gives up on WebGPU
// (no adapter, declined adapter, failed device) it falls back to WebGL2 and must abort the shaders.wgslpack
// download it started in parallel with the adapter request, instead of letting it compete with WebGL2 startup.
//
//   node tests/web/webgpu_pack_abort.mjs --dir $WEB_BUILD [--query 'map=0&spectate'] [--hold 8] [--webgpu] [--channel chrome]
//
// $WEB_BUILD is a game web build that ships shaders.wgslpack next to index.html (CMake AIVERSE_WEBGPU_PACK or
// aiversebuild with a recorded pack). The local server sends the first 64 KB of the pack at once and the rest only
// after --hold seconds, so the download is still running when the WebGPU request ends.
//   default:   navigator.gpu.requestAdapter() resolves null. PASS when the page falls back to WebGL2 and the
//              browser closes the pack connection before the response ends.
//   --webgpu:  real WebGPU (Chromium WebGPU flags). PASS when the page stays on WebGPU and the pack download
//              completes: the success path still waits for a pack that arrives after the device.
import fs from 'node:fs';
import http from 'node:http';
import path from 'node:path';
import { createRequire } from 'node:module';
import { chromeFlags } from '../../tools/webgpu/chrome_flags.mjs';

const args = Object.fromEntries(process.argv.slice(2).reduce((acc, v, i, a) => {
    if (v.startsWith('--')) acc.push([v.slice(2), a[i + 1] && !a[i + 1].startsWith('--') ? a[i + 1] : true]);
    return acc;
}, []));
const dir = args.dir && path.resolve(args.dir);
if (!dir || !fs.existsSync(path.join(dir, 'index.html')) || !fs.existsSync(path.join(dir, 'shaders.wgslpack'))) {
    console.error('--dir must hold index.html and shaders.wgslpack'); process.exit(2);
}
const holdMs = Number(args.hold ?? 8) * 1000;
const query = typeof args.query === 'string' ? args.query : 'map=0&spectate';

const types = { '.html': 'text/html', '.js': 'text/javascript', '.wasm': 'application/wasm', '.data': 'application/octet-stream' };
const pack = { requests: 0, completed: 0, aborted: 0 };
const server = http.createServer((req, res) => {
    const url = decodeURIComponent(req.url.split('?')[0]);
    const f = path.join(dir, path.normalize(url).replace(/^(\.\.[/\\])+/, ''));
    if (!f.startsWith(dir) || !fs.existsSync(f) || fs.statSync(f).isDirectory()) { res.writeHead(404); res.end(); return; }
    const body = fs.readFileSync(f);
    res.writeHead(200, { 'content-type': types[path.extname(f)] || 'application/octet-stream', 'content-length': body.length,
                         'cache-control': 'no-store' });
    if (path.basename(f) !== 'shaders.wgslpack') { res.end(body); return; }
    pack.requests++;
    const head = Math.min(65536, body.length - 1);
    res.write(body.subarray(0, head));
    const timer = setTimeout(() => res.end(body.subarray(head)), holdMs);
    res.on('finish', () => pack.completed++);
    res.on('close', () => { if (!res.writableFinished) { clearTimeout(timer); pack.aborted++; } });
});
await new Promise(r => server.listen(0, '127.0.0.1', r));
const port = server.address().port;

const { chromium } = createRequire(import.meta.url)('playwright');
// --channel chrome: the installed Chrome, which gives headless pages a WebGPU adapter on Windows hosts.
const browser = await chromium.launch({ ...(typeof args.channel === 'string' ? { channel: args.channel } : {}), args: args.webgpu
    ? chromeFlags(process.platform)
    : ['--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--ignore-gpu-blocklist'] });
const page = await browser.newPage({ viewport: { width: 1280, height: 720 } });
const logs = [], pageErrors = [];
page.on('console', m => logs.push(m.text()));
page.on('pageerror', e => pageErrors.push(e.message));
if (!args.webgpu)   // a navigator.gpu whose adapter request resolves null (seen on Galaxy J5-class phones)
    await page.addInitScript(() => {
        const gpu = { requestAdapter: () => Promise.resolve(null), getPreferredCanvasFormat: () => 'bgra8unorm',
                      wgslLanguageFeatures: new Set() };
        Object.defineProperty(Navigator.prototype, 'gpu', { get: () => gpu, configurable: true });
    });
await page.goto(`http://127.0.0.1:${port}/index.html${query ? '?' + query : ''}`);

const fellBack = () => logs.some(l => /using WebGL2/.test(l));
const onWebGPU = () => logs.some(l => /\[gfx\] WebGPU: WGSL pack \d+ programs/.test(l));
const deadline = Date.now() + holdMs + 60000;
while (Date.now() < deadline && !pageErrors.length) {
    const settled = args.webgpu ? onWebGPU() : fellBack();
    if (settled && pack.requests && (pack.completed || pack.aborted)) break;
    await page.waitForTimeout(250);
}
const webgl2 = await page.evaluate(() => { const c = document.querySelector('#canvas'); return !!(c && c.getContext('webgl2')); }).catch(() => false);
await browser.close();
server.close();

const checks = args.webgpu
    ? { 'pack requested': pack.requests > 0, 'pack download completed': pack.completed > 0 && !pack.aborted,
        'page on WebGPU': onWebGPU() && !fellBack(), 'no page errors': !pageErrors.length }
    : { 'pack requested': pack.requests > 0, 'pack download aborted': pack.aborted > 0 && !pack.completed,
        'page on WebGL2': fellBack() && webgl2, 'no page errors': !pageErrors.length };
for (const [name, ok] of Object.entries(checks)) console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`);
const ok = Object.values(checks).every(Boolean);
if (!ok) for (const l of [...pageErrors, ...logs.filter(l => /WebGPU|WebGL|gfx|pack/i.test(l))].slice(0, 20)) console.log('   ', l.slice(0, 200));
console.log(`${ok ? 'PASS' : 'FAIL'} webgpu pack ${args.webgpu ? 'success path' : 'abort on fallback'}: ` +
            `requests ${pack.requests}, completed ${pack.completed}, aborted ${pack.aborted}`);
process.exit(ok ? 0 : 1);
