# SDL 界面协程

`UiTask<T>` 是独立版 Asio 的 `asio::awaitable<T>`。每个 `GuiSession` 共用一个 `io_context`，同时只运行一个根任务。菜单、对白和战斗选择用 `co_await` 串联。

```cpp
UiTask<int> shopFlow(GuiSession& ui)
{
    co_await ui.dialogue("要买点什么吗？");
    const auto choice = co_await ui.menu({"购买", "离开"});
    co_return choice; // 取消时为 -1
}
```

完整示例见 [ui_flow.cpp](../src/examples/ui_flow.cpp)。原生图形构建开启 `KYS_BUILD_UI_DEMO=ON`，编译 `kys_ui_demo`，第一个参数传游戏目录。

## SDL 回调

| 回调 | 操作 |
| --- | --- |
| `SDL_AppInit` | 游戏调用 `start(phoneMode)`。嵌入时调用一次 `initialize()`，再用 `startFlow()` 调度 `UiTask<void>`。 |
| `SDL_AppEvent` | `enqueueEvent(*event)` 逐个投递事件，挂起前复制文本。 |
| `SDL_AppIterate` | `iterate()` 分批执行就绪任务。根任务结束返回 `false`，出错时抛出异常。 |
| `SDL_AppQuit` | 销毁会话，先取消根任务并释放绘制守卫，再销毁借用的界面对象。 |

SDL 和界面协程都在主线程运行。网页端 Asio 使用 `ASIO_DISABLE_THREADS`，同步读取仍依赖 Asyncify。并发任务须支持 Asio 取消，父流程返回前等待子任务结束。后台计算结束后切回界面执行器再访问 SDL。

## 输入和绘制

- 最近注册的等待者接收输入。用 `GuiInput::nextAction(bindings, timeout)`，忽略无关事件时不重置超时。零超时只查队列，脚本需要原始键值时用 `releasedKey()`。
- `UiBindings` 控制按下或松开时导航。指针使用事件发生时的逻辑坐标。移动等待保留输入，演出延时丢弃普通输入，两者都响应退出。
- 图层增删自动触发重绘。模型变化后调用 `requestFrame()`，同帧请求合并。按背景、脚本图形、可见图层的顺序绘制。
- `GuiInput::delay` 至少等一帧。`UiLoop::delay(0ms)` 立即返回，跨帧用 `nextFrame()`。云层每 40 ms、水面和环境精灵每 200 ms 更新，菜单打开时照常推进。
- `animate` 和 `present` 接收移动的快照或事件批次。协程只保存临时显示状态，游戏进度由 `Game` 管理。

[协程测试](../src/tests/ui_tests.cpp)和渲染回归测试可离屏运行。

```powershell
ctest --test-dir build/Release -R 'ui_coroutines|rendering_regressions' --output-on-failure
```
