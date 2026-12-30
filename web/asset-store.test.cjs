const test = require('node:test');
const assert = require('node:assert/strict');
const {createHash} = require('node:crypto');
const {readFileSync} = require('node:fs');
const {runInNewContext} = require('node:vm');
const {create, openZip, PackUnavailable} = require('./asset-store.js');
const hash = data => createHash('sha256').update(data).digest('base64');
const base = 'https://dragon.example/test/?local';
const data = {a:'first', b:'second'};
function manifest(values=data) {
  return {bundles:{b:[],a:[]}, sizes:{a:values.a.length,b:values.b.length},
          hashes:{a:hash(values.a), b:hash(values.b)}};
}
function zip(values=data, index='[0,5]', contents=values.a+values.b) {
  const fingerprint = hash(hash(values.a) + hash(values.b));
  return new Blob([contents,index,fingerprint,String(index.length).padStart(8,'0'),'KYS1']);
}
function storage() {
  const records = new Map();
  return {records, open:async key=>{
    assert.equal(key,'kys-dragon-packs:https://dragon.example/test/');
    return {
      put:async (url,value)=>records.set(url,value),
      match:async url=>records.get(url)?.clone(),
      keys:async ()=>Array.from(records.keys(),url=>({url})),
      delete:async item=>records.delete(item.url ?? item)
    };
  }};
}
const offline = async () => { throw new Error('unexpected download'); };
const text = async bytes => new TextDecoder().decode(await bytes);

test('missing or mismatched site packs signal reload for play, prefetch and installation', async () => {
  for (const status of [404,410,200]) {
    const db=storage();
    const store=await create(manifest(),base,async()=>{
      if (status===200) return new Blob(['wrong']).arrayBuffer();
      throw Object.assign(Error('missing'),{status});
    },db);
    const unavailable=error=>error instanceof PackUnavailable && error.pack==='a';
    await assert.rejects(store.read('a'),unavailable);
    await assert.rejects(store.read('a',false),unavailable);
    await assert.rejects(store.install(null),PackUnavailable);
    assert.equal(db.records.size,0);
  }
});

test('network interruptions and damaged local ZIPs do not trigger update prompts', async () => {
  for (const error of [new TypeError('offline'),Object.assign(Error('busy'),{status:503})]) {
    const store=await create(manifest(),base,async()=>{throw error;},storage());
    await assert.rejects(store.read('b'),reason=>reason===error);
    await store.useZip(zip(data,'[0,5]','firstbroken'));
    await assert.rejects(store.read('b'),reason=>!(reason instanceof PackUnavailable) && /校验失败/.test(reason.message));
  }
});

test('cache hits survive reopening, and only changed bundles are downloaded', async () => {
  const db = storage(), calls=[];
  let values = data;
  const network = async name=>{calls.push(name);return new Blob([values[name]]).arrayBuffer();};
  let s = await create(manifest(),base,network,db);
  const first = await Promise.all([s.read('a',false),s.read('a')]);
  assert.equal(await text(first[1]),data.a);
  assert.deepEqual(calls,['a']);
  s = await create(manifest(),base,network,db);
  await s.install(null);
  assert.deepEqual(calls,['a','b']);
  assert.deepEqual(await s.status(),{available:true,bytes:11,total:11});
  values = {...data,b:'edited'};
  s = await create(manifest(values),base,network,db);
  assert.equal(await text(await s.read('b')),values.b);
  await s.read('a');
  assert.deepEqual(calls,['a','b','b']);
  await s.clear();
  assert.equal(db.records.size,0);
  assert.equal((await s.status()).bytes,0);
});

test('direct ZIP play reads only the index and requested slices, even with writable storage', async () => {
  const db = storage(), s = await create(manifest(),base,offline,db);
  const file = zip(data,'[0,5]','firstbroken');
  const reads = [];
  await s.useZip({size:file.size, slice(start,end) {
    reads.push([start,end]);
    return file.slice(start,end);
  }});
  assert.equal(s.usingZip,true);
  assert.deepEqual(reads,[[-56,undefined],[11,16]]);
  await assert.rejects(s.useZip(new Blob(['wrong'])));
  assert.equal(await text(s.read('a')),data.a);
  assert.deepEqual(reads.at(-1),[0,5]);
  await assert.rejects(s.read('b'),/校验失败/);
  assert.equal(db.records.size,0);
  await s.useZip(null);
  assert.equal(s.usingZip,false);
  await assert.rejects(s.read('a'),/unexpected download/);
});

test('rejecting a replacement ZIP restores cache controls and preserves the active source', async () => {
  const source = readFileSync(require.resolve('./resources.js'),'utf8');
  for (const available of [false,true]) {
    const store = await create(manifest(),base,offline,available ? storage() : {open:async()=>null});
    const controls = new Map();
    const get = id => {
      if (!controls.has(id)) controls.set(id,{click(){},focus(){}});
      return controls.get(id);
    };
    const dialog = get('resources');
    dialog.showModal = () => {dialog.open=true;};
    dialog.close = () => {dialog.open=false;};
    dialog.querySelectorAll = () => [...controls.values()];
    let resets = 0;
    const setup = runInNewContext(source + '\nsetupDragonResources', {
      document:{getElementById:get}, location:new URL(base.split('?')[0]), URL, URLSearchParams,
      navigator:{}, Module:{ccall(){},resetArtworkRetries(){++resets;}}
    });
    setup(Promise.resolve(store),()=>{});
    const select = file => get('asset-file').onchange({target:{files:[file]}});
    await get('assets').onclick();
    get('asset-direct').onclick();
    await select(zip());
    assert.equal(dialog.open,false);
    assert.equal(resets,1);
    await get('assets').onclick();
    get('asset-direct').onclick();
    await select(new Blob(['wrong']));
    assert.equal(dialog.open,true);
    assert.equal(get('asset-all').disabled,!available);
    assert.equal(get('asset-clear').disabled,true);
    assert.equal(get('asset-disconnect').hidden,false);
    assert.match(get('asset-status').textContent,/KYS-Dragon-assets/);
    assert.equal(store.usingZip,true);
    assert.equal(resets,1);
    await get('asset-disconnect').onclick();
    assert.equal(store.usingZip,false);
    assert.equal(resets,2);
  }
});

test('a local pack installs without network and uses only trusted offsets and sizes', async () => {
  const db=storage();
  const s=await create(manifest(),base,offline,db);
  const steps=[];
  assert.equal(await s.install(zip(),(n,total)=>steps.push([n,total])),true);
  assert.deepEqual(steps,[[6,11],[11,11]]);
  const next=await create(manifest(),base,offline,db);
  assert.equal(await text(await next.read('a')),data.a);
  assert.equal(await text(await next.read('b')),data.b);
  await assert.rejects(next.read('../save/r1.grp'));
});

test('invalid version, content, offset and trailer cannot poison the cache', async () => {
  for (const file of [new Blob(['other']),zip({a:'wrong',b:'second'}),zip(data,'[0,3]'),
                      zip(data,'[0,99]'),zip(data,'[0]'),zip(data,'[x,y]')])
    await assert.rejects(openZip(file,manifest()));
  const db=storage(), s=await create(manifest(),base,offline,db);
  await assert.rejects(s.install(zip(data,'[0,5]','firstbroken')));
  assert.equal(db.records.size,0);
  const bad=await create(manifest(),base,async()=>new Blob(['wrong']).arrayBuffer(),db);
  await assert.rejects(bad.read('a'));
  assert.equal(db.records.size,0);
});

test('unavailable cache still allows online and session-only ZIP play', async () => {
  const unavailable={open:async()=>{throw new Error('disabled');}};
  const s=await create(manifest(),base,async name=>new Blob([data[name]]).arrayBuffer(),unavailable);
  assert.equal((await s.status()).available,false);
  assert.equal(await text(await s.read('a')),data.a);
  const local=await create(manifest(),base,offline,unavailable);
  assert.equal(await local.install(zip()),false);
  assert.equal(await text(await local.read('b')),data.b);
  await local.clear();
  await assert.rejects(local.read('b'));
});

test('a full cache permits session ZIP play and ordinary streaming, with no false install', async () => {
  const quota = storage(), cache = await quota.open('kys-dragon-packs:https://dragon.example/test/');
  const put = cache.put;
  cache.put = async () => { throw new Error('quota'); };
  quota.open = async () => cache;
  const s = await create(manifest(),base,offline,quota);
  assert.equal(await s.install(zip()),false);
  assert.equal(await text(s.read('a')),data.a);
  assert.equal((await s.status()).bytes,0);
  const online = await create(manifest(),base,async n=>new Blob([data[n]]).arrayBuffer(),quota);
  assert.equal(await text(online.read('b')),data.b);
  await assert.rejects(online.install(null),/存储空间/);
  cache.put = put;
  assert.equal(await s.install(zip()),true);
  assert.equal((await s.status()).bytes,11);
});

test('full downloads are bounded, pause safely and resume without duplicate requests', async () => {
  const names=Array.from({length:12},(_,i)=>String.fromCharCode(65+i));
  const byName=fn=>Object.fromEntries(names.map(n=>[n,fn(n)]));
  const m={bundles:byName(()=>[]),sizes:byName(()=>1),hashes:byName(hash)};
  const calls=[], cancel=new AbortController();
  let active=0, peak=0;
  const s=await create(m,base,async n=>{
    calls.push(n);
    peak=Math.max(++active,peak);
    await new Promise(r=>setImmediate(r));
    --active;
    return new Blob([n]).arrayBuffer();
  },storage());
  await assert.rejects(s.install(null,()=>cancel.abort(),cancel.signal),/已暂停/);
  assert.equal(active,0);
  assert.ok(peak>1 && peak<=4);
  assert.equal((await s.status()).bytes,peak);
  assert.equal(await s.install(null),true);
  assert.deepEqual(calls.sort(),names);
});

test('clearing during a read does not resurrect the previous cache', async () => {
  const db=storage();
  let release, started;
  const inFlight=new Promise(resolve=>{started=resolve;});
  const s=await create(manifest(),base,async name=>{
    started();
    await new Promise(resolve=>{release=resolve;});
    return new Blob([data[name]]).arrayBuffer();
  },db);
  const reading=s.read('a');
  await inFlight;
  await s.clear();
  release();
  assert.equal(await text(reading),data.a);
  assert.equal(db.records.size,0);
});

test('clearing waits for a cache write that has already started', async () => {
  const db=storage(), cache=await db.open('kys-dragon-packs:https://dragon.example/test/');
  const put=cache.put;
  let release, started;
  const writing=new Promise(resolve=>{started=resolve;});
  cache.put=async (...args)=>{
    started();
    await new Promise(resolve=>{release=resolve;});
    return put(...args);
  };
  db.open=async()=>cache;
  const s=await create(manifest(),base,async name=>new Blob([data[name]]).arrayBuffer(),db);
  const reading=s.read('a');
  await writing;
  const clearing=s.clear();
  await new Promise(r=>setImmediate(r));
  release();
  await Promise.all([reading,clearing]);
  assert.equal(db.records.size,0);
});

test('repair a damaged same-size bundle without fetching its neighbors', async () => {
  const db=storage(), calls=[];
  const s=await create(manifest(),base,async name=>{
    calls.push(name);
    return new Blob([data[name]]).arrayBuffer();
  },db);
  await s.install(zip());
  db.records.set(new URL('assets/a',base).href,new Response('wrong'));
  await s.install(null);
  assert.deepEqual(calls,['a']);
  const reopened=await create(manifest(),base,offline,db);
  assert.equal(await text(reopened.read('a')),data.a);
});
