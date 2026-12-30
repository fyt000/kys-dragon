// package_assets.py supplies the launcher revision and integrity map.
// Only the launcher is handled here. Resource packs use their own verified
// cache, and game saves remain exclusively in IDBFS.
const scope = self.registration.scope;
const prefix = 'kys-dragon-launcher:' + scope + ':';
const name = prefix + revision;
const files = new Map(Object.entries(launcher).map(([path, integrity]) =>
  [new URL(path, scope).href, integrity]));
const index = new URL('index.html', scope).href;

self.addEventListener('install', event => {
  event.waitUntil((async () => {
    const cache = await caches.open(name);
    await cache.addAll(Array.from(files, ([url, integrity]) =>
      new Request(url, {integrity, cache:url === index ? 'no-cache' : 'force-cache'})));
  })());
});

self.addEventListener('activate', event => {
  event.waitUntil((async () => {
    // No tabs are using the old installation any more. Wait until now
    // to reclaim replaced packs so an interrupted upgrade stays playable.
    const manifest = Array.from(files.keys()).find(url =>
      url.startsWith(new URL('assets/manifest.json?', scope).href));
    const response = await caches.match(manifest, {cacheName:name});
    if (response) {
      const {bundles} = await response.json();
      const keep = new Set(Object.keys(bundles).map(path => new URL('assets/' + path, scope).href));
      const packs = await caches.open('kys-dragon-packs:' + scope);
      for (const request of await packs.keys())
        if (!keep.has(request.url)) await packs.delete(request);
    }
    for (const old of await caches.keys())
      if (old.startsWith(prefix) && old !== name) await caches.delete(old);
    await self.clients.claim();
  })());
});

self.addEventListener('fetch', event => {
  const request = event.request;
  if (request.method !== 'GET') return;
  const url = new URL(request.url);
  if (request.mode === 'navigate') {
    const refreshing = url.searchParams.has('dragon-refresh');
    url.search = '';
    if (url.href !== scope && url.href !== index) return;
    // Discover updates online. A disconnected launch uses its matching
    // versioned manifest and binaries, including the pthread worker script.
    event.respondWith((async () => {
      const cached = await caches.match(index, {cacheName:name});
      if (!cached) return fetch(request);
      // Disconnected hosts can leave a navigation pending for many seconds.
      // Allow an ordinary online update, but bound the wait if we can play.
      try {
        const response = await fetch(request, {
          cache:refreshing ? 'reload' : 'no-cache',
          signal:AbortSignal.timeout?.(refreshing ? 5000 : 600)
        });
        if (response.ok) return response;
      } catch (_) {}
      return cached;
    })());
  } else if (files.has(url.href)) {
    // A retry may itself have fallen back to this installed page. Exact URL
    // matches were verified at install, while the origin may now serve a
    // different engine at the old query URL. New hashes bypass this branch.
    event.respondWith((async () => await caches.match(url.href, {cacheName:name}) || fetch(request))());
  }
});
