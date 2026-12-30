// Store compressed, immutable, verified game data separately from IDBFS saves.
// The local ZIP supplies only bytes. The installed game's manifest is the sole
// authority for names, sizes and hashes. Executable code always comes from the site.
const DragonAssets = (() => {
  class PackUnavailable extends Error {
    constructor(name) {
      super('当前版本的游戏资源缺失或不匹配。请重新加载页面。');
      this.pack = name;
    }
  }

  async function hash(bytes) {
    const result = await crypto.subtle.digest('SHA-256', bytes);
    return btoa(String.fromCharCode(...new Uint8Array(result)));
  }

  async function openZip(file, manifest) {
    if (!globalThis.crypto?.subtle) throw new Error('请通过 HTTPS 或 localhost 打开游戏以校验资源包。');
    const trailer = await file.slice(-56).text();
    if (!/^[A-Za-z0-9+/]{43}=\d{8}KYS1$/.test(trailer))
      throw new Error('请选择配套的 KYS-Dragon-assets.zip，请勿重新压缩。');
    const length = Number(trailer.slice(44,52)), end = file.size - 56 - length;
    if (length < 3 || length + 56 > 65535 || end < 0) throw new Error('资源包索引损坏。');
    const names = Object.keys(manifest.bundles).sort();
    const fingerprint = await hash(new TextEncoder().encode(names.map(n => manifest.hashes[n]).join('')));
    if (fingerprint !== trailer.slice(0,44)) throw new Error('资源包版本不匹配，请选择本版游戏的 ZIP。');
    const index = await file.slice(end, end + length).text();
    if (!/^\[\d+(,\d+)*\]$/.test(index)) throw new Error('资源包索引损坏。');
    const offsets = JSON.parse(index);
    if (offsets.length !== names.length) throw new Error('资源包不完整。');
    const positions = new Map();
    let last = 0;
    for (const [i, name] of names.entries()) {
      const start = offsets[i], stop = start + manifest.sizes[name];
      if (!Number.isSafeInteger(start) || start < last || stop > end) throw new Error('资源包索引越界。');
      positions.set(name, [start, stop]);
      last = stop;
    }
    return async name => {
      const [start, stop] = positions.get(name);
      const data = await file.slice(start, stop).arrayBuffer();
      if (data.byteLength !== manifest.sizes[name] || await hash(data) !== manifest.hashes[name])
        throw new Error('本地资源校验失败，请重新选择 ZIP。');
      return data;
    };
  }

  async function create(manifest, base, download, storage) {
    const root = new URL('./', base), key = 'kys-dragon-packs:' + root.href;
    const names = Object.keys(manifest.bundles);
    const url = name => new URL('assets/' + name, root).href;
    const total = names.reduce((n,name) => n + manifest.sizes[name], 0);
    const pending = new Map(), writes = new Set();
    let cache, local, generation = 0;
    // Private browsing, quota limits and HTTP must not prevent online play.
    try {
      if (globalThis.crypto?.subtle) cache = await (storage ?? globalThis.caches)?.open(key);
    } catch (_) {}
    async function valid(name, bytes) {
      return bytes.byteLength === manifest.sizes[name] &&
        (!globalThis.crypto?.subtle || await hash(bytes) === manifest.hashes[name]);
    }
    async function cached(name) {
      if (!cache) return;
      try {
        const response = await cache.match(url(name));
        if (!response) return;
        const bytes = await response.arrayBuffer();
        if (await valid(name, bytes)) return bytes;
        await cache.delete(url(name));
      } catch (_) {}
    }
    async function store(name, bytes, required) {
      let write;
      try {
        write = cache.put(url(name), new Response(bytes));
        writes.add(write);
        await write;
      } catch (error) {
        if (required) throw new Error('无法保留资源，请检查浏览器存储空间。', {cause:error});
      } finally { writes.delete(write); }
    }
    async function load(name, foreground, epoch, required) {
      if (local && !required) return local(name);
      const hit = await cached(name);
      if (hit) return hit;
      let bytes;
      try { bytes = await download(name, foreground); }
      catch (error) {
        if (error.status === 404 || error.status === 410) throw new PackUnavailable(name);
        throw error;
      }
      // Some static hosts return the homepage with HTTP 200 for missing URLs.
      if (!await valid(name, bytes)) throw new PackUnavailable(name);
      if (cache && epoch === generation) await store(name, bytes, required);
      return bytes;
    }
    function read(name, foreground = true, required = false) {
      if (!Object.hasOwn(manifest.bundles, name)) return Promise.reject(new Error('未登记的资源。'));
      if (!pending.has(name)) {
        pending.set(name, load(name, foreground, generation, required).finally(() => pending.delete(name)));
      }
      return pending.get(name);
    }
    async function status() {
      if (!cache) return {available:false, bytes:0, total};
      const present = new Set((await cache.keys()).map(req => req.url));
      const bytes = names.reduce((n,name) => n + (present.has(url(name)) ? manifest.sizes[name] : 0), 0);
      return {available:true, bytes, total};
    }
    // Validate only the index up front. Each requested slice is verified
    // by openZip before decompression, even if a cache is available.
    async function useZip(file) {
      local = file ? await openZip(file, manifest) : null;
    }
    async function install(file, progress, signal) {
      const zip = file ? await openZip(file, manifest) : null;
      if (!cache && !zip) throw new Error('浏览器未启用资源缓存。');
      const sessionOnly = () => { local = zip; return false; };
      if (!cache) return sessionOnly();
      let done = 0, next = 0, failure;
      // Keep only one local slice in memory. Hide network round trips with
      // a small queue. An interrupted install resumes from verified entries.
      async function fill() {
        while (next < names.length && !failure && !signal?.aborted) {
          const name = names[next++];
          try {
            if (zip) {
              const bytes = await zip(name);
              try { await store(name, bytes, true); }
              catch (_) { return sessionOnly(); } // Storage is full or was revoked.
            } else await read(name, false, true);
            done += manifest.sizes[name];
            progress?.(done, total);
          } catch (error) { failure = error; }
        }
      }
      const results = await Promise.all(Array.from({length:zip ? 1 : 4}, fill));
      if (failure) throw failure;
      if (signal?.aborted) throw new Error('已暂停，已保存的资源可以继续使用。');
      if (results.includes(false)) return false;
      const saved = await status();
      if (saved.bytes !== total) {
        if (zip) return sessionOnly();
        throw new Error('资源未完全保存，请检查浏览器存储空间。');
      }
      local = null;
      return true;
    }
    async function clear() {
      ++generation;
      local = null;
      // The generation guards unfinished downloads. Drain writes that
      // already passed that guard before listing the entries to remove.
      await Promise.allSettled(writes);
      if (cache) for (const request of await cache.keys()) await cache.delete(request);
    }
    return {read, install, status, clear, useZip, get usingZip() { return !!local; }};
  }

  return {create, openZip, PackUnavailable};
})();
if (typeof module !== 'undefined') module.exports = DragonAssets;
