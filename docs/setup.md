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

仅有原版数据时加 `-AllowClassicFallback`，只更新资源用 `-PackageOnly`。输出目录为 `web/dist/`。多线程依赖[跨源隔离响应头](../web/_headers)和共享内存，条件不足时自动使用单线程。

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
