# MiniOS 实现状态

以 [QEMU 回归](../../benchmark/minios/smoke.py) 能启动和运行的程序为准。八个目标包括 arm64、armv6、armv7、armv7-thumb、x86、x64、mips、mipsel。下表中未单独列出架构的内核功能限于 AArch64。多用户和资源控制不在本轮范围内。

| 优先级 | 模块 | 已接入 | 剩余范围 |
|---|---|---|---|
| P0 | 跨架构内核 | 八个目标共用页分配接口、稀疏描述符表、驱动框架、定时等待及 ELF 基础设施 | 七个前台目标仍缺多任务执行环境和完整事件等待路径 |
| P0 | 内存 | 页内对象池、fork 写时复制、匿名共享映射、私有匿名延迟分配、用户页权限切换 | 文件共享写回、页回收策略和交换空间 |
| P0 | 调度 | 实时优先级位图、普通任务虚拟运行时间、空闲核队列、本地时钟及身份查询 | 调度队列和修改共享状态的系统调用仍由 CPU 0 管理 |
| P0 | 动态资源 | 文件、管道、UDP、事件队列等按页增长，最后释放时回收空页 | 每进程 1024 个描述符，TCP 24 个流槽，伪终端 4 对 |
| P0 | VFS | 七个前台目标使用内存根和只读系统卷。AArch64 有目录、符号链接、快照提交和恢复 | 持久化后端与前台 VFS 统一、通用页缓存 |
| P1 | IPC | 管道、信号、共享匿名内存、共享 futex、跨进程无名信号量 | 有名信号量、消息队列和 Unix 域套接字 |
| P1 | 异步 I/O | [select、epoll、kqueue 和 io_uring](README.md#aarch64-事件接口)、管道 splice 和 tee | 异步读写工作队列、设备多队列、更多零拷贝路径 |
| P1 | POSIX 和 Linux ABI | 原生 C 运行库、静态 AArch64 musl 程序、原生事件队列 | 完整 POSIX 一致性验证、完整线程取消、更多 Linux 系统调用 |
| P1 | 网络 | IPv4 UDP 和 TCP、DHCP、DNS、IPv6 UDP 回环 | 外部 IPv6、TCP over IPv6、IP 分片重组 |
| P1 | 驱动 | [总线和兼容头](drivers/README.md)、托管清理、单页一致性 DMA、x86 和 x64 PCI 串口热插拔 | 通用 PCI 枚举、运行时 VirtIO 热插拔、流式 DMA、厂商驱动验证 |
| P2 | 动态链接 | 自包含 AArch64 共享库加载、重定位、符号查找和卸载 | 依赖图、动态 TLS、动态解释器和 CPython |
| P2 | 诊断 | 内核 stats、工作核统计、资源峰值和分配失败计数、[Linux 对照测试](../../benchmark/minios/linux-comparison.md) | 内核采样分析、端到端 I/O 延迟分布 |
| P3 | 电源管理 | AArch64 同步文件系统后通过固件关机或重启 | 挂起恢复、设备电源状态 |
| P3 | 容器 | 可独立运行的进程地址空间和描述符表 | 命名空间、独立挂载视图和容器生命周期尚未实现 |

## 复测

从仓库根目录运行以下命令。网络回归会在本机回环接口上启动测试服务。

```sh
python3 benchmark/minios/smoke.py --timeout 35 --uefi --desktop --network
python3 benchmark/minios/compare-linux.py --linux /path/to/Image --runs 5 --target 10
```

第一条命令覆盖各目标的当前功能，其中事件队列测试运行在 AArch64 的单核 8 MiB 和双核 16 MiB 配置。第二条命令复用同一份静态 musl ELF 检查内核性能，任一内核项目未达到目标就返回 1。镜像门槛按文件逻辑字节数计算，不能据此推算运行时内存占用。
