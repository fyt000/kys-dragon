# 美术工具

## 安装高清包

完整包直接解压到游戏副本。桌面、WASM 和 Android 共用 `resource/pack.json`、编号图、锚点和可选的 `biomes/`。其他模组可直接复制 `smap/0.webp`、`fight/fight008/0.webp` 等编号图和标准索引。见[图包说明](KYS-Dragon-HD.md)和[环境移植步骤](BIOME-AGENTS.md)。

将 `build/original-ids` 换成包含 `pack.json` 的目录。游戏路径可用 `KYS_GAME` 或在子命令前加 `--game PATH` 指定。

```powershell
python -m pip install -r tools/hd/requirements.txt
python -B -m tools.hd check build/original-ids
./build/Release/kys-dragon.exe --mod game-data --hd build/original-ids
python -B -m tools.hd stage build/original-ids
```

`stage` 将基础包放入 `game-data/resource/`，保留原版文件。独立的头像、战斗角色和特效包分别装到下表的目录。新包按原始图号命名，重复帧可单独替换。地图地块按图库和图号匹配，高清战斗动作、定位点和脚底标注统一在每组的 `anchors.json` 中维护，导出时生成 KYS-CPP 的 `fightframe.txt` 和 `index.ka`。旧版 `hd/pack.json` 和需要原图标识的资源仍核对原记录 CRC32。使用 `--classic` 对照原图时需要保留完整的 DOS 图库。

| 扩展 | 清单 | 运行参数 |
| --- | --- | --- |
| [环境与光照](BIOMES.md) | `biomes/biome.json` | `--biomes PATH` |
| [高清地图的环境层](PORTING.md) | 编号图与 `biomes/` | `export --biomes PATH` |
| [战斗角色](COMBAT.md) · [图集登记](fighter-sheets.md) | `fighters/pack.json` | `--fighters PATH` |
| [头像](../dragon-r-portraits.md) | `portraits/pack.json` | `--portraits PATH` |
| [招式特效](COMBAT.md#苍龙专用招式特效) | `vfx/pack.json` | `--vfx PATH` |

## 构建和导出

先用已审校的 `KYS-Dragon-HD.zip` 准备干净的游戏副本。原始游戏目录留作原图对照。独立旧版 `fighters/` 会优先于基础包加载，升级时使用新目录。

```powershell
python -B -m tools.stage_game game-data output/game-dragon
python -B -m zipfile -e output/KYS-Dragon-HD.zip output/game-dragon
python -B -m tools.hd --game output/game-dragon check output/game-dragon/resource
./build/Release/kys-dragon.exe --mod output/game-dragon
python -B web/package_windows.py output/game-dragon output/KYS-Dragon-Windows-x64.zip
./web/build.ps1 -GameData output/game-dragon
./android/build.ps1 -GameData output/game-dragon
```

修改已审校的编号图后，可在新位置导出 `python -B -m tools.hd --game output/game-dragon export output/game-dragon/resource output/updated-HD.zip --biomes output/game-dragon/biomes`。导出时验证尺寸、图号、偏移和四向动作表，清单只包含引用的文件。环境包按图库和图号过滤，附有 `biomes/AGENTS.md`。网页的 `KYS-Dragon-assets.zip` 供启动器按需读取，分发给其他模组用 `KYS-Dragon-HD.zip`。

`merge` 可合并没有图号冲突的分包，保留已登记的动作表。旧版按原图采样的战斗图可能有重复尾帧或共享角色变体，须先整理成完整的[编号战斗组](COMBAT.md)。请保留本地修订过的高清包，原版角色表无法还原这些修订。

### 地图动画

场景和战场共用 `smap`，大地图使用 `mmap`。两者都优先读取单图。要把 `154.webp` 换成动画，移走单图，放入 `154_0.webp`、`154_1.webp` 等连续帧。每帧 100 毫秒，最多 10 帧。整组使用同一画布、偏移和材质标注。关闭环境效果仍播放动画。已有动画的包直接导出即可。

从苍龙的 4× 静态原稿重新制作水面、瀑布、灯焰和宝箱时，先准备本地透明图集 `water.png`、`falls.png`、`flame.png` 和 `sparkle.png`。每张四列两行，按行读取。下例的 `original` 是含有 `resource/` 和 `biomes/` 的静态游戏副本。烘焙工具使用这套原稿的灯芯和水面位置，输出目录必须是新目录。

```powershell
./build/Release/kys_tile_baker.exe original assets/masters/map-animations build/tiles
python -B -m tools.hd --game original export original/resource output/animated-HD.zip --biomes original/biomes --animations build/tiles
```

在同一机位用 `--at-ms 1600 --ambient-frames 9 --interval-ms 100` 截取一圈。加 `--no-biomes` 可单独核对动画，首尾应相同。开启环境时，灯光、天气和倒影有各自的时间周期。

### 从原稿构建

构建高清图片需自备 `assets/masters` 原稿、Reimagined 资源和中文字体。已有图片包可跳过第一条命令。输出使用新目录。

环境标注沿用审校过的 `game-data/biomes`。新增或重画的地块须[逐图评估](PORTING.md)，直接维护对应的 JSON 记录和图集。

```powershell
python -B -m tools.hd bake build/original-ids --kits path/to/kits --font path/to/font.ttf
python -B -m tools.hd export build/original-ids output/native.zip
python -B -m tools.hd numbered build/original-ids output/numbered --biomes game-data/biomes --zip
```

原生 ZIP 已按图号命名。需要全 PNG、部分图号或独立 Python 示例时使用[编号导出](NUMBERED.md)，`--bank world` 限定大地图。省略 `--biomes` 可单独导出图片。环境数据独立于 `--dragon` 的动作和变体扩展。`--fill-local` 会混入本地原图，与纯美术 ZIP 互斥。

主角在大地图和子场景共用两张行走原稿，分别按 MMAP 和 SMP 的尺寸导出。每个朝向以站姿确定等比缩放比例和头部位置，六帧行走动作按左右两步重复轻微起伏。两套行走图均保留脚下透明区域，由环境系统实时投影。船只的动态尾浪透明度低于人物判定阈值，沿用水面光照。苍龙 DOS 1.2 的大功坊地窖事件 K882 还会调用子场景图号 3604–3607，依次复用 2501、2508、2522、2515 的站姿。完整构建会核对原图数据后自动复用，按图号局部更新 2501–2528 时也要同步这四条索引。

墙体取色来自 Reimagined v5 的 `mountain-sect` 406、`palace-estate` 240、`mountain-cave` 48、49，环境包另用 50。轮廓和锚点沿用苍龙原图。`bake --dragon` 加入村庄细节。

### 子场景人物补图

下一轮校对见[用战斗站姿校对子场景人物](SMAP-CHARACTERS.md)，其中列出了多人共用图号的场景和脚本。

`bake` 会在原稿目录中查找以下可选的透明 PNG。缺少某张补图时，对应图号仍用原图集。按从左到右、从上到下的顺序切格，镜像在按各自的 SMP 锚点和尺寸对齐前完成。

| 本地原稿 | 列 × 行 | 图格与用途 |
| --- | --- | --- |
| `set-bei-chou-dos.png` | 3 × 4 | 北丑，参照 DOS HDGRP 256。首格朝右用于 4125，镜像用于 K693 的 3610。其余 11 格按 SMP 3703–3718 首次出现的顺序排列，重复帧沿用原版顺序。 |
| `set-scene-abbess.png` | 2 × 2 | 灭绝师太 2679、2681，峨眉弟子 2698（镜像 2699），程英 3622（镜像 3060） |
| `set-scene-swordswomen.png` | 2 × 2 | 岳灵珊 3509（镜像 3571）、3583，定闲和座椅茶几整图（拆为 2857、2858），末格不用 |
| `set-scene-emei-mei.png` | 2 × 1 | 峨眉弟子背面 2701，梅超风 3553 |
| `scene-jinhua-2614.png` | 1 × 1 | 金花婆婆战斗站姿 WMP 2614 的本地副本，适配 SMP 2644 并加接地阴影 |
| `set-waiter.png` | 4 × 2 | 前七格对应 2559–2565。每格保留完整人物，按两只鞋的外沿和脚底对齐。掌柜 2553–2558 另用柜格 1254，只替换执笔区域。 |
| `set-shi-potian.png` | 1 × 1 | 石破天参照战斗图 38。朝左用于 2576，镜像用于 3537。 |
| `set-shi-potian-<图号>.png` | 1 × 1 | 2577、2579、2581 屈膝仰卧。2578 和 2580 共用 2579 的轮廓。K372 将 2578 放在场景 94 的床上，需单独核对两侧床帘和鞋底。 |
| `set-hero-<动作名>.png` | 4 × 4 | 沿用 `tools/hd/actions.py` 中同名动作表的顺序。对照战斗图 0，红绳只扎马尾根部。 |
| `set-hero-excavation-end.png` | 2 × 2 | 挖掘动作的末四格 3368–3371 |

同一 SMP 图号的所有场景共用补图。2644 还用于何红药、谭婆等持杖老妇，2699 还用于蒙古包的韩小莹。补图不改变头像或战斗角色包。

## 校验

```powershell
python -B -m tools.hd verify-scenes output/numbered output/scenes --density 2
./build/Release/kys_cli.exe --mod game-data --hd build/original-ids --no-biomes --run examples/world.jsonl --capture tmp/world --world-view standard --size 2560x1440
python -B -m tools.hd verify-world output/numbered output/world --native tmp/world
python -B -m tools.hd world-atlas output/numbered output/world/atlas
```

`verify-scenes` 重建静态布局。`verify-world` 对比几何、接缝、遮挡和原生像素，须关闭环境层。四倍截图按视野选宽 3200×1800、标准 2560×1440 或近 2048×1152。图集入口为 `index.html`。
