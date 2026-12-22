# 桌面 UI 优化与验收

目标是让 Windows、macOS、Linux X11 和 Wayland 共享控件状态、动画、绘制契约和性能指标。原生窗口按实际能力选择材质和装饰。CPU 和 GPU 都必须能在系统不提供透明材质时正常工作。

## 控件与动效

- 桌面主题使用逻辑像素。以 4 为基础间距，工作台按钮最小高度 24、水平内边距 8、圆角 8、图标 14、图文间距 6。细边框使用 hairline，按设备像素对齐。常规、悬停、按下、禁用四态都要检查明暗两套主题，键盘焦点需单独验证。
- 旧代码继续用 `GetState()`。新代码用 `GetStates().Has(...)` 查询组合。每个样式字段按禁用、错误、加载、按下、焦点、悬停、勾选、选中、只读、默认的顺序取第一个有值的属性。错误边框可以和悬停填充同时出现。
- `SetVisualState` 和 XML 的 `state-error`、`state-loading`、`state-checked`、`state-selected`、`state-readonly` 控制视觉标记。数据和交互仍使用对应控件的属性，例如复选框用 `SetChecked`。视觉只读标记本身不会禁止输入。
- `transition="desktop"` 按下 80 ms、悬停进入 150 ms、勾选 160 ms、释放或焦点变化 180 ms、移出 200 ms。中断时从当前显示值继续。系统要求减少动态效果时直接进入终态。纯绘制属性避免触发布局。
- 每个 UI 线程分别缓存最多 128 个打包图标和 128 个短内联 SVG。内联缓存只接收不超过 2048 字节、能确定自然尺寸且不含 href 或 url( 的图标。普通路径文件读入不走这两个缓存。

## 背景与窗口

创建时使用 `WindowBackdrop::GLASS`、`FrostedGlass()` 或 `window-backdrop="glass"`。在需要透出背景的标题栏和侧栏留透明度，正文保持足够对比度。用以下方式改变已有玻璃窗口的覆盖色。

```cpp
auto options = window->GetGlassOptions();
options.enabled_ = true;
options.tint_ = 0x80202026u;
options.inactive_tint_ = 0xB9202026u;
window->SetGlassOptions(options);
```

关闭开关会绘制不透明底色并保留底层原生材质。设置颜色的 alpha 调整覆盖度，模糊半径由系统管理。普通窗口需要在创建时选择玻璃才能使用此接口。读取 `GetBackdropState()` 时，`provider_` 表示实际安装的后端，`IsFallback()` 表示安装失败，`suppressed_` 表示开关或无障碍策略要求不透明。原生接口返回成功也无法证明桌面最终显示了模糊。

| 平台 | 首选路径和回退 | 本轮验证 |
| --- | --- | --- |
| Windows | DWM 材质，可选动态加载 Win32 Accent，最后使用纯色。Accent 属于未公开接口。高对比度或关闭透明效果时使用实色 | Windows 10 19045 实测 Accent。Windows 11、其他版本及远程桌面仍需原生验证 |
| macOS | 可用时使用 AppKit Liquid Glass，否则使用视觉效果视图。遵循减少透明度设置 | 需在新旧 SDK 和系统上检查编译、失焦和辅助功能切换 |
| X11 | 支持 KDE 模糊属性时请求模糊，否则使用实色 | 需分别在支持和不支持模糊的合成器验证 |
| Wayland | 检测背景效果协议及 KDE 扩展，能力变化时更新材质 | 需验证协议出现、撤销、分数缩放和客户端装饰 |

每个平台分别检查 CPU 和 GPU。移动窗口跨越不同 DPI 的屏幕，反复拖动右下角、双击标题栏最大化与恢复。检查阴影、圆角、边缘黑线、禁用窗口按钮、弹窗以及 WebView 上下层命中。尺寸匹配统计不能代替合成器输出的逐帧目视检查。

## 绘制与性能

`RequestFrameRegion` 接收客户区逻辑坐标，合并请求并向外扩展一个物理像素。完整失效优先。仅复用已成功提交、尺寸与缩放匹配的 CPU 画布。交换的 GPU 缓冲、几何变化和原生曝光保留整帧路径。控件在布局、变换、模糊、弹窗、WebView 和动画依赖不明确时回退整帧。Win32 分层位图还会传递局部提交区域。

工作台的 Frame metrics 只随真实提交采样，面板不创建周期计时器。FPS 排除超过 250 ms 的间隔。绘制占比是本次画布裁剪面积，GPU 缓存是可查询的 Skia 资源缓存。帧耗时截至提交，不包含显示器扫描输出。

在构建产物目录运行以下命令。工作台加入 `--cpu` 可切换软件渲染，Linux 原生基准可在 `--benchmark-native` 后指定 `x11` 或 `wayland`。

```text
ui_gallery --check
ui_gallery --metrics --backdrop glass --smoke
ui_gallery --metrics --backdrop glass --smoke --cpu
ui_gallery --metrics --glass-demo --dark --component Controls
ui_tests
ui_tests --native-window-checks
ui_tests --native-win32-window
ui_tests --native-web-view
ui_tests --native-web-view --cpu
ui_tests --native-web-view layered
ui_tests --native-web-view layered-gpu
ui_chat_demo --renderer cpu --custom-frame --benchmark-native --verify-performance
ui_chat_demo --renderer gpu --custom-frame --benchmark-native --verify-performance
```

Win32 专项与 layered 参数仅用于 Windows。去掉 `--custom-frame` 可测系统标题栏。性能门槛随真实刷新率计算，缩放请求到提交的 P95 上限为两个刷新周期。另将绘制 P95 与 60、120、144 Hz 的 16.67、8.33、6.94 ms 预算对照。高刷预算对照不能替代高刷实机测试。

### Windows 样本

Windows 10，175% 缩放，60 Hz，初始客户区 1715 × 1173，两个列表各 5 万行。以下均为毫秒，每组 80 次连续缩放。最大化是一次采样。

| 窗口 | 渲染 | 尺寸匹配 | 缩放绘制 P95 | 请求至提交 P95 | 最大化 | 还原 |
| --- | --- | --- | --- | --- | --- | --- |
| 系统 | GPU | 80/80 | 0.98 | 6.89 | 9.55 | 8.31 |
| 系统 | CPU | 80/80 | 3.72 | 7.47 | 18.87 | 6.84 |
| 自定义 | GPU | 80/80 | 0.99 | 9.27 | 7.80 | 7.47 |
| 自定义 | CPU | 80/80 | 3.67 | 11.75 | 24.51 | 11.30 |

四组均通过现有性能门槛。普通 GPU 窗口 2 次缩放请求超过一个刷新周期。CPU 最大化超过单帧预算，尤其是自定义窗口扩大到 3677 × 2160 时，需单独跟踪大位图分配、绘制和系统提交耗时。未测平台不能据此推断性能。
