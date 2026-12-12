# MiniOS 原生 POSIX 接口与已知缺口

在 components/minios 目录运行以下命令。需要与内核回归相同的交叉编译器、链接器和 QEMU。

```sh
python3 ../../benchmark/minios/posix-conformance.py
```

[项目自建的子集一致性套件](../../benchmark/minios/posix-conformance.py)编译独立的 C17 程序，在全新 AArch64 单核与四核 8 MiB 系统上分别运行。任一断言失败、程序异常终止或串口超时均令命令失败。两种配置均已通过。这里只记录已执行的行为检查，不提供 POSIX 认证或全标准覆盖率。

| 测试 | 核对内容 |
|---|---|
| [文件与同步](../../benchmark/minios/posix-ready.c) | dup 清除副本的 FD_CLOEXEC，dup2 原位保留标志，重复描述符共享偏移，pread 不移动偏移，unlink 后保持已打开文件，管道 ESPIPE 与 EOF。失败阶段 80 至 84 对应以上检查 |
| [线程与进程](../../benchmark/minios/posix-ready.c) | 互斥、条件变量期限、信号量溢出及超时、分离线程、spawn 文件操作与进程组 |
| [私有映射](../../benchmark/minios/external.c) | 映射写隔离，越过文件尾部的整页访问产生 SIGBUS |
| [运行库](../../benchmark/minios/runtime.c) | 信号屏蔽、备用栈、系统调用中断与重启、定位读写、非阻塞套接字与 poll |
| [终端](../../benchmark/minios/pty-check.c) | PTY 分配、隔离、终端属性、窗口变化和挂断 |

## 已知缺口

以下按 [MiniOS 原生头文件](user/include)统计。静态 musl 自带的库函数不计为原生 API。此表列出已确认的缺项，未列出的接口仍需逐项检查。

| 范围 | 缺失或部分支持 |
|---|---|
| 线程 | pthread_cancel、pthread_setcancelstate、pthread_cleanup_push、pthread_atfork、pthread_rwlock_*、pthread_barrier_* |
| 进程与资源 | execvp、posix_spawnp。跨进程资源限制仅验证 NOFILE、AS 和 FSIZE |
| IPC | shm_open、mq_timedsend、mq_timedreceive、mq_notify。有名 IPC 尚无多用户权限检查 |
| 网络 | getaddrinfo、Unix 域抽象地址与路径数据报、凭据、本地套接字作为 SCM_RIGHTS 附件、网络 sendmsg 和 recvmsg、外部 IPv6 |
| 运行库 | setlocale、完整区域设置及多字节字符处理 |

Unix 域流和有序报文的路径监听、跨进程 SCM_RIGHTS、控制截断、有名信号量、消息队列和多实例回收另由[完整回归](../../benchmark/minios/smoke.py)覆盖。其余七架构还不能运行这套 AArch64 用户态测试。
