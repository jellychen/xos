# MiniOS

MiniOS 是以小于 **10 MB** 为整机镜像预算的类 Unix 系统，使用 freestanding C++20 和各架构的启动汇编。各目标默认以 **8 MiB 客体 RAM** 在 QEMU 启动。AArch64 是首个具备 EL0 用户态、抢占调度、虚拟内存、磁盘文件系统和网络的目标。内核与只读系统镜像独立构建，用户态 Shell 可以从系统镜像按路径启动静态 ELF。

项目参考 vibeOS 的单体内核分层、静态 ELF 装载、用户指针检查、一次性调度定时器、网络协议分层和传输定时器，以及交替提交的磁盘镜像。MiniOS 使用固定容量资源池，提供原生 POSIX 运行库和可执行静态 musl 程序的 Linux AArch64 ABI。 [vibeOS 源码](https://github.com/DimitriFourny/vibeOS) · [调度器](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/sched/mod.rs) · [ELF 装载器](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/proc/elf.rs) · [进程启动](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/proc/spawn.rs) · [磁盘格式](https://github.com/DimitriFourny/vibeOS/blob/main/libs/fs/src/lib.rs) · [网络栈](https://github.com/DimitriFourny/vibeOS/blob/main/libs/net/src/stack.rs) · [TCP](https://github.com/DimitriFourny/vibeOS/blob/main/libs/net/src/tcp.rs)

## 架构与源码

- `arm64` 使用 Cortex-A53，运行于 `virt`，支持 GICv2、PL011、VirtIO-MMIO 网卡和块设备。
- `armv6` 使用 ARM1136，运行于 VersatilePB。`armv7` 和 `armv7-thumb` 分别在 Cortex-A15 上运行 A32 和 Thumb-2 内核。
- `x86` 和 `x64` 运行于 QEMU PC。`x64` 由 Multiboot 进入 32 位保护模式，再切换到 64 位长模式。
- `mips` 和 `mipsel` 分别使用大端和小端 MIPS32 Release 2，运行于 Malta 24Kf。

每个目标拥有自己的 `arch/<ARCH>/boot.S` 和 `config.mk`。板级硬件放在 `arch/` 和 `drivers/`，调度、信号及 ELF 装载位于 `process/`，AArch64 用户 ABI 适配位于 `compat/aarch64/`，文件系统和协议栈分别位于 `fs/` 和 `net/`。源码统一以 `components/minios` 为 include 根，项目头文件使用 `arch/platform.h` 这样的根目录相对路径。七个非 AArch64 目标当前可进入内核串口 Shell，沿用原有中断驱动和诊断用 RAM 文件系统。

## AArch64 功能

- **进程与线程**。装载静态 AArch64 ELF，进程分别拥有页表和描述符表。启动子进程及复制描述符时，共享底层打开对象和文件偏移。线程共享进程地址空间，各有自己的寄存器、带保护页的栈及 `errno`。同一个 CPU 以一次性定时器作抢占式轮转调度。AArch64 在线程切换时保存和恢复 V0–V31、FPCR、FPSR。新 pthread 继承创建者的浮点环境，`execve` 重置浮点环境。浮点寄存器的所有权和保存时机参考 Linux arm64。 [Linux arm64 FPSIMD](https://github.com/torvalds/linux/blob/master/arch/arm64/kernel/fpsimd.c)
- **虚拟内存**。用户页拥有独立访问权限，EL0 无权读写内核页。ELF 映射执行页与写入页分离。匿名映射使用分配时清零的页，解除映射后回收。非法访问终止对应进程，系统调用先检查用户指针。
- **文件系统**。用户态支持目录、普通文件、顺序读写、定位、追加、打开后删除、原子重命名与 `fsync`。重命名可以替换现有文件，已打开的旧文件描述符仍保留原 inode。挂载 256 KiB 数据盘时，以两个带 CRC 的快照交替提交，重启后选择最新完整快照。最多 15 个根目录之外的条目，每个可写普通文件最多 4 KiB。独立的 `system.img` 挂载为只读 `/bin`，可枚举文件、读取资产并执行标有执行权限的静态 ELF。镜像上限为 2 MiB。
- **用户空间**。独立的 `sh`、`echo`、`cat`、`wc -c`、`ls`、`env`、`pwd`、`mkdir` 与 `mv` 随启动镜像提供。Shell 支持 `cd [DIRECTORY]`、引号、管道与 `<`、`>`、`>>`，每条管道最多四个程序。
- **网络**。VirtIO 网卡支持以太网、ARP、IPv4、ICMP Echo、UDP 和 TCP。UDP 和 TCP 均支持回环及阻塞收发。TCP 支持主动和被动连接、独立关闭读写方向、窗口流控、超时重传与 TIME-WAIT。当前采用单段在途发送和固定容量接收环。QEMU user 网络使用静态地址 `10.0.2.15/24`、网关 `10.0.2.2`。演示端口只在宿主机 `127.0.0.1` 上监听。

## POSIX 运行库范围

`user/include/` 的公开头可被 C17 和 C++20 包含。`user/posix.cc` 将 POSIX 返回约定和线程局部 `errno` 转换到 MiniOS 的 SVC ABI。当前覆盖如下。

- 进程和线程提供 `fork`、`posix_spawn`、`execve`、`waitpid`、`getpid`、`getppid`、`_exit`、`sched_yield`、`pthread_create`、`pthread_join` 和 `pthread_exit`。程序启动使用明确的 `argv` 与 `envp`。Spawn 文件动作支持 `addclose`、`adddup2` 和 `addopen`，进程创建属性使用默认值。
- 信号支持 `sigaction`、`sigprocmask`、`sigpending`、`sigsuspend`、`sigaltstack`、`kill`、`raise`、`pthread_sigmask` 和 `pthread_kill`。信号返回恢复整数及 FP/SIMD 上下文。阻塞读写按 `SA_RESTART` 行为恢复或返回 `EINTR`。管道断开时会发出 `SIGPIPE`。原生运行库和 Linux ABI 支持 `sigqueue`、`sigwait`、`sigwaitinfo` 和 `sigtimedwait`。每个待决队列可保存 32 个实时信号，按编号优先，同一编号按入队顺序交付并保留 `sigval`。 [实时信号与同步等待](https://man7.org/linux/man-pages/man7/signal.7.html)
- 进程组和会话支持 `setpgid`、`getpgid`、`getpgrp`、`setsid`、`getsid`，以及按组发信号和等待子进程。父进程可通过 `waitpid` 的 `WUNTRACED`、`WCONTINUED` 观察停止和继续。串口可作为控制终端，通过 `tcgetpgrp`、`tcsetpgrp` 和 `tcgetsid` 查询或切换同一会话的前台组。
- 串口终端提供 `isatty`、`tcgetattr`、`tcsetattr`、`tcdrain` 和 `tcflush`，原生运行库与 Linux AArch64 ABI 共用同一行规程。规范模式支持回显、擦除、整行清除、EOF 和完整行就绪。非规范模式支持 `VMIN`／`VTIME` 的四种组合。启用 `ISIG` 后，串口控制字符可向前台组发送信号。后台读入使用 SIGTTIN，启用 `TOSTOP` 后后台写入使用 SIGTTOU。内置 Shell 启动时沿用它的字符输入模式，终端硬件速率保持 115200。 [termios 接口](https://man7.org/linux/man-pages/man3/termios.3.html)
- 描述符提供 `dup`、`dup2`、`FD_CLOEXEC`，以及 `fcntl` 的描述符操作和 `F_GETFL`、`F_SETFL`。访问模式和 `O_NONBLOCK`、`O_APPEND` 由同一个打开文件描述共享，`FD_CLOEXEC` 保持每个描述符独立。匿名 `pipe`／`pipe2` 支持阻塞、非阻塞、最后写端关闭后的 EOF、以及 512 字节的原子写入范围。
- `poll`、`ppoll`、`select` 和 `pselect` 可等待串口、常规文件、管道和 IPv4 socket。`poll` 每次最多检查 32 个条目。`select` 可检查 `FD_SETSIZE` 范围内的集合，遇到无效描述符返回 `EBADF`。`ppoll` 和 `pselect` 在等待时原子地安装临时信号掩码，正常返回或从信号处理程序返回时恢复原掩码。有限超时在收到无关事件后保留原期限。 [POSIX pselect](https://man7.org/linux/man-pages/man3/pselect.3p.html)
- `clock_gettime` 和 `clock_getres` 提供单调时钟及秒精度的 PL031 实时时钟。`nanosleep` 和 `clock_nanosleep` 支持相对休眠，后者也支持单调绝对期限。线程超时和网络重传共用一个一次性物理定时器，调度时间片使用独立的虚拟定时器。
- 虚拟内存提供只读和读写的匿名或文件私有 `mmap`，以及 `munmap`。文件映射支持页对齐偏移，关闭描述符后仍有效。最后一个有效文件页的尾部清零，访问完全超出 EOF 的页触发 `SIGBUS`。
- 文件提供 `open`、`read`、`write`、`pread`、`pwrite`、`truncate`、`ftruncate`、`lseek`、`close`、`mkdir`、`rmdir`、`unlink`、`stat`、`fstat`、`fsync`、`fdatasync`、`opendir`、`readdir` 和 `closedir`。每个进程有自己的工作目录，子进程继承它，`execve` 保留它。支持 `chdir`、`fchdir`、`getcwd`、`openat`、`mkdirat`、`fstatat`、`unlinkat`、`rename` 和 `renameat`。工作目录及目录描述符以 inode 为基准，重命名父目录后仍可使用。文件权限位用于记录元数据。定位 I/O 和截断不移动打开文件描述中的共享偏移，延长后的区间读作零。
- Socket 提供 IPv4 的 `socket`、`bind`、`getsockname`、`getsockopt` 和 `close`。UDP 支持 `sendto`、`recvfrom`、`recv` 和 `read`。TCP 还支持 `connect`、`listen`、`accept`、`send`、`recv`、`read`、`write`、`getpeername` 和 `shutdown`，并支持 `setsockopt(SO_REUSEADDR)`。创建时接受 `SOCK_NONBLOCK`、`SOCK_CLOEXEC`，收发接受 `MSG_DONTWAIT`。TCP 非阻塞连接使用 `poll` 等待，再读 `SO_ERROR` 获取并清除待处理错误。 [Linux connect](https://man7.org/linux/man-pages/man2/connect.2.html) · [共享文件状态标志](https://man7.org/linux/man-pages/man2/F_SETFL.2const.html)

完整 POSIX.1-2024 和运行 CPython 仍是验收目标。符合性还包括标准 C 接口、Shell 与实用程序，当前用例覆盖已实现的运行路径。 [POSIX.1-2024](https://standards.ieee.org/ieee/1003.1/7700/)

后续范围包括 Shell 作业表及 `jobs`／`fg`／`bg`、多终端和 PTY、动态链接、完整的线程取消和完整的标准测试套件。网络方面，IPv6、TCP 拥塞控制和乱序重组也还未实现。

## 静态 musl 用户程序

AArch64 支持在原生程序旁运行显式标记为 Linux ABI 的静态 ELF。`pack-system.py --linux-elf NAME PATH` 在系统卷中保存这个标记。Linux 程序使用 Linux 的入口栈、辅助向量和系统调用编号。内核可装载默认 LLD 地址及旧的 `0xc0000000` 地址，无需重定位。每个低地址程序使用一个从 2 MiB 边界开始的 2 MiB 地址窗口，窗口起点至少为 `0x00200000`，且严格低于 GIC 区域 `0x08000000`。其中前 512 KiB 用于 ELF 段。原生 MiniOS ELF 的基址及入口 ABI 保持原样。 [musl 静态 TLS 初始化](https://github.com/ifduyue/musl/blob/v1.2.5/src/env/__init_tls.c)

已用未修改的 musl 1.2.5 验证 libc 启动及线程局部 `errno`、分配器、stdio、`stat`、`readdir`、`poll`、时钟、pthread 互斥锁和条件变量、`fork`／`execve`／`waitpid`，以及 `posix_spawn` 的文件动作和错误返回。线程使用同一地址空间内的 futex 等待队列，`fork` 复制用户页并继承打开文件，单线程 `vfork` 在子进程执行新程序或退出前挂起父线程。 [Linux futex 接口](https://man7.org/linux/man-pages/man2/futex.2.html)

当前 Linux ABI 范围为符合上述地址窗口的 AArch64 静态 ELF。动态链接、共享映射上的跨进程 futex、线程取消、robust／PI futex 和多线程 `vfork` 路径仍未实现。默认 QEMU 启动参数加入 VirtIO RNG。Linux ELF 的 `AT_RANDOM`、Linux `getrandom` 和原生 `getentropy` 都使用设备提供的随机字节。设置 `RNG=` 可关闭设备，此时省略 `AT_RANDOM`，读取随机字节返回 `ENOSYS`。 [VirtIO 1.2](https://docs.oasis-open.org/virtio/virtio/v1.2/virtio-v1.2.html)

验收用的 musl 在外部构建，默认 MiniOS 镜像构建依赖保持不变。

提供含 AArch64 musl 头文件、`crt1.o`、`crti.o`、`crtn.o` 和 `libc.a` 的 sysroot，即可运行真实 libc 验收。

```sh
xmake test-minios --arch=arm64 --musl-sysroot=/path/to/aarch64-musl
```

验收将 C17 测试程序分别按默认地址和旧地址与静态 libc 链接，并装入临时系统镜像。测试覆盖定位读写、截断、`AT_RANDOM`、无设备时返回错误和两种地址之间的进程切换。 [musl 用例](../../benchmark/minios/musl-probe.c)

同一份信号用例会以原生运行库和 musl 各编译一遍，验证待决掩码、备用信号栈、进程组和停止/继续、`select`／`pselect`／`ppoll` 的返回值和信号掩码，以及实时信号排序、队列耗尽和同步等待。它也分别检查从原生 Shell 创建 Linux 子进程、原生 Shell 用 Linux ELF 替换自身、以及 Linux 程序执行原生 ELF。同一份串口终端用例也会分别针对原生运行库与未修改的 musl 编译运行，检查规范输入、终端信号、非规范超时和后台进程组恢复。测试同时检查系统镜像和数据盘的 10 MB 上限。

## 构建、启动与验证

依赖支持对应架构的 Clang、ELF 版 LLD、`llvm-objcopy`、GNU Make 和 `qemu-system-*`。AArch64 系统镜像打包和测试使用 Python 3，构建用户 SDK 还需要 `llvm-ar`。可用 `CLANGXX`、`LD_LLD`、`LLVM_OBJCOPY`、`LLVM_AR` 和 `PYTHON` 指定工具路径。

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

## 验收范围

产物位于 `components/minios/build/`。AArch64 默认使用 `arm64/minios.elf` 和单独的 `arm64/system.img`。各用户 ELF 可在 `arm64/user/` 检查。`size-check` 按内核、系统镜像和原始数据盘的逻辑字节数执行 **10,000,000 字节**上限。

测试覆盖八个启动目标、线程抢占、进程隔离、描述符、用户态 Shell 和磁盘快照恢复。AArch64 验收还会在同一个内核上加载含独立 C17 程序的替换镜像，验证私有文件映射、SIGBUS 和损坏镜像拒载。另一个独立 C17 测试程序会校验抢占和主动让出 CPU 后的浮点寄存器与向量寄存器、休眠、管道事件、串口唤醒、TCP 非阻塞连接及连接被拒后的 `SO_ERROR`。`--network` 通过本地 UDP 与 TCP 端口验证 VirtIO 网卡，包含 TCP 主动连接、被动监听、多段传输、半关闭和重新监听。交互模式按 Ctrl+C 退出 QEMU。
