# RequestAnimationFrame

在应用的 **UI 线程** 请求下一帧。一次请求只调用一次。需要连续动画时，在回调里再请求下一帧。省略窗口或传 `nullptr` 时优先使用主显示器，不随前台窗口切换到副屏。

在应用的 xmake 目标里加上依赖。

```lua
add_deps("request-animation-frame")
```

## 请求、查询、取消

```cpp
#include <components/request-animation-frame/request-animation-frame.h>

using namespace XOS::Animation;

// 在 UI 事件循环中调用。timeMs 是单调时钟的毫秒数。
auto frame = RequestAnimationFrame([](double timeMs) {
    // 在这里更新动画并提交绘制。
});

auto state = GetAnimationFrameStatus(frame);
if (state == FrameState::PENDING) {
    // 仅在不再需要这帧时取消。去掉此行即可正常执行。
    CancelAnimationFrame(frame);
}
```

三项操作都在同一个 UI 线程完成。不要用 sleep、忙等或同步等待来等回调。事件循环需要有机会处理下一帧。没有正在运行的事件循环，或窗口被隐藏、页面进入后台时，请求可能一直等待。

| GetAnimationFrameStatus 的返回值 | 含义 |
| --- | --- |
| INVALID | 默认构造、已移走的句柄或传入了空回调 |
| PENDING | 已排队，可以取消 |
| RUNNING | 正在执行，取消不会中断当前调用 |
| COMPLETED | 已执行完毕 |
| CANCELLED | 执行前已取消 |
| UNSUPPORTED | 当前构建、平台或指定的帧源不支持请求 |
| FAILED | 调度失败、原生通知中断，或启用异常时回调抛出异常 |

句柄可以复制，副本共享状态。丢弃句柄不会停止回调。重复取消安全。最后一个请求取消后，对可撤销的帧源同时撤销原生通知，其余源迟到的通知会被丢弃。取消不触发额外回调。

## 连续动画

模块自带 `XOS::Animation::Animation`。把它放在窗口或控制器的成员里，让它在播放期间保持存活。局部对象离开作用域会自动停止。

```cpp
#include <components/request-animation-frame/animation.h>

// 作为窗口或控制器的成员保存。
XOS::Animation::Animation animation;
double x = 0;

// 在 UI 线程启动，每秒向右移动 120 个单位，到达 300 后停止。
auto state = animation.Start([&](double timeMs, double deltaMs) {
    x += 120.0 * deltaMs / 1000.0;
    if (x >= 300.0) {
        x = 300.0;
        animation.Stop();
    }
    // 在这里用 x 更新画面。
});
```

- `Start(callback)` 使用主显示器，`Start(callback, window)` 跟随指定窗口。返回 `FrameState::PENDING` 表示首帧已排队。再次调用会替换旧动画。
- `timeMs` 是本帧时间，`deltaMs` 是距上一帧的毫秒数。每次启动的首帧间隔为零。暂停到后台再恢复时，间隔可能较大。
- `IsRunning()` 在等待和执行回调时返回 true。`State()` 可查看具体状态，包括后续帧的调度错误。
- `Stop()` 可重复调用，也可以在回调里停止或重新启动。销毁窗口前先停止动画。所有操作和析构都在所属 UI 线程完成。

同一帧源上的同批请求按注册顺序执行，收到相同时间戳。先执行的回调可以取消同批尚未执行的回调。回调里新增的请求留给下一帧。时间戳的起点由平台决定，只比较同一时钟上的差值。不要假定每帧恰好 16.67 ms。

## 回调在哪个线程执行

`Animation::Start` 和 `RequestAnimationFrame` 的回调都在下表对应的线程执行，工具类不会创建额外线程。状态、取消和显示器接口同步返回。以下各行都要求在指定线程发起请求并继续运行对应事件循环。

| 平台 | 用户回调的线程 | 传给 window 的值及前置条件 |
| --- | --- | --- |
| macOS | AppKit 主线程。macOS 14 起用 NSScreen 显示链接，较旧系统由 Core Video 通知主队列 | `(__bridge void*)nsWindow` 或空。空取屏幕列表首项，即主显示器 |
| iOS、iPadOS、tvOS | UIKit 主线程的主 RunLoop | `(__bridge void*)uiWindow` 或空。空取 UIScreen.mainScreen |
| visionOS | 主线程的主 RunLoop | 传空，使用系统 CADisplayLink。无独立显示器选择 |
| Windows | 创建内部消息窗口的请求线程。后台线程只等待垂直同步 | 直接传 HWND 或空。空取主显示器。需要持续处理整个线程的窗口消息 |
| Linux、可用 GTK 的 Unix，X11 或 XWayland | GTK 主循环处理该窗口帧时钟的 UI 线程 | 已映射的 GTK 3 顶层 GtkWindow* 或空。空取主显示器上的已映射窗口 |
| Linux、可用 GTK 的 Unix，Wayland | GTK 主循环处理该窗口帧时钟的 UI 线程 | 同上。合成器未指定主屏时取 GDK 第一个输出 |
| Android、Wear OS | 发起请求时绑定 AChoreographer 的 Looper 线程 | 传空，通常在主 Looper 请求。NDK 构建目标 API 24 起可用，API 29 起使用 64 位帧时间 |
| Web / Emscripten | 浏览器主线程的 requestAnimationFrame | 传空，使用当前页面的浏览器时钟。后台标签页可能暂停 |
| HarmonyOS | 所提供 ArkUI 上下文的主 UI 线程 | 传 ArkUI_ContextHandle，要求系统提供 OH_ArkUI_PostFrameCallback。缺少上下文时返回 UNSUPPORTED |
| watchOS、WASI、通用后备、缺少 GTK 的 Unix | 不执行回调 | 返回 UNSUPPORTED，不用定时器模拟刷新 |

**Windows** 在请求线程创建一个只接收消息的内部窗口。线程池等待目标 DXGI 输出的垂直同步，必要时使用 DwmFlush。随后用 PostMessageW 发回时间戳。应用必须让 DispatchMessage 处理该消息，使用 GetMessage 或 PeekMessage 时将窗口过滤参数设为 nullptr。只处理自己某个 HWND 的循环会漏掉内部窗口。传入主窗口的 HWND 不会把工作线程发出的请求转移到主线程。

**Linux** 在初始化 GTK 3.22 或更新版本后使用。构建时通过 pkg-config 查找 gtk+-3.0。按窗口实际连接的 GdkDisplay 区分 Wayland 和 X11，不靠 DISPLAY 或 WAYLAND_DISPLAY 猜测。不能传裸 XID、wl_surface*、GdkWindow* 或其他工具包的窗口对象。主屏没有已映射的 GTK 窗口时，空窗口请求返回 UNSUPPORTED。可以显式传入副屏的 GTK 窗口跟随该屏。Wayland 不支持指定全局窗口位置。

## 主显示器快捷操作

```cpp
#include <components/request-animation-frame/screens.h>

using namespace XOS::Animation;

DisplayStatus BringToPrimary(void* window = nullptr) {
    bool onPrimary = false;
    const auto status = IsWindowOnPrimaryDisplay(onPrimary, window);
    if (status != DisplayStatus::OK || onPrimary) {
        return status;
    }
    return MoveWindowToPrimaryDisplay(window);
}
```

- `Display primary;` 后调用 `GetPrimaryDisplay(primary)`，成功后可直接读取 `width_`、`height_`、`scale_` 和 `refresh_hz_`，无需先枚举或创建窗口。
- `IsWindowOnPrimaryDisplay(onPrimary)` 检查应用默认窗口。只有返回 `DisplayStatus::OK` 时才读取布尔值。窗口跨屏时按系统判定的所在屏幕计算。
- `MoveWindowToPrimaryDisplay()` 将默认窗口移到主屏并居中。即使窗口已在主屏也会重新居中。只想把副屏窗口移回来时使用上面的示例。

## 窗口和显示器

`window` 是承载应用画面的原生顶层窗口。传句柄值本身，不传句柄变量的地址。它用来选显示器和帧时钟，模块不会接管或绘制窗口。窗口和回调引用的对象由应用保活，销毁前请先取消请求。FrameHandle 只用于查询和取消，DisplayId 只用于标识当前显示配置中的输出。

```cpp
#include <components/request-animation-frame/screens.h>

using namespace XOS::Animation;

void MoveToAnotherScreen() {
    void* window = nullptr;
    if (GetDefaultWindow(window) != DisplayStatus::OK) {
        return;
    }

    Display current;
    std::vector<Display> displays;
    if (GetWindowDisplay(current, window) != DisplayStatus::OK ||
        EnumerateDisplays(displays) != DisplayStatus::OK) {
        return;
    }
    for (const auto& display : displays) {
        if (display.id_ != current.id_) {
            auto result = MoveWindowToDisplay(display.id_, window);
            // 检查 result。OK 表示移动请求已提交，窗口管理器可能异步调整位置。
            return;
        }
    }
}
```

- `GetWindowDisplay(display)` 查主显示器。要查询活动窗口，先调用 `GetDefaultWindow(window)` 并显式传入结果。
- `MoveWindowToDisplay(id)` 移动应用默认窗口到指定屏幕。移动操作必须有实际窗口，因此这里的空参数代表默认窗口。macOS、Windows 和 GTK X11 支持移动普通窗口。
- `Display` 提供原生坐标原点、宽高、缩放比例、刷新率和主屏标记。坐标轴和单位遵循平台，刷新率或缩放为零表示未知。热插拔后重新枚举。
- `IsCurrentSystemSupported()` 返回 `XOS::SystemSupport`。SUPPORTED 表示完整能力，PARTIALLY_SUPPORTED 表示能请求帧但缺少部分窗口能力，UNSUPPORTED 表示没有可用后端。检查每次请求的状态，系统能力不保证窗口或事件循环已经就绪。

## 实现和验证

回调队列参考 [Chromium Blink 的 FrameRequestCallbackCollection](https://raw.githubusercontent.com/chromium/chromium/main/third_party/blink/renderer/core/dom/frame_request_callback_collection.cc)，独立实现，无 Chromium 构建依赖。平台选择沿用仓库 common/platform.lua。

在仓库根目录运行以下命令。原生测试需要可用的图形会话。

```sh
python3 benchmark/run-clean.py --request_animation_frame_only=y -- xmake test
```
