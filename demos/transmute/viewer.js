"use strict";
const byId = id => document.getElementById(id);
const ru = (new URLSearchParams(location.search).get("lang") || navigator.language).startsWith("ru");
const choose = (a,b) => ru ? a : b;
if (!ru) {
  document.documentElement.lang = "en";
  for (const [id,label] of Object.entries({
    reset:"↺ Reset", lede:"Swap the properties of objects and see how their behaviour changes.",
    massTitle:"Object mass", floorTitle:"Floor elasticity", swap:"Swap mass",
    spring:"Swap for 6 s", drop:"Drop ball", credits:"Licences",
    massHint:"The coin rests on a pressure plate. Give it the weight’s mass to open the gate.",
    bounceHint:"Give the floor the spring’s elasticity for 6 seconds. Compare how high the ball bounces before and after the swap."
  })) byId(id).textContent = label;
}
const kg = choose(" кг"," kg"), metre = choose(" м"," m");
const decimal = v => ru ? v.toFixed(2).replace(".",",") : v.toFixed(2);
// DOM bridge for accessibility, layout and completed widget activations.
// AIVERSE owns the clock, the ECS, the camera and the entire rendering pass.
Module.reportUnavailable=()=>{
  document.body.dataset.ready="unsupported";
  byId("status").textContent=choose("Для просмотра нужен WebGPU. Откройте демо в совместимом браузере.",
                                    "WebGPU is required. Open this demo in a supported browser.");
  for(const button of document.querySelectorAll("button")) button.disabled=true;
};
Module.attachLab=()=>{
  const root=byId("stage");
  function resize() {
    const bounds=root.getBoundingClientRect();
    const slot=id=>{
      const r=byId(id).getBoundingClientRect();
      return [r.left-bounds.left,r.top-bounds.top,r.width];
    };
    Module._layoutLab(bounds.width,bounds.height,Math.min(2,Math.max(1,devicePixelRatio)),
                      ...slot("mass"),...slot("bounce"),ru?1:0);
  }
  new ResizeObserver(resize).observe(root);
  window.addEventListener("resize",resize);
  resize();
  for(const button of document.querySelectorAll("button")) {

    let key="Enter";
    button.onkeydown=e=>{key=e.code};
    button.onclick=e=>{
      const family=e.pointerType==="touch"?1:e.detail?0:key==="Space"?3:2;
      Module._pulse(family,Number(button.dataset.widget));
    };
  }
  window.addEventListener("blur",()=>Module._cancelInput());
  document.addEventListener("pointercancel",()=>Module._cancelInput());
};
const label=byId("spring").textContent;
Module.presentStats=(coin,open,floor,peak,remaining)=>{
  if(document.body.dataset.ready!=="true") {
    document.body.dataset.ready="true";
    byId("status").textContent="AIVERSE 5.1.0  /  ECS  ·  WebGPU";
    for(const button of document.querySelectorAll("button")) button.disabled=false;
  }
  const show=(id,text)=>{if(byId(id).textContent!==text) byId(id).textContent=text;};
  show("load",choose("На плите ","Plate load ")+coin+kg);
  show("gate",open?choose("Ворота открыты","Gate open"):choose("Ворота закрыты","Gate closed"));
  show("retention",choose("Пол ","Floor ")+Math.round(floor*100)+"%");
  show("peak",choose("Отскок ","Rebound ")+decimal(peak)+metre);
  byId("spring").disabled=remaining>0;
  show("spring",remaining>0?choose("Возврат через ","Restores in ")+
    (ru?remaining.toFixed(1).replace(".",","):remaining.toFixed(1))+choose(" с"," s"):label);
};
