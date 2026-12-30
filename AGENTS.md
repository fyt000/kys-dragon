# KYS Dragon

- 在仓库根目录用 PowerShell 7 执行命令，见[配置与测试](docs/setup.md)。
- 隔离测试存档。游戏数据、美术源文件、资源包和存档不入库。
- 改动原生代码后运行 `./build.ps1` 和 `ctest --test-dir build/Release --output-on-failure`，注明跳过的测试及缺失的依赖或资源。
