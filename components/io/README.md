# 原生 IO 流

`io` 是 C++20 静态库，按 Python `io` 的原始、缓冲、文本三层组织。文件和描述符使用 Windows CRT 或 POSIX 接口，内存流、缓冲、编解码和换行处理由 C++ 实现。库和测试可执行文件都只需要 C++ 工具链和目标系统运行库。[Python `io` 参考文档](https://docs.python.org/zh-cn/3/library/io.html)

- `FileIO` 对文件或描述符做单次原始传输。描述符可由流接管，也可由调用方保留所有权。
- `BufferedReader`、`BufferedWriter`、`BufferedRandom` 和 `BufferedRWPair` 提供预读、短传输处理、缓冲刷写、成对端点以及逻辑游标。
- `BytesIO` 和 `StringIO` 提供内存读写、定位和截断。`BytesIO::GetBuffer()` 返回固定存储的可写视图，视图有效期间不能用流修改、截断或关闭底层缓冲区。
- `TextIOWrapper` 在二进制流上做 Unicode 编解码和增量换行识别，支持行缓冲和使用 `Tell()` 返回的位置恢复读取。文本输入输出使用 `std::u32string`，长度以码点计。
- `OpenBinary()` 和 `OpenText()` 返回类型化流。文件模式支持 `r`、`w`、`a`、`x` 和 `+`。`OpenCode()` 用绝对路径二进制读取，也可接收宿主提供的打开钩子。

读写错误以 `std::error_code` 返回。调用 `ReadInto()` 或 `Write()` 时，`count_` 表示已经传输或缓冲的数据量，`error_` 表示停止原因。非阻塞后可以用 `WouldBlock()` 判断是否重试，写入时从未接受的后缀继续。无错误的零字节读取在请求非空时代表 EOF。需要确认输出已提交时，请检查 `Flush()` 或 `Close()` 的结果。多个线程共用一个流时，由调用方同步。

内置文本编码为 UTF-8（含 UTF-8-SIG）、UTF-16 和 UTF-32（支持 BOM 及指定 LE/BE）、ASCII 和 Latin-1，默认 UTF-8。支持严格、替换、忽略和 UTF-8/ASCII 的 surrogate escape。编码和换行由 `OpenOptions::text_` 或 `TextIOWrapper` 的构造参数选择。Unicode 路径可使用 `std::filesystem::path` 的 UTF-8 构造接口传递。

## 构建与使用

Windows 项目包含 `windows.h` 后，可使用 `ErrorPolicy::STRICT_ERRORS` 和 `ErrorPolicy::IGNORE_ERRORS`，避免与系统宏冲突。原有枚举名仍可在没有同名宏的环境中使用。

以追加模式包装外部可定位描述符时，流会在每次底层写入前定位到文件末尾。定位和写入是两个操作。若有多个写入者，请在打开描述符时启用原生追加标志，并按平台要求同步写入。

```sh
xmake f --io_only=y -m release
xmake build io
xmake test -g io-release
```

在宿主目标中用 `add_deps("io")` 链接。与项目其他组件一起构建时使用 `--io=y`。

```cpp
#include <components/io/io.h>

bool WriteGreeting(const std::filesystem::path& path) {
    namespace IO = XOS::IO;

    auto file = IO::OpenText(path, "w");
    if (!file) {
        return false;
    }

    const auto written = file.GetValue()->Write(U"你好\n");
    return !written.error_ && written.count_ == 3 && !file.GetValue()->Close();
}
```

## 发行版测试

```sh
python3 benchmark/run-clean.py --io_only=y -m release -- xmake test -g io-release
python3 benchmark/run-clean.py --io_only=y -m release --io_backend=generic -- xmake test -g io-release
```

测试覆盖内存视图、缓冲定位、非阻塞短传输与重试、Unicode 序列和换行跨块、原生文件与描述符、独占创建、追加写入及代码文件钩子。用例在 Release 中仍执行断言并报告失败所在源码行。可用 `xmake test -v io_tests/files` 单独检查已配置构建的文件用例。上面的仓库清理脚本负责创建和清理临时构建目录，也可直接使用 xmake 运行相同用例。

## 平台约定

`XOS::IO::IsCurrentSystemSupported()` 返回当前构建的文件和描述符支持级别。查询本身不打开文件。内存流、缓冲、编解码和由宿主提供内存流的 `OpenCode` 钩子在三个级别都可用。

- `XOS::SystemSupport::SUPPORTED` 表示已编入原生文件后端。Windows 使用 CRT。macOS、Linux、Android、Wear OS、iOS、iPadOS、watchOS、tvOS、visionOS、HarmonyOS/OpenHarmony、FreeBSD、NetBSD、OpenBSD、DragonFly BSD、其他 BSD、Solaris、AIX、Haiku 和 Cygwin 使用 POSIX 接口。xmake 通过目标 SDK 编译和链接测试来检查所需的描述符和信号接口。
- `XOS::SystemSupport::PARTIALLY_SUPPORTED` 表示 Emscripten 或 WASI 的文件访问由运行时提供。
- `XOS::SystemSupport::UNSUPPORTED` 表示 Generic、未识别的目标或缺失必要接口的构建。可用 `--io_backend=generic` 显式选择此模式。有效的路径和描述符打开请求返回 `std::errc::operation_not_supported`，不会调用描述符打开钩子或接管传入的描述符。

调用方可用 `XOS::IO::IsUnsupported(result.GetError())` 判断具体操作是否受支持。参数无效、权限不足、文件不存在和非阻塞重试分别保留各自的错误。原生文件测试会定位到 8 GiB 后检查游标，定位过程不会扩展文件。

WASI 运行文件用例时需预打开一个可写目录，将来宾路径设为 `TMPDIR`，例如 `/tmp`。内存、缓冲和文本用例也可以单独执行。WASI 的 xmake 构建使用 `-fno-exceptions`，无异常构建优先使用返回状态的 `OpenBinary()` 和 `OpenText()`，直接构造流时须满足其输入条件。

交叉工具链可以构建 `io_tests`。将生成的测试程序放到对应设备或运行时后，分别传入 `io`、`buffered`、`nonblocking`、`text` 和 `files`。交叉编译结果和设备运行结果分别记录。

使用 WASI SDK 可以构建并在 Node 中运行 WASI Preview 1 测试。脚本只映射本轮创建的临时目录。

```sh
xmake f --io_only=y -m release -p wasm -a wasm32 --toolchain=wasi --sdk=/path/to/wasi-sdk
xmake build io_tests
node benchmark/io/run-wasi.mjs build/wasm/wasm32/release/io_tests.wasm
```
