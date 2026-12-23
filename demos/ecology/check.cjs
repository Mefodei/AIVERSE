const assert=require("node:assert/strict"),{main}=require("../shared/check.cjs");
main(["cold","mobile"],async({page,visit,press,shot})=>{
  const read=()=>page.evaluate(()=>JSON.parse(document.body.dataset.snapshot));
  const act=async(run,ok)=>{await run();await page.waitForFunction(ok)};
  const step=async n=>{for(let i=0;i<n;++i){const at=(await read())[0];await press("#next");await page.waitForFunction(at=>JSON.parse(document.body.dataset.snapshot)[0]===at+24,at)}};
  const initial=await read();
  assert.equal(initial[0],4);
  await step(visit==="mobile"?2:8);
  if(visit==="mobile"){await shot("trees");return}
  const trees=await read();
  assert(trees.some((p,i)=>i>3&&p[1]==="1"&&p[2]===1&&p[3]!==trees[4][3]),"an offspring inherits with variation");
  await shot("trees");
  await act(()=>press("#water"),()=>JSON.parse(document.body.dataset.snapshot)[2]===0);
  await step(4);
  assert.equal(+(await page.innerText("#count")),0,"drought");
  await shot("drought");
  await page.focus("#reset");await act(()=>page.keyboard.press("Space"),()=>JSON.parse(document.body.dataset.snapshot)[0]===4);
  assert.deepEqual(await read(),initial);
  await act(()=>press("#grass"),()=>JSON.parse(document.body.dataset.snapshot)[1]===1);
  await step(8);assert.equal((await read())[3],0);await shot("grass");
  await step(1);assert.equal((await read())[3],1,"the first clump frees its site");
  await act(()=>press("#tree"),()=>JSON.parse(document.body.dataset.snapshot)[1]===0);
  assert.deepEqual(await read(),initial);
},"lineage, drought, reset by keyboard, grass sites, touch, no page errors");
