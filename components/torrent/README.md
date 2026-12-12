# BitTorrent

`XOS::Torrent` 是 C++20 实现的 BitTorrent 客户端。协议编解码、Peer 连接、分片调度、校验和文件映射由本模块实现。运行时使用 C++ 标准库和系统套接字。Apple 平台使用系统 CommonCrypto 加速 v1 分片校验。

## 平台支持

应用可以在创建客户端前决定是否显示下载入口。查询不会打开端口、启动线程或访问文件。

```cpp
#include <torrent/torrent.h>

const bool canDownload =
    XOS::Torrent::IsCurrentSystemSupported() == XOS::SystemSupport::SUPPORTED;
```

| 目标系统 | 构建策略 |
| --- | --- |
| Windows（MSVC、MinGW） | 检测 Winsock 及 C++ 运行库 |
| macOS、iOS、iPadOS、tvOS、visionOS | 检测系统套接字和 C++ 运行库 |
| Linux、Android、Wear OS、HarmonyOS/OpenHarmony | 检测 POSIX 套接字和 C++ 运行库 |
| FreeBSD、NetBSD、OpenBSD、DragonFly BSD、BSD、Solaris、AIX、Haiku、Cygwin | 检测 POSIX 接口和对应的系统链接库 |
| watchOS、Emscripten、WASI、Generic、未知目标 | 返回 `XOS::SystemSupport::UNSUPPORTED` |

CMake 和 xmake 根据目标平台选择实现。原生实现需要线程、C++ 异常、文件系统、非阻塞套接字和对应的轮询接口。检测失败时自动使用不支持网络传输的实现。公共接口仍需提供 `std::filesystem::path` 等类型的 C++20 标准库。watchOS 的 [BSD 套接字限制](https://developer.apple.com/documentation/technotes/tn3135-low-level-networking-on-watchos) 不允许这个后端联网。

在 `UNSUPPORTED` 构建上，`Client` 不创建会话，`ListenPort()` 返回 `0`。两类来源和两种下载方式都不会访问磁盘或网络。

- `DownloadAsync()` 立即返回已结束的任务，`GetProgress()` 给出 `Phase::FAILED`、`std::errc::operation_not_supported` 和错误文本 `"unsupported"`。取消任务不会覆盖错误。
- 启用异常时，`Download()`、`Wait()` 和 `WaitFor()` 立即抛出带相同错误码的 `std::system_error`。
- 禁用异常时（包括本模块的 Emscripten 和 WASI 构建），`Download()` 返回失败任务，`Wait()` 立即返回，`WaitFor()` 返回 `false`。用 `GetProgress().error_code_` 读取原因。

`SUPPORTED` 说明当前构建包含原生实现。应用仍需有联网权限和可写目录。端口冲突、权限不足和临时断网会按实际的运行时错误处理。

## 下载

```cpp
#include <torrent/torrent.h>

XOS::Torrent::Client client;
auto path = client.Download("archive.torrent").GetOutputPath();
```

`Download()` 接收 UTF-8 种子路径或磁力链接，校验并写完所有文件后返回。`GetOutputPath()` 给出实际保存的文件或多文件种子的顶层目录，使用绝对路径。默认保存到当前目录的 `downloads`，也可用第二个参数指定目录。用同一目录再次下载会校验并复用已有分片。客户端存活期间，完成的任务继续做种。

## 异步下载

```cpp
#include <torrent/torrent.h>

XOS::Torrent::Client client;
auto task = client.DownloadAsync(magnetUri);

// Read one snapshot from a UI timer or event loop.
const auto progress = task.GetProgress();
const double percent = progress.Percent();
if (progress.IsDone()) {
    if (!progress.output_path_.empty()) {
        // Open progress.output_path_.
    } else {
        // Inspect progress.error_code_ and progress.error_.
    }
}
```

多次调用 `DownloadAsync()` 即可提交多个任务。默认同时运行 8 个下载，其余按提交顺序排队，最多等待 256 个。排队任务可直接取消，释放的下载位置会自动启动下一项。

`GetProgress()` 和 `GetOutputPath()` 无需等待网络或文件 I/O。下载成功前，输出路径为空。停止做种或销毁客户端后，已有句柄仍能读取成功结果。`Wait()` 一直等到任务结束，`WaitFor()` 超时返回 `false` 并让下载继续运行。`Cancel()` 保留已经写入的文件。

局域网或测试场景可以把已知 Peer 通过第三个参数传入 `Download()` / `DownloadAsync()`。默认启用 Tracker 与只读 DHT 查找。隔离环境可以分别关闭 `Settings::enable_trackers_` 和 `Settings::enable_dht_`。

## 错误与恢复

- 对端断开、发现超时和校验失败会触发其他 Peer 尝试或退避重试。用 `Progress::retry_reason_` 和 `Progress::retries_` 显示等待原因。
- 连接中断和 Peer 暂停发送时，已收齐、校验并写盘的分片可以直接复用。乱序块按分片和偏移匹配，重复块只计一次。
- 无效输入、重复任务、目标冲突和文件 I/O 错误会结束任务。`Wait()` 和 `WaitFor()` 会抛出任务失败或取消的异常。界面可以直接读取进度快照的错误状态。取消对应 `std::errc::operation_canceled`。
- 再次提交相同来源和目标目录即可恢复。已有分片逐个重验，损坏或不完整的分片会重新下载。
- 元数据解析、消息、并发和缓冲区有上限。模块拒绝越界路径、目标目录内的符号链接和进程内重叠目标。下载目录应由应用独占，避免其他进程在下载时替换目录或文件。

## 协议范围

- BitTorrent v1，包含单文件和多文件，以及通过 v1 路径传输的 hybrid 种子。
- IPv4/IPv6 TCP Peer，BEP 3 握手、分块请求与 SHA-1 校验，BEP 9/10 磁力元数据交换。
- HTTP、UDP Tracker，紧凑 IPv4/IPv6 Peer 列表和旧式 HTTP Tracker 字典列表。
- Mainline DHT 的只读 `get_peers`，可为无 Tracker 的公开磁力链接查找 Peer。
- 纯 v2、uTP、HTTPS Tracker、PEX、协议加密、DHT 宣告和长期做种的周期 Tracker 宣告仍待实现。

每条连接可以跨分片发送块请求，并在收到响应时补充窗口。每个 Peer 的窗口上限会结合对端公布的 `reqq` 和本地内存预算确定，最高 256。多个 Peer 可以并发传输不同分片，一条连接空闲时可以立刻尝试下一个 Peer。顺序读写会复用文件位置，收齐的分片校验后即可写盘。

## 构建与测试

在仓库根目录运行：

```sh
python3 benchmark/run-clean.py --torrent_only=y -m release -- xmake test torrent_tests/loopback
```

可用 `--torrent=y` 将模块加入仓库的常规构建。也可以独立构建：

```sh
cmake -S components/torrent -B /tmp/xos-torrent -DXOS_TORRENT_BUILD_TESTS=ON
cmake --build /tmp/xos-torrent --config Release
ctest --test-dir /tmp/xos-torrent -C Release --output-on-failure
```

CMake 子项目向调用者提供 `XOS::torrent` 目标。原生回环测试需要绑定本机端口。不支持网络传输时，CMake 改为运行 `torrent_unsupported`，xmake 对应 `torrent_tests/unsupported`。下面的命令用本机 Clang 验证 Generic 分支。

```sh
python3 benchmark/run-clean.py --torrent_only=y -p cross --target_os=Generic --toolchain=clang -m release -- xmake test torrent_tests/unsupported
```

## 性能与弱网复现

原生构建开启测试后会生成 `torrent_bench`。下面的基准使用 Python 标准库启动本地 Peer，并逐字节核对下载结果。

```sh
python3 benchmark/torrent/loopback-bench.py /tmp/xos-torrent/torrent_bench --mib 32 --delay-ms 40
python3 benchmark/torrent/loopback-bench.py /tmp/xos-torrent/torrent_bench --weak --mib 2 --delay-ms 15 --slow-frame-gap 9
```

`--baseline /path/to/old/torrent_bench` 可用相同数据对照两个版本。`--weak` 会注入断连、临时 choke、乱序和重复响应，并检查已完成的分片是否被重复请求。
