# MiniOS

MiniOS 是以小于 **10 MB** 为整机镜像预算的类 Unix 系统，使用 freestanding C++20 和各架构的启动汇编。AArch64 默认以 **16 MiB 虚拟机 RAM** 在 QEMU 启动，其他架构沿用 8 MiB。AArch64 读取设备树并启用所有可用 CPU，启动器会在 CPU 数量需要时增加 RAM。AArch64 是首个具备 EL0 用户态、抢占调度、虚拟内存、磁盘文件系统和网络的目标。内核与只读系统镜像独立构建，用户态 Shell 可以从系统镜像按路径启动静态 ELF。

项目参考 vibeOS 的单体内核分层、静态 ELF 装载、用户指针检查、一次性调度定时器、网络协议分层和传输定时器，以及交替提交的磁盘镜像。MiniOS 同时使用按页增长的对象池和有容量上限的设备表，提供原生 POSIX 运行库和可执行静态 musl 程序的 Linux AArch64 ABI。 [vibeOS 源码](https://github.com/DimitriFourny/vibeOS) · [调度器](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/sched/mod.rs) · [ELF 装载器](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/proc/elf.rs) · [进程启动](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/proc/spawn.rs) · [磁盘格式](https://github.com/DimitriFourny/vibeOS/blob/main/libs/fs/src/lib.rs) · [网络栈](https://github.com/DimitriFourny/vibeOS/blob/main/libs/net/src/stack.rs) · [TCP](https://github.com/DimitriFourny/vibeOS/blob/main/libs/net/src/tcp.rs)

各模块的可运行范围和待补项见[实现状态](STATUS.md)。四种 I/O 接口的能力和测试见 [AArch64 事件接口](#aarch64-事件接口)。

## 架构与源码

- `arm64` 使用 Cortex-A53，运行于 `virt`，支持 GICv2、GICv3、PL011、VirtIO-MMIO 网卡、磁盘、随机数和输入设备。
- `armv6` 使用 ARM1136，运行于 VersatilePB。`armv7` 和 `armv7-thumb` 分别在 Cortex-A15 上运行 A32 和 Thumb-2 内核。
- `x86` 和 `x64` 运行于 QEMU PC。`x64` 由 Multiboot 进入 32 位保护模式，再切换到 64 位长模式。
- `mips` 和 `mipsel` 分别使用大端和小端 MIPS32 Release 2，运行于 Malta 24Kf。

每个目标拥有自己的 `arch/<ARCH>/boot.S` 和 `config.mk`。板级硬件放在 `arch/` 和 `drivers/`，调度、信号及 ELF 装载位于 `process/`，AArch64 用户 ABI 适配位于 `compat/aarch64/`，文件系统和协议栈分别位于 `fs/` 和 `net/`。源码统一以 `components/minios` 为 include 根，项目头文件使用 `arch/platform.h` 这样的根目录相对路径。

八个目标共用固定时间的页槽分配和回收、分配时清零，以及前台内核的一次性定时器等待。串口进入 `mini>` 后运行 `sleep 120` 可验证定时器到期唤醒。Arm 使用 SP804 或通用定时器，PC 使用 PIT，MIPS Malta 使用 CP0 Count／Compare。休眠期间 CPU 通过中断唤醒，短计数器可以分段覆盖较长等待。

### 驱动开发

八个架构的启动串口共用 [C++20 驱动框架](drivers/README.md)。在内核串口输入 `devices` 可查看总线、设备 ID、IRQ 和实际绑定。AArch64 统一扫描 32 个 VirtIO-MMIO 槽位，按 IRQ 直接定位设备。网卡和输入队列按需分配物理页。键鼠中断只唤醒图形输入等待队列，管道和 PTY 仍可唤醒同时监视输出的桌面。

八个目标都能在 `mini>` 使用 `drivers`、`driver load NAME`、`driver unload NAME` 和 `driver retry` 管理内置的 Linux 平台驱动。x86、x64 还支持 QEMU 指定 PCI 串口的运行时插拔。兼容接口、板级约束和例子见[驱动指南](drivers/README.md)。

### x86、x64、ARM32 和 MIPS32 用户态

七个非 AArch64 目标均可通过串口 `run hello` 启动低权限静态 ELF。`romls` 和 `romcat NAME` 访问与 AArch64 共用格式的只读 `/bin` 镜像。镜像编入各目标的内核，可在构建时用 `SYSTEM_IMAGE=/path/to/system.img` 替换。ELF 读取器支持 32 位、64 位和两种字节序，并在加载前核对目标架构、文件边界与映射范围。

各目标使用自己的页表或 TLB 保护内核内存、只读代码及用户栈保护页。ARMv7 Thumb 目标按 ELF 入口位选择 A32 或 Thumb 状态。x86 的默认 QEMU 配置启用 PAE/NX，旧 CPU 可使用基本分页。x64 和 ARM32 也验证了数据页执行权限。MIPS Malta 端口使用传统 TLB 的有效位和写权限位，页级执行禁止仍未接入。非法访问使程序以状态 139 返回串口，约 50 ms 的前台看门狗使超时程序以状态 124 返回。这些目标可运行单个前台程序，支持控制台输出和退出。[轻量 VFS](fs/vfs.cc) 挂载可写的内存根目录和只读 `/bin`，文件操作包括 `open`、`read`、`write`、`close`、`dup`、`dup2`、`lseek` 和 `unlink`。多进程、多线程、完整 POSIX、网卡、持久化文件系统及 Python 仍需移植。 [Arm 页表规范](https://documentation-service.arm.com/static/5f8daeb7f86e16515cdb8c4e#page=1322)

## AArch64 功能

- **进程与线程**。装载静态 AArch64 ELF，进程分别拥有页表和描述符表。启动子进程及复制描述符时，共享底层打开对象和文件偏移。线程共享进程地址空间，各有自己的寄存器、带保护页的栈及 `errno`。AArch64 按设备树给出的完整硬件亲和性通过 PSCI 启动次级核，并动态分配每核内核栈和调度邮箱。内核通过 GICv3 发送跨簇中断，也支持 GICv2 配置。调度器以每核一次性定时器支持同一进程的线程或独立进程并行运行。CPU 0 统一处理系统调用和设备中断，次级核通过 GIC 软件中断提交上下文。内核修改地址空间或处理可能结束进程的信号前，会先暂停相关次级核。AArch64 在线程切换时保存和恢复 V0–V31、FPCR、FPSR。新 pthread 继承创建者的浮点环境，`execve` 重置浮点环境。浮点寄存器的所有权和保存时机参考 Linux arm64。 [vibeOS GICv3](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/arch/aarch64/gic/v3.rs) · [Linux arm64 FPSIMD](https://github.com/torvalds/linux/blob/master/arch/arm64/kernel/fpsimd.c) · [Arm PSCI](https://documentation-service.arm.com/static/5f905b78f86e16515cdc1fca#page=43)
- **任务容量**。AArch64 根据可用 RAM 为进程和线程预留可复用的槽位，并按需分配实际页面。退出清理用户页面，等待或分离回收任务槽。物理分配避开内核、只读系统卷、帧缓冲、CPU 记录及设备树保留区。默认 16 MiB 已验证同时运行 32 个子进程和 96 个工作线程，128 MiB 的 QEMU 直载和 256 MiB 的 UEFI 启动均已验证 512 个子进程和 512 个工作线程同时存活。8 MiB 配置保留小容量启动和耗尽后回收能力。
- **退出与回收**。`pthread_join` 等待目标线程，指定 PID 的 `waitpid` 等待目标子进程。任意子进程和进程组等待共享父进程的事件队列。线程回收、信号取消和 `execve` 通过调度状态更新摘除等待项。进程退出只遍历自己的线程和子进程。子进程在父进程退出后交由内核接管。 [vibeOS 线程退出等待](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/sched/thread.rs)
- **优先级调度**。AArch64 的 `SCHED_RR` 参考 Linux 实时类，使用优先级位图和每级 FIFO 就绪队列。就绪、出队及查询最高实时优先级均为常数时间。`SCHED_RR` 支持 1–99，同级线程使用 10 ms 时间片轮转。原生运行库提供 `sched_*` 和 `pthread_*schedparam`。Linux AArch64 ABI 提供对应的系统调用，已用静态 musl 的 pthread 接口和直接系统调用验证。 [Linux 实时调度](https://github.com/torvalds/linux/blob/master/kernel/sched/rt.c)
- **普通任务调度**。默认 `SCHED_OTHER` 参考 vibeOS 按虚拟运行时间排序，记录线程在 CPU 0 和次级核上的运行时间。同一虚拟运行时间按先入先出处理，睡眠线程醒来时最多保留 3 ms 的时间优势。普通线程退出时间片或被唤醒时更新就绪顺序，次级核在交回上下文时同时交回运行时间。调度队列仍由 CPU 0 维护。 [vibeOS 调度](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/sched/mod.rs)
- **多核查询和等待队列**。`getpid`、`gettid`、`sched_getcpu`、`clock_gettime` 和 `clock_getres` 在当前 CPU 完成，继续使用原时间片。CPU 0 通过空闲 CPU 队列分派工作，处理修改进程状态或映射的系统调用。原生 pthread 与 Linux ABI 共用进程私有 futex，按进程和用户地址查找等待线程。共享匿名映射上的 futex 以物理页及页内偏移匹配，等待期间持有页引用。哈希桶数量随线程容量增长，超时、信号和退出都会摘除等待项。 [vibeOS 调度](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/sched/mod.rs) · [vibeOS futex](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/object/futex.rs)
- **定时等待**。AArch64 参考 vibeOS 的有序定时器队列，将设有期限的睡眠、描述符等待、同步信号等待和 futex 等待放入索引最小堆。读取下一期限为常数时间，加入和取消为对数时间。队列与线程表一同预分配，定时等待无需额外分配内存。 [vibeOS 定时器](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/time/timer.rs)
- **写时复制**。AArch64 的 `fork()` 保留只读和可执行映射，并暂时将私有可写映射设为只读。用户写入或系统调用写回时才复制相关页。帧只剩一个引用时，写入直接恢复原页权限。跨核保护和物理页替换会刷新相关地址的 TLB。原生与 musl 测试均在 16 MiB RAM 下保留四个并发子进程的 4 MiB 快照，并验证管道读在无法分配私有页时保留待收数据。Linux ABI 在线程退出且仍有同进程线程存活时需要清零 TID。若内存耗尽使清零无法完成，内核终止该进程，避免留下无法完成的线程等待。 [Linux `fork(2)`](https://www.man7.org/linux/man-pages/man2/fork.2.html)
- **I/O 等待队列**。AArch64 的普通管道读写按端点休眠，字节传输只唤醒同一管道另一端的读写线程。`close` 和 `dup2` 会重试同一进程中使用被改动描述符的等待，最后一个读端或写端关闭时向另一端交付 EPIPE 或 EOF。管道数据变化只有在产生新的可读或可写条件时才通知 `poll` 和 `select`。通用设备和多路复用通知只遍历实际挂起的 I/O 调用。 [vibeOS 等待队列](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/sync/waitqueue.rs)
- **虚拟内存**。用户页拥有独立访问权限，EL0 无权读写内核页。ELF 映射执行页与写入页分离。匿名映射使用分配时清零的页，解除映射后回收。原始映射区用满后可使用稀疏的扩展映射区。原生线程栈有独立的扩展区和未映射的保护页。非法访问终止对应进程，系统调用先检查用户指针。
- **地址空间切换**。AArch64 优先为进程槽分配独立 ASID，切换时保留其他进程的 TLB 条目。独立 ASID 用尽时，额外进程共享一个切换时清理的备用 ASID。映射、权限或进程镜像变化时，按对应 ASID 同步失效。系统调用仍检查整个用户缓冲区，再按页复制数据。 [vibeOS 的地址空间切换](https://github.com/DimitriFourny/vibeOS/blob/main/kernel/src/arch/aarch64/mmu.rs)
- **文件系统**。用户态支持目录、普通文件、符号链接、顺序读写、定位、追加、打开后删除、原子重命名与 `fsync`。重命名可以替换现有文件，已打开的旧文件描述符仍保留原 inode。默认 1 MiB 数据盘使用带 CRC 的双槽快照，支持根目录之外 63 个条目和 256 KiB 总文件数据，单文件可用满剩余容量。独立的 `system.img` 挂载为只读 `/bin`，可枚举文件、读取资产并执行标有执行权限的静态 ELF。系统卷上限为 2 MiB。
- **用户空间**。独立的 `sh`、`echo`、`cat`、`wc -c`、`ls`、`env`、`pwd`、`mkdir`、`mv` 和 `host` 随启动镜像提供。Shell 支持 `cd [DIRECTORY]`、引号、管道与 `<`、`>`、`>>`，每条管道最多四个程序。串口和图形交互模式提供作业控制。
- **网络**。VirtIO 网卡支持以太网、ARP、IPv4、ICMP Echo、UDP 和 TCP。UDP 和 TCP 均支持回环及阻塞收发。TCP 支持主动和被动连接、独立关闭读写方向、滑动窗口与 TIME-WAIT。每条连接使用 8 KiB 发送环和 4 KiB 接收环，支持多段在途、乱序重组、零窗口探测、NewReno 多段丢包恢复与按往返时间调整重传间隔。DHCPv4 从网卡获取 IPv4 地址、子网掩码、默认网关和最多两台 DNS 服务器，并以一次性定时器处理续租、重绑定和租约到期。默认 QEMU 网络从 `10.0.2.15/24` 开始分配，网关为 `10.0.2.2`。演示端口只在宿主机 `127.0.0.1` 上监听。 [RFC 9293](https://www.rfc-editor.org/rfc/rfc9293.html) · [RFC 6298](https://www.rfc-editor.org/rfc/rfc6298.html) · [RFC 6582](https://www.rfc-editor.org/rfc/rfc6582.html)

## POSIX 运行库范围

`user/include/` 的公开头可被 C17 和 C++20 包含。`user/posix.cc` 将 POSIX 返回约定和线程局部 `errno` 转换到 MiniOS 的 SVC ABI。当前覆盖如下。

- 进程和线程提供 `fork`、`posix_spawn`、`execve`、`waitpid`、`getpid`、`getppid`、`_exit`、`sched_yield`、`pthread_create`、`pthread_join`、`pthread_detach` 和 `pthread_exit`。分离线程退出时回收栈和线程槽，也可通过线程属性创建分离线程。线程属性可继承创建者的调度参数，也可指定 `SCHED_OTHER` 或 `SCHED_RR`。Spawn 文件动作支持 `addclose`、`adddup2` 和 `addopen`，属性支持信号屏蔽、默认信号处理、进程组、新会话和调度参数。`POSIX_SPAWN_SETSCHEDPARAM` 沿用调用者的策略，`POSIX_SPAWN_SETSCHEDULER` 同时设置策略和优先级。 [POSIX spawn](https://www.man7.org/linux/man-pages/man3/posix_spawn.3p.html)
- 原生 pthread 支持进程内互斥锁与条件变量，可静态初始化。互斥锁支持普通、错误检查和递归模式，以及尝试加锁和限时加锁。条件等待自动释放并重新取得关联互斥锁，支持通知一个线程、广播唤醒和限时等待。限时操作可使用实时或单调时钟。等待复用内核的进程内 futex 队列。
- 原生无名信号量支持进程内的 `sem_init`、`sem_destroy`、`sem_wait`、`sem_trywait`、`sem_timedwait`、`sem_clockwait`、`sem_post` 和 `sem_getvalue`。计数操作在用户态原子完成，阻塞时使用 futex。同优先级等待者按入队顺序唤醒，较高优先级排在前面。父子进程可在共享匿名映射上使用 `sem_init(..., 1, ...)`。有名信号量仍待实现。 [POSIX 信号量等待](https://man7.org/linux/man-pages/man3/sem_wait.3.html)
- 信号支持 `sigaction`、`sigprocmask`、`sigpending`、`sigsuspend`、`sigaltstack`、`kill`、`raise`、`pthread_sigmask` 和 `pthread_kill`。信号返回恢复整数及 FP/SIMD 上下文。阻塞读写按 `SA_RESTART` 行为恢复或返回 `EINTR`。管道断开时会发出 `SIGPIPE`。原生运行库和 Linux ABI 支持 `sigqueue`、`sigwait`、`sigwaitinfo` 和 `sigtimedwait`。每个待决队列可保存 32 个实时信号，按编号优先，同一编号按入队顺序交付并保留 `sigval`。 [实时信号与同步等待](https://man7.org/linux/man-pages/man7/signal.7.html)
- 进程组和会话支持 `setpgid`、`getpgid`、`getpgrp`、`setsid`、`getsid`，以及按组发信号和等待子进程。父进程可通过 `waitpid` 的 `WUNTRACED`、`WCONTINUED` 观察停止和继续。串口和图形伪终端可作为控制终端，通过 `tcgetpgrp`、`tcsetpgrp` 和 `tcgetsid` 查询或切换同一会话的前台组。
- 串口和伪终端提供 `isatty`、`tcgetattr`、`tcsetattr`、`tcdrain` 和 `tcflush`，原生运行库与 Linux AArch64 ABI 共用同一行规程。规范模式支持回显、擦除、整行清除、EOF 和完整行就绪。非规范模式支持 `VMIN`／`VTIME` 的四种组合。启用 `ISIG` 后，终端控制字符可向前台组发送信号。后台读入使用 SIGTTIN，启用 `TOSTOP` 后后台写入使用 SIGTTOU。内置 Shell 启动时沿用它的字符输入模式，终端硬件速率保持 115200。 [termios 接口](https://man7.org/linux/man-pages/man3/termios.3.html)
- 内核支持 4 对独立的 Unix98 PTY。原生和静态 musl 程序可使用 `/dev/ptmx`、`/dev/pts/N`、`posix_openpt`、`grantpt`、`unlockpt`、`ptsname_r` 和终端 `ioctl`。PTY 控制会话可通过 `/dev/tty` 打开控制终端。窗口尺寸变化会向前台作业发送 SIGWINCH，主端关闭时会向前台组发送 SIGHUP 和 SIGCONT。 [Linux PTY](https://man7.org/linux/man-pages/man7/pty.7.html)
- 每进程最多打开 1024 个描述符，与 `FD_SETSIZE` 一致。[描述符表](process/descriptor-table.h) 内嵌前 16 个槽位，其余按需分配 4 KiB 页。位图查找最低可用编号，某页最后一个槽位关闭后归还该页。表满返回 `EMFILE`，无法分配内存时返回 `ENOMEM`。
- 描述符提供 `dup`、`dup2`、`FD_CLOEXEC`，以及 `fcntl` 的描述符操作和 `F_GETFL`、`F_SETFL`。访问模式和 `O_NONBLOCK`、`O_APPEND` 由同一个打开文件描述共享，`FD_CLOEXEC` 保持每个描述符独立。匿名 `pipe`／`pipe2` 支持阻塞、非阻塞、最后写端关闭后的 EOF、以及 512 字节的原子写入范围。
- [向量 I/O](user/include/sys/uio.h) 提供 `readv` 和 `writev`，原生和 Linux AArch64 ABI 共用内核路径，最多 16 个向量。管道以所有向量的合计长度判断 512 字节原子写限制，一次提交和唤醒。UDP 读取只消费一个数据报，规范模式终端读取保留行边界。
- `poll`、`ppoll`、`select` 和 `pselect` 可等待串口、伪终端、文件、管道、套接字、eventfd、timerfd、epoll、kqueue 及 io_uring。`poll` 和 `ppoll` 每次最多检查 1024 个条目，内核分批读取，避免将整个数组放在内核栈上。`select` 可检查 `FD_SETSIZE` 范围内的集合，遇到无效描述符返回 `EBADF`。`ppoll` 和 `pselect` 在等待时原子地安装临时信号掩码，正常返回或从信号处理程序返回时恢复原掩码。有限超时在收到无关事件后保留原期限。 [POSIX pselect](https://man7.org/linux/man-pages/man3/pselect.3p.html)
- `clock_gettime` 和 `clock_getres` 提供单调时钟及秒精度的 PL031 实时时钟。`nanosleep` 和 `clock_nanosleep` 支持相对休眠，后者也支持单调绝对期限。线程超时和网络重传共用一个一次性物理定时器，调度时间片使用独立的虚拟定时器。
- 虚拟内存支持匿名私有、匿名共享及文件私有 `mmap`，并支持 `munmap`。匿名 `MAP_SHARED` 在 fork 后保持共享。私有匿名映射显式指定 `MAP_NORESERVE` 时，未写入的页共用只读零页，首次写入时分配。原生 `mprotect` 拒绝同时可写、可执行的权限。文件映射支持页对齐偏移，关闭描述符后仍有效。最后一个有效文件页的尾部清零，访问完全超出 EOF 的页触发 `SIGBUS`。
- 文件提供 `open`、`read`、`write`、`pread`、`pwrite`、`truncate`、`ftruncate`、`lseek`、`close`、`mkdir`、`rmdir`、`unlink`、`stat`、`fstat`、`fsync`、`fdatasync`、`opendir`、`readdir` 和 `closedir`。`symlink`、`symlinkat`、`readlink`、`readlinkat`、`lstat` 和 `O_NOFOLLOW` 支持符号链接。每个进程有自己的工作目录，子进程继承它，`execve` 保留它。支持 `chdir`、`fchdir`、`getcwd`、`openat`、`mkdirat`、`fstatat`、`unlinkat`、`rename` 和 `renameat`。工作目录及目录描述符以 inode 为基准，重命名父目录后仍可使用。文件权限位用于记录元数据。定位 I/O 和截断不移动打开文件描述中的共享偏移，延长后的区间读作零。
- Socket 提供 IPv4 的 `socket`、`bind`、`getsockname`、`getsockopt` 和 `close`。UDP 支持 `sendto`、`recvfrom`、`recv` 和 `read`。TCP 还支持 `connect`、`listen`、`accept`、`send`、`recv`、`read`、`write`、`getpeername` 和 `shutdown`，并支持 `setsockopt(SO_REUSEADDR)`。创建时接受 `SOCK_NONBLOCK`、`SOCK_CLOEXEC`，收发接受 `MSG_DONTWAIT`。TCP 非阻塞连接使用 `poll` 等待，再读 `SO_ERROR` 获取并清除待处理错误。 [Linux connect](https://man7.org/linux/man-pages/man2/connect.2.html) · [共享文件状态标志](https://man7.org/linux/man-pages/man2/F_SETFL.2const.html)

MicroPython 已通过端到端运行验证。完整 POSIX.1-2024 和运行 CPython 仍是验收目标。符合性还包括标准 C 接口、Shell 与实用程序，当前用例覆盖已实现的运行路径。 [POSIX.1-2024](https://standards.ieee.org/ieee/1003.1/7700/)

[原生动态加载器](user/dynamic-loader.cc) 支持 `dlopen`、`dlsym`、`dlclose` 和 `dlerror`，可加载带 SysV 符号哈希表、无外部依赖的 AArch64 ELF64 共享库。使用 `RTLD_NOW` 在加载时完成重定位。依赖库查找、动态 TLS、构造和析构函数以及 CPython 仍需移植。

网络支持原生 IPv6 UDP 回环和独立的 IPv6 端口空间。外部 IPv6、IPv6 TCP、IP 分片重组和 TCP SACK 仍待实现。其他待补项包括完整的 devpts 目录枚举、完整的线程取消和标准符合性测试。

## 静态 musl 用户程序

AArch64 支持在原生程序旁运行显式标记为 Linux ABI 的静态 ELF。`pack-system.py --linux-elf NAME PATH` 在系统卷中保存这个标记。Linux 程序使用 Linux 的入口栈、辅助向量和系统调用编号。内核可装载默认 LLD 地址及旧的 `0xc0000000` 地址，无需重定位。每个低地址程序使用一个从 2 MiB 边界开始的 2 MiB 地址窗口，窗口起点至少为 `0x00200000`，且严格低于 GIC 区域 `0x08000000`。其中前 512 KiB 用于 ELF 段。匿名映射超出低地址窗口时可以使用扩展映射区。原生 MiniOS ELF 的基址及入口 ABI 保持原样。 [musl 静态 TLS 初始化](https://github.com/ifduyue/musl/blob/v1.2.5/src/env/__init_tls.c)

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
```

`host NAME [SERVER [PORT]]` 查询 IPv4 A 记录，识别压缩名称和 CNAME，UDP 响应截断时以 TCP 重试。它使用 VirtIO RNG 生成 DNS 事务号。QEMU 测试可通过 `NETWORK_CIDR`、`NETWORK_GATEWAY`、`NETWORK_DNS` 和 `NETWORK_LEASE` 更改子网、网关、DNS 和初始租约。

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

## 运行诊断和关机

内核提示符 `mini>` 下，`stats` 输出内核帧、描述符的当前使用量、峰值和失败计数。AArch64 还显示工作核运行统计。`poweroff` 和 `reboot` 在 AArch64 先同步文件系统，成功后请求固件关机或复位，写盘失败会保留当前会话。

## 验收范围

产物位于 `components/minios/build/`。AArch64 默认使用 `arm64/minios.elf` 和单独的 `arm64/system.img`。各用户 ELF 可在 `arm64/user/` 检查。`size-check` 按内核、系统镜像和原始数据盘的逻辑字节数执行 **10,000,000 字节**上限。

八个目标共用启动、IRQ 休眠唤醒、串口输入和页池回收测试。AArch64 额外验证单核线程抢占、进程隔离、描述符、用户态 Shell 和磁盘快照恢复，并用 2 核 GICv2 和 4 核 GICv3 测试同一进程的 pthread 并行共享内存握手，并在 129 核 GICv3 配置上确认每个逻辑核都实际执行了用户代码。Shell 测试通过串口控制字符验证整条管道的停止和恢复、前台 SIGINT、后台作业和等待结果。AArch64 验收还会在同一个内核上加载含独立 C17 程序的替换镜像，验证跨页读写、虚拟地址和进程槽重用、私有文件映射、SIGBUS 和损坏镜像拒载。同一份 PTY 用例分别使用原生和静态 musl 运行库，验证会话隔离、规范模式、窗口信号和挂断。另一个独立 C17 测试程序会校验抢占和主动让出 CPU 后的浮点寄存器与向量寄存器、休眠、管道事件、串口唤醒、TCP 非阻塞连接及连接被拒后的 `SO_ERROR`。`--network` 通过本地 UDP 与 TCP 端口验证 VirtIO 网卡，包含 TCP 主动连接、被动监听、多段传输、半关闭和重新监听。它还验证非默认子网上的 DHCP、DNS 压缩 CNAME 和 TCP 回退，并使用可控计时器检查续租、重绑定和到期。可控链路测试验证 TCP 序列号回绕、乱序和重叠、零窗口重开、连续两处丢包恢复、超时退避，以及重传数据不参与往返时间采样。可控链路与计时器用例使用宿主机 C++20 编译器，可用 `HOST_CXX` 覆盖。`--desktop` 使用 QMP 验证实际画面、键鼠输入、ANSI 全屏定位和图形作业控制，再重启验证便笺及终端输出。串口模式按 Ctrl+C 退出 QEMU，图形模式也可关闭 QEMU 窗口。


## AArch64 原生用户态内存

[stdlib.h](user/include/stdlib.h) 提供 `malloc`、`calloc`、`realloc`、`free`、`aligned_alloc` 和 `posix_memalign`。编译时从 MiniOS 根路径包含 `user/include/stdlib.h`，链接 `make ARCH=arm64 user-sdk` 生成的 `libminios-posix.a`。Linux ABI 静态程序继续使用自己链接的 libc。

[分配器](user/heap.cc) 参考 [mimalloc 的分片空闲链表](https://github.com/microsoft/mimalloc)。每个线程懒分配 12 个尺寸类，覆盖 16 至 1024 字节，每类至多缓存一个 4 KiB 页。常规分配按 16 字节对齐。同线程回收使用本地链表，跨线程回收通过按页原子链表批量归还。线程退出或调用 `MiniOSCollectHeap()` 会放弃缓存，仍在使用的块保留到最后一次释放。已轮换出去的页直到最后一个块释放才归还系统。大块和超出尺寸类的对齐请求独立映射。七个前台 ELF 目标尚无这套用户态映射接口。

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
- `io_uring_setup` 和 `io_uring_enter` 对应原生接口及 Linux AArch64 系统调用 425、426。每个环使用三个 4 KiB 共享映射，提交队列最多 64 项，完成队列为其两倍。支持 `NOP`、`READ`、`WRITE`、`FSYNC`、`POLL_ADD`、`POLL_REMOVE`。文件、管道和计数器按对象能力立即传输，暂时无法完成时返回 `-EAGAIN`。异步等待目前限于轮询请求。尚无注册缓冲区、SQPOLL、链接请求和独立设备工作队列。布局参考 [io_uring_setup(2)](https://man7.org/linux/man-pages/man2/io_uring_setup.2.html) 和 [io_uring_enter(2)](https://man7.org/linux/man-pages/man2/io_uring_enter.2.html)。
- `splice` 和 `tee` 目前只支持两条管道之间的操作。向空管道移动完整缓冲区时可交换物理页，部分移动和复制仍需拷贝。

AArch64 使用[按页分配的对象池](kernel/object-pool.h)管理 epoll 和 kqueue 实例及订阅、io_uring 请求、事件计数器、定时器、文件句柄、管道、伪终端从端句柄、UDP 套接字和接收包。CPU 0 串行管理对象，最后一个对象释放时归还整页。每条管道使用一页作为环形缓冲区，每个 UDP 套接字最多缓存四个数据报，收到包时才分配存储。TCP 仍使用 24 个流槽位，伪终端仍有 4 对设备。

[描述符压力测试](../../benchmark/minios/descriptor-capacity.c)覆盖 1024 个描述符、稀疏高位编号的复制与继承、混合事件源、UDP 端口冲突、文件删除后读取和管道关闭。8 MiB 启动时还会耗尽可用页，验证继承中途失败的回滚，并对比测试前后的可分配页数。

- [epoll](user/include/sys/epoll.h) 提供 `epoll_create`、`epoll_create1`、`epoll_ctl`、`epoll_wait`、`epoll_pwait`、`epoll_pwait2`。订阅使用 fd 和打开文件描述的组合键，最后一个别名关闭时解除订阅。支持水平和边缘触发、单次触发与 MOD 重装、独占唤醒、嵌套检测、临时信号掩码、超时和就绪列表轮转。常规文件返回 `EPERM`。设备只报告自己支持的事件。
- [eventfd](user/include/sys/eventfd.h) 支持 64 位计数、信号量模式、阻塞与非阻塞操作、溢出背压和关闭时清理。读写的计数值按本机字节序表示。
- [timerfd](user/include/sys/timerfd.h) 支持单次、周期、相对和绝对定时，可查询、撤销和读取累计到期次数。支持 `CLOCK_MONOTONIC`、`CLOCK_BOOTTIME` 和 `CLOCK_REALTIME`。实时时钟读取自秒级 PL031。系统没有挂起和修改墙钟的功能，前两个时钟相同，`EPOLLWAKEUP` 和 `TFD_TIMER_CANCEL_ON_SET` 没有相应的电源或调时事件可处理。暂不支持唤醒系统的 ALARM 时钟。
- epoll 和 kqueue 共用 5 层嵌套上限，拒绝跨接口形成环路。每个实例单独维护直接通知、设备和嵌套订阅三组链表，共用一个就绪队列。管道、计数器和定时器直接通知观察者，设备就绪检查只遍历设备订阅。
- 没有 Linux NAPI 子系统。可通过 `EPIOCSPARAMS` 和 `EPIOCGPARAMS` 配置 VirtIO 网络忙轮询，包预算上限为 64，每次轮询最多 50 微秒，设置优先忙轮询时最多 100 微秒。未覆盖 Linux 全部硬件、电源和异常路径。

## 内核性能对照

AArch64 的串口回归会另外打包 [kernel-bench.c](../../benchmark/minios/kernel-bench.c)，在 QEMU 单核、16 MiB RAM 下测试 64 字节分配写入和释放、eventfd 写入与 epoll 等待和读取、4 KiB 匿名页映射、首次读写和释放，8 字节双向量管道写入后读取，以及双线程通过两条管道往返 1 字节。每项先预热 50 次，再测 5 批，每批 1000 次，报告每批平均耗时的中位数，单位为 ns/op。程序创建线程和输出结果不计入耗时。基准只进入测试镜像。

查看[五轮实测记录与未达标项目](../../benchmark/minios/linux-comparison.md)。从仓库根目录运行[双内核对比脚本](../../benchmark/minios/compare-linux.py)。提供支持 PL011 和 initramfs 的未压缩 AArch64 Linux Image、Zig、QEMU 和 MiniOS 构建工具。脚本只编译一次静态 musl ELF，在两套系统中分别执行，输出镜像与 ELF 的 SHA256、版本、各轮原始结果和中位数。默认使用 Cortex-A53、GICv3、TCG 单线程、1 个 vCPU、128 MiB RAM，交替启动五轮。倍率为 Linux 耗时除以 MiniOS 耗时。任一内核项目未达到目标时脚本返回 1。两边的分配器都是 musl，分配耗时不计入内核目标。原生堆的测试结果见 `smoke.py`。

```sh
python3 benchmark/minios/compare-linux.py --linux /path/to/Image --runs 5 --target 10
```

在 Linux 上也可单独编译同一份工作负载。

```sh
cc -std=c17 -O2 -pthread benchmark/minios/kernel-bench.c -o /tmp/minios-kernel-bench
/tmp/minios-kernel-bench
```

比较两个内核时需使用相同 CPU 型号、模拟器加速方式、核数、页大小和可用内存，并分别记录内核配置与工具链。不要把宿主原生计时与 QEMU 来宾计时直接相除。镜像字节数、ELF 的 BSS 段大小和运行时占用分别统计。BSS 变化不能代表整个系统峰值内存变化。
