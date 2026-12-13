# AArch64 整机双队列验收

在仓库根目录指定支持两路数据报文件描述符的 QEMU，运行以下命令。

~~~sh
MQ_EMULATOR=/path/to/qemu-system-aarch64 make -C components/minios network-queues-check
~~~

[启动脚本](net-machine.py)在临时目录构建通常的 MiniOS 内核和系统卷。它将两对相互独立的 Unix 数据报套接字分别接入同一台 VirtIO-MMIO 网卡的两组队列。设备使用 mq=on。测试没有直接访问 MiniOS 的页表、队列或网络函数。

[外部对端](net-machine.cc)用两个线程同步发起突发，每路同时在途四个 IPv6 邻居请求。每个源地址的后缀编码轮内的批次、输入队列和槽位。接收端允许两路乱序返回，校验完整的 86 字节通告、目标地址、校验和及序号。重复、超时、回复内容不一致或任一发送队列不足总量的四分之一都会失败。设备发出的独立 IPv4 配置流量不参与计数。

每次启动运行五轮，每轮 4,096 批，每批共八个请求。每个队列在一次启动中处理 81,920 帧，跨越 16 位环索引回绕点。模拟器启动、系统编译和线程创建均在计时之外。计时包括对端线程同步、宿主套接字、设备仿真、协议处理和回复验证。

## 宿主机适配

本次使用 macOS 的 AArch64 主机。现有 QEMU 11.1.4 在第二路 TAP 初始化时触发断言，且未编入 vhost-user。专项在隔离目录从 QEMU v10.2.0 构建测试版本，使用系统 GLib、libfdt 1.8.1、Meson 1.9.1 和 Ninja。源码包 SHA256 为
~~~text
d89a4787d897f2f6d505c68e9eb0cb98e1ee7017d0939317e16bd5ee4810ccdb
~~~

复测时使用独立源码副本。在 net/tap-bsd.c 和 net/tap-stub.c 中，仅将原本固定返回失败的 tap_fd_enable 与 tap_fd_disable 函数体替换为下面的宿主数据报适配。数据报套接字无需内核 TAP 附加操作，已有 TAPState 逻辑根据启用状态注册或撤销事件监听。其他描述符仍返回失败。保留原来的 VirtIO 控制命令、队列调度和包转发逻辑。

~~~c
int type = 0;
socklen_t size = sizeof(type);
return getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &size) == 0 &&
       type == SOCK_DGRAM ? 0 : -1;
~~~

在依赖可见的构建环境中执行以下命令。

~~~sh
./configure --target-list=aarch64-softmmu --disable-docs --disable-werror \
  --without-default-features --enable-tcg --enable-fdt=system
ninja -C build qemu-system-aarch64
~~~

本轮模拟器 SHA256 为
~~~text
47887c806b7b330e64136be4697860000f2eec8986d337c08c7f96ad745f3a62
~~~

## 结果

| CPU 数量 | RAM | 每轮 RX 0 / 1 | 每轮 TX 0 / 1 | 五轮每条回复耗时，纳秒 | 中位数，纳秒 |
|---|---|---|---|---|---|
| 1 | 8 MiB | 16384 / 16384 | 16384 / 16384 | 12065、13632、11276、11211、11268 | 11276 |
| 4 | 8 MiB | 16384 / 16384 | 16384 / 16384 | 11478、11454、11251、11298、11288 | 11298 |

总计 327,680 个请求收到等量匹配回复。该测试验证两个独立收发队列的整机并发和回绕。网络服务仍在调度核串行执行。未测量物理网卡、每核协议处理扩展性、TCP 吞吐上限或与基准系统的性能比。
