# 给移植环境系统的开发者和编程助手

在目标引擎里先找到地图图号解码、贴图加载、地面与建筑排序、人物绘制四处代码。保留本地事件、行走、碰撞和存档。用同一机位和时刻分别截取开关环境前后的画面。

1. 先加载编号图。`resource/smap`、`mmap`、`battle` 对应场景、大地图、战场。苍龙 DOS 地图正数图片字除以 2 一次，已经解码的图号直接用。保留空层、负数和图号 0 的原有含义。KYS-CPP 从 `index.txt` 或 `index.ka` 读取物理像素偏移。苍龙的 `index.json` 另存逻辑坐标，两种偏移只用一套。
2. 用**图库和图号**查 `biome.json`。例如 `smap/154.webp` 读取 `scene` 里 `id=154` 的记录，数组下标没有意义。`source` 只记出处，可以省略。先给水面着色做验证。混合水岸按 `mask` 最近邻采样 `masks.png`。检查矩形在图集内且大小与实际图片一致，缺少或不匹配的标注就正常画图。
3. 再按相同键合并 `interiors.json` 与 `surfaces.json`。环境材质写入当前可见像素，跟随地块深度和遮挡。纹理相位固定在地图上。投影、倒影和天气只影响显示。逐步打开室内光照、倒影和雨雪，核对夜窗、墙后人物、桥面和战斗站姿。

在解压目录运行以下 Python 示例。它直接从文件名读取图号，列出每个图库的匹配数，优先选有混合遮罩的水面做样例。战场只在 `biome.json` 缺少或清空 `battle` 表时借用 `scene`。有独立表时，缺号保持原画。

```python
import json
from pathlib import Path

kit = json.loads(Path("biomes/biome.json").read_bytes())
for bank, folder, png in [("scene", "smap", "smp"), ("world", "mmap", "mmap"), ("battle", "battle", "wmp")]:
    group = Path("resource", folder)
    if not group.is_dir():
        group = Path(png)  # 单独导出的编号 PNG
    if not group.is_dir():
        continue
    ids = {int(p.stem) for p in group.iterdir() if p.stem.isdecimal() and p.suffix in (".png", ".webp")}
    rows = kit.get(bank, [])
    if bank == "battle" and not rows:
        rows = kit.get("scene", [])
    bound = [m for m in rows if m["id"] in ids]
    print(bank, len(bound), "matched")
    if bound:
        sample = next((m for m in bound if m["kind"] == 4 and "mask" in m), bound[0])
        print(sample["id"], kit["materials"][sample["kind"]], sample.get("mask"))
```

例如图号 154 返回 `water [720, 288, 144, 72]` 时，在 `masks.png` 中从 `(720, 288)` 取宽 144、高 72 的矩形。先只给可见且材质值等于 4 的像素加蓝色，再把调试色换成随时间变化的水纹。用场景图 494 检查水在流动、石块静止。替换同尺寸的 154 后应仍有水纹，改错遮罩宽度则只画底图。

字段、坐标和单位见 [BIOMES.md](BIOMES.md)，场景示例和检查方法见 [PORTING.md](PORTING.md)。苍龙源码中，`src/kys_biome.cpp` 的 `Kit::get` 核对绑定，`src/kys_interiors.cpp` 处理房间，`src/kys_environment.cpp` 合成光影，`src/tests/environment_tests.cpp` 提供小型测试场景。更换了轮廓或朝向的高清图要复核遮罩、接地线和灯位，原档 CRC 无法识别这些改动。
