const test = require('node:test');
const assert = require('node:assert/strict');
const {readFileSync} = require('node:fs');
const {runInNewContext} = require('node:vm');
const {createHash} = require('node:crypto');
const {gzipSync} = require('node:zlib');

const revision = '123456789abcdef0';
function launcher({query='',online=true,fetch,integrity={}}={}) {
  const redirects=[],replacements=[];
  const create = runInNewContext(readFileSync(require.resolve('./launcher.js'),'utf8')+'\ncreateDragonLauncher',{
    URL, location:{href:'https://dragon.example/game/'+query,replace:url=>redirects.push(url)},
    history:{replaceState:(_state,_title,url)=>replacements.push(url)},
    navigator:{onLine:online},fetch,AbortController,AbortSignal,clearTimeout,setTimeout,
    crypto, btoa, Response, DecompressionStream, WebAssembly
  });
  return {app:create(revision,integrity),redirects,replacements};
}

test('stale page reloads once, preserving picker and unrelated parameters', async () => {
  const fetch=async(url,options)=>{
    assert.equal(url,'dragon-version.json');
    assert.equal(options.cache,'no-store');
    return Response.json('f'.repeat(16));
  };
  const {app,redirects}=launcher({fetch,query:'?local&lang=zh'});
  assert.equal(await app.ready(),false);
  app.refresh();
  assert.equal(redirects.length,1);
  const next=new URL(redirects[0]);
  assert(next.searchParams.has('dragon-refresh'));
  const retry=launcher({fetch,query:next.search});
  assert.equal(await retry.app.ready(),true);
  assert.equal(retry.app.refresh(),false);
  retry.app.started();
  assert.equal(retry.replacements[0],'https://dragon.example/game/?local=&lang=zh');
});

test('unavailable or malformed version endpoint keeps a verified offline launcher usable', async () => {
  for (const fetch of [async()=>{throw Error('network')},async()=>Response.json('bad')]) {
    const {app}=launcher({fetch});
    assert.equal(await app.ready(),true);
  }
  const {app}=launcher({online:false});
  assert.equal(app.refresh(),false);
});

test('explicit reload can request a fresh page after an earlier automatic retry', () => {
  const {app,redirects}=launcher({query:'?dragon-refresh=1&local'});
  app.started();
  assert.equal(app.refresh(),false);
  assert.deepEqual(redirects,[]);
  app.reload();
  const url=new URL(redirects[0]);
  assert(url.searchParams.has('local'));
  assert(Number(url.searchParams.get('dragon-refresh'))>1);
});

test('manifest fetch pins its digest and reconstructs the file directory', async () => {
  const url='assets/manifest.json?v=12';
  const {app}=launcher({online:false,integrity:{[url]:'sha256-sample'},fetch:async(path,opts)=>{
    assert.equal(path,url);
    assert.equal(opts.integrity,'sha256-sample');
    return Response.json({bundles:{pack:[['/one',0,6],['/two',6,1]]}});
  }});
  const manifest=await app.manifest(url);
  assert.deepEqual([...manifest.files['/two']],['pack',1]);
});

test('refresh falling back to an offline page keeps its verified Wasm even if the origin changed', async () => {
  const scope='https://dragon.example/game/';
  const path='engine.wasm.gz?v=old';
  const handlers={};
  runInNewContext(readFileSync(require.resolve('./offline-worker.js'),'utf8'),{
    URL, AbortSignal, revision, launcher:{'index.html':'page',[path]:'old'},
    self:{registration:{scope},addEventListener:(name,fn)=>{handlers[name]=fn;}},
    caches:{match:async url=>url===scope+'index.html'?'old page':'old Wasm'},
    fetch:async req=>req.mode==='navigate'?{ok:false}:{ok:true,body:'new Wasm'}
  });
  function request(url,mode) {
    let result;
    handlers.fetch({request:{method:'GET',mode,url:scope+url,cache:'reload'},respondWith:r=>{result=r;}});
    return result;
  }
  assert.equal(await request('?dragon-refresh=1','navigate'),'old page');
  assert.equal(await request(path,'cors'),'old Wasm');
  assert.equal(request('engine.wasm.gz?v=new','cors'),undefined);
});

test('a failed manifest blocks engine startup even after the refresh attempt', async () => {
  const {app}=launcher({query:'?dragon-refresh=1',fetch:async()=>new Response('',{status:503})});
  await assert.rejects(app.ready(app.manifest('assets/manifest.json')),/无法读取/);
});

test('streaming compilation verifies both portable gzip and decoded HTTP bytes before execution', async () => {
  // A module whose start function calls env.run makes premature execution observable.
  const wasm=Buffer.from('0061736d01000000010401600000020b0103656e760372756e0000080100','hex');
  for (const gzip of [true,false]) {
    const url=(gzip?'game.wasm.gz':'game.wasm')+'?v=12';
    const data=gzip?gzipSync(wasm):wasm;
    const hash='sha256-'+createHash('sha256').update(data).digest('base64');
    let started=0;
    const run=integrity=>launcher({online:false,integrity:{[url]:integrity}}).app.instantiate(
      url,{env:{run:()=>++started}},async()=>new Response(data));
    await assert.rejects(run('wrong'),/版本不一致/);
    assert.equal(started,0);
    await run(hash);
    assert.equal(started,1);
  }
});
