const test = require('node:test');
const assert = require('node:assert/strict');
const {readFileSync} = require('node:fs');
const {runInNewContext} = require('node:vm');
const {gzipSync} = require('node:zlib');

// Exercise the actual pre-JS hooks with controllable bundle reads. Only
// FS.open may enter Asyncify, including when it joins a background request.
async function runtime() {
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
    assetManifest:{files,bundles,startup:[],preload:[]}, startupPacks:new Map(),
    canvas:{addEventListener:noop}, assetStarted:name=>foreground.push(name),
    assetDecoding:noop, assetFinished:noop,
    readPack:(name,visible)=>new Promise((resolve,reject)=>reads.push({name,visible,resolve,reject}))
  };
  const Asyncify = {handleAsync:fn=>suspensions.push(fn())};
  await new Promise((resolve,reject)=>{
    Module.onAbort=reject;
    runInNewContext(readFileSync(require.resolve('./runtime.js'),'utf8'),{
      Module, FS, Asyncify, IDBFS:{}, Blob, Response, DecompressionStream, Date:{now:()=>now},
      addRunDependency:noop, removeRunDependency:resolve
    });
    Module.preRun[0]();
  });
  return {FS,nodes,reads,foreground,suspensions,prepare:Module.prefetchArtwork,
    reset:Module.resetArtworkRetries, due:Module.artworkRefreshDue, advance:ms=>{now+=ms;}};
}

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
