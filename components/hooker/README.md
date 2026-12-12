# Hooker

C++20 全局键盘和鼠标观察库。xmake 消费目标为 `hooker`，公共头文件为
`<components/hooker/hooker.h>`。项目沿用 libuiohook 的平台适配思路，通过各系统的原生 API
独立实现。 [libuiohook](https://github.com/kwhat/libuiohook)

## 使用

在调用目标中添加 `add_deps("hooker")`。下面只用一次调用监听键盘，并在第一次按键后结束。

```cpp
#include <components/hooker/hooker.h>

#include <iostream>

int main() {
    using namespace XOS::Hooker;

    const auto result = Hook::Listen([](const Event& event) {
        if (event.type_ != EventType::KEY_DOWN) {
            return true;
        }
        std::cout << "Native key code " << event.key_code_ << '\n';
        return false;
    }, {.devices_ = Devices::KEYBOARD});

    if (!result) {
        std::cerr << result.GetError().message_ << '\n';
        return 1;
    }
}
```

用 `event.IsKeyDown(Key::ESCAPE)` 可以识别 Esc，无需查询各平台的原始键码。该接口使用
物理键位置。比如 `Key::A` 是美式 ANSI 键盘 A 所在的位置，切换输入法不会改变它。

`Listen()` 在调用线程同步接收事件。回调返回 `true` 继续，返回 `false` 停止并释放
原生资源。用于 GUI 时，可以调用 `Start()` 后在事件循环中用 `Next(0ms)` 查询，或者在消费
线程运行 `Dispatch()`，由宿主在关闭时调用 `Stop()`。如果回调正在处理一个事件，宿主应等待
该回调结束后再销毁 Hook 所有者。

- `Start()` 默认观察两种设备，等待系统安装监听后返回。失败时返回稳定的 `ErrorCode`、诊断消息和可用的系统错误码。
- `Next()` 默认阻塞，带超时时用空值表示没有事件。多个读者共享一条队列，每个事件只交给其中一个。
- 队列有固定容量。塞满时覆盖最旧的事件，并在交付剩余事件前报告 `QUEUE_OVERFLOW`。组合键、拖动等状态应在收到此错误后重置。只使用最新指针位置时，可设置 `coalesce_motion_ = true` 合并相邻的未读移动事件，按键、按钮和滚轮仍各自交付。
- 调用 `Stop()` 或销毁所有者会释放原生监听。显式停止会清空队列并唤醒读者。并发使用时，调用方须让所有者存活到其他线程退出 `Next()`、`Dispatch()` 或 `Stop()`。
- `key_` 提供常用键的物理位置，未知位置用 `Key::UNKNOWN` 表示。`key_code_` 始终保留 Win32 VK、Quartz 虚拟键码或 X11 keycode。鼠标按钮统一为左键 1、右键 2、中键 3 和附加键 4 起。坐标使用原生桌面坐标，只有携带位置的事件才填充 `position_`。滚动量带有单位，正值表示向右或向上。

## 平台

`XOS::Hooker::IsCurrentSystemSupported()` 可以在启动前调用。它不会安装监听、连接显示服务器或请求权限。

| 目标系统 | 后端与查询结果 |
| --- | --- |
| Windows（含 MinGW） | Win32，`SUPPORTED` |
| macOS | Quartz，`SUPPORTED` |
| Cygwin | 能编译 Win32 头文件并链接 `user32` 时使用 Win32，否则返回 `UNSUPPORTED` |
| Linux、FreeBSD、NetBSD、OpenBSD、DragonFly BSD、BSD、Solaris、AIX | X11，`PARTIALLY_SUPPORTED`。缺少构建依赖或检测到 Wayland 会话时返回 `UNSUPPORTED` |
| Android、Wear OS、iOS、iPadOS、watchOS、tvOS、visionOS、HarmonyOS/OpenHarmony | `UNSUPPORTED` |
| Haiku、Emscripten、WASI、Generic 及未识别的目标 | `UNSUPPORTED` |

所有目标共用同一套接口。查询返回 `XOS::SystemSupport::UNSUPPORTED` 时，传入有效参数的
`Hook::Start()` 和 `Hook::Listen()` 都直接返回 `ErrorCode::UNSUPPORTED`，不会启动工作线程或调用回调。
参数错误仍返回 `INVALID_ARGUMENT`。启动时缺少权限、没有可用的显示会话分别返回
`PERMISSION_DENIED` 和 `SESSION_UNAVAILABLE`。

- **Win32** 使用低级键鼠 Hook，范围是安装 Hook 的交互桌面。
- **macOS** 使用 Quartz 只读会话事件 Tap。按系统提示在「隐私与安全性 → 输入监控」授权运行宿主后重新启动。安全输入状态会限制系统投递的事件。Caps Lock 报告锁定状态变化。 [Quartz 事件 Tap](https://developer.apple.com/documentation/coregraphics/cgevent/tapcreate%28tap%3Aplace%3Aoptions%3Aeventsofinterest%3Acallback%3Auserinfo%3A%29?language=objc)
- **X11** 需要 `xcb`、`xcb-record` 开发包。若 X Server 缺少 RECORD 扩展，启动时返回 `UNSUPPORTED`。安装 `xcb-xkb` 开发包可启用可移植物理键，键位取自启动时的 XKB 映射。X11 只保证移动事件有位置。标准核心滚轮事件按步数呈现。运行中更换了 XKB 的硬件键码映射时，重新打开 Hook 即可刷新。 [X11 RECORD 协议](https://www.x.org/docs/Xext/record.html)
- **Wayland** 以 `XDG_SESSION_TYPE=wayland` 识别。该变量未设置或为空时，使用非空的 `WAYLAND_DISPLAY` 判断。即使 XWayland 提供了 `DISPLAY`，也无法观察整个桌面。

## 构建和检查

从项目根目录执行。

```sh
xmake f --hooker_only=y
xmake build hooker
python3 benchmark/run-clean.py --hooker_only=y -- xmake test
python3 benchmark/run-clean.py --hooker_only=y --hooker_stub=y -- xmake test
```

`--hooker_stub=y` 可在任意平台强制关闭原生后端。使用 Xmake 的 `-p cross` 时，用
`--target_os=FreeBSD` 等参数指定目标系统，并配置对应的交叉工具链。交叉编译 X11 后端时，
请让 pkg-config 指向目标系统的开发包并设置 `PKG_CONFIG_SYSROOT_DIR`。未设置时使用
`UNSUPPORTED` 实现，避免误链接宿主机的库。

有桌面会话和权限时，可运行以下命令，并在接下来的十秒内移动鼠标或按键。探针只显示收到的事件数量。

```sh
xmake build hooker_probe
xmake run hooker_probe
```
