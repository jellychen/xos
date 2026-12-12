# Mimalloc

模块直接构建 [Microsoft mimalloc v3.7.2](https://github.com/microsoft/mimalloc/tree/v3.7.2)，以 SHA-256 校验源码归档。各目标共用 `Allocate`、`Heap` 和 `Allocator<T>` 等显式 API。支持自动接管的目标也会通过 mimalloc 分配普通 `malloc`、全局 `new` 和使用默认分配器的 STL 容器的堆存储。

## 接入已有应用

在仓库的完整构建中，给最终可执行目标添加一行 `add_deps("mimalloc")`。支持自动接管的平台无需改动业务源码、包含额外头文件或调用初始化函数。单独构建其他组件的 `--*_only=y` 配置只加载该组件的依赖。

```lua
target("my_app")
    set_kind("binary")
    add_files("main.cc")
    add_deps("mimalloc")
target_end()
```

## 平台行为

下表说明 `--mimalloc_override=auto` 的构建策略。自动接管作用于链接该依赖的程序或 WebAssembly 模块，其他进程、第三方库的私有堆和自定义分配器保持原有行为。

| 目标系统 | Xmake 配置 | 默认行为 |
| --- | --- | --- |
| Windows | `-p windows`，MSVC 动态 CRT | 自动接管。使用 `/MD` 或 `/MDd`，Xmake 部署上游 DLL 和架构对应的重定向 DLL |
| macOS | `-p macosx` | 自动接管。使用上游动态库的 dyld interposing 和 malloc zone |
| Linux | `-p linux` 或 `-p cross --target_os=linux` | 自动接管。最终链接时保留上游 ELF 分配符号 |
| FreeBSD、NetBSD、OpenBSD、DragonFly BSD、BSD | 原生 `-p bsd`，交叉编译用 `-p cross` 和 `--target_os=freebsd`、`netbsd`、`openbsd`、`dragonfly` 或 `bsd` | 自动接管。依赖目标工具链的 ELF 符号解析 |
| Emscripten | `-p wasm` | 自动接管模块内的分配 |
| WASI | `-p cross --target_os=wasi --toolchain=wasi` | 自动接管模块内的分配 |
| Android、Wear OS | `-p android`，使用对应 NDK 和 API 级别 | 显式 API |
| iOS、iPadOS | `-p iphoneos` | 显式 API |
| watchOS、tvOS、visionOS | `-p watchos`、`-p appletvos`、`-p applexros` | 显式 API |
| HarmonyOS / OpenHarmony | `-p harmony --toolchain=hdk`，使用兼容的原生 SDK | 显式 API |
| Solaris、Haiku、Cygwin | `-p solaris`、`-p haiku`、`-p cygwin`，也可用 `-p cross --target_os=<系统名>` | 显式 API |
| AIX | `-p cross --target_os=aix`，使用支持 C11 原子操作的编译器 | 显式 API。64 位构建按 AIX 的高地址映射配置上游页表 |
| Windows MinGW | `-p mingw` | 显式 API |
| Generic | `-p cross --target_os=generic --mimalloc=y` | 显式 API。要求具备匿名 `mmap`、`mprotect`、`madvise` 和 pthread 的宿主环境 |

`--mimalloc_override=required` 在不支持接管的配置上报错。用它可以防止发布构建意外退回显式模式。`--mimalloc_override=off` 保留系统分配器，模块 API 仍使用 mimalloc。可调用 `UsesMimallocForMalloc()` 检查实际的 `malloc` 归属，或对具体的容器存储调用 `IsHeapAddress(values.data())`。

显式模式保留默认 STL 分配器，适合应用和动态库之间存在不同分配边界的环境。通过模块分配的内存应交回模块释放。使用 `-p cross` 时还要选择匹配目标 ABI 的工具链和 sysroot。系统名只决定构建策略。完整构建只在识别到具体系统时默认加载模块。Generic 通过 `--mimalloc=y` 启用，裸机环境需要另行提供上游支持的内存和线程原语。

## 显式分配接口

包含 `<common/mimalloc/mimalloc.h>` 即可使用 `XOS::Common::Mimalloc`。`Allocate` 对应 `malloc`，`AllocateZeroed` 对应 `calloc`，`Reallocate` 对应 `realloc`，`Deallocate` 对应 `free`。`AllocateArray`、`AllocateZeroed` 和 `ReallocateArray` 检查元素数与元素大小乘积是否溢出。

对齐分配使用 `AllocateAligned`、`AllocateZeroedAligned` 和 `ReallocateAligned`。对齐值是非零的 2 的幂，分配大小可以是任意字节数。分配失败返回 `nullptr`，重新分配失败时原指针仍由调用方持有。

```cpp
#include <common/mimalloc/mimalloc.h>

namespace Alloc = XOS::Common::Mimalloc;

void UseAlignedStorage() {
    void* buffer = Alloc::AllocateAligned(1024, 64);
    if (buffer == nullptr) {
        return;
    }
    if (void* resized = Alloc::ReallocateAligned(buffer, 2048, 64)) {
        buffer = resized;
    }
    Alloc::Deallocate(buffer);
}
```

用 `Heap` 管理独立分配堆。需要为某个 STL 容器显式选择 mimalloc 时，可以用 `std::vector<int, Alloc::Allocator<int>>`。当 SDK 的标准库提供 PMR 时，`COMMON_MIMALLOC_HAS_PMR` 为 `1`，也可以用 `MemoryResource()` 构造 `std::pmr` 容器。`UsableSize`、`GoodSize`、`IsHeapAddress`、`Collect`、`Version` 和 `PrintStatistics` 提供查询与诊断。

Emscripten 和 WASI 的模块实现采用无异常构建。对需要返回空指针的调用，使用 `Allocate` 等字节分配接口。无异常构建中的 `Heap` 构造和 PMR 分配在内存耗尽时终止。

## 验证与基准

```sh
xmake lua benchmark/mimalloc/platform-tests.lua
python3 benchmark/run-clean.py --mimalloc_only=y -m release -y -- xmake test
python3 benchmark/run-clean.py --mimalloc_only=y --mimalloc_override=off -m release -y -- xmake test
python3 benchmark/run-clean.py --mimalloc_only=y -m release -y -- python3 benchmark/mimalloc/compare.py
```

第一条命令只检查平台选择规则。支持自动接管的平台还会运行纯链接测试，检查 `main()` 前的 C 分配、全局 `new` 和默认 `std::vector` 的真实存储归属。API 测试覆盖对齐、失败语义、独立堆、显式 STL 分配器和可用时的 PMR。自动接管模式还会检查 `vector`、`string`、`deque`、`list`、`map` 和 `unordered_map` 使用默认分配器时的堆地址。

原生接管模式下的基准用同一份源码构建两个程序，分别链接系统分配器与 mimalloc。预热后交替运行，默认比较 7 轮耗时中位数。结果包括单线程和四线程分配、混合 STL 场景以及上述六种容器的单项测试。`elapsed change` 为负表示耗时下降。容器的增长方式、数据规模和线程负载都会影响结果。

交叉编译可以先构建 `mimalloc_tests`，支持接管时再构建 `mimalloc_link_tests`。需要在目标系统运行产物才能验证实际行为。设备与模拟器的 Apple 静态库分别缓存。没有 Xmake 的 Unix 系统也可以用 `sh benchmark/mimalloc/unix-tests.sh /path/to/mimalloc-3.7.2` 对已校验的上游源码做本机验证。

WebAssembly 测试使用 Node.js 运行。安装对应 SDK 后，可以运行以下命令。

```sh
python3 benchmark/run-clean.py --mimalloc_only=y --mimalloc_override=required \
    -p wasm -a wasm32 --emsdk="$EMSDK" -m release -y -- xmake test
python3 benchmark/run-clean.py --mimalloc_only=y --mimalloc_override=required \
    -p cross -a wasm32 --toolchain=wasi --target_os=wasi --sdk="$WASI_SDK_PATH" \
    -m release -y -- xmake test
```

OpenHarmony 交叉构建使用 HDK 工具链，`--sdk` 指向 SDK 中的 `native` 目录。

```sh
python3 benchmark/run-clean.py --mimalloc_only=y -p harmony -a arm64-v8a \
    --toolchain=hdk --sdk="$OHOS_SDK_NATIVE" -m release -y -- xmake build mimalloc_tests
```
