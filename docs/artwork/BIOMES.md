# 苍龙环境包格式（第 1 版）

环境包为高清基础图叠加材质、光照和装饰。桌面、网页和 CLI 自动读取 `game-data/hd/pack.json` 和 `game-data/biomes/biome.json`，缺少环境包时只画基础图。

## 集成与调试

```powershell
./build/Release/kys-dragon.exe --mod game-data --biomes output/biomes --light night --weather rain
```

`--hd PATH` 指定基础包，`--no-battle-biomes` 仅关闭战场环境，`--classic` 跳过全部高清资源。

| 调试键 | 命令行选项 | 对照项目 |
| --- | --- | --- |
| F6 | `--no-biomes` | 切换整个环境层。命令行选项会在启动时跳过加载。 |
| F7 | `--weather auto\|clear\|rain\|storm\|snow\|mist\|dust` | 自动、晴、雨、雷雨、雪、雾、沙尘 |
| F8 | `--light golden\|day\|night\|cycle` | 金色斜阳、白昼、夜晚、昼夜循环 |
| F9 | `--no-reflections` | 景物、人物和灯光倒影，光滑地板与潮湿洞穴的反光 |
| F10 | `--no-details` | 池岸、植物、灯具、岩石纹理、灼热地表和浮尘。保留光照与遮蔽。 |

默认金色斜阳和自动天气。按积雪 >20%、沙地 >50%、树木 >20% 的顺序判断气候，首个预报周期分别为雪、沙尘、雾，其余晴朗。雷暴强度 >75% 可闪电，首次用 `--at-ms 4500` 复现。昼夜周期 12 分钟，`--at-ms` 范围为 0–86400000，不消耗游戏随机数。

大地图按镜头周围的地形取样，每 4 分钟更新预报，过渡 12 秒，元数据记录目标天气。树林和草地共用降雨及雷暴预报，林间更容易起雾。行走时，新区域的天气持续 1.5 秒后才开始切换，过渡用时 6 秒，中途折返可平滑恢复。

子场景在进入时继承大地图上占比更高的天气，按整张 64 × 64 地图的地形修正。雪地将雨和雷暴转为雪，沙漠将雷暴和雾转为沙尘、雨雪转为晴。地下通道屏蔽室外天气。直接读档等没有室外天气的情况和固定时间截图，按场景编号、地形及进入时的预报周期确定天气。

同一次访问中，移动镜头、重绘地图、跨过预报周期和战斗返回都保留原天气。战斗优先继承所在场景的天气。室内遮蔽、光影和粒子继续更新。手动选择天气立即生效，切回自动时恢复本次访问的天气。

## 读取 biome.json

1. 保留原图锚点、碰撞、高度和深度。逻辑地块 36 × 18，纹理密度 4，锚点从左上角起按逻辑像素计。
2. 按图号 `id` 查 `world`（MMAP）、`scene`（SMP）或 `battle`（WMP），核对 `source` 与原记录的无符号 CRC32。仅当 `battle` 缺失或为空且 WMP 原记录匹配时才回退到 `scene`。WMP 无高度层。跳过未知或过期绑定，回退图可见像素遮挡下层效果。
3. `kind` 索引 `materials`。混合材质改读 `masks.png` 中 `mask` 矩形（左、上、宽、高），尺寸与高清图一致。用最近邻采样，RGB 三通道编码相同，末行开头应为 0–15。
4. 按绘制顺序以二倍密度采样，地标下单独保留地面。阴影、装饰和反射只落在可见表面，替换水生植物保留原深度。战场依次画地形、环境、角色、特效、界面。

材质 0–15 依次为 `none`、`grass`、`sand`、`snow`、`water`、`soil`、`paving`、`floor`、`cave`、`wall`、`tree`、`object`、`person`、`rock`、`road`、`lily`。0 保留原色。地板和洞穴挡雨雪，人物按脚下材质判断遮蔽。

## 房间与洞穴

可选的 `interiors.json` 含 `version=1`、`scene` 数组，可加 `battle` 数组和布尔值 `basalt`。每行含 `id`、`source`、`finish`，须唯一且匹配对应单一材质与 CRC。窗户另需 `slope`。

| 材质 | `finish` | 约束 |
| --- | --- | --- |
| `floor` | `stone`、`wood`、`carpet`、`hearth` | 石木可反射，织物哑光。 |
| `wall` | `paper`、`grille` | `slope` 为 +1、−1 分别沿 +X、+Y 的 1∶2 方向追踪最多六格。遇墙、缺地板或地图边缘停止。 |
| `cave` | `ochre`、`slate`、`ochreFace`、`slateFace` | 前两项为地面，后两项为岩壁。洞口需有天然岩壁。封闭边界不延伸地板，投光前遮住顶盖和前景。 |

`hearth` 默认按地毯处理。仅当同高度四连通区域接触已登记板岩，且其他边界全为板岩或已登记空区时绘制火床。排除抬高格、事件和视口补边。SMP 587、694 使用此规则。

天然洞穴按原图寻找开阔处。候选点离障碍至少三格，朝地图 −X 方向可见天然岩壁，半径达到六格的大厅可放宽朝向限制。优先选择最宽处，洞口间隔至少十八格，每张图最多三处。镜头移动不会重新选点。

- 赭石洞的光束和人物投影共用太阳方向，光斑留在地面，夜间收起光束。战斗中只有阳光照到的赭石地面接收定向投影，暗处保留脚下接触阴影。
- 板岩洞以低处的冷色反光和波纹表现湿气，不改变地形或通行性。封闭地室由壁灯照明。含火床的地图使用火光，取消天光。
- 人物从脚下取光，按绘制顺序和原图透明度限定受光范围。地形页缓存光照范围，SDL 在显示每帧时叠加流光、浮尘和火光。软件截图使用同一组采样点和时钟，关闭细节可隐藏浮尘。

需提供 512 × 512 可平铺 RGB 纹理 `embers.png`、`slate.png`、`ochre.png`、`crag.png`。启用 `basalt` 另需 512 × 208 的 `basalt.png`，四段水平循环，暖色底行朝热源。

## 纹理与通道

基础纹理 512 × 512，双向平铺，锚定镜头平移前的地图投影坐标。

| 文件 | 内容 |
| --- | --- |
| `meadow.png`、`dunes.png`、`powder.png`、`waves.png` | 手绘草地、沙地、积雪和水面颜色 |
| `ridges.png`、`frost.png` | 沙纹与雪面纹理 |
| `canopy.png`、`cloud.png`、`mist.png` | 单色树影、云层和流雾 |
| `glints.png`、`foam.png`、`puddles.png` | 单色高光、浪花和湿地 |

可选 `relief` 指向 `relief.png` 的二倍采样矩形。通道范围 0–255，不改变透明度、碰撞或绘制顺序。

| 通道 | 作用 |
| --- | --- |
| 红 | 树冠、山脊或屋檐对定向月光的响应 |
| 绿 | 将地标自带的草、沙、雪边缘融入真实地面 |
| 蓝 | 标出地标内部的水域，例如绿洲 |

`dune` 生成低矮背光阴影，`iceBank` 标记混合图中的冰岸岩石，`flat` 跳过直立投影，`bridge` 只向水面投影。

## 可选美术

### 装饰图集

`accents.png` 是 4 × 4 的透明图集，每格 128 × 128。前 3 行分别为灯笼、荷花素材和草地植物。第 4 行含另外两种草地植物、沙地及雪地细节。按稳定的投影坐标散布，裁剪到对应材质。第一行只用于固定装饰。挂点标为 `lantern` 时，仅在草地或室外铺装上安装灯具。

### 池岸

`rims.png` 为 8 × 6 的透明图集，每格 144 × 72，密度为 4 时锚点为 (17, 16)。对水平的 `pond` 图片，检查相邻格是否为同高度的单一草地材质。

| 邻格方向 | 位值 |
| --- | --- |
| −X、+X、−Y、+Y | 1、2、4、8 |
| (−X,−Y)、(−X,+Y)、(+X,−Y)、(+X,+Y) | 16、32、64、128 |

只有相邻两条直边都符合条件时才计入对角。用合成的编码查 `rims`，获得按行排列的单元编号。编码零表示透明的池塘内部。256 种邻域组合归并为 47 种情况。先在水侧绘制石岸，再放置物件。

### 荷花

`lotus.png` 含 7 × 7 个四倍密度变体，每格为 160 × 112。使用 `lotusPivot`，列取 X 除以 7 的余数，行取 Y 除以 7 的余数。只处理平坦池塘上第 1 层的 `aquatic` 图。苍龙对应 SMP 179 上的 SMP 1177。事件和抬高的物件保持原样。

## 局部光源

普通光源位置为锚点坐标加 `lightX` 和 `lightY`。`radius` 用逻辑像素表示。可选的 `power` 为 0 至 255，默认 255。成排烛架应降低强度。实心前景墙会阻挡独立火焰的漫射光，`sconce` 壁灯则可跨相邻墙片照明。光源应绑定到当前事件帧。

`lantern` 从 1 开始索引 `accents.png` 的第一行。灯光和图片都随细节开关变化。`window` 不增加精灵也能产生暖光和镜面反射。`latticeSlope` 取 −1 或 +1 指定窗格投影方向，0 关闭窗格投影。

`settlement` 图片的 `lights` 为相对同一图片锚点的 `[dx, dy]` 逻辑像素偏移列表。导出器用已登记的替换图透明度检查灯位。即使原记录 CRC 不变，更换高清画稿后也应重新核对灯位并生成起伏图。引擎只在天黑后启用这些灯位。

## 大地图与场景滚动

场景固定 800 × 450。输出宽高均不超过逻辑尺寸两倍时用二倍图，否则用四倍图。材质始终按二倍采样。

| `--world-view` | 逻辑范围 | 使用二倍图的输出上限 | 4K 屏幕可见的四倍源图范围 |
| --- | --- | --- | --- |
| `wide`（原版默认） | 800 × 450 | 1600 × 900 | 3200 × 1800 |
| `standard`（高清默认） | 640 × 360 | 1280 × 720 | 2560 × 1440 |
| `close` | 512 × 288 | 1024 × 576 | 2048 × 1152 |

- 地形预留七步（126 × 63 逻辑像素），首次光照预留两步。只预绘一页，整页共用同一时钟。预测失效时丢弃未完成页。
- 平移未光照的地形，按图片、位置和顺序识别变化。重绘新条带、变化区和阴影倒影承接面，先合并重叠区。保留角色周围的原色、材质和深度快照。
- SDL 纹理只上传新条带和人物新旧覆盖区。更新光照时多留一个纹素供滤波，每批最多 4 MiB。切图后用 200 ms 渐隐旧纹理，调整窗口或打开模态框时结束过渡。
- MSVC 最多用一半硬件线程。网页多线程用 Worker 池，单线程分段计算。后台只读资源和布局快照，文件、输入和 SDL 提交留在调用线程。

## 捕获与验证

每次捕获使用新目录。用相同分辨率和机位比较 `sceneView.depthCrc` 或 `battleView.depthCrc`。基准图加 `--no-biomes`，去掉环境参数。

```powershell
./build/Release/kys_cli.exe --mod game-data --run examples/village.jsonl --capture tmp/pond-rain --steps 14 --size 1600x900 --light night --weather rain --at-ms 2300 --ambient-frames 125 --interval-ms 40
./build/Release/kys_cli.exe --mod game-data --run examples/village.jsonl --capture tmp/scene-tour --steps 3 --size 960x540 --scene-views
./build/Release/kys_cli.exe --mod game-data --run examples/village.jsonl --capture tmp/interiors --steps 3 --scene-views=1,14,16,65,72 --battle-views=28 --at-ms 2100
./build/Release/kys_cli.exe --mod game-data --run examples/world.jsonl --capture tmp/timings --steps 33,50 --benchmark-frames 20
```

- `--ambient-frames` 含首帧，最多 600 帧，默认间隔 80 ms。固定游戏状态，表现时间写入 `frames.jsonl`。
- `--scene-views`、`--battle-views` 遍历只读机位，可加 `=ID,ID`。编号从零开始，战场用布局号，如战斗 151 对应 28。
- `--benchmark-route` 单独运行，逐步记录 `drawMs`。`--benchmark-frames N` 用 1–600 帧测缓存命中和失效，在 `timings.jsonl` 记录中位数和 P95。均只计 CPU 绘制。
- `python -B -m tools.hd review-biomes output/biomes output/environment` 生成对照图集。可加 `--movies`（需 FFmpeg 和 libx264）。
