# MiniOS 功能验收清单

这份清单把 [路线图](STATUS.md) 中的电源管理与容器分开统计，共 14 个模块。每项都需要能复测的结果。未注明目标的项目按 AArch64 验收，其他架构的能力对齐单独核算。多用户、配额和 cgroup 控制器不在范围内。

每项等权计数，难度和耗时不同，不能据此推算剩余工期、POSIX 合规度或整个操作系统的完成百分比。基线为本轮开始时的代码。新增范围需单独注明，不能删除未通过项来提高覆盖率。每个模块的剩余技术范围见 STATUS.md。

[C 线程与断言](STATUS.md#c-线程与断言)为九架构各增加 27 个入口和两个头文件，9 组共 80 个模块开关。[复测记录](../../benchmark/minios/c-thread-samples.txt)保留 500 次专项、125 次补充、198 次裁剪及恢复，以及综合回归首轮的 7 次失败。最终单独重跑 49 个程序的 3,675 次检查全部通过。基础头文件仍缺 20 个，完整标准与[三倍性能](../../benchmark/minios/kernel-comparison.md#c-线程与断言)仍未通过。归入已有线程、运行库与回归场景，不增加清单项。

[宽字符流与内存流](STATUS.md#宽字符流与内存流)为九架构各补充 13 个公开入口。运行时新增两个独立开关，该阶段有 9 组共 78 个模块开关。完整构建专项 625 次、裁剪与恢复 252 次、用户程序 3,375 次通过。[样本](../../benchmark/minios/stream-samples.txt)保留缓冲管道回推和双核迁移的失败及复测证据。归入现有接口和调度场景，清单保持 56 项。严格标准检查与[三倍性能](../../benchmark/minios/kernel-comparison.md#宽字符流与内存流)仍未通过。

[语言环境与宽字符](STATUS.md#语言环境与宽字符)为九架构各增加 5 个头文件、122 个入口和 5 个编译开关。完整配置 625 次专项、裁剪及恢复 396 次、全套用户态 3,150 次通过。[原始记录](../../benchmark/minios/locale-samples.txt)保留首次 ARMv7 迁移超时及随后通过的单独复测和九目标整机回归。该阶段有 22 个基础头文件路径未通过。归入既有运行库和接口验收，清单仍为 56 项。标准行为与[性能目标](../../benchmark/minios/kernel-comparison.md#语言环境与宽字符)继续分别跟踪。

[整数和格式化输入](STATUS.md#整数和格式化输入)为九架构各增加一个标准头文件、18 个入口和四个可裁剪开关。完整配置 375 次专项、关闭浮点输入 18 次专项通过。归入既有运行库和接口场景，清单不增项。该阶段完整构建尚有 27 个基础头文件路径未通过，跨架构导出、标准行为与[性能对照](../../benchmark/minios/kernel-comparison.md#整数和格式化输入)分别记录。

[系统标识与命令行](STATUS.md#系统标识与命令行)为九架构各补充三个头文件和 16 个接口，前台目标接入共用 Shell 和 18 个命令。归入原有进程、内存、文件系统与接口场景。既有清单计数不变，标准符合性及三倍性能目标仍分别验收。

[RV64](STATUS.md#risc-v) 加入跨架构回归，启动覆盖增至九架构。1 至 8 核均运行用户程序。默认用户态专项 480 次，补充核数专项 25 次。沿用既有功能清单 56 项，未将移植等同于全平台达标。[性能复测](../../benchmark/minios/kernel-comparison.md#risc-v)中 AArch64 有 61/228 组达到三倍，167 组未达标。RV64 记录独立耗时，三倍目标待同配置对照。

[终端与伪终端](POSIX-GAPS.md#终端与伪终端)在八架构通过 110 次专项，覆盖控制终端、作业控制、行规程和低资源回滚。归入既有终端及 IPC 场景，清单计数不变。AArch64 新增三项[性能负载](../../benchmark/minios/kernel-comparison.md#终端与伪终端)达到三倍 8/9 组。总体 228 组仍有 166 组未达标。完整终端标准行为和其余标准接口继续单列。

[本地套接字](POSIX-GAPS.md#本地套接字)为七个前台目标各补齐 18 个入口。八架构 110 次专项通过，纳入既有 IPC 场景，清单计数不变。七个前台目标仍缺互联网传输。ARMv6 另测 192 KiB 和 200 KiB 下的失败回滚与回收。AArch64 静态程序在 8 MiB 下完成带栈隔离检查的程序替换。[性能对照](../../benchmark/minios/kernel-comparison.md#本地套接字)中 219 组仍有 170 组未达标。

[优先级消息队列](../../benchmark/minios/kernel-comparison.md#优先级消息队列)在七个前台目标补齐十个入口，八架构增强专项通过 110 次。归入已有 IPC 场景，清单计数不变。完整通知、调度顺序、其他标准接口和 Shell 验收仍有缺口。新增属性读写对照，消息队列 12 组均未达到三倍，全部内核负载中还有 164 组未达标。

[符号链接](../../benchmark/minios/kernel-comparison.md#符号链接)补齐七个前台目标的四个接口。八架构增加边界检查后的专项通过 110 次。归入已有 VFS 路径场景，清单计数不变。七个前台目标的持久化、层级及其他接口差距继续单列。新操作在三种核数下达到三倍，独立内核负载合计仍有 161 组未达标。

[格式化输出](../../benchmark/minios/kernel-comparison.md#格式化输出)增加八架构 printf 系列的 12 个入口和 AArch64 命令。增强后的专项通过 110 次。其他目标缺相同的 Shell，长双精度和区域设置仍有缺口。归入既有运行库和 Shell 场景，清单计数不变。独立性能验收仍有 160 组未达标。

[驱动开发与装卸](../../benchmark/minios/kernel-comparison.md#驱动模块与通信)增加同步请求、托管生命周期、头文件路径兼容和 AArch64 只读卷动态模块。60 次计时装卸通过。其余架构的动态装载和外部厂商源码未验收。独立整机性能仍有 160 组未达标。

[文件流、控制台与存储](../../benchmark/minios/kernel-comparison.md#文件流控制台与存储)覆盖八架构 39 个文件流接口、六种磁盘格式、PC USB、AArch64 六条新增命令与 NFSv3。上述变更归入原有驱动、运行库、VFS 和网络场景，清单计数不变。严格接口核对、原生挂载和完整可写卷仍未通过或未验证。

[调度数据与缓存行](../../benchmark/minios/kernel-comparison.md#调度数据与缓存行)补充七个多核目标的布局检查、八架构回归、257 核执行和队列对照。属于现有调度项目，清单计数不变。独立性能验收仍有 161 组未达标。

[文件名匹配和路径展开](../../benchmark/minios/kernel-comparison.md#文件名匹配和路径展开)新增八架构 fnmatch、glob、globfree 和 AArch64 Shell 的路径展开及 noglob 开关。归入原生运行库与 Shell 的既有项目。其余目标的 Shell 和完整实用程序套件仍未验收，清单计数不变。

[具名信号量与自适应内存](../../benchmark/minios/kernel-comparison.md#具名信号量与自适应内存)补充八架构 IPC、ARMv6 小内存回收与 AArch64 高物理地址测试。属于现有项目的补充验证，清单计数不变。尚未验证连续 2 TiB 容量。

[描述符多路复用](../../benchmark/minios/kernel-comparison.md#描述符多路复用)补充八架构集合与数组就绪、信号屏蔽、取消和超时回归。两项专项各通过 440 次，关闭 io.select 和关闭全部可选组两种构建各通过 132 次。归入现有 I/O 范围，清单计数不变。七个前台目标还没有套接字事件。

[异步信号处理](../../benchmark/minios/kernel-comparison.md#异步信号处理)新增八架构处理器、备用栈、临时屏蔽、暂停、读取和等待重启、子进程通知及派生动作验证。四组专项各通过 440 次，全裁剪后各通过 44 次。归入现有进程和 IPC 范围。七个前台目标仍需补齐同步故障递送和控制终端。

[信号与作业控制](../../benchmark/minios/kernel-comparison.md#信号与作业控制)补充八架构信号掩码、待决队列、同步等待、组信号和子进程状态检查。四项专项各通过 440 次，关闭全部可选分组后各通过 44 次。归入现有进程和 IPC 范围，清单计数不变。后续异步处理器验证单独列出。

[映射截断与锁页](../../benchmark/minios/kernel-comparison.md#映射截断与锁页)补充八架构具名对象缩短、扩展、访问故障、锁页与同步检查。AArch64 另测异步写回和重启恢复。沿用原有内存、IPC 和 VFS 条目。MIPSel 八核曾在并行回归中超时一次，单独复跑未重现。七个前台目标仍缺同步故障回调和普通文件映射。

[跨进程共享内存](../../benchmark/minios/kernel-comparison.md#跨进程共享内存)补充八架构匿名共享、具名重开、读写权限、进程共享锁和信号量的复测。两组专项各 440 次，名称移除和内存释放分别验证。沿用既有内存与 IPC 条目，不增加清单分母。七个前台目标仍缺普通文件映射和具名信号量。

[私有映射与用户堆](../../benchmark/minios/kernel-comparison.md#私有映射与用户堆)补充八架构的实际页面权限、动态分配、跨线程释放、派生隔离、环境和本地地址解析。前台派生回调与目录流不再预留 32 项，键值关联按需分配。归入现有内存、线程、网络和 VFS 范围，清单计数保持不变。

[网络地址与服务数据库](../../benchmark/minios/kernel-comparison.md#网络地址与服务数据库)增加八架构字节序、IPv4 与 IPv6 地址转换、数据库并发遍历和模块开关验证。归入现有网络接口范围，未增加清单项，七个前台目标仍缺套接字传输。

[定位读写与父进程测试](../../benchmark/minios/descriptor-parity.h)补充八架构文件偏移、截断与进程关系验证。增量证据见[模块裁剪](../../benchmark/minios/module-check.py)、[远程盘挂载读写](../../benchmark/minios/webdav.py)和[八架构存储测试](../../benchmark/minios/media.py)。存储测试覆盖临时卷和四种外置卷的已有文件操作，未覆盖完整磁盘元数据修改，沿用原有清单计数。

[目录流与游标](../../benchmark/minios/kernel-comparison.md#目录流与游标)增加八架构目录遍历与资源回收验证，AArch64 另验证八线程共享游标。该证据归入已有 VFS 范围，未增加清单项。

[进程工作目录](../../benchmark/minios/kernel-comparison.md#进程工作目录)补充八架构跨进程继承、线程共享和挂载引用回收验证，归入已有进程与 VFS 范围。

[重命名与替换](../../benchmark/minios/kernel-comparison.md#重命名与替换)补充八架构目录及文件替换、并发查询和失败回滚。模块配置增加九个分组总开关，旧配置与六组链接切换验证通过，清单计数不变。

[字符串与内存接口](../../benchmark/minios/kernel-comparison.md#字符串与内存接口)和[八架构打包回归](../../benchmark/minios/bundle-check.py)补充原生运行库及启动证据，沿用既有清单。七个前台目标与 AArch64 的接口仍有差距。

[字符分类与整数转换](../../benchmark/minios/kernel-comparison.md#字符分类与整数转换)补充八架构运行库的 21 个共用接口，归入原有兼容性清单，未增加计数。

[Shell 退出状态](../../benchmark/minios/kernel-comparison.md#shell-退出状态)补充 AArch64 交互、脚本及管道验证。仅计入现有兼容性证据。

[程序替换与派生启动](../../benchmark/minios/kernel-comparison.md#程序替换与派生启动)补充八架构独立 ELF 切换、失败回滚和文件操作顺序测试，沿用既有进程清单。新增三组静态程序派生替换对照。从本轮起独立性能门槛为每项 3 倍。

[匿名管道](../../benchmark/minios/kernel-comparison.md#匿名管道)补充八架构进程继承、阻塞读写、向量原子性和关闭通知测试。沿用既有 IPC 与描述符清单。

[线程调度策略](../../benchmark/minios/kernel-comparison.md#线程调度策略)记录八架构显式调度、属性继承、优先级竞争和失败回滚。沿用既有线程清单，新增三组策略切换性能对照。

[线程取消与清理](../../benchmark/minios/kernel-comparison.md#线程取消与清理)记录八架构原生取消、同步对象回收、一次初始化重试和线程键析构测试。清单项数不变，新增三组延迟自取消与清理性能对照。

[进程派生与线程回调](../../benchmark/minios/kernel-comparison.md#进程派生与线程回调)新增七个前台目标的 _Fork 和 pthread_atfork，复测八架构派生及 AArch64 同页并发写。归入已有进程和内存验收，清单项数不变，性能另加三组对照。

[双线程交接](../../benchmark/minios/kernel-comparison.md#双线程交接)补充 MIPS 两种字节序的重复启动与线程回收测试，六个前台多核目标另测八核覆盖。属于已有调度验收范围，不增加清单计数和公开接口。

[时钟与阻塞期限](../../benchmark/minios/kernel-comparison.md#时钟与阻塞期限)补充八架构时钟、睡眠、私有锁和信号量超时验证，另检查 Malta 两种字节序的计数器回绕。清单项数不变，增加三个已到期绝对睡眠的内核对照。

[无名信号量与公开限值](../../benchmark/minios/kernel-comparison.md#无名信号量与公开限值)增加八架构进程私有信号量并发、错误路径及 C17 声明检查。沿用已有信号量往返对照，清单不扩项。

[线程特定数据与系统配置](../../benchmark/minios/kernel-comparison.md#线程特定数据与系统配置)补充八架构键耗尽、并发删除与复用、退出清理顺序和析构重入验证。归入已有线程接口范围，独立记录原生程序时间和内存成本。

[八架构线程同步](../../benchmark/minios/kernel-comparison.md#八架构线程同步)在 8 MiB 下验证进程私有锁、通知与广播、重复屏障、一次初始化失败后重试和退出清理。归入已有线程范围，新增三组独立性能对照。跨进程和超时限制见[兼容性记录](POSIX-GAPS.md#八架构线程同步)。

[线程生命周期与属性](../../benchmark/minios/kernel-comparison.md#线程生命周期与属性)补充八架构共用创建、分离、退出和回收测试，以及共享目录游标验证。前台主动让出不再等待每个工作核返回。原清单计数不变，新增静态对照另计三组。

## P0 跨架构内核
- [x] 八架构启动、串口、IRQ 唤醒和页回收
- [x] 八架构 ELF、描述符和即时 poll，含[同一应用的 15 项接口检查](../../benchmark/minios/descriptor-parity.h)及跨 fork 继承
- [x] 八架构进程隔离、线程抢占和阻塞等待（七个前台目标限直接子进程和原生线程，ARMv7、PC 和 MIPS 的六个目标可运行多核线程）
- [x] 支持多核的各目标运行相同的调度和并发测试（七个多核目标，ARMv6 VersatilePB 单核）

## P0 内存
- [x] 写时复制、共享匿名映射和保护页
- [x] 8 MiB 下每核页缓存耗尽、失败回滚和回收
- [x] 按访问加载文件页及截断失效（共享文件映射，私有映射仍保留创建时快照）
- [x] 内存压力回收与换出换入（AArch64 同进程和跨进程的已标记私有页，以及阻塞进程的普通私有匿名页，使用内存压缩，磁盘交换尚未实现）

## P0 调度
- [x] 优先级抢占、普通任务公平唤醒和本地轮转
- [x] 工作核直接迁移、寄存器隔离及 257 核逐核执行
- [x] 全局普通队列大规模有序插入和删除验证
- [x] 多个空闲核可同时接收迁移且负载均衡通过压力验证

## P0 动态资源
- [x] 稀疏描述符、可调管道及资源耗尽后重用
- [x] 512 个进程与 512 个线程同时存活
- [x] 任务表超出启动时预分配容量后按需增长
- [x] UDP 接收容量可调且支持系统级运行时参数（SO_RCVBUF 和原生 sysctlbyname）

## P0 VFS
- [x] 路径、符号链接、共享文件映射与快照恢复
- [x] 多核并行读取只读卷并校验共享描述符偏移
- [x] 通用挂载及多种持久化后端（AArch64 双槽快照根与文件支持的 MV01 卷，共用同一数据盘）
- [x] 脏页回写与失败重试（AArch64 第二版快照按槽位跟踪脏页）

## P1 IPC
- [x] 管道、信号、本地套接字、共享内存和进程间信号量
- [x] 工作核独立执行私有 futex 比较与入队
- [x] 有名信号量和消息队列
- [x] Unix 域路径监听和描述符传递（流和有序报文监听，SCM_RIGHTS 暂不传递本地套接字本身）

## P1 异步 I/O
- [x] select、epoll、kqueue 与 io_uring 混合事件
- [x] 管道 splice、tee 和异步取消及回绕
- [x] 注册缓冲区、链接请求及跨设备零拷贝（AArch64，已同步的第二版文件卷经 VirtIO 块设备到 IPv4 UDP 网卡）
- [x] 独立设备工作队列和多队列完成通知（AArch64，VirtIO 块设备异步快照读取及跨环 eventfd）

## P1 POSIX 和 Linux ABI

新增[文件属性与目录描述符验收](../../benchmark/minios/kernel-comparison.md#文件属性与目录描述符)和[八架构向量与文件长度验收](../../benchmark/minios/kernel-comparison.md#向量读写与文件长度)。[标准索引严格检查](POSIX-GAPS.md#标准索引核对)仍未通过，原清单仅统计子集测试。

- [x] 原生 pthread、信号量、文件和进程 API 回归
- [x] 同一静态 musl 程序在 MiniOS 与 Linux 运行
- [x] 线程取消、跨进程 prlimit 及剩余资源类型（原生取消、16 类跨进程交换与五类新增执行限制）
- [x] POSIX 一致性套件和公开的接口缺口清单（[自建子集套件与已知缺口](POSIX-GAPS.md)，未做全标准认证）

## P1 网络
- [x] IPv4 UDP 和 TCP 外部收发、重传和窗口
- [x] DHCP、DNS、IPv6 UDP 回环
- [x] 外部 IPv6 TCP 和 UDP、分片重组（固定直连网段，接收侧重组）
- [x] 多队列网卡并发压力测试（AArch64 双队列整机收发和 16 位索引回绕）

## P1 驱动
- [x] 生命周期、可延迟探测、一致性 DMA 和失败回滚
- [x] x86 与 x64 PCI 串口热插拔
- [x] 通用 PCI 枚举、运行时 VirtIO 热插拔和流式 DMA（PC 已配置桥、根总线随机数设备、单页中转）
- [x] 驱动源码兼容层（按用户明确的范围，以自研驱动验证，真实厂商驱动和设备另行验证）

## P2 动态链接
- [x] 自包含共享对象加载、重定位、符号查找和卸载
- [x] 共享库依赖图与动态 TLS
- [x] 动态解释器启动用户程序（原生 AArch64 PIE）
- [x] CPython 启动、导入模块、文件和线程测试（静态 3.11.11，32 MiB）

## P2 诊断
- [x] 资源峰值、分配失败及工作核统计
- [x] Linux 同程序对照及五轮原始数据
- [x] 内核采样分析（CPU 0 通用系统调用分派次数和抽样耗时）
- [x] 端到端 I/O 延迟分布（通用读写、同步及 VirtIO 块请求）

## P3 电源管理
- [x] 关机前同步与固件关机
- [x] 固件重启和持久化恢复
- [x] 系统挂起与恢复（定时 suspend-to-idle）
- [x] 设备电源状态切换（VirtIO 停止 DMA、复位及恢复）

## P3 容器
- [x] 进程命名空间
- [x] 独立挂载视图
- [x] 容器启动、停止与销毁
- [x] 异常终止后的跨容器隔离及回收

## 验证依据

[执行限制专项](../../benchmark/minios/ipc.cc)在单核和四核 8 MiB 验证寄存器转储的 531 与 532 字节边界、驻留集限额、mlock 与 io_uring 共享计费、文件锁拆分失败回滚及 nice 提权拒绝。父进程对阻塞子进程设置五类不同的限制，恢复执行后由子进程检查实际效果。[相同静态程序](../../benchmark/minios/resource-cycle.cc)对照文件锁、调度参数和内存锁。

[双队列整机专项](../../benchmark/minios/net-machine.md)使用独立的宿主数据报适配和未加测试分支的 MiniOS 内核。单核与四核各跑五轮，每轮两个接收队列各输入 16,384 帧，两个发送队列各送回 16,384 帧。合计 327,680 个请求与等量回复，逐帧校验通过。

[套接字超时测试](../../benchmark/minios/net-posix.cc)在 AArch64 单核和四核 8 MiB 下验证接收和发送选项、重复描述符、错误回滚、监听继承、部分接收及空读和写满后的到期行为。[对照记录](../../benchmark/minios/kernel-comparison.md#套接字超时)区分选项处理开销与实际等待时间。该扩展未改变清单项目数。

[流接收专项](../../benchmark/minios/net-posix.cc)在 8 MiB 单核与四核验证 MSG_WAITALL 的分批到达和跨向量续读、6144 字节 TCP 跨窗口接收、半关闭、非阻塞、预读、本地流 SA_RESTART 中断和数据报边界。[相同静态程序](../../benchmark/minios/network-cycle.cc)另测 TCP 与本地流两次写入一次接收。

[反向解析与网络数据库测试](../../benchmark/minios/net-posix.cc)在 AArch64 单核和四核 8 MiB 下验证 getnameinfo、IPv6 数字作用域读回、按名称或编号查找服务与协议。子进程核对 IPv4 反序字节与 IPv6 反序半字节，返回压缩的 CNAME 和 PTR，覆盖错误长度、未知主机、服务暂不可用和数字回退。该项扩展原生接口测试，不增加清单分母。

[低内存回归](../../benchmark/minios/smoke.py)在 AArch64 四核 8 MiB 下重复运行线程和映射负载后的七子进程测试，检查页分配碎片化。分配策略调整后，独立冷启动 20 次均通过该负载。每个新增进程记录仍需连续六页。

[双栈解析](../../benchmark/minios/net-posix.cc)在原生 8 MiB 单核和四核执行。除解析器配置指向回环测试服务外，使用系统库的真实查询、CNAME、地址选择、文本转换和释放路径。VirtIO 网络专项另测 A 和 AAAA 的错误报文过滤与 TCP 回退。

[网络与通知专项](../../benchmark/minios/net-posix.cc)在 AArch64 单核、四核 8 MiB 下验证地址解析、UDP 和 TCP 向量收发、接收失败重试和 mq_notify。另有[相同静态程序对照](../../benchmark/minios/network-cycle.cc)。

[原生 IPC 测试](../../benchmark/minios/ipc.cc)在 8 MiB 单核与四核运行。共享内存验证描述符耗尽、关闭后保留名称、跨进程独立重开、只读映射和 70 轮同名替换与回收。队列覆盖阻塞期限、非阻塞优先、跨进程唤醒，另有[相同静态程序的到期收发对照](../../benchmark/minios/timed-queue.cc)。上述项目扩展既有 IPC 与 POSIX 子集测试，未变更清单分母。

[程序启动测试](../../benchmark/minios/launch.cc)使用 C++20 及原生启动入口，在 AArch64 单核和四核 8 MiB 下检查环境继承、PATH 搜索、六个 exec 入口、脚本和重复目录下的文件动作失败。测试创建一个排他文件后让第二个动作失败，验证不会重新执行第一个动作。该项扩展原生 POSIX 子集，不增加清单计数。

[原生 pthread 测试](../../benchmark/minios/pthread-group.c)在 AArch64 8 MiB 单核和四核验证了六线程屏障与读写锁、跨进程同步、一次初始化重试、线程键析构及 fork 回调。原生 fork 在发布子进程前分离线程本地数据页与活动栈页。[任务容量测试](../../benchmark/minios/task-capacity.c)在 8 MiB 下反复耗尽、回收和再次创建进程。以上扩展既有 POSIX 子集的覆盖范围，未增加清单计数。

本轮唯一调整的验收范围为厂商驱动。按需求澄清，交付源码兼容层，原列出的真实厂商驱动验证留待有授权源码和设备时再做。[原始测量记录](../../benchmark/minios/kernel-comparison.md#多核与系统接口专项)包含以下新增测试。

- [多核公共负载](../../benchmark/minios/smp-work.h)由前台目标和 AArch64 pthread 程序共同调用，检查原子可见性、计算和 CPU 覆盖。六个前台多核目标共通过 360 轮异常和回收。AArch64 单独验证 257 核。
- [取消和限制](../../benchmark/minios/cancel.c)验证线程清理、互斥锁状态、16 类跨进程读写、CPU 软硬限制、实时预算和消息队列释放。五类新增限制的执行覆盖见本轮专项。
- [外部以太网对端](../../benchmark/minios/ipv6_peer.py)验证邻居通告、乱序分片、损坏校验和、重叠片拒绝和 TCP 收发。[双队列测试](../../benchmark/minios/net-queues.cc)验证控制描述符、拒绝与回滚、队满、两个宿主线程并发收发和索引回绕。普通 QEMU 外部网络回归使用单队列，另有双队列专用配置。
- [热插拔](../../benchmark/minios/hotplug.py)核对 QMP 枚举、运行中复插及页回收。[兼容层测试](../../benchmark/minios/driver-platform.cc)验证匹配、延迟探测、中断、DMA 方向与释放。
- [解释器验收](../../benchmark/minios/cpython.py)从独立卷加载真实解释器，单核和四核各启动五次，在线程内导入独立模块写文件，再由主线程读回并验证退出码。

- [PC 多核前台线程](../../benchmark/minios/kernel-comparison.md#pc-多核前台线程)在 x86、x64 覆盖 1 至 8 核，补测 x86 双核基本分页。两个 PC 目标和两个 ARMv7 目标在 2、4、8 核下各运行 20 轮无主动让出的跨核迁移、异常及回收，共 240 轮。

- [ARMv7 多核测试](../../benchmark/minios/foreground.cc)在 A32 和 Thumb-2 各运行 1、2、4、8 核，读取各核的 TPIDRURO，验证全部 CPU 都执行过用户代码、六个工作线程的递推值和共享原子计数。两种目标在每种多核配置各跑 20 轮异常回收，共 120 轮。

- [卷解析器测试](../../benchmark/minios/volume.cc)验证父目录后置、目录环、同名冲突、无效父节点、inode 和内容区耗尽，失败时核对整张 inode 表未变。[挂载测试](../../benchmark/minios/mount.c)在 AArch64 单核和四核 8 MiB 下覆盖双卷、嵌套临时卷、映射占用、跨卷改名、损坏卷、空间不足后重试和重启恢复。

- [多队列磁盘测试](../../benchmark/minios/block-queues.c)在 8 MiB 下使用两个提交环和一个通知计数器，验证不同队列的完成标记、同步提交交错、取消、内存耗尽及可用页恢复。单核单队列和四核单队列各完成 5162 个设备读取，四核四队列分别完成 1291、1291、1290 和 1290 个。完成处理仍在 CPU 0。

- [环测试](../../benchmark/minios/io-ring.c)和[容量测试](../../benchmark/minios/descriptor-capacity.c)覆盖固定缓冲区、撤销与失败回滚、失效映射、软硬链接、取消、完成队列背压和描述符复用。[磁盘到网卡测试](../../benchmark/minios/file-dma.c)在单核与四核各验证 24 个数据报，涵盖跨扇区、发送队列回绕和未同步拒绝。块设备与网卡共用发送槽，CPU 仍做校验。通用流式 DMA 和设备多队列未覆盖。

- [路径监听和 SCM_RIGHTS](../../benchmark/minios/events.c)在原生单核 8 MiB、双核 16 MiB 以及静态 musl 程序上验证。子进程创建并删除文件名，发送同一文件的两个引用后退出，父进程先窥读再按共享偏移读取。另检查接收截断和关闭未读队列后的管道 EOF。[失败回滚](../../benchmark/minios/descriptor-capacity.c)检查监听积压、错误地址、非法控制头和描述符耗尽。[容器](../../benchmark/minios/container.c)使用两个私有根绑定同名路径并分别接收子进程消息。[重启测试](../../benchmark/minios/fs-capacity.c)核实旧套接字节点无活动监听，删除后可重新绑定。[性能负载](../../benchmark/minios/kernel-bench.c)分别计时路径连接与传递计数器。

- [共享页同步](../../benchmark/minios/kernel-comparison.md#共享页同步专项)保留原组合操作，追加分项计时及 16 页驻留测试。[文件缓存](../../benchmark/minios/descriptor-capacity.c)覆盖跨页、写入文件尾、映射空洞、无效地址和存储区移动。[文件监听](../../benchmark/minios/kqueue.c)验证注册之前的内容不会产生新事件，重复同步不重复通知。[磁盘测试](../../benchmark/minios/fs-capacity.c)在重启后检查八页的中间字节和页尾。本轮属于已有 VFS 项优化。

- [原生动态链接](../../benchmark/minios/dynamic-loader.c)在三个配置各执行四轮。共享对象跨模块引用初始化 TLS，四个并发线程独立写入，主线程核对原值。测试覆盖丢失依赖、自引用、别名释放、错误解释器、动态程序替换及返回码。
- [挂起恢复](../../benchmark/minios/suspend.cc)在单核和四核 8 MiB 下各运行六个工作线程，四次写盘及定时唤醒后验证熵源、启动时钟、描述符与线程，重新启动核对文件内容。[总线测试](../../benchmark/minios/driver-bus.cc)覆盖挂起时拒绝变更、中断屏蔽、恢复失败与重试。

- [容器与有名 IPC](../../benchmark/minios/container.c)在 AArch64 单核和四核 8 MiB 下检查两个并发实例的 PID、父子等待、同名文件、路径回退、有名信号量和队列。每种配置强制终止 40 个带阻塞子进程的实例，用管道 EOF 检查回收，重新启动后核对持久卷。范围限于[进程和文件视图](README.md#aarch64-容器)。
- [消息队列](../../benchmark/minios/kernel-bench.c)检查优先级、同优先级顺序、满队列、短缓冲、跨进程传输和删除名称后的生命周期，另计时一次完整收发。

- [七个前台目标的串口测试](../../benchmark/minios/foreground.cc)覆盖计时等待、描述符别名、无效指针、阻塞读取和恢复看门狗。同一程序还验证无主动让出时的抢占、线程栈保护与回收、父子可写页隔离、异常子进程回收、内存耗尽回滚和父子串口等待。AArch64 另运行既有多核与进程回归。
- [写盘故障注入](../../benchmark/minios/writeback.cc)逐个在七个提交步骤上模拟失败，验证有限重试、持续失败后的再提交、跨页偏移、末页、写入中断后恢复前一代以及重新挂载后的全部内容。
- [文件系统负载](../../benchmark/minios/fs-capacity.c)交替更新映射和文件描述符，重启后验证八页。在单核和四核 8 MiB 下检查抽样、阻塞时间、错误、设备计时和清零。使用 [回归脚本](../../benchmark/minios/smoke.py) 复测。
- [共享性能负载](../../benchmark/minios/kernel-bench.c)验证跨进程 prlimit 交换、父子隔离、子进程退出及共享页同步读回，原生另测无效地址回滚。[跨进程限制测试](../../benchmark/minios/descriptor-capacity.c)核对目标进程的映射分配和定位写入受到新上限约束。

- [压缩编码测试](../../benchmark/minios/compressed-page.cc)验证半页容量边界和不可压缩数据。[压力测试](../../benchmark/minios/task-capacity.c)核对可分配页数、无空闲帧时的写时复制和缺页恢复、权限、跨页拷贝、进程隔离及回收。双进程分别在显式标记和自动回收两种模式下提供页面，覆盖第三个进程耗尽内存、逐字节检查新页清零、恢复后数据校验和直接退出回收。
- [UDP 接收测试](../../benchmark/minios/descriptor-capacity.c)验证默认值跨进程生效、上限截断、缩容后顺序、空包计费、失败回滚和物理页耗尽后的恢复。
- [任务表故障注入](../../benchmark/minios/task-table.cc)覆盖目录页与记录分配失败、稳定地址、定时堆位置和跨页回收。
- [任务扩容](../../benchmark/minios/task-capacity.c)和[共享文件缺页](../../benchmark/minios/descriptor-capacity.c)测试包含资源耗尽、回收和跨进程验证。
- [空闲核队列测试](../../benchmark/minios/idle-queue.cc)验证并发领取、提前关闭、环形回绕与未领取名额保留。[八核迁移测试](../../benchmark/minios/smp.c)核对同批多个接收核、寄存器、线程回收与低内存重用。
- [就绪队列测试](../../benchmark/minios/ready-index.cc)验证 4096 个节点的顺序、相同键、删除与回收。
- [完整回归](../../benchmark/minios/smoke.py)覆盖启动、内存、调度、任务容量、VFS、IPC、驱动、网络、动态链接和关机重启。
- [共享负载](../../benchmark/minios/kernel-bench.c)与 [Linux 对照](../../benchmark/minios/kernel-comparison.md)覆盖静态 musl、并发读取和同步。八线程交替屏蔽不同信号并核对旧掩码。[原生回归](../../benchmark/minios/smp.c)另核对工作核计数、不可屏蔽信号、错误参数和解除屏蔽时的两类待决信号投递。
- [进度统计](../../benchmark/minios/progress.py)只统计已审阅的勾选项。每完成一项都要核对证据、更新清单、重新统计和记录增量。
