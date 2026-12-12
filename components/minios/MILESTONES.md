# MiniOS 功能验收清单

这份清单把 [路线图](STATUS.md) 中的电源管理与容器分开统计，共 14 个模块。每项都需要能复测的结果。未注明目标的项目按 AArch64 验收，其他架构的能力对齐单独核算。多用户、配额和 cgroup 控制器不在范围内。

每项等权计数，难度和耗时不同，不能据此推算剩余工期、POSIX 合规度或整个操作系统的完成百分比。基线为本轮开始时的代码。新增范围需单独注明，不能删除未通过项来提高覆盖率。每个模块的剩余技术范围见 STATUS.md。

## P0 跨架构内核
- [x] 八架构启动、串口、IRQ 唤醒和页回收
- [x] 八架构 ELF、描述符和即时 poll
- [ ] 八架构进程隔离、线程抢占和阻塞等待
- [ ] 支持多核的各目标运行相同的调度和并发测试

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
- [ ] 通用挂载及多种持久化后端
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
- [x] 原生 pthread、信号量、文件和进程 API 回归
- [x] 同一静态 musl 程序在 MiniOS 与 Linux 运行
- [ ] 线程取消、跨进程 prlimit 及剩余资源类型（跨进程 prlimit 已验证 NOFILE、AS 和 FSIZE）
- [x] POSIX 一致性套件和公开的接口缺口清单（[自建子集套件与已知缺口](POSIX-GAPS.md)，未做全标准认证）

## P1 网络
- [x] IPv4 UDP 和 TCP 外部收发、重传和窗口
- [x] DHCP、DNS、IPv6 UDP 回环
- [ ] 外部 IPv6 TCP 和 UDP、分片重组
- [ ] 多队列网卡并发压力测试

## P1 驱动
- [x] 生命周期、可延迟探测、一致性 DMA 和失败回滚
- [x] x86 与 x64 PCI 串口热插拔
- [ ] 通用 PCI 枚举、运行时 VirtIO 热插拔和流式 DMA
- [ ] 真实 Linux 与 Android 厂商驱动兼容验证

## P2 动态链接
- [x] 自包含共享对象加载、重定位、符号查找和卸载
- [x] 共享库依赖图与动态 TLS
- [x] 动态解释器启动用户程序（原生 AArch64 PIE）
- [ ] CPython 启动、导入模块、文件和线程测试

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

- [多队列磁盘测试](../../benchmark/minios/block-queues.c)在 8 MiB 下使用两个提交环和一个通知计数器，验证不同队列的完成标记、同步提交交错、取消、内存耗尽及可用页恢复。单核单队列和四核单队列各完成 5162 个设备读取，四核四队列分别完成 1291、1291、1290 和 1290 个。完成处理仍在 CPU 0。

- [环测试](../../benchmark/minios/io-ring.c)和[容量测试](../../benchmark/minios/descriptor-capacity.c)覆盖固定缓冲区、撤销与失败回滚、失效映射、软硬链接、取消、完成队列背压和描述符复用。[磁盘到网卡测试](../../benchmark/minios/file-dma.c)在单核与四核各验证 24 个数据报，涵盖跨扇区、发送队列回绕和未同步拒绝。块设备与网卡共用发送槽，CPU 仍做校验。通用流式 DMA 和设备多队列未覆盖。

- [路径监听和 SCM_RIGHTS](../../benchmark/minios/events.c)在原生单核 8 MiB、双核 16 MiB 以及静态 musl 程序上验证。子进程创建并删除文件名，发送同一文件的两个引用后退出，父进程先窥读再按共享偏移读取。另检查接收截断和关闭未读队列后的管道 EOF。[失败回滚](../../benchmark/minios/descriptor-capacity.c)检查监听积压、错误地址、非法控制头和描述符耗尽。[容器](../../benchmark/minios/container.c)使用两个私有根绑定同名路径并分别接收子进程消息。[重启测试](../../benchmark/minios/fs-capacity.c)核实旧套接字节点无活动监听，删除后可重新绑定。[性能负载](../../benchmark/minios/kernel-bench.c)分别计时路径连接与传递计数器。

- [共享页同步](../../benchmark/minios/kernel-comparison.md#共享页同步专项)保留原组合操作，追加分项计时及 16 页驻留测试。[文件缓存](../../benchmark/minios/descriptor-capacity.c)覆盖跨页、写入文件尾、映射空洞、无效地址和存储区移动。[文件监听](../../benchmark/minios/kqueue.c)验证注册之前的内容不会产生新事件，重复同步不重复通知。[磁盘测试](../../benchmark/minios/fs-capacity.c)在重启后检查八页的中间字节和页尾。本轮属于已有 VFS 项优化。

- [原生动态链接](../../benchmark/minios/dynamic-loader.c)在三个配置各执行四轮。共享对象跨模块引用初始化 TLS，四个并发线程独立写入，主线程核对原值。测试覆盖丢失依赖、自引用、别名释放、错误解释器、动态程序替换及返回码。
- [挂起恢复](../../benchmark/minios/suspend.c)在单核和四核 8 MiB 下各运行六个工作线程，四次写盘及定时唤醒后验证熵源、启动时钟、描述符与线程，重新启动核对文件内容。[总线测试](../../benchmark/minios/driver-bus.cc)覆盖挂起时拒绝变更、中断屏蔽、恢复失败与重试。

- [容器与有名 IPC](../../benchmark/minios/container.c)在 AArch64 单核和四核 8 MiB 下检查两个并发实例的 PID、父子等待、同名文件、路径回退、有名信号量和队列。每种配置强制终止 40 个带阻塞子进程的实例，用管道 EOF 检查回收，重新启动后核对持久卷。范围限于[进程和文件视图](README.md#aarch64-容器)。
- [消息队列](../../benchmark/minios/kernel-bench.c)检查优先级、同优先级顺序、满队列、短缓冲、跨进程传输和删除名称后的生命周期，另计时一次完整收发。

- [七个前台目标的串口测试](../../benchmark/minios/foreground.cc)覆盖计时等待、描述符别名、无效指针、阻塞读取和恢复看门狗。尚无多任务抢占，跨架构组合项保持未完成。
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
