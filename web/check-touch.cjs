// Exercise the packaged launcher and SDL keyboard path in fresh browser profiles.
// Run web/serve.py first, then node web/check-touch.cjs [port] with Playwright installed.
'use strict';
const assert = require('node:assert/strict');
const {chromium} = require('playwright');

// Exercise the real overlay without requiring a game archive or a WASM build.
async function checkWheel(browser) {
  const page = await browser.newPage({viewport:{width:844,height:390}, isMobile:true, hasTouch:true});
  const html = require('node:fs').readFileSync(__dirname + '/index.html', 'utf8');
  await page.setContent(html.split('<div id="overlay">')[0]);
  await page.addScriptTag({path:__dirname + '/touch-controls.js'});
  await page.evaluate(() => {
    document.body.classList.add('ready');
    const canvas = document.querySelector('canvas');
    window.keys = [];
    canvas.onkeydown = e => keys.push(e.code);
    canvas.onkeyup = e => keys.push('-' + e.code);
    window.controls = setupDragonTouch(canvas, true, new Set());
    controls.setMode('world');
  });
  const box = await page.locator('#pad').boundingBox();
  assert(Math.abs(box.width - 844 / 6 * 1.1) < 1);
  const r = box.width / 2;
  const point = (x,y) => [box.x + r*(1+x), box.y + r*(1+y)];
  const read = () => page.evaluate(() => keys.splice(0));
  for (const [x,y,key] of [[0,-.8,'Up'],[.8,-.4,'Up'],[.8,0,'Right'],[.8,.4,'Right'],
      [0,.8,'Down'],[-.8,.4,'Down'],[-.8,0,'Left'],[-.8,-.4,'Left']]) {
    await page.touchscreen.tap(...point(x,y));
    assert.deepEqual(await read(), ['Arrow'+key, '-Arrow'+key]);
  }
  await page.mouse.move(...point(.8,-.4));
  await page.mouse.down();
  assert.equal(await page.locator('#pad .pressed').getAttribute('data-key'), 'ArrowUp');
  await page.mouse.move(...point(.8,-.15));
  assert.deepEqual(await read(), ['ArrowUp']);
  await page.mouse.move(...point(.8,0));
  await page.mouse.move(...point(0,0));
  await page.mouse.up();
  assert.deepEqual(await read(), ['-ArrowUp','ArrowRight','-ArrowRight']);
  await page.evaluate(() => controls.setMode('menu'));
  await page.touchscreen.tap(...point(.8,-.4));
  assert.deepEqual(await read(), ['ArrowRight','-ArrowRight']);
  for (const [id,key] of [['confirm-pad','Enter'],['back-pad','Escape']]) {
    const button = await page.locator('#' + id).boundingBox();
    await page.touchscreen.tap(button.x - 3, button.y + button.height / 2);
    assert.deepEqual(await read(), [key, '-' + key]);
  }
  await page.close();
  console.log('PASS direction wheel');
}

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
    assert.equal(await scale.inputValue(), '111');
    await scale.focus();
    await page.keyboard.press('Escape');
    await hidden('#pad-options');
    assert.deepEqual(await page.evaluate(() => keys), []);
    await press('[data-key=ArrowDown]');
    await session.send('Input.dispatchTouchEvent', {type:'touchCancel',touchPoints:[]});
    const up = await page.locator('[data-key=ArrowUp]').boundingBox();
    await page.touchscreen.tap(up.x + up.width/2, up.y + up.height/2);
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
    await checkWheel(browser);
    if (process.argv[2] === '--wheel') return;
    for (const cores of [1,4]) await check(browser, url, cores);
    // At 1080p, rounding the 800x450 logical canvas up to 3x used to
    // abort HD startup. Cross the 2x and 4x thresholds in the same game.
    const desktop = await browser.newPage({serviceWorkers:'block', viewport:{width:1920,height:1080}});
    await desktop.goto(url);
    await desktop.locator('body.ready').waitFor();
    assert(await desktop.locator('#controls').isHidden());
    for (const width of [1280, 2000, 1920]) {
      await desktop.setViewportSize({width, height:width * 9 / 16});
      await desktop.waitForFunction(w => Module.canvas.width === w, width);
    }
    await desktop.keyboard.press('Enter', {delay:80});
    await desktop.locator('#name-input').waitFor({state:'visible'});
    console.log('PASS desktop HD startup, resize and input');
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
