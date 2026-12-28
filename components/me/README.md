# XOS::Me

只查询和设置调用进程。模块使用 C++20 和目标系统 API，不依赖其他项目组件或第三方库。
在 xmake 目标中添加 `add_deps("me")` 即可使用 [me.h](me.h)。

```cpp
#include "components/me/me.h"

namespace Me = XOS::Me;

auto cwd = Me::GetWorkingDirectory();
auto pid = Me::GetProcessId();
auto name = Me::GetProcessName();
auto bytes = Me::GetMemoryUsage();
auto usage = Me::GetResourceUsage();
auto limits = Me::GetResourceLimit(Me::Resource::OPEN_FILES);
```

查询返回独立副本。单项不可读时返回 `std::nullopt`，快照保留其他读数。内存分配异常按标准库约定传播。
Windows 和 Foundation 字符串使用 UTF-8，Unix 路径保留原始字节。路径与名称不接受内嵌 NUL。

## CPU 采样

在同一线程的定时器中周期调用 `GetCpuUsage()`。首次调用只建立基线，返回 `std::nullopt`。
之后每次计算从上次调用到本次调用的平均占用，不等待、不创建线程。一次失败会清除该线程的基线。
一颗逻辑 CPU 满载为 100%，两个核心满载为 200%。空闲时的 0% 是有效读数。

多个监控任务共用一个线程时，各自保存 [CpuSample](cpu-sample.h)，按各自的采样周期计算。

```cpp
auto before = Me::GetCpuSample();
RunWorkload();
auto after = Me::GetCpuSample();
if (before && after) {
    auto percent = Me::GetCpuUsage(*before, *after);
}
```

显式采样使用单调时钟。两个样本的进程 ID 不同、时间间隔非正或累计 CPU 时间倒退时返回空值。
`GetCpuTime()` 单独返回累计 CPU 时间，包含进程所有线程的用户态和内核态时间，不计子进程。

## 进程信息

| 接口 | 结果 |
| --- | --- |
| `GetWorkingDirectory()` | 调用时的工作目录，可与程序所在目录不同 |
| `GetProcessId()`、`GetParentProcessId()` | 当前进程及系统记录的父进程 ID |
| `GetProcessName()`、`GetExecutablePath()` | 运行时名称和可执行文件路径，路径可能含符号链接 |
| `GetArguments()` | 含程序名的参数数组，保留空参数。运行时允许修改时，读取当前可见内容 |
| `GetUserId()`、`GetGroupId()` | Unix 有效 UID、GID 的十进制字符串，Windows 令牌用户和主组的 SID |
| `GetStartTime()`、`GetUptime()` | 系统时钟启动时间和运行时长。系统校时可能影响时长 |
| `GetMemoryUsage()` | 当前驻留内存字节数。Windows 返回工作集 |
| `GetResourceUsage()` | [资源快照](resource-usage.h)，含用户态与内核态时间、当前和峰值驻留内存、虚拟内存、线程数、文件描述符或句柄数、读写字节、缺页及上下文切换次数 |
| `GetPriority()` | Unix nice 值或 Windows 优先级类别 |
| `GetCpuAffinity()`、`GetAvailableCpuCount()` | 可用的逻辑 CPU 编号和数量。读取不到亲和性时，数量采用运行库的硬件并发提示 |
| `GetResourceLimit(resource)` | [软硬限制](resource-limit.h)，覆盖打开文件、地址空间、驻留内存、数据段、栈、核心转储、输出文件及 CPU 时间 |
| `GetRestrictions()` | [系统隔离与资源约束](restrictions.h)，仅包含系统明确报告的字段。字段缺失时不能推断进程未受限 |

快照按顺序读取各项，采样期间线程和打开的文件可能变化。内存和读写量以字节计，时间间隔用
`std::chrono::nanoseconds` 表示，实际精度由系统决定。Windows 读写计数包含非文件传输。
CPU 带宽限额可以是小数，独立于可调度 CPU 数量。

## 修改设置

所有修改均需显式调用。布尔接口在系统不支持、输入无效或权限不足时返回 `false`。
涉及共享状态的操作需要调用方自行与其他线程协调，特别是相对路径访问、文件创建、信号处理和并发修改资源上限。

| 接口 | 行为与约束 |
| --- | --- |
| `SetWorkingDirectory(path)` | 改变进程工作目录，会影响所有线程后续的相对路径解析 |
| `SetProcessName(name)` | Apple 改 Foundation 进程名。Linux 系改主线程的 comm，超过 15 字节直接拒绝。可执行文件路径保持原值 |
| `SetPriority(priority)` | Unix 传入 −20 至 19，Windows 使用原生优先级类别。操作系统可能拒绝提升优先级或恢复原值 |
| `SetCpuAffinity(cpus)` | 提交非空 CPU 编号集合。Windows 编号在处理器组内有效。Linux 亲和性和 nice 操作作用于线程组首领，其他现有线程有各自的设置 |
| `SetSoftResourceLimit(resource, value)` | 只改软限制，保留硬限制。传 `std::nullopt` 请求无限。查询成功时，`soft_` 或 `hard_` 为空表示该边界无限 |
| `SetFileCreationMask(mask)` | Unix 传入 0000 至 0777，Windows CRT 仅支持所有者读写位。成功返回旧掩码，失败返回空值 |
| `SetSignalHandler(signalNumber, handler)` | 安装 C 运行时信号处置，成功返回原处置。可传 `SIG_DFL`、`SIG_IGN` 或有效的信号安全函数。返回值只保留 C 处理函数，不保存扩展信号标志 |

## 平台

[platform](platform) 内每个目标都有独立 xmake 入口，兼容系统共用同一份实现。交叉编译按目标系统选择，
例如 `--target_os=ipados`、`--target_os=wearos`。不可用的能力通过返回值表达。

| 目标 | 平台差异 |
| --- | --- |
| macOS | Mach 内存和线程计数、libproc 存储读写、App Sandbox 授权。没有硬 CPU 亲和性接口 |
| iOS、iPadOS、tvOS、watchOS、visionOS | 共享 Apple 实现。可用时返回应用剩余内存预算，桌面 libproc 读写量不可用 |
| Linux、Android、Wear OS、HarmonyOS | 使用 procfs 和调度接口。隔离信息包含 seccomp、禁止提权标志和标准挂载路径下可见的 cgroup v2 内存与 CPU 上限。受挂载及沙箱权限影响 |
| Windows、MinGW | 使用 Win32 宽字符、进程令牌、工作集、作业内存限制和 AppContainer。映像名称只读，不提供 POSIX 软硬限制 |
| BSD、FreeBSD、NetBSD、OpenBSD、DragonFly BSD | 按目标 ABI 读取 sysctl 记录。FreeBSD 另支持 CPU 亲和性及 jail 检查。映像路径和计数取决于内核暴露的字段 |
| Cygwin、MSYS | 使用 POSIX 身份及 procfs，结合 Windows 创建时间、作业成员关系和 I/O 计数 |
| Solaris、AIX、Haiku | 通过 psinfo 或 Haiku team、image 和 area 读取身份及内存。AIX 返回可访问的映像别名。未将扁平参数预览拆分为参数数组 |
| Emscripten、WASI | 使用运行时工作目录、参数及 WebAssembly 线性内存容量。宿主 PID 和驻留内存不可用，WASI 仅在宿主提供进程 CPU 时钟时采样 |
| generic | 使用标准文件系统、处理器时钟和 C 信号处置。无法从标准库获知的进程身份和资源数据为空 |

## 构建与测试

在仓库根目录执行下列命令。独立构建只需要模块本身，存在相邻的 `benchmark/me` 时也会加载测试目标。

```sh
xmake f -P components/me -F xmake.lua
xmake build -P components/me -F xmake.lua me
python3 benchmark/run-clean.py --me_only=y
```
