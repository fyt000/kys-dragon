// Exercise the packaged launcher and SDL keyboard path in fresh browser profiles.
// Run web/serve.py first, then node web/check-touch.cjs [port] with Playwright installed.
'use strict';
const assert = require('node:assert/strict');
const {chromium} = require('playwright');

async function check(browser, url, cores) {
  const context = await browser.newContext({
    viewport:{width:844,height:390}, isMobile:true, hasTouch:true, serviceWorkers:'block'
  });
  try {
    const page = await context.newPage();
    const errors = [];
    page.on('pageerror', e => errors.push(e.message));
    await page.addInitScript(n => Object.defineProperty(navigator, 'hardwareConcurrency', {value:n}), cores);
    await page.goto(url);
    const visible = selector => page.locator(selector).waitFor({state:'visible'});
    const hidden = selector => page.locator(selector).waitFor({state:'hidden'});
    const tap = selector => page.locator(selector).tap();
    await visible('.ready #controls');
    assert.equal(await page.evaluate(() => workers), cores > 1);
    await tap('#toggle-pad');
    await hidden('#pad');
    await tap('#toggle-pad');
    await visible('#pad');
    const session = await context.newCDPSession(page);
    async function press(selector) {
      const box = await page.locator(selector).boundingBox();
      await session.send('Input.dispatchTouchEvent', {type:'touchStart',
        touchPoints:[{x:box.x + box.width/2, y:box.y + box.height/2}]});
    }
    async function openOptions() {
      await press('#toggle-pad');
      await visible('#pad-options');
      await session.send('Input.dispatchTouchEvent', {type:'touchEnd',touchPoints:[]});
    }
    await openOptions();
    await tap('#pad-options input[name=floating]');
    await tap('#pad-options button[value=save]');
    await page.waitForFunction(() => Module.touchControls.floating);
    await page.reload();
    await visible('.ready #controls');
    assert(await page.evaluate(() => Module.touchControls.floating));
    await page.evaluate(() => {
      window.keys = [];
      for (const type of ['keydown','keyup']) Module.canvas.addEventListener(type, e => keys.push(type + e.code));
    });
    await openOptions();
    const scale = page.locator('#pad-options input[name=scale]');
    await scale.focus();
    await page.keyboard.press('ArrowRight');
    await page.keyboard.press('Enter');
    await hidden('#pad-options');
    await openOptions();
    assert.equal(await scale.inputValue(), '101');
    await scale.focus();
    await page.keyboard.press('Escape');
    await hidden('#pad-options');
    assert.deepEqual(await page.evaluate(() => keys), []);
    await press('[data-key=ArrowDown]');
    await session.send('Input.dispatchTouchEvent', {type:'touchCancel',touchPoints:[]});
    await tap('[data-key=ArrowUp]');
    assert.deepEqual(await page.evaluate(() => keys),
      ['keydownArrowDown','keyupArrowDown','keydownArrowUp','keyupArrowUp']);
    // Losing a touch must release movement without selecting or backing out.
    for (const selector of ['#confirm-pad', '#back-pad']) {
      await press(selector);
      await session.send('Input.dispatchTouchEvent', {type:'touchCancel', touchPoints:[]});
      assert.deepEqual(await page.evaluate(() => keys.slice(4)), []);
    }
    await tap('#confirm-pad');
    await visible('#name-input');
    await hidden('#controls');
    await tap('#name-form button[type=submit]');
    await visible('#controls');
    // Tap the stats confirmation in game coordinates, outside the key overlay.
    const bounds = await page.locator('#canvas').boundingBox();
    await page.touchscreen.tap(bounds.x + bounds.width * .61, bounds.y + bounds.height * .945);
    await hidden('#controls');
    assert.deepEqual(errors, []);
    console.log('PASS mobile controls, ' + (cores > 1 ? 'threaded' : 'single-threaded'));
  } finally {
    await context.close();
  }
}

async function main() {
  const url = 'http://127.0.0.1:' + Number(process.argv[2] || 8765);
  const browser = await chromium.launch({headless:true, executablePath:process.env.PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH,
    args:['--use-angle=swiftshader','--enable-unsafe-swiftshader']});
  try {
    for (const cores of [1,4]) await check(browser, url, cores);
    const desktop = await browser.newPage({serviceWorkers:'block'});
    await desktop.goto(url);
    await desktop.locator('body.ready').waitFor();
    assert(await desktop.locator('#controls').isHidden());
    console.log('PASS desktop default');
    await desktop.addInitScript(() => Object.defineProperty(navigator, 'maxTouchPoints', {value:5}));
    await desktop.reload();
    await desktop.locator('body.ready').waitFor();
    assert(await desktop.locator('#controls').isHidden());
    await desktop.mouse.click(300, 120);
    assert(await desktop.locator('#controls').isHidden());
    const session = await desktop.context().newCDPSession(desktop);
    await session.send('Emulation.setTouchEmulationEnabled', {enabled:true, maxTouchPoints:5});
    await session.send('Input.dispatchTouchEvent', {type:'touchStart',touchPoints:[{x:300,y:120}]});
    await session.send('Input.dispatchTouchEvent', {type:'touchEnd',touchPoints:[]});
    await desktop.locator('#controls').waitFor({state:'visible'});
    console.log('PASS touch-capable desktop waits for touch');
  } finally {
    await browser.close();
  }
}
main().catch(error => { console.error(error); process.exitCode = 1; });
