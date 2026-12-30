# 配置与测试

[桌面版构建](../README.md#在本地运行)可省略 `-GameData`，只编译无界面版用 `./build.ps1 -Headless`。

## 游戏数据

`./bootstrap.ps1 -GameData <原版目录>` 复制 DOS 1.2 资源并应用[剧情修复](苍龙逐日.md#钓鱼岛与其他剧情修复)。源目录需含 `kysmod.ini`、资源目录和 `save/` 下的 `ranger.idx`、`ranger.grp`、`allsin.grp`、`alldef.grp`。

默认写入 `game-data/`。用 `-ContentDir` 指定其他新目录。已有副本可直接设置 `KYS_GAME`，供测试、美术工具和网页构建使用。

```powershell
$env:KYS_GAME = (Resolve-Path (Read-Host '游戏副本目录')).Path
./build/Release/kys-dragon.exe --mod $env:KYS_GAME
```

## 网页构建

初始化后设置 [`EMSDK`](https://emscripten.org/docs/getting_started/downloads.html) 和 `VCPKG_ROOT`。默认需要[高清包](artwork/README.md)的 `hd/pack.json`。

```powershell
python -m pip install -r web/requirements.txt
./web/build.ps1
python -B web/serve.py
```

仅有原版数据或希望保留原版角色、地图和特效图库时加 `-AllowClassicFallback`。只更新资源用 `-PackageOnly`，首次升级到 KHD1 需完整构建一次。输出目录为 `web/dist/`。多线程依赖[跨源隔离响应头](../web/_headers)和共享内存，条件不足时自动使用单线程。

### 网页美术与原件

网页打包时将高清包中的彩色贴图转为 WebP Q80，保留透明度。环境材质和遮挡图按原字节打包。本地输入文件保持原样。图号、原图 CRC32 和高清图尺寸匹配时，用 12 字节的 KHD1 记录替换原版像素，保留索引顺序。没有匹配高清图的在用角色仍使用原版图。已替换的图号在网页端没有低清副本可回退。

高清包将地图中不绘制的 1×1 占位图留空。苍龙 DOS 1.2 的 WMP 另有 11 组空闲站姿（头像号 30、111、261、301–305、307–309，每组四向）。仅在原图库、战场布局、剧情脚本与核对版本一致时清空这些图号，初始角色表中使用的头像号仍保留。旧存档或自定义数据需要这些站姿时可用 `-AllowClassicFallback`。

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

## 测试

```powershell
ctest --test-dir build/Release --output-on-failure
python -m pip install -r tools/hd/requirements.txt -r web/requirements.txt
python -B -m unittest discover -s tests
node --test web/asset-store.test.cjs web/runtime.test.cjs web/save-backup.test.cjs
```

缺少程序或资源时，相关测试会跳过。`KYS_BIN` 指定程序目录，`KYS_BIOMES`、`KYS_FIGHTERS`、`KYS_VFX` 分别指定环境、角色和招式特效包。
