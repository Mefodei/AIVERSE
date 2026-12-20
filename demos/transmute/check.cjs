"use strict";
const { chromium, webkit } = require("playwright");
const fs = require("node:fs");
const http = require("node:http");
const assert = require("node:assert/strict");
const path = require("node:path");
const [, , directory, frames] = process.argv;
const types = {
    "index.html": "text/html", "index.js": "text/javascript", "viewer.js": "text/javascript",
    "index.wasm": "application/wasm", "THIRD_PARTY_NOTICES.txt": "text/plain"
};
async function checkUnsupported(page, url, engine) {
    for (const [width, height] of [[320,568],[1140,840]]) {
        await page.setViewportSize({width,height});
        for (const lang of ["ru","en"]) {
            await page.goto(url.replace("=ru","="+lang));
            await page.waitForSelector('body[data-ready="unsupported"]');
            assert.equal(await page.locator("button:enabled").count(),0);
            assert.equal(await page.locator(".scene:visible,.stats:visible,#canvas:visible").count(),0);
            const warning = page.locator("#status");
            assert.match(await warning.innerText(),lang==="ru" ? /нужен WebGPU/ : /WebGPU is required/);
            const layout = await warning.evaluate(el => {
                const r=el.getBoundingClientRect();
                return {
                    visible:r.width>0 && r.height>0 && r.top>=0 && r.left>=0 && r.right<=innerWidth &&
                            r.bottom<=innerHeight && scrollY===0 && document.documentElement.scrollWidth<=innerWidth,
                    above:r.bottom<=document.getElementById("stage").getBoundingClientRect().top
                };
            });
            assert.deepEqual(layout,{visible:true,above:true},engine+" "+lang+" "+width+"px "+JSON.stringify(layout));
            await page.screenshot({path:path.join(frames,engine+"-unsupported-"+width+"-"+lang+".jpg"),quality:90});
        }
    }
    console.log(engine,"WebGPU warning visible above both panels at 320 and 1140px in RU and EN");
}

async function run() {
    fs.mkdirSync(frames, {recursive:true});
    const { chromeFlags } = await import("../../tools/webgpu/chrome_flags.mjs");
    const browser = await chromium.launch({ channel:process.env.CHROME_CHANNEL || "chrome", args:chromeFlags() });
    const server = http.createServer((req, res) => {
        const name = new URL(req.url, "http://localhost").pathname.slice(1) || "index.html";
        if (!Object.hasOwn(types, name)) return res.writeHead(404).end();
        res.writeHead(200, {"Content-Type":types[name], "Cache-Control":"public,max-age=3600"});
        res.end(fs.readFileSync(path.join(directory, name)));
    });
    try {
        await new Promise(resolve => server.listen(0, "127.0.0.1", resolve));
        const url = "http://127.0.0.1:" + server.address().port + "/?lang=ru";
        const page = await browser.newPage({ viewport:{width:1140,height:840}, hasTouch:true });
        page.setDefaultTimeout(15000);
        await page.addInitScript(() => {
            window.graphicsContexts = [];
            const original = HTMLCanvasElement.prototype.getContext;
            HTMLCanvasElement.prototype.getContext = function(name, ...args) {
                if (this.id === "canvas" || /webgl/i.test(name)) window.graphicsContexts.push(name);
                if (/webgl/i.test(name)) throw new Error("Unexpected WebGL context");
                return original.call(this,name,...args);
            };
        });
        const errors = [];
        let devices = 0, programs = 0;
        page.on("console", msg => {
            // The engine also writes successful device and pack diagnostics to stderr.
            if (/^\[gfx\] WebGPU: WGSL pack 1 programs, 0 compute, 2 modules$/.test(msg.text())) { programs++; return; }
            if (/^\[gfx\] WebGPU .+ \(surface .+, present .+\)$/.test(msg.text())) { devices++; return; }
            if (msg.type() === "error") errors.push(msg.text().slice(0,200));
        });
        page.on("pageerror", e => errors.push(e.message));
        page.on("response", r => { if (!r.ok()) errors.push(String(r.status())); });
        const load = async (label, address) => {
            await page.goto(address);
            await page.waitForSelector("body[data-ready]").catch(e => { throw Error([e.message,...errors].join("\n")); });
            assert.equal(await page.getAttribute("body","data-ready"), "true");
            assert.equal(await page.locator(".scene:visible").count(),2);
            assert.ok(await page.evaluate(() => document.getElementById("status").getBoundingClientRect().top >=
                document.getElementById("stage").getBoundingClientRect().bottom));
            assert.deepEqual(await page.evaluate(() => [...new Set(window.graphicsContexts)]), ["webgpu"]);
            const metrics = await page.evaluate(() => {
                const wasm = performance.getEntriesByType("resource").find(r => new URL(r.name).pathname.endsWith(".wasm"));
                return { ms:Math.round(performance.now()), bytes:wasm.transferSize, decoded:wasm.decodedBodySize,
                    fits:document.documentElement.scrollWidth <= innerWidth };
            });
            console.log(label, JSON.stringify(metrics));
            assert.ok(metrics.fits && metrics.decoded > 0);
            return metrics.bytes;
        };
        const frame = name => page.screenshot({path:path.join(frames,name+".jpg"),quality:90,fullPage:true});
        const wait = (selector, text) => page.locator(selector).filter({hasText:text}).waitFor();
        assert.ok(await load("cold",url) > 0);
        await wait("#gate", "закрыты");
        await page.waitForFunction(() => Module._readLab(6) > .06 && Module._readLab(5) < .02);
        assert.ok(await page.evaluate(() => Module._readLab(6) < .20));
        await frame("before");
        await page.click("#swap");
        await wait("#gate","открыты");
        await wait("#load","9 кг");
        await page.locator("#spring").press("Enter");
        await wait("#retention","90%");
        await page.waitForFunction(() => Module._readLab(6) > 2.2 && Module._readLab(5) > 2.2);
        await frame("after");
        assert.ok(await page.isDisabled("#spring"));
        await wait("#retention","20%");
        assert.ok(await page.isEnabled("#spring"));
        await page.tap("#drop");
        await page.waitForFunction(() => Module._readLab(5) > 2.7 && Module._readLab(6) === 0);
        await page.locator("#reset").press("Space");
        await wait("#gate","закрыты");
        await wait("#load","1 кг");
        await page.setViewportSize({width:390,height:844});
        assert.equal(await load("repeat",url),0);
        await page.tap("#swap");
        await wait("#gate","открыты");
        await page.waitForFunction(() => Module._readLab(6) > .06);
        await frame("mobile");
        await load("english", url.replace("=ru","=en"));
        await wait("#gate","Gate closed");
        assert.deepEqual(errors,[]);
        assert.equal(devices,3);
        assert.equal(programs,3);
        await page.addInitScript(() => Object.defineProperty(navigator,"gpu",{value:undefined}));
        await checkUnsupported(page,url,"chrome");
        assert.deepEqual(await page.evaluate(() => window.graphicsContexts),[]);
        if (process.env.CHECK_WEBKIT) {
            const webkitBrowser = await webkit.launch({executablePath:process.env.WEBKIT_EXECUTABLE_PATH});
            try {
                const wk = await webkitBrowser.newPage();
                wk.setDefaultTimeout(15000);
                await wk.goto(url);
                await wk.waitForSelector("body[data-ready]");
                const available = await wk.getAttribute("body","data-ready")==="true";
                console.log("WebKit",webkitBrowser.version(),"default WebGPU ready",available);
                if (available) {
                    await wk.click("#swap");
                    await wk.locator("#gate").filter({hasText:"открыты"}).waitFor();
                    await wk.addInitScript(() => Object.defineProperty(navigator,"gpu",{value:undefined}));
                }
                await checkUnsupported(wk,url,"webkit");
            } finally { await webkitBrowser.close(); }
        }
        console.log("AIVERSE WebGPU active. Missing WebGPU disables controls without a WebGL fallback.");
        console.log("TRANSMUTE desktop, narrow layout, mouse, touch, keyboard, expiry and reset passed");
    } finally {
        server.close();
        await browser.close();
    }
}
run().catch(error => { console.error(error.message); process.exitCode = 1; });
