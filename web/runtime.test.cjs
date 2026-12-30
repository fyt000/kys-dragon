const test = require('node:test');
const assert = require('node:assert/strict');
const {readFileSync} = require('node:fs');
const {runInNewContext} = require('node:vm');
const {gzipSync} = require('node:zlib');

// Exercise the actual pre-JS hooks with controllable bundle reads. Only
// FS.open may enter Asyncify, including when it joins a background request.
async function runtime({navigator={},sizes={faces:2,icons:1,scene:1}}={}) {
  let now = 100;
  const files = {'/portrait':['faces',1], '/variant':['faces',1], '/item':['icons',1], '/tile':['scene',1]};
  const bundles = {faces:[['/portrait',0,1],['/variant',1,1]], icons:[['/item',0,1]], scene:[['/tile',0,1]]};
  const nodes = new Map(), reads = [], foreground = [], suspensions = [];
  const noop = () => {};
  const FS = {
    mkdirTree:noop, mount:noop, symlink:noop, unlink:noop, chdir:noop, open:noop,
    syncfs:(_,done)=>done(), analyzePath:()=>({exists:true}),
    writeFile(path) {
      let ready;
      const loaded = new Promise(resolve=>{ready=resolve;});
      nodes.set(path,{loaded,
        get dragonLoaded() { return !!this.contents; },
        set dragonLoaded(value) { if (value) ready(); }
      });
    },
    lookupPath(path) {
      if (!nodes.has(path)) throw new Error('ENOENT');
      return {node:nodes.get(path)};
    }
  };
  const Module = {
    assetManifest:{files,bundles,sizes,startup:[],preload:[],play:['scene','icons'],biomes:['scene']}, startupPacks:new Map(),
    canvas:{addEventListener:noop}, assetStarted:name=>foreground.push(name),
    assetDecoding:noop, assetFinished:noop,
    readPack:(name,visible)=>new Promise((resolve,reject)=>reads.push({name,visible,resolve,reject}))
  };
  const Asyncify = {handleSleep:fn=>suspensions.push(new Promise(fn))};
  await new Promise((resolve,reject)=>{
    Module.onAbort=reject;
    runInNewContext(readFileSync(require.resolve('./runtime.js'),'utf8'),{
      Module, FS, Asyncify, navigator, IDBFS:{}, Blob, Response, DecompressionStream, Date:{now:()=>now},
      addRunDependency:noop, removeRunDependency:resolve
    });
    Module.preRun[0]();
  });
  return {Module,FS,nodes,reads,foreground,suspensions,prepare:Module.prefetchArtwork,
    reset:Module.resetArtworkRetries, due:Module.artworkRefreshDue, advance:ms=>{now+=ms;}};
}

test('data saver skips predictions but permits visible art, required opens and the confirmed map', async () => {
  const {Module,prepare,reads,nodes} = await runtime({navigator:{connection:{saveData:true}}});
  Module.preparePlay();
  prepare('/tile',true);
  assert.deepEqual(reads,[]);
  prepare('/portrait');
  Module.prepareMap();
  assert.deepEqual(reads.map(r=>r.name),['faces']);
  reads[0].resolve(gzipSync('ab'));
  await nodes.get('/portrait').loaded;
  await new Promise(resolve=>setImmediate(resolve));
  assert.deepEqual(reads.map(r=>r.name),['faces','scene']);
});

test('measured slow link prioritizes visible UI and drops cancelled title predictions', async () => {
  const {Module,prepare,reads,nodes} = await runtime();
  Module.sampleTransfer(256*1024, 1000);
  Module.preparePlay();
  prepare('/portrait');
  assert.deepEqual(reads.map(r=>r.name),['scene']);
  Module.cancelPlay();
  reads[0].resolve(gzipSync('t'));
  await nodes.get('/tile').loaded;
  await new Promise(resolve=>setImmediate(resolve));
  assert.deepEqual(reads.map(r=>r.name),['scene','faces']);
});

test('byte budget limits parallel reads, fast devices expand it, and required opens bypass it', async () => {
  const opts={sizes:{faces:4<<20,icons:4<<20,scene:4<<20},navigator:{deviceMemory:8}};
  const {Module,reads,prepare,FS,suspensions} = await runtime(opts);
  prepare('/portrait\n/item',true);
  assert.equal(reads.length,1);
  FS.open('/item');
  assert.deepEqual(reads.map(r=>r.visible),[false,true]);
  Module.sampleTransfer(4<<20,500);
  prepare('/tile',true);
  assert.equal(reads.length,2);
  reads[1].resolve(gzipSync('i'));
  await suspensions[0];
  assert.deepEqual(reads.map(r=>r.name),['faces','icons','scene']);
  const fast=await runtime(opts);
  fast.Module.sampleTransfer(4<<20,500);
  fast.prepare('/portrait\n/item\n/tile',true);
  assert.equal(fast.reads.length,3);
});

test('UI files share silent background reads and become ready independently', async () => {
  const {FS,nodes,reads,foreground,suspensions,prepare} = await runtime();
  assert.equal(prepare('/missing'),0);
  assert.equal(prepare('/portrait\n/variant\n/item'),1);
  assert.equal(prepare('/item'),1);
  assert.deepEqual(reads.map(r=>[r.name,r.visible]),[['faces',false],['icons',false]]);
  reads[1].resolve(gzipSync('i'));
  await nodes.get('/item').loaded;
  assert.equal(prepare('/item'),0);
  FS.open('/item');
  assert.equal(prepare('/portrait'),1);
  assert.deepEqual(suspensions,[]);
  assert.deepEqual(foreground,[]);
  reads[0].resolve(gzipSync('ab'));
  await nodes.get('/variant').loaded;
  assert.equal(prepare('/portrait\n/variant'),0);
  assert.equal(nodes.get('/variant').contents[0],98);
});

test('required scene opens still suspend and promote an in-flight prefetch', async () => {
  const {FS,reads,foreground,suspensions,prepare} = await runtime();
  assert.equal(prepare('/tile'),1);
  FS.open('/tile');
  assert.deepEqual(foreground,['scene']);
  assert.equal(suspensions.length,1);
  assert.equal(reads.length,1);
  reads[0].resolve(gzipSync('t'));
  await suspensions[0];
  assert.equal(prepare('/tile'),0);
  FS.open('/tile');
  assert.equal(suspensions.length,1);
});

test('failed required open reports once and never resumes with an empty file', async () => {
  const {Module,FS,reads,suspensions,prepare}=await runtime();
  const failures=[];
  Module.onAbort=error=>failures.push(error);
  prepare('/tile',true);
  FS.open('/tile');
  let resumed=false;
  suspensions[0].then(()=>{resumed=true;});
  const missing=Error('missing');
  reads[0].reject(missing);
  await new Promise(resolve=>setImmediate(resolve));
  assert.deepEqual(failures,[missing]);
  assert.equal(resumed,false);
});

test('failed artwork stops spinning without suppressing a required retry', async () => {
  const {FS,reads,foreground,suspensions,prepare} = await runtime();
  assert.equal(prepare('/item'),1);
  reads[0].reject(new Error('offline'));
  await new Promise(resolve=>setImmediate(resolve));
  assert.equal(prepare('/item'),2);
  assert.deepEqual(foreground,[]);
  assert.equal(reads.length,1);
  FS.open('/item');
  assert.equal(reads[1].visible,true);
  reads[1].resolve(gzipSync('i'));
  await suspensions[0];
  assert.equal(prepare('/item'),0);
});

test('changing sources wakes the UI and discards old and late failures', async () => {
  const {reads,prepare,reset,due,nodes} = await runtime();
  assert.equal(prepare('/portrait\n/item'),1);
  reads[0].reject(new Error('offline'));
  await new Promise(resolve=>setImmediate(resolve));
  assert.equal(prepare('/portrait'),2);
  assert.equal(due(),false);
  reset();
  assert.equal(due(),true);
  assert.equal(due(),false);
  reads[1].reject(new Error('old request'));
  await new Promise(resolve=>setImmediate(resolve));
  assert.equal(prepare('/portrait\n/item'),1);
  assert.equal(reads.length,4);
  reads[2].resolve(gzipSync('ab'));
  reads[3].resolve(gzipSync('i'));
  await Promise.all([nodes.get('/portrait').loaded,nodes.get('/item').loaded]);
  assert.equal(prepare('/portrait\n/item'),0);
});

test('a stationary menu gets one redraw at the retry deadline', async () => {
  const {reads,prepare,advance,due} = await runtime();
  prepare('/item');
  reads[0].reject(new Error('offline'));
  await new Promise(resolve=>setImmediate(resolve));
  assert.equal(prepare('/item'),2);
  advance(9999);
  assert.equal(due(),false);
  advance(1);
  assert.equal(due(),true);
  assert.equal(due(),false);
  assert.equal(prepare('/item'),1);
  assert.equal(reads.length,2);
});
