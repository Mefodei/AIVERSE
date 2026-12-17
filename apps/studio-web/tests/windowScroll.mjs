// Run after npm run build with Playwright available on NODE_PATH.
import assert from 'node:assert/strict';
import { createRequire } from 'node:module';
const { chromium } = createRequire(import.meta.url)('playwright');
const browser = await chromium.launch({
  executablePath: process.env.PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH,
  args: ['--allow-file-access-from-files'],
});
try {
  const page = await browser.newPage();
  await page.addInitScript(() => localStorage.setItem('aiverse.studio.tour.v1', '1'));
  await page.goto(new URL('../dist/index.html', import.meta.url).href);
  await page.locator('.studio-statusbar').waitFor();
  await page.getByRole('tab', {name: 'Project', exact: true}).first().click();
  // The host mounts the background plugin bootstrap directly under body.
  const frames = await page.evaluate(() => {
    const frame = document.createElement('iframe');
    frame.className = 'plugin-window__frame';
    frame.hidden = true;
    document.body.append(frame);
    const hidden = [getComputedStyle(frame).display, frame.offsetHeight];
    const slot = document.createElement('div');
    slot.className = 'plugin-slot__sandbox';
    slot.style.height = '48px';
    document.body.append(slot);
    slot.append(frame);
    const hiddenInSlot = frame.offsetHeight;
    frame.hidden = false;
    const visibleInSlot = frame.offsetHeight;
    document.body.append(frame);
    const windowHeight = frame.offsetHeight;
    frame.remove();
    slot.remove();
    return { hidden, hiddenInSlot, visibleInSlot, windowHeight };
  });
  assert.deepEqual(frames.hidden, ['none', 0]);
  assert.equal(frames.hiddenInSlot, 0);
  assert.equal(frames.visibleInSlot, 48);
  assert.ok(frames.windowHeight >= 240);
  for (const [width, height] of [[1440,900], [960,620], [600,400], [1440,900]]) {
    await page.setViewportSize({width, height});
    const state = await page.evaluate(() => {
      // An out-of-flow overlay must never extend the document beyond the host.
      const probe = document.createElement('div');
      probe.style.cssText = 'position:absolute;top:100%;width:1px;height:240px';
      document.querySelector('.studio').append(probe);
      window.scrollTo(120, 120);
      const root = document.scrollingElement;
      const bar = document.querySelector('.studio-statusbar');
      const result = [root.scrollWidth, root.scrollHeight, scrollX, scrollY, bar.getBoundingClientRect().bottom];
      probe.remove();
      return result;
    });
    assert.deepEqual(state, [width, height, 0, 0, height]);
    if (height === 620) {
      const body = page.locator('[data-panel="project"] .au-panel__body').first();
      assert.ok(await body.evaluate(el => { el.scrollTop = 48; return el.scrollTop; }) > 0);
      assert.equal(await page.evaluate(() => scrollY), 0);
    }
    console.log('PASS', width, height);
  }
} finally {
  await browser.close();
}
