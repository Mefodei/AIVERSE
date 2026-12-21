"use strict";
const { chromium } = require("playwright");
const fs = require("node:fs");
const http = require("node:http");
const assert = require("node:assert/strict");
const path = require("node:path");
const [, , directory, frames] = process.argv;
const types = {
    "index.html": "text/html", "index.js": "text/javascript", "viewer.js": "text/javascript",
    "index.wasm": "application/wasm", "THIRD_PARTY_NOTICES.txt": "text/plain"
};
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
        assert.ok(await load("cold",url+"&scene=chronos")>0);
        const ids = await page.locator("nav button").evaluateAll(items=>items.map(item=>item.dataset.scene));
        assert.equal(new Set(ids).size,11);
        const outcomes = {
            chronos:["Запис","Сейф открыт"], nexus:["90 + 90","разорвана"],
            polaris:["влево","18 Н"], palimpsest:["Пролёт упал","восстановлен"],
            oath:["Отбито 1","нарушена"], resonance:["160 Гц","разомкнута"],
            parallax:["Мост готов","Прохода нет"], forensics:["Свидетель","Алиби"],
            umbra:["влево","Приколот"], fold:["90°","недоступен"],
            glyph:["Первый знак","Ворота открыты"]
        };
        const status = ()=>page.textContent("#result");
        const selected = ()=>page.locator('nav [aria-current="true"]').getAttribute("data-scene");
        const fit = async ()=>{
            assert.ok(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth &&
                document.querySelector("canvas").getBoundingClientRect().right<=innerWidth));
        };
        for (const id of ids) {
            await page.click('[data-scene="'+id+'"]');
            await page.waitForFunction(()=>document.querySelector("#result").textContent.length>0);
            assert.equal(await selected(),id);
            assert.equal(new URL(page.url()).searchParams.get("scene"),id);
            await fit();
            const before = await status();
            const original = await page.locator("canvas").screenshot();
            console.log(id,before);
            await page.click("#primary");
            await wait("#result",outcomes[id][0]);
            if (id==="glyph") {
                await page.tap("#primary");
                await wait("#result","Второй знак");
            }
            if (id==="umbra") await wait("#result","Тень слева");
            if (id==="resonance") await wait("#result","справа");
            if (id==="chronos") await wait("#result","Путь записан");
            // The route changes immediately. Capture the debris and courier after their motion.
            if (id==="palimpsest" || id==="fold")
                await page.evaluate(async () => {
                    const start=performance.now();
                    while (performance.now()-start<850) await new Promise(requestAnimationFrame);
                });
            assert.ok(!original.equals(await page.locator("canvas").screenshot()),id+" first frame");
            if (!["chronos","glyph","umbra","forensics"].includes(id)) await frame(id);
            await page.locator("#secondary").press("Enter");
            await wait("#result",outcomes[id][1]);
            if (["chronos","glyph","umbra","forensics"].includes(id)) await frame(id);
            if (id==="fold") {
                await page.tap("#primary");
                await wait("#result","отклонён");
            }
            await page.locator("#reset").press("Space");
            await wait("#result",before.split(" · ")[0]);
            assert.deepEqual(errors,[]);
        }
        await page.setViewportSize({width:390,height:844});
        assert.equal(await load("repeat",url+"&scene=chronos"),0);
        await page.tap('[data-scene="glyph"]');
        await page.tap("#secondary");
        await wait("#result","Не все знаки");
        await fit();
        await frame("mobile");
        await page.click("#language");
        await wait("#result","unknown");
        assert.equal(await selected(),"glyph");
        for (const id of ids) {
            await page.tap('[data-scene="'+id+'"]');
            await fit();
            assert.equal(await selected(),id);
            assert.ok(!/[а-яё]/i.test(await page.textContent("main")));
        }
        for (const id of ids.filter(id=>id!=="nexus").concat("nexus")) {
            assert.equal(await load(id+" link",url.replace("=ru","=en")+"&scene="+id),0);
            assert.equal(await selected(),id);
            assert.equal(await page.locator("html").getAttribute("lang"),"en");
        }
        assert.equal(await selected(),"nexus");
        await page.tap("#primary");
        await wait("#result","90 + 90");
        await frame("narrow-en");
        assert.deepEqual(errors,[]);
        assert.equal(devices,ids.length+3);
        assert.equal(programs,ids.length+3);
        await page.addInitScript(()=>Object.defineProperty(navigator,"gpu",{value:undefined}));
        await page.goto(url);
        await page.waitForSelector('body[data-ready="unsupported"]');
        assert.equal(await page.locator("button:enabled").count(),0);
        assert.deepEqual(await page.evaluate(()=>window.graphicsContexts),[]);
        console.log("11 exhibits, WebGPU only, RU/EN, direct links, touch, mouse, keyboard, reset and unavailable state passed");
    } finally {
        server.close();
        await browser.close();
    }
}
run().catch(error=>{console.error(error.message);process.exitCode=1;});
