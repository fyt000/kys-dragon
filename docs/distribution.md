# 许可与分发

[MIT 许可证](../LICENSE)仅适用于 fyt000 的原创代码。引入的 [scarsty/kys-pascal](https://github.com/scarsty/kys-pascal) 引擎代码未注明许可证。

游戏数据与美术资源需自备。[上游声明](https://github.com/scarsty/kys-pascal#readme)禁止使用原始素材牟利。网页构建产物和离线资源包均含游戏数据。

## 第三方组件

- [kys-map-effects](https://github.com/fyt000/kys-map-effects) · [MIT](https://github.com/fyt000/kys-map-effects/blob/main/LICENSE)
- [mlcc](https://github.com/scarsty/mlcc) · [BSD 三条款](licenses/mlcc.txt)
- [移植自 vcpkg 的构建脚本](../web/ports) · [MIT](licenses/vcpkg.txt)
- [FluidSynth](../web/ports/fluidsynth/vcpkg.json) · LGPL-2.1-or-later

依赖清单见[桌面版](../src/vcpkg.json)、[Android 版](../android/vcpkg.json)和[网页版](../web/vcpkg.json)。各库的许可声明见 vcpkg 安装目录下的 `share/<package>/copyright`。
