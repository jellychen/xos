# Mimalloc

模块直接构建 Microsoft mimalloc v3.7.2，以 SHA-256 校验源码归档。各目标共用 `Allocate`、`Heap` 和 `Allocator<T>` 等显式 API。支持自动接管的目标也会通过 mimalloc 分配普通 `malloc`、全局 `new` 和默认 STL 容器的存储。

## 接入已有应用

在仓库根目录配置 `xmake f --mimalloc=y`，然后在最终可执行目标内添加依赖。自动接管由构建和链接完成。

```lua
target("my_app")
    set_kind("binary")
    add_files("main.cc")
    add_deps("mimalloc")
target_end()
```

## 平台行为

- **macOS** 使用上游动态库的 dyld interposing 和 malloc zone。`xmake install` 同时部署所需动态库。
- **Linux、BSD** 通过最终可执行文件的 ELF 符号解析接管，构建会保留上游静态库的分配符号。
- **Windows（MSVC 动态 CRT）** 使用上游重定向。应用使用 `/MD` 或 `/MDd`，Xmake 部署 mimalloc 和对应架构的重定向 DLL。
- **Emscripten、WASI** 在最终 WebAssembly 模块内接管标准分配入口，作用范围是该模块的线性内存。
- **iOS、tvOS、watchOS、visionOS、Android、OpenHarmony、MinGW** 使用上游静态库提供显式 API。移动端采用该模式，以遵循应用加载器和已有动态库的分配边界。设备与模拟器的 Apple 静态库分别缓存。

`--mimalloc_override=auto` 按上述平台规则选择，`required` 要求构建支持接管，`off` 在对应平台使用显式 API。运行时可用 `UsesMimallocForMalloc()` 检查模块调用的 `malloc` 是否实际由 mimalloc 分配。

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
python3 benchmark/run-clean.py --mimalloc_only=y -m release -y -- xmake test
python3 benchmark/run-clean.py --mimalloc_only=y -m release -y -- python3 benchmark/mimalloc/compare.py
```

链接测试验证 `main()` 前的 C 分配和普通 `new`。API 测试检查对齐分配、失败语义，以及默认 `std::vector`、`std::string`、`std::map` 的存储归属。基准将同一份源码分别与系统分配器和 mimalloc 链接，预热后交替运行并比较各工作负载的耗时中位数。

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
