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

- Apple、GTK 和 Android 会把工作线程提交的异步请求交给 UI 事件循环。回调可能在调用中直接执行，也可能在目标线程执行。调度失败时，回调在提交线程接收错误。
- 剪贴板同一时刻只执行一项读写。重叠或重入会返回 `device_or_resource_busy`，可以像上例一样在完成回调中发起下一项操作。
- 同步调用要遵守平台的线程约定，后端会拒绝错误线程上的访问。浏览器的读写须从主线程的复制或粘贴手势发起。
- 同一个 `Data` 对象可以并发读取，修改须由调用方同步。自定义宿主可通过 `Host::dispatch_` 提供调度，已提交的异步请求保留提交时的宿主。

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
- **Linux 和 BSD** 在构建时通过 `pkg-config` 发现 GTK 4。应用在 GTK 主线程访问 GDK 剪贴板。Wayland 下从有焦点的窗口响应复制或粘贴，GTK 窗口可通过 `linux-drag.h` 注册拖出和拖入。读取一整份数据共用 5 秒超时。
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
