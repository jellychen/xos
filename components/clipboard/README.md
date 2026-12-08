# Clipboard

`XOS::Clipboard` 使用同一套 C++20 接口读取和写入系统剪贴板。一个 `Data` 对象可同时提供纯文本、HTML、PNG、URI 列表和自定义 MIME 数据。桌面拖放适配器复用同一份数据对象。Apple、Windows 和浏览器使用系统 API，Linux 和 BSD 使用宿主 GTK 4 的 GDK 显示后端。

## 接入项目

xmake 项目在应用目标中添加 `add_deps("clipboard")`。CMake 项目可以从源码引入库，并将 `my_app` 换成应用目标名。

```cmake
add_subdirectory(components/clipboard)
target_link_libraries(my_app PRIVATE XOS::Clipboard)
```

## 同步读写

```cpp
#include <components/clipboard/clipboard.h>

namespace Clipboard = XOS::Clipboard;

// 在复制事件中调用 OnCopy，在界面中处理返回的错误码。
std::error_code OnCopy(std::string_view text) {
    return Clipboard::WriteText(text);
}

// 在粘贴事件中调用 OnPaste。
Clipboard::TextResult OnPaste() {
    return Clipboard::ReadText();
}
```

读取失败时用 `GetError()` 获取系统访问错误。读取成功时，`GetValue()` 返回 `std::optional<std::string>`，缺失值表示无可读取的纯文本，空字符串是有效内容。传入空的 `Data` 会清空剪贴板，旧版移动端可能会写入一条空文本。

## 异步读写与线程

下面是原生应用中的异步写入与回读示例。

```cpp
#include <components/clipboard/clipboard.h>

#include <iostream>

namespace Clipboard = XOS::Clipboard;

void CopyThenReadText() {
    Clipboard::WriteTextAsync("Hello", [](std::error_code error) {
        if (error) {
            std::cerr << error.message() << '\n';
            return;
        }
        Clipboard::ReadTextAsync([](Clipboard::TextResult result) {
            if (!result) {
                std::cerr << result.GetError().message() << '\n';
            } else if (const auto& text = result.GetValue()) {
                std::cout << *text << '\n';
            }
        });
    });
}
```

- 原生异步读写可以从多个线程提交，按入队顺序执行。Apple、GTK 和 Android 会把操作交给 UI 事件循环。完成回调可能立即执行，也可能在执行调度的线程运行。可以在回调中发起下一项异步操作，避免在回调或 UI 线程上阻塞等待它。
- 剪贴板同一时刻只执行一项读写。同步读写在剪贴板忙时返回 `device_or_resource_busy`，还需遵守各平台的 UI 线程约定。浏览器调用须由主线程的复制或粘贴手势触发，重叠操作会返回忙。
- 同一个 `Data` 对象可以并发读取，修改须由调用方同步。`SetHost()` 发布回调的快照，异步请求保留提交时的宿主。宿主需要在指定线程执行时，可提供 `Host::dispatch_`。
- 宿主关闭时，释放尚未执行的调度任务即可取消对应操作。回调收到 `operation_canceled`，其他已排队请求仍可继续。宿主应在释放调度锁后再执行或销毁任务。

## 富内容

将同一份内容的纯文本和 HTML 放进一个 `Data` 对象，再一次提交。

```cpp
#include <components/clipboard/clipboard.h>

namespace Clipboard = XOS::Clipboard;

std::error_code OnCopyFormattedText() {
    Clipboard::Data data;
    if (const auto error = data.SetText("Hello")) {
        return error;
    }
    if (const auto error = data.SetHtml("<strong>Hello</strong>")) {
        return error;
    }
    return Clipboard::Write(data);
}

Clipboard::ReadResult OnPastePng() {
    return Clipboard::Read(Clipboard::kPng);
}
```

`Read()` 读取可用格式，传入 MIME 名称只读取该格式。用 `Get(mime)` 获取借用视图，使用期间保留结果对象。文件链接用 `SetUriList()`，自定义格式用 `Set()`，已有字节缓冲区可用 `SetOwned()` 移交所有权。异步富内容读写用 `ReadAsync(callback, mime)` 和 `WriteAsync(std::move(data), callback)`，移动 `Data` 可避免复制大块数据。每个对象最多存放 64 种表示，总大小最多 64 MiB。

## 平台接入

- **macOS** 使用 AppKit。拖出用 `appkit-drag.h` 的 `BeginDrag()`，拖入时让 AppKit 视图注册类型并在 `performDragOperation` 里调用 `ReadDrop()`。
- **Windows** 使用 Win32 剪贴板和 OLE。`win32-drag.h` 提供 `BeginDrag()` 与 `RegisterDropTarget()`。在窗口线程注册，句柄可以从任意线程释放，OLE 注销由窗口线程执行。
- **Linux、BSD 和其他提供 GTK 4 的 Unix 桌面**在构建时通过 `pkg-config` 查找 GTK 4。应用在 GTK 主线程访问 GDK 剪贴板。主线程的首次读写会绑定显示会话。若首个异步请求来自工作线程，可在 GTK 启动后先调用 `linux-drag.h` 中的 `InitializeGtkClipboard()`，并保持 GLib 主循环运行。Wayland 下从有焦点的窗口响应复制或粘贴。读取一整份数据共用 5 秒超时。
- **iOS 和 visionOS** 使用前台应用主线程的 UIKit 剪贴板。`uikit-drag.h` 可在视图上注册纯文本、HTML 和 PNG 的拖入及拖出。**Android** 应用在主线程把 `ClipboardManager` 传给 `SetAndroidClipboard()`，然后可用统一读写接口处理纯文本和 HTML。`android.h` 的 `BeginDrag()` 和 `ReadDrop()` 可接入 `View` 的拖放手势与 `ACTION_DROP` 回调。
- **浏览器 WebAssembly** 使用浏览器原生 Clipboard API。页面需要 HTTPS 或 localhost，读写应从用户动作触发。`web-drag.h` 在 DOM 拖放事件中读写 `DataTransfer`，文件通过浏览器提供的内容对象读取。浏览器决定可用格式和权限。
- **HarmonyOS** 使用系统 Pasteboard 和 UDMF。原生端提供纯文本，并在运行库具备相应接口时提供 HTML。`harmony-drag.h` 在 ArkUI 拖放事件里读写同样的文本和 HTML。**其他宿主** 可通过 `host.h` 的 `SetHost()` 提供读写回调。没有系统服务或宿主回调的目标仍可使用 `Data`，读写返回 `operation_not_supported`。

`IsCurrentSystemSupported()` 汇总构建提供的能力。权限、前台窗口、显示会话和具体格式以操作结果为准。系统拖放需要宿主窗口事件上下文。

## 构建和验证

```sh
python3 benchmark/run-clean.py --clipboard_only=y -m release -- xmake test clipboard_tests/clipboard
cmake -S components/clipboard -B build/clipboard -DXOS_CLIPBOARD_BUILD_TESTS=ON
cmake --build build/clipboard
```

macOS 上可运行 `clipboard_apple_tests/pasteboard` 验证独立 AppKit 剪贴板的多格式往返，测试需访问当前登录会话的 pasteboard 服务。

Windows 上可运行 `clipboard_windows_tests/formats` 验证 Win32 和 OLE 的文本、HTML、文件及自定义格式转换。该测试在进程内构造原生数据，不读写系统剪贴板。

在安装 GTK 4 和 `xvfb-run` 的原生构建上，CMake 测试 `clipboard_gtk` 使用独立 X11 显示验证多格式读写、工作线程调度与显示关闭后的行为。
