// From apps/studio-web with Playwright available to Node. Native persistence is tested separately.
import assert from 'node:assert/strict';
import { createRequire } from 'node:module';
import { resolve } from 'node:path';
const require = createRequire(import.meta.url);
const { chromium } = require('playwright');
const { build } = require(resolve('node_modules/esbuild'));
const { outputFiles } = await build({
  bundle: true, write: false, outfile: 'ground.js', jsx: 'automatic', format: 'iife',
  stdin: { loader: 'tsx', resolveDir: process.cwd(), contents: `
    import {createRoot} from 'react-dom/client';
    import Inspector from './src/panels/TerrainGroundCoverInspector';
    import {saveLocale} from './src/locale';
    import './src/theme/tokens.css';
    import './src/ui/studio-ui.css';
    window.language = saveLocale;
    const root = createRoot(document.querySelector('main'));
    window.refresh = () => root.render(<Inspector project="Lake" snapshot={{}} onChanged={()=>window.changed++}/>);
    window.refresh();
  ` },
});
const browser = await chromium.launch({executablePath:process.env.SEASON_CHROMIUM,headless:true});
try {
  const page = await browser.newPage({viewport:{width:240,height:900}});
  page.setDefaultTimeout(5000);
  await page.setContent('<main></main>');
  await page.evaluate(() => {
    window.writes = [];
    window.changed = 0;
    window.initial = {seed: 5, custom: 'retained', kinds: [
      {id:'fern', model:['fern-a.glb','fern-b.glb'], tint:'green', perCell:{loam:1, moss:0.25}, scale:[0.5,2]},
    ]};
    let cover = window.initial;
    let originalJson = 'native-token-0';
    window.__aiverseLinux = {postMessage({id,method,params}) {
      const write = Object.hasOwn(params.params,'cover');
      if (write) window.writes.push({method,params});
      const fail = write && window.writes.length === 1;
      if (write && !fail) {
        cover = params.params.cover;
        originalJson = 'native-token-'+window.writes.length;
      }
      const result = fail ? {error:'Stale project'} : {ok:true, source:'rules.json',cover,originalJson,
        warnings:cover?.custom ? ['Unknown key'] : []};
      window.__aiverseReceive({id,result:{changed:write&&!fail,result}});
    }};
  });
  for (const file of outputFiles) {
    if (file.path.endsWith('.css')) await page.addStyleTag({content:file.text});
    else await page.addScriptTag({content:file.text});
  }
  const button = name => page.getByRole('button',{name,exact:true});
  const field = name => page.getByLabel(name,{exact:true});
  const fits = async () => assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth <= innerWidth), true);
  await page.getByText('Unknown key').waitFor();
  await fits();
  assert.equal(await field('Models').inputValue(), 'fern-a.glb\nfern-b.glb');
  await field('Radius').fill('257');
  await button('Apply cover').click();
  assert.equal(await page.evaluate(()=>window.writes.length),0);
  await field('Radius').fill('12.5');
  await page.evaluate(()=>window.refresh());
  await button('Add layer').click();
  await field('Layer ID').last().fill('loam');
  await button('Apply cover').click();
  await page.getByText(/distinct layer/).waitFor();
  await button('Remove layer 1').click();
  await field('Layer ID').last().fill('sand');
  await field('Models per cell').last().fill('0.5');
  await field('Cast shadow').check();
  await button('Apply cover').click();
  await page.getByText(/Stale project/).waitFor();
  assert.equal(await page.evaluate(()=>window.changed),0);
  assert.equal(await field('Radius').inputValue(),'12.5');
  await button('Apply cover').click();
  await page.getByText('Saved',{exact:true}).waitFor();
  const expected = {method:'studio.op',params:{op:'terrain_ground_cover',expectedProject:'Lake',params:{
    expected:'native-token-0',cover:{radius:12.5,chunk:8,seed:5,custom:'retained',kinds:[
      {id:'fern',model:['fern-a.glb','fern-b.glb'],tint:'green',perCell:{moss:0.25,sand:0.5},
       scale:[0.5,2],castShadow:true,maxSlope:0.7,sink:0},
    ]},
  }}};
  assert.deepEqual(await page.evaluate(()=>window.writes),[expected,expected]);
  await page.evaluate(()=>window.language('ru'));
  await button('Очистить покров').click();
  await button('Отмена').click();
  assert.equal(await page.evaluate(()=>window.changed),1);
  await fits();
  await button('Очистить покров').click();
  await button('Удалить').click();
  await page.getByText(/Добавьте вид/).waitFor();
  assert.deepEqual(await page.evaluate(()=>window.writes[2].params.params),{cover:null,expected:'native-token-2'});
  await button('Добавить вид').click();
  await field('ID слоя').fill('silt');
  await field('Модели').fill('../outside.glb');
  await button('Применить').click();
  await page.getByRole('alert').waitFor();
  assert.equal(await page.evaluate(()=>window.changed),2);
  await field('Модели').fill('content/fern.glb');
  await page.setViewportSize({width:1440,height:900});
  await fits();
  await button('Применить').click();
  await page.getByText('Сохранено',{exact:true}).waitFor();
  assert.equal(await page.evaluate(()=>window.writes[3].params.params.cover.kinds[0].model),'content/fern.glb');
  assert.equal(await page.evaluate(()=>window.changed),3);
  console.log('PASS ground cover React form at 240 and 1440 px, locales, bounds, layers, variants, guards, clear and recreate');
} finally { await browser.close(); }
