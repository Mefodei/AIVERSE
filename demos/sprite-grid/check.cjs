const assert=require("node:assert/strict"),{main}=require("../shared/check.cjs");
main(["cold","repeat","mobile"],async({page,visit,press,shot})=>{
  const dents=n=>page.waitForFunction(n=>document.body.dataset.points===String(n),n),triangles=n=>page.waitForFunction(n=>document.body.dataset.triangles===String(n),n);
  await dents(0);await triangles(252);
  const size=page.viewportSize(),mobile=visit==="mobile";
  const spot=(x,y)=>mobile?page.touchscreen.tap(size.width*x,size.height*y):page.mouse.click(size.width*x,size.height*y);
  await spot(mobile?.5:.62,mobile?.3:.36);await dents(1);
  if(visit!=="cold"){await shot("dent");return}
  await page.mouse.move(700,420);await page.mouse.down();await page.mouse.move(760,430,{steps:4});await page.mouse.up(); // turns the view, no dent
  await press("#hit");await dents(2);
  await press("#preset");await dents(2);await shot("preset");
  await page.focus("#columns");await page.keyboard.press("End");await triangles(1824);
  await press("#mesh");await page.waitForTimeout(1500);await shot("mesh");
  await page.focus("#columns");await page.keyboard.press("Home");await triangles(8);
  await press("#undo");await dents(1);
  await page.focus("#reset");await page.keyboard.press("Space");await dents(0);await triangles(252);
  assert.equal(await page.getAttribute("#mesh","aria-pressed"),"false");
},"click and touch on the plate, turning the view, 8 to 1824 triangles, keyboard, undo, reset, no page errors");
