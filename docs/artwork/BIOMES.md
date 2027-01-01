# 苍龙环境包格式（第 1 版）

分发版用无损 WebP 保存环境纹理，兼容旧包同名的 PNG。每张纹理先找 `.webp`，缺少时再找 `.png`。材质编号、透明度和高度通道必须逐字节保留。

环境包为高清基础图叠加材质、光照和装饰。桌面、网页、Android 和 CLI 自动读取 `resource/pack.json` 和同一游戏目录中的 `biomes/biome.json`，缺少环境包时只画基础图。旧版独立地图包仍可从 `hd/pack.json` 加载。移植时先读包内的 `biomes/AGENTS.md`。

设计思路和标注示例见[高清地图的环境层](PORTING.md)。

## 读取 biome.json

1. 保留原图锚点、碰撞、高度和深度。逻辑地块 36 × 18，纹理密度 4，锚点从左上角起按逻辑像素计。
2. 按图号 `id` 查 `world`（大地图 `mmap`）或 `scene`（场景和战场共用的 `smap`）。替换编号图无需校验码。其他模组可以显式提供独立的 `battle` 材质表，整表取代战场的 `scene` 绑定。战场只用地面与建筑两层。跳过缺号或尺寸不符的绑定，回退图可见像素遮挡下层效果。
3. `kind` 索引 `materials`。混合材质改读 `masks.webp` 中 `mask` 矩形（左、上、宽、高），尺寸与高清图一致。用最近邻采样，RGB 三通道编码相同，末行开头应为 0–15。

材质 0–15 依次为 `none`、`grass`、`sand`、`snow`、`water`、`soil`、`paving`、`floor`、`cave`、`wall`、`tree`、`object`、`person`、`rock`、`road`、`lily`。0 保留原色。地板和洞穴挡雨雪，人物按脚下材质判断遮蔽。

## 读取 surfaces.json

可选文件，`version=1`、`density=2`。按图库和 `id` 合并。`family` 按画稿分组，例如 `brick`、`bamboo`、`column`、`gate`、`cabinet`、`marshGround`。混合材质仍逐像素读取 `mask`。

静物缺少接地标注时仍会遮挡后景，但不投影。引擎不再从图号、锚点或颜色猜测墙饰、泥沼和花树。人物和 `family=events` 的动态物件按当前帧的轮廓确定落脚点。

| 可选字段 | 用途和单位 |
| --- | --- |
| `gloss` | 地板或铺装的反光系数 0–255。省略或填 0 表示哑光。环境与人物倒影共用该系数。 |
| `size`、`sole` | 静态图的二倍采样宽高和最下方有效行。从高清画布左上角起算，原点为零。尺寸必须等于 `[width,height]*2/scale`。 |
| `contact` | 墙和宽物件每列一个落地行，透明列为 −1。大地图地标排除绘制在图内的地皮。没有逐列数据的树木等用 `sole` 估算落脚点。 |
| `face` | 直墙的起始列和投影高度，连续 36 个采样列覆盖 18 个逻辑像素。左右两端的接地行决定正负斜率，屋檐不重复投影。 |
| `pane` | `panes.webp` 的左、上、宽、高，二倍采样，与 `size` 对齐。RGB 同值，0 为不透光，255 为最大透光。只在最终可见的纸窗上着色，水面和地面倒影复用同一遮罩。 |
| `opening` | 0–255。按实际镂空面积和纸面透光量折算入射天光。省略或填 0 时不透光。纸窗还需要 `pane`，铁栅的透明孔直接露出后方景物。 |
| `mount` | 空对象 `{}` 标记第二建筑层的墙饰。只在同格第一层为已登记墙体时生效，沿用墙面受光，不向地面投影。位置和高度始终由地图和原图锚点决定。 |
| `petals` | 场景花树飘粉色花瓣，`family=autumn` 的秋树飘橙红叶片。 |

更换高清画面或修改朝向后，逐图核对接地线、窗纸遮罩和开口面积，只更新受影响的标注和图集区域。原图留给挂画的实墙应保留完整墙面，避免在墙上补画窗洞后再挪动挂画。战斗角色的双脚锚点另见编号包的 `feet`。

## 房间与洞穴

可选的 `interiors.json` 含 `version=1`、`scene` 数组，可加 `battle` 数组和布尔值 `basalt`。每行含 `id`、`finish`，须唯一且匹配对应单一材质。窗户另需 `slope`。

| 材质 | `finish` | 约束 |
| --- | --- | --- |
| `floor` | `stone`、`wood`、`carpet`、`hearth` | 石木可反射，织物哑光。 |
| `wall` | `paper`、`grille` | `slope` 为 +1、−1 分别向地图 +i、+j 看，画面横轴为 j−i。 |
| `cave` | `ochre`、`slate`、`ochreFace`、`slateFace` | 前两项为地面，后两项为岩壁。洞口需有天然岩壁。封闭边界不延伸地板，投光前遮住顶盖和前景。 |

窗的正面朝镜头。`slope` 只描述朝向，哪边是室内取决于相连的地板和隔墙。背面是房间时，窗纸向正面透出暖光，内隔扇较暗。背面是室外时，天光可以照进正面的房间。紧贴实墙、空区或地图边界的窗不透光。镂空格栅本身不发光。

`interiors.json` 顶层可加 `roomLighting`，各项均为 0–255 的整数，省略的项沿用原有亮度。`stone`、`wood`、`carpet` 分别设定石地、木地和地毯的室内底光。同一房间取实际地面和灯具提供的最强底光。`partition` 控制内隔扇透出的暖光，0 为全挡，255 为全透。外窗和入室天光不受这一项影响。

`hearth` 同时用于地毯和火床。只有被板岩和空区围住、且与板岩相接的地面才可能是火床。天然洞穴的天光取决于岩壁和开阔地的位置，封闭地室靠灯具照明，火床附近由火光照亮。

需提供 512 × 512 可平铺 RGB 纹理 `embers.webp`、`slate.webp`、`ochre.webp`、`crag.webp`。启用 `basalt` 另需 512 × 208 的 `basalt.webp`，四段水平循环，暖色底行朝热源。

## 纹理与通道

基础纹理 512 × 512，双向平铺，锚定镜头平移前的地图投影坐标。

| 文件 | 内容 |
| --- | --- |
| `meadow.webp`、`dunes.webp`、`powder.webp`、`waves.webp` | 手绘草地、沙地、积雪和水面颜色 |
| `ridges.webp`、`frost.webp` | 沙纹与雪面纹理 |
| `canopy.webp`、`cloud.webp`、`mist.webp` | 单色树影、云层和流雾 |
| `glints.webp`、`foam.webp`、`puddles.webp` | 单色高光、浪花和湿地 |

可选 `relief` 指向 `relief.webp` 的二倍采样矩形。通道范围 0–255，不改变透明度、碰撞或绘制顺序。

| 通道 | 作用 |
| --- | --- |
| 红 | 树冠、山脊或屋檐对定向月光的响应 |
| 绿 | 将地标自带的草、沙、雪边缘融入真实地面 |
| 蓝 | 标出地标内部的水域，例如绿洲 |

`dune` 生成低矮背光阴影，`iceBank` 标记混合图中的冰岸岩石，`flat` 跳过直立投影，`bridge` 只向水面投影。

## 可选美术

### 装饰图集

`accents.webp` 是 4 × 4 的透明图集，每格 128 × 128。前 3 行分别为灯笼、荷花素材和草地植物。第 4 行含另外两种草地植物、沙地及雪地细节。按稳定的投影坐标散布，裁剪到对应材质。第一行只用于固定装饰。竹墙上的 `lantern` 挂点可直接使用，独立架子上的挂点仅在草地或室外铺装上安装灯具。

### 池岸

`rims.webp` 为 8 × 6 的透明图集，每格 144 × 72，密度为 4 时锚点为 (17, 16)。对水平的 `pond` 图片，检查相邻格是否为同高度的单一草地材质。

| 邻格方向 | 位值 |
| --- | --- |
| −X、+X、−Y、+Y | 1、2、4、8 |
| (−X,−Y)、(−X,+Y)、(+X,−Y)、(+X,+Y) | 16、32、64、128 |

只有相邻两条直边都符合条件时才计入对角。用合成的编码查 `rims`，获得按行排列的单元编号。编码零表示透明的池塘内部。256 种邻域组合归并为 47 种情况。先在水侧绘制石岸，再放置物件。

### 黑龙潭

`family=marshGround` 标记泥沼。暗道与深泥共享泥色、浮萍与水光，避免提前露出路线。SMP 494 和 495 使用相似的踏石，前者石缝间是水，后者是泥沼。石面与缝隙的分界由 `mask` 指定。

### 荷花

`lotus.webp` 含 7 × 7 个四倍密度变体，每格为 160 × 112。使用 `lotusPivot`，列取 X 除以 7 的余数，行取 Y 除以 7 的余数。只处理平坦池塘上第 1 层的 `aquatic` 图。苍龙对应 SMP 179 上的 SMP 1177。事件和抬高的物件保持原样。

## 局部光源

普通光源位置为锚点坐标加 `lightX` 和 `lightY`。`radius` 用逻辑像素表示。可选的 `power` 为 0 至 255，默认 255。成排烛架应降低强度。实心前景墙会阻挡独立火焰的漫射光，`sconce` 壁灯则可跨相邻墙片照明。光源应绑定到当前事件帧。

`lantern` 从 1 开始索引 `accents.webp` 的第一行。灯光和图片都随细节开关变化。`window` 仅标记开口，朝向由 `interiors.json` 的 `slope` 指定。

`settlement` 图片的 `lights` 为相对同一图片锚点的 `[dx, dy]` 逻辑像素偏移列表。导出器用已登记的替换图透明度检查灯位。即使原记录 CRC 不变，更换高清画稿后也应重新核对灯位并生成起伏图。引擎只在天黑后启用这些灯位。

## 苍龙调试选项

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

默认开启昼夜循环和自动天气。大地图按镜头周围的地形取样，进入场景后按当地地形调整天气，战斗优先继承所在场景的天气。`--at-ms` 可固定画面时间，不消耗游戏随机数。

## 捕获与验证

每次捕获使用新目录。用相同分辨率和机位比较 `sceneView.depthCrc` 或 `battleView.depthCrc`。基准图加 `--no-biomes`，去掉环境参数。

默认 `--capture-renderer auto` 在隐藏窗口中使用桌面渲染器，缺少图形驱动或某帧需要软件绘制时自动用 CPU。测 GPU 时指定 `--capture-renderer gpu`，任何一帧不能加速都会报错。用 `--capture-renderer cpu` 可在无显示设备的环境中运行，也适合逐像素回归。不同后端的纹理采样和混色可能略有差异。

```powershell
./build/Release/kys_cli.exe --mod game-data --save-dir tmp/isolated-saves --run examples/village.jsonl --capture tmp/huashan --steps 3 --scene-views=57 --scene-at 14,36 --size 1280x720 --light night --weather clear --at-ms 2200
./build/Release/kys_cli.exe --mod game-data --save-dir tmp/isolated-saves --run examples/village.jsonl --capture tmp/pond-rain --steps 14 --size 1600x900 --light night --weather rain --at-ms 2300 --ambient-frames 125 --interval-ms 40
./build/Release/kys_cli.exe --mod game-data --save-dir tmp/isolated-saves --run examples/village.jsonl --capture tmp/scene-tour --steps 3 --size 960x540 --scene-views
./build/Release/kys_cli.exe --mod game-data --save-dir tmp/isolated-saves --run examples/village.jsonl --capture tmp/interiors --steps 3 --scene-views=1,14,16,65,72 --battle-views=28 --at-ms 2100
./build/Release/kys_cli.exe --mod game-data --save-dir tmp/isolated-saves --run examples/world.jsonl --capture tmp/timings --capture-renderer gpu --steps 33,50 --world-view standard --size 1280x720 --light night --weather clear --at-ms 2200 --benchmark-frames 96
```

- `--ambient-frames` 含首帧，最多 600 帧，默认间隔 80 ms。固定游戏状态，表现时间写入 `frames.jsonl`。
- `--scene-views`、`--battle-views` 遍历只读机位，可加 `=ID,ID`。编号从零开始，战场用布局号，如战斗 151 对应 28。`--scene-at X,Y` 指定场景机位，两轴均为 0–63。
- `--benchmark-route` 单独运行，沿途复用缓存并逐步记录 `drawMs`。`--benchmark-frames N` 用 1–600 帧分别测缓存命中和强制重建，在 `timings.jsonl` 记录中位数和 P95。耗时包括绘制和 GPU 读回，排除编码与写盘。
- `frames.jsonl` 和 `timings.jsonl` 的 `renderer` 记录实际后端，如 `direct3d11` 或 `cpu`。同一组计时混用后端时标为 `mixed`。硬件加速时，原版和关闭环境的高清地图由 GPU 拼合。开启环境后，CPU 准备地形、材质和光照缓存，GPU 合成地形与动态效果。两种方式都保留逐像素遮挡。
- 计时模式下，`render` 单独记录 SDL 驱动、是否硬件加速、实际合成路径和回退原因。桌面运行时设置 `KYS_RENDER_STATS=1` 也可逐帧查看。`cpuRasterMs` 是 CPU 像素处理的耗时，含本帧收到的后台烘焙结果，可能和前台重叠。`uploadBytes` 按实际提交的 RGBA 像素计数，截屏读回另计。成组数据取每帧平均值。
- `python -B -m tools.hd review-biomes output/biomes output/environment` 生成对照图集。可加 `--movies`（需 FFmpeg 和 libx264）。
