"use strict";
const byId = id => document.getElementById(id);
const query = new URLSearchParams(location.search);
const ru = (query.get("lang") || navigator.language).startsWith("ru");
const choose = (a,b) => ru ? a : b;
document.documentElement.lang = choose("ru","en");
const show = (id,text) => { byId(id).textContent = text; };
show("reset",choose("↺ Сбросить","↺ Reset"));
show("language",choose("EN","RU"));
show("state",choose("Загрузка…","Loading…"));
show("credits",choose("Лицензии","Licences"));
show("version","AIVERSE 5.1.0  /  " + choose("Игровые механики","Game mechanics"));
byId("menu").ariaLabel = choose("Механики","Mechanics");
const languageLink = () => {
    const url = new URL(location.href);
    url.searchParams.set("lang",choose("en","ru"));
    byId("language").href = url.href;
};
languageLink();

function unavailable(message) {
    document.body.dataset.ready = "unsupported";
    show("state",choose("Недоступно","Unavailable"));
    show("result",message);
    for (const button of document.querySelectorAll("button")) button.disabled = true;
}

var Module = {
    canvas:byId("canvas"),
    russian:ru,
    reportUnavailable() {
        unavailable(choose("Для просмотра нужен WebGPU. Откройте демо в совместимом браузере.",
                           "WebGPU is required. Open this demo in a compatible browser."));
    },
    onAbort() {
        unavailable(choose("Не удалось загрузить AIVERSE. Обновите страницу.",
                           "AIVERSE could not load. Reload this page."));
    },
    addScene(index,id) {
        const button = document.createElement("button");
        button.dataset.widget = 3 + index;
        button.dataset.scene = id;
        button.disabled = true;
        const number = document.createElement("span");
        number.textContent = String(index+1).padStart(2,"0");
        button.append(number,id.toUpperCase());
        byId("menu").append(button);
        return (query.get("scene") || "").toLowerCase() === id;
    },
    describe(index,id,title,hint,primary,secondary) {
        // A new world has no result until its first frame, even on a same-scene reset.
        show("result","");
        const buttons = byId("menu").children;
        for (const button of buttons) button.setAttribute("aria-current",String(button === buttons[index]));
        buttons[index].scrollIntoView({block:"nearest",inline:"nearest"});
        show("mark",buttons[index].firstChild.textContent + " / " + id.toUpperCase());
        show("title",title);
        show("hint",hint);
        show("primary",primary);
        show("secondary",secondary);
        document.title = id.toUpperCase() + " · AIVERSE";
        const url = new URL(location.href);
        url.searchParams.set("scene",id);
        history.replaceState(null,"",url);
        languageLink();
    },
    attachLab() {
        for (const button of document.querySelectorAll("button")) {
            let code = "";
            button.onkeydown = e => { code = e.code; };
            button.onclick = e => {
                const family = e.pointerType === "touch" ? 1 : e.detail ? 0 : code === "Space" ? 3 : 2;
                Module._pulse(family,Number(button.dataset.widget));
            };
        }
        const cancel = () => Module._cancelInput();
        window.addEventListener("blur",cancel);
        for (const type of ["pointercancel","lostpointercapture","focusout","visibilitychange"])
            document.addEventListener(type,cancel);
    },
    present(text) {
        show("result",text);
        if (document.body.dataset.ready) return;
        document.body.dataset.ready = "true";
        show("state","● WebGPU");
        for (const button of document.querySelectorAll("button")) button.disabled = false;
    }
};
if (!navigator.gpu) Module.reportUnavailable();
else {
    const script = document.createElement("script");
    script.src = "index.js";
    script.onerror = Module.onAbort;
    document.body.append(script);
}
