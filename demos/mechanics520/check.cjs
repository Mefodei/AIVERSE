const assert=require("node:assert/strict"),{main}=require("../shared/check.cjs");
// Status after the first command and after the second one, in English and in Russian for a touch screen.
const outcomes={chronos:["Recording","Vault open"],nexus:["90 + 90","Disconnected"],polaris:["left","18 N"],palimpsest:["collapsed","restored"],oath:["Blocked 1","broken"],
  resonance:["160 Hz","Link open"],parallax:["Bridge complete","Gap open"],forensics:["Witness 1","Alibi 1"],umbra:["Shadow left","Pinned"],fold:["turned 90","unavailable"],glyph:["first sign","Gate open"]};
main(["cold","mobile"],async({page,visit,press,shot})=>{
  const status=text=>page.waitForFunction(text=>document.getElementById("result").textContent.includes(text),text),choose=id=>press(`[data-scene="${id}"]`);
  const ids=await page.evaluate(()=>[...document.querySelectorAll("#menu button")].map(b=>b.dataset.scene));
  assert.deepEqual(ids,Object.keys(outcomes));
  if(visit==="mobile"){
    await choose("glyph");await press("#secondary");await status("Не все знаки");await shot("glyph");
    await choose("nexus");await press("#primary");await status("90 + 90");await shot("nexus");
    return;
  }
  for(const id of ids){
    await choose(id);await page.waitForFunction(id=>new URL(location.href).searchParams.get("scene")===id&&document.getElementById("result").textContent,id);
    assert.equal(await page.getAttribute(`[data-scene="${id}"]`,"aria-current"),"true");
    assert(!/[а-яё]/i.test(await page.innerText("aside")));
    const before=await page.evaluate(()=>document.getElementById("result").textContent);
    await press("#primary");await status(outcomes[id][0]);
    if(id==="glyph"){await press("#primary");await status("second sign")}
    if(id==="chronos")await status("Path recorded");
    await page.focus("#secondary");await page.keyboard.press("Enter");await status(outcomes[id][1]);
    await shot(id);
    if(id==="fold"){await press("#primary");await status("denied")}
    await page.focus("#reset");await page.keyboard.press("Space");await status(before.split(" · ")[0]);
    console.log(id,"ok");
  }
},"11 scenes, both commands, reset by keyboard, links, touch, RU and EN, no page errors");
