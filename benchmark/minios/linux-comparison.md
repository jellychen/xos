# MiniOS 与 Linux 的 AArch64 对比记录

五轮交替启动的中位数显示，四项内核工作负载均未达到 10 倍。线程管道往返的波动较大，单次运行差异不宜外推到物理机或其他负载。

在仓库根目录用 [compare-linux.py](compare-linux.py) 复测。脚本在任一内核项目未达标时返回 1。

```sh
python3 benchmark/minios/compare-linux.py --linux /path/to/Image --runs 5 --target 10
```

## 配置和计时

QEMU 11.1.4，TCG 单线程，virt，Cortex-A53，GICv3，1 个 vCPU，128 MiB RAM，4 KiB 页。Linux 使用 Alpine 6.12.121-0-virt，MiniOS 使用 arm64 目标。Zig 0.17.0 以 `-O2` 编译一份静态 musl 程序。Linux 在 initramfs 中作为 PID 1 运行它，MiniOS 从 Shell 用 exec 启动它。两边的内核配置和启动环境有差异。

每项预热 50 次，连续测量 5 批，每批 1000 次。程序取各批每次操作平均耗时的中位数。下表再按系统取五轮中位数，单位为 ns/op。两边都执行同一套[事件语义测试](events.c)，这部分位于计时区间之外。

| 项目 | Linux | MiniOS | Linux 耗时 / MiniOS 耗时 |
|---|---:|---:|---:|
| musl 分配、触碰并释放 64 字节 | 52 | 52 | 1.00× |
| 4 KiB 匿名映射、首次读写、解除映射 | 30780 | 4334 | 7.10× |
| 管道 writev 和 readv 各 8 字节 | 5792 | 3613 | 1.60× |
| eventfd 写入、epoll 等待、eventfd 读取 | 7479 | 5002 | 1.50× |
| 两个线程经两条管道往返 1 字节 | 19146 | 17257 | 1.11× |

首项测量的是同一个 musl 分配器，排除在内核验收之外。原生 MiniOS 分配器另由 16 MiB 单核串口测试覆盖。

## 各次启动的实测值

| 顺序 | 系统 | musl | 映射 | 向量 I/O | 事件 | 线程往返 |
|---:|---|---:|---:|---:|---:|---:|
| 1 | Linux | 54 | 30780 | 5779 | 7445 | 18646 |
| 2 | MiniOS | 52 | 4334 | 3613 | 4944 | 18338 |
| 3 | MiniOS | 53 | 4400 | 3704 | 5023 | 15522 |
| 4 | Linux | 51 | 30486 | 5862 | 7479 | 19146 |
| 5 | Linux | 51 | 30940 | 5792 | 7457 | 19272 |
| 6 | MiniOS | 52 | 4287 | 3580 | 5004 | 18347 |
| 7 | MiniOS | 52 | 4278 | 3513 | 4898 | 17257 |
| 8 | Linux | 52 | 30910 | 5802 | 7518 | 19748 |
| 9 | Linux | 52 | 30392 | 5738 | 7530 | 19133 |
| 10 | MiniOS | 54 | 4442 | 3722 | 5002 | 16010 |

## 文件标识

- Linux Image SHA256 `1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb`
- 共用 ELF SHA256 `af8d51a4fc09bf4d813fbf4cbb8641be86c7c361052f4bccdf79b515cfb577ae`
