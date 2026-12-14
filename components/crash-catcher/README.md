# CrashCatcher

在程序启动时调用一次 `XOS::CrashCatcher::Start()`。桌面原生模式用 Crashpad 收集崩溃转储，默认写入当前工作目录下的 `crashes/`，不配置上传地址。崩溃后程序仍会退出。

## 快速接入

在仓库根目录执行。完整项目默认关闭此模块，避免其他目标首次配置时下载 Crashpad。

```sh
xmake f -y --crash_catcher=y
xmake build crash-catcher
```

在应用的 xmake 目标内添加依赖，使用 C++20。

```lua
add_deps("crash-catcher")
```

在创建工作线程前调用。下面的示例要求必须有原生转储能力，初始化失败就退出。

```cpp
#include "components/crash-catcher/crash-catcher.h"

int main() {
    if (!XOS::CrashCatcher::HasCrashpad() || !XOS::CrashCatcher::Start()) {
        return 1;
    }
    // Run the application here.
    return 0;
}
```

如果接受兼容模式，直接检查 `Start()` 返回值即可。应用也可以在失败时记录日志并继续运行。

## 路径与部署

| 调用 | 用途 |
| --- | --- |
| `Start()` | 自动创建 `./crashes`，桌面端从主程序所在目录查找 handler |
| `Start(reportDir)` | 把报告写入应用指定的可写目录 |
| `Start(reportDir, handlerPath)` | 显式指定可信的 handler 可执行文件，适合自定义安装布局和 Android |
| `HasCrashpad()` | 查询构建时是否选用了 Crashpad，启动成功与否由 `Start()` 返回 |

路径类型为 `std::filesystem::path`。建议生产环境传应用私有目录的绝对路径。首次成功后配置固定到进程退出，重复调用返回 true。不要并发初始化。报告目录为空、无法创建或指定的 handler 不存在时返回 false，可修正路径后重试。

桌面构建会将 `crashpad_handler`（Windows 为 `crashpad_handler.exe`）复制到静态库输出目录。发布时把它和主程序放在一起，保留执行权限。macOS 应用可放入 `Contents/MacOS/` 并随应用签名。如果宿主使用其他输出目录，请一并复制该文件或显式传入路径。沙箱限制进程启动或 Mach 握手时可能无法启用捕获。

在报告目录递归查找 `*.dmp`，保留对应版本的调试符号用于分析。转储可能包含内存片段，请限制目录访问权限。

## 平台与依赖

| 平台 | 接入方式 |
| --- | --- |
| macOS、Linux、Windows x86/x64 | 默认由 xmake 安装 `crashpad 2025.09.18`，也可指定 SDK |
| Android | 指定匹配 ABI 的 SDK。将可执行的 handler 随应用部署到系统允许执行的位置，调用 `Start(filesDir / "crashes", handlerPath)`。崩溃时才启动 handler |
| iOS | 指定 iOS SDK，调用 `Start(appSupportDir / "crashes")`。进程内捕获，下次启动时转换上次的中间文件，转换可能阻塞 |
| 其他目标或未提供 SDK 的移动端 | 默认使用兼容模式，要求 C++20 文件系统和可写存储。仅在 `std::terminate` 时尝试向 `terminate.log` 追加标记，无法捕获普通段错误或生成 minidump |

显式提供 SDK 时，使用与 xmake 配方相同的 [Sentry Crashpad 提交](https://github.com/getsentry/crashpad/tree/79a91fe62324c9c17c8ec1b8508778228ba955a7)。该版本的启动接口含代理参数。SDK 前缀应含 `include/crashpad/`、`include/crashpad/mini_chromium/`、`lib/` 和桌面端的 `bin/`。基础库为 `crashpad_client`、`crashpad_util`、`mini_chromium`，iOS 还需 `crashpad_minidump`、`crashpad_snapshot` 和 `crashpad_mpack`。

```sh
xmake f -y --crash_catcher_only=y --crashpad_sdk=/absolute/path/to/sdk
xmake build crash-catcher
```

`--crash_catcher_only=y` 只配置本模块和测试。接入完整项目时换成 `--crash_catcher=y`。强制使用兼容模式可追加 `--crash_catcher_portable=y`。

## 验证

在仓库根目录运行。第一条只检查启动、错误路径和重复调用。后两条会让独立测试子进程故意异常退出，验证产物后清理临时目录。

```sh
python3 benchmark/run-clean.py -y --crash_catcher_only=y
python3 benchmark/run-clean.py -y --crash_catcher_only=y -- python3 benchmark/crash-catcher/verify.py
python3 benchmark/run-clean.py --crash_catcher_only=y --crash_catcher_portable=y -- python3 benchmark/crash-catcher/verify.py --portable
```

使用本地 SDK 时，在分隔符 `--` 前添加 `--crashpad_sdk=/absolute/path/to/sdk`。原生验证检查文件大小和 `MDMP` 文件头。已在 macOS arm64 使用本地 SDK 验证原生转储和兼容日志。iOS arm64 仅通过语法检查，其他平台尚未实测。
