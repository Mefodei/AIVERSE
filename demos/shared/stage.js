"use strict";
// The page side of demos/shared/Stage.h: language, buttons and sliders. No drawing here.
const $=id=>document.getElementById(id),address=new URL(location.href);
const ru=(address.searchParams.get("lang")||navigator.language).startsWith("ru"),t=(a,b)=>ru?a:b;
document.documentElement.lang=t("ru","en");address.searchParams.set("lang",t("en","ru"));$("lang").href=address;$("lang").textContent=t("EN","RU");
const texts=all=>{for(const [id,pair] of Object.entries(all))$(id).textContent=t(...pair)};
const say=text=>{$("busy").hidden=!text;$("busy").textContent=text||""};
say(t("Загрузка…","Loading…"));
// Long work blocks the page, so its text is shown a frame earlier.
function command(device,id,value,text){
  if(!text){Module._control(device,id,value);return}
  say(t(...text));requestAnimationFrame(()=>setTimeout(()=>{Module._control(device,id,value);say("")}));
}
// The engine listens on the window and cancels keys. Keys pressed on a control of the page belong to that control.
let code="";
for(const type of ["keydown","keyup"])window.addEventListener(type,e=>{if(e.target.closest?.("button,input,a")){if(type==="keydown")code=e.code;e.stopImmediatePropagation()}},true);
function widget(b,id,value,text){
  b.disabled=false;
  b.onclick=e=>command(e.pointerType==="touch"?1:e.detail?0:code==="Space"?3:2,id,value(),text);
}
function slider(s,id,text){s.disabled=false;s[text?"onchange":"oninput"]=()=>command(0,id,+s.value,text)}
var Module={canvas:$("canvas"),onAbort(){say(t("Ошибка запуска. Обновите страницу.","Cannot start. Reload the page."))}};
Module.canvas.addEventListener("webglcontextlost",()=>say(t("WebGL недоступен.","WebGL is unavailable.")));
// Calls `ready` after the first picture.
function engine(ready){window.stageReady=()=>{ready();for(const type of ["blur","visibilitychange"])window.addEventListener(type,()=>Module._cancelInput(),true);say("");document.body.dataset.ready="true"}}
