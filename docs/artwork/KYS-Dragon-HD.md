# 苍龙高清图包 · KYS Dragon HD

解压到独立目录。苍龙可将 `resource/` 与可选的 `biomes/` 合入一份游戏副本。更换旧版高清包时请先移开旧的高清子目录，以免留下多余帧。其他模组可直接取需要的图库。先核对图号和动作顺序，缺号保留目标模组自己的图。

| 目录（相对 `resource/`） | 编号 |
| --- | --- |
| `smap/` | 场景和战场共用地面、墙体、建筑和偏移表，例如 `smap/154_0.webp` |
| `mmap/` | 大地图图号，例如 `mmap/0.webp` |
| `head/`、`item/` | 头像号、物品号，从 0 开始 |
| `fight/fight008/` | 头像 8 的战斗帧，`0.webp`、`1.webp`、`2.webp` 等 |
| `eft/eft000/` | 招式特效 0 的局部帧号，从 0 开始，保留透明的计时帧 |
| `fight/stances/` | 苍龙专用的四向站姿，用于等待、移动和选取目标。KYS-CPP 沿用各方向的动作首帧。站姿图号为 `BEGIN_BATTLE_ROLE_PIC + 4 * 头像号 + 朝向` |
| `fight/MISSING.md` | 缺招清单，按角色、图库和动作槽标明。没有对应招式的角色保留站姿 |
| 各图库的 `variants/` | 共用图号时的可选头像或站姿，例如游驹和风清扬 |

分发版统一使用 WebP。遮罩、材质、光照和高度数据必须无损保存。开发用 PNG 原稿不随包分发。

**替换地块**　直接覆盖同号 WebP，例如 `resource/smap/154.webp`。场景和战场都会使用新图，按图号读取标注，无需校验码。改变画布、锚点或轮廓时，同步更新偏移表、`index.json` 和相关的材质、遮罩、接地线或灯位。战场的地面与建筑布局仍由 `warfld.idx`、`warfld.grp` 提供。

**KYS-CPP** 使用四倍图时将 `[game]` 的 `tile_scale` 设为 `4`（地块 144 × 72）。默认优先打开同名 ZIP。全部图库都用散图时可设 `png_from_path=1`。只换部分图库时，先在副本里移开对应的旧 ZIP，或将编号图和下列标准文件直接放在该图库 ZIP 的根目录，如 `fight/fight008.zip` 内直接放 `0.webp`。同一图库只用一种图片格式。

- `index.ka` 在 `4 * id` 字节处存两个小端有符号 16 位数，单位为物理像素。场景、大地图和特效也附带 `index.txt`，每行 `id: x, y`。KYS-CPP 优先读文本。战斗动作组只用 `index.ka` 保存偏移。头像和物品由界面定位。
- 每组战斗图只维护 `anchors.json`。`frames` 是五个动作槽各自的每方向帧数。零表示空槽。槽和朝向从 0 开始。槽 `s`、方向 `f` 的首帧为 `4 * sum(frames[:s]) + f * frames[s]`。每组恰好有 `4 * sum(frames)` 张连续编号图。093 只有槽 1 的忍者招式。140 的槽 2 是风清扬的剑招，槽 4 是游驹的长兵器。
- `sprites` 内的逻辑锚点 `x,y` 从零计，标准偏移为 `((x+1)*scale, (y+1)*scale)`。`feet` 是相对锚点的脚底接触点，空数组表示腾空。苍龙在 `pack.json` 中以 `fight/头像号` 登记总张数。改变帧数时同步更新总数。
- 导出工具从 JSON 生成 `index.ka` 和 `fightframe.txt`（每行 `动作槽, 每方向帧数`）。苍龙不读取这两个战斗表。KYS-CPP 的 4× 标注版优先读取 JSON，仅在文件缺失或旧文件只有接地点时读取标准表。缺招和损坏的动作组都不会改播其他动作。
- 两个引擎都优先使用 `154.webp`，找不到时才读 `154_0.webp`、`154_1.webp` 等从 0 开始的连续帧。动画共用一个图号、画布、偏移和材质标注。使用动画时移开同号单图。实时绘制地面时，请在游戏副本中移开旧的 `smap-earth.zip`、`mmap-earth.zip` 和 `battle-earth.zip`。
- 需要环境光影时，将 [移植步骤](biomes/AGENTS.md) 和图库交给开发者或编程助手。按图库和图号合并标注，例如 `smap/154.webp` 对应 `scene` 中 `id=154` 的记录。`source` 只记出处。环境包可以省略。

**Quick start for other mods.** Copy the numbered images and standard offset and frame files of each matching group. Scenes and battles share `smap`. Replace an existing WebP by number. Update the offsets, masks and metadata if the artwork’s geometry or material changes. Use `tile_scale=4` for this artwork. A same-name ZIP takes priority over a loose folder. Use `png_from_path=1` if all groups are loose. Keep one image format per group and the numbered files at the archive root. For animated tiles, a single numbered file takes precedence over the entire `_0`, `_1` sequence. Edit fighter timing, pivots and foot contacts in `anchors.json`. The exporter derives `index.ka` and `fightframe.txt` for stock games. Only KYS-CPP uses those tables when the HD action data is absent. Dragon’s standing poses are separate. See [missing attacks](resource/fight/MISSING.md) before assigning shared heads. The [biome guide](biomes/AGENTS.md) is included when the pack contains `biomes/`.
