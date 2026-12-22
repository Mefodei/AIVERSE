const {chromium}=require('playwright')
const fs=require('node:fs'), http=require('node:http'), assert=require('node:assert/strict')
const [, ,dir,out]=process.argv
fs.mkdirSync(out,{recursive:true})
const html=fs.readFileSync(dir+'/index.html')
let requests=0
const server=http.createServer((req,res)=>{
 if(req.url.startsWith('/?')){
  requests++
  res.writeHead(200,{'Content-Type':'text/html','Cache-Control':'public,max-age=600'})
  res.end(html)
 }else res.writeHead(204).end()
})
async function run(){
 const browser=await chromium.launch({channel:'chrome',headless:true})
 try{
 for(const mobile of [false,true]){
  const page=await browser.newPage({viewport:mobile?{width:390,height:844}:{width:1024,height:810},hasTouch:mobile})
  const errors=[]
  page.on('pageerror',e=>{errors.push(e.message);console.error(e.message)})
  const url='http://127.0.0.1:'+server.address().port+'/?lang='+(mobile?'en':'ru')
  const go=async()=>{
   await page.goto(url)
   await page.waitForSelector('body[data-ready=true]',{timeout:10000})
   assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth),true)
  }
  await go()
  const canvas=page.locator('canvas'),btn=page.locator('button')
  const pixels=()=>canvas.evaluate(c=>c.toDataURL())
  const initial=await pixels()
  const shot=name=>page.screenshot({path:out+'/'+name+'.png'})
  if(!mobile)await shot('initial')
  for(const x of [.21,.51,.73]){
   const r=await canvas.boundingBox()
   const args=[r.x+x*r.width,r.y+r.height*.22]
   if(mobile)await page.touchscreen.tap(...args)
   else await page.mouse.click(...args)
  }
  assert.match(await page.innerText('#state'),/ 3 +\//)
  const dent=await pixels()
  assert.ok(dent!==initial)
  if(mobile)await shot('mobile')
  await btn.nth(2).click()
  assert.match(await page.innerText('#state'),/ 2 +\//)
  await btn.first().click()
  await page.locator('#s0').press('End')
  assert.match(await page.innerText('#state'),/1824/)
  await page.locator('#s0').press('Home')
  assert.match(await page.innerText('#state'),/ 8 △/)
  await btn.last().click()
  assert.equal((await pixels())===initial,true)
  await btn.first().press('Enter')
  const preset=await pixels()
  assert.ok(preset!==initial)
  if(!mobile)await shot('preset')
  await page.locator('#s1').press('Home')
  assert.equal((await pixels())===initial,true)
  await page.locator('#s1').press('End')
  await page.locator('#s2').press('ArrowRight')
  await btn.nth(1).press('Space')
  assert.equal(await btn.nth(1).getAttribute('aria-pressed'),'true')
  assert.ok(await pixels()!==preset)
  if(!mobile)await shot('mesh')
  const count=requests
  await page.goto('about:blank')
  await go()
  assert.equal(requests,count)
  assert.equal((await pixels())===initial,true)
  assert.deepEqual(errors,[])
  console.log(mobile?'touch EN':'mouse RU','cold and cached visits, 3 points, undo, reset, keyboard, 8 to 1824 triangles PASS')
  await page.close()
 }
 }finally{await browser.close()}
}
server.listen(0,'127.0.0.1',()=>run().catch(e=>{console.error(e);process.exitCode=1}).finally(()=>server.close()))
