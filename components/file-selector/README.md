# File Selector 文件选择器

在应用的 xmake 目标中添加 `add_deps("file-selector")`，使用 C++20。组件直接调用系统接口，不依赖第三方 GUI 库、D-Bus 客户端库或命令行选择器。仓库中的 Common 类型、作用域清理工具和 UTF-8 校验源码随目标使用，无需单独链接 Common。

## 桌面端快速开始

在 UI 线程调用。以下三个函数可以分别绑定到应用里的三个按钮。

```cpp
#include <components/file-selector/file-selector.h>
#include <utility>

namespace Picker = XOS::FileSelector;

Picker::PathResult OpenImage() {
    return Picker::SelectFile({
        .extensions_ = {"jpg", ".png", "*.webp"},
        .title_ = "选择图片",
    });
}

Picker::Selection ImportModels(const std::filesystem::path& directory) {
    return Picker::SelectFiles({
        .extensions_ = {"stl", "3mf", "obj"},
        .title_ = "导入模型",
        .initial_directory_ = directory,
    });
}

Picker::PathResult ChooseFolder() {
    return Picker::SelectFolder({.title_ = "选择项目目录"});
}
```

`SelectFile()` 和 `SelectFolder()` 返回一个 `std::filesystem::path`，`SelectFiles()` 返回按系统顺序排列的 `std::vector<std::filesystem::path>`。成功结果持有路径，无需手工释放。传入的起始目录应为绝对路径，留空使用系统默认位置。标题使用 UTF-8，具体显示位置由系统决定。

## 处理取消与错误

```cpp
#include <iostream>

void OnImport(const std::filesystem::path& directory) {
    auto result = ImportModels(directory);
    if (!result) {
        if (result.GetError() != std::errc::operation_canceled) {
            std::cerr << result.GetError().message() << '\n';
        }
        return;
    }

    for (const auto& path : result.GetValue()) {
        std::cout << path << '\n';
    }
}
```

仅在结果为真时调用 `GetValue()`，失败时调用 `GetError()`。如果要在结果对象销毁后继续使用路径，可用 `auto paths = std::move(result).GetValue();` 取走列表。选择器不读取文件内容，也不保证文件在之后打开时仍存在。

## 后缀规则

**后缀匹配忽略 ASCII 字母大小写**。列表内任意一个后缀匹配即可。文件名和目录名保留原始大小写，中文路径可直接使用。

| `extensions_` | 可选 | 不匹配 |
| --- | --- | --- |
| `{}` 或省略 | 任意文件，包括 `README` | 无 |
| `{"jpg", ".PNG"}` | `照片.JpG`、`icon.png` | `note.jpg.txt`、`a.apng` |
| `{"*.tar.gz"}` | `archive.TaR.GZ` | `archive.gz`、`archive.tar.gz.bak` |
| `{"stl", "3mf"}` | `part.STL`、`装配.3MF` | `.stl`、`model.obj` |

每项允许一个可选前缀 `.` 或 `*.`。后缀各段可用英文字母、数字、下划线、加号和连字符，段之间用点连接。选择所有文件请省略过滤条件。空字符串、`*.*`、`png;jpg`、路径分隔符和空段会返回 `std::errc::invalid_argument`。选择文件夹时请保持列表为空。

系统对话框可能允许键入其他文件名。组件在返回前逐项复核后缀，任意一项不匹配时整次请求返回 `std::errc::invalid_argument`，避免调用方误以为只导入部分文件是成功的。

## 回调与平台能力

`Picker::IsCurrentSystemSupported()` 返回当前构建内置的能力。查询不会创建窗口、连接总线或触发权限请求。会话、权限和系统服务的实际状态以选择结果为准。

| 平台 | `XOS::SystemSupport` | 调用方式 |
| --- | --- | --- |
| Windows | `SUPPORTED` | 在 STA 窗口线程调用，使用 `IFileOpenDialog` 和 UTF-16 路径 |
| macOS | `SUPPORTED` | 在主线程调用 AppKit 的 `NSOpenPanel` |
| Linux、BSD、Solaris、Cygwin | `SUPPORTED` | 需要本地 D-Bus 会话及 [XDG FileChooser](https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.FileChooser.html)，选择文件夹要求服务版本至少为 3 |
| iOS 14+、iPadOS 14+、visionOS | `PARTIALLY_SUPPORTED` | 在前台场景主线程通过 `Present` 调用系统文档选择器 |
| Android、Web、HarmonyOS 等其他目标或 `generic` 构建 | `UNSUPPORTED` | 应用可向 `Present` 传入自己的 `Host` 适配器 |

`Present` 接受 `Mode::FILE`、`Mode::FILES` 或 `Mode::FOLDER`，回调统一收到路径列表。桌面系统在模态对话框关闭后、函数返回前执行回调。UIKit 异步交付结果，组件在回调期间持有成功申请的文件访问授权。需要长期使用外部文档时，请在回调内复制到应用目录或保存系统书签。回调不能抛异常。

```cpp
void PickDocument(Picker::Completion complete) {
    Picker::Present(Picker::Mode::FILE, {.extensions_ = {"pdf"}}, std::move(complete));
}
```

没有内置后端时，省略适配器会返回 `std::errc::operation_not_supported`。传入的 `Host` 只覆盖当前请求，接收选择模式、借用的设置和可移交的完成回调。异步提交时复制需要的设置，在 UI 线程回调一次。宿主须提供可访问的绝对路径，不能将 Android 的 `content://` URI 或浏览器文件名直接当作本地路径。取消时传递 `Picker::Selection::Failure(std::make_error_code(std::errc::operation_canceled))`。

同一请求的回调即使被宿主复制，也只交付 UI 线程上提交的第一个结果。取消后再次上报成功或在回调内重入都不会重复通知。文件模式拒绝以分隔符、`.` 或 `..` 结尾的目录路径，返回 `std::errc::io_error`。

## 构建与验证

在仓库根目录执行以下命令。第一条验证默认后端，第二条验证仅使用宿主适配器的构建。要从 `generic` 显式切回系统后端，使用 `--file_selector_backend=native`。xmake 3.0.4 将显式的 `auto` 视为未设置，可能报只读配置错误。

```sh
python3 benchmark/run-clean.py --file_selector_only=y -m release
python3 benchmark/run-clean.py --file_selector_only=y --file_selector_backend=generic -m release
```

也可以使用 `xmake f -P components/file-selector -m release` 和 `xmake build -P components/file-selector file-selector` 独立构建。自动测试不弹出交互窗口。Unix 协议测试使用 Python 标准库在临时目录创建本地套接字，模拟桌面会话。
