const { chromium }=require("playwright");
const assert=require("node:assert/strict");
const fs=require("node:fs");
(async()=>{
  const browser=await chromium.launch({channel:"chrome",headless:true});
  console.log("Chrome", browser.version());
  try {
    const errors=[];
    const context=await browser.newContext({viewport:{width:1200,height:770}});
    for(const visit of ["cold","repeat","mobile"]){
      const page=visit==="mobile"?await browser.newPage({viewport:{width:390,height:844},hasTouch:true}):await context.newPage();
      page.on("pageerror",e=>errors.push(e.message));
      const cdp=await page.context().newCDPSession(page);
      await cdp.send("Network.enable");
      if(visit==="cold")await cdp.send("Network.clearBrowserCache");
      await cdp.send("Network.emulateNetworkConditions",{offline:false,latency:80,downloadThroughput:2500000,uploadThroughput:2500000});
      const start=performance.now();
      await page.goto(process.argv[2]+"?lang="+(visit==="mobile"?"ru":"en"));
      await page.waitForSelector('body[data-ready=true]',{timeout:10000});
      const read=()=>page.locator("canvas").evaluate(el=>JSON.parse(el.dataset.snapshot));
      const initial=await read();
      assert.equal(initial[0],4);
      const step=async n=>{for(let i=0;i<n;++i)await page.click("#next")};
      if(visit==="mobile")await page.tap("#next");else await step(1);
      assert.equal((await read())[0],28);
      console.log(visit,Math.round(performance.now()-start),"ms to first confirmed input",
        await page.evaluate(()=>[...performance.getEntriesByType("navigation"),...performance.getEntriesByType("resource")].map(e=>[new URL(e.name).pathname.split("/").pop(),e.transferSize])));
      assert(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth));
      await step(7);
      const trees=await read();
      assert(trees.some((p,i)=>i>3&&p[1]==="1"&&p[2]===1&&p[3]!==trees[4][3]));
      const shot=async label=>page.screenshot({path:process.argv[3]+"/"+visit+"-"+label+".png",fullPage:true});
      await shot("trees");
      await page.click("#water");
      await step(4);
      assert.equal(+(await page.innerText("#count")),0);
      await page.focus("#reset");await page.keyboard.press("Space");
      assert.deepEqual(await read(),initial);
      await page.click("#grass");
      await step(8);
      assert.equal((await read())[3],0);
      await shot("grass");
      await step(1);
      assert.equal((await read())[3],1);
      assert(!(await read()).slice(4).some(p=>p[0]==="1"));
      await shot("released");
      await page.click("#water");await step(1);await page.click("#water");
      assert.equal((await read())[2],1);
      await page.click("#tree");
      assert.deepEqual(await read(),initial);
      await page.close();
    }
    assert.deepEqual(errors,[]);
    console.log("PASS lineage, drought, rewatering, reset, dead grass site, keyboard, touch and mouse");
  } finally {await browser.close()}
})().catch(err=>{console.error(err.message);process.exitCode=1});
