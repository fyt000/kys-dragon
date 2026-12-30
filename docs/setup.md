# 配置与测试

[桌面版构建](../README.md#在本地运行)可省略 `-GameData`，只编译无界面版用 `./build.ps1 -Headless`。

## 游戏数据

`./bootstrap.ps1 -GameData <原版目录>` 复制 DOS 1.2 资源并应用[剧情修复](苍龙逐日.md#钓鱼岛与其他剧情修复)。源目录需含 `kysmod.ini`、资源目录和 `save/` 下的 `ranger.idx`、`ranger.grp`、`allsin.grp`、`alldef.grp`。

默认写入 `game-data/`。用 `-ContentDir` 指定其他新目录。已有副本可直接设置 `KYS_GAME`，供测试、美术工具和网页构建使用。

```powershell
$env:KYS_GAME = (Resolve-Path (Read-Host '游戏副本目录')).Path
./build/Release/kys-dragon.exe --mod $env:KYS_GAME
```

## Android 构建

在 Windows 上完成上述初始化，设置 `VCPKG_ROOT`、`JAVA_HOME`（JDK 17）和 `ANDROID_HOME`。Android SDK 需安装平台 35、Build Tools 34.0.0、NDK 30.0.14904198 和 CMake 4.1.2。安装到设备还需 Platform Tools。在仓库根目录运行：

```powershell
python -m pip install -r web/requirements.txt
./android/build.ps1
& "$env:ANDROID_HOME/platform-tools/adb.exe" install -r output/KYS-Dragon-arm64-local.apk
```

可用 `-Sdk D:\Android` 指定 SDK，`-GameData` 指定已初始化的游戏副本。默认读取 `KYS_GAME` 或仓库的 `game-data/`，构建高清版，需要[高清包](artwork/README.md)的 `hd/pack.json`。Android 与网页共用下文的 WebP Q80 和 KHD1 打包逻辑，移除有高清替代图的原版像素，保留没有匹配替代图的在用图号。可用 `-Fighters` 和 `-Vfx` 指定额外的高清战斗包，私有原件快照保存在 `$HOME/.kys-dragon/android-sources/`。加 `-DebugBuild` 可生成调试版。脚本通过 vcpkg 安装 ARM64 依赖，SDL 的 Java 和原生库必须使用同一版本。

本地安装包使用当前用户的 Android 调试证书，包名为 `com.kysgame.dragon`，仅支持 `arm64-v8a`。首次启动或资源包变更时会解压到应用私有目录。打包只读取 `save/` 下的四个初始数据文件。使用同一证书覆盖安装可保留手机存档和设置，卸载会删除它们。安装包含游戏资源，请留在本地。

## 触控操作

Android 和触屏网页共用以下操作。手机建议横屏。以鼠标为主的触屏电脑打开网页时保留桌面布局，首次用手指触碰游戏画面时才显示虚拟按键。

- 轻点右下角的 **＋** 收起或显示按键。长按 **＋** 调整大小、左右内距、底部高度和不透明度，或启用浮动摇杆。设置保存在本机应用或当前网站中，和游戏存档分开。
- 左下方向键支持点按、按住行走和滑动转向。**A** 确认或交互，**B** 取消或打开菜单。A、B 在松手时生效，系统中断触摸时不会误触。Android 系统返回键也可取消。闲置按键会变淡。
- 探索时，点地面自动寻路，点有交互事件的人物可走近交谈。启用浮动摇杆后，在游戏画面左半边拖动即可行走，松手停止。进入菜单时方向键会重新出现。大地图支持双指缩放。
- 在长列表、网格菜单和物品栏中上下滑动可滚动，轻点选取。对话、过场和输入姓名时按键自动隐藏。轻点画面翻页，按住画面连续推进对话。输入姓名时使用系统输入法。
- 战斗指令菜单中点场上的人物可查看状态。选目标时，轻点一格预览，再点同一格或按 **A** 确认，按 **B** 取消。按住约半秒再松手可查看人物或地形，轻点关闭详情。鼠标仍为单击确认。

Android 按键通过 SDLActivity 的 `onNativeKeyDown` 和 `onNativeKeyUp` 传入。网页的 [touch-controls.js](../web/touch-controls.js) 通过画布的键盘事件进入 SDL，打包时内联到启动页。两端都由 SDL 更新按住状态。游戏画面内的手势和各界面的按键显隐由 [kys_touch.cpp](../src/kys_touch.cpp) 统一处理。禁用 SDL 的触摸转鼠标事件，避免一次点按触发两次操作。

## 网页构建

初始化后设置 [`EMSDK`](https://emscripten.org/docs/getting_started/downloads.html) 和 `VCPKG_ROOT`。默认需要[高清包](artwork/README.md)的 `hd/pack.json`。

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

### 网页美术与原件

网页打包时将高清包中的彩色贴图转为 WebP Q80，保留透明度。环境材质和遮挡图按原字节打包。本地输入文件保持原样。图号、原图 CRC32 和高清图尺寸匹配时，用 12 字节的 KHD1 记录替换原版像素，保留索引顺序。没有匹配高清图的在用角色仍使用原版图。已替换的图号在网页端没有低清副本可回退。

大地图按高清图的逻辑尺寸和锚点计算建筑绘制顺序。打包时会核对原图的尺寸和锚点，在高清索引中保留缩略地图的色号和建筑覆盖的地格。若模组改变了裁切或锚点，则保留对应的原版记录。地图中不绘制的 1×1 占位图通常留空，参与大地图深度排序的占位图保留锚点和空行。

苍龙 DOS 1.2 的 WMP 另有 11 组空闲站姿（头像号 30、111、261、301–305、307–309，每组四向）。仅在原图库、战场布局、剧情脚本与核对版本一致时清空这些图号，初始角色表中使用的头像号仍保留。旧存档或自定义数据需要这些站姿时可用 `-AllowClassicFallback`。

桌面和网页均已移除大地图的旧式飘云。网页包不再包含 `resource/cloud.idx` 和 `resource/cloud.grp`。[环境系统](artwork/BIOMES.md)仍读取独立的 `biomes/cloud.png`。关闭环境时也不再叠加旧式飘云。

打包脚本在 `$HOME/.kys-dragon/web-sources/` 保存私有快照，可用 `-SourceArchive <目录>` 指定其他本地路径。打包日志给出 JSON 清单路径。`manifestSha256` 对应本次 `web/dist/assets/manifest.json` 的 SHA-256。`files` 以输入相对路径为键，`source` 为当时的本地路径，`packaged` 为包内路径（省略的文件为 `null`），`original` 指向快照目录下按 SHA-256 去重的原件。查找原件时可按包内路径反查。

```powershell
$snapshot = Get-Item -LiteralPath (Read-Host '快照 JSON 路径')
$index = Get-Content -Raw -LiteralPath $snapshot.FullName | ConvertFrom-Json -AsHashtable
$path = Read-Host '包内路径（例如 fighters/art/fighters/xxx.webp，不带 /game/）'
$index.files.Values | Where-Object { $_.packaged -eq $path } | ForEach-Object {
    Get-Item -LiteralPath (Join-Path $snapshot.DirectoryName $_.original)
}
```

快照保存打包前的图片、索引及被替换的原版图库。已烘焙的图片可能本来就有损。需要分层原画或动作图集时，仍从本地 KYS-Art 的 `assets/masters` 和[美术构建输入](artwork/README.md)取用。快照含本机路径和原件，须单独备份，不入库、不部署。

### 离线资源

网页构建同时生成 `output/KYS-Dragon-assets.zip`。在 HTTPS 或 localhost 上打开 `/?local`（本地示例为 `http://127.0.0.1:8765/?local`），点击「直接使用本地 ZIP」并选择配套原包，即可在启动前切换到本机资源。浏览器按需读取并校验各资源包，无需解压或完整复制。网页和游戏程序仍从站点加载。普通链接直接联网启动，游戏中也可通过右上角「资源管理」切换。

直接读取只对当前页面有效。需要长期离线使用时，选择「从本地 ZIP 安装到缓存」。两种方式都保留独立存档。头像和物品图标加载时显示转圈，菜单仍可操作。场景和地图绘制仍等待所需资源就绪。

安装 Playwright 和 Chromium 后，可在本地服务运行时执行 `node web/check-touch.cjs`，端口号作为可选参数传入。脚本使用临时浏览器配置，验证单线程和多线程触控、设置持久化、取消按压、姓名输入、剧情按键显隐和桌面默认布局。

## 测试

```powershell
ctest --test-dir build/Release --output-on-failure
python -m pip install -r tools/hd/requirements.txt -r web/requirements.txt
python -B -m unittest discover -s tests
node --test web/asset-store.test.cjs web/runtime.test.cjs web/save-backup.test.cjs web/launcher.test.cjs
```

构建桌面版和网页高清包后，可运行 `python -B -m unittest discover -s tests -p test_replay.py -k packaged_world -v`。测试从 `web/dist` 提取资源，用同一套 WebP 图片对比压缩前后的大地图，检查五个地点在开启和关闭环境系统时的画面。

缺少程序或资源时，相关测试会跳过。`KYS_BIN` 指定程序目录，`KYS_BIOMES`、`KYS_FIGHTERS`、`KYS_VFX` 分别指定环境、角色和招式特效包。
