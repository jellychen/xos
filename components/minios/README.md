# MiniOS

MiniOS 是以小于 **10 MB** 为整机镜像预算的类 Unix 系统，使用 freestanding C++20 和各架构的启动汇编。各目标默认以 **8 MiB 客体 RAM** 在 QEMU 启动。AArch64 是首个具备 EL0 用户态、抢占调度、虚拟内存、磁盘文件系统和网络的目标。它可以从只读系统卷启动独立的静态 ELF，并通过用户态 Shell 连接多个程序。

项目参考 vibeOS 的单体内核分层、静态 ELF 装载、用户指针检查、一次性调度定时器、网络协议分层和传输定时器，以及交替提交的磁盘镜像。MiniOS 使用固定容量资源池和独立的 POSIX 运行库入口，便于后续接入完整 libc。 [vibeOS 源码](https://github.com/DimitriFourny/vibeOS) · [调度器](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/sched/mod.rs) · [ELF 装载器](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/proc/elf.rs) · [进程启动](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/proc/spawn.rs) · [磁盘格式](https://github.com/DimitriFourny/vibeOS/blob/main/libs/fs/src/lib.rs) · [网络栈](https://github.com/DimitriFourny/vibeOS/blob/main/libs/net/src/stack.rs) · [TCP](https://github.com/DimitriFourny/vibeOS/blob/main/libs/net/src/tcp.rs)

## 架构与源码

- `arm64` 使用 Cortex-A53，运行于 `virt`，支持 GICv2、PL011、VirtIO-MMIO 网卡和块设备。
- `armv6` 使用 ARM1136，运行于 VersatilePB。`armv7` 和 `armv7-thumb` 分别在 Cortex-A15 上运行 A32 和 Thumb-2 内核。
- `x86` 和 `x64` 运行于 QEMU PC。`x64` 由 Multiboot 进入 32 位保护模式，再切换到 64 位长模式。
- `mips` 和 `mipsel` 分别使用大端和小端 MIPS32 Release 2，运行于 Malta 24Kf。

每个目标拥有自己的 `arch/<ARCH>/boot.S` 和 `config.mk`。板级硬件放在 `arch/` 和 `drivers/`，调度及 ELF 装载位于 `process/`，文件系统和协议栈分别位于 `fs/` 和 `net/`。源码统一以 `components/minios` 为 include 根，项目头文件使用 `arch/platform.h` 这样的根目录相对路径。七个非 AArch64 目标当前可进入内核串口 Shell，沿用原有中断驱动和诊断用 RAM 文件系统。

## AArch64 功能

- **进程与线程**。装载静态 AArch64 ELF，进程分别拥有页表和描述符表。启动子进程及复制描述符时，共享底层打开对象和文件偏移。线程共享进程地址空间，各有自己的寄存器、带保护页的栈及 `errno`。同一个 CPU 以一次性定时器作抢占式轮转调度。
- **虚拟内存**。用户页拥有独立访问权限，EL0 无权读写内核页。ELF 映射执行页与写入页分离。匿名映射使用分配时清零的页，解除映射后回收。非法访问终止对应进程，系统调用先检查用户指针。
- **文件系统**。用户态支持目录、普通文件、顺序读写、定位、追加、打开后删除、原子重命名与 `fsync`。重命名可以替换现有文件，已打开的旧文件描述符仍保留原 inode。挂载 256 KiB 数据盘时，以两个带 CRC 的快照交替提交，重启后选择最新完整快照。最多 15 个根目录之外的条目，每个可写普通文件最多 4 KiB。只读 `/bin` 独立挂载于根目录，可枚举、读取和执行其中的 ELF。
- **用户空间**。独立的 `sh`、`echo`、`cat`、`wc -c`、`ls`、`env`、`pwd`、`mkdir` 与 `mv` 随启动镜像提供。Shell 支持 `cd [DIRECTORY]`、引号、管道与 `<`、`>`、`>>`，每条管道最多四个程序。
- **网络**。VirtIO 网卡支持以太网、ARP、IPv4、ICMP Echo、UDP 和 TCP。UDP 和 TCP 均支持回环及阻塞收发。TCP 支持主动和被动连接、独立关闭读写方向、窗口流控、超时重传与 TIME-WAIT。当前采用单段在途发送和固定容量接收环。QEMU user 网络使用静态地址 `10.0.2.15/24`、网关 `10.0.2.2`。演示端口只在宿主机 `127.0.0.1` 上监听。

## POSIX 运行库范围

`user/include/` 的公开头可被 C17 和 C++20 包含。`user/posix.cc` 将 POSIX 返回约定和线程局部 `errno` 转换到 MiniOS 的 SVC ABI。当前覆盖如下。

- 进程和线程提供 `posix_spawn`、`execve`、`waitpid`、`getpid`、`_exit`、`sched_yield`、`pthread_create`、`pthread_join` 和 `pthread_exit`。程序启动使用明确的 `argv` 与 `envp`。Spawn 文件动作支持 `addclose`、`adddup2` 和 `addopen`，进程创建属性使用默认值。
- 描述符提供 `dup`、`dup2`、`FD_CLOEXEC`，以及相关的 `fcntl` 获取、设置和复制操作。匿名 `pipe`／`pipe2` 支持阻塞、非阻塞、最后写端关闭后的 EOF、以及 512 字节的原子写入范围。
- 虚拟内存提供只读和读写的匿名私有 `mmap` 以及 `munmap`。
- 文件提供 `open`、`read`、`write`、`lseek`、`close`、`mkdir`、`rmdir`、`unlink`、`stat`、`fstat`、`fsync`、`opendir`、`readdir` 和 `closedir`。每个进程有自己的工作目录，子进程继承它，`execve` 保留它。支持 `chdir`、`fchdir`、`getcwd`、`openat`、`mkdirat`、`fstatat`、`unlinkat`、`rename` 和 `renameat`。工作目录及目录描述符以 inode 为基准，重命名父目录后仍可使用。文件权限位用于记录元数据。
- Socket 提供 IPv4 的 `socket`、`bind` 和 `close`。UDP 使用 `sendto`、`recvfrom`。TCP 使用 `connect`、`listen`、`accept`、`send`、`recv`、`read`、`write` 和 `shutdown`，支持 `setsockopt(SO_REUSEADDR)`。收发支持 `MSG_DONTWAIT`。

完整 POSIX 兼容和 Python 移植是后续验收目标。Python 所需的完整 libc、扩展模块装载及工具链仍需接入，后续网络范围包括 IPv6、TCP 拥塞控制和乱序重组。

## 构建、启动与验证

依赖支持对应架构的 Clang、ELF 版 LLD、`llvm-objcopy`、GNU Make 和 `qemu-system-*`。可用 `CLANGXX`、`LD_LLD` 和 `LLVM_OBJCOPY` 指定工具路径。测试另外需要 Python 3。

```sh
make -C components/minios matrix
xmake minios --arch=arm64 --system
xmake test-minios
xmake test-minios --arch=arm64 --network
```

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

在内核串口 Shell 中运行 `posix`，会执行线程、进程、虚拟内存、UDP/TCP 回环和文件系统自检。`net` 在客体端口 7000 回显一个 UDP 数据包，QEMU 将宿主机 `127.0.0.1:17000` 转发到这个端口。`UDP_PORT` 可以覆盖宿主机端口。`tcp` 在客体端口 7002 回显一个 TCP 连接，宿主机默认转发端口为 `127.0.0.1:17002`，可通过 `TCP_PORT` 覆盖。`tcp-connect PORT` 则使用 QEMU 的宿主机别名 `10.0.2.2`，与本机测试服务交换一段 TCP 数据。`disk-save`、`disk-update` 和 `disk-read` 可演示 `fsync`、更新与重启读取。

```sh
make -C components/minios run ARCH=x64
make -C components/minios run-disk ARCH=arm64
make -C components/minios size-check ARCH=arm64
```

产物位于 `components/minios/build/`。AArch64 的 `minios.elf` 已包含独立用户 ELF，单独的 ELF 也可在 `components/minios/build/arm64/user/` 检查。`size-check` 按启动镜像加原始数据盘的逻辑字节数执行 **10,000,000 字节**上限。测试会检查完整启动矩阵、CPU 密集线程的中断抢占、进程隔离、共享文件偏移、管道背压、失败的 `execve` 保留原进程、用户态 Shell、工作目录继承、目录描述符相对路径、原子重命名以及磁盘快照损坏后的回退。`--network` 额外使用本地 UDP 与 TCP 端口验证真实 VirtIO 网卡，覆盖 TCP 主动连接、被动监听、多段传输、半关闭和连续重新监听。交互模式下按 Ctrl+C 退出 QEMU。
