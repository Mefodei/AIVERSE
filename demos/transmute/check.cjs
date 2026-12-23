const assert=require("node:assert/strict"),{main}=require("../shared/check.cjs");
main(["cold","repeat","mobile"],async({page,visit,press,shot})=>{
  const data=k=>page.evaluate(k=>+document.body.dataset[k],k),wait=f=>page.waitForFunction(f);
  assert.equal(await data("coin"),1);assert.equal(await data("open"),0);
  await wait(()=>+document.body.dataset.peak>.06);
  assert(await data("peak")<.2,"a hard floor");
  await shot("before");
  await press("#swap");await wait(()=>document.body.dataset.coin==="9"&&document.body.dataset.open==="1");
  if(visit!=="cold"){await shot("open");return}
  await page.focus("#spring");await page.keyboard.press("Enter");
  await wait(()=>+document.body.dataset.floor>.89);
  assert(await page.isDisabled("#spring"));
  await wait(()=>+document.body.dataset.peak>2.2);await shot("rebound");
  await wait(()=>+document.body.dataset.floor<.21&&+document.body.dataset.left===0);
  await wait(()=>!document.getElementById("spring").disabled);
  await press("#drop");await wait(()=>+document.body.dataset.peak===0);
  await page.focus("#reset");await page.keyboard.press("Space");
  await wait(()=>document.body.dataset.coin==="1"&&document.body.dataset.open==="0");
},"mass, gate, rebound before and after, expiry, drop, reset by keyboard, touch, no page errors");
