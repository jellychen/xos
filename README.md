# Nerion

Nerion 是宿主驱动的 C++20 渲染模块，C++ API 位于 `XOS::Nerion` 命名空间。头文件和实现统一放在 `components/nerion/` 下，应用可以直接包含 `<nerion/isolated.h>`。桌面测试程序使用 GLFW 创建窗口，SDK 接收原生 Surface。C++ 成员字段使用 `snake_case_`，例如 `mesh->position_` 和 `material.roughness_`。

从应用接入、场景与 Mesh、材质与光照、后处理开关和 Jolt 物理开始。 [Nerion 使用指南](#nerion-使用指南)

独立使用网络库请参阅 [Net 快速开始](components/net/README.md#快速开始)，可以直接运行本机示例和协议验收。

[SME 跨进程共享内存](components/sme/README.md) 提供 C++20 发布订阅、请求响应、事件和黑板。可从[两个进程传递一帧 4K 图像](components/sme/README.md#大数据直接写入共享内存)开始。

[Cache Disk 磁盘缓存](components/cache-disk/README.md) 提供持久化键值缓存、LRU 淘汰、分块读写和断点续传所需的稀疏区间查询。

[MMKV 应用设置](components/mmkv/README.md) 提供 `Set`、`Get`、`Remove`，支持自动初始化、指定目录和带类型的持久化读写。

[Link Probe](components/link-probe/README.md) 是项目的网络诊断入口，提供 IPv4/IPv6 Ping、逐跳追踪和 TCP 端口探测，支持同步和异步调用。

[LanHello](components/lanhello/README.md) 提供 IPv4 和 IPv6 局域网设备发布，以及支持超时和取消的同步、异步发现接口。

[Crypto](components/crypto/README.md) 提供独立的 C++20 密码学库，模块文档包含 Node.js API 逐项对照。

[Seal 插件签名与验签](components/seal/README.md) 提供命令行工具和 C++20 库，为动态库、可执行文件和普通二进制生成独立的 `.sig` 文件。

[Barcode 二维码扫描](#barcode-二维码扫描) 从灰度或彩色像素读取一个二维码，适用于相机画面和已有图像。

[Barcode Creator 二维码生成](components/barcode-creator/README.md) 将 UTF-8 文本生成指定像素尺寸的二维码。

测试、性能基准、样例及其专用资源和构建入口统一放在 [`benchmark/`](benchmark/)。运行测试和性能基准时使用 `benchmark/run-clean.py`，或使用调用它的组件测试脚本。

使用 `python3 benchmark/run-clean.py --common_only=y -- xmake test common_tests/common` 可在每轮独立的临时目录配置、编译和执行测试。正常结束、测试失败或按 Ctrl+C 中断后，脚本会清理该轮的构建目录、包编译缓存、Clang 模块缓存和子进程临时文件。分隔符前接受 xmake 配置参数，后面可以指定测试或样例命令。采集后立即对比的截图可写入 `$NXR_TEST_RUN_DIR`，要保留的截图或报告可显式写入 `build/model-reference/` 等持久目录。

## 选择参与构建的组件

组件的工程名、主构建目标和库名取所在目录名，保留连字符。例如 `components/net-p2p` 使用 `add_deps("net-p2p")`，`components/store/db` 使用 `add_deps("db")`。与第三方库同名时，只给组件库文件的基础名加尾部下划线。OpenSSL 和 ONNX 对应的组件库分别为 `crypto_` 和 `onnx_`，上游 zlib 使用 `zlib.lib` 的 Windows 工具链生成 `zlib_.lib`。配置开关沿用原名，例如 `--net_p2p_only=y`。

在根目录的 [xmake.config.lua](xmake.config.lua) 中修改 `XOS_COMPONENTS`。默认全部为 `true`。例如把 `ui` 设为 `false`，再运行 `xmake f --check`，会移除 UI 及其样例和测试目标。已有的命令行开关仍可临时关闭组件，例如 `xmake f --ui=n`。

组件仍需满足目标平台和 SDK 要求。例如 UI 需要桌面目标和 `--skia_root`。关闭必需依赖时，根构建会跳过依赖它的组件，例如关闭 `zlib` 后会同时跳过 `rof`。继续使用 `--ui_only=y` 等单组件模式时，配置文件中的组件及其必需依赖要保持开启。

UI 控件可在 [components/ui/xmake.config.lua](components/ui/xmake.config.lua) 中单独启用或关闭。默认全部启用。关闭控件的必需依赖时，也会关闭依赖它的控件及对应的 XML 标签。构建目标通过公开的 `XOS_UI_DISABLE_VIEW_*` 宏同步头文件与链接配置。

`RichEditor` 使用原生输入法和 Skia 排版。`RichEditor::GetDelta()` 生成的文档可直接交给 `RichText::SetDelta()`。`RichText` 默认支持拖选和复制局部内容，可用 XML 属性 `selectable="false"` 或 C++ 的 `SetSelectable(false)` 关闭。输入框和 RichEditor 的条形光标默认宽 2 个逻辑像素，可用 XML 属性 `caret-width` 或 `SetCaretWidth(float)` 调整。

`RichEditor` 的 `UpdateDelta` 支持相对插入、删除和保留，`FormatText` 与 `FormatLine` 分别应用行内和段落格式。应用可监听 `delta-changed`、`selection-changed` 和 `format-changed`。大文档可在工作线程调用 `RichDocument::ParseDelta`，再在窗口线程使用 `SetDocument` 发布给 RichEditor 或 RichText。

大型富文档可用 `xmake f --ui_onetbb=y` 开启 oneTBB。富文本默认走串行处理，设为 `n` 可关闭。开启后复用 Common 的 oneTBB 后端，可用 `--tbb_root` 指定已有安装。模块内部跨目录的头文件路径从 `components/ui` 起算，使用安装后的头文件时将 SDK 的 `include/ui` 也加入头文件搜索路径。

## 首次检出与本地依赖

仓库提交项目源码、构建配置和项目测试夹具。构建产物及下列第三方源码和素材通过 `.gitignore` 保留在本地。构建相关目标前，从已有的完整工作副本按相对路径复制对应文件。已有的 xmake 包依赖仍由各目标的构建配置解析。

- Common 使用 nlohmann/json 3.12.0 的 `single_include/nlohmann/json.hpp`，放在 `common/json/nlohmann/json.hpp`。[上游版本](https://github.com/nlohmann/json/releases/tag/v3.12.0)
- TOML 使用 toml++ 3.5.1 的单头文件 `toml.hpp`，放在 `components/toml/vendor/toml.hpp`。[上游版本](https://github.com/marzer/tomlplusplus/releases/tag/v3.5.1)
- UI 通过独立的 `flexbox-layouter` 库使用 Yoga 3.2.1。包含本项目布局优化的源码位于 `components/css-flexbox/yoga/`。[单独构建布局库](components/css-flexbox/README.md)
- Interpreter 的内置后端使用 QuickJS-NG v0.15.1。构建前将完整工作副本中包含本项目修改的引擎源码复制到 `components/interpreter/quickjs/upstream/`。也可按模块说明配置外部 SDK。[Interpreter 构建说明](components/interpreter/README.md)
- Nerion 的 cgltf 1.15、Draco 1.5.9、libwebp 1.6.0、libavif 1.4.2、dav1d 1.5.5、Basis Universal v2.50 和 Zstandard v1.6.0 放在 `components/nerion/asset/` 下各格式的 `vendor/` 目录。Meshopt v1.0 的头文件和三个编解码实现放在 `components/nerion/asset/meshopt/`。这些目录的项目本地版本包含编译配置、符号前缀或源码裁剪，请按原路径复制。
- Nerion 的 SMAA 查找纹理可用 `python3 components/nerion/postprocess/pass/generate-smaa-lookup.py /path/to/SMAAPass.js` 生成。需要 FFmpeg 和 Three.js r187 的 `examples/jsm/postprocessing/SMAAPass.js`。[固定版本的源文件](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/postprocessing/SMAAPass.js)
- RobotExpressive 模型和 Themesberg Dashboard 的参考图、字体、头像及图标用于可选样例。恢复路径和上游出处见 [桌面样例资料](benchmark/samples/desktop/assets/README.md)和 [Dashboard 验收文档](benchmark/ui/samples/design/dashboard/design-qa.md)。

## 组件平台支持

各组件提供 `IsCurrentSystemSupported() noexcept`，通常声明在组件的 `system-support.h` 中。例如链接 `dll` 后，调用 `XOS::Dll::IsCurrentSystemSupported()`。Net 使用 `Net::IsCurrentSystemSupported()`。INI 和 TOML 在各自的公开头文件中声明静态方法 `XOS::Ini::IsCurrentSystemSupported()` 和 `XOS::Toml::IsCurrentSystemSupported()`。

- `XOS::SystemSupport::SUPPORTED` 表示当前系统和构建包含组件的主要能力。
- `XOS::SystemSupport::PARTIALLY_SUPPORTED` 表示组件可用，但有功能依赖未提供的系统或构建能力。
- `XOS::SystemSupport::UNSUPPORTED` 表示组件的主要操作没有可用实现。

查询使用当前构建的后端和相关系统限制，无需打开设备或请求授权。设备、权限、会话以及单项操作的状态以各 API 的结果为准。视频的实际硬件编解码能力可通过 `VideoReader::ProbeHardware()` 和 `Composition::ProbeHardware()` 查询。

## File Selector 文件与文件夹选择

应用目标添加 `add_deps("file-selector")`，在桌面 UI 线程按需调用以下任一接口。后缀匹配忽略 ASCII 大小写，`jpg` 也能匹配 `照片.JpG`。

```cpp
#include <components/file-selector/file-selector.h>

namespace Picker = XOS::FileSelector;

Picker::PathResult OnOpenImage() {
    return Picker::SelectFile({.extensions_ = {"jpg", "png"}});
}

Picker::Selection OnImportModels() {
    return Picker::SelectFiles({.extensions_ = {".stl", "*.3mf"}});
}

Picker::PathResult OnChooseFolder() {
    return Picker::SelectFolder();
}
```

结果为真时用 `GetValue()` 取路径或路径列表。失败时用 `GetError()` 取错误码，用户取消对应 `std::errc::operation_canceled`。详见[后缀规则、起始目录、回调与平台支持](components/file-selector/README.md)。

## Clipboard 剪贴板与拖放

`clipboard` 提供跨系统的多格式剪贴板读写和原生拖放适配。在 xmake 应用目标中添加 `add_deps("clipboard")`，或在 CMake 中链接 `XOS::Clipboard`。

在应用的复制和粘贴事件中调用同步接口。

```cpp
#include <components/clipboard/clipboard.h>

namespace Clipboard = XOS::Clipboard;

std::error_code OnCopy(std::string_view text) {
    return Clipboard::WriteText(text);
}

Clipboard::TextResult OnPaste() {
    return Clipboard::ReadText();
}
```

`OnCopy()` 返回空错误码表示写入成功。`OnPaste()` 成功时，`GetValue()` 返回可选的 UTF-8 文本，失败时用 `GetError()` 获取错误。工作线程可用 `ReadTextAsync()` 和 `WriteTextAsync()`。浏览器应在主线程的复制或粘贴手势中发起读写。[异步读写、富文本和各平台接入示例](components/clipboard/README.md)

## Barcode 二维码扫描

`barcode` 使用项目自己的 C++20 实现。构建和运行只需要 C++ 标准库。

在应用的 xmake 目标里添加 `add_deps("barcode")`。有灰度像素和图像尺寸就可以直接扫描。

```cpp
#include <components/barcode/barcode.h>

auto text = XOS::Barcode::ScanQr(grayPixels, width, height);
```

`grayPixels` 可以是 `std::vector<std::uint8_t>` 或 `std::span<const std::uint8_t>`，宽高以像素为单位。扫到返回内容，扫不到或输入无效返回 `std::nullopt`。

需要区分平台不支持和本帧未识别时，启动时调用一次 `XOS::Barcode::IsCurrentSystemSupported()`。若返回 `XOS::SystemSupport::UNSUPPORTED`，当前构建无法扫码，`ScanQr` 会返回 `std::nullopt`。[平台支持与示例](components/barcode/README.md#平台支持)

相机的 Y 平面有行填充时，传入相邻两行起点之间的字节数。彩色帧传 `RGBA8` 或 `BGRA8`，紧密排列时可省略行步长。

```cpp
using XOS::Barcode::PixelFormat;
using XOS::Barcode::ScanQr;

auto fromCamera = ScanQr(yPlane, width, height, PixelFormat::GRAY8, yRowBytes);
auto fromFrame = ScanQr(frame.bgra_, frame.width_, frame.height_, PixelFormat::BGRA8);
```

PNG 或 JPEG 文件先解码为像素。独立构建可运行 `xmake f --barcode_only=y -m release` 和 `xmake build barcode`。 [交叉编译与性能复测](components/barcode/README.md#构建和复测)

## Subscriber 事件总线

`subscriber` 提供进程内的类型化事件通信。xmake 目标用 `add_deps("subscriber")` 接入，公开头文件为 `<components/subscriber/event-bus.h>`。CMake 可独立构建和安装静态 SDK。

```sh
cmake -S components/subscriber -B build/subscriber -DCMAKE_BUILD_TYPE=Release
cmake --build build/subscriber --config Release
cmake --install build/subscriber --config Release --prefix build/subscriber-sdk
```

下游设置 `CMAKE_PREFIX_PATH` 指向 SDK，再使用 `find_package(XOSSubscriber 0.1 CONFIG REQUIRED)` 和 `target_link_libraries(app PRIVATE XOS::Subscriber)`。将各模块链接到同一份总线实现，或把同一个 `EventBus&` 传给它们。

`Publish()` 在当前线程同步派发。深层事件链可用 `Post()` 逐个派发由队列持有的事件。订阅可并发变更，回调中的共享可变状态由调用方同步。WASI SDK 默认关闭 C++ 异常。

调用 `XOS::Subscriber::IsCurrentSystemSupported()` 查询当前构建。CMake 和 xmake 使用目标编译器检查 C++20 运行库、RTTI、线程局部存储和同步能力。缺少必要能力时返回 `XOS::SystemSupport::UNSUPPORTED`，订阅令牌始终无效，发布和投递不会复制事件或调用回调。安装后的 CMake 包通过 `XOSSubscriber_SUPPORTED` 提供相同结果。使用上述构建目标接入，确保应用与库使用相同的头文件配置。

| 目标系统 | 选择实现的条件 |
| --- | --- |
| Windows、macOS、Linux、Android、Wear OS、iOS、iPadOS、watchOS、tvOS、visionOS、HarmonyOS / OpenHarmony | 使用目标 SDK 的 C++ 运行库。Wear OS 使用 Android 工具链，iPadOS 使用 iOS 工具链。 |
| FreeBSD、NetBSD、OpenBSD、DragonFly BSD、其他 BSD、Solaris、AIX、Haiku、Cygwin | 同样检查标准 C++ 同步能力，按工具链需要链接线程库。 |
| Emscripten、WASI | 私有内存的单线程构建支持同步派发和重入。共享内存构建要求线程同步支持，应用和库的线程编译选项须一致。 |
| Generic | 具备上述能力的宿主环境使用完整实现。独立运行环境（freestanding）使用无标准库头文件依赖的不可用实现。 |

运行 `python3 benchmark/subscriber/release-check.py` 验证构建、安装、迁移安装目录和下游运行。交叉构建可传入 `--toolchain` 和执行器 `-D CMAKE_CROSSCOMPILING_EMULATOR=...`，也可用 `--build-only` 单独验证构建。性能基准可通过 xmake 的 `subscriber_bench` 目标构建，或在 CMake 配置中开启 `XOS_SUBSCRIBER_BUILD_BENCHMARK`。

发行检查默认要求完整实现。在 Clang 或 GCC 上可运行 `python3 benchmark/subscriber/release-check.py --expect-unsupported -D CMAKE_CXX_FLAGS=-fno-rtti` 验证不可用分支。

## IPC 本机进程间通信

在终端打开项目文件夹，复制对应的一行。需要先安装 Python 3、xmake 3.0 或更新版本，以及支持 C++20 的编译器。[Python 下载](https://www.python.org/downloads/) · [xmake 安装说明](https://xmake.io/guide/quick-start.html#installation)

**macOS / Linux / BSD / Solaris**

```sh
python3 benchmark/ipc/try-ipc.py
```

**Windows PowerShell**

```powershell
py -3 benchmark/ipc/try-ipc.py
```

直接运行就能用示例路径体验。想试自己的文件，把文件拖到命令末尾再按回车。看到 **IPC 体验成功**，就表示主实例已收到文件路径。构建、启动和清理会自动完成，中途可按 `Ctrl+C` 取消。

应用接入时，两端用 `Endpoint::Named()` 约定同一个名字，用 `TextServer::Start()` 和 `RequestTextAsync()` 注册接收和回复回调。Android、HarmonyOS 和 Apple 移动端传入应用私有目录。[系统支持与接入示例](components/ipc/README.md#系统支持)

## 系统代理与虚拟网卡

`net-proxy` 提供可恢复的系统 HTTP 代理设置、IPv4/IPv6 虚拟网卡收发和双向流量统计。使用 `add_deps("net-proxy")` 和 `<net-proxy/net-proxy.h>` 接入。 [用法与平台后端](components/net-proxy/README.md)

## Val 进程内数据接口

`val` 提供跨模块传递的嵌套 KV 值和二进制缓冲区，支持按键访问、遍历、写时复制、只读状态、动态类型转换和独立深拷贝。接入方式和性能基准见 [Val 使用说明](components/val/README.md)。

## Interpreter 脚本引擎

`interpreter` 将 V8 嵌入桌面 C++ 应用，支持同进程创建多个独立实例，以及向 JavaScript 暴露常量、函数、对象和类。构建、原生实例返回和性能复测见 [Interpreter 使用说明](components/interpreter/README.md)。

## Python 3 脚本引擎

`interpreter-py` 提供 C++20 双向绑定。宿主添加 `add_deps("interpreter-py")` 后，即可执行脚本、绑定函数和类、注册原生包。参阅[接入示例与性能基准](components/interpreter-py/README.md)。如果原生实例与脚本回调互相持有，可直接运行 [TraceReferences 引用回收示例](components/interpreter-py/README.md#tracereferences)。

## OS 系统接口

`os` 是 C++20 静态库，提供进程环境变量、文件和目录操作、原生描述符及能力查询。接口以 Python `os` 和 `os.path` 为参考。参阅 [OS 构建和用法](components/os/README.md)。

## USB 主机访问

`usb` 直接使用操作系统和浏览器的 USB 接口，提供设备枚举、硬件描述符、按 VID/PID 打开、接口声明和同步传输。运行示例、Android 和 WebUSB 授权流程见 [USB 接入说明](components/usb/README.md)。

## DLL 动态库加载

`dll` 提供动态库的加载、导出枚举、函数和对象调用以及卸载。接入方式和生命周期见 [DLL 使用说明](components/dll/README.md)。

## Common 基础库

`common` 是独立的 C++20 静态库，持续以 Chromium `base` 为基础能力与行为的对齐目标。xmake 目标通过 `add_deps("common")` 接入。API 位于 `XOS::Common` 命名空间，渲染、网络和系统平台模块均依赖它。头文件按模块路径包含，例如 `<common/thread/task-runner.h>` 和 `<common/files/util.h>`。

Common 的原生版本链接目标平台安装的 Abseil LTS `20260817.0`。本机构建可将安装前缀加入 `CMAKE_PREFIX_PATH`，交叉编译时给 xmake 传入 `--abseil_root=<目标平台安装前缀>`。Common 的适配接口位于 `XOS::Common`，应用也可以直接包含 `<absl/...>` 使用上游 API。[Abseil LTS 20260817.0](https://github.com/abseil/abseil-cpp/releases/tag/20260817.0)

使用 MinGW 构建 Abseil 时，部分工具链未定义 `O_NONBLOCK`。为这类工具链准备 Abseil 安装包时，请采用 cctz 针对该标志的兼容修复。[cctz 兼容修复示例](https://ceres-solver.googlesource.com/ceres-solver.git/%2B/f9454b9b0230db4daf735bbe3a5813fc444ab4d9)

- `diagnostics/` 提供带源码位置和等级过滤的日志、宿主日志回调、原生栈地址捕获、有容量上限的性能追踪，以及发布版也生效的 `CHECK` 和比较检查。
- `functional`、`observer` 和 `types` 提供一次性回调、作用域清理、序列内观察者、带类型的操作结果和配置值树。
- `thread/` 提供有容量限制的任务队列、可取消的延时任务、当前线程任务循环、单线程或多线程执行器和等待事件，以及 Apple 宿主循环与 POSIX 描述符监听。
- `time/` 提供系统时间、Unix 秒与毫秒时间戳、单调截止时间，以及 `Date` 的 ISO 8601 解析与格式化、UTC 与本地日历字段及日期运算。月份从 1 开始。
- `files/` 提供普通文件句柄、定位读写、流式目录枚举、有上限的整文件读取、原子文件替换、文件映射和临时目录。
- `path/` 提供对应 Python `os.path` 的路径拼接、拆分、规范化、相对路径、链接解析和元数据查询。
- `files/shutil/` 提供对应 Python `shutil` 的文件与目录树复制、移动、删除、磁盘查询、可执行文件查找及归档。
- `files/tempfile/` 提供独占创建、自动清理、匿名临时文件和按阈值转存磁盘的二进制临时文件。
- `files/filecmp/` 提供按元数据或内容比较文件、批量分类和目录差异报告。
- `memory/` 和 `numerics/` 提供端序编解码、带边界的字节读写、只读字节切片、跨进程共享内存、虚拟内存页保护和整数溢出检查。
- `random/` 提供可复现的 MT19937、随机采样和常用概率分布，以及独立的系统随机源接口。
- `uuid/` 提供 RFC 9562 UUID 值、版本 1、3、4、5、6、7、8 的生成和多种表示转换。
- `strings/` 提供 Python 字节串风格的搜索、切片、拆分、拼接、替换、填充、制表位展开、字节映射、ASCII 大小写处理，以及 UTF-8 码点操作和 Base64 编解码。切片、拆分和分区只返回视图，原字符串需在视图使用期间保持有效。
- `json`、`process` 和 `feature` 提供 JSON 读写、参数解析、子进程管理和特性开关。
- JSON 编解码使用随 Common 分发的 nlohmann/json 3.12.0。`<common/json/codec.h>` 提供 `XOS::Common::Value` 的读写接口，使用上游 API 时可直接包含 `<common/json/nlohmann/json.hpp>`。[nlohmann/json 3.12.0](https://github.com/nlohmann/json/releases/tag/v3.12.0)
- 字符串格式化包含 `<common/format/format.h>` 后可直接调用 `XOS::Common::Format` 或写入输出迭代器的 `format_to`，字面量格式串在编译期检查。通过 `XOS::Common::Fmt` 访问随 SDK 分发的上游接口，按需包含 `<common/format/fmt/chrono.h>` 等扩展头。[{fmt} 12.2.1](https://github.com/fmtlib/fmt/releases/tag/12.2.1)
- `synchronization/` 直接提供 Abseil 的 `Mutex`、`CondVar`、`Barrier`、`BlockingCounter` 和 `Notification`。
- `container/` 在 `XOS::Common` 下提供 Abseil 内联向量、固定长度数组、哈希表、B 树和分块队列的类型别名。按需包含 `<common/container/sequence.h>`、`<common/container/swiss-table.h>` 或 `<common/container/btree.h>`。[Abseil 容器指南](https://abseil.io/docs/cpp/guides/container)
- `threading/` 提供同步的 `ParallelFor`、`ParallelForRanges`、`ParallelForEach` 和 `ParallelInvoke`。包含 `<common/threading/parallel.h>` 后，可在 `XOS::Common::Threading` 使用这些接口。回调和数据按引用借用，调用返回前会完成工作。默认使用串行后端。用 `--common_onetbb=y` 启用 oneTBB，可同时用 `--tbb_root=/path/to/oneTBB` 指定已有安装。`HasOneTbb()` 可查询实际后端。
- `metrics` 提供支持并发采样和一致快照的直方图。

`TaskRunner` 负责工作线程的创建和回收。用 `CreateSequencedTaskRunner()` 创建共享线程池的独立任务序列。同一序列的即时任务按接收顺序执行，两次回调之间可以更换工作线程。不同序列可以并行，共用线程池的待执行任务容量。需要固定线程时可使用单工作线程的 `TaskRunner`。关闭时停止接收任务，取消尚未到期的任务，排空已就绪的工作。`RunLoop` 在创建它的线程上调度任务，支持跨线程投递。`Quit` 丢弃待执行任务，`QuitWhenIdle` 执行完已就绪的任务后退出。

需要固定线程执行任务和定时器时，用 `<common/thread/task-thread.h>` 中的 `TaskThread::Start()`。返回成功后，可通过线程对象投递任务，或把 `GetTaskRunner()` 复制给其他线程。任务和定时器回调运行在同一个工作线程，可通过 `TaskThread::CurrentTaskRunner()` 和 `TaskThread::CurrentTimer()` 取得该线程的入口。定时器指针借用自事件循环，应在工作线程上使用。

`RequestStop()` 关闭队列并唤醒工作线程，默认排空请求时已经就绪的任务。用 `StopMode::DISCARD_PENDING` 可丢弃所有未领取的任务。两种模式都会取消未领取的定时器，并允许当前回调执行完毕。`Stop()` 请求停止后等待线程退出。工作线程可自行请求停止，等待回收由外部线程完成。

`TryPostCancelable` 和 `TryPostCancelableAt` 返回可以跨线程使用的 `TaskTicket`。`Cancel()` 成功后立即归还队列容量，并在队列锁外释放回调捕获。消费者一旦取得任务，取消就会返回 `false`。票据析构时任务继续保留。

`WaitableEvent::WaitMany` 可等待多个事件，`WaitManyUntil` 接受单调时钟截止时间。多个事件已有待领取信号时，返回输入中索引最小的事件。一次等待只消耗选中事件的自动重置信号。手动重置信号可唤醒所有已登记的等待，随后调用 `Reset()` 会清除待领取信号，已交付的唤醒仍有效。

在目标序列中调用 `WaitableEventWatcher::StartWatching()`，可在该序列异步接收一次事件信号。`RunLoop`、`AppleRunLoop`、`WindowsRunLoop` 和 `PosixIoRunLoop` 提供 `GetTaskRunner()`，线程池提供 `CreateSequencedTaskRunner()`。开始监听时预留队列容量，队列已满会返回 `std::errc::no_buffer_space`。`StopWatching()` 可撤销尚未开始执行的回调。事件销毁后，已投递的回调仍可执行，此时传入的指针只能用来辨别来源。若事件销毁时尚未触发，用 `StopWatching()` 释放预留槽位。

从当前任务序列调用 `PostTaskAndReply` 或 `PostTaskAndReplyWithResult`，把工作交给 `TaskRunner` 或 `SequencedTaskRunner`，完成后在调用方的序列执行回执。回执目标可以传入 `SequencedTaskRunner` 句柄或所属线程的 `RunLoop`。接受任务前会预留回执槽位，任一队列已满时返回 `std::errc::no_buffer_space`。后台任务取消或抛出异常时释放未发布的回执，关闭回执队列也会释放尚未发布的回执。工作票据只在后台任务被领取前可取消。结果直接构造在回执存储中，可按值转移移动专用对象，也可在回执调用期间按常量引用读取。

用 `BindPostTask(runner, callback)` 把带参数的一次性或重复回调转交给指定序列。调用包装后的回调会异步投递。可移动值转入任务，常量引用复制到任务自己的存储中。`GetTaskRunner()` 返回可跨线程使用的句柄，循环销毁后句柄会拒绝投递。包装器尽量在目标序列释放未运行的回调，队列拒绝或丢弃任务时按既有队列规则释放捕获。

将 `WeakPtrFactory<T>` 声明为对象的最后一个成员，可在其他成员析构前使已签发的 `WeakPtr<T>` 失效。用 `BindWeakOnce` 或 `BindWeakRepeating` 投递已绑定参数的成员调用，接收对象失效后回调会跳过方法调用。首次访问将引用绑定到执行序列。同一个序列可以换工作线程，读取目标、转换到基类以及主动失效需发生在该序列。跨线程可复制引用或用 `MaybeValid()` 查询失效提示，访问对象时仍需在所属序列调用 `Get()`。

`CancelableOnceCallback` 和 `CancelableRepeatingCallback` 的 `GetCallback()` 可签发多个可撤销的调用句柄。`Cancel()`、`Reset()` 和析构会使旧句柄跳过执行。一次性句柄中第一个成功调用会消费目标，并使同代的其余句柄失效。所有者和调用操作须在创建序列上，句柄可跨序列传递和释放。需要立即从队列移除待执行任务时，可使用 `TaskTicket`。

用 `BarrierClosure` 在固定数量的参与者都报告完成后触发回调，用 `BarrierCallback<T>` 同时收集各参与者的结果。两种句柄均可复制到不同线程，最后一次有效调用在该线程执行一次完成回调。计数为零时在创建线程立即完成。类型化结果按值保存，完成时转移结果向量。传入可移动的非常量引用时会移走原值。

用 `TaskTraits` 为单个任务或整个任务序列设置优先级。`USER_BLOCKING`、`USER_VISIBLE` 和 `BEST_EFFORT` 按加权轮次竞争同组工作线程。只有已经到期、可以领取的任务参与竞争。竞争期间每轮各优先级最多领取 8、4、1 个任务，持续就绪的后台任务也能推进。同优先级按截止时间和投递顺序领取。用 `TaskRunnerOptions` 为 `may_block_` 任务配置独立线程数和待执行容量。未配置该组时，请求阻塞任务或序列会返回 `std::errc::operation_not_supported`。

可通过 `compensation_workers_` 和 `blocking_compensation_workers_` 分别启用两个组的阻塞补偿。在池内用 `ScopedBlockingCall` 标记不占用 CPU 的等待。`WILL_BLOCK` 立即允许补偿，`MAY_BLOCK` 在 `may_block_threshold_` 后生效。嵌套标记只占一个补偿槽位，内层 `WILL_BLOCK` 会立即升级外层标记。额外线程按需创建，标记退出后并发额度恢复，闲置线程留在组内供后续复用。未启用补偿的工作组和池外线程会忽略标记。

`Close()` 在两个工作组同时停止接收任务，并应用 `TaskTraits::shutdown_behavior_`。默认的 `BLOCK_SHUTDOWN` 排空在截止时刻已经到期的任务，未来的任务会被取消。`SKIP_ON_SHUTDOWN` 和 `CONTINUE_ON_SHUTDOWN` 都取消尚未被领取的任务。从外部线程调用 `Shutdown()` 会等待应当排空的工作，以及已经领取的 `BLOCK_SHUTDOWN` 和 `SKIP_ON_SHUTDOWN` 任务。`CONTINUE_ON_SHUTDOWN` 任务可以在 `Shutdown()` 返回后继续运行，销毁池时会回收所有工作线程。工作线程可调用 `Close()`，在池自己的工作线程调用 `Shutdown()` 会返回 `std::errc::resource_deadlock_would_occur`。

用 `TaskEnvironment` 测试延时任务。从 `GetRunLoop()` 取得可注入的普通 `RunLoop` 接口，再用 `TryPostDelayed` 或 `TryPostCancelableDelayed` 按该循环的时钟投递。需要绝对截止时间时，用 `RunLoop::NowTicks()` 计算。`AdvanceClock()` 只移动虚拟时钟，`RunUntilIdle()` 只执行当前已到期的任务，`FastForwardBy()` 逐个经过截止时间并执行到期任务。驱动方法可指定最多执行的回调数，超限时返回 `std::errc::resource_unavailable_try_again`，下一项仍留在队列。虚拟时间的作用域是该环境的单线程循环。

`OneShotTimer` 和 `RepeatingTimer` 可绑定 `RunLoop` 或 `EventLooper`。定时器沿用所属循环的时钟，支持 `TaskEnvironment` 的虚拟时钟。`Reset()` 从当前时刻重新计算已有等待，复用队列槽位。`Stop()` 和析构取消待执行的回调。重复定时器从实际派发时刻开始计下一次间隔，跳过已经错过的周期。其 `RepeatingCallback` 共享可调用对象，支持移动专用捕获，复制回调句柄时只增加引用计数。定时器的操作和析构都在循环所属线程进行。若从其他线程请求退出循环，被丢弃的任务捕获会在请求退出的线程上释放。

`<common/thread/event-looper.h>` 提供 `XOS::Common::EventLooper`。在 GUI 所属线程上用 `Create(EventLooper::Mode::HOST)` 接入，由宿主消息循环分发任务和定时器。OpenHarmony / HarmonyOS 的 ArkTS 应用从原生回调取当前线程的 `napi_env`，调用 `<common/thread/backend/harmony/event-looper.h>` 中的 `CreateHarmonyEventLooper(env)`。普通工作线程用 `Mode::TASKS`，在任务信号或最近的定时器截止时间到来时醒来。要自行驱动系统消息或监听文件描述符时，用默认的 `Mode::OWNED` 和 `Run()`。不支持的原生模式返回 `operation_not_supported`。

每个线程可注册一个 `EventLooper`。线程内用 `EventLooper::Current()` 访问循环，用 `CurrentTaskRunner()` 取得可跨线程使用的投递句柄。包含 `<common/timer/timer.h>` 后，可通过 `Timer::Current()` 取得该线程的定时器并调用 `SetTimeout()`、`SetInterval()` 和 `Cancel()`。循环负责在到期时调用 `Tick()`。独立创建的 `Timer` 仍可手动驱动。

在 Win32 上，跨线程投递和线程池定时器到期均通过 `PostMessageW()` 唤醒消息专用窗口，回调在窗口所属线程执行。macOS 通过 `NSTimer` 唤醒 AppKit 的 RunLoop。iOS、tvOS、watchOS 和 visionOS 使用 `CFRunLoopTimer`。Linux 和 Android / Wear OS 的独立循环结合 `epoll` 的等待超时与 `eventfd` 唤醒，宿主模式用 `timerfd` 表示最近截止时间。Linux X11 和 Wayland 把 `GetHostDescriptor()` 加到显示连接的同一组等待描述符中，并在就绪后调用 `DispatchHostEvents()`。Android / Wear OS 将该描述符注册到当前线程已有的 `ALooper`。尚未创建 `ALooper` 的线程返回 `operation_not_supported`。OpenHarmony 宿主模式通过 Node-API 线程安全函数将唤醒送回 ArkTS 所在线程，环境退出时关闭队列。BSD 和 OpenHarmony 的独立循环使用 `poll` 和非阻塞唤醒管道。Linux、Android、OpenHarmony 和 BSD 的独立循环支持 `WatchDescriptor()`。

在 Apple 宿主的 UI 线程上创建 `AppleRunLoop`，再通过宿主现有的事件循环驱动任务。跨线程投递、事件交付和任务回执都能唤醒宿主。延时任务由原生计时器调度，每轮只执行一批任务，以让宿主继续处理事件。直接调用适配器的线程须在销毁前退出，`GetTaskRunner()` 句柄可以继续留在其他线程并安全拒绝后续投递。接口位于 `<common/thread/backend/apple/run-loop.h>`。

在 Win32 宿主线程上创建 `WindowsRunLoop`，由宿主通过 `DispatchMessageW` 驱动其消息专用窗口。任务投递、事件交付和回执共享唤醒消息。消息队列短时满载时会自动重试，连续任务分批让出处理机会，延时任务到达单调时钟截止时间后才可运行。`Quit()` 丢弃队列中的工作，`QuitWhenIdle()` 只排空关闭时已就绪的任务，宿主继续处理自己的消息。依赖 `common` 的目标可用 `COMMON_HAS_WINDOWS_RUN_LOOP` 检查接口可用性。接口位于 `<common/thread/backend/windows/run-loop.h>`。

在 Windows I/O 线程上创建 `WindowsIoRunLoop`，用 `RegisterHandle()` 注册支持重叠 I/O 的句柄，再用 `Submit()` 发起原生请求。回调在 `Run()` 所在的线程接收完成包中的字节数和系统错误。调用方保留句柄所有权，缓冲区可由回调捕获并保留到完成包出队。`Cancel()` 针对单个请求，回调仍会收到取消和正常完成竞争后的实际结果。`Quit()` 停止接收任务和请求，取消并排空余下的原生请求，再释放待派发的回调。可通过 `COMMON_HAS_WINDOWS_IO_RUN_LOOP` 检查接口可用性，通过 `GetTaskRunner()` 获取跨线程任务句柄。接口位于 `<common/thread/backend/windows/io-run-loop.h>`。

以下示例从调用方已经以 `FILE_FLAG_OVERLAPPED` 打开的 `file` 读取数据。`buffer` 生命周期覆盖整个循环。

```cpp
std::array<char, 4096> buffer{};
XOS::Common::WindowsIoRunLoop loop(16, 1, 1);
if (const auto registration = loop.RegisterHandle(file); registration) {
    const auto request = loop.Submit(
        registration.GetValue(),
        [&buffer](HANDLE handle, OVERLAPPED& operation) noexcept -> std::error_code {
            if (ReadFile(handle, buffer.data(), static_cast<DWORD>(buffer.size()), nullptr,
                         &operation)) {
                return {};
            }
            const auto error = GetLastError();
            return error == ERROR_IO_PENDING ? std::error_code{} :
                   std::error_code(static_cast<int>(error), std::system_category());
        },
        XOS::Common::WindowsIoRunLoop::CompletionCallback(
            [&](XOS::Common::WindowsIoRunLoop::Completion result) {
                if (!result.error_) {
                    // Consume buffer[0..result.bytes_) here.
                }
                loop.Quit();
            }));
    if (request) {
        loop.Run();
    }
}
```

`WindowsIoRunLoop::RegisterJobObject()` 可在同一完成端口接收 Job Object 的进程加入、退出、活动进程归零等通知。`WindowsJobNotification::ProcessId()` 只解码带进程 ID 的消息，原始消息和值仍可直接读取。循环保留一份 Job 句柄，直到注销或关闭。`UnregisterJobObject()` 会立即撤销回调，已经排队的旧消息会被丢弃。系统缺少解绑能力时返回 `std::errc::operation_not_supported`。系统按尽力原则投递通知，等待特定进程退出仍应使用进程句柄。[Windows Job Object 完成通知](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-jobobject_associate_completion_port)

在负责 I/O 的线程上创建 `PosixIoRunLoop`，用 `Watch` 注册非阻塞管道或套接字后调用 `Run`。Apple 平台使用 `kqueue`，Linux 和 Android 使用 `epoll` 与 `eventfd`，BSD 和 OpenHarmony 构建使用 `poll` 和带 close-on-exec 的非阻塞唤醒管道。原生队列不支持的描述符也通过 `poll` 等待，例如 Linux 上的普通文件。用 `Unwatch` 主动移除监听，或用 `WatchMode::ONCE` 在首次回调前自动释放名额，让回调能够当场重新注册。事件循环持有描述符副本，回调收到的描述符在本次调用期间有效。其他线程可以用 `GetTaskRunner()` 投递和取消任务，或通过 `Quit` 唤醒并关闭循环。依赖 `common` 的目标可用 `COMMON_HAS_POSIX_IO_RUN_LOOP` 检查接口可用性。

用 `TraceRecorder` 创建容量固定的进程内记录器。在同一个线程内用 `Begin` 记录作用域耗时，用 `RecordInstant` 记录瞬时事件，用 `RecordCounter` 采样整数指标。`ExportChromeTrace()` 导出 JSON，`ExportPerfettoTrace()` 导出可直接导入 Perfetto 的 `.pftrace` 二进制快照。两种格式都记录缓冲区覆盖次数。同步作用域应按内层到外层的顺序结束，存在交叉区间时二进制导出返回 `std::errc::operation_not_supported`。接口位于 `<common/diagnostics/trace-recorder.h>`。[Perfetto TrackEvent 生成说明](https://perfetto.dev/docs/reference/synthetic-track-event)

用 `<common/files/enumerator.h>` 的 `FileEnumerator::Open()` 打开目录，逐次调用 `Next()`。成功返回空 `optional` 表示枚举结束。可按原生文件名通配符和条目类型筛选。`MATCH_ONLY` 对根目录应用通配符，并读取匹配目录内的所有选定条目。`ALL` 进入每个普通子目录，并在每层应用同一通配符。浅层列表可启用 `names_only_` 跳过元数据查询。默认遇到读取错误会结束枚举并返回错误，可用 `ErrorPolicy::SKIP` 跳过有问题的条目。递归深度可配置，默认最多进入 64 层。[Chromium 文件枚举接口](https://chromium.googlesource.com/chromium/src/+/HEAD/base/files/file_enumerator.h)

递归从已打开的父目录句柄相对打开子目录。符号链接和 Windows 重解析点可作为条目返回，遍历会停在链接本身。返回路径保留根路径的写法，目录重命名或修改后路径可能失效。Android `content://` URI 返回 `std::errc::operation_not_supported`。

`<common/files/file.h>` 的 `File::Open()` 返回独占持有原生句柄的文件对象。`Read()` 和 `Write()` 维护逻辑位置，`ReadAt()`、`WriteAt()` 和 `SetLength()` 保留该位置。读写直接使用调用方的缓冲区，返回本次处理的字节数。调用方可据此处理短读和短写。`Duplicate()` 引用同一个已打开的文件，并复制一份独立的逻辑位置。追加模式下，每次 `Write()` 由内核定位到文件末尾。`WriteAt()`、`Seek()` 和 `SetLength()` 在追加模式下返回 `std::errc::operation_not_supported`。[Chromium POSIX 文件实现](https://chromium.googlesource.com/chromium/src/+/refs/heads/main/base/files/file_posix.cc)

`ReadBestEffort()`、`ReadAtBestEffort()`、`WriteBestEffort()` 和 `WriteAtBestEffort()` 会继续处理短传输，直到缓冲区完成、读取到 EOF 或出现错误。`FileTransfer` 同时保留已传输字节数和终止错误，`IsComplete()` 可检查是否完整传输。顺序操作按实际字节数更新位置，定位操作保留位置。追加模式每次重试都是一次独立的原生追加。[Chromium 文件传输契约](https://github.com/chromium/chromium/blob/main/base/files/file.h)

Wine 的追加实现会先读取文件长度，再按该偏移写入。为避免并发追加覆盖数据，Common 在 Wine 上打开追加模式时返回 `std::errc::operation_not_supported`。[Wine 11.0 文件实现](https://raw.githubusercontent.com/wine-mirror/wine/wine-11.0/dlls/ntdll/unix/file.c)

`File::GetInfo()` 从已打开的句柄读取大小及 Unix 微秒时间戳。文件系统没有提供真实创建时间时，`creation_time_` 为空。`File::SetTimes()` 更新访问和修改时间，写入精度取决于文件系统。普通写入句柄可以直接调用，其他句柄可在打开时选择 `write_attributes_`。

`File::Lock()` 可尝试获取共享或独占整文件锁，竞争时立即返回 `std::errc::resource_unavailable_try_again`。POSIX 锁由进程持有，只对参与锁协议的读写者有效。进程关闭指向同一文件的任意描述符都会释放其锁。Windows 的锁通过原句柄释放，对普通文件 I/O 生效。缺少锁能力的平台返回 `std::errc::operation_not_supported`。[Chromium 文件锁契约](https://github.com/chromium/chromium/blob/main/base/files/file.h) · [Windows 字节范围锁](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-lockfileex)

`ReadFile()` 使用同一文件句柄直接读入结果缓冲区，文件在读取期间增长时仍会检查大小上限。`WriteFileAtomically()` 在私有中转目录流式写入，写入失败后会拒绝发布。发布前会刷盘并关闭中转文件。

`MappedFile` 支持只读、共享写入和写时复制。可按路径映射整个文件，也可转移已打开的 `File` 并映射任意字节区间。`READ_WRITE_EXTEND` 需要显式区间，按需扩展文件。调用方须协调扩展与其他写入或截断。已有稀疏区域的空间预留能力取决于文件系统和平台后端。共享写入可调用 `Flush()` 同步数据与元数据。扩展先于映射，映射失败时文件可能已经扩展。[Chromium 文件映射接口](https://github.com/chromium/chromium/blob/main/base/files/memory_mapped_file.h)

`MappedFile::Access::READ_CODE_IMAGE` 以 Windows PE 的虚拟布局映射整个文件，供预取和只读访问。大小上限按 PE 的 `SizeOfImage` 检查，返回前验证整个区间属于可读、不可执行的原生映像页。分段映射返回 `std::errc::invalid_argument`。无法提供该保护的运行时返回 `std::errc::operation_not_supported`，包括其他操作系统和当前 Wine 后端。[Chromium PE 映射实现](https://github.com/chromium/chromium/blob/main/base/files/memory_mapped_file_win.cc) · [Windows 映像映射属性](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-createfilemappingw)

`SharedMemoryRegion::Create` 创建生产者可写的区域。在 visionOS、watchOS、iOS 和 Android 等 POSIX 目标上，可用 `Create(size, stagingDirectory)` 传入应用私有缓存目录，临时文件在创建完成后立即删除，映射继续有效。显式目录在 Windows 上返回 `std::errc::operation_not_supported`。`DuplicateReadOnlyHandle` 返回可通过操作系统传递的只读句柄。接收方先核对协议中的长度，再用自身进程中的句柄调用 `ImportReadOnly`。进程间同步由调用方负责。映射在区域句柄关闭后仍可继续使用。使用 `ReadFile` 时传入业务允许的字节上限。

`TryCaptureStackTrace` 返回捕获到的栈帧数。Windows 使用系统栈回溯，Apple 平台和 glibc Linux 使用 `backtrace`，musl Linux 和 Android 使用工具链提供的 `_Unwind_Backtrace`。当前构建没有接入栈回溯后端时，返回 `std::errc::operation_not_supported`。

用 `<common/numerics/secure-random.h>` 的 `FillRandomBytes()` 将系统安全随机字节直接写入调用方的缓冲区。`RandomBelow()` 和 `RandomIntInclusive()` 使用拒绝采样消除取模偏差。Windows 使用 BCrypt，Apple 平台使用 CommonCrypto，BSD 使用 `arc4random_buf`。Linux 和 Android 优先使用 `getrandom`，旧内核回退到随机设备时会先确认设备身份并等待内核熵就绪。没有安全随机源的平台返回 `std::errc::operation_not_supported`。[Chromium 随机数接口](https://chromium.googlesource.com/chromium/src/+/HEAD/base/rand_util.h)

`<common/uuid/uuid.h>` 提供 `Uuid1()`、`Uuid3()`、`Uuid4()`、`Uuid5()`、`Uuid6()`、`Uuid7()` 和 `Uuid8()`，以及整数分段、字段、混合小端字节、十六进制和 URN 转换。`WriteLowercase()` 可直接写入调用方的 36 字符缓冲区。`Uuid7()` 在本进程内保持生成顺序。`GetUuidNode()` 优先使用可用的硬件地址，访问不到时生成随机组播节点。原有 `<common/types/uuid.h>` 仍可包含 `XOS::Common::UUID`。[Python `uuid`](https://docs.python.org/zh-cn/3/library/uuid.html) · [RFC 9562](https://www.rfc-editor.org/rfc/rfc9562.html)

`<common/random/random.h>` 的 `XOS::Common::Random::Generator` 支持固定整数种子、状态保存和恢复、无偏整数范围、有放回加权抽样、无放回抽样、原地洗牌和概率分布。固定整数种子的 MT19937 输出与 Python 对齐。模拟用 `DefaultGenerator()` 默认按线程持有状态，安全用途用 `SystemRandom` 或 `<common/numerics/secure-random.h>`。[Python `random`](https://docs.python.org/zh-cn/3/library/random.html)

`Process::Launch` 接收可执行文件路径和独立的 UTF-8 参数，直接启动子进程。`WaitUntil` 使用单调时钟，超时返回 `std::errc::timed_out`，正常退出码和 POSIX 终止信号可分别读取。调用 `Detach` 或销毁对象后，子进程可以继续运行，POSIX 后端会回收由它负责的子进程。Apple 移动平台的通用子进程启动返回 `std::errc::operation_not_supported`。Android 后端通过 `fork` 和 `execve` 支持 API 21 起的子进程启动，并将启动错误传回父进程。程序实际退出 127 时仍可通过等待接口读到原始退出码。[Bionic 启动实现](https://android.googlesource.com/platform/bionic/+/main/libc/bionic/spawn.cpp)

进程后端位于 `common/process/backend/`。Windows 的进程句柄、Android 的启动错误回传、Linux 的进程描述符和 macOS 的环境读取分别在各自目录。共享的 POSIX 参数、等待和回收逻辑位于 `posix/`，没有通用子进程启动能力的平台使用 `unsupported/`。

`<common/process/subprocess.h>` 提供 `XOS::Common::Subprocess::Run`、`Call`、`CheckCall`、`CheckOutput` 和 `Popen`。通过 `RunOptions` 传入工作目录、替换环境、标准输入和超时。标准流可以继承、使用管道、重定向到空设备或借用文件句柄，标准错误也可以合并到标准输出。默认按字节读写，设置 `text_` 后使用 UTF-8 并把捕获的换行统一为 LF。

`Popen::Communicate()` 会同时处理输入和两条输出流，超时后可继续读取已保留的输出。`Run()` 遇到超时会终止并回收子进程，错误对象包含已捕获的字节。`RunShell()` 和 `Popen::StartShell()` 显式调用系统 Shell，命令按 Shell 语法解析。常规 `Run()` 和 `Popen::Start()` 接收独立参数。[Python subprocess](https://docs.python.org/3/library/subprocess.html)

```cpp
#include <common/strings/split.h>
#include <common/strings/transform.h>

const std::string_view text = "  level=info  ";
const auto [key, separator, value] = XOS::Common::Partition(XOS::Common::Strip(text), "=");
const auto line = XOS::Common::Replace(text, value, "debug");
```

### 路径与高层文件操作

`<common/path/path.h>` 的 `XOS::Common::Path` 接受字符串字面量、`std::string`、`std::string_view` 和 `std::filesystem::path`。路径文本结果使用 `std::string`。Windows 窄字符串使用 UTF-8，POSIX 保留文件系统字节。`Join()` 可混用这些输入，`SplitRoot()` 返回驱动器、根和尾部。`NormPath()` 只处理拼写，`RealPath()` 访问文件系统。`RealPath(path, true)` 要求每个组件能解析，`RealPathMode::ALLOW_MISSING` 只放行不存在的组件。`CommonPrefix()` 是文本前缀，判断共同路径组件用 `CommonPath()`。[Python `os.path`](https://docs.python.org/3.14/library/os.path.html)

`<common/files/shutil/shutil.h>` 的 `XOS::Common::Shutil` 接受同样的路径参数，文件操作返回原生 `std::filesystem::path` 或 `std::error_code`。`CopyFileContents()` 对应 `shutil.copyfile()`，使用这个名称可避开 Windows 的 `CopyFile` 宏。`CopyFileObj()` 支持 Common 文件句柄和 C++ 流，按块传输。`CopyTree()` 支持忽略规则、复制回调、合并目录和链接处理。内置 ZIP/TAR 归档使用系统 BSD tar，系统归档器不可用时返回 `operation_not_supported`。解包先写入私有暂存目录，发布普通文件和目录前检查目标链接。自定义归档格式可以注册自己的读写回调。[Python `shutil`](https://docs.python.org/3.14/library/shutil.html)

`<common/files/tempfile/tempfile.h>` 的 `XOS::Common::TempFile` 接受目录、前缀和后缀。`MkSTemp()` 和 `MkDTemp()` 独占创建，由调用方删除。`NamedTemporaryFile()` 支持关闭时删除、析构时删除及保留三种模式。`TemporaryFile()` 在 POSIX 上立即取消链接，在 Windows 上由系统关闭最后一个句柄时删除。`SpooledTemporaryFile()` 在超过指定大小或借出底层文件时保留内容及当前位置并转存磁盘。临时文件接口使用二进制数据，废弃的 `MkTemp()` 返回 `operation_not_supported`。[Python `tempfile`](https://docs.python.org/zh-cn/3/library/tempfile.html)

`<common/files/filecmp/filecmp.h>` 的 `XOS::Common::FileCmp` 提供 `Cmp()`、`CmpFiles()`、`ClearCache()` 和 `DirCmp`。浅比较使用类型、大小和修改时间，并可复用有上限的比较缓存。深比较每次按块读取当前内容，可识别时间戳未变化的写入。`DirCmp` 提供目录名分类、文件比较、公共子目录和三种报告范围。可用 `DirOptions::shallow_` 启用逐字节文件比较。[Python `filecmp`](https://docs.python.org/zh-cn/3/library/filecmp.html)

### 跨平台验证

发布前应在每个目标系统运行 Common 回归测试。交叉编译和链接用于检查构建兼容性。平台缺少底层功能时，共用接口应保持可调用，并通过约定的空实现或 `std::errc::operation_not_supported` 表达该平台的行为。

Common 在 [platform.lua](common/platform.lua) 统一选择进程、事件循环和系统库。优先使用 xmake 自带的目标平台。使用 `-p cross` 时，用 `--target_os` 指明目标系统，并配置匹配的编译器和 SDK。单独指定系统名不会切换编译器的目标 ABI。

| 目标系统 | 构建与能力边界 |
| --- | --- |
| Windows、macOS、Linux | 分别使用 Win32、Apple Run Loop 和 Linux epoll 后端 |
| Android、Wear OS | 使用 Android NDK、ALooper 和 epoll。应用进程权限由系统决定 |
| iOS、iPadOS、watchOS、tvOS、visionOS | iPadOS 使用 iOS 后端。主循环由系统驱动，启动子进程返回不支持 |
| HarmonyOS、OpenHarmony | 使用 Harmony SDK，接入宿主事件循环时需要当前线程的 `napi_env` |
| FreeBSD、NetBSD、OpenBSD、DragonFly BSD、BSD、Solaris、AIX、Haiku、Cygwin | 使用 POSIX 进程和自有的 poll 事件循环，未提供宿主 GUI 消息桥接。需要目标端 C++20、线程和 Abseil |
| Emscripten、WASI、Generic | 使用不依赖 Abseil 的精简版本，需要宿主式 C++20 标准库。未识别的交叉目标也进入 Generic |

精简版通过公共宏 `COMMON_PORTABLE` 和 CMake 变量 `XOSCommon_PORTABLE` 标识。包含路径处理、UTF-8、日期时间、UUID 和手动调用 `Timer::Tick()` 的定时器。没有原生线程池和系统事件循环，`Process::Launch()` 返回不支持。Emscripten 使用虚拟文件系统，WASI 和 Generic 的 `File::Open()` 与原子写入返回不支持。WASI 使用无异常 ABI，省略 JSON 和依赖异常的字符串接口。按安装目录中实际导出的头文件使用。

以下命令检查平台映射，并分别运行构建树和已安装 SDK 的测试。WebAssembly 测试需要 Node.js，`EMSCRIPTEN` 指向包含 `emcc` 的目录，`WASI_SDK` 指向提供 Preview 1 工具链的 SDK。

```sh
xmake lua benchmark/common/platform-check.lua
python3 benchmark/run-clean.py -y --common_only=y -m release -p cross -a arm64 --toolchain=clang --target_os=generic -- python3 benchmark/common/run-portable.py
python3 benchmark/run-clean.py -y --common_only=y -m release -p wasm -a wasm32 --sdk="$EMSCRIPTEN" -- python3 benchmark/common/run-portable.py --cmake-toolchain="$EMSCRIPTEN/cmake/Modules/Platform/Emscripten.cmake"
python3 benchmark/run-clean.py -y --common_only=y -m release -p cross -a wasm32 --toolchain=wasi --target_os=wasi --sdk="$WASI_SDK" -- python3 benchmark/common/run-portable.py --cmake-toolchain="$WASI_SDK/share/cmake/wasi-sdk-p1.cmake"
```

桌面系统可在目标系统上用以下命令运行 Common 的完整回归。Common 测试入口为 `benchmark/common/tests/main.cc`。

```sh
python3 benchmark/run-clean.py --common_only=y -m release -- xmake test common_tests/common
```

可逐个运行模块，以便定位失败。用 `--list-modules` 查看当前构建可运行的模块，用 `--module` 选择其中一个。

```sh
python3 benchmark/run-clean.py --common_only=y -m release -- sh -c 'xmake build common_tests && xmake run common_tests --list-modules'
python3 benchmark/run-clean.py --common_only=y -m release -- sh -c 'xmake build common_tests && xmake run common_tests --module strings'
```

发行验收可用 `python3 benchmark/common/release-check.py`。它先在独立进程中逐个验收模块，再运行完整的 Release 回归。随后安装并移动 SDK，单独编译每个公开头文件，并从独立 CMake 工程运行链接测试。

使用 Clang 和同版本的 LLVM 工具可运行覆盖率验收。`coverage.txt` 和 `coverage.json` 汇总当前构建配置中有覆盖数据的 Common 自维护源码。`coverage-detail.txt` 包含执行次数及分支的两个结果，可用于定位具体缺口。`coverage-inventory.json` 列出有覆盖记录和未测量的文件，包括当前平台未编入的后端及没有独立运行记录的头文件。行、函数或分支未达到 100% 时命令以失败退出。各平台应在自己的构建配置与运行环境中采集数据。

```sh
python3 benchmark/common/coverage-check.py --output-dir build/common-coverage
```

桌面验收可加 `--window-tracking`，把窗口事件跟踪测试的执行记录合并进同一份报告。Linux 需要 Xvfb、twm 和 xdotool。

用 `xmake install -o <SDK目录> common` 安装后，把 Common SDK 和相同目标平台的 Abseil 安装前缀加入消费工程的 `CMAKE_PREFIX_PATH`。也可以分别设置 `XOSCommon_DIR` 和 `absl_DIR`，指向各自的 CMake 包目录。导入目标提供 C++20、公开头文件、平台宏和链接依赖。启用 oneTBB 构建的 SDK 还会查找目标平台的 oneTBB CMake 包。

```cmake
find_package(XOSCommon CONFIG REQUIRED)
target_link_libraries(your_app PRIVATE XOS::Common)
```

Common 回归对每种可运行的循环模式同时注册 32,768 个定时器，并由四个线程共投递 4,096 个任务。用 `xmake run event_looper_window_tests` 在有桌面会话的 macOS 或 Windows 运行窗口测试。macOS 进入 AppKit 的事件跟踪模式并打印投递延迟和定时器到期偏差。Windows 通过 `SC_MOVE` 和 `SC_SIZE` 进入系统模态循环，要求投递和定时器均在循环退出前执行。Linux 构建同名目标后，使用 [run-window-tracking.sh](benchmark/common/tests/thread/linux/run-window-tracking.sh) 指定测试二进制。脚本在独立 Xvfb 会话中用窗口管理器拖动 X11 窗口，统计鼠标按住期间执行的任务和定时器回调。

Android、OpenHarmony、iOS、watchOS、tvOS 和 visionOS 也提供 `common_tests` 构建目标。交叉编译后，在对应模拟器或设备环境中运行测试。Android 和 Wear OS 使用同一套 NDK 后端。运行 Android 原生测试需要同 ABI 的 `libc++_shared.so`、有执行权限的目录，以及可写的 `TMPDIR`。Android 测试验证子进程启动失败、参数、等待和退出。Apple 移动平台测试检查子进程启动返回 `operation_not_supported`，并验证 Core Foundation 和 POSIX I/O 循环。跨进程共享内存测试目前在桌面 POSIX 平台运行。

为 Apple Watch 的 `arm64_32` 设备目标构建 Common 和回归程序时，可指定 watchOS 9.0 作为部署下限。为 Apple Silicon 上的 watchOS 模拟器构建时，用 `-a arm64 --appledev=simulator`。为支持 64 位应用的 watchOS 26 设备构建时，用 `-a arm64 --target_minver=26.0`。

```sh
xmake f -p watchos -a arm64_32 --target_minver=9.0 --common_only=y
xmake build common_tests
```

iOS、tvOS 和 visionOS 的 `common_tests` 生成原生 `.app`，从应用沙盒执行同一套 Common 回归。独立 Xcode 工程链接对应平台的 `libcommon.a` 和 Core Foundation。把测试应用部署到真机时，使用目标设备的开发签名与配置描述文件。visionOS 的静态库和测试应用可使用 1.0 作为部署下限。

```sh
xmake f -c -p applexros -a arm64 --target_minver=1.0 --common_only=y -m release
xmake build common_tests
xmake install -o ./common-visionos-sdk common
```

在已启动的 Apple Vision Pro 模拟器上，可用以下命令构建、安装并运行回归套件。用 `xcrun simctl list devices booted` 查询设备 ID，并将它填入 `simulator_udid`。全部通过时，应用窗口显示 `All Common tests passed`，控制台输出 `COMMON_TESTS_PASSED`。

```sh
python3 benchmark/run-clean.py -p applexros -a arm64 --appledev=simulator \
    --target_minver=1.0 --common_only=y -m release -- sh -ec '
        xmake build common_tests
        xcrun simctl install "$1" "$NXR_TEST_RUN_DIR/build/applexros/arm64/release/common_tests.app"
        xcrun simctl launch --console --terminate-running-process "$1" io.nxr.common-tests
    ' common-simulator 'SIMULATOR-UDID'
```

运行 iOS 或 tvOS 模拟器时，分别改用 `-p iphoneos --target_minver=15.0` 或 `-p appletvos --target_minver=16.0`，并将安装命令的 `.app` 路径替换为当前构建的产物路径。Wear OS ARM64 回归使用 Android 目标 `-p android -a arm64-v8a`，在 Wear OS 模拟器或设备中执行。

## AV 音视频组件

`av` 提供本地视频播放、多层时间轴预览、无损合轨和剪辑混音导出。宿主链接 `add_deps("av")` 并包含 `<components/av/av.h>`。`audio` 现位于 `components/av/audio`，可独立链接，提供本地和 HTTP(S) 音频播放、多声轨混音及音频转码。 [AV 使用说明](components/av/README.md) · [Audio 使用说明](components/av/audio/README.md)

## Capture 采集组件

`capture` 提供屏幕和窗口截图、窗口 MP4 录制、摄像头 BGRA 帧和麦克风 PCM。使用 `--capture=y` 启用，宿主链接 `add_deps("capture")`。平台覆盖和授权接入见 [Capture 使用说明](components/capture/README.md)。

## ROF 只读文件系统

ROF 支持 zlib 压缩和原始存储。C++ 入口是 `rof.h`。应用可以直接打开归档，或通过单例挂载归档和本地目录，再使用统一的路径接口读取、查询属性、枚举和遍历文件。

```sh
xmake f --rof_only=y -m release
xmake build rof-pack
xmake run rof-pack pack ./assets --compress
xmake run rof-pack list ./assets.rof
xmake run rof-pack dump ./assets.rof ./restored-assets
```

完整命令、C++ 示例、安装与发布方式见 [ROF 使用说明](components/rof/README.md)。

## Nerion 使用指南

[场景与 Mesh](#2-创建场景相机和-mesh) · [调用渲染](#3-调用渲染) · [材质和阴影](#4-选材质贴图光照和阴影) · [后处理开关](#6-打开暂停和清除后处理) · [Jolt 物理](#7-jolt-物理) · [多 View 和 Skia](#8-多-viewskia-hud-和导出) · [拾取与数据操作](#10-鼠标拾取和空间辅助)

### 1. 链接库并准备渲染器

在本仓库的应用目标里用 `add_deps("nerion")` 链接模块。启用 Nerion 的构建选项见 [构建和测试](#构建和测试)。

```lua
target("my_app")
    set_kind("binary")
    set_languages("cxx20")
    add_files("main.cc")
    add_deps("nerion")
target_end()
```

`Isolated` 是应用入口。直接创建 `Isolated renderer;` 可离屏渲染。窗口版由宿主提供 `Surface`、物理像素尺寸与缩放比例。macOS 和 iOS 用 `AppleLayerSurface()` 包装 `CAMetalLayer`，Windows 用 `Surface::Borrow(SurfaceKind::WIN32_WINDOW, hwnd)`，Android 用 `Surface::Borrow(SurfaceKind::ANDROID_WINDOW, nativeWindow)`。Linux 用 `Surface::BorrowX11(display, window)` 或 `Surface::BorrowWayland(display, wlSurface)`。借用的句柄应保持有效，直到调用 `DetachSurface()`。 [接入宿主](#接入宿主) · [各平台的原生窗口样例](benchmark/samples/surface/README.md)

默认启用后端自动选择。需要指定后端时设置 `IsolatedOptions::backend_` 为 `Backend::METAL`、`Backend::GLES` 或 `Backend::VULKAN`，再把选项传给构造函数。桌面 ANGLE 可指定 `angle_library_directory_`，Android 的 GLES 默认使用系统 EGL/GLES。Vulkan 用 `--vulkan=y` 启用。 [EGL / GLES 驱动绑定](#egl--gles-驱动绑定) · [Vulkan 图形路径](#vulkan-图形路径)

普通单场景的宿主帧回调只需调用 `renderer.Render(scene, camera)`。当窗口尺寸或缩放变化时先调用 `Resize(framebufferSize, pixelRatio)`。多图层项目用 `renderer.Root().AppendChild(view)` 建好树，再在帧回调里调用 `renderer.Render()`。摄像机、模型和绘制内容都可以沿用同一份应用代码。

### 2. 创建场景、相机和 Mesh

`Scene` 是场景树根。用 C++ 构造函数创建几何、材质和 Mesh，再用 `AppendChild` 挂到场景。父节点的平移、旋转和缩放会应用到子树。用 `visible_` 隐藏子树，用 `object->Remove()` 从当前父节点摘下它。透视相机适合普通 3D，正交相机适合平面预览、工程图和小地图。位置用本地坐标，欧拉旋转用弧度。 [场景 LOD 与相机图层](#场景-lod-与相机图层)

```cpp
#include <nerion/isolated.h>
#include <nerion/scene/camera/perspective.h>
#include <nerion/scene/group.h>
#include <nerion/scene/mesh.h>
#include <nerion/scene/primitives.h>
#include <nerion/scene/scene.h>
#include <memory>

using namespace XOS::Nerion;

auto scene = std::make_shared<Scene>();
auto camera = std::make_shared<PerspectiveCamera>();
camera->position_.Set(3, 2, 4);
camera->LookAt(0, 0, 0);

const auto geometry = std::make_shared<BoxGeometry>(1, 1, 1);
const MeshBasicMaterial blue{.color_ = {0.15f, 0.45f, 0.85f, 1}};
auto cube = std::make_shared<Mesh>(geometry, blue);
cube->position_.y_ = 0.5f;
cube->rotation_.y_ = 0.4f;
scene->AppendChild(cube);

Isolated renderer;
auto mainView = std::make_shared<SceneView>(scene, camera);
renderer.Root().AppendChild(mainView);
renderer.UpdateView(*mainView, {800, 600});
renderer.SavePng(*mainView, "scene.png");
```

场景树和 View Tree 使用同一套 DOM 操作。 `AppendChild(child)` 把节点移到当前父节点的末尾，已经挂在别处的节点会自动重挂。`InsertBefore(child, sibling.get())` 插到已有兄弟节点前，传入 `nullptr` 时追加。`ReplaceChild(newChild, *oldChild)` 在原位置替换节点并返回旧节点；`RemoveChild(*child)` 返回脱离父级的节点。

```cpp
auto group = std::make_shared<Group>();
scene->AppendChild(group);
group->AppendChild(cube);
auto removed = group->RemoveChild(*cube);
scene->InsertBefore(removed, group.get());

auto layers = std::make_shared<ViewGroup>();
renderer.Root().AppendChild(layers);
layers->AppendChild(mainView);  // Same View, same retained GPU image.
```

父节点通过智能指针持有子节点，`ParentNode()` 返回借用引用。移除节点后，手上仍有智能指针就可以继续编辑或重挂。View 挪到同一渲染器的另一个分组时保留绘制内容；合成使用新分组的布局和顺序。改变所需渲染尺寸或首次挂到另一个设备时，先调用 `UpdateView` 绘制该层。

- `Mesh` 绘制三角网格。可以直接构造 `BoxGeometry` 等形状，也可构造 `Geometry` 后用 `SetData` 提交顶点和索引。骨骼与 Morph 数据由带绑定的 Mesh 持有。 [内置几何体](#内置几何体) · [运行时修改顶点](#更新-geometry)
- `InstancedMesh` 在许多位置使用同一几何和材质。创建时给出容量，用 `SetTranslations()` 批量移动，用 `SetMatrices()` 一次提交位置、旋转和缩放，用 `SetCount()` 选择活跃实例。 [网格实例](#gltf-网格实例)
- `BatchedMesh` 把多种三角网格放到同一节点，所有实例共享材质，单独设置变换、颜色和可见性。 [混合几何批次](#混合几何批次)
- `Line` 画细线，可直接构造 `EdgesGeometry` 或 `WireframeGeometry`。配置宽度、虚线或世界单位时，把路径传给 `WideLineGeometry(points, topology)`，再构造 `Line2`。 [粗线与虚线](#粗线和虚线)
- `Points` 用于多点和点云，`Sprite` 用于随相机朝向的贴图，`Reflector` 用于平面镜。对于高斯资产，调用 `GaussianSplatLoader{}.Load(path)` 并将结果加入 Scene。 [点云](#点云) · [世界空间精灵](#世界空间精灵) · [3D Gaussian Splatting](#3d-gaussian-splatting)

下面把两个实例和一条虚线加到同一个 Scene。单个实例更新与批量更新都在提交前完成。实例矩阵按列主序传递。

```cpp
#include <nerion/renderable/instanced-mesh.h>
#include <nerion/renderable/line-2.h>
#include <nerion/renderable/wide-line-geometry.h>
#include <array>

const std::array translations{Vec3{-1, 0, 0}, Vec3{1, 0, 0}};
auto markers = std::make_shared<InstancedMesh>(
    std::make_shared<SphereGeometry>(0.18f), MeshMaterial{blue}, translations.size());
markers->SetTranslations(translations);
scene->AppendChild(markers);

const std::array path{PointVertex{{-1, 0, 0}}, PointVertex{{1, 0, 0}}};
LineMaterial stroke;
stroke.width_ = 4;
stroke.dashed_ = true;
stroke.antialias_ = true;
stroke.dash_size_ = 0.2f;
stroke.gap_size_ = 0.1f;
auto lineGeometry = std::make_shared<WideLineGeometry>(path, PrimitiveTopology::LINE_STRIP);
auto route = std::make_shared<Line2>(lineGeometry, stroke);
scene->AppendChild(route);
```

#### 视口坐标网格

在上面创建的场景里加一个 [Coordinate](components/nerion/renderable/coordinate.h)，默认就能看到 XY 地面和红、绿两条轴。Z 朝上的相机可直接用默认值。上例中方块的高度沿 Y 轴，选择 XZ 地面即可。

```cpp
#include <nerion/renderable/coordinate.h>

auto grid = scene->CreateChild<Coordinate>();
grid->SetPlanes(false, true, false);
grid->SetLineWidth(0.9f);
grid->grid_width_ = 0.65f;
grid->grid_color_ = 0x9099a8;
grid->x_color_    = 0xff3352;
grid->z_color_    = 0x2890ff;
grid->grid_alpha_ = 0.35f;
grid->axis_alpha_ = 0.85f;
grid->SetOpacity(0.8f);
renderer.UpdateView(*mainView, {800, 600});
```

- `SetPlanes(xy, xz, yz)` 可以任意组合三个局部平面。移动、旋转或缩放父节点时，网格跟随父节点。刻度随透视或正交相机缩放，在相邻十进制单位之间平滑切换。`max_distance_` 控制渐隐半径，`Reset()` 仅恢复默认半径 600。
- 颜色为 sRGB 的 `0xRRGGBB`。`SetLineWidth()` 一次设置全部线宽，也可以分别改 `grid_width_`、`x_width_`、`y_width_`、`z_width_`。单位是逻辑像素，按 View 的像素比例换算，正值限制在 0.1 到 8 个光栅像素，零隐藏对应线条。
- 正交相机和透视相机使用相同的屏幕线宽。线宽只需设置一次，移动相机、调整视场角或调用 `SetZoom()` 都无需重设。远处的网格会调整刻度和透明度，着色器始终沿投影线的法线测量宽度。
- `grid_alpha_` 和 `axis_alpha_` 分别控制网格与轴的不透明度，范围为 0 到 1。两者都乘以 `SetOpacity()` 和父节点的不透明度。`enabled_ = false` 暂停网格并保留平面选择，`visible_ = false` 隐藏整棵子树。
- 实时渲染时，Metal、GLES、Vulkan 和 D3D12 各自在片元着色器里计算线条的像素覆盖率。每个可见的坐标节点用一次绘制合成所有平面，复用临时颜色目标。关闭所有平面或整体透明时跳过这一绘制。网格读取场景深度，受写入深度的物体遮挡，不参与投影、反射捕获和离线积分。
- 网格生效时，所在 View 按可读取深度的规则使用单采样场景附件。线条抗锯齿独立生效。几何轮廓需要额外抗锯齿时可用 `scene->SetSsaa({.samples_ = 4})`。用静态 TAA 时，改动后调用 `mainView->ResetTaa()` 再更新。仅调用 `Compose()` 会沿用上次绘制的坐标、颜色和深度。

运行 `nerion_coordinate_tests <metal|gles|vulkan|d3d12> [图片目录] [ANGLE 库目录]` 检查线宽、透明度、遮挡、分块相机和多 View 合成。指定图片目录会导出默认 XY 视口、XZ 地面和三平面叠加的 PNG。

#### 编辑工具与射线拾取

把工具加到上面的 `scene`。只需要移动、旋转和缩放物体时，第一行创建 `Transformer` 的代码就够了。

```cpp
#include <nerion/renderable/transformer.h>
#include <nerion/renderable/axis.h>
#include <nerion/renderable/haft.h>
#include <nerion/renderable/cursor.h>
#include <nerion/renderable/bound-box.h>
#include <nerion/scene/query/raycaster.h>

auto tool = scene->CreateChild<Transformer>(cube);
tool->SetMode(Transformer::Mode::ALL).SetSize(100);

auto axis   = scene->CreateChild<Axis>(Vec3{-2, 0, 0}, Vec3{-2, 1, 0});
auto haft   = scene->CreateChild<Haft>(Vec3{2, 0, 0}, Vec3{0, 1, 0});
auto cursor = scene->CreateChild<Cursor>(Vec3{1, 0, 0});
auto bounds = scene->CreateChild<BoundBox>();
bounds->SetFromObject(*cube);
renderer.UpdateView(*mainView, {800, 600});
```

| 组件 | 操作与尺寸 | 射线返回的 `control_handle_` |
| --- | --- | --- |
| `Transformer` | 箭头沿局部轴移动，内侧圆点在平面移动，白点平行屏幕移动。彩色弧旋转，轴上圆点单轴缩放，蓝色外环整体缩放。默认半径 100 逻辑像素 | `MOVE_X` 等 14 个操作 |
| `Axis` | 黄色起点和绿色终点可分别移动，拖红线同时移动两端。默认端点直径 10 逻辑像素 | `AXIS_START`、`AXIS_TARGET`、`AXIS_LINE` |
| `Haft` | 沿传入方向滑动，拖动时显示红色基准环。默认长度 30 逻辑像素，读取 `position_` 获取新位置 | `HAFT` |
| `Cursor` | 红白十字光标，始终朝向相机。用 `SetPosition(x, y, z)` 移动，用 `radius_` 和 `width_` 调整逻辑像素尺寸 | 不参与拾取 |
| `BoundBox` | `SetBox(Box3{min, max})` 设置局部范围。白色虚线显示可见边，深灰虚线显示被遮挡的边。可改 `color_`、`hidden_color_`、`width_`、`dash_size_`、`gap_size_` | 不参与拾取 |

`SetMode()` 支持 `ALL`、`TRANSLATE`、`ROTATE` 和 `SCALE`。透视和正交相机都使用逻辑像素，缩放镜头无需重新设置尺寸。沿视线方向的轴仍有透视缩短，投影退化的操作不会抢占指针。轴的两个端点与包围盒的角点保持三维位置。所有工具都可用 `SetEnabled(false)` 暂停，也可用 `SetOpacity()` 调整透明度。

在窗口事件里传入相对于 View 左上角的逻辑坐标。按下命中时由宿主捕获该指针，暂停相机轨道操作。以下三个回调可以复用到 `axis` 和 `haft`。

```cpp
const PixelSize size{800, 600};
auto OnPress = [&](Vec2 p, std::uint64_t id) {
    if (!tool->PointerDown(*camera, size, p, id)) {
        return false;
    }
    renderer.UpdateView(*mainView, size);
    return true;
};
auto OnMove = [&](Vec2 p, std::uint64_t id) {
    if (tool->PointerMove(*camera, size, p, id)) {
        if (tool->Active() != ControlHandle::NONE) {
            bounds->SetFromObject(*cube);
        }
        renderer.UpdateView(*mainView, size);
    }
};
auto OnRelease = [&](std::uint64_t id) {
    if (tool->PointerUp(id)) {
        renderer.UpdateView(*mainView, size);
    }
};
```

- 按下成功时也要请求重绘。抬起前先转发最后一次移动，失焦、按 Escape 或丢失捕获时调用 `Cancel()` 恢复开始时的变换并重绘。静态 TAA 模式下同时重置历史。连续动画可将变更合并到下一次显示刷新。
- `on_change_(EditorControl::Stage, ControlHandle)` 在 `BEGIN`、`CHANGE`、`END`、`CANCEL` 通知宿主。用 `BEGIN` 和 `END` 记录一次撤销。包围盒是快照，物体改变或撤销后调用 `bounds->SetFromObject(*cube)` 更新。将这种世界包围盒放在未变换的场景根节点下。
- `tool->Attach(other)` 切换目标，`Detach()` 清空选择。绑定使用弱引用。切换目标、关闭工具或改变模式时取消尚未提交的拖动。轴的 `GetStart()` 和 `GetTarget()` 返回局部坐标。`haft->SetPositionInfo(point, normal)` 可重新定位滑杆。

需要从整个场景取得射线命中时，传入 View 的**逻辑宽高**，让拾取与显示使用相同的投影。只传宽高比的重载保持原有行为，跳过这些屏幕尺寸固定的手柄。

```cpp
Raycaster ray;
const Vec2 p{445, 300};
Vec2 pointerNdc{2 * p.x_ / size.width_ - 1, 1 - 2 * p.y_ / size.height_};
ray.SetFromCamera(pointerNdc, *camera, size);
auto sceneHits = ray.IntersectObject(*scene);
auto toolHits  = ray.IntersectObject(tool);
```

结果按射线距离排序，普通几何体的 `control_handle_` 为 `ControlHandle::NONE`。编辑器要让手柄优先时，先查工具或直接调用 `PointerDown()`。自定义世界射线可先 `ray.Set(origin, direction)`，再 `ray.SetCamera(*camera, size)`。

运行 `nerion_transformer_tests <metal|gles|vulkan|d3d12> [图片目录] [ANGLE 库目录]` 测试相机缩放、手柄拾取、拖动与取消、选框遮挡和五种组件叠加。指定目录后输出透视、正交和组合场景截图。

### 3. 调用渲染

应用每帧的顺序是先更新动画、物理和对象，再提交渲染。窗口版 `Render` 与 `Compose` 返回 `FrameStatus`。`RENDERED` 表示帧已提交。窗口脱离、尺寸为零或当前没有可用 drawable 时返回 `SKIPPED`，宿主可以等待下一次帧回调。

#### 一个场景直接上屏

窗口连接后，把场景和相机直接传给渲染器。这个调用使用当前 Surface 的物理尺寸。下例可放进宿主的帧回调，`deltaSeconds` 来自帧计时器。

```cpp
const auto renderSceneFrame = [&](double deltaSeconds) {
    cube->rotation_.y_ += static_cast<float>(deltaSeconds);
    return renderer.Render(*scene, *camera);
};
```

#### 多层画面上屏

图层构造完成并通过 `renderer.Root().AppendChild(mainView)` 挂入树后，每帧调用 `renderer.Render()`，它更新并合成渲染器持有的整棵树。如果 View Tree 由宿主管理，可用 `renderer.Render(root)` 提交传入的根 View。把场景和相机的智能指针传给 `SceneView`，视图就会在使用期间保持它们存活。

只有一个图层发生变化时，可以显式更新它。首次显示先用 `Render()` 或 `UpdateViews()` 绘制所有内容，后续更新可复用其他图层的图像。图层位置、透明度、现有颜色滤镜等合成设置变化时，可以直接调用 `Compose()`。首次启用需要深度的效果时先更新该 3D View。

```cpp
const auto redrawMainView = [&] {
    renderer.UpdateView(*mainView);
    return renderer.Compose();
};
```

#### 离屏渲染、读回和截图

- `renderer.RenderToImage(*scene, *camera, {800, 600})` 绘制单个场景并返回 CPU 侧 RGBA8。
- `renderer.RenderToImage({800, 600})` 绘制并读回渲染器持有的整棵 View Tree。`renderer.RenderToImage(root, {800, 600})` 可指定另一棵树。
- `renderer.ComposeToImage({800, 600})` 读回已绘制图层的合成结果。需要保存单独一层时，用 `renderer.UpdateView(view, size)` 准备该层，再调用 `renderer.SavePng(view, path)`。`renderer.SavePng(path)` 导出整棵已绘制的树。

读回方法是同步调用，返回的 RGBA8 以左上角为原点并使用预乘 Alpha，保存的 PNG 使用直通 Alpha。实时显示走 `Render` 或 `Compose`，需要 CPU 像素时再走读回方法。

### 4. 选材质、贴图、光照和阴影

- `MeshBasicMaterial` 按颜色和贴图绘制，适合标记、贴片和调试预览。
- `MeshLambertMaterial` 提供漫反射。`MeshPhongMaterial` 增加高光，用 `specular_` 和 `shininess_` 控制外观。
- `MeshStandardMaterial` 支持金属度、粗糙度、法线、置换、环境光和透射。玻璃用 `transmission_`、`ior_`、`thickness_` 和 `roughness_` 控制。带透明度的贴图用 `transparent_` 配合 `opacity_`；半透明物体使用透明绘制队列。
- `MeshToonMaterial`、`MeshMatcapMaterial` 可用于风格化材质。`MeshNormalMaterial` 和 `MeshDepthMaterial` 可预览法线和深度。`ShadowMaterial` 可作为透明接收面，仅在受到阴影的区域着色。 [材质和灯光](#材质和灯光) · [透明阴影接收面](#透明阴影接收面)

颜色贴图通常用默认的 sRGB 解码。法线、金属度／粗糙度、遮蔽和置换贴图指定 `TextureColorSpace::LINEAR`。同一 Texture 和 Geometry 可以交给多个节点。用 `SetMaterial()` 切换单个 Mesh 的材质，用 `GetMaterial()` 编辑现有材质。需要多个 Mesh 同步编辑时，将 `std::shared_ptr<MeshMaterial>` 传给它们。 [纹理](#纹理)

```cpp
#include <nerion/scene/light/directional.h>

MeshPhongMaterial painted;
painted.color_ = {0.12f, 0.3f, 0.68f, 1};
painted.specular_ = {0.25f, 0.25f, 0.25f, 1};
painted.shininess_ = 48;
cube->SetMaterial(painted);

MeshStandardMaterial metal;
metal.color_ = {0.45f, 0.20f, 0.08f, 1};
metal.metalness_ = 0.85f;
metal.roughness_ = 0.25f;
auto sample = std::make_shared<Mesh>(std::make_shared<SphereGeometry>(), metal);
scene->AppendChild(sample);

MeshStandardMaterial glass;
glass.transmission_ = 1;
glass.ior_ = 1.5f;
glass.thickness_ = 0.2f;
glass.roughness_ = 0.18f;
auto lens = std::make_shared<Mesh>(std::make_shared<SphereGeometry>(0.6f), glass);
scene->AppendChild(lens);
lens->position_.x_ = 1.6f;

if (auto* pbr = sample->GetMaterial().Standard()) {
    pbr->roughness_ = 0.4f;
}

scene->environment_ = Environment::Studio();
auto key = std::make_shared<DirectionalLight>(Color{1, 1, 1, 1}, 2.0f);
key->position_.Set(2, 4, 3);
scene->AppendChild(key);
scene->shadows_enabled_ = true;
key->cast_shadow_ = true;
sample->cast_shadow_ = true;
sample->receive_shadow_ = true;
```

给地面打开 `receive_shadow_` 就能接收其他网格的阴影。用 `scene.shadows_enabled_ = false` 暂停整个场景的阴影，用 `key->cast_shadow_ = false` 暂停这一盏光的阴影，也可逐个物体关闭投射或接收。用 `Environment::LoadHdr("studio.hdr")` 切换 IBL，`scene.environment_.reset()` 关闭环境光。需要统一预览整场材质时用 `scene.SetOverrideMaterial(MeshNormalMaterial{})`，再用 `scene.override_material_.reset()` 恢复。

对于经常共享的材质，可以用带版本的提交路径。先直接构造 `MeshMaterial` 并写入字段，编辑结束后调用 `MarkNeedsUpdate()`。每次成功调用增加一个整数版本。开启这条路径后，渲染使用最近一次发布的材质，后续字段编辑集中到下一次发布。

```cpp
auto sharedSurface = std::make_shared<MeshMaterial>(MeshStandardMaterial{});
sharedSurface->Standard()->roughness_ = 0.25f;
sharedSurface->MarkNeedsUpdate();
cube->SetMaterial(sharedSurface);

sharedSurface->Standard()->roughness_ = 0.45f;
sharedSurface->color_ = {0.5f, 0.65f, 0.9f, 1};
sharedSurface->MarkNeedsUpdate();  // Commit both fields at once.
const auto surfaceVersion = sharedSurface->Version();
```

相同版本可复用材质快照和已有的 GPU 材质参数。相机、物体矩阵、实例颜色等绘制输入仍会随帧变化。给共享材质的下一版本换贴图后，引用它的节点会一起更新。使用静态累积 TAA 的 View 修改材质后，可调用 `ResetTaa()` 让它重新采样。

#### 体渲染和渐进光照贴图

把稠密标量场作为普通节点加入场景。数据按 X、Y、Z 的顺序排列，X 变化最快。构造时会复制数据，原数组可以释放。下面的例子生成一个球形密度场。

```cpp
#include <nerion/renderable/volume.h>
#include <nerion/scene/scene.h>
#include <glm/geometric.hpp>
#include <vector>

void AddField(XOS::Nerion::Scene& scene) {
    using XOS::Nerion::Volume;

    constexpr int side = 64;
    std::vector<float> data(side * side * side);
    for (int z = 0; z < side; ++z) {
        for (int y = 0; y < side; ++y) {
            for (int x = 0; x < side; ++x) {
                const auto p = (glm::vec3(x, y, z) + 0.5f) / float(side) - 0.5f;
                data[(z * side + y) * side + x] = 1.0f - glm::length(p);
            }
        }
    }
    auto field = scene.CreateChild<Volume>(glm::ivec3(side), std::span<const float>(data));
    field->SetSampling(Volume::Mode::GRADIENT, 0.65f, 128);
}
```

默认局部包围盒为中心在原点、边长为 1 的立方体。用 `SetBounds` 设定实际范围，用 `SetInstances` 让多个实例共享体数据，传空列表会恢复单个实例。坐标着色选 `POSITION`，梯度着色选 `GRADIENT`。等值面选 `ISOSURFACE`，最大强度投影选 `MAXIMUM`，后两种可以通过 `SetColorMap(colors, low, high, true)` 打开色表过滤。当前支持标量数组，文件解析由调用方完成。

普通模式下，Metal、GLES 3、Vulkan 和 D3D12 都可以直接采样三维纹理。创建渲染器时会查询设备的纹理尺寸与过滤能力。Metal 需要支持 32 位浮点过滤，GLES 需要 `GL_OES_texture_float_linear` 且二维纹理最大边长至少为 4096。Vulkan 和 D3D12 需要支持 R8 UNORM、R32 浮点三维纹理和 RGBA32F 色表的线性过滤。只有所有标量都能无损还原时才压成 8 位，否则保留 32 位浮点。相机移动时复用体数据和实例矩阵，光线命中点写入场景深度。

重复绘制时按场景复用投影。修改色表、采样参数、包围盒、实例、相机或目标尺寸都会重新计算投影。

- Metal 和 GLES 每台设备最多保留一组颜色与深度投影，纹理数据预算为 32 MiB。复用时仍与其他物体进行深度测试。
- Vulkan 和 D3D12 在独立场景仅有一个不透明体绘制批次，且后续步骤无需采样深度时，第二次连续绘制相同投影会在 GPU 上保存颜色，后续可直接作为合成或输出转换的输入。每个合成器最多保留一份这样的颜色结果，颜色数据上限为 32 MiB。背景、雾和裁剪变化会使缓存失效。混合几何场景每帧计算实际命中深度。

原生路径每个体最多支持 67,108,864 个标量、1,048,576 个实例和 4,096 个色表项，每轴还受设备纹理尺寸限制。超出限制、设备不支持、半透明体或需要屏幕空间光照附加输出时使用 CPU 投影。开启 TBB 时分块并行，命中的点参与 GPU 深度测试。性能测试需分别记录固定与移动视角。用 `nerion_volume_tests` 验证单切片、遮挡、缓存失效和 4× MSAA。可用 `--backend=metal`、`--backend=gles`、`--backend=vulkan` 或 `--backend=d3d12` 选择已编译的后端。以下命令在同一设备上重复 32 轮创建与销毁场景。

```sh
xmake run nerion_volume_tests --backend=gles --angle-dir="$ANGLE_LIBRARY_DIR" --stress
```

静态场景可以用 `<nerion/scene/light/progressive-light-map.h>` 中的 `ProgressiveLightMap`。各接收物需要提前展开到互不重叠的同一 UV 图集。先对每个物体调用 `atlas.Add(*mesh->GetGeometry(), world)`，再按帧调用 `atlas.Accumulate(lights, 1.0f / frameNumber)`，帧号从 1 开始。`DirectionalSample` 的方向指向光源，正交阴影矩阵需将世界坐标映射到 [0,1] 的纹理坐标与深度，分辨率为 0 可关闭该光源的阴影。用 `atlas.Snapshot()` 生成可由多个 Phong 或 Lambert 材质共享的线性光照贴图，赋给材质的 `light_map_` 并调用 `MarkNeedsUpdate()`。物体形状、UV 或变换变化后重建图集。

### 5. 加载模型并推进动画

`ModelLoader` 按扩展名加载 FBX、OBJ、glTF 和 GLB。把 `asset.scene_` 挂到应用的场景，保留 `asset` 用于播放剪辑、调整 Morph 和切换材质变体。动画姿态在提交绘制前更新。

```cpp
#include <nerion/animation/mixer.h>
#include <nerion/asset/model/loader.h>

auto asset = ModelLoader{}.Load("character.glb");
scene->AppendChild(asset.scene_);
AnimationMixer mixer;
if (!asset.animations_.empty()) {
    mixer.ClipAction(asset.animations_.front()).Play();
}

// Call once per application update before rendering all views of this scene.
const auto animate = [&](double deltaSeconds) {
    mixer.Update(deltaSeconds);
};
```

可以用 `mixer.ClipAction(clip)` 取得动作，用 `Play()`、`Stop()`、`CrossFadeTo(other, seconds)` 控制播放。程序控制表情时可用 `asset.SetMorphWeight("Smile", 0.75f)`，或用 Mesh 的 `GetMorphTargetIndex()` 和 `SetMorphWeight()` 精确控制单个对象。 [模型加载](#模型加载) · [骨骼动画示例](#真实-pbr-和骨骼动画模型) · [面部 Morph 示例](#面部-morph-示例)

#### 从模型直接生成预览图

```cpp
#include <nerion/asset/model/loader.h>
#include <nerion/isolated.h>
#include <nerion/scene/camera/perspective.h>
#include <nerion/scene/ibl/environment.h>
#include <nerion/scene/scene.h>

using namespace XOS::Nerion;

auto model = ModelLoader{}.Load("character.glb");
Scene scene;
scene.AppendChild(model.scene_);
scene.environment_ = Environment::Studio();
scene.SetHighQualityRendering(true);

const PixelSize size{1280, 720};
PerspectiveCamera camera;
camera.Frame(*model.scene_, size);

Isolated renderer;
renderer.SetOutputTransform(OutputTransform::DisplaySrgb(ToneMapping::ACES_FILMIC));
renderer.SavePng(scene, camera, "preview.png", size);
```

`Frame()` 按最终图像的宽高比为模型取景，并为模型大小调整近、远裁剪面。正交镜头还会调整缩放。该操作按可见基础几何计算，动画或屏幕空间标记需要更大留白时可增加第三个参数。把整个 `scene` 传入可取景所有可见模型。桌面模型示例按 **Home** 可用当前窗口大小重新取景。`SavePng()` 直接渲染并保存，窗口和已有 View 均可省略。

### 6. 打开、暂停和清除后处理

`scene.SetPostEffects(...)` 设置场景默认效果，`mainView.SetPostEffects(...)` 可指定这一层自己的效果。View 的效果在图层合成前执行，`renderer.SetPostEffects(...)` 设置合成后的整帧效果。景深、GTAO 和 SSR 等需要网格深度的效果放在场景或 3D View 的堆栈。整帧堆栈适合最终调色、暗角和 FXAA。

```cpp
scene->SetPostEffects({
    PostEffect::UnrealBloom(0.7f, 0.4f, 0.9f),
    PostEffect::Bokeh(5.0f, 0.025f, 0.06f),
});
renderer.SetOutputTransform(OutputTransform::DisplaySrgb(ToneMapping::ACES_FILMIC));
renderer.SetPostEffects({PostEffect::OUTPUT, PostEffect::FXAA});

const auto setImageEffects = [&](bool enabled) {
    scene->post_effects_enabled_ = enabled;
    renderer.SetPostEffectsEnabled(enabled);
};
```

`setImageEffects(false)` 暂停场景堆栈和整帧堆栈并保留原配置。要只暂停一个 View，改 `mainView.post_effects_enabled_`。要清除效果，给对应的 `SetPostEffects({})` 传空列表。`mainView.ClearPostEffectsOverride()` 恢复继承场景堆栈。重新开启景深等依赖深度的效果时先绘制 3D View，再复用保留图像做合成。 [后处理堆栈](#后处理堆栈)

常用功能可各自打开和关闭。

- `scene.SetMsaaSamples(4)` 开启 4× MSAA，传 `1` 关闭。FXAA 或 SMAA 选择一个放进后处理堆栈。可按 View 覆盖 MSAA。
- `scene.SetScreenSpaceIndirectLight(ScreenSpaceIndirectLightOptions{})`、`SetScreenSpaceAmbientOcclusion(ScreenSpaceAmbientOcclusionOptions{})` 和 `SetScreenSpaceReflections(ScreenSpaceReflectionOptions{})` 分别启用屏幕空间间接光、AO 和反射。各自传 `std::nullopt` 关闭。在堆栈中用 `PostEffect::Gtao(...)`、`PostEffect::Ssr(...)` 可控制对应效果的执行顺序。
- `mesh->outline_ = ObjectOutline{.width_ = 2, .color_ = {1, 0.4f, 0, 1}}` 开启该物体的描边。场景后处理完成后绘制描边，再执行轮廓抗锯齿。`scene.object_outlines_enabled_ = false` 会跳过整个描边 Pass。 [物体描边](#物体描边)
- `renderer.SetOutputTransform(OutputTransform::DisplaySrgb())` 关闭色调映射，保留显示空间的 sRGB 输出变换。`renderer.SetTransparentBackground(true)` 启用透明清屏，需要透明窗口时由宿主开启 Surface 的 Alpha 合成。

### 7. Jolt 物理

构建时用 `--jolt=y` 启用 Jolt。物体默认不参与模拟。假设地面 `floor` 和箱子 `box` 已经加入 `scene`，可以这样开始。

```cpp
floor->SetStaticPhysics();       // 固定地面
box->SetPhysicsEnabled(true);    // 箱子受重力影响，自动生成碰撞盒
scene->SetPhysicsEnabled(true);  // 启动整个场景

// 在每次宿主更新时调用一次
scene->StepPhysics(deltaSeconds);
```

- `box->SetPhysics({.mass_ = 2, .friction_ = 0.6f})` 可单独设定质量和摩擦。通过 `box->GetPhysics()` 读取配置，`box->IsPhysicsEnabled()` 查询参与状态。
- `box->SetPhysicsEnabled(false)` 只让箱子退出模拟和物理射线查询，保留它的配置。下一次同步时解除注册，重新开启后从当前姿态静止开始。子节点和其他物体的开关相互独立。`ClearPhysics()` 才会删除配置。
- `scene->SetPhysicsEnabled(false)` 暂停整个场景，再传 `true` 时保留速度继续播放。自动碰撞盒在注册时按自身几何和继承缩放计算，不包括子节点。没有几何的节点默认使用单位立方体。

球体等需要准确形状的物体可以直接指定碰撞体。手动设置的尺寸使用世界单位，独立于视觉缩放。

```cpp
#include <nerion/physics/physics-world.h>
#include <nerion/physics/rigid-body.h>

auto floor = std::make_shared<Mesh>(std::make_shared<BoxGeometry>(10, 0.2f, 10));
floor->position_.y_ = -0.1f;
scene->AppendChild(floor);
floor->SetStaticPhysics();

auto ball = std::make_shared<Mesh>(std::make_shared<SphereGeometry>(0.4f));
ball->position_.y_ = 2;
scene->AppendChild(ball);
ball->SetPhysics(Collider::Sphere(0.4f),
                 {.mass_ = 1, .friction_ = 0.5f, .restitution_ = 0.35f});

auto& physics = scene->EnablePhysics({.gravity_ = {0, -9.81f, 0}});
if (auto body = physics.GetBody(*ball)) {
    body->ApplyImpulse({1, 0, 0});
}

// Call from the host's update callback. The renderer uses the updated scene transforms.
const auto tickPhysics = [&](float deltaSeconds) {
    scene->StepPhysics(deltaSeconds);
    return renderer.Render();
};
```

- `STATIC` 用于地面和墙壁，`DYNAMIC` 受重力、冲量和碰撞驱动，`KINEMATIC` 由应用更新节点位姿。多个 View 使用同一个 Scene 时，每次宿主更新只推进一次物理。
- 重力、固定步长和单帧最大子步通过 `PhysicsWorldOptions` 传给 `EnablePhysics(...)`。默认每步 1/60 秒，每次宿主更新最多推进四步。碰撞层、摩擦、弹性、阻尼和 CCD 可配置在 `RigidBodyOptions`。
- `physics.SetEnabled(false)` 暂停并保留速度，`SetEnabled(true)` 恢复；`object->ClearPhysics()` 移除这个对象的刚体；`scene.DisablePhysics()` 释放场景的物理世界。`physics.Raycast(from, to)` 返回最近命中。 [Jolt 物理完整说明](#jolt-物理)

### 8. 多 View、Skia HUD 和导出

同一个 `Isolated` 可创建多个 `SceneView`，每层可使用不同的 Scene、相机、尺寸和效果。用 `SetBounds({x, y, width, height})` 安排位置，用 `SetResolutionScale(...)` 配置单层渲染分辨率。按树中顺序合成，后添加的兄弟层在上方。可以用 `ViewGroup` 把一组图层合成到同一容器。 [接入宿主](#接入宿主)

根输出和隔离的 `ViewGroup` 在第一层合成时清空目标。Metal 和 Vulkan 将清屏设为附件的加载操作，GLES 在同一次 FBO 绑定中清屏并合成。清屏覆盖整个目标，图层仍按自己的裁剪范围绘制。`nerion_composition_tests metal --clear-bench` 可复测 48 组裁剪图层并验证像素一致。也可选择 `gles` 或 `vulkan`。 [Vulkan 附件加载说明](https://docs.vulkan.org/spec/latest/chapters/renderpass.html)

使用 Ganesh SDK 构建后，用 `renderer.SupportsSkia()` 检查当前后端是否有 Skia。SkiaView 可以保留绘制回调，也可以用 `renderer.Draw(hud, painter)` 按需绘制。回调里的 `SkCanvas&` 用于该层本次绘制。

```cpp
#include <nerion/view/skia-view.h>
#include <include/core/SkCanvas.h>
#include <include/core/SkPaint.h>

if (renderer.SupportsSkia()) {
    auto hud = std::make_shared<SkiaView>([](SkCanvas& canvas) {
        SkPaint paint;
        paint.setColor(SK_ColorCYAN);
        paint.setAntiAlias(true);
        canvas.drawCircle(24, 24, 16, paint);
    });
    hud->SetBounds({16, 16, 96, 64});
    renderer.Root().AppendChild(hud);
}
```

帧回调可直接调用 `renderer.Render()`。若只有部分内容变化，可调用 `UpdateView(changedView)` 重画对应层，再用 `Compose()` 合成已有图层。需要 CPU 像素或 PNG 时，分别用 `RenderToImage(...)` 或 `SavePng(view, path)`；`SavePng(path)` 保存整树。每个 View 首次保存前先绘制。实时显示使用 `Render()` 或 `Compose()`。 [Skia HUD](#skia-hud)

### 9. 资源和性能

材质、几何和纹理用智能指针共享，节点从树移除后可由应用继续持有，释放最后一个拥有者后由渲染器在安全时机回收对应资源。应用可以在线程间准备 CPU 侧数据，场景修改在提交间隔完成。渲染器、Skia 回调和原生窗口呈现在同一提交线程调用。使用同一个材质类型的对象可以各自修改参数，同配置的 GPU 管线由后端复用。

日常检查用 `nerion_geometry_tests` 验证几何、用 `nerion_composition_tests` 验证多 View、用 `physics_tests` 验证 Jolt。用 `benchmark/run-clean.py` 构建和测试可自动清理编译中间文件。oneTBB 默认开启，可用 `--nerion_parallel=n` 切换到串行构建。性能测试区分上屏、GPU 完成和同步读回三种路径。 [构建和测试](#构建和测试) · [Three.js 画面对照](#threejs-画面对照)

### 10. 鼠标拾取和空间辅助

`Raycaster` 先接收相机和鼠标坐标，再把要拾取的 `Scene` 传给 `IntersectObject`。鼠标坐标使用所选 View 内的归一化设备坐标，左下为 `(-1, -1)`，右上为 `(1, 1)`。透视相机应传该 View 的宽高比。多个 View 叠放时，应用先选定目标 View，再用它的布局和相机换算坐标。 [Three.js Raycaster](https://threejs.org/docs/pages/Raycaster.html)

```cpp
#include <nerion/scene/query/raycaster.h>

Raycaster raycaster;
raycaster.near_ = 0;
raycaster.far_ = 100;
raycaster.visible_only_ = true;
const Vec2 pointerNdc{0.1f, -0.2f};
raycaster.SetFromCamera(pointerNdc, *camera, 800.0f / 600.0f);
const auto hits = raycaster.IntersectObject(scene);
if (!hits.empty()) {
    const auto& nearest = hits.front();
    const auto point = nearest.point_;
    const auto node = nearest.object_owner_;
}
```

鼠标像素坐标先减去 View 的左上角位置，再用 `{2*x/width - 1, 1 - 2*y/height}` 换算为 NDC，其中坐标和尺寸使用同一种单位。

结果按距离排序，返回命中节点、世界坐标和距离。网格命中还可取得面索引、法线、UV、重心坐标，实例网格会返回 `instance_id_`。Sprite 按当前相机的朝向、锚点和旋转计算矩形命中，LOD 使用当前相机距离和缩放或指定的手动级别。拾取基于 CPU 几何，贴图透明区域与着色器位移属于绘制效果。

`IntersectObjects(scene->Children())` 接收节点列表，`recursive=false` 只测试传入对象。手动射线用 `Set(origin, direction)`，需要拾取 Sprite 时再用 `SetCamera(camera)`。用 `layers_` 过滤对象，`line_threshold_` 和 `point_threshold_` 设置世界单位下的线和点容差。

`--nerion_parallel=y` 默认启用 oneTBB，用于大量候选节点、密集三角网格、实例、粗线和点云。小查询直接执行，命中距离相同时保留输入顺序。使用 `--nerion_parallel=n` 构建串行版，两种构建可用同一条命令复跑 CPU 拾取基准。

```sh
python3 benchmark/run-clean.py -m release --nerion_parallel=y -- sh -ec '
    xmake build nerion_api_tests
    xmake run nerion_api_tests
    xmake run nerion_api_tests --raycast-bench
'
node benchmark/tests/three-raycast-bench.mjs "$THREE_R187"
```

在 Apple M4 上，使用同一张 524,288 个三角形的网格与 40 条射线。每轮热身 5 次，记录后 35 次查询的 p50，取三轮交错测试结果的中位数。Nerion 串行版为 1.478 ms，oneTBB 版为 0.497 ms，Three.js r187 在 Node.js v26.4.0 上为 11.960 ms。三种实现的命中面索引校验值一致。这组数据衡量 CPU 场景拾取耗时。

`Ray`、`Box3`、`Sphere` 和 `Plane` 可独立用于空间计算。通过 `GetRay()` 取得拾取射线后，可以调用 `At(distance)`、`ClosestPointToPoint(...)`、`IntersectBox(...)`、`IntersectSphere(...)` 或 `IntersectPlane(...)`。节点支持 `WorldPosition()`、`LocalToWorld(point)` 和 `WorldToLocal(point)`。 [编辑几何数据](#更新-geometry)

## 接入宿主

### 无窗口渲染

只传像素宽高即可创建离屏渲染器。已有 `scene` 和 `camera` 时，可以直接保存 PNG。

```cpp
XOS::Nerion::Isolated renderer{1280, 720};
renderer.SavePng(scene, camera, "frame.png");
```

用 `renderer.RenderToImage(scene, camera)` 取得 RGBA8 像素。用 `renderer.Add(...)` 添加图层后，调用 `renderer.RenderToImage()` 可输出整棵 View Tree。用 `Resize({width, height})` 更新默认尺寸。构造函数第三个参数可以指定后端，例如 `{.backend_ = XOS::Nerion::Backend::VULKAN}`。创建、绘制和销毁使用同一个提交线程。

### 同一场景的离线路径追踪与 OIDN

把现有的 `Scene` 和 `Camera` 直接交给 `Tracer`。启用 `path_tracing`、`oidn` 并向 xmake 指定 `--oidn_root`。部署时带上对应设备的 Open Image Denoise 运行库和设备插件。下面的函数要求渲染与降噪使用同一物理设备。

```cpp
#include "components/nerion/tracer/tracer.h"
#include <stdexcept>

using namespace XOS::Nerion;

/**
 * @brief 在指定设备渲染场景，完成回调负责接收帧或错误。
 * @param scene 已设置好灯光、材质和环境的场景。
 * @param camera 用于本次渲染的相机。
 * @param backend 显式 CPU 或 GPU 后端，AUTO 只选择 GPU。
 * @param onComplete 工作线程回调，更新界面时需要切回 UI 线程。
 * @return 取消句柄，可调用 request_stop() 中断。
 */
TraceStopSource RenderStill(
    const Scene&                     scene,
    const Camera&                    camera,
    TraceBackend                     backend,
    std::function<void(TraceResult)> onComplete) {
    const auto support = Tracer::CheckBackend(backend);
    if (!support.available_ || support.devices_.empty()) {
        throw std::runtime_error(support.reason_);
    }
    const auto& device = support.devices_.front();
    if (!Tracer::SupportsDenoise(device)) {
        throw std::runtime_error("OIDN unavailable on the selected device");
    }
    TraceOptions options;
    options.UseDevice(device);
    options.size_              = {1280, 720};
    options.samples_per_pixel_ = 96;
    options.max_bounces_       = 12;
    options.denoise_           = true;
    options.denoise_guides_    = true;
    return Tracer::RenderAsync(scene, camera, options, std::move(onComplete));
}
```

回调先检查 `result.cancelled_` 和 `result.error_`。有完整帧时，`result.image_` 是显示用 RGBA8，`result.linear_pixels_` 保留线性 HDR。降噪前的设备查询只验证 OIDN 能否识别设备。若驱动或内存分配失败，Tracer 保留原始帧，`result.denoised_` 为假，原因见 `result.denoise_error_`。要求降噪的导出任务必须同时检查渲染成功与 `denoised_`。

`denoise_guides_` 默认开启，沿用每条相机路径首个有效命中的反照率和世界空间法线。关闭后仅过滤 RGB，Alpha 始终沿用原始覆盖率。`denoise_quality_` 可选 `HIGH`、`BALANCED` 和 `FAST`，最后一档需要 OIDN 2.3 或以上。结果中的 `gpu_integration_`、`gpu_denoise_`、`denoise_device_`、`denoise_guides_` 和 `denoise_ms_` 分别报告实际积分、降噪位置、设备名称、辅助通道和耗时。

Tracer 的设备列表独立于实时渲染后端。原生 GPU 按 UUID、LUID 或可唯一识别的 Apple 集成 GPU 匹配。OIDN 使用自己的设备实现，例如在 Apple Silicon 上，MoltenVK 积分和 Metal 降噪可使用同一块 GPU。渲染结果会经过主机缓冲交给 OIDN。WebAssembly 构建不包含原生 OIDN。详见 [Tracer 与 Cycles 同场景对照](benchmark/tracer/README.md)。

### 构建功能开关

在 `components/nerion/xmake.config.lua` 中将对应字段设为 `false` 并重新配置 xmake。开关默认开启，可单独裁剪模型加载器、压缩几何与纹理解码器、图形后端、物理、Skia、oneTBB 和离线路径追踪。关闭模型格式后，加载器会报告构建配置错误。外部 SDK 仍通过对应的 xmake 参数提供，例如 Skia 使用 `--skia_root=...`，Jolt 使用 `--jolt=y` 或 `--jolt_root=...`，OIDN 使用 `--oidn_root=...`。

### 整窗直出

宿主的 xmake 目标通过 `add_deps("nerion")` 链接渲染模块。创建 `Isolated` 时传入宿主的 `Surface` 和物理像素尺寸。缩放比例默认为 1，HiDPI 窗口传入实际比例。单场景直接在宿主帧回调里调用 `Render(scene, camera)`。

```cpp
#include <nerion/isolated.h>
#include <nerion/scene/camera/perspective.h>
#include <nerion/scene/mesh.h>
#include <nerion/scene/scene.h>

using namespace XOS::Nerion;

Isolated renderer{surface, framebufferSize, pixelRatio};
Scene scene;
auto cube = scene.CreateChild<Mesh>(Geometry::Box());
PerspectiveCamera camera;
camera.position_.z_ = 4;

const auto status = renderer.Render(scene, camera);
```

宿主收到尺寸或缩放变化时调用 `renderer.Resize(framebufferSize, pixelRatio)`，透视相机自动适配画面宽高比。窗口分离时调用 `DetachSurface()`，新窗口使用 `AttachSurface(surface, framebufferSize, pixelRatio)`。没有可用画布时，`Render` 返回 `FrameStatus::SKIPPED`。在 Apple 平台，包含 `<nerion/platform/apple/surface.h>` 后可用 `AppleLayerSurface(layerPointer)` 创建持有 `CAMetalLayer` 的 Surface。渲染器的创建、调用及销毁在同一提交线程进行。

这个模式由 Nerion 管理整窗的 GPU 设备、交换链和呈现。窗口与事件循环仍由宿主拥有。重复挂接同一个窗口并传入相同尺寸和比例时，会复用当前呈现资源。驱动报告窗口已经失效时，`Render()` 或 `Compose()` 返回一次 `FrameStatus::SURFACE_LOST` 并解除挂接。宿主在下一次窗口可用回调里调用 `AttachSurface(surface, framebufferSize, pixelRatio)` 即可继续使用原有的场景与 View。

- Windows 传入 `Surface::BorrowWin32(hwnd)`。默认依次尝试编入的 ANGLE 和 Vulkan，直到成功挂接。显式选择可使用 `Isolated renderer{Surface::BorrowWin32(hwnd), size, scale, {.backend_ = Backend::VULKAN}}`，选择 ANGLE 时使用 `Backend::GLES`。ANGLE 的 `libEGL.dll` 与 `libGLESv2.dll` 使用同一发行版本，可放在应用旁边或通过 `angle_library_directory_` 指定目录。动态绑定构建只在选择对应后端时加载其图形运行库。[Windows 双后端验收](benchmark/samples/surface/README.md#windows)
- macOS、iOS、iPadOS、tvOS 和 visionOS 的二维应用窗口使用 `AppleLayerSurface(layerPointer)`，默认选择 Metal。
- Android 在窗口创建回调里调用 `AndroidWindowSurface(window)`，由适配层持有一个 `ANativeWindow` 引用。系统窗口销毁时在同一提交线程调用 `DetachSurface()`。Android 可使用系统 EGL/GLES 或 Vulkan。
- Linux 与 BSD 桌面使用 `Surface::BorrowX11(display, window)` 或 `Surface::BorrowWayland(display, surface)`。以窗口构造时选择 Vulkan，先创建离屏设备再挂接时可显式指定 `Backend::VULKAN`。

HUD、分屏和分组滤镜都通过 View Tree 组织。用 `CreateSceneView(scene, camera)` 添加 3D 层，再用无参数的 `Render()` 绘制并合成整棵树。3D 层持有传入的场景和相机，即使初始化函数已经返回。子视图按添加顺序合成，后添加的图层位于上方。示例中的 `hud` 由宿主持有，须在 `overlay` 存在期间保持有效。

```cpp
auto scene = std::make_shared<Scene>();
scene->CreateChild<Mesh>(Geometry::Box());
auto camera = std::make_shared<PerspectiveCamera>();
camera->position_.z_ = 4;
renderer.CreateSceneView(scene, camera);

Canvas2D hud;
hud.FillRect({0, 0, 160, 32}, {0.2f, 0.5f, 0.8f, 0.8f});
auto& overlay = renderer.CreateView<CanvasView>(hud);
overlay.SetBounds({24, 24, 180, 56});
overlay.SetFilters({ViewFilter::Grayscale(0.25f), ViewFilter::Opacity(0.8f)});

const auto status = renderer.Render();
```

每个已绘制的 3D、Canvas2D 和 Skia 图层都有独立的 GPU 颜色目标，可以在同一 View Tree 中任意交错。GLES 使用纹理 FBO，Metal 使用可采样渲染纹理，Vulkan 使用可采样颜色图像。3D 深度测试和 Skia 绘制分别限定在所属图层。合成器按添加顺序采样，在合成进父级时应用裁剪和滤镜。尺寸和格式相同的兄弟分组可以复用临时颜色目标，嵌套分组在合成完成前保留各自使用的目标。`Scene::background_` 可以为玻璃材质提供本场景的背景。

`Isolated` 持有根 View Tree。可通过 `CreateView<T>(...)` 原地创建图层，或者通过 `Add(view)` 添加现有 View。直接调用 `Render()` 更新并合成整棵树。用 `UpdateViews()` 或 `UpdateView(view)` 先绘制，再用 `Compose()` 呈现现有 GPU 图像。仅移动 View 或调整滤镜时可以直接合成。调用 `Root().Remove(view)` 移除图层。离屏入口 `RenderToImage(size)` 和 `ComposeToImage(size)` 输出 RGBA8。

在 View 完成首次绘制后，用 `renderer.SavePng(view, "layer.png")` 导出独立图层，或用 `renderer.SavePng("frame.png")` 导出整棵树。独立导出使用 View 的本地尺寸、滤镜和透明度。PNG 保存直通 Alpha，可用普通图像软件继续合成。

用 `IsolatedOptions::transparent_background_` 或 `renderer.SetTransparentBackground(true)` 开启透明背景。关闭后恢复设定的清屏颜色。离屏输出保留预乘 Alpha，窗口呈现需要宿主提供启用 Alpha 合成的 Surface。

### 自有透明窗口

桌面应用链接 xmake 目标 `nerion_desktop`，在事件线程上构造 `DesktopWindow`。窗口持有一个 Nerion 渲染器；透明区域由系统桌面合成器显示。首次显示会请求一帧，此后修改场景时调用 `RequestRenderNextFrame()`，同一帧的多次请求会合并。[窗口接口](components/nerion/platform/shell/window.h)

```cpp
#include "components/nerion/platform/shell/window.h"

using namespace XOS::Nerion;

DesktopWindow window({.width_ = 640, .height_ = 480, .anchor_ = WindowAnchor::BOTTOM_RIGHT});
window.Renderer().CreateSceneView(scene, camera);
window.RequestRenderNextFrame();
window.Run();
```

自有窗口默认输出 sRGB，与嵌入 UI 的 `NerionView` 使用相同的显示转换。需要指定色调映射时，调用 `window.Renderer().SetOutputTransform(...)`。

连续动画用 `SetFrameCallback()` 接收当前窗口的显示时间，在回调中修改场景，并在动画继续时请求下一帧。多个窗口可以共享事件循环。尺寸使用逻辑单位，`GetFramebufferSize()` 返回物理像素。`SetAnchor()` 支持九点定位，`SetPosition()` 成功后切回自由定位。

窗口定位与置顶请求返回系统是否接受。Wayland 的图层协议可在分配给窗口的输出内定位，只有 xdg-shell 的桌面由合成器决定顶层窗口的位置。Vulkan 透明呈现需要窗口表面支持相应的 Alpha 模式。

### 宿主 GPU 纹理

在 XOS UI 中嵌入场景可直接创建 `NerionView`。修改场景后调用 `Invalidate()`，连续动画使用所有 UI 元素共用的 `SetAnimationLoop()`。[控件与窗口动画用法](components/ui/README.md#nerionview)

宿主已有渲染器时，使用 `HostGraphics` 把同一条 GPU 命令流提供给 Nerion，调用 `RenderToTexture()` 输出到宿主分配的单采样纹理。宿主提交后续采样命令并负责最终上屏。以下是 Objective-C++ 中的 Metal 调用。

```cpp
using namespace XOS::Nerion;

Isolated renderer{IsolatedOptions{
    .transparent_background_ = true,
    .host_ = HostGraphics::Metal((__bridge void*)commandQueue),
}};
const auto output = HostTexture::Metal((__bridge void*)colorTexture, framebufferSize);
renderer.RenderToTexture(scene, camera, output, pixelRatio);
```

已经通过 `renderer.Add(...)` 组织好多层内容时，用 `renderer.RenderToTexture(output, pixelRatio)` 输出整棵树。若只输出其中一个 View，调用 `renderer.RenderToTexture(view, output, pixelRatio)`。

- Metal 纹理为 `BGRA8Unorm`，需要渲染与采样用途及受跟踪的 GPU 资源。
- GLES 使用 `HostGraphics::CurrentGles()` 和当前 EGL 提供者，目标为 `RGBA8`，原点在左下。宿主在交接前提交自己的绘制，恢复绘制时重建自己缓存的 GLES 状态。
- Vulkan 用 `HostGraphics::Vulkan()` 提供同一逻辑设备和 graphics queue。用 `HostTexture::Vulkan(image, size)` 包装具有 `TRANSFER_DST` 和 `SAMPLED` 用途的 `R8G8B8A8_UNORM` 图像。连续帧复用同一个描述符即可，每帧输出后可在同一队列提交片元采样。宿主使用 `VK_KHR_portability_subset` 并在创建设备时启用了 `constantAlphaColorBlendFactors`，可将 `HostGraphics::Vulkan()` 的最后一个参数设为 `true`，让自定义混合直接在 RGB 运算里使用独立的常量 Alpha。

Metal 和 Vulkan 原点在左上。输出使用预乘 Alpha，颜色编码由渲染器的 `OutputTransform` 决定。纹理要保留到 Nerion 写入和宿主采样都完成。 [宿主 GPU 纹理独立样例](benchmark/samples/host-texture/metal.mm)

#### ANGLE 与外部 GL 代码交接

选择 ANGLE 时，同一渲染设备上的 3D、Canvas2D 和 SkiaView 共用一个真实的 `EGLContext`。各层把内容保留在自己的 FBO，切换 View 只需绑定目标并设置绘制状态。Nerion 成批绘制 SkiaView，交接时自动恢复 Ganesh 和 3D 渲染器各自需要的状态。普通 View Tree 直接调用 `Render()` 即可。

自有窗口由 Nerion 设备创建上下文。内嵌 UI 时，宿主把自己的上下文绑定到渲染线程，Nerion 通过 `HostGraphics::CurrentGles()` 借用它，整个 View 树共享这次绑定。窗口开始或结束一帧时，宿主可以绑定或恢复原先的 EGL 读写 Surface。独立创建的窗口或设备可以持有不同的上下文。ANGLE 选择 D3D、Vulkan、Metal 或桌面 OpenGL 作为底层驱动时，View 的用法和共享规则一致。

当应用自己在同一个 context 上发出 GL 指令时，在外部绘制结束后、下一次调用 Nerion 之前标记状态失效。调用只记录标记，下一次绘制会恢复需要的状态。外部引擎接回控制权时也应刷新自己的 GL 状态缓存，例如 Ganesh 的 `resetContext()`。这项接入使用 ANGLE/GLES 专用头文件。

```cpp
#include <nerion/adapter/backend/gles/angle-context.h>

// 在提交线程上，外部引擎已经完成本次 GL 命令的录制与提交。
XOS::Nerion::AngleContext::ResetContext(renderer);
renderer.Render(scene, camera);
```

### 后处理

#### 3D View 的 MSAA

用 `scene.SetMsaaSamples(4)` 为场景开启 MSAA。该场景的 SceneView 默认继承设置，可用 `sceneView.SetMsaaSamples(1)` 对某个 View 关闭，或用 `std::nullopt` 恢复继承。可请求 `1`、`2`、`4`、`8` 个样本，设备选择色彩和深度附件共同支持且不超过请求值的采样数。桌面预览可用 `xmake run viewer --msaa=4`。

三个后端复用同尺寸、格式和采样数的 3D 附件，在 View 后处理和合成前把色彩与预乘 Alpha 解析到单采样纹理。玻璃读取已解析的透射背景，同时继续使用相机的深度样本做遮挡测试。支持的 Apple GPU 会对无需跨 Pass 保留样本的 View 使用 tile memory。使用深度预览、Bokeh 或有效的屏幕空间光照时，View 走单采样深度路径。 [Metal 多采样解析](https://developer.apple.com/documentation/Metal/improving-edge-rendering-quality-with-multisample-antialiasing-msaa)

需要 Three.js 的画布色彩时，用 `OutputTransform::DisplaySrgb()`。默认曝光为 `1`，可选 ACES 色调映射。普通场景继续直接提交场景和相机。

```cpp
scene.SetMsaaSamples(4);
renderer.SetOutputTransform(XOS::Nerion::OutputTransform::DisplaySrgb(
    XOS::Nerion::ToneMapping::ACES_FILMIC));
const auto status = renderer.Render(scene, camera);
```

符合条件的单相机渲染会先对样本执行色调映射，再解析 MSAA。玻璃仍从线性 HDR 背板取样。涉及图层合成、有效后处理或其他线性输入时，渲染器自动在线性空间完成解析与合成。 [Three.js r187 画布输出色彩空间](https://github.com/mrdoob/three.js/blob/r187/src/renderers/webgl/WebGLPrograms.js#L164-L199)

用 `scene.SetMsaaSamples(4)` 和 `scene.mirrored_msaa_ = true` 将四重采样位置沿 Y 轴镜像，匹配从左下角开始的光栅坐标。此设置同样适用于 HDR、透射玻璃的背板和四重采样的镜面反射。GLES 沿用其画布坐标。Metal 和 Vulkan 在设备支持可编程采样位置时使用指定图案，其余设备沿用原生采样位置。

Apple M4 上，Metal、GLES/ANGLE 和 Vulkan/MoltenVK 均通过了 Three.js r187 原始画布的两组灯具对照。各向异性灯的平均 RGB 误差为 `0.1089–0.1259/255`，虹彩灯为 `0.0215–0.0317/255`。任一通道偏差超过 `8/255` 的像素占比，在每个抽查姿势中均低于 `0.005%`。官方玻璃球也通过对照，三后端之间的平均 RGB 差最高为 `0.0013/255`。

诊断灯具的线性解析时，可为原生 `render_tests` 和浏览器 `three-reference.mjs` 同时设置 `NXR_REFERENCE_LINEAR_RESOLVE=1`。两边先在 RGBA16F 目标解析 MSAA，再应用原场景的色调映射。默认验收使用官方页面的原始画布输出。

在线性解析路径上，虹彩灯在 Vulkan/MoltenVK 上交错运行五轮，取每轮 100 帧从更新到 GPU 完成的 p50 中位数。关闭和开启 WebGL 采样位置分别为 `1.215 ms` 和 `1.495 ms`，GPU 时间的 p50 中位数分别为 `0.992 ms` 和 `1.085 ms`。这组数字适用于 Apple M4 上该 HDR 场景的验证环境。

#### 3D View 的 SSAA

用 `scene.SetSsaa({.samples_ = 8})` 开启 Three.js r187 的亚像素超采样。可选 2、4、8、16 或 32 个样本，默认关闭。子 View 可以用 `sceneView.SetSsaa(XOS::Nerion::SsaaOptions{.samples_ = 1})` 单独关闭，用 `std::nullopt` 恢复继承。设置 `unbiased_ = false` 可让各样本使用相同权重。桌面样例支持 `xmake run viewer --ssaa=8`。 [Three.js r187 SSAARenderPass](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/postprocessing/SSAARenderPass.js)

每次更新 View 都会按请求的样本数重绘场景。各样本使用相同的绘制数据和阴影图集，并在一个可复用的 RGBA16F 中间目标上逐次光栅化，最后在 View 后处理前累加线性颜色和预乘 Alpha。Bokeh 会额外保留一次居中采样的深度。深度预览使用居中深度，SSAA 启用时该 View 使用单采样光栅化。GLES 设备需要支持可渲染的半浮点颜色附件。

#### 3D View 的 TAA

用 `scene.SetTaa(XOS::Nerion::TaaOptions{.samples_per_frame_ = 2})` 为静态场景开启渐进抗锯齿，也可以通过 `sceneView.SetTaa(...)` 按 View 设置。每次 `Render()` 或 `UpdateView()` 追加一批样本，累计 32 个样本后直接复用 View 图像。相机与尺寸变化会自动重启累积。修改模型、材质、灯光或动画姿态后，调用 `sceneView.ResetTaa()`。这一路径沿用 Three.js r187 的静态场景累积算法，适用于静止画面。 [Three.js r187 TAARenderPass](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/postprocessing/TAARenderPass.js)

首帧使用 SSAA 结果补足尚未累积的样本权重，之后逐步淡出。每个 View 独立保留累积，并在收敛后释放累积所需的历史纹理。仅合成已有 View 或导出 PNG 时沿用当前图像。设置 `accumulate_ = false` 可用相同的样本预算执行每次更新的 SSAA。GLES 设备需要支持可渲染的半浮点颜色附件。

#### 后处理堆栈

`components/nerion/postprocess` 实现有序堆栈，`components/nerion/postprocess/pass` 定义后端无关的 Pass、参数和资源计划。Metal、GLES、Vulkan 在各自的 `shader/postprocess` 下实现着色器。View 级堆栈在该 View 合成到父级前执行，整帧堆栈在 View Tree 合成后执行。两个位置可独立开启，也可以利用已缓存的 View 内容重复合成。三个后端均支持 FXAA、暗角、棕褐色、RGB 位移、灰度、亮度与对比度、色相与饱和度、点阵、像素化、Sobel、染色、可分离高斯模糊、Bloom 和 Film。输入使用预乘 Alpha，颜色效果保留中心像素的覆盖度，模糊、像素化和 Bloom 随颜色处理覆盖度。 [Three.js 后处理](https://threejs.org/manual/pages/how-to-use-post-processing.html)

```cpp
sceneView.SetPostEffects({XOS::Nerion::PostEffect::Bloom(0.75f, 4, 2),
                          XOS::Nerion::PostEffect::FXAA}); // 只处理这一层
renderer.SetOutputTransform({XOS::Nerion::ToneMapping::ACES_FILMIC, 1.0f, true});
renderer.SetPostEffects({XOS::Nerion::PostEffect::Bloom(0.5f, 4, 2),
                         XOS::Nerion::PostEffect::OUTPUT,
                         XOS::Nerion::PostEffect::FXAA}); // 合成 → HDR Bloom → 输出色彩变换 → FXAA
```

用 `scene.post_effects_enabled_ = false` 暂停该场景所有相机的后处理堆栈，用 `sceneView.post_effects_enabled_ = false` 暂停单个 View，用 `renderer.SetPostEffectsEnabled(false)` 暂停整帧堆栈。重新开启会恢复配置。`sceneView.ClearPostEffectsOverride()` 恢复继承场景堆栈。色调映射、屏幕空间光照和物体描边各有自己的开关。重新开启依赖深度的效果后，先渲染一次以准备深度，再使用 `Compose()`。

普通 Bloom 按 r187 的横向卷积、纵向卷积与加法叠加运行。相同尺寸和格式的中间图可在同一堆栈及相邻 View 之间复用。第三个参数可以选 `1`、`2` 或 `4`。默认值 `1` 保持参考分辨率。整帧未设置 `OUTPUT` 时，输出变换仍在整帧效果前执行。`Film()` 随时间改变颗粒图案，`FilmAt(seconds)` 可固定噪声相位用于截图。 [Three.js BloomPass](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/postprocessing/BloomPass.js) · [Three.js FilmPass](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/postprocessing/FilmPass.js)

`sceneView.SetPostEffects({XOS::Nerion::PostEffect::Afterimage(0.9f)})` 给单个 View 加残影。也可以把 `Afterimage()` 加到整帧堆栈中，默认衰减系数为 0.96。每个 Afterimage 阶段在所属 View 或整帧堆栈中复用两张 RGBA16F 历史纹理。`Render()`、`Compose()` 及对应的离屏读回推进历史。PNG 导出使用临时纹理，保留原来的历史。切换尺寸或改变堆栈中的阶段类型顺序会重置相关历史，调整衰减系数保留历史。切换镜头时也可以调用 `ResetPostProcessingHistory()`。 [Three.js r187 AfterimageShader](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/shaders/AfterimageShader.js)

`sceneView.SetPostEffects({XOS::Nerion::PostEffect::Bokeh(6.0f, 0.028f, 0.08f)})` 为 3D View 添加景深，也可通过 `Scene::SetPostEffects` 为该 Scene 的各个 View 设置默认效果。三个参数依次为焦平面距离、失焦时的模糊强度、归一化的最大模糊量。透视和正交相机均可用。模糊强度或上限为零时跳过景深。

景深属于 `SceneView` 的后处理堆栈，在与其他 View 合成前执行。首次开启后绘制一次即可捕获深度，之后可只调整焦距并调用 `Compose()`。这一阶段复用该 View 已写入的深度和平时的后处理缓冲。关闭深度写入的透明材质使用下方已有的场景深度，模糊覆盖度保留预乘 Alpha，便于在透明窗口或 Skia 图层上合成。 [Three.js r187 BokehPass](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/postprocessing/BokehPass.js)

在 View 堆栈加入 `XOS::Nerion::PostEffect::UnrealBloom(0.85f, 0.4f, 0.85f)` 可以开启五级光晕，参数依次为强度、半径和亮度阈值。使用 `UnrealBloomOptions::tints_` 可以单独设置每一级的线性 RGB 染色。整帧同样可用。对 HDR 场景，把它放在 `PostEffect::OUTPUT` 之前，并用 `SetOutputTransform` 开启色调映射或线性 HDR。零强度跳过高亮提取和模糊。光晕覆盖度随颜色一起合成，透明 View 可以叠在 Skia 图层上。 [Three.js r187 UnrealBloomPass](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/postprocessing/UnrealBloomPass.js)

`XOS::Nerion::PostEffect::SMAA` 使用 Three.js 的 SMAA 1x Medium 算法平滑几何轮廓，也支持透明 View 的覆盖度边缘。可加入 View 堆栈，或使用 `renderer.SetPostEffects({XOS::Nerion::PostEffect::SMAA, XOS::Nerion::PostEffect::OUTPUT})` 在整帧转为显示色彩前执行。边缘图和权重图复用临时纹理。查找表随库打包并按设备缓存。 [Three.js r187 SMAAPass](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/postprocessing/SMAAPass.js)

`ColorLut::Load` 可读独立的三维 `.cube`、均匀网格 `.3dl` 以及横向或纵向 PNG/JPEG 条带。使用 `ColorLut::FromSamples` 可直接传入按红、绿、蓝轴顺序排列的体素。查找表首次使用时上传成原生 3D 纹理，之后可由多层 View 和连续帧共享。强度为零时跳过调色，透明图层保留覆盖度。

```cpp
#include <nerion/postprocess/color-lut.h>

const auto grade = XOS::Nerion::ColorLut::Load("look.cube");
sceneView.SetPostEffects({XOS::Nerion::PostEffect::Lut(grade, 0.75f)});
```

View 堆栈在线性合成之前运行。整帧 LUT 可以按素材的输入色域放在 `OUTPUT` 前或后。例如显示空间 LUT 可用 `renderer.SetPostEffects({XOS::Nerion::PostEffect::OUTPUT, XOS::Nerion::PostEffect::Lut(grade)})`。NXR 使用 `.cube` 的输入域进行归一化。图片条带和均匀网格 `.3dl` 使用 RGBA8，`.cube` 和程序传入的浮点采样使用 RGBA16F。 [Three.js r187 LUTPass](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/postprocessing/LUTPass.js)

#### RGB 半色调

`PostEffect::Halftone()` 使用 Three.js r187 的 RGB 点阵。通过 `HalftoneOptions` 可选择圆点、椭圆、线、方形或菱形，并分别设置三色网格的角度、像素间距、散布、混合和灰度输出。对于规则网格，渲染器可把网点半径以 16 位精度打包到一张复用的 RGBA8 临时纹理，再按原分辨率计算轮廓和抗锯齿。启用散布、网点间距超出缓存范围或中间图过大时，会直接采样原图。两条路径都保持源像素的 Alpha 覆盖率，适合叠加带透明背景的 View。 [Three.js r187 HalftonePass](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/postprocessing/HalftonePass.js)

```cpp
sceneView.SetPostEffects({XOS::Nerion::PostEffect::Halftone({
    .radius_ = 6,
    .blending_ = 0.75f,
    .shape_ = XOS::Nerion::HalftoneOptions::Shape::ELLIPSE,
    .blend_ = XOS::Nerion::HalftoneOptions::Blend::MULTIPLY
})});
```

`xmake run viewer --halftone` 在窗口里预览整帧效果。下列命令在 macOS 上用 ANGLE Metal 对照包含高对比色块和随机散布的图。可在对照命令末尾追加 GLES 和 Vulkan 的采集路径。

```sh
xmake run render_tests --backend=metal --halftone --output=/tmp/nxr-halftone.ppm
NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs /path/to/three-r187 \
    --halftone /tmp/nxr-halftone.ppm
```

原版 Three.js 的伪随机采样对 GPU 的正弦精度敏感。跨驱动验收时，将采集与对照命令都切换到 `--halftone-flat`，并使用默认的 SwiftShader 参考。此模式用实色输入和零散布隔离随机采样差异，逐行验证全部五种形状和混合模式。软件参考的圆点和菱形使用按原版双驱动测量设定的边缘阈值，其余行以及 NXR 后端之间仍使用通用阈值。 [Three.js r187 HalftoneShader](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/shaders/HalftoneShader.js)

用 Samba FBX 和 Skia HUD 测量全帧开销时，可运行下列命令。使用同一个窗口分辨率和动画，切换 `--backend=gles` 或 `--backend=vulkan` 后依次采样。移除 `--halftone` 可采集同场景的无滤镜基线。

```sh
xmake run viewer --backend=metal --model="/path/to/Samba Dancing.fbx" --clip=mixamo.com \
    --skia-hud --halftone --profile --frames=480 --cpu-budget=0 --gpu-budget=0
```

#### 纹理叠加

`PostEffect::TextureOverlay(texture, opacity)` 可放进 View 或整帧的后处理堆栈。它将纹理铺满当前目标，沿用纹理的色彩空间、过滤与 mipmap 设置。透明度为 0 时跳过，为 1 时替换整张图像。普通纹理使用直通 Alpha，已预乘的纹理可将第三个参数设为 `true`。叠加共用后处理的临时目标，重复合成同一个保留 View 时，每次都读取它原来的图像。 [Three.js r187 TexturePass](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/postprocessing/TexturePass.js)

```cpp
const auto overlay = XOS::Nerion::Texture::Load("overlay.png");
view.SetPostEffects({XOS::Nerion::PostEffect::TextureOverlay(overlay, 0.5f)});
```

使用 `render_tests --texture-overlay --output=/tmp/NXR-Overlay.ppm` 采集，再运行 `node benchmark/tests/three-reference.mjs /path/to/three-r187 --texture-overlay /tmp/NXR-Overlay.ppm`。对照覆盖半透明叠加、保留 Alpha 的全量替换和连续叠加。

#### 数字故障

`PostEffect::Glitch()` 按 Three.js r187 的节奏绘制干扰条、色散和雪花。View 与整帧堆栈各自维护播放时序。默认每隔 120 到 240 次合成触发强故障，随后是一段较弱的干扰。空闲帧跳过该效果的绘制，活跃帧复用全屏管线和临时目标。设置 `go_wild_` 可以每帧触发强故障。位移图尺寸通过 `displacement_size_` 指定，`seed_` 使播放可重复。PNG 导出和失败提交不会推进播放。雪花可以改变透明覆盖率，颜色以预乘 Alpha 写入合成目标。 [Three.js r187 GlitchPass](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/postprocessing/GlitchPass.js)

```cpp
view.SetPostEffects({XOS::Nerion::PostEffect::Glitch({.go_wild_ = true})});
```

桌面示例用 `--glitch` 或 `--glitch-wild`。用 `render_tests --glitch --output=/tmp/NXR-Glitch.ppm` 导出原图、强故障、弱故障、空闲帧、下一次触发和连续强故障，再用 `node benchmark/tests/three-reference.mjs /path/to/three-r187 --glitch /tmp/NXR-Glitch.ppm` 对照。macOS Apple M4 上三个 NXR 后端的最大单通道差为 1/255。以 `NXR_REFERENCE_ANGLE=metal` 运行时，三个后端与原版的最大单通道差为 1/255。SwiftShader 的原版雪花分布逐像素不同，软件对照校验带饱和约束的色差和每帧平均亮度偏差。 [Three.js r187 DigitalGlitch](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/shaders/DigitalGlitch.js)

#### 双 View 转场

`TransitionView` 持有两个独立 View。每侧可使用自己的 Scene、相机、Skia 或嵌套 View Tree。结果先执行转场，再应用该 View 的后处理和滤镜。进度 0 显示起始 View，进度 1 显示结束 View。可选纹理使用红色通道做擦除，阈值为 0 时使用硬边。透明图层按预乘 Alpha 混合。用 `UpdateView` 先绘制两侧后，可以只改变进度并调用 `Compose`。连续执行的同尺寸转场共用中间目标。 [Three.js r187 RenderTransitionPass](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/postprocessing/RenderTransitionPass.js)

```cpp
auto& transition = renderer.CreateView<XOS::Nerion::TransitionView>(
    XOS::Nerion::SceneView{firstScene, firstCamera}, XOS::Nerion::SceneView{secondScene, secondCamera});
transition.SetMask(XOS::Nerion::Texture::Load("wipe.png", XOS::Nerion::TextureColorSpace::LINEAR), 0.17f);
transition.SetProgress(0.4f);
```

用 `render_tests --transition --output=/tmp/NXR-Transition.ppm` 采集五个固定时刻，再运行 `node benchmark/tests/three-reference.mjs /path/to/three-r187 --transition /tmp/NXR-Transition.ppm`。对照默认使用 SwiftShader，设置 `NXR_REFERENCE_ANGLE=metal` 可使用 ANGLE Metal。macOS Apple M4 上的 Metal、GLES/ANGLE 和 Vulkan/MoltenVK 输出逐字节一致，与 Three.js r187 的两套参考最大单通道差均为 1/255。

#### CubeTexturePass

`CubeTexture::Load(paths)` 读取 +X、−X、+Y、−Y、+Z、−Z 顺序的六张方形 PNG 或 JPEG。`CubeTexture::FromFaces(images)` 接受同样顺序的 RGBA8 图像。默认从 sRGB 解码并线性过滤，也可指定线性输入或最近邻采样。立方体边界使用相邻面像素过滤，当前使用基础纹理级。

```cpp
auto sky = XOS::Nerion::CubeTexture::Load(paths);
renderer.SetPostEffects({XOS::Nerion::PostEffect::CubeMap(camera, sky, 0.6f), XOS::Nerion::PostEffect::OUTPUT});
```

同一效果可用于 SceneView、Skia View 或其他图层的堆栈。组合时借用指定的透视相机，图案随旋转和缩放变化，构图比例取自接收图层。透明混合使用面纹理的 Alpha 与效果透明度的乘积。多个图层可以共享同一个 `CubeTexture`。 [Three.js CubeTexturePass](https://threejs.org/docs/pages/CubeTexturePass.html)

macOS Apple M4 上，八组方向、接缝、缩放、过滤与透明度对照的 RGB 在三个 NXR 后端之间逐字节一致。与 Three.js r187 的 ANGLE Metal 参考相比，平均差为 0.0006/255，最大通道差为 2/255。SwiftShader 参考的平均差为 0.0305/255，最近邻采样的五个边界像素差超过 8/255，其余区域的最大通道差为 2/255。以下命令会在结束时清理编译产物和临时图像。

```sh
export NXR_THREE_DIRECTORY="$reference_dir/node_modules/three"
python3 benchmark/run-clean.py -m release -- sh -ec '
    xmake build render_tests
    xmake run render_tests --backend=metal --cube-texture --output="$NXR_TEST_RUN_DIR/cube.ppm"
    NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs \
        "$NXR_THREE_DIRECTORY" --cube-texture "$NXR_TEST_RUN_DIR/cube.ppm"
'
```

#### RenderPixelatedPass

`Scene::SetRenderPixelated` 为同一场景的各个 SceneView 设置像素尺寸、法线亮边和深度暗边。`SceneView::SetRenderPixelated` 可为某台相机独立配置，传入 `std::nullopt` 可关闭该 View 的场景像素化。

```cpp
scene.SetRenderPixelated(XOS::Nerion::RenderPixelatedOptions{
    .pixel_size_ = 6,
    .normal_edge_strength_ = 0.3f,
    .depth_edge_strength_ = 0.4f,
});
```

三个后端以低分辨率绘制场景颜色，再按最近邻放大。法线亮边为零时跳过法线绘制。法线绘制覆盖三角网格，复用当前骨骼姿态和 Morph 权重。点和线仍参与低分辨率颜色绘制。中间纹理按尺寸复用，场景像素化在 View 的图像后处理堆栈前执行。启用时使用单采样，景深需要采样时额外保留居中的全分辨率深度。描边增益影响预乘颜色，Alpha 上限为 1。 [Three.js r187 RenderPixelatedPass](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/postprocessing/RenderPixelatedPass.js)

在 Apple M4 上，关闭描边、仅深度、仅法线和组合描边四组 RGB 在 Metal、GLES/ANGLE、Vulkan/MoltenVK 之间逐字节一致。与 Three.js r187 的 ANGLE Metal 和 SwiftShader 参考对比，最大单通道差均为 1/255。以下命令在退出时清理编译产物和对照图。

```sh
export NXR_THREE_DIRECTORY="$reference_dir/node_modules/three"
python3 benchmark/run-clean.py -m release -- sh -ec '
    xmake build render_tests
    xmake run render_tests --backend=metal --render-pixelated --output="$NXR_TEST_RUN_DIR/pixelated.ppm"
    NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs \
        "$NXR_THREE_DIRECTORY" --render-pixelated "$NXR_TEST_RUN_DIR/pixelated.ppm"
'
```

#### 物体描边

```cpp
mesh->outline_ = XOS::Nerion::ObjectOutline{.width_ = 2, .color_ = {1, 0.4f, 0, 1}};
scene.object_outlines_enabled_ = true;
scene.object_outline_antialiasing_ = XOS::Nerion::OutlineAntialiasing::FXAA;
```

场景后处理完成后叠加 Sobel 描边，再执行一次轮廓抗锯齿。可以选择 `FXAA`、`SMAA`、`NONE` 或 `AUTO`。关闭场景描边，或没有可见元素启用描边时，跳过遮罩和 Sobel Pass。

#### OutlinePass

选中的网格或整个组可以加入 Scene 或 SceneView 的后处理堆栈。配置包括可见边颜色、遮挡边颜色、描边强度和厚度、光晕、脉冲、降采样比例及可选覆盖纹理。网格遮罩使用居中的相机投影和当前骨骼、Morph 姿态。点和线仍正常绘制，描边遮罩覆盖三角网格。 [Three.js r187 OutlinePass](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/postprocessing/OutlinePass.js)

```cpp
scene.SetPostEffects({XOS::Nerion::PostEffect::Outline(XOS::Nerion::OutlineOptions{
    .selected_ = {mesh},
    .visible_edge_color_ = {0.12f, 0.80f, 0.35f, 1},
    .hidden_edge_color_ = {0.85f, 0.18f, 0.10f, 1},
    .edge_glow_ = 0.6f,
})});
```

用 `UpdateView` 更新选择或相机后，`Compose` 可以复用遮罩以调整边色、光晕和纹理。中间纹理按尺寸复用，关闭光晕会跳过宽模糊。当边缘强度为零且没有覆盖纹理时，跳过描边。Apple M4 上三后端的可见和遮挡边、光晕、纹理三组 RGB 逐字节一致，与 Three.js r187 的 ANGLE Metal 和 SwiftShader 参考最大单通道差为 1/255。

```sh
export NXR_THREE_DIRECTORY="$reference_dir/node_modules/three"
python3 benchmark/run-clean.py -m release -- sh -ec '
    xmake build render_tests
    xmake run render_tests --backend=metal --outline --output="$NXR_TEST_RUN_DIR/outline.ppm"
    NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs \
        "$NXR_THREE_DIRECTORY" --outline "$NXR_TEST_RUN_DIR/outline.ppm"
'
```

#### Three.js r187 Pass 覆盖范围

- 三后端可用的对应效果包括 `AfterimagePass`、`BloomPass`、`BokehPass`、`ClearMaskPass`、`CubeTexturePass`、`DotScreenPass`、`FilmPass`、`FXAAPass`、`GlitchPass`、`GTAOPass`、`HalftonePass`、`LUTPass`、`MaskPass`、`OutlinePass`、`OutputPass`、`RenderPixelatedPass`、`RenderTransitionPass`、`SAOPass`、`SavePass`、`SMAAPass`、`SSAARenderPass`、`SSAOPass`、`SSRPass`、`TAARenderPass`、`TexturePass` 和 `UnrealBloomPass`。
- `EffectComposer`、`Pass`、`FullScreenQuad`、`ClearPass` 和 `RenderPass` 对应 NXR 的堆栈、内部全屏绘制、Scene/View 清屏与渲染。
- Metal、Vulkan 和支持半浮点颜色附件的 GLES 提供 Scene 级 AO、SSR 和 `Reflector`。启用 `depth_fade_` 后，镜面可作为 SSR 的地面反射。
- `ShaderPass` 对应 `PostEffect::Shader`。Metal、GLES、Vulkan 和 D3D12 均可执行应用自定义的全屏片段和顶点着色器。 [Three.js r187 Pass 源码目录](https://github.com/mrdoob/three.js/tree/r187/examples/jsm/postprocessing)

#### 自定义后处理

将 `PostEffect::Shader` 放入 Scene、View 或整帧后处理栈。每个阶段读取上一步的结果，支持透明背景、Mask 和 HDR。等尺寸的连续阶段复用两张中间图。同一个 `FullscreenShader` 可跨阶段共享，更改数值或纹理时复用已编译的程序。 [Three.js r187 ShaderPass](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/postprocessing/ShaderPass.js)

```cpp
#include <nerion/postprocess/fullscreen-shader.h>
#include <nerion/postprocess/post-effect.h>

// 应用资源按后端提供 sources.gles_、sources.metal_、sources.vulkan_ 或 sources.d3d12_。
auto program = std::make_shared<const XOS::Nerion::FullscreenShader>(sources);
XOS::Nerion::ShaderOptions grade{.program_ = program};
grade.uniforms_[0] = {0.9f, 1.0f, 1.1f, 0.0f};
view.SetPostEffects({XOS::Nerion::PostEffect::Shader(grade)});
```

输入和输出采用当前栈的色彩空间及预乘 Alpha。默认顶点阶段生成全屏三角形，提供左上角为原点的归一化纹理坐标。也可为目标后端提供自定义顶点阶段，顶点 ID 为 0、1、2。可通过 `Mask` 限制效果范围，着色器丢弃的像素在当前阶段输出透明。

- GLES 接收 GLSL ES 3.00。默认片段输入为 `in vec2 texcoord`。使用 `tDiffuse`、`tAux0`、`tAux1`、`tAux2` 采样。GLES 的主输入来自 FBO，采样它时将坐标的 Y 转为 `1.0 - texcoord.y`，应用上传的辅助纹理使用左上坐标。
- Metal 接收 MSL 源码，导出 `NxrShaderFragment` 和可选的 `NxrShaderVertex`。默认片段输入为带 `[[position]]` 的 `float4 position` 和 `float2 uv`。纹理和采样器的槽位 0 至 3 依次绑定主输入与三个辅助输入。
- Vulkan 接收离线编译并验证的 Vulkan 1.1 SPIR-V 字序列，入口为 `main`。默认片段输入位于 location 0。片段采样绑定使用 set 0、binding 0 至 3。
- D3D12 接收 HLSL Shader Model 5.0 源码。片段入口为 `NxrShaderFragment`，输出为 `SV_Target`。使用默认顶点阶段时，片段输入结构按顺序声明 `float4 position : SV_Position` 和 `float2 uv : TEXCOORD0`。可选的 `NxrShaderVertex` 读取 `SV_VertexID`，并使用与片段输入相匹配的输出结构。主图和三张辅助图使用 `t0` 至 `t3`，对应采样器为 `s0` 至 `s3`。

每个阶段最多可用八个 `float4`。下标 0 为输入宽、高及两个倒数，下标 1 至 7 来自 `ShaderOptions::uniforms_`。GLES 通过 `uniform vec4 nxrParams[8]` 读取，Metal 用 buffer 0，Vulkan 用 push constants，D3D12 用 `cbuffer Params : register(b0) { float4 nxrParams[8]; }`。辅助纹理槽缺省时指向主输入，采样坐标遵循主输入的约定。选定的后端需要有对应片段代码。

用 `benchmark/run-clean.py` 构建，在每个后端执行 `render_tests --shader-pass --output=FILE.ppm`。将图集传给 `NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs "$THREE_R187" --shader-pass`。对照覆盖参数变化、三个辅助纹理、自定义顶点、透明裁剪及多阶段堆栈。Apple M4 上，Metal、Vulkan、GLES 的五组输出与 Three.js r187 ANGLE Metal 逐字节一致。

`PostEffect::Ssao` 可加在 `Scene` 或 `SceneView` 的图像堆栈中。它使用三角网格的居中法线和深度，支持透视和正交相机、1 到 64 个固定序列的半球样本，以及原始遮蔽、模糊、深度和法线输出。默认输出将模糊后的可见度乘到当前颜色上，保留 Alpha。修改采样参数或输出模式后，可在已有法线和深度的 View 上直接合成。GLES 需要可渲染的半浮点颜色附件。 [Three.js r187 SSAOPass](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/postprocessing/SSAOPass.js)

```cpp
sceneView.SetPostEffects({XOS::Nerion::PostEffect::Ssao({.kernel_radius_ = 1.1f,
                                                .kernel_size_ = 32})});
```

用 `render_tests --backend=metal --ssao --output=FILE.ppm` 采集两类相机的五组输出，三个后端可共用此参数。`node benchmark/tests/three-reference.mjs "$THREE_R187" --ssao` 接受这三张图进行对照。参考测试为两端锁定采样序列，并为 Three.js 的正交相机选用其着色器已有的正交分支。

Apple M4 上的三后端图集逐字节相同。相对 Three.js r187 的 SwiftShader 参考，整张图集的平均 RGB 通道差为 0.1276/255，差值超过 8/255 的像素占 0.1172%。

`PostEffect::Sao` 支持透视和正交相机。它在 `Scene` 或 `SceneView` 的堆栈中使用三角网格的法线和深度，沿七个螺旋采样点计算遮蔽。可选的高斯滤波在深度突变处停止，减少不同物体之间的遮蔽串色。可输出合成颜色、遮蔽图或法线。与 SSAO 同时使用时，两种效果共用一份网格法线和深度。GLES 需要支持半浮点颜色附件。 [Three.js r187 SAOPass](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/postprocessing/SAOPass.js)

```cpp
sceneView.SetPostEffects({XOS::Nerion::PostEffect::Sao({.intensity_ = 0.16f,
                                               .kernel_radius_ = 28,
                                               .blur_radius_ = 5})});
```

使用 `render_tests --backend=metal --sao --output=FILE.ppm` 采集两个相机的合成、原始遮蔽、滤波结果和法线，三个后端共用此参数。将图集传给 `NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs "$THREE_R187" --sao` 进行逐像素对照。该模式用精确的像素中心计算螺旋随机起始角。`--sao-stock` 使用 Three.js 原版着色器，并以局部平均遮蔽检查原始采样的空间分布。

Apple M4 上三个后端的图集逐字节一致。对齐像素中心后，与 Three.js r187 的 ANGLE Metal 参考相比，平均 RGB 通道差为 0.0139/255，最大差为 1/255。与原版参考相比，合成颜色的平均通道差在 ANGLE Metal 上至多为 0.2162/255，在 SwiftShader 上至多为 0.6431/255。

`PostEffect::Gtao` 支持透视和正交相机、视空间或屏幕空间采样半径、世界坐标裁剪盒和可调 Poisson 去噪。可输出合成颜色、原始遮蔽、去噪结果、线性深度或法线。它与 SSAO、SAO 共用 View 内部的三角网格法线及深度。零混合强度跳过整个效果，诊断模式只运行需要的阶段。GLES 需要可渲染的半浮点颜色附件。 [Three.js r187 GTAOPass](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/postprocessing/GTAOPass.js)

```cpp
sceneView.SetPostEffects({XOS::Nerion::PostEffect::Gtao({.radius_ = 0.6f,
                                                .thickness_ = 0.8f,
                                                .samples_ = 24,
                                                .blend_intensity_ = 0.7f})});
```

用 `render_tests --backend=metal --gtao --output=FILE.ppm` 采集图集，三个后端共用此参数。将图集传给 `NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs "$THREE_R187" --gtao`。对照使用相同的去噪相位，并为 Three.js 的正交深度预览启用着色器的正交分支。`--gtao-stock` 使用 Three.js 自带的去噪噪声分布。

在 Apple M4 上，十二组输出在三个 NXR 后端之间的最大单通道差为 1/255。与使用相同去噪相位的 Three.js r187 ANGLE Metal 对照，平均 RGB 通道差为 0.0028/255，最大差为 1/255。使用 Three.js 自带噪声分布的 ANGLE Metal 对照，平均 RGB 通道差为 0.2172/255。默认由 `SceneView` 生成深度和法线。

已有深度与法线纹理时可以直接供 GTAO 采样。两张图都使用线性颜色空间、从上到下的行序和与 View 相同的相机及像素尺寸。深度图的 R 为投影深度，近面为 0，远面为 1。法线图的 RGB 为视空间单位法线乘 0.5 再加 0.5，Alpha 为 1。当前需要成对提供。没有其他效果需要内部引导图时，这样可以省去一次场景引导图绘制。

```cpp
GtaoOptions ao;
ao.SetGBuffer(depth, normal);
view.SetPostEffects({PostEffect::Gtao(ao)});
```

调用 `ao.SetGBuffer({}, {})` 后重新创建并设置效果，即可恢复自动生成。窗口缩放后同步替换两张纹理。尺寸或颜色空间不匹配会抛出 `std::invalid_argument`。

`PostEffect::Ssr` 可加入 `Scene` 或 `SceneView` 的后处理栈。它复用 View 的网格深度和法线，在透视和正交相机下对当前栈图像追踪反射。可指定接收反射的网格、射线距离、命中厚度、菲涅耳权重、模糊和反射分辨率。诊断模式可查看反射层、深度、法线或接收遮罩。HDR 输入保留反射亮度供后续色调映射，GLES 需要支持半浮点颜色附件。 [Three.js r187 SSRPass](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/postprocessing/SSRPass.js)

```cpp
sceneView.SetPostEffects({XOS::Nerion::PostEffect::Ssr({.opacity_ = 0.8f,
                                               .max_distance_ = 4,
                                               .resolution_scale_ = 0.5f,
                                               .bouncing_ = true})});
```

启用 `bouncing_` 后，第一帧从当前画面取样，此后从上一次成功提交的反射合成画面取样。PNG 导出沿用现有历史。相机切镜时可调用 `ResetPostProcessingHistory()`。用 `render_tests --backend=metal --ssr --output=FILE.ppm` 采集参考图集，三个后端共用参数。将图集传给 `NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs "$THREE_R187" --ssr` 验证。这个模式对齐深度精度、采样坐标和反弹首帧。`--ssr-stock` 保留 Three.js 的 16 位深度与原版采样，并为正交相机启用源码中的正交分支。

Apple M4 上，二十四组 SSR 输出在三个 NXR 后端之间的最大单通道差为 1/255。与对齐采样的 Three.js r187 ANGLE Metal 对照，平均 RGB 通道差为 0.0229/255，半分辨率区域至多为 0.3097/255。保留参考的 16 位深度和原版采样时，整张图集的平均差为 0.0263/255。

`Reflector` 是可直接加入 `Scene` 的平面网格。`Geometry::Plane()` 的局部正面朝向 `+Z`，可通过节点变换把它放在墙面或地板上。每个 View 使用独立的镜像相机，镜面以斜近裁剪面剔除背后几何，再按主画面深度合成。捕获在 GPU 内完成，可配置分辨率、覆盖采样、着色和裁剪偏移。同一 View 的共面镜片共享捕获，顺序渲染的 View 复用兼容的离屏目标。当前捕获深度为一次反射。 [Three.js r187 Reflector](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/objects/Reflector.js)

```cpp
#include <nerion/renderable/reflector.h>
#include <nerion/scene/scene.h>

auto mirror = std::make_shared<XOS::Nerion::Reflector>(
    XOS::Nerion::Geometry::Plane(3.2f, 2.2f),
    XOS::Nerion::ReflectorOptions{.resolution_scale_ = 0.5f});
mirror->position_.Set(0, 1.4f, 0);
scene.Add(mirror);
```

用 `render_tests --backend=metal --planar-reflection --output=FILE.ppm` 采集镜面图集，Metal、GLES、Vulkan 和 D3D12 共用参数。将图集传给 `NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs "$THREE_R187" --planar-reflection`。对照覆盖主相机背后的物体、镜面背后的剔除、半分辨率着色和旋转后的正交镜面。

Apple M4 上，GLES/ANGLE 与 Three.js r187 ANGLE Metal 的四组输出逐字节一致。Metal 和 Vulkan/MoltenVK 彼此逐字节一致，与该参考的平均 RGB 通道差为 0.0298/255，主要来自全分辨率透视镜面上一行的覆盖差异。透视半分辨率着色和旋转正交镜面在三个后端上都与参考逐字节一致。

`ReflectorOptions::depth_fade_` 对应 Three.js 的深度衰减镜面。镜面采样同一张捕获的颜色和深度，按反射物体离镜面的世界空间距离裁剪或衰减，也可按相机角度改变透明度。共面镜片可共享捕获，并分别配置衰减与透明度。SSR 从主画面的深度读取镜面遮挡，并从法线和接收物体遮罩中排除镜面。启用深度衰减后，镜面捕获使用单样本深度。 [Three.js r187 ReflectorForSSRPass](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/objects/ReflectorForSSRPass.js)

```cpp
XOS::Nerion::ReflectorOptions options;
options.resolution_scale_ = 0.5f;
options.depth_fade_ = XOS::Nerion::ReflectorDepthFade{.max_distance_ = 4.0f, .opacity_ = 0.8f};
auto floor = std::make_shared<XOS::Nerion::Reflector>(XOS::Nerion::Geometry::Plane(8, 10), options);
floor->rotation_.x_ = -1.57079633f;
scene.Add(floor);
sceneView.SetPostEffects({XOS::Nerion::PostEffect::Ssr({})});
```

通过 `benchmark/run-clean.py` 构建后，用 `render_tests --backend=metal --depth-mirror --output=FILE.ppm` 采集图集，也可切换 GLES、Vulkan 和 D3D12。将图集传给 `NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs "$THREE_R187" --depth-mirror`。在 Apple M4 上，六组输出在 Metal、GLES 和 Vulkan 上逐字节一致。与原版 Three.js r187 对照，ANGLE Metal 的平均 RGB 通道差为 0.0199/255，SwiftShader 为 0.2212/255。

`Mask` 用独立场景和相机决定后续效果的范围，`ClearMask` 恢复全图处理。可对单个 View 配置，也可对最终合成画面配置。遮罩绘制时读取相机和场景的最新状态。将第三个参数设为 `true` 可反选，将第四个参数设为 `false` 可保留旧覆盖并只更新当前几何覆盖的区域。遮罩外保留每个效果执行前的颜色和透明度。 [Three.js r187 MaskPass](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/postprocessing/MaskPass.js)

```cpp
view.SetPostEffects({XOS::Nerion::PostEffect::Mask(maskScene, maskCamera),
                     XOS::Nerion::PostEffect::Bloom(0.65f, 4, 2),
                     XOS::Nerion::PostEffect::ClearMask(),
                     XOS::Nerion::PostEffect::FXAA});
```

在配置好原生后端和 Playwright 后，使用固定的 Three.js r187 目录复现遮罩对照。参考场景使用原版模板缓冲通道，对裁剪纹理、反选和局部更新后的 RGB 逐字节比较。

```sh
export THREE_R187=/path/to/three-r187
python3 benchmark/run-clean.py -m release --vulkan=y -- sh -ec '
    xmake build render_tests
    for backend in metal gles vulkan; do
        xmake run render_tests --backend="$backend" --mask --output="$NXR_TEST_RUN_DIR/$backend.ppm"
    done
    node benchmark/tests/three-reference.mjs "$THREE_R187" --mask \
        "$NXR_TEST_RUN_DIR/metal.ppm" "$NXR_TEST_RUN_DIR/gles.ppm" "$NXR_TEST_RUN_DIR/vulkan.ppm"
'
```

`PostEffect::Save` 将当前位置的图像保存在 GPU，可放在 View 或整帧堆栈中的任意两个效果之间。同一个 `PostCapture` 在每个渲染器上各自保存最后一次成功提交的图像。用 `TextureOverlay(capture)` 可在同一帧后续效果或其他 View 中使用它。GPU 图像保留 HDR 和预乘 Alpha，读回和 PNG 使用 RGBA8。需要保留色调映射结果时，把保存点放在 `OUTPUT` 之后。 [Three.js r187 SavePass](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/postprocessing/SavePass.js)

```cpp
XOS::Nerion::PostCapture beforeBloom;
sceneView.SetPostEffects({XOS::Nerion::PostEffect::Save(beforeBloom),
                          XOS::Nerion::PostEffect::Bloom(0.75f, 4, 2)});
renderer.RenderToImage(sceneView, {1280, 720});
renderer.SavePng(beforeBloom, "before-bloom.png");
```

用 `render_tests --backend=metal --save-pass --output=FILE.ppm` 采集三个保存点和最终输出，同样支持 GLES 与 Vulkan。可将三张图传给 `node benchmark/tests/three-reference.mjs "$THREE_R187" --save-pass`，与原版 `SavePass` 和 `TexturePass` 的图集逐字节比较。测试可通过 `benchmark/run-clean.py` 运行并在退出时清理输出。

把空列表传给对应的 `SetPostEffects` 可关闭该级堆栈。桌面示例可用 `xmake run viewer --fxaa` 预览。`render_tests --fxaa` 和 `render_tests --fxaa-view` 分别采集整帧和单 View 的 FXAA，均通过 `--output=FILE.ppm` 指定路径。将两张图传给 `node benchmark/tests/three-reference.mjs /path/to/three-r187 --fxaa`，可用同一线性参考场景核对两级输出。

若要单独比较 FXAA 着色器，可以用 `render_tests --fxaa-input` 导出未处理帧，再把其路径设为 `NXR_FXAA_INPUT`。Three.js 会对该输入执行自身的 FXAA。Metal、GLES 和 Vulkan 都可通过 `renderer.SetOutputTransform({.linear_hdr_ = true})` 保留线性高亮，再转换为 RGBA8 输出。

在 `Scene` 上分别设置 GI、AO、SSR 和图像后处理，同一场景的各个 `SceneView` 会继承这些设置。为某个相机调用相应的 View 方法可以覆盖场景设置。Metal、GLES 和 Vulkan 支持漫反射间接光、接触 AO、屏幕空间反射和 FXAA。GLES 的 GI、AO 和 SSR 需要可渲染的 RGBA16F 颜色附件，可通过能力查询确定。 [Khronos 半浮点颜色附件扩展](https://registry.khronos.org/OpenGL/extensions/EXT/EXT_color_buffer_half_float.txt)

#### 渲染质量

```cpp
scene.SetRenderQuality(XOS::Nerion::RenderQuality::NORMAL);
scene.SetRenderQuality(XOS::Nerion::RenderQuality::HIGH);
```

默认 `NORMAL`。普通档的验收目标是同场景画面达到 Three.js r187 WebGL 水平，在相同设备和画质下 p50、p95 帧耗时均至多为其三分之一。`HIGH` 以 Eevee 为同场景画质基准。双方表现有差异时，在相同相机、曝光和输出变换下用 Cycles 作为物理参考，选取更接近参考的一方。高质量档启用带历史过滤的 GI 和 SSR，以及半分辨率角度遮挡。`scene.GetRenderQuality()` 读取当前档位。

**实时预览和静帧采样**

```cpp
scene.SetHighQualityRendering();
scene.shadows_enabled_ = true;
scene.environment_ = XOS::Nerion::Environment::LoadHdr("studio.hdr");
mesh->cast_shadow_ = true;
mesh->receive_shadow_ = true;
```

高质量档下，如果 Scene 有不透明背景，未启用像素化、MSAA、SSAA 或 TAA，且没有指定后处理堆栈，SceneView 会自动使用 FXAA。可用 `scene.automatic_edge_filter_ = false` 关闭。显式设置的堆栈优先，包括 `sceneView.SetPostEffects({})`。

静物预览可再调用 `scene.SetTaa(XOS::Nerion::TaaOptions{.samples_per_frame_ = 1})`，保持同一个 SceneView 和固定镜头，连续更新渲染 32 次得到完整静帧。相机变化会自动重新累积，手动修改几何、材质或灯光后调用 `sceneView.ResetTaa()`。动画可改用 `scene.SetTaa(std::nullopt)` 和 `scene.SetSsaa(XOS::Nerion::SsaaOptions{.samples_ = 4})`，在同一帧内完成四次采样，单帧开销随样本数增加。

高质量 SSAA 和 TAA 使用 [Eevee 的 Halton 子像素序列](https://github.com/blender/blender/blob/v4.3.2/source/blender/draw/engines/eevee_next/eevee_sampling.cc#L124-L142)，按 [Film 重建滤波](https://github.com/blender/blender/blob/v4.3.2/source/blender/draw/engines/eevee_next/eevee_film.cc#L677-L740) 在 1.5 像素半径内对邻域加权。用高斯近似 Blackman–Harris 窗，并按亮度降低孤立高光的权重。跨帧仍用 Nerion 的线性累积。普通档保留 Three.js r187 的采样序列。

高质量档启用阴影后，静态 HDR 环境最多利用三个空闲灯光槽和阴影图集的剩余空间，为主要入射方向生成近似阴影。已有灯光优先，实时探针和局部盒投影不参与，也不从 GPU 回读环境图。设置 `scene.environment_shadows_enabled_ = false` 可单独关闭环境投影。`sceneView.SetHighQualityShadows(false)` 会一并关闭该 View 的环境投影。

高质量档对设置了角半径的方向光使用稳定的圆盘采样。物体接地时保留窄阴影，遮挡物离开接收面时半影随距离变宽。用 `sceneView.SetHighQualityShadows(false)` 可单独恢复普通阴影过滤，传 `std::nullopt` 恢复跟随 Scene。灯光的 `shadow_source_angle_` 以弧度指定角半径，对应 Blender 太阳角直径的一半。

高质量档的接触 AO 沿两个屏幕方向扫描，将近处表面的遮挡区间合并到接收面半球的角度掩码中，避免重叠样本重复变暗。它沿用现有 AO 缓冲和深度、法线引导重建。手动设置 AO 时可用 `ScreenSpaceAmbientOcclusionOptions{.horizon_visibility_ = true}` 选择这个采样方式。它影响环境漫反射，高质量档还将矩形灯的漫反射和多次散射纳入接触遮挡。 [Blender Eevee Horizon Scan](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_horizon_scan_eval_lib.glsl#L131-L193)

高质量档的 GI 通常按半分辨率采样，超过每 View 262,144 个半分辨率采样点时改用四分之一分辨率并保留引导重建。SSR 在粗糙表面追踪多个 GGX 反射方向，再按深度、法线和材质重建。静止相机会跨 View 更新累积新方向，移动相机使用固定取样序列和历史重投影。光滑镜面保持单射线和较窄的重建范围。Scene 或 View 的单项设置优先，传入 `std::nullopt` 可单独关闭某项，`scene.ResetScreenSpaceLighting()` 可让三项重新继承预设。应用在下次渲染或更新 View 时应用新设置。使用现有场景 MSAA 时，屏幕空间照明需要的可采样深度会选择单样本路径。设备缺少相应深度或颜色附件时继续绘制基础场景。

桌面示例用 `--quality=normal` 或 `--quality=high` 选择启动档位。运行 `xmake run viewer --backend=metal --indirect-light --quality=high` 后按 **H** 在窗口中切换。`render_tests --high-quality-check` 验证开关、Alpha、View 覆盖以及重新开启时的历史。用 `--screen-lighting=quality --output=FILE.ppm` 导出已积累历史的画面。`quality-spiral` 只切换 AO 采样，可与 `quality` 对比接触遮挡。`off` 导出同镜头的基础画面。

金属、透射玻璃与多光源阴影的对照场景共享 GLB 几何、材质和相机。矩形光通过有标记的灯节点传递姿态与功率，由测试程序还原为 `RectAreaLight`。以下命令生成三组资产和六张 Blender 参考图，再用指定后端拍摄其中一组。将 `glass` 换成 `metal` 或 `mixed` 可切换场景，`--no-shadows` 可单独检查阴影影响。省略 `--output` 可测量相同分辨率下 100 帧从更新到 GPU 完成的 p50 和 p95。

```sh
blender -b --factory-startup --python-exit-code 1 -P benchmark/samples/desktop/material-light-reference.py -- build/material-light
xmake run render_tests --backend=metal --material-light-room=build/material-light/glass.glb --output=build/material-light/glass-metal.ppm
```

普通模式帧耗时对比使用同一 GLB，两端各预热 7 帧再测 100 帧，记录场景更新开始至 GPU 完成的 P50 和 P95。计时区间内不读取像素。浏览器端应确认日志里的 WebGL 驱动使用同一块 GPU。以下是 macOS 的示例，`THREE_DIR` 指向 Three.js r187 包目录。

```sh
xmake run render_tests --backend=metal --material-light-room=build/material-light/glass.glb --material-light-normal
NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs "$THREE_DIR" --material-light-room-bench build/material-light/glass.glb
```

比较哪组设置更接近 Cycles 时，使用相同 GLB、导出的相机、640×400 和 ACES 曝光 1。原生采集默认使用高质量模式，加 `--material-light-normal` 可采集普通模式。Three.js 使用 `three-reference.mjs --material-light-room` 加同一个 GLB 路径，通过 `NXR_REFERENCE_PPM` 导出并将输出重命名为 `场景-three.ppm`。将该图与原生后端的 `场景-模式-后端.ppm` 放入同一目录，再用 `compare-material-light.py 参考目录 --rank-cycles 采集目录 输出目录` 生成排序和对照图。加 `--include-d3d12` 会同时要求每个场景、每个档位的 D3D12 截图。评分使用对 Cycles 的平均 RGB 通道绝对误差，各后端和各场景分别等权。

高质量档有独立的画质验收命令。把四个后端的高质量原图命名为 `场景-high-后端.ppm` 或同名 PNG，例如 `glass-high-d3d12.ppm`。参考目录包含相应 GLB 和 Blender 参考图。以下命令逐一检查整帧、地面、三种粗糙度的球心、粗糙铜球的上部高光和下部倒影，以及混合光阴影区域。每项到 Cycles 的平均绝对误差和第 95 百分位绝对误差都须小于或等于 Eevee。报告列出未通过的场景、区域和后端，同时命令返回非零状态。

```sh
python3 benchmark/tests/compare-material-light.py build/material-light --check-high build/high-captures build/high-report
```

在上面三组参考图的基础上，下面的脚本补充矩形灯、方向光、点光、聚光灯、台阶和六组 HDR 环境，共 15 组。分别在对应设备上把 `--capture metal` 换成 `--capture gles`、`--capture vulkan` 和 `--capture d3d12`，需要时用 `--angle-dir` 指定 ANGLE 库目录。把四组无损采集文件汇入同一目录，再执行最后一行。

```sh
blender -b --factory-startup --python-exit-code 1 -P benchmark/samples/desktop/lighting-sweep.py -- build/material-light
python3 benchmark/tests/compare-lighting-sweep.py build/material-light build/lighting-captures --runner /path/to/render_tests --capture metal --film
python3 benchmark/tests/compare-lighting-sweep.py build/material-light build/lighting-captures --compare build/lighting-report --film
```

`--film` 额外采集 32 样本静帧。报告单独统计 Cycles 参考图高对比边缘上的误差，并输出三倍放大的金环对照图。实时高质量档的验收仍按整帧和各区域独立判定，未达标时命令返回非零状态。单个场景可用 `render_tests --backend=metal --material-light-room=build/material-light/studio.glb --material-light-ibl=build/material-light/studio.hdr --material-light-taa --output=studio-taa-metal.ppm`。

高质量档默认在 10 个世界单位内采集漫反射间接光，可通过 `ScreenSpaceIndirectLightOptions::max_distance_` 调整。在缺少环境补光的多次反弹场景中，采样射线提前离开屏幕时，着色器会根据剩余行程补偿部分间接光，在视口边缘降低补偿。屏幕外物体的遮挡和反射仍是近似值。

启用 GI 历史时，静止相机每次更新会旋转六条漫反射采样方向，用已有历史图积累新的光照样本。相机移动时使用固定的空间采样。镜头切换可调用 `renderer.ResetPostProcessingHistory()`，下一帧从初始方向开始。

用以下命令生成 Eevee 对照，默认省略 `--eevee` 时生成 Cycles 路径追踪参考。两种参考共用几何、镜头、材质和 ACES 输出，用均匀环境近似 Nerion 的补光。Eevee 启用屏幕空间光线追踪、降噪和 Fast GI。Nerion 的 `render_tests --screen-lighting=quality-bench` 测量移动镜头从更新到 GPU 完成的帧耗时，`--screen-lighting=quality-bench-still` 测量固定镜头。导出时可用 `--screen-lighting-history-frames=N` 复测不同的历史长度，默认预热 12 帧。

```sh
blender -b --factory-startup --python-exit-code 1 \
    -P benchmark/samples/desktop/indirect-light-cycles.py -- --eevee OUTPUT.png
```

同一个脚本加 `--export-usd OUTPUT.usda` 可导出用于 UE5 USD Stage 的几何、材质、灯光和相机。导入时保留相邻的 `textures/` 目录。曝光、Lumen 模式、预热帧数及引擎间的灯光单位校准仍需在 UE5 采集时记录。

```cpp
if (renderer.SupportsScreenSpaceIndirectLight()) {
    scene.SetScreenSpaceIndirectLight(XOS::Nerion::ScreenSpaceIndirectLightOptions{});
}
if (renderer.SupportsScreenSpaceAmbientOcclusion()) {
    scene.SetScreenSpaceAmbientOcclusion(XOS::Nerion::ScreenSpaceAmbientOcclusionOptions{});
}
if (renderer.SupportsScreenSpaceReflections()) {
    scene.SetScreenSpaceReflections(XOS::Nerion::ScreenSpaceReflectionOptions{});
}
renderer.SetPostEffects({XOS::Nerion::PostEffect::FXAA});
```

GI 对可见表面的一次漫反射去噪，并在世界空间对均匀发光的刚性网格积分。画面外的发光面也能照亮画面内的接收面。世界空间遮挡使用三角形包围盒层次，支持刚性网格和可写入深度的不透明形变网格。形变遮挡按当前帧的 Morph、骨骼和世界变换依次处理。每个 View 先为小网格分配最多 48 份遮挡几何和 384 个三角形。超过 384 个三角形的单个绘制范围按空间分块加入，全部遮挡三角形上限为 4096。射线只检测经过分块里的原始三角形。抗锯齿样本共享发光和遮挡记录。用 `mesh_emitters_` 可以关闭世界空间积分。AO 只衰减环境漫反射，使用交错采样和深度、法线引导的低分辨率去噪。

`render_tests --backend=metal --dense-world-visibility --output=FILE.ppm` 对比同一个离屏挡板在两种细分密度下的门洞、打开和关闭后首帧，并校验绘制范围和索引发布。可改用 `gles` 或 `vulkan`。`--dense-world-visibility-bench` 在画面验证后单独测量完整帧。

高质量预设默认启用 `screen_diffuse_multibounce_`。场景有直接光且没有环境贴图照明、环境光或探针补光时，屏幕空间 GI 会细化深度交点，用命中面的漫反射率估算后续两次反弹。它复用当前帧的颜色和材质数据，不额外分配渲染目标。遮挡和离屏传输仍有近似误差。如果模型已烘焙间接光，可以保留当前 GI 参数，单独关掉这项估算。

```cpp
scene.SetHighQualityRendering();
if (auto indirect = scene.ScreenSpaceIndirectLight()) {
    indirect->screen_diffuse_multibounce_ = false;
    scene.SetScreenSpaceIndirectLight(*indirect);
}
```

`world_diffuse_bounces_` 可设为 1 至 3。独立 GI 设置默认使用一次反弹，高质量预设使用两次。额外反弹使用世界空间的常量色 Lambert 或 PBR 刚性不透明三角形，每一段检查遮挡与距离。每个 View 的发光体和反弹面共用 48 个三角形名额，其中额外反弹面最多占 24 个。高质量档默认启用 `refine_world_diffuse_patches_`，用预算中剩余的位置细分较大的反弹面，使被挡住和仍受光的区域分别计算。启用世界空间反射时，也可采样这些反弹面上的漫反射辐射。

```cpp
scene.SetScreenSpaceIndirectLight(XOS::Nerion::ScreenSpaceIndirectLightOptions{
    .world_diffuse_bounces_ = 3,
});
```

`render_tests --backend=metal --world-diffuse-bounces --output=FILE.ppm` 采集固定镜头，按顺序展示单次反弹、二次反弹、关闭挡板、重新打开挡板，以及需要第三次反弹的路径在 2 次与 3 次设置下的结果。`--world-diffuse-bounces-bench` 单独计时同一相机和挡板轨迹，也测量开启反弹面细分的帧耗时。`--world-diffuse-relay-detail --output=FILE.ppm` 导出同一挡板轨迹的粗网格、自动细分和细网格参考。三个入口都支持 Metal、GLES 和 Vulkan。

SSR 命中时按粗糙度、射线距离和深度置信度混合反射。启用 `world_space_emitters_` 后，低置信度或离开屏幕的射线会补算恒定发光的刚性不透明三角形，其他未命中的光线保留 IBL。镜面做三角形相交，粗糙面按发光面的立体角和高光分布积分。两个分支都检查与漫反射 GI 相同的刚性和形变遮挡。该选项默认关闭，可独立于漫反射 GI 使用。

启用 `world_space_lit_surfaces_` 后，反射还可保留离屏受光的刚性不透明漫反射面。每个三角形使用面心处的环境光、半球光、光照探针及无阴影的平行光、点光源和聚光灯计算线性辐射亮度。PBR 接收面还会按朝向和投影立体角积分矩形灯。场景启用 IBL 时仍使用屏幕反射和环境回退。高质量预设会同时开启离屏发光物和受光面的反射。打开受光面回退只影响反射，GI 可独立配置。用 `render_tests --backend=metal --lit-world-reflections --output=FILE.ppm` 对照等能量的发光材质，并验证切换灯光颜色后的第一帧倒影和单面矩形灯的朝向。也可选择 GLES、Vulkan 或 D3D12。

GLES 和 Vulkan 将材质响应打包到一张可复用的颜色附件，SSR 与 GI 共享反射写入前的场景快照。光照效果处理完成后，再捕获供玻璃采样的场景颜色。全部不透明材质都达不到反射条件时，可以跳过 SSR。

屏幕空间反射可用 `history_weight_` 开启时域稳定，并用 `downsample_` 选择全分辨率（1）或半分辨率（2）追踪。当前射线命中后，才按接收面的深度、法线和命中距离复用上一帧的反射。世界发光或遮挡记录变化时会重置反射历史。半分辨率结果按完整分辨率的深度、法线、粗糙度和高光响应恢复边缘。

```cpp
scene.SetScreenSpaceReflections(XOS::Nerion::ScreenSpaceReflectionOptions{
    .downsample_ = 2,
    .history_weight_ = 0.86f,
    .world_space_emitters_ = true,
    .world_space_lit_surfaces_ = true,
});
```

这两个设置默认保留直接的全分辨率追踪。每个普通单样本 View 独立保留时域历史，调用 `renderer.ResetPostProcessingHistory()` 可在切镜头时清除。使用 SSAA、TAA 或像素化的 View 继续执行直接追踪。

用 `render_tests --backend=metal --temporal-ssr --output=FILE.ppm` 复现横移轨迹、移除倒影来源、重置历史及全分辨率首帧检查，也可选择 GLES 或 Vulkan。在固定 257 × 161 测试场景上，对齐镜面上的同一世界区域后，三个后端的平均帧间 RGB 通道差由约 `9.58/255` 降至 `4.41/255`。导出的同一帧对照图在三个后端之间的最大通道误差为 `1/255`。

用 `render_tests --backend=metal --world-reflections --output=FILE.ppm` 检查离屏镜面、粗糙反射、屏幕边缘过渡和离屏遮挡。用 `render_tests --backend=metal --deformed-world-visibility --output=FILE.ppm` 对照刚性、Morph、蒙皮和两种形变同时生效时的离屏遮挡，并核验姿态变化后的第一帧。两个入口都可选择 GLES 或 Vulkan。

当环境来自室内探针时，可以通过 `Scene::SetEnvironmentBox()` 指定房间边界。SSR 用同一套局部探针采样计算替换前的反射，镜头移动或射线离开屏幕时仍可读取已捕获的环境。用法见[室内局部反射](#室内局部反射)。

GI 可用 `history_weight_` 开启时域累积。每个 View 保留降采样后的线性辐照度和接收面深度、法线。相机移动后，当前接收点会投影到上一帧，只有通过深度和法线检查的历史参与混合。当前邻域的亮度限制历史的贡献，避免遮挡变化时留下明显拖影。历史随成功提交推进，`Compose()` 只使用已经发布的图层。

```cpp
if (renderer.SupportsScreenSpaceIndirectLight()) {
    scene.SetScreenSpaceIndirectLight(
        XOS::Nerion::ScreenSpaceIndirectLightOptions{.history_weight_ = 0.85f});
}
```

`history_weight_` 默认为 0。发生镜头切换时可调用 `renderer.ResetPostProcessingHistory()`。GI 的时间历史在普通单样本 View 上生效，SSAA、TAA 和像素化 View 继续对各自的采样执行空间去噪。GI 和 AO 可通过 `downsample_` 选择半分辨率或四分之一分辨率，SSR 可通过 `max_steps_` 调节追踪预算。通用贴图及形变几何的世界空间反弹和逐物体运动向量仍待验收。 [Lumen 技术说明](https://dev.epicgames.com/documentation/en-us/unreal-engine/lumen-technical-details-in-unreal-engine)

启用 `mesh_emitters_` 时，离屏发光体或遮挡物改变了世界空间可见性，相关 View 会从当前帧开始重新累积漫反射历史。相机移动时仍按深度和法线重投影。场景材质中没有可参与世界空间积分的发光面时，GI 只读取可见表面，保留常规相机裁剪。

用 `render_tests --backend=metal --temporal-gi --output=FILE.ppm` 复现固定横移轨迹，也可选择 GLES 或 Vulkan。按镜头偏移对齐墙面上的同一世界区域后，三个后端测得平均帧间红通道差从 `1.63831/255` 降到 `0.710333/255`。两种模式的对照图集在三个后端逐字节一致。

传入 `std::nullopt` 可以逐项关闭，传入空列表可以关闭图像后处理。

```sh
xmake run viewer --backend=metal --indirect-light --fxaa
xmake run viewer --backend=metal --indirect-light --no-gi --no-ao --no-ssr
xmake run render_tests --backend=metal --screen-lighting=all --output=/tmp/NXR-ScreenLighting.ppm
```

间接光示例默认在色调映射后应用 FXAA，可用 `--no-fxaa` 关闭。三后端的导出选项 `--screen-lighting` 支持 `off`、`gi`、`ao`、`gi-ao`、仅屏幕空间漫反射的 `gi-screen`、`ssr`、`all` 和关闭世界空间发光体的 `screen-only`。添加 `--screen-lighting-fxaa` 可导出与窗口一致的抗锯齿效果，添加 `--no-shadows` 可分离直接光阴影。

Apple M4 上的 960×640 HDR 场景使用 ACES 输出。Vulkan/MoltenVK 在六组场景光照配置下与 Metal 的最大通道差为 1/255。GLES/ANGLE 在 SSR 与全开配置下各有 6 个通道值相差大于 1/255，其中分布在两个像素上的 5 个通道值相差大于 4/255，最大差为 56/255。各组平均通道差小于 0.001/255。离屏遮挡测试验证同一个红色光源在遮挡物移入光路后停止照亮接收面。

```sh
python3 benchmark/run-clean.py -m release -- sh -ec '
    xmake build render_tests
    for backend in metal gles vulkan; do
        for mode in off gi gi-ao gi-screen ssr all; do
            xmake run render_tests --backend="$backend" --screen-lighting="$mode" --no-shadows \
                --output="$NXR_TEST_RUN_DIR/$backend-$mode.ppm"
        done
        xmake run render_tests --backend="$backend" --gi-bench
    done
    python3 benchmark/tests/compare-indirect.py "$NXR_TEST_RUN_DIR"
'
```

`--gi-bench` 固定 640×420、半分辨率漫反射与同一组遮挡物，报告 15 帧渲染加回读的中位和 p95 耗时。给出 `--output` 可以保存同一画面的 PPM 以验证优化前后的像素。

`--gi-culling-bench` 验证未使用世界空间发光体时，12,000 个画外实例仍被常规相机剔除。基准单独记录场景计划和更新到 GPU 完成的 p50，并记录完整帧 p95。导出 PPM 在计时结束后执行。

Apple M4 上，优化前后的二进制交替运行五轮。画外实例的提交量从 12,000 降至 0，完整帧 p50 中位数分别为 Metal 5.30 → 0.79 ms、GLES/ANGLE 3.26 → 0.96 ms、Vulkan/MoltenVK 3.29 → 0.93 ms。三个后端各自的优化前后输出逐字节一致。

对三个后端分别导出 `--screen-lighting=off` 和 `--screen-lighting=ao`，逐通道计算开启前后的差值即可分离接触 AO。在 macOS Apple M4 的 960×640 夹具中，Metal、GLES/ANGLE 和 Vulkan/MoltenVK 的 AO 差值两两相比最大相差 1/255。

Android ARM64 的系统 EGL/GLES 路径已在 API 33 模拟器上通过离屏验证。在阴影开启与关闭两种情况下，接触 AO 均使几何邻接区域变暗，并保留 Alpha。

macOS 和 iOS 使用同一个 Metal 后端，宿主通过 `AppleLayerSurface` 提供 `CAMetalLayer`。可用 `xmake f -p iphoneos -a arm64 --target_minver=15.0` 配置 iOS SDK 构建。接入应用时使用为相同 iOS 目标构建的依赖。

### Skia HUD

`SceneView` 由 3D 渲染器绘制。用 `Draw` 可以在需要时将任意 Skia 绘制命令提交到 `SkiaView` 自己的 GPU 目标。后续帧可以重复合成同一张 HUD。

```cpp
#include <nerion/isolated.h>
#include <include/core/SkCanvas.h>
#include <include/core/SkPaint.h>

XOS::Nerion::ViewGroup root;
root.Add(XOS::Nerion::SceneView{scene, camera});
auto& hud = root.Add(XOS::Nerion::SkiaView{});
hud.SetBounds({24, 24, 180, 56});
hud.SetFilters({XOS::Nerion::ViewFilter::Opacity(0.85f)});

// 后添加的 3D 预览可以盖在 HUD 上，拥有自己的相机、深度测试和滤镜。
auto& preview = root.Add(XOS::Nerion::SceneView{previewScene, previewCamera});
preview.SetBounds({128, 40, 160, 120});
preview.SetFilters({XOS::Nerion::ViewFilter::Opacity(0.9f)});

renderer.UpdateView(root);
renderer.Draw(hud, [](SkCanvas& canvas) {
    SkPaint paint;
    paint.setColor(SK_ColorCYAN);
    paint.setAntiAlias(true);
    canvas.drawCircle(26, 26, 18, paint);
});
const auto status = renderer.Compose(root);
```

上例使用宿主通过 `Resize` 提供的尺寸和像素比。离屏或需要指定 HUD 分辨率时，可以给 `Draw` 显式传入物理尺寸和像素比。每次 `Draw` 从透明图层开始，回调只在提交线程执行，坐标使用 View 本地逻辑像素，`SkCanvas&` 在回调内有效。需要每帧自动更新的图层可以在构造 `SkiaView` 时传入回调。

Skia Ganesh 按需创建并复用 GPU 上下文，直接绘制到合成器采样的原生图像。Metal 共用设备与命令队列。Vulkan 共用设备与队列并将图层转到 shader-read 布局。GLES 的每个 View 使用自己的 FBO，Skia 与 NXR 共用一个物理 EGLContext，批次交接时会失效 Skia 的状态缓存并重新绑定 NXR 需要的 GL 状态。D3D12 共用设备和图形队列，每个保留图层复用自己的 GPU 纹理与 Skia surface。四个后端都支持用 RGBA16F 图层合成 Skia。

默认构建无需 Skia。用已有 Ganesh SDK 开启 `SkiaView`，同一套 SDK 需包含已启用的 NXR 图形后端。ANGLE 需要含 GLES 的 Skia，macOS 上构建 Skia 时可显式设置 `skia_gl_standard=""`。静态 SDK 如果拆分了依赖库，可使用 `--skia_libs=skia,...` 补充链接库名。Windows 的 D3D12 Skia 支持默认随 `--skia_root` 启用，SDK 需开启 `skia_use_direct3d=true`。使用仅含 GLES 或 Vulkan 的 SDK 时，可用 `--skia_d3d12=n` 关闭 D3D12 的 Skia 能力。

GLES 的 `SupportsSkia()` 在设备初始化时检查 Ganesh 和当前 EGL 驱动的接口。应用可根据结果选择 `SkiaView` 或 `CanvasView`。可用的 GLES 接口会保留，Ganesh GPU 上下文在第一次绘制 Skia 图层时创建。

```sh
python3 benchmark/run-clean.py -m release --skia_root=/path/to/skia \
    --skia_libdir=/path/to/skia/out/Release -- xmake test render_tests/render
```

桌面样例构建启用 `--viewer=y` 后，可用 `xmake run viewer --skia-hud` 查看统一合成的原生窗口。

`xmake run viewer --samba-skia=/path/to/Michelle.glb --fxaa` 展示 SambaDance 动画。通过 `Isolated` 创建 Skia 舞台、3D 角色和前景 Skia HUD。两个 Skia View 在尺寸或像素比变化时重绘，舞蹈播放时只更新角色。离屏版本可通过 `render_tests` 在启用 Skia 的 Metal、GLES、Vulkan 和 D3D12 构建中运行。

用 `xmake run render_tests --backend=metal --samba-skia=/path/to/Michelle.glb --output=/tmp/Michelle-Skia.png` 保存组合画面及独立的 `-Stage.png`、`-Character.png` 和 `-HUD.png`。

#### Skia 图像回归

使用 `render_tests --backend=d3d12 --skia-views --output=skia-view.ppm` 检查 GPU 画布、分层裁剪、滤镜、透明 HDR 混合和异常恢复，并在同一队列复测矩形灯与实时立方体环境。用 `nerion_d3d12_host_tests --headless` 检查同一宿主队列上连续重绘并交接两张 GPU 纹理。

以下命令以 macOS 为例，使用同一套 Ganesh SDK 的 Metal、GLES 和 Vulkan 实现。`THREE_R187` 指向 Three.js r187 源码目录，`SKIA_ROOT` 与 `SKIA_LIBDIR` 指向已构建的 Skia SDK，`ANGLE_HEADERS` 和 `ANGLE_DIR` 分别指向 EGL/GLES 头文件和 ANGLE 动态库目录。Vulkan 通过 `VULKAN_SDK` 或等价的 xmake 选项找到头文件和加载器，并通过 `VK_ICD_FILENAMES` 选择 MoltenVK。 [Three.js r187 的 Michelle.glb](https://github.com/mrdoob/three.js/blob/r187/examples/models/gltf/Michelle.glb)

macOS 的 Ganesh SDK 必须包含 GLES 接口才能配合 ANGLE 绘制 Skia。用 GN 构建时启用 Ganesh 和 GL，将 `skia_gl_standard` 设为 `"gles"`，并独立启用 Metal 和 Vulkan。macOS 默认使用桌面 GL。仅保留桌面 GL 接口的 Skia SDK 会在 `GrGLMakeAssembledGLESInterface` 返回空指针。 [Skia 的平台 GL 设置](https://skia.googlesource.com/skia.git/+/e7674fe610de2eaecd4cd5dcacbdcda45f3c8dea/gn/skia.gni)

```sh
export MICHELLE="$THREE_R187/examples/models/gltf/Michelle.glb"
export ANGLE_DIR
python3 benchmark/run-clean.py -m release --angle_headers="$ANGLE_HEADERS" --vulkan=y \
    --skia_root="$SKIA_ROOT" --skia_libdir="$SKIA_LIBDIR" --skia_libs=skia,skcms \
    -- bash -ec '
    xmake build render_tests
    for backend in metal gles vulkan; do
        args=("--backend=$backend")
        if [[ "$backend" == gles ]]; then args+=("--angle-dir=$ANGLE_DIR"); fi
        if [[ "$backend" == vulkan ]]; then
            xmake run render_tests "${args[@]}" --vulkan-smoke
        else
            xmake run render_tests "${args[@]}"
        fi
        for pose in 0.25 1.10; do
            xmake run render_tests "${args[@]}" --samba-skia="$MICHELLE" --pose="$pose" \
                --output="$NXR_TEST_RUN_DIR/$backend-$pose.png"
        done
    done
    python3 benchmark/tests/compare-samba-skia.py "$NXR_TEST_RUN_DIR"
'
```

Apple M4 上的 Metal、ANGLE GLES 和 Vulkan/MoltenVK 均通过 Skia View Tree、HDR 与 Alpha、保留图层更新及小数边界重采样用例。两帧共导出 24 张 PNG。每个后端的角色轮廓有 34,411 个像素随动画变化，舞台与 HUD 在两帧间逐像素一致。统一线性采样后，跨后端整帧平均 RGB 通道差的最大值从 `0.28489/255` 降到 `0.03463/255`。独立图层和整帧的最大 Alpha 差为 `1/255`。

接入室内局部反射后，用同时启用 GLES、Metal 和 Vulkan 的 Ganesh 重新跑完同一组动画与合成测试。六个后端配对与姿势的整帧平均 RGB 差均低于 `0.033/255`，整帧 Alpha 逐字节一致。

在同一台 Apple M4 上，使用本地构建的三后端 Ganesh 验证 GLES 能力检测。三个后端均通过原生窗口的 Skia HUD、尺寸变化和保留图层验收。Three.js r187 的 Michelle 模型在两个姿势上再次生成 24 张对照图。每个后端有 34,411 个角色轮廓像素变化，两层 Skia 图像各自逐像素保留，六组整帧对照的最大平均 RGB 通道差为 `0.03272/255`，整帧 Alpha 逐字节一致。另用仅包含桌面 GL 的 Ganesh SDK 验证 GLES 的 `SupportsSkia()` 返回 false，原生窗口的 Canvas HUD 通过验收。

## 构建和测试

系统操作由独立的 `platform` 提供。集成方式和各平台能力见 [系统操作后端](components/platform/README.md)。

`nerion` 是静态库，由 `xmake build nerion` 构建。xmake 默认从包仓库解析 oneTBB、GLM 和 stb。已有安装时可用 `--tbb_root=/path/to/oneTBB`、`--glm_root=/path/to/glm` 和 `--stb_root=/path/to/stb`。stb 的路径包含 `include/stb/stb_image.h`。cgltf 与 Draco 随 NXR 源码静态编译。

```sh
python3 benchmark/run-clean.py -m release -- sh -ec '
    xmake test render_tests/render
    xmake build compositor_bench
    xmake run compositor_bench
'
```

macOS 桌面测试程序由 `--viewer=y` 启用。使用现有 GLFW 安装时，添加 `--glfw_root=/path/to/glfw`。GLFW 的头文件和链接依赖由 `viewer` 目标持有。

```sh
python3 benchmark/run-clean.py -m release --viewer=y -- sh -ec '
    xmake build viewer
    xmake run viewer --backend=metal
'
```

macOS 的 GLES 构建通过 `--angle_headers=/path/to/angle/include` 指定 ANGLE 头文件。运行时传入匹配的 ANGLE 库目录。

```sh
python3 benchmark/run-clean.py -m release --viewer=y --angle_headers=/path/to/angle/include -- sh -ec '
    xmake build render_tests
    xmake run render_tests --backend=gles --angle-dir="$1"
    xmake build viewer
    xmake run viewer --backend=gles --angle-dir="$1"
' nxr-gles /path/to/angle/lib
```

测试覆盖场景重挂载、3D 深度、裁剪、滤镜顺序、HUD 叠加和离屏像素。窗口测试可以传入 `--frames=24`，呈现指定帧数后退出。合成器性能基准报告 CPU View Tree 编排时间和目标槽数量。

刚性三角网格默认按相机视锥体剔除。每个几何只计算一次局部边界，离屏网格会在创建绘制指令前被剔除，子节点仍按各自的边界遍历。骨骼、Morph、置换贴图和可能参与离屏投影的网格走保守路径，世界空间间接光仍可访问离屏发光体和遮挡物。需要逐节点关闭时可设置 `mesh->frustum_culled_ = false`。

`render_tests --frustum-bench` 使用 960×540、192 个可见网格、16,000 个离屏网格，对同一场景各采样 24 帧。测试同时报告关闭和开启剔除的渲染加回读 p50、p95，并检查输出 RGBA 逐字节一致。可在 `benchmark/run-clean.py` 后分别指定 `--backend=metal`、`--backend=gles` 或 `--backend=vulkan` 复跑。

### CPU 和 GPU 呈现预算

桌面预览对静态场景按需重绘，最高 60 FPS，并以 30% 的 CPU 和 GPU 执行占比作为提交频率的目标。静态导入模型的鼠标预览默认按整机逻辑核心数计 CPU，连续样例及显式指定的 `--cpu-budget` 按单核计。GPU 占比通过已完成帧的命令耗时估算。控制器预留波动空间，并按测量结果调整帧率。

```sh
xmake run viewer --backend=metal --dragon=/path/to/DragonAttenuation.glb --profile --frames=360
xmake run viewer --backend=gles --angle-dir=/path/to/angle/lib --dragon=/path/to/DragonAttenuation.glb --profile --frames=360 --gpu-budget=30
xmake run viewer --backend=metal --indirect-light --fxaa --quarter-resolution --profile --frames=360 --cpu-budget=30 --gpu-budget=30
```

`--cpu-budget=0` 或 `--gpu-budget=0` 关闭对应的耗时反馈，`--fps=0` 取消固定帧率上限。应用可通过 `IsolatedOptions::enable_gpu_timing_` 启用采样，使用 `Isolated::TakeGpuFrameTimes()` 获得已完成帧的 GPU 毫秒数。Metal 使用命令缓冲区时间戳。GLES 驱动提供 `EXT_disjoint_timer_query` 时使用异步查询。

### 在创建窗口前查询 Nerion 支持情况

应用可以只包含 `<nerion/system-support.h>`，链接 `nerion` 后直接查询。查询不创建窗口、不加载驱动，也不分配显存。

```cpp
#include <nerion/system-support.h>

using namespace XOS::Nerion;

const auto realtime = IsCurrentSystemSupported();
const auto embedded = GetRenderSupport(Backend::AUTOMATIC, RenderUse::UI_VIEW);
const auto native   = GetSurfaceSupport(SurfaceKind::ANDROID_WINDOW, Backend::VULKAN);
```

`IsCurrentSystemSupported()` 表示当前包至少编入一个实时后端。具体接入方式可选 `HEADLESS`、`HOST_TEXTURE`、`NATIVE_WINDOW`、`DESKTOP_WINDOW`、`UI_VIEW` 或 `SKIA_VIEW`。用 `Backend::AUTOMATIC` 查询时，有任一匹配的实现即返回 `XOS::SystemSupport::SUPPORTED`。没有匹配实现、传入未知枚举或使用其他平台的窗口类型都会返回 `XOS::SystemSupport::UNSUPPORTED`。原生句柄的有效性、驱动版本和设备扩展仍需在实际初始化时检查。

| 目标系统 | 实时渲染可选路径 | 宿主提供的窗口 |
| --- | --- | --- |
| Windows | D3D12、ANGLE GLES、Vulkan | HWND |
| macOS | Metal、ANGLE GLES、Vulkan | CAMetalLayer |
| Linux、FreeBSD、NetBSD、OpenBSD、DragonFly BSD、BSD、Solaris | 由目标 SDK 提供 EGL/GLES 或 Vulkan | X11 或 Wayland，传入对应的 display |
| Android、Wear OS | 系统 EGL/GLES、Vulkan | ANativeWindow |
| iOS、iPadOS | Metal、系统 GLES、ANGLE GLES、Vulkan | 系统 GLES 用 CAEAGLLayer，其他路径用 CAMetalLayer |
| tvOS、visionOS | Metal，可按 SDK 编入 ANGLE GLES 或 Vulkan | CAMetalLayer |
| HarmonyOS/OpenHarmony | 系统 EGL/GLES，可按 SDK 编入 Vulkan | `Surface::BorrowOhos(window)` 接受 OHNativeWindow |
| watchOS、AIX、Haiku、Cygwin、Emscripten、WASI、Generic | 实时查询返回 `UNSUPPORTED` | 无 |

桌面自有窗口需要在 Windows、macOS 或 Linux 上一同构建 `nerion_desktop`。嵌入 UI 需要启用 `NerionView` 并且 UI 的 GPU 后端与 Nerion 匹配。OpenHarmony 的 Vulkan 窗口需要目标 SDK 和驱动提供 `VK_OHOS_surface`，宿主须把借用的窗口保留到分离或渲染器销毁。

独立配置的 `--nerion_support_only=auto` 在没有实时适配层的目标上只打包查询库和对应头文件。可用 `--nerion_support_only=y` 在任意目标验证无图形依赖的调用方。需要场景处理或离线追踪的应用可显式指定 `--nerion_support_only=n` 构建完整模块并提供相关依赖。离线能力与实时查询分开判断。交叉构建使用目标工具链和 `--target_os`，例如 `-p cross --target_os=openbsd`。iPadOS 使用 `-p iphoneos`，Wear OS 使用 `-p android`。

```sh
xmake f -P components/nerion --nerion_support_only=y
xmake build -P components/nerion nerion_support_tests
xmake run -P components/nerion nerion_support_tests
python3 benchmark/tests/nerion-support-matrix.py
```

最后一个命令使用 Clang 检查各目标的 C++ 语法，然后在本机执行经目标预处理的查询逻辑。实际窗口呈现和 GPU 性能需要另行在设备上验证。

### 内置着色器的目录与验证

每个光栅化后端在自己的 `shader/` 目录维护材质、阴影、几何和环境贴图程序，后处理放在该目录的 `postprocess/` 下。可以直接查阅 [Metal](components/nerion/adapter/backend/metal/shader/)、[GLES](components/nerion/adapter/backend/gles/shader/)、[Vulkan](components/nerion/adapter/backend/vulkan/shader/) 和 [D3D12](components/nerion/adapter/backend/d3d12/shader/)。公共层向各后端传递相同的材质参数和绘制命令。修改一种效果时，需要逐个后端验证绑定、坐标系和输出颜色。

[光追后端](components/nerion/tracer/backend/)也各自维护 `shader/` 子目录。xmake 按启用的后端分别生成源码头。Vulkan 生成脚本只更新本后端的字节码。仓库根目录运行以下命令可检查目录边界。修改 Vulkan 源码后，用已安装的 `glslangValidator` 重新生成对应的字节码。

```sh
python3 benchmark/tests/nerion-shader-isolation.py
python3 components/nerion/adapter/backend/vulkan/shader/generate-lit-spirv.py
python3 components/nerion/adapter/backend/vulkan/shader/generate-capture-prefilter.py
python3 components/nerion/tracer/backend/vulkan/shader/generate-vulkan-shaders.py
```

### 编译时选择渲染后端

`--nerion_backends` 控制 Nerion 静态库编入的实时渲染后端。取值为 `metal`、`gles`、`vulkan`、`d3d12`，多个名称用逗号连接。默认值 `auto` 沿用平台、SDK 和 `components/nerion/xmake.config.lua` 中的配置。显式选择仍要求相应功能已启用，并准备好目标平台 SDK。下面的命令均从仓库根目录运行。

```sh
# iOS，只编入 Apple 系统 OpenGL ES
xmake f -P components/nerion -p iphoneos -a arm64 --nerion_backends=gles --gles_link=system
xmake build -P components/nerion nerion

# iOS，同一个包提供 Metal 和系统 OpenGL ES
xmake f -P components/nerion -p iphoneos -a arm64 --nerion_backends=metal,gles --gles_link=system
xmake build -P components/nerion nerion

# Android，同一个包提供 NDK 的 GLES 和 Vulkan
xmake f -P components/nerion -p android -a arm64-v8a --nerion_backends=gles,vulkan --gles_link=system
xmake build -P components/nerion nerion
```

在多后端包里，用 `IsolatedOptions::backend_` 选择本次使用的实现，或保留默认的 `Backend::AUTOMATIC`。窗口宿主和嵌入式 View 使用同一个 GPU 提交队列或上下文。显式清单也会排除未选中 Metal、Vulkan 对应的离线追踪实现。Skia 和宿主应用自身的链接依赖由其各自的构建配置决定。

### Windows 原生 Direct3D 12

Windows 10/11 的独立 D3D12 后端可使用 Windows SDK 单独构建。

```powershell
xmake f -P components/nerion -p windows -a x64 --nerion_backends=d3d12
xmake build -P components/nerion nerion
```

```cpp
using namespace XOS::Nerion;

Isolated renderer{1280, 720, {.backend_ = Backend::D3D12}};
renderer.SavePng(scene, camera, "scene.png");
```

普通 `HWND` 通过 `Surface::BorrowWin32(hwnd)` 接入。使用 `WithCompositorAlpha()` 可为支持透明内容的窗口创建 DirectComposition 交换链。嵌入应用时，传入 `HostGraphics::D3D12(queue)`，用 `RenderToTexture` 写入同一设备的单采样 RGBA8 纹理。最终合成可直接写到交换链或支持渲染的 RGBA8 宿主纹理，输出已保留的 View 图像或写入仅支持复制的纹理时使用 GPU 复制。后端在同一条直接队列上归还纹理原有的 D3D12 资源状态，调用方可继续排入采样命令。

当前支持无光照三角网格、Standard 金属粗糙度 PBR、Phong、Lambert、环境光、半球光、方向光、点光、聚光、骨骼与 Morph 混合、顶点色和按深度排序的透明混合。Standard 支持基础颜色、法线、金属粗糙度、遮蔽、自发光、镜面强度和镜面颜色贴图，以及 UV0 至 UV3、独立纹理变换和材质 Alpha Cutoff。后端保留资产提供的 mip 层。采样器需要 mip 而 RGBA8 资产只提供基础层时，首次上传会在线性颜色空间生成 mip。

D3D12 支持 `Line` 的独立线段、折线和闭合线环，保留 glTF 的顶点色、贴图坐标和 Morph。截取闭合线环时只为当前范围补闭合边。普通 `Points` 使用单像素点图元或 GPU 实例化精灵，支持颜色图、Alpha 图、透视缩放和逐 View 空间剔除。`GaussianSplats` 复用跨后端的相机投影和深度排序，以实例化椭圆写入预乘颜色。

`InstancedMesh` 和 glTF `EXT_mesh_gpu_instancing` 的兼容网格批次使用 D3D12 原生实例绘制，保留独立变换、颜色和 Morph 权重。矩阵基底相同的批次每个实例占 48 字节，整批共享 160 字节的基底。未变化的批次直接使用已有 GPU 缓冲。缓冲仍被上一帧读取时，实例编辑会使用独立分配。方向光和点光源的兼容不透明投影也会按阴影图集面合批。

`Line2` 支持屏幕像素和世界单位线宽、虚线、连续折线、顶点颜色、单采样解析抗锯齿和 MSAA 的 Alpha-to-Coverage。D3D12 复用 GPU 线段缓冲，按可见范围提交。满足条件的独立实线仅上传端点，用四个顶点扩张出每段线。

D3D12 的基础网格、PBR、Phong、Lambert 和点精灵支持 MSAA Alpha-to-Coverage。基础网格、PBR、Phong 和 Lambert 可启用 `alpha_hash_`，以形变前的局部坐标确定片元覆盖并写入深度。两种覆盖模式的着色器均按需编译。材质的颜色、透明度和阈值作为绘制参数传入，编辑这些值可复用 PSO。

设置 `scene.mirrored_msaa_ = true` 并请求四倍 MSAA 后，支持可编程采样位置的 D3D12 设备会采用与 Metal 相同的镜像采样位置。采样位置可在现有 PSO 上切换，玻璃背景生成后继续使用相同的深度采样位置。用 `render_tests --hdr-msaa-coverage --output=coverage.ppm` 导出覆盖图。 [D3D12 可编程采样位置](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12graphicscommandlist1-setsamplepositions)

D3D12 设备只有固定采样位置时，覆盖完整渲染目标的网格和细线可以借助上下翻转投影来匹配 WebGL 四倍采样。GPU 在已有 MSAA 纹理上一次完成颜色解析和行序还原，保留透明度。实例化绘制沿用缓存中的变换，玻璃背景可以直接解析到折射纹理。整次绘制共用一种坐标方向。裁剪到局部区域、需要读取深度、使用平面反射或含有线框、宽线、精灵和点云时沿用原生采样位置。

D3D12 支持减色、正片叠底及自定义混合。RGB 和 Alpha 可独立设置因子、运算和常量。编辑混合常量时复用 PSO。单个 RGB 运算同时使用常量颜色和常量 Alpha 时，片元着色器计算源颜色项，输出合并器计算目标颜色项，整个过程只绘制一次。 [D3D12 混合因子](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ne-d3d12-d3d12_blend)

`Sprite` 支持透视与正交相机、锚点、平面旋转、固定投影尺寸、雾和独立深度写入。基色贴图与绿通道 Alpha 贴图可以单独使用，各自保留 UV 变换及采样器。无贴图精灵使用专用片元程序。

D3D12 支持实心几何的多边形深度偏移，用于共面贴花等绘制。支持动态深度偏移的设备可在修改偏移时复用同一 PSO。旧运行时使用 D3D12 可表示的整数常量，并按常量与斜率复用已有 PSO。

`MeshDepthMaterial` 支持 Basic、RG、RGB 和 RGBA 深度打包。裁剪可组合基色 Alpha 与独立 Alpha 贴图。深度材质和法线材质可在骨骼与 Morph 形变后沿局部法线置换顶点，置换后的几何也参与阴影投射。使用 `render_tests --backend=d3d12 --depth-material` 或 `--polygon-offset` 运行对应回归。

`MeshBasicMaterial` 支持烘焙光照、AO 和独立绿通道 Alpha 贴图。每张贴图保留自己的 UV 和采样器，可与 Morph、实例化和裁剪叠加。无需辅助贴图的材质继续使用轻量着色器。使用 `render_tests --backend=d3d12 --basic-maps` 运行对应回归。

预过滤 HDR 环境图可用于 IBL 和天空背景，两者可分别设置旋转和亮度。场景与灯光控制阴影开关，网格独立控制投射和接收。静态阴影可复用深度图集。透视和正交相机均支持雾、场景裁剪和材质裁剪。设置 `Scene::local_clipping_enabled_` 启用材质裁剪，在 `MaterialClipping::clip_intersection_` 选择裁剪方式，并通过 `MaterialClipping::clip_shadows_` 独立控制裁剪是否影响投影。输出支持 CanvasView、MSAA、HDR 和内置色调映射。部分材质扩展仍在补齐。D3D12 的 `SkiaView` 可用于离屏、宿主纹理和自有窗口。Windows UI 的 `NerionView` 使用 D3D12 共享纹理接入，需要带 Ganesh Direct3D 的 Skia 和 `--ui_windows_d3d=y`。

`MeshStandardMaterial` 可使用 `transmission_`、`ior_`、`roughness_`、`thickness_`、`attenuation_color_`、`attenuation_distance_` 和 `dispersion_` 配置玻璃。GLB 和 glTF 资产的透射图及厚度图也会参与折射。D3D12 捕获不透明场景，在 GPU 上生成磨砂所需的 mip，并保留原有深度。只含玻璃的 View 使用一像素背景，已有完整的后表面捕获可直接生成 mip。

glTF `KHR_materials_clearcoat` 支持独立的涂层强度、粗糙度和法线贴图，可与 IBL、阴影及玻璃透射叠加。使用 `ShadowMaterial` 可以保留透明接收面，只绘制收到的阴影。网格需打开 `receive_shadow_`，材质的 `opacity_` 和 `color_` 控制阴影浓度和颜色，`depth_write_` 独立控制接收面的深度写入。

方向光和点光源的阴影可读取材质独立 Alpha 贴图的绿色通道。它保留自己的 UV 变换和采样设置，并与基色 Alpha、顶点 Alpha 及局部裁剪共同决定投影轮廓。

D3D12 的 Phong 和 Lambert 支持烘焙光照、AO、独立 Alpha 贴图和沿形变后法线的顶点置换。Phong 的高光贴图读取红色通道。Standard 的独立 Alpha 贴图保留自己的 UV 和采样设置，可与置换、清漆、各向异性、透射和阴影叠加。替换已绑定的置换贴图或修改置换系数可复用 PSO。使用 `render_tests --backend=d3d12 --lit-surface-maps` 验证。

D3D12 的 `MeshMatcapMaterial` 使用形变后的视空间法线采样烘焙光照球，支持透视、正交、法线与凹凸贴图、顶点置换、雾和独立 Alpha。只含 Matcap 材质的 View 可省去光照数据和积分贴图的绑定。`MeshToonMaterial` 支持内置分段响应、红通道渐变贴图、直接光、环境光、烘焙光照和阴影。替换 Matcap 或渐变贴图时复用已有 PSO。通过 `render_tests --backend=d3d12 --matcap --output=matcap.ppm`、`--matcap-ortho` 或 `--toon` 生成对照图。

D3D12 的 Basic、Lambert 和 Phong 材质支持静态立方体贴图及 `CubeCamera` 发布的原始捕获。反射和折射支持 XYZ 旋转、独立强度贴图，以及乘法、插值和相加混合。实时材质直接采样同一渲染器发布的 LDR 或 HDR 图集。捕获更新后，现有材质继续使用原有纹理句柄。使用 `--three-reference-basic-environment`、`--three-reference-classic-environment`、`--cube-camera` 或 `--cube-camera-updated` 配合 `--output=FILE` 生成对照图。

`CubeRenderTarget::GetEnvironment()` 可以把实时捕获用于 PBR 环境照明和天空背景。D3D12 在 GPU 上生成带边界填充的源图集，预滤波后供漫反射、不同粗糙度的镜面和清漆层共享。更新捕获后，同一个环境句柄即可读取最新的图集。使用 `--cube-environment`、`--cube-environment-updated` 和 `--cube-environment-large` 检查更新、天空模糊与 HDR 响应。

D3D12 的 `RectAreaLight` 对 PBR 计算漫反射、镜面和清漆响应。LTC 系数按原始半精度数据保存在一张二维纹理中，首次使用面光时上传，所有 View 共用。改变面光的尺寸、朝向、强度或可见性可复用已有 PSO。使用 `--rect-area-light` 和 `--official-rect-area` 生成像素对照。

D3D12 支持 glTF 的 `KHR_materials_anisotropy`、`KHR_materials_diffuse_roughness`、`KHR_materials_sheen` 和 `KHR_materials_iridescence`，可与清漆、透射、IBL 和阴影叠加。这些扩展共享按需编译的片元程序和一处纹理绑定。独立贴图合并时保留各自的 UV 和采样参数，合图与同源贴图按相同的像素覆盖范围选择 mip。凹凸贴图复用法线纹理槽，只改变着色法线。普通材质继续使用原有的常量块。

D3D12 的 View 和最终合成栈支持 FXAA、SMAA、常用颜色滤镜、半色调、高斯模糊、Bloom、Unreal Bloom、Afterimage、Film、Glitch、纹理及立方体叠加，以及 `TransitionView` 的交叉淡入和擦除。`PostEffect::Mask` 支持用三角网格生成遮罩。中间纹理由帧图按依赖复用。Afterimage 和 `PostCapture` 直接消费保留的 GPU 纹理。

D3D12 还支持透视和正交 Bokeh 景深、深度预览、3D LUT、选区描边和三角网格的逐物体 Sobel 描边。景深与选区描边直接采样帧图存储的 GPU 深度。逐物体描边复用轮廓图层。3D LUT 保留原数据精度并缓存原生体纹理。像素化可通过 `Scene::SetRenderPixelated` 配置，深度边缘与法线边缘可独立调节。法线导引在低分辨率绘制并复用场景的变形数据。

D3D12 的 SceneView 后处理支持 `PostEffect::Ssao`、`Sao`、`Gtao` 和 `Ssr`。同一 View 的环境遮蔽共用法线和深度附件，透明覆盖率保持不变。后处理 SSR 支持独立的接收物体选择、降低追踪分辨率和连续帧反射。重复合成直接读取保留的 GPU 纹理。

`Scene::SetScreenSpaceAmbientOcclusion` 和 `SceneView::SetScreenSpaceAmbientOcclusion` 支持场景级 AO。可选择螺旋或地平线积分，设置半分辨率或四分之一分辨率。高画质预设启用地平线积分。D3D12 在不透明材质着色时同时记录法线和环境光，再从环境光中扣除遮挡，供随后绘制的玻璃和半透明材质使用。使用 `render_tests --backend=d3d12 --screen-lighting=ao-horizon --output=ao.ppm` 复测。

`Scene::SetScreenSpaceIndirectLight` 和 `SceneView::SetScreenSpaceIndirectLight` 支持场景级漫反射 GI。可单独启用屏幕空间采样、世界空间发光体和遮挡、二次漫反射以及每个 View 的时间历史。D3D12 在不透明着色时记录接收材质的漫反射响应，与 AO 共用深度和法线。先累加间接照明，再合成 AO 和玻璃，整个过程在 GPU 上完成。使用 `--screen-lighting=gi`、`--screen-lighting=gi-screen`、`--temporal-gi` 和 `--world-diffuse-bounces` 生成对照图。

`Scene::SetScreenSpaceReflections` 和 `SceneView::SetScreenSpaceReflections` 控制 D3D12 的场景级 SSR。不透明材质输出法线、粗糙度和镜面响应，GPU 利用深度及颜色 mip 链追踪反射。粗糙反射可开启降采样、逐帧重投影和屏幕外发光体回退。反射未命中时保留环境光，玻璃采样完成 SSR、GI 和 AO 的场景。使用 `--screen-lighting=ssr`、`--temporal-ssr`、`--world-reflections` 和 `--screen-lighting=quality` 验证。

D3D12 支持普通 `Reflector` 和深度衰减镜面。着色直接采样 GPU 上的反射颜色和深度。同一 View 的共面镜片共享捕获，各自保留着色和透明度。普通镜面可开启多重采样，深度衰减镜面使用单样本捕获。

`nerion_headless_tests d3d12` 验证无头初始化和 PNG。要检查 35 个内置光栅场景，在 macOS 和 Windows 上分别构建相同版本的 `nerion_raster_comparison`，将下面的可执行文件路径换成本机路径。每次采集使用新目录。每个场景通过自身的断言后，脚本才会保留它的截图。

```sh
# macOS
python3 benchmark/tests/nerion-raster-parity.py --capture metal ./nerion_raster_comparison images/metal

# Windows
python benchmark/tests/nerion-raster-parity.py --capture d3d12 ./nerion_raster_comparison.exe images/d3d12

# 将两组原图放到同一台机器，逐通道比较 RGBA8
python3 benchmark/tests/nerion-raster-parity.py --suite images/metal images/d3d12 --report raster-parity.json
```

默认要求逐像素完全相同。缺图、PNG 损坏、尺寸不符或像素超差都会返回非零状态，报告保留每个场景的差异像素数、最大通道误差、平均绝对误差和像素摘要。可同时指定 `--max-channel-error` 和 `--max-different-pixels` 设置单个场景的两项上限。需要外部模型的测试单独运行。

单场景可分别执行 `nerion_raster_comparison d3d12 d3d12.png` 和 `nerion_raster_comparison metal metal.png`，用 `python3 benchmark/tests/nerion-raster-parity.py metal.png d3d12.png` 比较像素。两端可同时传入以下选项复测同一场景。

- `--lit` 检查直接光照和材质因子。
- `--animated` 分别改变骨骼和 Morph，并对比两者同时生效时的画面。
- `render_tests --gltf-instancing`、`--gltf-instancing-edited` 和 `--instance-morphs` 检查实例批次数、独立编辑、每实例 Morph、绕序和投影。可加 `--instancing-glb` 验证二进制容器。`--mesh-instancing-bench` 和 `--dense-morph-bench` 分别检查批绘制像素、提交耗时及大型批次的缓冲复用。
- `render_tests --material-blending`、`--custom-blending`、`--sprites` 和 `--depth-controls` 检查混合常量、精灵贴图与相机投影，以及各图元的遮挡、颜色写入和自定义加法混合。
- `render_tests --points`、`--gltf-points-animated`、`--gltf-point-morph`、`--gltf-lines-animated` 和 `--gaussian-splats` 检查点、线以及高斯的渲染。用 `--native-primitive-ranges` 检查点图元剔除与线环截取，用 `--point-culling-bench` 测试百万点。
- `--maps` 检查 PBR 贴图、独立 UV 和 mip。
- `--clearcoat` 逐张切换 Clearcoat 的三种贴图并对照 IBL，`--clearcoat-glass` 检查涂层、玻璃透射、IBL 和阴影同时生效。
- `--substrate` 分别切换四张织物光泽与薄膜虹彩贴图，覆盖 IBL、阴影和清漆。
- `--substrate-glass` 检查同源贴图直接采样与体积透射叠加。
- `--post-color` 检查各颜色滤镜、View 效果和最终合成栈的执行顺序。
- `--post-bloom` 和 `--post-unreal-bloom` 检查透明背景下的光晕和奇数尺寸的中间纹理。
- `--post-history` 和 `--post-texture` 检查独立 View 历史、保存的 GPU 纹理和透明叠加。
- `--post-cube`、`--post-film` 和 `--post-glitch` 检查立方体朝向与可复现的噪声。
- `render_tests --transition` 和 `--mask-triangles` 分别检查嵌套转场以及三角网格遮罩的裁切、反选和局部更新。同样传入 `--backend` 和 `--output`。
- `--depth-preview` 和 `--mesh-outline` 对照两种相机的深度，以及多样式三角网格描边的透明度和保留层。`--mesh-outline-smaa` 对照斜向轮廓经过末端 SMAA 的结果。
- `render_tests --smaa` 检查 View 和最终合成栈的 SMAA、透明边缘覆盖率以及重复合成。同样传入 `--backend` 和 `--output`。
- `render_tests --halftone` 和 `--halftone-flat` 检查半色调版形、混合、图集复用和 HDR 透明度。
- `render_tests --render-pixelated` 检查最近邻放大、单独开关深度和法线边缘、View 保留与缩放、像素化之后的景深以及法线材质。
- `render_tests --ssao`、`--sao`、`--gtao` 和 `--ssr` 对照两种相机的遮蔽、去噪、反射及其诊断输出。传入 `--backend` 和 `--output` 保存图集。
- `render_tests --shader-pass` 和 `--tone-mapping` 检查 D3D12 自定义片段和顶点、透明裁剪、辅助纹理、HDR 曝光及自定义输出曲线。
- `render_tests --lut`、`--bokeh`、`--bokeh-ortho` 和 `--outline` 对照 HDR LUT、两种投影景深与遮挡描边。同样传入 `--backend` 和 `--output`。
- `--ibl-light` 检查 IBL 照明。`--ibl` 同时检查天空旋转和模糊。
- `--shadows` 检查方向光阴影，以及关闭阴影后画面的变化。
- `--fog` 检查透视相机的距离雾。`--fog-ortho` 检查正交相机的指数平方雾。`--clipping` 检查场景裁剪。
- `--local-clip` 检查场景裁剪叠加两种材质裁剪方式。`--local-clip-shadows` 在相机裁剪保持开启时单独切换阴影裁剪。
- `--transparency` 检查透视缩放、半透明排序、混合和不透明物体遮挡。
- `--glass`、`--glass-uniform` 和 `--glass-dispersion` 检查磨砂、体积吸收、透明背景和色散。`--glass-msaa` 与 `--glass-rear` 分别检查 4× MSAA 和双面玻璃的后表面捕获。
- `--model=path/to/model.glb` 加载真实模型。两端使用资产中的第一个动画片段，并在同一时间点截图。`--model-ibl=path/to/model.glb` 在同一棚拍 IBL 下截图，可用于 Three.js 样例资产 `SheenChair.glb` 和 `IridescenceLamp.glb`。
- `--samba=path/to/Michelle.glb` 使用桑巴舞样例的相机和 IBL，检查骨骼动画及回到同一姿势的像素一致性。

Windows 的 `nerion_d3d12_host_tests` 检查同一队列的 GPU 纹理交接、PSO 复用、HWND 缩放失败后的恢复和窗口销毁，传入 `--alpha` 可测试 DirectComposition 窗口。交换链配置失败后可用相同的尺寸再次调用 `Resize()` 或 `AttachSurface()`，配置成功后恢复上屏。`render_tests --backend=d3d12 --shadow-material --output=shadow.ppm` 检查多个灯光的阴影叠加、透明度及深度写入。使用 `enable_gpu_timing_` 收集异步 GPU 帧耗时，`TakeGpuFrameTimes()` 按提交顺序返回最近 128 个有效 GPU 耗时。使用 `nerion_d3d12_host_tests --frame-timing` 检查计时开关、历史轮转及显式截图的渲染耗时。Windows Skia 构建可运行 `ui_nerion_tests d3d12` 检查内嵌 View，运行 `nerion_desktop_tests d3d12` 检查透明自有窗口的显示时钟、移动、缩放和退出。

### GLES 驱动绑定

- iOS 默认使用系统 OpenGLES framework。嵌入已有 GLES View 时，使宿主的 ES 3 `EAGLContext` 在提交线程保持 current，再传入 `HostGraphics::CurrentGles()`。独占呈现用 `AppleLayerSurface((__bridge void*)layer)` 包装视图的 `CAEAGLLayer`，将实际像素尺寸和 `contentsScale` 传给渲染器。离屏渲染可直接创建 `Isolated(width, height, {.backend_ = Backend::GLES})`。[Apple OpenGL ES 绘制指南](https://developer.apple.com/library/archive/documentation/3DDrawing/Conceptual/OpenGLES_ProgrammingGuide/DrawingWithOpenGLES/DrawingWithOpenGLES.html)
- Raspberry Pi OS 等 Linux 系统可使用 Mesa。目标工具链能找到 `EGL/egl.h`、`EGL/eglext.h`、`GLES3/gl3.h` 和 `GLES2/gl2ext.h` 时会自动启用 GLES。配置 `--nerion_backends=gles --gles_link=system` 会链接系统 `libEGL` 和 `libGLESv2`，运行时需要驱动能创建 ES 3 上下文。X11、Wayland 使用窗口对应的 display，无头渲染也支持 Mesa 的 surfaceless display。
- 桌面默认运行时加载 EGL 与 GLES，使用 `IsolatedOptions::angle_library_directory_` 指定同一 ANGLE 构建的库目录。Android 使用显式运行时目录时寻找 ANGLE 的 `libEGL.so` 与 `libGLESv2.so`。
- Android 默认由链接器接入 NDK 的系统 `EGL` 与 `GLESv3`。使用 `--gles_link=dynamic` 构建可以仅依赖运行时加载。
- 自行构建 ANGLE 静态归档时，使用 `--gles_link=angle --angle_headers=/path/to/angle/include --angle_libdir=/path/to/angle/lib`。默认链接 `EGL_static,GLESv2_static`。自定义归档名和同一构建的传递依赖可通过 `--angle_libs` 指定。

`IsolatedOptions::gles_binding_` 可以显式选择 `LINKED` 或 `DYNAMIC`。`AUTOMATIC` 在提供运行时库目录时选择动态加载，否则优先使用已编入构建的链接入口。同一个 GLES 设备的离屏和窗口绘制共用一个物理上下文。

ANGLE 依据客户端扩展依次尝试 D3D11、D3D11on12、D3D11 降级特性级别、旧版 D3D9、Vulkan、Metal、桌面 OpenGL 和 OpenGL ES。每个候选都经过 EGL 配置、GLES 3 上下文和着色器初始化检查。Android 系统 EGL 由系统直接选择 GPU 驱动。可用 `Isolated::GetDriverName()` 查看实际选择。

### Vulkan 图形路径

配置 `--vulkan=y` 后构建 `components/nerion/adapter/backend/vulkan`，直接使用后端目录里的 SPIR-V。可用 `VULKAN_SDK` 指定 SDK，也可以显式指定 `--vulkan_headers` 和 `--vulkan_libdir`。macOS 上需要 Vulkan Loader 和可发现的 Metal 转译驱动。

```sh
python3 benchmark/run-clean.py -m release --vulkan=y --viewer=y -- sh -ec '
    xmake build render_tests
    xmake run render_tests --backend=vulkan
    xmake run render_tests --backend=vulkan --vulkan-smoke
    xmake build viewer
    xmake run viewer --backend=vulkan --frames=36
'
```

应用可通过 `IsolatedOptions::backend_` 选择后端。已有的 CPU 侧 `Scene`、相机和应用持有的 View Tree 可交给另一个 `Isolated`，并在新设备上重新绘制。由应用手动绘制的 Skia 图层也要在新设备上重新提交。桌面样例使用同一个可执行文件和 `--backend=metal|gles|vulkan` 选择后端。

macOS 和 iOS 的宿主在 `Resize(framebufferSize, pixelRatio)` 中传入物理像素尺寸和逻辑缩放比例。三个后端在取得 drawable 前都使用该设置。macOS 桌面样例的 `--check-surface-size` 会检查初始 drawable，并把窗口调整为 721×503 点后复查。

原生 `nxr_surface_smoke` 验证场景层独立更新、宿主调整尺寸、销毁并替换窗口，以及直接呈现重挂前保留的 View。macOS 的 Metal、GLES／ANGLE 和 Vulkan／MoltenVK 已通过 Canvas2D 与 GPU Skia 六组窗口测试。UIKit 和 Win32 使用同一组像素断言。 [原生 Surface 验收命令](benchmark/samples/surface/README.md)

Vulkan 支持交换链呈现、RGBA8 离屏读回、RGBA16F 场景、Skia 与 Canvas2D 合成、色调映射、FXAA 和可采样深度预览。Canvas2D 按绘制顺序批量绘制矩形，复用 View 颜色附件和提交槽的实例缓冲。材质支持无光照贴图、Phong、金属度／粗糙度 PBR、IBL、透明与 Alpha 裁剪，以及法线、凹凸和顶点位移贴图。蒙皮前应用位置、法线和切线 Morph。屏幕空间透射先捕获当前 View 的不透明颜色，再保留深度绘制玻璃。相同尺寸和格式的捕获纹理在提交槽内复用。

Vulkan 的 `UpdateView()` 和立方体探针更新共享两个轮转的离屏提交槽。每个槽保留自己的命令缓冲、资源引用和描述符，复用仍在执行的槽时才等待。同一图形队列按提交顺序更新和读取保留图像，合成与读回可使用最近一次提交的内容。

Android API 35 的 ARM64 SwiftShader 模拟器已验证系统 EGL/GLES 与 Vulkan 的 `ANativeWindow` 呈现。两条路径均通过 Canvas2D 和 Skia 与 3D View 合成、离屏读回、同进程重挂后的保留首帧及横竖屏切换。使用 Apple M4 主机 GPU 的模拟器也通过了同样的 Canvas2D 场景检查。Windows 的 HWND 创建路径已交叉编译检查。Windows 运行和 Android 真机仍待验收。 [Android 样例与复跑方法](benchmark/samples/android/README.md)

Vulkan 支持方向光、聚光灯与点光的硬阴影和柔性阴影。阴影绘制沿用场景的蒙皮、Morph、位移与 Alpha 裁剪。一个提交槽内的 View 顺序复用深度图集，各自使用独立的灯光参数，玻璃与不透明材质均可接收阴影。`--vulkan-smoke` 验证阴影开关、接触软边、动态投影和多 View 图集合成。

Vulkan 的 AO 在不透明阶段记录深度、法线及环境光分量，复用低分辨率采样和滤波目标。它在捕获玻璃背景前扣减环境光，保留直接光和 Alpha。用 `render_tests --backend=vulkan --screen-lighting=ao --output=/tmp/NXR-Vulkan-AO.ppm` 采集，同样的场景可用 Metal 和 GLES 对照。

Vulkan 支持线性和 sRGB 纹理、独立的放大与缩小过滤、mipmap 以及 Clamp、Repeat 和 Mirrored Repeat。设备按纹理对象复用 GPU 图像，按采样配置复用采样器，并在第一次提交时批量上传。每个提交槽复用材质纹理组的描述符。光照和材质常量写入同一个缓冲区，动态偏移选择本次绘制的材质与 View 光照。修改 Vulkan 前向光照着色器后，可用 `python3 components/nerion/adapter/backend/vulkan/shader/generate-lit-spirv.py --validator spirv-val` 重新生成并验证 SPIR-V。

支持时间戳的 Vulkan 图形队列可通过 `--profile` 报告 GPU 帧耗。帧耗包含独立的渲染器 View 更新和最终呈现前的合成。Skia 的独立绘制提交、宿主呈现等待和离屏读回各自使用其他路径。

GLES、Metal 和 Vulkan 的着色器分别放在各自后端的 `shader/` 目录。Vulkan 的 SPIR-V 也放在这里。Metal 分别缓存着色器特化结果和 PSO。着色器变体由 Alpha 裁剪和透射决定，PSO 进一步区分混合状态和目标格式。材质实例通过 GPU 参数传入颜色和贴图。

## 纹理

`Texture::Load()` 从文件解码 PNG、JPEG、静态 WebP 和 2D Basis KTX2，`Texture::FromEncoded()` 从内存解码同样的格式。两者都可以在工作线程调用，GPU 上传由提交线程在首次使用时完成。颜色纹理默认按 sRGB 采样，法线和各类数据纹理显式指定 `LINEAR`。Alpha 保留非预乘的线性值。

```cpp
const auto baseColor = XOS::Nerion::Texture::Load("albedo.png");
const auto normal = XOS::Nerion::Texture::Load("normal.png", XOS::Nerion::TextureColorSpace::LINEAR);
const auto embedded = XOS::Nerion::Texture::FromEncoded(pngBytes);
```

## Jolt 物理

`components/nerion/physics` 是可选的 Jolt Physics 5.6.0 模块。每个 Scene 可以有独立的物理世界。宿主每个更新周期为同一个 Scene 调用一次 `StepPhysics`，然后更新所有引用该 Scene 的 View。动态刚体写回普通 `Object3D`，运动学刚体从场景节点读取位姿。默认按 60 Hz 固定步长模拟，每次宿主更新最多推进四步。

```cpp
#include <nerion/physics/physics-world.h>

mesh->SetPhysics(XOS::Nerion::Collider::Box({1, 1, 1}), {.mass_ = 2});
scene.Add(mesh);
auto& physics = scene.EnablePhysics({.gravity_ = {0, -9.81f, 0}});
physics.GetBody(*mesh)->ApplyImpulse({0, 5, 0});
scene.StepPhysics(deltaSeconds);
const auto status = renderer.Render(root);
```

`SetPhysics()` 可用于 Scene 下任意 `Object3D`。新增和移除节点、修改刚体属性或调用 `ClearPhysics()` 后，`StepPhysics()` 与 `GetPhysicsWorld()` 会同步受影响的场景树。用 `PhysicsWorld::SetEnabled(false)` 暂停并保留速度，用 `Scene::DisablePhysics()` 释放模拟世界。刚体支持冲量、摩擦、弹性、阻尼、碰撞层和最近射线命中。为高速动态刚体设置正数 `ccd_motion_threshold_`，当按步前速度估计的单步位移达到阈值时，启用 Jolt 的 LinearCast。Jolt 扫掠实际碰撞形状，旧字段 `ccd_swept_sphere_radius_` 仅保留源码兼容性。

宿主也可以创建独立的 `PhysicsWorld`，用 `SyncScene(scene)`、`Step()` 手动同步与推进。需要给根节点注册刚体时，将持有根节点的 `shared_ptr` 传给 `SyncScene()`。直接编辑已注册静态刚体的位姿后，可用 `SyncFromScene()` 更新 Jolt。

```sh
xmake f --jolt=y --viewer=y
xmake build physics_tests
xmake build viewer
xmake run physics_tests
xmake run viewer --physics --fxaa
```

可通过 `--jolt_root=/path/to/jolt` 使用与 xmake 包配置一致的单精度 Jolt 静态库（Release、RTTI、16 位对象层、CPU、调试绘制、性能分析和对象流），目录包含 `include/Jolt` 和 `lib`。 [Jolt Physics 5.6.0](https://github.com/jrouwe/JoltPhysics/releases/tag/v5.6.0)

## 模型加载

`XOS::Nerion::ModelLoader{}.Load(path)` 根据扩展名选择 FBX、OBJ、glTF 或 GLB 加载路径。把返回的 `scene_` 加到渲染场景即可，支持的动画通过 `animations_` 交给 `AnimationMixer`。FBX 已支持 7.x 二进制和 ASCII 网格、节点层级、基本材质、嵌入及外部贴图、骨骼绑定、BlendShape 和动画剪辑。BlendShape 导入保留稀疏位置与法线位移、作者设置的 `DeformPercent`、渐进形状和 Blender 的逐控制点权重。同一几何实例的材质拆分共用一组权重。 [FBX BlendShape 数据与渐进形状](https://ufbx.github.io/elements/deformers/)

glTF 和 GLB 的 `KHR_materials_variants` 支持按名称或索引切换同一资产的材质。没有当前变体映射的图元使用原材质，`ResetMaterialVariant()` 恢复整个资产的原材质。切换保留场景对象、几何和动画状态。分别加载的模型各自选择变体。 [Khronos 材质变体规范](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_materials_variants) · [Three.js r187 示例](https://github.com/mrdoob/three.js/blob/r187/examples/webgl_loader_gltf_variants.html)

```cpp
auto asset = XOS::Nerion::ModelLoader{}.Load("shoe.glb");
scene.Add(asset.scene_);
const auto choices = asset.MaterialVariantNames();
if (!choices.empty()) {
    const bool selected = asset.SelectMaterialVariant(choices.front());
    if (!selected) {
        // A display name can repeat. The authored index is unambiguous.
        static_cast<void>(asset.SelectMaterialVariant(std::size_t{0}));
    }
}
// Call asset.ResetMaterialVariant() to restore the authored appearance.
```

材质变体回归同时读取 glTF 和 GLB，包含 PBR 与无光照切换、透明混合、点线材质、无映射回退及重置。在 Apple M4 上，Metal、GLES/ANGLE 与 Vulkan/MoltenVK 的四种状态均与 Three.js r187 逐像素一致。可用 `render_tests --gltf-variants=base --output=base.ppm` 导出基准状态，依次将 `base` 换成 `glaze`、`ink`、`archive` 导出其余状态。

```sh
node benchmark/tests/three-reference.mjs /path/to/three-r187 --gltf-variants \
    benchmark/tests/assets/gltf-material-variants.glb base.ppm glaze.ppm ink.ppm archive.ppm
```

`OBJLoader{}.Load(path)` 加载 Wavefront OBJ，返回可直接加入 Scene 的 Group。导入保留命名分组、相对索引、凹多边形、UV、法线和 RGB 顶点色。MTL 的 `Kd`、`Ks`、`Ke` 按 Three.js r187 的约定从 sRGB 转为线性，`d` 和 `Tr` 写入材质不透明度。每张贴图可有独立的 UV 缩放与偏移，共享同一图像、色彩空间和采样设置的贴图复用像素资源。桌面预览可传入 `--model=/path/to/model.obj`。 [Three.js r187 MTLLoader](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/loaders/MTLLoader.js)

`l` 折线以索引线段提交，保留各自的端点和 UV。`p` 记录导入为 `Points`，没有命名材质时默认使用 1 像素，使用 MTL 材质时默认使用 10 像素并保留漫反射贴图。只有 `v` 记录且没有显式分组的文件可直接显示为点云。同一分组内可按文件顺序混用面、折线和点，切换拓扑时生成独立的可渲染节点。 [Wavefront 点与线记录规范](https://paulbourke.net/dataformats/obj/obj_spec.pdf#page=17) · [Three.js r187 OBJLoader](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/loaders/OBJLoader.js)

```sh
xmake run viewer --model=/path/to/model.fbx
xmake run render_tests --fbx=/path/to/model.fbx --output=/tmp/NXR-FBX.ppm
```

设置 `asset.SetMorphWeight("Smile", 0.75f)` 可按通道名控制 FBX 表情，`1.0f` 对应作者的 100%。有中间形状时自动在相邻形状之间插值。直接使用 `Mesh` 时，可以用 `GetMorphTargetIndex` 查找通道并用 `SetMorphWeight` 调节。

FBX 剪辑支持平移、旋转、缩放和 `DeformPercent`。旋转包含 FBX 欧拉顺序及预旋转、后旋转和轴心变换。剪辑只更新自己绑定的表情权重。同 Three.js r187 的加载器一样，每个动画堆栈读取首层，源标量曲线按线性方式采样。需要按文件声明的 `LocalStart` 和 `LocalStop` 裁剪剪辑时，使用 `FBXLoader{}.Load(path, XOS::Nerion::FBXLoader::ClipRange::TAKE)`。 [Three.js r187 FBXLoader](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/loaders/FBXLoader.js)

## 场景辅助线和分屏相机

引入 `<nerion/scene/helpers.h>` 即可使用辅助节点。下面假定应用已有 `Isolated& renderer`。辅助节点与普通场景节点共用图层、可见性和移除接口。

```cpp
#include <nerion/isolated.h>
#include <nerion/scene/helpers.h>
#include <nerion/scene/scene.h>
#include <nerion/scene/camera/orthographic.h>
#include <nerion/scene/camera/stereo.h>

using namespace XOS::Nerion;
auto scene = std::make_shared<Scene>();
auto mesh = scene->CreateChild<Mesh>(Geometry::Box(), MeshBasicMaterial{});
scene->CreateChild<GridHelper>(12, 24)->position_.y_ = -0.5f;
scene->CreateChild<AxesHelper>(2);
auto box = scene->CreateChild<BoxHelper>(mesh);
mesh->rotation_.y_ = 0.5f;
box->Update();

auto front = std::make_shared<PerspectiveCamera>(45);
auto top = std::make_shared<OrthographicCamera>(-3, 3, 3, -3);
top->position_.Set(0, 5, 0);
top->LookAt(0, 0, 0);
ArrayCamera split{scene};
split.AddCamera(front, {0, 0, 480, 360});
auto inset = split.AddCamera(top, {480, 0, 360, 360});
const auto image = renderer.RenderToImage(split, {840, 360});
```

`ArrayCamera` 作为 `ViewGroup` 使用。每个 `AddCamera` 返回独立的 `SceneView`，保留相机、深度和后处理历史。矩形按左上角、宽高填写，单位为逻辑像素。用 `inset->SetBounds(...)` 改布局，重叠处按加入顺序合成。窗口模式每帧直接调用 `renderer.Render(split)`，仅在需要 CPU 图片时使用 `RenderToImage`。需要保留暗部颜色精度并最终输出 sRGB 时，可设置 `renderer.SetOutputTransform({.srgb_ = true, .linear_hdr_ = true})`。

| 要观察的内容 | 可加入场景的节点 |
| --- | --- |
| 方向和坐标 | `AxesHelper`、`ArrowHelper`、`GridHelper`、`PolarGridHelper` |
| 区域和投影 | `PlaneHelper`、`Box3Helper`、`BoxHelper`、`CameraHelper` |
| 灯光 | `DirectionalLightHelper`、`PointLightHelper`、`SpotLightHelper`、`HemisphereLightHelper`、`RectAreaLightHelper` |
| 关节与顶点 | `SkeletonHelper`、`VertexNormalsHelper`、`VertexTangentsHelper` |

观察相机、灯光、骨架和网格的辅助节点使用弱引用。在变换、动画采样或换父节点后调用 `Update()` 再渲染，源对象释放后下次更新会清空线段。`SkeletonHelper` 按蒙皮绑定连接父子关节，共用骨架只画一次。法线和切线显示基础几何的顶点属性。`PlaneHelper` 和 `Box3Helper` 接受值，修改后使用 `Update(plane)` 或 `Update(bounds)`。普通 `Line` 可通过 `SetGeometry` 更换线段、折线和闭合折线。改用另一份几何会重置 Morph 权重。

双目输出沿相机右轴平移，使用偏轴投影让焦平面上的点左右对齐。以下沿用前面的 `scene` 和 `front`。

```cpp
StereoCamera stereo;
stereo.aspect_ = 0.5f;
stereo.eye_sep_ = 0.064f;
front->focus_ = 4;
auto eyes = stereo.CreateView(scene, {1280, 720});
stereo.Update(*front, 1280.0f / 720);
const auto pair = renderer.RenderToImage(*eyes, {1280, 720});
```

主相机移动后只需重新调用 `stereo.Update`。给没有固定宽高比的相机传入完整画面的宽高比。左右眼默认都看第 0 层，分别额外看第 1 层和第 2 层。通过 `Left()`、`Right()` 获取相机并修改各自的图层。调整输出尺寸时，重新创建分屏组或更新两个子视口。

## 场景 LOD 与相机图层

`XOS::Nerion::LOD` 按相机到节点世界坐标原点的距离选择子树，判断距离时会除以相机缩放。每个 `SceneView` 保留自己的上次选择，回到阈值附近时可用滞回防止来回跳变。选中子树参与该 View 的颜色、透射和阴影绘制。用 `auto_update_ = false` 切换到 `SetLevel()` 或 `Update(camera)` 手动控制。 [Three.js r187 LOD](https://github.com/mrdoob/three.js/blob/r187/src/objects/LOD.js)

```cpp
#include <nerion/scene/lod.h>

auto landmark = std::make_shared<XOS::Nerion::LOD>();
landmark->AddLevel(detailedMesh, 0).AddLevel(proxyMesh, 18, 0.15f);
scene.Add(landmark);

marker->layers_.Set(2);
camera.layers_.Enable(2);
camera.SetZoom(1.25f);
```

物体、灯光和相机默认加入第 0 层。物体与相机共享至少一层时才参与该相机的绘制，灯光同理。子节点有各自的层，`visible_` 则可隐藏整个子树。透视和正交相机都支持 `SetZoom()`。 [Three.js r187 Layers](https://github.com/mrdoob/three.js/blob/r187/src/core/Layers.js)

```sh
xmake run render_tests --backend=metal --lod-layers --output=/tmp/nxr-lod.ppm
node benchmark/tests/three-reference.mjs /path/to/three-r187 --lod-layers /tmp/nxr-lod.ppm
```

用三个后端分别采集后可把三个 PPM 传给同一条对照命令。对照覆盖初次进入滞回范围、跨阈值、两个相机独立选择、缩放、手动切换和第 31 层。测试还检查阴影只纳入选中的替代网格，以及失败提交会保留先前的 LOD 历史。

## 点云

用 `XOS::Nerion::Points` 将点云加入 Scene。点云的几何数据可在多个节点间共享，每个设备只上传一次。点材质支持屏幕尺寸、透视距离衰减、逐点颜色、颜色贴图、绿色通道 Alpha 贴图、透明混合和独立的深度写入。每个点云按其中心参与透明排序，云内保持输入顺序。 [Three.js r187 PointsMaterial](https://github.com/mrdoob/three.js/blob/r187/src/materials/PointsMaterial.js)

在单采样目标上，完全落在视口内、尺寸为设备支持的整数物理像素、且没有位置形变的固定尺寸点，可以使用原生点图元。颜色、点内 UV 和 Alpha 贴图在两种路径上都可用。透视尺寸衰减及视口边缘等情况使用四边形展开。设置 `material.force_quads_ = true` 可固定使用四边形。 [OpenGL ES 3.0 点图元规范](https://registry.khronos.org/OpenGL/specs/es/3.0/es_spec_3.0.withchanges.pdf#page=111) · [Vulkan 点图元规范](https://docs.vulkan.org/spec/latest/chapters/primsrast.html#primsrast-points) · [Metal 设备限制](https://developer.apple.com/metal/Metal-Feature-Set-Tables.pdf)

```cpp
#include <nerion/renderable/points.h>

auto geometry = std::make_shared<const XOS::Nerion::Geometry>(
    std::vector<XOS::Nerion::PointVertex>{{{0, 0, 0}}, {{0.5f, 0.5f, 0}}});
XOS::Nerion::PointsMaterial material;
material.size_ = 5;
material.size_attenuation_ = false;
scene.Add(std::make_shared<XOS::Nerion::Points>(geometry, material));
```

点云默认以连续 1,024 个点为一组建立边界层次。每个 View 只提交可能覆盖像素的区间，包含中心在视口外但精灵边缘仍可见的点。剔除保留原始点序、UV 和颜色 Morph 索引。激活位置 Morph 时保留选定的绘制范围。可用 `points->frustum_culled_ = false` 单独关闭剔除。

Apple M4 的 768×512 稀疏百万点场景中，三个后端均只提交可见组的 1,024 个点，开启和关闭剔除时的画面逐像素一致，并与 Chrome ANGLE Metal 上的 Three.js r187 对照一致。绘制加读回中位数为 Metal 8.80 → 0.84 ms、GLES 6.72 → 1.14 ms、Vulkan 5.57 → 0.59 ms。Three.js 提交全部点时为 1.80 ms，手动指定同一可见组时为 1.20 ms。计时夹具避开恰好落在半像素边界的坐标，原生回归单独检查了边界上的剔除行为。

```sh
xmake run render_tests --backend=metal --point-culling-bench --output=/tmp/nxr-point-culling.ppm
NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs /path/to/three-r187 \
    --point-culling-bench /tmp/nxr-point-culling.ppm
```

glTF 和 GLB 加载器将 `POINTS` 图元导入为 `XOS::Nerion::Points`。导入支持非索引、普通索引和稀疏索引、线性 `COLOR_0`、`TEXCOORD_0`、基础色贴图变换及三种 Alpha 模式。同一图元的多个节点共享几何并各自响应节点动画。点云投射阴影仍待接入。 [Three.js r187 GLTFLoader](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/loaders/GLTFLoader.js)

点云支持 GPU 位置和线性 RGBA Morph。glTF 的点与三角形图元可以共用所属节点的权重，实例之间保持独立。使用 `AnimationMixer` 播放权重轨道，或使用 `asset.MorphPoints()` 获取某个点云，再调用 `Points::SetMorphWeight`。应用同一个命名目标时，可以调用 `asset.SetMorphWeight("Scatter", 0.5f)`。NXR 按 glTF 规范应用 `node.weights`，并在全部颜色增量求和后限制颜色的有效范围。 [glTF 2.0 Morph Targets](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#morph-targets)

```sh
xmake run render_tests --backend=metal --points --output=/tmp/nxr-points.ppm
node benchmark/tests/three-reference.mjs /path/to/three-r187 --points /tmp/nxr-points.ppm
xmake run viewer --backend=metal --points=1000000 --skia-hud --profile \
    --frames=240 --cpu-budget=0 --gpu-budget=0
```

将点数改成 `100000` 可复现十万点测量。使用相同窗口尺寸依次切换 Metal、GLES 和 Vulkan，或附上三个后端的 PPM 做图像对照。

以下命令对照 glTF 点云在原始单像素尺寸与节点动画后放大到九像素的两帧。原生采集加 `--point-glb`，并将 WebGL 的资产参数改为 `benchmark/tests/assets/gltf-points.glb`，即可验证二进制容器。

```sh
xmake run render_tests --backend=metal --gltf-points --output=/tmp/nxr-gltf-points.ppm
xmake run render_tests --backend=metal --gltf-points-animated --output=/tmp/nxr-gltf-points-animated.ppm
node benchmark/tests/three-reference.mjs /path/to/three-r187 --gltf-points \
    benchmark/tests/assets/gltf-points.gltf /tmp/nxr-gltf-points.ppm /tmp/nxr-gltf-points-animated.ppm
```

混合图元夹具对照零时刻、动画中的单像素点和同一姿态的九像素精灵。它验证稀疏位置增量、归一化颜色增量、Alpha 裁剪和点与三角形共享动画。比较使用相同的动画权重，节点初始权重覆盖通过原生断言验证。

```sh
xmake run render_tests --backend=metal --gltf-point-morph --output=/tmp/nxr-point-rest.ppm
xmake run render_tests --backend=metal --gltf-point-morph-unit --output=/tmp/nxr-point-unit.ppm
xmake run render_tests --backend=metal --gltf-point-morph-sprites --output=/tmp/nxr-point-sprites.ppm
node benchmark/tests/three-reference.mjs /path/to/three-r187 --gltf-point-morph \
    benchmark/tests/assets/gltf-point-morph.gltf /tmp/nxr-point-rest.ppm /tmp/nxr-point-unit.ppm /tmp/nxr-point-sprites.ppm
```

## 给元素附加应用数据

Scene、Mesh、Group、灯光、相机和各种 View 都可以直接写 `user_data_`。材质、几何、纹理、环境贴图和立方体渲染目标也提供同一个字段。它是默认空的 `std::any`，可保存可复制的类型。下例把业务 ID 附在网格上，使用指针形式的 `std::any_cast` 时，类型不匹配会得到空指针。

```cpp
auto mesh = scene.CreateChild<XOS::Nerion::Mesh>(XOS::Nerion::Geometry::Box());
mesh->user_data_ = std::string{"product-42"};
if (const auto* id = std::any_cast<std::string>(&mesh->user_data_)) {
    // Use *id to look up the selected product.
}
mesh->user_data_.reset();
```

数据随对象生命周期保留，重新挂载节点也会保留。多个 Mesh 共享同一份几何或纹理时，也共享该资源上的数据。按值复制材质会复制其中的数据，移动 View 会转移数据。应用侧可直接修改这些字段，渲染和材质发布忽略它们，无需调用 `MarkNeedsUpdate()`。使用和场景编辑相同的线程访问，保存指向父节点的引用时用 `std::weak_ptr` 表达非拥有关系。

## 材质和灯光

材质、灯光与相机分别位于 `components/nerion/scene/material/`、`components/nerion/scene/light/` 和 `components/nerion/scene/camera/`。环境贴图、IBL 预过滤和 BRDF 积分集中在 `components/nerion/scene/ibl/`。

透视相机根据 View 宽高比计算投影。正交相机由应用指定固定的视空间范围，构造参数顺序与 Three.js 一致，两者都可直接传入 `SceneView`。

```cpp
#include <nerion/scene/camera/orthographic.h>

XOS::Nerion::OrthographicCamera camera{-4, 4, 3, -3, 0, 100};
camera.position_.Set(0, 4, 8);
camera.LookAt(0, 0, 0);
renderer.CreateView<XOS::Nerion::SceneView>(scene, camera);
```

`Mesh` 可以接收 `MeshBasicMaterial`、`MeshPhongMaterial`、`MeshStandardMaterial` 或 `MeshNormalMaterial`。将材质设给 `mesh->material_`，或用 `mesh->material_.Standard()`、`mesh->material_.Phong()`、`mesh->material_.Normal()` 编辑当前模型的参数。法线材质用线性 RGB 显示相机空间法线，支持法线贴图、凹凸贴图、顶点置换、平面着色和独立不透明度。 [Three.js r187 MeshNormalMaterial](https://github.com/mrdoob/three.js/blob/r187/src/materials/MeshNormalMaterial.js)

设置 `scene.override_material_` 后，网格、原生细线和精灵在相机里统一使用指定材质。原材质的队列顺序、节点的相机层、实例颜色和光源看到的投影轮廓继续生效。可将单个材质的 `allow_override_` 设为 `false` 保留它的外观。材质覆盖期间跳过透射背景采集，替换覆盖材质会重置 TAA 历史。 [Three.js r187 WebGLRenderer](https://github.com/mrdoob/three.js/blob/r187/src/renderers/WebGLRenderer.js#L1905-L2044)

```cpp
using namespace XOS::Nerion;
scene.override_material_ = std::make_shared<MeshMaterial>(MeshNormalMaterial{});
mesh->material_.allow_override_ = false;
scene.override_material_.reset();  // Restore authored camera shading.
```

运行 `render_tests --backend=metal --scene-override --output=override.ppm` 后，使用 `node benchmark/tests/three-reference.mjs /path/to/three-r187 --scene-override override.ppm` 验证画面。将运行参数改为 `gles` 或 `vulkan` 可采集对应后端。

### 内置几何体

Nerion 内置 Three.js r187 核心库的 21 种几何体。直接构造几何类即可，例如 `std::make_shared<BoxGeometry>(2, 1, 1)`，再把它传给 `Mesh` 或 `Line` 构造函数。Metal、GLES 和 Vulkan 使用相同的顶点、索引和 UV。 [Three.js r187 几何体清单](https://github.com/mrdoob/three.js/blob/r187/src/geometries/Geometries.js)

#### 从创建到绘制

下面的完整示例无需窗口，创建一个有颜色的盒子和一组边线，并输出一帧 PNG。宿主已经创建 Surface 时，可按[接入宿主](#接入宿主)把同一份 `scene` 和 `camera` 传给 `renderer.Render(scene, camera)`。

```cpp
#include <nerion/isolated.h>
#include <nerion/renderable/line.h>
#include <nerion/scene/camera/perspective.h>
#include <nerion/scene/mesh.h>
#include <nerion/scene/primitives.h>
#include <nerion/scene/scene.h>
#include <memory>

int main() {
    using namespace XOS::Nerion;

    auto scene = std::make_shared<Scene>();
    auto camera = std::make_shared<PerspectiveCamera>();
    camera->position_.Set(3, 2, 4);
    camera->LookAt(0, 0, 0);

    auto box = std::make_shared<BoxGeometry>(2, 1, 1);
    const MeshBasicMaterial blue{.color_ = {0.15f, 0.45f, 0.85f, 1}};
    const LineBasicMaterial white{.color_ = {1, 1, 1, 1}};
    auto mesh = std::make_shared<Mesh>(box, blue);
    auto edges = std::make_shared<Line>(std::make_shared<EdgesGeometry>(*box), white);
    mesh->AppendChild(edges);
    scene->AppendChild(mesh);

    Isolated renderer;
    auto view = std::make_shared<SceneView>(scene, camera);
    renderer.Root().AppendChild(view);
    renderer.UpdateView(*view, {800, 600});
    renderer.SavePng(*view, "geometry.png");
}
```

`EdgesGeometry(geometry, thresholdAngle = 1)` 提取边界和夹角达到阈值的折边，角度用度，范围为 0–180。常用来画盒子或机械零件的轮廓。`WireframeGeometry(geometry)` 保留三角网格的每条边，包括平面上的三角剖分对角线。两者都返回给 `Line` 使用的细线几何。构造时从源几何提取线段。源几何顶点变化后，重新构造边线几何可以得到对应的新轮廓。

#### 基础形状的参数

以下是各几何类构造函数的参数顺序。尺寸使用本地坐标单位，旋转与扇区参数使用弧度，`π` 在 C++ 中可写成 `std::numbers::pi`。

- `BoxGeometry(width=1, height=1, depth=1[, widthSegments, heightSegments=1, depthSegments=1])` 沿 X、Y、Z 指定全尺寸和分段，中心在原点。默认盒子可以直接绘制，每个面有自己的 UV 和材质槽。传入分段数可增加用于变形的顶点。
- `PlaneGeometry(width=1, height=1[, widthSegments, heightSegments=1])` 创建面向 +Z 的 XY 平面。例子 `PlaneGeometry(4, 2, 32, 16)` 创建一张 32×16 网格，适合用顶点编辑做波浪。
- `SphereGeometry(radius=1, widthSegments=32, heightSegments=16[, phiStart, phiLength=2π, thetaStart=0, thetaLength=π])` 创建球面。经度有至少 3 段，纬度有至少 2 段。`thetaStart` 从 +Y 起算。例子 `SphereGeometry(1, 32, 16, 0, 2 * pi, 0, pi / 2)` 创建上半球面。
- `CircleGeometry(radius=1, segments=32, start=0, length=2π)` 创建朝向 +Z 的圆盘或扇形。`RingGeometry(innerRadius=0.5, outerRadius=1, thetaSegments=32, phiSegments=1, start=0, length=2π)` 创建同一平面内的圆环或环形扇区。`thetaSegments` 控制周向，`phiSegments` 控制径向。
- `CylinderGeometry(radiusTop=1, radiusBottom=1, height=1, radialSegments=32, heightSegments=1, openEnded=false, start=0, length=2π)` 沿 Y 创建圆柱或圆台。两个半径分别控制上下端，允许一端收成尖点。设 `openEnded=true` 省略端盖。材质槽 0、1、2 分别对应侧壁、上盖、下盖。
- `ConeGeometry(radius=1, height=1, radialSegments=32, heightSegments=1, openEnded=false, start=0, length=2π)` 创建沿 Y 的圆锥。设 `openEnded=true` 可省略底盖。
- `CapsuleGeometry(radius=1, height=1, capSegments=4, radialSegments=8, heightSegments=1)` 创建沿 Y 的胶囊。`height` 指两个半球球心之间的直段长度，总高为 `height + 2 * radius`。
- `TorusGeometry(radius=1, tubeRadius=0.4, radialSegments=12, tubularSegments=48, arc=2π, thetaStart=0, thetaLength=2π)` 创建主圆位于 XY 平面的环面。`radialSegments` 控制管截面，`tubularSegments` 控制主圆。`arc` 裁剪主圆，最后两个角度裁剪管截面。
- `TorusKnotGeometry(radius=1, tubeRadius=0.4, tubularSegments=64, radialSegments=8, p=2, q=3)` 创建环面结。此处先传路径分段，再传截面分段。互质的 `p` 和 `q` 让管子遍历闭合路径一次。

#### 多面体、轮廓和路径

- `TetrahedronGeometry(radius=1, detail=0)`、`OctahedronGeometry(radius=1, detail=0)`、`IcosahedronGeometry(radius=1, detail=0)`、`DodecahedronGeometry(radius=1, detail=0)` 分别创建四面体、八面体、二十面体和十二面体。
- `PolyhedronGeometry(vertices, indices, radius=1, detail=0)` 接收自定义多面体。顶点为 `Vec3`，索引为从 0 开始的 `std::uint32_t`，每三个索引组成一个向外绕序的面。细分级别 `detail` 将每条三角边划为 `detail + 1` 段，再把顶点投影到球面。级别 0 使用平面法线，更高的级别使用径向法线。
- `LatheGeometry(profile, segments=12, start=0, length=2π)` 将轮廓绕 Y 旋转。`Vec2.x_` 是非负半径，`Vec2.y_` 是高度，点通常从下到上排列。也可用 `LatheGeometry()` 试用内置的三点轮廓。
- `ShapeGeometry(contour, holes={})` 填充面向 +Z 的 XY 轮廓。`ExtrudeGeometry(contour, options={}, holes={})` 用同一轮廓创建带前后盖的实体。两者接受凹轮廓，允许重复第一个点作闭合标记。孔洞须完整位于外轮廓内，彼此分离。外轮廓和孔洞都可以用任一绕序。`ShapeGeometry()` 默认创建三角形，`ExtrudeGeometry()` 默认挤出方形。
- `TubeGeometry(path, tubularSegments=64, radius=1, radialSegments=8, closed=false)` 沿空间曲线扫出圆管。`path(double t)` 接收 0–1 的归一化弧长，返回 `Vec3`。设 `closed=true` 时，路径两端须重合。可直接用 `TubeGeometry()` 创建内置曲线的圆管。

下面的例子用同一份带孔轮廓创建平面和实体。独立示例可沿用上面的 `scene`，并加入 `<array>` 和 `<vector>`。

```cpp
const std::array outline{
    Vec2{-1, -1}, Vec2{1, -1}, Vec2{1, 1}, Vec2{-1, 1},
};
const std::array holes{
    std::vector<Vec2>{{-0.35f, -0.35f}, {0.35f, -0.35f},
                      {0.35f, 0.35f}, {-0.35f, 0.35f}},
};

auto panel = std::make_shared<Mesh>(std::make_shared<ShapeGeometry>(outline, holes));
scene.AppendChild(panel);
panel->position_.x_ = -1.25f;

const ExtrudeOptions options{
    .depth_ = 0.3f,
    .steps_ = 2,
    .bevel_thickness_ = 0.04f,
    .bevel_size_ = 0.03f,
};
auto solid = std::make_shared<Mesh>(std::make_shared<ExtrudeGeometry>(outline, options, holes));
scene.AppendChild(solid);
solid->position_.x_ = 1.25f;
solid->materials_ = {
    MeshBasicMaterial{.color_ = {0.16f, 0.55f, 0.85f, 1}},
    MeshBasicMaterial{.color_ = {0.05f, 0.22f, 0.45f, 1}},
};
```

`ExtrudeOptions` 的 `depth_` 默认是 1，`steps_` 默认是 1。直线挤出沿 +Z，默认开启倒角。默认倒角厚度 `bevel_thickness_` 为 0.2，外扩量 `bevel_size_` 为 0.1，初始偏移 `bevel_offset_` 为 0，每端分段 `bevel_segments_` 为 3。用 `.bevel_enabled_ = false` 得到直角边。实体的材质槽 0 用于前后盖，槽 1 用于侧壁和倒角。

想让管子或挤出体沿曲线弯曲，可复用同一个采样函数。下面是一段等弧长的螺旋线，示例需加入 `<cmath>` 和 `<numbers>`。`ExtrudeOptions::path_` 设置后，截面沿路径推进，端盖垂直于路径，倒角自动关闭。

```cpp
const auto helix = [](double t) {
    const double angle = 2 * std::numbers::pi * t;
    return Vec3{float(std::cos(angle)), float(std::sin(angle)), float(2 * t)};
};

auto pipe = std::make_shared<Mesh>(std::make_shared<TubeGeometry>(helix, 64, 0.08f, 12));
scene.AppendChild(pipe);
const std::array section{
    Vec2{-0.1f, -0.05f}, Vec2{0.1f, -0.05f},
    Vec2{0.1f, 0.05f}, Vec2{-0.1f, 0.05f},
};
const ExtrudeOptions sweepOptions{.steps_ = 64, .path_ = helix};
auto ribbon = std::make_shared<Mesh>(std::make_shared<ExtrudeGeometry>(section, sweepOptions));
scene.AppendChild(ribbon);
```

### 更新 Geometry

用 `geometry->ToNonIndexed()` 将三角形或线的索引展开为独立顶点，方便逐面编辑。操作读取已发布的数据，保留顶点颜色、蒙皮、Morph、各套 UV、分组、绘制范围和用户数据。编辑新几何不会改变原几何。闭合折线保留自动生成的闭合索引。

刚性几何可用 `RotateX`、`RotateY`、`RotateZ` 按弧度绕局部坐标轴旋转，法线和切线随顶点一起旋转。只需要改变一个实例的朝向时，直接修改 `mesh->rotation_`。

#### 创建自定义网格

直接构造 `Geometry` 创建空三角网格，再用 `SetData(vertices, indices)` 提交完整数据。顶点的位置 `position_`、法线 `normal_` 和切线 `tangent_` 使用模型本地空间，纹理坐标 `uv_` 以左上角为原点。索引从 0 开始，按三角形排列。省略索引时，每三个连续顶点组成一个三角形。传入的数组在调用时由 Geometry 接收数据，调用后可以继续修改或释放。

```cpp
const std::array vertices{
    Vertex{.position_ = {-1, -1, 0}, .uv_ = {0, 1}, .normal_ = {0, 0, 1}},
    Vertex{.position_ = { 1, -1, 0}, .uv_ = {1, 1}, .normal_ = {0, 0, 1}},
    Vertex{.position_ = { 0,  1, 0}, .uv_ = {0.5f, 0}, .normal_ = {0, 0, 1}},
};
const std::array<std::uint32_t, 3> indices{0, 1, 2};

const auto geometry = std::make_shared<Geometry>();
geometry->SetData(vertices, indices);
auto mesh = std::make_shared<Mesh>(geometry);
scene.AppendChild(mesh);
```

#### 随时替换位置、法线和 UV

在帧与帧之间调用编辑接口。已经提交的帧继续使用原数据。下一次渲染会自动读取新数据，更新包围盒并上传需要的新几何。共享这个 Geometry 的多个 Mesh 或 Line 会一起更新，材质和场景节点可以继续使用。每个属性数组的顺序与 `Vertices()` 一致，数组长度等于几何顶点数。形状变化后，可按新表面补交对应的法线或切线。

```cpp
const std::array positions{Vec3{-1, -1, 0}, Vec3{1, -1, 0}, Vec3{0, 1.5f, 0}};
const std::array normals{Vec3{0, 0, 1}, Vec3{0, 0, 1}, Vec3{0, 0, 1}};
const std::array uvs{Vec2{0, 1}, Vec2{1, 1}, Vec2{0.5f, 0}};

geometry->SetPositions(positions);
geometry->SetNormals(normals);
geometry->SetUVs(uvs);
geometry->SetUVs(uvs, 1);  // TEXCOORD_1
```

- `SetUVs(uvs, channel)` 接受通道 0–3，默认写入 `TEXCOORD_0`。
- `SetVertices(vertices, first)` 从 `first` 开始替换一段完整顶点，适合一次提交位置、法线、UV 和切线。读出的 `Vertices()` 和 `Indices()` 是借用视图，有效期到下一次成功编辑，取值后再提交修改。
- `SetIndices(indices)` 单独更换索引排列。`SetData(vertices, indices)` 可一起更换顶点和索引。修改顶点数量前需使用没有蒙皮、Morph、额外 UV 或独立颜色数据的几何。同一顶点数量的编辑会保留这些数据和动画绑定。
- 输入校验失败时抛出异常，上一版几何可继续渲染。原生细线也支持这些顶点编辑接口。点、粗线和高斯点使用各自的输入格式。
- 当前共享几何编辑会让正在累积的 TAA 从新版本开始采样。同一帧集中修改多个顶点属性时，可用一次 `SetVertices()` 提交。

只编辑一个 Mesh 时，用 `mesh->SetVertices(...)` 创建该节点自己的几何版本。也可以用 `mesh->SetGeometry(std::make_shared<SphereGeometry>())` 替换它的整个形状，节点位置和材质会保留。

```cpp
auto vertex = mesh->GetGeometry()->Vertices()[0];
vertex.position_.y_ -= 0.2f;
mesh->SetVertices(std::span<const Vertex>{&vertex, 1}, 0);
```

#### 批量标记更新与变换工具

`EditVertices()` 提供待提交的可写顶点。修改完后调用一次 `MarkNeedsUpdate()`，此时才发布新版本。已经提交的帧继续持有原来的属性和缓冲。直接的 `SetPositions()` 等接口会立即提交自己的版本。

```cpp
for (auto& vertex : geometry->EditVertices()) {
    vertex.position_.y_ += 0.2f;
}
geometry->MarkNeedsUpdate();
geometry->ComputeVertexNormals();
geometry->ComputeTangents();
geometry->Center();
```

已有法线只需恢复单位长度时可调用 `NormalizeNormals()`。使用法线贴图前，给三角网格设置 UV 和法线，再调用 `ComputeTangents()`。它会提交待发布的顶点编辑，按共享索引累加切线，镜像 UV 用 `tangent_sign_` 标记方向。UV 接缝需要拆点。没有有效 UV 导数或法线的顶点会清空切线，避免沿用旧值。

`ComputeVertexNormals()` 为索引网格生成面积加权的平滑法线，为无索引三角形生成平面法线，也会提交尚在编辑的顶点。只需更新顶点和法线时，可以直接在编辑后调用它。静态网格可用 `Translate`、`Scale`、`Center` 和 `ApplyMatrix4` 把变换烘焙到顶点与局部边界。骨骼或 Morph 模型的位置、旋转和缩放通过场景节点修改。

#### 绘制一部分和使用多个材质

`SetDrawRange(first, count)` 选择一段几何元素。带索引时按索引的位置计数，连续顶点时按顶点计数。画三角形时按三个元素一组划分。`SetDrawRange(0)` 恢复绘制整个范围，`SetDrawRange(0, 0)` 隐藏该共享几何。绘制范围只改变后续绘制读取的区间。

`AddGroup(first, count, materialIndex)` 为一段三角形分配材质槽，再给 `mesh->materials_` 填入对应材质。每组与 `SetDrawRange` 取交集，并按自己的不透明、透射或透明队列渲染。材质槽的 `visible_` 可以单独关闭。盒子的六个槽依次对应 +X、−X、+Y、−Y、+Z、−Z。 [Three.js r187 BufferGeometry](https://github.com/mrdoob/three.js/blob/r187/src/core/BufferGeometry.js#L304-L339)

```cpp
const auto split = std::make_shared<PlaneGeometry>(2, 2);
split->AddGroup(0, 3, 0);
split->AddGroup(3, 3, 1);
auto panels = std::make_shared<Mesh>(split);
scene.AppendChild(panels);
panels->materials_ = {
    MeshBasicMaterial{.color_ = {1, 0, 0, 1}},
    MeshBasicMaterial{.color_ = {0, 1, 0, 1}},
};
split->SetDrawRange(0, 3);
```

#### 运行测试

```sh
python3 benchmark/run-clean.py -m release -- sh -ec '
    xmake build nerion_geometry_tests
    xmake run nerion_geometry_tests metal --output="$NXR_TEST_RUN_DIR/geometry.png"
'
```

将 `metal` 改成 `gles` 或 `vulkan` 可验证对应后端。构建时按[构建和测试](#构建和测试)配置 Vulkan 和 ANGLE，GLES 运行参数可追加 `--angle-dir=/path/to/angle`。临时目录随测试清理。需要保留 PNG 时，将输出参数改为持久目录下的路径。

测试覆盖 21 个几何体的索引、绕序、法线和 GPU 绘制，另有带孔轮廓面积、闭合管接缝和材质槽检查。Apple M4 上，统一正面剔除和无光照材质后，Metal、ANGLE/GLES、Vulkan/MoltenVK 在 440×440 图集上的轮廓覆盖与 Three.js r187 WebGL 逐像素一致。`render_tests --backend=metal --msaa --output=msaa.ppm` 同时覆盖两个 Mesh 共享 Geometry 后的位置和 UV 更新，`--material-groups` 覆盖分组绘制及蒙皮、Morph 的回归检查。使用 `node benchmark/tests/three-reference.mjs /path/to/three-r187 --material-groups groups.ppm` 可对照以 `--material-groups --output=groups.ppm` 采集的画面。

```cpp
XOS::Nerion::MeshStandardMaterial material;
material.color_ = {0.45f, 0.2f, 0.08f, 1.0f};
material.metalness_ = 0.6f;
material.roughness_ = 0.4f;
material.ior_ = 1.5f;
material.metallic_roughness_map_ = XOS::Nerion::Texture::Load(
    "metallic-roughness.png", XOS::Nerion::TextureColorSpace::LINEAR);
scene.Add(std::make_shared<XOS::Nerion::Mesh>(XOS::Nerion::Geometry::Sphere(), material));

auto sun = std::make_shared<XOS::Nerion::DirectionalLight>(XOS::Nerion::Color{1, 1, 1, 1}, 2.0f);
sun->position_.Set(2.6f, 3.1f, 4.1f);
scene.Add(sun);
```

三个后端的 GGX 与 Blinn-Phong 着色支持方向光、点光、聚光、环境光和半球光。每个 SceneView 当前最多支持 64 盏直接光源。标准材质使用 G 粗糙度、B 金属度及 R 遮蔽通道。两种受光材质支持切线空间和物体空间法线、凹凸、顶点置换、自发光、Alpha 裁剪、Alpha 混合与双面。顶点置换需要网格提供法线。

Metal、GLES 和 Vulkan 的三种网格材质都支持 `opacity_`。范围是 0 到 1，默认 1，低于 1 自动启用混合。若贴图或颜色自身带半透明 Alpha，可设置 `transparent_ = true`，材质会把这些 Alpha 与 `opacity_` 相乘。受光材质的 `alpha_test_` 使用原始覆盖率，改变不透明度时保留裁剪轮廓。

```cpp
mesh->SetOpacity(0.5f);            // 调节单个网格
asset.scene_->SetOpacity(0.5f);   // 调节导入模型的所有子网格
mesh->material_.opacity_ = 0.8f;   // 为材质设置自己的不透明度
view.SetFilters({XOS::Nerion::ViewFilter::Opacity(0.5f)}); // 合成时调节整个图层
```

`SetOpacity()` 接受 0 到 1。网格的有效不透明度是自身、所有父节点和材质的不透明度之积。动画可在每帧渲染前修改节点的不透明度。View 滤镜在子视图合成完成后统一调节整层。IOR 用于介质表面反射与透射，体积吸收由厚度和衰减距离控制。

### 渲染顺序

通过 `material_.blending_ = XOS::Nerion::MaterialBlendMode::ADDITIVE` 可切换材质混合模式。网格、精灵、点、细线和粗线支持 `NONE`、`NORMAL`、`ADDITIVE`、`SUBTRACTIVE`、`MULTIPLY`。各模式按 Three.js r187 的预乘 Alpha 规则处理线性颜色。加法累加 Alpha，减色和正片叠底保留背景 Alpha。Nerion 将三种特殊混合模式自动加入透明队列；已有的不透明度和深度选项仍可独立配置。 [Three.js r187 WebGL 混合规则](https://github.com/mrdoob/three.js/blob/r187/src/renderers/webgl/WebGLState.js)

用 `render_tests --material-blending --output=blend.ppm` 采集不透明和半透明底色上的混合对照，再用 `node benchmark/tests/three-reference.mjs /path/to/three-r187 --material-blending blend.ppm` 核对 RGB。原生测试同时检查 Alpha 和在同一设备上切换材质混合模式。

选择 `material_.blending_ = XOS::Nerion::MaterialBlendMode::CUSTOM` 后，通过 `custom_blend_` 分别设置 RGB 和 Alpha 的混合因子与运算。省略的 Alpha 项继承对应的 RGB 项。`constant_` 提供线性 RGBA 常量，修改它可复用现有管线。自定义混合进入 Nerion 的透明队列，片元 RGB 使用预乘 Alpha，与 Three.js 的 `premultipliedAlpha: true` 对照。RGB 的源和目标因子遵循 WebGL 的常量颜色及常量 Alpha 组合规则。 [Three.js r187 自定义混合](https://github.com/mrdoob/three.js/blob/r187/src/renderers/webgl/WebGLState.js#L682-L715)

用 `render_tests --custom-blending --output=custom.ppm` 采集，再用 `node benchmark/tests/three-reference.mjs /path/to/three-r187 --custom-blending custom.ppm` 对照。测试覆盖加减、反向减、最小值、最大值、动态常量及饱和 Alpha 因子。

每个相机按不透明、透射、混合透明的顺序提交。设置 `object->render_order_` 可控制它在所属阶段的优先级，值越小越早。设置 `group->render_order_` 会给后代提供优先于对象自身的排序键。最近一个属于相机可见层的 Group 生效，嵌套 Group 可以用自己的优先级覆盖父级。[Three.js r187 渲染列表](https://github.com/mrdoob/three.js/blob/r187/src/renderers/webgl/WebGLRenderLists.js)

透射或混合透明对象的优先级相同时，按几何包围中心的相机空间深度从远到近绘制，精灵使用锚点，深度相同时按对象创建顺序。不透明对象在优先级相同时保留提交顺序，便于相邻实例批合。共面物体采用允许相等深度的测试。用 `render_tests --render-order --output=order.ppm` 采集对象、Group、共面物体及混合玻璃场景。

设置 `mesh->material_.depth_test_ = false` 后，网格可覆盖已有深度，绘制时也不会改写相机深度。配合 `render_order_` 可以将 3D 标记排在同一渲染阶段的末尾。保留深度测试并设置 `depth_write_override_ = false` 可让网格接受前方遮挡，同时允许后续绘制继续使用原有深度。设置为 `true` 可让透明网格主动写深度。`depth_write_override_.reset()` 恢复材质的默认写入规则。这些选项控制相机绘制，阴影投射仍由场景、灯光和物体的阴影开关控制。 [Three.js r187 深度选项](https://github.com/mrdoob/three.js/blob/r187/src/materials/Material.js)

用 `render_tests --depth-controls --output=depth.ppm` 采集测试画面，再用 `three-reference.mjs /path/to/three-r187 --depth-controls depth.ppm` 对照。原生测试还检查精灵、点、细线、粗线和网格线框遵循各自材质的 `depth_test_`。

网格、精灵、点和线都可以通过材质的 `depth_func_` 设置深度比较。例如 `mesh->material_.depth_func_ = XOS::Nerion::DepthFunction::GREATER` 只接受比已有片元更远的片元。默认 `LESS_EQUAL` 允许共面片元通过。开启 `depth_test_` 和 `depth_write_` 时，`ALWAYS` 会无条件通过并写入深度。关闭 `depth_test_` 会同时停止深度写入。阴影贴图保留自身的深度比较设置。

用 `render_tests --depth-functions --output=depth-functions.ppm` 采集八种比较函数的测试图，再用 `node benchmark/tests/three-reference.mjs /path/to/three-r187 --depth-functions depth-functions.ppm` 对照 [Three.js r187](https://github.com/mrdoob/three.js/blob/r187/src/renderers/webgl/WebGLState.js)。

在 macOS Apple M4 上，Metal、GLES／ANGLE 和 Vulkan／MoltenVK 的 256×160 测试图与 Three.js r187 的 ANGLE Metal 和 SwiftShader 参考逐字节一致。五行分别验证较近、等深、较远、关闭深度测试和启用深度写入。

设置 `mesh->material_.color_write_ = false` 可保留目标原有的 RGB 和 Alpha。保留深度测试与深度写入，并让该网格在同一队列中先于被挡对象绘制，就能创建不可见遮挡物。镂空贴图仍决定哪些片元写深度，模型的阴影投射仍由场景、灯光和对象控制。精灵、点、细线和粗线也支持 `color_write_`。 [Three.js r187 的 `colorWrite`](https://github.com/mrdoob/three.js/blob/r187/src/materials/Material.js)

用 `render_tests --color-write --output=color-write.ppm` 采集，再用 `node benchmark/tests/three-reference.mjs /path/to/three-r187 --color-write color-write.ppm` 对照。八格包含深度测试和写入、透明底色上的叠加、常规颜色输出及镂空材质。在 macOS Apple M4 上，三个后端的 256×128 RGB 与 Three.js r187 的 ANGLE Metal 和 SwiftShader 参考逐字节一致。原生测试另外检查目标 Alpha、MSAA、实例批次与灯光阴影。

对共面的贴花或标记，可设置 `material_.polygon_offset_ = true` 和 `material_.polygon_offset_units_ = -4`，让其片元深度略向相机移动。`polygon_offset_factor_` 按屏幕空间深度斜率追加偏移，适合倾斜面。偏移在相机深度测试和写入前生效，适用于填充网格、精灵和粗线。常量项使用原生深度精度单位，实际距离随后端和深度格式而变化。 [Three.js r187 多边形深度偏移](https://github.com/mrdoob/three.js/blob/r187/src/materials/Material.js#L335-L362)

用 `render_tests --polygon-offset --output=polygon-offset.ppm` 采集，再用 `node benchmark/tests/three-reference.mjs /path/to/three-r187 --polygon-offset polygon-offset.ppm` 对照。macOS Apple M4 上三个后端的 256×192 RGB 测试图与 Three.js r187 的 ANGLE Metal 和 SwiftShader 参考逐字节一致。原生测试还验证 MSAA、实例批次、精灵、粗线以及原生细线的深度行为。

双面透明网格在自己的排序位置先画背面，再画正面。两个绘制命令共享几何、材质、深度缓冲和 View 目标。草片等平面网格可设置 `material_.force_single_pass_ = true` 来节省一次绘制。用 `render_tests --transparent-faces --output=faces.ppm` 采集，再用 `three-reference.mjs /path/to/three-r187 --transparent-faces faces.ppm` 对照索引和非索引几何、镜像缩放、遮挡、透明叠加以及背面法线。 [Three.js r187 双面透明渲染](https://github.com/mrdoob/three.js/blob/r187/src/renderers/WebGLRenderer.js)

双面玻璃先采集不透明场景，再依据不透明深度把可见的玻璃背面写入透射背景。主视图采样这张带 Mipmap 的纹理。相同尺寸、颜色格式和采样配置的 View 及 SSAA 样本复用临时目标。设置 `scene.transmission_backfaces_enabled_ = false` 可跳过这次采集，让玻璃只采样不透明阶段。用 `render_tests --transmission-backfaces --output=glass.ppm` 采集带背面染色、单面玻璃和遮挡三组画面，再用 `three-reference.mjs /path/to/three-r187 --transmission-backfaces glass.ppm` 对照。 [Three.js r187 透射背景](https://github.com/mrdoob/three.js/blob/r187/src/renderers/WebGLRenderer.js#L1906-L2018)

`KHR_materials_dispersion` 可从 glTF/GLB 导入，也可设置 `MeshStandardMaterial::dispersion_`。数值是 20 除以阿贝数，零值保留单次背板采样。正值将红蓝折射率对称分布在绿色基准 IOR 两侧，红光 IOR 下限为 1。每条光线用各自的出口位置、粗糙度过滤和光程吸收采样同一张背板，透明覆盖取三个出口的平均值。透射管线根据材质常量选择采样路径。 [KHR_materials_dispersion](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_materials_dispersion)

`KHR_materials_unlit` 的基础色贴图、`alphaMode`、`alphaCutoff` 和 `doubleSided` 在三个后端使用原生无光照路径。`OPAQUE` 忽略基础色 Alpha，`MASK` 用基础色 Alpha 确定深度与阴影轮廓，`BLEND` 对片元做半透明混合。独立调整节点不透明度时，裁剪轮廓保持固定。应用创建的 `MeshBasicMaterial` 可用 `unlit_` 配置同样的覆盖和单双面行为。 [KHR_materials_unlit](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_materials_unlit)

```cpp
XOS::Nerion::MeshBasicMaterial foliage;
foliage.map_ = XOS::Nerion::Texture::Load("foliage.png", XOS::Nerion::TextureColorSpace::SRGB);
foliage.unlit_.alpha_mode_ = XOS::Nerion::MeshBasicOptions::AlphaMode::MASK;
foliage.unlit_.alpha_cutoff_ = 0.5f;
```

`MeshBasicMaterial::unlit_` 还支持独立的 `alpha_map_`、`light_map_` 和 `ao_map_`。透明度取 Alpha 贴图的绿通道，可配合 `transparent_` 做混合，或配合 `MASK` 同时裁剪颜色和阴影。烘焙光照使用贴图的线性 RGB，AO 取数据贴图的红通道。各贴图可用 `Texture::WithCoordinates` 指定自己的 UV 通道和变换。无有效附加贴图的材质继续使用原有无光照管线。 [Three.js r187 MeshBasicMaterial](https://github.com/mrdoob/three.js/blob/r187/src/materials/MeshBasicMaterial.js)

```cpp
using namespace XOS::Nerion;
MeshBasicMaterial material;
material.unlit_.light_map_ = Texture::WithCoordinates(
    Texture::Load("baked.png", TextureColorSpace::SRGB), {.channel_ = 1});
material.unlit_.light_map_intensity_ = 2.0f;
material.unlit_.ao_map_ = Texture::WithCoordinates(
    Texture::Load("ao.png", TextureColorSpace::LINEAR), {.channel_ = 1});
material.unlit_.alpha_map_ = Texture::Load("coverage.png", TextureColorSpace::LINEAR);
material.unlit_.alpha_mode_ = MeshBasicOptions::AlphaMode::MASK;
scene.Add(std::make_shared<Mesh>(Geometry::Plane(2, 2), material));
```

使用 `render_tests --backend=metal --basic-maps --output=basic-maps.ppm` 生成材质对照图，或将后端改为 `gles`、`vulkan`。运行 `node benchmark/tests/three-reference.mjs /path/to/three-r187 --basic-maps basic-maps.ppm` 与 WebGLRenderer 对照。

标准材质支持 glTF 的 `KHR_materials_specular`。通过 `specularIntensity` 和 `specularColor` 调整介质高光。可选的 `specularIntensityMap` 使用 Alpha 通道，`specularColorMap` 使用 sRGB 编码的 RGB 通道。强度和颜色参与直射光、环境反射及透射的 Fresnel 权重。材质导入也支持 `KHR_materials_ior` 的零值兼容模式。 [KHR_materials_specular](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_materials_specular) · [KHR_materials_ior](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_materials_ior)

Metal、GLES、Vulkan 和 D3D12 支持 glTF 的 `KHR_materials_clearcoat`。在 `MeshStandardMaterial` 上设置 `clearcoat_` 和 `clearcoat_roughness_`，或从 glTF/GLB 直接导入。清漆是独立的介电层，参与直射高光、IBL 与阴影，并按 Fresnel 项衰减从底层出射的光。覆盖率、粗糙度和清漆法线分别取线性贴图的 R、G 和 RGB 通道。清漆和底层可以各自使用法线贴图。 [KHR_materials_clearcoat](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_materials_clearcoat)

`KHR_materials_anisotropy` 可从 glTF/GLB 导入，也可在 `MeshStandardMaterial` 上设置 `anisotropy_`、`anisotropy_rotation_` 和 `anisotropy_map_`。强度为 0–1，旋转以弧度计，从切线朝副切线。线性贴图的 RG 指定高光拉伸方向，B 乘以材质强度。贴图可使用独立 UV 和 `KHR_texture_transform`。直射光使用各向异性 GGX，IBL 用偏转法线采样预滤波环境。 [KHR_materials_anisotropy](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_materials_anisotropy)

`KHR_materials_iridescence` 从 glTF/GLB 导入薄膜强度、折射率和纳米膜厚。手动设置时使用 `MeshStandardMaterial` 的 `iridescence_`、`iridescence_ior_`、`iridescence_thickness_min_` 和 `iridescence_thickness_max_`。`iridescence_map_` 取线性 R 作为强度乘数，`iridescence_thickness_map_` 用线性 G 在两个膜厚端点之间插值。两个端点可递增或递减，未指定膜厚贴图时使用 `iridescence_thickness_max_`。 [KHR_materials_iridescence](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_materials_iridescence)

`KHR_materials_sheen` 从 glTF/GLB 导入织物光泽，也可以在 `MeshStandardMaterial` 上设置。`sheen_color_` 是线性 RGB，`sheen_color_map_` 取 sRGB 贴图解码后的 RGB。`sheen_roughness_` 可由 `sheen_roughness_map_` 的线性 Alpha 调节。织物层在直射光下使用 Charlie 分布和 Neubelt 可见性项，在 IBL 下使用 Charlie 半球积分近似。织物层反射的能量从底层扣除，并参与清漆下的光照。 [KHR_materials_sheen](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_materials_sheen)

虹彩、各向异性和织物光泽的贴图保留各自的 UV、过滤、寻址和 mip 设置。一个源图和采样器足够时直接绑定原生纹理。最多五个独立源图共用一个只读图集，无需增加片元采样器。图集需要装入设备允许的单张二维纹理。

Metal 根据材质是否启用这三种效果按需缓存片元函数和管线。普通材质直接使用较短的常量块，跳过扩展计算和图集绑定。

glTF 贴图可分别选择 `TEXCOORD_0` 到 `TEXCOORD_3`，并通过 `KHR_texture_transform` 指定缩放、旋转和平移。应用也可用 `Texture::WithCoordinates(texture, coordinates)` 创建带独立 UV 的贴图绑定。相同图像与采样配置共用 GPU 纹理。 [KHR_texture_transform](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_texture_transform)

`COLOR_0` 支持浮点 RGB/RGBA、归一化无符号字节和无符号短整数，以及稀疏 accessor。RGB 顶点色的 Alpha 默认为 1。顶点色在线性空间乘到基础色和覆盖率，适用于无光照与 PBR 材质，并随蒙皮和 Morph 后的几何插值。无顶点色的网格沿用原顶点步长。涉及裁剪时，颜色和阴影 Pass 使用相同的顶点覆盖率。 [glTF 2.0 顶点属性](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#meshes)

`GLTFLoader{}.Load(path)` 默认应用 Khronos 的旋转矩阵。Three.js r187 的 glTF 导入器使用相反的旋转符号。已有 r187 工程可显式选择该约定，继续使用原资源和构图。 [Three.js r187 GLTFLoader](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/loaders/GLTFLoader.js)

```cpp
const auto asset = XOS::Nerion::GLTFLoader{}.Load(
    path, XOS::Nerion::GLTFLoader::TextureTransformConvention::THREE_JS_R187);
```

该选项还会匹配 r187 对 `EXT_mesh_gpu_instancing` 的法线处理。缺少 `TANGENT` 时，实例网格与普通网格可以共享几何，但要独立转换基础层和清漆层的法线方向。切换或恢复 `KHR_materials_variants` 时沿用各自的转换。模型已提供切线时保留原始方向。

设置 `scene.shadows_enabled_ = true`、`sun->cast_shadow_ = true`，并在网格分别设置 `cast_shadow_` 和 `receive_shadow_`。点光和聚光也提供相同的开关。`shadow_.radius_` 控制 PCF 滤波范围。方向光可再设置 `shadow_source_angle_`，以弧度指定光源角半径，半影随遮挡物到接收表面的距离增宽。

给 `scene.environment_` 赋值即可启用 IBL。`Environment::Studio()` 提供棚拍光源，`Environment::LoadHdr(path)` 加载 Radiance HDR 或以 sRGB 为底图的 Ultra HDR JPEG 全景图。Ultra HDR 导入按增益图重建线性辐射值，适用于使用 XMP 或以底图色域为工作空间的 ISO 21496-1 图像。导入时按 sRGB 解码底图，其他 ICC 色域需在导入前转换。 [Ultra HDR 图像格式](https://developer.android.com/media/platform/hdr-image-format)

从 Three.js r187 移植场景时，可用 `Environment::LoadHdr(path, Environment::Resolution::AUTO, Environment::HdrDecoding::THREE_JS_R187)` 复现其 Radiance RGBE 或 XMP Ultra HDR 加载策略，包括预滤前的半浮点取值。默认策略仍保留完整场景辐射值。

如果已有预过滤的 HDR 立方体贴图，可把 KTX2 文件字节直接传给 `Environment::FromPrefilteredKtx2(bytes)`。将返回值同时赋给 `scene.environment_` 和 `scene.background_environment_`，光照和背景就能共享一份纹理。此接口需要启用 KTX2，输入为线性 UASTC HDR 4×4 的六面立方体，使用文件立方体的 X 轴方向。每面的边长从 256 或 512 逐级减半到 8，归一化层级为 `roughness * (2 - roughness)`。普通缩小生成的 mip 不具备这种光照含义。此路径保留已有的过滤结果，不提取环境阴影光源。

在小窗口里显示高分辨率全景，或者旋转相机时天空的亮点闪烁，可以显式选择 `MIPMAPPED_SKY`。下例让场景照明和背景共用同一个环境对象。

```cpp
using XOS::Nerion::Environment;
using XOS::Nerion::EulerOrder;

scene.environment_ = Environment::LoadHdr(
    path, Environment::Resolution::MIPMAPPED_SKY, Environment::HdrDecoding::THREE_JS_R187);
scene.background_environment_ = scene.environment_;
scene.environment_rotation_.Set(0.15f, 0.75f, -0.2f, EulerOrder::YXZ);
scene.background_rotation_ = scene.environment_rotation_;
scene.background_rotation_.y_ += 0.3f;
```

实时渲染与 Tracer 共用这两组设置。`environment_rotation_` 控制环境光和反射，`background_rotation_` 控制相机直接看到的天空。上例先让天空与照明对齐，再单独调整天空的 Y 角。赋值会复制当时的姿态。要让两者始终同步，动画每帧更新照明后再复制一次。纯色 `background_` 没有方向，显示全景时需要设置 `background_environment_`。

角度用弧度表示，参数始终按 X、Y、Z 传入。默认按 Three.js 的 XYZ 局部轴顺序旋转，也可选 XZY、YXZ、YZX、ZXY 或 ZYX。直接改 `order_` 会按新顺序解释原来的角度，调用 `Reorder` 则保持画面朝向。旧写法 `scene.SetEnvironmentRotation({x, y, z})` 和 `scene.SetBackgroundRotation({x, y, z})` 使用 XYZ。给字段赋一个数字只更新 Y，赋 `{}` 则清零三轴并恢复 XYZ。

也可以指定任意旋转轴或按 X、Y、Z、W 排列的四元数。两种方法都会归一化输入并替换当前朝向。零轴、零四元数或非有限输入会抛出 `std::invalid_argument`，保留修改前的姿态。

```cpp
scene.environment_rotation_.SetFromAxisAngle({1, 2, -3}, 1.27f);
scene.background_rotation_.SetFromQuaternion({-4, -2, 1, 3});
scene.background_rotation_.Reorder(EulerOrder::ZYX);
```

旋转时复用同一份纹理和预滤图。照明改变会使 GI、SSR 和 TAA 在下一次绘制时重新累积，单独调整天空只重置 TAA。按需绘制的 View 需要请求重绘。Tracer 在提交时捕获场景，修改后重新调用 `Tracer::RenderAsync`。对比两条路径的操作见[环境旋转测试](benchmark/tests/three-scene-review.md#单独验证环境旋转)。

该模式在加载时逐面生成缩小层级，绘制时按一个屏幕像素覆盖的范围选择相邻两级。额外的天空图集最多约 73 MiB，`DETAILED_SKY` 仅保留最清晰的一级，最多约 49 MiB。普通 `AUTO` 模式省去独立天空图集。开启背景模糊、全景小于 1024×512 或设备纹理尺寸受限时，背景使用照明图集。

CPU 在导入时预滤立方体反射贴图。达到 2048×1024 的全景图默认从每面 512×512 的镜面级生成七级过滤，较小的全景图从 256×256 生成六级过滤，两者均以每面 8×8 的漫反射级收尾。锐利级别按 GGX 分布和采样立体角选择源 mip，粗糙级别对低分辨率源立方体积分。各级用相邻面的边缘纹素做滤波，并打包至三个后端可使用的纹理。高分辨率图集使用线性 RGBA16F。256×256 模式在线性辐射值超过 16 时使用 RGBA16F，其余使用 RGBM。常量环境只占一个纹素。`environment_intensity_` 和 `environment_rotation_` 控制强度和方向。 [Three.js r187 PMREM](https://github.com/mrdoob/three.js/blob/r187/src/extras/PMREMGenerator.js)

全景图转成立方体时，每个纹素取四个子像素样本以保留细小高亮的能量。官方各向异性灯和虹彩灯的最终像素结果见上面的 MSAA 验收。

导入的环境和 `CubeCamera` 的最终预滤结果使用同一种图集布局，将粗糙级别放在镜面级下方的两列。高分辨率图集的纹素数据约占 18.16 MiB。显存预算更紧时，用 `Environment::LoadHdr(path, Environment::Resolution::COMPACT)` 将镜面级限制为 256×256。高辐射环境在这个模式下使用约 4.58 MiB 的纹素数据，保留半浮点辐射范围。

用固定的 `royal_esplanade_2k.hdr.jpg` 或 `spruit_sunrise_2k.hdr.jpg` 比较镜面金属、粗糙金属和漫反射球。两个命令分别在 512×256 和 1920×960 测量 100 帧，计时包含相机更新、离屏渲染和等待 GPU 完成。原生另外记录图集大小、导入耗时、场景构建、设备编码和 GPU 时间。GPU 时间排除像素传输。指定 PPM 时，Three.js 脚本会对照 512×256 的居中截图，输出逐像素误差并检查画面阈值。测试可切换 `--backend=metal|gles|vulkan`，也可加 `--hdr-compact` 对照 256×256 图集。 [Royal Esplanade](https://github.com/mrdoob/three.js/blob/r187/examples/textures/equirectangular/royal_esplanade_2k.hdr.jpg) · [Spruit Sunrise](https://github.com/mrdoob/three.js/blob/r187/examples/textures/equirectangular/spruit_sunrise_2k.hdr.jpg)

原生基准还会单独采集完整帧 P95 对应的准备、录制、提交和等待时间。另一组测量每批连续提交 30 次 View 更新，结束时等待最终合成完成。先用批次总耗时除以更新次数，再报告各批次的中位数。该组测量不包含像素传输。

```sh
python3 benchmark/run-clean.py -m release -- /bin/sh -ec '
    xmake build render_tests
    xmake run render_tests --backend=metal --hdr-environment-atlas="$1" --output="$2"
' nerion /path/to/royal_esplanade_2k.hdr.jpg /tmp/metal-hdr.ppm

NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs /path/to/three-r187 \
    --hdr-environment-atlas /path/to/royal_esplanade_2k.hdr.jpg /tmp/metal-hdr.ppm
```

`renderer.SetOutputTransform({XOS::Nerion::ToneMapping::AGX, 1.0f, true})` 启用 AgX、默认曝光和 sRGB 输出。也可选择 `LINEAR`、`REINHARD`、`CINEON`、`ACES_FILMIC` 或 Khronos PBR `NEUTRAL`。选择 `NONE` 时跳过曲线和曝光，sRGB 传递函数独立开关。开启曲线后以 RGBA16F 合成整棵 View Tree，再转换到窗口或离屏输出。内置曲线共用一个输出 Pass。输出保持预乘 Alpha。 [Three.js r187 色调映射源码](https://github.com/mrdoob/three.js/blob/r187/src/renderers/shaders/ShaderChunk/tonemapping_pars_fragment.glsl.js)

### Toon 材质

`MeshToonMaterial` 把每盏直射灯的入射角映射到明暗色阶。直接创建材质即可使用默认两档色阶。绑定 `gradient_map_` 后，Shader 从贴图红通道取得亮度。希望色阶之间保留硬边时，可以设为最近邻采样。 [Three.js r187 色阶算法](https://github.com/mrdoob/three.js/blob/r187/src/renderers/shaders/ShaderChunk/gradientmap_pars_fragment.glsl.js)

```cpp
#include <nerion/scene/material/toon.h>

using namespace XOS::Nerion;
MeshToonMaterial material;
material.color_ = {0.68f, 0.39f, 0.21f, 1.0f};
material.gradient_map_ = Texture::Load("toon-ramp.png", TextureColorSpace::LINEAR, {
    .magnification_ = TextureSampling::Filter::NEAREST,
    .minification_ = TextureSampling::Filter::NEAREST
});
scene.Add(std::make_shared<Mesh>(Geometry::Sphere(0.65f), material));
```

材质支持平行光、点光、聚光灯和阴影，半球光、烘焙光照及 AO 沿用普通漫反射。用 `render_tests --toon --output=frame.ppm` 采集材质对照场景，再用 `three-reference.mjs /path/to/three-r187 --toon frame.ppm` 比较。macOS Apple M4 上，Metal、GLES/ANGLE 和 Vulkan/MoltenVK 与 r187 的 ANGLE Metal 参考最大单通道差为 2/255。SwiftShader 参考的平均 RGB 差为 0.0115/255，320×240 画面中有 22 个像素的差异超过 8/255。

### Inspect 实体预览材质

`Inspect` 是 `MeshInspectMaterial` 的简写，适合在编辑器里检查模型的轮廓、折面和高光。即使场景没有灯光和环境贴图，模型也能显示明暗。透视相机按片元位置计算观察方向，正交相机使用平行视线。

给整个场景临时切换实体预览时，保留网格原有的材质。设置了 `allow_override_ = false` 的材质继续按原样显示。

```cpp
#include <nerion/scene/material/inspect.h>

using namespace XOS::Nerion;

scene.SetOverrideMaterial(Inspect{});
const auto status = renderer.Render(scene, camera);
scene.ClearOverrideMaterial();
```

只想看一个模型时，可以在创建网格时传入材质，也可以调用已有网格的 `mesh->SetMaterial(solid)`。修改已发布的材质后，批量调用一次 `MarkNeedsUpdate()`。

```cpp
Inspect solid;
solid.flat_shaded_ = false;
solid.color_       = {0.72f, 0.30f, 0.08f, 1.0f};
solid.roughness_   = 0.18f;
solid.metalness_   = 0.85f;
auto mesh = scene.CreateChild<Mesh>(Geometry::Sphere(0.8f), solid);

auto& material = mesh->GetMaterial();
if (auto* settings = material.Inspect()) {
    settings->specular_highlights_ = false;
    material.MarkNeedsUpdate();
}
```

默认采用线性灰色 0.8、双面、平面着色、粗糙度 0.5、金属度 0，开启高光并关闭雾。将 `flat_shaded_` 设为 `false` 可以查看插值法线。关闭高光后，金属表面也会显示完整的漫反射颜色。支持基础色、法线、凹凸、置换和绿色通道的透明度贴图。网格辅助线、三维光标和轮廓分别由 `Coordinate`、`Cursor` 和 `Object3D::outline_` 控制。

Metal、GLES、Vulkan 和 D3D12 各自实现了 [Blender Workbench 的实体着色](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/workbench/shaders/workbench_world_light.bsl.hh)，采用跟随相机的 [Default 四灯参数](https://github.com/blender/blender/blob/v5.1.2/source/blender/blenkernel/intern/studiolight.cc#L797-L848)。着色在现有网格通道内完成，不占用场景灯光名额，也不需要额外的渲染目标。颜色输出仍受渲染器的显示变换和后处理控制。与 Blender Standard 对照时使用 `renderer.SetOutputTransform({.srgb_ = true, .linear_hdr_ = true})`。

运行 `xmake run nerion_inspect_tests metal` 可独立检查明暗、双面、贴图、透明度和材质更新。下列可选对照需要 Blender 和 OBJ 加载功能，分别检查透视、正交、平滑法线、彩色金属及关闭高光的画面。可将 `metal` 换成当前设备支持的 `gles`、`vulkan` 或 `d3d12`，使用动态 ANGLE 时可在最后传入库目录。

```sh
blender --background --factory-startup --python benchmark/tests/inspect-reference.py -- /tmp/nerion-inspect/blender
xmake build nerion_inspect_tests
xmake run nerion_inspect_tests metal /tmp/nerion-inspect/metal /tmp/nerion-inspect/blender
```

### Matcap 材质

`MeshMatcapMaterial` 用相机空间法线采样预烘焙的材质球，再乘以材质颜色和基础色贴图。它可以向其他物体投影。法线贴图、凹凸、顶点置换、绿色通道 Alpha 贴图和雾沿用普通网格管线。缺省的材质球是灰色渐变。 [Three.js r187 Matcap 材质](https://github.com/mrdoob/three.js/blob/r187/src/materials/MeshMatcapMaterial.js)

```cpp
#include <nerion/scene/material/matcap.h>

XOS::Nerion::MeshMatcapMaterial material;
material.matcap_ = XOS::Nerion::Texture::Load("steel.png");
material.color_ = {0.85f, 0.92f, 1.0f, 1.0f};
scene.Add(std::make_shared<XOS::Nerion::Mesh>(
    XOS::Nerion::Geometry::Sphere(0.65f), material));
```

用 `render_tests --matcap --output=frame.ppm` 采集透视场景，再用 `three-reference.mjs /path/to/three-r187 --matcap frame.ppm` 对照。两边都可换成 `--matcap-ortho` 验证正交相机。macOS Apple M4 上，Metal、GLES/ANGLE 和 Vulkan/MoltenVK 与 Three.js r187 的 ANGLE Metal 参考最大单通道差为 1/255。SwiftShader 参考的最大全帧平均 RGB 差为 0.0094/255。原生回归还检查灯光变化和裁剪阴影。

### 矩形面光源

`RectAreaLight` 沿局部负 Z 方向发光。宽度和高度以世界单位表示，节点层级控制位置与朝向。矩形面光为 PBR 材质提供漫反射、随粗糙度变化的镜面高光，以及独立的清漆高光。它与点光、聚光和方向光共用每个 View 的 64 个光源槽，积分表在 GPU 上复用。普通档沿用 Three.js 的 LTC 积分。高质量档在 GGX 斜率空间过滤粗糙度，复用环境光的积分系数补足多次散射，并用 AO 近似接触遮挡。开启场景阴影并设置 `light->cast_shadow_ = true` 后，矩形灯在共享图集中使用一块阴影贴图，透视投影覆盖正前方 120° 的范围。 [Three.js RectAreaLight](https://threejs.org/docs/pages/RectAreaLight.html) [LTC 算法与拟合表](https://github.com/selfshadow/ltc_code)

```cpp
#include <nerion/scene/light/rect-area.h>

auto window = std::make_shared<XOS::Nerion::RectAreaLight>(
    XOS::Nerion::Color{1.0f, 0.82f, 0.65f, 1.0f}, 3.0f, 2.5f, 1.1f);
window->position_.Set(1.0f, 2.0f, 3.0f);
window->LookAt(0.0f, 0.5f, 0.0f);
scene.Add(window);
```

构造函数的强度单位为 `cd/m²`。如需按流明配置，调用 `SetPower()`。设置了父节点时，`LookAt()` 接收父节点坐标系里的目标。Metal、GLES 和 Vulkan 使用同一份内置拟合表。

```sh
for backend in metal gles vulkan; do
    xmake run render_tests --backend="$backend" --rect-area-light --output="$reference_dir/rect-$backend.ppm"
done
NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs /path/to/three-r187 \
    --rect-area-light "$reference_dir"/rect-{metal,gles,vulkan}.ppm
```

Apple M4 上，四种材质样片在三个原生后端的 RGB 输出逐字节相同。对照 Three.js r187，Chrome ANGLE Metal 的平均通道差为 0.0005/255，SwiftShader 为 0.0041/255，两者的最大单通道差均为 1/255。原生回归另外验证背面、光源宽度、相机图层、父节点旋转、与点光混用及流明换算。

## Three.js 画面对照

### 官网示例巡检

验收目标覆盖范围内全部 588 个 Three.js r187 官方用例。每个用例需要 Three.js、Metal、GLES/ANGLE、Vulkan 和 D3D12 在一致的输入下完成像素对照，并在同一设备测量场景更新到 GPU 完成的 p50、p95。每个后端的两项完整帧耗时均须达到 Three.js 对应耗时的三分之一以内。缺少场景、差异图或同画质计时的用例列为待完成。

`benchmark/tests/three-examples-audit.mjs` 按官网清单启动 Chromium，用实际绘制、DOM 渲染与视口截图记录每个示例。可用 `--site` 指向固定版本的本地 Three.js 仓库，或用 `--manifest` 和 `--example-base` 指向官网。浏览器会使用合成摄像头和麦克风输入。示例记录包括加载、绘制和资源异常，Nerion 的图像偏差由各同场景夹具验证。 [Three.js r187 官方清单](https://github.com/mrdoob/three.js/blob/r187/examples/files.json)

```sh
NXR_PLAYWRIGHT_MODULE=/path/to/node_modules/playwright \
NXR_CHROMIUM=/path/to/Chrome \
node benchmark/tests/three-examples-audit.mjs --site "$THREE_R187" --output "$reference_dir" \
    --nerion-scope --strict
```

`--nerion-scope` 排除 XR 专属示例、纯视频和纯 Canvas2D。用作 3D 贴图或辅助面板的视频与 Canvas2D 仍在范围内。没有可用 GPU 环境的普通 3D 示例仍计入失败。`--strict` 要求保留项有渲染证据和截图，出现加载或渲染问题时返回非零退出码。可用 `--resume --retry-failed` 复跑失败项。

r187 官方清单共 621 项。本次排除 31 项 XR、1 项纯视频和 1 项纯 Canvas2D，其余 588 项继续验收。Chrome 158 的参考巡检有 583 项通过，另有 5 项仍待解决。逐例报告保存清单哈希、问题信息和排除原因。Nerion 的逐例通过状态还需要原生画面和性能证据。

```sh
node benchmark/tests/three-official-acceptance.mjs --site "$THREE_R187" \
    --render-tests "$RENDER_TESTS" --angle-dir "$ANGLE_DIR" \
    --browser-report "$reference_dir/examples.json" --output "$reference_dir/acceptance.json" \
    --images "$reference_dir/images"
```

默认验收 Metal、GLES 和 Vulkan。可用 `--backends` 指定本机实际支持的后端，例如在 Windows 使用 `--backends gles,vulkan,d3d12`。Chrome 参考在 Windows 默认请求 ANGLE D3D11，在 macOS 默认请求 ANGLE Metal。使用独立的 Windows 测试程序时，在上面的命令追加 `--pixels-only --d3d12-render-tests "$WINDOWS_RUNNER"`，默认收集四个后端的画面。独立程序需要能读取同一批输入并写入指定的输出路径。性能验收在各平台本机单独执行。

普通档逐项检查所选后端的画面，以及场景更新到 GPU 完成的 p50 和 p95。两个指标的耗时都要在同机 Chrome 运行 Three.js r187 WebGL 的三分之一以内。每个示例、每个后端单独达标。可用 `--minimum-speedup` 指定更高的门槛。像素对照验证场景和输出是否与原例一致。要证明画质提升，还需在同一相机、材质与曝光下与更高质量的参考图比较。测试会检查软件驱动回退，缺少原生用例、画面对照或性能证据会让验收失败。

使用 `--images` 会保存每个姿态的 Three.js 原图、各后端原图和各自放大 8 倍的绝对 RGB 差异图，以及一张标明后端和误差的并排预览。打开输出目录的 `index.md` 可逐项查看，未接入的场景也列在索引中。PNG 导出使用 Pillow，`NXR_TEST_PYTHON` 可指定已安装 Pillow 的解释器。JSON 中的 `pixelsByBackend` 保存各后端逐帧误差，单个像素以三个通道中最大的绝对差计算是否超过 8/255。

空间采样质量另行对照。原页在 1280×864、4× MSAA 下重放同一组相机与动画，在显示线性 RGB 中按 2×2 像素求平均，得到 640×432 参考。报告保存原页和每个后端在每个姿态的 RMS 误差。每一帧相对原页的误差降低超过 1%，且绝对差超过 `1e-6`，才计入空间质量提升。高分辨率采集独立于计时。该指标衡量空间采样，材质物理准确性与运动时的闪烁还需要各自的参考。

指定 `--pixels-only` 可专门复测官方画面。完整运行按 588 个范围内条目生成结果，缺少原生场景或任何后端像素超差都会使验收失败。`webgl_morphtargets_horse` 使用官网无 MSAA 的缓冲区和一秒 Morph 循环。`webgl_postprocessing_afterimage` 回放完整的历史帧序列。`webgl_loader_gltf_instancing` 用原始 Damaged Helmet 的外部纹理、摆放数据和 HDR 环境比较高光。

#### 四端逐帧对照与全量场景重放

固定姿态验收会检查完整用例约定的相机、帧序列和原始资源。诊断重放从官方页面另外提取一次场景提交，用同一份几何、材质、灯光、变换和相机数据定位后端差异。它可能缺少自定义着色器、后处理、环境、动画历史或其他视口。报告分开统计两种结果，重放成功不会补齐缺失的固定姿态验收。

准备好上文的浏览器和驱动环境，使用已安装 NumPy 和 Pillow 的 Python 3。用 Xmake 分别为本机和 Windows 构建 `render_tests` 与 `nerion_scene_replay`。下面的 `WINDOWS_RUNNER` 和 `WINDOWS_REPLAY` 分别指向两个 Windows 程序的启动命令，需能访问相同的文件，跨系统执行时由启动命令转换绝对路径。每次全量运行使用独立的输出目录。

```sh
report="$PWD/build/model-reference/nerion-r187"
work=$(mktemp -d)
node benchmark/tests/three-examples-audit.mjs --site "$THREE_R187" \
    --output "$report/browser" --nerion-scope --strict
node benchmark/tests/three-official-acceptance.mjs --site "$THREE_R187" \
    --browser-report "$report/browser/examples.json" --render-tests "$RENDER_TESTS" \
    --angle-dir "$ANGLE_DIR" --d3d12-render-tests "$WINDOWS_RUNNER" --pixels-only \
    --output "$report/strict.json" --images "$report/images/strict"
node benchmark/tests/three-examples-audit.mjs --site "$THREE_R187" --nerion-scope \
    --output "$report/scene-audit" --scene-output "$work/inputs"
python3 benchmark/tests/three-scene-batch.py --runner "$REPLAY" --windows "$WINDOWS_REPLAY" \
    --angle "$ANGLE_DIR" --scenes "$work/inputs" --report "$report/scene-audit/examples.json" \
    --work "$work/frames" --jobs 3
python3 benchmark/tests/three-scene-compare.py --output "$report" --work "$work/frames" --save
python3 benchmark/tests/three-scene-gallery.py --output "$report"
```

逐条执行。验收缺项和后端执行失败都会返回非零状态，仍会写出记录。确认相应的 JSON 已生成再继续汇总。打开 `index.html` 查看原页预览、无损参考、四端画面和六组端间误差。`matrix.json` 保存每个场景的输入哈希、重放限制和失败原因。原页 JPEG 只供定位，渲染器只读取场景数据。确认图片归档完整后可清理本次创建的临时工作目录。

六组比较均要求 RGB8 平均绝对误差不超过 0.35，任一通道绝对误差大于 8 的像素占比不超过 0.5%。空缺、尺寸不匹配及近纯色画面不计作一致。逐像素一致单独统计。给比较脚本加 `--strict` 后，全部 588 项都通过固定姿态参考验收和四端两两检查才返回成功。像素结果不代表帧耗时。

修改单个后端后，保留同一批场景输入和其他后端的帧。以复测 D3D12 为例，先保留改动前的矩阵，在重新编译后执行下列命令。使用 Wine 时将 `--d3d12-runtime windows` 改为 `--d3d12-runtime wine`。

```sh
cp "$report/matrix.json" "$report/before.json"
python3 benchmark/tests/three-scene-batch.py --backends d3d12 --windows "$WINDOWS_REPLAY" \
    --scenes "$work/inputs" --report "$report/scene-audit/examples.json" --work "$work/frames"
python3 benchmark/tests/three-scene-compare.py --output "$report" --work "$work/frames" \
    --baseline "$report/before.json" --save --d3d12-runtime windows
python3 benchmark/tests/three-scene-gallery.py --output "$report"
```

比较脚本会核对四端和基线的输入哈希及阈值。诊断重放丢帧、由有效画面变为近纯色、原先达标的端间组合超差或丢失原有的参考匹配时，脚本会保存结果并返回失败。页面可筛选新增达标与回退项。固定姿态结果取自 `strict.json`，变更渲染代码后也应重新执行上面的 `three-official-acceptance.mjs`。

以下 Morph 场景可用 `--pixels-only --example 示例名` 单独复现。脚本校验 r187 原页、模型和贴图的 SHA-256，在 640×432 下比较第 1、44、98 帧。交互滑块由固定时间线驱动，浏览器与原生端取同一组值。

| 示例名 | 覆盖的功能 |
| --- | --- |
| `webgl_morphtargets` | 在细分立方体上混合球化与扭转两个绝对目标，检查 Phong 平面法线 |
| `webgl_morphtargets_sphere` | glTF 网格与点精灵共用权重，检查旋转、深度遮挡和贴图 Alpha 裁剪 |
| `webgl_animation_skinning_morph` | RobotExpressive 播放 Walking 并改变 Surprised 表情，检查同一骨架下不同手部网格的顶点权重 |
| `webgl_morphtargets_face` | 使用官网压缩版 Face Cap 的第一个动画片段、52 个表情通道、室内环境光和 ACES 映射 |

用 `--pixels-only --example webgl_camera_array` 对照 6×6 个视口、旋转圆柱和投影。用 `--pixels-only --example webgl_helpers` 对照 LeePerrySmith 模型、网格、包围盒、线框、法线和切线。两个示例沿用原网页的单采样画布，采集第 1、44、98 帧。独立回归命令 `render_tests --backend=metal --scene-helpers --output=helpers.ppm` 还检查双目焦平面、左右图层、辅助节点释放和镜像 UV。

`webgl_animation_multiple` 对照官网默认的独立骨骼模式。三个 Soldier 实例共享网格数据，保持各自的姿态和默认的待机、奔跑、行走动画。逐帧比较角色、地面阴影和雾，单项测试可用 `--example webgl_animation_multiple`。

`webgl_loader_obj` 加载官网原始的 male02 OBJ、MTL 和 JPEG，保留镜头跟随的点光、环境光、4× MSAA 和 Phong 材质。用 `--example webgl_loader_obj` 可独立执行同画面的三个原生后端对照和性能测量。

`webgl_loader_gltf_avif` 直接加载官方 Forest House 的 Draco 几何与 AVIF 纹理。原生和浏览器使用原页的 sRGB 背景、4× MSAA 与相同的环绕输入，比较树叶透明覆盖和建筑纹理。普通模式对不透明背景上的独立场景使用 `OutputTransform::DisplaySrgb()` 时，无色调映射的基础透明三角形先编码直通 RGB，再按片元 Alpha 混合，匹配 WebGL 画布。可用 `--example webgl_loader_gltf_avif` 单独运行。

可附加 `--example webgl_instancing_performance` 单独复测这一项。选定用例仍执行三个后端的像素对照与三轮交错计时，报告会标明单项范围。全量验收使用相同命令并省略 `--example`。

`webgl_instancing_performance` 使用官网的 Suzanne 几何、法线材质和默认的 1,000 个实例。两侧以相同种子生成位置、旋转和缩放，在 640×432、4× MSAA 下按原例的转速环绕。`render_tests --official-instancing-performance=SUZANNE_JSON --output=FILE.ppm` 采集第 1、44、98 帧。去掉 `--output` 测 100 帧从相机更新到 GPU 完成的耗时。 [Three.js r187 实例化性能原例](https://github.com/mrdoob/three.js/blob/r187/examples/webgl_instancing_performance.html)

`webgl_geometry_cube` 使用官网原页的 GIF、相机、材质和 `animate()` 逐像素对照第 1、44、98 帧。以 640×432 和 4× MSAA 运行，Metal、GLES 和 Vulkan 的整图平均 RGB 误差最高为 `0.0108/255`。Nerion 的 GIF 纹理解码读取首帧。

```sh
for backend in metal gles vulkan; do
    xmake run render_tests --backend="$backend" \
        --official-cube="$THREE_R187/examples/textures/crate.gif" --output="$reference_dir/cube-$backend.ppm"
done
NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs "$THREE_R187" \
    --official-cube "$reference_dir"/cube-{metal,gles,vulkan}.ppm
```

原生去掉 `--output` 可测 100 个连续姿势的更新到 GPU 完成延迟。浏览器以 `--official-cube-bench` 测同一序列。Apple M4 三轮交错测量的 p50 / p95 中位数为 Chrome ANGLE Metal `0.705 / 0.965 ms`、Nerion Metal `0.286 / 0.356 ms`、GLES/ANGLE Desktop OpenGL `0.389 / 1.070 ms`、Vulkan/MoltenVK `0.347 / 0.562 ms`。截图读回和实际窗口呈现吞吐单独计量。

完整帧采样结束后，原生官网示例再重放同一动画序列，分别输出场景更新与计划、资源准备、命令编码、队列提交、完成等待的 p50 和 p95。如果驱动提供完整的 GPU 时间戳，也会单独输出 GPU 渲染耗时。完成等待包含驱动和线程调度耗时。各阶段独立取百分位，不能直接相加得到完整帧百分位。

验收 JSON 的 `frameBudgetMs` 记录每个场景达到 3 倍门槛所允许的完整帧耗时。`phasesByBackend` 记录三轮测量中各阶段的百分位中位数，任一轮缺少该阶段的有效时间时填 `null`。`timings` 保留逐轮耗时和预热后的前向管线创建次数，可用来检查 GPU 热点、驱动等待和 PSO 缓存行为。

`webgl_lights_rectarealight` 对照原始官网页的三盏旋转矩形灯、粗糙度棋盘格和 `Geometry::TorusKnot(1.5f, 0.5f, 200, 16)`。原生程序和浏览器对照脚本均使用 `--official-rect-area` 采集画面。启用 sRGB 预编码后，三个后端的整图平均 RGB 误差最高从 `0.1928/255` 降至 `0.0710/255`。单个姿势中超过 `8/255` 的像素比例最高从 `0.9393%` 降至 `0.4000%`，三后端均通过画面对照。更新到 GPU 完成的 p50 / p95 中位数为 Chrome `1.310 / 2.030 ms`、Nerion Metal `0.484 / 1.069 ms`、GLES `0.767 / 1.399 ms`、Vulkan `0.512 / 1.120 ms`。 [Three.js r187 矩形灯原例](https://github.com/mrdoob/three.js/blob/r187/examples/webgl_lights_rectarealight.html)

`webgl_instancing_dynamic` 在 640×432、4× MSAA 下每帧更新 10,000 个实例。参考执行官网的动画代码，原生使用同一随机序列、相机轨迹和贴图。前 100 个固定时间步覆盖实例运动与初始颜色，官网的换色动画在此区间之后开始。使用 `InstancedMesh::SetTranslations(positions)` 批量移动实例时，剔除树只更新平移边界，已分配的实例记录可复用法线矩阵。批量平移和完整矩阵更新在三后端均产生逐字节相同的捕获图。三个姿势与 Three.js 的平均 RGB 误差最高为 `0.2878/255`，单帧超过 `8/255` 的像素占比最高为 `0.0358%`。 [Three.js r187 动态实例原例](https://github.com/mrdoob/three.js/blob/r187/examples/webgl_instancing_dynamic.html)

使用 `Render(scene, camera)` 或 `RenderToImage(scene, camera, size)` 渲染独立场景时，`ToneMapping::NEUTRAL` 搭配 `srgb_` 和 `srgb_before_resolve_`，会在兼容的不透明 MSAA 绘制中先转换材质颜色，再做硬件 resolve。纯色背景只做 sRGB 转换。Metal 和支持可编程采样位置的 Vulkan 使用与 ANGLE 画布方向对齐的四样本位置。透射、透明混合和后处理仍使用线性 View 合成路径。

独立场景可直接输出单样本绘制或 MSAA resolve 的结果，无需再绘制全屏复制。Metal 可直接写入 drawable，Vulkan 用原有的交换链传输呈现结果，GLES 离屏使用场景目标，向 EGL 窗口呈现时由后端执行兼容复制。

```sh
for backend in metal gles vulkan; do
    xmake run render_tests --backend="$backend" \
        --official-instancing-dynamic="$THREE_R187/examples/textures/edge3.jpg" \
        --output="$reference_dir/dynamic-$backend.ppm"
done
NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs "$THREE_R187" \
    --official-instancing-dynamic "$reference_dir"/dynamic-{metal,gles,vulkan}.ppm
```

去掉原生程序的 `--output` 可测完整帧。加上 `--official-instancing-matrices` 可测相同输出下完整矩阵替换的耗时，加上 `--official-instancing-linear` 可对照线性 HDR View。浏览器使用 `--official-instancing-dynamic-bench`。

与完整矩阵更新相比，批量平移使场景更新和计划的 p50 降低 23%–27%。只计写入 10,000 个实例的 CPU p50 约从 `0.068 ms` 降至 `0.012–0.013 ms`。

透明排序之外的实例可以复用相同的世界空间和裁剪空间基向量，逐个计算自己的平移列。与逐实例执行完整 GLM 矩阵乘法的对照版本相比，画面逐字节一致，CPU 场景更新和计划 p50 降低 2.4%–5.4%。Apple M4 上三轮交错测量的整帧 p50 / p95 中位数为 Chrome ANGLE Metal `2.345 / 2.400 ms`、Metal `1.103 / 1.379 ms`、GLES / ANGLE Desktop OpenGL `1.020 / 1.207 ms`、Vulkan / MoltenVK `1.045 / 1.508 ms`。整帧最快为同机 Chrome 的 2.30×。

`webgl_instancing_morph` 使用官网的 `Horse.glb`，1,024 个实例分别更新自己的 15 个 Morph 权重。对照固定随机种子和每秒 60 步的动画输入，使用 640×432、4× MSAA 和 sRGB 输出。`SunLight` 保留官网的两级级联阴影。每个 View 单独拟合两级投影，稳定到阴影图的 texel 网格，并在交界处混合。 [Three.js r187 马群原例](https://github.com/mrdoob/three.js/blob/r187/examples/webgl_instancing_morph.html)

原生使用 `--official-instancing-morph="$THREE_R187/examples/models/gltf/Horse.glb"`，浏览器使用 `--official-instancing-morph` 采集或 `--official-instancing-morph-bench` 测时。独立诊断时，给原生加 `--official-morph-no-shadows`，并为浏览器设置 `NXR_REFERENCE_MORPH_NO_SHADOWS=1`。原生可用 `--official-morph-mixer` 对照逐实例调用动画混合器的路径，或用 `--official-morph-view` 对照保留型 View。性能数字只计场景更新到 GPU 完成的延迟。

双方关闭阴影后，三个后端的整图平均 RGB 误差最高为 `0.0031/255`，逐实例动画混合、直接采样和保留型 View 的原生捕获图逐字节一致。Apple M4 三轮交错测量的 p50 / p95 中位数为 Chrome ANGLE Metal `2.130 / 2.600 ms`、Metal `2.041 / 3.747 ms`、GLES / ANGLE Desktop OpenGL `1.824 / 1.880 ms`、Vulkan / MoltenVK `2.232 / 2.307 ms`。GLES 的 p50 为同机 Chrome 的 1.17×。这些数字只适用于关闭阴影的诊断。

使用 `scene.CreateChild<SunLight>()` 创建太阳光，用 `position_` 指定从世界原点指向光源的方向。将 `cast_shadow_` 和 `scene.shadows_enabled_` 设为 `true` 后启用级联阴影。`sun->shadow_.far_plane_` 控制接收阴影的最远视距，`scene.shadow_map_size_` 控制每级的分辨率。实例可从相机队列和各级阴影队列独立剔除。`--official-morph-no-camera-culling` 可对照关闭马群的视锥剔除。

带两级阴影的官网原场景在三个后端均通过像素对照。单帧平均 RGB 误差最高为 `0.0117/255`，超过 `8/255` 的像素比例最高为 `0.0568%`。开启和关闭马群剔除的原生捕获逐字节一致。

三个后端现在按阴影图块批量提交兼容的不透明投影实例。每批使用光源空间变换和位置 Morph 权重，已有的蒙皮、位移和裁剪材质仍按各自的投影轮廓绘制。Apple M4 三轮交错测量的整帧 p50 / p95 中位数为 Chrome ANGLE Metal `4.895 / 5.575 ms`、Metal `3.257 / 4.464 ms`、GLES / ANGLE Desktop OpenGL `2.962 / 3.060 ms`、Vulkan / MoltenVK `3.949 / 4.349 ms`。对比同机逐实例提交的版本，三个原生后端的 p50 降低约 28%–43%，三个抽样帧的原生捕获逐字节一致。

GLES 对大量独立投影姿态一次上传 Morph 权重，在各次阴影绘制中绑定相应的只读 uniform buffer 范围。在早期单级阴影诊断中，相机剔除开启时，GLES / ANGLE Desktop OpenGL 的原生整帧 p50 从 `79.512 ms` 降至 `3.733 ms`，修改前后捕获图逐字节一致。

### 模型和 View 生命周期回归

`render_tests --asset-lifetimes` 反复加载 FBX、OBJ、GLB 和 glTF，间隔送入损坏的导入输入。在 GPU 提交后立即移除上层 View，读回下层 View 验证保留内容一致，并检查导入场景、几何和纹理的所有权在完成后释放。这个回归包含 48 次成功导入和 12 次失败导入。可用 sanitizer 构建执行相同路径，再配合 Metal API 或 Vulkan 对象生命周期验证。

```sh
xmake run render_tests --backend=metal --asset-lifetimes
xmake run render_tests --backend=gles --angle-dir="$ANGLE_DIR" --asset-lifetimes
xmake run render_tests --backend=vulkan --asset-lifetimes
```

使用 `render_tests --backend=vulkan --hdr-output --output=/tmp/NXR-Vulkan-HDR.ppm` 导出 HDR 对照。同一选项可用于 Metal 和 GLES。`node benchmark/tests/three-reference.mjs /path/to/three-r187 --hdr-output /tmp/NXR-Vulkan-HDR.ppm` 使用 Three.js r187 的 HalfFloat 目标、原生 `OutputPass` 和 FXAA 对比像素。

用 `SetCustomToneMapping` 安装应用曲线，再将输出模式设为 `ToneMapping::CUSTOM`。曲线和 `ShaderPass` 共用同一套原生着色器、纹理和参数绑定。着色器从场景线性预乘 RGBA 取样，解除 RGB 预乘后把颜色映射到线性显示范围 `[0, 1]`，再用原 Alpha 预乘。曝光来自 `nxrParams[7].w`，其余应用参数可照常使用。输出阶段在曲线处理后执行选定的 sRGB 编码。调用 `SetCustomToneMapping({})` 恢复恒等曲线。

```cpp
XOS::Nerion::ShaderOptions curve;
curve.program_ = program;  // 以 FullscreenShader 提供当前后端的原生片段
curve.uniforms_[0][0] = 0.75f;
renderer.SetCustomToneMapping(curve);
renderer.SetOutputTransform({XOS::Nerion::ToneMapping::CUSTOM, 1.0f, true});
```

使用 `render_tests --backend=metal --tone-mapping --output=/tmp/NXR-Curves.ppm` 导出内置曲线和自定义曲线的色阶图。`node benchmark/tests/three-reference.mjs /path/to/three-r187 --tone-mapping /tmp/NXR-Curves.ppm` 使用相同的半浮点 HDR 色阶，对照 r187 `OutputPass` 的 sRGB 和线性输出。可在同一命令追加 GLES 和 Vulkan 的 PPM。 [Three.js r187 OutputPass](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/postprocessing/OutputPass.js)

在 macOS Apple M4 上，三个 Nerion 后端的内置曲线与 Chromium 的 ANGLE Metal、SwiftShader 参考逐字节相同。自定义曲线在线性输出时也逐字节相同，sRGB 输出的最大单通道差为 `1/255`。

画面参考固定为 [Three.js r187 WebGLRenderer](https://github.com/mrdoob/three.js/releases/tag/r187)。基准使用 320×240 线性 RGBA8 目标，涵盖变换、深度遮挡、线性和 sRGB 纹理，以及标准 PBR 和 Phong 的受光画面。脚本检查平均 RGB 字节误差及最大通道误差超过 8/255 的像素占比，有光照场景还逐个检查材质与贴图区块。

```sh
reference_dir=$(mktemp -d)
npm install --prefix "$reference_dir" three@0.187.0 playwright
npx --prefix "$reference_dir" playwright install chromium
export NXR_PLAYWRIGHT_MODULE="$reference_dir/node_modules/playwright"

xmake run render_tests --three-reference --output="$reference_dir/metal-linear.ppm"
xmake run render_tests --three-reference-srgb --output="$reference_dir/metal-srgb.ppm"
xmake run render_tests --three-reference-lit --output="$reference_dir/metal-lit.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" "$reference_dir/metal-linear.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" --srgb "$reference_dir/metal-srgb.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" --lit "$reference_dir/metal-lit.ppm"
```

ANGLE 采集在同一命令加上 `--backend=gles --angle-dir=/path/to/angle/lib`。Vulkan 可用 `--backend=vulkan` 采集 `--three-reference`、`--three-reference-srgb` 和 `--three-reference-lit`。同组的三后端 PPM 路径可以一起传给对照脚本。已有 Chromium 时可以用 `NXR_CHROMIUM` 指定可执行文件。

### Lambert 画面对照

`MeshLambertMaterial` 可直接传给 `Mesh`。它计算漫反射直接光、阴影、环境底光和烘焙光照，也支持平面着色、法线、凹凸、置换、自发光、AO 和独立的绿色通道 Alpha 贴图。`ao_map_` 只影响间接光，`alpha_map_` 的裁剪轮廓会同时用于颜色和阴影。FBX 加载器保留文件声明的 Lambert 材质。[Three.js r187 Lambert 光照](https://raw.githubusercontent.com/mrdoob/three.js/r187/src/renderers/shaders/ShaderChunk/lights_lambert_pars_fragment.glsl.js)

```cpp
XOS::Nerion::MeshLambertMaterial material;
material.color_ = {0.5f, 0.3f, 0.15f, 1};
material.light_map_ = XOS::Nerion::Texture::Load("baked-light.png");
scene.Add(std::make_shared<XOS::Nerion::Mesh>(geometry, material));
```

```sh
xmake run render_tests --backend=metal --three-reference-lambert --output="$reference_dir/metal-lambert.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --lambert "$reference_dir/metal-lambert.ppm"
```

把 GLES 和 Vulkan 的帧传给同一个命令可同时核对三后端。Apple M4 上，三套后端与原版 Three.js r187 的 ANGLE Metal 对照最大通道差为 `1/255`。SwiftShader 参考的整帧平均 RGB 差为 `0.0106/255`，超过 `8/255` 的像素占 `0.0221%`。真实 `ball_anims_asc_2018.fbx` 的 Lambert 网格在三后端输出逐字节一致。

原有 PBR 和 Phong 的 `--lit` 对照也覆盖带负缩放的网格。Vulkan 的管线按模型变换选择正面绕序，片元着色沿用管线传入的正反面。三后端与原版 ANGLE Metal 参考均无像素超过 `8/255`。

### Lambert 和 Phong 的环境光

Lambert 和 Phong 都可通过 `env_map_` 使用立方贴图。用 `env_map_mode_` 选择反射或折射，用 `combine_` 选择相乘、插值或相加。`env_map_rotation_` 使用 XYZ 欧拉角和弧度，`reflectivity_` 控制混合权重，`specular_map_` 的红色通道可以逐像素调整权重。未设置材质立方贴图时，材质从 `Scene::environment_` 获得漫反射环境光。显式贴图即使权重为零也会覆盖该场景环境光。[Three.js r187 环境贴图混合](https://raw.githubusercontent.com/mrdoob/three.js/r187/src/renderers/shaders/ShaderChunk/envmap_fragment.glsl.js) · [环境贴图选择](https://raw.githubusercontent.com/mrdoob/three.js/r187/src/renderers/webgl/WebGLPrograms.js)

```cpp
XOS::Nerion::MeshPhongMaterial material;
material.env_map_ = cube;  // CubeTexture::Load() or CubeTexture::FromFaces().
material.combine_ = XOS::Nerion::MeshEnvironmentParameters::Combine::MIX;
material.reflectivity_ = 0.4f;
scene.Add(std::make_shared<XOS::Nerion::Mesh>(geometry, material));
```

```sh
xmake run render_tests --backend=metal --three-reference-classic-environment \
    --output="$reference_dir/metal-classic.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --classic-environment "$reference_dir/metal-classic.ppm"
```

Apple M4 上，Metal、GLES（ANGLE）和 Vulkan 的六组对照画面逐字节一致。与 Three.js r187 的 ANGLE Metal 参考相比，三种立方贴图混合的区域逐字节一致，整帧最大通道差为 `1/255`。与 SwiftShader 参考相比，整帧平均 RGB 差为 `0.0129/255`，超过 `8/255` 的像素占 `0.0208%`。

### Basic 材质的环境反射与折射

`MeshBasicMaterial` 可以用上传的立方贴图或 `CubeCamera` 捕获结果。设置 `unlit_.environment_` 的反射／折射模式、旋转、混合方式与强度。可用 `unlit_.specular_map_` 的红通道调节混合强度。三个后端在顶点上计算环境方向，再用透视校正插值采样立方贴图。 [Three.js r187 基础材质着色器](https://github.com/mrdoob/three.js/blob/r187/src/renderers/shaders/ShaderLib/meshbasic.glsl.js)

```cpp
XOS::Nerion::MeshBasicMaterial material;
material.unlit_.environment_.env_map_ = cube;
material.unlit_.environment_.combine_ = XOS::Nerion::MeshEnvironmentParameters::Combine::MIX;
material.unlit_.environment_.reflectivity_ = 0.6f;
```

用 `render_tests --three-reference-basic-environment --output=basic.ppm` 采集，再用 `three-reference.mjs /path/to/three-r187 --basic-environment basic.ppm` 对照。场景覆盖三种混合、旋转、sRGB 贴图、背面折射、双面透明和零强度。Apple M4 的三个原生后端与 Chrome ANGLE Metal 的最大通道差均为 `1/255`。

### 实时立方体反射

`CubeCamera::Update(renderer, scene)` 在同一设备上捕获六个方向，复用一张面缓冲，在六面提交成功后一起发布。Lambert 和 Phong 材质可以长期持有 `GetTexture()` 返回的句柄。采集时可用相机图层跳过反射物体。采集场景里的反射材质读取上一次发布的贴图，因此可以安全地更新同一目标。选用 `CubeRenderTarget(size, true)` 保留 HDR 辐射值。 [Three.js r187 CubeCamera](https://github.com/mrdoob/three.js/blob/r187/src/cameras/CubeCamera.js)

```cpp
#include <nerion/scene/camera/cube.h>
#include <nerion/scene/material/phong.h>

using namespace XOS::Nerion;
auto target = std::make_shared<CubeRenderTarget>(128);
auto probe = std::make_shared<CubeCamera>(0.1f, 50.0f, target);
probe->position_.Set(0, 1, 0);
captureScene.Add(probe);

MeshPhongMaterial chrome;
chrome.env_map_ = target->GetTexture();
chrome.combine_ = MeshEnvironmentParameters::Combine::MIX;
probe->Update(renderer, captureScene);
// Use chrome on meshes in the display scene.
```

在输入场景或探针移动时更新。以下测试核对六个面和偏轴方向的初始帧与更新帧，也检查 HDR 保留和失败回退。对每个设备按初始帧、更新帧的顺序传入 PPM。

```sh
xmake run render_tests --backend=metal --cube-camera --output="$reference_dir/cube-initial.ppm"
xmake run render_tests --backend=metal --cube-camera-updated --output="$reference_dir/cube-updated.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --cube-camera "$reference_dir/cube-initial.ppm" "$reference_dir/cube-updated.ppm"
```

### 实时 PBR 环境光

在首次捕获前调用 `GetEnvironment()`，把同一个探针连接到任意使用它的场景。六个方向合成后，GPU 使用可复用的源金字塔和滤波图集生成六层线性辐射值。金属反射、清漆和间接漫反射共用图集。完成一次更新后，原始贴图和滤波结果一起发布。使用 `CubeRenderTarget(size, true)` 可保留高于 1 的线性亮度。

```cpp
#include <nerion/scene/camera/cube.h>

using namespace XOS::Nerion;
auto target = std::make_shared<CubeRenderTarget>(64, true);
auto probe = std::make_shared<CubeCamera>(0.1f, 50.0f, target);
displayScene.environment_ = target->GetEnvironment();
probe->Update(renderer, captureScene);
```

对照场景包含六种粗糙度的金属与清漆。两张图使用同一台相机，第二次更新改变场景颜色以验证环境光刷新。
用 `render_tests --backend=metal --cube-environment-large` 可对每面 256×256 的探针运行同样的材质、更新和 HDR 辐射检查。

```sh
xmake run render_tests --backend=metal --cube-environment --output="$reference_dir/pbr-initial.ppm"
xmake run render_tests --backend=metal --cube-environment-updated --output="$reference_dir/pbr-updated.ppm"
NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --cube-environment "$reference_dir/pbr-initial.ppm" "$reference_dir/pbr-updated.ppm"
```

性能测试使用 32 像素立方体面和 384×128 输出，预热 6 帧后测量 24 帧。每帧修改探针中的颜色，计时覆盖六面采集、预滤波、最终绘制和同步读回。Three.js r187 的自动 PMREM 将此尺寸的输入滤波为至少 256 像素的面。 [Three.js r187 PMREMGenerator](https://github.com/mrdoob/three.js/blob/r187/src/extras/PMREMGenerator.js)

```sh
xmake run render_tests --backend=metal --cube-environment-bench
NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs \
    "$reference_dir/node_modules/three" --cube-environment-bench
```

Apple M4 上，两个状态的三后端输出逐字节一致。与 Chrome 的 Three.js r187 参考相比，平均 RGB 差分别是 `0.2543/255` 和 `0.2374/255`，最大单通道差为 `4/255`。按重复运行的 p50 中位数计算，Metal 为 1.72 ms，GLES（ANGLE Metal）为 1.84 ms，Vulkan（MoltenVK）为 2.27 ms，Three.js（ANGLE Metal）为 10.85 ms。加速比分别为 6.31×、5.89×、4.78×，适用于该实时探针场景与测试设置。

### 室内局部反射

室内环境贴图可以用轴对齐的世界坐标包围盒做视差校正。金属和清漆的反射射线先从接收面找到与盒子的交点，再从探针采集点指向这个交点取样。SSR 与材质使用同一反射基线。整个过程复用已有的环境图集和 SSR 附件。

```cpp
using namespace XOS::Nerion;
displayScene.environment_ = target->GetEnvironment();
displayScene.SetEnvironmentBox(EnvironmentBox{
    .minimum_ = {-3, 0, -4},
    .maximum_ = {3, 3, 4},
    .capture_position_ = {0, 1.5f, 0},
});
probe->position_ = {0, 1.5f, 0};
probe->Update(renderer, captureScene);
```

盒子应贴合探针中墙面的位置，采集点必须在盒内。移动探针后重新采集，并同步设置新的采集点。盒外的接收面继续使用按方向采样的环境反射。漫反射 IBL 沿用原有的法线方向积分。传入 `std::nullopt` 可关闭局部投影。

回归用例把两个彩色面放在相机后方，在两个相机位置比较远处采样和局部投影。测试同时检查金属、清漆、平移后固定世界点的颜色、SSR 未命中、参数回退和关闭后恢复原图。

```sh
xmake run render_tests --backend=metal --environment-box --output="$reference_dir/environment-box.ppm"
```

在 Apple M4 上，Metal、ANGLE GLES 与 Vulkan/MoltenVK 输出的 384×256 线性 RGB 图集逐字节一致。三个后端也通过了启用 Ganesh 的 View Tree、HDR、Alpha 和图层复用回归。

### 点光和聚光的距离衰减

`PointLight` 和 `SpotLight` 的 `decay_` 控制距离衰减指数。默认值 2 使用平方反比，值 0 保持距离项恒定。有截止距离的灯仍会在截止处平滑降为零，聚光仍按半影范围衰减。`Power()` 和 `SetPower()` 用流明读取和设置灯的发光功率。glTF 的点光和聚光沿用规范要求的平方反比。[Three.js r187 衰减公式](https://raw.githubusercontent.com/mrdoob/three.js/r187/src/renderers/shaders/ShaderChunk/lights_pars_begin.glsl.js)

```cpp
using namespace XOS::Nerion;
auto point = std::make_shared<PointLight>(Color{1, 0.72f, 0.56f, 1}, 2.0f, 8.0f);
point->decay_ = 1.35f;
point->position_.Set(2, 3, 4);
scene.Add(point);

auto spot = std::make_shared<SpotLight>();
spot->SetPower(120.0f);
spot->angle_ = 0.6f;
spot->penumbra_ = 0.55f;
scene.Add(spot);
```

```sh
xmake run render_tests --backend=metal --three-reference-punctual-decay \
    --output="$reference_dir/metal-punctual-decay.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --punctual-decay "$reference_dir/metal-punctual-decay.ppm"
```

三个后端共用方向、距离、截止范围和锥角的计算。八个对照场景分别覆盖零衰减、非整数指数、平方反比、陡降、硬锥边和软半影。

Apple M4 上，Metal、GLES（ANGLE）和 Vulkan 的八组场景与 Three.js r187 的 ANGLE Metal 参考逐字节一致。与 SwiftShader 参考相比，最大通道差为 `1/255`。

### 半球光和 Phong 烘焙光照

将 `HemisphereLight` 添加到场景即可配置天空色、地面色和强度。它根据灯光的世界位置方向与材质法线的夹角计算间接漫反射。每个 SceneView 按相机图层收集半球光，再把它们合并为一组着色系数，片元端的成本与半球光数量无关。[Three.js r187 HemisphereLight](https://raw.githubusercontent.com/mrdoob/three.js/r187/src/lights/HemisphereLight.js)

```cpp
#include <nerion/scene/light/hemisphere.h>

using namespace XOS::Nerion;
scene.Add(std::make_shared<HemisphereLight>(
    Color{0.26f, 0.58f, 0.98f, 1}, Color{0.82f, 0.20f, 0.09f, 1}, 1.8f));

MeshPhongMaterial material;
material.light_map_ = Texture::WithCoordinates(bakedTexture, TextureCoordinates{1});
material.ao_map_ = Texture::WithCoordinates(occlusionTexture, TextureCoordinates{2});
material.ao_map_intensity_ = 0.8f;
scene.Add(std::make_shared<Mesh>(geometry, material));
```

Phong 可用 `light_map_intensity_` 调整烘焙照度，用 `ao_map_intensity_` 控制 AO 红色通道对间接光的影响。两张贴图可同时与法线、高光、Alpha 和环境贴图使用。要按三角面着色可设置 `flat_shaded_`。[Three.js r187 Phong 着色器](https://raw.githubusercontent.com/mrdoob/three.js/r187/src/renderers/shaders/ShaderLib/meshphong.glsl.js)

```sh
xmake run render_tests --backend=metal --three-reference-hemisphere \
    --output="$reference_dir/metal-hemisphere.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --hemisphere "$reference_dir/metal-hemisphere.ppm"
```

Apple M4 上的六组用例与 Three.js r187 ANGLE Metal 参考的整帧平均 RGB 差为 Metal `0.0104/255`、GLES 和 Vulkan `0.0002/255`。三套后端在该参考下均无像素超过 `8/255`。SwiftShader 参考的最大整帧平均 RGB 差为 `0.0332/255`。

### 球谐光照探针

`LightProbe` 可从立方贴图烘焙，也可接收应用提供的 9 个线性 RGB 球谐系数。探针提供世界空间的漫反射环境光，并与场景环境、半球光及材质烘焙贴图叠加。探针按相机图层参与每个 View 的照明。系数在提交时合并，着色只需评估一组系数。[Three.js r187 LightProbe](https://raw.githubusercontent.com/mrdoob/three.js/r187/src/lights/LightProbe.js) · [立方贴图投影](https://raw.githubusercontent.com/mrdoob/three.js/r187/examples/jsm/lights/LightProbeGenerator.js)

```cpp
#include <nerion/scene/cube-texture.h>
#include <nerion/scene/light/probe.h>

using namespace XOS::Nerion;
const auto cube = CubeTexture::Load(paths);  // +X, -X, +Y, -Y, +Z, -Z
scene.Add(LightProbe::FromCubeTexture(*cube, 0.8f));

// An app can also pass its own SphericalHarmonics3 to std::make_shared<LightProbe>().
```

```sh
xmake run render_tests --backend=metal --three-reference-light-probe \
    --output="$reference_dir/metal-probe.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --light-probe "$reference_dir/metal-probe.ppm"
```

Apple M4 上，三个后端对六组材质的输出逐字节一致。对照原版 Three.js r187 的 ANGLE Metal 参考，整帧平均 RGB 差为 `0.0001/255`，最大通道差为 `1/255`。SwiftShader 参考的整帧平均 RGB 差为 `0.0080/255`。

### 场景雾效

在 `scene.fog_` 设置 `Fog` 或 `FogExp2`。距离雾在指定的近、远深度之间平滑过渡。指数平方雾用 `density_` 控制衰减。两种模式都使用相机空间深度，支持透视和正交相机。网格、线和点云的材质可用 `fog_ = false` 单独关闭雾效。[Three.js r187 雾效公式](https://raw.githubusercontent.com/mrdoob/three.js/r187/src/renderers/shaders/ShaderChunk/fog_fragment.glsl.js)

```cpp
using namespace XOS::Nerion;
scene.fog_ = Fog{{0.21f, 0.37f, 0.58f, 1}, 1.4f, 7.4f};
mesh->material_.fog_ = false;

// Or use exponential-squared attenuation.
scene.fog_ = FogExp2{{0.21f, 0.37f, 0.58f, 1}, 0.225f};
```

雾色在线性 View 中与各片元颜色混合，保留片元自己的透明度。View 后处理与合成后仍按现有流程应用输出色彩变换。常规回归包含透明线条、透明背景和保留 View 中切换雾效的检查。

```sh
xmake run render_tests --backend=metal --three-reference-fog-linear \
    --output="$reference_dir/metal-fog-linear.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --fog-linear "$reference_dir/metal-fog-linear.ppm"
```

将命令中的 `fog-linear` 改成 `fog-exp2` 可采集指数平方雾的正交场景。两组参考使用相同的线性离屏目标，覆盖不透明和半透明网格、光照材质、点云以及材质禁用雾效。

Apple M4 上，三后端的两组雾效画面逐字节一致。相对原版 Three.js r187 的 ANGLE Metal 参考，正交指数雾逐字节一致，透视距离雾的最大通道差为 `1/255`。两组与 SwiftShader 参考的整帧平均 RGB 差分别为 `0.0002/255` 和 `0.0022/255`。

### 场景裁剪平面

`Scene::SetClippingPlanes` 接受最多八个世界空间平面。画面保留满足所有 `dot(normal_, worldPosition) + constant_ >= 0` 的区域。每个 Scene 独立设置，透视、正交及分块相机的 View 都会继承同一组世界空间平面。全局平面只作用于相机可见性，投影阴影仍使用原来的投影几何。 [Three.js r187 全局裁剪与阴影处理](https://github.com/mrdoob/three.js/blob/r187/src/renderers/webgl/WebGLClipping.js)

```cpp
using namespace XOS::Nerion;
const std::array planes{ClippingPlane{{1, 0, 0}, -0.25f}};
scene.SetClippingPlanes(planes);  // Keep x >= 0.25.
scene.SetClippingPlanes({});      // Restore full visibility.
```

```sh
xmake run render_tests --backend=metal --clipping-planes --output="$reference_dir/metal-clipping.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --clipping-planes "$reference_dir/metal-clipping.ppm"
```

Apple M4 上，Metal、GLES/ANGLE 和 Vulkan/MoltenVK 的裁剪样例与 Three.js r187 的 RGB 数据逐字节一致。原生回归另检查裁剪后的深度遮挡、SSAA、多 View 隔离、粗线、高斯点云和平面反射。

GLES 受光片元的硬裁剪用常量索引访问八个平面，处理 ANGLE Desktop OpenGL 在动态索引路径丢失 discard 的情况。局部平面的任意拒绝与全部拒绝规则都验证了第八个槽位。Apple M4 上，GLES 的场景与材质裁剪图与 Chrome ANGLE Metal 的 Three.js r187 逐字节一致。

### 材质裁剪平面

在 Scene 中开启 `local_clipping_enabled_` 后，可给网格、Sprite、线和点材质配置各自的世界空间平面。局部平面默认在任意一个平面拒绝片元时裁掉该片元。开启 `clip_intersection_` 后，局部裁剪只移除被全部局部平面拒绝的区域。场景平面始终独立生效。开启 `clip_shadows_` 后，材质平面也会裁掉投进光源深度图的几何体。 [Three.js r187 材质裁剪规则](https://github.com/mrdoob/three.js/blob/r187/src/renderers/webgl/WebGLClipping.js)

```cpp
using namespace XOS::Nerion;
scene.local_clipping_enabled_ = true;
const std::array planes{
    ClippingPlane{{1, 0, 0}, -0.25f},
    ClippingPlane{{0, 1, 0}, 0.0f}};
mesh->material_.clipping_.SetPlanes(planes);
mesh->material_.clipping_.clip_intersection_ = true;
mesh->material_.clipping_.clip_shadows_ = true;
```

```sh
xmake run render_tests --backend=metal --material-clipping --output="$reference_dir/metal-material-clipping.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --material-clipping "$reference_dir/metal-material-clipping.ppm"
```

Apple M4 上，三后端的六帧材质裁剪样例与 Three.js r187 的线性 RGB 输出逐字节一致。原生回归分别检查了方向光和点光源的裁剪阴影，并覆盖不透明、纹理遮罩和 PBR 遮罩材质。

### MSAA 画面对照

对照 Three.js r187 `WebGLRenderTarget` 的单采样和四采样场景。GLES/ANGLE 与 Chrome ANGLE Metal 的采集逐字节一致。Metal 与 Vulkan/MoltenVK 一致，采用与 OpenGL 帧缓冲方向相反的四采样排列。验收用三角形边方程计算每个样本的覆盖和混合颜色，并按整帧采用同一种排列。Chrome 的 ANGLE Metal、SwiftShader 及三个原生后端均通过，单通道最大误差为 1/255。原生回归另验证了预乘 Alpha、保留 View、Bokeh 和玻璃深度。 [Three.js r187 WebGLRenderTarget 的采样处理](https://github.com/mrdoob/three.js/blob/r187/src/renderers/webgl/WebGLTextures.js)

```sh
xmake run render_tests --backend=metal --msaa --output="$reference_dir/metal-msaa.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" --msaa "$reference_dir/metal-msaa.ppm"
```

### 材质 Alpha-to-Coverage

在材质上开启 `alpha_to_coverage_`，并给 Scene 或 SceneView 设置 MSAA 样本数。材质的裁剪平面和 Alpha Test 会把边缘透明度转换成原生样本覆盖，未覆盖的样本仍可显示后方几何体。每个 View 复用已有的 MSAA 颜色和深度附件。单采样阴影图使用 `0.5` 的遮罩阈值。 [Three.js r187 Alpha Test](https://github.com/mrdoob/three.js/blob/r187/src/renderers/shaders/ShaderChunk/alphatest_fragment.glsl.js) [Three.js r187 阴影通道](https://github.com/mrdoob/three.js/blob/r187/src/renderers/webgl/WebGLShadowMap.js)

```cpp
scene.SetMsaaSamples(4);
mesh->material_.alpha_to_coverage_ = true;
```

如果材质所在的 View 需要以预乘透明色参与分层合成，同时开启材质的 `transparent_`。不透明材质采用原生覆盖，并保留 Three.js 的样本颜色写入规则。

```sh
xmake run render_tests --backend=metal --alpha-to-coverage --output="$reference_dir/metal-coverage.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --alpha-to-coverage "$reference_dir/metal-coverage.ppm"
```

在 Apple M4 上，以 Chrome ANGLE Metal 的 Three.js r187 输出为参考，GLES/ANGLE 的四帧 RGB 逐字节一致。Metal 与 Vulkan/MoltenVK 的硬裁剪、无光照遮罩和 PBR 遮罩帧逐字节一致，斜裁剪边缘的 37 个像素最多相差一个四重采样样本。

### 材质 Alpha Hash

三角网格的基础、PBR、经典光照和 Matcap 材质可开启 `alpha_hash_`。在默认混合设置下，材质留在不透明队列，由 `opacity_`、纹理和顶点 Alpha 决定覆盖率。保留的片元写入完整颜色和深度。哈希取顶点形变前的局部坐标，TAA 可积累亚像素覆盖。 [Three.js r187 Alpha Hash](https://github.com/mrdoob/three.js/blob/r187/src/renderers/shaders/ShaderChunk/alphahash_pars_fragment.glsl.js)

```cpp
mesh->material_.alpha_hash_ = true;
mesh->material_.opacity_    = 0.45f;
```

对照包括基础材质、纹理 Alpha、PBR 材质、全保留、全丢弃和叠加 Alpha Test。后方网格延迟提交，检验每个保留片元确实写入深度。另用保持屏幕投影一致的 Morph 比较形变前后的覆盖图，验证哈希取自源几何。在 Apple M4 上，Vulkan/MoltenVK 与 Chrome ANGLE Metal 的 r187 参考逐字节一致，Metal 和 GLES/ANGLE 在 36,864 个像素中各有 6 个像素不同。

```sh
xmake run render_tests --backend=metal --alpha-hash --output="$reference_dir/metal-alpha-hash.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --alpha-hash "$reference_dir/metal-alpha-hash.ppm"
```

### SSAA 画面对照

对照包含全部采样档位、等权重采样和两档透视相机采样。macOS Apple M4 上三个 NXR 后端的 RGB 与原版 Three.js r187 的 Chromium ANGLE Metal 参考逐字节一致。SwiftShader 参考的整组平均 RGB 误差为 0.0373/255，离几何边缘至少 0.75 像素的区域最大通道差为 1/255。

```sh
xmake run render_tests --backend=metal --ssaa --output="$reference_dir/metal-ssaa.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" --ssaa "$reference_dir/metal-ssaa.ppm"
```

### TAA 画面对照

对照记录相同透明场景的 2、4、8、16、32 样本、收敛后的复用帧、关闭累积与重新启用累积。macOS Apple M4 上三个 NXR 后端的八组 RGB 与原版 Three.js r187 的 Chromium ANGLE Metal 参考逐字节一致。SwiftShader 参考的平均 RGB 误差为 0.0403/255，距几何边缘至少 0.75 像素的区域最大通道差为 1/255。回归同时检查 View 独立累积、相机变化、尺寸变化、失败提交以及景深对居中深度的复用。

```sh
xmake run render_tests --backend=metal --taa --output="$reference_dir/metal-taa.ppm"
NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs \
    "$reference_dir/node_modules/three" --taa "$reference_dir/metal-taa.ppm"
```

### Afterimage 画面对照

同一组移动色块连续渲染 16 帧，从启动、累积、衰减和残影消失四个阶段选取 6 帧。macOS 上三个后端的 View 和整帧残影均与 Chromium 的 ANGLE Metal 参考逐字节相同。SwiftShader 参考的整组平均 RGB 误差为 0.0078/255。用 `xmake run viewer --afterimage=0.9` 可以预览 3D View 的效果。

```sh
xmake run render_tests --backend=metal --afterimage --output="$reference_dir/trails-frame.ppm"
xmake run render_tests --backend=metal --afterimage-view --output="$reference_dir/trails-view.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" --afterimage \
    "$reference_dir/trails-frame.ppm" "$reference_dir/trails-view.ppm"
```

### Bokeh 画面对照

固定三个深度上的彩色条纹，分别比较近处失焦、焦平面和远处失焦。macOS Apple M4 上的 Metal、GLES/ANGLE 和 Vulkan/MoltenVK 在透视及正交场景中逐字节一致。与 Chromium 的 ANGLE Metal 和 SwiftShader 参考相比，整帧平均 RGB 误差最高为 0.0383/255，任一通道差超过 8/255 的像素占比为 0%。正交对照显式启用 r187 着色器的正交深度分支。 [Three.js r187 BokehShader](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/shaders/BokehShader.js)

```sh
xmake run viewer --bokeh=4
for mode in bokeh bokeh-ortho; do
    xmake run render_tests --backend=metal --"$mode" --output="$reference_dir/$mode.ppm"
    node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" --"$mode" \
        "$reference_dir/$mode.ppm"
done
```

### Unreal Bloom 画面对照

固定 257×145 HDR 输入，覆盖冷暖光源、点状发光体和亮度阈值过渡，分别测试窄光晕和逐级染色的宽光晕。macOS Apple M4 上的 Metal、GLES/ANGLE 和 Vulkan/MoltenVK 在两组测试图中逐字节一致。对比 Three.js r187，整帧平均 RGB 误差在 Chromium ANGLE Metal 参考中最高为 0.0023/255，在 SwiftShader 参考中最高为 0.1025/255。两套参考中任一通道差超过 8/255 的像素占比均为 0%。

```sh
xmake run viewer --indirect-light --no-gi --no-ao --no-ssr --unreal-bloom
for mode in unreal-bloom unreal-bloom-wide; do
    xmake run render_tests --backend=metal --"$mode" --output="$reference_dir/$mode.ppm"
    node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" --"$mode" \
        "$reference_dir/$mode.ppm"
done
```

### SMAA 画面对照

以同一组三角形比较多种方向的斜边、拐角和轮廓交叉处。macOS Apple M4 上的 Metal、GLES/ANGLE 和 Vulkan/MoltenVK 输出逐字节一致。独立绘制整个场景时，对比 Three.js r187 的 ANGLE Metal 与 SwiftShader 参考，整帧平均 RGB 误差分别为 0.0013/255 和 0.0499/255。向双方提供相同的未处理像素后，仅统计抗锯齿实际改变的区域，平均 RGB 误差分别为 0.0667/255 和 0.8392/255。原生回归还覆盖透明黑色轮廓、纯 2D 列表和重复合成。

```sh
xmake run viewer --smaa
xmake run render_tests --backend=metal --fxaa-input --output="$reference_dir/smaa-input.ppm"
xmake run render_tests --backend=metal --smaa --output="$reference_dir/smaa.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" --smaa "$reference_dir/smaa.ppm"
NXR_SMAA_INPUT="$reference_dir/smaa-input.ppm" \
    node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" --smaa "$reference_dir/smaa.ppm"
```

### LUT 画面对照

以相同 RGBA8 输入对照原色、全强度和部分强度 `.cube`、`.3dl`、图片条带和串联调色六行色块。macOS Apple M4 上 Metal、GLES/ANGLE 和 Vulkan/MoltenVK 的输出逐字节一致。对比 Three.js r187，整帧平均 RGB 误差在 ANGLE Metal 和 SwiftShader 参考中分别为 0.0208/255 和 0.0556/255，像素误差超过 8/255 的比例为 0%。原生测试还验证非默认输入域、HDR 体素和透明 Alpha。

```sh
xmake run viewer --lut=benchmark/tests/assets/color-grade.cube --lut-intensity=0.75
xmake run render_tests --backend=metal --lut --output="$reference_dir/grade.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" --lut "$reference_dir/grade.ppm"
```

### glTF 网格实例

`ModelLoader` 读取 glTF 和 GLB 的 `EXT_mesh_gpu_instancing`。三角形、三角条带和三角扇可以共用底层几何。实例的平移、旋转和缩放按 `父级世界矩阵 × 节点矩阵 × 实例矩阵` 生效，普通子节点保持各自的层级。`_COLOR_0` 调节线性 RGB。自定义属性可用 `Attribute("_ID")` 读取。 [EXT_mesh_gpu_instancing 规范](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Vendor/EXT_mesh_gpu_instancing) [Three.js r187 GLTFLoader](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/loaders/GLTFLoader.js)

### 混合几何批次

```cpp
#include <nerion/renderable/batched-mesh.h>

using namespace XOS::Nerion;
auto batch = scene.CreateChild<BatchedMesh>(10000, MeshBasicMaterial{});
const auto box  = batch->AddGeometry(Geometry::Box());
const auto ball = batch->AddGeometry(Geometry::Sphere(0.5f));
const auto id   = batch->AddInstance(box);
auto transform  = batch->GetMatrixAt(id);
transform[12]   = 1.5f;
batch->SetMatrixAt(id, transform);
batch->SetColorAt(id, {1.0f, 0.25f, 0.1f});
batch->SetGeometryIdAt(id, ball);
batch->SetVisibleAt(id, true);
```

拾取结果的 `object_` 指向批次，`batch_id_` 给出实例 ID。隐藏实例不参与绘制、包围盒计算和拾取。调用 `DeleteInstance(id)` 删除一个实例，或用 `DeleteGeometry(box)` 删除几何及其全部实例。删除后的 ID 可以复用，其他存活 ID 保持不变。渲染或拾取开始前完成编辑。

`SetInstanceCount` 调整容量上限，缩容若会移除存活 ID 就抛出 `std::length_error`。`SetGeometrySize` 限制总顶点和索引预算。`AddGeometry` 可预留空间，后续用 `SetGeometryAt` 在预留范围内替换。大量删除后可调用 `Optimize()` 回收空余实例存储。各几何组沿用现有实例化和透明排序路径，实际绘制次数取决于几何组数和材质兼容性。

### 同一几何的多个实例

应用也可以显式创建 `InstancedMesh`。索引从零开始，矩阵为列主序，`SetCount` 控制数组中参与绘制的前缀。编辑某个图元的实例时，其余图元保留自己的数据。Metal、GLES 和 Vulkan 对相邻且兼容的不透明及 Alpha 裁剪实例使用原生三角网格实例绘制，每个实例可以有自己的 Morph 权重。实例逐个裁剪，镜像实例按绕序分批。混合透明、透射、蒙皮、物体空间法线贴图与阴影深度绘制沿用独立路径。用 `Isolated::LastMeshInstanceStats()` 读取提交给设备的颜色绘制次数。

用 `SetMorphAt(index, weights)` 写入某个实例的全部权重，也可传入目标顺序相同的 `Mesh` 复制它当前的姿态。`ClearMorphAt(index)` 恢复继承所属网格的动画。实例 RGB 先应用到基础顶点色，再叠加颜色 Morph。绝对颜色目标会根据权重减少基础颜色的贡献。批量绘制和逐实例绘制使用同一规则。 [Three.js r187 InstancedMesh](https://github.com/mrdoob/three.js/blob/r187/src/objects/InstancedMesh.js) · [Three.js r187 顶点颜色顺序](https://github.com/mrdoob/three.js/blob/r187/src/renderers/shaders/ShaderLib/meshbasic.glsl.js#L13-L18)

用 `render_tests --backend=metal --instance-morphs --output=instances.ppm` 采集实例表情，同时验证原生批次和各实例的投影。运行 `node benchmark/tests/three-reference.mjs /path/to/three-r187 --instance-morphs instances.ppm` 对照。

三角网格按本帧解析后的 Morph 权重计算保守包围盒。相对和绝对目标共用同一套边界，负权重也参与计算。继承同一组权重的实例共用计算结果，独立权重按各自的姿态裁剪。蒙皮、材质置换和潜在的视野外阴影投射仍保留提交。

大实例数组以原始槽位顺序构建变换区间层级，叶节点最多覆盖 128 个实例。相机可以直接排除视野外的整个子树，交界处再逐实例检查。子树里的独立 Morph 姿态仍按实际包围盒测试。多个视图和共用同一实例数据的 glTF 图元可以复用层级，编辑矩阵后只重算对应叶节点及其祖先。

`--morph-culling-bench` 用固定姿态测试 12,000 个实例，其中 24 个在画面内。原生测试分别记录 CPU 构建绘制列表和离屏渲染加读回的耗时。开关裁剪各有独立的绘制列表缓存，切换测量模式后先渲染一帧预热。浏览器对照同时记录 Three.js r187 默认提交全部实例和应用预选 24 个实例的耗时。关闭和打开裁剪必须产生相同像素。

Apple M4 上以 384 × 256 分辨率各采样 16 帧。层级把逐实例检查缩小到 128 个槽位，提交 24 个。Metal、GLES/ANGLE、Vulkan/MoltenVK 的 CPU 计划 p50 分别为 5.3、4.8、7.2 μs，渲染加读回 p50 分别为 0.954、0.689、0.719 ms。Chrome ANGLE Metal 上 Three.js r187 默认提交为 5.00 ms，应用预选后为 0.90 ms。三后端与 Three.js 的 RGB 输出逐字节相同。

```sh
xmake run render_tests --backend=metal --morph-culling-bench --output="$reference_dir/morph-culling.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --morph-culling-bench "$reference_dir/morph-culling.ppm"
```

#### 密集 Morph 实例基准

Metal 继续内联小批次，大批次使用按提交槽位复用的共享缓冲区。GLES 小批次使用 uniform block，大批次通过 GLES 3.0 的 `RGBA32UI` 纹理读取实例数据。Vulkan 只为实际使用的绘制和阴影命令生成材质块，多个实例继承同一姿态时共用姿态绑定。 [Metal 缓冲区绑定指南](https://developer.apple.com/library/archive/documentation/3DDrawing/Conceptual/MTLBestPracticesGuide/BufferBindings.html) [OpenGL ES 3.0 规范](https://registry.khronos.org/OpenGL/specs/es/3.0/es_spec_3.0.withchanges.pdf)

`--dense-morph-bench` 提交 12,000 个全部可见的实例，共 614.4 万个三角形，以视空间法线作为输出。Apple M4 上在 384 × 256 分辨率下交换顺序测量五轮，每轮预热后采样 16 帧。各轮 p50 的中位数从 7.686、7.990、8.722 ms 降至 7.018、7.771、7.976 ms，依次对应 Metal、GLES/ANGLE 和 Vulkan/MoltenVK。原生绘制数分别从 632 降至 24、从 188 降至 154、保持 1。Chrome 上 Three.js r187 为 2.80 ms。以上均包含离屏渲染和同步读回，画面 RGB 逐字节一致。测试还验证两次连续 `UpdateView()` 使用不同姿态时，各自保留正确内容。

大量实例共用同一套 Morph 影响时，合成器会复用预先变形的顶点流，位置、法线、切线和顶点 RGBA 都按原权重计算。乘加融合与分步舍入会产生差异的姿态、独立实例姿态以及依赖绑定姿态坐标的 Alpha Hash 仍由原着色器处理。缓存沿用原索引与绘制范围，并复用跨帧 GPU 缓冲区的几何身份。

共享姿态启用前后交替测量七轮。同场景下 Metal 为 11.644 → 11.202 ms，GLES/ANGLE 为 9.492 → 9.222 ms，Vulkan/MoltenVK 为 8.704 → 8.405 ms。同期三次 Chrome 测量中位数为 3.40 ms。当时 Nerion 构建 12,000 条实例绘制记录约需 1.0–1.2 ms，每次提交还要打包约 2.5 MB 的实例记录。Three.js 在静态实例属性版本未变化时继续使用原 GPU 缓冲区。 [Three.js r187 实例缓冲区](https://github.com/mrdoob/three.js/blob/r187/src/renderers/webgl/WebGLObjects.js#L21-L40) [Three.js r187 按版本更新](https://github.com/mrdoob/three.js/blob/r187/src/renderers/webgl/WebGLAttributes.js#L178-L217)

现在三后端都保留已上传的实例记录。相机或实例矩阵变化时刷新对应数据，Morph 系数单独更新。Metal 和 Vulkan 在同步保护的提交槽位内复用缓冲区。GLES 复用独立的 uniform block 或纹理，改写时让队列中的命令继续读取原内容。Vulkan 主机映射缺少读取缓存时使用有上限的 CPU 副本。 [Vulkan 内存类型标记](https://docs.vulkan.org/refpages/latest/refpages/source/VkMemoryPropertyFlagBits.html)

`LastMeshInstanceStats()` 的 `uploaded_bytes_` 和 `reused_bytes_` 分别统计本次提交中刷新和保留的实例记录字节。密集基准三后端首帧各写入 2,496,000 字节。同一相机与姿态的预热帧写入 0 字节。交错测试通过更改法线调试材质忽略的实例 RGB 强制上传，保证两组像素一致。在 Apple M4 上，Vulkan 的离屏渲染加读回 p50 从 8.81 ms 降到 8.14 ms。Metal 与 GLES 的两组差异均小于 0.06 ms。三后端与同期 4.90 ms 的 Three.js r187 输出逐像素一致。

同一几何材质组内的可见实例共用一份只读材质状态。各实例保留自己的颜色乘数和 Morph 权重。独立网格的材质按页分配，由引用该页的绘制记录持有。Apple arm64 上 `sizeof(Draw)` 从 1,240 字节降到 496 字节。

Apple M4 上交换顺序测量七轮。CPU 规划 p50 的中位数依次为 Metal 1.23 → 0.67 ms、GLES/ANGLE 1.01 → 0.76 ms、Vulkan/MoltenVK 1.43 → 0.83 ms。相同场景的离屏渲染加同步读回分别为 12.29 → 10.77 ms、12.63 → 11.50 ms 和 14.03 → 11.96 ms。同期 Chrome 上 Three.js r187 的中位数为 5.10 ms，三后端输出的 RGB 与它逐像素一致。端到端用时随本机负载波动。Metal 的普通网格基准 `--frustum-bench` 启用剔除时为 2.49 → 2.51 ms，强制记录离屏网格时为 9.02 → 9.74 ms。

Metal 与 GLES 扩大批次后，密集场景的绘制次数从 24 和 154 次分别降到 1 次，Vulkan 保持 1 次。Apple M4 上另做七轮同机交替测试，每轮各采样 16 帧。离屏渲染加同步读回的 p50 中位数为 Metal 6.28 → 6.22 ms、GLES/ANGLE 6.67 → 6.17 ms、Vulkan/MoltenVK 7.31 → 7.29 ms。同期 Chrome 中的 Three.js r187 为 3.90 ms。三后端预热后均上传 0 字节实例记录，密集场景、实例 Morph 与材质覆盖对照的 RGB 逐像素一致。

`--dense-morph-profile` 交替测量完整重画与使用已保留 View 的合成读回，两种模式验证相同的 RGBA 像素。计时分为 CPU 规划、CPU 编码、GPU 渲染和 CPU 等待与像素完成。最后一项包含等待 GPU 的时间。Metal 的分析模式单独提交像素复制，Vulkan 和 GLES 的计时在复制前结束。驱动无法提供有效 GPU 时间时，输出 `unavailable`。

在 Apple M4 上每轮采集 24 对，七轮 p50 的中位数显示，完整重画的 GPU 渲染时间依次为 Metal 4.98 ms、GLES/ANGLE 6.71 ms、Vulkan/MoltenVK 7.89 ms。仅合成已保留 View 并读回的总耗时依次为 0.38、0.55、0.67 ms。同期 Chrome 中的 Three.js r187 GPU 渲染中位数为 4.04 ms。完整重画的 CPU 编码时间依次为 0.24、0.21、1.70 ms。Metal 复用离屏纹理和 staging buffer 后，普通同步读回基准在七轮交替对照中从 9.60 ms 降至 9.13 ms。

Vulkan 先确定实例批次，再按实际绘制准备管线，阶段边界和设备存储限制仍可产生独立绘制。同一 View 中相邻的共享材质复用纹理描述符。Apple M4 上七轮交替测试的 CPU 编码 p50 中位数从 1.45 ms 降到 0.27 ms，完整重画加读回的中位数从 8.84 ms 降到 6.86 ms，逐轮配对的整帧差值中位数为减少 0.53 ms。同期 Three.js r187 完整重画加读回为 3.80 ms。290 个实例的混合纹理基准从 0.95 ms 降到 0.81 ms，与逐物体绘制的 RGBA 一致。玻璃龙的优化前后输出逐字节一致。

Vulkan 为无贴图的 `MeshNormalMaterial` 增加独立的颜色着色器。它在顶点与片元之间只传递世界位置和法线，保留实例 Morph、正反面、裁剪、平面法线及透明度。法线、凹凸或置换贴图以及屏幕空间辅助输出继续走通用着色器。Apple M4 上七轮配对测试中，Vulkan/MoltenVK 完整重画的 GPU p50 中位数从 8.03 ms 降到 4.00 ms，完整重画加读回从 9.51 ms 降到 5.60 ms。同期 Three.js r187 分别为 4.01 ms 和 4.60 ms，密集实例的 RGB 逐像素一致。

Metal 和 GLES 接入同样的法线输出，并与 Vulkan 共用材质和几何选择条件。回归用零振幅置换贴图切回通用着色器，验证裁剪后的平面背面具有相同 RGBA。Apple M4 上进行七轮交替测量，每轮采集 24 个样本。完整重画的 GPU p50 中位数为 Metal 4.55 → 2.06 ms、GLES/ANGLE 4.38 → 2.17 ms，Vulkan/MoltenVK（本轮对照）约 2.02 ms。同期 Chrome 中的 Three.js r187 为 2.03 ms，三后端的密集实例 RGB 与它逐像素一致。计入重画和同步读回后，三后端分别为 3.87、3.83、3.75 ms，Three.js 为 2.80 ms。

当不透明实例的整个可见范围共用一个姿态且无需逐实例剔除时，规划器一次生成共享绘制状态，成批写入最终矩阵。独立 Morph 权重、顶点颜色 Morph 和受继承透明度影响的批次继续逐实例处理。Apple M4 上另做七轮配对测量，每轮采集 24 帧。逐轮规划 p50 的降幅中位数为 Metal 16.5%、GLES/ANGLE 23.9%、Vulkan/MoltenVK 17.7%。同一场景的 RGB 在优化前后及与 Three.js r187 的对照中逐像素一致。

```sh
python3 benchmark/run-clean.py -m release -- sh -ec '
    xmake build render_tests
    xmake run render_tests --backend=metal --dense-morph-bench --output="$1"
' sh "$reference_dir/dense-morph.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --dense-morph-bench "$reference_dir/dense-morph.ppm"
```

把两条命令的 `--dense-morph-bench` 换成 `--dense-morph-profile` 可输出带 GPU 时间戳的同画面对照。

分析模式还会单独测量 100 个移动相机帧，从相机更新计时到 GPU 完成。两侧使用相同的 12,000 个实例、614.4 万个三角形和 384 × 256 物理分辨率。截图读回与这一组 p50 / p95 采样分开执行。

随后用同一相机轨迹另跑一轮 GPU 时间戳诊断，输出整帧耗时处于 p50 和 p95 的实际帧，以及该帧的规划、准备、编码、提交、等待和 GPU 时间。GPU 时间与 CPU 等待有重叠。Metal、GLES 和 Vulkan 对顶点数不超过 65,535 的索引三角网格使用 16 位 GPU 索引，保留顶点编号、面顺序和材质属性。索引段按四字节对齐，后续蒙皮、UV 和颜色仍按原格式读取。

点云和粗线的专用光栅参数、可见区间与材质共用一份只读快照。普通网格无需在绘制包里复制这部分数据。Apple arm64 上单个三角网格绘制包从 504 字节降到 296 字节。

Apple M4 上将优化前后的原生二进制交替运行五轮。逐轮配对的 CPU 规划 p50 降幅中位数为 Metal 33.3%、GLES/ANGLE 37.8%、Vulkan/MoltenVK 23.8%。各轮完整帧 p50 的中位数分别由 `3.254 / 3.578 / 3.280 ms` 降至 `2.987 / 3.176 / 3.127 ms`，同期三轮 Three.js r187 为 `4.110 ms`。Vulkan 的逐轮配对 p95 仍有波动，配对变化的中位数为增加 10.0%。三个后端的固定相机对照在优化前后和 Three.js r187 之间逐字节一致。

上述完整帧数据采于相机路径修正前。当时原生相机移动时朝向原点，浏览器保持朝向。当前密集实例基准在两端使用同方向的正交平移，单独核对四像素平移后的画面，并报告相机运动引起的实例上传字节数。

GLES 在同一张整数实例纹理中分别存放投影矩阵和其余属性。上一次绘制完成后，相机平移只更新投影矩阵所在的区域，单独修改颜色则只更新属性区域的对应行。`--dense-morph-profile` 验证 12,000 个实例的相机平移上传量中位数为 768,000 字节。GPU 仍在读取旧数据时会重新分配纹理存储。

启用 TBB 时，Vulkan 在具有主机读取缓存的映射缓冲区中并行打包大型刚性实例批次。Apple M4 上七轮交替测试的完整重画 CPU 编码 p50 中位数从 `0.213` 降到 `0.190 ms`，移动相机的完整帧 p50 / p95 中位数从 `3.026 / 4.673 ms` 变为 `3.008 / 4.501 ms`。同次修正相机路径的 Three.js r187 采样为 `4.060 / 6.175 ms`。原生三后端的固定相机画面与 Three.js r187 的 RGB 逐字节一致。

```cpp
auto group = std::make_shared<XOS::Nerion::InstancedMesh>(geometry, material, 2);
auto placement = group->GetMatrixAt(1);
placement[12] = 2.0f;
group->SetMatrixAt(1, placement);
group->SetColorAt(1, {0.3f, 0.8f, 1.0f});
scene.Add(group);
```

```sh
python3 benchmark/run-clean.py -m release -- sh -ec '
    xmake build render_tests
    xmake run render_tests --backend=metal --gltf-instancing --output="$NXR_TEST_RUN_DIR/rest.ppm"
    xmake run render_tests --backend=metal --gltf-instancing-edited --output="$NXR_TEST_RUN_DIR/edit.ppm"
    node benchmark/tests/three-reference.mjs "$1" --gltf-instancing \
        benchmark/tests/assets/gltf-instancing.glb "$NXR_TEST_RUN_DIR/rest.ppm" "$NXR_TEST_RUN_DIR/edit.ppm"
' nxr-instancing /path/to/three-r187
```

测试覆盖归一化旋转与颜色、稀疏位移、自定义属性、跨图元共享和编辑隔离。macOS 上的 Metal、ANGLE GLES 和 Vulkan 从两种容器读出的图像逐字节一致。三个后端的原始姿态和编辑后姿态也与 Three.js r187 的 ANGLE Metal 参考逐字节一致。与 SwiftShader 参考相比，最差整帧平均 RGB 误差为 0.0168/255，最大超差像素占比为 0.0244%（单通道差超过 8/255）。

### glTF Draco 网格压缩

`ModelLoader{}.Load(path)` 和 `GLTFLoader{}.Load(path)` 直接读取包含 `KHR_draco_mesh_compression` 的 glTF 和 GLB。解码器按 Draco 属性 ID 取出网格与顶点流，沿用 glTF accessor 的量化和归一化语义。独立 UV、蒙皮、Morph 和动画照常使用原始资源流。多个节点引用同一图元时共享解码后的几何。 [KHR_draco_mesh_compression 规范](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_draco_mesh_compression)

Draco 1.5.9 的 glTF 解码源码位于 `components/nerion/asset/draco/vendor`，由 xmake 直接编进 `nerion` 静态库，构建和运行均无需单独安装 Draco。解码器位于 `XOS::Nerion::Detail::Draco`，宿主可以同时链接自己的 Draco。内置的 cgltf 1.15 保存 Draco 属性 ID 的原值，支持 ID 超出 glTF accessor 数量的资产。 [Google Draco 1.5.9](https://github.com/google/draco/releases/tag/1.5.9) [cgltf 1.15](https://github.com/jkuhlmann/cgltf/tree/v1.15)

```sh
python3 benchmark/run-clean.py -m release -- sh -ec '
    xmake build render_tests
    xmake run render_tests --backend=metal --draco --output="$NXR_TEST_RUN_DIR/rest.ppm"
    xmake run render_tests --backend=metal --draco-animated --output="$NXR_TEST_RUN_DIR/pose.ppm"
    NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs "$1" --draco \
        benchmark/tests/assets/gltf-draco.glb "$NXR_TEST_RUN_DIR/rest.ppm" "$NXR_TEST_RUN_DIR/pose.ppm"
' nxr-draco /path/to/three-r187
```

夹具覆盖带原始数据回退的 glTF、仅含压缩网格的 GLB、三角带、颜色归一化、压缩 ID 与 accessor 的独立编号、骨骼和 Morph 同时变形，以及截断数据和无效属性 ID。可用 `node benchmark/tests/make-draco-fixture.mjs /path/to/draco3dgltf.js` 从官方 Draco 1.5.9 源码包的 `javascript/npm/draco3dgltf` 重新生成夹具。

macOS Apple M4 上，Metal、ANGLE GLES 和 Vulkan 渲染的静止与动画帧逐字节一致。与原版 Three.js r187 的 ANGLE Metal 参考相比，最大整帧平均 RGB 误差为 0.0002/255，单通道误差超过 8/255 的像素占比为 0%。SwiftShader 参考的对应结果为 0.1845/255 和 0.3472%。

三套后端也完成了 `LittlestTokyo.glb` 的导入和静态离屏渲染。对于这类含重复动画时间戳的资产，NXR 保留两个方向的关键帧，准确命中重复时间时选最后一键。测试覆盖重复点前后和反向跳转，并以 Three.js r187 的取样结果校验。 [Littlest Tokyo 原始示例](https://github.com/mrdoob/three.js/blob/r187/examples/webgl_animation_keyframes.html)

### glTF WebP 纹理

`ModelLoader` 和 `GLTFLoader` 支持 `EXT_texture_webp` 的独立文件、数据 URI 和 GLB bufferView。声明了 WebP 和常规图片源时，支持的 WebP 版本优先。无损和有损的静态图片均解码为 RGBA8，沿用 glTF 的采样器、纹理变换、Alpha 模式以及各个材质插槽的色彩空间。 [EXT_texture_webp 规范](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Vendor/EXT_texture_webp)

libwebp 1.6.0 的解码源码位于 `components/nerion/asset/webp/vendor`，随 NXR 静态编译。专用符号前缀允许宿主和 Skia 同进程链接自己的 libwebp。 [libwebp 1.6.0](https://chromium.googlesource.com/webm/libwebp/+/refs/tags/v1.6.0)

```sh
python3 benchmark/run-clean.py -m release -- sh -ec '
    xmake build render_tests
    xmake run render_tests --backend=metal --webp-textures --output="$NXR_TEST_RUN_DIR/webp.ppm"
    NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs "$1" --webp-textures \
        benchmark/tests/assets/gltf-webp.gltf "$NXR_TEST_RUN_DIR/webp.ppm"
' nxr-webp /path/to/three-r187
```

夹具覆盖有损与无损解码、裁剪与混合透明、PBR 线性数据与 sRGB 颜色同源、UV1 变换，以及选中 WebP 时跳过常规图片源。用 `--webp-glb` 检查内嵌图片。需要重新生成测试资产时，`python3 benchmark/tests/make-webp-fixture.py` 使用 `cwebp` 和 `dwebp`。

macOS 的 Metal、ANGLE GLES 和 Vulkan 对 GLB、分离文件及解码后的 PNG 对照给出一致的帧。三后端采集的 RGB 与 Three.js r187 的 ANGLE Metal 参考逐字节一致。SwiftShader 的整帧平均 RGB 误差为 0.0222/255，单通道误差超过 8/255 的像素占比为 0%。

真实资产使用 StanSt 的 `bath_day.glb`。它同时要求 WebP 和 Draco，还包含动画、半透明及透射材质。用 `render_tests --webp-bath=/path/to/bath_day.glb --pose=0.125 --output=frame.ppm` 采集第一帧，再将 `--pose` 改成 `0.625`。把两张图交给 `three-reference.mjs --webp-bath /path/to/bath_day.glb`。三后端对 r187 ANGLE Metal 的最大全帧平均 RGB 误差为 0.0179/255，最差超差像素比例为 0.0752%。 [Three.js r187 Bath Day 原始示例](https://github.com/mrdoob/three.js/blob/r187/examples/webgpu_postprocessing_dof_basic.html)

### glTF AVIF 纹理

`Texture::Load()` 和 `Texture::FromEncoded()` 可以读取 AVIF。`ModelLoader{}.Load(path)` 会自动读取 `EXT_texture_avif` 中的外部图片、数据 URI 和 GLB bufferView。纹理源优先级与 Three.js r187 一致，依次为 Basis Universal、WebP、AVIF 和核心 glTF 图片源。解码输出首张图像的 RGBA8，保留直通 Alpha，并应用容器声明的裁剪、旋转和镜像。材质继续决定 sRGB 颜色与线性数据的采样方式。 [Three.js r187 GLTFLoader](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/loaders/GLTFLoader.js)

libavif 1.4.2、dav1d 1.5.5 和 libavif 自带的缩放代码编入 `nerion` 静态库。符号使用私有前缀，宿主可以同时使用自己的解码库。测试夹具覆盖 10 位有限范围 YUV、直通 Alpha、显示方向、三种 glTF 图片来源和截断输入。需要重新生成夹具时，运行 `python3 benchmark/tests/make-avif-fixture.py`。 [libavif 1.4.2](https://github.com/AOMediaCodec/libavif/releases/tag/v1.4.2) [dav1d 1.5.5](https://download.videolan.org/videolan/dav1d/1.5.5/)

```sh
python3 benchmark/run-clean.py -m release -- sh -ec '
    xmake build render_tests
    xmake run render_tests --backend=metal --avif-forest="$2" --output="$NXR_TEST_RUN_DIR/forest.ppm"
    NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs "$1" --avif-forest \
        "$2" "$NXR_TEST_RUN_DIR/forest.ppm"
' nerion-avif /path/to/three-r187 /path/to/forest_house.glb
```

Forest House 同时包含 Draco 网格、AVIF 纹理、Alpha 混合和裁剪。macOS Metal、ANGLE GLES 和 Vulkan 对照 Three.js r187，ANGLE Metal 参考的最大全帧平均 RGB 误差为 0.0454/255，单通道误差超过 8/255 的像素最多占 0.0058%。SwiftShader 参考的对应结果为 0.1911/255 和 0.1383%。 [Three.js Forest House 样例](https://threejs.org/examples/webgl_loader_gltf_avif.html)

### glTF KTX2 纹理

`ModelLoader` 在 glTF 或 GLB 声明 `KHR_texture_basisu` 时选用压缩图像。支持 ETC1S/BasisLZ 和 UASTC，也支持附加 Zstandard 超压缩的 UASTC。通过原有局部路径、数据 URI 或 GLB bufferView 加载，沿用材质指定的颜色空间、UV 变换和过滤。应用也可以用 `Texture::Load()` 打开独立的 2D Basis KTX2。 [KHR_texture_basisu 规范](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_texture_basisu)

三后端上传原始 mip 层并复用常驻的 GPU 纹理。无 mip 过滤的采样器只解码基础层。当前上传格式为 RGBA8。Basis Universal v2.50 与 Zstandard v1.6.0 解码器随库静态编译，运行时无需独立库。 [Basis Universal v2.50](https://github.com/BinomialLLC/basis_universal/releases/tag/v2_50) [Zstandard v1.6.0](https://github.com/meta/zstd/releases/tag/v1.6.0)

```sh
python3 benchmark/run-clean.py -m release -- sh -ec '
    xmake build render_tests
    xmake run render_tests --backend=metal --basis-textures --output="$NXR_TEST_RUN_DIR/basis.ppm"
    node benchmark/tests/three-reference.mjs "$1" --basis-textures \
        benchmark/tests/assets/gltf-basis-textures.gltf "$NXR_TEST_RUN_DIR/basis.ppm"
' nxr-basis /path/to/three-r187
```

夹具覆盖 ETC1S、UASTC 和带 Zstandard 的同一份 UASTC。每张纹理同时绘制基础层和缩小后的采样结果。原生测试检查扩展纹理选择、六个 mip 层、贴图变换共享以及三种后端的原始 mip 层上传。浏览器参考使用 r187 的 `KTX2Loader` 和 RGBA8 转码。在 macOS，三后端对 ANGLE Metal 参考的平均 RGB 误差均为 0.0000/255，对 SwiftShader 参考均为 0.0307/255。测试贴图来自固定版本的 Three.js。 [ETC1S 贴图](https://github.com/mrdoob/three.js/blob/r187/examples/textures/ktx2/2d_etc1s.ktx2) [UASTC 贴图](https://github.com/mrdoob/three.js/blob/r187/examples/textures/ktx2/2d_uastc.ktx2)

### glTF Meshopt 压缩

`ModelLoader` 可直接读取 glTF 和 GLB 中的 `EXT_meshopt_compression` 和 `KHR_meshopt_compression`。支持顶点流、三角形索引及通用索引序列，保留压缩的蒙皮、Morph 和动画数据。支持 OCTAHEDRAL、QUATERNION、EXPONENTIAL 滤镜，以及 KHR 的 COLOR 滤镜。压缩数据在读取 accessor 前解码，同一个 bufferView 只解码一次。 [EXT 规范](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Vendor/EXT_meshopt_compression) [KHR 规范](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_meshopt_compression)

Meshopt v1.0 的三个编解码实现随 NXR 静态构建，应用无需安装独立解码库。原始的 `indexcodec.cpp`、`vertexcodec.cpp`、`vertexfilter.cpp` 在项目中使用 `.cc` 后缀，符号带 NXR 前缀以免与宿主的 meshoptimizer 冲突。加载器跳过仅作回退的外部数据，单个模型的 Meshopt 解码数据上限为 512 MiB。 [meshoptimizer v1.0 源码和许可证](https://github.com/zeux/meshoptimizer/tree/v1.0)

```sh
python3 benchmark/run-clean.py -m release -- sh -ec '
    xmake build render_tests
    xmake run render_tests --backend=metal --meshopt --output="$NXR_TEST_RUN_DIR/rest.ppm"
    xmake run render_tests --backend=metal --meshopt-animated --output="$NXR_TEST_RUN_DIR/animated.ppm"
    node benchmark/tests/three-reference.mjs "$1" --meshopt benchmark/tests/assets/meshopt-khr.glb \
        "$NXR_TEST_RUN_DIR/rest.ppm" "$NXR_TEST_RUN_DIR/animated.ppm"
' nxr-meshopt /path/to/three-r187
```

添加 `--meshopt-ext` 可采集 EXT 的文本 glTF，并将浏览器参考资产改为 `meshopt-ext.gltf`。原生测试将两种扩展与独立解码的未压缩资产逐像素比较，同时检查损坏码流和越界的稀疏索引。浏览器使用 r187 的 Meshopt 解码器。参考脚本用已解码的 bufferView 重建交错稀疏位置，修正 r187 复制该 accessor 时丢失步幅的问题。

### glTF 漫反射粗糙度和凹凸

`ModelLoader` 读取 Three.js r187 支持的 `KHR_materials_diffuse_roughness` 和 `EXT_materials_bump`。漫反射粗糙度用 EON 模型计算直射和 IBL，可用 `diffuse_roughness_` 单独调整，镜面高光仍由 `roughness_` 控制。凹凸通过 `bump_map_` 和 `bump_scale_` 扰动法线。材质同时绑定法线贴图时，沿用 r187 的法线贴图优先规则。 [EON 论文](https://jcgt.org/published/0014/01/06/) [Three.js r187 GLTFLoader](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/loaders/GLTFLoader.js)

两种贴图都以线性红通道采样，保留各自的 TEXCOORD、`KHR_texture_transform`、滤波和寻址。引用同一带相同采样状态的纹理时共享解码结果。漫反射粗糙度与其他 PBR 数据贴图共用已有 GPU 绑定。

```sh
python3 benchmark/run-clean.py -m release -- sh -ec '
    xmake build render_tests
    xmake run render_tests --backend=metal --rough-diffuse --output="$NXR_TEST_RUN_DIR/direct.ppm"
    xmake run render_tests --backend=metal --rough-diffuse-ibl --output="$NXR_TEST_RUN_DIR/ibl.ppm"
    node benchmark/tests/three-reference.mjs "$1" --rough-diffuse benchmark/tests/assets/gltf-rough-diffuse.gltf \
        "$NXR_TEST_RUN_DIR/direct.ppm" "$NXR_TEST_RUN_DIR/ibl.ppm"
' nxr-rough-diffuse /path/to/three-r187
```

在 `--rough-diffuse` 或 `--rough-diffuse-ibl` 后添加 `--rough-diffuse-glb` 可改用同名 GLB。画面对照用 r187 的 UV 旋转约定。应用的默认加载入口使用 Khronos 的 `KHR_texture_transform` 矩阵。

macOS Apple M4 上，六块材质样片分别在直射光和棚拍 IBL 下通过逐区域对照。Metal、ANGLE GLES 和 Vulkan/MoltenVK 相互之间的最大单通道差异为 1/255。相较 Three.js r187，ANGLE Metal 的最大单通道误差为 1/255，SwiftShader 为 2/255。原生回归还检查红通道、数据贴图合图、法线贴图优先级，以及凹凸开启前后的深度一致性。

### OBJ 与 MTL 画面对照

随测试提交的六张材质卡覆盖基础色、高光、发光、法线、凹凸、置换和绿色通道透明贴图。置换卡省略了法线，用来验证加载时生成的三角形法线。真实资产使用 Three.js r187 的 `male02.obj`、配套 MTL 和三张 JPEG，保留 5,004 个三角形并复用三张底层纹理。参考脚本核验全部输入文件的 SHA-256，并按角色的头部、上身、下身和整个前景分别比较颜色。 [Three.js r187 原版 OBJ 资产目录](https://github.com/mrdoob/three.js/tree/r187/examples/models/obj/male02)

在 macOS Apple M4 上，三个后端的材质卡与 Chrome ANGLE Metal、SwiftShader 参考相比，单通道最大误差为 1/255。真实角色前景的平均 RGB 误差最高为 0.0519/255，前景中误差超过 8/255 的像素最多占 0.0903%。

```sh
obj_dir="$reference_dir/male02"
mkdir -p "$obj_dir"
for file in male02.obj male02.mtl 01_-_Default1noCulling.JPG \
    male-02-1noCulling.JPG orig_02_-_Defaul1noCulling.JPG; do
    curl -fL "https://cdn.jsdelivr.net/gh/mrdoob/three.js@r187/examples/models/obj/male02/$file" \
        -o "$obj_dir/$file"
done

xmake run render_tests --backend=metal --obj="$obj_dir/male02.obj" \
    --output="$reference_dir/male02-metal.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" --obj "$obj_dir/male02.obj" \
    "$reference_dir/male02-metal.ppm"
```

将两个命令的 OBJ 路径改为 `benchmark/tests/assets/obj-materials.obj` 可验收六张材质卡。也可以为每个用例在同一次浏览器比较中提供三个后端的 PPM。

使用 `benchmark/tests/assets/obj-primitives.obj` 对照五段线、四个映射点精灵和三角形深度遮挡，使用 `benchmark/tests/assets/obj-vertex-cloud.obj` 对照纯顶点点云。macOS 上三个后端的两个夹具均与 ANGLE Metal 参考逐字节一致。SwiftShader 的点云逐字节一致，折线夹具仅在允许的两个线端有覆盖差异，精灵的单通道误差不超过 2/255。原生回归还检查同组混合拓扑、相对索引、续行、顶点色和错误行号。

### FBX 骨骼动画画面对照

使用 Three.js 的 `Samba Dancing.fbx` 样例，在固定相机和无光照材质下对比 `mixamo.com` 剪辑的 0.45、1.25 和 2.1 秒。另有 ASCII 夹具验证带轴心的变换、完整欧拉旋转、剪辑裁剪和独立表情权重。

```sh
curl -fL 'https://threejs.org/examples/models/fbx/Samba%20Dancing.fbx' \
    -o "$reference_dir/Samba Dancing.fbx"
xmake run viewer --model="$reference_dir/Samba Dancing.fbx" --clip=mixamo.com
for pose in 0.45 1.25 2.1; do
    xmake run render_tests --backend=metal --fbx-animation="$reference_dir/Samba Dancing.fbx" \
        --pose="$pose" --output="$reference_dir/fbx-samba-$pose.ppm"
done
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --fbx-animation "$reference_dir/Samba Dancing.fbx" \
    "$reference_dir/fbx-samba-0.45.ppm" "$reference_dir/fbx-samba-1.25.ppm" \
    "$reference_dir/fbx-samba-2.1.ppm"
```

### FBX BlendShape 画面对照

`morph_test.fbx` 是 Three.js r187 自带的 Blender 二进制样例。固定线性颜色和相机后，对照 `Key 1` 在 0%、50% 和 100% 时的形状。FBX 四边形按参考的耳裁剪顺序切分，使各姿态使用相同的对角线。macOS 的 Metal、ANGLE GLES 和 Vulkan 输出与 Chromium 的 ANGLE Metal 参考逐字节相同。SwiftShader 参考的最差整帧平均 RGB 误差为 0.0069/255。渐进形状与法线位移另用独立烘焙的网格验证。 [Three.js r187 FBXLoader](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/loaders/FBXLoader.js)

```sh
curl -fL https://cdn.jsdelivr.net/gh/mrdoob/three.js@r187/examples/models/fbx/morph_test.fbx \
    -o "$reference_dir/morph_test.fbx"
for weight in 0 0.5 1; do
    xmake run render_tests --backend=metal --fbx-morph="$reference_dir/morph_test.fbx" \
        --pose="$weight" --output="$reference_dir/fbx-$weight.ppm"
done
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --fbx-morph "$reference_dir/morph_test.fbx" \
    "$reference_dir/fbx-0.ppm" "$reference_dir/fbx-0.5.ppm" "$reference_dir/fbx-1.ppm"
```

### 清漆画面对照

`gltf-clearcoat.gltf` 使用相同曲面法线和底层材质对照裸底层、均匀清漆和带三张贴图的清漆。原生测试分别验证移除任一贴图都会改变出光，并检查清漆与阴影、透射共用时的行为。对照脚本在同一资产上比较直射光与 IBL，使用相同的逐区阈值。

```sh
xmake run render_tests --backend=metal --clearcoat --output="$reference_dir/coat-direct.ppm"
xmake run render_tests --backend=metal --clearcoat-ibl --output="$reference_dir/coat-ibl.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --clearcoat benchmark/tests/assets/gltf-clearcoat.gltf "$reference_dir/coat-direct.ppm" "$reference_dir/coat-ibl.ppm"
```

切换后端后，可按每个后端 `直射、IBL` 的顺序把两张 PPM 加到同一条对照命令中。

在 macOS Apple M4 上，Metal、GLES/ANGLE 和 Vulkan/MoltenVK 均通过 Three.js r187 的 ANGLE Metal 与 SwiftShader 两套参考。逐区域最差平均 RGB 误差为 0.1041/255，单通道差超过 8/255 的像素占比最高为 0.0233%。

### glTF 各向异性画面对照

`gltf-anisotropy.gltf` 对照各向同性、均匀拉丝、带 UV1 方向贴图且叠加清漆的材质，以及从法线贴图 UV 推导切线的材质。逐区域校验直射光和棚拍 IBL。原生测试另验证蓝通道为零时恢复各向同性。Three.js r187 在非正交切线框架中仍会为这种纹素计算各向异性 GGX，因此浏览器对照的派生切线样本保留最小非零强度。

```sh
xmake run render_tests --backend=metal --anisotropy --output="$reference_dir/brush-direct.ppm"
xmake run render_tests --backend=metal --anisotropy-ibl --output="$reference_dir/brush-ibl.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --anisotropy benchmark/tests/assets/gltf-anisotropy.gltf \
    "$reference_dir/brush-direct.ppm" "$reference_dir/brush-ibl.ppm"
```

### glTF 薄膜虹彩画面对照

`gltf-iridescence.gltf` 覆盖裸介质、恒定膜厚、叠加清漆和各向异性的独立贴图，以及复用同一源图的金属薄膜。原生回归也检查零膜厚、递减膜厚范围、独立寻址、mip 采样，以及薄膜与透射同时启用时的背板颜色和覆盖率。

```sh
xmake run render_tests --backend=metal --iridescence --output="$reference_dir/film-direct.ppm"
xmake run render_tests --backend=metal --iridescence-ibl --output="$reference_dir/film-ibl.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --iridescence benchmark/tests/assets/gltf-iridescence.gltf \
    "$reference_dir/film-direct.ppm" "$reference_dir/film-ibl.ppm"
```

### glTF 织物光泽画面对照

`gltf-sheen.gltf` 使用同一折叠曲面，对照普通底材、均匀织物、与虹彩和各向异性叠加的织物，以及共享一张 RGBA 源图的材质。原生回归也验证独立 UV、sRGB 解码、Alpha 粗糙度和遮蔽对环境光的作用。

```sh
xmake run render_tests --backend=metal --sheen --output="$reference_dir/sheen-direct.ppm"
xmake run render_tests --backend=metal --sheen-ibl --output="$reference_dir/sheen-ibl.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --sheen benchmark/tests/assets/gltf-sheen.gltf \
    "$reference_dir/sheen-direct.ppm" "$reference_dir/sheen-ibl.ppm"
```

### glTF 玻璃色散画面对照

`gltf-dispersion.gltf` 使用条纹背板对照普通玻璃、清晰色散、带非均匀缩放的磨砂玻璃，以及叠加清漆和独立厚度 UV 的玻璃。浏览器对照使用相同的透视相机和线性半浮点背板，逐块验证玻璃内部，同时用整帧阈值检查轮廓。原生回归用三个单 IOR 画面验证默认八位背板上的各颜色通道，并用透明裁剪背板验收正交平行光线的覆盖率。Three.js r187 在正交相机下也按相机位置计算透射方向。

```sh
xmake run render_tests --backend=metal --dispersion --output="$reference_dir/spectrum.ppm"
xmake run render_tests --backend=metal --dispersion-off --output="$reference_dir/no-spectrum.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --dispersion benchmark/tests/assets/gltf-dispersion.gltf \
    "$reference_dir/spectrum.ppm" "$reference_dir/no-spectrum.ppm"
```

### glTF 多套 UV 与半透明画面对照

`gltf-alpha-uv.gltf` 同时使用 UV0 到 UV3，覆盖旋转、非均匀缩放、平移、UV 覆盖选择，以及独立的基础色 Alpha 和自发光贴图。对照按每个后端的原始不透明度和 50% 根节点不透明度顺序传入画面。原生回归同时读回 Alpha，验证淡出后的覆盖率。

```sh
xmake run render_tests --backend=metal --gltf-uv --output="$reference_dir/uv-authored.ppm"
xmake run render_tests --backend=metal --gltf-uv-faded --output="$reference_dir/uv-faded.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --gltf-uv benchmark/tests/assets/gltf-alpha-uv.gltf "$reference_dir/uv-authored.ppm" "$reference_dir/uv-faded.ppm"
```

验收 Khronos 路径时，采集命令加 `--khronos-uv`，对照命令改用 `--gltf-uv-spec`。这组参考在 WebGL 绘制前应用 Khronos 的旋转矩阵。原版 r187 对照保留加载器生成的矩阵。

### glTF 法线贴图与镜像切线

Khronos 的 `NormalTangentTest.glb` 验证运行时从 UV 推导的切线，`NormalTangentMirrorTest.glb` 验证导入的切线和镜像 UV 的正负副切线符号。保留模型的 PBR 纹理和双面设定，分别采集正面与背面。直射光对照使用两盏颜色不同的方向光，环境光对照使用冷色天空和暖色地面形成可辨认的地平线反射。 [Normal-Tangent Test](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/main/Models/NormalTangentTest) [Normal-Tangent Mirror Test](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/main/Models/NormalTangentMirrorTest)

```sh
python3 benchmark/run-clean.py -m release -- sh -ec '
    xmake build render_tests
    for mode in directional ibl; do
        comparison=--normal-tangent
        lighting=
        if [ "$mode" = ibl ]; then
            comparison=--normal-tangent-ibl
            lighting=--normal-tangent-ibl
        fi
        xmake run render_tests --backend=metal --normal-tangent="$2" $lighting \
            --output="$NXR_TEST_RUN_DIR/front.ppm"
        xmake run render_tests --backend=metal --normal-tangent="$2" $lighting \
            --normal-tangent-back --output="$NXR_TEST_RUN_DIR/back.ppm"
        NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs "$1" "$comparison" \
            "$2" "$NXR_TEST_RUN_DIR/front.ppm" "$NXR_TEST_RUN_DIR/back.ppm"
    done
' nerion-normal /path/to/three-r187 /path/to/NormalTangentMirrorTest.glb
```

环境镜面反射的遮蔽系数随视角与粗糙度变化。贴图里的漫反射遮蔽值用于环境漫反射、清漆和织物光泽。 [Three.js r187 AO 着色器](https://github.com/mrdoob/three.js/blob/r187/src/renderers/shaders/ShaderChunk/aomap_fragment.glsl.js)

在 macOS Apple M4 上，Metal、ANGLE GLES 和 MoltenVK 三后端各采集两个模型的正反面。相对 Three.js r187 的 ANGLE Metal 参考，直射光和地平线环境光的最大整帧平均 RGB 误差分别为 `0.0305/255` 和 `0.0792/255`。对应的 SwiftShader 参考误差分别为 `0.0654/255` 和 `0.0987/255`。两套参考共通过 48 次画面对照。

### 无光照 Alpha 与单双面画面对照

`gltf-unlit-alpha.gltf` 对照三种 Alpha 模式、裁剪边界等于阈值的情况、单双面和镜像网格。原生测试同时读回 Alpha，验证裁剪后的淡出以及有贴图和无贴图的阴影覆盖。macOS 上的三个后端在该场景中与 Three.js r187 的 SwiftShader、ANGLE Metal 参考逐像素一致。

```sh
xmake run render_tests --backend=metal --unlit-alpha --output="$reference_dir/unlit-alpha.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --unlit-alpha benchmark/tests/assets/gltf-unlit-alpha.gltf "$reference_dir/unlit-alpha.ppm"
```

### 顶点色与自发光画面对照

`gltf-vertex-colors.gltf` 覆盖归一化 RGB 渐变、稀疏 RGBA 裁剪、带贴图的 PBR、以及同时蒙皮和 Morph 的两种材质。原生回归将插值后的 Alpha 裁剪结果与实际截断的几何比较，并检查两者的阴影。关闭直接光的额外读回确认 `KHR_materials_emissive_strength` 在线性空间应用，自发光贴图与基础色顶点颜色可独立叠加。 [KHR_materials_emissive_strength](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_materials_emissive_strength)

```sh
xmake run render_tests --backend=metal --vertex-colors --output="$reference_dir/colors-rest.ppm"
xmake run render_tests --backend=metal --vertex-colors-animated --output="$reference_dir/colors-animated.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --vertex-colors benchmark/tests/assets/gltf-vertex-colors.gltf "$reference_dir/colors-rest.ppm" "$reference_dir/colors-animated.ppm"
```

### glTF 三角带与三角扇

glTF 和 GLB 支持 `TRIANGLES`、`TRIANGLE_STRIP`、`TRIANGLE_FAN`。加载时将三角带和三角扇展开为显式三角索引，原有顶点、UV、颜色、骨骼和 Morph 流继续由各后端复用。夹具涵盖隐式索引、稀疏索引、重复连接点、单面裁剪、UV1 贴图以及骨骼与 Morph 叠加。 [glTF 图元拓扑](https://github.com/KhronosGroup/glTF/blob/main/specification/2.0/Specification.adoc#topology-and-connectivity)

```sh
xmake run render_tests --backend=metal --gltf-triangle-modes --output="$reference_dir/modes-rest.ppm"
xmake run render_tests --backend=metal --gltf-triangle-modes-animated --output="$reference_dir/modes-posed.ppm"
xmake run render_tests --backend=metal --gltf-triangle-modes-back --output="$reference_dir/modes-back.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" --gltf-triangle-modes \
    benchmark/tests/assets/gltf-triangle-modes.gltf "$reference_dir/modes-rest.ppm" \
    "$reference_dir/modes-posed.ppm" "$reference_dir/modes-back.ppm"
```

采集 GLB 时给原生命令加上 `--triangle-modes-glb`，并将浏览器对照的资产参数改为 `benchmark/tests/assets/gltf-triangle-modes.glb`。

### glTF 线段、折线和闭合线

`LINES`、`LINE_STRIP` 和 `LINE_LOOP` 导入为 `XOS::Nerion::Line`。三个后端原生绘制一物理像素线宽，支持顶点色、贴图、Alpha 裁剪、混合、位置 Morph 和深度写入。闭合线在导入时追加起点索引。应用也可用 `Geometry(PrimitiveTopology::LINE_STRIP, vertices)` 生成折线并通过 `scene.Add` 加入场景。设置 `line->cast_shadow_` 可投射阴影。 [Three.js r187 LineBasicMaterial](https://github.com/mrdoob/three.js/blob/r187/src/materials/LineBasicMaterial.js)

```sh
xmake run render_tests --backend=metal --gltf-lines --output="$reference_dir/lines-rest.ppm"
xmake run render_tests --backend=metal --gltf-lines-animated --output="$reference_dir/lines-posed.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" --gltf-lines \
    benchmark/tests/assets/gltf-lines.gltf "$reference_dir/lines-rest.ppm" "$reference_dir/lines-posed.ppm"
```

采集 GLB 时增加 `--lines-glb` 并传入 `benchmark/tests/assets/gltf-lines.glb`。参考脚本将资产的 Alpha 裁剪阈值传给原版 r187 线材质着色器，补齐其 Uniform 更新。若需原样参考，使用 `--gltf-lines-stock` 和 `NXR_REFERENCE_PPM` 单独采集。跨 API 的线端点规则允许夹具指定像素有覆盖差异，其余像素限制在单通道 1/255。 [Three.js r187 线材质 Uniform 更新](https://github.com/mrdoob/three.js/blob/r187/src/renderers/webgl/WebGLMaterials.js)

### glTF 内置灯光

`ModelLoader` 加载 glTF 或 GLB 后，将 `asset.scene_` 加入 `Scene` 即可启用 `KHR_lights_punctual` 中的方向光、点光和聚光灯。灯光继承节点及其祖先的变换和动画，保留线性颜色、强度、距离及内外锥角。引用同一灯光定义的多个节点拥有独立的灯光实例。可按灯光名称查找实例，再按场景需要开启阴影。 [Khronos KHR_lights_punctual](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_lights_punctual) [Three.js r187 GLTFLoader](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/loaders/GLTFLoader.js)

以下命令对照 Three.js r187 的初始姿态和 0.75 秒姿态。使用 `--punctual-glb` 时同步把参考资产换成 `gltf-punctual.glb`。测试自动比对两种模型容器的像素。macOS Apple M4 上的 Metal、ANGLE GLES 和 Vulkan/MoltenVK 与原版 Three.js r187 对照时，ANGLE Metal 和 SwiftShader 的单通道最大误差均为 1/255。

```sh
python3 benchmark/run-clean.py -m release -- sh -ec '
    xmake build render_tests
    xmake run render_tests --backend=metal --gltf-punctual --output="$NXR_TEST_RUN_DIR/rest.ppm"
    xmake run render_tests --backend=metal --gltf-punctual-animated --output="$NXR_TEST_RUN_DIR/posed.ppm"
    node benchmark/tests/three-reference.mjs "$1" --gltf-punctual \
        benchmark/tests/assets/gltf-punctual.gltf "$NXR_TEST_RUN_DIR/rest.ppm" "$NXR_TEST_RUN_DIR/posed.ppm"
' nxr-gltf-lights /path/to/three-r187
```

### glTF 内置相机

从 `ModelAsset::cameras_` 选一台相机后即可交给 `SceneView`。相机按文件定义顺序排列，共用同一镜头的额外节点实例排在后面。镜头保留透视或正交参数，姿态跟随节点层级和动画，包括绕视轴旋转。默认场景以外的镜头定义可作为独立相机使用。请让资产和场景在 View 使用期间保持存活。 [Khronos glTF 相机规范](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#cameras)

```cpp
const auto asset = XOS::Nerion::ModelLoader{}.Load("shot.glb");
XOS::Nerion::Scene scene;
scene.Add(asset.scene_);
XOS::Nerion::SceneView view{scene, *asset.cameras_.at(0)};
```

未指定透视宽高比时使用 View 的宽高比。固定比例的镜头可放在相同宽高比的 View 中，也可通过 `PerspectiveCamera::SetAspectRatio(std::nullopt)` 改为跟随 View。省略 `zfar` 时，几何使用无限远面。使用归一化深度的后处理仍采用有限参考距离。

基准使用同一个资产对照透视静帧、动画机位、正交和方形 View 的无限远透视，并另外检查有限远面会裁剪掉的远处几何。macOS Apple M4 的 Metal、ANGLE GLES 和 Vulkan/MoltenVK 在四种画面上均与 Three.js r187 ANGLE Metal 逐像素一致。SwiftShader 的正交画面有 6 个轮廓覆盖像素不同，其余像素一致。用 `--camera-glb` 可切换到二进制容器。

```sh
python3 benchmark/run-clean.py -m release -- sh -ec '
    xmake build render_tests
    xmake run render_tests --backend=metal --gltf-camera --output="$NXR_TEST_RUN_DIR/rest.ppm"
    xmake run render_tests --backend=metal --gltf-camera-animated --output="$NXR_TEST_RUN_DIR/animated.ppm"
    xmake run render_tests --backend=metal --gltf-camera-ortho --output="$NXR_TEST_RUN_DIR/ortho.ppm"
    xmake run render_tests --backend=metal --gltf-camera-open --output="$NXR_TEST_RUN_DIR/open.ppm"
    node benchmark/tests/three-reference.mjs "$1" --gltf-cameras benchmark/tests/assets/gltf-cameras.gltf \
        "$NXR_TEST_RUN_DIR/rest.ppm" "$NXR_TEST_RUN_DIR/animated.ppm" \
        "$NXR_TEST_RUN_DIR/ortho.ppm" "$NXR_TEST_RUN_DIR/open.ppm"
' nxr-gltf-cameras /path/to/three-r187
```

### 相机分块与镜头偏移

透视和正交相机都支持 `SetViewOffset(fullWidth, fullHeight, x, y, width, height)`。坐标以完整画面的左上角为原点，允许小数坐标和画面外的边距。子投影会铺满各自的 `SceneView`。把多个 View 放在对应的布局位置，就能合成一幅完整画面。 [Three.js r187 透视相机](https://github.com/mrdoob/three.js/blob/r187/src/cameras/PerspectiveCamera.js) · [Three.js r187 正交相机](https://github.com/mrdoob/three.js/blob/r187/src/cameras/OrthographicCamera.js)

```cpp
XOS::Nerion::PerspectiveCamera left, right;
left.SetViewOffset(1600, 900, 0, 0, 800, 900);
right.SetViewOffset(1600, 900, 800, 0, 800, 900);

XOS::Nerion::ViewGroup root;
root.Add(XOS::Nerion::SceneView{scene, left}).SetBounds({0, 0, 800, 900});
root.Add(XOS::Nerion::SceneView{scene, right}).SetBounds({800, 0, 800, 900});
const auto image = renderer.RenderToImage(root, {1600, 900});
```

`ClearViewOffset()` 恢复全幅投影。透视相机会保留设置分块时的完整画面宽高比，用 `SetAspectRatio(std::nullopt)` 可恢复跟随 View。`SetFilmGauge(32)` 和 `SetFilmOffset(2.5f)` 可水平偏移透视镜头，单位一致时会与分块和缩放叠加。

透视相机支持用镜头焦距设置视场角。`SetFocalLength(28, aspect)` 设定 28 mm 焦距，`FocalLength(aspect)` 用同一宽高比反向换算，`EffectiveFov()` 返回结合缩放的全幅垂直视场角。`ViewBounds()` 和 `ViewSize()` 查询指定距离处的实际取景范围，包含镜头偏移和分块。相机跟随 View 时，传入该 View 的宽高比。 [Three.js r187 PerspectiveCamera](https://github.com/mrdoob/three.js/blob/r187/src/cameras/PerspectiveCamera.js)

原生测试将四个不等尺寸的 View 拼接后与同一台相机一次绘制的全幅图比较。macOS Apple M4 上，Metal、ANGLE GLES、Vulkan/MoltenVK 与 Three.js r187 的 ANGLE Metal 参考逐像素一致。SwiftShader 参考有 2 个轮廓覆盖像素不同，其余像素一致。将下面的 `--backend=metal` 换成已启用的 `gles` 或 `vulkan` 可采集对应后端的画面。

```sh
python3 benchmark/run-clean.py -m release -- sh -ec '
    xmake build render_tests
    xmake run render_tests --backend=metal --camera-view-offset --output="$NXR_TEST_RUN_DIR/camera.ppm"
    node benchmark/tests/three-reference.mjs "$1" --camera-view-offset "$NXR_TEST_RUN_DIR/camera.ppm"
' nxr-camera-offset /path/to/three-r187
```

### 世界空间精灵

`Sprite` 跟随场景节点和父级变换，并始终面向当前相机。用 `scale_` 设置宽高，用 `center_` 设置锚点，用 `material_.rotation_` 在相机平面内旋转。所有精灵共用一个索引矩形，三个后端复用现有的材质贴图、深度和合成管线。[Three.js r187 Sprite](https://github.com/mrdoob/three.js/blob/r187/src/objects/Sprite.js)

```cpp
using namespace XOS::Nerion;

SpriteMaterial material;
material.map_ = Texture::Load("marker.png");
material.size_attenuation_ = false;
material.depth_write_ = false;
auto marker = std::make_shared<Sprite>(material);
marker->position_.Set(0, 1.2f, 0);
marker->scale_.Set(0.15f, 0.1f, 1);
marker->center_ = {0.5f, 0.0f};
scene.Add(marker);
```

关闭 `size_attenuation_` 后，透视相机下的投影尺寸与距离无关。设置 `alpha_map_` 可用独立贴图的绿色通道控制透明度，`alpha_test_` 控制裁剪。默认启用透明混合、深度写入和场景雾。用 `render_tests --sprites --output=sprites.ppm` 采集正面正交、透视和斜向正交三种视角，然后传给 `three-reference.mjs /path/to/three-r187 --sprites sprites.ppm` 对照。

### 网格深度材质

`MeshDepthMaterial` 使用相机投影深度绘制网格。`DepthPacking::BASIC` 以灰度显示，近处白、远处黑。`RG`、`RGB` 和 `RGBA` 把深度编码到字节通道。材质支持基础色贴图 Alpha、独立的绿色通道 Alpha 贴图、裁剪阈值、顶点置换、骨骼、Morph 和线框。[Three.js r187 MeshDepthMaterial](https://github.com/mrdoob/three.js/blob/r187/src/materials/MeshDepthMaterial.js)

```cpp
using namespace XOS::Nerion;

MeshDepthMaterial material;
material.depth_packing_ = DepthPacking::RGBA;
auto mesh = std::make_shared<Mesh>(geometry, material);
scene.Add(mesh);

const PostCapture depth;
SceneView view{scene, camera};
view.SetPostEffects({PostEffect::Save(depth)});
renderer.SetOutputTransform({});
static_cast<void>(renderer.RenderToImage(view, {640, 480}));
Image depthBytes = renderer.CaptureToImage(depth);
```

打包深度时使用线性 RGBA8 View，把 `Save` 放在画面滤镜和色调映射之前。用 `CaptureToImage` 读取原始通道，因为 RGBA 模式的 Alpha 是深度数据。用 `render_tests --depth-material --output=depth.ppm` 采集正交和透视相机的四种编码，再用 `three-reference.mjs /path/to/three-r187 --depth-material depth.ppm` 对照。

### 透明阴影接收面

`ShadowMaterial` 适合把三维物体的影子叠到照片、摄像头画面或下层 View 上。材质默认是黑色，光照区域完全透明。设置 `color_` 和 `opacity_` 可以给阴影着色并调整浓度。场景、灯光、投影体和接收面的阴影开关仍各自生效。[Three.js r187 ShadowMaterial](https://github.com/mrdoob/three.js/blob/r187/src/materials/ShadowMaterial.js)

```cpp
XOS::Nerion::ShadowMaterial shadow;
shadow.opacity_ = 0.35f;
shadow.depth_write_ = false;
auto receiver = std::make_shared<XOS::Nerion::Mesh>(
    XOS::Nerion::Geometry::Plane(6, 4), shadow);
receiver->receive_shadow_ = true;
scene.Add(receiver);
```

默认开启深度写入，即使某个片元的阴影覆盖率为零也会写入深度。像上例那样关闭深度写入，可让接收面背后的半透明对象继续参与合成。用 `render_tests --shadow-material --output=shadow.ppm` 验证两盏灯的重叠区域和 Alpha，再将图片传入 `three-reference.mjs /path/to/three-r187 --shadow-material shadow.ppm` 对照。

macOS Apple M4 上，Metal、GLES/ANGLE 和 Vulkan/MoltenVK 在该场景与 Three.js r187 的 ANGLE Metal 参考逐像素一致。SwiftShader 的下方硬阴影边界有一行因取样规则产生差异，其余像素的单通道误差至多为 1/255。三个原生后端之间检查整帧。

### 几何绘制范围

用 `geometry->SetDrawRange(first, count)` 选择连续的索引、顶点、点云记录或粗线实例。同一份 Geometry 的所有对象共享该设置，下一次 View 更新会读取新范围。GPU 顶点、索引和 Morph 缓冲继续复用。线框随原三角形范围选择边，闭合折线会连接选中段的首尾，阴影和离屏几何处理也使用同一范围。 [Three.js r187 BufferGeometry](https://github.com/mrdoob/three.js/blob/r187/src/core/BufferGeometry.js#L331-L342)

```cpp
geometry->SetDrawRange(120, 60);
geometry->SetDrawRange(0);
```

如果静态 TAA 已累积旧画面，改变范围后调用 `sceneView.ResetTaa()` 再更新 View。

```sh
xmake run render_tests --backend=metal --draw-range --output="$reference_dir/metal-draw-range.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --draw-range "$reference_dir/metal-draw-range.ppm"
xmake run render_tests --backend=metal --draw-range-bench
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" --draw-range-bench
```

macOS Apple M4 上，三个后端的网格与点云对照与 Chrome ANGLE Metal 的 Three.js r187 输出逐字节一致。768×512 百万点全量绘制的同进程交替测试中，绘制加读回中位数从 9.88 降至 3.79 ms（Metal）、17.56 降至 12.28 ms（GLES）、9.00 降至 3.49 ms（Vulkan）。两个相邻的 Three.js r187 基准分别测得 4.60 和 3.00 ms。原生点与四边形路径的百万点帧逐字节一致。

### 网格线框

对现有网格设置 `mesh->material_.wireframe_ = true`，即可绘制一物理像素宽的三角形边。把该字段设回 `false` 恢复实体表面。各后端首次绘制时缓存边索引，实心和线框共用原有顶点、UV、骨骼及 Morph 数据。不透明实例仍可批量提交。开启投影的网格会将边写入阴影图。 [Three.js r187 线框索引](https://github.com/mrdoob/three.js/blob/r187/src/renderers/webgl/WebGLGeometries.js)

用 `render_tests --wireframe --output=frame.ppm` 采集索引网格、顺序顶点网格、半透明共享边和实例化线框，再用 `three-reference.mjs /path/to/three-r187 --wireframe frame.ppm` 对照。macOS Apple M4 上，Metal、GLES/ANGLE、Vulkan/MoltenVK 与 r187 的 ANGLE Metal 参考逐像素一致。SwiftShader 参考有 4 个像素的通道差超过 8/255。

### 粗线和虚线

`XOS::Nerion::Line2` 默认按逻辑像素设置线宽。设置 `world_units_` 后用世界单位，透视相机下线宽会随距离缩小。实线使用圆端帽，虚线沿路径累计距离，经过折点时保留相位。线段几何可跨节点共享。Metal、GLES、Vulkan 和 D3D12 都以 GPU 实例绘制。 [Three.js r187 LineMaterial](https://github.com/mrdoob/three.js/blob/r187/examples/jsm/lines/LineMaterial.js)

```cpp
#include <nerion/renderable/line-2.h>

#include <memory>
#include <vector>

const std::vector<XOS::Nerion::PointVertex> points{{{-1, 0, 0}}, {{0, 1, 0}}, {{1, 0, 0}}};
XOS::Nerion::LineMaterial stroke;
stroke.width_ = 6;
stroke.antialias_ = true;
stroke.dashed_ = true;
stroke.dash_size_ = 0.25f;
stroke.gap_size_ = 0.125f;
scene.Add(std::make_shared<XOS::Nerion::Line2>(XOS::Nerion::Line2::CreateGeometry(points), stroke));
```

设置 `antialias_` 后，单采样 View 也能绘制平滑边缘。着色器计算线身的像素覆盖，积分圆端帽与平头虚线的边缘，随后使用预乘 Alpha 混合。像素线宽和世界线宽的连续路径在相邻线段间共享接边，避免内部端帽在实线和虚线上留下黑纹。该模式复用同一个 View 渲染目标，遵循 `depth_write_`，并与其他半透明对象一起排序。默认关闭，以保留 Three.js r187 单采样默认材质的像素覆盖。在启用 MSAA 的场景中可用 `alpha_to_coverage_` 将线条的 Alpha 转换成覆盖样本。粗线投影待验收。

独立的单采样屏幕粗线只扩张到像素方形在粗线轴向和法向上的投影范围，并留出光栅取整余量。圆帽使用八片积分。平头虚线将裁剪后的直边分解成梯形，直接计算线段矩形与像素方形的相交面积。多个短虚线周期落在同一像素时沿用相位积分。连续路径和 MSAA 保留共享边缘的覆盖范围。

`Line2` 会为单色、沿线深度恒定的独立屏幕实线自动复用四顶点着色管线。两端共用一次透视除法，顶点阶段计算投影长度、主轴和覆盖公式用到的倒数，供整条线段的片元复用。片元阶段直接求出每个积分片与圆帽轮廓相交的上下边界，沿用八个采样位置计算覆盖。满足同样条件的抗锯齿虚线也只提交四个顶点，通过通用管线插值虚线相位。

启用桌面 viewer 后运行 `xmake run viewer --fatline --backend=metal`。在透视场景里拖动鼠标环绕观察，按 W 切换像素线宽与世界线宽，按 D 切换实线与虚线。可用 `--fatline-overhead --fatline-world --fatline-dashed` 直接查看俯视虚线，或用 `--fatline-flat` 对照原始覆盖和单采样抗锯齿。 [Three.js Fat Lines 示例](https://threejs.org/examples/webgl_lines_fat.html)

下面的采集命令可以对 `metal`、`gles`、`vulkan` 和 `d3d12` 分别执行。基础夹具覆盖端帽、遮挡、双倍 DPR、虚线相位、透明叠加、透视与正交世界线宽，以及跨近裁剪面的线段。DPR 场景允许两行互换采样规则，同时验证线宽和边缘颜色。单采样抗锯齿夹具将每个像素与原版 Three.js r187 的 16 × 16 子像素积分比较，并独立检查 0.25 像素线宽、遮挡和透明 View 的 alpha。平头虚线还用 CPU 多边形裁剪核对不同方向和线宽的覆盖率。

```sh
xmake run render_tests --backend=metal --wide-lines --output="$reference_dir/metal-lines.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" --wide-lines \
    "$reference_dir/metal-lines.ppm"
xmake run render_tests --backend=metal --wide-lines-aa --output="$reference_dir/metal-lines-aa.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" --wide-lines-aa \
    "$reference_dir/metal-lines-aa.ppm"
```

性能基准用 `xmake run render_tests --backend=metal --wide-lines-bench=1000000` 提交一百万条独立线段。
它在 768 × 512 单采样目标上测量像素线宽实线、像素线宽虚线和世界线宽虚线，输出首次渲染与读回以及预热后的 p50 / p90。然后关闭抗锯齿测量一次，再用原来的着色器把全部线段移到屏幕外，最后测量空目标。三组测量保持读回尺寸一致，便于估计光栅化和片元处理、线段提交和顶点处理、固定读回各自的开销。使用 `--wide-lines-bench` 可采集 32,768 条较长粗线的像素覆盖负载。

在同一台 Mac 上，用 `NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs /path/to/three-r187 --wide-lines-bench=1000000` 测量 Three.js 的屏幕空间实线。浏览器与原生用相同的端点、相机、分辨率和 1.75 像素线宽，预热后各测 13 帧。比较时以 `screen solid` 项为准，包含各自的单采样着色和同步读回耗时。Three.js 使用原版 `alphaToCoverage`，Nerion 使用几何覆盖。像素误差由单采样抗锯齿夹具单独验收。

交互呈现直接由 GPU 合成并交给窗口系统。桌面样例可以用相同的百万线段、相机和 768 × 512 物理尺寸测量上屏路径，分别报告 `Render` 调用耗时和后端的 GPU 时间戳。该基准不读取像素，窗口呈现的等待时间计入 `Render` 调用耗时。把 `--profile-wide-lines` 换成 `--profile-wide-lines-dashed` 可测屏幕空间虚线。

```sh
xmake run viewer --backend=metal --profile-wide-lines --frames=120 \
    --fps=0 --cpu-budget=0 --gpu-budget=0
```

Three.js r187 的无读回对照用 WebGL GPU 时间戳测量同一场景的画布绘制。Nerion 窗口基准的 GPU 时间戳覆盖 View Tree 绘制及合成。浏览器和驱动需要支持 `EXT_disjoint_timer_query_webgl2`。

```sh
NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs /path/to/three-r187 \
    --wide-lines-gpu-bench
NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs /path/to/three-r187 \
    --wide-lines-gpu-bench-dashed
```

像素线宽和世界线宽的 `Line2` 都会自动跳过确定在 View 外的实例范围。几何构建时每 2,048 条保存一组端点边界，渲染时按线宽、抗锯齿和采样偏移扩展裁剪范围。世界线宽按着色器的眼空间扩张估算覆盖范围，经近裁剪面后仍使用同一组保守边界。相邻的可见范围合成一个提交，所有范围按原来的顺序读取同一份 GPU 缓冲，保留透明混合和虚线相位。设置 `line->frustum_culled_ = false` 可关闭实例裁剪。

独立屏幕空间实线走解析四边形路径时，三个后端都只上传两个位置，每实例的 GPU 顶点数据为 24 字节。按需使用端点颜色、虚线距离或接边数据的材质仍可从同一份几何生成完整顶点流。

局部可见基准将一百万条线段放进同一个 `Line2` 或 `LineSegments2`，分布在 16 个横向区域。相机只看到其中一段，两边用相同的 768 × 512 画面和同步 RGBA8 读回。原生基准要求裁剪开关前后的图像逐字节一致，然后分别报告耗时。输入按空间相邻顺序组织时，整组边界更容易被裁掉。

一次 Apple M4 对照中，局部可见负载的渲染加读回 p50 为 Metal 2.35 ms、GLES/ANGLE 2.23 ms、Vulkan/MoltenVK 1.70 ms 和 Three.js r187 8.70 ms。全可见负载分别为 15.05 ms、16.66 ms、12.99 ms 和 12.70 ms。每项在预热后采样 13 帧。

```sh
xmake run render_tests --backend=metal --wide-lines-cull-bench
NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs /path/to/three-r187 \
    --wide-lines-cull-bench
```

世界线宽基准沿用该场景的端点、颜色、相机和分辨率。默认分布在 16 个区域，加上 `=64` 分布在 64 个区域。原生版本逐帧比较全量和剔除后提交的 RGBA，并分别记录 CPU 场景计划、命令编码、GPU 渲染和含读回的整帧时间。Three.js 使用原版 `LineSegments2` 与单采样 `alphaToCoverage`，故边缘覆盖可能不同。GPU 时间戳与同步读回的整帧采样分别执行，导出 PPM 也在计时之后。

Apple M4 上用 Chrome 的 ANGLE Metal 对照 Three.js r187。每轮预热后测 13 帧，以下取三轮 p50 的中位数。64 区域下，Nerion 提交 32,768 条，三个后端的剔除开关前后各自逐字节匹配。GPU 时间为 Metal 1.05 ms、GLES/ANGLE 1.18 ms、Vulkan/MoltenVK 0.75 ms、Three.js 8.57 ms。含同步读回的整帧时间为 7.99、9.09、12.02、10.40 ms。16 区域下提交 131,072 条，GPU 时间分别为 3.88、4.23、2.93、8.47 ms。整帧采样包含读回和主机线程调度，实际窗口呈现直接使用 GPU 上的内容。两套抗锯齿实现的 RGB 平均通道差在 64 区域下为 `8.001/255`。

```sh
xmake run render_tests --backend=metal --wide-lines-world-cull-bench=64
NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs /path/to/three-r187 \
    --wide-lines-world-cull-bench=64
```

### 真实无光照贴图模型

`coffeeMug.glb` 使用 `KHR_materials_unlit`、内嵌 JPEG 和三线性 mipmap。参考脚本核验 Three.js r187 资产的 SHA-256，并使用相同的包围盒相机和线性颜色设置。 [Three.js r187 测试资产](https://cdn.jsdelivr.net/gh/mrdoob/three.js@r187/examples/models/gltf/coffeeMug.glb)

```sh
curl -fL https://cdn.jsdelivr.net/gh/mrdoob/three.js@r187/examples/models/gltf/coffeeMug.glb \
    -o "$reference_dir/coffeeMug.glb"
xmake run render_tests --backend=vulkan --unlit-model="$reference_dir/coffeeMug.glb" \
    --output="$reference_dir/vulkan-mug.ppm"
node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --model "$reference_dir/coffeeMug.glb" "$reference_dir/vulkan-mug.ppm"
```

### 真实 PBR 和骨骼动画模型

主测试资产是 Three.js r187 的 `Michelle.glb`。它有 28,106 个三角形、65 个关节和 `SambaDance` 动画，材质包含基色、金属度／粗糙度、法线和高光颜色贴图，还使用 `KHR_materials_ior` 与 `KHR_materials_specular`。脚本核验文件 SHA-256、材质数据和关节数量，固定采样 0.45、1.25 和 2.10 秒。 [Three.js r187 模型文件](https://github.com/mrdoob/three.js/blob/r187/examples/models/gltf/Michelle.glb)

```sh
curl -fL https://cdn.jsdelivr.net/gh/mrdoob/three.js@r187/examples/models/gltf/Michelle.glb \
    -o "$reference_dir/Michelle.glb"
NXR_REFERENCE_PPM="$reference_dir/Michelle.ppm" \
    node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --model "$reference_dir/Michelle.glb"
```

以上命令生成 `Michelle-0.ppm`、`Michelle-1.ppm` 和 `Michelle-2.ppm`，资产按需下载。Three.js 参考端的 `--model` 同样接受 r187 的 `Soldier.glb` 和 `RobotExpressive.glb`，分别覆盖多材质蒙皮和同一骨骼姿势下的面部 Morph。 [Soldier 示例](https://threejs.org/examples/#webgl_animation_skinning_blending) · [RobotExpressive 示例](https://threejs.org/examples/#webgl_animation_skinning_morph)

在原生截图时指定 `--skin-state=FILE`，再用 `NXR_COMPARE_SKIN_STATE=1` 启动对照。脚本先比较蒙皮网格名称、三角形索引、关节顺序与父子关系、逆绑定矩阵、顶点权重、动画矩阵和变形后的世界坐标。通过结构与姿态检查后，脚本才计算像素误差。可以提供一个或多个设备的截图，按设备分组，并在每组内按采样时间排列。

```sh
for pose in 0.45 1.25 2.10; do
    frame="$reference_dir/michelle-metal-$pose.ppm"
    xmake run render_tests --backend=metal --michelle="$reference_dir/Michelle.glb" \
        --pose="$pose" --output="$frame" --skin-state="$frame.skin"
done
NXR_COMPARE_SKIN_STATE=1 node benchmark/tests/three-reference.mjs "$reference_dir/node_modules/three" \
    --model "$reference_dir/Michelle.glb" "$reference_dir"/michelle-metal-{0.45,1.25,2.10}.ppm
```

同一检查也适用于 `--robot`，可以在 0.55 秒保持步态并切换 `--morph=Angry`。Draco 测试使用 `--draco` 和 `--draco-animated` 记录两帧，参考端使用 `--draco benchmark/tests/assets/gltf-draco.glb`。该夹具让同一网格的顶点先经 Morph 再蒙皮，并检查共享几何的另一个节点能保持独立姿态。

在 Apple M4 上，Metal、GLES/ANGLE 和 Vulkan/MoltenVK 各采集 Michelle 的三帧并与 Three.js r187 对照。九次检查均匹配 65 个关节、28,106 个三角形和 16,340 个顶点，变形后世界坐标最大误差小于 `7 × 10⁻⁷` 个场景单位，整帧最大平均 RGB 通道差为 `0.0026/255`。

### 玻璃龙画面对照

使用 Khronos Dragon Attenuation 的默认材质。它通过玻璃厚度和体积吸收产生琥珀色，并用背后的格布检验折射。NXR 的 `MeshStandardMaterial` 提供 `transmission`、`ior`、`thickness`、`attenuationColor`、`attenuationDistance` 及对应的透射和厚度贴图。启用透射的视图会复制该视图的已渲染不透明区域，以供玻璃采样。 [Khronos Dragon Attenuation](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/main/Models/DragonAttenuation)

下载该模型的原始 GLB 后，使用桌面 `viewer` 打开原生预览，或运行 `render_tests` 生成离屏帧。两个命令均可附加 `--opaque` 获取透射关闭时的同机位对照。

```sh
xmake run viewer --dragon=/path/to/DragonAttenuation.glb
xmake run render_tests --dragon=/path/to/DragonAttenuation.glb --output=/tmp/NXR-Dragon-glass.ppm
NXR_REFERENCE_PPM=/tmp/Three-Dragon.ppm \
    node benchmark/tests/three-reference.mjs /path/to/three-r187 --dragon /path/to/DragonAttenuation.glb
```

Three.js 参考生成的 `Three-Dragon-0.ppm` 开启玻璃透射，`Three-Dragon-1.ppm` 关闭透射。屏幕空间透射以不透明场景为输入，画面外的内容和玻璃之间的多次折射不在该路径的采样范围内。

Three.js r187 对照默认使用 Chrome 的 SwiftShader。macOS 上可加 `NXR_REFERENCE_ANGLE=metal`，在同一 GPU 上补做 ANGLE Metal 参考。脚本会核验实际 WebGL 驱动，两种参考使用相同场景与验收阈值。玻璃龙的几何粗糙度依赖片元法线导数。在含细小三角形的区域，应记录参考驱动以复现差异。 [Three.js r187 粗糙度计算](https://github.com/mrdoob/three.js/blob/r187/src/renderers/shaders/ShaderChunk/lights_physical_fragment.glsl.js)

支持 MSL 2.3 时，Metal 从当前三角形的插值重建相邻像素的法线和贴图坐标，用于稳定亚像素轮廓的粗糙度，以及带 mip 的基础色、透射和厚度贴图的采样。重复测试使用 12 个独立的渲染器实例，验收同一场景任一通道的差异不超过 2/255。

```sh
xmake run render_tests --backend=metal --dragon=/path/to/DragonAttenuation.glb --dragon-repeat-check
```

另有固定条纹背景的磨砂玻璃基准，覆盖粗糙度 0.02、0.35、0.65、0.80，以及低 IOR、倾斜表面和有色吸收。用 `xmake run viewer --frosted-glass` 查看，或用 `render_tests --frosted-glass --output=/tmp/NXR-Frosted.ppm` 采集，再用 `node benchmark/tests/three-reference.mjs /path/to/three-r187 --frosted-glass /tmp/NXR-Frosted.ppm` 做整图和逐块玻璃对照。

`--frosted-glass-bench` 固定同机 1280 × 960 视图，分别采样不透明 PBR、Alpha 混合 PBR、清玻璃与磨砂玻璃。编译后运行 `render_tests --backend=metal --frosted-glass-bench`，并用 `NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs /path/to/three-r187 --frosted-glass-bench` 测量浏览器端。可换为 `gles` 或 `vulkan`。原生数据区分场景计划、命令编码、GPU 绘制和等待加像素传输。GPU 时间戳在读回前结束。

符合条件的全尺寸独立 HDR 场景保留自己的 View 图像，色调映射直接读取该图像。基准逐字节核对两条合成路径的输出，再交错采样各 21 帧。Vulkan 另在单独的帧中分别记录第一次透射背板复制、mip 构建和随后玻璃绘制的 GPU 耗时。

Apple M4 上三轮磨砂玻璃的 GPU p50 中位数，Metal 由 `0.786 ms` 降到 `0.700 ms`，GLES/ANGLE 由 `1.644 ms` 降到 `1.218 ms`，Vulkan/MoltenVK 由 `2.093 ms` 降到 `2.051 ms`。同机 Chrome ANGLE Metal 上的 Three.js r187 为 `1.677 ms`。Vulkan 的背板复制约 `0.104 ms`，mip 构建约 `0.037 ms`，透射绘制区间约 `1.678 ms`，包含该区间的附件操作。各阶段在单独帧采样。

Vulkan 现在为基础 PBR 使用特化后的片元管线。清漆、各向异性、粗糙漫反射、薄膜虹彩、织物光泽和色散有贡献时启用完整路径。两组共用纹理和 View 的绑定布局，材质跨组切换时会选用各自缓存的管线。 [Vulkan 管线特化](https://docs.vulkan.org/refpages/latest/refpages/source/VkSpecializationInfo.html)

同机三轮交替运行的新旧 Vulkan 对照中，整帧 GPU p50 的中位数分别为 `0.943 → 0.424 ms`（不透明 PBR）、`0.995 → 0.448 ms`（Alpha 混合）、`1.972 → 1.178 ms`（清玻璃）和 `1.930 → 1.189 ms`（磨砂玻璃）。同轮 Chrome ANGLE Metal 的 Three.js r187 磨砂玻璃为 `1.616 ms`，不透明 PBR 和 Alpha 混合分别为 `0.081 ms` 和 `0.080 ms`。

磨砂玻璃的透射绘制区间从 `1.688 ms` 降到 `0.902 ms`。保留透射 Pass、附件和绘制命令并将 scissor 缩到一个像素后，两组的同一区间分别为 `0.377 ms` 和 `0.406 ms`。该帧只用于诊断，正常画面对照使用完整覆盖。

特化前后的 23 张原生对照帧逐字节一致，包含玻璃龙、四倍 MSAA 毛玻璃、双面透明，以及六种高级材质的正例和各自的光照或参数对照。

全尺寸独立 HDR SceneView 的输出会覆盖目标的每个像素，因而可同时省掉合成混合和合成目标的初始清屏。尺寸和背景条件相符的保留图像也能直接输出。基准对三条路径逐字节核对，并检查直接路径的 Pass 数。Vulkan 在独立帧中输出清屏、普通场景绘制和输出转换的时间戳区间。相邻命令可在 GPU 上重叠，整帧以独立 GPU 时间戳为准。

Apple M4 上比较省掉初始清屏前后的 GPU p50。Vulkan 采样五轮，Metal 和 GLES/ANGLE 各三轮，各轮交换测试顺序。磨砂玻璃的各轮 p50 中位数为 Metal `0.415 → 0.382 ms`、GLES/ANGLE `1.086 → 1.049 ms`、Vulkan/MoltenVK `1.514 → 1.399 ms`。同期 Chrome ANGLE Metal 上的 Three.js r187 为 `1.691 ms`。普通 PBR 分别为 `0.358 → 0.209 ms`、`0.685 → 0.629 ms` 和 `0.482 → 0.483 ms`，同期 Three.js r187 为 `0.081 ms`。三后端 12 张回归帧及 Vulkan 玻璃龙两张回归帧在改动前后逐字节一致。

Vulkan 前向管线现在按实际材质类型特化。PBR 管线可移除 Phong、Toon、Matcap、深度材质和阴影接收材质的路径。常规 PBR 和通用材质的管线缓存仍使用数组查找，所有材质共享原有纹理与 View 绑定布局。

同机五轮新旧交替测试中，Vulkan 的 GPU 帧耗时 p50 中位数由 `0.436 → 0.397 ms`（不透明 PBR）、`0.627 → 0.249 ms`（Alpha 混合）、`1.235 → 0.926 ms`（清玻璃）和 `1.253 → 0.926 ms`（磨砂玻璃）。同轮 Three.js r187 分别为 `0.098 ms`、`0.099 ms`、`1.428 ms` 和 `1.539 ms`。动态环境光基准 `--cube-environment-bench` 十轮的 p50 中位数为 `3.202 → 3.219 ms`，p95 中位数为 `4.888 → 5.220 ms`，该基准包括更新立方图、绘制和读回。

普通 PBR 新增单像素诊断帧。它沿用原始附件范围、几何与绘制指令，只收缩 scissor。三轮采样中，不透明场景的绘制区间从 `0.200 ms` 降到 `0.009 ms`。减少片元覆盖能消除该区间的大部分耗时。正常帧与像素对照继续使用完整覆盖。

材质特化前后的 37 张 MoltenVK 对照图中有 35 张逐字节一致。玻璃龙的透射开关两张图各有一个颜色通道相差 `1/255`，两张图与 Three.js r187 的平均 RGB 误差均低于 `0.036/255`。Vulkan SwiftShader 的光照与磨砂玻璃两张对照图逐字节一致。

Metal 通过函数常量选择 PBR 着色路径，GLES 按是否需要清漆、扩展反射和透射链接 PBR 程序。GLES 驱动拒绝某个特化程序时，缓存并复用相同输出和实例布局的通用程序。 [Metal 函数常量](https://developer.apple.com/documentation/metal/mtlfunctionconstantvalues)

`--frosted-glass-lit-bench` 为原生和 Three.js r187 增加相同的方向光和环境光。两侧均用 RGBA16F 渲染场景，再转换为线性 RGBA8 输出。Apple M4 上，五轮 GLES/ANGLE 对照中的不透明 PBR GPU p50 中位数由 `0.491 → 0.350 ms`，半透明 PBR 由 `0.489 → 0.325 ms`，磨砂玻璃由 `0.934 → 0.742 ms`。十轮 Metal 对照中的不透明 PBR 持平于 `0.269 ms` 左右，磨砂玻璃由 `0.405 → 0.356 ms`。五轮 Chrome ANGLE Metal 的 Three.js r187 同场景数据为 `0.355 ms`、`0.401 ms` 和 `1.629 ms`。此处计量 GPU 帧耗时。

Metal 与 GLES/ANGLE 各 35 张改动前后的对照帧逐字节一致，覆盖光照、阴影、环境反射、PBR 扩展、玻璃龙及四倍 MSAA。Android Emulator 随附的另一版 ANGLE 通过其桌面 OpenGL 路径完成光照和四倍 MSAA 玻璃的像素回归。

性能目标为验收范围内的每个场景、每个后端都达到 Three.js r187 WebGL 的至少 3 倍速度，按同机同画质的完整帧验收。固定资产、动画帧序列、相机、物理分辨率和效果设置，场景更新到 GPU 完成的 p50 和 p95 耗时均须不高于浏览器的三分之一。实际呈现吞吐、截图读回和显示刷新等待各自计量。

两个玻璃基准另测 100 个移动镜头的离屏帧，从更新相机到 GPU 完成。双方均按 1280 × 960 将场景渲染进 RGBA16F，再转到线性 RGBA8。原生使用 GPU 队列完成等待，Chrome 使用 WebGL2 fence 并计入浏览器观察到信号的耗时。取像素和计算色差在计时区间外进行。 [WebGL2 fenceSync](https://developer.mozilla.org/en-US/docs/Web/API/WebGL2RenderingContext/fenceSync)

Apple M4 上三轮交错测量 `--frosted-glass-lit-bench`，下列数值为各轮 p50 / p95 的中位数，单位为毫秒。

- Chrome ANGLE Metal 的 Three.js r187，不透明 PBR 为 `0.660 / 1.345`，磨砂玻璃为 `2.645 / 3.360`。
- Nerion Metal，不透明 PBR 为 `0.434 / 0.524`，磨砂玻璃为 `0.750 / 0.851`。
- Nerion GLES 经 ANGLE Desktop OpenGL，不透明 PBR 为 `0.727 / 0.830`，磨砂玻璃为 `1.099 / 1.430`。
- Nerion Vulkan 经 MoltenVK，不透明 PBR 为 `0.466 / 0.593`，磨砂玻璃为 `2.272 / 3.052`。

以上为离屏帧延迟，窗口呈现吞吐需单独测量。同机玻璃画面对照中，三个原生后端与 Three.js r187 的整帧平均 RGB 误差最高为 `0.0347/255`，各后端均无单通道误差超过 `8/255` 的像素。

Vulkan 磨砂玻璃的诊断中，GPU 透射绘制区间约 `0.816 ms`，单像素诊断约 `0.559 ms`，背板 mip 链约 `0.182 ms`。合并 mip 链末尾的两次同步命令后，九轮交错测量的透明玻璃整帧 p50 由 `1.337 ms` 升至 `1.489 ms`，已撤回这项改动。

Metal、GLES 和 Vulkan 可在透射光线只会看到清屏色时复用一个纹素，省去全尺寸背景拷贝和 mip 生成。Metal 将此场景合并成一个带深度测试的绘制 Pass，透明黑背景直接采样预先初始化的纹素。GLES 在启用固定点颜色抖动的设备上也需要保持结果一致，因此有中间通道值的 RGBA8 背景使用全尺寸捕获。 [OpenGL ES 清屏计量规则](https://registry.khronos.org/OpenGL/specs/es/3.2/es_spec_3.2.pdf#page=419)

当背面玻璃捕获覆盖整个独立附件，且场景无需屏幕空间光照时，Metal 直接从该附件的已解析颜色生成粗糙透射的 mip 链，省去前表面绘制前的一次全尺寸拷贝。部分裁剪、屏幕空间光照以及对同一附件的读写使用独立捕获。双 View 回归覆盖各自背景、四倍 SSAA 和粗糙透射，验证共用附件时每个 View 都能采样本次生成的 mip。

如果透射前的颜色绘制只有天空，Metal 在读取背景后重新清除深度，支持 tile 内存的 Apple GPU 可省去多采样深度的保存和加载。GLES 的双三次滤波用同一倒数计算每轴的两个采样偏移，仍使用原有四个双线性采样和 mip 间插值。

Vulkan 在透射背景为清屏色或已经由独立附件绘制时，可在 View 开始前准备背景。正式绘制只启动一个带深度测试的 Render Pass，省去颜色和深度样本的中途存取。需要从当前 View 捕获不透明颜色，或在中途执行屏幕空间光照时，仍按原顺序完成捕获与后续绘制。

Apple M4 上以 `--frosted-glass-lit-bench` 各测三轮。纯色背景磨砂玻璃的 Vulkan 离屏完整帧 p50 / p95 从 `0.854 / 1.909 ms` 降至 `0.474 / 0.914 ms`。同机三轮 Chrome ANGLE Metal 的 Three.js r187 为 `2.620 / 4.775 ms`。双面玻璃对照中三个原生后端逐字节一致，与 r187 的最大单通道误差为 `1/255`。

早期移动帧的浏览器相机沿固定朝向平移。现行玻璃和 HDR 环境对照在每个姿势都朝向同一个目标点。以此复测纯色背景磨砂玻璃一轮，Vulkan 和 Three.js r187 的完整帧 p50 / p95 分别为 `0.587 / 1.183 ms` 和 `2.630 / 4.365 ms`，固定姿势的像素对照通过。

`--frosted-glass-lit-bench` 将单纹素路径与强制全尺寸捕获交替执行，检查含透明背景、HDR、RGBA8 和 MSAA 的 18 对输出。Apple M4 上三个后端的原生 A/B 输出均逐字节一致。同批测试中，纯色不透明背景的 100 个移动镜头帧里，更新到 GPU 完成的 p50 / p95 为 Chrome Three.js r187 `2.405 / 4.935 ms`，Metal `0.445 / 0.569 ms`，GLES `0.733 / 0.938 ms`，Vulkan `0.544 / 0.868 ms`。

给原生基准传入 `--output=/path/to/native.ppm` 会在计时结束后导出纯色不透明背景的居中帧。把生成的 PPM 依次作为 `node benchmark/tests/three-reference.mjs "$THREE_R187" --frosted-glass-lit-bench` 的后续参数即可运行像素对照。本次三个后端与 Chrome 的平均 RGB 误差均低于 `0.00005/255`，各后端均无单通道误差超过 `8/255` 的像素。

Metal、GLES 和 Vulkan 均通过 macOS 完整渲染回归。GLES 的裁剪覆盖修复另见场景裁剪平面验收。

采集与对照都可换用 `--frosted-glass-msaa`，在同一场景验证四倍采样下的透射和边缘覆盖。Android Emulator 附带的 ANGLE Metal `fbf66f49c7cc` 会在中途解析多采样目标时丢失部分颜色或深度。NXR 在该构建上先生成透射背景，再连续提交正式的多采样场景。两次绘制复用 View 的多采样附件和原有透射贴图。没有不透明几何时直接用清屏色生成透射背景。

在采集程序和对照脚本里改用 `--dragon-stress`，可在同一画面加入具有不同粗糙度的金属以及直接光阴影。把采集的透射、关闭透射图像依次传给脚本。脚本固定 GLB 的 SHA-256，逐区检查龙、格布、背景和金属，并比较各原生后端的成对结果。平均误差上限为 0.35/255，单通道差超过 8/255 的像素上限为 0.5%。

`--dragon-gallery` 使用同一玻璃龙 GLB 搭建 HDR 展厅，加入金属、带清漆的陶瓷、软阴影、自发光和 Bloom。启用桌面样例后，运行 `xmake run viewer --backend=metal --dragon-gallery=/path/to/DragonAttenuation.glb` 可打开原生窗口。离屏测试使用同一套场景配置，通过 SceneView 绘制并用 `SavePng` 导出 1440×960 PNG。

```sh
python3 benchmark/run-clean.py -m release -- sh -ec '
    xmake build render_tests
    xmake run render_tests --backend=metal --dragon-gallery="$1" --output="$2"
' nxr-gallery /path/to/DragonAttenuation.glb /path/to/Dragon-Gallery.png
```

在 Apple M4 上，以 ANGLE Metal 运行 Three.js r187 时，Metal、GLES/ANGLE 与 Vulkan/MoltenVK 的抛光金属区域平均误差约为 0.088/255，透射开启和关闭两组均通过逐区验收。以 SwiftShader 为参考时，三套后端的抛光金属区域也通过，玻璃龙区仍有约 1.0%–1.1% 的像素超过 8/255。同一份 Three.js r187 在两种参考驱动上的玻璃龙区也出现约 1.07% 的超阈值像素。

原生 NXR 已能在 Metal、ANGLE 和 Vulkan 中播放 Michelle 的桑巴舞。用 `GLTFLoader::Load(path)` 获得 `asset.scene_` 和 `asset.animations_`，将场景加入 `Scene`，通过 `AnimationMixer::ClipAction(clip).Play()` 播放，并在宿主帧循环推进时间。当前加载器支持未压缩三角形、`TEXCOORD_0` 到 `TEXCOORD_3`、金属度／粗糙度材质、IOR、TRS 动画、四权重 GPU 蒙皮和 Morph 权重动画。三个后端支持 glTF 纹理过滤、寻址和 mipmap。

同一 `AnimationMixer` 可以混合多个剪辑。用 `Play()` 启动单剪辑，用 `SetEffectiveWeight(weight).PlayTogether()` 加入另一层。每个属性独立累加权重，权重不足 1 时补入开始播放前的姿态，旋转沿最短四元数弧混合。停止最后一个控制该属性的动作时恢复原值。 [Three.js r187 权重混合](https://github.com/mrdoob/three.js/blob/r187/src/animation/PropertyMixer.js)

用 `MakeClipAdditive` 把眨眼、呼吸、瞄准等动作变成相对指定姿势的增量。增量可叠到基础动作上，原始剪辑可以继续普通播放。

```cpp
auto idle = mixer.ClipAction(idleClip);
auto blink = mixer.ClipAction(XOS::Nerion::MakeClipAdditive(*blinkClip));
idle.Play();
blink.SetEffectiveWeight(0.4f).PlayTogether();
```

增量参考默认取剪辑的 `0` 秒。第二个参数可指定参考时间，第三个参数可传入绑定到同一场景的参考剪辑。平移、缩放和 Morph 权重按加权偏移累加，旋转按动作激活顺序叠加局部四元数。直接编写增量键时，可设 `clip.blend_mode_ = AnimationBlendMode::ADDITIVE`。用 `render_tests --animation-additive=weighted --output=weighted.ppm` 采集骨骼和 Morph 同时叠加的画面，还可使用 `extrapolated`、`solo`、`rest` 三组姿势。 [Three.js r187 增量参考转换](https://github.com/mrdoob/three.js/blob/r187/src/animation/AnimationUtils.js)

Apple M4 上，Metal、GLES/ANGLE 和 Vulkan/MoltenVK 的四个增量姿势与 Three.js r187 ANGLE Metal 的 RGB 逐字节一致。两侧镜头均平移 `3/16` 像素以避开 `90°` 姿势的光栅覆盖边界。三次样条的稀疏 Morph、不同轴旋转的叠加顺序和停止后的初始姿势由原生回归另行验证。

```sh
NXR_REFERENCE_ANGLE=metal node benchmark/tests/three-reference.mjs "$THREE_R187" \
  --animation-additive benchmark/tests/assets/gltf-animation-blend.gltf \
  weighted.ppm extrapolated.ppm solo.ppm rest.ppm
```

```cpp
XOS::Nerion::AnimationMixer mixer;
const auto idle = mixer.ClipAction(asset.animations_.at(0));
const auto reach = mixer.ClipAction(asset.animations_.at(1));
idle.Play();
// When the application requests the next action:
idle.CrossFadeTo(reach, 0.35);
// Each frame before rendering:
mixer.Update(deltaSeconds);
```

交叉淡化保留两个剪辑各自的播放速度，尚未播放的目标剪辑从零开始。`SetTime()` 可按混合器时间回看淡化过程。结束后可调用 `idle.Stop()` 释放旧动作。 [Three.js r187 动作切换](https://github.com/mrdoob/three.js/blob/r187/src/animation/AnimationAction.js)

动画混合夹具在同一个 glTF 网格上同时应用关节变换和 Morph。参考画面依次是单剪辑、双剪辑欠权重混合、淡化中点和终点。Apple M4 上，Metal、GLES/ANGLE 与 Vulkan/MoltenVK 的四帧都与 Three.js r187 的 ANGLE Metal 参考逐像素一致。SwiftShader 对照中，单通道误差超过 8/255 的像素最多占 0.0253%。用 `render_tests --animation-blend=single --output=single.ppm` 导出首帧，把 `single` 换成 `weighted`、`fade`、`end` 导出后续三帧。

```sh
node benchmark/tests/three-reference.mjs /path/to/three-r187 --animation-blend \
    benchmark/tests/assets/gltf-animation-blend.gltf single.ppm weighted.ppm fade.ppm end.ppm
```

`Mesh`、`Line`、`Points` 都可以通过 `SetMorphWeight("Smile", 0.8f)` 或 `SetMorphWeight(0, 0.8f)` 调整当前实例。名称区分大小写，重名时选择第一项，未找到时抛出 `std::out_of_range`。不确定名称是否存在时先调用 `GetMorphTargetIndex`。单个实例支持最多 128 个 Morph 目标，GPU 只读取本次绘制实际使用的非零权重。glTF 每个节点采用自己的权重，节点下的各个 primitive 同步更新。四个后端的受光材质在蒙皮前应用位置、法线和切线位移，阴影绘制沿用相同的变形数据。

应用自己提供 Morph 时，`MorphTarget::relative_` 默认接收增量。只有完整目标数据时，把它设为 `false`，构建 Geometry 时会转换为增量。网格可以同帧混合位置、法线、切线和线性 RGBA，点云支持位置和 RGBA。使用透明混合或 Alpha 裁剪的材质会从当前姿态读取 Alpha，裁剪也会反映到阴影里。 [Three.js r187 Morph 权重](https://github.com/mrdoob/three.js/blob/r187/src/renderers/webgl/WebGLMorphtargets.js#L129-L146)

```cpp
using namespace XOS::Nerion;

Scene scene;
auto base = Geometry::Box(2, 2, 2, 16, 16, 16);
auto mesh = scene.CreateChild<Mesh>(base);
std::array<MorphTarget, 1> targets;
targets[0].name_ = "Stretch";
targets[0].relative_ = false;
for (const auto& v : base->Vertices()) {
    auto point = v.position_;
    point.y_ *= 1.5f;
    targets[0].positions_.push_back(point);
}
mesh->SetMorphTargets(targets);
mesh->SetMorphWeight("Stretch", 0.8f);

PointsMaterial dots;
dots.size_ = 3;
dots.size_attenuation_ = false;
auto overlay = mesh->CreateChild<Points>(*mesh, dots);
mesh->SetMorphWeight("Stretch", 0.4f);
```

`SetMorphTargets` 只在替换整组目标时调用。非空属性必须按基础顶点顺序提供，每个顶点一个值。校验失败会保留原几何和姿态。成功后该 Mesh 拥有新的几何和全零权重，其他实例继续使用原几何。`mesh->SetMorphTargets({})` 清除目标。多个 Mesh 需要共用新几何时，先调用一次 `base->WithMorphTargets(targets)`，再用返回的智能指针分别构建 Mesh，各自拥有独立权重。

示例中的 `Points` 按索引顺序展开未蒙皮网格，复制创建时的位置、颜色和变形数据，与网格共用当前权重。子节点继承网格变换，销毁网格后外部持有的点云仍可独立使用。默认每个点显示整张精灵贴图，构造时第三个参数传 `true` 可改用顶点 UV。更换几何或替换整组目标后，需要重建点云并重新绑定引用旧权重的动画轨道。逐帧改变表情只需调用 `SetMorphWeight`。

使用 `render_tests --backend=metal --morph-colors --output=morph-colors.ppm` 采集绝对 Morph 图像并运行颜色、阴影和目标数测试，再用 `node benchmark/tests/three-reference.mjs /path/to/three-r187 --morph-colors morph-colors.ppm` 对照。后端也可指定为 `gles` 或 `vulkan`。

从 `components/nerion/asset/model/loader.h` 加载的 `ModelAsset` 可通过 `MorphMeshes()` 枚举带 Morph 的网格，并用 `asset.SetMorphWeight("Angry", 1.0f)` 更新模型内同名的目标。

```cpp
if (const auto angry = mesh.GetMorphTargetIndex("Angry")) {
    mesh.SetMorphWeight(*angry, 1.0f);
}
```

RobotExpressive 的离屏采集使用 `--robot=/path/to/RobotExpressive.glb`。依次采集 `--pose=0.15`、`--pose=0.55` 和 `--pose=0.55 --morph=Angry`，将三个输出交给 `three-reference.mjs --model`。脚本同时检查整帧和最后两帧的表情变化区域。

#### 面部 Morph 示例

`Face Cap` 人脸有 52 个 Morph 通道。生气、惊讶和悲伤各自混合眉毛、眼睑、脸颊、嘴唇和下颌等通道，左右控制可以用不同权重。窗口启动后循环播放约 11 秒的原始表情权重曲线。按 **1–4** 切换中性和三种表情，按 **5** 回到录制播放，按 **空格** 开启或暂停预设轮播。示例固定头部和眼球姿态，便于比较同一机位下的表情形变。 [Three.js r187 Face Cap 示例](https://github.com/mrdoob/three.js/blob/r187/examples/webgl_morphtargets_face.html)

```sh
xmake run -P . viewer --facecap-demo
xmake run -P . render_tests --facecap-demo
xmake run -P . render_tests --facecap-demo \
    --morph=Recorded --pose=3.2 --output=/tmp/NXR-FaceCap.ppm
```

首次运行前下载原始 Face Cap GLB。macOS 的 Metal、ANGLE GLES 和 Vulkan 可直接读取该模型的 KTX2 纹理与 Meshopt 几何。离屏测试覆盖多通道混合、切换中途保持连续、录制片段播放以及完整回到中性表情。 [Face Cap 原始资产及启动方法](benchmark/samples/desktop/assets/README.md#face-cap)

随项目附带的 RobotExpressive 也可直接运行。

```sh
xmake run viewer --morph-demo
xmake run viewer --backend=vulkan --morph-demo
```

RobotExpressive 使用同样的 **1–4** 和 **空格** 操作。切换表情时从当前显示的权重平滑过渡，骨骼保持绑定姿态。 [示例实现](benchmark/samples/desktop/morph-showcase.h) · [模型署名](benchmark/samples/desktop/assets/README.md)

可用 `--morph-demo=/path/to/RobotExpressive.glb` 指定其他本地文件。下例离屏采集完整的惊讶表情，将 `--pose` 改成 `0.225` 可采集权重为 0.5 的过渡帧。

```sh
xmake run render_tests --morph-demo \
    --morph=Surprised --pose=0.45 --output=/tmp/NXR-Expression.ppm
```

运行 `xmake run render_tests --morph-demo` 可离屏验收固定表情、中途切换时的连续性和回到中性表情。

```sh
xmake run viewer --model="$reference_dir/Michelle.glb" --clip=SambaDance
xmake run render_tests --michelle="$reference_dir/Michelle.glb" --pose=0.45 \
    --output="$reference_dir/NXR-Michelle-0.ppm"
```

模型客户端默认启用棚拍 IBL、ACES 和 sRGB。可用 `--environment=/path/studio.hdr`、`--no-ibl` 和 `--exposure=1.1` 调整。`--tone-mapping=none|linear|reinhard|cineon|aces|agx|neutral` 选择一条曲线，`--no-tone-mapping` 等效于选择 `none`。离屏基准保留线性颜色，添加 `--ibl` 可单独检验环境光。

### 3D Gaussian Splatting

`GaussianSplatLoader` 返回可加入场景的 `GaussianSplats` 节点，支持普通节点的平移、旋转、缩放与不透明度。`ModelLoader` 也可按扩展名载入同一资产。

```cpp
auto cloud = XOS::Nerion::GaussianSplatLoader{}.Load("capture.ply");
scene.Add(cloud);
```

支持训练导出的 Graphdeco PLY（ASCII、大小端二进制与最高三阶球谐）和每条记录 32 字节的 `.splat`。`.3dgs` 文件使用相同的 PLY 内容。文件颜色默认按 sRGB 解码，线性颜色资产可显式传入 `TextureColorSpace::LINEAR`。[Graphdeco PLY](https://github.com/graphdeco-inria/gaussian-splatting/blob/main/scene/gaussian_model.py) [打包格式](https://github.com/antimatter15/splat/blob/main/main.js)

每个 View 投影并按中心深度排序云内的椭圆。像素滤波扩大亚像素椭圆时会相应降低峰值不透明度，保留原有的覆盖量。高斯体受不透明物体遮挡，其透明合成不会写入深度缓冲。多个云节点与其他透明对象按现有的对象级透明队列合成。桌面示例可直接打开资产，按住鼠标左键拖动可环绕观察，滚轮可缩放。

Nerion 默认使用 oneTBB 并行计算高斯投影和深度排序、场景变换、环境光预滤波及材质纹理预处理。用 `xmake f --nerion_parallel=n` 构建串行版，或用 `--nerion_parallel=y` 恢复 oneTBB。`--tbb_root` 只指定 SDK 路径。Common 的 `--common_onetbb` 独立控制。两个构建都保留浮点深度精度，等深度高斯体按源顺序混合。

用 `render_tests --gaussian-orbit-gpu-bench=/path/to/capture.splat` 测量 36 帧的投影与排序，以及更新到 GPU 完成的时间。用 `--gaussian-orbit-bench` 测量相同相机路径及画质设置下包含像素读回的帧时间。

`sceneView.SetResolutionScale(0.5f)` 将该 View 的宽和高减半，保持布局、相机视野和其他 View 的分辨率。桌面样例对较大的高斯资产在拖动和滚轮操作期间使用半分辨率和最多 49,152 个实例的预览节点。操作结束后恢复原始高斯体和全分辨率。`viewer --model=/path/to/capture.splat --profile-orbit=full --frames=120` 可测量全分辨率的上屏帧率，改用 `--profile-orbit=half` 测量交互预览。

```sh
python3 benchmark/samples/desktop/make-gaussian-ringed-world.py build/Ringed-World.ply
xmake run viewer --model=build/Ringed-World.ply --no-ibl --no-tone-mapping
```

## 优先验收项

1. **glTF 2.0 PBR。** glTF 和 GLB 共用材质与纹理语义，按规范核对颜色空间、金属度 B／粗糙度 G／遮蔽 R 通道、法线、发光、Alpha 模式、双面、采样器与 UV。用同一资产和相机对照直射光、阴影、HDR 环境光与曝光。 [glTF 2.0 规范](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#materials)
2. **物理玻璃和高级材质。** 逐项验收透射、折射率、厚度、衰减、粗糙透射，以及清漆、高光、织物光泽、虹彩和各向异性。使用带背景物体的多角度场景，验证折射、吸收与 Alpha 混合。 [透射规范](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_materials_transmission) [IOR 规范](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_materials_ior) [体积规范](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_materials_volume)
3. **材质类型与贴图。** 已有 Phong、切线空间和物体空间法线、凹凸和顶点置换的程序化对照。Khronos 的两份真实模型补充了运行时切线、模型自带切线和镜像 UV 的对照。继续用真实资产验证高密度置换。 [Khronos 法线与切线样例](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/main/Models/NormalTangentTest)
4. **骨骼与 Morph Target。** 对照绑定姿势、骨骼权重、剪辑插值与混合、Morph 权重，以及同一网格上 Morph 后再蒙皮的结果。逐帧比较变换及画面。 [Khronos 测试资产](https://github.com/KhronosGroup/glTF-Sample-Assets/blob/main/Models/Models-testing.md)
5. **后处理与合成。** 提供可配置的 MSAA 样本数及 SceneView 级的 FXAA、GTAO 开关。每个 View 在合成到父级之前执行自己的有序堆栈。整帧堆栈在所有 View 和 HUD 合成后执行。对照 HDR、曝光、Bloom、色调映射开关和输出色彩空间，验证堆栈顺序、含 HUD 的整帧效果及跨 View 的 Alpha 合成。空堆栈直接使用 View 已完成的图像。
6. **基础渲染对象。** `components/nerion/renderable` 的点云已提供三后端对照和十万点、百万点的窗口测量。`Line2` 覆盖屏幕和世界线宽、连续虚线相位、近裁剪和深度遮挡，继续验收 Alpha-to-Coverage 与大量线段的性能。
7. **阴影开关。** 每个场景可整体开启或关闭阴影。开启后，方向光、点光和聚光灯各自决定是否生成阴影，3D 可渲染对象分别设置 `cast_shadow_` 和 `receive_shadow_`。场景开关关闭时跳过所有阴影 Pass，并保留灯光和对象的设置。验证两盏灯独立开关、对象开关的四种组合，以及蒙皮、Morph 和 Alpha 裁剪在阴影中的轮廓。

FBX、OBJ、glTF 和 GLB 需要分别通过真实文件导入测试。材料字段与资产解析以文件规范为准，最终画面比较固定资产、相机、灯光、环境贴图、曝光与输出色彩空间。

动态光照以 Unreal Engine 5 实时 Lumen 为参考。验收场景包括有彩色反弹光的房间、开门后变化的间接光、镜面里的离屏物体，以及移动相机下的拖影与反射稳定性。固定几何、材质、相机、光源、曝光、输出分辨率与帧率，对照线性 HDR 图像和最终图像。高质量路径先补齐可采样深度、法线、粗糙度、运动矢量和历史资源，再接屏幕空间追踪与世界空间回退。 [Epic Lumen 技术说明](https://dev.epicgames.com/documentation/en-us/unreal-engine/lumen-technical-details-in-unreal-engine)

Metal 和 GLES 的 `SceneView::SetDepthVisualization(true)` 可以预览可采样的不透明场景深度。近裁剪面为黑色，远裁剪面与无覆盖区域为白色。桌面测试程序用 `--depth` 打开预览。

## 模块和当前范围

- `components/nerion/view` 管 View Tree、布局及滤镜参数。
- `components/nerion/compositor` 为需要更新的 View 生成绘制 Pass，为合成生成独立的采样与混合 Pass。每个 View 的颜色目标按设备、尺寸和格式复用。Canvas2D 将同一 View 内的矩形合并成实例绘制。
- `components/nerion/postprocess` 定义效果与参数，管理后处理堆栈的临时目标。着色器位于各后端的 `shader/postprocess`。
- `components/nerion/physics` 隔离 Jolt 世界、刚体碰撞形状及其与场景树的变换同步。
- `components/nerion/scene` 管 Object3D 层级、网格、纹理、相机及 GPU 变换所需数据。`Geometry` 接收顶点三角形列表或独立的 32 位三角形索引。oneTBB 批量准备较大的绘制列表。
- `components/nerion/adapter` 定义图形设备接口和帧数据。`components/nerion/adapter/pass` 定义 3D 绘制、2D、Skia、合成与输出所用的 Pass 数据。
- `components/nerion/adapter/backend/{metal,gles,vulkan}` 执行公用帧计划，并各自实现 Skia 原生表面桥接。GLES 设备按序在一个真实 EGLContext 上执行各类 Pass。
- `components/nerion/platform` 放置原生宿主适配，`benchmark/samples/desktop` 放置交互式测试宿主。
- `components/nerion/asset` 按 FBX、glTF/GLB、OBJ 划分加载实现，`model` 提供公共入口和资源操作。
- `components/nerion/core` 持有矩阵和像素数据，`components/nerion/utils` 提供 PNG 写入。

源码排版以仓库的 `.clang-format` 为准，沿用 GLSL 编译器的四空格缩进、声明对齐、访问修饰符空行和块状 Doxygen 注释。公共接口注释说明参数、返回值和必要的用法。

```sh
rg --files --null components/nerion benchmark -g '*.h' -g '*.cc' -g '*.mm' |
  xargs -0 clang-format --dry-run --Werror
```

macOS 上的 Metal、ANGLE GLES 3.0 和 Vulkan 支持无光照材质、Phong、基础 PBR、IBL、屏幕空间透射、柔性阴影、OBJ、FBX 和 glTF/GLB 三角形导入、FBX 和 glTF 骨骼与 Morph 动画、PNG、JPEG 和 WebP 解码、Skia 图层、矩形 Canvas2D、HDR 输出变换和 FXAA。三套后端使用同一套渲染回归用例，包含 3D 材质不透明度和 View 混合。Jolt 刚体模块独立于图形后端。完整 PBR 和其他平台实机测试待验收。
