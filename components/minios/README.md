# MiniOS

MiniOS 是以小于 **10 MB** 为整机镜像预算的类 Unix 系统，使用 freestanding C++20 和各架构的启动汇编。AArch64 默认以 **16 MiB 虚拟机 RAM** 在 QEMU 启动，其他架构沿用 8 MiB。AArch64 读取设备树并启用所有可用 CPU，启动器会在 CPU 数量需要时增加 RAM。AArch64 是首个具备 EL0 用户态、抢占调度、虚拟内存、磁盘文件系统和网络的目标。内核与只读系统镜像独立构建，用户态 Shell 可以从系统镜像按路径启动静态 ELF。

AArch64 系统卷默认移除内置静态程序的符号表。需要保留符号时，请在独立构建目录使用 `make ARCH=arm64 BUILD=build-symbols USER_SYMBOLS=1 all`。

项目参考 vibeOS 的单体内核分层、静态 ELF 装载、用户指针检查、一次性调度定时器、网络协议分层和传输定时器，以及交替提交的磁盘镜像。MiniOS 同时使用按页增长的对象池和有容量上限的设备表，提供原生 POSIX 运行库和可执行静态 musl 程序的 Linux AArch64 ABI。 [vibeOS 源码](https://github.com/DimitriFourny/vibeOS) · [调度器](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/sched/mod.rs) · [ELF 装载器](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/proc/elf.rs) · [进程启动](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/proc/spawn.rs) · [磁盘格式](https://github.com/DimitriFourny/vibeOS/blob/main/libs/fs/src/lib.rs) · [网络栈](https://github.com/DimitriFourny/vibeOS/blob/main/libs/net/src/stack.rs) · [TCP](https://github.com/DimitriFourny/vibeOS/blob/main/libs/net/src/tcp.rs)

各模块的可运行范围和待补项见[实现状态](STATUS.md)。四种 I/O 接口的能力和测试见 [AArch64 事件接口](#aarch64-事件接口)。

## 进程资源与优先级

九个目标均提供 [sys/resource.h](user/include/sys/resource.h) 和 [nice](user/include/unistd.h)。线程共享本进程的限制与 nice 值，子进程继承副本，exec 保留两者。先用 `getrlimit` 记录原值，再用 `setrlimit` 调低软限制。降低硬限制后，当前进程不能自行调回。系统扩展 `prlimit` 支持一次交换旧值与新值。

`getpriority` 与 `setpriority` 支持 `PRIO_PROCESS`、`PRIO_PGRP` 和 `PRIO_USER`。查询进程组时返回组内最小的 nice 值。调用 `nice` 或 `getpriority` 前将 errno 置零，因为 -1 也可能是合法结果。当前所有进程使用用户 ID 0。

在仓库根目录运行 `python3 benchmark/minios/thread-life.py --program resources --repeat 5` 可核对各架构的继承、错误和回收行为。[跨架构实测范围](POSIX-GAPS.md#进程资源与优先级)与 [AArch64 资源限制表](#aarch64-资源限制)分别维护。

## RISC-V

从仓库根目录执行。已有启动包时可使用第一条命令。自行构建需要具备 RV64 后端的 Clang、ELF 版 LLD、LLVM 工具、Python 3 和 `qemu-system-riscv64`。可通过 `CLANGXX` 指定交叉编译器。

```sh
sh components/minios/build/minios-qemu/run.sh riscv64
make -C components/minios ARCH=riscv64 all user-sdk
make -C components/minios ARCH=riscv64 SMP=4 MEMORY=8M run
xmake minios -P components/minios --arch=riscv64
```

在 `mini>` 执行 `run hello`，应看到 `hello from riscv64 user mode` 和退出状态 0。再执行 `mem` 检查 16 个分配页已归还。默认单核，可用 `SMP=1` 至 `SMP=8`。启动包采用默认核数。

[启动代码](arch/riscv64/boot.S)从物理地址 `0x80000000` 进入机器态，使用 `-bios none`。[设备树](arch/riscv64/topology.cc)提供从 0 开始连续的 hart 编号和 CLINT 时基。主核通过 PLIC 接收 16550 串口中断，工作核使用本地计时器抢占和软件中断唤醒。切换映射后，各核在再次执行用户指令前刷新本地地址转换与指令缓存。

[用户态](arch/riscv64/foreground-frame.h)使用原生整数 LP64 ABI，`ecall` 的调用号在 `a7`，前三个参数在 `a0` 至 `a2`，返回值在 `a0`。`tp` 保留给当前 hart 编号。仅装载原生静态 ELF64，拒绝硬浮点 ABI。用户窗口 128 KiB，采用 4 KiB 页。写代码页或执行数据页以状态 139 结束，执行特权指令以状态 132 结束。RV32、浮点与向量上下文、SBI 固件和实体开发板尚未覆盖。验证范围见[运行记录](STATUS.md#risc-v)。

## 自适应内存

在 `components/minios` 目录执行。前两种启动方式任选一种，退出 QEMU 后再运行测试。

```sh
make -s ARCH=armv6 MEMORY=192K run
xmake minios -P . --arch=armv6 --memory=200K --run
make -s ARCH=arm64 MEMORY=6G SMP=4 run
make -s adaptive-memory-check
```

从仓库根目录运行 `xmake minios -P components/minios --arch=armv6 --memory=200K --run` 可直接选择独立工程。ARMv6 在传入小于 1024K 的容量时自动选择小内存构建。在更大容量下使用同一构建，给 Make 加 `RAM_PROFILE=adaptive` 或给 Xmake 加 `--adaptive`。

ARMv6 默认小内存配置使用原始串口，关闭 `io.pty` 和 `devices.desktop`。运行 `make -s ARCH=armv6 MEMORY=192K list-module-groups` 可查看按内存配置关闭的开关。显式指定 `MODULE_CONFIG` 或 Xmake 的 `--modules` 时使用板级配置，仍需满足链接预算。[自适应内存测试](../../benchmark/minios/adaptive-memory.py)还验证了只开启 `io.pty` 的配置，192 KiB 和 200 KiB 启动后分别有 8 页和 10 页可分配。

ARMv6 小内存构建把系统卷、静态数据和异常栈计入链接预算。启动器在 `0x100` 写入从地址零开始的单段 `ATAG_MEM`，大小必须按 4 KiB 对齐，范围为 192 KiB 至 256 MiB。缺少标签时按 192 KiB 启动。更换容量无需重新编译。使用 `mem` 检查剩余页，`run hello` 启动用户程序。192 KiB 和 200 KiB 下初始分别空闲 4 页和 6 页，应用大小与并发数仍受实际空闲页限制。

[小内存套接字测试](../../benchmark/minios/adaptive-memory.py)额外生成仅开启 `io.local_sockets` 的裁剪配置，在 192 KiB 和 200 KiB 下检查耗尽内存、端点分配、接收队列扩容失败、重试及页回收。这个测试使用单独的系统卷，完整的跨进程用例运行在 8 MiB 下。

AArch64 默认从设备树读取内存段，根据 CPU 物理地址位宽和保留区限制分配范围。高端用户页在各段内按需建立引用计数，耗尽后可使用低端页。输入 `ram` 查看启动内存段大小、高端可用总页数、在用页数和已分配过的最高物理页地址（MiB）。单进程地址窗口没有随物理内存扩大，连续内核分配和 DMA 仍依赖低端内存。

[内存回归](../../benchmark/minios/kernel-comparison.md#具名信号量与自适应内存)验证了 AArch64 连续 6 GiB 和位于 2 TiB 物理地址的独立 16 MiB 内存段。后者要求至少 42 位物理寻址，测试使用 `ARM64_CPU=max`。尚未验证整机装满 2 TiB，也未把这两种内存布局移植到其余七个目标。

## 调度数据与缓存行

按访问频率和写入者安排内核字段。一起访问的字段相邻存放，顺序扫描的索引用连续数组，启动数据和大块栈空间独立放置。不同核频繁写入的状态需要检查伪共享。优先分离有争用的写入，避免给低资源设备上的每个对象都增加填充。`kernel/cache-line.h` 的 64 字节是当前布局策略，具体硬件仍需测量。

修改调度结构时用 `sizeof` 和 `offsetof` 约束关键边界，检查最终链接地址及每核内存开销。先用相同队列操作对比不同规模下的布局，再用多核并发和整机负载检查回退。详见[调度数据与缓存行](../../benchmark/minios/kernel-comparison.md#调度数据与缓存行)。

## C 线程与断言

完整配置内置 `<threads.h>` 和 `<assert.h>`。在 [xmake.config.lua](xmake.config.lua) 的 `runtime` 组中可以单独关闭两个模块。按板级配置编译应用时使用同一份 `MODULE_CONFIG`，运行 `make ARCH=arm64 MODULE_CONFIG=/path/to/board.lua sdk-compiler` 获取逐行列出的编译器和参数。

| 开关 | 开启时 | 关闭时 |
|---|---|---|
| `c_threads` | 25 个 C 线程函数、`timespec_get` 和按需分配的线程局部存储。SDK 使用 `-femulated-tls` | SDK 定义 `__STDC_NO_THREADS__=1`，移除 C 线程入口、编译器存储支持和 `TIME_UTC`。基础 pthread、时钟与休眠接口仍可用 |
| `assertions` | `assert` 写入标准错误并调用 `abort`，可独立关闭 `stdio` | 移除诊断实现和 `abort`。应用若选择禁用断言，可在包含头文件前定义 `NDEBUG` |

两个开关默认开启。旧配置省略新字段时沿用默认值。只定义 `NDEBUG` 会取消对应源文件中断言表达式的求值，其他代码仍可使用 `abort`。详细限制见[接口与行为复测](POSIX-GAPS.md#c-线程与断言)。

```sh
python3 ../../benchmark/minios/sdk-parity.py --check-c-threads
python3 ../../benchmark/minios/locale-profiles.py --threads --repeat 2
```

## 控制台与文件流

在 `mini>` 使用 `cp SRC DST`、`mv SRC DST` 和 `wc -c NAME` 操作九架构的内存文件。文件名使用单个短名称。复制需要可用空间，改名可以在内存页耗尽时进行。要查看实际打包的用户程序，在本目录运行 `make ARCH=arm64 list-programs`。

AArch64 输入 `sh` 可运行独立程序。例如在可写目录中执行以下命令。

```sh
mkdir -p work/docs
echo hello | tee work/docs/a
cp work/docs/a work/docs/b
head -n 1 work/docs/a
tail -n 1 work/docs/b
wc -lwc work/docs/a work/docs/b
rm work/docs/a work/docs/b
rmdir -p work/docs
```

默认运行库提供 [stdio.h](user/include/stdio.h) 和三条标准流，正常返回用户入口时会刷新输出。可用 `runtime.stdio` 裁剪。详见[接口和未验收范围](POSIX-GAPS.md#文件流与控制台)。

### 宽字符流与内存流

九个目标共用两个可独立关闭的 [runtime 开关](xmake.config.lua)。关闭 `stdio` 会自动关闭这两项。使用裁剪后的 SDK 时，请同时使用该构建生成的模块配置。

| 需要的接口 | 在 `stdio` 之外还需开启 |
|---|---|
| `fwide`、`fgetwc`、`fputwc`、`fgetws`、`fputws` 及宽字符回推等 | `wide_io` |
| `fmemopen` 固定缓冲区和 `open_memstream` 可增长字节流 | `memstream` |
| `open_wmemstream` 可增长宽字符流 | `memstream` 和 `wide_io` |

`wide` 控制宽字符串和字符分类，可以单独关闭。文件首次确定为宽字符流时保存当前线程的编码。需要 UTF-8 文件内容时，在首次宽字符操作前选择 C.UTF-8。原生宽字符内存流直接存储 `wchar_t`。

`open_memstream` 和 `open_wmemstream` 在成功刷新或关闭后交付指针和长度。继续写入可能改变地址。关闭后由调用者用 `free` 释放最终缓冲区。内存流没有可供 `poll` 等接口使用的描述符。

**升级 SDK 时请重新编译使用 `fpos_t` 的应用和依赖库。** [位置对象](user/include/file-position.h)现在同时保存偏移与解码状态，旧版二进制的对象大小与新版不兼容。详见[行为与限制](POSIX-GAPS.md#宽字符流与内存流)。

### 语言环境与宽字符

默认从 C 语言环境启动。要处理 UTF-8 文件名和文本，可在单线程初始化时调用 `setlocale(LC_CTYPE, "C.UTF-8")` 并检查返回值。多线程程序可以用 `newlocale` 创建对象、`uselocale` 选择线程环境。先恢复原选择，确认没有其他线程使用后再调用 `freelocale`。`MB_CUR_MAX` 在 C 环境为 1，在 UTF-8 环境为 4。

在 [xmake.config.lua](xmake.config.lua) 的 `runtime` 组选择以下开关。关闭依赖只影响最终生效的配置，保留其余开关的设置。

| 开关 | 保留能力 | 依赖 |
|---|---|---|
| `locale` | 进程和线程语言环境、显式区域参数 | 无 |
| `langinfo` | 查询编码、时间和数字等信息 | `locale` |
| `multibyte` | 可续接的单字符、字符串、UTF-16 和 UTF-32 转换 | 无 |
| `utf8` | C.UTF-8 以及格式化输入输出的多字节路径 | `locale` 和 `multibyte` |
| `wide` | 宽字符分类、大小写、字符串、内存与整数转换 | 可独立保留。带 `_l` 的入口另需 `locale` |

低内存设备仅需单字节转换时，可以关闭 `utf8`，也可以关闭 `locale` 并保留 `multibyte` 或 `wide`。`stdio` 的宽字符字段在这种配置下仍能读写全部单字节值。[测试范围与缺口](POSIX-GAPS.md#语言环境与宽字符)列出了各配置验证过的行为。

### 整数和格式化输入

运行库的四个独立开关位于 [xmake.config.lua](xmake.config.lua) 的 `runtime` 分组。默认都开启，旧板级配置省略这些字段时沿用默认值。

| 开关 | 提供的功能 | 关闭后的影响 |
|---|---|---|
| `arithmetic` | `abs/labs/llabs` 与 `div/ldiv/lldiv` | 保留原有字符串整数转换和独立的最大宽度运算 |
| `inttypes` | `imaxabs/imaxdiv`、`strtoimax/strtoumax` 和 `wcstoimax/wcstoumax` | 移除六个函数，类型与格式宏仍可用于其他库 |
| `scanf` | `scanf/fscanf/sscanf` 和对应的可变参数入口 | 也移除 `float_input`，格式化输出仍可用 |
| `float_input` | 输入十进制、十六进制和特殊浮点数 | 保留整数和字符扫描。读取浮点字段遇到可用输入时报告 `ENOTSUP` |

用 [inttypes.h](user/include/inttypes.h) 的格式宏可在不同字长下匹配实际参数类型。下面的例子要求输入包含一个最多四位的十六进制字段和一个短名称，拒绝多余尾缀。

```cpp
#include "user/include/inttypes.h"
#include "user/include/stdio.h"

/**
 * @brief Reads an identifier and a bounded name from a complete record.
 * @param text Input with a hexadecimal code and a dash.
 * @param id Output identifier, assigned only for a complete record.
 * @param name Output buffer for up to 15 letters plus the terminator.
 * @return True if the entire record was accepted.
 */
bool ParseDevice(const char* text, uint16_t& id, char (&name)[16]) noexcept {
    uint16_t code = 0;
    int      end  = -1;
    if (sscanf(text, "%4" SCNx16 "-%15[a-z]%n", &code, name, &end) != 2 ||
        end < 0 || text[end]) {
        return false;
    }
    id = code;
    return true;
}
```

普通的 `%s` 和 `%[` 要为结尾零字节留出空间。`%ms`、`%m[`、`%mc` 的成功结果由调用方用 `free` 释放，`%c` 不附加结尾零字节。输入默认使用 C locale，具体边界见[行为验收](POSIX-GAPS.md#整数和格式化输入)。

### 格式化输出

九架构默认提供 `printf`、`fprintf`、`dprintf`、`snprintf`、`sprintf`、`asprintf` 和对应的 `v` 入口。使用 `snprintf` 时，返回负数表示失败，非负返回值大于等于缓冲区大小说明没有空间完整保存内容和终止符。分配式输出成功后用 `free` 释放结果。

```cpp
#include "user/include/stdio.h"
#include "user/include/stdlib.h"

int PrintSample(unsigned id, double value) noexcept {
    char* line = nullptr;
    if (asprintf(&line, "sensor-%04u %.2f", id, value) < 0) {
        return -1;
    }

    const int status = puts(line);
    free(line);
    return status;
}
```

请沿用本工程的目标 ABI。AArch64 用户程序使用完整的可变参数调用约定，不带内核的 `-mgeneral-regs-only`。x86 和 x64 目标使用对应 `config.mk` 中的软浮点选项，包含 `-mno-80387`。x64 无 SSE 和 x87 时，调用方将 double 参数按整数寄存器和栈传递。混用其他 ABI 会读错参数。

AArch64 Shell 提供独立的 `printf` 命令。下面三条命令分别输出两行带编号的文本、交换两个实参，以及向管道写入包含零字节的三个字节。

```sh
printf '%s:%04d\n' sun 010 moon 0x10
printf '%2$s %1$s\n' first second
printf '%b' 'a\000b' | wc -c
```

关闭 `commands.printf` 只去掉命令，关闭 `runtime.stdio` 会同时移除文件流、宽字符流、内存流、格式化库、printf 命令和 tail。命令目前接受整数和字节串，浮点格式由 C 库提供。详见[已测格式与限制](POSIX-GAPS.md#格式化输出)。

## 驱动快速入门

[从一个时钟驱动开始](drivers/README.md#一分钟运行时钟驱动)。使用 `DRIVER_SOURCE` 接入内置源码，AArch64 另可开启 `devices.driver_modules` 加载独立的 `.drv` 文件。输入 `drivers` 查看绑定数量，`driver call NAME OP VALUE` 发送同步请求。仅允许使用可信驱动和引导卷。

## 文件名匹配和路径展开

九架构 SDK 提供 `<fnmatch.h>` 和 `<glob.h>`。`fnmatch` 只匹配字符串，`glob` 按组件搜索文件系统。`globfree` 释放结果，包括中断时已生成的路径。关闭 runtime 组会移除这些接口，关闭 fnmatch 同时移除 glob。

九架构启用用户态 Shell 和 `runtime.glob` 后，未引用的参数和命令名支持路径展开。例如 `echo /bin/e?ho` 输出 `/bin/echo`，`echo '/bin/e?ho'` 保留字面值。输入 `set -f` 或 `set -o noglob` 暂停展开，使用 `set +f` 或 `set +o noglob` 恢复。启动脚本时可用 `sh -f FILE`。当前每级命令含程序名最多 12 个参数。更多限制见[匹配规则和实测范围](POSIX-GAPS.md#文件名匹配和路径展开)。

## 九架构命令行

默认镜像启动后，在 `mini>` 输入 `sh`。在 `sh$` 提示符下可以运行以下命令。八个前台目标的控制台启动程序只传入空环境，Shell 使用自身的命令搜索规则。

```sh
uname -a
basename /src/sample.cc .cc
dirname /src/sample.cc
echo hello | wc -c
printf '%s %04d\n' test 7 > /log
cat /log
exit
```

八个前台目标也支持直接输入 `run uname -m` 或 `run sh -c 'echo abc | wc -c'`。控制台启动向量最多 12 项，含程序名，每项含结尾零字节至多 96 字节。控制台只处理参数分隔、引用和转义。管道、变量、重定向和路径展开交给用户态 Shell。AArch64 直接输入 `sh`，其余目标的 `run` 入口与 AArch64 控制台的命令集有差异。

## 模块配置

减少启动镜像时，可复制 [xmake.config.lua](xmake.config.lua) 并按组编辑。八个前台目标默认在系统卷中放入 Shell 和 18 个通用命令。将 `commands.foreground_tools` 设为 `false` 会移除这些程序，保留内核监控台和另行选择的 `hello`。ARMv6 小内存默认配置自动采用此选择。显式指定 MODULE_CONFIG 将采用板级文件中的设置，192 KiB 配置须自行控制工具和驱动体积。若需要保留工具，可分别关闭 `commands.shell`、`commands.utilities` 或单项命令。关闭 `runtime.identity` 同时移除内核标识查询、兼容调用、两个库函数和 `uname` 命令。关闭 `runtime.libgen` 同时移除 `basename` 和 `dirname`。关闭 `runtime.endian` 只移除 12 个转换函数。

```sh
make ARCH=mips MODULE_CONFIG=/path/to/board.lua list-module-groups
make ARCH=mips MODULE_CONFIG=/path/to/board.lua list-programs
make ARCH=mips MODULE_CONFIG=/path/to/board.lua all user-sdk
```

`io.named_semaphore` 和 `io.named_memory` 可独立关闭。九架构可通过 `sem_open("/ready", O_CREAT | O_EXCL, 0600u, 0u)` 创建信号量。使用完毕后每次打开都要配对 `sem_close`，由所有者调用 `sem_unlink("/ready")` 删除名称。详见[具名信号量](POSIX-GAPS.md#具名信号量)。

[Xmake 配置表](xmake.config.lua)将 80 个模块开关分为 9 组。每组的 `enabled` 是总开关。例如，将 `formats` 组的 `enabled` 改为 `false` 即可移除六种外置磁盘格式，保留快照、文件卷和 tmpfs。重新开启该组时，组内各项仍沿用原来的设置。

| 分组 | 模块开关 | 依赖和范围 |
|---|---|---|
| `storage` 存储与挂载 | filesystem、snapshot、minivol、tmpfs、symlinks | filesystem 控制持久存储和 formats 组。tmpfs 和符号链接可独立开关 |
| `formats` 磁盘格式 | ext2、ext4、fat12、fat16、fat32、exfat | 依赖 filesystem，九个架构可分别选择 |
| `networking` 网络与域名解析 | network、host | 九架构地址转换与内置协议、服务查询。AArch64 另有外部网络与 DNS。关闭 network 后移除上述接口和 host，九架构仍可独立开启本地套接字 |
| `remote` 远程文件系统 | webdav、webdav_write、webdav_locks、nfs、nfs_write | 两种服务默认关闭，各自需要 network 和 entropy。写入依赖对应服务，锁依赖 webdav_write |
| `devices` 图形与设备 | desktop、entropy、usb_storage、driver_modules | PC 的 usb_storage 需要 filesystem 和至少一种磁盘格式。AArch64 的 driver_modules 允许从可信系统卷加载驱动。两者默认关闭。AArch64 图形会话与输入设备，entropy 也控制 PC 的 PCI 随机数驱动 |
| `io` 事件与 I/O | pty、local_sockets、select、epoll、kqueue、io_uring、splice、file_locks、named_memory、named_semaphore、mqueue | 九架构均支持伪终端、本地套接字、select、pselect、具名共享内存、具名信号量和优先级消息队列。其余开关控制 AArch64 事件通知、异步 I/O、管道传输和文件锁 |
| `debug` 诊断 | diagnostics、profile | 启动自检程序和内核延迟采样 |
| `runtime` 运行时 | loader、python、micropython、c_threads、assertions、stdio、wide_io、memstream、scanf、float_input、arithmetic、inttypes、locale、langinfo、multibyte、utf8、wide、fnmatch、glob、libgen、endian、identity | [C 线程与断言](#c-线程与断言)可分别开关。libgen 提供路径分解，endian 提供整数端序转换，identity 提供 uname 和 gethostname。glob 依赖 fnmatch，tail、printf、scanf、wide_io 和 memstream 依赖 stdio。float_input 依赖 scanf。[语言环境与宽字符](#语言环境与宽字符)可以分别裁剪。AArch64 动态加载器和可选解释器。解释器默认关闭，分别通过 PYTHON_ELF、MICROPYTHON_ELF 指定已适配的静态文件。python 开启后系统卷预留 6 MiB，默认 RAM 64 MiB |
| `commands` 命令与示例 | shell、hello、foreground_tools、utilities、echo、cat、wc、ls、env、pwd、mkdir、mv、box、cp、rm、rmdir、head、tail、tee、basename、dirname、uname、printf | utilities 控制其后的命令。box 仅支持 AArch64。八个前台目标可用 foreground_tools 一次移除 Shell 和用户工具，hello 单独控制 |

九架构的 [symlink、symlinkat、readlink 和 readlinkat](POSIX-GAPS.md#符号链接)由 `storage.symlinks` 控制。链接目标最多存放 255 字节，最多连续展开 40 次。八个前台目标使用内存根和一级子目录，解析路径仍受 64 字节缓冲区限制。默认配置可在本目录运行 `python3 ../../benchmark/minios/thread-life.py --program links --repeat 5`。

在仓库根目录复制配置后修改布尔值。Xmake 与 Make 使用[同一个校验器](tools/modules.py)，也接受旧版完整平铺表。不能混合两种格式。旧版缺少的 fat12、fat16、usb_storage、driver_modules、nfs、nfs_write 默认为关闭，mqueue、symlinks、新运行库及命令开关沿用开启。未知、重复、遗漏必填字段、分组错误及非布尔值都会中止构建，即使对应分组已关闭。

```sh
cp components/minios/xmake.config.lua /tmp/minios-board.lua
xmake minios -P components/minios --list-groups --modules=/tmp/minios-board.lua
make -C components/minios MODULE_CONFIG=/tmp/minios-board.lua list-module-groups
make -C components/minios MODULE_CONFIG=/tmp/minios-board.lua list-modules
xmake minios -P components/minios --arch=all --modules=/tmp/minios-board.lua
make -C components/minios ARCH=arm64 MODULE_CONFIG=/tmp/minios-board.lua all
make -C components/minios module-check
```

分组清单中，`off (group)` 表示总开关关闭，`off (dependency)` 表示缺少依赖，`off` 表示该项本身关闭。`list-modules` 继续输出排序后的有效模块名，供脚本读取。两种清单都反映配置选择，具体架构仍受移植范围限制。

启动、调度、基础内存管理、串口监视器和基础 VFS 是必需组件。可选功能只在已有移植的架构生效。关闭某项后，保留的 ABI 入口可能返回不支持。切换配置会触发重编译，独立并发构建请指定不同 BUILD 目录。[配置测试](../../benchmark/minios/module-check.py)在同一目录切换六组配置并检查实际链接符号。

## NFS 远程盘

AArch64 提供只共享 `/share` 的 [NFSv3](https://www.rfc-editor.org/rfc/rfc1813.html) 服务。默认关闭。在本目录复制 `xmake.config.lua` 为 `/tmp/nfs.lua`，将 `remote.nfs` 设为 `true`，需要写入再开启 `remote.nfs_write`。保留 network、entropy 和 shell。跨重启保存时保留 filesystem、snapshot 和独立数据盘。

```sh
make ARCH=arm64 MODULE_CONFIG=/tmp/nfs.lua run-system
```

在 `mini>` 输入 `sh`，再在 `sh$` 输入 `exec nfs`。默认将宿主机 `127.0.0.1:12049` 转发至系统 TCP 2049，可用 `NFS_BIND` 和 `NFS_PORT` 修改。MOUNT v3 和 NFS v3 共用这个端口。另一台电脑可以通过受信任的加密隧道转发端口。客户端参数可从 `vers=3,proto=tcp,port=12049,mountvers=3,mountproto=tcp,mountport=12049,nolock` 开始调试，导出路径是 `/share`。尚未完成原生挂载验收。

只在隔离环境使用。当前 [RPC](https://www.rfc-editor.org/rfc/rfc5531.html) 接受 AUTH_NONE 和 AUTH_SYS，未验证身份，也不加密。不要将服务直接暴露给不受信任的主机。最多八条连接，逐个处理请求，单次数据上限 4096 字节。文件句柄仅在服务运行期间有效。缺少锁管理、请求重放缓存、精确可用空间和完整属性设置。`make nfs-check` 使用独立客户端和临时盘检查读写、目录操作、只读拒绝及重启后的数据。

## WebDAV 远程盘

AArch64 可以把本机的 `/share` 作为一个远程盘共享。修改配置副本中的开关，保留其余配置项。默认不编译服务，默认转发只监听宿主机回环地址。

```lua
network = true,
entropy = true,
shell = true,
webdav = true,
webdav_write = true,
webdav_locks = true,
```

在仓库根目录启动。需要跨重启保存文件时保留 snapshot 和 filesystem，并使用独立的 MiniOS 数据盘。不要把其他格式的卷当成该数据盘。

```sh
make -C components/minios ARCH=arm64 MODULE_CONFIG=/tmp/minios-board.lua run-system
```

在 `mini>` 输入 `sh`，再在 `sh$` 输入 `exec webdav`。服务使用 TCP 8080，打印用户名 `mini` 和本次启动的随机密码。服务占用前台，不要分享串口日志。只读共享将 webdav_write 设为 false，锁代码也随之移除。关闭 network 或 entropy 会排除整个服务。

推荐在另一台电脑使用现有 SSH 帐户连接运行 QEMU 的宿主机，保持这个终端打开。

```sh
ssh -N -L 18080:127.0.0.1:18080 user@host
```

随后用 WebDAV 客户端连接 `http://127.0.0.1:18080/`。在 macOS 的 Finder 按 Command-K 输入该地址，或在另一个终端运行以下命令。用户名和密码在提示时输入。

```sh
mkdir -p "$HOME/MiniOS"
mount_webdav -i http://127.0.0.1:18080/ "$HOME/MiniOS"
ls "$HOME/MiniOS"
umount "$HOME/MiniOS"
```

也可使用浏览器或 `curl -u mini http://127.0.0.1:18080/`。如需在隔离测试网中直接访问，可在启动命令追加 `WEBDAV_BIND=192.168.1.20 WEBDAV_PORT=18080`，将示例 IP 换成宿主机网卡地址，客户端连接 `http://192.168.1.20:18080/`。HTTP Basic 不加密凭据和文件，禁止将明文服务暴露到公网。[认证协议](https://www.rfc-editor.org/rfc/rfc7617.html)

实现 [WebDAV](https://www.rfc-editor.org/rfc/rfc4918.html) 子集，支持 OPTIONS、PROPFIND、GET、HEAD，可选 PUT、DELETE、LOCK、UNLOCK。串行服务，固定属性集，一次仅支持一个 300 秒的独占写锁。只共享单层普通文件，文件名最多 31 个 ASCII 字符，限字母、数字、下划线、短横线和点，禁止点开头。上传需要 Content-Length，最大 64 KiB，提交前暂存到保留名称 .webdav-part。尚无目录创建、MOVE、分块上传、TLS 和 SMB。没有验证所有系统和应用的保存流程。

`make -C components/minios webdav-check` 在本机回环网络验证鉴权、路径限制、文件锁、内容完整性、只读构建和重启持久化。macOS 另可执行 `python3 benchmark/minios/webdav.py --mount` 验证原生临时挂载、读写与卸载。

## 可移动介质和临时卷

在本目录执行 `make media-check` 运行九架构[存储测试](../../benchmark/minios/media.py)，需要 QEMU、e2fsprogs 和 Python 的 FATtools。部分格式也可使用 mtools 配合 fsck_msdos 或 fsck.fat。测试使用默认配置，AArch64 通过用户 Shell 启动程序。可用 `make ARCH=arm64 run-media DISK=/absolute/path/to/copy.raw` 接入单个外置卷。使用未分区、每扇区 512 字节、已正常卸载的可信卷副本，写入会直接改变文件。外置数据盘独立于 10 MB 启动镜像预算。

- AArch64 通过 VirtIO 块设备访问。其余八个 QEMU 目标默认由[宿主工具](tools/media_port.py)转发共享内存中的扇区请求，尚未验证实机控制器。
- 自动识别卷后通过绝对路径 `/media/docs/volume-test.bin` 打开普通文件。支持 ASCII 多级路径、stat、lstat、fstat、读取、定位、已分配并初始化范围内的覆盖、fsync 和关闭。尚不支持目录枚举、新建、扩容、截断、删除、重命名、符号链接和日志恢复。不能把检查过的几何参数视为完整介质校验。
- ext2 使用直接块和一至三级间接块，实测覆盖至二级。ext4 使用 extent。支持 1、2、4 KiB 块，本轮以 1 KiB 块验证。FAT12、FAT16 和 FAT32 支持短名称和 ASCII 长名称。exFAT 支持单 FAT、连续分配和簇链，文件有效长度须等于数据长度。
- tmpfs 使用 mkdir 创建空目录，再调用 `mount(nullptr, "/work", "tmpfs", 0, nullptr)`。打开文件或挂载目录会阻止卸载，关闭后 umount 释放数据。八个前台目标可以直接在一级内存目录内用 openat 创建文件，挂载前须清空该目录并关闭目录句柄。八个前台目标支持根目录下的单层挂载，与内存根共享 16 页池，单文件上限 4095 字节。

### PC USB 存储

在本目录复制 `xmake.config.lua` 为 `/tmp/usb.lua`，启用 `devices.usb_storage`，保留 filesystem 和所需格式。x86 和 x64 可直接通过 UHCI 读取一个全速 USB 大容量存储设备，使用 SCSI 透明命令和批量传输协议。支持 512 字节扇区的裸卷和 MBR 支持的主分区。写入会直接修改镜像，只提供可信、已卸载且可丢弃的副本。

```sh
make ARCH=x86 MODULE_CONFIG=/tmp/usb.lua USB_DISK=/absolute/path/to/copy.raw run
MODULE_CONFIG=/tmp/usb.lua python3 ../../benchmark/minios/media.py --usb
MODULE_CONFIG=/tmp/usb.lua python3 ../../benchmark/minios/media.py --usb --mbr
```

使用 QEMU 的 piix3-usb-uhci 和 usb-storage 验证。GPT、集线器、EHCI、xHCI、拔出后更换设备、其他架构的 USB 控制器和实体 U 盘仍待验证或实现。文件写入范围沿用上节约束。

## 架构与源码

- `arm64` 使用 Cortex-A53，运行于 `virt`，支持 GICv2、GICv3、PL011、VirtIO-MMIO 网卡、磁盘、随机数和输入设备。
- `armv6` 使用 ARM1136，运行于 VersatilePB。`armv7` 和 `armv7-thumb` 分别在 Cortex-A15 上运行 A32 和 Thumb-2 内核。
- `x86` 和 `x64` 运行于 QEMU PC。`x64` 由 Multiboot 进入 32 位保护模式，再切换到 64 位长模式。
- `mips` 和 `mipsel` 分别使用大端和小端 MIPS32 Release 2，运行于 Malta 24Kf。
- [`riscv64`](arch/riscv64) 在 QEMU `virt` 上使用 RV64IMAC、Zicsr 与 Zifencei，采用小端 LP64 和 Sv39。

每个目标拥有自己的 `arch/<ARCH>/boot.S` 和 `config.mk`。板级硬件放在 `arch/` 和 `drivers/`，调度、信号及 ELF 装载位于 `process/`，AArch64 用户 ABI 适配位于 `compat/aarch64/`，文件系统和协议栈分别位于 `fs/` 和 `net/`。源码统一以 `components/minios` 为 include 根，项目头文件使用 `arch/platform.h` 这样的根目录相对路径。

九个目标共用固定时间的页槽分配和回收、分配时清零，以及前台内核的一次性定时器等待。串口进入 `mini>` 后运行 `sleep 120` 可验证定时器到期唤醒。Arm 使用 SP804 或通用定时器，PC 使用 PIT，MIPS Malta 使用 CP0 Count／Compare，RISC-V 使用 CLINT。休眠期间 CPU 通过中断唤醒，短计数器可以分段覆盖较长等待。

### 驱动开发

九个架构的启动串口共用 [C++20 驱动框架](drivers/README.md)。在内核串口输入 `devices` 可查看总线、设备 ID、IRQ 和实际绑定。AArch64 统一扫描 32 个 VirtIO-MMIO 槽位，按 IRQ 直接定位设备。网卡和输入队列按需分配物理页。键鼠中断只唤醒图形输入等待队列，管道和 PTY 仍可唤醒同时监视输出的桌面。

九个目标都能在 `mini>` 使用 `drivers`、`driver load NAME`、`driver unload NAME` 和 `driver retry` 管理内置的平台驱动。x86、x64 可用 `pci` 查看已配置桥后的设备，支持 PCI 串口和 VirtIO 随机数设备运行时插拔。兼容接口、板级约束和例子见[驱动指南](drivers/README.md)。

### x86、x64、ARM32、MIPS32 和 RV64 用户态

九个目标均可用 `make ARCH=目标名 user-sdk` 构建原生静态库。八个前台目标用 [foreground.ld](user/foreground.ld) 链接，自行提供 _start，示例见 [hello](user/programs/foreground-hello.cc)。[共用接口与差异](POSIX-GAPS.md#九架构公开接口)按实际链接和运行结果记录。

九个目标共享[用户堆和私有匿名映射](POSIX-GAPS.md#私有映射与用户堆)。八个前台目标将堆、栈和 ELF 放在 128 KiB 的固定窗口中。普通分配使用线程缓存，大块分配直接映射，内存不足时可用 `MiniOSCollectHeap()` 释放当前线程的缓存引用。线程键关联、派生回调和目录流均按需分配。启用 network 后，前台可解析本机与数字地址，外部 DNS 和互联网传输仍限 AArch64。九架构都可以使用本地套接字。

九架构均支持[跨进程共享内存](POSIX-GAPS.md#跨进程共享内存)。父子进程可以在 fork 前用 `mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0)` 创建共享区。按名称连接时，创建方先调用 `shm_open` 和 `ftruncate`，各方再用 `MAP_SHARED` 映射描述符。映射成功后可关闭描述符。删除名字用 `shm_unlink`，释放本进程视图用 `munmap`。互斥锁和条件变量需要在初始化前设置 `PTHREAD_PROCESS_SHARED`，也可使用放在共享区内的无名信号量。关闭 `io.named_memory` 仍保留匿名共享。

九架构均支持[映射截断与锁页](POSIX-GAPS.md#映射截断与锁页)。通过 `ftruncate` 缩短对象后，访问被移除的整页会触发 `SIGBUS`，原有虚拟地址仍被保留。恢复长度后新增字节读回零。`mlock` 与 `munlock` 按页生效，重复锁定不累加，子进程不继承锁。原生 `msync` 的起始地址需按页对齐，`MS_SYNC` 和 `MS_ASYNC` 必选其一，可附加 `MS_INVALIDATE`。失效请求覆盖当前进程的锁定页时返回 `EBUSY`。

九架构支持[信号同步等待与作业控制](POSIX-GAPS.md#信号与作业控制)。使用 `sigwait`、`sigwaitinfo` 或 `sigtimedwait` 等待进程信号时，应先用 `pthread_sigmask` 屏蔽相应信号，再创建工作线程，避免其他未屏蔽的线程触发默认动作。八个前台目标按需分配待决记录，每个进程队列和线程队列各容纳 32 个实时信号。

九架构支持[描述符多路复用](POSIX-GAPS.md#描述符多路复用)。`select` 和 `pselect` 的 `FD_SETSIZE` 为 1024，返回值按三个集合的就绪位总数计算。普通文件也会在原生异常集合中就绪。`poll` 和 `ppoll` 按数组中有事件的项计数。需要临时更换线程信号掩码时使用 `pselect` 或 `ppoll`。关闭 `io.select` 会移除 `select`、`pselect` 和 AArch64 兼容入口 `pselect6`，仍保留 `poll` 和 `ppoll`。

九架构可通过 `sigaction` 或 `signal` 安装[异步信号处理器](POSIX-GAPS.md#异步信号处理)。`sigaltstack` 按线程配置备用栈，`sigsuspend` 临时替换屏蔽集，`pause` 保持原屏蔽集。捕获信号后两种等待均返回 `-1` 并设置 `errno` 为 `EINTR`。八个前台目标在内核中按需保留中断上下文，处理器返回时恢复原寄存器和屏蔽集。当前支持管道读取和 waitpid 重启，仍缺完整的 ucontext_t、同步访存故障回调和控制终端。

九个目标均能执行[程序替换与派生启动](POSIX-GAPS.md#程序替换与派生启动)。在仓库根目录运行 `python3 benchmark/minios/thread-life.py --program exec --repeat 20`，可验证六种 exec 入口、posix_spawn 和 posix_spawnp。派生时可用 `POSIX_SPAWN_SETSIGMASK` 指定屏蔽集，用 `POSIX_SPAWN_SETSIGDEF` 将指定信号恢复默认，用 `POSIX_SPAWN_SETPGROUP` 指定进程组或用 `POSIX_SPAWN_SETSID` 创建新会话。前台目标从 /bin 装载静态 ELF，先准备新的页面、参数和环境，再替换原程序。应用可链接 [C++20 入口](user/crt.cc)并实现 `int UserMain(int argc, char** argv, char** envp) noexcept` 接收启动参数。

运行 `make -C components/minios thread-check` 可检查九架构的 [pthread 生命周期](../../benchmark/minios/thread-life.cc)、共享目录读取、[线程同步](../../benchmark/minios/thread-sync.cc)、[线程特定数据](../../benchmark/minios/thread-keys.cc)、[无名信号量](../../benchmark/minios/thread-sem.cc)和[时钟与阻塞期限](../../benchmark/minios/thread-clock.cc)。前台线程支持创建、返回、退出、连接和分离。初始线程可以先调用 `pthread_exit`，其他线程仍能继续执行。创建失败返回正的错误码，栈窗口耗尽时返回 `EAGAIN`。支持私有互斥锁、条件变量、读写锁、循环屏障、一次初始化、线程退出清理及线程特定数据析构。可用 sysconf 查询线程键上限、析构轮数和信号量最大计数。前台目标支持实时与单调时钟的绝对期限，支持[显式轮转调度](../../benchmark/minios/thread-policy.cc)、[线程取消与清理](../../benchmark/minios/thread-cancel.cc)、[派生回调](../../benchmark/minios/thread-fork.cc)和[匿名管道](POSIX-GAPS.md#匿名管道)，已支持[跨进程同步](POSIX-GAPS.md#跨进程共享内存)，仍缺完整取消点。详见[兼容范围](POSIX-GAPS.md#线程生命周期与属性)。

八个非 AArch64 目标均可通过串口 `run hello` 启动低权限静态 ELF。`romls` 和 `romcat NAME` 访问与 AArch64 共用格式的只读 `/bin` 镜像。镜像编入各目标的内核，可在构建时用 `SYSTEM_IMAGE=/path/to/system.img` 替换。ELF 读取器支持 32 位、64 位和两种字节序，并在加载前核对目标架构、文件边界与映射范围。

ARMv6 的数据页执行保护回归请使用 QEMU 11.1.4。在同一 ARM1136 配置下，10.2.0 执行 `run noexec` 得到状态 5，11.1.4 得到预期状态 139。两个版本的匿名和具名共享内存测试均通过。详见[复测记录](../../benchmark/minios/kernel-comparison.md#跨进程共享内存)。

各目标使用自己的页表或 TLB 保护内核内存、只读代码及用户栈保护页。ARMv7 Thumb 目标按 ELF 入口位选择 A32 或 Thumb 状态。x86 的默认 QEMU 配置启用 PAE/NX，旧 CPU 可使用基本分页。x64、ARM32 和 RV64 也验证了数据页执行权限。MIPS Malta 端口使用传统 TLB 的有效位和写权限位，页级执行禁止仍未接入。前台任务因 SIGSEGV 或 SIGBUS 终止时，串口分别报告状态 139 或 135，约 50 ms 的前台看门狗使超时程序以状态 124 返回。每次从串口启动一个前台任务组，支持控制台输入、输出和退出。`poll` 支持立即检查、毫秒超时和等待串口输入。对同一串口的多个描述符观察到同一个待取字节，检查就绪不消耗它。阻塞式 `read` 在首字节到达后读取当前可用数据。所有任务阻塞时暂停用户看门狗。没有串口输入兴趣也没有超时的空等待缺少可唤醒源，返回 `EOPNOTSUPP`。[轻量 VFS](fs/vfs.cc) 挂载可写的内存根目录和只读 `/bin`，文件操作包括 `open`、`read`、`write`、`close`、`dup`、`dup2`、`lseek` 和 `unlink`。完整 POSIX、网卡、原生磁盘控制器及 Python 仍需移植。 [Arm 页表规范](https://documentation-service.arm.com/static/5f8daeb7f86e16515cdb8c4e#page=1322)

八个目标共用[前台调度器](process/foreground.cc)的就绪轮转和阻塞逻辑，[ARM32](arch/arm-common/foreground-entry.S)、[PC](arch/pc-common/user-entry.S)、[MIPS32](arch/mips-common/foreground-entry.S) 和 [RV64](arch/riscv64/foreground-entry.S) 分别保存整数寄存器、用户栈和返回位置。单任务按 10 个 5 ms 片段计时，首次创建线程或子进程后改为 50 个 1 ms 时间片。任务组共用看门狗，成功读取实际串口输入时恢复预算。伪终端、空轮询和输出不会恢复预算。计时中断延迟可能使墙钟耗时超过 50 ms。调度期间支持串口读取、计时 poll、等待子进程和等待线程。没有就绪任务时通过硬件中断休眠。

在 `components/minios` 下执行 `make ARCH=armv7 SMP=4 run` 或 `make ARCH=armv7-thumb SMP=4 run`。两者默认单核，Cortex-A15 virt 的 GICv2 最多支持八核。首次启动用户程序时，[工作核实现](arch/arm-common/foreground-smp.cc)用 PSCI 逐核启动，通过定向中断唤醒工作核。每个工作核运行一个用户线程，用本地虚拟计时器限制时间片。用户程序可用 `ForegroundCpu()` 读取当前 CPU 编号，使用 `Syscall::CPU_COUNT` 查询在线核数。

PC 目标可运行 `make ARCH=x86 SMP=4 run` 或 `make ARCH=x64 SMP=4 run`，默认单核。支持 QEMU pc 的 1 至 8 个连续 APIC ID，使用 CMOS 核数和传统 xAPIC。首次启动用户程序时，[PC 工作核实现](arch/pc-common/foreground-smp.cc)通过 INIT 和启动中断进入独立的 GDT、TSS 和内核栈。工作核使用本地 APIC 定时器，主核继续使用 PIT。每个工作核预留 2 KiB 状态区，合计 14 KiB，另有共享工作核中断表。用户程序通过 `ForegroundCpu()` 读取 CPUID 的初始 APIC ID。尚未验证实机、稀疏 APIC ID 或 x2APIC。

在 Malta 上运行 `make ARCH=mips SMP=4 run` 或 `make ARCH=mipsel SMP=4 run`。两个字节序都支持 1 至 8 核。各核从 EBase 取得编号，使用独立内核栈和返回上下文。[工作核](arch/mips-common/foreground-smp.cc)轮询邮箱，空闲时以本地 Count/Compare 定时唤醒。映射变更后，工作核在下一次进入用户态前更新 TLB。尚无跨核中断，空闲唤醒存在额外延迟。ARMv6 的 VersatilePB 保持单核。

ARMv7、MIPS、RV64 和 PC 目标当前只并行运行同一地址空间中的线程。工作核可直接返回线程 ID，其他系统调用在调度边界交给主核处理。主核回收工作核上的上下文后才能复用栈。独立子进程仍在主核轮转。ARMv7 为最多七个工作核各保留 1 KiB 栈。128 KiB 用户窗口、程序数据和保护页共同限制可创建的线程数，当前测试程序可创建六个附加线程。

通过 [InvokeForeground](user/foreground-call.h) 使用原生三参数接口。

- `CREATE_THREAD` 依次接收可写的 32 位线程号地址、用户入口和一个机器字参数。入口必须通过 `EXIT_THREAD` 返回一个机器字结果。`JOIN_THREAD` 接收线程号和可选结果地址。初始线程号为 1。支持 `GETTID` 和 `YIELD`。每个附加线程需要两个栈页和下方一个未映射保护页，实际数量取决于 128 KiB 用户窗口的剩余空间。
- `FORK` 复制可写页，复用不可写页，继承独立的描述符表及共享文件偏移。`GETPID` 返回进程号。`wait` 等待任意直接子进程退出。`waitpid` 可按进程号、任意子进程、当前组或指定组选择，支持 `WNOHANG`、`WUNTRACED` 和 `WCONTINUED`。正常退出码左移 8 位，子进程访存异常按原因报告 `SIGBUS` 或 `SIGSEGV`。父进程结束时清理整个任务组。
- 初始进程可以拥有多个直接子进程，也可以创建共享地址空间的线程。两种模式需先回收已有子任务才能切换。子进程不能再次 fork 或创建线程。内核页池仍为 16 页。尚未支持用户浮点上下文、线程局部存储和完整 pthread 接口。

## AArch64 功能

- **进程与线程**。装载静态 AArch64 ELF，进程分别拥有页表和描述符表。启动子进程及复制描述符时，共享底层打开对象和文件偏移。线程共享进程地址空间，各有自己的寄存器、带保护页的栈及 `errno`。AArch64 按设备树给出的完整硬件亲和性通过 PSCI 启动次级核，并动态分配每核内核栈和调度邮箱。内核通过 GICv3 发送跨簇中断，也支持 GICv2 配置。调度器以每核一次性定时器支持同一进程的线程或独立进程并行运行。CPU 0 管理全局就绪队列和设备中断。次级核在交还上下文时将完成记录压入队列，首个提交者发送 GIC 软件中断，CPU 0 批量取回结果。内核修改地址空间或处理可能结束进程的信号前，会先暂停相关次级核。AArch64 在线程切换时保存和恢复 V0–V31、FPCR、FPSR。新 pthread 继承创建者的浮点环境，`execve` 重置浮点环境。迁移线程前保存旧核心持有的浮点状态。浮点寄存器的所有权和保存时机参考 Linux arm64。 [vibeOS GICv3](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/arch/aarch64/gic/v3.rs) · [Arm PSCI](https://documentation-service.arm.com/static/5f905b78f86e16515cdc1fca#page=43)
- **任务容量**。AArch64 先使用内置任务槽，超出后按页扩容。退出清理用户页面，等待或分离回收任务槽。物理分配避开内核、只读系统卷、帧缓冲、CPU 记录及设备树保留区。默认 16 MiB 已验证同时运行 32 个子进程和 96 个工作线程，128 MiB 的 QEMU 直载和 256 MiB 的 UEFI 启动均已验证 512 个子进程和 512 个工作线程同时存活。8 MiB 配置下已验证同时运行 7 个子进程，另一次八核测试同时运行 22 个线程。
- **退出与回收**。`pthread_join` 等待目标线程，指定 PID 的 `waitpid` 等待目标子进程。任意子进程和进程组等待共享父进程的事件队列。线程回收、信号取消和 `execve` 通过调度状态更新摘除等待项。进程退出只遍历自己的线程和子进程。子进程在父进程退出后交由内核接管。 [vibeOS 线程退出等待](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/sched/thread.rs)
- **优先级调度**。AArch64 的 `SCHED_RR` 参考 Linux 实时类，使用优先级位图和每级 FIFO 就绪队列。就绪、出队及查询最高实时优先级均为常数时间。`SCHED_RR` 支持 1–99，同级线程使用 10 ms 时间片轮转。原生运行库提供 `sched_*` 和 `pthread_*schedparam`。Linux AArch64 ABI 提供对应的系统调用，已用静态 musl 的 pthread 接口和直接系统调用验证。 [Linux 实时调度](https://man7.org/linux/man-pages/man7/sched.7.html)
- **普通任务调度**。默认 `SCHED_OTHER` 参考 vibeOS 按虚拟运行时间排序，记录线程在 CPU 0 和次级核上的运行时间。普通就绪队列超过 32 项时启用[内嵌 AVL 索引](process/ready-index.h)，缩至 8 项时停用。索引无需另行分配内存。同一虚拟运行时间按先入先出处理，睡眠线程醒来时最多保留 3 ms 的时间优势。普通线程退出时间片或被唤醒时更新就绪顺序，次级核在交回上下文时同时交回运行时间。CPU 0 优先分配空闲核，随后将普通线程轮流分入工作核的本地队列。每批预算 10 ms，最多 10 个线程。定时器到期时轮转，主动让出时将剩余时间直接交给下一个线程。本核只有一个普通线程且全局仍有人排队时，工作核完成 `sched_yield` 后交回上下文，CPU 0 按已用时间和让出顺序重新排队。实时线程单独使用时间片。全局没有积压任务时，CPU 0 按空闲核和排队线程数的较小值开放[空闲核队列](process/idle-queue.h)的前段。忙碌的工作核在让出或时间片边界可一次领取多个不同的接收核，直接迁移已保存上下文的普通线程。当前运行的线程保留在原核。CPU 0 在回收或召回前确认已领取的迁移，未领取的核保持原来的排队顺序。没有空闲工作核且 CPU 0 即将休眠时，一个忙碌队列可在时间片边界提前交回。需要串行处理的系统调用、异常或召回会把整批交回 CPU 0。 [vibeOS 调度](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/sched/mod.rs)
- **多核查询和等待队列**。`getpid`、`gettid`、`sched_getcpu`、`clock_gettime`、`clock_getres`、CPU 数量、只读资源查询、`fcntl(F_GETFD)` 和当前线程的调度策略、优先级与时间片查询在输出页可直接写入时由当前 CPU 完成，继续使用原时间片。CPU 0 通过空闲 CPU 队列分派工作。涉及多个线程的映射变更会先暂停使用该进程地址空间的工作核。只读系统卷的 `pread` 在请求不超过一页且目标内存可直接写入时由当前核完成，线程共享的文件偏移保持不变。可直接读写的标量管道与事件计数器操作允许其他线程继续执行。同进程的管道交付和 futex 唤醒可以短暂等待发送线程阻塞，普通调度类的交接定时器设置为 50 微秒，连续唤醒共用同一计时窗口。多核上同一普通线程连续创建的子线程可以合并派发，首次设置 200 微秒定时器，后续创建不能延长已有窗口。到期后优先使用空闲工作核，再检查普通线程的公平调度条件。创建者阻塞、让出或切换时也会结束合并。实时线程不参与合并。进程没有共享文件映射或压缩页时，工作核可直接处理原生和 Linux ABI 线程信号掩码调用，要求线程和进程都没有待决信号，且旧掩码输出无需改动页表。否则由 CPU 0 处理并检查信号投递。Linux ABI 线程退出的清零地址为空或对齐且可直接写入时，内核可让同进程工作核继续运行。清零使用释放语义，之后唤醒等待者。每个 futex 哈希桶独立加锁。工作核可直接比较并登记无超时私有等待，空桶唤醒也可在本核完成。若等待线程交回上下文前已被唤醒，CPU 0 会在收回寄存器后提交唤醒结果。带超时等待、共享等待、重排和唤醒调度由 CPU 0 完成。原生 pthread 与 Linux ABI 共用进程私有 futex，按进程和用户地址查找等待线程。共享匿名映射上的 futex 以物理页及页内偏移匹配，等待期间持有页引用。哈希桶数量随线程容量增长，超时、信号和退出都会摘除等待项。 [vibeOS 调度](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/sched/mod.rs) · [vibeOS futex](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/object/futex.rs)
- **任务表扩容**。AArch64 内置 6 个进程槽和 16 个线程槽。超出后，[任务表](process/task-table.h)按需分配索引页和稳定地址的记录。每个额外线程需要一页，每个额外进程因内嵌页表需要连续六页。调度器优先复用中间空槽，在安全的调度边界回收表尾空槽和空索引页。栈地址范围与保护页布局允许最多 52428 个槽，实际容量受物理内存和碎片限制。
- **定时等待**。AArch64 参考 vibeOS 的有序定时器队列，将设有期限的睡眠、描述符等待、同步信号等待和 futex 等待放入索引最小堆。读取下一期限为常数时间，加入和取消为对数时间。堆的索引页随线程表一起增长，开始定时等待时无需额外分配内存。 [vibeOS 定时器](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/time/timer.rs)
- **保护区预留**。私有匿名 `PROT_NONE` 映射用一个清零页支撑整段预留区。`mprotect` 开放读写权限后，对共享零页的首次写入再分配独立页。这样带保护页的 musl 线程栈可以按实际使用量增长。
- **写时复制**。AArch64 的 `fork()` 保留只读和可执行映射，并暂时将私有可写映射设为只读。用户写入或系统调用写回时才复制相关页。帧只剩一个引用时，写入直接恢复原页权限。地址空间首次交给次级核后，单页失效操作会广播给其他核，直至重置该地址空间。此前只需本地刷新。原生与 musl 测试均在 16 MiB RAM 下保留四个并发子进程的 4 MiB 快照，并验证管道读在无法分配私有页时保留待收数据。Linux ABI 在线程退出且仍有同进程线程存活时需要清零 TID。若内存耗尽使清零无法完成，内核终止该进程，避免留下无法完成的线程等待。 [Linux `fork(2)`](https://www.man7.org/linux/man-pages/man2/fork.2.html)
- **I/O 等待队列**。AArch64 的普通管道读写按端点休眠，字节传输只唤醒同一管道另一端的读写线程。`close` 和 `dup2` 会重试同一进程中使用被改动描述符的等待，最后一个读端或写端关闭时向另一端交付 EPIPE 或 EOF。管道数据变化只有在产生新的可读或可写条件时才通知 `poll` 和 `select`。通用设备和多路复用通知只遍历实际挂起的 I/O 调用。 [vibeOS 等待队列](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/sync/waitqueue.rs)
- **工作核私有页**。单线程进程独占地址空间时，工作核可直接完成无地址提示、可读写、私有匿名的单页 `mmap`，以及独占可写私有页的单页 `munmap`。原生和 Linux ABI 共用此路径。共享页、写时复制页和保护页仍交给 CPU 0。只有当前工作核本轮刚建的原始映射区页面才使用本地 TLB 失效，跨轮次和扩展区沿用跨核失效。
- **物理页回收**。多核时每个 CPU 最多缓存一个归还的 4 KiB 页，不预留页面。缓存未命中时使用共享池，耗尽后再尝试其他核的缓存。单核直接访问页池。串口 `stats` 的 `mappings` 统计工作核完成的单页调用，`balances` 统计因空闲请求提前交回的批次，`migrations` 统计工作核之间的直接线程迁移，`batch-peak` 记录同一批次实际接收任务的最大核数。`yields` 计入工作核完成的普通线程让出，其中 `returned` 表示交回全局队列的次数。
- **虚拟内存**。用户页拥有独立访问权限，EL0 无权读写内核页。ELF 映射执行页与写入页分离。匿名映射使用分配时清零的页，解除映射后回收。原始映射区用满后可使用稀疏的扩展映射区。原生线程栈有独立的扩展区和未映射的保护页。非法访问终止对应进程，系统调用先检查用户指针。
- **地址空间切换**。AArch64 优先为进程槽分配独立 ASID，切换时保留其他进程的 TLB 条目。独立 ASID 用尽时，额外进程共享一个切换时清理的备用 ASID。映射、权限或进程镜像变化时，按对应 ASID 同步失效。系统调用仍检查整个用户缓冲区，再按页复制数据。 [vibeOS 的地址空间切换](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/arch/aarch64/mmu.rs)
- **文件系统**。用户态支持目录、普通文件、符号链接、顺序读写、定位、追加、打开后删除、原子重命名与 `fsync`。重命名可以替换现有文件，已打开的旧文件描述符仍保留原 inode。默认 1 MiB 数据盘使用带 CRC 的双槽快照，支持根目录之外 63 个条目和 256 KiB 总文件数据，单文件可用满剩余容量。独立的 `system.img` 挂载为只读 `/bin`，可枚举文件、读取资产并执行标有执行权限的静态 ELF。系统卷上限为 2 MiB。
- **用户空间**。独立的 `sh`、`echo`、`cat`、`wc -c`、`ls`、`env`、`pwd`、`mkdir`、`mv` 和 `host` 随启动镜像提供。Shell 支持 `cd [DIRECTORY]`、`exit [0-255]`、`$?`、`${?}`、引号、管道与 `<`、`>`、`>>`，每条管道最多四个程序。串口和图形交互模式提供作业控制。
- **网络**。VirtIO 网卡支持以太网、ARP、IPv4、ICMP Echo、UDP 和 TCP。UDP 和 TCP 均支持回环及阻塞收发。TCP 支持主动和被动连接、独立关闭读写方向、滑动窗口与 TIME-WAIT。每条连接使用 8 KiB 发送环和 4 KiB 接收环，支持多段在途、乱序重组、零窗口探测、NewReno 多段丢包恢复与按往返时间调整重传间隔。DHCPv4 从网卡获取 IPv4 地址、子网掩码、默认网关和最多两台 DNS 服务器，并以一次性定时器处理续租、重绑定和租约到期。默认 QEMU 网络从 `10.0.2.15/24` 开始分配，网关为 `10.0.2.2`。演示端口只在宿主机 `127.0.0.1` 上监听。 [RFC 9293](https://www.rfc-editor.org/rfc/rfc9293.html) · [RFC 6298](https://www.rfc-editor.org/rfc/rfc6298.html) · [RFC 6582](https://www.rfc-editor.org/rfc/rfc6582.html)

## AArch64 容器

在 MiniOS 的 sh 中运行 `box /bin/echo isolated`。原生程序可用 `minios_container_fork()` 创建实例，父进程取得外部 PID，子进程返回 0，在实例内为 PID 1，父 PID 为 0。实例内可继续 fork、exec 和 wait。外部管理进程用 `kill(pid, SIGKILL)` 停止实例，用 `waitpid` 回收。PID 1 退出时内核清理其余成员。

每个实例有独立的临时可写根、工作目录和有名 IPC。共享系统程序和生成的配置文件，保留控制台和管道，关闭继承的普通文件与目录描述符。临时文件不会随宿主卷持久化。当前不支持嵌套。网络、设备、线程编号及 fork 前的共享映射仍可能跨实例可见。此功能只适合可信程序。

## POSIX 运行库范围

- 九架构标准内存配置共用[终端与伪终端](POSIX-GAPS.md#终端与伪终端)。`io.pty` 控制伪终端设备及分配接口，关闭时同时移除依赖它的桌面。串口可通过 `/dev/console` 重新打开。使用 `ttyname_r` 查询设备名，`tcgetwinsize` 和 `tcsetwinsize` 读写窗口尺寸，`tcflow` 控制输出。串口速率固定，设置后可用 `tcgetattr` 读取实际生效的值。
- 九架构可用 `io.local_sockets` 独立控制[本地套接字](POSIX-GAPS.md#本地套接字)。例如 `int pair[2]{};` 配合 `socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair)` 创建双向流。成功后两端都需关闭。可组合 `SOCK_NONBLOCK` 与 `SOCK_CLOFORK`。关闭此选项会移除 `socketpair` 及本地传输，启用网络的 AArch64 会保留互联网套接字入口。关闭 `networking.network` 后也会移除 AArch64 专有的 `minios_sendfileto`。八个前台目标支持 poll、select 和 RAM 路径监听。下面的 epoll、kqueue 及 io_uring 接入限 AArch64。
- 九架构的[消息队列](user/include/mqueue.h)由 `io.mqueue` 控制，默认开启。[验证范围和复测命令](POSIX-GAPS.md#优先级消息队列)覆盖 mq_open、mq_close、mq_unlink、mq_send、mq_receive、mq_timedsend、mq_timedreceive、mq_getattr 和 mq_setattr。按优先级从高到低接收，同级先进先出。每条消息至多 4080 字节。定时收发使用 CLOCK_REALTIME 绝对期限，立即可用的操作允许已过期的期限，非阻塞描述符在需要等待时返回 EAGAIN。AArch64 静态 musl 和原生入口共用等待队列。mq_notify 支持 SIGEV_SIGNAL 和 SIGEV_NONE。每个队列只允许一个注册者，重复注册返回 EBUSY。队列从空变为非空时触发一次，阻塞接收者优先。关闭注册描述符会取消通知。尚未实现 SIGEV_THREAD。
- [有名共享内存](user/include/sys/mman.h)提供 shm_open 和 shm_unlink。使用以斜杠开头、总长不超过 63 字节且没有其他斜杠的名字。在当前挂载视图内独立命名，默认设置 FD_CLOEXEC。先用 ftruncate 设定大小，再通过 mmap 的 MAP_SHARED 映射。删除名称后仍可使用已有描述符和映射，最后一次引用释放后回收。对象与普通文件共用可写卷的节点及存储额度，不写入持久快照。


`user/include/` 的公开头可被 C17 和 C++20 包含。`user/posix.cc` 将 POSIX 返回约定和线程局部 `errno` 转换到 MiniOS 的 SVC ABI。当前覆盖如下。

- 进程和线程提供 `fork`、`posix_spawn`、`execve`、`waitpid`、`getpid`、`getppid`、`_exit`、`sched_yield`、`pthread_create`、`pthread_join`、`pthread_detach` 和 `pthread_exit`。分离线程退出时回收栈和线程槽，也可通过线程属性创建分离线程。线程属性可继承创建者的调度参数，也可指定 `SCHED_OTHER` 或 `SCHED_RR`。Spawn 文件动作支持 `addclose`、`adddup2` 和 `addopen`，属性支持信号屏蔽、默认信号处理、进程组、新会话和调度参数。`POSIX_SPAWN_SETSCHEDPARAM` 沿用调用者的策略，`POSIX_SPAWN_SETSCHEDULER` 同时设置策略和优先级。 [POSIX spawn](https://www.man7.org/linux/man-pages/man3/posix_spawn.3p.html)
- 原生 pthread 支持进程内互斥锁与条件变量，可静态初始化。互斥锁支持普通、错误检查和递归模式，以及尝试加锁和限时加锁。条件等待自动释放并重新取得关联互斥锁，支持通知一个线程、广播唤醒和限时等待。限时操作可使用实时或单调时钟。等待复用内核的进程内 futex 队列。
- 原生无名信号量支持进程内的 `sem_init`、`sem_destroy`、`sem_wait`、`sem_trywait`、`sem_timedwait`、`sem_clockwait`、`sem_post` 和 `sem_getvalue`。计数操作在用户态原子完成，阻塞时使用 futex。同优先级等待者按入队顺序唤醒，较高优先级排在前面。父子进程可在共享匿名映射上使用 `sem_init(..., 1, ...)`。有名信号量支持 `sem_open`、`sem_close`、`sem_unlink`。同进程重复打开返回同一地址，删除名称后已打开的映射保持有效。 [POSIX 信号量等待](https://man7.org/linux/man-pages/man3/sem_wait.3.html)
- 信号支持 `sigaction`、`sigprocmask`、`sigpending`、`sigsuspend`、`sigaltstack`、`kill`、`raise`、`pthread_sigmask` 和 `pthread_kill`。信号返回恢复整数及 FP/SIMD 上下文。阻塞读写按 `SA_RESTART` 行为恢复或返回 `EINTR`。管道断开时会发出 `SIGPIPE`。原生运行库和 Linux ABI 支持 `sigqueue`、`sigwait`、`sigwaitinfo` 和 `sigtimedwait`。每个待决队列可保存 32 个实时信号，按编号优先，同一编号按入队顺序交付并保留 `sigval`。 [实时信号与同步等待](https://man7.org/linux/man-pages/man7/signal.7.html)
- 进程组和会话支持 `setpgid`、`getpgid`、`getpgrp`、`setsid`、`getsid`，以及按组发信号和等待子进程。父进程可通过 `waitpid` 的 `WUNTRACED`、`WCONTINUED` 观察停止和继续。串口和图形伪终端可作为控制终端，通过 `tcgetpgrp`、`tcsetpgrp` 和 `tcgetsid` 查询或切换同一会话的前台组。
- 串口和伪终端提供 `isatty`、`tcgetattr`、`tcsetattr`、`tcdrain` 和 `tcflush`，原生运行库与 Linux AArch64 ABI 共用同一行规程。规范模式支持回显、擦除、整行清除、EOF 和完整行就绪。非规范模式支持 `VMIN`／`VTIME` 的四种组合。启用 `ISIG` 后，终端控制字符可向前台组发送信号。后台读入使用 SIGTTIN，启用 `TOSTOP` 后后台写入使用 SIGTTOU。内置 Shell 启动时沿用它的字符输入模式，终端硬件速率保持 115200。 [termios 接口](https://man7.org/linux/man-pages/man3/termios.3.html)
- [本地套接字](net/local-socket.cc)支持 [socketpair](https://man7.org/linux/man-pages/man2/socketpair.2.html) 创建无名 `AF_UNIX` 双向流、数据报和有序报文连接。两端支持复制、继承、非阻塞、向量读写、[半关闭](https://man7.org/linux/man-pages/man2/shutdown.2.html)、`MSG_PEEK` 和报文截断。每个接收方向的逻辑上限为 64 KiB。前 128 字节复用页目录空间，报文长度头和四字节对齐计入占用。超出时按页申请，读空后回收。支持 select、poll、epoll、kqueue 与 io_uring 读写。流和有序报文还支持按路径建立连接。
- 通过 `socket(AF_UNIX, ...)`、`bind`、`listen`、`connect` 和 `accept` 或 `accept4` 使用路径套接字。监听队列按需分配，队列非空时可读。套接字节点随所在挂载视图解析，支持相对路径、重命名和删除后重新绑定。关闭监听端留下文件名，重启后保留的节点没有活动连接。重新使用前先 `unlink`。当前不支持抽象地址及按路径收发数据报。
- [描述符传递](net/local-message.cc)在本地流、数据报和有序报文连接上支持 `sendmsg`、`recvmsg` 和 `SCM_RIGHTS`。单次发送最多传递 253 个描述符，流连接至少发送一个数据字节。发送方关闭描述符后，排队引用仍持有原打开对象。接收方可用 `MSG_CMSG_CLOEXEC` 和 `MSG_CMSG_CLOFORK` 原子设置关闭标志。使用 `MSG_PEEK` 获得的副本也需要自行关闭。控制缓冲区或描述符槽不足时报告 `MSG_CTRUNC`。普通读取丢弃对应附件。为避免循环持有，暂不接受本地套接字本身作为附件。尚无凭据传递。
- [网络消息](net/internet-message.h)为 UDP 和 TCP 提供 sendmsg、recvmsg，支持最多 1024 个向量、非阻塞操作和 MSG_PEEK。UDP 可返回来源地址和截断标记。接收复制失败时保留数据。暂不支持网络控制消息。
- AArch64 的流和数据报套接字支持通过 setsockopt 和 getsockopt 设置与读取 SO_RCVTIMEO、SO_SNDTIMEO。时间用 timeval 表示，零值关闭超时。同一套接字的重复描述符共享设置，accept 返回的套接字继承监听端当时的设置。阻塞调用在首次等待时建立期限，重试不延长期限。未传输数据时超时返回 EAGAIN，TCP 建连仍在进行时返回 EINPROGRESS，MSG_WAITALL 已收到部分数据时返回实际长度。
- TCP 和本地流的 recv、recvfrom、recvmsg 支持 MSG_WAITALL。阻塞读取跨多次到达累计字节，遇到 EOF、已接收部分数据后的信号或错误时返回实际长度。本地流读取在描述符附件边界结束。MSG_DONTWAIT 或非阻塞描述符优先，数据报和有序报文每次只读一条。MSG_PEEK 不消耗数据，最多预读当前接收缓冲区的容量。
- [地址解析](user/include/netdb.h)提供 getaddrinfo、freeaddrinfo 和 gai_strerror，可解析数字 IPv4、IPv6、localhost、DNS A 和 AAAA 记录、数字端口及部分常用服务。支持 AI_PASSIVE、AI_CANONNAME、AI_NUMERICHOST、AI_NUMERICSERV、AI_V4MAPPED、AI_ALL。AF_UNSPEC 依次查 A 和 AAAA，允许单个地址族成功。AF_INET6 配合 AI_V4MAPPED 时优先返回原生 IPv6，缺少结果时查 A 并映射，叠加 AI_ALL 可同时返回。DNS 规范名使用响应内 CNAME 链的最终属主，每个地址族保留最多四个不同地址。inet_pton 和 inet_ntop 支持 IPv4 和 IPv6。
- [反向解析](user/name-info.cc)提供 getnameinfo，支持 IPv4、IPv6、IPv4 映射地址、回环名称、压缩 PTR 和响应内 CNAME。NI_NUMERICHOST 和 NI_NUMERICSERV 跳过对应的名称查询，NI_NAMEREQD 禁止地址回退，NI_DGRAM 选择 UDP 服务。NI_NOFQDN 保留远程全名，本机名只有 localhost。数字 IPv6 作用域编号可以在 getnameinfo 和 getaddrinfo 之间往返。输出缓冲区不足返回 EAI_OVERFLOW，两个输出均保持原值。
- [服务与协议查询](user/network-service.cc)提供 getservbyname、getservbyport、getprotobyname 和 getprotobynumber。服务表含 domain、http、https、ssh、ntp，端口使用网络字节序。协议表含 ip、icmp、tcp、udp、ipv6、ipv6-icmp 和别名 icmpv6，编号使用主机字节序。返回记录由运行库持有，调用方不得修改或释放。
- 内核按需创建 Unix98 PTY，支持多位编号，最后一个引用释放后可复用。原生和静态 musl 程序可使用 `/dev/ptmx`、`/dev/pts/N`、`posix_openpt`、`grantpt`、`unlockpt`、`ptsname_r` 和终端 `ioctl`。PTY 控制会话可通过 `/dev/tty` 打开控制终端。窗口尺寸变化会向前台作业发送 SIGWINCH，主端关闭时会向前台组发送 SIGHUP 和 SIGCONT。 [Linux PTY](https://man7.org/linux/man-pages/man7/pty.7.html)
- 每进程描述符上限由 [RLIMIT_NOFILE](#aarch64-资源限制) 管理。[描述符表](process/descriptor-table.h) 内嵌前 16 个槽位，其余按需分配 4 KiB 页。位图查找最低可用编号，某页最后一个槽位关闭后归还该页。表满返回 `EMFILE`，无法分配内存时返回 `ENOMEM`。
- 描述符提供 `dup`、`dup2`、`FD_CLOEXEC`、`FD_CLOFORK`。打开普通文件可用 `O_CLOFORK`，复制可用 `F_DUPFD_CLOFORK`。另有 `F_DUPFD_CLOEXEC`，以及 `fcntl` 的描述符操作和 `F_GETFL`、`F_SETFL`。访问模式和 `O_NONBLOCK`、`O_APPEND` 由同一个打开文件描述共享，`FD_CLOEXEC` 保持每个描述符独立。匿名 `pipe`／`pipe2` 支持阻塞、非阻塞、最后写端关闭后的 EOF、以及 4096 字节的原子写入范围。
- [向量 I/O](user/include/sys/uio.h) 提供 `readv` 和 `writev`，原生和 Linux AArch64 ABI 共用内核路径，最多 1024 个向量。前 8 项可用栈内存，更长的请求按需申请最多 4 页用于保存向量元数据。管道以所有向量的合计长度判断 4096 字节原子写限制，一次提交和唤醒。UDP 读取只消费一个数据报，规范模式终端读取保留行边界。
- `poll`、`ppoll`、`select` 和 `pselect` 可等待串口、伪终端、文件、管道、套接字、eventfd、timerfd、epoll、kqueue 及 io_uring。`poll` 和 `ppoll` 按当前 `RLIMIT_NOFILE` 软限制检查条目数，内核分批读取，避免将整个数组放在内核栈上。`select` 可检查 `FD_SETSIZE` 范围内的集合，遇到无效描述符返回 `EBADF`。`ppoll` 和 `pselect` 在等待时原子地安装临时信号掩码，正常返回或从信号处理程序返回时恢复原掩码。有限超时在收到无关事件后保留原期限。 [POSIX pselect](https://man7.org/linux/man-pages/man3/pselect.3p.html)
- AArch64 的 `clock_gettime` 和 `clock_getres` 提供单调时钟及实时时钟，启动时从 PL031 读取整秒，后续由物理计数器提供亚秒分辨率。`nanosleep` 和 `clock_nanosleep` 支持相对休眠，后者也支持单调和实时时钟的绝对期限。线程超时和网络重传共用一个一次性物理定时器，调度时间片使用独立的虚拟定时器。
- 虚拟内存支持匿名及文件的私有和共享 `mmap`，并支持 `munmap`。匿名 `MAP_SHARED` 在 fork 后保持共享。私有匿名映射显式指定 `MAP_NORESERVE` 时，未写入的页共用只读零页，首次写入时分配。原生 `mprotect` 拒绝同时可写、可执行的权限。文件映射支持页对齐偏移，关闭描述符后仍有效。最后一个有效文件页的尾部清零，访问完全超出 EOF 的页触发 `SIGBUS`。共享文件映射首次读写时才装入缓存页。截断后会撤销各进程越过新文件末尾的整页，再次扩展后可重新访问。`MAP_PRIVATE` 仍在映射时复制文件快照。持有共享文件映射或压缩页时，工作核可继续处理驻留私有地址上的无超时 futex 等待与空队列唤醒。需要修改页表的请求交回 CPU 0。
- 文件提供 `open`、`read`、`write`、`pread`、`pwrite`、`truncate`、`ftruncate`、`lseek`、`close`、`mkdir`、`rmdir`、`unlink`、`stat`、`fstat`、`fsync`、`fdatasync`、`opendir`、`readdir` 和 `closedir`。`symlink`、`symlinkat`、`readlink`、`readlinkat`、`lstat` 和 `O_NOFOLLOW` 支持符号链接。每个进程有自己的工作目录，子进程继承它，`execve` 保留它。支持 `chdir`、`fchdir`、`getcwd`、`openat`、`mkdirat`、`fstatat`、`unlinkat`、`rename` 和 `renameat`。工作目录及目录描述符以 inode 为基准，重命名父目录后仍可使用。文件权限位用于记录元数据。定位 I/O 和截断不移动打开文件描述中的共享偏移，延长后的区间读作零。
- Socket 提供 IPv4 的 `socket`、`bind`、`getsockname`、`getsockopt` 和 `close`。UDP 支持 `sendto`、`recvfrom`、`recv` 和 `read`。TCP 还支持 `connect`、`listen`、`accept`、`send`、`recv`、`read`、`write`、`getpeername` 和 `shutdown`，并支持 `setsockopt(SO_REUSEADDR)`。创建时接受 `SOCK_NONBLOCK`、`SOCK_CLOEXEC`，收发接受 `MSG_DONTWAIT`。TCP 非阻塞连接使用 `poll` 等待，再读 `SO_ERROR` 获取并清除待处理错误。 [Linux connect](https://man7.org/linux/man-pages/man2/connect.2.html) · [共享文件状态标志](https://man7.org/linux/man-pages/man2/F_SETFL.2const.html)

MicroPython 和静态 CPython 3.11.11 已通过各自的应用测试。完整 POSIX.1-2024 仍是验收目标。符合性还包括标准 C 接口、Shell 与实用程序，当前用例覆盖已实现的运行路径。 [POSIX.1-2024](https://standards.ieee.org/ieee/1003.1/7700/)

### 原生程序启动与环境

C++20 启动入口在调用 `UserMain` 前将环境向量保存到 `environ`。自带 `_start` 的程序需要自行赋值。`getenv` 返回指向原环境字符串的指针。setenv 复制名称和值，putenv 借用可写缓冲区，调用方须保证缓冲区在使用期间有效。unsetenv 删除同名项，clearenv 清空环境。多线程应用应在修改进程环境时同步其他访问。

- `execv` 和 `execl` 使用当前环境，`execve` 和 `execle` 使用调用者传入的环境。
- `execvp`、`execlp` 和 `posix_spawnp` 在文件名不含斜杠时搜索调用进程的 PATH。未设置时使用 `/bin`，空路径段表示当前目录。`posix_spawnp` 单独传递子进程环境，找到程序后文件操作失败立即返回，避免重复创建或截断文件。
- `execvp` 和 `execlp` 遇到 ENOEXEC 时调用 `/bin/sh -- FILE`。Shell 按行执行已有命令子集，脚本不占用标准输入。暂不支持位置参数展开和完整 Shell 语法。`posix_spawnp` 直接返回 ENOEXEC。
- [启动参数上限](abi/startup.h)为参数和环境各 12 项，每项含终止符 96 字节。可执行路径缓冲区为 256 字节。脚本回退的解释器参数也占用这个额度。

### 原生线程同步和进程派生

包含 `<pthread.h>` 即可使用读写锁、可复用屏障、一次初始化、线程键和派生回调。读写锁允许重复读锁，定时等待支持实时时钟和单调时钟。持续到来的读者可能延迟写者。跨进程使用读写锁或屏障时，将对象放入共享映射，并设置属性 `PTHREAD_PROCESS_SHARED`。

`pthread_once` 的初始化函数在延迟取消时允许其他线程重试。每进程支持 128 个线程键，删除键不会调用析构函数。线程退出先执行清理函数，再处理线程键，析构函数重新绑定数据时最多处理四轮。可用 `sysconf(_SC_THREAD_KEYS_MAX)` 和 `sysconf(_SC_THREAD_DESTRUCTOR_ITERATIONS)` 查询上限。

`fork` 逆序执行 prepare，正序执行父进程或子进程回调。创建失败时执行父进程回调并保留失败原因。`<unistd.h>` 中的 `_Fork` 跳过这些回调。详见[子集测试及缺口](POSIX-GAPS.md)。

## AArch64 原生动态链接

[加载器](user/dynamic-loader.cc)提供 `dlopen`、`dlsym`、`dlclose` 和 `dlerror`。原生 ELF64 使用 SysV 符号哈希表和 RELA 重定位。以 `RTLD_NOW` 打开时，加载器在当前对象的同目录解析 `DT_NEEDED` 中的库名，按广度优先查找可见定义，合并相同路径的引用。加载深度最多八层。遇到循环、缺失依赖或不支持的重定位时回收本次加载的映射和引用。

`PT_TLS` 记录初始化模板和零填充区。AArch64 TLSDESC 首次访问时按线程分配实例，`dlsym` 返回调用线程的地址。线程退出或最后一次卸载时回收。隐式 TLS 分配失败会以 127 结束进程。这里尚未实现初始化数组、析构数组、符号版本和系统级共享库搜索。

构建原生 PIE 时向链接器传入 `-pie --dynamic-linker=/bin/ld-mini --hash-style=sysv -z max-page-size=4096`。程序入口签名为 `int _start(int argc, char** argv, char** envp)`。使用打包工具的 `--elf` 放入程序，用 `--file` 放入依赖库。内核从只读系统卷选择[解释器](user/programs/ld-mini.cc)，独立传入程序路径，保留调用者的参数和环境。完整构建示例见[测试镜像](../../benchmark/minios/smoke.py)的 `link_dynamic`。通用动态 libc 和动态加载的 CPython 扩展仍未验证。

## AArch64 直连 IPv6

用户态 UDP 支持 `::1`。以太网使用固定地址 `fd00::2`，仅接受 `fd00::3` 至 `fd00::ffff:ffff` 的直连对端。检查完整地址后用低 32 位标识主机。IPv4 和 IPv6 端口分离。实现邻居请求与通告、TCP、UDP、校验和及接收侧分片重组。未解析的对端会触发邻居请求，发送方需处理 EAGAIN。两个重组槽各容纳最多 1460 字节传输段，60 秒过期，拒绝重叠和不一致的末片。不支持通用路由、自动配置、其他扩展头、发送分片或 IPv6 TCP 回环。

[双队列整机测试](../../benchmark/minios/net-machine.md)通过两路独立以太网对端验证 VirtIO 控制协商、并发收发、逐帧校验及环索引回绕。需要支持多路数据报描述符的专用测试模拟器。

VirtIO 网卡默认一组收发队列。设备同时提供控制队列、多队列特性及至少两组队列时启用第二组，额外分配八页。网络服务轮流收包，发送槽编号包含队列号，队满时尝试另一组。网络协议处理仍由调度核串行执行。运行 `python3 ../../benchmark/minios/smoke.py arm64 --network`，在回环端口上与独立的[以太网对端](../../benchmark/minios/ipv6_peer.py)通信。

## AArch64 静态 CPython

用本机 Python 3.11、Zig 和 LLVM 工具从官方 `Python-3.11.11.tar.xz` 构建。构建脚本核对 SHA256，在临时目录交叉编译解释器，冻结启动所需的编码模块，应用和导入模块仍由文件系统提供。以下命令从 MiniOS 目录运行。

```sh
python3.11 tools/build-cpython.py /path/to/Python-3.11.11.tar.xz build/python.elf
python3 ../../benchmark/minios/cpython.py build/python.elf --memory 64M --output build/cpython
qemu-system-aarch64 -machine virt,gic-version=3 -cpu cortex-a53 -m 64M -smp 4 \
  -display none -monitor none -nic none -serial stdio -no-reboot \
  -device loader,file=build/cpython/minios.elf,cpu-num=0 -global virtio-mmio.force-legacy=false \
  -object rng-builtin,id=entropy0 -device virtio-rng-device,rng=entropy0 \
  -device loader,file=build/cpython/interpreter.img,addr=0x40400000,force-raw=on
```

在串口输入 `sh`，再执行 `python /bin/verify.py`。

[独立测试](../../benchmark/minios/cpython.py)使用单独构建目录和 6 MiB 系统卷预留，保持普通配置的 2 MiB 预留。大静态程序以 `0x23f000000` 为链接基址，最多映射 16 MiB，入口栈按需写入 256 KiB。此前测试在 32 MiB 通过。本轮使用配置开关打包后，32 MiB 在初始化时内存不足，64 MiB 通过。镜像内含内置模块和少量编码模块，不含整套标准库、pip 或二进制扩展。单核和四核各运行五次，检查独立线程导入模块、跨线程文件读写和退出状态。

## 静态 musl 用户程序

打包兼容 ABI 的程序使用 `--compat-elf NAME PATH`。使用独立 sysroot 的 Clang 测试和 MicroPython 构建默认以 `aarch64-unknown-musl` 为编译目标，需要特定工具链三元组时可设置 `MUSL_TARGET`。性能对照脚本直接从 Zig 的目标列表选择 AArch64 musl 目标。对照镜像通过 `REFERENCE_IMAGE` 指定。


AArch64 支持在原生程序旁运行显式标记为 Linux ABI 的静态 ELF。`pack-system.py --compat-elf NAME PATH` 在系统卷中保存这个标记。Linux 程序使用 Linux 的入口栈、辅助向量和系统调用编号。内核可装载默认 LLD 地址及旧的 `0xc0000000` 地址，无需重定位。每个低地址程序使用一个从 2 MiB 边界开始的 2 MiB 地址窗口，窗口起点至少为 `0x00200000`，且严格低于 GIC 区域 `0x08000000`。原生和 Linux ABI 程序的可加载段均可延伸到窗口的前 1 MiB 内。内核读取所有段的最高结束地址，按页对齐后确定 mmap 起点，原生程序至少保留 128 KiB，Linux ABI 至少保留 512 KiB。文件末尾的部分页独立初始化，完整的 BSS 零页在同一段内共享，首次写入时再复制。匿名映射超出低地址窗口时可以使用扩展映射区。原生 MiniOS ELF 的基址及入口 ABI 保持原样。 [musl 静态 TLS 初始化](https://github.com/ifduyue/musl/blob/v1.2.5/src/env/__init_tls.c)

已用未修改的 musl 1.2.5 验证 libc 启动及线程局部 `errno`、分配器、stdio、`stat`、`readdir`、`poll`、时钟、pthread 互斥锁和条件变量、`fork`／`execve`／`waitpid`，以及 `posix_spawn` 的文件动作和错误返回。线程使用同一地址空间内的 futex 等待队列，`fork` 继承写时复制的用户映射和打开文件，单线程 `vfork` 在子进程执行新程序或退出前挂起父线程。 [Linux futex 接口](https://man7.org/linux/man-pages/man2/futex.2.html)

当前 Linux ABI 范围为符合上述地址窗口的 AArch64 静态 ELF。Linux 动态解释器、线程取消、robust／PI futex 和多线程 `vfork` 路径仍未实现。默认 QEMU 启动参数加入 VirtIO RNG。Linux ELF 的 `AT_RANDOM`、Linux `getrandom` 和原生 `getentropy` 都使用设备提供的随机字节。设置 `RNG=` 可关闭设备，此时省略 `AT_RANDOM`，读取随机字节返回 `ENOSYS`。 [VirtIO 1.2](https://docs.oasis-open.org/virtio/virtio/v1.2/virtio-v1.2.html)

验收用的 musl 在外部构建，默认 MiniOS 镜像构建依赖保持不变。

提供含 AArch64 musl 头文件、`crt1.o`、`crti.o`、`crtn.o` 和 `libc.a` 的 sysroot，即可运行真实 libc 验收。

```sh
xmake test-minios --arch=arm64 --musl-sysroot=/path/to/aarch64-musl
```

验收将 C17 测试程序分别按默认地址和旧地址与静态 libc 链接，并装入临时系统镜像。测试覆盖定位读写、截断、`AT_RANDOM`、无设备时返回错误和两种地址之间的进程切换。 [musl 用例](../../benchmark/minios/musl-probe.c)

同一份信号用例会以原生运行库和 musl 各编译一遍，验证待决掩码、备用信号栈、进程组和停止/继续、`select`／`pselect`／`ppoll` 的返回值和信号掩码，以及实时信号排序、队列耗尽和同步等待。它也分别检查从原生 Shell 创建 Linux 子进程、原生 Shell 用 Linux ELF 替换自身、以及 Linux 程序执行原生 ELF。同一份串口终端用例也会分别针对原生运行库与未修改的 musl 编译运行，检查规范输入、终端信号、非规范超时和后台进程组恢复。测试同时检查系统镜像和数据盘的 10 MB 上限。

## 运行 MicroPython

AArch64 可运行以静态 musl 链接的 MicroPython 1.27.0 Unix minimal 版本。构建启用文件 I/O 和 `sys`，随附的验收会在 QEMU 中运行 `-c`、执行系统镜像中的脚本、导入同目录模块，以及读取和写入 MiniOS 文件。 [MicroPython Unix 构建说明](https://github.com/micropython/micropython/blob/v1.27.0/ports/unix/README.md)

准备 MicroPython 1.27.0 源码、AArch64 musl sysroot 和同架构的 compiler-rt builtins 静态库。构建脚本使用 `CLANG`、`LD_LLD` 和 `LLVM_SIZE` 指定工具。以下命令从仓库根目录运行。

```sh
python3 components/minios/tools/build-micropython.py \
  --source /path/to/micropython-1.27.0 \
  --sysroot /path/to/aarch64-musl \
  --builtins /path/to/libclang_rt.builtins-aarch64.a \
  --output components/minios/build/arm64/micropython.elf
make -C components/minios ARCH=arm64 run-micropython
```

在 `mini>` 输入 `sh`，然后运行以下命令。当前用 `-X heapsize=64K` 将 GC 堆设为适合 MiniOS 页池的大小。

```text
sh$ micropython -X heapsize=64K -c "print(6 * 7)"
42
```

图形桌面也可以运行同一份解释器。打包后将系统镜像传给桌面启动器，在终端按 F3 后输入上面的 MicroPython 命令。

```sh
make -C components/minios ARCH=arm64 micropython-image
make -C components/minios ARCH=arm64 run-desktop SYSTEM_IMAGE=build/arm64/micropython-system.img
```

用 `micropython-image` 可只打包镜像，通过 `MICROPYTHON_ELF` 可指定已有的静态解释器。以下命令执行集成验收，测试镜像和数据盘按 10 MB 预算检查。

```sh
python3 benchmark/minios/smoke.py arm64 --desktop \
  --micropython-elf=components/minios/build/arm64/micropython.elf
```

## 构建、启动与验证

依赖支持对应架构的 Clang、ELF 版 LLD、`llvm-objcopy`、GNU Make 和 `qemu-system-*`。AArch64 系统镜像打包和测试使用 Python 3，构建用户 SDK 还需要 `llvm-ar`。可用 `CLANGXX`、`LD_LLD`、`LLVM_OBJCOPY`、`LLVM_AR` 和 `PYTHON` 指定工具路径。

从仓库根目录构建九架构 [QEMU 启动包](tools/pack-kernels.py)，解压后运行 AArch64。已有启动包时可跳过第一条命令。运行时只需要对应架构的 QEMU 在 PATH 中。

```sh
python3 components/minios/tools/pack-kernels.py
unzip -o components/minios/build/minios-qemu.zip -d components/minios/build
sh components/minios/build/minios-qemu/run.sh arm64
```

在 `mini>` 输入 `sh`，再执行 `echo hello | wc -c`，预期输出 6。用 `exit` 返回控制台。可将启动参数换成 `armv6`、`armv7`、`armv7-thumb`、`x86`、`x64`、`mips`、`mipsel` 或 `riscv64`，在这些目标上同样可用 `sh`。另有 `armv6-192k` 精简镜像，可用 `run hello` 验证前台程序。启动包默认断网，内存盘内容随关机丢失。

运行 `python3 benchmark/minios/bundle-check.py` 可在临时目录重新构建并核对文件清单、校验和及九架构控制台。运行 `make -C components/minios string-check` 可独立检查 C17 头文件和 C++20 字符串、字符分类及整数转换程序。已验证接口及限制见 [POSIX 差距](POSIX-GAPS.md#字符分类与整数转换)。

```sh
make -C components/minios matrix
xmake minios --arch=arm64 --system
SMP=16 xmake minios --arch=arm64 --system
xmake test-minios
xmake test-minios --arch=arm64 --network
```

QEMU AArch64 启动器默认使用宿主机报告的物理核数，无法读取时使用在线 CPU 数量。`SMP` 可覆盖虚拟 CPU 数量，`GIC=2` 可用于旧版中断控制器配置。`cpus` 显示已上线的逻辑 CPU 数量。当前 AArch64 SMP 支持 QEMU `virt` 平台。 [QEMU Arm virt](https://www.qemu.org/docs/master/system/arm/virt.html)

`--desktop` 在 QEMU arm64 `virt` 上开启 800×600 用户态桌面，并挂载 1 MiB 数据盘。内核通过 `ramfb` 提供帧缓冲，VirtIO 键盘和平板中断唤醒等待输入的桌面进程。桌面使用小块像素缓冲合成变更区域。文件浏览器可打开目录和预览文本，便笺编辑器使用 POSIX 文件 API 将 `/notes.txt` 保存到数据盘。图形终端启动独立的 `/bin/sh` 会话，三个标准流接到同一 PTY 从端。内核控制终端模式与前台进程组，桌面解析 ANSI 光标定位、清屏、前景色、备用屏幕和光标显示控制，并把窗口尺寸和方向键传给应用。终端渲染目前覆盖 ASCII 和一部分 ANSI 控制序列。

桌面参考 Ubuntu 的顶栏、左侧应用栏和应用总览。窗口支持焦点切换、拖动、最小化、最大化、恢复和关闭。 [Ubuntu Desktop](https://ubuntu.com/desktop) · [GNOME 桌面交互](https://help.gnome.org/gnome-help/shell-introduction.html) · [vibeOS 终端核心](https://github.com/DimitriFourny/vibeOS/tree/main/libs/term)

```sh
xmake minios --arch=arm64 --desktop
xmake test-minios --arch=arm64 --desktop
```

从应用栏打开窗口，或按 F1 打开文件浏览器、F2 打开便笺、F3 打开终端。单按 Super 或点击 Apps 打开应用总览，用方向键和 Enter 选择，Esc 返回。Super+Tab 切换应用。Super+↑ 最大化，Super+↓ 恢复或最小化。点击前台应用的图标也可最小化，最小化的终端继续读取 Shell 输出。终端支持前台与后台命令、管道和重定向。Ctrl+C 中断输入或前台命令，Ctrl+Z 暂停前台作业，可用 `fg` 或 `bg` 恢复，Ctrl+D 提交规范模式 EOF 或在空提示符退出 Shell。Shell 退出后可按 Enter 重新启动。便笺支持 US 键盘布局和最多 1024 个 ASCII 字节，Ctrl+S 保存。F10 或顶栏的 Console 返回串口。图形程序由独立静态 ELF `/bin/desktop` 提供，当前窗口均由同一桌面进程管理。显示和输入为 MiniOS 原生 ABI，键鼠和 PTY 输出共用一次阻塞等待。 [QEMU fw_cfg](https://www.qemu.org/docs/master/specs/fw_cfg.html) · [VirtIO 输入设备](https://docs.oasis-open.org/virtio/virtio/v1.2/virtio-v1.2.html#x1-5030008)

图形终端最多同时打开三个标签，每个标签都有独立的 Shell、工作目录、作业和最多 64 行的屏幕及历史缓冲。点击标题栏的加号或按 Ctrl+Shift+T 新建标签，点击标签或按 Ctrl+PageUp／Ctrl+PageDown 切换，按 Ctrl+Shift+W 关闭当前标签。Shift+PageUp／Shift+PageDown 回看输出，重新输入时回到最新一行。切走标签或最小化窗口后，各会话仍会继续读取输出。

`--system` 同时挂载 VirtIO 网卡和数据盘。内核串口提示符 `mini>` 下输入 `sh`，即可进入用户态提示符 `sh$`。

```text
mini> sh
sh$ echo hello | wc -c
6
sh$ echo hello > /message
sh$ cat < /message
hello
sh$ mkdir work
sh$ cd work
sh$ mv /message greeting
sh$ pwd
/work
sh$ exit
```

串口和图形 Shell 用独立进程组管理每条管道，并在前台启动时把终端交给对应进程组。Ctrl+Z 挂起前台作业，Ctrl+C 发送 SIGINT。命令末尾的 `&` 启动后台作业。`jobs` 显示状态，`bg %1` 在后台继续，`fg %1` 交还终端并继续，`wait %1` 等待指定作业的结束或暂停。省略 `fg` 和 `bg` 的编号时选择最近的活动作业。退出交互 Shell 时会通知仍活动的作业。 [GNU libc 作业控制](https://sourceware.org/glibc/manual/2.23/html_node/Launching-Jobs.html)

联网时可用 `cat /etc/network` 查询租约，`cat /etc/resolv.conf` 查看系统提供的 DNS 服务器。系统默认提供只读 `/etc`，已有数据盘上的同名目录优先。没有网卡或租约时显示 `unconfigured`，IPv4 回环仍可用。

```text
sh$ cat /etc/network
address 10.0.2.15
netmask 255.255.255.0
router 10.0.2.2
sh$ cat /etc/resolv.conf
nameserver 10.0.2.3
sh$ host example.org
sh$ host -6 example.org
```

`host [-6] NAME [SERVER [PORT]]` 默认查询 A，-6 查询 AAAA。请求通过 IPv4 DNS 服务器发送，识别压缩名称和 CNAME，UDP 响应截断时以 TCP 重试。它使用 VirtIO RNG 生成 DNS 事务号。QEMU 测试可通过 `NETWORK_CIDR`、`NETWORK_GATEWAY`、`NETWORK_DNS` 和 `NETWORK_LEASE` 更改子网、网关、DNS 和初始租约。

在内核串口 Shell 中运行 `posix`，会执行线程、进程、虚拟内存、UDP/TCP 回环和文件系统自检。`net` 在客体端口 7000 回显一个 UDP 数据包，QEMU 将宿主机 `127.0.0.1:17000` 转发到这个端口。`UDP_PORT` 可以覆盖宿主机端口。`tcp` 在客体端口 7002 回显一个 TCP 连接，宿主机默认转发端口为 `127.0.0.1:17002`，可通过 `TCP_PORT` 覆盖。`tcp-connect PORT` 则使用 QEMU 的宿主机别名 `10.0.2.2`，与本机测试服务交换一段 TCP 数据。`disk-save`、`disk-update` 和 `disk-read` 可演示 `fsync`、更新与重启读取。

```sh
make -C components/minios run ARCH=x64
make -C components/minios run ARCH=arm64 MEMORY=128M SMP=4
make -C components/minios run-disk ARCH=arm64
make -C components/minios size-check ARCH=arm64
```

### 数据盘与兼容性

默认数据盘为 1 MiB。普通文件和符号链接共享 256 KiB 数据空间。持久化时，内核将已链接文件的数据按 inode 顺序写入备用槽，先刷新文件数据和元数据，再发布并刷新带 CRC 的提交记录。重启时，内核校验两份快照，恢复最近一份完整提交。 [vibeOS 的写时复制提交设计](https://github.com/DimitriFourny/vibeOS/tree/main/libs/fs)

原有的 256 KiB 数据盘仍可按旧格式读写，容量保持 15 个根目录之外的条目和单文件 4 KiB。将旧磁盘镜像扩展至 1 MiB 后挂载，首次修改并成功执行 `fsync` 时提交新格式。旧快照所在的前 290 个扇区会保留，以便在新格式没有完整提交时恢复旧数据。

### AArch64 挂载文件卷

用户态通过 [sys/mount.h](user/include/sys/mount.h) 调用 `mount`、`umount` 和 `umount2`。目标须为可写文件系统中的空目录，不能是根、工作目录或被打开的目录。暂只支持零标志和空参数。容器内部不能改变挂载表。

```c
#include "user/include/sys/mount.h"

// /scratch 与 /mnt 已创建，/image 是已关闭的普通文件。
int temporary = mount(0, "/scratch", "tmpfs", 0, 0);
int persistent = mount("/image", "/mnt", "minivol", 0, 0);
```

`tmpfs` 在卸载后丢弃内容。`minivol` 使用主文件系统中的文件。空文件首次挂载为空卷，非空文件必须通过 MV01 校验。卷内可保存目录、普通文件及符号链接。挂载期间不能打开、截断、移动或删除卷文件。跨卷改名返回 `EXDEV`。卸载前需释放文件、映射、工作目录和子挂载。

有数据盘时，通过 `fsync`、共享映射的 `msync(MS_SYNC)` 或成功卸载提交文件卷。重启后要重新挂载。无数据盘时主文件系统也驻留内存。文件卷和根共用底层快照盘，二者不能独立容灾。第二版格式下，所有卷共用 64 个 inode 和 256 KiB 内容区，文件卷编码与展开数据同时占用空间。同步失败会保留挂载，可释放空间后重试。详见[双卷与重启测试](../../benchmark/minios/mount.c)。

## AArch64 UEFI 启动

MiniOS 提供 QEMU 直载和 EDK2 固件启动。UEFI 启动器从独立的 GPT/FAT16 EFI 系统分区读取内核和只读系统卷，通过 CRC 检查内核载荷，保存有效设备树并退出 EFI Boot Services。内核经由同一 AArch64 入口接管机器。图形桌面、网络设备和持久化数据盘可以在此启动方式下使用。 [vibeOS 的 EFI 启动器](https://github.com/DimitriFourny/vibeOS/tree/main/boot/efi) · [AArch64 启动约定](https://www.kernel.org/doc/html/latest/arch/arm64/booting.html)

```sh
make -C components/minios ARCH=arm64 uefi-image
xmake minios -P . --arch=arm64 --uefi
xmake minios -P . --arch=arm64 --uefi --desktop
xmake minios -P . --arch=arm64 --uefi --system
xmake test-minios -P . --arch=arm64 --uefi --desktop
```

构建依赖支持 AArch64 COFF 的 Clang 和 `lld-link`，可通过 `LLD_LINK` 指定路径。默认固件名为 `edk2-aarch64-code.fd`，可通过 `UEFI_FIRMWARE` 指定本机固件文件。启动器使用 QEMU `virt,acpi=off` 接收设备树，默认分配 128 MiB 供固件和虚拟机使用。直载启动仍沿用原有内存配置。

`build/arm64/minios-uefi.img` 包含 `EFI/BOOT/BOOTAA64.EFI`、内核和系统卷。启动盘以只读方式挂载，应用数据保存在独立 VirtIO 数据盘中。EDK2 固件是独立的 QEMU 启动依赖。`uefi-size-check` 验证启动盘与数据盘的总和小于 10,000,000 字节。

## 加入独立用户程序

AArch64 用户程序可使用 C17 或 C++20 编译为 freestanding 静态 ELF。入口 `_start(int argc, char** argv, char** envp)` 接收 MiniOS 启动 ABI。以下示例假定 `demo.c` 提供该入口并调用 `_exit` 完成退出。用户程序可以直接使用 AArch64 浮点和 Advanced SIMD 指令。可参考 [用户程序测试样例](../../benchmark/minios/external.c)。

```sh
make -C components/minios ARCH=arm64 all user-sdk
cd components/minios
clang --target=aarch64-none-elf -mcpu=cortex-a53 \
  -std=c17 -ffreestanding -fno-stack-protector -fno-pic -fno-pie \
  -I . -c demo.c -o build/arm64/demo.o
ld.lld --build-id=none -z max-page-size=4096 -T user/user.ld \
  build/arm64/demo.o build/arm64/user/libminios-posix.a -o build/arm64/demo.elf
python3 tools/pack-system.py build/arm64/custom.img --base build/arm64/system.img \
  --elf demo build/arm64/demo.elf
make ARCH=arm64 SYSTEM_IMAGE=build/arm64/custom.img run
```

在 `mini>` 输入 `sh`，再输入 `demo`。打包器也接受 `--file NAME PATH` 来加入只读资源。内核验证镜像的 CRC、目录和文件边界后才挂载，校验失败时保留内核串口 Shell。

## AArch64 定时挂起

宿主原生程序通过 `minios_suspend(milliseconds)` 请求 1 到 60000 毫秒的 suspend-to-idle。越界返回 `EINVAL`，容器内调用返回 `EPERM`。CPU 0 收回所有工作核上运行的线程，先同步文件系统再停止设备 DMA 并复位已绑定的 VirtIO 传输。同步失败时在复位前退出。唤醒时总线重新建立队列和中断路由，恢复失败则撤回本次已完成的绑定并重试。持续失败返回 `EIO`，总线保持挂起状态，下一次有效请求先重试恢复。

内存保持供电，唤醒源为虚拟定时器。暂未验证休眠到磁盘、物理供电域切换或网络会话保持。重置队列时尚未消费的包和输入事件可能丢失。原生[挂起测试](../../benchmark/minios/suspend.cc)每次恢复后核对六个线程各自的进度，另覆盖时钟、周期定时器、磁盘和熵源。

## 运行诊断和关机

内核提示符 `mini>` 下，`stats` 输出内核帧、描述符的当前使用量、峰值和失败计数。AArch64 还显示工作核运行统计。`poweroff` 和 `reboot` 在 AArch64 先同步文件系统，成功后请求固件关机或复位，写盘失败会保留当前会话。

## 验收范围

产物位于 `components/minios/build/`。AArch64 默认使用 `arm64/minios.elf` 和单独的 `arm64/system.img`。各用户 ELF 可在 `arm64/user/` 检查。`size-check` 按内核、系统镜像和原始数据盘的逻辑字节数执行 **10,000,000 字节**上限。

九个目标均验证启动、IRQ 休眠唤醒、串口输入、页池回收、线程抢占和进程隔离。AArch64 额外验证用户态 Shell 和磁盘快照恢复，并用 2 核 GICv2 和 4 核 GICv3 测试同一进程的 pthread 并行共享内存握手，在 32 核上验证资源限制更新对全部线程可见，并在 129 核 GICv3 配置上确认每个逻辑核都实际执行了用户代码。给 `smoke.py` 增加 `--smp-scan 257` 可以复测更大的拓扑。Shell 测试通过串口控制字符验证整条管道的停止和恢复、前台 SIGINT、后台作业和等待结果。AArch64 验收还会在同一个内核上加载含独立 C17 程序的替换镜像，验证跨页读写、虚拟地址和进程槽重用、私有文件映射、SIGBUS 和损坏镜像拒载。同一份 PTY 用例分别使用原生和静态 musl 运行库，验证会话隔离、规范模式、窗口信号和挂断。另一个独立 C17 测试程序会校验抢占和主动让出 CPU 后的浮点寄存器与向量寄存器、休眠、管道事件、串口唤醒、TCP 非阻塞连接及连接被拒后的 `SO_ERROR`。`--network` 通过本地 UDP 与 TCP 端口验证 VirtIO 网卡，包含 TCP 主动连接、被动监听、多段传输、半关闭和重新监听。它还验证非默认子网上的 DHCP、DNS 压缩 CNAME 和 TCP 回退，并使用可控计时器检查续租、重绑定和到期。可控链路测试验证 TCP 序列号回绕、乱序和重叠、零窗口重开、连续两处丢包恢复、超时退避，以及重传数据不参与往返时间采样。可控链路与计时器用例使用宿主机 C++20 编译器，可用 `HOST_CXX` 覆盖。`--desktop` 使用 QMP 验证实际画面、键鼠输入、ANSI 全屏定位和图形作业控制，再重启验证便笺及终端输出。串口模式按 Ctrl+C 退出 QEMU，图形模式也可关闭 QEMU 窗口。


## AArch64 原生用户态内存

[stdlib.h](user/include/stdlib.h) 提供 `malloc`、`calloc`、`realloc`、`free`、`aligned_alloc` 和 `posix_memalign`。编译时从 MiniOS 根路径包含 `user/include/stdlib.h`，链接 `make ARCH=arm64 user-sdk` 生成的 `libminios-posix.a`。Linux ABI 静态程序继续使用自己链接的 libc。

[分配器](user/heap.cc) 参考 [mimalloc 的分片空闲链表](https://github.com/microsoft/mimalloc)。每个线程懒分配 12 个尺寸类，覆盖 16 至 1024 字节，每类至多缓存一个 4 KiB 页。常规分配按 16 字节对齐。同线程回收使用本地链表，跨线程回收通过按页原子链表批量归还。线程退出或调用 `MiniOSCollectHeap()` 会放弃缓存，仍在使用的块保留到最后一次释放。已轮换出去的页直到最后一个块释放才归还系统。大块和超出尺寸类的对齐请求独立映射。八个前台 ELF 目标尚无这套用户态映射接口。

## AArch64 系统调用采样和 I/O 计时

在 `mini>` 输入 `profile on`，执行程序后输入 `profile show` 查看结果。`profile reset` 清零，`profile off` 释放统计页。默认关闭，开启时按需分配一页。线程记录保留一次 I/O 的开始时间和分类，等待后重试沿用原始时间。

- CPU 0 对进入通用分派器的调用按约 1/32 进行伪随机抽样。输出为 [MiniOS 系统调用号](abi/syscall.h)、样本数和平均处理时间。Linux ABI 已翻译项按对应原生编号统计，其余归入 `other`。不含工作核和快速查询直接完成的调用。采样反映一次内核处理时间，不含挂起期间的等待。
- `read`、`write` 包含普通、向量和定位读写。`sync` 包含 fsync 和 msync。`device` 单独记录 VirtIO 块请求从提交准备到设备完成的耗时。前三项从首次进入分派器计到内核完成结果，包含排队及直接管道交付。被信号中断的调用按一次失败结束，重启后另计。没有返回的终止调用不计。
- 每行依次统计小于 2、8、32、128、512、2048、8192 微秒和更长时间的八个互斥区间。下界包含在内。`errors` 是失败次数，`parked` 是进入 I/O 等待队列的次数。设备耗时可包含在同步调用内，两行不能相加。

## AArch64 压缩换页

原生 [madvise](user/include/sys/mman.h) 与 AArch64 Linux ABI 使用同一套实现。地址必须按 4096 字节对齐。内核先检查整个区间，遇到空洞返回 `ENOMEM`。映射的虚拟地址和 `RLIMIT_AS` 计费不变。

| 建议 | 当前行为 |
|---|---|
| `MADV_COLD` | 标记可回收的私有页。用户 mmap、写时复制缺页或压缩页缺页需要物理页且空闲池耗尽时，先回收当前进程的冷页，再轮流从其他进程回收 |
| `MADV_PAGEOUT` | 立即尝试压缩指定区间。共享、可执行、仍有其他引用、无法压缩或没有配对的页继续驻留 |
| `MADV_NORMAL` | 取消驻留页的冷页标记，已压缩的页保留至下次访问 |
| `MADV_WILLNEED` | 主动恢复已压缩的页。空间不足时可返回 `ENOMEM`，此前已恢复的页仍可用 |

[压缩格式](kernel/compressed-page.h)以 64 位字为单位，记录重复值、位图与至多 247 个不同于重复值的字。两页放进一个 4 KiB 帧，CPU 0 使用一页固定工作区。编码时跳过与填充值一致的 64 字节区间，只复制有效前缀。换入新帧时直接解码，原地恢复前先保存编码内容。压缩页通过无效页表项保存位置和权限。fork 后各进程持有独立引用，写入时恢复到私有帧。最后一个引用可在原帧展开。共享匿名页不参与压缩。

CPU 0 维护一个可能提供物理帧的进程队列。本进程的冷页无法满足分配时，先轮询其他进程显式标记的冷页，仍无可用帧时才尝试自动回收。两次查找都跳过申请者和仍有工作核执行的进程。

自动回收要求整个进程连续阻塞至少 10 ms。只尝试普通私有匿名映射中的可访问、不可执行、独占且可以成对压缩的页。共享映射、文件映射和延迟分配的映射不参加。每段连续阻塞期间只向前扫描一次，线程恢复可运行状态时取消自动回收资格。退出和替换进程映像时更新队列，普通解除映射留下的过期记录在下次检查时移除。跨进程转交的物理页在建立新用户映射前会清零或完全写入新内容。

原生 `fork` 在发布子进程前为其准备可写的线程本地存储页，避免内存耗尽时写 `errno` 再次触发写时复制。每个原生子进程为此最多提前占用一页。Linux ABI 程序继续自行管理线程本地存储。

`stats` 输出累计压缩页数 `packed`、恢复页数 `restored` 和内存不足时回收并立即复用的物理帧数 `reclaimed`。`cross-process` 是其中来自其他进程的帧数，`automatic` 是跨进程回收中没有显式提示的帧数。`mean-ns` 是成功跨进程回收时查找和压缩一对冷页的平均耗时，按计数器整刻度计算。计数包含整个启动周期。直接解除映射的压缩页不会增加恢复次数。此机制没有磁盘交换后端。恢复一个仍有其他引用的压缩帧需要额外物理页，无法取得时用户访问可能触发 `SIGSEGV`。

## AArch64 资源限制

[资源接口](user/include/sys/resource.h)提供 `getrlimit`、`setrlimit` 和 `prlimit`。线程共享限制，子进程继承副本，替换进程映像时保持限制。可以在硬限制内调整软限制，也可以降低硬限制。`prlimit` 接受 0 或存活进程的 PID。新旧值缓冲区属于调用者。写入旧值失败时不会修改目标限制。目标工作核在修改前暂停，读取自身限制走原有本核路径。当前是单用户模型，未实现不同用户的凭据检查。实现参考公开的 [getrlimit(2)](https://man7.org/linux/man-pages/man2/getrlimit.2.html) 和 [nr_open](https://docs.kernel.org/admin-guide/sysctl/fs.html#nr-open) 接口说明。以下默认值由 MiniOS 选择，实际容量还受 RAM 和后端空间约束。

| 接口 | 默认值与边界 | 行为 |
|---|---|---|
| `RLIMIT_NOFILE` | 软限制 1024，硬限制 1048576 | 新编号必须小于软限制。降低限制保留已有描述符。`close_range` 支持直接关闭和标记 `CLOSE_RANGE_CLOEXEC` |
| `RLIMIT_AS` | 默认无限制，按 4 KiB 页计费 | 已映射和预留页计入虚拟空间。超过限制时新映射失败 |
| `RLIMIT_CPU`、`RLIMIT_RTTIME` | 秒、微秒 | 在时间片边界检查进程总运行时间和实时线程连续运行时间，软限制发 SIGXCPU，硬限制发 SIGKILL |
| `RLIMIT_NPROC`、`RLIMIT_STACK` | 任务数、字节 | 当前进程的活动线程加未回收直接子进程。原生线程、spawn 和 exec 检查 16 KiB 栈要求 |
| `RLIMIT_DATA` | 字节 | 私有匿名页含延迟预留，兼容程序的 brk 扩展也受限 |
| `RLIMIT_RTPRIO` | 优先级 | 限制设置实时优先级及显式创建更高优先级线程 |
| `RLIMIT_SIGPENDING`、`RLIMIT_MSGQUEUE` | 条数、字节 | 检查排队实时信号与创建者保有的队列容量，已删除名称的队列在最后关闭时释放额度 |
| `RLIMIT_CORE` | 默认软限制 0，硬限制无限，单位为字节 | 致命信号 4、5、6、7、8、11 可触发 532 字节的 ELF64 寄存器转储，包含 NT_PRSTATUS。CORE 与 FSIZE 必须同时允许。仅在当前目录排他创建 core，权限 0600，写入成功才标记 WCOREDUMP |
| `RLIMIT_RSS` | 默认无限制，按 4 KiB 驻留映射计 | 有效映射按虚拟页计数，包含共享别名，排除文件空洞和压缩页。限制新映射、文件缺页、压缩恢复及派生。降低上限不会撤销已有映射 |
| `RLIMIT_MEMLOCK` | 默认无限制，单位为字节 | mlock 将首尾向外按页对齐，重复锁同一虚拟页只收费一次，munlock 和解除映射释放额度，fork 不继承锁。io_uring 注册缓冲区共用额度，每个页引用独立计费，失败回滚 |
| `RLIMIT_LOCKS` | 默认无限制，按进程持有的区间计 | 支持 F_GETLK 和非阻塞 F_SETLK，支持 SEEK_SET 起算的非负范围，长度零表示延伸到文件末尾及未来扩展。先检查拆分或合并后的数量，超额返回 ENOLCK。关闭同一文件的任一描述符释放本进程对应锁 |
| `RLIMIT_NICE` | 默认无限制 | 支持按进程、进程组和当前用户查询或修改优先级。nice 取值 -20 到 19，降低 nice 值要求目标软限制至少为 20 减去新值。普通线程按权重累计虚拟运行时间，实时优先级单独处理 |
| `RLIMIT_FSIZE` | 默认无限制，单位为字节 | 允许写到边界，继续扩展会触发 `SIGXFSZ`，信号被处理或忽略时可观察 `EFBIG` |
| [select](https://man7.org/linux/man-pages/man2/select.2.html) | `FD_SETSIZE=1024` | 更高编号可用 poll、epoll 或 kqueue |
| [管道](https://man7.org/linux/man-pages/man2/F_GETPIPE_SZ.2const.html) | 默认 64 KiB，范围 4 KiB 至 1 MiB | `F_GETPIPE_SZ` 查询，`F_SETPIPE_SZ` 向上取整到二次幂，缩容容不下未读数据时返回 `EBUSY` |
| [向量 I/O](https://man7.org/linux/man-pages/man2/readv.2.html) | `IOV_MAX=1024` | `sysconf(_SC_IOV_MAX)` 返回当前 SDK 支持的项数 |

`sysconf` 也可查询 `_SC_OPEN_MAX`、`_SC_PAGESIZE`、`_SC_NPROCESSORS_CONF` 及 `_SC_NPROCESSORS_ONLN`。例如应用可以按需求提高软限制。

```c
#include "user/include/sys/resource.h"

int reserve_descriptors(rlim_t count) {
    struct rlimit limit;
    if (getrlimit(RLIMIT_NOFILE, &limit) < 0) {
        return -1;
    }
    if (count <= limit.rlim_cur) {
        return 0;
    }
    limit.rlim_cur = count;
    return setrlimit(RLIMIT_NOFILE, &limit);
}
```

### 共享映射与同步

普通文件的共享缓存按 inode 和页偏移查找。不同打开实例和 fork 出的子进程可以访问同一帧。文件描述符关闭后映射保持有效。最后一个映射释放时，内核将有效文件范围内的修改合并回文件存储，忽略文件尾之后的写入。

- 内存卷的 `msync(MS_SYNC)` 校验完整映射范围并执行内存屏障。没有文件监听时，缓存帧本身保存最新数据。页内定位读取可直接从缓存复制到可写的私有用户页。需要处理缺页、跨页、别名、写时复制或文件监听时，使用完整复制路径。创建私有快照和加载可执行文件前也会合并已映射的修改。
- 挂载数据盘时，`msync(MS_SYNC)` 仍提交一致的全卷快照。内核按位图访问有驻留页的 inode，再比较每页的有效范围。对齐时仅复制发生变化的 32 字节组，未对齐或不足一组时逐字节处理。第二版格式为两个交替槽位各维护一份 64 位脏页位图。原地写入按打包后的文件偏移标记两个槽，修改布局或重新挂载后先完整写入。提交时仍校验全部有效数据，并写入元数据、变化的 4 KiB 页和提交头。仅在最后一次刷盘成功后清除对应槽位的脏位。失败时重试一次，持续失败返回 EIO，保留未提交状态供后续同步。第一版格式仍完整写入。
- `MS_ASYNC` 合并待写请求。即使只有一个程序持续执行用户代码，定时器仍会触发调度，主核在调度时处理快照。异步提交失败会保留脏数据，可再调用 `MS_SYNC` 检查提交结果。私有映射的修改不会写入文件。所有共享视图使用同一缓存页，`MS_INVALIDATE` 会检查锁冲突，未验证外部设备修改文件后的缓存一致性。
- 文件监听注册前先合并当前内容，后续同步通过 `EVFILT_VNODE` 报告写入。启用性能采样、存在工作核租用或需要调度时，仍保留相应的统计和调度检查。
- [性能记录](../../benchmark/minios/kernel-comparison.md#共享页同步专项)区分内存卷同步、单字节定位读和多页驻留。磁盘测试另在重启后核对文件内容。


## AArch64 事件接口

原生程序和静态 Linux AArch64 程序共用文件描述符及[就绪判断](process/event-wait.cc)。`kqueue` 和 `kevent` 通过 MiniOS 原生 SDK 调用。所有接口由 MiniOS 独立实现。

| 接口 | 可等待的对象 | 示例与回归 |
|---|---|---|
| `select`、`pselect`、`poll`、`ppoll` | 所有已打开的描述符，按对象能力报告事件 | [posix-ready.c](../../benchmark/minios/posix-ready.c) |
| `epoll` | 设备、管道、套接字和其他事件队列。普通文件和目录返回 `EPERM` | [events.c](../../benchmark/minios/events.c) |
| [kqueue](user/include/sys/event.h) | 串口输入和输出、伪终端两端、文件及目录、管道两端、UDP、TCP、eventfd、timerfd、epoll、io_uring 和其他 kqueue | [kqueue.c](../../benchmark/minios/kqueue.c) |
| [io_uring](user/include/sys/io_uring.h) | 一次性 `POLL_ADD` 使用通用就绪判断，禁止自监听。读写操作支持的类型见下文 | [io-ring.c](../../benchmark/minios/io-ring.c) |

`kevent` 先处理变更列表，再交付就绪事件。空的输出列表只提交变更。超时为零时立即返回，空超时指针允许阻塞。系统调用恢复时沿用原先的截止时间，不重复提交变更。

- 读写事件用 `EVFILT_READ`、`EVFILT_WRITE`。支持 `EV_ADD`、`EV_DELETE`、`EV_ENABLE`、`EV_DISABLE`、`EV_ONESHOT`、`EV_CLEAR`、`EV_DISPATCH` 和 `EV_RECEIPT`。关闭注册的 fd 会解除对应订阅，复用同一编号不会继承旧事件。管道和 TCP 可同时报告尾部数据及 `EV_EOF`。部分设备的 `data` 只表示就绪。
- `EVFILT_VNODE` 按 inode 合并 `NOTE_WRITE`、`NOTE_EXTEND`、`NOTE_RENAME` 和 `NOTE_DELETE`，包括其他打开句柄发起的变更。目录项变化可触发目录的 `NOTE_WRITE`。
- `EVFILT_TIMER` 默认使用毫秒，可选秒、微秒或纳秒，按物理计数器粒度向上取整。`EVFILT_USER` 支持 `NOTE_TRIGGER` 和用户位操作。尚无进程、信号过滤器或 Darwin 二进制 ABI。接口设计参考 [Apple kqueue(2)](https://developer.apple.com/library/archive/documentation/System/Conceptual/ManPages_iPhoneOS/man2/kqueue.2.html)。
- `io_uring_setup`、`io_uring_enter` 和 `io_uring_register` 对应原生接口及 AArch64 系统调用 425、426、427。SQ、CQ 和 SQE 区按页分配，SQ 最大 32768 项，CQ 默认是 SQ 的两倍，最大 65536 项。支持 `IORING_SETUP_CQSIZE` 和 `IORING_SETUP_CLAMP`。支持 `NOP`、`READ`、`WRITE`、`FSYNC`、`POLL_ADD`、`POLL_REMOVE` 和按 user_data 的 `ASYNC_CANCEL`。阻塞管道、计数器、timerfd 和本地套接字可推迟到就绪时完成，非阻塞请求可返回 `-EAGAIN`。普通文件读写及 FSYNC 同步执行。原生快照读取走独立块设备队列，尚无 SQPOLL。布局参考 [io_uring_setup(2)](https://man7.org/linux/man-pages/man2/io_uring_setup.2.html) 和 [io_uring_enter(2)](https://man7.org/linux/man-pages/man2/io_uring_enter.2.html)。
- `io_uring_register(ring, IORING_REGISTER_EVENTFD, &fd, 1)` 将一个 eventfd 与环关联。多个环可以共享这个计数器，每发布一条完成记录便增加一次计数，含取消及错误。先读取计数，再按各环 CQ 的实际进度消费，跨队列不保证顺序。关闭或复用原来的 fd 不会改换通知目标。使用 `IORING_UNREGISTER_EVENTFD`、空指针和零长度注销，最后关闭环也会释放引用。
- 原生 `MINIOS_OP_READ_SNAPSHOT` 通过 [VirtIO 块队列](drivers/README.md#块设备队列)异步读取已提交的第二版磁盘卷。使用 SQE 的 `fd`、`off`、`addr` 和 `len` 指定可读文件、绝对偏移、目标地址及 1 至 3072 字节的完整区间。未同步的卷返回 `-EBUSY`。完成时再次核对文件和内容，不一致则返回 `-EIO`，不会把原始扇区交给用户进程。取消后立即撤销目标地址，设备释放请求后归还 DMA 页。该扩展不改变普通 `IORING_OP_READ` 的语义。
- [固定缓冲区](process/ring-buffers.cc)支持 `IORING_REGISTER_BUFFERS`、`IORING_UNREGISTER_BUFFERS`、`READ_FIXED` 和 `WRITE_FIXED`。每个环最多注册 1024 段可读写内存，单段上限 1 GiB，实际取决于可用页数。注册失败释放已持有的页。提交及重试检查所属进程、区间和页帧，映射失效返回 `-EFAULT`，仍有固定请求时注销返回 `-EBUSY`。
- [链接请求](process/io-ring.cc)要求一条链在同次 enter 中完整提交。内核先复制请求并预留完成队列空间。`IOSQE_IO_LINK` 在失败或短读写后取消后续请求，`IOSQE_IO_HARDLINK` 可继续。主动取消执行中的链首会取消后续请求。等待期间关闭并复用目标描述符不会把数据写给新目标。
- 管道与本地流套接字可以双向 `splice`。按页对齐的整页可交换所有权，片段仍需复制。原生扩展 `minios_sendfileto(socket, input, offset, length, destination, size)` 将已同步的第二版磁盘卷上的普通文件发送给外部 IPv4 UDP 地址，单次 1 至 1024 字节，不改变文件偏移。块设备同步读入预留的 VirtIO 网卡发送槽，CPU 核对数据并计算校验和，网卡从同一槽发送指定区间。尚未覆盖 TCP、其他设备或通用流式 DMA。
- `splice` 和 `tee` 均支持两条管道之间的操作。移动对齐的完整页时可交换页，等容量整环也可直接交换。非对齐片段和 `tee` 使用复制。

[异步请求](process/io-ring.cc)按提交环、打开的文件描述和进程三个维度挂接。等待同一对象的请求按提交顺序检查。管道、eventfd、timerfd 和本地套接字在状态变化时加入就绪队列，同一来源只排队一次。设备、网络和其他需要重新采样的对象保留轮询路径。每个环单独维护等待完成的线程，达到 `min_complete` 后再唤醒。关闭一个别名只唤醒等待该描述符的线程，最终关闭时取消该对象上的所有挂起请求。进程退出清理自己提交的请求。每个请求占 96 字节，每个有挂起请求的来源另用 48 字节，均按需分配。

AArch64 使用[按页分配的对象池](kernel/object-pool.h)管理 epoll 和 kqueue 实例及订阅、io_uring 请求、事件计数器、定时器、文件句柄、管道、伪终端从端句柄、UDP 套接字和接收包。CPU 0 串行管理对象，最后一个对象释放时归还整页。管道保留首个数据页，后续页面按需申请，读空后回收。UDP 接收队列按数据报分配，采用先进先出顺序。TCP 控制块与 PTY 设备按需分配。TCP 使用本地端口索引，监听套接字无需为每个潜在连接预留收发缓冲区。

UDP 的 IPv4 和 IPv6 套接字支持 `SOL_SOCKET` 下的 `SO_RCVBUF`。新套接字默认有 8192 字节接收预算，每个数据报按 2048 字节计费，包括空报文。设置时先按系统上限截断非负请求，再翻倍，实际预算最低 2048 字节。`getsockopt` 返回生效值。同一套接字的多个描述符共享预算。缩容保留未读数据，空间不足或分配失败时丢弃新报文。

原生程序通过 [sysctlbyname](user/include/sys/sysctl.h) 读写两个系统级整数。传入新值并提供旧值缓冲区可交换设置。参数在当前启动期间生效，已有套接字保持当前预算。

| 参数 | 初始字节数 | 作用 |
|---|---:|---|
| `net.core.rmem_default` | 8192 | 新建 UDP 套接字的实际预算，范围从 2048 到当前请求上限 |
| `net.core.rmem_max` | 1048576 | 单次请求的上限，范围从当前默认值到 1073741823 |

[描述符压力测试](../../benchmark/minios/descriptor-capacity.c)覆盖 4097 个同时打开的描述符、编号 1048575 的复制与继承、64 个 TCP 监听器、16 个 PTY 主端、1024 项向量 I/O、文件共享映射、混合事件源、UDP 端口冲突、文件删除后读取和管道关闭。8 MiB 启动时还会耗尽可用页，验证继承中途失败的回滚，并对比测试前后的可分配页数。

- [epoll](user/include/sys/epoll.h) 提供 `epoll_create`、`epoll_create1`、`epoll_ctl`、`epoll_wait`、`epoll_pwait`、`epoll_pwait2`。订阅使用 fd 和打开文件描述的组合键，最后一个别名关闭时解除订阅。支持水平和边缘触发、单次触发与 MOD 重装、独占唤醒、嵌套检测、临时信号掩码、超时和就绪列表轮转。常规文件返回 `EPERM`。设备只报告自己支持的事件。
- [eventfd](user/include/sys/eventfd.h) 支持 64 位计数、信号量模式、阻塞与非阻塞操作、溢出背压和关闭时清理。读写的计数值按本机字节序表示。
- [timerfd](user/include/sys/timerfd.h) 支持单次、周期、相对和绝对定时，可查询、撤销和读取累计到期次数。支持 `CLOCK_MONOTONIC`、`CLOCK_BOOTTIME` 和 `CLOCK_REALTIME`。实时时钟从 PL031 初始化，受启动采样的整秒误差影响，未实现外部校时。挂起期间单调时钟暂停，启动时钟继续计时。两类定时器分别维护到期队列。`EPOLLWAKEUP` 尚不阻止挂起，墙钟暂不可设置，`TFD_TIMER_CANCEL_ON_SET` 尚无调时事件可处理。暂不支持唤醒系统的 ALARM 时钟。
- epoll 和 kqueue 共用 5 层嵌套上限，拒绝跨接口形成环路。每个实例单独维护直接通知、设备和嵌套订阅三组链表，共用一个就绪队列。管道、计数器和定时器直接通知观察者，设备就绪检查只遍历设备订阅。
- 没有 Linux NAPI 子系统。可通过 `EPIOCSPARAMS` 和 `EPIOCGPARAMS` 配置 VirtIO 网络忙轮询，包预算上限为 64，每次轮询最多 50 微秒，设置优先忙轮询时最多 100 微秒。未覆盖 Linux 全部硬件、电源和异常路径。

## 内核性能对照

[功能清单](MILESTONES.md)记录验收范围。每项能力通过验证后，更新清单并在仓库根目录运行 `python3 benchmark/minios/progress.py --write`，再把验证依据和剩余项数写入 [STATUS.md](STATUS.md)。完整回归会检查统计结果是否与清单一致。

每项内核能力都要按[开发与验收规则](AGENTS.md)测试。目标是每项内核负载至少达到 Linux 的 **3 倍性能**。单项通过不能代表整机达标。[实测记录](../../benchmark/minios/kernel-comparison.md)保留了各轮数据和未达标项目。

[原生回归](../../benchmark/minios/smoke.py)在单核和四核 8 MiB 下运行[共用负载](../../benchmark/minios/kernel-bench.c)，覆盖符号链接的创建、读取、跟随和删除，以及页映射、带保护页的栈、管道、描述符与调度查询、事件、多线程往返、三种本地套接字、八线程等量和不等量让出 CPU、优先级消息收发、信号量往返及数据校验、八线程共享描述符的定位读取、同时创建并回收 20 个线程、七个子进程的写时复制和回收、16 包 UDP 回环收发、八页冷页标记与撤销、换出后的信号量往返、八页换出和读回、fork 后八页写时复制与部分换入、映射八页共享文件并访问两页、[单个活跃 io_uring 请求、256 个等待请求、固定缓冲区链式读写、eventfd 完成通知和本地流整页转移](../../benchmark/minios/ring-bench.c)、带 544 KiB 静态零数据的 fork 和四进程并发映射。四核运行后在同一台虚拟机上耗尽可用页，验证回滚与回收。基准只进入测试镜像。

准备支持 PL011、initramfs 和 io_uring 的未压缩 AArch64 Linux Image、Zig、QEMU 和 MiniOS 构建工具。在仓库根目录运行以下命令。

```sh
make -C components/minios performance-check REFERENCE_IMAGE=/path/to/Image
```

[对比脚本](../../benchmark/minios/compare-kernels.py)先用同一份静态 musl ELF 在 MiniOS 的 8 MiB 配置下验证全部负载、事件语义和镜像预算。随后两套系统均使用 128 MiB RAM、Cortex-A53、GICv3，在单核、四核和八核配置下分别交替启动五轮。8 MiB 耗时不参与倍率计算。追加八核配置时，在命令末尾加上 `PERF_CPUS="1 4 8"`。倍率为 Linux 耗时除以 MiniOS 耗时。任一内核项目低于目标时脚本返回 1。两边的分配器都是 musl，分配耗时单列。

在 Linux 上也可单独编译同一份工作负载。

```sh
cc -std=c17 -O2 -pthread -Icomponents/minios benchmark/minios/kernel-bench.c benchmark/minios/ring-bench.c -o /tmp/minios-kernel-bench
/tmp/minios-kernel-bench
```

比较两个内核时需使用相同 CPU 型号、模拟器加速方式、核数、页大小和可用内存，并分别记录内核配置与工具链。QEMU 中运行的操作系统称为来宾系统，运行 QEMU 的机器称为宿主机。两者的原生计时和模拟计时不宜直接相除。镜像字节数、ELF 的 BSS 段大小和运行时占用分别统计。BSS 变化不能代表整个系统峰值内存变化。

## 源码检查

在仓库根目录运行 `make -C components/minios style-check`。[检查脚本](../../benchmark/minios/check-style.py)使用仓库的 clang-format 配置，检查文件头、头文件保护、结构空行、类型数量和字段文档。每个字段单独声明，紧前方用多行 Doxygen 说明用途。字段涉及时间、长度、共享、生命周期或特殊值时，在注释中说明对应约束。脚本检查格式和注释是否存在，语义仍需结合读写路径审查。
