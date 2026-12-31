# 按图号读取 KYS 美术资源

每个图号对应一张 PNG。保留本地地图、碰撞与事件。以下示例在导出目录运行，需 Pillow。

| 原始图库 | 导出目录 | 内容 |
| --- | --- | --- |
| `smp / sdx` | `smp` | 场景、事件和角色 |
| `wmp / wdx` | `wmp` | 战斗地图和站姿 |
| `mmap.grp / mmap.idx` | `mmap` | 大地图和物品栏 |
| `eft.grp / eft.idx` | `eft` | 按绝对帧号索引的特效 |
| `hdgrp.grp / hdgrp.idx` | `hdgrp` | 头像 |
| `fightNNN.grp / fightNNN.idx` | `fight/fightNNN` | 当前头像编号对应的局部姿势编号 |

文件名为从零开始的十进制图号。原始正数图片字除以 2 一次（2470 → `smp/1235.png`）。保留负数哨兵、空层和碰撞标记。已解码图号和 EFT 帧不再除以 2。图库或 `source` CRC32 不符时回退到本地图。

`index.txt` 用 `id:x,y` 记录逻辑锚点，已计入 RLE 头修正。`index.json` 另含路径、比例、物理尺寸和扩展。逻辑地块 36 × 18，绘制宽高为 `width/scale`、`height/scale`。以下坐标减镜头偏移后乘显示密度，缩放用预乘透明度。

```
left = originX + 18 * (j - i) - x
top  = originY +  9 * (i + j) - y - elevation
```

## 环境包

用 `python -B -m tools.hd numbered game-data/hd output/numbered --biomes game-data/biomes --zip` 同时导出环境数据。无需启用角色扩展。可加 `--bank scene --ids 569 571 971 1102` 取少量图做测试。输出目录须为新目录。

`catalog.json` 的可选 `biomes` 按图库列出匹配的图号数。只保留本次导出的高清图中同号、同 CRC 的记录，混合材质、起伏和透光图集仍沿用原坐标。仅导出 WMP 时也可独立使用。未收录或本地原图返回 `None`。

```python
from read_tiles import Tiles

tiles = Tiles(".", "smp")
wall = tiles.environment(1102)
if wall:
    print(wall["material"], wall["family"], wall.get("finish"), wall.get("slope"))
```

包内 `biomes/BIOMES.md` 列出各字段及坐标单位，`biomes/PORTING.md` 提供两个引擎的接入位置、缓存和 GPU 优化步骤。下方 Python 拼图示例只验证原图、布局和锚点，环境效果见 Dragon 原生参考实现。

## 头像

按头像编号取 `hdgrp/<head>.png`。四倍图为 240 × 240，逻辑锚点 `(0,60)`。保留原 `HeadNum`，它也决定战斗图库。

苍龙扩展在 `hdgrp/index.json` 登记 `roles`、`speakers`。变体 `hdgrp/portraits/<head>-<key>.png` 继承几何和 CRC。以下 `record` 为 R497 的 182 字节原记录。

```python
from read_tiles import Tiles

faces = Tiles(".", "hdgrp")
numbered_face = faces.portrait(93)
head = int.from_bytes(record[2:4], "little", signed=True)
role_face = faces.portrait(head, 497, record[8:18])
```

直接传参的对白用 `faces.speaker(head, script, talk, raw, roles)`。传入未解码对白和字典 `{R下标: (head, record[8:18])}`。核对脚本、对白、头像和 CRC32。`first=last=-1` 表示脚本专用键，其余要求闭区间内所有角色匹配同一变体。失败时回退编号图。

## 战斗角色与特效包

- WMP 站姿编号为 `2553 + head * 4 + face`。按 R 表的五个动作帧数取局部姿势 `4 * sum(counts[:s]) + f * counts[s] + i`，分别代入动作、方向和时间步。方向 0–3 为右上、右下、左上、左下。缺失时保留本地原序列。
- `eft/index.json` 的 `clips` 给出绝对起始帧 `start` 和帧数 `count`。保留目标格延迟，读取 `eft/(start + localTick).png`，透明帧计时。未分配帧只能按编号取。
- 图库 140 默认游驹。仅 R140 原名十字节、头像 140、帧数 `0/0/10/0/0` 均匹配时可用 `fighters.feng-qingyang`，路径相对图库目录，尺寸、比例和锚点独立。
- `feet` 为最多两个相对锚点的逻辑接地点，空列表表示腾空。`accent` 的位置和半径用逻辑像素，颜色为 `0xRRGGBB`，强度 0–255，帧龄从零开始。

## 用 Python 渲染场景

```sh
python read_tiles.py bed.png
python pure_map.py water.png --example
python pure_map.py room.png --map path/to/allsin.grp --scene 70 --at 31 9
python pure_map.py map.png --map path/to/allsin.grp --scene 70 --whole
```

前两例分别需要 SMP 1235–1237 和 36、179。已有 `village.json` 可省略 `--map`，按绘制顺序记录 `[ID, i, j, elevation, layer]`。`--extend` 延伸最外层地面。

## 拼接大地图

`world_map.py` 读取 `mmap/` 及 `earth.002`、`surface.002`、`building.002`，每层 480 × 480，小端有符号 16 位。X、Y 对应行、列。

```sh
python world_map.py village.png --resource path/to/resource --at 235 358 --player 2508 --world-view standard
```

1. 按对角线交替画地面和表层，避免改变桥梁和道路轮廓。保留 `buildx.002`（锚点列）、`buildy.002`（行）碰撞数据。
2. 建筑按 `(i + j + depthOffset) * 1024 + j` 排序。偏移为 `-ceil(logicalWidth / 36) - trunc((y + 2 - logicalHeight) / 9)`，`y` 是从零起的锚点纵坐标，向零取整。裁边后保留原偏移。
3. 角色或船替代本格建筑，深度偏移为零。同深度用 `sort_buildings`。先按宽视野排序，再裁剪。仅绘制时跳过 `sortOnly`（MMAP 478、2500）。
4. 先按源图密度拼接再缩放。`--world-view` 可选 `wide`（默认 800 × 450）、`standard`（高清默认 640 × 360）、`close`（512 × 288）。`--density` 可选 1、2、4。

## 苍龙可选扩展

`catalog.json` 记录导出类型。`localOriginals=true` 表示含本地解码原图（`kind=classic`）。PNG 需用独立加载器，不能直接替换 GRP 或 IDX。用 `--connected` 预览连片效果。

- `masks/` 灰度 ≥128 时遮挡后方角色，透明阴影不写深度。无蒙版时用图片透明度。
- `variants/` 按 `i mod period` 取列、`j mod period` 取行。
- `assemblies` 用 `[ID, 相对 i, 相对 j]` 拼装。竹墙 `ports` 位值 1、2、4、8 对应 −i、+j、+i、−j。
- `tilesets` 要求全部 `match` 矩形图号吻合且高度为零。默认 `dx=0, dy=0, w=1, h=1, layer=0`，层 1 检查物件。从图集 `(col,row)` 起取等分单元。`phaseX`、`phaseY` 用地图坐标对列数、行数取模替代局部偏移。后写优先，使用替代图自身锚点，未命中依次回退到变体和基础 PNG。见 `pure_map.py` 的 `choices()`。
