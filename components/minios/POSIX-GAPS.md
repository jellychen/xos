# MiniOS 原生 POSIX 接口与已知缺口

## 长期验收目标

八架构完整构建以 POSIX.1-2024 为基准，逐项核对标准必选要求和已声明支持的选项。各架构的配置、测试程序、结果和遗留限制都需要可复测记录。关闭模块的精简构建单独列出能力范围。

| 验收范围 | 完成依据 | 当前证据 |
|---|---|---|
| 头文件、类型和接口 | 各架构的声明、类型、常量、宏与链接行为逐项验证 | 已有名称核对，签名和布局仍需系统检查 |
| 系统接口和运行库 | 正常路径、错误码、边界条件与副作用符合要求 | AArch64 子集测试及八架构共享用例 |
| 进程、线程和信号 | 共享状态、阻塞、中断、取消与回收通过适用用例 | 部分行为已验证，跨架构覆盖不全 |
| Shell 和实用程序 | 语法、选项、输入输出和退出状态通过标准行为用例 | AArch64 已验证部分退出状态与参数展开，尚缺完整标准用例 |

当前不报告整套标准的完成百分比。需要先完成要求分类，逐项关联行为证据，并说明排除项的依据。

## 复测入口

在 components/minios 目录运行以下命令。需要与内核回归相同的交叉编译器、链接器和 QEMU。

```sh
python3 ../../benchmark/minios/posix-conformance.py
```

[项目自建的子集一致性套件](../../benchmark/minios/posix-conformance.py)编译独立的 C17 和 C++20 程序，在全新 AArch64 单核与四核 8 MiB 系统上分别运行。任一断言失败、程序异常终止或串口超时均令命令失败。两种配置均已通过。这里只记录已执行的行为检查，不提供 POSIX 认证或全标准覆盖率。

| 测试 | 核对内容 |
|---|---|
| [文件与同步](../../benchmark/minios/posix-ready.c) | dup 清除副本的 FD_CLOEXEC，dup2 原位保留标志，重复描述符共享偏移，pread 不移动偏移，unlink 后保持已打开文件，管道 ESPIPE 与 EOF。失败阶段 80 至 84 对应以上检查 |
| [网络消息和队列通知](../../benchmark/minios/net-posix.cc) | IPv4 和 IPv6 文本转换、回环 DNS A、AAAA 和 PTR、数字作用域往返、服务和协议查找、输出溢出回滚、CNAME、去重、AI_V4MAPPED 和 AI_ALL、单族失败回退、UDP 向量与截断、TCP 跨窗口整帧读取、套接字超时设置与继承、阻塞读写到期及部分接收、本地流信号中断、向量续读、预读和 EOF 输出字段、复制失败重试、跨进程一次性队列通知与注销 |
| [环境、共享内存与超时](../../benchmark/minios/ipc.cc) | 环境变量复制和借用、fork 后隔离、共享内存跨进程重开、只读保护、名称重建、描述符耗尽回滚、消息定时收发与唤醒、绝对时间休眠 |
| [C++20 程序启动](../../benchmark/minios/launch.cc) | 六种 exec 入口、posix_spawnp、getenv 与 environ、PATH 空段与缺省路径、子进程独立环境、脚本回退、超限拒绝、重定向错误不重复执行 |
| [线程与进程](../../benchmark/minios/posix-ready.c) | 互斥、条件变量期限、信号量溢出及超时、分离线程、spawn 文件操作与进程组 |
| [线程同步和派生](../../benchmark/minios/pthread-group.c) | 读写锁竞争与超时、跨进程屏障和读写锁、一次初始化取消重试、线程键耗尽与复用、析构重入、fork 回调顺序和失败恢复、_Fork 跳过回调 |
| [私有映射](../../benchmark/minios/external.c) | 映射写隔离，越过文件尾部的整页访问产生 SIGBUS |
| [运行库](../../benchmark/minios/runtime.c) | 信号屏蔽、备用栈、系统调用中断与重启、定位读写、非阻塞套接字与 poll |
| [终端](../../benchmark/minios/pty-check.c) | PTY 分配、隔离、终端属性、窗口变化和挂断 |

[取消与资源测试](../../benchmark/minios/cancel.c)由完整回归额外执行。原生线程支持延迟取消、异步取消、显式检查、禁用与恢复、后进先出清理和 join 返回 PTHREAD_CANCELED。覆盖阻塞管道、信号量和条件变量等待，条件变量取消时先重新持锁。没有验证全部标准取消点和异步取消安全性。资源限制的具体适用范围见[接口表](README.md#aarch64-资源限制)。

[五类资源专项](../../benchmark/minios/ipc.cc)验证了 CORE、RSS、MEMLOCK、LOCKS、NICE 的拒绝路径、回收与跨进程设置，覆盖内存锁和注册缓冲区共用额度、文件区间冲突与异常退出。

## Shell 退出状态

对照 [POSIX Shell 特殊参数](https://pubs.opengroup.org/onlinepubs/9799919799/utilities/V3_chap02.html#tag_19_05_02) 和 [exit](https://pubs.opengroup.org/onlinepubs/9799919799/utilities/V3_chap02.html#exit)。[AArch64 测试](../../benchmark/minios/smoke.py)在交互式 Shell、脚本和 sh -c 验证初始状态、显式十进制退出码与无参数退出。$? 和 ${?} 展开上次管道的状态，双引号保留展开，单引号及转义美元符号保留原文。空行、注释行不改变状态。交互式测试中命令不存在返回 127，目标不可执行返回 126，打开重定向文件失败返回 1。超出 0 至 255 的操作数采用项目诊断策略，不作为标准要求计分。

在仓库根目录执行 python3 benchmark/minios/posix-conformance.py 可复测[单核和四核结果](../../benchmark/minios/kernel-comparison.md#shell-退出状态)。未覆盖 trap、复合命令、通用参数展开、带重定向或管道的 exit 内建命令及全部非交互错误路径。其余七架构尚无等效 Shell。

## 标准索引核对

下载 [The Open Group Issue 8 系统接口索引](https://pubs.opengroup.org/onlinepubs/9799919799/idx/functions.html)后，在本目录执行以下命令。第一条检查已承诺的共享接口，并列出各目标未匹配的名字。第二条额外要求八架构导出集合一致且索引名称全部匹配，目前预期失败。

```sh
python3 ../../benchmark/minios/sdk-parity.py --index /path/to/functions.html --list-missing
python3 ../../benchmark/minios/sdk-parity.py --index /path/to/functions.html --require-index --strict
```

本轮索引 SHA256 为 `71601d6bfd38bba9838a5644daf4928892fb627fa481e26762734ac6a2c1963c`。1243 个索引条目中有 1227 个带括号的名称，其余 16 个未纳入静态库函数比较。脚本检查条目数并拒绝未识别的页面。

| 目标 | 匹配的函数式名称 | 静态库未匹配 |
|---|---:|---:|
| AArch64 | 356 | 871 |
| 其余七架构各自 | 271 | 956 |

名称可能属于宏、内联接口、可选组或独立的 C 运行库。匹配不会验证签名、结构布局、错误码、取消点或并发行为。未匹配项也不能直接等同于缺少的必选功能。尚需按标准选项分类，验证各架构的头文件和运行行为，以及 Shell 和实用程序。未完成完整符合性认证。

## 八架构公开接口

在本目录执行 `make ARCH=x86 user-sdk` 可生成目标对应的 `user/libminios-posix.a`。运行 `python3 ../../benchmark/minios/sdk-parity.py --list-missing` 逐目标构建静态库并列出缺项。加 `--strict` 时，只要八个库导出集合存在差异就返回失败。

[检查脚本](../../benchmark/minios/sdk-parity.py)统计用户头文件中出现的函数名与静态库外部 T、W 符号的交集，排除 MiniOS 前缀和双下划线开头的内部名字。AArch64 匹配 388 个，ARMv6、ARMv7、ARMv7 Thumb、x86、x64、MIPS、MIPSel 各匹配 276 个，各缺 112 个。计数包含扩展，无法判断签名、宏、内联函数和错误语义是否符合标准。

### 七架构共同缺少的导出名

运行 `python3 ../../benchmark/minios/sdk-parity.py --group-missing --strict` 可复测。当前严格核对返回 1。七个前台目标缺少相同的 112 个名字，分布在 20 个公开头文件。按声明所在文件列出，多个头文件同时声明的名字只计一次。这里包括系统扩展，未包含八个目标都缺少的标准接口。

| 头文件 | 数量 | 相对 AArch64 缺少的名字 |
|---|---:|---|
| sys/socket.h | 19 | accept, accept4, bind, connect, getpeername, getsockname, getsockopt, listen, minios_sendfileto, recv, recvfrom, recvmsg, send, sendmsg, sendto, setsockopt, shutdown, socket, socketpair |
| signal.h | 19 | kill, pthread_kill, pthread_sigmask, raise, sigaction, sigaddset, sigaltstack, sigdelset, sigemptyset, sigfillset, sigismember, signal, sigpending, sigprocmask, sigqueue, sigsuspend, sigtimedwait, sigwait, sigwaitinfo |
| unistd.h | 17 | close_range, getentropy, getpgid, getpgrp, getsid, isatty, minios_container_fork, minios_suspend, pause, readlink, readlinkat, setpgid, setsid, symlink, symlinkat, tcgetpgrp, tcsetpgrp |
| mqueue.h | 10 | mq_close, mq_getattr, mq_notify, mq_open, mq_receive, mq_send, mq_setattr, mq_timedreceive, mq_timedsend, mq_unlink |
| sys/epoll.h | 6 | epoll_create, epoll_create1, epoll_ctl, epoll_pwait, epoll_pwait2, epoll_wait |
| sys/resource.h | 5 | getpriority, getrlimit, prlimit, setpriority, setrlimit |
| stdlib.h | 5 | grantpt, posix_openpt, ptsname, ptsname_r, unlockpt |
| termios.h | 5 | tcdrain, tcflush, tcgetattr, tcgetsid, tcsetattr |
| dlfcn.h | 4 | dlclose, dlerror, dlopen, dlsym |
| sys/eventfd.h | 3 | eventfd, eventfd_read, eventfd_write |
| sys/io_uring.h | 3 | io_uring_enter, io_uring_register, io_uring_setup |
| semaphore.h | 3 | sem_close, sem_open, sem_unlink |
| sys/timerfd.h | 3 | timerfd_create, timerfd_gettime, timerfd_settime |
| sys/event.h | 2 | kevent, kqueue |
| sys/select.h | 2 | pselect, select |
| fcntl.h | 2 | splice, tee |
| sys/ioctl.h | 1 | ioctl |
| sys/mman.h | 1 | madvise |
| poll.h | 1 | ppoll |
| sys/sysctl.h | 1 | sysctlbyname |

### 映射截断与锁页

八架构完整构建均导出 `mlock`、`munlock` 和 `msync`，并已加入[共享接口检查](../../benchmark/minios/sdk-parity.py)。七个前台目标在 sys/mman.h 中相对 AArch64 还缺 madvise。下表按照实际测到的行为记录，标准允许实现选择或没有规定的结果只作为项目回归条件。复测环境和原始数据见[映射测试记录](../../benchmark/minios/kernel-comparison.md#映射截断与锁页)。

| 测试与接口 | 已验证的行为 | 尚未验证或实现 |
|---|---|---|
| [截断与重新映射](../../benchmark/minios/thread-truncate.cc)涉及 [ftruncate](https://pubs.opengroup.org/onlinepubs/9799919799/functions/ftruncate.html)、mmap、shm_open | 零长度对象可先保留地址。截短移除的整页不可读写，重新扩展后读取零。父子进程的共享与私有映射均失效。每轮用 waitpid 核对五次 SIGBUS 和一次 PROT_NONE 引发的 SIGSEGV。覆盖 O_TRUNC、尾页清零、文件位置、失败回滚和两个线程交替读写 | 七个前台目标仅核对默认终止，尚缺用户信号处理器及 siginfo_t。屏障安排访问次序，不能覆盖无同步的并发访问与截断 |
| [锁页和解除](../../benchmark/minios/thread-residency.cc)涉及 [mlock](https://pubs.opengroup.org/onlinepubs/9799919799/functions/mlock.html) 和 [munlock](https://pubs.opengroup.org/onlinepubs/9799919799/functions/munlock.html) | 非对齐范围覆盖首尾页，重复锁页后一次解除生效。保护变更保留锁，fork 不继承锁，解除映射后锁不残留。跨空洞失败不改变已映射部分的锁，整页超出对象的锁定请求返回 EAGAIN | 七个前台目标的映射常驻内存，锁只跟踪进程虚拟页。尚缺 mlockall、munlockall 和跨架构锁页额度一致性验证 |
| [同步与重启](../../benchmark/minios/mapping-writeback.cc)涉及 [msync](https://pubs.opengroup.org/onlinepubs/9799919799/functions/msync.html) | 原生接口校验地址、同步模式、未知标志和映射空洞。MS_INVALIDATE 遇到本进程锁定的目标虚拟页返回 EBUSY。AArch64 单核与四核 8 MiB 测到异步写回共享数据，重启后读回，私有修改未进入磁盘 | 共享视图使用同一缓存页。未验证外部修改后的缓存失效、异步持久化故障和所有信号中断情形。其他七架构未测磁盘写回 |

16 个进程和线程程序在 22 种配置上各运行三次，合计通过 1056/1056 次。另一次并行回归中，截断专项在 MIPSel 八核触发一次看门狗，首轮通过 439/440 次。保留原限时的独立重跑通过 100/100 次，随后八架构重跑通过 440/440 次。超时原因待查。锁页专项通过 440/440 次，仅禁用具名共享和关闭所有可选分组时各通过 44/44 次。

### 跨进程共享内存

完整构建在八个架构上均有匿名共享映射和具名共享内存。ARMv6 验证单核，其余七个目标验证单核、四核、八核，均使用 8 MiB RAM。[匿名映射](../../benchmark/minios/thread-shared.cc)和[具名对象](../../benchmark/minios/thread-named.cc)各运行 440 次。参见[运行记录](../../benchmark/minios/kernel-comparison.md#跨进程共享内存)和 [C17 函数签名](../../benchmark/minios/thread-headers.h)。

| 标准接口 | 已验证的行为 | 仍未覆盖的范围 |
|---|---|---|
| [mmap](https://pubs.opengroup.org/onlinepubs/9799919799/functions/mmap.html)、munmap、mprotect | 共享匿名页经 fork 保持别名，父进程只读不影响子进程写入。部分解除、重新申请、原对象最后引用回收。只读描述符不能建立可写共享映射，权限升级返回 EACCES | 七个前台目标仍用 128 KiB 用户窗口，不支持普通文件映射。已验证截断后整页失效和默认终止，尚缺可捕获的信号处理及全部截断竞争测试 |
| [shm_open](https://pubs.opengroup.org/onlinepubs/9799919799/functions/shm_open.html)、[shm_unlink](https://pubs.opengroup.org/onlinepubs/9799919799/functions/shm_unlink.html) | 新对象长度为零，FD_CLOEXEC、独占创建、名称隔离、跨页读写、按偏移重开、关闭后保留映射、删除名称后重建不串数据。描述符满时创建及截断均不生效，前台物理页耗尽回滚后还能扩展 | 名称采用斜杠开头的单分量，含终止符最多 64 字节。未验证全部并发创建与删除交错、所有截断边界及权限组合 |
| [互斥锁共享属性](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_mutexattr_getpshared.html)、[条件变量共享属性](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_condattr_getpshared.html) | getpshared 和 setpshared 共四个接口。默认私有，设置共享不改变互斥锁类型或条件时钟。无效值返回 EINVAL，原值和 errno 不变。父子进程使用单调时钟通知与广播，超时返回前重新持锁 | 未完成持锁进程异常退出恢复、优先级协议、跨进程取消及所有时钟边界验证 |
| 共享读写锁、屏障与 [sem_init](https://pubs.opengroup.org/onlinepubs/9799919799/functions/sem_init.html) | 写锁与读锁互斥、父子进程屏障、匿名页信号量、同一具名对象在不同虚拟地址的双向信号量唤醒 | 共享内存中的无名信号量与 sem_open 的具名信号量分别验收。后者在七个前台目标仍缺失 |

`io.named_memory` 控制具名对象。关闭后八架构各少 shm_open 和 shm_unlink 两个导出，重新启用恢复原集合。仅关闭具名对象、关闭全部可选分组后，匿名共享用例分别通过 44 次。全裁剪 AArch64 使用临时测试镜像直接加载该程序，未验证 Shell。旧版平铺和分组配置若无此字段，默认开启，仍受 io 分组总开关控制。

### 私有映射与用户堆

完整配置下七个前台目标增加 19 个外部函数，其中 18 个匹配标准索引，clearenv 为扩展。新增名称与完整行为分开核对。参见 [C17 声明](../../benchmark/minios/thread-headers.h)、[八架构原生测试](../../benchmark/minios/thread-heap.cc)和[复测记录](../../benchmark/minios/kernel-comparison.md#私有映射与用户堆)。

| 接口 | 已验证的行为 | 尚有限制 |
|---|---|---|
| mmap、munmap、mprotect | 匿名私有页清零、非整页长度、部分解除、跨空洞回滚、只读及不可访问页、子进程越权读写终止、父进程恢复、内核拷贝失败保留管道数据 | 前台窗口 32 页，每页 4096 字节。代码、数据和带保护页的栈占用其中一部分。映射立即取得物理页，地址提示可忽略。仅接受无权限、只读、读写。缺普通文件映射、按需提交、固定地址及任意可执行权限 |
| malloc、free、calloc、realloc、aligned_alloc、posix_memalign | 溢出、清零、扩容失败保留旧值、跨线程释放、工作线程退出后保留活动对象、对齐、错误码 | 线程缓存和栈竞争同一前台窗口。虚拟连续区耗尽时返回 ENOMEM。未系统验证所有边界尺寸及异步取消 |
| strdup、strndup、setenv、putenv、unsetenv、clearenv | 长度截断、借用和复制、覆盖控制、非法键、派生隔离。七个前台目标另验耗尽时保留原值 | 环境并发修改需应用同步。执行新程序时仍受启动参数总量和单项长度限制 |
| getaddrinfo、freeaddrinfo、getnameinfo、gai_strerror | 本机名、数字地址、IPv4 映射、IPv6 数字作用域、服务、短缓冲区及错误结果 | 七个前台目标仅有本地数据库，无外部 DNS 或套接字收发。未逐项验证所有标志组合 |

### 网络地址与服务数据库

完整构建的八架构共用 [18 个 C 接口的签名检查](../../benchmark/minios/thread-headers.h)和[原生用例](../../benchmark/minios/thread-inet.cc)。四个字节序转换函数由内联改为外部 C 符号，修正大端 MIPS 的地址和服务端口。inet_pton 与 inet_ntop 不依赖 DNS。另有 inet_addr、inet_ntoa 及两组数据库的打开、迭代、结束、按名和按编号查询。七架构各增加 18 个导出，AArch64 增加 12 个，其中四个此前已有内联实现。详见[原始记录](../../benchmark/minios/kernel-comparison.md#网络地址与服务数据库)。

依据 [IPv4 历史格式](https://pubs.opengroup.org/onlinepubs/9799919799/functions/inet_addr.html)和[严格地址转换](https://pubs.opengroup.org/onlinepubs/9799919799/functions/inet_ntop.html)分别测试不同进制、分段宽度、非法格式、短缓冲区、错误码和写入边界。按 [netinet/in.h](https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/netinet_in.h.html)补充 12 个 IPv6 判断宏、两个外部地址常量和 ipv6_mreq 布局。覆盖所有 256 个组播标志与作用域组合。未验证组播入组、离组和完整套接字选项。

[协议](https://pubs.opengroup.org/onlinepubs/9799919799/functions/getprotoent.html)和[服务](https://pubs.opengroup.org/onlinepubs/9799919799/functions/getservent.html)数据库常驻进程内，各有六条记录，无外部文件连接。验证游标重置、重复到尾、未知键、协议别名和并发竞争。inet_ntoa 使用静态结果，不承诺跨线程保留。七个前台架构支持本机与数字地址查询。关闭 networking 组时，以上 18 个函数、4 个地址解析函数和两个地址常量不参与链接。

### 程序替换与派生启动

八架构原生 SDK 均提供[六种 exec 调用](https://pubs.opengroup.org/onlinepubs/9799919799/functions/exec.html)、getenv、environ、[posix_spawn 和 posix_spawnp](https://pubs.opengroup.org/onlinepubs/9799919799/functions/posix_spawn.html)。共用 [PATH 搜索](user/launch.cc)和[派生属性及文件操作](user/spawn-options.cc)。七个前台目标新增 28 个函数名。environ 是变量，不计入函数导出数。

[启动测试](../../benchmark/minios/thread-exec.cc)与[独立接收程序](../../benchmark/minios/exec-receiver.cc)核对 argc、argv、envp、环境查询、零初始化数据、工作线程替换整个进程、调度策略和 waitpid 状态。派生排除 FD_CLOFORK，然后按顺序执行 dup2、close、open，最后关闭仍带 FD_CLOEXEC 的描述符。失败检查包括查找失败、参数超长、打开失败、父进程内存和描述符保留以及 PID 输出未修改。复测命令为 `python3 ../../benchmark/minios/thread-life.py --program exec --repeat 20`。见[逐次记录](../../benchmark/minios/kernel-comparison.md#程序替换与派生启动)。

七个前台目标只装载 /bin 中已登记的静态原生 ELF。启动时参数与环境各限 12 项，每项含终止符最多 96 字节。前台路径缓冲区 64 字节，派生文件操作最多 8 项。仅单线程初始进程可以创建直接子进程，尚不支持嵌套派生、解释器脚本、动态链接、信号及进程组属性生效。未实现的派生属性标志返回不支持。尚未逐一验收全部属性访问器、所有启动失败条件、信号继承和异步信号安全性。Shell 与实用程序范围未扩大。

### 匿名管道

按 [POSIX.1-2024 pipe 和 pipe2](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pipe.html) 核对描述符分配、继承和失败处理。八架构原生 SDK 提供 pipe、pipe2、PIPE_BUF、S_IFIFO 和 S_ISFIFO。两个端点可在创建时同时设置 O_NONBLOCK、O_CLOEXEC 和 O_CLOFORK。AArch64 原生入口也识别 O_CLOFORK，兼容 ABI 单独验收。

[管道回归](../../benchmark/minios/thread-pipe.cc)检查仅余一个描述符时 EMFILE 不消耗槽位或修改输出、取消空管道读取后重新收发、无效标志保留输出、继承位、fork 排除、非阻塞读、不可定位、向量写入空间不足时不拆分、写满后阻塞和恢复、读端竞争、最后一个写端关闭、先读到 EOF 再 waitpid。复测命令为 `python3 ../../benchmark/minios/thread-life.py --program pipe --repeat 20`，见[逐次证据](../../benchmark/minios/kernel-comparison.md#匿名管道)。

前台 sysconf(_SC_OPEN_MAX) 与分配器共用 1024 的当前上限。前台实现按首次写入分配 4096 字节环形页，数据和端点变化会触发等待者重新检查就绪条件。暂未实现前台 SIGPIPE 信号递送，失去读端的非空写返回 EPIPE。大于 PIPE_BUF 的阻塞写可能短写。前台等待受程序看门狗限制，尚缺中断重启、描述符并发替换、所有取消竞争及系统级 ENFILE 的验收。

### 线程调度策略

八架构共用[原生调度接口](user/scheduling.cc)。按 [sched_setscheduler](https://pubs.opengroup.org/onlinepubs/9799919799/functions/sched_setscheduler.html) 的约定，成功返回原策略，失败返回 -1 并设置 errno。[pthread_setschedparam](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_setschedparam.html) 成功返回零，失败直接返回错误码。七个前台目标补齐九个调度接口及扩展 sched_getcpu。

[原生测试](../../benchmark/minios/thread-policy.cc)检查 SCHED_OTHER、SCHED_RR、优先级范围、显式创建和继承、阻塞期间修改、失败回滚及同级轮转。运行 `python3 ../../benchmark/minios/thread-life.py --program policy --repeat 20` 可复测[各架构结果](../../benchmark/minios/kernel-comparison.md#线程调度策略)。

前台线程组按优先级扫描，等优先级轮转。前台标称时间片 1 ms，AArch64 为 10 ms。[时间片查询](https://pubs.opengroup.org/onlinepubs/9799919799/functions/sched_rr_get_interval.html)不保证实际调度延迟。前台目标的调度控制范围限于调用者所在组，尚缺跨进程调度控制、SCHED_FIFO 及全部抢占与唤醒顺序的验证。

### 线程取消与清理

对照 [pthread_cancel](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_cancel.html) 和 [pthread_setcancelstate、pthread_setcanceltype、pthread_testcancel](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_setcancelstate.html)。七个前台架构补齐四个导出，使用同一套调度器状态和不同的用户返回帧。已退出但未被回收的线程保留原返回值，取消请求返回成功。AArch64 同步修正此路径，避免访问已释放的线程局部存储。

运行 `python3 ../../benchmark/minios/thread-life.py --program cancel`。八架构 [C17 声明](../../benchmark/minios/thread-headers.h) 编译通过，[原生程序](../../benchmark/minios/thread-cancel.cc) 在 8 MiB、22 种配置各执行五次通过。[逐次记录](../../benchmark/minios/kernel-comparison.md#线程取消与清理) 保留程序全程用时。每次检查两层清理回调逆序执行、线程键析构随后执行、join 收到 PTHREAD_CANCELED 以及无效设置不改输出和 errno。

| 路径 | 已验证行为 |
|---|---|
| 禁用与恢复 | 禁用时显式检查不退出，恢复后可在检查点退出。禁用时自发的异步请求在恢复时生效 |
| 异步请求 | 不主动调用系统接口的工作线程可响应另一线程发出的请求 |
| 无名信号量 | 等待和定时等待可取消，预先存在的请求不会取走可用令牌。退出后可销毁对象 |
| 条件变量、互斥锁 | 条件等待清理先重新持锁，外层处理器可解锁。普通锁等待不会主动交付延迟取消 |
| 其他等待 | 覆盖 nanosleep、零描述符 poll、join。被取消的 join 不会占用目标线程的回收权 |
| 一次初始化 | 初始化函数在显式取消点退出后，另一线程可重试且仅成功一次 |

尚未逐个验证所有文件操作的取消时序、并发通知与超时竞争、异步取消期间的全部栈状态、信号处理器中的安全性或兼容 ABI 的完整行为。部分请求可能在目标真正阻塞前到达，晚到请求用例也不能保证每轮命中退出后的窗口。额外八核压力测试中 ARMv7 一次超时，单独复测未复现，保留为稳定性缺口。前台不能在线程与子进程并存时测试 waitpid。未将这些情形计为符合。

### 进程派生与线程回调

对照 [fork 与 _Fork](https://pubs.opengroup.org/onlinepubs/9799919799/functions/fork.html) 和 [pthread_atfork](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_atfork.html)。八架构共用回调链。fork 先确定本次注册边界，准备阶段逆序执行，父子完成阶段分别按注册顺序执行。_Fork 直接进入进程复制路径，跳过回调。注册失败直接返回 ENOMEM，保留 errno。派生失败后仍调用父进程处理函数，再恢复派生错误。

通过 `python3 ../../benchmark/minios/thread-life.py --program fork` 核对 [C17 签名](../../benchmark/minios/thread-headers.h) 和 [C++20 行为](../../benchmark/minios/thread-fork.cc)。全配置 8 MiB，八架构 22 种拓扑各五次通过。检查父子身份、等待状态、空回调、回调中追加注册、两个线程竞争发布和绕过回调。七个前台目标另测分配失败后原注册仍有效、保留线程时派生失败及回收后重试。失败处理和注册快照是项目行为测试。详见[原始记录](../../benchmark/minios/kernel-comparison.md#进程派生与线程回调)。

八架构均按需分配注册节点。追加 64 组后验证父子回调计数，七个前台目标强制内存不足时另验 ENOMEM、errno 保留及已发布节点有效。前台只允许初始线程在没有同进程对等线程时创建直接子进程，超出此范围返回 EAGAIN。尚未支持前台多线程进程成功派生或嵌套派生。_Fork 的完整异步信号安全性、全部继承属性和实机并发仍未验证。

### 共享接口行为验证

[共用应用测试](../../benchmark/minios/descriptor-parity.h)覆盖 open、fcntl、close、dup、dup2、read、write、lseek、unlink、poll、fork、waitpid、getpid、sched_yield、_exit、creat、pread、pwrite、fdatasync、getppid、readv、writev、truncate、ftruncate。定位写不受 O_APPEND 影响，定位读写不改变共享游标。fdatasync 复用 fsync。前台初始进程的父 ID 为 0，直接子进程的父 ID 为 1。七个前台目标的 [线程专项](../../benchmark/minios/foreground.cc)还验证 errno 在线程切换与栈回收时的隔离。AArch64 运行原生 POSIX 子集测试，其余目标运行前台 ELF 回归。

[存储应用测试](../../benchmark/minios/media.py)增加 fsync、mkdir、rmdir、mount、umount、umount2，后面三项属于系统扩展。七个前台目标仍限直接子进程和单线程进程派生。文件创建保留权限位，未实行多用户权限检查。fcntl 支持 F_GETFD、F_SETFD、F_GETFL、F_SETFL、F_DUPFD、F_DUPFD_CLOEXEC 和 F_DUPFD_CLOFORK。支持设置 FD_CLOEXEC，尚无进程内替换映像的 exec 入口。FD_CLOFORK、O_CLOFORK 的继承和复用已验证。其他挂载、文件锁、联网和完整线程操作仍需对齐。

[文件长度与向量测试](../../benchmark/minios/descriptor-parity.h)检查通过不同描述符缩短和扩展、扩展区清零、游标不变、未链接文件、只读拒绝、短读和向量长度溢出。[临时卷测试](../../benchmark/minios/tmp-volume.cc)检查 1024 项向量。七个前台目标额外强制向量元数据分配到一半时内存不足，确认回收并重试。调整长度仅适用于支持该操作的可写普通文件，七个前台目标内存文件上限为 4095 字节，外置原始卷尚不支持调整文件长度。

### 时钟与阻塞期限

八个完整构建均可链接 clock_gettime、clock_getres、nanosleep 和 clock_nanosleep。七个前台目标使用[硬件时钟与期限换算](process/foreground-clock.cc)，AArch64 保留原有计时路径。前台程序的绝对等待按单调纳秒记录，提前唤醒会撤销期限。全部线程休眠时，调度器按最近期限启动一次性定时器。板级计数分辨率与实际调度延迟分别核对。

| 规范与检查 | 实测范围 |
|---|---|
| [时钟读数与分辨率](https://pubs.opengroup.org/onlinepubs/9799919799/functions/clock_gettime.html) | 实时与单调读数、规范化纳秒、分辨率、空分辨率指针、非法时钟的 EINVAL。QEMU 实时时钟与宿主偏差小于等于五秒，连续启动检查单调时钟前进 |
| [相对睡眠](https://pubs.opengroup.org/onlinepubs/9799919799/functions/nanosleep.html)和[绝对睡眠](https://pubs.opengroup.org/onlinepubs/9799919799/functions/clock_nanosleep.html) | 相对睡眠和两种时钟的未来绝对期限均未提前返回。已到期的绝对睡眠成功，不更改剩余时间。核对非法纳秒、标志及两种错误报告方式 |
| [互斥锁](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_mutex_clocklock.html)、读写锁、条件变量和信号量 | 单调时钟互斥锁与实时读锁竞争超时，条件变量超时后重新持锁，实时信号量等待超时，其他线程在截止前正常发布令牌和发出条件通知，随后完成回收 |
| 短计数器 | 单核 MIPS 与 MIPSel 在两次程序启动之间空闲 29 秒，跨过一次 CP0 Count 回绕，单调时钟分别前进 29.041908 和 29.029105 秒 |

[复测程序](../../benchmark/minios/thread-clock.cc)与[各配置样本](../../benchmark/minios/kernel-comparison.md#时钟与阻塞期限)未覆盖所有时间边界。前台目标已测相对休眠取消，仍缺信号中断、取消与期限同时到达、实时钟调整和挂起恢复的完整语义。32 位 time_t 受 2038 年范围限制。ARMv6 长时间回绕、时钟漂移、其他硬件型号和所有竞争次序尚未验证。静态库名称匹配不代表时钟选项已经符合标准。

### 无名信号量与公开限值

完整构建中八个目标均可链接 sem_init、sem_destroy、sem_wait、sem_trywait、sem_post、sem_getvalue、sem_timedwait 和 sem_clockwait。进程共享对象须放在共享映射中，验证范围见[跨进程共享内存](#跨进程共享内存)。详见[逐次数据](../../benchmark/minios/kernel-comparison.md#无名信号量与公开限值)。

| 核对依据 | 实测范围 |
|---|---|
| [初始化](https://pubs.opengroup.org/onlinepubs/9799919799/functions/sem_init.html)、[发布](https://pubs.opengroup.org/onlinepubs/9799919799/functions/sem_post.html)及[读值](https://pubs.opengroup.org/onlinepubs/9799919799/functions/sem_getvalue.html) | 超过 SEM_VALUE_MAX 的初值返回 EINVAL，满计数发布返回 EOVERFLOW 并保留原值，销毁后同一地址可重新初始化 |
| [等待](https://pubs.opengroup.org/onlinepubs/9799919799/functions/sem_wait.html)及[限时等待](https://pubs.opengroup.org/onlinepubs/9799919799/functions/sem_clockwait.html) | 无可用令牌时非阻塞等待返回 EAGAIN，非法纳秒及无效时钟返回 EINVAL。实时与单调时钟的负期限返回 ETIMEDOUT，可立即获得令牌时过期仍成功 |
| [并发程序](../../benchmark/minios/thread-sem.cc) | 每轮先发一个令牌并核对成功次数，再发三个。四个工作线程重复八轮，检查负载可见性、返回值、errno、最终计数和回收 |
| [limits.h](https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/limits.h.html)与[头文件检查](../../benchmark/minios/thread-headers.h) | C17 编译核对整数范围、线程与信号量限值、向量容量、原生 sem_t 大小及 13 个函数签名。C++20 运行核对 sysconf(_SC_SEM_VALUE_MAX) 与 SEM_VALUE_MAX 一致 |

七个前台目标仍缺有名信号量。取消已覆盖私有等待和令牌保留。32 位目标会唤醒所有竞争者重新争用令牌，尚未验证优先级唤醒、异步信号处理及全部中断路径。limits.h 仍缺完整的系统与路径相关限值，不能据此声明标准符合性。

### 线程特定数据与系统配置

七个前台目标和 AArch64 共用键分配、删除和析构判定逻辑。对照 [pthread_key_create](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_key_create.html)、[pthread_key_delete](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_key_delete.html) 和 [pthread_getspecific 与 pthread_setspecific](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_getspecific.html)。[原生程序](../../benchmark/minios/thread-keys.cc)在 8 MiB 下验证以下行为，运行方式与[逐次数据](../../benchmark/minios/kernel-comparison.md#线程特定数据与系统配置)一起记录。

| 范围 | 验证内容 |
|---|---|
| 键与值 | 分配并绑定 128 个键，第 129 次创建返回 EAGAIN，输出及 errno 保持不变。全部删除后再次用满。输出未改写是项目额外检查 |
| 并发与复用 | 四个线程并发创建不同键，同一共享键分别绑定不同值。主线程在两次屏障之间删除并重新创建键，四个线程均看不到旧值。新线程再次使用同一存活键时初值为空 |
| 退出 | 先执行清理回调，再运行析构。回调开始时本键为空，每次重绑后执行下一轮，达到四轮停止。另验证正常返回时在析构内删除并重建键，删除本身不执行析构 |
| sysconf | 检查键数、析构轮数、页大小、向量上限、描述符下限、CPU 数量关系及无效查询的 EINVAL。其余标准查询尚未系统核对 |

八架构均按需分配关联节点并在线程退出时回收。七个前台目标另验关联分配失败不改变键值和 errno，回收页后允许重试。键代次耗尽的槽停止复用，未测试代次耗尽、删除与正在执行的析构回调竞争、异步取消及 AArch64 关联分配失败。标准选项与完整类型兼容性仍需逐项核对。

### 八架构线程同步

在仓库根目录执行 `make -C components/minios thread-check`。完整构建的七个前台目标新增 45 个同步接口名称。调度器按进程和用户地址识别私有等待，登记前核对当前值，工作核和主核都跳过已阻塞的线程。AArch64 保留原有的等待路径。两条路径使用同一份用户态实现。

| 规范与用例 | 已核对的行为 |
|---|---|
| [互斥锁](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_mutex_lock.html) | ERRORCHECK 重入返回 EDEADLK，尝试加锁返回 EBUSY，递归锁按深度释放，错误路径保留 errno |
| [条件等待](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_cond_wait.html)和[广播](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_cond_broadcast.html) | 非法纳秒返回 EINVAL，负期限返回 ETIMEDOUT，随后仍能解锁。四个线程在锁内核对谓词，单次通知唤醒主线程，广播释放工作线程 |
| [读写锁](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_rwlock_rdlock.html)和[屏障](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_barrier_wait.html) | 持读锁时尝试写锁失败。四线程六轮校验写入总数，十二次屏障各选出一个串行线程 |
| 一次初始化与清理 | 首次初始化调用 pthread_exit，后续四个调用者只完成一次初始化并观察相同数据，各自退出时执行清理回调 |

[测试程序](../../benchmark/minios/thread-sync.cc)和[逐次数据](../../benchmark/minios/kernel-comparison.md#八架构线程同步)覆盖 22 种配置。前台用例另检查等待值失配、未对齐地址、空地址和无等待者的唤醒。八架构验证读写锁与屏障能设置共享属性，非法值返回 EINVAL 且保留原设置。未验证全部属性组合、取消点、公平性或优先级协议。正值绝对期限的覆盖范围见[时钟与阻塞期限](#时钟与阻塞期限)。32 位屏障最多接受 65535 个参与者，实际并发量还受栈窗口限制。进程内全部线程阻塞且没有定时或输入唤醒来源时，前台程序以 124 结束。以上限制仍保留在兼容性缺口中。

### 线程生命周期与属性

对照 [pthread_create](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_create.html)、[pthread_join](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_join.html)、[pthread_detach](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_detach.html) 和 [pthread_exit](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_exit.html)。七个前台 SDK 新增 pthread_create、pthread_self、pthread_equal、pthread_join、pthread_detach 和 pthread_exit。八目标共用 pthread_attr_init、pthread_attr_destroy，以及 detachstate、inheritsched、schedpolicy、schedparam 四组读写函数。

[生命周期用例](../../benchmark/minios/thread-life.cc)检查回调返回和显式退出、嵌套创建、指针全宽、线程 ID 和 errno 隔离、初始线程先退出、工作线程收集初始线程、反序回收和三种分离方式。七个前台目标另检查栈窗口耗尽返回 EAGAIN、输出未被改写和回收后的可用容量。自连接、连接已分离线程及重复分离属于项目诊断，不能据此推算标准通过率。C17 头文件和 C++20 程序分开验证。[复测脚本](../../benchmark/minios/thread-life.py)和[测试记录](../../benchmark/minios/kernel-comparison.md#线程生命周期与属性)。

[双线程交接复测](../../benchmark/minios/kernel-comparison.md#双线程交接)在 8 MiB 下跑完八架构 22 种配置，每种配置分别执行生命周期、同步、线程键、信号量、时钟程序各五次，共 550 次通过。MIPS 与 MIPSel 八核各另做五次独立启动，每次执行 50 轮生命周期，无超时。复测命令为 `python3 ../../benchmark/minios/thread-life.py --program lifecycle --cores 8 --repeat 50 mips mipsel`。单次启动内的结果共享模拟器状态，不能据此排除其他启动条件下的超时。

前台目标的普通调度和轮转策略见[线程调度策略](#线程调度策略)。取消覆盖见[线程取消与清理](#线程取消与清理)。仍缺可配置栈大小、信号掩码及浮点环境继承的完整验证。可同时运行的线程受用户地址窗口、栈保护页和可用内存限制。单个前台程序还有看门狗时限。AArch64 的完整取消语义也需独立核对。

### 字符分类与整数转换

完整配置的八个 SDK 增加 [ctype.h](user/include/ctype.h) 的 12 个字节分类函数、tolower、toupper 和 [stdlib.h](user/include/stdlib.h) 的 atoi、atol、atoll、strtol、strtoll、strtoul、strtoull。对照标准 [ctype.h](https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/ctype.h.html)、[strtol](https://pubs.opengroup.org/onlinepubs/9799919799/functions/strtol.html) 和 [strtoul](https://pubs.opengroup.org/onlinepubs/9799919799/functions/strtoul.html)。

[八架构原生测试](../../benchmark/minios/string-check.cc)覆盖 EOF 与全部 256 个字节、正负号及空白、自动识别十进制、八进制和十六进制、显式 2 至 36 进制、不同字长的最值、ERANGE 饱和返回及非法基数 EINVAL。没有数字时返回零，结束指针保留输入起点，保留原 errno。负数在无符号结果范围内按模取负。线程并行转换后保留各自的 errno。C17 头文件在八个目标验证，C17 调用另在 AArch64 运行。[计时、独立对照与复测](../../benchmark/minios/kernel-comparison.md#字符分类与整数转换)。

当前仅覆盖 C 区域设置。显式区域参数、宽字符和浮点转换待补充。关闭全部分组仅验证构建，未计入行为验证。

### 字符串与内存接口

对照 [string.h](https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/string.h.html)、[memmem](https://pubs.opengroup.org/onlinepubs/9799919799/functions/memmem.html) 和 [strlcat](https://pubs.opengroup.org/onlinepubs/9799919799/functions/strlcat.html)。默认配置下，八架构公开 string.h 和 strings.h，复用 memcpy 和 memset。新增二进制查找、重叠移动、字符串复制与拼接、比较、分词及消息接口。[原生测试](../../benchmark/minios/string-check.cc)检查返回指针、零长度、截断、边界字节、错误号与缓冲区状态。[并发测试](../../benchmark/minios/rename-parity.h)在让出处理器后继续使用各线程自己的 strtok_r 状态。strtok 共享状态，调用者需要串行化。

仅覆盖 C 区域设置，其他区域设置、显式区域参数、完整错误和信号消息仍待核对。八架构均检查 strdup、strndup 与释放。全部分组关闭时仅验证编译。[原始计时与限制](../../benchmark/minios/kernel-comparison.md#字符串与内存接口)。

### 重命名与替换

默认配置在八个目标上运行 [重命名和覆盖用例](../../benchmark/minios/descriptor-parity.h)。rename 和 renameat 支持相对路径的独立目录描述符以及绝对路径忽略描述符。验证同名成功，EBADF、ENOTDIR、EFAULT、ENOENT 时原有名称不变，覆盖后旧目标链接数为零，原描述符仍能读取旧内容。检查空格和多字节文件名往返。

[并发用例](../../benchmark/minios/rename-parity.h)在七个前台目标使用三个参与线程，在 AArch64 单核与四核使用八个参与线程。一个线程替换目标，所有参与者循环检查目标长度与链接数，结束后核对内容。有限次运行未观察到名称缺失，不能据此排除所有并发交错。

[挂载用例](../../benchmark/minios/tmp-volume.cc)验证普通目录间移动、目录替换、工作目录和打开描述符跟随改名、ENOTEMPTY、EISDIR、EINVAL、EBUSY 和 EXDEV。前台目标在文件页耗尽时额外检查无需新增页面即可改名。关闭全部分组时仅验证构建。七个前台目标尚不支持将目录移入另一子目录、符号链接和外置卷重命名。跨挂载点和只读卷上所有错误优先级尚未核对。[计时与复测](../../benchmark/minios/kernel-comparison.md#重命名与替换)。

### 进程工作目录

默认构建的八个目标均在 [派生测试](../../benchmark/minios/descriptor-parity.h) 中调用 chdir、fchdir、getcwd。运行 `python3 ../../benchmark/minios/smoke.py` 验证精确容量、EINVAL、ERANGE、EFAULT、EBADF、ENOTDIR、ENOENT、错误后保留原目录、关闭来源描述符、继承 /bin 及子进程返回根目录后父目录不变。

[临时卷用例](../../benchmark/minios/tmp-volume.cc)由 `python3 ../../benchmark/minios/media.py` 执行。验证跨页写入、显式目录与当前目录相对查找、普通文件作为中间分量、没有打开描述符时工作目录阻止卸载、切换后解除占用。关闭全部模块时只验证构建。

[前台线程](../../benchmark/minios/foreground.cc)先启动三个读取者，主线程切换至 /bin 后通知它们读取路径。[AArch64 线程](../../benchmark/minios/directory-threads.cc)在单核及四核 8 MiB 运行八个线程，验证子线程切换目录对主线程可见且不干扰已有目录流。已记录[专项数据](../../benchmark/minios/kernel-comparison.md#进程工作目录)。

七个前台架构仍限根目录与一级子目录，路径缓冲区为 64 字节，外置卷不能作为工作目录。尚未验证所有路径长度边界、路径搜索权限、移动祖先目录及符号链接行为。

### 目录流与游标

依据 [opendir 和 fdopendir](https://pubs.opengroup.org/onlinepubs/9799919799/functions/opendir.html) 及 [readdir 和 readdir_r](https://pubs.opengroup.org/onlinepubs/9799919799/functions/readdir.html) 的接口约定检查下列行为。readdir_r 是标准标记为过时的兼容接口。

- 默认配置运行 `python3 ../../benchmark/minios/media.py`。[同一用户程序](../../benchmark/minios/tmp-volume.cc)在八个目标调用 opendir、fdopendir、dirfd、readdir、readdir_r、telldir、seekdir、rewinddir 和 closedir。检查打开时的 FD_CLOEXEC、失败后保留原描述符、EBADF、ENOTDIR、点目录项、文件节点号、EOF 保留 errno、恢复位置和释放所有权。
- [并发检查](../../benchmark/minios/directory-threads.cc)由 C17 程序打开 /bin，在 C++20 端先验证 EFAULT 不消耗条目，再把 8 个线程各读一个记录的节点号及最终游标与串行结果比较。AArch64 单核和四核 8 MiB 通过，七个前台架构通过线程专项以四个读者复用该用例，AArch64 线程专项另覆盖八核。
- 前台程序按需分配目录流，已验证 40 个流同时存活、内存不足返回 ENOMEM、fdopendir 失败保留描述符及回收后复用。外置卷不提供此遍历路径。访问时间更新、完整权限检查、路径解析错误及目录修改期间的可见性仍未全面验证。关闭 tmpfs 后保留根和 /bin 的遍历代码，仅做裁剪构建验证。

### 文件属性与目录描述符

[八架构专项](../../benchmark/minios/kernel-comparison.md#文件属性与目录描述符)覆盖 stat、fstat、lstat、fstatat、openat、mkdirat 和 unlinkat。默认构建在八个目标上以同一套用例验证设备号和节点号一致性、解除链接后继续访问、重建同名文件、相对路径的描述符校验和绝对路径忽略目录描述符。对临时卷还验证了目录引用阻止卸载、跨页写回和非空目录删除错误。

七个前台目标按当前进程工作目录解析 AT_FDCWD。支持根目录、只读 /bin、一级内存目录和 tmpfs 根的目录描述符。创建目录需启用 tmpfs。普通文件记录创建权限，但没有实际的多用户授权、时间戳更新或完整的父目录链接数。尚未移植符号链接，lstat 只验证普通文件和目录。外置卷按绝对路径查询，不提供目录描述符。磁盘块数按逻辑长度折算，未实现稀疏文件的实际块数统计。文件长度不能由本机 off_t 表示时返回 EOVERFLOW。

## 已知缺口

以下按 [MiniOS 原生头文件](user/include)统计。静态 musl 自带的库函数不计为原生 API。此表列出已确认的缺项，未列出的接口仍需逐项检查。

| 范围 | 缺失或部分支持 |
|---|---|
| 线程 | 兼容 ABI 的取消语义、读写锁的实时优先级排序、异步取消时一次初始化的完整性验证 |
| 进程与资源 | 参数和环境各限 12 项，脚本回退仅支持现有 Shell 子集。16 类限制已验证跨进程交换。转储只含寄存器，驻留集按映射计数。尚缺 mlockall、阻塞式 F_SETLKW、非 SEEK_SET 区间和用户或进程组优先级选择器。NPROC 和消息队列按进程计费 |
| IPC | mq_notify 尚缺 SIGEV_THREAD。AArch64 具名共享内存受可写卷容量限制，七个前台目标受内核页池与用户窗口限制。有名 IPC 尚无多用户权限检查 |
| 网络 | IPv6 DNS 服务器传输、跨响应 CNAME 追查、AI_ADDRCONFIG、完整服务和协议数据库、接口名作用域、本地域名配置、Unix 域地址的 getnameinfo、Unix 域抽象地址与路径数据报、凭据、本地套接字作为 SCM_RIGHTS 附件、网络辅助控制消息、套接字接收低水位、通用 IPv6 路由及 IPv6 TCP 回环 |
| 运行库 | 进程环境并发修改需要应用同步。setlocale、完整区域设置及多字节字符处理 |

Unix 域流和有序报文的路径监听、跨进程 SCM_RIGHTS、控制截断、有名信号量、消息队列和多实例回收另由[完整回归](../../benchmark/minios/smoke.py)覆盖。其余七架构还不能运行这套 AArch64 用户态测试。
