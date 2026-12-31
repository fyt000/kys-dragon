# DOS 1.2 头像匹配

完整包的头像位于 `resource/head/<头像号>.webp`。独立头像 ZIP 解压后位于 `portraits/`，使用 `portraits/pack.json`。基础包已有头像时可用 `--portraits PATH` 显式覆盖。

```powershell
./build/Release/kys-dragon.exe --mod game-data --portraits output/portraits --fighters output/fighters
```

未指定 `--hd` 且基础包无头像时自动发现。`--portraits` 优先于基础包，可与 `--hd` 合用。`--classic` 与显式美术选项互斥。

## 配置与匹配

在 UTF-8 的 `kysmod.ini` 中覆盖默认值。设为 `original` 按编号取图，删除键恢复默认。

```ini
[dragon_role_portraits]
dialogue=auto
R111=you-ju
R497=ninja
R502=ninja
R461=wood
R479=bronze
```

- [角色表](../tools/hd/dragon_portraits.csv)同时核对 R 下标、偏移 2 的 `HeadNum` 和偏移 8–17 的原始姓名（含补零）。`ListNum` 有重复，[显示名](dragon-r-names.md)不参与匹配。
- [对白表](../tools/hd/dragon_speakers.csv)仅匹配直接传参的指令 1，核对脚本号、对白号、头像和原对白 CRC32。关联角色还需通过 R 校验，同组键须一致且非空。
- 在 `head/index.json` 同编号的 `portraits` 下登记变体，键为 `[a-z0-9_-]{1,48}`，保留 `original`。变体继承原图 CRC32、缩放、尺寸和锚点，缺失时回退到编号图。站姿和 `fightNNN` 沿用原编号。
- 高清图优先。仅在独立 PNG 与原图库 CRC 均匹配时纠正冲突。忍者取图库 H93，游驹取独立 H111，按编号取 H111 时使用图库掌柜。R93 身份未定，保留李沅芷。

## 共用头像

| R 编号 | 原头像编号 | 显示形象 | 敌方名单 |
| --- | --- | --- | --- |
| 497–515 | 93 | 蓝色系带的蒙面忍者 | 战斗 128 中有 15 人 |
| 516–536 | 217 | 橄榄色长袍剑客 | 战斗 129 中有 20 人 |
| 537–557 | 219 | 棕白双色双刀客 | 战斗 130 中有 20 人，R553 还出现在战斗 128 |
| 558–577 | 218 | 梅红与白色装束的射手 | 战斗 131 中有 20 人 |

| 编号 | 处理方式 |
| --- | --- |
| R111、R140 | 游驹有独立头像。风清扬在对白中使用 H140 和 H249。[配套资源包](artwork/COMBAT.md#区分共用图号-140-的角色)为风清扬提供 H740 头像和 F740 剑招，游驹保留长兵器。两者仍共用 140 号图库。 |
| H111 | 独立图片是游驹，原图库及脚本 1002 的第 3843 至 3845 条对白指向客栈掌柜。 |
| R441–460 | 士兵、宫廷侍卫、关东四位首领、丁氏与王氏家丁、解风和史火龙使用备用头像。 |
| R461–496 | 18 个木人和 18 个铜人分开绘制。少林僧人及其普通对白保留 H210。 |
| R578–588 | 金龙帮 11 人的自我介绍与战斗头像逐人对应。五毒教徒保留 H201。教头和西部农村的说话者另有两种仅供脚本使用的变体。 |
| H211、H214、H216 | 青蟾、鳄鱼和红色火蟾各自与战斗形象对应。 |
| H220–266 | 保留专用于对白的编号，包括主角表情、村童、密信和狼。H231 和 H233 没有对应 R 角色或直接对白引用，优先使用原图库中不同的形象，避免采用重复的独立图片。 |

[鳄鱼修复](artwork/COMBAT.md#修复初始-r-记录中的招式)将 R311–319 的头像编号改为 214。岛上挑衅对白保留白狼 H266。

## 构建与验证

四倍图为 240 × 240 透明 PNG，逻辑锚点 `(0,60)`。准备 Reimagined 资源和头像源文件后执行以下命令。

```powershell
python -B -m tools.hd portraits output/portraits --kits path/to/kits --zip
python -B -m tools.hd check output/portraits
python -B -m tools.hd numbered output/portraits output/numbered-portraits --dragon --zip
python -B -m tools.hd numbered output/portraits output/numbered-heads --zip
python -B -m tools.hd stage output/portraits
```

`stage` 拒绝覆盖已有目录。编号导出见[头像格式](artwork/NUMBERED.md#头像)。用有效回放步骤捕获编号、角色和对白三类图集，调试回放加 `--debug`。

```powershell
./build/Release/kys_cli.exe --mod game-data --verify path/to/journal.jsonl --steps 6 --capture tmp/heads --portrait-sheets --size 3200x1800 --portraits output/portraits
python -B -m tools.hd review-portraits output/portraits output/portrait-review --native tmp/heads --fighters output/fighters
```

复核页含本机路径，和 `portrait-audit.json` 一起留在本地。
