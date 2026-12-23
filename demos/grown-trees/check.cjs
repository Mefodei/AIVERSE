// node demos/grown-trees/check.cjs URL FRAMES_DIR   [cold,repeat,mobile]   (URL of the folder, ending in a slash)
const {chromium}=require("playwright"),assert=require("node:assert/strict");
(async()=>{
  const browser=await chromium.launch({args:["--use-angle=swiftshader","--enable-unsafe-swiftshader","--ignore-gpu-blocklist"]}),errors=[];
  console.log("Chromium",browser.version());
  try{
    const context=await browser.newContext({viewport:{width:1280,height:720}});
    for(const visit of process.argv[4]?process.argv[4].split(","):["cold","repeat","mobile"]){
      const mobile=visit==="mobile",page=mobile?await browser.newPage({viewport:{width:390,height:780},hasTouch:true}):await context.newPage();
      page.on("pageerror",e=>errors.push(e.message));
      const begin=performance.now();
      await page.goto(process.argv[2]+"?lang="+(mobile?"ru":"en"));
      await page.waitForSelector("body[data-ready=true]",{timeout:30000});
      const grown=()=>page.evaluate(()=>+document.body.dataset.grown),facts=()=>page.innerText("#facts");
      const after=async act=>{const n=await grown();await act();await page.waitForFunction(k=>+document.body.dataset.grown>k,n,{timeout:30000})};
      const press=s=>mobile?page.tap(s):page.click(s),settled=()=>page.waitForTimeout(400);
      await press('#season button[data-value="2"]');
      assert.equal(await page.getAttribute('#season button[data-value="2"]',"aria-pressed"),"true");
      console.log(visit,Math.round(performance.now()-begin),"ms to the first confirmed input");
      assert(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth));
      if(visit==="repeat"){await page.close();continue}
      await page.screenshot({path:`${process.argv[3]}/${visit}-autumn.png`});
      const triangles=[];
      for(const level of [0,1,2]){await press(`#level button[data-value="${level}"]`);await settled();triangles.push(+await page.getAttribute("#view","data-triangles"))}
      assert(triangles[0]>3*triangles[1]&&triangles[1]>3*triangles[2],String(triangles));
      await press('#level button[data-value="0"]');await press('#season button[data-value="3"]');await settled();
      const bare=+await page.getAttribute("#view","data-triangles");assert(bare>0&&bare!==triangles[0]);
      await page.screenshot({path:`${process.argv[3]}/${visit}-winter.png`});
      await after(()=>press('#species button[data-value="3"]'));await settled();
      assert(+await page.getAttribute("#view","data-triangles")>10000,"a spruce keeps its needles in winter");
      const first=await facts();await after(()=>press("#next"));await settled();assert.notEqual((await facts()).replace(/[^.]*$/,""),first.replace(/[^.]*$/,""));
      await after(async()=>{await page.focus("#height");await page.keyboard.press("End");await page.keyboard.press("Tab")});
      assert.match(await page.innerText("#oHeight"),/29\.9/);
      await after(()=>press("#reset"));assert.match(await page.innerText("#oHeight"),/19\.0/);
      await page.close();
    }
    assert.deepEqual(errors,[]);console.log("PASS seasons, levels, winter wood, evergreen, new seed, height by keyboard, reset, touch, no page errors");
  }finally{await browser.close()}
})().catch(e=>{console.error(e.message);process.exitCode=1});
