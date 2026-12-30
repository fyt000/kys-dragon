// The HTML pins every executable and the asset directory to a single release.
function createDragonLauncher(revision, integrity) {
  const page = new URL(location.href);
  const retried = page.searchParams.has('dragon-refresh');
  let navigating = false;

  function refresh() {
    if (navigating) return true;
    if (retried || navigator.onLine === false) return false;
    reload();
    return true;
  }

  // A player can explicitly request fresh HTML even after a startup retry.
  function reload() {
    navigating = true;
    page.searchParams.set('dragon-refresh', String(Date.now()));
    location.replace(page.href);
  }

  async function checkVersion() {
    if (retried || navigator.onLine === false) return;
    const controller = new AbortController();
    const timer = setTimeout(() => controller.abort(), 2500);
    try {
      const response = await fetch('dragon-version.json', {cache:'no-store', signal:controller.signal});
      if (!response.ok) return;
      const current = await response.json();
      if (/^[a-f0-9]{16}$/.test(current) && current !== revision) refresh();
    } catch {
      // An offline player can keep using the last verified release.
    } finally { clearTimeout(timer); }
  }
  const check = checkVersion();
  const options = url => ({cache:retried ? 'reload' : 'force-cache', integrity:integrity[url]});

  return {
    revision, refresh, reload,
    async ready(assetStore) {
      await Promise.all([check, assetStore]);
      return !navigating;
    },
    started() {
      if (!retried) return;
      page.searchParams.delete('dragon-refresh');
      history.replaceState(history.state, '', page.href);
    },
    async manifest(url) {
      const response = await fetch(url, options(url));
      if (!response.ok) throw new Error('无法读取游戏资源目录');
      const data = await response.json();
      data.files = Object.create(null);
      for (const [name, members] of Object.entries(data.bundles))
        for (const [path, , length] of members) data.files[path] = [name, length];
      return data;
    },
    async scriptURL(url) {
      // Each pthread otherwise re-fetches the glue without an integrity check.
      const response = await fetch(url, options(url));
      if (!response.ok) throw new Error('游戏程序下载失败。');
      return URL.createObjectURL(new Blob([await response.arrayBuffer()], {type:'text/javascript'}));
    },
    async instantiate(url, imports, download) {
      const verify = globalThis.crypto?.subtle;
      const request = options(url);
      // Browser fetch integrity buffers the response. With Web Crypto, compile
      // while checking the original bytes and only instantiate after both finish.
      if (verify) delete request.integrity;
      const response = await download(url, request);
      const copy = verify && response.clone();
      const stream = url.split('?')[0].endsWith('.gz')
        ? response.body.pipeThrough(new DecompressionStream('gzip')) : response.body;
      const wasm = new Response(stream, {headers:{'Content-Type':'application/wasm'}});
      if (!verify) return WebAssembly.instantiateStreaming(wasm, imports);
      const [module, hash] = await Promise.all([
        WebAssembly.compileStreaming(wasm),
        copy.arrayBuffer().then(bytes => verify.digest('SHA-256', bytes))
      ]);
      if ('sha256-' + btoa(String.fromCharCode(...new Uint8Array(hash))) !== integrity[url])
        throw new Error('游戏程序与页面版本不一致');
      return {module, instance:await WebAssembly.instantiate(module, imports)};
    }
  };
}

if (typeof module !== 'undefined') module.exports = createDragonLauncher;
