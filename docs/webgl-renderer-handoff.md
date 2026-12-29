# Dragon WebGL renderer handoff

Snapshot from 2026-12-29. The shared renderer and browser package were built and tested locally on `main`. Keep game data, saves, the player ZIP and diagnostics local.

## Current result

The worker build is close to 60 presentations per second on both walking routes. The biggest remaining hitch is a direction reversal in a town on the single-thread fallback. Investigate that before changing visual quality or camera distance.

Each row is a 15-second run of the packaged WebGL release, after a separately measured first round trip. The world route used Standard zoom. The town was scene 70, 小村. Intervals measure time between SDL presentations. The browser's animation callback and the engine's CPU work are different measurements.

| Output and scheduling | Map | FPS | Median ms | p95 ms | Worst ms |
| --- | --- | ---: | ---: | ---: | ---: |
| 1080p, workers, 2× CPU slowdown | World | 59.99 | 16.69 | 20.04 | 22.07 |
| 1080p, workers, 2× CPU slowdown | Town | 59.47 | 16.60 | 23.28 | 35.51 |
| 4K, workers, 2× CPU slowdown | World | 60.03 | 16.80 | 19.91 | 21.72 |
| 4K, workers, 2× CPU slowdown | Town | 59.21 | 16.62 | 23.23 | 35.66 |
| 1080p, single thread, normal speed | World | 60.00 | 16.64 | 19.83 | 32.00 |
| 1080p, single thread, normal speed | Town | 58.60 | 16.66 | 19.38 | 137.34 |

Chromium ran on Windows with ANGLE D3D11, a Ryzen 7 9800X3D and RTX 3080. Workers used four reported logical CPUs. Chromium throttling does not reproduce physical low-end hardware or constrain the GPU. Concurrent builds affected timing. A separate timed worker trace under contention fell to 56.30 FPS with a 171 ms maximum gap. Repeat on a real lower-end machine before promising a 60 Hz floor.

The four worker runs had zero resource requests during the measured portion. The cropped texture was 2560 × 1440 for the world and 3200 × 1800 for town at both output sizes. SDL scales the crop once. In separate 1080p position-controlled traces, main-thread frame work took 3.45 / 7.00 ms median / p95 on the world and 4.66 / 12.34 ms in town. The camera updated about 60 times per second. Lighting updated about 13 and 9 times per second respectively in those traces and varies with available CPU time.

## Next investigation

1. Reproduce the timed walk below with one reported core. The matching instrumented trace is `tmp/webfps/singlelastwalk-1920-1-1-scene-warmtimedsh-hardware.json`. Look at frames 46–52. The camera reaches y=7, just beyond the page centered at y=15. The prediction jumps to y=1, then a reversal sends it to y=14. Two urgent completions cost about 135 and 137 ms. Subsequent trips between y=7 and y=21 fit the center at y=14.
2. In [PageTurns](../src/kys_map_overlap.h) and [MapScroll::Impl::prepare](../src/kys_world.cpp), test whether a small extension of a known short route can keep both observed ends covered before another full lead is scheduled. Preserve lighting progress on repeated turns. Include a 14-step round trip, an L-turn, sustained straight travel, a stop, and an actual walk beyond the old route. Check first-trip maximums, p95 and camera updates as well as average FPS.
3. Keep both kinds of map on the same path. Compare worker and single-thread pixel checks with native, including weather, shadow direction, wall depth and the one-texel filtering border. See [the renderer notes](../tools/hd/BIOMES.md#preparing-a-moving-view).

## What the experiments established

- Retained viewport-first lighting on arrival, lazy margin extension at the original clock, separate damage rectangles, recovery of interrupted terrain and material work, and a short grace period for stationary interpolation frames.
- An animated light with unchanged position, power, offsets, mounting, radius and order can reuse its surrounding illumination. One town lamp update dropped from 18.4% to 1.9% of the material grid. A native test compares reused and fresh output after changing the sprite, moving the light and switching to a wall torch.
- Capped map upload staging at 4 MiB per update. The measured Wasm heap high-water mark remained around 459 MiB on the world and 555 MiB in town. Memory on constrained devices still warrants testing.
- Transposing or tiling the noise fields gave no measurable benefit. Serial foreground jobs raised median frame work from about 3.0 to 4.6 ms on the world and 3.2 to 5.9 ms in town. Earlier publication, clipping moving margins, and shortening the first prediction introduced stalls on longer walks. These experiments are excluded.
- The browser defaults to a separately compressed SF2 bank. This costs about 2.5 MB extra on demand and avoids expensive SF3 decoding at first playback. The compact option remains available with `-CompressSoundFont`.

## Reproduction and checks

From the repo root, use the [walking benchmark instructions](../README.md#measure-webgl-walking). Start `python -B web/serve.py` in a separate terminal after the dual release build. These examples use locally available saves, with world slot 1 at (235,370) and town slot 2 at (31,9).

```powershell
node --env-file=tmp/webfps/bench.env web/bench-walk.cjs tmp/webfps/road-bench.json --slot 1 --leg-ms 560 --cores 4 --throttle 2 --seconds 15
node --env-file=tmp/webfps/bench.env web/bench-walk.cjs tmp/wasm-zoom-bench-backup.json --slot 2 --leg-ms 420 --cores 4 --throttle 2 --seconds 15
node --env-file=tmp/webfps/bench.env web/bench-walk.cjs tmp/wasm-zoom-bench-backup.json --slot 2 --leg-ms 420 --cores 1 --seconds 15
```

Add `--width 3840` to repeat the 4K runs. The local raw results are in `tmp/webfps/packaged-walking-2026-12-29.json`. The optional local environment file points Node to Playwright and Chromium. Other machines can use their own Playwright installation and saves.

All four native CTest suites, 10 JavaScript tests and 113 Python tests passed. Native and both Wasm variants matched 16 reference pixel checksums. Eight CLI PNGs and the depth records also matched the pre-change captures byte for byte. The parity probes compare the composed CPU pixels before final GPU scaling. Both production Wasm variants and the private resource package were rebuilt.
