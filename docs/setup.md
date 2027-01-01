# 配置与测试

[桌面版构建](../README.md#在本地运行)可省略 `-GameData`，只编译无界面版用 `./build.ps1 -Headless`。

执行 `./bootstrap.ps1` 或 `git submodule update --init --recursive` 获取仓库指定的 [kys-map-effects](https://github.com/fyt000/kys-map-effects)。无界面版只用地图几何头文件。桌面、Android 和网页的图形版均链接 `kys::map_effects`。库的独立构建、错误代码和最小接入样例见[共享库说明](https://github.com/fyt000/kys-map-effects#readme)。

## C++ 格式

仓库根目录的 [`_clang-format`](../_clang-format) 基于 WebKit，使用四个空格缩进，行宽为 120 列。函数、类、结构体和枚举的定义之间保留一个空行，连续声明可以紧邻。保留原有大括号、分号和头文件顺序。

在 PowerShell 7 中运行 [`format.ps1`](../format.ps1)，优先使用 `PATH` 中的 clang-format，Windows 下也可自动找到 Visual Studio 随附的版本。仓库全量格式化使用 clang-format 22.1.3。

```powershell
./format.ps1 -Check src/kys_presenter.cpp src/kys_presenter.h
./format.ps1 src/kys_presenter.cpp src/kys_presenter.h
./format.ps1 -Check -All
./format.ps1 -All
```

`-Check` 只检查，格式不符时返回非零退出码。省略它会改写指定文件。`-All` 只处理 Git 跟踪的 C++ 源文件和头文件，包括测试、示例和美术工具。尚未加入 Git 的文件可直接指定路径。

## 游戏数据

`./bootstrap.ps1 -GameData <原版目录>` 复制 DOS 1.2 资源并应用[剧情修复](苍龙逐日.md#钓鱼岛与其他剧情修复)。源目录需含 `kysmod.ini`、资源目录和 `save/` 下的 `ranger.idx`、`ranger.grp`、`allsin.grp`、`alldef.grp`。

默认写入 `game-data/`。用 `-ContentDir` 指定其他新目录。已有副本可直接设置 `KYS_GAME`，供测试、美术工具和网页构建使用。

```powershell
$env:KYS_GAME = (Resolve-Path (Read-Host '游戏副本目录')).Path
./build/Release/kys-dragon.exe --mod $env:KYS_GAME
```

## Windows 高清包

运行 `./build.ps1` 并准备一份已解压[编号美术包](artwork/README.md#构建和导出)的游戏副本。设置 `VCPKG_ROOT` 后，在仓库根目录执行以下命令。目标 ZIP 需使用新文件名。

```powershell
python -B web/package_windows.py output/game-dragon output/KYS-Dragon-Windows-x64.zip
```

发布包包含 `KYS-Dragon/` 目录、桌面程序及其 DLL、许可证、游戏数据和四个初始文件。玩家包与网页和 Android 共用 WebP Q80 编码，环境数据图和遮挡图保持无损。需要原始画质时请用独立的 `KYS-Dragon-HD.zip`。打包前的原件快照保存在 `$HOME/.kys-dragon/windows-sources/`。完整原版图库请留在开发副本。

## Android 构建

在 Windows 上完成上述初始化，设置 `VCPKG_ROOT`、`JAVA_HOME`（JDK 17）和 `ANDROID_HOME`。Android SDK 需安装平台 35、Build Tools 34.0.0、NDK 30.0.14904198 和 CMake 4.1.2。安装到设备还需 Platform Tools。在仓库根目录运行：

```powershell
python -m pip install -r web/requirements.txt
./android/build.ps1
& "$env:ANDROID_HOME/platform-tools/adb.exe" install -r output/KYS-Dragon-arm64-local.apk
```

可用 `-Sdk D:\Android` 指定 SDK，`-GameData output/game-dragon` 指定已初始化的游戏副本。默认读取 `KYS_GAME` 或仓库的 `game-data/`，构建高清版，需要[高清包](artwork/README.md)的 `resource/pack.json`，也兼容旧版 `hd/pack.json`。Android 与 Windows、网页共用下文的 WebP Q80 和 KHD1 打包逻辑，移除有高清替代图的原版像素，保留没有匹配替代图的在用图号。可用 `-Fighters` 和 `-Vfx` 指定额外的高清战斗包，私有原件快照保存在 `$HOME/.kys-dragon/android-sources/`。加 `-DebugBuild` 可生成调试版。脚本通过 vcpkg 安装 ARM64 依赖，SDL 的 Java 和原生库必须使用同一版本。

本地安装包使用当前用户的 Android 调试证书，包名为 `com.kysgame.dragon`，仅支持 `arm64-v8a`。首次启动或资源包变更时会解压到应用私有目录。打包只读取 `save/` 下的四个初始数据文件。使用同一证书覆盖安装可保留手机存档和设置，卸载会删除它们。安装包含游戏资源，请留在本地。

## 触控操作

Android 和触屏网页共用以下操作。手机建议横屏。以鼠标为主的触屏电脑打开网页时保留桌面布局，首次用手指触碰游戏画面时才显示虚拟按键。

- 轻点右下角的 **＋** 收起或显示按键。长按 **＋** 调整大小、左右内距、底部高度和不透明度，或启用浮动摇杆。设置保存在本机应用或当前网站中，和游戏存档分开。
- 左下方向盘支持点按、按住行走和滑动转向，滑回圆心停止。探索和战斗选格时，按正上方或沿地砖朝右上方按都对应上键。菜单中的方向盘保持正向。**A** 确认或交互，**B** 取消或打开菜单。A、B 在松手时生效，系统中断触摸时不会误触。Android 系统返回键也可取消。闲置按键会变淡。
- 探索时，点地面自动寻路，点有交互事件的人物可走近交谈。启用浮动摇杆后，在游戏画面左半边拖动即可行走，松手停止。进入菜单时方向键会重新出现。大地图支持双指缩放。
- 在长列表、网格菜单和物品栏中上下滑动可滚动，轻点选取。对话、过场和输入姓名时按键自动隐藏。轻点画面翻页，按住画面连续推进对话。输入姓名时使用系统输入法。
- 战斗指令菜单中点场上的人物可查看状态。选目标时，轻点一格预览，再点同一格或按 **A** 确认，按 **B** 取消。按住约半秒再松手可查看人物或地形，轻点关闭详情。鼠标仍为单击确认。

Android 按键通过 SDLActivity 的 `onNativeKeyDown` 和 `onNativeKeyUp` 传入。网页的 [touch-controls.js](../web/touch-controls.js) 通过画布的键盘事件进入 SDL，打包时内联到启动页。两端都由 SDL 更新按住状态。游戏画面内的手势和各界面的按键显隐由 [kys_touch.cpp](../src/kys_touch.cpp) 统一处理。禁用 SDL 的触摸转鼠标事件，避免一次点按触发两次操作。

## 网页构建

初始化后设置 [`EMSDK`](https://emscripten.org/docs/getting_started/downloads.html) 和 `VCPKG_ROOT`。默认需要[高清包](artwork/README.md)的 `resource/pack.json`，也兼容旧版 `hd/pack.json`。可传 `-GameData output/game-dragon`，与桌面和 Android 共用同一份游戏副本。

```powershell
python -m pip install -r web/requirements.txt
./web/build.ps1
python -B web/serve.py
```

仅有原版数据或希望保留原版角色、地图和特效图库时加 `-AllowClassicFallback`。只更新资源用 `-PackageOnly`，首次升级到 KHD1 需完整构建一次。输出目录为 `web/dist/`。多线程依赖[跨源隔离响应头](../web/_headers)和共享内存，条件不足时自动使用单线程。

### 网页开发与发布

首次使用分组环境包时先运行一次完整构建，同时更新引擎、清单和离线 ZIP。开发版单独输出到 `web/dist-dev/`，使用 `-Os` 编译、`-O1` 链接和一级 gzip，不覆盖发布版 ZIP。已装 ccache 且未指定 `EM_COMPILER_WRAPPER` 时自动复用编译缓存。

```powershell
./web/build.ps1 -Development
./web/build.ps1 -Development -CodeOnly
python -B web/serve.py --development
```

仅修改代码时可在对应构建加 `-CodeOnly`，复用已有依赖和资源，重新生成启动页及校验值。改动依赖、游戏内容或需要新增中文字形时请完整构建。

同时发布整个站点，保留查询参数参与缓存键。入口页和服务工作线程每次重验证，`dragon-version.json` 禁止缓存。页面按各文件独立的 SHA-256 请求脚本、Wasm 和清单。发现旧页面或启动校验失败时，联网状态下自动重试一次。已安装的离线版本保留到玩家完成新版安装。配置 CSP 时脚本和工作线程需要允许 `blob:`，并保留原有的内联脚本和 WebAssembly 权限。

默认直接请求 `.wasm.gz`，应用自行解压。请将 `.wasm.gz` 和 `.pack.gz` 当作普通二进制文件返回，不给这些 URL 添加 `Content-Encoding: gzip`。HTML、JS 和 JSON 生成了预压缩副本。服务器可按 `Accept-Encoding` 协商，使用原始 MIME 类型、对应的 `Content-Encoding` 和 `Vary: Accept-Encoding`。静态托管也可启用平台自带的文本压缩。

支持预压缩协商的服务器可使用 `./web/build.ps1 -Brotli`，之后的增量构建也要带上这个参数。此模式请求 `.wasm`，由服务器优先返回对应的 `.br`，回退到 gzip 或原始字节。两种模式都可用本地服务器验证。上线前检查实际响应头，避免直接把压缩副本当原文件返回。

将 `web/dist/` 直接作为静态站点目录上传。每次成功打包会移除已不在清单中的旧资源包和旧服务工作线程。已打开的旧页面若请求了已下线的资源，游戏会提示玩家重新加载。可选资源缺失时可先关闭提示并存档，必需资源缺失时游戏会停止等待重新加载。

### 按需加载

标题页不读取环境材质。选择新游戏后可在创建角色期间预读地图，取消时丢弃未开始的预测请求。读档进入地图时按需打开材质。可见界面和确定需要的资源优先，前台打开文件会立即发起或接管已有请求。后台队列根据设备内存、连接提示和实测下载速率选择 1、3 或 6 个并发请求，在途压缩数据预算分别为 2、6 或 12 MiB。超出预算的单个包可独占队列。省流量模式、极慢连接或页面隐藏时不启动预测请求，必需文件仍可正常读取。

### 玩家包美术与原件

使用新版图包时，三个平台共用编号、偏移、动作表和 JSON。网页按需解压到相同的虚拟目录。相同内容的帧可以在同一下载包内共用字节，各自保留图号。哈希用于下载缓存、完整性校验和私有快照。供模组作者使用的原始画质图包由 `tools.hd export` 生成。

Windows、网页和 Android 将 PNG 与无损彩色图转为 WebP Q80，保留透明度。已有的有损 WebP 直接复用。环境材质、光照、高度和遮挡图均使用无损 WebP，保留透明像素内的通道值。本地输入文件保持原样。

三个平台按图库和图号匹配地图地块。旧版图库和需要原图标识的资源仍核对 CRC32。通过尺寸和偏移检查后，用 12 字节的 KHD1 记录替换已匹配的原版像素，保留索引顺序。编号战斗组从 `anchors.json` 读取动作和定位点，打包时生成兼容 KYS-CPP 的 `index.ka` 和 `fightframe.txt`。四向图、尺寸和表格全部通过检查后，发布包省去对应的原版战斗 GRP 和 IDX。场景与战场共用 `smap`。角色表中所有头像均有四向站姿时，玩家包直接读取 `resource/fight/stances/`，省去 `wdx` 和 `wmp`。缺少的招式列在 `resource/fight/MISSING.md`。已精简的发布包无法用于完整的原版画面对照。

大地图按高清图的逻辑尺寸和锚点计算建筑绘制顺序。打包时会核对原图的尺寸和锚点，在高清索引中保留缩略地图的色号和建筑覆盖的地格。若模组改变了裁切或锚点，则保留对应的原版记录。地图中不绘制的 1×1 占位图通常留空，参与大地图深度排序的占位图保留锚点和空行。

苍龙 DOS 1.2 的 WMP 另有 11 组空闲站姿（头像号 30、111、261、301–305、307–309，每组四向）。仅在原图库、战场布局、剧情脚本与核对版本一致时清空这些图号，初始角色表中使用的头像号仍保留。旧存档或自定义数据需要这些站姿时可用 `-AllowClassicFallback`。

桌面和网页均已移除大地图的旧式飘云。网页包不再包含 `resource/cloud.idx` 和 `resource/cloud.grp`。[环境系统](artwork/BIOMES.md)仍读取独立的 `biomes/cloud.png`。关闭环境时也不再叠加旧式飘云。

打包脚本在 `$HOME/.kys-dragon/web-sources/` 保存私有快照，可用 `-SourceArchive <目录>` 指定其他本地路径。打包日志给出 JSON 清单路径。`manifestSha256` 对应本次 `web/dist/assets/manifest.json` 的 SHA-256。`files` 以输入相对路径为键，`source` 为当时的本地路径，`packaged` 为包内路径（省略的文件为 `null`），`original` 指向快照目录下按 SHA-256 去重的原件。查找原件时可按包内路径反查。

```powershell
$snapshot = Get-Item -LiteralPath (Read-Host '快照 JSON 路径')
$index = Get-Content -Raw -LiteralPath $snapshot.FullName | ConvertFrom-Json -AsHashtable
$path = Read-Host '包内路径（例如 resource/fight/fight008/0.webp，不带 /game/）'
$index.files.Values | Where-Object { $_.packaged -eq $path } | ForEach-Object {
    Get-Item -LiteralPath (Join-Path $snapshot.DirectoryName $_.original)
}
```

快照保存打包前的图片、索引及被替换的原版图库。已烘焙的图片可能本来就有损。需要分层原画或动作图集时，仍从本地 KYS-Art 的 `assets/masters` 和[美术构建输入](artwork/README.md)取用。快照含本机路径和原件，须单独备份，不入库、不部署。

### 离线资源

网页构建同时生成 `output/KYS-Dragon-assets.zip`。在 HTTPS 或 localhost 上打开 `/?local`（本地示例为 `http://127.0.0.1:8765/?local`），点击「直接使用本地 ZIP」并选择配套原包，即可在启动前切换到本机资源。浏览器按需读取并校验各资源包，无需解压或完整复制。网页和游戏程序仍从站点加载。普通链接直接联网启动，游戏中也可通过右上角「资源管理」切换。

直接读取只对当前页面有效。需要长期离线使用时，选择「从本地 ZIP 安装到缓存」。两种方式都保留独立存档。头像和物品图标加载时显示转圈，菜单仍可操作。场景和地图绘制仍等待所需资源就绪。

安装 Playwright 和 Chromium 后，可在本地服务运行时执行 `node web/check-touch.cjs`，端口号作为可选参数传入。脚本使用临时浏览器配置，验证单线程和多线程触控、设置持久化、取消按压、姓名输入、剧情按键显隐和桌面默认布局。

## 发版试玩

桌面版构建完成后，在仓库根目录运行以下命令。脚本用原版 DOS 1.2 成长规则从头开局，集齐十四部天书，打完武道大会和钓鱼岛四战，检查结局与制作人员名单。全程通过 CLI 操作角色，不开调试模式。每次运行都在 `output/` 下新建目录，导出三组各十个手动档。`--launch` 打开结局组，省略时只生成存档。

```powershell
python -B -m tools.playthrough --launch
```

可用 `--output output/release-checks` 指定新目录。每组有独立的 `save/` 和操作表 `checks.txt`。Windows 下双击该组的 `play.cmd`，选「載入進度」。自动档也只写入这一组。

`play.cmd` 和 `--launch` 沿用桌面版的高清资源自动加载，保留游戏目录中的地图、头像、战斗角色和环境包。如果完整包缺少 EFT 且没有 `vfx/pack.json`，生成启动命令时会查找 `KYS_VFX` 指定的特效包。使用仓库的 `game-data/` 且未设置该变量时，也会查找 `output/vfx/`。脚本在开局时核对战斗与成长规则，要求 `dragon_dos12` 和 `growth_mode=original`。

| 目录 | 快速检查 |
| --- | --- |
| 根目录 | 前九本书的剧情、物品和战斗，详见下表。 |
| `books/` | 进度二可选是否抢书，五可选是否与慕容复合作，八可选是否相信令狐冲，十挑战岳不群取最后一本书。脚本依次选否、是、否。 |
| `ending/` | 一带齐十四书见南贤，二开武道大会，三和四分别放第一本和最后一本，五持杖离队，六自由组队，七至十分别在钓鱼岛四战之前。 |

最快看结局可载入 `ending/` 的进度十。按 Enter 选择战斗，选「全員參戰」后取消杨过，再选「開始戰鬥」。第一回合选「自動」，保持全攻并确认。六人全部参战的路线需要手动走位，脚本会将该战单独导出为 `ending/finish.jsonl`。

原版位置记录仍占 24 字节。场景存档借用末尾的 `shipFace` 保存场景朝向，大地图存档继续保存船朝向。读档时朝向只接受 0 至 3，其他值归零。老场景档中该字段若为 1 至 3，也会按对应方向显示。

| 进度 | 地点 | 载入后操作与预期 |
| --- | --- | --- |
| 一 | 金蛇山洞 | 按 Enter，带温青青迎战何红药。 |
| 二 | 高昌迷宫 | 按 Enter，石门开启，可取《白马啸西风》。 |
| 三 | 死囚牢 | 按 Enter，选齐四人救文泰来。 |
| 四 | 苗人凤居 | 按 Enter，答应单挑，胜后得《飞狐外传》。 |
| 五 | 闯王宝藏 | 对门使用闯王军刀，门开后军刀仍在。 |
| 六 | 天宁寺外 | ↑ 进入，选六人出战，检查站位和选取。 |
| 七 | 金龙帮 | ↑ 触发三连战，前两场单挑，第三场选队员。 |
| 八 | 华山后山 | ← 迎战玉真子，胜后胡青牛救温青青，取得《碧血剑》。 |
| 九 | 侠客岛 | 按 Enter，得《侠客行》和太玄经，石破天学会太玄神功。 |
| 十 | 光明顶 | 对谢逊用银两应无扣款，再用一颗头颅，扣一件并发《倚天屠龙记》。 |

以下命令使用已有的测试目录。第一条经 SDL 菜单逐档载入，第二条启动桌面版，第三条单独重跑决战。游戏资源和初始记录仍从 `--mod` 读取。

```powershell
./build/Release/kys_ui_tests.exe --playthrough game-data output/release-checks/ending/save
./build/Release/kys-dragon.exe --mod game-data --save-dir output/release-checks/ending/save --seed 9173
./build/Release/kys_cli.exe --mod game-data --save-dir output/release-checks/ending/save --seed 9173 --run output/release-checks/ending/finish.jsonl
```

`kys_cli`、`kys_mcp`、桌面版均支持 `--seed 0` 至 `--seed 4294967295`。指定后覆盖 `new_game` 的 seed，每次开局和读档都重置为该值，事件时钟从零开始，每读取一次加一。相同数据、规则、起点和操作可复现结果。读档不会接续保存前的随机数序列。未指定时保留原有行为，`--verify` 使用日志内的采样，不能同时指定 `--seed`。

重跑 `commands.jsonl` 时用单独的 `--save-dir`，命令会写入进度一至十和临时的自动档。试玩脚本只导出进度一至十。改动剧情、战斗或成长规则后，若路线中断，可在命令日志末尾查找触发的操作。

## 测试

### 不需要游戏数据的默认测试

原生单元测试用 Catch2 3 编写，由 CTest 逐例发现和运行。`./build.ps1` 会启用 vcpkg 清单的 `tests` 功能。默认配置不读取本机的游戏副本，不复制或修复剧情数据。存读档测试在临时目录中生成最小的 DOS 记录。Python 工具测试用 `unittest`，网页测试用 `node:test`。

```powershell
./build.ps1
ctest --test-dir build/Release --output-on-failure
python -m pip install -r tools/hd/requirements.txt -r web/requirements.txt
python -B -m unittest discover -s tests
node --test web/asset-store.test.cjs web/runtime.test.cjs web/save-backup.test.cjs web/launcher.test.cjs
```

仅测后端可用 `./build.ps1 -Headless` 和 `ctest --test-dir build/Release-headless --output-on-failure`。也可直接使用 Catch2 的标签筛选，例如 `./build/Release/kys_gameplay_tests.exe '[save],[travel]'`。硬件加速对照需[单独选择渲染器](artwork/COMBAT.md)，不随普通测试运行。

### 本地集成测试

先按上文准备游戏副本。原生集成测试直接读取该副本，用独立目录存档。剧情用例要求已完成[初始化时的剧情修复](苍龙逐日.md#安装与验证)。测试不会代为安装修复。省略 `KYS_GAME` 时默认读取仓库的 `game-data/`。

```powershell
./build.ps1 -IntegrationTests
ctest --test-dir build/Release -L integration --output-on-failure
python -B -m unittest discover -s tests -p 'integration_*.py' -v
```

`-IntegrationTests` 对应 CMake 的 `KYS_INTEGRATION_TESTS=ON`。此配置下用 `-L unit` 只跑原生单元测试，省略标签会跑两组。再次运行 `./build.ps1` 即恢复默认配置。修复工具的备份、回滚等维护检查[单独运行](苍龙逐日.md#安装与验证)。

构建桌面版和网页高清包后，可运行 `python -B -m unittest discover -s tests -p integration_replay.py -k packaged_world -v`。测试从 `web/dist` 提取资源，用同一套 WebP 图片对比压缩前后的大地图，检查五个地点在开启和关闭环境系统时的画面。

缺少程序或资源时，相关测试会跳过。`KYS_BIN` 指定程序目录，`KYS_BIOMES`、`KYS_FIGHTERS`、`KYS_VFX` 分别指定环境、角色和招式特效包。
