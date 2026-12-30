Module.preRun = Module.preRun || [];
Module.preRun.push(function () {
    addRunDependency('dragon-data');
    (async function () {
        const manifest = await Module.assetManifest;
        if (manifest.spriteFormat && manifest.spriteFormat !== 'KHD1')
            throw new Error('Unsupported sprite archive format');
        const packs = new Map();
        FS.mkdirTree('/game');
        for (const [path, entry] of Object.entries(manifest.files)) {
            const parent = path.slice(0, path.lastIndexOf('/'));
            FS.mkdirTree(parent);
            FS.writeFile(path, new Uint8Array());
            const node = FS.lookupPath(path).node;
            node.dragonBundle = entry[0];
            node.usedBytes = entry[1];
        }

        const foregroundPacks = new Set();
        const loadedPacks = new Set();
        // Visible UI and map dependencies remain eligible even with Save-Data.
        // Only read ahead while the foreground is idle. Never enqueue a second
        // fetch when a synchronous open overtakes a background request.
        const visible = new Set(), predictions = new Set();
        const device = globalThis.navigator || {};
        const connection = device.connection;
        const MiB = 1024 * 1024;
        let inFlight = 0, active = 0, rate;
        Module.sampleTransfer = (bytes, ms) => {
            // Measure network reads only. Tiny requests and local cache hits
            // mostly measure latency and would destabilize the budget.
            if (bytes < 128 * 1024 || ms < 30) return;
            const sample = bytes * 1000 / ms;
            rate = rate === undefined ? sample : 0.7 * rate + 0.3 * sample;
        };
        function pump() {
            if (foregroundPacks.size) return;
            const slow = connection?.saveData || device.deviceMemory <= 2 ||
                ['slow-2g','2g','3g'].includes(connection?.effectiveType) || rate < MiB;
            const fast = !slow && device.deviceMemory >= 8 && rate >= 4 * MiB;
            const limit = slow ? 1 : fast ? 6 : 3;
            const budget = (slow ? 2 : fast ? 12 : 6) * MiB;
            if (connection?.saveData) predictions.clear();
            while (active < limit) {
                const queue = visible.size ? visible : predictions;
                if (!queue.size || (queue === predictions && (globalThis.document?.hidden ||
                    ['slow-2g','2g'].includes(connection?.effectiveType)))) return;
                const name = queue.values().next().value;
                const size = manifest.sizes[name];
                // Allow a single oversized dependency to make progress.
                if (active && inFlight + size > budget) return;
                queue.delete(name);
                ++active;
                inFlight += size;
                loadPack(name, false).catch(()=>{}).finally(() => {
                    inFlight -= size;
                    --active;
                    pump();
                });
            }
        }
        function enqueue(name, speculative = false) {
            if (packs.has(name) || visible.has(name) || retryAfter.get(name) > Date.now()) return;
            if (speculative) {
                if (connection?.saveData || predictions.has(name)) return;
                // Bound stale camera hints when moving faster than downloads.
                if (predictions.size >= 24) predictions.delete(predictions.values().next().value);
                predictions.add(name);
            } else {
                predictions.delete(name);
                visible.add(name);
            }
        }
        connection?.addEventListener?.('change', pump);
        globalThis.document?.addEventListener('visibilitychange', pump);
        let retryAfter = new Map(), redrawAt = Infinity;
        Module.resetArtworkRetries = () => {
            // An old source's outstanding reads can only update its own map.
            retryAfter = new Map();
            predictions.clear();
            redrawAt = 0;
        };
        Module.artworkRefreshDue = () => {
            if (redrawAt === Infinity || Date.now() < redrawAt) return false;
            redrawAt = Infinity;
            return true;
        };
        const labels = {hd:'高清画面',biomes:'光影资源',scenes:'场景资源',world:'大地图资源',battle:'战斗资源',fonts:'字体',heads:'头像',portraits:'头像',events:'剧情',dialogue:'对话',save:'游戏数据',effects:'招式特效','text-conversion':'文字数据'};

        function packLabel(name) {
            return Object.entries(labels).find(([prefix])=>name.startsWith(prefix+'-'))?.[1] || '游戏资源';
        }

        function loadPack(name, foreground = true) {
            if (loadedPacks.has(name)) return Promise.resolve();
            predictions.delete(name);
            visible.delete(name);
            const label = packLabel(name);
            if (foreground && !foregroundPacks.has(name)) {
                foregroundPacks.add(name);
                Module.assetStarted(name,label);
            }
            if (!packs.has(name)) {
                const retries = retryAfter;
                packs.set(name, (async function () {
                    const bytes = await (Module.startupPacks.get(name) || Module.readPack(name,foreground));
                    if (foregroundPacks.has(name)) Module.assetDecoding(label);
                    const stream = new Blob([bytes]).stream().pipeThrough(new DecompressionStream('gzip'));
                    const data = new Uint8Array(await new Response(stream).arrayBuffer());
                    for (const [path, offset, size] of manifest.bundles[name]) {
                        const node = FS.lookupPath(path).node;
                        node.contents = data.subarray(offset, offset + size);
                        node.usedBytes = size;
                        node.dragonLoaded = true;
                    }
                    loadedPacks.add(name);
                    retryAfter.delete(name);
                    if (foregroundPacks.delete(name)) {
                        Module.assetFinished(name,label);
                        pump();
                    }
                })().catch(error => {
                    // An optional look-ahead request may fail off screen.
                    // Allow an actual file open to retry it.
                    packs.delete(name);
                    if (!foregroundPacks.has(name)) retries.set(name, Date.now() + 10000);
                    throw error;
                }));
            }
            return packs.get(name);
        }

        Module.prefetchArtwork = function (paths, speculative = false) {
            // Matches ArtworkStatus. A missing optional file is safe to open
            // normally (ENOENT). Only registered, cold bundles can suspend FS.open.
            let status = 0;
            for (const path of paths.split('\n')) {
                if (!path) continue;
                let node;
                try { node = FS.lookupPath(path).node; } catch (_) { continue; }
                const name = node.dragonBundle;
                if (!name || node.dragonLoaded) continue;
                if (!packs.has(name)) {
                    // Don't spin or retry every frame on a broken connection.
                    // Required opens bypass this cooldown and still block.
                    const retry = retryAfter.get(name);
                    if (retry > Date.now()) {
                        redrawAt = Math.min(redrawAt, retry);
                        status = 2;
                        continue;
                    }
                    enqueue(name, speculative);
                }
                if (!status) status = 1;
            }
            pump();
            return status;
        };

        Module.prepareMusic = function (track) {
            if (!Module.hasInteracted) return false;
            const mp3 = '/game/music/' + track + '.mp3';
            const paths = manifest.files[mp3] ? [mp3] : ['/game/music/' + track + '.mid','/game/music/mid.sf2'];
            let complete = true;
            for (const path of paths) {
                let node;
                try { node = FS.lookupPath(path).node; } catch (_) { continue; }
                if (!node.dragonLoaded) {
                    complete = false;
                    enqueue(node.dragonBundle);
                }
            }
            pump();
            return complete;
        };

        // The native interpreter retains its synchronous file API. Asyncify
        // suspends only the first open while the containing bundle is fetched.
        const open = FS.open;
        FS.open = function (path, flags, mode) {
            let node;
            try { node = FS.lookupPath(path, {follow: true}).node; } catch (_) {}
            if (node?.dragonBundle && (!node.dragonLoaded || Asyncify.state === 2)) {
                // Only resume a native open with real bytes. On failure the
                // launcher owns recovery and the suspended game stays stopped.
                Asyncify.handleSleep(wake => {
                    loadPack(node.dragonBundle).then(() => wake(), Module.onAbort);
                });
            }
            return open.call(this, path, flags, mode);
        };

        // These are normal first-open requests, started together. Do not
        // block the game or make optional art mandatory if a request fails.
        for (const name of manifest.preload) enqueue(name);
        pump();

        // Native menu decisions distinguish character creation from hovering,
        // browsing saves or cancelling. A confirmed map needs the entire kit.
        Module.preparePlay = () => {
            for (const name of manifest.play) enqueue(name, true);
            pump();
        };
        Module.cancelPlay = () => predictions.clear();
        Module.prepareMap = () => {
            for (const name of manifest.biomes) enqueue(name);
            pump();
        };

        // Keep player data separate from the packaged fresh-game templates.
        FS.mkdirTree('/persist');
        FS.mount(IDBFS, {autoPersist: true}, '/persist');
        await new Promise((resolve, reject) => FS.syncfs(true, error => error ? reject(error) : resolve()));
        for (let slot = 1; slot <= 11; ++slot) {
            for (const prefix of ['r', 's', 'd']) {
                const name = prefix + slot + '.grp';
                FS.symlink('/persist/' + name, '/game/save/' + name);
            }
        }
        await Promise.all(manifest.startup.map(name => loadPack(name)));

        // The game reads and writes its usual INI path. Initialize a persistent
        // copy once, then route that path to IDBFS just like the save slots.
        if (!FS.analyzePath('/persist/kysmod.ini').exists) {
            FS.writeFile('/persist/kysmod.ini', FS.readFile('/game/kysmod.ini'));
        }
        FS.unlink('/game/kysmod.ini');
        FS.symlink('/persist/kysmod.ini', '/game/kysmod.ini');
        FS.chdir('/game');
        removeRunDependency('dragon-data');
    })().catch(error => {
        Module.onAbort(error);
    });
});
