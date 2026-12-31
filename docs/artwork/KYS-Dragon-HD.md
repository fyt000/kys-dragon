# 苍龙高清图包 · KYS Dragon HD

解压到独立目录。苍龙可将 `resource/` 与可选的 `biomes/` 合入一份游戏副本，保留原版 GRP、IDX 和存档。其他模组可直接取需要的图库。先核对图号和动作顺序，缺号保留目标模组自己的图。

| 目录（相对 `resource/`） | 编号 |
| --- | --- |
| `smap/`、`mmap/` | 场景图号、大地图图号，例如 `smap/0.webp` |
| `head/`、`item/` | 头像号、物品号，从 0 开始 |
| `fight/fight008/` | 头像 8 的战斗帧，`0.png`、`1.png`、`2.png` 等 |
| `eft/eft000/` | 招式特效 0 的局部帧号，未分配帧在 `eft/unassigned/` |
| `battle/`、`battle/stances/` | 苍龙独立的战场地块和站姿，保留 WMP 图号 |

**KYS-CPP** 使用四倍图时将 `[game]` 的 `tile_scale` 设为 `4`（地块 144 × 72）。默认优先打开同名 ZIP。全部图库都用散图时可设 `png_from_path=1`。只换部分图库时，先在副本里移开对应的旧 ZIP，或将编号图和下列标准文件直接放在该图库 ZIP 的根目录，如 `fight/fight008.zip` 内直接放 `0.png`。同一图库只用一种图片格式。

- `index.txt` 每行 `id: x, y`，单位为图片物理像素，可为负数。`index.ka` 在 `4 * id` 字节处存两个小端有符号 16 位数。头像和物品按界面位置绘制。
- `fightframe.txt` 每行 `动作槽, 每方向帧数`。对应的 `fightframe.ka` 为五个小端 16 位数，空槽为 0。槽和朝向从 0 开始。动作槽 `s`、方向 `f` 的首帧为 `4 * sum(counts[:s]) + f * counts[s]`。
- 苍龙另读 `pack.json`、各图库的 `index.json` 及战斗图库的 `anchors.json`。其中 `x,y` 按逻辑像素从零计，标准偏移为 `((x+1)*scale, (y+1)*scale)`。请只用一套坐标。`feet` 是相对逻辑锚点的脚底接触点，空数组表示腾空。变体单独放在 `variants/`。
- 需要环境光影时，将 [移植步骤](biomes/AGENTS.md) 和图库交给开发者或编程助手。按图库和图号合并标注，例如 `smap/154.webp` 对应 `scene` 中 `id=154` 的记录。`source` 只记出处。环境包可以省略。

**Quick start for other mods.** Copy the numbered images and standard offset and frame files of each matching group. Use `tile_scale=4` for this artwork. A same-name ZIP takes priority over a loose folder. Use `png_from_path=1` if all groups are loose. Keep one image format per group and the numbered files at the archive root. Dragon’s JSON adds optional metadata. The [biome guide](biomes/AGENTS.md) is included when the pack contains `biomes/`.
