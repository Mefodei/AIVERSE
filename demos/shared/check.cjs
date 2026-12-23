// Shared part of the page checks of the demos built on Stage.h.
// node demos/NAME/check.cjs URL FRAMES_DIR   (URL of the folder, ending in a slash). A software GPU works, slowly.
const {chromium}=require("playwright");
exports.run=async(visits,scenario)=>{
  const [,,url,frames]=process.argv,browser=await chromium.launch({args:["--use-angle=swiftshader","--enable-unsafe-swiftshader","--ignore-gpu-blocklist"]});
  console.log("Chromium",browser.version());
  try{
    const context=await browser.newContext({viewport:{width:960,height:600}});
    for(const visit of visits){
      const mobile=visit==="mobile",page=mobile?await browser.newPage({viewport:{width:390,height:780},hasTouch:true}):await context.newPage(),errors=[];
      page.setDefaultTimeout(150000);
      page.on("pageerror",e=>errors.push(e.message));
      const begin=performance.now();
      await page.goto(url+"?lang="+(mobile?"ru":"en"));
      await page.waitForSelector("body[data-ready=true]");
      console.log(visit,Math.round(performance.now()-begin),"ms to the first picture");
      if(!await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth))throw Error("the page is wider than the window");
      await scenario({page,visit,press:s=>mobile?page.tap(s):page.click(s),shot:name=>page.screenshot({path:`${frames}/${visit}-${name}.png`})});
      if(errors.length)throw Error(errors.join("\n"));
      await page.close();
    }
  }finally{await browser.close()}
};
exports.main=(visits,scenario,passed)=>exports.run(process.argv[4]?process.argv[4].split(","):visits,scenario).then(()=>console.log("PASS",passed)).catch(e=>{console.error(e.message);process.exitCode=1});
