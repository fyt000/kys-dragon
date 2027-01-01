# 苍龙高清图包 · KYS Dragon HD

解压到独立目录。苍龙可将 `resource/` 与可选的 `biomes/` 合入一份游戏副本。更换旧版高清包时请先移开旧的高清子目录，以免留下多余帧。其他模组可直接取需要的图库。先核对图号和动作顺序，缺号保留目标模组自己的图。

| 目录（相对 `resource/`） | 编号 |
| --- | --- |
| `smap/`、`mmap/` | 场景图号、大地图图号，例如 `smap/0.webp` |
| `head/`、`item/` | 头像号、物品号，从 0 开始 |
| `fight/fight008/` | 头像 8 的战斗帧，`0.webp`、`1.webp`、`2.webp` 等 |
| `eft/eft000/` | 招式特效 0 的局部帧号，未分配帧在 `eft/unassigned/` |
| `battle/` | 苍龙 WMP 图库，空号保持空白。只用场景图作战场的模组可省略此目录 |
| `battle/stances/` | 等待、移动和选取目标时的四向站姿，图号为 `BEGIN_BATTLE_ROLE_PIC + 4 * 头像号 + 朝向` |
| `fight/MISSING.md` | 缺招清单，按角色、图库和动作槽标明。没有对应招式的角色保留站姿 |
| 各图库的 `variants/` | 共用图号时的可选头像或站姿，例如游驹和风清扬 |

分发版统一使用 WebP。遮罩、材质、光照和高度数据必须无损保存。开发用 PNG 原稿不随包分发。

**KYS-CPP** 使用四倍图时将 `[game]` 的 `tile_scale` 设为 `4`（地块 144 × 72）。默认优先打开同名 ZIP。全部图库都用散图时可设 `png_from_path=1`。只换部分图库时，先在副本里移开对应的旧 ZIP，或将编号图和下列标准文件直接放在该图库 ZIP 的根目录，如 `fight/fight008.zip` 内直接放 `0.webp`。同一图库只用一种图片格式。

- `index.txt` 每行 `id: x, y`，单位为图片物理像素，可为负数。`index.ka` 在 `4 * id` 字节处存两个小端有符号 16 位数。头像和物品按界面位置绘制。
- `fightframe.txt` 每行 `动作槽, 每方向帧数`。对应的 `fightframe.ka` 为五个小端 16 位数，空槽为 0。槽和朝向从 0 开始。动作槽 `s`、方向 `f` 的首帧为 `4 * sum(counts[:s]) + f * counts[s]`。每组正好有 `4 * sum(counts)` 张图。高清战斗图独立于原版战斗 GRP/IDX。图库 093 只有槽 1 的忍者招式。图库 140 的槽 2 是风清扬的剑招，槽 4 是游驹的长兵器。
- 苍龙另读 `pack.json` 和各地图的 `index.json`。战斗图库在 `pack.json` 中以 `fight/头像号` 登记总张数，组内只需连续编号图和两份 `.ka`。脚底标注 `anchors.json` 和两份 `.txt` 可省略。逻辑坐标 `x,y` 从零计，标准偏移为 `((x+1)*scale, (y+1)*scale)`。反向换算时，按物理偏移除以 4，取最近整数（恰好一半时向远离零的方向取整），再减 1。`feet` 是相对逻辑锚点的脚底接触点，空数组表示腾空。变体单独放在 `variants/`。
- 需要环境光影时，将 [移植步骤](biomes/AGENTS.md) 和图库交给开发者或编程助手。按图库和图号合并标注，例如 `smap/154.webp` 对应 `scene` 中 `id=154` 的记录。`source` 只记出处。环境包可以省略。

**Quick start for other mods.** Copy the numbered images and standard offset and frame files of each matching group. Use `tile_scale=4` for this artwork. A same-name ZIP takes priority over a loose folder. Use `png_from_path=1` if all groups are loose. Keep one image format per group and the numbered files at the archive root. Dragon’s JSON adds optional metadata. See [missing attacks](resource/fight/MISSING.md) before assigning shared heads. The [biome guide](biomes/AGENTS.md) is included when the pack contains `biomes/`.
