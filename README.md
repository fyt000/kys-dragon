# 苍龙逐日 · KYS Dragon

基于 [scarsty/kys-pascal](https://github.com/scarsty/kys-pascal) 的《苍龙逐日》DOS 1.2 引擎。使用 C++23，支持桌面、[Android](docs/setup.md#android-构建)、网页和无界面运行。

## 在本地运行

Windows 需安装 PowerShell 7、Git、Python 3.11+、CMake、Ninja 和 Visual Studio（C++ x64）。将 `VCPKG_ROOT` 指向 [vcpkg](https://github.com/microsoft/vcpkg)。

```powershell
./bootstrap.ps1 -GameData (Read-Host '原版游戏目录')
./build.ps1
./build/Release/kys-dragon.exe --mod game-data
```

首次运行需自备游戏数据。初始化脚本下载 `mlcc`，初始化 [kys-map-effects](https://github.com/fyt000/kys-map-effects) 子模块，将数据复制到 `game-data/`，跳过玩家存档。已有工作目录更新代码后，运行 `git submodule update --init --recursive` 取得对应版本。[网页构建](docs/setup.md#网页构建)默认使用高清包。

在大地图和场景中，单击鼠标左键可自动寻路，路程相同时优先选择转弯较少的路线。按住左键约 0.16 秒后，角色会朝鼠标方向持续行走。移动鼠标可转向，移到角色脚边可暂停，松开左键即停止。切换地图后需重新按住左键。

「系统 → 设置 → 行走慢启动」默认关闭。轻按方向键会立即走一步，按住至少 100 毫秒后才会迈出第二步，之后按正常速度连续行走。单击寻路和按住鼠标行走从第一步起就按正常速度移动。打开慢启动后，第一步会放慢，镜头同步跟随。设置会自动保存到 `kysmod.ini` 的 `[system]` 下（`WALK_SLOW_START=0` 关闭，`1` 打开）。

Android 和触屏网页支持[触控操作](docs/setup.md#触控操作)。轻点右下角的 **＋** 可收起或显示按键，长按可调整布局、透明度或启用浮动摇杆。点人物可走近交谈，战斗中点一次预览目标，再点同一格确认。

[配置与测试](docs/setup.md) · [规则与修复](docs/苍龙逐日.md) · [攻略数据](docs/dragon-guide.md) · [美术工具](docs/artwork/README.md) · [C++ 规范](docs/cpp-ownership-and-style.md) · [界面协程](docs/cpp-ui-coroutines.md)

fyt000 的原创代码采用 [MIT 许可证](LICENSE)。详见[许可与分发](docs/distribution.md)。
