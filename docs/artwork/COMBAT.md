# 战斗美术

完整高清包解压后使用 `resource/`。独立战斗、招式特效和头像包分别位于 `fighters/`、`vfx/`、`portraits/`。未指定 `--hd` 时，游戏自动查找独立战斗和特效包，头像仅在基础包缺少该图库时自动加载。请在单独的开发副本保留原始 GRP 和 IDX，供 `--classic`、原图对照及导入工具使用。

## 供其他模组使用的战斗图

每个 `resource/fight/fightNNN/` 是一个头像号对应的局部编号图库。独立包对应 `fighters/fight/fightNNN/`。KYS-CPP 可以直接读取 `0.webp`、`1.webp` 等文件，`index.ka` 保存有符号的物理像素偏移。换算方式见[图包说明](KYS-Dragon-HD.md)。

高清战斗组只维护一份 `anchors.json`。`frames` 依次给出 0–4 号动作槽的每方向帧数。零表示缺招，不借用别的槽。每槽四个连续方向，槽 `s`、方向 `f` 的首帧为 `4 * sum(frames[:s]) + f * frames[s]`。`sprites` 按图号排列，每张记录逻辑锚点 `x,y` 和可选脚底接触点 `feet`。角色数据决定使用哪个槽及何时播放音效。游戏、回放和捕获共用同一条时间线。

苍龙从 `pack.json` 的 `fight/头像号` 取得总张数。增加或删除帧时要同步更新总数。仅替换站姿时仍使用基础包的攻击动作。高清组无需原版战斗 GRP 和 IDX。

导出时从同一份 JSON 生成 KYS-CPP 的 `index.ka` 和 `fightframe.txt`（每行 `动作槽, 每方向帧数`）。苍龙不读取这两个战斗表。KYS-CPP 的 4× 标注版优先用 JSON，缺少文件或老版文件仅含接地点时才用标准表。动作表损坏或引用的图号缺失时修复整组，不要手改导出的表。

| 图库 | 动作槽与每方向帧数 |
| --- | --- |
| 093 | 槽 1 的忍者 10 帧。李沅芷的槽 2 缺图 |
| 140 | 槽 2 风清扬的剑 10 帧，槽 4 游驹的长兵器 10 帧 |
| 193 | 槽 1 和 4 各 11 帧 |
| 195 | 槽 2 和 4 各 12 帧 |
| 207 | 槽 1 和 4 各 9 帧 |
| 212 | 槽 1 和 4 各 8 帧 |

以上是已修订的编号数据。缺招列在 `resource/fight/MISSING.md`。空槽跳过攻击动作，招式特效照常播放。分发前检查每组恰好有 `4 * sum(counts)` 张连续编号图，全部方向齐备，图号、偏移和脚底接触点一一对应。

## 苍龙的四向站姿

待机、移动和选取目标时，苍龙用 `fight/stances/` 中的 WMP 图号 `BEGIN_BATTLE_ROLE_PIC + 4 * HeadNum + facing`。共享造型的站姿变体登记在 `fight/stances/index.json`。原版图库缺站姿时可用同方向首个动作的首帧。KYS-CPP 沿用自己的首帧待机规则。后续场景人物修订见[用战斗站姿校对子场景人物](SMAP-CHARACTERS.md)。

```powershell
./build/Release/kys-dragon.exe --mod game-data --fighters output/fighters --vfx output/vfx --biomes output/biomes
```

`--portraits` 指定[头像包](../dragon-r-portraits.md)。带有 `accent` 数据的高清 EFT 帧默认显示光晕和粒子。`--no-vfx-extras` 保留高清招式图，关闭附加光晕和粒子。显式传入 `--vfx-extras` 时，缺少 EFT 包会报错。`--no-battle-biomes` 仅关闭战场光照，`--no-biomes` 关闭全部[环境层](BIOMES.md)。`--classic` 与显式美术参数互斥。

## 修复初始 R 记录中的招式

关掉游戏，用独立副本。建好输出目录，先看报告再用新备份文件名应用修复。工具识别 DOS 1.2、clzr 及早期招式修正版，未知组合会停止。

```powershell
python -B -m tools.dragon_moves game-data --report output/combat/r-moves.json
python -B -m tools.dragon_moves game-data --apply output/reviews/ranger-before-moves.grp
```

- R 记录长 182 字节，按数组下标识别。偏移 50–79 存放帧数、延时和音效触发点。段誉第五项补 17 帧，恢复北冥神功动作。
- R311–319 鳄鱼的头像（偏移 2–3）改为 214，第四种攻击每方向 9 帧。R440 火蟾沿用 216，每方向 11 帧。
- 头像 192 在 DOS 版每方向 11 帧，clzr 版为 8 帧，按各自槽位采样。

只影响新游戏。重新生成资源包和测试日志，旧日志用原始数据验证。回滚要求当前初始 R 与备份修复后的结果完全相同。

```powershell
python -B -m tools.dragon_moves game-data --restore output/reviews/ranger-before-moves.grp
```

## 日方角色与落脚点

场景 104 的 K997–1000 按 `war.sta` 核对，使用 Big5 原名，[缺字显示名](../dragon-r-names.md)不参与导入。

| 战斗 | 战斗图库 | 实际出场角色 |
| --- | --- | --- |
| 128 日本忍者 | 093、219 | R497 至 R515 中的 15 人，另有 R553 真田幸村 |
| 129 日本剑客 | 217 | R516 至 R536 中的 20 人 |
| 130 日本大名 | 219 | R537 至 R557 中的 20 人 |
| 131 日本战犯 | 218 | R558 至 R577 全部 20 人 |

忍者投掷物品 35 时在 EFT 30 前使用槽 1 的十帧。R93 缺少自己的槽 2，不能借用忍者招式。[原图锚点表](../../tools/hd/dragon_pivots.csv)覆盖图库 093 和 217–219，按含旧锚点的原图 CRC 校验。这几组的原版站姿按各方向首帧校准。表内坐标从零开始，索引色 RLE 渲染时加一。高清图使用独立标定。

## 按姓名导入旧版美术

下面的导入流程供核对历史原画和制作候选图。它按旧角色记录采样，可能留下重复段和变体。发版请从已审校的编号包开始。恢复原始时长前应逐方向核对图像、位置和脚底接触点，造型不同则保留苍龙原图。

需[原生工具和 Python 依赖](../setup.md)。`--kits` 指向 Reimagined 资源，`--pixel-kits` 提供高清化前的原图，`--redraws` 提供[自定义图集](fighter-sheets.md)。后两项可省略。每次输出使用新目录。

```powershell
python -B -m tools.hd review-fighters output/fighters-review --kits path/to/kits
python -B -m tools.hd fighters output/fighters --kits path/to/kits --pixel-kits path/to/pixel-art --redraws assets/masters/dragon-fighters
python -B -m tools.hd check output/fighters
python -B -m tools.hd numbered output/fighters output/fighters-ids --dragon --zip
```

`matches.json` 中 `catalogStatus` 记录候选，`status` 记录实际覆盖，`duplicateFrames` 单列重复段。[按图号导出](NUMBERED.md)时用 `--dragon` 保留脚部和光效字段。

### 匹配与采样规则

1. 按 R 原名、`config/chess_roles.yaml` 和已登记别名唯一匹配造型。编号相同不代表同人，例如发布包 144 是胡斐，苍龙 144 是桃干仙。
2. 读取 `fightNNN.zip`、帧表和标定。按根锚点做预乘滤波，输出非预乘 PNG。`mirror-x` 同时镜像锚点和脚部。
3. 站姿固定取 WMP 的 `BEGIN_BATTLE_ROLE_PIC + 4 * HeadNum + facing`。部分角色只有 WMP 站姿。场景人物需要单独核对身份和朝向。
4. 采样到已有 R 槽位，保留两端和可用的接触帧。跨招式复用要求原画和锚点相同，只允许已核对的首两帧对调或开头重复。确认重复的段仍导出两组编号。
5. `--pixel-kits` 比较四向 RGBA 和从 1 开始的 `index.ka` 锚点。王语嫣的误标动作须 40 张图和锚点全部匹配。桃谷兄弟、小昭和蛇类的特例见 [fighter_evidence.py](../../tools/hd/fighter_evidence.py)。
6. 共用造型要求动作边界和原图来源一致。布局不明、缺招或方向不全时保留原动作。重绘仅覆盖登记范围，同一物理序列只统计一次。

## 区分共用图号 140 的角色

角色与头像构建同时加 `--feng-qingyang`，指向 Reimagined 的 `2a6821c4` 版本，取 F740、标定和 H740。其他造型继续用原 `--kits` 目录。

```powershell
python -B -m tools.hd fighters output/fighters --kits path/to/kits --feng-qingyang path/to/feng
python -B -m tools.hd portraits output/portraits --kits path/to/kits --feng-qingyang path/to/feng
```

旧版导入结果里，长兵器为主图，剑招在 `fighters.feng-qingyang`。已审校的动作表将剑招和长兵器分别放在槽 2 和 4。站姿和头像仍保留各自造型，头像 H140、H249 使用 H740，保留 `you-ju` 变体。

## 苍龙专用招式特效

`assets/masters/` 下需有三张 4 × 4 透明图集，分别为 `eft-elements.png`、`eft-ink.png`、`eft-qi.png`。按苍龙原始长度保留透明帧与目标格延迟。额外光效和粒子只读深度，使用独立种子。

```powershell
python -B -m tools.hd effects output/vfx --zip
python -B -m tools.hd check output/vfx
python -B -m tools.hd numbered output/vfx output/vfx-ids --dragon --zip
```

## 图集复核与记录

```powershell
python -B -m tools.hd review-combat output/fighters output/combat --kits path/to/kits --vfx output/vfx
```

打开 `output/combat/index.html`。问题清单为 `fighter-issues.csv` 和 `fighter-issues.json`，备注保存在浏览器，可用 **Export notes** 导出。图片或问题变化后重新复核。

| 分类 | 检查内容 |
| --- | --- |
| Gaps in play | 未分配造型、缺失图库、过短记录、冲突的 R 布局及缺失招式 |
| Check art | 共用造型、核实过的共用姿势、完全复用的原画及手工标记的问题 |
| Check timing | 采样到苍龙原始动作时长后的表现 |
| Archive inventory | 重复或未使用的记录，以及没有所属角色的图库 |

`--flags PATH` 接受 JSON 数组。省略 `style` 检查站姿，填 0–4 检查招式。给已有问题加备注时附上稳定键 `issue`。

```json
[{"head":36,"name":"林平之","style":2,"title":"绿色服装的明暗对比","note":"对照原图检查高光和阴影。"}]
```

## 战场与动画回归验证

实时渲染将招式光晕、招式图和火花依次绘制，按战场深度裁剪光效。无硬件加速时使用软件合成。在支持图形输出的机器上，可将环境变量 `KYS_TEST_RENDERER` 设为 `direct3d11`、`opengl` 或 `opengles2`，运行 `./build/Release/kys_rendering_tests.exe '[gpu]'`，对比硬件和软件渲染并检查切图。此项只在显式选择 `[gpu]` 时运行。

用同一日志和固定时钟对比原图、角色、特效和附加光效。`--motion` 逐帧捕获，输出到新目录。`frames.jsonl` 中角色动作帧含 `kind="fight"` 和图号 `picture`，招式特效帧含 `kind="eft"` 和特效号 `effect`。读取这些字段即可区分动作和特效，无需解析文件名。

```powershell
python -B -m tools.hd review-battles game-data/hd output/biomes output/battles
./build/Release/kys_cli.exe --mod game-data --run examples/qingcheng.jsonl --record tmp/training.replay.jsonl
```

```powershell
$common = @('--mod','game-data','--verify','tmp/training.replay.jsonl','--steps','11,12','--motion','--size','1600x900','--biomes','output/biomes','--weather','clear','--light','golden','--at-ms','1250')
./build/Release/kys_cli.exe @common --capture tmp/combat-source --no-fighters --no-vfx
./build/Release/kys_cli.exe @common --capture tmp/combat-fg --fighters output/fighters --no-vfx
./build/Release/kys_cli.exe @common --capture tmp/combat-vfx --fighters output/fighters --vfx output/vfx --no-vfx-extras
./build/Release/kys_cli.exe @common --capture tmp/combat-extras --fighters output/fighters --vfx output/vfx
python -B -m tools.hd review-combat output/fighters output/combat --kits path/to/kits --vfx output/vfx --captures tmp/combat-source tmp/combat-fg tmp/combat-vfx tmp/combat-extras
```

### 检查战斗时序

单独用 `--battle-playback` 按实际时序捕获，`frames.jsonl` 以毫秒记录起点和停留时长。默认 PNG，可改用 `--bmp`。编码需 FFmpeg 和 libx264，宽高取偶数，默认输出 50 fps 无声 MP4。

```powershell
$art = @('--fighters','output/fighters','--vfx','output/vfx','--biomes','output/biomes','--weather','clear','--at-ms','1250')
./build/Release/kys_cli.exe --mod game-data --verify tmp/training.replay.jsonl --capture tmp/native-film --steps 11,12,13,14,15,16 --battle-playback --size 1920x1080 --light golden @art
python -B -m tools.battle_video tmp/native-film output/training.mp4
python -B -m tools.battle_video tmp/native-film output/training-slow.mp4 --slow 4
```

### 验证第五项帧数修复

沿用上面的 `$art`。段誉在第 8、9 步应出现图号 112–128 和 EFT 06。录制和验证均需 `--debug`。

```powershell
./build/Release/kys_cli.exe --mod game-data --debug --run examples/beiming.jsonl --record tmp/night-example.replay.jsonl
./build/Release/kys_cli.exe --mod game-data --debug --verify tmp/night-example.replay.jsonl --capture tmp/night-film --steps 8,9 --battle-playback --bmp --size 1920x1080 --light night @art
python -B -m tools.battle_video tmp/night-film output/night.mp4
```
