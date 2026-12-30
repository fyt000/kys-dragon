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
        let retryAfter = new Map(), redrawAt = Infinity;
        Module.resetArtworkRetries = () => {
            // An old source's outstanding reads can only update its own map.
            retryAfter = new Map();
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
                    if (foregroundPacks.delete(name)) Module.assetFinished(name,label);
                })().catch(error => {
                    // An optional look-ahead request may fail off screen.
                    // Allow an actual file open to retry it.
                    packs.delete(name);
                    if (foregroundPacks.has(name)) Module.onAbort(error);
                    else retries.set(name, Date.now() + 10000);
                    throw error;
                }));
            }
            return packs.get(name);
        }

        Module.prefetchArtwork = function (paths) {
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
                    loadPack(name, false).catch(()=>{});
                }
                if (!status) status = 1;
            }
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
                    loadPack(node.dragonBundle,false).catch(()=>{});
                }
            }
            return complete;
        };

        // The native interpreter retains its synchronous file API. Asyncify
        // suspends only the first open while the containing bundle is fetched.
        const open = FS.open;
        FS.open = function (path, flags, mode) {
            let node;
            try { node = FS.lookupPath(path, {follow: true}).node; } catch (_) {}
            if (node && node.dragonBundle) {
                if (!node.dragonLoaded) {
                    Asyncify.handleAsync(() => loadPack(node.dragonBundle));
                } else if (Asyncify.state === 2) {
                    Asyncify.handleAsync(() => Promise.resolve());
                }
            }
            return open.call(this, path, flags, mode);
        };

        // These are normal first-open requests, started together. Do not
        // block the game or make optional art mandatory if a request fails.
        for (const name of manifest.preload) loadPack(name,false).catch(()=>{});

        // Wait for actual title input. Merely viewing the title or opening
        // the ZIP manager should not download either map.
        function preparePlay() {
            Module.canvas.removeEventListener('keydown',preparePlay,true);
            Module.canvas.removeEventListener('pointerdown',preparePlay,true);
            if (navigator.connection?.saveData) return;
            for (const name of manifest.play) loadPack(name,false).catch(()=>{});
        }
        Module.canvas.addEventListener('keydown',preparePlay,true);
        Module.canvas.addEventListener('pointerdown',preparePlay,true);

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
