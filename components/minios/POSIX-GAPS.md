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
| AArch64 | 340 | 887 |
| 其余七架构各自 | 119 | 1108 |

名称可能属于宏、内联接口、可选组或独立的 C 运行库。匹配不会验证签名、结构布局、错误码、取消点或并发行为。未匹配项也不能直接等同于缺少的必选功能。尚需按标准选项分类，验证各架构的头文件和运行行为，以及 Shell 和实用程序。未完成完整符合性认证。

## 八架构公开接口

在本目录执行 `make ARCH=x86 user-sdk` 可生成目标对应的 `user/libminios-posix.a`。运行 `python3 ../../benchmark/minios/sdk-parity.py --list-missing` 逐目标构建静态库并列出缺项。加 `--strict` 时，只要八个库导出集合存在差异就返回失败。

[检查脚本](../../benchmark/minios/sdk-parity.py)统计用户头文件中出现的函数名与静态库外部 T、W 符号的交集，排除 MiniOS 前缀和双下划线开头的内部名字。AArch64 匹配 372 个，ARMv6、ARMv7、ARMv7 Thumb、x86、x64、MIPS、MIPSel 各匹配 122 个，各缺 250 个。计数包含扩展，无法判断签名、宏、内联函数和错误语义是否符合标准。

[共用应用测试](../../benchmark/minios/descriptor-parity.h)覆盖 open、fcntl、close、dup、dup2、read、write、lseek、unlink、poll、fork、waitpid、getpid、sched_yield、_exit、creat、pread、pwrite、fdatasync、getppid、readv、writev、truncate、ftruncate。定位写不受 O_APPEND 影响，定位读写不改变共享游标。fdatasync 复用 fsync。前台初始进程的父 ID 为 0，直接子进程的父 ID 为 1。七个前台目标的 [线程专项](../../benchmark/minios/foreground.cc)还验证 errno 在线程切换与栈回收时的隔离。AArch64 运行原生 POSIX 子集测试，其余目标运行前台 ELF 回归。

[存储应用测试](../../benchmark/minios/media.py)增加 fsync、mkdir、rmdir、mount、umount、umount2，后面三项属于系统扩展。七个前台目标仍限直接子进程和单线程进程派生。文件创建保留权限位，未实行多用户权限检查。fcntl 支持 F_GETFD、F_SETFD、F_GETFL、F_SETFL、F_DUPFD、F_DUPFD_CLOEXEC 和 F_DUPFD_CLOFORK。支持设置 FD_CLOEXEC，尚无进程内替换映像的 exec 入口。FD_CLOFORK、O_CLOFORK 的继承和复用已验证。其他挂载、文件锁、联网和完整线程操作仍需对齐。

[文件长度与向量测试](../../benchmark/minios/descriptor-parity.h)检查通过不同描述符缩短和扩展、扩展区清零、游标不变、未链接文件、只读拒绝、短读和向量长度溢出。[临时卷测试](../../benchmark/minios/tmp-volume.cc)检查 1024 项向量。七个前台目标额外强制向量元数据分配到一半时内存不足，确认回收并重试。调整长度仅适用于支持该操作的可写普通文件，七个前台目标内存文件上限为 4095 字节，外置原始卷尚不支持调整文件长度。

### 线程生命周期与属性

对照 [pthread_create](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_create.html)、[pthread_join](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_join.html)、[pthread_detach](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_detach.html) 和 [pthread_exit](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_exit.html)。七个前台 SDK 新增 pthread_create、pthread_self、pthread_equal、pthread_join、pthread_detach 和 pthread_exit。八目标共用 pthread_attr_init、pthread_attr_destroy，以及 detachstate、inheritsched、schedpolicy、schedparam 四组读写函数。

[生命周期用例](../../benchmark/minios/thread-life.cc)检查回调返回和显式退出、嵌套创建、指针全宽、线程 ID 和 errno 隔离、初始线程先退出、工作线程收集初始线程、反序回收和三种分离方式。七个前台目标另检查栈窗口耗尽返回 EAGAIN、输出未被改写和回收后的可用容量。自连接、连接已分离线程及重复分离属于项目诊断，不能据此推算标准通过率。C17 头文件和 C++20 程序分开验证。[复测脚本](../../benchmark/minios/thread-life.py)和[测试记录](../../benchmark/minios/kernel-comparison.md#线程生命周期与属性)。

前台目标仅支持普通调度。可以保存轮转调度属性，显式请求轮转创建会返回 ENOTSUP。仍缺线程取消及清理处理程序、线程特定数据析构、可配置栈大小、信号掩码及浮点环境继承的完整验证。可同时运行的线程受用户地址窗口、栈保护页和可用内存限制。单个前台程序还有看门狗时限。AArch64 的完整取消语义也需独立核对。

### 字符分类与整数转换

完整配置的八个 SDK 增加 [ctype.h](user/include/ctype.h) 的 12 个字节分类函数、tolower、toupper 和 [stdlib.h](user/include/stdlib.h) 的 atoi、atol、atoll、strtol、strtoll、strtoul、strtoull。对照标准 [ctype.h](https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/ctype.h.html)、[strtol](https://pubs.opengroup.org/onlinepubs/9799919799/functions/strtol.html) 和 [strtoul](https://pubs.opengroup.org/onlinepubs/9799919799/functions/strtoul.html)。

[八架构原生测试](../../benchmark/minios/string-check.cc)覆盖 EOF 与全部 256 个字节、正负号及空白、自动识别十进制、八进制和十六进制、显式 2 至 36 进制、不同字长的最值、ERANGE 饱和返回及非法基数 EINVAL。没有数字时返回零，结束指针保留输入起点，保留原 errno。负数在无符号结果范围内按模取负。线程并行转换后保留各自的 errno。C17 头文件在八个目标验证，C17 调用另在 AArch64 运行。[计时、独立对照与复测](../../benchmark/minios/kernel-comparison.md#字符分类与整数转换)。

当前仅覆盖 C 区域设置。显式区域参数、宽字符和浮点转换待补充。关闭全部分组仅验证构建，未计入行为验证。

### 字符串与内存接口

对照 [string.h](https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/string.h.html)、[memmem](https://pubs.opengroup.org/onlinepubs/9799919799/functions/memmem.html) 和 [strlcat](https://pubs.opengroup.org/onlinepubs/9799919799/functions/strlcat.html)。默认配置下，八架构公开 string.h 和 strings.h，复用 memcpy 和 memset。新增二进制查找、重叠移动、字符串复制与拼接、比较、分词及消息接口。[原生测试](../../benchmark/minios/string-check.cc)检查返回指针、零长度、截断、边界字节、错误号与缓冲区状态。[并发测试](../../benchmark/minios/rename-parity.h)在让出处理器后继续使用各线程自己的 strtok_r 状态。strtok 共享状态，调用者需要串行化。

仅覆盖 C 区域设置，其他区域设置、显式区域参数、完整错误和信号消息仍待核对。仅 AArch64 检查 strdup、strndup 与释放，其余七个目标缺这两个接口。全部分组关闭时仅验证编译。[原始计时与限制](../../benchmark/minios/kernel-comparison.md#字符串与内存接口)。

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
- [并发检查](../../benchmark/minios/directory-threads.cc)由 C17 程序打开 /bin，在 C++20 端先验证 EFAULT 不消耗条目，再把 8 个线程各读一个记录的节点号及最终游标与串行结果比较。AArch64 单核和四核 8 MiB 通过，七个前台架构尚未运行该并发用例。
- 前台程序没有匿名映射，每进程最多同时持有 32 个目录流。已验证 EMFILE 和释放后复用。外置卷不提供此遍历路径。访问时间更新、完整权限检查、路径解析错误及目录修改期间的可见性仍未全面验证。关闭 tmpfs 后保留根和 /bin 的遍历代码，仅做裁剪构建验证。

### 文件属性与目录描述符

[八架构专项](../../benchmark/minios/kernel-comparison.md#文件属性与目录描述符)覆盖 stat、fstat、lstat、fstatat、openat、mkdirat 和 unlinkat。默认构建在八个目标上以同一套用例验证设备号和节点号一致性、解除链接后继续访问、重建同名文件、相对路径的描述符校验和绝对路径忽略目录描述符。对临时卷还验证了目录引用阻止卸载、跨页写回和非空目录删除错误。

七个前台目标按当前进程工作目录解析 AT_FDCWD。支持根目录、只读 /bin、一级内存目录和 tmpfs 根的目录描述符。创建目录需启用 tmpfs。普通文件记录创建权限，但没有实际的多用户授权、时间戳更新或完整的父目录链接数。尚未移植符号链接，lstat 只验证普通文件和目录。外置卷按绝对路径查询，不提供目录描述符。磁盘块数按逻辑长度折算，未实现稀疏文件的实际块数统计。文件长度不能由本机 off_t 表示时返回 EOVERFLOW。

## 已知缺口

以下按 [MiniOS 原生头文件](user/include)统计。静态 musl 自带的库函数不计为原生 API。此表列出已确认的缺项，未列出的接口仍需逐项检查。

| 范围 | 缺失或部分支持 |
|---|---|
| 线程 | 兼容 ABI 的取消语义、读写锁的实时优先级排序、异步取消时一次初始化的完整性验证 |
| 进程与资源 | 参数和环境各限 12 项，脚本回退仅支持现有 Shell 子集。16 类限制已验证跨进程交换。转储只含寄存器，驻留集按映射计数。尚缺 mlockall、阻塞式 F_SETLKW、非 SEEK_SET 区间和用户或进程组优先级选择器。NPROC 和消息队列按进程计费 |
| IPC | mq_notify 尚缺 SIGEV_THREAD。共享内存使用可写卷的容量额度。有名 IPC 尚无多用户权限检查 |
| 网络 | IPv6 DNS 服务器传输、跨响应 CNAME 追查、AI_ADDRCONFIG、完整服务和协议数据库、接口名作用域、本地域名配置、Unix 域地址的 getnameinfo、Unix 域抽象地址与路径数据报、凭据、本地套接字作为 SCM_RIGHTS 附件、网络辅助控制消息、套接字接收低水位、通用 IPv6 路由及 IPv6 TCP 回环 |
| 运行库 | 进程环境并发修改需要应用同步。setlocale、完整区域设置及多字节字符处理 |

Unix 域流和有序报文的路径监听、跨进程 SCM_RIGHTS、控制截断、有名信号量、消息队列和多实例回收另由[完整回归](../../benchmark/minios/smoke.py)覆盖。其余七架构还不能运行这套 AArch64 用户态测试。
