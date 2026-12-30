// Measure the packaged game without instrumenting or recompiling the renderer.
// Run against web/serve.py. Only the selected slot enters the temporary profile.
'use strict';

const fs = require('node:fs');
const { parseArgs } = require('node:util');

function positive(value, max) {
  const n = Number(value);
  if (!Number.isInteger(n) || n < 1 || n > max) throw new Error('Invalid number ' + value);
  return n;
}

function saveSlot(file, slot) {
  const { game, files } = JSON.parse(fs.readFileSync(file, 'utf8'));
  if (game !== 'kys-dragon') throw new Error('Expected a KYS Dragon browser backup');
  const selected = {};
  for (const bank of 'rsd') {
    const data = files?.[bank + slot + '.grp'];
    if (!data) throw new Error('Missing save slot ' + slot);
    selected[bank + '1.grp'] = data;
  }
  return Buffer.from(JSON.stringify({ game, files: selected }));
}

function percentiles(samples) {
  const s = samples.slice().sort((a,b) => a-b);
  if (!s.length) throw new Error('Too few frames to measure');
  const p = q => Number(s[Math.ceil(q * s.length) - 1].toFixed(2));
  return { median: p(.5), p95: p(.95), p99: p(.99), max: p(1) };
}

function intervals(samples) {
  return percentiles(samples.slice(1).map((v, i) => v - samples[i]));
}

async function main() {
  const { values: opt, positionals } = parseArgs({
    allowPositionals: true,
    options: {
      slot: { type:'string', default:'1' }, width: { type:'string', default:'1920' },
      port: { type:'string', default:'8765' }, seconds: { type:'string', default:'12' },
      cores: { type:'string' }, throttle: { type:'string', default:'1' },
      key: { type:'string', default:'Right' }, 'leg-ms': { type:'string', default:'500' },
      software: { type:'boolean' }, hud: { type:'boolean' }, menus: { type:'boolean' }
    }
  });
  if (positionals.length !== 1) throw new Error('Run node web/bench-walk.cjs BACKUP.json [--slot 1] [--key Right] [--leg-ms 500] [--cores 4] [--throttle 2] [--hud] [--menus]');
  const slot = positive(opt.slot,11), data = saveSlot(positionals[0],slot);
  const width = positive(opt.width,8192), height = Math.round(width * 9 / 16);
  const seconds = positive(opt.seconds,180), leg = positive(opt['leg-ms'],5000);
  const cores = opt.cores ? positive(opt.cores,256) : null;
  const throttle = positive(opt.throttle,20);
  const url = new URL('http://127.0.0.1:' + positive(opt.port,65535));
  const direction = ['Up','Right','Left','Down'].indexOf(opt.key);
  if (direction < 0) throw new Error('Use Up, Right, Left or Down for --key');

  const { chromium } = require('playwright');
  const args = opt.software ? ['--use-angle=swiftshader','--enable-unsafe-swiftshader'] : ['--enable-gpu'];
  if (!opt.software && process.platform === 'win32') args.push('--use-angle=d3d11');
  const browser = await chromium.launch({ headless:true, args,
    executablePath:process.env.PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH });
  try {
    const ctx = await browser.newContext({ viewport:{ width,height }, serviceWorkers:'block' });
    await ctx.route('**/*', route => {
      const request = new URL(route.request().url());
      return request.origin === url.origin ? route.continue() : route.abort();
    });
    const page = await ctx.newPage();
    page.setDefaultTimeout(60000);
    const errors = [];
    page.on('pageerror', e => errors.push(e.message));
    await page.addInitScript(n => {
      if (n) Object.defineProperty(navigator,'hardwareConcurrency',{ value:n });
    },cores);
    await page.goto(url.href);
    await page.waitForFunction(() => document.body.classList.contains('ready'));
    const env = await page.evaluate(() => {
      const gl = Module.canvas.getContext('webgl2') || Module.canvas.getContext('webgl');
      if (!gl) throw new Error('Expected the SDL WebGL renderer');
      const ext = gl.getExtension('WEBGL_debug_renderer_info');
      const state = window.walk = { presented:[], departure:[], work:[], departureWork:[], raf:[], strips:0, panWidths:{},
        bytes:0, fullUploads:0, departureUploads:0, texturesCreated:0, active:false };
      const create = gl.createTexture;
      gl.createTexture = function() {
        if (state.active) ++state.texturesCreated;
        if (state.overlay) ++state.overlay[state.overlay.warm ? 'texturesCreated' : 'openingTextures'];
        return create.call(this);
      };
      // Count CPU-backed screen uploads, including during menu entry. Empty
      // render-target allocations and GPU-to-GPU copies are not uploads.
      const observe = (w,h) => {
        if (w >= gl.drawingBufferWidth && h >= gl.drawingBufferHeight) {
          if (state.active) ++state.fullUploads;
          else if (state.overlay) ++state.overlay.fullUploads;
          else if (state.departedAt) ++state.departureUploads;
        }
      };
      const image = gl.texImage2D;
      gl.texImage2D = function(...args) {
        if (args.length >= 9 && args[8] != null) observe(args[3],args[4]);
        return image.apply(this,args);
      };
      const upload = gl.texSubImage2D;
      gl.texSubImage2D = function(...args) {
        const [, , , , w,h] = args;
        observe(w,h);
        if (state.active && Number.isInteger(w) && Number.isInteger(h)) {
          state.bytes += w*h*4;
          // A diagonal pan exposes a short strip across the full crop.
          // A completely new page has a full upload instead.
          if (w >= 1024 && h > 0 && h < 128) {
            // The linear filter can add a texel on either side. Round
            // the crop to its original width even at a page boundary.
            const width = w - w % 4;
            state.panWidths[width] = (state.panWidths[width] || 0) + 1;
            ++state.strips;
          }
        }
        return upload.apply(this,args);
      };
      const present = Module.gamePresented;
      Module.gamePresented = function(workMs, ...args) {
        if (state.overlay && typeof workMs === 'number')
          (state.overlay.warm ? state.overlay.work : state.overlay.opening).push(workMs);
        if (state.active) {
          state.presented.push(performance.now());
          if (typeof workMs === 'number') state.work.push(workMs);
        } else if (state.departedAt) {
          state.departure.push(performance.now());
          if (typeof workMs === 'number') state.departureWork.push(workMs);
        }
        return present.call(this, workMs, ...args);
      };
      const frame = t => { if (state.active) state.raf.push(t); requestAnimationFrame(frame); };
      requestAnimationFrame(frame);
      return { gameScript, cores:navigator.hardwareConcurrency, width:gl.drawingBufferWidth,
        height:gl.drawingBufferHeight, webgl:gl.getParameter(gl.VERSION),
        gpu:ext && gl.getParameter(ext.UNMASKED_RENDERER_WEBGL) };
    });
    await page.locator('#menu').click();
    await page.locator('#save-file').setInputFiles({ name:'slot.json', mimeType:'application/json', buffer:data });
    await page.waitForFunction(() => document.querySelector('#message').textContent.length);
    const message = await page.locator('#message').textContent();
    if (!message.includes('导入完成')) throw new Error(message);
    await page.locator('#close').click();
    for (const key of ['ArrowDown','Enter','Enter']) {
      await page.keyboard.press(key,{ delay:40 });
      await page.waitForTimeout(170);
    }
    await page.waitForFunction(() => document.getElementById('busy').hidden);
    await page.waitForTimeout(1500);
    const keys = async (...names) => {
      for (const key of names) {
        await page.keyboard.press(key,{ delay:40 });
        await page.waitForTimeout(90);
      }
    };
    if (opt.hud) {
      // World labels are off in the standard Dragon ini. Toggle them via
      // System > Settings in this temporary browser profile only.
      await keys('Escape','ArrowUp','Enter','ArrowDown','ArrowDown','Enter',
        ...Array(5).fill('ArrowUp'),'Enter','Escape','Escape','Escape');
      await page.waitForTimeout(500);
    }
    if (throttle > 1) {
      const cdp = await ctx.newCDPSession(page);
      await cdp.send('Emulation.setCPUThrottlingRate',{ rate:throttle });
    }
    const result = await page.evaluate(async ({ direction,leg,seconds }) => {
      const key = (d,down) => {
        const name = 'Arrow' + ['Up','Right','Left','Down'][d];
        const code = [38,39,37,40][d];
        Module.canvas.dispatchEvent(new KeyboardEvent(down ? 'keydown' : 'keyup',
          { key:name,code:name,keyCode:code,which:code,bubbles:true,cancelable:true }));
      };
      let d=direction;
      const delay = ms => new Promise(resolve => setTimeout(resolve,ms));
      walk.departedAt=performance.now();
      key(d,true);
      const timer = setInterval(() => { key(d,false); d=3-d; key(d,true); },leg);
      try {
        await delay(leg*2);
        const start=performance.now();
        const firstTripMs=start-walk.departedAt;
        walk.active=true;
        await delay(seconds*1000);
        walk.active=false;
        return { ...walk, firstTripMs, elapsed:performance.now()-start,
          resources:performance.getEntriesByType('resource').filter(e => e.startTime>=start).length };
      } finally {
        clearInterval(timer);
        key(d,false);
      }
    },{ direction,leg,seconds });
    const menus = {};
    if (opt.menus) {
      await page.waitForTimeout(500);
      const measure = async (name,...sequence) => {
        await page.evaluate(() => {
          walk.departedAt=0;
          walk.overlay={ opening:[],work:[],fullUploads:0,warm:false,
            openingTextures:0,texturesCreated:0,start:performance.now() };
        });
        await keys(...sequence);
        await page.waitForFunction(() => document.getElementById('busy').hidden);
        await page.waitForTimeout(700);
        await page.evaluate(() => { walk.overlay.warm=true; });
        await page.waitForTimeout(3000);
        const sample=await page.evaluate(() => {
          const result=walk.overlay;
          walk.overlay=null;
          result.resources=performance.getEntriesByType('resource').filter(e => e.startTime>=result.start).length;
          return result;
        });
        if (!sample.opening.length) throw new Error('No presentation opening ' + name);
        menus[name]={ fullUploads:sample.fullUploads, resourceRequests:sample.resources,
          openingTextures:sample.openingTextures, texturesCreated:sample.texturesCreated, openingFrames:sample.opening.length,
          openingMaxMs:percentiles(sample.opening).max, frames:sample.work.length,
          frameWorkMs:sample.work.length ? percentiles(sample.work) : null };
      };
      await measure('commands','Escape');
      await measure('status','ArrowDown','ArrowDown','ArrowDown','Enter');
      await measure('inventory','Escape','ArrowUp','Enter','Enter');
    }
    if (errors.length) throw new Error(errors.join('\n'));
    if (!result.strips) throw new Error('No scrolling strips detected. Choose an open path in an HD biome map.');
    const widths = Object.keys(result.panWidths);
    if (widths.length > 1) throw new Error('Map crop changed during the walk (' + widths.join(', ') +
      ' texels). Check for a scene transition or zoom change and choose a shorter --leg-ms.');
    const perSecond = x => +(1000*x/result.elapsed).toFixed(2);
    console.log(JSON.stringify({ ...env, slot, throttle, direction:opt.key, legMs:leg,
      firstRoundTrip:{
        elapsedMs:Math.round(result.firstTripMs), frames:result.departure.length,
        fullUploads:result.departureUploads,
        firstPresentMs:result.departure.length ? +(result.departure[0]-result.departedAt).toFixed(2) : null,
        presentIntervalMs:result.departure.length>1 ? intervals(result.departure) : null,
        frameWorkMs:result.departureWork.length ? percentiles(result.departureWork) : null
      },
      panWidthTexels:Number(widths[0]), elapsedMs:Math.round(result.elapsed), frames:result.presented.length,
      presentedPerSecond:perSecond(result.presented.length), presentIntervalMs:intervals(result.presented),
      frameWorkMs:result.work.length ? percentiles(result.work) : null,
      animationFrameMs:intervals(result.raf), panStripsPerSecond:perSecond(result.strips),
      textureMBPerSecond:perSecond(result.bytes/1e6), fullUploads:result.fullUploads,
      resourceRequests:result.resources, texturesCreated:result.texturesCreated,
      hud:!!opt.hud, menus:opt.menus ? menus : undefined },null,2));
    if (result.departureUploads || result.fullUploads || Object.values(menus).some(m => m.fullUploads))
      throw new Error('Full framebuffer upload during WebGL measurement');
  } finally {
    await browser.close();
  }
}

main().catch(e => { console.error(e.message); process.exitCode=1; });
