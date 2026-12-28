# MiniOS 与基准内核的 AArch64 对比记录

本轮 AArch64 运行 79 项内核负载，单核、四核和八核合计 237 组。MiniOS 有 218 组耗时较短，86 组达到三倍，151 组未达标。逐项性能要求仍未通过。[中位数、五轮样本和未达标清单](c-thread-kernel-samples.txt)保留了命令、参考镜像与共用程序的哈希。

## 复测

在仓库根目录运行 [performance-check](../../components/minios/Makefile)。[对照脚本](compare-kernels.py)会完成三组测试并列出每组未达到 3 倍的项目。

```sh
make -C components/minios performance-check REFERENCE_IMAGE=/path/to/Image PERF_CPUS="1 4 8"
```

## C 线程与断言

[原生程序](c-thread-samples.txt)在 8 MiB 下覆盖九个目标的 25 种核数组合。下面是 AArch64 的五轮中位数，每轮测 32 次循环，单位为 ns/循环。计时包含结果校验，不含串口报告。线程生命周期取补充资源上限检查后的样本。部分原生测试与其他模拟器或编译任务并行，数值只用于回归观察。

| 程序 | 单次循环 | 单核 | 四核 | 八核 |
|---|---|---:|---:|---:|
| cthread | 启动线程、进入已初始化的一次性控制、收集整数结果 | 133,625 | 207,843 | 241,250 |
| cwait | 创建递归锁和条件变量、获取与重入、超时后释放并销毁 | 35,625 | 39,375 | 36,562 |
| tlocal | 创建线程、访问六个局部变量、让出 CPU、析构与收集 | 206,281 | 311,687 | 420,125 |
| assertion | 创建子进程、在屏蔽和忽略信号后异常终止、检查退出信号和管道 EOF | 812,375 | 799,031 | 1,048,344 |

综合回归首轮 3,668/3,675 次通过。调整信号发送方就绪握手后，最终单独执行 49 个程序、每个程序 25 种配置各三次，3,675 次通过。两次综合回归及中间复测的原始值分别存放在[样本文件](c-thread-samples.txt)中，未将快慢不同的批次合并计算。

[独立内核对照](c-thread-kernel-samples.txt)采用相同静态 ELF，先以 8 MiB 单核预检，再在 128 MiB 下按核数交替测量两个系统各五次。环境为 QEMU TCG、Cortex-A53 和 GICv3。每项取基准耗时中位数除以 MiniOS 耗时中位数。分配器一项单独保留，不计入内核结果。共用 ELF 自带运行库，无法据此推断新增 C 线程、断言或其他架构的性能倍数。

| 核数 | MiniOS 耗时更短 | 达到三倍 | 未达到三倍 | msync-shared-page | semaphore-roundtrip | pageout-read-8 |
|---:|---:|---:|---:|---:|---:|---:|
| 1 | 71/79 | 22/79 | 57 | 2.42 倍 | 1.24 倍 | 0.44 倍 |
| 4 | 71/79 | 25/79 | 54 | 2.43 倍 | 1.13 倍 | 0.33 倍 |
| 8 | 76/79 | 39/79 | 40 | 3.58 倍 | 1.63 倍 | 0.18 倍 |

本轮 `performance-check` 因逐项阈值未满足而返回 2。八核的共享页同步超过三倍，单核和四核仍低于目标。八核回收后重读八页的中位数为 114,812 ns，基准为 20,500 ns。

## 宽字符流与内存流

[原生运行库样本](stream-samples.txt)覆盖 9 个目标的 25 种核数组合，系统内存 8 MiB。表内为 AArch64 五轮中位数，单位为 ns/循环。单次样本包含 32 次带内容核验的循环，不含串口报告。部分测试与其他模拟或编译并行，故记录绝对耗时和原始样本。内核对照使用自带运行库的共用静态 ELF，无法用它测得下列接口的相对速度。

| 循环 | 校验内容 | 单核 | 四核 | 八核 |
|---|---|---:|---:|---:|
| wideio | 打开文件、写行和空字符、定位、回读到 EOF 并关闭 | 195,531 | 163,812 | 183,343 |
| memoryio | 扩到 129 字节、恢复位置、发布短前缀、验证完整结果并释放 | 45,125 | 48,312 | 47,500 |
| widemem | 向前定位、刷新、写入并核对 33 个宽字符和结尾、释放 | 64,656 | 88,187 | 52,906 |
| utfout | 三次带宽度或精度的格式化输出 | 11,000 | 19,750 | 18,468 |
| utfscan | 两次宽字符输入与字节计数 | 5,843 | 5,906 | 10,969 |

完整构建专项通过 625 次，裁剪及恢复通过 252 次。最后两个程序在计时外额外检查内存流格式化。独立宿主存储模型的 65,536 次操作和扩容失败注入均通过。运行时回归覆盖 45 个程序共 3,375 次。

[共用内核负载](stream-kernel-samples.txt)在 AArch64 QEMU TCG、Cortex-A53、GICv3 上执行。先做 8 MiB 单核预检，再用 128 MiB 交替测量，每个系统、每种核数各五轮。按参考耗时中位数除以 MiniOS 中位数计算。排除 `malloc-free-64`。首次八核组在最后一对运行时因宿主临时空间耗尽中断，该组全部排除。单独以 `PERF_CPUS="8"` 从预检重新运行，核对两次的参考镜像和静态 ELF 哈希一致。重跑返回 2，原因是逐项性能未达标。

| 虚拟 CPU | MiniOS 耗时较短 | 至少三倍 | 未达到三倍 | msync-shared-page 倍数 | pageout-read-8 倍数 |
|---:|---:|---:|---:|---:|---:|
| 1 | 69 | 28 | 51 | 2.47 | 0.47 |
| 4 | 68 | 23 | 56 | 5.54 | 0.42 |
| 8 | 67 | 20 | 59 | 2.31 | 0.18 |

八核 `pageout-read-8` 的参考耗时为 17,687 ns/op，MiniOS 为 99,562 ns/op。三种核数下这项均慢于参考内核。其余八架构及实机没有同配置内核对照。

[前台迁移观测](stream-samples.txt)使用宿主单调时钟测量一次完整的串口命令和用户程序。修订后的用例要求在主核、副核、主核依次读到对应核号。MIPSel 双核的 20 轮中有一轮耗时 26,855,034,125 ns，未超过 45 秒功能测试限时。独立复测在两种 MIPS 字节序上各启动四次，每次 25 轮迁移、故障和回收。MIPSel 迁移中位数 6.692 毫秒，最长 22.579 毫秒。MIPS 中位数 6.869 毫秒，最长 81.193 毫秒。异常停顿未复现，仍需定位。该组单列，不纳入 AArch64 比值。

## 语言环境与宽字符

[原生运行库样本](locale-samples.txt)在九个目标的 8 MiB 系统执行。下表为 AArch64 每个程序五个样本的中位数，单位为 ns/循环。每个样本在进程内使用单调时钟测量 32 次循环，包含结果校验，排除串口报告。部分测试与其他编译或模拟并行，宿主调度会影响绝对值。表中的数字不计入三倍内核目标。共同静态 ELF 自带运行库，不能用它衡量本轮原生字符函数的加速比。

| 循环 | 校验内容 | 单核 | 四核 | 八核 |
|---|---|---:|---:|---:|
| locale | 创建、切换、查询、恢复并释放区域对象 | 5,937 | 6,312 | 6,094 |
| codec | UTF-8 和宽字符串往返及单字符转换 | 12,500 | 11,406 | 11,812 |
| wide | 复制、搜索、交错分词及释放 | 26,219 | 40,562 | 29,031 |
| utfout | 三次带宽度或精度的格式化输出 | 9,843 | 11,312 | 10,875 |
| utfscan | 两次宽字符输入及字节计数 | 6,125 | 5,187 | 5,187 |

完整配置专项 625 次、单核裁剪与恢复 396 次、42 个原生程序全套 3,150 次均通过。宿主机以独立枚举检查 1,112,064 个有效 Unicode 标量和 65,536 种双字节前缀。在 ARMv7 双核整机回归中迁移曾返回 124，单独复测和随后的九目标整机回归均通过。该异常保留待查。内核对照的五轮原始数据另见[本轮样本](locale-kernel-samples.txt)。

AArch64 共用程序先在单核 8 MiB 上运行，再用 128 MiB 交替测量。下表以两边各五轮的中位数相除，分子为参考内核耗时。`malloc-free-64` 留在原始样本，单独从内核统计中扣除。八核 `pageout-read-8` 的中位数分别为 18,312 与 83,375 ns/op，比值约 0.22。该项仍是可复现的性能差距。

| 虚拟 CPU | MiniOS 耗时较短 | 至少三倍 | 未达到三倍 |
|---:|---:|---:|---:|
| 1 | 73 | 32 | 47 |
| 4 | 69 | 18 | 61 |
| 8 | 65 | 19 | 60 |
| 合计 | 207 | 69 | 168 |

## 整数和格式化输入

[用户库专项](numbers-samples.txt)与[内核负载](numbers-kernel-samples.txt)分别计时。本轮变更集中于用户库。共同的静态 ELF 自带运行库，替换它的输入转换函数会改变对照程序，因此不把以下三种转换计作内核负载。它们使用各目标自己的 SDK 和调用约定。每个样本为程序内单调时钟统计的 32 次校验循环均值，不计串口报告。下表取 AArch64 五个样本的中位数，单位为 ns/循环。这组专项与其他构建部分重叠，原始记录另列独立综合复测的三轮数据。

| 循环 | 校验内容 | 单核 | 四核 | 八核 |
|---|---|---:|---:|---:|
| [numbers](thread-numbers.cc) | 四次绝对值、四次商余数和四次字符串转换 | 5,531 | 5,969 | 5,875 |
| [scan](thread-scan.cc) | 六次混合赋值、字节计数与三次位置赋值 | 15,562 | 13,468 | 22,844 |
| [floating](thread-floating.cc) | 四组单、双精度与一次 long double 转换 | 13,562 | 31,875 | 30,906 |

独立对照使用 QEMU 11.1.4 TCG、Cortex-A53、GICv3、Zig 0.17.0 以及 6.12.123-0-virt 参考镜像。先在 8 MiB 单核系统验证，再在 128 MiB 下使用相同静态 ELF 交替运行五轮。每项取各自中位数，再计算参考耗时除以 MiniOS 耗时。排除独立堆分配项。

| 核数 | 耗时较短 | 达到三倍 | 未达到 | pageout-read-8 参考 ns/op | MiniOS ns/op | 倍数 |
|---|---:|---:|---:|---:|---:|---:|
| 1 | 70/79 | 24 | 55 | 17,250 | 41,875 | 0.41 |
| 4 | 65/79 | 19 | 60 | 19,500 | 78,468 | 0.25 |
| 8 | 70/79 | 21 | 58 | 18,500 | 78,156 | 0.24 |

与[上一批](identity-kernel-samples.txt)相比，参考镜像和共同 ELF 的 SHA256 相同。以八核 eventfd-epoll 为例，参考耗时从 23,024 降至 7,925 ns/op，MiniOS 从 9,088 降至 6,608 ns/op。两个系统的多核计时均有波动。三倍达标数从 108 降至 64，不能据此将变化归因于新增的用户态函数，也不能推断实机吞吐量。

## 系统标识与命令行

同一份静态 AArch64 ELF 在 QEMU 11.1.4 TCG、Cortex-A53、GICv3 上运行。参考镜像为 Alpine 6.12.123-0-virt，编译器 Zig 0.17.0。[原始记录](identity-kernel-samples.txt)保存参考镜像及共同 ELF 的 SHA256。MiniOS 先以 8 MiB 单核完成全部操作，再按 128 MiB、相同核数交替运行五轮。首项堆分配不计入内核目标。第一次采集因参考系统进程超过 60 秒而中断。完整采集的外部等待上限改为 180 秒，程序内工作量和计时边界不变。

| 核数 | 耗时较短 | 达到三倍 | 未达到 | 系统标识参考 ns/op | MiniOS ns/op | 倍数 |
|---|---:|---:|---:|---:|---:|---:|
| 1 | 70/79 | 24 | 55 | 4406 | 4288 | 1.03 |
| 4 | 76/79 | 42 | 37 | 10022 | 8637 | 1.16 |
| 8 | 76/79 | 42 | 37 | 10428 | 9036 | 1.15 |

`system-identity` 每次执行 uname 和 gethostname，检查系统名、版本、机器类型和节点名一致性。共同程序走 AArch64 静态兼容接口。各架构的原生系统调用、路径函数、端序转换和前台程序启动另有[独立样本](identity-samples.txt)。串口管道计时覆盖参数解析、进程启动、页分配、传输、等待和回收。两类结果不能互换。模拟器调度及主机负载会影响数值，未据此推断实机或其他目标的性能。

前台打包镜像各在一轮 Shell 会话中连续运行 64 次 `echo abc | wc -c`，验证输出、退出及页回收。墙钟中位数按毫秒计，ARMv6 为 3.379，ARMv7 为 3.013，Thumb 为 3.144，x86 为 4.810，x64 为 3.329，MIPS 为 3.147，MIPSel 为 4.426，RV64 为 4.021。此序列没有同架构参考系统对照，三倍目标未验证。

## RISC-V

[原始记录](riscv64-samples.txt)保存九架构回归结果、镜像摘要、RV64 串口测量及 AArch64 的五轮原始数据。RV64 在 QEMU 10.2.0 TCG 的 `virt` 上使用 8 MiB，原生整数 LP64。每次冷启动计时从收到控制台提示符后发送首条 `run hello` 到收到成功状态及下一个提示符，不含模拟器启动时间。原先对缺席工作核最多探测 20 ms。现在使用设备树给出探测上限，另用四核模拟机和三核设备树核对实际执行核数。

| RV64 用例的五轮中位耗时，单位 ns | 单核 | 四核 | 八核 |
|---|---:|---:|---:|
| 首次运行 hello | 2037250 | 2247375 | 2714875 |
| 六个工作线程并校验执行核掩码 | 1054417 | 1096375 | 1403125 |
| 六线程计算和结果校验 | 7013125 | 3529541 | 3544083 |
| 终端每次打开、配置、传输及关闭 | 101625 | 79468 | 26781 |

前三项由宿主计时，包含串口交互。终端一轮 64 次，在用户程序内计时。复测参见[命令及边界](../../components/minios/POSIX-GAPS.md#risc-v)。当前对照套件的静态 ELF 和参考镜像均为 AArch64，无法直接在 RV64 运行。RV64 尚未验证三倍目标，也未测量实机性能。

共用设备树读取器后复测 AArch64。先在 8 MiB 单核验证，再用同一静态 ELF 在 QEMU 10.2.0 TCG、Cortex-A53、128 MiB、GICv3 下交替各测五轮，参考内核版本 6.12.115-0-virt，编译器为 Zig 0.17.0。每种核数 76 个内核负载，不计用户态分配器。单核、四核、八核达到三倍的数量分别为 22、20、19。下表按参考内核耗时、MiniOS 耗时及两者之比列出代表性结果，耗时为 ns/op 中位数。

| AArch64 负载 | 单核 | 四核 | 八核 |
|---|---:|---:|---:|
| pty-window-flow | 31640 / 13906（2.28 倍） | 56828 / 15484（3.67 倍） | 56218 / 15156（3.71 倍） |
| map-touch-unmap | 29084 / 4535（6.41 倍） | 45830 / 4908（9.34 倍） | 70998 / 4864（14.60 倍） |
| fork-exec-wait | 1037500 / 1206000（0.86 倍） | 1400252 / 1689000（0.83 倍） | 1796252 / 2366248（0.76 倍） |

## 终端与伪终端

[原始记录](terminal-samples.txt)包含程序与镜像标识、五轮样本、逐项中位数及全部未达到三倍的项目。单核 8 MiB 功能预检通过后，在 QEMU 10.2.0 TCG、128 MiB、Cortex-A53、GICv3 上，用 Zig 0.17.0 构建的同一静态 ELF 在两套系统间交替执行。参考内核版本 6.12.115-0-virt。单核、四核和八核分别有 23、20、19 项达到三倍，每种配置各有 76 项。不计入用户态分配器。表内依次为参考内核和 MiniOS 的 ns/op 中位数，括号内为前者除以后者。

| 负载 | 单核 | 四核 | 八核 |
|---|---:|---:|---:|
| pty-open-line | 174969 / 24500（7.14 倍） | 236312 / 27125（8.71 倍） | 233937 / 25844（9.05 倍） |
| pty-canonical | 17601 / 4070（4.32 倍） | 44671 / 4492（9.94 倍） | 47882 / 4328（11.06 倍） |
| pty-window-flow | 33015 / 13687（2.41 倍） | 57515 / 15625（3.68 倍） | 59656 / 15125（3.94 倍） |
| process-burst-7 | 3661496 / 1069496（3.42 倍） | 2972000 / 2074504（1.43 倍） | 4087000 / 2889000（1.41 倍） |
| map-touch-unmap | 31304 / 4519（6.93 倍） | 52442 / 4904（10.69 倍） | 72186 / 4827（14.95 倍） |
| fork-exec-wait | 1125500 / 1247752（0.90 倍） | 1148248 / 1760248（0.65 倍） | 1518000 / 2391000（0.63 倍） |

[同一套程序](terminal-cycle.cc)通过路径打开两端，关闭回显并校验规范模式下擦除后的整行。完整生命周期每批 32 次，复用两个端点的规范行交互每批 128 次。窗口与流控每批 64 次，在主端改尺寸，从端核对后暂停并恢复写入，排空后验证主端收到的字节。对照系统在计时前挂载 devpts。新增 9 组中有 8 组达到三倍。单核窗口与流控为 2.41 倍。

原来的固定页池导致单核 8 MiB 预检在七子进程阶段失败。改为按链接布局和设备树边界复用内核尾部后，同一静态 ELF 完成预检。16 MiB 的独立 fork 测试还验证了页表分配回滚后仍可写入最后一页，随后再次写入确实失败，释放保留区后读取得到原字节。该项验证行为，不提供单独速度比。

另用原生 ABI 每轮执行 64 次经内容校验的打开、配置、传输及关闭。八架构 22 种配置各测五轮，各配置中位数分布在 25,578 至 135,140 ns/op。原生数值受模拟器和宿主负载影响，不据此推算实机性能。

## 本地套接字

[原始样本和镜像标识](socket-samples.txt)包含每轮耗时、未达标项和首次失败记录。先在单核 8 MiB 上核对静态程序内容与退出状态，再以同一个静态 ELF、128 MiB、Cortex-A53、GICv3 和 QEMU 10.2.0 TCG 启动两套系统，每种核数交替各测五轮。参考内核为 6.12.115-0-virt，交叉编译器为 Zig 0.17.0。每格依次记录参考和 MiniOS 的中位耗时，单位为 ns/op，括号内为前者除以后者。分配器单独报告。

| 负载 | 单核 | 四核 | 八核 |
|---|---:|---:|---:|
| tcp-accept-flags | 209188 / 54687（3.83 倍） | 227500 / 59938（3.80 倍） | 226687 / 62062（3.65 倍） |
| unix-flags-pair | 53618 / 26408（2.03 倍） | 56572 / 28692（1.97 倍） | 56518 / 28551（1.98 倍） |
| unix-stream | 8188 / 4720（1.73 倍） | 8402 / 5120（1.64 倍） | 8475 / 5069（1.67 倍） |
| unix-dgram | 8367 / 4645（1.80 倍） | 8618 / 5121（1.68 倍） | 8706 / 5020（1.73 倍） |
| unix-seqpacket | 8295 / 4650（1.78 倍） | 8504 / 5086（1.67 倍） | 8520 / 4974（1.71 倍） |
| unix-path-connect | 38468 / 10547（3.65 倍） | 40500 / 11109（3.65 倍） | 42515 / 11187（3.80 倍） |
| unix-pass-right | 19937 / 13422（1.49 倍） | 20375 / 14375（1.42 倍） | 20859 / 14281（1.46 倍） |
| local-waitall | 11878 / 6451（1.84 倍） | 12176 / 6899（1.76 倍） | 12139 / 6852（1.77 倍） |
| socket-timeouts | 9060 / 8152（1.11 倍） | 9170 / 8952（1.02 倍） | 9170 / 8698（1.05 倍） |
| fork-exec-wait | 1104500 / 946000（1.17 倍） | 1191252 / 1372000（0.87 倍） | 1566500 / 2055752（0.76 倍） |

[新增的两个负载](network-cycle.cc)由[统一入口](kernel-bench.c)调度。TCP 在已监听的 IPv4 回环地址上执行连接、accept4、检查状态与继承标志、读取地址族和协议、校验一字节传输及两端关闭。每批 16 次。无名本地流每次创建一对端点，验证原子关闭及非阻塞标志、三个只读选项、空读 EAGAIN、四字节收发、半关闭、EOF 和回收。三种核数下 TCP 均达到目标，本地流均未达到。整套内核负载逐项达到三倍的数量分别为 20、14 和 15，每种核数各 73 项。

首次 8 MiB 预检中，子进程 execve 准备新栈时返回 ENOMEM。兼容程序现在对未触及的栈页采用写时复制。扩展后的 [fork-exec-wait](resource-cycle.cc) 让重载程序在三个栈页的相同页内偏移写入不同字节，检查独立性、参数、环境和退出码。8 MiB 预检通过，128 MiB 对照在四核和八核仍慢于参考系统。此项与旧样本的验证工作量不同。

[八架构专项](thread-sockets.cc)另设 SOCK_CLOFORK、MSG_CMSG_CLOFORK 和真实 fork 检查。原生计时的每个样本包含 64 个带 SOCK_CLOFORK 的本地流创建、选项读取、收发和回收周期。22 种配置的五轮中位数在 13062 到 70547 ns/op 之间。此标志没有同语义的参考样本，跨架构时间也不参与三倍验收。ARMv6 的 192 KiB 和 200 KiB 压力测试另计整段串口命令往返耗时。

```sh
cd components/minios
python3 ../../benchmark/minios/thread-life.py --program sockets --repeat 5
python3 ../../benchmark/minios/thread-life.py --repeat 3
python3 ../../benchmark/minios/adaptive-memory.py
python3 ../../benchmark/minios/posix-conformance.py
python3 ../../benchmark/minios/smoke.py --timeout 45 --smp-scan 257
python3 ../../benchmark/minios/smoke.py --timeout 45 --smp-scan 257 --network arm64
```

## 优先级消息队列

[原始样本、镜像校验和和未达标项](message-samples.txt)记录了完整对照。先在单核 8 MiB 上运行 MiniOS 并核对结果，再用同一静态 ELF 分别启动两套内核。环境为 QEMU 10.2.0 TCG、Cortex-A53、GICv3、128 MiB、参考内核 6.12.115-0-virt 和 Zig 0.17.0。每种核数交替测量五轮。表中时间单位为纳秒，取每轮批次中位数的中位数。倍率为参考耗时除以 MiniOS 耗时。

| 负载 | 核数 | 参考 | MiniOS | 倍率 |
|---|---:|---:|---:|---:|
| mq-priority-pair | 1 | 5480 | 4027 | 1.36 |
| mq-priority-pair | 4 | 5675 | 4608 | 1.23 |
| mq-priority-pair | 8 | 5552 | 4314 | 1.29 |
| mq-flags-cycle | 1 | 5990 | 5222 | 1.15 |
| mq-flags-cycle | 4 | 6054 | 5969 | 1.01 |
| mq-flags-cycle | 8 | 5837 | 5609 | 1.04 |
| mq-deadline-cycle | 1 | 11220 | 7926 | 1.42 |
| mq-deadline-cycle | 4 | 11683 | 9158 | 1.28 |
| mq-deadline-cycle | 8 | 11190 | 8592 | 1.30 |
| mq-signal-pair | 1 | 11944 | 7924 | 1.51 |
| mq-signal-pair | 4 | 12372 | 8862 | 1.40 |
| mq-signal-pair | 8 | 12035 | 8564 | 1.41 |

[收发](kernel-bench.c)核对四字节内容、长度和优先级。[属性与超时](timed-queue.cc)新增每次切换并恢复 O_NONBLOCK，再读取属性的负载，检查原值、容量和占用。另测已过期的绝对期限在立即成功与必须等待时的差异。[通知](network-cycle.cc)核对一次性信号及载荷。四项均未达到三倍。单线程负载无法证明多核吞吐，接近 1 的结果可能受模拟器噪声影响。

| 核数 | 内核负载 | 耗时较短 | 达到三倍 | 未达到三倍 |
|---:|---:|---:|---:|---:|
| 1 | 71 | 64 | 20 | 51 |
| 4 | 71 | 62 | 15 | 56 |
| 8 | 71 | 61 | 14 | 57 |

### 消息队列跨架构回归

- [同一原生程序](thread-messages.cc)在 ARMv6 单核和其余七架构各 1、4、8 核的 8 MiB 配置上运行。ARM32 使用 QEMU 11.1.4。首次通过 110 次，加入描述符耗尽、sysconf 和信号中断后再通过 110 次。每次另计时 64 次完整收发，22 种配置各自五次的中位数在 2921 至 12390 ns 之间。其他架构没有同配置的参考内核对照。
- 首次整机回归中，MIPS 和 MIPSel 内核增大后 PC16 分支超出范围。将异常入口放入已有向量段后，八个目标全部启动通过，包括 AArch64 四核 48 线程和 257 核探测。AArch64 单核和四核 POSIX 子集通过，Shell 仅复测原有行为。
- 首次运行 30 个程序的 22 种配置时，1976/1980 次通过。x64 八核的 paths 依次返回 124、94、94，links 最后一次返回 124。paths 的 94 对应创建和匹配测试路径，links 的 124 同时可能来自映射失败和看门狗，不能仅凭退出值判定原因。两项分别另跑 20 次通过，随后 x64 八核的全部 90 次通过。使用最终代码单独运行 `python3 ../../benchmark/minios/thread-life.py --repeat 3`，22 种配置的 30 个程序全部通过，共 1980 次。首次异常原因待查。
- 关闭和恢复 `io.mqueue` 后八个静态库的十个符号均符合预期。单独关闭时，八架构单核的 mux 用例通过 16 次，加入两项 sysconf 返回值及 errno 检查后又通过 16 次。关闭 select 并保留消息队列时，八架构收发专项通过 16 次。默认、组合裁剪和全裁剪构建通过。九种打包配置均通过校验与启动。最大默认启动镜像 2557960 字节，ARMv6 精简版 112672 字节。192 KiB 和 200 KiB 验证控制台及启动，2 TiB 位置用稀疏地址验证，不代表实机内存容量。

## 符号链接

[逐轮数据和未达标项](symlink-samples.txt)包括静态程序、参考镜像、默认启动包和标准索引的校验和。[共用负载](kernel-bench.c)新增 `symlink-cycle`。每轮执行五批，每批 64 次。每次以 symlinkat 创建相对目标 bin，以 readlinkat 检查三个字节、返回长度和缓冲区哨兵，通过链接打开目录，再关闭和删除链接。两套内核运行同一份静态 ELF。该程序的 SHA256 随负载变化，不能把两轮总分差值归因于某一处实现。

| AArch64 核数 | 参考 ns/次 | MiniOS ns/次 | 参考耗时 ÷ MiniOS 耗时 | 全部内核项耗时较短 | 达到三倍 | 未达标 |
|---:|---:|---:|---:|---:|---:|---:|
| 1 | 38890 | 10547 | 3.69 | 65/70 | 19 | 51 |
| 4 | 42203 | 11671 | 3.62 | 60/70 | 15 | 55 |
| 8 | 42453 | 12046 | 3.52 | 60/70 | 15 | 55 |

首轮单核 8 MiB 仅验证 MiniOS。正式对照为 QEMU 10.2.0 TCG、Cortex-A53、GICv3、128 MiB、参考内核 6.12.115-0-virt 和 Zig 0.17.0。每组五轮交替启动，以各轮批次中位数的中位数计算，内核汇总排除用户态分配器。新增负载是单线程串行操作，不能据此推断并行扩展能力、实际设备表现或整个系统的性能。

### 跨架构验证

- [原生程序](thread-links.cc)在 ARMv6 单核及其余七个目标各 1、4、8 核上运行，每个配置 8 MiB。29 个程序各执行三次，通过 1914 次。之后增加精确遍历次数和 tmpfs 跨卷检查，再执行 22 × 5 次，全部通过。链接专项独立计时的每个样本包含 64 次操作。各配置中位数为 7218 至 52203 ns/次，包含宿主调度和模拟器噪声，未与其他架构的参考内核对比。
- [路径展开](thread-paths.cc)现对八架构验证目录和悬空链接。关闭 symlinks 后八架构单核共通过 16 次路径展开。关闭 tmpfs 后根目录符号链接用例通过 16 次，挂载和一级目录用例按配置排除。八个 SDK 关闭和恢复 symlinks 后均符合预期符号集合。模块测试首次因选项数仍预期 56 失败，加入第 57 项和导出检查后复测通过。
- [完整回归](smoke.py)覆盖八架构、四核 48 线程、257 个执行用户代码的 CPU、AArch64 快照重启和空链接恢复。AArch64 的单核及四核 [POSIX 子集](posix-conformance.py)通过。公开符号严格检查仍返回 1，详见[未验证要求](../../components/minios/POSIX-GAPS.md#符号链接)。
- 九种启动配置的文件清单、校验和与启动验证通过，最大默认镜像为 2536936 字节，ARMv6 小内存启动文件为 108576 字节。192 KiB、200 KiB、独立压力构建及 AArch64 高地址页回收通过。2 TiB 位置为稀疏地址测试。

在仓库根目录执行下列命令。性能对照另按上方步骤执行。标准索引来自 [Issue 8](https://pubs.opengroup.org/onlinepubs/9799919799/idx/functions.html)。

```sh
python3 benchmark/minios/thread-life.py --repeat 3
python3 benchmark/minios/thread-life.py --program links --repeat 5
python3 benchmark/minios/sdk-parity.py --check-symlinks --group-missing --index /path/to/functions.html
python3 benchmark/minios/sdk-parity.py --index /path/to/functions.html --require-index --strict
python3 benchmark/minios/module-check.py
python3 benchmark/minios/posix-conformance.py
python3 benchmark/minios/adaptive-memory.py
python3 benchmark/minios/smoke.py --timeout 45 --smp-scan 257
python3 benchmark/minios/bundle-check.py
make -C components/minios style-check
```

在 [xmake.config.lua](../../components/minios/xmake.config.lua) 的两个独立副本中分别关闭 storage.symlinks 或 storage.tmpfs，用绝对路径指定 MODULE_CONFIG。

```sh
MODULE_CONFIG=/path/to/without-links.lua python3 benchmark/minios/thread-life.py --program paths --cores 1 --repeat 2
MODULE_CONFIG=/path/to/without-tmpfs.lua python3 benchmark/minios/thread-life.py --program links --cores 1 --repeat 2
```

## 格式化输出

[逐次数据、回归失败、镜像校验和及独立性能对照](format-samples.txt)记录八架构原生格式化输出与 AArch64 命令的验收。用户态库工作独立计时。通用内核对照使用静态链接的同一份工作负载，可执行文件及参考镜像的 SHA256 与上一轮相同。该程序没有调用新用户库，不能据此判断两套格式化实现的相对性能。

| vCPU | 内核耗时较短 | 达到三倍 | 未达三倍 | 原生 snprintf 中位数 ns/op |
|---:|---:|---:|---:|---:|
| 1 | 63/69 | 18 | 51 | 6359 |
| 4 | 60/69 | 14 | 55 | 6422 |
| 8 | 61/69 | 15 | 54 | 6578 |

内核对照使用 QEMU 10.2.0 TCG、Cortex-A53、GICv3、128 MiB、Zig 0.17.0 和参考内核 6.12.115-0-virt。MiniOS 单核 8 MiB 先运行一次，独立记录。随后每种 CPU 配置交替运行五轮，按未取整的中位数比较，排除用户态分配器。全部三倍门槛未通过。

最后一列源自 [thread-format.cc](thread-format.cc) 的单进程测量。每个样本执行 64 次带符号整数、文本、十六进制和小数的转换，逐次核对返回长度及字符串。八架构共 22 种拓扑，每种五次，110 次通过。各拓扑中位数从 3390 到 15515 ns/op，包含模拟器与宿主调度噪声，无法据此推算实机速度。

- 首轮 AArch64 在混合格式测试中以状态 92 退出，通用编译规则先于用户规则匹配，浮点可变参数使用了内核编译选项。调整匹配顺序后复测通过。x86 首轮状态 139，指令跟踪显示 x87 异常，禁用 x87 后通过。
- 28 个程序在 22 种配置中各执行三次，共 1848 次通过。随后增加跨越参数寄存器边界、次正规数、十六进制舍入和 long double 用例，x64 的三个拓扑共 15 次状态 139。禁用 x87 后，双精度参数改走整数寄存器，原取参路径又有 15 次退出 75。改用 [x64 参数读取](../../components/minios/arch/x64/format-arguments.h) 后重测全部格式化专项，并复跑 x64 的 28 个程序，252 次通过。
- [宿主模型](format-model.cc)在 C 区域用 2047 种有限指数、每种三组尾数和八类输出，加两项极限精度，共 49130 次。检查长度、截断和哨兵。十六进制浮点遇到次正规数表示差异以及第 37 项舍入差异。输入 `0x1.1661f8c98597fp-1022` 保留五位小数时第六位为 8 且仍有非零尾数，最近值应进位到 `0x1.16620p-1022`。现用宿主浮点分解、二进制缩放和取整独立核对，目标使用整数算法。其余字段与宿主运行库逐字节对照。普通构建和 UBSan 各通过 49130 次。ASan 在宿主运行时初始化阴影内存时未能进入 main，终止两次尝试，保留未验证状态。
- 默认构建的八架构整机回归和 AArch64 257 核上线通过，x64 另在禁用 x87 后完成整机复跑。九种启动配置完成解包与启动。默认内核和启动卷最大合计 2535728 字节。ARMv6 小内存配置保留 192 和 200 KiB 验证。关闭 stdio、单独关闭 printf、关闭全部可选组和恢复默认配置通过链接与打包核对。

在 `components/minios` 目录执行下列命令。严格名称检查步骤见 [POSIX-GAPS](../../components/minios/POSIX-GAPS.md#标准索引核对)，本轮返回 1。独立内核对照使用本页顶部命令。

```sh
python3 ../../benchmark/minios/thread-life.py --program format --repeat 5
python3 ../../benchmark/minios/thread-life.py --repeat 3
python3 ../../benchmark/minios/thread-life.py x64 --repeat 3
python3 ../../benchmark/minios/posix-conformance.py
python3 ../../benchmark/minios/smoke.py --timeout 45 --smp-scan 257
python3 ../../benchmark/minios/bundle-check.py
make module-check
make adaptive-memory-check
make style-check
PYTHONPATH=../../benchmark/minios HOST_CXX="clang++ -fsanitize=undefined -fno-sanitize-recover=all" python3 -c 'import smoke,tempfile; d=tempfile.TemporaryDirectory(); smoke.check_formats(d.name)'
```

## 驱动模块与通信

[逐次记录、校验和及未达标项](driver-module-samples.txt)覆盖原生驱动、默认启动包和独立内核对照。与文件流阶段使用同一份 AArch64 静态 ELF 和参考镜像。每组先核对结果，再以五次交替实测的中位数计算比值。QEMU 10.2.0 TCG，Cortex-A53，GICv3，128 MiB，Zig 0.17.0，参考版本 6.12.115-0-virt。另列 MiniOS 单核 8 MiB 结果，分配器用户态对照不计入 69 项。

| vCPU | 内核耗时较短 | 达到三倍 | 未达三倍 | 驱动装入、调用、卸载中位数 |
|---:|---:|---:|---:|---:|
| 1 | 63/69 | 19 | 50 | 0.408 ms |
| 4 | 59/69 | 15 | 54 | 0.595 ms |
| 8 | 60/69 | 13 | 56 | 1.248 ms |

最后一列是[独立整机测试](driver-modules.py)。从宿主发出第一次串口命令到三个命令全部完成，每行 20 次。核对 PL031 寄存器返回的秒数与宿主时间，卸载后再调用必须失败。未把串口往返时间当作内核函数耗时。动态装载、文件流、外部 USB 控制器与 NFS 服务均未被通用静态 ELF 直接测量，不能由此推算这些路径相对其他内核的性能。两轮达标数不同，尚未隔离模拟器波动和代码变化的影响。

另测错误机器、版本、长度、名称、重复注册、绑定移交、恢复原驱动以及关闭动态模块后静态接入。[宿主测试](driver-platform.cc)覆盖命名资源、受管数组溢出、清理栈耗尽、探测推迟、DMA、回调期间注销与重入保护。串行循环一万次，含寄存器读写、递归请求拒绝和输出核对，本轮平均 57 ns。无独立硬件或外部驱动的同条件对照。

默认构建的八架构整机回归通过，包含 x86 和 x64 的 PCI 热插拔、AArch64 四核 48 线程和 257 核上线运行用户代码。ARMv6 另测 192 和 200 KiB。九个启动配置完成校验、解包和运行，最大内核加系统卷 2510280 字节。单独启用 400 字节时钟模块的 AArch64 构建为 2525312 字节。动态装载尚未移植到另外七个目标。

在 `components/minios` 运行下列命令。动态模块测试会在临时目录开启配置，默认构建不启用模块装载器。

```sh
python3 ../../benchmark/minios/driver-modules.py
python3 ../../benchmark/minios/smoke.py --timeout 45 --smp-scan 257
python3 ../../benchmark/minios/bundle-check.py
make module-check
make adaptive-memory-check
make style-check
```

## 文件流、控制台与存储

[本阶段逐次记录](storage-stream-samples.txt)保留驱动变更前的默认包与独立对照。相同的 207 组中 172 组耗时较短，单核、四核和八核分别有 16、11、12 组达到三倍，合计 39 组，另有 168 组未达标。该阶段的 2500600 字节最大镜像已被后续驱动构建替代。

[用户态回归](thread-life.py)共 22 种配置，ARMv6 单核，其他七个目标各用单核、四核和八核。27 个程序各执行三次，通过 1782 次。之后为 [streams](thread-streams.cc) 增加取消和资源压力用例，单独重跑通过 66 次。每次循环包含 16 组定位、读取 72 字节、EOF 与三个并发写入者的数据检查。AArch64 最后一次专项的每组中位数分别为 28.000、27.562 和 26.625 微秒。AArch64 两种配置的 POSIX 子集通过。严格索引核对仍返回 1，名称差距见 [POSIX-GAPS](../../components/minios/POSIX-GAPS.md#标准索引核对)。

[存储回归](media.py)中八架构各运行 tmpfs、FAT12、FAT16、FAT32、连续及簇链 exFAT、ext2、ext4，每组五次，共 320 次。另在 x86 和 x64 使用 QEMU UHCI 接入七种磁盘场景，裸卷及 MBR 各 70 次。测试包括初次枚举、分段读取、已初始化范围内覆盖、同步和重开核对。使用 FATtools 1.1.23 和 e2fsprogs 1.47.4。以下为各路径按格式汇总的中位毫秒数，包括每组第一次运行。

| 路径 | FAT12 | FAT16 | FAT32 | exFAT 连续 | exFAT 簇链 | ext2 | ext4 |
|---|---:|---:|---:|---:|---:|---:|---:|
| 默认接入 | 4.75 | 4.00 | 4.13 | 6.84 | 7.70 | 10.33 | 9.50 |
| UHCI 裸卷 | 179.04 | 178.92 | 178.84 | 341.81 | 387.13 | 544.27 | 500.08 |
| UHCI MBR | 179.14 | 179.42 | 202.61 | 387.78 | 413.53 | 546.54 | 509.47 |

随后将 FAT12 的第 341 号簇安排在表项跨扇区的位置。八架构默认通道及两种 PC 的裸卷通过，MBR 在并发构建期间 x64 出现一次状态 124。单独重复三轮，每轮两种 PC 各执行五次，30 次通过。该超时原因尚未确定。未将追加测试合入前面的基础计数。

[NFSv3 独立客户端](nfs.py)使用 TCP 和 XDR 经 QEMU 转发访问只读与读写服务。首次读写模式第 31 次请求 RMDIR 因服务端持有目录描述符而返回 5。改为删除前撤销引用并在失败时恢复，重跑读写 42 次、只读 30 次均通过。未验证外部操作系统的原生挂载。

```sh
python3 ../../benchmark/minios/thread-life.py --repeat 3
python3 ../../benchmark/minios/thread-life.py --program streams --repeat 3
python3 ../../benchmark/minios/posix-conformance.py
make media-check
MODULE_CONFIG=/tmp/usb.lua python3 ../../benchmark/minios/media.py --usb
MODULE_CONFIG=/tmp/usb.lua python3 ../../benchmark/minios/media.py --usb --mbr
make nfs-check
```

上面两条 USB 用例需先按[存储配置](../../components/minios/README.md#pc-usb-存储)开启对应设备。追加 `--format fat12` 可只运行边界场景。

## 调度数据与缓存行

2026-12-19 的[逐次记录](cache-samples.txt)包括编译器布局、最终 ELF 的地址和长度、两次整机回归、独立队列测量、镜像校验值以及改动前后的共用程序原始数据。ARM32 使用 QEMU 11.1.4，其余目标使用 10.2.0。

### 空闲队列的访问跨度

旧版 AArch64 把索引放在每核记录偏移 128 处，相邻索引相隔 4288 字节。新版每项 4 字节，连续存放。CPU 0 在发布前填充，工作核领取后只读，关闭和回收确认完成后才能复用。主机上的[对照程序](idle-layout.cc)对同一个队列实现使用两种槽位跨度。每种规模另留一个空槽，每轮核对 1,048,576 项的领取范围、顺序、关闭和重新入队。六轮交替先后顺序，表内为每项纳秒数的中位数。主机为 arm64，Apple Clang 17，优化等级 `-O2`。

| 工作核数 | 旧跨度 | 连续索引 | 旧耗时 / 新耗时 |
|---:|---:|---:|---:|
| 8 | 1.6775 | 1.2735 | 1.32 倍 |
| 256 | 3.7015 | 2.499 | 1.48 倍 |
| 4096 | 7.622 | 2.0925 | 3.64 倍 |

该测量在一个主机线程内执行，仅隔离数据布局的影响。另用八个并发线程争抢队列，共运行 10,000 轮。4096 是模拟的队列规模，未在 4096 核机器上运行。尚无实机缓存未命中或核间一致性流量数据。

### 内存与跨架构验证

AArch64 每核保留 128 字节调度记录。前 64 字节包含交接状态和运行队列，后 64 字节包含时间、页缓存和本地计数。单写者计数采用宽松原子读写，跨核发布保留原来的同步。启动记录每核 24 字节。工作核各用 4096 字节栈，CPU 0 使用链接脚本分配的栈。按 N 个 CPU 计算，启动表区从 `4288N` 变为 `4252N − 4096 + 4(N mod 2)` 字节。257 核由 1,102,016 降到 1,088,672 字节，差值 13,344 字节，未按页取整，不含整个系统的其他开销。

ARMv7、Thumb、x86、x64、MIPS、MIPSel 的七个工作核交接记录各为 64 字节，连续共 448 字节。ARMv7 与 Thumb 移出每核 1024 字节栈。x86 和 x64 按核分离 1536 字节栈和 192 字节描述符表，每核少 256 字节，未计数组间对齐。MIPS 两目标沿用原先的记录大小。ARMv6 单核无此开销。默认回归对七个多核目标共检查 16 个链接符号的对齐、大小和缓存行重叠。

八架构 22 种配置、26 个程序各三轮，共 1716/1716 次通过。AArch64 四核运行 48 个线程，迁移测试最多一批交接四个线程。257 个 CPU 均执行了用户代码。模块裁剪、POSIX 子集、ARMv6 的 192 KiB 和 200 KiB、AArch64 高地址稀疏页回收通过。九个启动目标均通过解压启动，最大单目标 2,403,520 字节。另行加入对照负载时 AArch64 为 2,517,688 字节。

### 共用程序性能

两版使用相同的静态 ELF 和参照镜像，工具为 Zig 0.17.0，参照为 Alpine 6.12.115-0-virt。先验证 MiniOS 单核 8 MiB，再在 TCG、Cortex-A53、GICv3、128 MiB 下分别交替运行五轮。每组取中位数，排除用户态分配器。下表节选调度相关项目，单位为纳秒每操作，括号内为新版参照耗时除以 MiniOS 耗时。完整未达标项见逐次记录。

| 负载 | 1 核，旧 → 新 | 4 核，旧 → 新 | 8 核，旧 → 新 |
|---|---:|---:|---:|
| `yield-8-threads` | 1775 → 1756 (2.32) | 2939 → 1849 (1.12) | 2157 → 2093 (1.66) |
| `yield-uneven` | 1804 → 1804 (2.26) | 2306 → 1756 (1.15) | 1664 → 1669 (1.54) |
| `thread-burst-20` | 1165000 → 1202504 (2.42) | 2719000 → 2465000 (1.10) | 4547496 → 4264000 (0.94) |
| `pread-8-threads` | 1946 → 1957 (1.69) | 2024 → 1394 (1.09) | 2792 → 2681 (1.21) |
| `sigmask-8-threads` | 3184 → 3238 (1.04) | 4869 → 3087 (1.02) | 5429 → 5205 (1.07) |
| `thread-pipe-roundtrip` | 8975 → 8908 (2.15) | 21626 → 20762 (2.11) | 21698 → 21582 (2.07) |

单核、四核、八核分别有 63、58、59 项快于参照，18、13、15 项达到 3 倍。较上一轮，快于参照的总数从 183 降到 180，达到 3 倍的总数仍为 46。四核八线程让出耗时下降，单核突发创建线程和八核不均衡让出耗时上升。两轮分别测量，模拟器调度及主机负载可能影响结果，不能把差异全部归因于缓存布局，也无法推算实机或其他指令集的性能。

从 `components/minios` 复测，布局转储使用新的构建目录。共用程序按上文命令单独运行。

```sh
out=$(mktemp -d)
make -s ARCH=arm64 BUILD="$out" CLANGXX='clang++ -Xclang -fdump-record-layouts' "$out/arm64/arch/arm64/smp.o"
c++ -std=c++20 -O2 -Wall -Wextra -Werror -pthread -I. ../../benchmark/minios/idle-layout.cc -o "$out/idle-layout"
"$out/idle-layout"
python3 ../../benchmark/minios/thread-life.py --repeat 3
python3 ../../benchmark/minios/posix-conformance.py
python3 ../../benchmark/minios/smoke.py --timeout 45 --smp-scan 257
python3 ../../benchmark/minios/module-check.py
python3 ../../benchmark/minios/bundle-check.py
make -s adaptive-memory-check
make -s style-check
```

## 文件名匹配和路径展开

2026-12-19 的[逐次记录](pathname-samples.txt)保留了早期 Shell 未展开模式的输出、匹配模型、耗时、异常退出、裁剪回归、SDK 核对、启动包校验值和独立内核性能对照。ARM32 使用 QEMU 11.1.4，其余目标使用 10.2.0。默认构建八个目标加上 ARMv6 192 KiB 变体均通过解压启动。与上一版启动包相比，内核文件校验值均相同，AArch64 系统卷增长 8192 字节，单目标最大合计 2,402,376 字节。

从 `components/minios` 运行以下命令。tiny.lua 是关闭全部分组的配置。最后一项要求完整标准索引和八架构符号一致，当前预期返回 1。性能对照单独按上文命令执行。

```sh
python3 ../../benchmark/minios/thread-life.py --program paths --repeat 20
python3 ../../benchmark/minios/thread-life.py --repeat 3
python3 ../../benchmark/minios/thread-life.py --repeat 3 arm64
python3 ../../benchmark/minios/thread-life.py --program paths --repeat 100 mipsel
MODULE_CONFIG=/path/to/tiny.lua python3 ../../benchmark/minios/thread-life.py --program paths --repeat 3
python3 ../../benchmark/minios/posix-conformance.py
python3 ../../benchmark/minios/smoke.py --timeout 45 --smp-scan 257
python3 ../../benchmark/minios/module-check.py
python3 ../../benchmark/minios/bundle-check.py
make -s adaptive-memory-check
make -s style-check
python3 ../../benchmark/minios/sdk-parity.py --index /path/to/functions.html
python3 ../../benchmark/minios/sdk-parity.py --index /path/to/functions.html --strict --require-index --group-missing
```

### 路径和 Shell 验证

[独立枚举](pattern-model.cc)生成 1464 种模式、400 种字符串和 16 种标志组合，逐一比较全部可能的星号分割与原生非递归匹配器，共通过 9,369,600 次。这个有界检查没有覆盖任意长度表达式。八架构均有 [C17 签名](thread-headers.h)与 [C++20 用户程序](thread-paths.cc)检查，详见[兼容性边界](../../components/minios/POSIX-GAPS.md#文件名匹配和路径展开)。

ARMv6 单核，其余七目标分别单核、四核和八核，均使用 8 MiB。26 个原生程序三轮合计 1716/1716 次通过。加入 noglob 选项后另复跑 AArch64 的 234 次。最终路径专项通过 440/440 次，关闭全部可选分组通过 66/66 次。早期专项中 MIPSel 四核有两次、八核有一次返回状态 124。前台监视器在计时预算耗尽和无可继续的阻塞线程时都可能返回该值，当前日志不能区分。两次独立复测各通过 300 次，后一次包含内存耗尽与重试。保留该问题，未判定根因已消除。

[Shell 行为](smoke.py)在 AArch64 单核和四核分别验证引号与转义、隐藏文件、空格、未匹配保留、多级模式、展开命令名、多个模式的顺序、管道、脚本、sh -c、禁用与恢复展开、参数超限后的状态和后续命令。交互执行 `echo /bin/e?ho` 的五轮中位数分别为 827833 和 1139958 ns，包含串口往返、进程启动和输出。另有 48 线程与 257 核回归，未以这些拓扑验收路径专项。

### 原生目录展开成本

每个样本执行 16 次 `glob("/bin/item[0-7]", ...)`，核对八个排序后的文件名，随后 `globfree`。用单调时钟计每次完整操作的平均耗时，表中为 20 个样本的中位数。初版为每个匹配项查询元数据。后续版本在目录项已经证明文件存在、无需判断目录类型时省去重复查询。两版为先后执行，包含模拟器波动，表中比值仅比较 MiniOS 的两个实现。

| 目标 | 核数 | 初版 ns | 当前 ns | 初版耗时除以当前耗时 |
|---|---:|---:|---:|---:|
| arm64 | 1 | 96187.5 | 84125 | 1.14 |
| arm64 | 4 | 124500 | 96750 | 1.29 |
| arm64 | 8 | 136094 | 123344 | 1.10 |
| armv6 | 1 | 39343.5 | 30562 | 1.29 |
| x64 | 1 | 35374.5 | 23000 | 1.54 |
| x64 | 4 | 33343.5 | 23562.5 | 1.42 |
| x64 | 8 | 32499.5 | 23624.5 | 1.38 |
| mips | 1 | 33812.5 | 23781 | 1.42 |
| mips | 4 | 38218.5 | 26968.5 | 1.42 |
| mips | 8 | 36749.5 | 27187.5 | 1.35 |

### 本轮独立内核对照

原生匹配器和 Shell 不在共用静态 musl 程序的执行路径内，尚无这两项的跨系统性能比。另用相同静态 ELF 在 QEMU 10.2.0 TCG、Cortex-A53、GICv3、128 MiB 下交替运行各五轮。工具为 Zig 0.17.0，对照内核为 Alpine 6.12.115-0-virt。排除 MiniOS 的单核 8 MiB 启动和纯用户态分配项，按中位数核对。单核、四核、八核分别有 18、14、14 项达到 3 倍，总计 46/207 组达标，161 组未达标。

## 具名信号量与自适应内存

2026-12-19 的[逐次记录](adaptive-samples.txt)包含改动前的链接和权限错误、机器配置、内存测量、跨架构回归、模块裁剪、SDK 核对、启动包校验值及两次五轮性能对照。ARM32 使用 QEMU 11.1.4，其余目标使用 10.2.0。八个默认目标和 ARMv6 小内存镜像均通过解压启动测试。启动包内的小内存 ELF 为 104,480 字节，单目标最大合计 2,394,184 字节。镜像大小不等于启动后占用。

在 `components/minios` 运行以下命令。三个独立配置文件分别只关闭 `io.named_memory`、只关闭 `io.named_semaphore` 和关闭全部分组。末行严格检查当前返回 1。性能对照按上文命令单独运行。

```sh
make -s adaptive-memory-check
python3 ../../benchmark/minios/thread-life.py --program gate --repeat 20
python3 ../../benchmark/minios/thread-life.py --repeat 3
MODULE_CONFIG=/path/to/no-memory.lua python3 ../../benchmark/minios/thread-life.py --build /tmp/minios-no-memory --program gate --repeat 3
MODULE_CONFIG=/path/to/no-semaphore.lua python3 ../../benchmark/minios/thread-life.py --build /tmp/minios-no-semaphore --program named --repeat 3
MODULE_CONFIG=/path/to/tiny.lua python3 ../../benchmark/minios/thread-life.py --build /tmp/minios-tiny-sem --program sem --repeat 3
python3 ../../benchmark/minios/smoke.py --timeout 45 --smp-scan 257
python3 ../../benchmark/minios/posix-conformance.py
python3 ../../benchmark/minios/module-check.py
python3 ../../benchmark/minios/bundle-check.py
make -s style-check
python3 ../../benchmark/minios/sdk-parity.py --index /path/to/functions.html
python3 ../../benchmark/minios/sdk-parity.py --check-network --check-named-memory --check-named-semaphore --check-select --index /path/to/functions.html --group-missing --strict --require-index
```

### 两端内存配置

[内存回归脚本](adaptive-memory.py)核对每次启动的内核哈希。ARMv6 自适应内核从物理地址 4096 开始，含系统卷、静态区和栈的结束地址为 171600，首个可分配页地址为 172032。分配器跳过用户映射覆盖的 4 至 5 MiB 区间。每个配置先创建、读取和删除文件，再运行用户程序十次，逐次验证空闲页恢复。表中耗时包括串口往返，取十次中位数。

| ARMv6 RAM | 启动空闲页 | 用户程序 | 往返 µs |
|---|---:|---|---:|
| 192 KiB | 6 | hello | 156.50 |
| 200 KiB | 8 | hello | 154.90 |
| 8 MiB | 1750 | hello | 142.29 |
| 256 MiB | 65238 | hello | 205.44 |
| 192 KiB | 10 | budget | 731.83 |

[线程压力程序](thread-budget.cc)单独使用全裁剪卷，首帧地址 155648。每次耗尽可分配内存后检查三次 `EAGAIN` 和部分分配回滚，随后串行创建、等待并回收 8 个工作线程，核对已有内存的首尾数据。压力卷与默认卷分别计算容量。表格使用首次测量。加入小内存自动选择后复测，两个 ARMv6 内核、AArch64 内核及测试卷的哈希均与首次相同。仓库根目录使用 `xmake minios -P components/minios --arch=armv6 --memory=200K --run` 和 192K 版本，均验证文件和用户程序释放后的空闲页数。

AArch64 对每种配置运行五轮[高端内存程序](thread-bank.cc)。每轮两次映射 20 MiB，逐页读写首尾，子进程每隔七页触发写时复制，父进程核对隔离后解除映射。表中耗时为程序内部单调时钟的五轮中位数。40 轮结束时高端在用页均回到零。

| AArch64 初始 RAM 与附加内存 | 高端数据页 | 最高分配地址 MiB | 单核 ms | 四核 ms |
|---|---:|---:|---:|---:|
| 128 MiB | 0 | 0 | 24.16 | 40.43 |
| 1536 MiB | 130944 | 2559 | 23.48 | 36.30 |
| 6144 MiB | 785664 | 7167 | 22.58 | 35.19 |
| 128 MiB + 16 MiB 稀疏段 | 4092 | 2097167 | 30.61 | 46.19 |

稀疏用例在 QEMU `virt` 上用 `pc-dimm` 将 16 MiB 实际内存放到 2 TiB 物理地址，使用 `-cpu max`，在设备树中描述该段。空洞没有加入空闲池。高端 4092 页不足以容纳 5120 页，测试同时覆盖回退到低端分配。该配置没有分配 2 TiB 连续内存。

[容量计算](ram-geometry.cc)检查 42 位物理地址、页表掩码和引用计数的边界。以从 1 GiB 起的 2 TiB 物理内存为例，扣除低端 1 GiB、四个用户窗口占用的 GiB 块和每页 4 字节的本地计数，另有 535,037,184 个高端数据页，未计其他固件保留区。高端段首向上取整至 GiB 边界，固件预留可能进一步缩小可用区间。该值仅是布局计算。

### 跨进程信号量

ARMv6 测单核，其余目标测单核、四核和八核。22 种 8 MiB 配置下，[具名信号量](thread-gate.cc)专项通过 440/440 次，完整构建 25 个程序通过 1650/1650 次。独立关闭具名共享内存、独立关闭具名信号量、关闭全部可选组后分别验证保留的具名信号量、具名共享内存和无名信号量，各通过 66/66 次。AArch64 单核、四核 POSIX 子集及 257 核启动回归通过。[兼容性边界](../../components/minios/POSIX-GAPS.md#具名信号量)另列。

[原生计时](gate-cycle.h)每批 32 次创建、重开、取令牌、删除、关闭、归还及再次尝试，最后核对 EAGAIN 并关闭。AArch64 单核、四核和八核各 20 轮的中位数分别为 13,046.5、24,531 和 35,734 ns/次。共享静态 ELF 的信号量往返走不同路径，不能推算具名对象的跨系统加速比。

### 128 MiB 性能对照

`gate-perf` 和 `ram-perf` 分别在内存改动前后运行同一静态 ELF。对照内核为 Alpine 6.12.115-0-virt，使用 QEMU 10.2.0 TCG、Cortex-A53、GICv3 和 Zig 0.17.0。排除 8 MiB 单核启动和纯用户态分配项，取每项交替运行五轮的中位数，以对照耗时除以 MiniOS 耗时。改动前 179/207 组较快，45 组达到 3 倍。改动后结果如下。

| CPU | 耗时较短 | 达到 3 倍 | map-touch-unmap | semaphore-roundtrip | semaphore-after-pageout |
|---:|---:|---:|---:|---:|---:|
| 1 | 63/69 | 18/69 | 6.78 | 1.30 | 1.44 |
| 4 | 58/69 | 13/69 | 9.47 | 1.17 | 3.88 |
| 8 | 59/69 | 14/69 | 15.06 | 1.15 | 3.48 |

两轮均未达到逐项 3 倍。128 MiB 没有高端池，不能用这些比值判断高地址路径或 ARMv6 小内存构建的性能。

## 描述符多路复用

2026-12-19 的[逐次记录](multiplex-samples.txt)包含改动前的 x64 链接错误、AArch64 普通文件集合断言失败、八架构回归、SDK 核对、启动包校验值及两次五轮性能对照。ARM32 使用 QEMU 11.1.4，其余目标为 10.2.0。八个启动文件分别通过解压启动测试，单目标内核和系统卷合计最大 2,371,528 字节，关闭全部可选组后 AArch64 为 1,490,296 字节。

### 复测集合与数组等待

在 components/minios 目录执行。分别复制 xmake.config.lua 到 /path/to/no-select.lua 和 /path/to/tiny.lua。前者只将 io.select 设为 false，后者将九个分组的 enabled 都设为 false。将[标准索引](https://pubs.opengroup.org/onlinepubs/9799919799/idx/functions.html)保存为 functions.html。最后一条命令执行三项模块的开关检查和严格核对，开关检查通过，严格核对仍返回 1。

```sh
for program in mux muxwait
do
    python3 ../../benchmark/minios/thread-life.py --program "$program" --repeat 20
    MODULE_CONFIG=/path/to/no-select.lua python3 ../../benchmark/minios/thread-life.py --build /tmp/minios-no-select --program "$program" --repeat 3
    MODULE_CONFIG=/path/to/tiny.lua python3 ../../benchmark/minios/thread-life.py --build /tmp/minios-tiny-mux --program "$program" --repeat 3
done
python3 ../../benchmark/minios/thread-life.py --repeat 3
python3 ../../benchmark/minios/smoke.py --timeout 45 --smp-scan 257
python3 ../../benchmark/minios/posix-conformance.py
python3 ../../benchmark/minios/module-check.py
python3 ../../benchmark/minios/bundle-check.py
make -s style-check
python3 ../../benchmark/minios/sdk-parity.py --index /path/to/functions.html
python3 ../../benchmark/minios/sdk-parity.py --check-network --check-named-memory --check-select --index /path/to/functions.html --group-missing --strict --require-index
```

ARMv6 测单核，其余七架构测单核、四核和八核。22 种 8 MiB 配置下，[集合与数组](thread-mux.cc)和[等待与屏蔽](thread-muxwait.cc)各通过 440/440 次，全部 24 个程序通过 1584/1584 次。单独关闭 io.select 和关闭所有可选组后，两个程序仅运行保留的 poll 和 ppoll 路径，每种构建合计通过 132/132 次。原生程序耗时含串口开销。AArch64 单核和四核 POSIX 子集通过，另验证了四核 48 线程及 257 核执行用户代码。[标准差距](../../components/minios/POSIX-GAPS.md#描述符多路复用)单独记录。

### AArch64 稀疏集合与临时信号掩码

用本页开头的命令复测。[管道测试](resource-cycle.cc)分别检查编号 1023 的单个读端、读写两个就绪位、四项含重复和负编号的数组。后两项临时切换线程信号掩码。两次对照使用同一静态 musl ELF 和同一参考镜像，哈希见逐次记录。QEMU TCG、Cortex-A53、GICv3，每组 128 MiB，交替运行五轮取中位数。单核 8 MiB 预跑和纯用户态分配器不计入达标组数。

新实现逐字合并三组请求，跳过零位，每个描述符只探测一次。在私有缓冲区原地保留就绪位，再按集合计数。集合暂存空间从 768 字节降至 384 字节。表中每格依次为改动前 MiniOS、改动后 MiniOS、本轮参考内核耗时，单位 ns/op。括号为本轮参考耗时除以 MiniOS 耗时。

| 负载 | 单核 | 四核 | 八核 |
|---|---:|---:|---:|
| select-sparse-1024 | 7968 / 2359 / 4171 (1.77 倍) | 7906 / 2406 / 4031 (1.68 倍) | 8046 / 2671 / 3937 (1.47 倍) |
| pselect-ready-mask | 8593 / 2906 / 5187 (1.78 倍) | 8640 / 3093 / 5671 (1.83 倍) | 8703 / 3187 / 5343 (1.68 倍) |
| ppoll-ready-mask | 2797 / 2672 / 3125 (1.17 倍) | 2953 / 2859 / 3234 (1.13 倍) | 3015 / 2906 / 3031 (1.04 倍) |

对同一组 69 项内核负载，改动前有 168/207 组耗时较短，46 组达到 3 倍。改动后分别为 179/207 和 45/207，单核、四核、八核分别有 18、14、13 组达到 3 倍。新增三项在三种核数下均未达到 3 倍。两次运行的参考耗时也有变化，不能将其他负载的波动归因于集合扫描。这里测的是已就绪管道，不能推断阻塞唤醒、套接字吞吐或实机性能。

## 异步信号处理

2026-12-19 的[逐次记录](handler-samples.txt)包括 x64 实现前的链接错误、原生程序回归、模块与导出验收、每个启动文件的校验值及 AArch64 优化前后两次性能对照。ARM32 使用 QEMU 11.1.4，其他目标为 10.2.0。默认配置单目标内核与系统卷合计最大 2,370,304 字节。关闭全部可选分组后 AArch64 内核 1,493,544 字节，系统卷 24 字节。

### 复测处理器和备用栈

在 components/minios 目录执行。将 xmake.config.lua 复制到 /path/to/tiny.lua 后禁用九个分组。下载[标准函数索引](https://pubs.opengroup.org/onlinepubs/9799919799/idx/functions.html)作为 functions.html。重跑性能时使用本页开头的命令。被测系统均执行同一静态 ELF，日志包含哈希。共享接口检查通过，导出集合与标准索引的严格检查仍失败。

```sh
for program in handlers interrupt sigstack exec
do
    python3 ../../benchmark/minios/thread-life.py --program "$program" --repeat 20
    MODULE_CONFIG=/path/to/tiny.lua python3 ../../benchmark/minios/thread-life.py --build /tmp/minios-tiny-handlers --program "$program" --repeat 2
done
python3 ../../benchmark/minios/thread-life.py --repeat 3
python3 ../../benchmark/minios/smoke.py --timeout 45 --smp-scan 257
python3 ../../benchmark/minios/posix-conformance.py
python3 ../../benchmark/minios/module-check.py
python3 ../../benchmark/minios/bundle-check.py
python3 ../../benchmark/minios/sdk-parity.py --index /path/to/functions.html
python3 ../../benchmark/minios/sdk-parity.py --check-network --check-named-memory --index /path/to/functions.html --group-missing --strict --require-index
```

ARMv6 为单核，其余七个目标分别执行单核、四核和八核。22 种 8 MiB 配置下四项专项各通过 440/440 次，关闭全部可选组后各通过 44/44 次。原有 21 个程序通过 1386/1386 次，后加入的 sigstack 单独跑三轮通过 66/66 次。现有复测命令一次运行全部 22 个程序。原生耗时包含串口通信，不能计算跨系统倍率。AArch64 单核与四核 POSIX 子集通过，另验证了四核 48 线程、257 核执行用户代码和既有信号恢复回归。

### AArch64 处理器返回

[负载代码](resource-cycle.cc)检查动作回读、三参数回调的信号来源和备用栈范围，以及临时解除屏蔽后的 EINTR 与原掩码恢复。AArch64 的[信号帧](../../components/minios/arch/arm64/signal-frame.cc)保留 4688 字节的原布局和整段权限校验。寄存器块按原布局复制，返回时只读至扩展结束标记。未从用户空间导入尾部保留区，发布新帧时仍写入完整的零填充。

QEMU 10.2.0 TCG、Cortex-A53、GICv3、Zig 0.17.0 和 Alpine 6.12.115-0-virt。先运行 MiniOS 单核 8 MiB，再按 128 MiB 对等配置交替启动双方各五次。下表为最后一次单独复测，每项给出对照系统耗时 / MiniOS 耗时及倍率，单位为 ns/op，按五轮中位数计算。

| 负载 | 单核 | 四核 | 八核 |
|---|---:|---:|---:|
| action-query | 1719 / 1594 (1.08 倍) | 1687 / 1781 (0.95 倍) | 1625 / 1687 (0.96 倍) |
| handler-alt-return | 12437 / 19937 (0.62 倍) | 12125 / 20563 (0.59 倍) | 12438 / 21250 (0.59 倍) |
| suspend-restore | 15750 / 21000 (0.75 倍) | 16500 / 22063 (0.75 倍) | 14875 / 22500 (0.66 倍) |
| child-stop-continue | 741000 / 225248 (3.29 倍) | 839748 / 389500 (2.16 倍) | 987248 / 532748 (1.85 倍) |

备用栈往返的 MiniOS 中位数从 20,813、21,125、21,625 ns 变为 19,937、20,563、21,250 ns。临时屏蔽与恢复从 23,813、24,063、25,062 ns 变为 21,000、22,063、22,500 ns。首次对照期间还执行过原生回归，优化后在其他回归结束后单独复测。宿主负载不同，不能把全部差异归因于代码变化。

排除纯用户态分配，两次对照分别有 43/198、44/198 组达到 3 倍。复测按单核、四核、八核分别有 18、13、13 项达到目标。并发备用栈、取消、SIGCHLD 退出回收和派生默认动作仅有原生程序计时。其余架构和真实设备的跨系统倍率仍未验证。

## 信号与作业控制

2026-12-19 的[原始记录](signal-samples.txt)保留了实现前的链接错误、测试修正前后的结果、八架构逐次耗时、模块检查、SDK 差距、启动包校验和及四组性能对照。ARM32 使用 QEMU 11.1.4，其余目标使用 10.2.0。完整配置单目标启动文件最大合计 2,372,984 字节。关闭全部可选分组后 AArch64 内核 1,496,280 字节，空系统卷 24 字节。

### 复测信号与作业控制

在 components/minios 目录执行。将 xmake.config.lua 复制为 /path/to/tiny.lua，关闭九个分组的 enabled。[标准索引](https://pubs.opengroup.org/onlinepubs/9799919799/idx/functions.html)保存为 /path/to/functions.html。性能对照用本页开头的命令。共享导出检查通过，严格导出集合与标准索引检查仍返回 1。

```sh
for program in sigmask sigwait jobs exec
do
    python3 ../../benchmark/minios/thread-life.py --program "$program" --repeat 20
    MODULE_CONFIG=/path/to/tiny.lua python3 ../../benchmark/minios/thread-life.py --build /tmp/minios-signals-tiny --program "$program" --repeat 2
done
python3 ../../benchmark/minios/thread-life.py --repeat 3
python3 ../../benchmark/minios/smoke.py --timeout 45 --smp-scan 257
python3 ../../benchmark/minios/posix-conformance.py
python3 ../../benchmark/minios/module-check.py
python3 ../../benchmark/minios/bundle-check.py
python3 ../../benchmark/minios/sdk-parity.py --index /path/to/functions.html
python3 ../../benchmark/minios/sdk-parity.py --check-network --check-named-memory --index /path/to/functions.html --group-missing --strict --require-index
```

ARMv6 单核，其余七个目标各跑单核、四核和八核，共 22 种 8 MiB 配置。四项专项各通过 440/440 次，关闭所有可选分组后各通过 44/44 次。19 个原生程序整套回归通过 1254/1254 次。原生耗时包含串口交互，仅用于相同测试程序的独立记录。AArch64 额外验证了 4 核上 48 个线程、257 核上线执行用户代码及单核和四核的 POSIX 子集。

最初的 exec 测试只在工作线程屏蔽进程信号，x64、ARMv6 和 MIPS 各两次以 192 退出。初始线程允许接收该信号，默认终止是有效结果。修正用例先在创建线程前屏蔽 SIGRTMAX，再区分线程自身的 SIGRTMIN 和进程的 SIGRTMAX。接收程序分别检查两个待决信号和进程信号的载荷。修正前的样本不计入通过数。

### AArch64 信号负载

使用 QEMU 10.2.0 TCG、Cortex-A53、GICv3、Zig 0.17.0 和 Alpine 6.12.115-0-virt 对照镜像。双方运行同一静态 musl ELF。先检查 MiniOS 单核 8 MiB，再以每组 128 MiB 交替启动各五次。下表为最后一次单独复测，按对照系统耗时 / MiniOS 耗时列出中位数，单位为 ns/op。纯用户态分配不计入内核统计。

| 工作负载 | 单核 | 四核 | 八核 |
|---|---:|---:|---:|
| sigmask-8-threads | 3118 / 3251 (0.96 倍) | 3189 / 3204 (1.00 倍) | 5611 / 5090 (1.10 倍) |
| signal-queue-wait | 13500 / 10656 (1.27 倍) | 13687 / 12156 (1.13 倍) | 17250 / 12062 (1.43 倍) |
| signal-poll-empty | 1765 / 1796 (0.98 倍) | 1781 / 2015 (0.88 倍) | 1796 / 1953 (0.92 倍) |
| child-stop-continue | 722000 / 210248 (3.43 倍) | 817500 / 393500 (2.08 倍) | 976248 / 501500 (1.95 倍) |

[测试代码](resource-cycle.cc)在计时中检查实时信号收发和载荷、空队列轮询的 EAGAIN，以及建立子进程组、停止、按组恢复、管道同步和回收。单核、四核、八核分别有 18、13、13 项达到 3 倍。八架构原生的错误回滚、工作线程 exec 和派生属性用例没有相同的跨系统对照。其余七个架构与实机倍率仍未验证。

原始记录按开发阶段保存。加入屏蔽集后为 45/180 组达到 3 倍，加入同步等待后为 44/186 组。作业控制加入后，首次对照为 67/189 组，当时还有其他测试运行。其他回归结束后使用相同 ELF 单独复测为 44/189 组。两次结果均保留，不取较高值，也不把模拟器波动解释为实现提速。

## 映射截断与锁页

2026-12-15 的[原始数据](mapping-samples.txt)包括修正前的失败、首次压力测试和复跑、模块与 SDK 检查、启动包摘要、两次性能验收的所有样本和未达标项。ARM32 使用 QEMU 11.1.4，其余目标使用 10.2.0。单个目标的内核和系统卷最大合计 2,372,640 字节。全裁剪 AArch64 为 1,495,936 字节的内核和 24 字节的空系统卷。

### 复测映射

在 components/minios 目录使用默认完整配置。索引来自 [Issue 8 函数表](https://pubs.opengroup.org/onlinepubs/9799919799/idx/functions.html)。将 xmake.config.lua 复制两份，只在第一份中关闭 io.named_memory，在第二份中关闭所有分组的 enabled，分别用于最后两条命令。严格接口检查和 3 倍性能验收仍返回失败。

```sh
python3 ../../benchmark/minios/thread-life.py --program truncate --repeat 20
python3 ../../benchmark/minios/thread-life.py mipsel --program truncate --cores 8 --repeat 100
python3 ../../benchmark/minios/thread-life.py --program residency --repeat 20
python3 ../../benchmark/minios/thread-life.py --program named --repeat 20
python3 ../../benchmark/minios/thread-life.py --program shared --repeat 20
python3 ../../benchmark/minios/thread-life.py --repeat 3
python3 ../../benchmark/minios/smoke.py --timeout 30 --smp-scan 257
python3 ../../benchmark/minios/posix-conformance.py
python3 ../../benchmark/minios/module-check.py
python3 ../../benchmark/minios/bundle-check.py
python3 ../../benchmark/minios/sdk-parity.py --check-network --check-named-memory --index /path/to/functions.html --group-missing --strict --require-index
make performance-check REFERENCE_IMAGE=/path/to/Image PERF_CPUS="1 4 8"
MODULE_CONFIG=/path/to/no-named.lua python3 ../../benchmark/minios/thread-life.py --program residency --repeat 2
MODULE_CONFIG=/path/to/group-tiny.lua python3 ../../benchmark/minios/thread-life.py --program residency --repeat 2
```

[截断程序](thread-truncate.cc)在修正前的 x64 和 AArch64 均以 74 退出，子进程对失效映射的访问没有按预期终止。修正后每轮通过六次子进程访问检查默认信号，并在两个线程间交替截断和恢复八次。[锁页程序](thread-residency.cc)核对范围、权限、重复锁、派生、锁冲突、解除、空洞与回滚。更多边界见 [POSIX-GAPS.md](../../components/minios/POSIX-GAPS.md#映射截断与锁页)。

首轮截断专项与其他构建及回归同时运行，通过 439/440 次。MIPSel 八核第 19 次由前台看门狗返回 124，串口往返 56.3485 ms。保持 50 个运行时间片的限制，单独追加 100 次全部通过，再跑全部 22 种配置通过 440/440 次。尚不能确定超时原因。锁页、匿名共享和具名共享专项分别通过 440/440 次，16 个程序的三轮回归通过 1056/1056 次。单独关闭具名共享与关闭所有分组后，锁页专项各通过 44/44 次。八架构完整回归及启动包通过，另测 AArch64 四核 48 线程和 257 核执行用户程序。

下表为 8 MiB 下每种配置 20 次串口往返的中位数，单位微秒，包括程序加载、校验与回收。截断采用独立重跑，锁页采用首次运行。两者运行时的宿主负载不同。

| 目标 | 核数 | 截断 | 锁页 |
|---|---:|---:|---:|
| armv6 | 1 | 2703.2 | 2792.2 |
| armv7 | 1 | 2921.2 | 2601.9 |
| armv7 | 4 | 4101.7 | 3626.4 |
| armv7 | 8 | 5682.8 | 2760.1 |
| armv7-thumb | 1 | 2776.6 | 3260.1 |
| armv7-thumb | 4 | 4131.9 | 1834.5 |
| armv7-thumb | 8 | 5702.6 | 3951.4 |
| arm64 | 1 | 4267.8 | 2571.8 |
| arm64 | 4 | 6453.7 | 10314.6 |
| arm64 | 8 | 8736.2 | 14132.7 |
| x86 | 1 | 3721.3 | 4746.0 |
| x86 | 4 | 7944.0 | 7038.5 |
| x86 | 8 | 9946.1 | 8416.0 |
| x64 | 1 | 4588.3 | 1493.0 |
| x64 | 4 | 7118.3 | 2029.3 |
| x64 | 8 | 9022.7 | 3116.7 |
| mips | 1 | 4848.4 | 1592.9 |
| mips | 4 | 4367.2 | 4044.3 |
| mips | 8 | 4434.7 | 5447.6 |
| mipsel | 1 | 2980.9 | 3500.9 |
| mipsel | 4 | 4417.1 | 6366.1 |
| mipsel | 8 | 4409.1 | 1678.7 |

[写回程序](mapping-writeback.cc)在 AArch64 上以空的 1 MiB 虚拟磁盘启动，检查锁冲突后发起异步请求并一直运行用户代码。宿主从收到提交前串口标记至观察到共享数据，单核与四核分别为 14.60、13.21 ms，另一次独立运行分别为 24.40、16.87 ms。两次均未观察到私有标记，重启后读回共享数据。计时包括轮询和磁盘 I/O，不能作为系统调用时延。另七个目标没有等效写回对照。

### 映射性能

[共用程序](resource-cycle.cc)在同一静态 musl ELF 中运行。截断负载使用已取消链接的普通文件，在共享和私有视图写入不同值，缩短、恢复、检查零值、写隔离和 pread 结果。两项分别由当前进程和子进程操作。锁冲突负载验证带 MS_INVALIDATE 的异步请求遇到锁时返回 EBUSY，解锁后成功。普通文件结果不代表具名共享对象或磁盘写回性能。

最终对照使用 QEMU 10.2.0、Zig 0.17.0 和 Alpine 6.12.115-0-virt。先在单核 8 MiB 执行 MiniOS 功能验证，再使用 128 MiB、Cortex-A53、GICv3，对每种核数交替启动各五次。倍率为参考内核中位耗时除以 MiniOS 中位耗时。单核 TCG 使用单线程，多核使用多线程。纯用户态分配器不计入内核验收。早期截断版本使用另一份 ELF，40/177 组达标，仅保留为独立测试记录。

| 负载 | 单核 | 四核 | 八核 |
|---|---:|---:|---:|
| truncate-refault | 5.13 倍 | 3.43 倍 | 3.03 倍 |
| truncate-fork | 4.15 倍 | 2.85 倍 | 2.43 倍 |
| msync-lock-conflict | 3.17 倍 | 3.21 倍 | 3.90 倍 |
| mlock-pair | 7.49 倍 | 6.57 倍 | 6.77 倍 |
| shared-page-fork | 3.42 倍 | 2.41 倍 | 2.34 倍 |
| msync-shared-page | 2.45 倍 | 2.38 倍 | 2.32 倍 |
| msync-store | 2.05 倍 | 1.93 倍 | 2.13 倍 |
| msync-resident-16 | 2.21 倍 | 2.33 倍 | 2.32 倍 |
| pageout-read-8 | 0.42 倍 | 0.08 倍 | 0.23 倍 |

单核、四核、八核分别有 54、51、54 项耗时更短，其中达到 3 倍的分别有 17、13、15 项。60 项共计 180 组，45 组达到目标，135 组未达到，验收失败。页回收后读取、线程分离及取消清理在三种配置下都慢于参考内核。其他架构和真实硬件尚无同程序对照。

## 跨进程共享内存

2026-12-15 的[原始样本与镜像摘要](shared-memory-samples.txt)保留两次 AArch64 五轮对照、各负载中位数、未达 3 倍的名称、八架构原生用例和 SDK 检查。以下数字采用最终构建。初次对照在具名对象和只读映射错误码调整之前运行，达到 3 倍的有 37/171 组。两次对照使用相同静态程序和参考启动镜像。

### 复测共享内存

在 components/minios 目录运行以下命令。默认完整配置启用 `io.named_memory` 和网络组。索引文件取自 [Issue 8 函数表](https://pubs.opengroup.org/onlinepubs/9799919799/idx/functions.html)，摘要见 [POSIX-GAPS.md](../../components/minios/POSIX-GAPS.md#标准索引核对)。

```sh
python3 ../../benchmark/minios/thread-life.py --program shared --repeat 20
python3 ../../benchmark/minios/thread-life.py --program named --repeat 20
python3 ../../benchmark/minios/thread-life.py --repeat 3
python3 ../../benchmark/minios/posix-conformance.py
python3 ../../benchmark/minios/module-check.py
python3 ../../benchmark/minios/sdk-parity.py --check-network --check-named-memory --index /path/to/functions.html --group-missing --strict --require-index
make performance-check REFERENCE_IMAGE=/path/to/Image PERF_CPUS="1 4 8"
```

[匿名共享](thread-shared.cc)每轮三次派生，每次 16 轮双向通知，检查共享页写入、不同进程的保护属性、跨进程读写锁、屏障、超时后持锁、部分解除与页复用。[具名对象](thread-named.cc)每轮检查描述符耗尽、独占创建、跨页读写、只读升级拒绝、缩短及扩展，再执行三次异址重开、信号量同步与同名重建。七个前台目标额外强制扩展至 16 MiB，验证失败后旧长度、旧数据和后续小额分配。

八个架构共 22 种 8 MiB 配置。两项各通过 440/440 次，整套 14 个线程与进程用例共通过 924/924 次。单独关闭 named_memory 后匿名共享再通过 44/44 次。下表是每个配置 20 次串口往返的中位数，单位微秒，包含装载、执行和退出。构建及其他验证可能并行，仅用于观察各目标的原生路径。

| 目标 | 核数 | 匿名共享 | 具名对象 |
|---|---:|---:|---:|
| armv6 | 1 | 4862.40 | 3645.46 |
| armv7 | 1 | 5307.35 | 4415.83 |
| armv7 | 4 | 6965.85 | 5767.75 |
| armv7 | 8 | 8909.79 | 6977.71 |
| armv7-thumb | 1 | 5211.94 | 4506.52 |
| armv7-thumb | 4 | 6878.40 | 5337.33 |
| armv7-thumb | 8 | 8644.71 | 6645.77 |
| arm64 | 1 | 7086.79 | 8459.04 |
| arm64 | 4 | 11805.23 | 10628.90 |
| arm64 | 8 | 14910.25 | 13427.98 |
| x86 | 1 | 5403.50 | 4652.88 |
| x86 | 4 | 7119.06 | 5906.33 |
| x86 | 8 | 9274.17 | 7116.31 |
| x64 | 1 | 4012.35 | 3092.48 |
| x64 | 4 | 5677.58 | 4337.17 |
| x64 | 8 | 7460.48 | 5591.96 |
| mips | 1 | 4692.02 | 3747.79 |
| mips | 4 | 4608.92 | 3918.46 |
| mips | 8 | 4775.88 | 3983.42 |
| mipsel | 1 | 4573.00 | 3891.56 |
| mipsel | 4 | 4710.65 | 4011.08 |
| mipsel | 8 | 4752.31 | 4251.56 |

AArch64 的 [IPC 原生用例](ipc.cc)计时五次，每次创建和映射对象、关闭并删除名字、同名重建、检查旧数据并释放两个视图。单核和四核中位数为 71,008 和 86,992 ns。此项由原生 SDK 调用内核专用具名接口，参考程序没有对等的具名对象挂载环境，不计入倍率。

### 回归环境

上表的 22 种配置使用 QEMU 10.2.0。ARMv6 的独立数据页执行保护用例在该版本返回 5，预期 139。保留 VersatilePB、ARM1136 和测试程序，切换到 QEMU 11.1.4 后返回 139。该版本额外执行的两项共享内存用例各通过 20 次，未混入上表。使用 11.1.4 的 qemu-system-arm 和 10.2.0 的其余模拟器运行以下回归，八架构全部通过。相同组合下再跑 14 个线程与进程用例，924/924 次通过。网络回归需允许本机回环套接字。工具版本、返回状态和启动包摘要见[原始记录](shared-memory-samples.txt)。

```sh
python3 ../../benchmark/minios/smoke.py --timeout 25 --smp-scan 257
python3 ../../benchmark/minios/smoke.py --timeout 25 --smp-scan 257 --network arm64
```

分别复制 xmake.config.lua，将 io 分组的 named_memory 设为 false，或将九个分组的 enabled 全设为 false。以下两项各通过 44/44 次。全裁剪的 AArch64 起初因缺少 Shell 无法进入测试。修正脚本后，临时测试镜像借用空闲的 /bin/sh 入口直接装载原匿名共享程序，检查与完整构建相同的退出状态。启动包保持原配置。

```sh
MODULE_CONFIG=/path/to/no-named.lua python3 ../../benchmark/minios/thread-life.py --program shared --repeat 2
MODULE_CONFIG=/path/to/group-tiny.lua python3 ../../benchmark/minios/thread-life.py --program shared --repeat 2
```

### 共享匿名页同程序对照

[共享负载](resource-cycle.cc)的 `shared-page-fork` 创建 4096 字节匿名共享页，在父进程持有共享互斥锁时派生子进程。父进程发布 21 并等待条件通知，子进程在锁内读取后翻倍并通知。父进程检查 42、退出状态、对象销毁和解除映射。每批四次。相同静态 musl ELF 先在 MiniOS 单核 8 MiB 验证，再以 128 MiB、Cortex-A53、GICv3 在两侧交替启动各五轮。单核 TCG 使用单线程，多核使用多线程。两侧使用同一份用户库，不能据此推断原生 pthread 实现的倍率。

| 核数 | 参考中位数 ns/op | MiniOS 中位数 ns/op | 共享页派生倍率 | 57 项中耗时更短 | 57 项中达到 3 倍 |
|---:|---:|---:|---:|---:|---:|
| 1 | 798,748 | 224,000 | 3.57× | 52 | 16 |
| 4 | 926,500 | 313,752 | 2.95× | 50 | 12 |
| 8 | 1,138,500 | 392,748 | 2.90× | 50 | 13 |

按未舍入的中位数判断，四核和八核的共享页派生未达到 3 倍。共 130/171 组内核负载未达标。静态程序的 malloc-free-64 使用自带分配器，排除在 57 项内核负载之外。复测严格接口检查和内核性能检查均返回失败。

本次使用 QEMU 10.2.0、Zig 0.17.0、[Alpine v3.22 AArch64 虚拟机启动镜像](https://dl-cdn.alpinelinux.org/alpine/v3.22/releases/aarch64/netboot/vmlinuz-virt)中解出的 6.12.115-0-virt 内核。压缩镜像 SHA256 为 `ebf299aa6829b15166008db24b076ac0a8b3e778c72ed66be488742aaf05d741`，解压后的 Image 为 `ee66670649107e2efe319a436c9b9caf84b093d471f73577d54292e5c081b80b`，静态 ELF 为 `d7f08f6cc900b65d722acee8837dbf1b0a9c4f7b1c50a7361cdec48777289320`。上轮参考镜像临时目录已清空，旧数据仅作历史记录。不可由不同镜像的数字推算本次优化幅度，亦不可推断实机或其他架构的整体性能。

## 私有映射与用户堆

在 components/minios 目录使用完整构建运行以下命令。环境沿用本文的交叉编译器和 QEMU，外置盘测试另需 FATtools、mtools 和 e2fsprogs。

```sh
python3 ../../benchmark/minios/thread-life.py --program heap --repeat 20
python3 ../../benchmark/minios/thread-life.py --program inet --repeat 20
for test in fork keys lifecycle
do
    python3 ../../benchmark/minios/thread-life.py --program "$test" --repeat 3
done
python3 ../../benchmark/minios/string-check.py
python3 ../../benchmark/minios/media.py
python3 ../../benchmark/minios/sdk-parity.py --check-network --index /path/to/functions.html --group-missing
python3 ../../benchmark/minios/posix-conformance.py
python3 ../../benchmark/minios/smoke.py --timeout 25
```

[映射与堆程序](thread-heap.cc)覆盖 8 MiB 下的页面回收、保护切换、部分解除、跨空洞错误回滚、只读目的缓冲区的管道数据保留、堆对齐与溢出、失败后旧数据保留、跨线程释放及进程隔离。每轮有两个子进程分别读取禁用页和写入只读页，父进程逐个验证 SIGSEGV 并恢复访问。首次执行在 AArch64 遇到两行预期的故障诊断，旧串口脚本把第一行当作退出状态。更新脚本要求两行诊断和有效 PID 后重新跑完全部 440 次。七个前台目标额外验证窗口耗尽、线程键绑定失败和环境更新回滚。

[解析程序](thread-inet.cc)增加本机名、地址列表、映射 IPv4、数字作用域与反查用例，共 440/440。七个目标不发 DNS 查询。两项均包含装载、完整程序和串口往返，测量期间部分测试与其他构建并行。以下为每配置 20 次中位数，单位微秒，不作内核倍率对比。

| 目标 | 核数 | 映射与堆 | 地址与解析 |
|---|---:|---:|---:|
| armv6 | 1 | 6864.65 | 9169.85 |
| armv7 | 1 | 6519.46 | 11077.58 |
| armv7 | 4 | 19911.40 | 11881.08 |
| armv7 | 8 | 11809.98 | 20010.52 |
| armv7-thumb | 1 | 6244.44 | 8254.92 |
| armv7-thumb | 4 | 8613.96 | 11287.21 |
| armv7-thumb | 8 | 12150.65 | 15034.02 |
| arm64 | 1 | 7139.10 | 8264.96 |
| arm64 | 4 | 10704.00 | 13158.23 |
| arm64 | 8 | 15614.33 | 19084.63 |
| x86 | 1 | 6816.12 | 11025.33 |
| x86 | 4 | 9406.81 | 16768.35 |
| x86 | 8 | 12458.58 | 19655.71 |
| x64 | 1 | 4618.58 | 7766.73 |
| x64 | 4 | 7177.44 | 11157.35 |
| x64 | 8 | 10061.79 | 14988.12 |
| mips | 1 | 5852.54 | 16500.27 |
| mips | 4 | 7064.42 | 10040.15 |
| mips | 8 | 18389.52 | 12260.35 |
| mipsel | 1 | 5662.75 | 7834.75 |
| mipsel | 4 | 7676.19 | 10119.81 |
| mipsel | 8 | 17856.60 | 11839.54 |

[派生回调](thread-fork.cc)、[键关联](thread-keys.cc)和[生命周期](thread-life.cc)各 66/66。前台堆替代预留表，回调超过 32 组后仍按顺序执行，空间不足时新注册返回 ENOMEM，旧注册保持有效。[卷测试](tmp-volume.cc)与五种外置卷场景合计 240/240，前台同时打开 40 个目录流，耗尽后核对 fdopendir 保留描述符，释放后重新打开。首次外置盘测试在宿主找不到 mke2fs，补齐工具路径后从头运行。字符串检查 40/40。AArch64 八兆字节单核和四核原生 POSIX 子集通过。完整回归、全裁剪构建和启动包校验均通过。

内核对照使用同一静态 musl ELF 和参考镜像，各核数交替启动五轮。首轮八核与其他任务重叠，13/56 达标。独立重测八核为 12/56，以下汇总采用重测值。单核和四核沿用首轮。这轮对照的 4 KiB 匿名映射首次读写再解除为 7.14×、8.45×、12.15×，带保护页的栈为 1.63×、1.35×、2.57×。前台七个目标的页表实现不同，AArch64 的倍率不能用于它们。共用 ELF 的分配器由 musl 提供，无法证明原生分配器倍率。

<details><summary>八架构原始耗时、SDK 切换及未计入汇总的首轮八核样本</summary>

```text
armv6 SMP=1 heap PASS ns [15820083, 7283375, 7962667, 7166083, 5442417, 8315541, 5463666, 5385333, 6128708, 7231041, 5690458, 6906167, 5403291, 6823125, 8866875, 5876083, 6944209, 5340292, 5218250, 8284625]
armv7 SMP=1 heap PASS ns [7766875, 6756167, 9283791, 8221542, 7794042, 6338709, 6384792, 6686625, 6533834, 6470333, 6530959, 6651583, 7093542, 6476583, 6498833, 6348917, 6329917, 6507959, 6352875, 6446042]
armv7 SMP=4 heap PASS ns [20671875, 20348916, 16653583, 21114666, 20019959, 27500083, 19879750, 18629416, 24452500, 18305750, 19677125, 15409584, 19943042, 20258834, 24968250, 20043333, 16805667, 15541959, 18283250, 17642584]
armv7 SMP=8 heap PASS ns [10199375, 12487791, 12355750, 11951459, 11878667, 11741292, 12399125, 12278791, 11941916, 12066875, 11908584, 12177041, 11542000, 11602625, 11724125, 11511083, 11498167, 11647917, 11586708, 11704958]
armv7-thumb SMP=1 heap PASS ns [7906125, 6547917, 6308583, 6430084, 6132833, 6558250, 6235416, 5932958, 6333542, 6183834, 6125708, 6441083, 6041209, 6253458, 6052458, 5975875, 6333625, 6091458, 5971625, 6444417]
armv7-thumb SMP=4 heap PASS ns [8760458, 8711750, 8854792, 8514375, 8828500, 8462792, 8479542, 8693042, 8494042, 8972792, 8305292, 8710625, 8275167, 9131625, 8588292, 8603916, 8381583, 8624000, 8393917, 8970292]
armv7-thumb SMP=8 heap PASS ns [10922208, 12157167, 12108292, 12429042, 12113083, 12276417, 13169083, 12096750, 12573000, 12144125, 12261458, 12359833, 12226167, 12401750, 11871584, 12126250, 11857625, 12008209, 12262375, 11988125]
arm64 SMP=1 heap PASS ns [14837167, 8579167, 7906750, 7752375, 7133959, 6029791, 7297333, 6140583, 5949458, 6938833, 9708250, 6333584, 5840916, 7805375, 7144250, 5878125, 6556250, 8036417, 7927500, 5927209]
arm64 SMP=4 heap PASS ns [12910042, 10701750, 10901792, 10212250, 10214000, 11162459, 10297167, 10288583, 10074500, 10846417, 10695541, 10345834, 9997917, 10567709, 10706250, 12001375, 15838500, 17973750, 19350666, 14995000]
arm64 SMP=8 heap PASS ns [18579625, 17436500, 18152875, 19203166, 17944541, 15601417, 15627250, 16180292, 15145667, 16102958, 15396958, 15704292, 15227625, 15496792, 15552625, 15461625, 15545875, 15645708, 15539792, 15496125]
x86 SMP=1 heap PASS ns [8722375, 6866583, 6663583, 7118333, 6775292, 6815166, 6623583, 6658541, 6583209, 6681125, 6895958, 6809166, 6817083, 6630292, 6865291, 7170292, 6788833, 7014042, 6845750, 6851875]
x86 SMP=4 heap PASS ns [9922417, 9277417, 9678167, 9745667, 9176500, 9363209, 9509167, 9575541, 9891708, 11114334, 9325292, 9074959, 9410208, 9120000, 9384042, 9563292, 9244042, 9403417, 9366000, 9433750]
x86 SMP=8 heap PASS ns [10095041, 12382542, 12583125, 12324875, 12417334, 12134375, 12518291, 11890667, 12822583, 12970542, 12876042, 12632334, 12219584, 12543667, 12634750, 12241208, 12757166, 12470042, 12447125, 12381166]
x64 SMP=1 heap PASS ns [7071416, 4671709, 4619333, 4423833, 4462583, 4819375, 4661833, 4500875, 4475541, 4802333, 4441625, 4460666, 4639125, 4636709, 4617834, 4537625, 4714375, 4511834, 4640542, 4531417]
x64 SMP=4 heap PASS ns [8456417, 7282000, 7083459, 7028166, 7287334, 6820792, 7250333, 7189416, 7129375, 7389791, 6811167, 7361917, 7059333, 7165459, 7285750, 7139541, 7454000, 7131500, 7306541, 7042833]
x64 SMP=8 heap PASS ns [8608333, 9945750, 9779458, 10081584, 10720416, 10293916, 10181000, 10247917, 9930500, 10295500, 10115167, 9938709, 9892833, 10062167, 10007292, 9691916, 10061417, 9890042, 10215250, 10166333]
mips SMP=1 heap PASS ns [17868792, 6573167, 5854875, 7878917, 6442000, 5964708, 6210333, 5749042, 5850208, 6061458, 5836750, 5753041, 6057167, 5676084, 5715708, 5829750, 5846625, 5715125, 5889917, 5677791]
mips SMP=4 heap PASS ns [19196542, 6678459, 7701375, 6640458, 7405834, 7650125, 6626667, 8799333, 6508375, 7693209, 6933375, 7354875, 6859084, 8533042, 6633625, 8395667, 6732417, 7093459, 7035375, 6760500]
mips SMP=8 heap PASS ns [24632042, 18382334, 18243834, 17789875, 18133917, 18287000, 18315625, 18052625, 18175833, 18399458, 19756459, 18396708, 17745333, 19130292, 19321458, 17709458, 19203833, 18437708, 18945167, 21899750]
mipsel SMP=1 heap PASS ns [17308208, 5490583, 5726000, 5617042, 5949125, 5655041, 5528792, 5600875, 5941417, 5633250, 5809042, 5670458, 5550000, 5807834, 5928125, 5564250, 5904875, 5622917, 5483917, 5713875]
mipsel SMP=4 heap PASS ns [19634250, 7828209, 6766417, 6609708, 9067625, 7252875, 8837250, 6544542, 7213250, 6812292, 6730250, 7745917, 7606458, 8180041, 7597292, 8744125, 7577417, 7997709, 7894417, 8212500]
mipsel SMP=8 heap PASS ns [19777792, 17628292, 18603875, 18113125, 18149750, 17660000, 18131417, 18276250, 16072542, 16406625, 17774833, 17881333, 17695250, 18010500, 18133083, 17614791, 17831875, 18475125, 17530459, 16438667]
armv6 SMP=1 inet PASS ns [7980250, 7036834, 10200000, 7735834, 9766042, 7804667, 7903542, 7061292, 9961584, 11860834, 9310084, 9770166, 9065958, 9273750, 6554458, 8765583, 8145125, 9574500, 9407000, 10146917]
armv7 SMP=1 inet PASS ns [8436834, 14977875, 11478208, 11127208, 9647584, 10287166, 13620625, 8969500, 9114417, 12912750, 13584708, 11027958, 8149875, 11281792, 12509042, 13283250, 8636333, 11568000, 8221291, 10266875]
armv7 SMP=4 inet PASS ns [6995417, 12004000, 11845667, 11306917, 11528333, 11642833, 11363250, 11460709, 11464708, 11193166, 11935709, 12068083, 12283208, 11605250, 12113917, 12135292, 12074458, 13033625, 12189250, 11916500]
armv7 SMP=8 inet PASS ns [15291916, 18293000, 18072167, 26074750, 19170083, 20505625, 20048167, 17433042, 24198250, 19193583, 19202000, 23777875, 19981542, 18620333, 21687750, 21350209, 16873834, 20248416, 20039500, 20443417]
armv7-thumb SMP=1 inet PASS ns [6625667, 8503875, 8610834, 8237084, 8347708, 8619666, 9094666, 8044500, 7979375, 7813375, 8553792, 8272750, 8174709, 8070792, 7880792, 13096458, 8135250, 8320583, 7997083, 8281875]
armv7-thumb SMP=4 inet PASS ns [7211417, 11437833, 11350125, 11263666, 11231791, 11482209, 11288875, 11167625, 11365125, 11285542, 11213667, 11275959, 11372125, 11607959, 11424792, 11778166, 11515042, 11158125, 11180125, 11020083]
armv7-thumb SMP=8 inet PASS ns [7893000, 15086625, 14824666, 14825417, 14803583, 14598166, 14476416, 14932875, 15045167, 15022875, 14954958, 14949750, 15167500, 15238334, 15658333, 15301000, 15619083, 15928041, 15201709, 15484417]
arm64 SMP=1 inet PASS ns [8114459, 8146458, 8163917, 7953708, 7976708, 7926958, 8356834, 8510125, 10345333, 8164333, 8133792, 8244875, 9048541, 8422042, 8419084, 8660834, 8285042, 8453459, 8120292, 8734667]
arm64 SMP=4 inet PASS ns [11272667, 13300125, 14048417, 13926000, 13623834, 13421875, 13940833, 13765583, 13762916, 15168542, 13466625, 13016333, 12687833, 12825000, 12946917, 12372917, 12512916, 12569958, 12641583, 10619042]
arm64 SMP=8 inet PASS ns [11828458, 19872708, 19598000, 19114459, 18775042, 15568166, 18865208, 19872042, 19271125, 19054792, 18727500, 19254792, 16606208, 19378292, 19638500, 15403958, 19160333, 19028917, 19492500, 15975167]
x86 SMP=1 inet PASS ns [15543875, 9731375, 12308916, 11636875, 9660125, 12566458, 9140000, 10005834, 9793167, 11194584, 13781417, 11951209, 10115458, 10804583, 12552792, 14706167, 10287833, 9933750, 12865833, 10856083]
x86 SMP=4 inet PASS ns [13391333, 15560042, 14748791, 20603250, 17688041, 17083708, 16202542, 16625792, 15247750, 14110375, 22740875, 15808000, 17287959, 17544000, 15123958, 16736166, 18320750, 19589792, 17653375, 16800541]
x86 SMP=8 inet PASS ns [13343875, 24124084, 23937792, 21020833, 23364625, 22432000, 19727375, 17861125, 18471541, 18283167, 22466708, 22756792, 21968792, 20214708, 19584042, 17866250, 16931250, 17090333, 17645959, 17913750]
x64 SMP=1 inet PASS ns [7744625, 7664084, 7567875, 7437708, 7347708, 8529375, 7752084, 7835334, 7660667, 8022833, 7694375, 7950542, 7636583, 7899375, 7519083, 7957125, 7781375, 7903667, 7801292, 7787083]
x64 SMP=4 inet PASS ns [8767000, 12243667, 11700125, 13435167, 11303917, 11112333, 12838375, 11076458, 11463792, 11307083, 11202375, 11287208, 11072375, 11282958, 10885417, 11098958, 10940416, 11055750, 11038792, 10730792]
x64 SMP=8 inet PASS ns [9543750, 15601250, 15216959, 15367041, 15081209, 14999792, 15128916, 14965542, 14871917, 14972792, 14967084, 14929208, 15073708, 14892125, 15092625, 15133417, 15092166, 14976458, 14911542, 14962667]
mips SMP=1 inet PASS ns [17969083, 9100667, 32808875, 34974334, 38792833, 22089250, 23944667, 20183291, 16810541, 16006083, 19224250, 10965167, 12116625, 15615084, 20425750, 15899583, 16101291, 15131667, 16190000, 13714875]
mips SMP=4 inet PASS ns [19381625, 10107875, 10415208, 10562709, 9941834, 8678167, 9793708, 8907000, 10234542, 9972417, 10118041, 10112750, 10280458, 10277417, 10485458, 8866000, 8778000, 8733792, 9681875, 8835958]
mips SMP=8 inet PASS ns [15829791, 11986459, 11094666, 16295333, 14747000, 11272750, 17761167, 15813875, 11149625, 16779583, 15792792, 11386792, 9930000, 9900208, 10433000, 12255917, 16187000, 15997333, 11259416, 12264792]
mipsel SMP=1 inet PASS ns [17529458, 7821792, 8033875, 7843334, 8245541, 7636875, 8046333, 7663875, 7771833, 7563167, 7797208, 8052750, 7987125, 8049625, 7811209, 7835083, 7603750, 7939625, 7703125, 7834417]
mipsel SMP=4 inet PASS ns [19597208, 9565459, 8770458, 9205917, 10190458, 10418041, 10238333, 10406042, 10378292, 10052375, 10008750, 10266584, 10152959, 10344041, 10189333, 10086667, 9103458, 9075167, 9318000, 10053208]
mipsel SMP=8 inet PASS ns [9179083, 9848125, 15036250, 10250667, 14796583, 14959084, 11369625, 12176375, 10998833, 11967875, 11955458, 10203958, 15929334, 9821959, 15562625, 9733084, 15069500, 14862958, 11308708, 11723625]
armv6 SMP=1 keys PASS ns [4842708, 3264708, 3121500]
armv7 SMP=1 keys PASS ns [4612625, 3587084, 3416833]
armv7 SMP=4 keys PASS ns [5661625, 5121459, 4820750]
armv7 SMP=8 keys PASS ns [6638750, 6839834, 6445750]
armv7-thumb SMP=1 keys PASS ns [4906625, 3631417, 3581041]
armv7-thumb SMP=4 keys PASS ns [7838416, 5391125, 5465084]
armv7-thumb SMP=8 keys PASS ns [7520541, 7218250, 7145791]
arm64 SMP=1 keys PASS ns [6773667, 4095875, 3996666]
arm64 SMP=4 keys PASS ns [8685291, 6588709, 6831250]
arm64 SMP=8 keys PASS ns [10163791, 9662584, 9682792]
x86 SMP=1 keys PASS ns [5799458, 3944500, 3867833]
x86 SMP=4 keys PASS ns [6508208, 5213791, 5150125]
x86 SMP=8 keys PASS ns [6718334, 6743750, 6722167]
x64 SMP=1 keys PASS ns [5013875, 3042042, 2800333]
x64 SMP=4 keys PASS ns [6387833, 4476375, 4303208]
x64 SMP=8 keys PASS ns [6308667, 6755291, 5908208]
mips SMP=1 keys PASS ns [18423542, 3571167, 3604625]
mips SMP=4 keys PASS ns [19046333, 8274667, 7165208]
mips SMP=8 keys PASS ns [13964917, 12770292, 12417917]
mipsel SMP=1 keys PASS ns [15716500, 3672500, 3868458]
mipsel SMP=4 keys PASS ns [18615792, 5585916, 5399500]
mipsel SMP=8 keys PASS ns [13747833, 9334458, 11171041]
armv6 SMP=1 fork PASS ns [4709250, 2690708, 2336375]
armv7 SMP=1 fork PASS ns [4397334, 2921500, 2577875]
armv7 SMP=4 fork PASS ns [8159084, 5202708, 3418125]
armv7 SMP=8 fork PASS ns [6095666, 4636333, 4477375]
armv7-thumb SMP=1 fork PASS ns [4715417, 2663666, 2460375]
armv7-thumb SMP=4 fork PASS ns [5329958, 3314917, 3136958]
armv7-thumb SMP=8 fork PASS ns [6148959, 4545708, 4190084]
arm64 SMP=1 fork PASS ns [6425959, 3116166, 3140000]
arm64 SMP=4 fork PASS ns [8031750, 4914583, 4950833]
arm64 SMP=8 fork PASS ns [9932542, 7263417, 7164375]
x86 SMP=1 fork PASS ns [5504416, 2880416, 2902875]
x86 SMP=4 fork PASS ns [6496750, 3813500, 3639750]
x86 SMP=8 fork PASS ns [6975416, 4829000, 4723167]
x64 SMP=1 fork PASS ns [5167000, 2119792, 2140833]
x64 SMP=4 fork PASS ns [5896125, 2955209, 2822625]
x64 SMP=8 fork PASS ns [6286667, 4053417, 3901916]
mips SMP=1 fork PASS ns [15346041, 2386709, 2435333]
mips SMP=4 fork PASS ns [17426917, 4790583, 4759958]
mips SMP=8 fork PASS ns [11016209, 6387792, 5932959]
mipsel SMP=1 fork PASS ns [14958417, 2287041, 2353500]
mipsel SMP=4 fork PASS ns [17096083, 4633208, 4698958]
mipsel SMP=8 fork PASS ns [10806917, 5874375, 5904417]
armv6 SMP=1 lifecycle PASS ns [7115250, 4429750, 3990584]
armv7 SMP=1 lifecycle PASS ns [7320083, 5284792, 4902917]
armv7 SMP=4 lifecycle PASS ns [16210250, 13592458, 12082125]
armv7 SMP=8 lifecycle PASS ns [20725167, 21475375, 18761834]
armv7-thumb SMP=1 lifecycle PASS ns [11112083, 7797583, 6883625]
armv7-thumb SMP=4 lifecycle PASS ns [18852166, 13999833, 15487667]
armv7-thumb SMP=8 lifecycle PASS ns [20018125, 19794583, 18658000]
arm64 SMP=1 lifecycle PASS ns [13694708, 10866917, 10688166]
arm64 SMP=4 lifecycle PASS ns [35319250, 29132167, 22747083]
arm64 SMP=8 lifecycle PASS ns [35632542, 35201208, 34623791]
x86 SMP=1 lifecycle PASS ns [10928542, 7888041, 6151875]
x86 SMP=4 lifecycle PASS ns [10819500, 8291292, 7726292]
x86 SMP=8 lifecycle PASS ns [10823083, 10208916, 10077625]
x64 SMP=1 lifecycle PASS ns [7573917, 4103209, 3844541]
x64 SMP=4 lifecycle PASS ns [9696750, 6673959, 6375042]
x64 SMP=8 lifecycle PASS ns [10771209, 9457625, 9904250]
mips SMP=1 lifecycle PASS ns [22623084, 7895834, 5530000]
mips SMP=4 lifecycle PASS ns [22613333, 7895625, 10629792]
mips SMP=8 lifecycle PASS ns [24583459, 12304791, 14973459]
mipsel SMP=1 lifecycle PASS ns [17878875, 4452333, 4271375]
mipsel SMP=4 lifecycle PASS ns [20771542, 8365000, 11129250]
mipsel SMP=8 lifecycle PASS ns [18806791, 15083917, 15498834]
armv6 tmpfs PASS ns [7748500, 4093708, 4080000, 3812541, 3907833]
armv6 ext2 PASS ns [11960333, 9040875, 8567208, 8726875, 8614833]
armv6 exfat PASS ns [10108166, 6973916, 6549750, 6478334, 6439334]
armv6 exfat-chain PASS ns [10822459, 7561958, 7415291, 7553333, 7287167]
armv6 ext4 PASS ns [11352541, 8781334, 7983792, 7972166, 7857917]
armv6 fat32 PASS ns [6738500, 4164875, 3752500, 3708000, 3696208]
armv7 tmpfs PASS ns [8073709, 5993625, 5832833, 5429709, 5342709]
armv7 ext2 PASS ns [11403583, 9108334, 8833041, 8830625, 9118708]
armv7 exfat PASS ns [10352250, 7561625, 6885584, 6863167, 6632167]
armv7 exfat-chain PASS ns [10137500, 7687666, 7363625, 7719250, 7489708]
armv7 ext4 PASS ns [11255292, 8019125, 7976791, 7993208, 7869250]
armv7 fat32 PASS ns [7298375, 4696958, 5646584, 5886792, 4349209]
armv7-thumb tmpfs PASS ns [8970584, 6169959, 5504667, 6175416, 5452416]
armv7-thumb ext2 PASS ns [11747458, 9070875, 8691417, 8631042, 8841208]
armv7-thumb exfat PASS ns [9392792, 6807250, 6657917, 6638500, 6467042]
armv7-thumb exfat-chain PASS ns [10411166, 7584459, 7362541, 7352167, 7295084]
armv7-thumb ext4 PASS ns [10705625, 8257000, 7935667, 7921708, 7810000]
armv7-thumb fat32 PASS ns [6804875, 3883458, 3782042, 3777500, 3654042]
arm64 tmpfs PASS ns [8215792, 4912125, 4451834, 4389375, 4390291]
arm64 ext2 PASS ns [8543750, 3893500, 3782541, 4127042, 3598083]
arm64 exfat PASS ns [8209958, 3974500, 3429833, 3554959, 5115250]
arm64 exfat-chain PASS ns [11406750, 6889792, 6900917, 5772042, 5033875]
arm64 ext4 PASS ns [9781542, 7016209, 8758000, 7579583, 5650458]
arm64 fat32 PASS ns [7036959, 4206958, 4031375, 4060542, 4686208]
x86 tmpfs PASS ns [13884375, 10537959, 9743083, 10522000, 7866125]
x86 ext2 PASS ns [17475042, 10432917, 12402833, 10699084, 14277167]
x86 exfat PASS ns [21128334, 11249750, 9706791, 14833625, 12043000]
x86 exfat-chain PASS ns [15901625, 9984042, 9995709, 9529042, 17849000]
x86 ext4 PASS ns [23372625, 14800417, 16648875, 16333916, 15066333]
x86 fat32 PASS ns [10219417, 5874792, 5505583, 5782416, 5408833]
x64 tmpfs PASS ns [12112875, 11633208, 10423750, 9798292, 7381167]
x64 ext2 PASS ns [15755625, 11070125, 11553666, 14364583, 10821917]
x64 exfat PASS ns [16221375, 8918916, 8774125, 9905292, 11413208]
x64 exfat-chain PASS ns [21375375, 11904083, 15767958, 11000959, 11261667]
x64 ext4 PASS ns [21789500, 16541208, 14491166, 10647209, 10507208]
x64 fat32 PASS ns [8744666, 6118375, 5567666, 5437958, 6064708]
mips tmpfs PASS ns [22405834, 10918875, 10219042, 8876500, 5869791]
mips ext2 PASS ns [25226209, 11417416, 12345416, 11270833, 11761917]
mips exfat PASS ns [26499709, 9897333, 9692583, 10431291, 9375500]
mips exfat-chain PASS ns [26298000, 9515291, 11698500, 11314208, 9709541]
mips ext4 PASS ns [25719875, 10816167, 11007459, 12156292, 10975875]
mips fat32 PASS ns [20316625, 5649084, 6257250, 6796708, 5805125]
mipsel tmpfs PASS ns [24519875, 9992041, 5625084, 7982166, 8284791]
mipsel ext2 PASS ns [23695541, 10391125, 10146250, 10158167, 10325667]
mipsel exfat PASS ns [24081125, 8713292, 8137917, 7826375, 7839416]
mipsel exfat-chain PASS ns [22008625, 7879125, 8250625, 9536542, 10137917]
mipsel ext4 PASS ns [24590875, 11603334, 11787917, 11261542, 12543750]
mipsel fat32 PASS ns [17738166, 4766209, 4224791, 4152625, 4074792]
armv6 strings PASS ns [7640917, 7788250, 7769333, 7455708, 7647375]
armv7 strings PASS ns [8597250, 10438917, 10326333, 10388875, 9937958]
armv7-thumb strings PASS ns [10167042, 9999792, 10136625, 10238208, 9509750]
arm64 strings PASS ns [7431167, 9582083, 8851208, 8452000, 8689292]
x86 strings PASS ns [8651500, 11174250, 14260292, 15231792, 10604208]
x64 strings PASS ns [8632084, 9509667, 9141041, 9206417, 8919042]
mips strings PASS ns [34051500, 37687917, 13396875, 17282167, 70869750]
mipsel strings PASS ns [18520084, 10114625, 9931250, 9296708, 10027208]
armv6 network off PASS
armv7 network off PASS
armv7-thumb network off PASS
arm64 network off PASS
x86 network off PASS
x64 network off PASS
mips network off PASS
mipsel network off PASS
armv6 network on PASS
armv7 network on PASS
armv7-thumb network on PASS
arm64 network on PASS
x86 network on PASS
x64 network on PASS
mips network on PASS
mipsel network on PASS
armv6: common=267/384 missing=117 extra=0
armv6: index-names=262/1227 unmatched=965 (symbol comparison only)
armv7: common=267/384 missing=117 extra=0
armv7: index-names=262/1227 unmatched=965 (symbol comparison only)
armv7-thumb: common=267/384 missing=117 extra=0
armv7-thumb: index-names=262/1227 unmatched=965 (symbol comparison only)
arm64: common=384/384 missing=0 extra=0
arm64: index-names=352/1227 unmatched=875 (symbol comparison only)
x86: common=267/384 missing=117 extra=0
x86: index-names=262/1227 unmatched=965 (symbol comparison only)
x64: common=267/384 missing=117 extra=0
x64: index-names=262/1227 unmatched=965 (symbol comparison only)
mips: common=267/384 missing=117 extra=0
mips: index-names=262/1227 unmatched=965 (symbol comparison only)
mipsel: common=267/384 missing=117 extra=0
mipsel: index-names=262/1227 unmatched=965 (symbol comparison only)

Configuration: 8 vCPUs, 128 MiB, GICv3
Reference [59, 72769, 5897, 7183, 7638, 46156, 8656, 8802, 8738, 3628, 520424, 11822, 11818, 939187, 54965, 2347, 41526, 3264, 4001496, 194406, 3734504, 224688, 12086, 41848, 18906, 1015000, 5740, 4937, 4326, 5910, 26514, 2062, 2640, 4796, 46328, 22265, 52734, 5429, 27562, 11730, 16072, 29840, 52209, 12722, 9839, 13184, 7938, 3447, 25949, 16968, 276626, 48781, 1321765, 1316126, 217750, 41750, 1506748]
MiniOS [59, 5031, 4648, 5791, 5888, 21277, 5055, 5118, 5096, 2117, 204686, 8726, 8299, 348937, 11909, 1677, 28626, 2949, 4284000, 63953, 2636000, 79937, 3875, 10125, 77281, 537000, 5176, 1875, 3935, 4312, 4307, 906, 1000, 1890, 10703, 13734, 3375, 3960, 16765, 8289, 5896, 8311, 11075, 6726, 8574, 8251, 4050, 3422, 3486, 15422, 602000, 9562, 3500, 927250, 467626, 25312, 2267752]
MiniOS [60, 5179, 4870, 6067, 6101, 22712, 5238, 5070, 5029, 2149, 206879, 8930, 8523, 351125, 12310, 1620, 34946, 2886, 4164496, 62656, 2603000, 82688, 3976, 10633, 74969, 532752, 5193, 1890, 4021, 4462, 4460, 922, 1015, 1906, 11312, 14187, 3484, 4097, 17015, 8559, 6046, 8568, 11294, 6880, 8620, 8604, 4195, 3496, 3614, 16078, 597126, 10125, 3640, 944376, 463124, 25812, 2227000]
Reference [58, 71435, 5842, 7002, 7372, 46360, 8247, 8484, 8328, 3657, 534936, 11422, 11431, 805875, 56774, 2453, 41114, 3286, 4069000, 193093, 3655504, 215750, 11789, 43138, 17968, 966500, 5706, 4656, 4208, 5668, 27592, 2000, 2531, 4593, 42953, 21625, 49406, 5140, 25828, 11183, 15450, 29145, 49814, 11840, 9554, 12049, 7280, 3310, 23864, 16460, 272750, 48062, 1285515, 1106000, 231750, 43750, 1449000]
Reference [60, 74238, 6088, 7390, 7761, 40352, 8727, 9064, 8875, 4199, 586148, 12204, 12138, 955375, 63345, 3266, 42227, 3803, 4481000, 195734, 4030000, 220938, 13109, 41008, 19562, 1165248, 6489, 4781, 4267, 5870, 26121, 2062, 2672, 4797, 49171, 24281, 53656, 5308, 27218, 11805, 16912, 30492, 53362, 12480, 9946, 12724, 7606, 3466, 25925, 17228, 269750, 49875, 1283515, 1063876, 238000, 43468, 1426500]
MiniOS [62, 5172, 4812, 6041, 6180, 22292, 4986, 4958, 4976, 2187, 203832, 9112, 8653, 374438, 9083, 1643, 34982, 2847, 4116504, 64828, 2569496, 84188, 3906, 10558, 78812, 506252, 5277, 1890, 4008, 4539, 4578, 922, 984, 1906, 10828, 13906, 3515, 4203, 17218, 8549, 6108, 8669, 11692, 6835, 8658, 8644, 4216, 3461, 3598, 15862, 606000, 10094, 3656, 951500, 465126, 25781, 2222248]
MiniOS [59, 5026, 4621, 5888, 5888, 57095, 5100, 5074, 5142, 2145, 204930, 8552, 8238, 356063, 12162, 1687, 34443, 2903, 4070496, 64703, 2627504, 79438, 3890, 10334, 74468, 524248, 5259, 1859, 3978, 4414, 4282, 906, 984, 1906, 10578, 13671, 3406, 3968, 16843, 8296, 5968, 8524, 11236, 6718, 8464, 8597, 4108, 3448, 3585, 17101, 501376, 9719, 3625, 815626, 466876, 25656, 2388500]
Reference [72, 105216, 13726, 29354, 14030, 43644, 8566, 8781, 8692, 4157, 534138, 11682, 11724, 857375, 61795, 3202, 40665, 3818, 4317000, 207718, 3991504, 230563, 12000, 41482, 18406, 869000, 7897, 16968, 9864, 14322, 72982, 5062, 7250, 16125, 214687, 60281, 301656, 17332, 73703, 26412, 42232, 107856, 53114, 12066, 9660, 12428, 7470, 3331, 24781, 17325, 282876, 45562, 1286656, 970500, 214126, 40969, 1420752]
Reference [59, 194090, 5708, 7045, 7557, 46085, 8336, 9181, 8394, 4318, 521862, 11519, 11408, 861313, 63462, 3145, 42540, 3714, 4588496, 208359, 3815000, 223875, 12671, 41325, 22219, 1134752, 7026, 16359, 10898, 13182, 70162, 5703, 7328, 17000, 100421, 75375, 209265, 16175, 93000, 27485, 16456, 28539, 50421, 11922, 9632, 12148, 7466, 3346, 24527, 16883, 305250, 41781, 1284671, 969624, 217624, 39969, 1452752]
MiniOS [60, 5261, 4734, 6072, 5980, 44722, 5189, 5264, 5835, 2585, 319884, 8886, 8413, 349813, 10754, 2284, 33030, 3239, 4059000, 63297, 2526000, 82063, 3906, 10324, 76093, 509252, 5602, 1906, 4003, 4382, 4354, 922, 1000, 1906, 10718, 13625, 3375, 4011, 16937, 8386, 6012, 8532, 11672, 7000, 8852, 8438, 4122, 3470, 3605, 15634, 572750, 9719, 3546, 931876, 471250, 25187, 2348500]
Kernel workloads meeting 3x: 13/56
MiniOS 1 vCPU 8 MiB (excluded from ratios): [53, 5526, 10470, 5743, 5816, 14170, 10440, 10946, 10941, 1917, 46852, 8249, 8044, 134375, 4862, 2024, 12165, 2812, 1243496, 28093, 1042000, 76938, 3632, 9507, 40437, 185500, 3600, 1906, 3834, 4200, 4161, 922, 1015, 1937, 10343, 13125, 3297, 3859, 16640, 7908, 5705, 8350, 10991, 6469, 8083, 7906, 3902, 3158, 3336, 14622, 352000, 8937, 3359, 482626, 352000, 23750, 1054748]
```

</details>

## 网络地址与服务数据库

在 components/minios 下运行以下命令。标准索引下载地址和摘要见[兼容缺口](../../components/minios/POSIX-GAPS.md#标准索引核对)。

```sh
python3 ../../benchmark/minios/thread-life.py --program inet --repeat 20
python3 ../../benchmark/minios/sdk-parity.py --check-network --index /path/to/functions.html --group-missing
clang++ -std=c++20 -O2 -fsanitize=undefined -fno-sanitize-recover=all -I. user/inet.cc ../../benchmark/minios/inet-roundtrip.cc -o build/inet-roundtrip
build/inet-roundtrip
python3 ../../benchmark/minios/posix-conformance.py
python3 ../../benchmark/minios/smoke.py --timeout 25
```

[主机检查](inet-roundtrip.cc)用 UBSan 验证 IPv4 与 IPv6 各 65536 组往返、精确长度和短一字节失败，含 IPv6 的全部零字段分布。[原生测试](thread-inet.cc)每次创建十个线程，每个线程申请一个协议记录并做 32 组 IPv6 往返。六条记录必须各返回一次。包含 C17 声明检查和 C++20 链接。八架构网络开关分别在同一构建目录关闭和恢复，核对 18 个函数及两个 IPv6 地址对象。八架构启动包和完整回归通过。

首次要求同时保留十个未回收线程，AArch64 通过 15 次，七个前台架构共 95 次在创建阶段退出 82。改为在至少三个线程尚未收集时允许 EAGAIN，验证未发布线程标识，回收一个线程后重试同一任务。未提高栈容量，也未将十线程同时驻留算作通过。补充 IPv6 宏后重新测得 440/440。

每格是 8 MiB QEMU 中 20 次命令往返的中位数，单位微秒。计时包括串口、装载、验证、创建与回收。ARMv6 仅单核。这些测试使用原生用户库，没有修改内核路径，不能据此给出内核倍率。

| 架构 | 单核 | 四核 | 八核 |
|---|---:|---:|---:|
| armv6 | 4205.23 | 不适用 | 不适用 |
| armv7 | 5229.00 | 7113.69 | 10157.44 |
| armv7-thumb | 4717.23 | 6668.88 | 9307.15 |
| arm64 | 6013.10 | 8704.81 | 12892.44 |
| x86 | 5875.75 | 7893.33 | 10515.48 |
| x64 | 4430.46 | 6576.23 | 9363.23 |
| mips | 4708.50 | 6111.81 | 8030.60 |
| mipsel | 4873.81 | 6192.77 | 7026.23 |

<details><summary>程序全程纳秒样本、开关和索引核对</summary>

```text
armv6 SMP=1 inet PASS ns [4863042, 4418250, 4254292, 4051417, 4131167, 4095542, 4012750, 3913458, 3927458, 4317041, 4751375, 4200917, 4078250, 4154791, 4793166, 4209542, 4496166, 6687666, 4358125, 4039625]
armv7 SMP=1 inet PASS ns [5035208, 5673167, 5244083, 5052291, 5150334, 5256375, 5125417, 5309875, 5938709, 5145875, 5221084, 5297500, 5265583, 5236916, 5294458, 5077125, 5214708, 5125500, 5318583, 5129625]
armv7 SMP=4 inet PASS ns [5661083, 7397333, 6979000, 7109750, 6944958, 6942375, 6822000, 6950375, 7035375, 7140542, 7303375, 7245166, 7345709, 7141958, 7301500, 7302583, 7138875, 7035084, 6917500, 7117625]
armv7 SMP=8 inet PASS ns [7014375, 10174958, 9917542, 9743500, 10159500, 10269000, 10050042, 10375000, 10139875, 10060959, 10155375, 10182167, 10170375, 10334208, 10144666, 10416042, 10052500, 10279792, 10270042, 10113209]
armv7-thumb SMP=1 inet PASS ns [4882042, 5066166, 4824584, 4790458, 4886959, 4747959, 4755250, 4702417, 4761083, 4766208, 4616583, 4699459, 4695792, 4618083, 4732042, 4647833, 4614417, 4665000, 4644625, 4625375]
armv7-thumb SMP=4 inet PASS ns [5484459, 6945750, 6685583, 6633417, 6678875, 6685167, 6676417, 6568084, 6868875, 6661334, 6713291, 6479708, 6737125, 6694000, 6638208, 6544542, 6484667, 6637625, 6437208, 6737458]
armv7-thumb SMP=8 inet PASS ns [6731666, 9714875, 9361584, 9590042, 9204000, 9281792, 9039958, 9487291, 9197500, 9418875, 9502417, 8991667, 9147375, 9290041, 9351875, 9369083, 9384667, 9324250, 9288500, 9207250]
arm64 SMP=1 inet PASS ns [6250875, 5634209, 6024041, 7720875, 9499584, 8163208, 6243250, 6038875, 5969834, 5902250, 6532500, 6002167, 6047959, 5766375, 6390416, 5972708, 5725417, 5769125, 5887750, 5722583]
arm64 SMP=4 inet PASS ns [8035541, 8899458, 8838875, 8673375, 8834125, 8551667, 8818084, 8475584, 8717708, 9186750, 9319833, 8917542, 8668875, 8626500, 8701375, 8563583, 8718208, 8708250, 8538959, 8657916]
arm64 SMP=8 inet PASS ns [9968292, 13090792, 13327417, 13162417, 12660708, 13233292, 12871041, 12907958, 13041750, 12944375, 13388375, 12772708, 12710209, 12857125, 12728708, 12828709, 12974792, 12876917, 12770166, 13010166]
x86 SMP=1 inet PASS ns [5857167, 5955750, 6003542, 5927792, 5881625, 5869875, 5846291, 5828667, 5751458, 5742250, 5835208, 5749250, 6025000, 6179542, 6112000, 5849416, 6096875, 5932417, 6082375, 5856916]
x86 SMP=4 inet PASS ns [6321459, 7956583, 7912125, 7975500, 7807000, 7924334, 7858292, 7855958, 7878375, 8040792, 7699375, 7818584, 7918500, 7969208, 7908292, 7913334, 7693916, 7857833, 7960791, 7707292]
x86 SMP=8 inet PASS ns [6706916, 10434959, 10514375, 10419125, 10487958, 10585750, 10486375, 10672542, 10608000, 10648083, 10628833, 10733125, 10461583, 10647208, 10440500, 10516584, 10365125, 10568708, 10481125, 10655167]
x64 SMP=1 inet PASS ns [5351417, 4612000, 4519666, 4434292, 4470667, 4477625, 4422375, 4426625, 4411916, 4460042, 4290209, 4419542, 4303917, 4268917, 4335375, 4564417, 4326709, 4438750, 4341167, 4435417]
x64 SMP=4 inet PASS ns [6080625, 6694333, 6705458, 6749459, 6745792, 6582167, 6485750, 6686125, 6537875, 6570292, 6532250, 6597542, 6612250, 6566916, 6443917, 6637584, 6353583, 6518042, 6451042, 6639417]
x64 SMP=8 inet PASS ns [6259917, 9533292, 9331834, 9185875, 9658416, 9776542, 9353000, 9485833, 9246791, 9338375, 9434791, 9448958, 9196375, 9309417, 9480583, 9441709, 9373458, 9344667, 9288416, 9481417]
mips SMP=1 inet PASS ns [15442833, 4781833, 4783291, 4689959, 4657916, 4599000, 4717750, 4644042, 4757041, 4758209, 4699250, 4581417, 4642083, 4617333, 4642584, 4754875, 4662666, 4743750, 4753625, 4914791]
mips SMP=4 inet PASS ns [17437375, 5728542, 6031166, 6232917, 5975083, 6116750, 6071584, 6090250, 6012208, 6152416, 6052041, 6056375, 6159958, 6106875, 6414250, 6050750, 6197500, 6367042, 6199375, 6333459]
mips SMP=8 inet PASS ns [8523375, 7214625, 8181750, 7761334, 12061709, 12060917, 7443708, 7219084, 8119292, 7206750, 7188250, 8668333, 11837917, 7093541, 7339833, 8946375, 7941916, 8509750, 7602334, 12242875]
mipsel SMP=1 inet PASS ns [15592042, 5038416, 4909000, 5043375, 4784958, 4852708, 4784458, 4916167, 4774459, 4894917, 4828250, 4830458, 5006584, 4919209, 4928500, 4838084, 4849834, 4769708, 5021125, 4757792]
mipsel SMP=4 inet PASS ns [17439500, 5856667, 6077875, 6166959, 6258333, 6203292, 7336292, 7722500, 7617000, 6309834, 5930000, 6315375, 6165541, 6074167, 6199958, 6106833, 6185583, 6116542, 6083000, 7251250]
mipsel SMP=8 inet PASS ns [8378250, 7112208, 8519083, 8227667, 6776667, 6887666, 7136292, 10659125, 6826000, 6978083, 7094083, 6793292, 7073208, 7015375, 7037083, 6904709, 6939333, 6807875, 6906459, 7045125]
armv6 network off PASS
armv7 network off PASS
armv7-thumb network off PASS
arm64 network off PASS
x86 network off PASS
x64 network off PASS
mips network off PASS
mipsel network off PASS
armv6 network on PASS
armv7 network on PASS
armv7-thumb network on PASS
arm64 network on PASS
x86 network on PASS
x64 network on PASS
mips network on PASS
mipsel network on PASS
armv6: common=248/384 missing=136 extra=0
armv6: index-names=244/1227 unmatched=983 (symbol comparison only)
armv7: common=248/384 missing=136 extra=0
armv7: index-names=244/1227 unmatched=983 (symbol comparison only)
armv7-thumb: common=248/384 missing=136 extra=0
armv7-thumb: index-names=244/1227 unmatched=983 (symbol comparison only)
arm64: common=384/384 missing=0 extra=0
arm64: index-names=352/1227 unmatched=875 (symbol comparison only)
x86: common=248/384 missing=136 extra=0
x86: index-names=244/1227 unmatched=983 (symbol comparison only)
x64: common=248/384 missing=136 extra=0
x64: index-names=244/1227 unmatched=983 (symbol comparison only)
mips: common=248/384 missing=136 extra=0
mips: index-names=244/1227 unmatched=983 (symbol comparison only)
mipsel: common=248/384 missing=136 extra=0
mipsel: index-names=244/1227 unmatched=983 (symbol comparison only)
```

</details>

## 程序替换与派生启动

[调用方](thread-exec.cc)与[接收程序](exec-receiver.cc)分别链接。每轮先检查 ENOENT、E2BIG 和原程序保留，再让五个子进程分别使用 execvp、execv、execl、execle 和 execve。posix_spawn 在重定向失败时不得发布 PID，posix_spawnp 搜索 PATH 并成功执行文件动作和调度设置。最后由工作线程调用 execlp 替换整个进程。接收程序验证参数、环境变量、零初始化、FD_CLOEXEC 与 FD_CLOFORK 的区别、调度策略和管道回传。退出状态 46 表明父进程已进入新程序。

在 components/minios 运行下列命令。每种配置使用 8 MiB。前台串口与 AArch64 Shell 的启动机制不同，以下全程序时间不作跨架构排名。

```sh
python3 ../../benchmark/minios/smoke.py --timeout 25
python3 ../../benchmark/minios/thread-life.py --program exec --repeat 20
python3 ../../benchmark/minios/thread-life.py --repeat 5
python3 ../../benchmark/minios/posix-conformance.py
make performance-check REFERENCE_IMAGE=/path/to/Image PERF_CPUS="1 4 8"
```

十个程序的整套测试在第一版内存例程下 1100/1100。撤回循环展开并调整 AArch64 映像初始化后，重新运行程序替换专项 440/440。最终版本的八架构 QEMU 回归全部通过。AArch64 单核和四核原生 POSIX 子集通过。其他架构完整标准及 Shell 未验收。

### 同一静态程序的派生替换对照

[共用负载](resource-cycle.cc)以 fork 派生，execve 重新装载相同程序，检查参数与环境后退出，父进程使用 waitpid 验证退出状态。每批四次，包含镜像装载与进程回收。QEMU 11.1.4，Zig 0.17.0，Cortex-A53，GICv3，128 MiB，单核 TCG 单线程，多核 TCG 多线程。每个核心数交替启动五轮，先单独在 8 MiB 运行全部负载。原生 spawn 和前台装载器没有相同的跨系统 ABI，独立记录，不以共用负载的倍率替代。

本轮起逐项门槛改为 3 倍。上一轮按同一门槛重算为 37/165，历史十倍记录按原口径保留。新旧轮次负载和镜像有差异，且模拟器计时受宿主调度影响。以下是 fork-exec-wait 两次测量的中位数，单位 ns/op，复测时共用 ELF 和参考镜像摘要未变。两次测量同时涉及内存例程与装载路径，无法归因于单项改动。

| 核数 | 初测基准 | 初测 MiniOS | 初测倍率 | 最终基准 | 最终 MiniOS | 最终倍率 |
|---:|---:|---:|---:|---:|---:|---:|
| 1 | 1403252 | 917752 | 1.53× | 1076748 | 1083500 | 0.99× |
| 4 | 2819000 | 2102000 | 1.34× | 1192500 | 1542500 | 0.77× |
| 8 | 1816248 | 2181248 | 0.83× | 1316000 | 2173500 | 0.61× |

本轮八核的换出后读回为 0.26×，线程分离为 0.40×，取消清理为 0.51×。这三项和进程替换在所有核数下均慢于基准。

### 内存复制对照

在同一套启动程序中，单核依次运行原循环、八字展开、八字展开、原循环，每轮 15 次。每个版本各取 30 个串口全程样本的中位数，单位纳秒。七个目标的展开版更慢，故最终保留原循环。ARM 增加编译器要求的四字节对齐复制入口。压缩页原地恢复只复制有效编码前缀，[编码测试](compressed-page.cc)用 UBSan 运行 4096 组样本，覆盖编码长度、恢复和稠密回退。

| 架构 | 原循环 | 展开版 |
|---|---:|---:|
| armv6 | 6.58169e+06 | 6.57515e+06 |
| armv7 | 6.2459e+06 | 6.33412e+06 |
| armv7-thumb | 5.53258e+06 | 8.48281e+06 |
| arm64 | 5.94354e+06 | 6.55171e+06 |
| x86 | 8.65125e+06 | 8.83669e+06 |
| x64 | 5.11648e+06 | 5.42629e+06 |
| mips | 8.3061e+06 | 8.42656e+06 |
| mipsel | 8.1565e+06 | 8.26617e+06 |

<details><summary>原生程序、内存循环比较与首次共用程序逐轮数据</summary>

```text
exab
control
armv6 SMP=1 exec PASS ns [10174084, 6681166, 6690875, 6468333, 6640250, 6591125, 6716625, 6610583, 6556417, 6461833, 6455291, 6457875, 6480000, 6474416, 6381375]
armv7 SMP=1 exec PASS ns [9158541, 6751625, 6382500, 6314791, 6241250, 6164791, 6225792, 6172375, 6144625, 6230583, 6123458, 6130292, 6204208, 6181167, 6145583]
armv7-thumb SMP=1 exec PASS ns [8949875, 5906500, 5589250, 5838750, 5503250, 5517167, 5574417, 5419417, 5596291, 5621542, 5588792, 5572667, 5638959, 5433666, 5434042]
arm64 SMP=1 exec PASS ns [10187584, 6016291, 6042834, 5912667, 5938125, 5987459, 5878334, 5915166, 5858709, 6087709, 6070959, 5825708, 5951083, 5818875, 5893625]
x86 SMP=1 exec PASS ns [12954000, 8868834, 8540584, 8489208, 8571042, 8473625, 8622458, 8499583, 8765416, 8674375, 8584917, 8576875, 8552875, 8473459, 8461208]
x64 SMP=1 exec PASS ns [10185000, 5229709, 5207583, 5157083, 5073250, 4996125, 5044792, 5022583, 5070083, 5171084, 5079000, 5004000, 5045334, 5199333, 5027708]
mips SMP=1 exec PASS ns [21975292, 8464750, 8253042, 8187792, 8297500, 8112084, 8190666, 8134542, 8132792, 8105875, 8219458, 8127459, 8051208, 8039333, 8086209]
mipsel SMP=1 exec PASS ns [21343750, 8249917, 8205584, 8086500, 8095958, 8281042, 8090250, 8102292, 8021708, 8318500, 8081791, 8175750, 7987958, 8026500, 8240750]
current
armv6 SMP=1 exec PASS ns [10253084, 6892000, 6776084, 6814709, 6514000, 6451209, 6649459, 6668958, 6407291, 6580167, 6425250, 6501875, 6407125, 6570125, 6586083]
armv7 SMP=1 exec PASS ns [9451209, 6701417, 6614792, 6344875, 6314083, 6428791, 6438375, 6255709, 6268542, 6424042, 6278083, 6263500, 6237417, 6310500, 6291750]
armv7-thumb SMP=1 exec PASS ns [9109875, 5897416, 5648958, 5541000, 5525125, 5475041, 5452583, 5740042, 5528834, 5475167, 5421083, 5481792, 5445709, 5418500, 5480333]
arm64 SMP=1 exec PASS ns [10230667, 6649292, 6266875, 6096667, 6646167, 6146125, 6174875, 6305000, 6057041, 6125958, 5981542, 6247167, 6011583, 5988625, 6228916]
x86 SMP=1 exec PASS ns [13264834, 8923375, 8845333, 8526000, 8389042, 8551292, 8397750, 8549000, 8568834, 8545708, 8449750, 8496167, 8656000, 8735792, 8904500]
x64 SMP=1 exec PASS ns [9978209, 5416208, 5436375, 5331000, 5227542, 5405792, 5235500, 5181375, 5320041, 5243792, 5320791, 5188167, 5211541, 5274791, 5348875]
mips SMP=1 exec PASS ns [21411916, 8343625, 8211333, 8135041, 8099334, 8244667, 8169541, 8516167, 8224417, 8178792, 8217458, 8276250, 8112875, 8171708, 8153833]
mipsel SMP=1 exec PASS ns [21568667, 8270584, 8143833, 8243417, 8136542, 8004291, 8013209, 8019583, 8053125, 8103125, 8047000, 7942875, 8008917, 7961584, 7996000]
current
armv6 SMP=1 exec PASS ns [10214916, 6981250, 6592834, 6640000, 6822375, 6602208, 6551916, 6501792, 6654084, 6552583, 6481000, 6531667, 6451916, 6556375, 6448125]
armv7 SMP=1 exec PASS ns [9660833, 6654583, 6449458, 6359875, 6284458, 6296334, 6257083, 6237541, 6317666, 6346584, 6256083, 6323375, 6579625, 6523250, 6378750]
armv7-thumb SMP=1 exec PASS ns [16633084, 11866875, 14063458, 10022083, 11227708, 13136625, 12418459, 12115333, 13001458, 12043667, 14284125, 7855750, 13474833, 9875333, 10301792]
arm64 SMP=1 exec PASS ns [15144416, 7386834, 8465792, 6801292, 6758000, 6461375, 7158666, 6651583, 6866209, 6724375, 6463834, 7145125, 6639584, 6772250, 6405167]
x86 SMP=1 exec PASS ns [14541542, 9563542, 8914625, 9640000, 9204083, 9012292, 9100000, 8982584, 9054750, 8689500, 8828042, 8942458, 8938417, 8654708, 8824208]
x64 SMP=1 exec PASS ns [10639875, 5934917, 5734958, 5845917, 5638667, 5489625, 5574208, 5600959, 5364167, 5691542, 5478500, 5545750, 5660458, 5444750, 5390833]
mips SMP=1 exec PASS ns [75615292, 9019083, 8474291, 8722667, 8563542, 8485542, 8576250, 8516625, 8419708, 8429333, 8787834, 8670875, 8718208, 8625667, 8423792]
mipsel SMP=1 exec PASS ns [21791292, 8527750, 8449042, 8346667, 8275583, 8296375, 8301375, 8431959, 8262458, 8250458, 8362125, 8273375, 8360000, 8334541, 8269875]
control
armv6 SMP=1 exec PASS ns [10293875, 6814083, 6824500, 6572250, 6773792, 6503708, 6639833, 6523250, 6654667, 6555958, 6597791, 6609042, 6572250, 6540250, 6524917]
armv7 SMP=1 exec PASS ns [9375042, 6651209, 6340167, 6257667, 6475167, 6341084, 6250375, 6299916, 6184708, 6245333, 6307625, 6217167, 6231875, 6281083, 6246458]
armv7-thumb SMP=1 exec PASS ns [8861125, 5876292, 5536042, 5529125, 5430834, 5496959, 5497875, 5467584, 5554209, 5422667, 5429667, 5595292, 5459458, 5421208, 5404791]
arm64 SMP=1 exec PASS ns [10088167, 5948958, 5884833, 6112708, 5950083, 5950584, 5856708, 5814458, 6076250, 5978125, 5896125, 5958625, 5828500, 5927167, 5865875]
x86 SMP=1 exec PASS ns [12904916, 8830250, 8755125, 8682375, 8612625, 8520292, 8913208, 8698583, 8848583, 8841875, 8910125, 8659542, 8642959, 8538875, 8934083]
x64 SMP=1 exec PASS ns [10176416, 5302291, 5376542, 5158125, 5134583, 5118542, 5166208, 5153416, 5114416, 5101291, 5035709, 5069417, 5138708, 5020292, 5104750]
mips SMP=1 exec PASS ns [21892583, 8480292, 8438167, 8704542, 8627458, 8534375, 8735875, 8271875, 8506958, 8405333, 8361542, 8268541, 8363792, 8658834, 8314708]
mipsel SMP=1 exec PASS ns [21430125, 8296500, 8177125, 8260750, 8266542, 8106792, 8112125, 8033541, 8125500, 8237875, 8178792, 8132125, 8266125, 8137250, 8080417]
exsuite
armv6 SMP=1 lifecycle PASS ns [6829000, 4034917, 3630041, 3536292, 3642917]
armv6 SMP=1 sync PASS ns [3867875, 2516042, 2313334, 2461125, 2274166]
armv6 SMP=1 keys PASS ns [3917709, 2302917, 2128083, 1969291, 1999333]
armv6 SMP=1 sem PASS ns [3653375, 2047500, 1838333, 1722000, 1716125]
armv6 SMP=1 clock PASS ns [22931666, 20971334, 20802375, 21235458, 21376542]
armv6 SMP=1 fork PASS ns [4015750, 1837542, 1571125, 1549375, 1473041]
armv6 SMP=1 cancel PASS ns [9605833, 8013208, 7686333, 7615916, 7531625]
armv6 SMP=1 policy PASS ns [4186875, 2239333, 2093458, 1951000, 1942416]
armv6 SMP=1 pipe PASS ns [6412834, 3160625, 3099625, 2979833, 3056209]
armv6 SMP=1 exec PASS ns [10422500, 7059584, 6863583, 6726458, 6751041]
armv7 SMP=1 lifecycle PASS ns [7028208, 4822250, 4527958, 4578709, 4454041]
armv7 SMP=1 sync PASS ns [4063459, 3322000, 3407000, 3082958, 3086041]
armv7 SMP=1 keys PASS ns [3770958, 2566958, 2546500, 2505958, 2430166]
armv7 SMP=1 sem PASS ns [3642917, 2507834, 2355458, 2261042, 2189625]
armv7 SMP=1 clock PASS ns [22716250, 21733125, 21516834, 21719459, 21929708]
armv7 SMP=1 fork PASS ns [4192167, 1999250, 1807500, 1822209, 1756708]
armv7 SMP=1 cancel PASS ns [9367875, 8699167, 8332292, 8311667, 8348333]
armv7 SMP=1 policy PASS ns [4338875, 2850875, 2567583, 2538750, 2440000]
armv7 SMP=1 pipe PASS ns [6998709, 4123791, 3899000, 4222959, 4032583]
armv7 SMP=1 exec PASS ns [9698917, 6689500, 6675875, 6667208, 6527916]
armv7 SMP=4 lifecycle PASS ns [10032458, 8156959, 7925167, 7816917, 7748958]
armv7 SMP=4 sync PASS ns [5382167, 5154000, 5104792, 4913167, 4997250]
armv7 SMP=4 keys PASS ns [5011875, 4015209, 3726875, 3583000, 3605208]
armv7 SMP=4 sem PASS ns [5597333, 4396708, 4260250, 4187959, 4304792]
armv7 SMP=4 clock PASS ns [23635917, 23177875, 23255583, 23652417, 23897167]
armv7 SMP=4 fork PASS ns [4863583, 2703625, 2487167, 2418125, 2675792]
armv7 SMP=4 cancel PASS ns [10298334, 10309125, 10200459, 10023084, 10062625]
armv7 SMP=4 policy PASS ns [6303542, 4714916, 4448959, 4289375, 4268791]
armv7 SMP=4 pipe PASS ns [7491083, 5301875, 4922833, 4865209, 4864041]
armv7 SMP=4 exec PASS ns [11517750, 9157625, 8958458, 8857583, 9239292]
armv7 SMP=8 lifecycle PASS ns [11992708, 11649791, 11712375, 11459916, 11194875]
armv7 SMP=8 sync PASS ns [7433166, 7986583, 7596208, 7242375, 7498042]
armv7 SMP=8 keys PASS ns [5865875, 5353375, 5381958, 5113250, 5323292]
armv7 SMP=8 sem PASS ns [7543042, 7465500, 7052000, 7137834, 6778708]
armv7 SMP=8 clock PASS ns [24860292, 26076875, 26031292, 26298667, 26083333]
armv7 SMP=8 fork PASS ns [5745291, 3845708, 3568625, 3692208, 3566042]
armv7 SMP=8 cancel PASS ns [11374541, 12792166, 12511167, 12630959, 12562208]
armv7 SMP=8 policy PASS ns [7921583, 7673000, 6295875, 5958125, 6145833]
armv7 SMP=8 pipe PASS ns [8930000, 7024458, 6540584, 6593250, 6587458]
armv7 SMP=8 exec PASS ns [14629291, 13722209, 13145500, 13348792, 12997291]
armv7-thumb SMP=1 lifecycle PASS ns [7219958, 5000125, 4126375, 4084625, 4159750]
armv7-thumb SMP=1 sync PASS ns [4243625, 3230292, 2887917, 2799458, 2889125]
armv7-thumb SMP=1 keys PASS ns [4061375, 2623583, 2703000, 2500500, 2465166]
armv7-thumb SMP=1 sem PASS ns [4089459, 2783459, 2412417, 2396542, 2200166]
armv7-thumb SMP=1 clock PASS ns [25198958, 26347333, 26111291, 25431875, 24940083]
armv7-thumb SMP=1 fork PASS ns [4076917, 1772541, 1613083, 1559416, 1542375]
armv7-thumb SMP=1 cancel PASS ns [10231792, 9118958, 8454875, 8197250, 8591167]
armv7-thumb SMP=1 policy PASS ns [4973417, 3180292, 2715209, 2849958, 2713917]
armv7-thumb SMP=1 pipe PASS ns [11033083, 7538709, 5224667, 4051916, 4397208]
armv7-thumb SMP=1 exec PASS ns [11864125, 6133583, 8212916, 6612958, 6207958]
armv7-thumb SMP=4 lifecycle PASS ns [9791917, 7873916, 7501250, 7393167, 7422542]
armv7-thumb SMP=4 sync PASS ns [5516833, 5094666, 4992292, 4977333, 4856292]
armv7-thumb SMP=4 keys PASS ns [5083292, 3929917, 3806666, 3553958, 3524333]
armv7-thumb SMP=4 sem PASS ns [5637500, 5018958, 4324416, 4309792, 4090750]
armv7-thumb SMP=4 clock PASS ns [23650583, 23162542, 23083750, 23118583, 22744750]
armv7-thumb SMP=4 fork PASS ns [4679208, 2357791, 2231041, 2127084, 2112041]
armv7-thumb SMP=4 cancel PASS ns [10387292, 9964875, 9755917, 9635333, 9867792]
armv7-thumb SMP=4 policy PASS ns [5997625, 4657500, 4595125, 4394667, 4380875]
armv7-thumb SMP=4 pipe PASS ns [8524292, 5238625, 4998584, 5151834, 4814708]
armv7-thumb SMP=4 exec PASS ns [11007667, 8605750, 8398625, 8408792, 8132666]
armv7-thumb SMP=8 lifecycle PASS ns [12467458, 11654042, 11401167, 11198500, 11026250]
armv7-thumb SMP=8 sync PASS ns [6505334, 7552750, 7255000, 7249542, 6967916]
armv7-thumb SMP=8 keys PASS ns [6116083, 5275666, 5191417, 4974917, 4991667]
armv7-thumb SMP=8 sem PASS ns [7199875, 6219208, 6150750, 6026666, 5980750]
armv7-thumb SMP=8 clock PASS ns [24552542, 25094292, 25062917, 25448292, 25842042]
armv7-thumb SMP=8 fork PASS ns [5233208, 3321875, 2983541, 3102250, 2992333]
armv7-thumb SMP=8 cancel PASS ns [11319583, 11855584, 11615333, 11623416, 11212334]
armv7-thumb SMP=8 policy PASS ns [6941250, 6088000, 5892625, 5755833, 5886000]
armv7-thumb SMP=8 pipe PASS ns [8829625, 6457625, 6279416, 6272458, 6165292]
armv7-thumb SMP=8 exec PASS ns [13261000, 11573833, 11684792, 11507000, 11479250]
arm64 SMP=1 lifecycle PASS ns [10650958, 6796708, 6635958, 6679792, 6605708]
arm64 SMP=1 sync PASS ns [5545958, 3313583, 3110417, 3231833, 3094708]
arm64 SMP=1 keys PASS ns [6192959, 3712334, 3685542, 3618583, 3560959]
arm64 SMP=1 sem PASS ns [5574084, 3111208, 2901375, 2961167, 2899000]
arm64 SMP=1 clock PASS ns [24231000, 21649541, 21767250, 21972416, 22315083]
arm64 SMP=1 fork PASS ns [6483750, 3187125, 3101709, 3081292, 3109000]
arm64 SMP=1 cancel PASS ns [33638250, 31884584, 31734292, 31682167, 31217167]
arm64 SMP=1 policy PASS ns [5646292, 3006625, 2999750, 2941250, 2893708]
arm64 SMP=1 pipe PASS ns [11480250, 7327250, 7229375, 7224417, 7162625]
arm64 SMP=1 exec PASS ns [10152750, 6030500, 5977583, 5945625, 6382625]
arm64 SMP=4 lifecycle PASS ns [21267334, 18211250, 17973458, 17401083, 17786959]
arm64 SMP=4 sync PASS ns [8547708, 6509041, 6312958, 6305000, 6345458]
arm64 SMP=4 keys PASS ns [8225125, 6403666, 6168375, 6075375, 6064125]
arm64 SMP=4 sem PASS ns [8246875, 6352958, 6069958, 5870875, 6297375]
arm64 SMP=4 clock PASS ns [25562750, 23936333, 23833708, 24188333, 23666458]
arm64 SMP=4 fork PASS ns [8592459, 5062916, 5174833, 5198042, 4855167]
arm64 SMP=4 cancel PASS ns [14625666, 10340291, 10287375, 10043458, 10208459]
arm64 SMP=4 policy PASS ns [9012292, 5806167, 6125250, 5733375, 5666417]
arm64 SMP=4 pipe PASS ns [16059083, 14059583, 11684625, 11227542, 11738500]
arm64 SMP=4 exec PASS ns [13147625, 8893833, 9026250, 9212750, 9190041]
arm64 SMP=8 lifecycle PASS ns [27796459, 23142542, 23902500, 23150709, 22253333]
arm64 SMP=8 sync PASS ns [10693834, 9614250, 9595125, 9471208, 9612584]
arm64 SMP=8 keys PASS ns [9782208, 9289000, 9010333, 9435750, 9116958]
arm64 SMP=8 sem PASS ns [9758333, 8326125, 8138000, 8606250, 8708500]
arm64 SMP=8 clock PASS ns [27112667, 26444667, 26962417, 27557791, 26810792]
arm64 SMP=8 fork PASS ns [10030000, 7114625, 7062625, 7425292, 7052666]
arm64 SMP=8 cancel PASS ns [14370166, 13167166, 12945292, 13059250, 12916208]
arm64 SMP=8 policy PASS ns [9172375, 7897792, 8152958, 7806750, 7969125]
arm64 SMP=8 pipe PASS ns [15639875, 12695459, 12509292, 12465958, 12612333]
arm64 SMP=8 exec PASS ns [16656291, 12590417, 13426542, 13212667, 13460459]
x86 SMP=1 lifecycle PASS ns [8392375, 4886542, 4635666, 4707792, 4603666]
x86 SMP=1 sync PASS ns [5093500, 3551791, 3402750, 3399125, 3381916]
x86 SMP=1 keys PASS ns [4934708, 3085709, 3278250, 3149334, 2967542]
x86 SMP=1 sem PASS ns [4482458, 2650666, 2656375, 2749208, 2568041]
x86 SMP=1 clock PASS ns [23688042, 21773292, 21759208, 21838209, 21894917]
x86 SMP=1 fork PASS ns [5118958, 2068000, 2092334, 1983125, 1937958]
x86 SMP=1 cancel PASS ns [10132250, 8362625, 8402708, 8272084, 8232500]
x86 SMP=1 policy PASS ns [5620917, 3435500, 3347291, 3273833, 4079125]
x86 SMP=1 pipe PASS ns [8255208, 4451042, 4333833, 4306417, 4272000]
x86 SMP=1 exec PASS ns [13227458, 9162458, 9324958, 9051500, 8981542]
x86 SMP=4 lifecycle PASS ns [10255209, 7432166, 7840125, 7452042, 7506208]
x86 SMP=4 sync PASS ns [6130417, 5382292, 5644917, 5215208, 5282375]
x86 SMP=4 keys PASS ns [10159500, 6089708, 7349917, 6116208, 8267500]
x86 SMP=4 sem PASS ns [6541125, 4371458, 4058000, 4261916, 4290250]
x86 SMP=4 clock PASS ns [24711084, 23604416, 23837834, 23474041, 23519959]
x86 SMP=4 fork PASS ns [5829667, 2681166, 2613958, 2948375, 2679375]
x86 SMP=4 cancel PASS ns [11101541, 10009125, 10095166, 9880917, 10059458]
x86 SMP=4 policy PASS ns [6848375, 4989084, 4923583, 4858583, 4986583]
x86 SMP=4 pipe PASS ns [9232625, 5546333, 5471416, 5652667, 5668959]
x86 SMP=4 exec PASS ns [14988500, 11374292, 11300709, 11239792, 11244792]
x86 SMP=8 lifecycle PASS ns [10623875, 9188625, 9081167, 9120209, 9226125]
x86 SMP=8 sync PASS ns [6276250, 6864833, 6875167, 6732625, 6749041]
x86 SMP=8 keys PASS ns [6062292, 5456917, 5306959, 5215500, 5442792]
x86 SMP=8 sem PASS ns [6003083, 5268333, 5401541, 5394417, 5195250]
x86 SMP=8 clock PASS ns [25044917, 25285375, 25471958, 25828083, 26110042]
x86 SMP=8 fork PASS ns [6006666, 3417917, 3408250, 3322917, 3384042]
x86 SMP=8 cancel PASS ns [11065458, 11416791, 11430041, 11394500, 11332083]
x86 SMP=8 policy PASS ns [7157833, 6474459, 6365125, 6361958, 6357792]
x86 SMP=8 pipe PASS ns [9518875, 6754833, 6840875, 6734375, 6724917]
x86 SMP=8 exec PASS ns [16865750, 14994208, 14838542, 14679208, 14630750]
x64 SMP=1 lifecycle PASS ns [7105417, 3659584, 3531292, 3489667, 3524792]
x64 SMP=1 sync PASS ns [4341500, 2697000, 2592917, 2488000, 2444834]
x64 SMP=1 keys PASS ns [4430792, 2438084, 2343750, 2221125, 2309459]
x64 SMP=1 sem PASS ns [4024791, 2145250, 1988125, 2001375, 1920583]
x64 SMP=1 clock PASS ns [23432000, 21080250, 21031292, 21259791, 21592750]
x64 SMP=1 fork PASS ns [4535792, 1504208, 1449083, 1482792, 1390542]
x64 SMP=1 cancel PASS ns [9799791, 7687333, 7513708, 7538541, 7476708]
x64 SMP=1 policy PASS ns [4635500, 2397666, 2343458, 2260500, 2285333]
x64 SMP=1 pipe PASS ns [7138125, 3227458, 3061458, 3253959, 3094416]
x64 SMP=1 exec PASS ns [10404125, 5523250, 5425833, 5787000, 5432625]
x64 SMP=4 lifecycle PASS ns [9720625, 6660417, 6350750, 6352250, 6439209]
x64 SMP=4 sync PASS ns [5620458, 4384875, 4156958, 4096042, 4538166]
x64 SMP=4 keys PASS ns [5383166, 3781417, 3857625, 3612792, 3658458]
x64 SMP=4 sem PASS ns [5338167, 3523083, 3391333, 3417333, 3499833]
x64 SMP=4 clock PASS ns [24266875, 22555458, 22672875, 22759917, 23110000]
x64 SMP=4 fork PASS ns [5241125, 2247042, 2030666, 2009833, 2086875]
x64 SMP=4 cancel PASS ns [10589500, 9149708, 8976708, 8994833, 8977791]
x64 SMP=4 policy PASS ns [6471500, 4184125, 4038708, 4153000, 4023083]
x64 SMP=4 pipe PASS ns [7945916, 4339750, 4115584, 4230875, 4157041]
x64 SMP=4 exec PASS ns [12030417, 8349250, 8114250, 8252167, 8156417]
x64 SMP=8 lifecycle PASS ns [10141542, 8285417, 8119584, 8025666, 8085041]
x64 SMP=8 sync PASS ns [5783208, 5973375, 5808500, 5742500, 5849875]
x64 SMP=8 keys PASS ns [5667542, 5259083, 5148042, 5032292, 4973958]
x64 SMP=8 sem PASS ns [5621708, 4832875, 4733625, 4636333, 4613584]
x64 SMP=8 clock PASS ns [24520417, 24306042, 24398583, 24963041, 24946667]
x64 SMP=8 fork PASS ns [5723958, 3021791, 2930833, 2873250, 2871625]
x64 SMP=8 cancel PASS ns [10956375, 10857916, 10202833, 10618416, 10568000]
x64 SMP=8 policy PASS ns [6964208, 5886541, 5630084, 5615667, 5645833]
x64 SMP=8 pipe PASS ns [8264584, 5600250, 5611750, 5467125, 5441500]
x64 SMP=8 exec PASS ns [13705459, 11966625, 11712625, 11816000, 11805167]
mips SMP=1 lifecycle PASS ns [17265750, 4063667, 3919125, 3862500, 4086292]
mips SMP=1 sync PASS ns [14740458, 3046583, 2949083, 3087917, 3042334]
mips SMP=1 keys PASS ns [14657667, 2506541, 2389583, 2431083, 2353083]
mips SMP=1 sem PASS ns [14451958, 2226833, 2176292, 2183042, 2120125]
mips SMP=1 clock PASS ns [33556750, 21664042, 21935250, 22372916, 22406625]
mips SMP=1 fork PASS ns [14571500, 1713709, 1672625, 1788917, 1627875]
mips SMP=1 cancel PASS ns [20074625, 8446084, 8152667, 7942208, 8058750]
mips SMP=1 policy PASS ns [14999125, 2832917, 2685583, 2749500, 2667167]
mips SMP=1 pipe PASS ns [16953584, 3478292, 3400834, 3249209, 3390792]
mips SMP=1 exec PASS ns [22009958, 8666541, 8494417, 8744833, 8518875]
mips SMP=4 lifecycle PASS ns [21298500, 7796584, 7796500, 7631291, 8809000]
mips SMP=4 sync PASS ns [16787667, 4753792, 6055333, 5124667, 5014667]
mips SMP=4 keys PASS ns [17601542, 4332958, 5059125, 5261042, 3903542]
mips SMP=4 sem PASS ns [17441375, 3623375, 5350667, 3740084, 3995959]
mips SMP=4 clock PASS ns [36252708, 23554333, 23551709, 23644166, 23625625]
mips SMP=4 fork PASS ns [16423958, 3441000, 5714542, 3130625, 1951708]
mips SMP=4 cancel PASS ns [24908166, 12251917, 11955000, 12052291, 12041292]
mips SMP=4 policy PASS ns [17752875, 5768958, 6200958, 5836167, 5935959]
mips SMP=4 pipe PASS ns [19287916, 5627042, 5777375, 5978584, 5822375]
mips SMP=4 exec PASS ns [23211875, 9357167, 9292000, 9566834, 9545291]
mips SMP=8 lifecycle PASS ns [17845583, 14616458, 16649958, 13592584, 14303083]
mips SMP=8 sync PASS ns [39493708, 38833292, 42513500, 40404875, 40701000]
mips SMP=8 keys PASS ns [10831291, 5179042, 5189167, 9678667, 6975333]
mips SMP=8 sem PASS ns [66927000, 68607417, 62216084, 71045000, 72138375]
mips SMP=8 clock PASS ns [24959667, 23762917, 24636875, 23692583, 24086291]
mips SMP=8 fork PASS ns [5386875, 3288167, 2886750, 2001333, 2108042]
mips SMP=8 cancel PASS ns [14707542, 11922417, 12082083, 11965542, 10783583]
mips SMP=8 policy PASS ns [12460750, 9251208, 10489541, 10570459, 10413250]
mips SMP=8 pipe PASS ns [12735917, 6931375, 6818459, 6463250, 6710458]
mips SMP=8 exec PASS ns [13323875, 9485375, 9441750, 9469000, 9387167]
mipsel SMP=1 lifecycle PASS ns [17279375, 4114167, 3986875, 4143333, 4036167]
mipsel SMP=1 sync PASS ns [14693166, 3051375, 3041792, 3028792, 2929959]
mipsel SMP=1 keys PASS ns [14632208, 2568833, 2449750, 2385542, 2364500]
mipsel SMP=1 sem PASS ns [14178125, 2263833, 2112583, 2208334, 2200042]
mipsel SMP=1 clock PASS ns [34245167, 21998667, 22361000, 22239709, 22353833]
mipsel SMP=1 fork PASS ns [14311000, 1741250, 1625875, 1741292, 1740167]
mipsel SMP=1 cancel PASS ns [19869333, 8482833, 8093083, 8023167, 8011750]
mipsel SMP=1 policy PASS ns [14915625, 2868708, 2727750, 2777708, 2788458]
mipsel SMP=1 pipe PASS ns [16776583, 3374000, 3344916, 3243125, 3376167]
mipsel SMP=1 exec PASS ns [21405042, 8188375, 8252667, 8051416, 8066750]
mipsel SMP=4 lifecycle PASS ns [19893208, 7137250, 8365250, 7382417, 7254583]
mipsel SMP=4 sync PASS ns [17681167, 4638834, 6031084, 5228833, 4729917]
mipsel SMP=4 keys PASS ns [15483833, 3872833, 3625750, 3638083, 3923125]
mipsel SMP=4 sem PASS ns [17288792, 3606250, 3895417, 3798458, 4354292]
mipsel SMP=4 clock PASS ns [36027417, 23370750, 23458584, 23420125, 23438833]
mipsel SMP=4 fork PASS ns [16371500, 3745000, 3123833, 3313792, 1879000]
mipsel SMP=4 cancel PASS ns [23126208, 10617791, 10689959, 11936292, 10577000]
mipsel SMP=4 policy PASS ns [18027375, 5372875, 6944875, 5904041, 5789334]
mipsel SMP=4 pipe PASS ns [19512458, 5659834, 5852166, 8813958, 7080209]
mipsel SMP=4 exec PASS ns [23443375, 9396625, 9363959, 9369917, 9405166]
mipsel SMP=8 lifecycle PASS ns [27534375, 22366917, 21528834, 23292500, 21758458]
mipsel SMP=8 sync PASS ns [36887708, 49146125, 60639417, 59853250, 55483708]
mipsel SMP=8 keys PASS ns [8397667, 5631417, 5018208, 10513291, 8371125]
mipsel SMP=8 sem PASS ns [83020500, 78957084, 85941250, 86940583, 83095750]
mipsel SMP=8 clock PASS ns [25979917, 38467208, 46078584, 45934042, 42486667]
mipsel SMP=8 fork PASS ns [21932625, 22767583, 22792083, 19423042, 18811792]
mipsel SMP=8 cancel PASS ns [12655375, 10637167, 11953041, 11889166, 9360500]
mipsel SMP=8 policy PASS ns [9837792, 8989958, 10430625, 10472250, 10489666]
mipsel SMP=8 pipe PASS ns [8849667, 6832625, 6663666, 6714750, 6719083]
mipsel SMP=8 exec PASS ns [12714917, 9536167, 9414791, 9481500, 9493250]
exlast
armv6 SMP=1 exec PASS ns [10251500, 6846708, 6720125, 6637834, 6465500, 6566584, 6434917, 6450666, 6460583, 6397417, 6481375, 6437000, 6464375, 6688458, 6464333, 6478292, 6552166, 6448834, 6457250, 6427750]
armv7 SMP=1 exec PASS ns [9217416, 6536708, 6524833, 6237042, 6200375, 6325459, 6213625, 6179334, 6268500, 6291041, 6282458, 6184583, 6206541, 6201208, 6180500, 6166750, 6117750, 6169333, 6297250, 6135125]
armv7 SMP=4 exec PASS ns [11312875, 8926958, 8858959, 8751000, 8686959, 8669500, 8951416, 8700917, 8998667, 8678916, 8794583, 8753334, 8663333, 8562500, 8668792, 8832958, 8774125, 8663708, 8715666, 8694958]
armv7 SMP=8 exec PASS ns [13876625, 12375916, 12203041, 12082541, 12111750, 12194541, 11995625, 12063417, 12071625, 12042709, 11957333, 11954167, 11993625, 12042125, 11960417, 12063541, 11996875, 12026042, 12014917, 11989500]
armv7-thumb SMP=1 exec PASS ns [9155583, 5711500, 5597167, 5467625, 5421708, 5627958, 5497917, 5409541, 5349917, 5436583, 5368459, 5461292, 5442375, 5403208, 5366208, 5396625, 5416000, 5360750, 5395916, 5357334]
armv7-thumb SMP=4 exec PASS ns [10878333, 8381541, 8198333, 8134750, 8059000, 8049916, 7978959, 7956834, 7972792, 8031958, 7981500, 8020458, 7959167, 7942541, 7910875, 7961583, 8079667, 7981583, 7909917, 8011583]
armv7-thumb SMP=8 exec PASS ns [12846500, 11661084, 11807375, 11388542, 11268959, 11350750, 11409875, 11261625, 11237959, 11188959, 11335083, 11125750, 11323167, 11252958, 11140709, 11201709, 11165625, 11161583, 11244167, 11213167]
arm64 SMP=1 exec PASS ns [9966292, 6405334, 6345250, 6206250, 6318125, 6225209, 6198584, 6182584, 6358542, 6332291, 6280625, 6230334, 6276541, 6165125, 6262166, 6224333, 6232125, 6169000, 6204083, 6197375]
arm64 SMP=4 exec PASS ns [12765125, 8597500, 9436750, 9168292, 9090125, 9037250, 9057875, 9170875, 9096125, 9099875, 9030833, 9043125, 9061375, 9178333, 9006292, 9040417, 9052875, 9041084, 9028250, 9031208]
arm64 SMP=8 exec PASS ns [16130792, 12842250, 13329708, 13223000, 12882708, 12962583, 13067750, 13330708, 13316042, 13018541, 12925792, 13229416, 13109791, 13302333, 13172083, 13121125, 13042500, 13082167, 13077541, 13143250]
x86 SMP=1 exec PASS ns [13008917, 8768125, 8748167, 8549750, 8715417, 8949000, 10688417, 8893500, 8749333, 9181667, 9308125, 9126959, 8748083, 8730500, 8678334, 8661208, 8647625, 8670917, 8684375, 8712791]
x86 SMP=4 exec PASS ns [14743375, 11439542, 11131167, 11159125, 11280708, 11352250, 11195208, 11087917, 11226209, 11173667, 11256292, 11230667, 11052208, 11257375, 11201667, 10965167, 11117500, 11111292, 11058542, 11273541]
x86 SMP=8 exec PASS ns [16717666, 14738875, 14622250, 14561959, 14527875, 14362542, 14340792, 14352167, 14341334, 14489208, 14340667, 14375875, 14363416, 14347541, 14495291, 14670959, 14416125, 14403375, 14521042, 14651458]
x64 SMP=1 exec PASS ns [9819833, 5318917, 5227584, 5088417, 5030750, 5001333, 5185458, 5081584, 5026000, 5040542, 5051625, 5082875, 5034458, 5061000, 5066625, 5048417, 5244083, 5058125, 5046167, 5085041]
x64 SMP=4 exec PASS ns [11845750, 8153292, 7835125, 7914250, 7942041, 8104375, 8031458, 8004417, 7820917, 7839292, 7724834, 7835542, 8016542, 7834875, 7888250, 7787041, 7830625, 7843333, 7888583, 7786042]
x64 SMP=8 exec PASS ns [13584833, 12353958, 11924166, 12270000, 11974291, 11775541, 12068208, 11625666, 12899375, 12082167, 11948667, 11630083, 11568417, 11408459, 11493334, 11480875, 11396666, 11527750, 11424750, 11361208]
mips SMP=1 exec PASS ns [22183583, 8361417, 8360834, 8163625, 8018542, 8102584, 8374833, 8220750, 8020833, 8018875, 8142208, 8201458, 8244541, 8111916, 8225500, 8188875, 8261459, 8214500, 8195375, 8238167]
mips SMP=4 exec PASS ns [22848416, 9365500, 9324375, 10593500, 9259000, 9323083, 9317000, 9328084, 9307125, 9332750, 9341125, 9317958, 9286500, 9317667, 9371625, 9319292, 9282375, 9359917, 9202125, 9327625]
mips SMP=8 exec PASS ns [12801292, 9551542, 9506750, 9488708, 9509667, 9476625, 9468917, 9441208, 9452459, 9461625, 9352750, 9571250, 9505917, 9412167, 9523167, 9302209, 9483833, 9493291, 9447542, 9485750]
mipsel SMP=1 exec PASS ns [22179292, 8188917, 8076709, 8077084, 8092542, 8059375, 8146084, 8094292, 7968750, 8049417, 7944209, 8064708, 7955167, 8022542, 7907375, 8029000, 7974292, 8046916, 7939083, 7917042]
mipsel SMP=4 exec PASS ns [22791208, 9102917, 9267375, 9338959, 9303417, 9368791, 9333084, 9319292, 9276208, 9296834, 9278666, 9326584, 9327459, 9306792, 9320084, 9054458, 9312916, 9350375, 9275916, 9295375]
mipsel SMP=8 exec PASS ns [12780708, 9505958, 9561125, 9447291, 9524708, 9510708, 9477292, 9431958, 9541583, 9529625, 9335208, 9301208, 9339042, 9462584, 9508584, 9494583, 9494167, 9498500, 9429750, 9538667]
exconform2
arm64 SMP=1 atfork ns [134000, 140000, 130992, 122000, 124000]
arm64 SMP=1 pthread-group ns [2836992, 2006000, 1998000, 2010000, 1998000]
arm64 SMP=4 atfork ns [225008, 177008, 194000, 210000, 196000]
arm64 SMP=4 pthread-group ns [11254000, 10495008, 10526992, 10216000, 10166000]
arm64 shell status ns [2263875, 1871666, 1924042, 1870250, 1842458]
arm64 net-database ns [1242000, 162000, 138992, 138000, 138992]
arm64 addrinfo ns [638992, 162000, 161008, 161008, 160992]
arm64 dual-dns ns [2938992, 2934992, 2614000, 2502000, 2322000]
arm64 reverse-dns ns [2482000, 2064000, 2094000, 1894000, 2041008]
arm64 tcp-message ns [830992, 762000, 756000, 752992, 740000]
arm64 socket-expiry ns [3938992, 3853008, 3844000, 3691008, 3480000]
arm64 environment ns [696000, 96000, 94000, 94000, 92992]
arm64 shared-memory ns [100992, 93008, 92000, 90992, 90992]
arm64 queue-wait ns [2638000, 2602000, 2596000, 2591008, 2594992]
arm64 resident-limit ns [114992, 22000, 20000, 20000, 18992]
arm64 pin-limit ns [1547008, 91008, 86000, 84000, 83008]
arm64 nice-limit ns [147008, 20992, 21008, 20992, 20000]
arm64 file-lock-limit ns [776000, 196000, 186992, 182992, 197008]
arm64 core-limit ns [918992, 460992, 438000, 459008, 456000]
arm64 descriptor-inheritance ns [3602000, 611008, 582000, 598992, 572992]
arm64 spawnp ns [297008, 358000, 348000, 344000, 342000]
arm64 fork-execvp ns [476000, 446992, 490000, 446000, 433008]
arm64 POSIX subset SMP=1 8 MiB: PASS
arm64 shell status ns [2971667, 2562709, 2608458, 2564750, 2451833]
arm64 net-database ns [890000, 124000, 120000, 122000, 119008]
arm64 addrinfo ns [550000, 137008, 136992, 137008, 136000]
arm64 dual-dns ns [3640000, 3243008, 3087008, 2811008, 2768992]
arm64 reverse-dns ns [2946992, 2708000, 2538000, 2470992, 2528000]
arm64 tcp-message ns [626000, 571008, 568992, 568000, 568000]
arm64 socket-expiry ns [3907008, 3860000, 3876992, 3863008, 3864000]
arm64 environment ns [562992, 70000, 68000, 68992, 68992]
arm64 shared-memory ns [86000, 83008, 78000, 80000, 77008]
arm64 queue-wait ns [2666992, 2617008, 2615008, 2609008, 2614000]
arm64 resident-limit ns [116992, 18992, 21008, 19008, 22992]
arm64 pin-limit ns [1229008, 98000, 113008, 108000, 100000]
arm64 nice-limit ns [124000, 17008, 16000, 16992, 20000]
arm64 file-lock-limit ns [690992, 230000, 223008, 236992, 226992]
arm64 core-limit ns [889008, 522000, 516992, 530992, 524992]
arm64 descriptor-inheritance ns [3017008, 581008, 557008, 573008, 596000]
arm64 spawnp ns [310000, 492992, 472992, 494992, 481008]
arm64 fork-execvp ns [600000, 572000, 567008, 569008, 552000]
arm64 POSIX subset SMP=4 8 MiB: PASS
initial common workload
Reference Image SHA256 1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb
Shared ELF SHA256 8ce3d1a4f6c9f3cbfebcb68afc65d64d6464203ece67aac1c4089f987d026b10
MiniOS 1 vCPU 8 MiB (excluded from ratios): [53, 4765, 8924, 5282, 5741, 14317, 10704, 11103, 11466, 1808, 46416, 8384, 8327, 137125, 4836, 1833, 10905, 2664, 1227000, 27359, 1011000, 72250, 3617, 8848, 39437, 185000, 3582, 1875, 3708, 4012, 4095, 1000, 1000, 1953, 10187, 12672, 3218, 3882, 16593, 7572, 5592, 11890, 15598, 8271, 14784, 16598, 8304, 6656, 8976, 21984, 1146624, 20719, 5812, 1558876, 700750, 35531, 1792500]
Configuration: 1 vCPUs, 128 MiB, GICv3
Reference [102, 34116, 6110, 7880, 8539, 22240, 10364, 9066, 10525, 5464, 77428, 13007, 12316, 592812, 36349, 4508, 14087, 3632, 3419000, 41093, 3711000, 223250, 12242, 14126, 19375, 631252, 3639, 4812, 4268, 5856, 27586, 2125, 2734, 4765, 43421, 21671, 24672, 5304, 26578, 11397, 15962, 30312, 51692, 12208, 9820, 13017, 7468, 3486, 25556, 17252, 183876, 30906, 1310140, 873124, 162250, 36844, 1185752]
MiniOS [53, 6472, 4634, 5446, 5914, 13492, 5636, 7588, 5514, 2907, 53482, 9356, 8749, 315313, 5525, 2836, 12382, 2910, 1657496, 27515, 1170000, 75063, 3742, 9400, 41156, 214500, 3920, 2000, 3972, 4054, 4225, 937, 1046, 1984, 10531, 13109, 3328, 3890, 17015, 7688, 5819, 8617, 11408, 6682, 8234, 8247, 3901, 3246, 3398, 14681, 365750, 8781, 3312, 495126, 366876, 23656, 874248]
MiniOS [52, 4869, 4528, 5240, 5706, 9046, 4704, 4716, 4748, 1803, 53304, 8691, 9649, 183688, 4913, 1861, 9179, 2701, 1237000, 26812, 1002496, 72625, 3570, 8920, 39937, 183000, 3546, 1921, 3725, 4032, 4090, 937, 984, 1906, 10203, 12859, 3281, 3816, 16531, 7656, 6178, 8189, 10814, 6336, 7749, 7703, 3676, 3203, 3360, 14221, 361626, 8500, 3203, 496250, 348250, 23281, 873748]
Reference [54, 31885, 6960, 15297, 15252, 44526, 18220, 16702, 18403, 9939, 147743, 12434, 11932, 548625, 36045, 4398, 13390, 3558, 3103000, 51609, 4093504, 220000, 11429, 13589, 19000, 629500, 3615, 6921, 4527, 6357, 22462, 2000, 2625, 4687, 40781, 19968, 25031, 5105, 25906, 11326, 15812, 29984, 51349, 13464, 10751, 12994, 10968, 7926, 26307, 18069, 254624, 31250, 1279656, 1094124, 174750, 33875, 1403252]
Reference [52, 57828, 6208, 7778, 9276, 24421, 9155, 8904, 10152, 4736, 73870, 11511, 11482, 547063, 36282, 4539, 13150, 3496, 4147504, 42031, 4588000, 231437, 14132, 14402, 18375, 621000, 3709, 4593, 4184, 5638, 28236, 1984, 2593, 4656, 43296, 21046, 25859, 5152, 27421, 11520, 15965, 30066, 49946, 11758, 9566, 11906, 7234, 3323, 23877, 16602, 182500, 30468, 1289375, 913374, 157624, 34875, 1060500]
MiniOS [56, 5030, 4588, 5333, 5851, 9395, 4840, 4898, 5040, 2025, 47488, 9054, 8844, 278250, 4995, 1893, 11563, 2728, 1237000, 26843, 991000, 76500, 3625, 9107, 38906, 183500, 3610, 1906, 3784, 4113, 4370, 921, 1031, 1984, 11125, 14593, 3422, 4050, 16921, 7959, 5821, 8594, 31730, 7090, 8399, 8102, 3849, 3448, 3612, 17258, 399500, 11344, 4500, 513626, 380124, 24062, 917752]
MiniOS [66, 8994, 4962, 5940, 5940, 9388, 4910, 4852, 4870, 1824, 52477, 9914, 9816, 154313, 5457, 2005, 11487, 2894, 1240496, 27437, 1009000, 76688, 3750, 9201, 39093, 186752, 3617, 2047, 3798, 4064, 4178, 921, 984, 1953, 11125, 13437, 3484, 3996, 16922, 7862, 5802, 8439, 11106, 6505, 7928, 7864, 3808, 3217, 3319, 14340, 367250, 8781, 3281, 588374, 882250, 26187, 2294248]
Reference [52, 31021, 5722, 7123, 7512, 19376, 8384, 8592, 8513, 4491, 74516, 11552, 12154, 524750, 35013, 4458, 13766, 3505, 3165504, 54250, 3923000, 231750, 12195, 13650, 18437, 585500, 3610, 4968, 4220, 5850, 19400, 2062, 2890, 4968, 48843, 22390, 26000, 5460, 27171, 12154, 17752, 29734, 51377, 12395, 10077, 13114, 7743, 3467, 25802, 19116, 265626, 33562, 1240437, 1063500, 371876, 40094, 1438252]
Reference [53, 33602, 6394, 7379, 8146, 20430, 9198, 9093, 9060, 4924, 74176, 12879, 12859, 592813, 38244, 4633, 13928, 3693, 5304496, 43625, 3658000, 231062, 12218, 14200, 17937, 690500, 4157, 5734, 5186, 6626, 24841, 2140, 2781, 4953, 47078, 22625, 29453, 5378, 31937, 11858, 18950, 32572, 54073, 12929, 10095, 13496, 8316, 3954, 42718, 29790, 1243126, 84031, 1104031, 1172500, 161374, 34312, 1493752]
MiniOS [52, 4832, 4694, 5624, 5760, 9722, 4822, 5272, 4888, 1860, 48889, 8702, 8595, 133813, 4858, 1901, 9453, 2822, 1175000, 27312, 1037504, 73500, 3695, 9550, 41875, 190248, 3694, 1937, 3742, 4001, 4109, 953, 1078, 1906, 10343, 13125, 3406, 4214, 19062, 7780, 6170, 8356, 10858, 6356, 7943, 7906, 3698, 3123, 3238, 14782, 359624, 8593, 3250, 505374, 352376, 23031, 923500]
Kernel workloads meeting 3x: 14/56
Configuration: 4 vCPUs, 128 MiB, GICv3
Reference [60, 46626, 6493, 7124, 8037, 38783, 8488, 8628, 8632, 3101, 230834, 11750, 11627, 749000, 43193, 2618, 20130, 2688, 3251000, 74031, 3434000, 217750, 12125, 40014, 19344, 925000, 4157, 4687, 4362, 5944, 27148, 2328, 2609, 7281, 74797, 32078, 48156, 6566, 46125, 11786, 15964, 29735, 53370, 13164, 9768, 12605, 7536, 3436, 28359, 18366, 320750, 46812, 1294218, 1709750, 458250, 43156, 2819000]
MiniOS [62, 6208, 7316, 7182, 7580, 21674, 12101, 9429, 8940, 3102, 248002, 12684, 10799, 529188, 11852, 2209, 78075, 3199, 4661000, 52968, 2282000, 106000, 4937, 13256, 64625, 390500, 5012, 1922, 5250, 5908, 6058, 1015, 1109, 2140, 11172, 16265, 3953, 4730, 19515, 13270, 7085, 11420, 12842, 7928, 9460, 9860, 4706, 4080, 3799, 18430, 586500, 10562, 3640, 1007750, 486750, 26125, 2046500]
MiniOS [62, 5552, 5574, 6384, 8362, 24230, 6626, 5924, 7356, 3276, 120244, 10502, 9450, 300438, 10166, 2289, 43440, 3646, 4506000, 69796, 2500000, 80062, 4203, 11506, 45094, 404000, 5331, 1953, 4218, 4748, 4598, 968, 1062, 2015, 10859, 13781, 3468, 4066, 18281, 8960, 6272, 9562, 13111, 7514, 9247, 8704, 4526, 3875, 3550, 38689, 1789250, 10406, 3562, 1379250, 644500, 25125, 3581500]
Reference [62, 64444, 7304, 8817, 8980, 46821, 9814, 9068, 9876, 4907, 212780, 18461, 13371, 1770063, 61283, 4396, 58058, 3835, 5049000, 113172, 7505000, 238062, 13460, 37146, 25656, 1971252, 6181, 9468, 4434, 6813, 27124, 2109, 2734, 4812, 44500, 22781, 44515, 5265, 26593, 11990, 19242, 37653, 56077, 16823, 12328, 14347, 8007, 3484, 30083, 17918, 207624, 44562, 1298187, 865626, 249626, 42625, 2047252]
Reference [61, 51158, 6098, 7188, 7694, 45462, 8894, 8762, 8732, 3263, 183208, 12540, 12838, 1776000, 53481, 3200, 36400, 3051, 5234496, 118562, 6349000, 238937, 13328, 41558, 35281, 1482500, 5100, 4718, 4675, 8715, 31927, 1968, 2625, 4796, 49297, 23984, 48453, 5203, 27437, 11742, 16064, 30747, 108581, 21604, 18398, 30638, 16472, 8785, 54580, 29139, 928374, 126687, 1140828, 3585126, 1314500, 91031, 6914500]
MiniOS [62, 5290, 5052, 6350, 6295, 19938, 6073, 5605, 5775, 3045, 111762, 9650, 9362, 253438, 8393, 2745, 44330, 2599, 3231000, 36390, 2126504, 80813, 4156, 11882, 78656, 422000, 5611, 1937, 4076, 4438, 4698, 906, 1031, 1953, 11250, 14218, 3515, 4242, 19625, 9088, 6210, 8732, 11760, 7312, 8610, 8729, 4081, 3464, 3618, 15949, 759750, 12843, 4953, 968250, 421124, 25343, 2102000]
MiniOS [60, 5236, 5057, 6468, 6503, 22614, 5281, 5310, 5690, 4211, 194768, 18346, 18368, 1073437, 10516, 2665, 86953, 4035, 6382504, 81953, 4110000, 105688, 3937, 15144, 85781, 674752, 6550, 1984, 4151, 4446, 4372, 922, 1031, 1937, 23328, 14031, 3453, 4136, 17078, 8692, 6414, 9520, 12008, 7470, 9239, 10992, 5356, 3784, 5016, 23598, 947876, 15750, 8546, 1511000, 1113500, 64094, 4163500]
Reference [60, 56226, 7056, 7374, 9036, 60684, 8898, 9122, 8606, 4662, 204133, 12830, 12880, 1379937, 53197, 2681, 39308, 3607, 3780000, 81625, 4082000, 221500, 12218, 21597, 18344, 892252, 3861, 4906, 4434, 6936, 28274, 2406, 3531, 5015, 48312, 23781, 52390, 5125, 28453, 11574, 16243, 30120, 56748, 12810, 10382, 12910, 7633, 3630, 29460, 17178, 271126, 41406, 1301437, 6444500, 2316250, 116187, 8288500]
Reference [161, 92562, 10482, 9096, 10352, 84744, 11236, 9217, 9236, 4685, 233838, 12916, 12928, 1249813, 76486, 5152, 72202, 3909, 6516000, 115734, 3867000, 231125, 13085, 36740, 19812, 1521248, 4937, 4828, 4341, 7028, 41900, 2062, 2703, 7218, 110515, 33343, 99312, 6851, 34859, 17856, 21477, 46386, 63127, 13293, 10690, 13235, 7992, 3799, 27652, 17906, 264126, 38718, 1283625, 964750, 190624, 42250, 1187748]
MiniOS [60, 6032, 5390, 5776, 6870, 22564, 5448, 5556, 5966, 2767, 110718, 9000, 8800, 243875, 7165, 1937, 31820, 2636, 2721504, 37281, 1893000, 77125, 3828, 9982, 48875, 314500, 3028, 1875, 3866, 4112, 4240, 875, 984, 1859, 10578, 13593, 3656, 4007, 16812, 7990, 5778, 8296, 10988, 6638, 8256, 8224, 3944, 3320, 3452, 15318, 453124, 9344, 3500, 699750, 385874, 25219, 1367500]
Kernel workloads meeting 3x: 14/56
Configuration: 8 vCPUs, 128 MiB, GICv3
Reference [60, 158509, 8478, 9591, 12072, 116661, 12014, 11058, 14451, 3915, 460078, 12109, 11796, 857938, 64223, 3450, 37042, 4169, 4403000, 164703, 4591504, 223500, 13890, 32518, 19093, 1031252, 5676, 4671, 4286, 5756, 27319, 3078, 6015, 7359, 185953, 23187, 149890, 7972, 31500, 19984, 26331, 37852, 62994, 14284, 10800, 13744, 8354, 3415, 27689, 17202, 586624, 88156, 1294421, 1059376, 225750, 41593, 1657252]
MiniOS [61, 5285, 4920, 5856, 6306, 21676, 5198, 5180, 5187, 2389, 198219, 9374, 9002, 336875, 10155, 2160, 31692, 3355, 4213000, 63734, 2560000, 80062, 4023, 10352, 73656, 506500, 6067, 1921, 4158, 4430, 4498, 937, 1031, 1922, 11218, 14343, 3578, 4168, 17546, 8328, 6054, 8652, 11515, 6966, 8574, 8554, 4092, 3485, 3642, 16038, 727250, 9812, 3922, 995624, 644376, 25656, 2097000]
MiniOS [62, 5074, 4803, 5723, 5999, 19809, 4938, 5028, 5043, 2248, 192233, 9360, 8858, 353937, 9709, 1566, 34528, 3091, 4439000, 57656, 2455496, 78875, 3937, 10078, 73094, 498252, 5162, 1890, 3938, 4204, 4358, 890, 984, 1890, 11250, 13859, 3484, 4136, 17031, 8084, 5808, 8294, 11004, 6686, 8214, 8160, 3896, 3334, 3514, 15319, 549626, 9500, 3578, 896500, 454750, 25844, 2181248]
Reference [60, 76790, 5830, 7166, 7558, 41536, 8478, 8567, 8457, 4183, 474089, 11740, 11550, 1181438, 60255, 2875, 40295, 3365, 3801504, 170843, 3530000, 208187, 12171, 26534, 18562, 1009248, 6288, 4703, 4436, 6025, 47514, 1968, 2640, 7250, 48531, 42531, 123781, 12765, 30547, 13873, 18905, 47090, 63855, 14544, 18260, 13728, 8205, 3680, 35697, 18343, 336126, 47687, 1269718, 1444624, 239750, 51656, 1744500]
Reference [60, 64592, 5720, 7143, 7434, 44422, 8405, 8628, 8846, 3968, 511878, 30534, 39642, 3565063, 121563, 5223, 71938, 5294, 6889000, 142515, 5384000, 214688, 12734, 36152, 51312, 1531500, 6352, 4609, 10614, 5721, 26269, 1953, 2578, 4656, 42718, 21312, 49859, 5089, 26765, 11366, 17261, 29546, 49692, 11974, 9700, 12204, 7443, 3357, 24934, 17140, 864250, 48781, 1280031, 1010626, 246250, 42281, 1816248]
MiniOS [60, 5262, 4889, 5901, 6259, 21768, 5142, 5196, 5209, 2395, 193251, 9312, 8842, 327812, 9056, 2122, 34942, 3184, 4925496, 116953, 2079000, 82375, 3921, 10329, 74875, 502500, 5645, 1875, 4010, 4256, 4492, 906, 1015, 1921, 11125, 14375, 3687, 4132, 17484, 8337, 5968, 8464, 11208, 6802, 8469, 8501, 4068, 3526, 3622, 15866, 629376, 11000, 4375, 984000, 447250, 25625, 2289252]
MiniOS [58, 5248, 4824, 5838, 6186, 19622, 4928, 4935, 5030, 2078, 188570, 9134, 8708, 351687, 11719, 1734, 34508, 3117, 4252496, 61156, 2490504, 79000, 3890, 10048, 74468, 486248, 5105, 1875, 3941, 4233, 4305, 922, 984, 1922, 11156, 13515, 3406, 4078, 16953, 8067, 5842, 8435, 11246, 6720, 8440, 8254, 3962, 3346, 3478, 15166, 592876, 9687, 3609, 818500, 436876, 25594, 2028248]
Reference [62, 65980, 5864, 7326, 7741, 47927, 8564, 8596, 8614, 4056, 484502, 12241, 11987, 809937, 53586, 3776, 33217, 3782, 4697000, 172765, 5685496, 220250, 13539, 14425, 20593, 992500, 6514, 4828, 5023, 6301, 22389, 2031, 2828, 5125, 51062, 25359, 41062, 5593, 43046, 11998, 17998, 34064, 61908, 12398, 10046, 12788, 7724, 3536, 27555, 18246, 320876, 44344, 1322265, 1267250, 249250, 43468, 1893500]
Reference [60, 75153, 5858, 7054, 7498, 45510, 8504, 8716, 8646, 3934, 585010, 21606, 23666, 3510688, 106809, 3248, 44356, 5677, 9168000, 361890, 6914496, 230125, 12015, 37540, 18969, 1794752, 6789, 4765, 5040, 7676, 50794, 2578, 5984, 8093, 55390, 29625, 68656, 7460, 29859, 15083, 23132, 46368, 56090, 12608, 10774, 13429, 7884, 3589, 27258, 17988, 485624, 68125, 1304687, 1959250, 370000, 47343, 3352000]
MiniOS [64, 5302, 4992, 6039, 6238, 21352, 5119, 5104, 5117, 2263, 193746, 21519, 15719, 334125, 12909, 1877, 32699, 3192, 3726000, 51796, 2318504, 81000, 4132, 10548, 74750, 429748, 5419, 1906, 4022, 4366, 4421, 1000, 1031, 1984, 11125, 13984, 3515, 4226, 17312, 8304, 6092, 8738, 11466, 6996, 8648, 8622, 4140, 3526, 3947, 16270, 605626, 10125, 3578, 928500, 426624, 27000, 3917000]
Kernel workloads meeting 3x: 15/56
```

</details>

## 匿名管道

在 components/minios 下运行以下命令。每个程序都链接对应架构的原生 SDK，配置为 8 MiB。ARMv6 为单核，其他目标各测单核、四核和八核。计时包含从串口提交命令到返回提示符的全程，不能当成单次管道操作延迟。

```sh
python3 ../../benchmark/minios/thread-life.py --program pipe --repeat 20
python3 ../../benchmark/minios/thread-life.py --repeat 5
python3 ../../benchmark/minios/posix-conformance.py
```

[原生程序](thread-pipe.cc)在写满后只腾出一字节，检查两字节 writev 返回 EAGAIN 且不改变 FIFO 内容。腾出第二字节后再次写入，验证 readv 能按顺序读到两个字节。另测满管道写端阻塞、fork 排除、子进程退出关闭、poll 挂断、多个读者争用一个字节及取消读者后再次收发。测试中的调度同步未限定每个系统调用进入内核的精确次序。

初版专项 218/220，ARMv7 Thumb 八核和 MIPS 四核各一次返回 124。当时另有编译任务，超时原因未确定。独立复跑 440/440。随后加入取消和描述符耗尽测试。旧版 ARMv7 单核的 sysconf 报告过大，导致填充未达到上限就返回 78。修正后专项 440/440，九个程序整套 990/990。AArch64 单核和四核 POSIX 子集通过。未扩充 Shell 验收。

整机运行 `python3 ../../benchmark/minios/smoke.py --timeout 15` 首次通过七个架构。MIPS 八核完成 compute 后执行 run threads，串口只返回命令回显，等待退出状态超时。使用 `python3 ../../benchmark/minios/smoke.py mips --timeout 15` 单独复测通过。原因未确定，未计为稳定通过。AArch64 的管道等待、描述符替换、EOF 与 EPIPE 整机测试通过。

AArch64 共用静态程序测得管道 writev/readv 的单核、四核、八核比值分别为 1.26×、1.23×、1.20×，双线程管道往返为 2.27×、2.38×、2.19×。均未达到 10 倍。性能采样在前台 sysconf 修正前完成，未测前台调度器或 O_CLOFORK 单独开销。

<details><summary>初版、独立重跑、容量修正前及最终两轮记录（纳秒）</summary>

```text
all
armv6 SMP=1 pipe PASS ns [5168542, 2075500, 1930042, 1757000, 1700000, 1830708, 1694166, 1731417, 1710791, 1724542]
armv7 SMP=1 pipe PASS ns [5045125, 2628500, 2537542, 2134250, 2433708, 2238041, 2127084, 2833542, 2172542, 2104709]
armv7 SMP=4 pipe PASS ns [6162625, 3498250, 2975042, 2957000, 3033667, 3596875, 3016208, 2865958, 2805875, 2891000]
armv7 SMP=8 pipe PASS ns [16812416, 8497209, 9183042, 6039875, 8528708, 8344084, 10493708, 10427000, 12540500, 9167709]
armv7-thumb SMP=1 pipe PASS ns [10694209, 5890625, 4393708, 3841042, 1922333, 3318542, 4927417, 5545583, 3114167, 4012667]
armv7-thumb SMP=4 pipe PASS ns [79791834, 6343916, 5371833, 5679541, 6138000, 5966459, 5980250, 6299708, 5223959, 5718000]
armv7-thumb SMP=8 pipe FAIL ns [15455416, 9360125, 7653333, 7369750, 7663791, 9140375, 8272125, 7247958, 5757291]
armv7-thumb SMP=8 pipe errors [(9, b'user: status 124', 139555917)]
arm64 SMP=1 pipe PASS ns [26990500, 47812417, 27299541, 12199167, 216524459, 12631958, 13868500, 231385250, 7773167, 47507833]
arm64 SMP=4 pipe PASS ns [20132791, 14131167, 9953833, 43280250, 15667208, 16784750, 113519000, 12459042, 184477000, 15430166]
arm64 SMP=8 pipe PASS ns [17158250, 14401333, 16477583, 85090166, 23114750, 22106666, 152729042, 19861083, 38416083, 61643458]
x86 SMP=1 pipe PASS ns [10930000, 6375084, 5611292, 6089208, 4859125, 9335042, 36596292, 22483000, 10197875, 10152583]
x86 SMP=4 pipe PASS ns [16274209, 7659583, 7793458, 8050208, 7482167, 5656583, 7286833, 7230125, 7682958, 7474125]
x86 SMP=8 pipe PASS ns [12183750, 6650542, 9810709, 10761583, 7717208, 9157416, 10646459, 9900250, 5876709, 10629375]
x64 SMP=1 pipe PASS ns [10182583, 3542708, 4968083, 4182708, 2617209, 2384250, 2413792, 3858042, 3099875, 3116167]
x64 SMP=4 pipe PASS ns [13999584, 6510208, 6728417, 5765959, 6387584, 4806167, 5692792, 5938792, 6125083, 5900000]
x64 SMP=8 pipe PASS ns [127856167, 84283209, 6746083, 8720792, 131782667, 84639667, 22641334, 13403500, 8423333, 10059583]
mips SMP=1 pipe PASS ns [38173375, 5288083, 4458541, 3917416, 5283500, 4956333, 4793959, 5239917, 6291000, 5239709]
mips SMP=4 pipe FAIL ns [42631583, 8117000, 8795500, 8288042, 7493250, 8134458, 112397750, 22472083, 15147791]
mips SMP=4 pipe errors [(6, b'user: status 124', 130498583)]
mips SMP=8 pipe PASS ns [15568250, 7227500, 7351959, 7917375, 9496917, 7612500, 7322958, 6567542, 9928541, 7334000]
mipsel SMP=1 pipe PASS ns [22501042, 6457791, 5673333, 5207709, 10060875, 11191667, 11047000, 5623667, 5945333, 7832792]
mipsel SMP=4 pipe PASS ns [39839541, 15363542, 7268917, 10670708, 9499792, 31225792, 14826500, 10819875, 12188791, 114644167]
mipsel SMP=8 pipe PASS ns [11206292, 14423083, 9826125, 9403458, 6664291, 7114416, 8609417, 8452333, 7386375, 7455042]
retry
armv6 SMP=1 pipe PASS ns [6306459, 2354458, 2012667, 2041333, 2112375, 1807666, 1883333, 1940792, 1814708, 1823917, 1826000, 2186666, 1758500, 3395458, 1879708, 2144917, 1795000, 1729750, 2001084, 1791625]
armv7 SMP=1 pipe PASS ns [4971625, 2474000, 2520334, 2187667, 3562250, 2162750, 2103166, 2113042, 2200625, 2158542, 2091458, 2184875, 2461292, 2279792, 2129875, 2062666, 2166958, 2077125, 2008792, 2088584]
armv7 SMP=4 pipe PASS ns [6375292, 3429333, 3137375, 3086459, 3272000, 3284958, 3082709, 3059250, 3362209, 2995167, 3288000, 3009500, 2943042, 3177709, 3081542, 3517459, 3215500, 3224708, 3338083, 3088708]
armv7 SMP=8 pipe PASS ns [7973625, 5182625, 4794625, 4676417, 5150542, 4620250, 4942875, 4371541, 4577625, 4560208, 5649500, 4722458, 4801958, 4883125, 5024333, 4502833, 5007000, 4603375, 4396417, 4466000]
armv7-thumb SMP=1 pipe PASS ns [5606167, 2641208, 1928250, 2110875, 2155292, 2150583, 2658458, 2340583, 2123000, 1966125, 1897333, 1932875, 2032333, 1976833, 1878291, 2875667, 2119708, 1927375, 1875125, 1898541]
armv7-thumb SMP=4 pipe PASS ns [6148333, 3720083, 3019042, 3048000, 3189208, 3102125, 3125458, 3080958, 2954166, 3520417, 3057792, 3573666, 3040250, 2795750, 2984833, 4802625, 5439750, 3915542, 3102875, 3600417]
armv7-thumb SMP=8 pipe PASS ns [9369375, 4847750, 7896583, 8351625, 6895166, 4353791, 5136333, 4897542, 5830500, 5141125, 8975083, 5743625, 8031542, 5577167, 8261417, 6226958, 6561209, 8872125, 5607375, 6136250]
arm64 SMP=1 pipe PASS ns [16425667, 9571500, 10358667, 9628125, 9478750, 10263417, 9576041, 134868625, 15233583, 40068167, 120802625, 21252917, 18222166, 92822291, 114960708, 13487500, 55911209, 16769708, 20354458, 109039167]
arm64 SMP=4 pipe PASS ns [26330375, 16320416, 23757834, 16245167, 15223000, 27959042, 153246542, 124180042, 29724416, 43594333, 287762917, 24910666, 25372750, 146823125, 148872084, 30932625, 15603667, 190291333, 19702708, 15113958]
arm64 SMP=8 pipe PASS ns [51480292, 45426792, 144649208, 41404333, 20422833, 20384917, 320718667, 132232292, 34828375, 21859000, 142461250, 22707166, 20906042, 19505542, 114650125, 21552542, 18446875, 19446334, 79045125, 35580500]
x86 SMP=1 pipe PASS ns [14117875, 4542666, 6212208, 5799458, 6359208, 6033333, 4702083, 9275250, 5082375, 5891166, 13287791, 4947334, 3467791, 5964292, 6178167, 5823958, 5858666, 6012458, 6553000, 5860125]
x86 SMP=4 pipe PASS ns [16337583, 7666166, 7654416, 7527417, 7255500, 7773041, 7724625, 8240125, 8005916, 7674208, 7508000, 7863459, 7386708, 9387917, 8859000, 8543292, 7414084, 6662417, 7493625, 57816917]
x86 SMP=8 pipe PASS ns [16059917, 11023000, 7951667, 10433375, 7751042, 11404583, 10416667, 11370292, 10338583, 6954958, 10940834, 9456750, 7473000, 9798708, 8939000, 10407208, 7401250, 11131084, 7388750, 10462833]
x64 SMP=1 pipe PASS ns [11780833, 4681083, 4398334, 4169833, 4694834, 4318250, 4562458, 4236917, 4677791, 4395000, 4066166, 4031917, 5041000, 4131208, 4056875, 4183958, 4336959, 4327459, 4236750, 2441375]
x64 SMP=4 pipe PASS ns [14329583, 6576125, 7219209, 4084542, 5773500, 6185209, 5686125, 5783250, 6071542, 5346292, 5770833, 7216000, 6114875, 6379666, 5912459, 5723583, 6429458, 6308333, 5870375, 6718708]
x64 SMP=8 pipe PASS ns [15911459, 9621208, 5679708, 8713917, 8035875, 8586375, 8596125, 8996583, 7569583, 7933833, 6860792, 8001500, 9653209, 7775541, 8937458, 8298250, 6561875, 46662583, 35973708, 8516375]
mips SMP=1 pipe PASS ns [20521875, 6065209, 5040333, 4916417, 4979333, 5059250, 5059250, 6347542, 5126333, 4929541, 5352625, 4613209, 4750000, 5085000, 5270166, 4403417, 3605083, 5073000, 4780542, 4974291]
mips SMP=4 pipe PASS ns [17982500, 4521666, 4435375, 5581084, 5652750, 5810375, 4454542, 4526708, 5890916, 4569625, 5800541, 4532417, 4505667, 4559875, 4491916, 4492792, 5412875, 5789375, 5875041, 5832250]
mips SMP=8 pipe PASS ns [10651417, 5823458, 5925667, 6131833, 5732334, 5812000, 5740083, 5864083, 6003375, 5935833, 5867375, 5983292, 6067750, 6008792, 5799375, 5911583, 5835250, 5867834, 5857167, 5805333]
mipsel SMP=1 pipe PASS ns [15816166, 2136583, 2005041, 2073125, 2065041, 2008917, 2070875, 2068958, 2097375, 2135083, 2043458, 2048458, 2025791, 2031833, 2040541, 2033250, 2030625, 2116292, 2028792, 2016208]
mipsel SMP=4 pipe PASS ns [18374125, 4551334, 4432250, 4640250, 4488916, 5716083, 4539708, 4501917, 5934167, 4565917, 4619916, 4528083, 4584917, 4519875, 4623958, 4530458, 5776250, 4676292, 4516083, 4493000]
mipsel SMP=8 pipe PASS ns [12193541, 7804041, 11968958, 6384708, 7608584, 7864333, 6373416, 7430500, 7558792, 4914042, 7314334, 5857834, 6108333, 7124708, 6680333, 7951458, 8979333, 9998792, 7226167, 10703250]
before
armv7 SMP=1 pipe FAIL ns []
armv7 SMP=1 pipe errors [(0, b'user: status 78', 5979917)]
final
armv6 SMP=1 pipe PASS ns [6530833, 3457625, 3140750, 3154667, 3110625, 3285625, 3212958, 3061292, 3256083, 3253625, 3173334, 3112584, 2995417, 3000166, 3044875, 2999417, 3180750, 3098291, 3083333, 3338625]
armv7 SMP=1 pipe PASS ns [6726208, 4206834, 4097750, 4026458, 3955375, 3907375, 3894500, 3948541, 3824208, 3844792, 3846083, 3892167, 3890167, 3822542, 3849417, 3794958, 3960625, 3821416, 3828500, 3980084]
armv7 SMP=4 pipe PASS ns [7478583, 5244666, 5041208, 4972000, 4911500, 4953042, 4912250, 4829667, 5319292, 4915917, 4865959, 5078042, 4983500, 4894625, 4885375, 4944625, 4937250, 4931958, 4900667, 4873167]
armv7 SMP=8 pipe PASS ns [8486125, 6674250, 6500083, 6322458, 6416375, 6304750, 6304250, 6331209, 6318583, 6332209, 6432583, 6324500, 6435459, 6394292, 6330917, 6301917, 6324709, 6427292, 6364542, 6313083]
armv7-thumb SMP=1 pipe PASS ns [6661250, 4134958, 3971541, 3832250, 3944834, 3770666, 3825125, 3804833, 3844708, 3772042, 3754209, 3798916, 3940166, 3768167, 3853000, 3832500, 3770292, 3787875, 3772042, 3808584]
armv7-thumb SMP=4 pipe PASS ns [7492875, 5163958, 5012042, 4956166, 5073167, 5050833, 4841041, 4875708, 5083792, 4929166, 4961209, 5108500, 4917792, 4962083, 4993792, 4920583, 4919375, 4855291, 5030166, 4898209]
armv7-thumb SMP=8 pipe PASS ns [8291250, 6681750, 6581584, 6276083, 6295042, 6165000, 6255375, 6269041, 6257709, 6207458, 6220625, 6205500, 6316416, 6260625, 6103458, 6254250, 6242000, 6238958, 6122625, 6185916]
arm64 SMP=1 pipe PASS ns [12268458, 7507291, 7617125, 7507375, 7449042, 7366125, 7473708, 7352416, 7300875, 7342250, 7472667, 7360291, 7359958, 7413375, 7313333, 7381875, 7474458, 7506250, 7316000, 7453500]
arm64 SMP=4 pipe PASS ns [14680041, 10504042, 10396084, 10188542, 10260875, 10282625, 10342250, 10285000, 10202084, 10308375, 10339250, 10240750, 10389792, 10272417, 10275208, 10353250, 10272667, 10159041, 10410000, 10305250]
arm64 SMP=8 pipe PASS ns [15925292, 13410375, 13007167, 13281625, 13210875, 13143292, 13716291, 12901416, 12733458, 12798083, 12620875, 12771709, 12937708, 13082041, 12859458, 13059750, 12855916, 12667625, 12654042, 12968333]
x86 SMP=1 pipe PASS ns [8158209, 4447291, 4569458, 4430375, 4377416, 4486750, 4306375, 4278333, 4396416, 4341000, 4306292, 4297125, 4326458, 4358500, 4355375, 4270625, 4359542, 4547959, 4363416, 4296500]
x86 SMP=4 pipe PASS ns [8787583, 5562500, 5383375, 5470750, 5436542, 5468250, 5430625, 5489917, 5511791, 5421791, 5415500, 5504583, 5610750, 5509292, 5387542, 5500000, 5495541, 5406166, 5400459, 5365458]
x86 SMP=8 pipe PASS ns [9212459, 6983375, 6839416, 6845166, 6939000, 6849042, 6848375, 6828000, 7053500, 6815292, 7008209, 7021708, 6866709, 6819500, 6856792, 6893292, 6788500, 6797666, 6835500, 6833666]
x64 SMP=1 pipe PASS ns [6987125, 3399917, 3222333, 3159250, 3176917, 3195083, 3129042, 3140250, 3098834, 3073708, 3129291, 3169584, 3156250, 3145167, 3157375, 3193917, 3152166, 3182541, 3169416, 3083750]
x64 SMP=4 pipe PASS ns [7950541, 4553750, 4184583, 4331875, 4615792, 4635041, 4291958, 4404375, 4215417, 4211334, 4350584, 4337834, 4467459, 4284667, 4200292, 4176291, 4269416, 4137041, 4177250, 4215792]
x64 SMP=8 pipe PASS ns [8324459, 5789417, 5716625, 5558542, 5571291, 5554375, 5605875, 5553417, 5549292, 5580584, 5507667, 5475917, 5563166, 5547792, 5493292, 5641291, 5550875, 5473833, 5570375, 5518459]
mips SMP=1 pipe PASS ns [16905542, 3515458, 3471416, 3454167, 3417333, 3543500, 3541375, 3496041, 3595333, 3580292, 3512250, 3402542, 3406209, 3481166, 3531583, 3369833, 3553542, 3505375, 3444417, 3479458]
mips SMP=4 pipe PASS ns [19168917, 5725250, 5684792, 5765292, 5604458, 5907750, 5659667, 5770875, 5732250, 5666750, 5527958, 5711875, 5690291, 5679917, 5655542, 5631625, 5663666, 5822584, 6013875, 5730834]
mips SMP=8 pipe PASS ns [12793875, 7331666, 7005667, 6917625, 6774500, 6895708, 6667917, 6818333, 6911292, 6937583, 6925583, 6656542, 6965250, 6896583, 6874208, 6864584, 4191917, 7101791, 6758209, 5539916]
mipsel SMP=1 pipe PASS ns [17037250, 3394083, 3437542, 3444208, 3461625, 3690709, 3635209, 3439917, 3490000, 3606916, 3635542, 3479625, 3447958, 3516375, 3542917, 3521708, 3484000, 3556750, 3412250, 4338042]
mipsel SMP=4 pipe PASS ns [21717625, 5431750, 5673333, 5720250, 5746042, 5659000, 5674792, 5656166, 5749000, 5768125, 5692875, 5694459, 5696042, 5714125, 5742667, 5525333, 5764584, 5972875, 5766750, 5747542]
mipsel SMP=8 pipe PASS ns [12766625, 6860125, 6887291, 6868917, 6952833, 6876042, 7167208, 6912917, 6815333, 6894916, 6823333, 6888250, 7103959, 6754625, 6977625, 6937417, 6880791, 6960708, 6820458, 6831833]
suite
armv6 SMP=1 lifecycle PASS ns [7102125, 4052375, 3915166, 3706125, 3602542]
armv6 SMP=1 sync PASS ns [3920459, 2673209, 2533125, 2368833, 2436208]
armv6 SMP=1 keys PASS ns [3900291, 2339250, 2170333, 2191917, 2016375]
armv6 SMP=1 sem PASS ns [3466708, 2172625, 1938209, 1820958, 1791792]
armv6 SMP=1 clock PASS ns [22575375, 20326167, 20549084, 20470792, 20154041]
armv6 SMP=1 fork PASS ns [3785000, 1786750, 1580959, 1562792, 1687958]
armv6 SMP=1 cancel PASS ns [9368333, 8037791, 7725875, 7760291, 7610875]
armv6 SMP=1 policy PASS ns [3851834, 2332917, 2206209, 2014875, 2097375]
armv6 SMP=1 pipe PASS ns [6378125, 3505125, 3201042, 3219583, 3146541]
armv7 SMP=1 lifecycle PASS ns [6996084, 5093750, 4657583, 4582542, 4543083]
armv7 SMP=1 sync PASS ns [4108291, 3710583, 3798375, 3580334, 3665584]
armv7 SMP=1 keys PASS ns [3864958, 2921166, 2524708, 2473584, 2582792]
armv7 SMP=1 sem PASS ns [3480459, 2623541, 2398084, 2255417, 2298083]
armv7 SMP=1 clock PASS ns [22363250, 21529042, 21392875, 21201167, 21148625]
armv7 SMP=1 fork PASS ns [3711458, 2049916, 1897792, 1856666, 1807292]
armv7 SMP=1 cancel PASS ns [9242792, 8786167, 8418333, 8430167, 8394917]
armv7 SMP=1 policy PASS ns [4032375, 2834583, 2647250, 2583625, 2504375]
armv7 SMP=1 pipe PASS ns [6839291, 4251375, 4006375, 3900416, 3868625]
armv7 SMP=4 lifecycle PASS ns [9653417, 8339250, 8212666, 8193250, 8101041]
armv7 SMP=4 sync PASS ns [5063500, 5470583, 5349167, 5216750, 5117167]
armv7 SMP=4 keys PASS ns [4785000, 3941292, 3907958, 3803250, 3882250]
armv7 SMP=4 sem PASS ns [5704834, 4811208, 4416125, 4375667, 4151250]
armv7 SMP=4 clock PASS ns [23224250, 23087459, 22962250, 22852333, 22830667]
armv7 SMP=4 fork PASS ns [4459042, 2710583, 2494167, 2518666, 2519542]
armv7 SMP=4 cancel PASS ns [9974458, 10358417, 10132458, 10091125, 10099584]
armv7 SMP=4 policy PASS ns [5810375, 4561833, 4387291, 4351791, 4303083]
armv7 SMP=4 pipe PASS ns [7598292, 5192625, 6361042, 6221458, 4987833]
armv7 SMP=8 lifecycle PASS ns [12932416, 12436958, 12596125, 12434625, 12407250]
armv7 SMP=8 sync PASS ns [6395333, 7862417, 7899583, 7586333, 7712708]
armv7 SMP=8 keys PASS ns [5564708, 5570125, 5170625, 5098375, 5143292]
armv7 SMP=8 sem PASS ns [7640541, 7124458, 7275792, 6459083, 6810209]
armv7 SMP=8 clock PASS ns [23587542, 24657292, 25061750, 25062667, 25007500]
armv7 SMP=8 fork PASS ns [5288333, 3707708, 3393292, 3331375, 3304917]
armv7 SMP=8 cancel PASS ns [12254583, 12502958, 12251416, 12171000, 12137958]
armv7 SMP=8 policy PASS ns [6563875, 6042167, 5942833, 5767958, 5840375]
armv7 SMP=8 pipe PASS ns [8494416, 6640333, 6449084, 6294334, 6445875]
armv7-thumb SMP=1 lifecycle PASS ns [6845000, 4382583, 4105625, 4103958, 4111541]
armv7-thumb SMP=1 sync PASS ns [3795208, 3206708, 2937166, 2957209, 2885167]
armv7-thumb SMP=1 keys PASS ns [3852417, 2641083, 2529958, 2351458, 2421000]
armv7-thumb SMP=1 sem PASS ns [3374417, 2580042, 2311750, 2232750, 2221667]
armv7-thumb SMP=1 clock PASS ns [22059667, 21430458, 21129458, 21165250, 21097000]
armv7-thumb SMP=1 fork PASS ns [3923000, 2132167, 1706083, 1608666, 1585541]
armv7-thumb SMP=1 cancel PASS ns [9659375, 8604291, 8301542, 8210375, 7993667]
armv7-thumb SMP=1 policy PASS ns [4070167, 2887584, 2615500, 2719750, 2520667]
armv7-thumb SMP=1 pipe PASS ns [6811875, 4131708, 3953542, 3896834, 3800041]
armv7-thumb SMP=4 lifecycle PASS ns [9908041, 7692375, 7543000, 7428750, 7364542]
armv7-thumb SMP=4 sync PASS ns [5261042, 5271500, 5116916, 5116416, 5158917]
armv7-thumb SMP=4 keys PASS ns [4792166, 3896083, 3710292, 3620292, 3549625]
armv7-thumb SMP=4 sem PASS ns [5412875, 4545708, 4259459, 4351791, 4091167]
armv7-thumb SMP=4 clock PASS ns [23114208, 22998500, 22434750, 22207084, 22793500]
armv7-thumb SMP=4 fork PASS ns [4442375, 2535250, 2409792, 2338000, 2282458]
armv7-thumb SMP=4 cancel PASS ns [10325125, 9935750, 9724583, 9663625, 9763250]
armv7-thumb SMP=4 policy PASS ns [5868583, 4827625, 4516500, 4415708, 4473042]
armv7-thumb SMP=4 pipe PASS ns [7411916, 5137000, 4925125, 4773083, 4840083]
armv7-thumb SMP=8 lifecycle PASS ns [13376625, 12193792, 11800833, 11657333, 11741792]
armv7-thumb SMP=8 sync PASS ns [6449417, 7737375, 7578208, 7554000, 7638750]
armv7-thumb SMP=8 keys PASS ns [5871500, 5431083, 5145208, 5104375, 5045625]
armv7-thumb SMP=8 sem PASS ns [7470875, 6935125, 6488959, 6604333, 6803625]
armv7-thumb SMP=8 clock PASS ns [23867542, 24996625, 24638584, 24744250, 24714333]
armv7-thumb SMP=8 fork PASS ns [5445083, 3467667, 3165458, 3188292, 3267333]
armv7-thumb SMP=8 cancel PASS ns [12570625, 12096667, 12358459, 11926541, 11904666]
armv7-thumb SMP=8 policy PASS ns [6882792, 6338792, 6057792, 5894500, 5777708]
armv7-thumb SMP=8 pipe PASS ns [8367292, 6633667, 6345375, 6206666, 6168791]
arm64 SMP=1 lifecycle PASS ns [11209791, 6918583, 6918750, 6877875, 6831083]
arm64 SMP=1 sync PASS ns [5928833, 3285834, 3219750, 3212916, 3192167]
arm64 SMP=1 keys PASS ns [6334917, 3922791, 3712375, 3704583, 3685792]
arm64 SMP=1 sem PASS ns [5812625, 3271791, 3115959, 3062583, 2992750]
arm64 SMP=1 clock PASS ns [24099625, 21457542, 21430792, 21883583, 21531250]
arm64 SMP=1 fork PASS ns [6679250, 3327208, 3271708, 3301750, 3261333]
arm64 SMP=1 cancel PASS ns [35395458, 31091750, 31771500, 29998083, 32120208]
arm64 SMP=1 policy PASS ns [5852917, 3127791, 3220000, 3081125, 3071041]
arm64 SMP=1 pipe PASS ns [11958250, 7548750, 7385375, 7529792, 7567041]
arm64 SMP=4 lifecycle PASS ns [22897750, 19343375, 19271917, 18943375, 19416125]
arm64 SMP=4 sync PASS ns [9033334, 6562083, 6541042, 6578875, 6347958]
arm64 SMP=4 keys PASS ns [8714166, 6624917, 6465958, 6350125, 6234083]
arm64 SMP=4 sem PASS ns [8673834, 6090083, 6481667, 6034291, 5977792]
arm64 SMP=4 clock PASS ns [25699292, 23822167, 23710750, 23627042, 23563250]
arm64 SMP=4 fork PASS ns [8487541, 5144042, 5014625, 5070792, 4924209]
arm64 SMP=4 cancel PASS ns [12956709, 10286917, 10476417, 10124875, 9834125]
arm64 SMP=4 policy PASS ns [7688125, 5334083, 5422250, 5223834, 5218167]
arm64 SMP=4 pipe PASS ns [14301500, 10222791, 10092041, 10174041, 10009625]
arm64 SMP=8 lifecycle PASS ns [26474333, 24704458, 24427583, 24510084, 24440792]
arm64 SMP=8 sync PASS ns [10920666, 12983916, 10418125, 10349125, 9902666]
arm64 SMP=8 keys PASS ns [10378125, 9446666, 9472042, 9305584, 9465000]
arm64 SMP=8 sem PASS ns [10844541, 8644208, 9138250, 9000917, 8829042]
arm64 SMP=8 clock PASS ns [27714583, 27118875, 27139750, 27406792, 27438083]
arm64 SMP=8 fork PASS ns [11786083, 8153958, 9668500, 9238709, 8158333]
arm64 SMP=8 cancel PASS ns [28963542, 48797417, 42945541, 44533875, 43186333]
arm64 SMP=8 policy PASS ns [16764541, 16695334, 14299250, 15190916, 14702000]
arm64 SMP=8 pipe PASS ns [36058041, 26303250, 34915292, 22937125, 26021375]
x86 SMP=1 lifecycle PASS ns [17332042, 10898209, 10576750, 10908667, 6925125]
x86 SMP=1 sync PASS ns [9383750, 7272166, 7201834, 7047125, 7968000]
x86 SMP=1 keys PASS ns [9639875, 6772542, 6902500, 6168625, 6099417]
x86 SMP=1 sem PASS ns [8978416, 6059834, 5539333, 5672083, 5641125]
x86 SMP=1 clock PASS ns [46823292, 56214417, 28930833, 30430709, 47997833]
x86 SMP=1 fork PASS ns [5413209, 2298084, 2235750, 2298542, 2250834]
x86 SMP=1 cancel PASS ns [10182750, 8614500, 8758333, 8703500, 8546209]
x86 SMP=1 policy PASS ns [5134375, 3279625, 3404042, 3216875, 3107792]
x86 SMP=1 pipe PASS ns [8508083, 4495792, 4527875, 4617041, 4378042]
x86 SMP=4 lifecycle PASS ns [9967667, 7424000, 7648083, 7499500, 14255541]
x86 SMP=4 sync PASS ns [6003542, 5567709, 5282166, 5195000, 5488500]
x86 SMP=4 keys PASS ns [5835334, 4322625, 4296625, 4206541, 4282875]
x86 SMP=4 sem PASS ns [6108834, 4470250, 4471958, 4861834, 4698875]
x86 SMP=4 clock PASS ns [24763959, 23442792, 23318750, 23182166, 24831125]
x86 SMP=4 fork PASS ns [6513250, 2684459, 2584000, 2600667, 2762750]
x86 SMP=4 cancel PASS ns [10742333, 9958875, 9754417, 9947667, 9739959]
x86 SMP=4 policy PASS ns [6523000, 5066625, 6795417, 5052625, 5067625]
x86 SMP=4 pipe PASS ns [8974125, 5516709, 5657917, 5496833, 5471709]
x86 SMP=8 lifecycle PASS ns [10386250, 9631042, 9594792, 9455208, 9286916]
x86 SMP=8 sync PASS ns [5930750, 6973458, 6997208, 7163167, 7342792]
x86 SMP=8 keys PASS ns [6614834, 5996458, 6705750, 7041500, 6460333]
x86 SMP=8 sem PASS ns [6765875, 7314875, 6332500, 6162708, 6624750]
x86 SMP=8 clock PASS ns [25168666, 26078500, 25862167, 25699500, 25479500]
x86 SMP=8 fork PASS ns [6526042, 3676291, 3790750, 3695542, 4018750]
x86 SMP=8 cancel PASS ns [11532375, 11968666, 12135125, 12880083, 12633417]
x86 SMP=8 policy PASS ns [7386708, 8228417, 6720208, 6751500, 6849917]
x86 SMP=8 pipe PASS ns [9537167, 7527583, 7207417, 7216417, 7589042]
x64 SMP=1 lifecycle PASS ns [7125333, 3902666, 3738167, 3581875, 3577625]
x64 SMP=1 sync PASS ns [4175583, 2746833, 2676417, 2861667, 2524750]
x64 SMP=1 keys PASS ns [4224709, 2418625, 2412750, 2437208, 2370042]
x64 SMP=1 sem PASS ns [3938875, 2102917, 2157667, 2143792, 1994459]
x64 SMP=1 clock PASS ns [22906583, 21019834, 20885584, 20822958, 19919708]
x64 SMP=1 fork PASS ns [4380500, 1766291, 1476750, 1412167, 1481000]
x64 SMP=1 cancel PASS ns [9728583, 7923584, 7560625, 7649292, 7725333]
x64 SMP=1 policy PASS ns [4466250, 2512500, 2390958, 2370292, 2305208]
x64 SMP=1 pipe PASS ns [6991958, 3301542, 3230334, 3174250, 3190041]
x64 SMP=4 lifecycle PASS ns [9389500, 6896542, 6608333, 6349708, 6405458]
x64 SMP=4 sync PASS ns [5482000, 4568875, 4325125, 4482209, 4309583]
x64 SMP=4 keys PASS ns [5365583, 4022333, 3866166, 4037750, 3853541]
x64 SMP=4 sem PASS ns [5721417, 3827667, 3806667, 3654084, 3815584]
x64 SMP=4 clock PASS ns [23995542, 22491666, 22027000, 22052334, 22355833]
x64 SMP=4 fork PASS ns [5155250, 2299666, 2130792, 2287708, 2195333]
x64 SMP=4 cancel PASS ns [10325125, 8996750, 9035208, 8977583, 9120208]
x64 SMP=4 policy PASS ns [6365375, 4339375, 4491459, 4234083, 4179792]
x64 SMP=4 pipe PASS ns [7852833, 4591583, 4321000, 4295416, 4217334]
x64 SMP=8 lifecycle PASS ns [9829792, 8495000, 8685166, 8448125, 8192208]
x64 SMP=8 sync PASS ns [6145542, 6694792, 6253125, 6005875, 6175292]
x64 SMP=8 keys PASS ns [5918125, 5847542, 5704417, 5471584, 5381625]
x64 SMP=8 sem PASS ns [5750667, 5144333, 4944166, 4884125, 4758958]
x64 SMP=8 clock PASS ns [24462791, 24406916, 24323250, 24195750, 24177042]
x64 SMP=8 fork PASS ns [5068042, 3115000, 2894708, 2891541, 3018416]
x64 SMP=8 cancel PASS ns [10506292, 10545250, 10863125, 10750250, 10701084]
x64 SMP=8 policy PASS ns [6910042, 6076791, 5896625, 5833583, 5797958]
x64 SMP=8 pipe PASS ns [8334750, 5813167, 5710083, 5587291, 5643625]
mips SMP=1 lifecycle PASS ns [17290875, 4135292, 4001292, 4231000, 4034875]
mips SMP=1 sync PASS ns [14602208, 3151125, 2975000, 3318875, 3006000]
mips SMP=1 keys PASS ns [14676500, 2593166, 2551667, 2415375, 2624084]
mips SMP=1 sem PASS ns [14398458, 2342833, 2280708, 2844709, 2666625]
mips SMP=1 clock PASS ns [34394125, 22973042, 22504500, 22474250, 22055375]
mips SMP=1 fork PASS ns [14797333, 1919375, 2038834, 1929791, 3038833]
mips SMP=1 cancel PASS ns [20537500, 8647416, 8505750, 9096000, 9148584]
mips SMP=1 policy PASS ns [15530500, 3626542, 3694167, 3511625, 3465833]
mips SMP=1 pipe PASS ns [17885750, 4503166, 3883292, 4006042, 4599333]
mips SMP=4 lifecycle PASS ns [26746000, 47576750, 56392375, 103746208, 51613292]
mips SMP=4 sync PASS ns [83846041, 51797208, 37445833, 6566125, 6738917]
mips SMP=4 keys PASS ns [26756750, 18465000, 5951958, 3686083, 14236834]
mips SMP=4 sem PASS ns [15176375, 3470792, 3730583, 3591584, 3903458]
mips SMP=4 clock PASS ns [34262167, 23533125, 23394500, 23434292, 23463083]
mips SMP=4 fork PASS ns [15737417, 3672584, 2289542, 3495625, 2203875]
mips SMP=4 cancel PASS ns [23382083, 11967250, 11823250, 11888167, 11834333]
mips SMP=4 policy PASS ns [18756542, 5753250, 5783041, 5746250, 5842041]
mips SMP=4 pipe PASS ns [19110542, 5851417, 5592334, 5828958, 5678958]
mips SMP=8 lifecycle PASS ns [14016250, 15065250, 14421792, 18973459, 15084208]
mips SMP=8 sync PASS ns [41952959, 38824250, 45073333, 43775917, 44349708]
mips SMP=8 keys PASS ns [9687500, 8803166, 10118375, 9749209, 10339000]
mips SMP=8 sem PASS ns [69961708, 57498375, 64042583, 66786667, 27507042]
mips SMP=8 clock PASS ns [25816792, 23695459, 24004291, 24023750, 23906791]
mips SMP=8 fork PASS ns [5841209, 3851541, 3775666, 4738417, 4493166]
mips SMP=8 cancel PASS ns [12869500, 10821292, 12016000, 12129667, 11894458]
mips SMP=8 policy PASS ns [13668875, 11202292, 11354584, 11577709, 11170584]
mips SMP=8 pipe PASS ns [13850125, 7998708, 8337708, 8122833, 8250375]
mipsel SMP=1 lifecycle PASS ns [16971250, 4048375, 4115209, 4138542, 4004125]
mipsel SMP=1 sync PASS ns [14467417, 3049042, 3122208, 3026958, 3010834]
mipsel SMP=1 keys PASS ns [14318792, 2561750, 2624083, 2459291, 2510292]
mipsel SMP=1 sem PASS ns [14076459, 2340291, 2290708, 2225708, 2298875]
mipsel SMP=1 clock PASS ns [36832000, 24816333, 24940083, 24047417, 24783958]
mipsel SMP=1 fork PASS ns [14303208, 1851500, 1689625, 1694667, 1868125]
mipsel SMP=1 cancel PASS ns [20645709, 9134334, 8174208, 9042500, 9590500]
mipsel SMP=1 policy PASS ns [14657666, 3125250, 2777334, 2855792, 2784917]
mipsel SMP=1 pipe PASS ns [16693375, 3485792, 3332208, 3247583, 3340417]
mipsel SMP=4 lifecycle PASS ns [21574833, 8739334, 10107750, 10237917, 9018041]
mipsel SMP=4 sync PASS ns [17143708, 7264041, 7253292, 5784542, 5783084]
mipsel SMP=4 keys PASS ns [16003666, 4362500, 4862542, 4377875, 4414833]
mipsel SMP=4 sem PASS ns [16398250, 4404583, 5045416, 4541791, 4265667]
mipsel SMP=4 clock PASS ns [38301833, 26894125, 27831625, 26548125, 26659416]
mipsel SMP=4 fork PASS ns [15831000, 3306500, 2514917, 3548833, 2085416]
mipsel SMP=4 cancel PASS ns [22940417, 11934750, 11908042, 10616625, 10464000]
mipsel SMP=4 policy PASS ns [16729375, 5522458, 6876667, 5712125, 5805833]
mipsel SMP=4 pipe PASS ns [19750708, 5767792, 5958958, 7028500, 5757833]
mipsel SMP=8 lifecycle PASS ns [21383916, 24891333, 21681500, 20804291, 21743708]
mipsel SMP=8 sync PASS ns [44784250, 42722583, 51080375, 38734875, 40670875]
mipsel SMP=8 keys PASS ns [10850250, 8101583, 10733375, 10165167, 9959042]
mipsel SMP=8 sem PASS ns [35454416, 71835541, 69747584, 36674583, 68904125]
mipsel SMP=8 clock PASS ns [26942667, 24427459, 25129542, 26255166, 25655583]
mipsel SMP=8 fork PASS ns [8570375, 3770125, 5059750, 3895000, 4832792]
mipsel SMP=8 cancel PASS ns [12797042, 12007625, 10575666, 12245875, 12221416]
mipsel SMP=8 policy PASS ns [10485542, 9985500, 10380417, 9942791, 9019334]
mipsel SMP=8 pipe PASS ns [13149417, 9366250, 10928791, 8471584, 9111292]
```

</details>

## 线程调度策略

在 components/minios 下运行以下命令，性能检查需要配置基准镜像及静态程序工具链。

```sh
python3 ../../benchmark/minios/thread-life.py --program policy --repeat 20
python3 ../../benchmark/minios/thread-life.py --repeat 5
python3 ../../benchmark/minios/posix-conformance.py
make performance-check PERF_CPUS="1 4 8"
```

[策略测试](thread-policy.cc)在 8 MiB 下检查显式创建、继承、原策略返回值、阻塞线程的参数修改和错误回滚。单核验证两个同级线程都能推进，低优先级线程不能抢先完成。前台多核还检查高优先级线程忙等期间，其他核上的普通线程仍能完成系统调用。主核为可并行执行的请求保留服务机会。前台调度按优先级扫描，标称时间片 1 ms，AArch64 为 10 ms。尚未验证硬实时延迟或所有策略。范围见[兼容记录](../../components/minios/POSIX-GAPS.md#线程调度策略)。

修正前 ARMv7、x86 和 MIPS 四核均超时。修正后 MIPS 两种字节序的单核用例各有一次返回 62。计时器可能在同级线程刚被选中时再次抢占。去掉一次让出就必须完成指定操作的假设，保留同级推进和优先级检查。整机回归首次 ARMv7 双核迁移超时，七个前台目标复测通过，原因未确定。AArch64 单核和四核 POSIX 子集通过。

[共用静态程序](kernel-bench.c)每轮执行 32 次策略往返，每次将自身切换到 SCHED_RR 优先级 1 并回读，再恢复 SCHED_OTHER 优先级 0 并回读。单核、四核、八核分别为 1.50×、1.41×、1.64×。八核基准首次超时，单独复测使用相同 SHA256 的镜像与程序。该对照限于 AArch64。

<details><summary>修正前失败记录、调度专项及整套复测的逐次耗时（纳秒）</summary>

```text
armv7 SMP=4 policy FAIL ns []
armv7 SMP=4 policy errors [(0, b'user: status 124', 66857417)]
x86 SMP=4 policy FAIL ns []
x86 SMP=4 policy errors [(0, b'user: status 124', 68267917)]
mips SMP=4 policy FAIL ns []
mips SMP=4 policy errors [(0, b'user: status 124', 77717583)]
mips SMP=1 policy errors [(0, b'user: status 62', 14941292)]
mipsel SMP=1 policy errors [(0, b'user: status 62', 14855667)]
armv6 SMP=1 policy PASS ns [4142000, 2277708, 2084000, 1971500, 1922292, 1982375, 1902208, 2094125, 1932167, 1909625, 1953875, 1983416, 1929958, 2005500, 1949500, 1935333, 1954042, 1922708, 1905125, 1924167]
armv7 SMP=1 policy PASS ns [3748500, 2750083, 2532541, 2463833, 2545917, 2459917, 2389875, 2405541, 2406750, 2436417, 2428833, 2444417, 2399416, 2406750, 2369792, 2428042, 2375500, 2441750, 2385875, 2413500]
armv7 SMP=4 policy PASS ns [5797916, 4566917, 4353500, 4218583, 4165458, 4278125, 4190583, 4188042, 4343333, 4265084, 4193375, 4216625, 4210166, 4258125, 4237875, 4185042, 4218292, 4207125, 4235875, 4206375]
armv7 SMP=8 policy PASS ns [6784416, 5975583, 5798500, 5787375, 5721375, 5929666, 5734083, 5720416, 5736750, 5704166, 5708334, 5768333, 5698750, 5652625, 5694625, 5709125, 5710959, 5757583, 5673417, 5729625]
armv7-thumb SMP=1 policy PASS ns [3916625, 2883708, 2718416, 2536250, 2622500, 2515625, 2497417, 2544625, 2481791, 2490500, 2489041, 2456917, 2515541, 2573916, 2462417, 2555916, 2528750, 2493292, 2528291, 2486000]
armv7-thumb SMP=4 policy PASS ns [5869958, 4576750, 4436084, 4372583, 4383875, 4275000, 4316334, 4356666, 4341250, 4301500, 4393834, 4452542, 4362959, 4365167, 4354375, 4322541, 4302958, 4313000, 4316500, 4298000]
armv7-thumb SMP=8 policy PASS ns [6656750, 6161500, 5864875, 6006333, 6038750, 5821792, 5837750, 5838709, 5796125, 5885917, 5800916, 5766083, 5811125, 5860167, 5760166, 5833792, 5821916, 5816208, 5900250, 5783459]
arm64 SMP=1 policy PASS ns [5797125, 3077958, 3059875, 2958250, 2935416, 2879167, 3132416, 2897292, 2985542, 2973625, 2993083, 2974375, 2957417, 2945459, 2932875, 2931291, 3034542, 2909833, 2898625, 3060208]
arm64 SMP=4 policy PASS ns [7516709, 5436500, 5119708, 5109750, 5162459, 5048750, 5134083, 5059750, 5078958, 5022208, 5119209, 5097334, 5086041, 5091958, 5094875, 5073625, 5085875, 5040584, 5070375, 5025625]
arm64 SMP=8 policy PASS ns [8870041, 7827042, 7830166, 7878375, 7815125, 7688667, 7687917, 7650291, 7795917, 7740292, 7733291, 7616791, 7797333, 7635334, 7780000, 7518291, 7545084, 7565000, 7522792, 7659875]
x86 SMP=1 policy PASS ns [5059667, 3177500, 3281000, 3101750, 3149750, 3062958, 3032666, 3252666, 3099166, 3048792, 3023750, 3031916, 3084250, 3025209, 3007959, 2961375, 2979250, 2994625, 3076791, 3025959]
x86 SMP=4 policy PASS ns [6645417, 4893958, 4831000, 4808708, 4829500, 4819834, 4859833, 4833000, 4813917, 4813583, 4815834, 4785625, 4775958, 4822292, 4828667, 4819792, 4820958, 4943042, 4952167, 4834125]
x86 SMP=8 policy PASS ns [7049500, 6420333, 6460083, 6419500, 6376708, 6392209, 6328291, 6426709, 6359375, 6372958, 6409166, 6360542, 6438750, 6454916, 6400041, 6432959, 6353208, 6330833, 6343375, 6333541]
x64 SMP=1 policy PASS ns [4367750, 2390708, 2344209, 2333334, 2267333, 2220250, 2212500, 2296958, 2160625, 2237375, 2183250, 2232167, 2146875, 2202125, 2209708, 2189000, 2195416, 2230125, 2191000, 2160167]
x64 SMP=4 policy PASS ns [6349833, 4253750, 4110959, 4061833, 4128083, 4107250, 4076834, 4081291, 4116750, 4051708, 4046750, 3931667, 4107500, 4073583, 4085209, 4093042, 4146291, 4093583, 4092083, 4118167]
x64 SMP=8 policy PASS ns [6622250, 5996959, 5822333, 5817750, 6330958, 5781584, 5711709, 5662541, 5763541, 5794167, 5681167, 5726208, 5619375, 5659084, 5703291, 5639542, 5660500, 5684125, 5652959, 5625042]
mips SMP=1 policy PASS ns [14835958, 2965250, 2944667, 2812417, 2856375, 2744583, 2750292, 2778208, 2750875, 2777083, 2794916, 2818167, 2760750, 2762708, 2805750, 2775167, 2787834, 2747208, 2736000, 2777125]
mips SMP=4 policy PASS ns [17732083, 5754583, 6804750, 6953583, 5799625, 6966333, 6977459, 6931250, 6808416, 6928583, 5818750, 5509458, 5732625, 5721042, 5740791, 6914167, 5913709, 5743708, 6910375, 6859167]
mips SMP=8 policy PASS ns [8781792, 9455709, 10504625, 10500000, 10406958, 10827583, 10639250, 10719042, 10741542, 10662542, 10644875, 10685416, 10642292, 10373084, 10700625, 10432292, 10660417, 10388500, 10389000, 10292500]
mipsel SMP=1 policy PASS ns [14791375, 2913083, 2779250, 2697292, 2817375, 2703167, 2810833, 2763208, 2855792, 2781125, 2776792, 2778167, 2753958, 2778750, 2775333, 2752542, 2855625, 2696958, 2698625, 2690167]
mipsel SMP=4 policy PASS ns [16530667, 5510208, 6960875, 6896292, 6949208, 7004875, 6895250, 5418250, 6879709, 5743459, 6831125, 6708333, 6854541, 6767667, 6786708, 5717042, 6908084, 6963000, 5654959, 5718917]
mipsel SMP=8 policy PASS ns [8874375, 9400750, 10293875, 10562500, 10637209, 10388417, 10400625, 10440916, 10600125, 9255083, 10742542, 10622708, 10576958, 10525084, 10615500, 10444209, 10494083, 10694625, 10554000, 10573458]
armv6 SMP=1 lifecycle PASS ns [7001333, 3980084, 4333000, 4885542, 4301833]
armv6 SMP=1 sync PASS ns [6694917, 2773375, 2421625, 5575541, 5576917]
armv6 SMP=1 keys PASS ns [6716792, 5158042, 4700417, 2960958, 2260500]
armv6 SMP=1 sem PASS ns [3645709, 2540375, 4169958, 2296791, 1995875]
armv6 SMP=1 clock PASS ns [28624291, 24927208, 25030292, 24988583, 25276209]
armv6 SMP=1 fork PASS ns [10925417, 4149125, 4187208, 3955125, 3775500]
armv6 SMP=1 cancel PASS ns [16687625, 11770500, 11327834, 11747208, 11287458]
armv6 SMP=1 policy PASS ns [8558292, 5113333, 4473291, 4635958, 4624750]
armv7 SMP=1 lifecycle PASS ns [14933584, 7841583, 9369917, 9483958, 8449792]
armv7 SMP=1 sync PASS ns [7804209, 7105083, 6608666, 6709875, 6719250]
armv7 SMP=1 keys PASS ns [3687083, 2814000, 2536459, 2463583, 2573083]
armv7 SMP=1 sem PASS ns [3491708, 2651666, 2429167, 2280000, 2384375]
armv7 SMP=1 clock PASS ns [22548917, 22343792, 22284542, 21691375, 21609958]
armv7 SMP=1 fork PASS ns [3672750, 2131458, 1840750, 1879792, 1820834]
armv7 SMP=1 cancel PASS ns [9181000, 8691625, 8453250, 8532167, 8422125]
armv7 SMP=1 policy PASS ns [3794750, 2667792, 2501625, 2544375, 2553875]
armv7 SMP=4 lifecycle PASS ns [9803542, 8454458, 8384791, 7846333, 8298500]
armv7 SMP=4 sync PASS ns [5265500, 5573042, 5167542, 5214292, 5227042]
armv7 SMP=4 keys PASS ns [5039458, 4045584, 3724250, 3610292, 3712458]
armv7 SMP=4 sem PASS ns [5550500, 4555000, 4347291, 4392750, 4225250]
armv7 SMP=4 clock PASS ns [23419375, 23125041, 23149791, 23020625, 23108750]
armv7 SMP=4 fork PASS ns [4366625, 2824333, 2609209, 2528708, 2518542]
armv7 SMP=4 cancel PASS ns [10186833, 10345417, 10221958, 10040917, 10170833]
armv7 SMP=4 policy PASS ns [6008834, 4588166, 4453625, 4295500, 4504750]
armv7 SMP=8 lifecycle PASS ns [12339667, 11888250, 12145458, 11581667, 12129417]
armv7 SMP=8 sync PASS ns [6336125, 7678708, 7574708, 7644708, 7581291]
armv7 SMP=8 keys PASS ns [5786250, 5343292, 5213000, 5050500, 5323584]
armv7 SMP=8 sem PASS ns [7477042, 7196833, 6560125, 7084042, 6423541]
armv7 SMP=8 clock PASS ns [25418375, 26425875, 26179250, 27505708, 27667250]
armv7 SMP=8 fork PASS ns [5272458, 3612667, 3388375, 3408209, 3244416]
armv7 SMP=8 cancel PASS ns [12582334, 12440417, 11987208, 12124916, 12051584]
armv7 SMP=8 policy PASS ns [6642459, 7693458, 5991500, 5784417, 6201416]
armv7-thumb SMP=1 lifecycle PASS ns [6997375, 4348750, 4098875, 4090750, 4031042]
armv7-thumb SMP=1 sync PASS ns [3792083, 3320333, 2936334, 2908417, 2831584]
armv7-thumb SMP=1 keys PASS ns [4125291, 2772958, 2396583, 2541209, 2635792]
armv7-thumb SMP=1 sem PASS ns [7508917, 5729667, 5124834, 4901208, 5110917]
armv7-thumb SMP=1 clock PASS ns [27656875, 26492542, 26062542, 26361625, 25840917]
armv7-thumb SMP=1 fork PASS ns [7463792, 4456541, 3810625, 3516166, 3627667]
armv7-thumb SMP=1 cancel PASS ns [16129000, 12901083, 11684458, 11682542, 12241750]
armv7-thumb SMP=1 policy PASS ns [7382209, 6157250, 5898666, 6048667, 5859708]
armv7-thumb SMP=4 lifecycle PASS ns [22537625, 15954750, 17005792, 41799667, 59240000]
armv7-thumb SMP=4 sync PASS ns [5348459, 5608792, 5392875, 7011417, 5224292]
armv7-thumb SMP=4 keys PASS ns [5527125, 3960000, 3727250, 3834584, 3935292]
armv7-thumb SMP=4 sem PASS ns [6644541, 4860625, 4844458, 4817500, 4664250]
armv7-thumb SMP=4 clock PASS ns [23185750, 22421250, 22794708, 22678167, 22655666]
armv7-thumb SMP=4 fork PASS ns [4286625, 2426708, 2255917, 2164542, 2618917]
armv7-thumb SMP=4 cancel PASS ns [10172583, 10089417, 9798416, 9927417, 9725417]
armv7-thumb SMP=4 policy PASS ns [5923750, 4622250, 4450334, 4339334, 4376500]
armv7-thumb SMP=8 lifecycle PASS ns [13615667, 11959958, 11565875, 12057375, 12533458]
armv7-thumb SMP=8 sync PASS ns [7133125, 8782500, 8315584, 7944416, 8113958]
armv7-thumb SMP=8 keys PASS ns [5960875, 5845667, 5432125, 5601334, 5429375]
armv7-thumb SMP=8 sem PASS ns [8304250, 8079958, 6956791, 7194833, 6516625]
armv7-thumb SMP=8 clock PASS ns [25374000, 25429834, 24792459, 24958583, 25005167]
armv7-thumb SMP=8 fork PASS ns [4871292, 3340916, 3483792, 3197792, 3003959]
armv7-thumb SMP=8 cancel PASS ns [12855375, 12893333, 12286167, 12471042, 12666250]
armv7-thumb SMP=8 policy PASS ns [6630083, 7637750, 6112542, 6038666, 6150291]
arm64 SMP=1 lifecycle PASS ns [11295750, 7058375, 6767750, 6727375, 7165834]
arm64 SMP=1 sync PASS ns [5795209, 3347917, 3255958, 3630583, 3208083]
arm64 SMP=1 keys PASS ns [6543584, 3797250, 4028666, 3781042, 3813875]
arm64 SMP=1 sem PASS ns [5561375, 3030667, 3170875, 3034167, 3118333]
arm64 SMP=1 clock PASS ns [24268833, 21080167, 21419334, 21397792, 21563125]
arm64 SMP=1 fork PASS ns [6763750, 3330125, 3241750, 3139708, 3135708]
arm64 SMP=1 cancel PASS ns [34218584, 29865584, 31643541, 31627417, 31491667]
arm64 SMP=1 policy PASS ns [5774250, 3048084, 3101334, 3213459, 3015583]
arm64 SMP=4 lifecycle PASS ns [23121792, 19220625, 18555042, 18946584, 19435958]
arm64 SMP=4 sync PASS ns [8972792, 6614917, 6634667, 6667458, 6438292]
arm64 SMP=4 keys PASS ns [9376334, 6941584, 7048875, 6741333, 7055208]
arm64 SMP=4 sem PASS ns [8491584, 6707125, 6347583, 6475333, 6551125]
arm64 SMP=4 clock PASS ns [26031459, 23855625, 23955750, 23880542, 23972584]
arm64 SMP=4 fork PASS ns [8703542, 5371833, 5145125, 4874375, 5377041]
arm64 SMP=4 cancel PASS ns [12523583, 10297875, 10486167, 10174958, 10346834]
arm64 SMP=4 policy PASS ns [7811750, 5725250, 5445292, 6234875, 6367084]
arm64 SMP=8 lifecycle PASS ns [28375583, 24593000, 26655500, 24634709, 24176625]
arm64 SMP=8 sync PASS ns [10283791, 9858916, 9408000, 9680375, 9364709]
arm64 SMP=8 keys PASS ns [10611083, 9708250, 9801166, 9636667, 9700833]
arm64 SMP=8 sem PASS ns [10189167, 9293375, 9555167, 8949916, 9137042]
arm64 SMP=8 clock PASS ns [27469917, 26554583, 27042542, 27050041, 26871625]
arm64 SMP=8 fork PASS ns [10349208, 7473875, 7462416, 7282917, 7098750]
arm64 SMP=8 cancel PASS ns [14577417, 13596542, 13513625, 13824500, 13648542]
arm64 SMP=8 policy PASS ns [9001208, 7983458, 7958750, 7806542, 8232250]
x86 SMP=1 lifecycle PASS ns [8382833, 5008417, 4959083, 5000209, 4953792]
x86 SMP=1 sync PASS ns [4902958, 3720833, 3488167, 3558459, 3551708]
x86 SMP=1 keys PASS ns [4510084, 2909708, 3040042, 2882541, 2924083]
x86 SMP=1 sem PASS ns [4189208, 2750792, 2644750, 2635458, 2605208]
x86 SMP=1 clock PASS ns [23528542, 21794750, 21802000, 21708334, 21604500]
x86 SMP=1 fork PASS ns [4647833, 1967125, 2003417, 1974333, 1936667]
x86 SMP=1 cancel PASS ns [9975708, 8457375, 8297125, 8334459, 8468000]
x86 SMP=1 policy PASS ns [4851958, 3145250, 3037167, 3068417, 3048209]
x86 SMP=4 lifecycle PASS ns [10058667, 9921834, 8496875, 7535791, 7443791]
x86 SMP=4 sync PASS ns [5593583, 5154542, 5138959, 5097000, 5067125]
x86 SMP=4 keys PASS ns [6042667, 4178834, 4288334, 4569500, 4289750]
x86 SMP=4 sem PASS ns [7428667, 7080208, 4540000, 5578459, 6646375]
x86 SMP=4 clock PASS ns [24716667, 23481875, 23403208, 24624583, 25506083]
x86 SMP=4 fork PASS ns [5263334, 2720292, 2579208, 2534333, 2645917]
x86 SMP=4 cancel PASS ns [11729958, 10390667, 10978792, 10179458, 10910958]
x86 SMP=4 policy PASS ns [6754291, 4971208, 4919875, 4920375, 4884084]
x86 SMP=8 lifecycle PASS ns [10916708, 9689042, 9763625, 10082167, 9582250]
x86 SMP=8 sync PASS ns [6039250, 7236958, 7038917, 6961209, 6900375]
x86 SMP=8 keys PASS ns [8762166, 8244042, 10623875, 8541750, 11787167]
x86 SMP=8 sem PASS ns [9476916, 7350500, 7795666, 7649916, 8054459]
x86 SMP=8 clock PASS ns [30400125, 27922708, 30003459, 27547167, 28801292]
x86 SMP=8 fork PASS ns [7891792, 3736750, 3888667, 3584625, 3748625]
x86 SMP=8 cancel PASS ns [15940667, 15460208, 17191792, 14722500, 17452000]
x86 SMP=8 policy PASS ns [8978333, 9572542, 11631959, 9331042, 6888583]
x64 SMP=1 lifecycle PASS ns [7392041, 3881959, 4440958, 4529292, 3860875]
x64 SMP=1 sync PASS ns [4225125, 2727291, 2644458, 2554667, 2655375]
x64 SMP=1 keys PASS ns [4321833, 2505542, 2390834, 2369458, 2311500]
x64 SMP=1 sem PASS ns [3757625, 2168000, 2037458, 1986709, 1958458]
x64 SMP=1 clock PASS ns [23053209, 20865375, 20628542, 20796500, 20780167]
x64 SMP=1 fork PASS ns [4390083, 1572375, 1421042, 1396833, 1441542]
x64 SMP=1 cancel PASS ns [9619250, 7689208, 7516500, 7537125, 7583250]
x64 SMP=1 policy PASS ns [4509333, 2536834, 2227417, 2251333, 2383083]
x64 SMP=4 lifecycle PASS ns [9371000, 6631416, 6025167, 5852291, 6318333]
x64 SMP=4 sync PASS ns [5337416, 4435666, 4333542, 4368792, 4182333]
x64 SMP=4 keys PASS ns [5329875, 3963250, 3815084, 3749708, 3886291]
x64 SMP=4 sem PASS ns [5161542, 3651250, 3378833, 3914167, 3562625]
x64 SMP=4 clock PASS ns [24057583, 22540000, 22303000, 22492959, 22261500]
x64 SMP=4 fork PASS ns [4965834, 2244667, 2065834, 2112125, 2213583]
x64 SMP=4 cancel PASS ns [10375458, 9248375, 9085917, 8970750, 8998000]
x64 SMP=4 policy PASS ns [6351542, 4423834, 4178833, 4179959, 4128209]
x64 SMP=8 lifecycle PASS ns [9527792, 8551959, 8295625, 8356125, 8106292]
x64 SMP=8 sync PASS ns [5519834, 6083792, 6079458, 5993459, 6002375]
x64 SMP=8 keys PASS ns [5465958, 5320208, 5151334, 4949041, 5099833]
x64 SMP=8 sem PASS ns [5803667, 5168333, 5423792, 5090291, 5794208]
x64 SMP=8 clock PASS ns [24246708, 24152958, 23953042, 24281459, 24605375]
x64 SMP=8 fork PASS ns [5194250, 3101792, 2960667, 3095875, 2978042]
x64 SMP=8 cancel PASS ns [10785083, 10937375, 10714542, 10699750, 10738667]
x64 SMP=8 policy PASS ns [6788291, 5981875, 5790417, 5882916, 5784250]
mips SMP=1 lifecycle PASS ns [26030042, 10185291, 10977667, 11527958, 7858417]
mips SMP=1 sync PASS ns [19902041, 6246500, 6160084, 7742042, 7005125]
mips SMP=1 keys PASS ns [21349959, 16947333, 19242750, 9459042, 11977875]
mips SMP=1 sem PASS ns [14915416, 3932333, 4891500, 6064458, 5120542]
mips SMP=1 clock PASS ns [38938875, 26631750, 26701959, 34722708, 38623791]
mips SMP=1 fork PASS ns [15776333, 2643541, 4057083, 3839958, 3703625]
mips SMP=1 cancel PASS ns [19802417, 8486042, 7727250, 8046500, 8049084]
mips SMP=1 policy PASS ns [14751083, 2963125, 6307250, 5041166, 2887875]
mips SMP=4 lifecycle PASS ns [20472417, 7465625, 7422208, 7433167, 7392042]
mips SMP=4 sync PASS ns [16865625, 4743708, 4888084, 4972750, 4992667]
mips SMP=4 keys PASS ns [15504875, 3799666, 3749416, 3756292, 3659000]
mips SMP=4 sem PASS ns [14882500, 3616625, 4003125, 4105667, 3827417]
mips SMP=4 clock PASS ns [34998042, 23419541, 23587958, 23581041, 23232708]
mips SMP=4 fork PASS ns [15608250, 4356625, 2470541, 3156541, 2521208]
mips SMP=4 cancel PASS ns [22922333, 10567208, 10515667, 11806500, 10530500]
mips SMP=4 policy PASS ns [17673208, 5597667, 6695000, 7002666, 6878542]
mips SMP=8 lifecycle PASS ns [19737416, 17464791, 11256750, 9267291, 9238333]
mips SMP=8 sync PASS ns [44153375, 44037333, 44077584, 43702000, 42844750]
mips SMP=8 keys PASS ns [13025042, 6860250, 9772167, 9736791, 9789583]
mips SMP=8 sem PASS ns [67931042, 69222167, 62311917, 39031459, 72223041]
mips SMP=8 clock PASS ns [26574958, 24064542, 23867208, 24098167, 23913125]
mips SMP=8 fork PASS ns [5831167, 4470042, 3151958, 2459209, 4866417]
mips SMP=8 cancel PASS ns [14256417, 11888792, 12105416, 12220708, 12065625]
mips SMP=8 policy PASS ns [8806542, 9487208, 10680417, 10797250, 10496916]
mipsel SMP=1 lifecycle PASS ns [17049584, 4007500, 4101833, 4151750, 4043708]
mipsel SMP=1 sync PASS ns [14491333, 3141792, 3091667, 3005041, 3086792]
mipsel SMP=1 keys PASS ns [14239917, 2553667, 2670834, 2443375, 2516667]
mipsel SMP=1 sem PASS ns [14164333, 2345250, 2120833, 2301958, 2172250]
mipsel SMP=1 clock PASS ns [33087042, 21552542, 21744875, 21976875, 21760042]
mipsel SMP=1 fork PASS ns [14303458, 1766292, 1694000, 1786084, 1696292]
mipsel SMP=1 cancel PASS ns [19936625, 8415000, 7961292, 8106375, 7956000]
mipsel SMP=1 policy PASS ns [14670125, 2922042, 2806833, 2799417, 2701084]
mipsel SMP=4 lifecycle PASS ns [20516583, 8102250, 7862917, 9322375, 8880666]
mipsel SMP=4 sync PASS ns [17122042, 6244125, 5598583, 6723500, 6576542]
mipsel SMP=4 keys PASS ns [15412625, 3752292, 3823833, 3974625, 3645458]
mipsel SMP=4 sem PASS ns [14944166, 3455541, 3817333, 3435083, 3744083]
mipsel SMP=4 clock PASS ns [34563125, 23380166, 23190167, 23411167, 23402917]
mipsel SMP=4 fork PASS ns [15582084, 3149333, 1941167, 3240666, 1778833]
mipsel SMP=4 cancel PASS ns [22860584, 10643000, 10514000, 10546000, 11716459]
mipsel SMP=4 policy PASS ns [16901541, 5743334, 5796458, 6943958, 6977417]
mipsel SMP=8 lifecycle PASS ns [17775917, 9636166, 30008000, 12204542, 10003833]
mipsel SMP=8 sync PASS ns [44079167, 41100667, 41351959, 44975708, 42432250]
mipsel SMP=8 keys PASS ns [11032166, 6846625, 9745250, 8145125, 9141292]
mipsel SMP=8 sem PASS ns [42482833, 65331917, 67348250, 30121333, 65704333]
mipsel SMP=8 clock PASS ns [26082083, 24403209, 22951083, 22783458, 24079625]
mipsel SMP=8 fork PASS ns [8485167, 3377583, 4378208, 4970042, 4623208]
mipsel SMP=8 cancel PASS ns [13669916, 12267500, 12224125, 10871667, 12337083]
mipsel SMP=8 policy PASS ns [14162417, 10478292, 10018958, 11067750, 9657166]

```

</details>

## 线程取消与清理

从仓库根目录运行以下命令。第一条为专项，第二条包含七个程序，第三条额外验证 AArch64 阻塞管道等路径。八个架构分别编译 [C17 声明检查](thread-headers.h)，在 8 MiB QEMU 启动 [C++20 原生程序](thread-cancel.cc)。ARMv6 单核，其他目标各单、四、八核。43 表示完成。下表单位 ns，包含串口和加载时间。

```sh
python3 benchmark/minios/thread-life.py --program cancel
python3 benchmark/minios/thread-life.py
python3 benchmark/minios/smoke.py --timeout 15
```

每次分别检查禁用与恢复、异步取消运行中的线程、信号量等待、条件等待、休眠、空描述符轮询、线程连接、定时信号量、保留可用令牌、普通互斥锁等待、一次初始化重试、启用时交付异步请求。每个路径检查两个清理回调和一次键析构的顺序。最后向即将退出或已退出的未回收线程请求取消，检查原结果。该测试无法保证每次请求都在阻塞后抵达，也不能覆盖所有异步打断位置。

| 目标 | 核数 | 五次用时 | 中位数 |
|---|---:|---|---:|
| armv6 | 1 | [14111333, 8635417, 10429416, 10324459, 8995334] | 10324459 |
| armv7 | 1 | [9621708, 9176458, 8967917, 8823833, 9198250] | 9176458 |
| armv7 | 4 | [12482292, 12062792, 11843542, 12714042, 11034750] | 12062792 |
| armv7 | 8 | [13574500, 13075500, 13549583, 13495500, 12951750] | 13495500 |
| armv7-thumb | 1 | [10295667, 8580042, 8510708, 8025958, 7999833] | 8510708 |
| armv7-thumb | 4 | [20198792, 13275500, 14879917, 14132792, 14615959] | 14615959 |
| armv7-thumb | 8 | [19827417, 19312833, 19072792, 16595709, 20813125] | 19312833 |
| arm64 | 1 | [35802750, 30323167, 33751292, 33220792, 29388334] | 33220792 |
| arm64 | 4 | [16146958, 12436417, 12050875, 12648875, 12347791] | 12436417 |
| arm64 | 8 | [20994250, 17947250, 19252750, 19834125, 17304958] | 19252750 |
| x86 | 1 | [10346083, 8704625, 8567958, 8092791, 8563125] | 8567958 |
| x86 | 4 | [12912125, 11271334, 11733125, 10862375, 11920208] | 11733125 |
| x86 | 8 | [11148250, 12058375, 11832417, 11735833, 12115333] | 11832417 |
| x64 | 1 | [9672458, 7946917, 7703042, 7677000, 7684041] | 7703042 |
| x64 | 4 | [10314833, 9867375, 10150500, 9413042, 9244958] | 9867375 |
| x64 | 8 | [10285000, 10962167, 10829417, 10788583, 10956708] | 10829417 |
| mips | 1 | [20039084, 8426125, 8006083, 8151083, 8228583] | 8228583 |
| mips | 4 | [27909750, 12202333, 12220000, 12008292, 11675458] | 12202333 |
| mips | 8 | [20609875, 17142375, 16472209, 15403541, 14996583] | 16472209 |
| mipsel | 1 | [20854916, 8455042, 8639083, 9326417, 8739625] | 8739625 |
| mipsel | 4 | [24909625, 12486458, 12132167, 12008833, 12824417] | 12486458 |
| mipsel | 8 | [16112125, 16598083, 18018542, 13176875, 12779833] | 16112125 |

[共用静态负载](resource-cycle.cc) cancel-cleanup 每批八次，创建线程，在该线程内注册清理函数，请求延迟自取消，在显式取消点退出，再由创建者检查 PTHREAD_CANCELED 和恰好一次清理。单核、四核、八核分别为 0.65、0.81、0.67 倍。相同静态 ELF 的取消入口来自所链接的运行库，衡量的是完整流程，不能单独说明内核原生线程取消路径、阻塞唤醒或异步交付的性能。部分采样与构建和其他模拟器任务重叠，宿主机竞争可能影响结果。

<details>
<summary>七个程序 770 次复测，单位 ns</summary>

```text
armv6 SMP=1 lifecycle PASS ns [50422292, 9069750, 8436208, 6238625, 9040000]
armv6 SMP=1 sync PASS ns [8426334, 5945834, 5509291, 5144583, 5016375]
armv6 SMP=1 keys PASS ns [21051583, 4958750, 4190625, 4622542, 4517833]
armv6 SMP=1 sem PASS ns [27512375, 4568583, 3069375, 3324375, 2975000]
armv6 SMP=1 clock PASS ns [29688291, 24682250, 23209250, 25347250, 26879083]
armv6 SMP=1 fork PASS ns [7008041, 2246833, 2547334, 3790708, 3648375]
armv6 SMP=1 cancel PASS ns [12796625, 15595917, 12906625, 12733792, 11504334]
armv7 SMP=1 lifecycle PASS ns [7708958, 7172041, 6570834, 8974791, 8246125]
armv7 SMP=1 sync PASS ns [8403250, 7826625, 4387125, 6875416, 4790458]
armv7 SMP=1 keys PASS ns [6846209, 5079792, 3955333, 5963625, 5432959]
armv7 SMP=1 sem PASS ns [5030834, 2754584, 3091042, 2621792, 2534417]
armv7 SMP=1 clock PASS ns [23652625, 23312750, 23597792, 22906042, 23728750]
armv7 SMP=1 fork PASS ns [9109208, 8506875, 5297625, 8843167, 6266042]
armv7 SMP=1 cancel PASS ns [13705916, 15251500, 11591875, 13305625, 12568292]
armv7 SMP=4 lifecycle PASS ns [23197459, 15501709, 25997417, 14797333, 18478333]
armv7 SMP=4 sync PASS ns [8043375, 8708709, 7542125, 7185042, 7105833]
armv7 SMP=4 keys PASS ns [5584750, 4507000, 3967209, 4091875, 4743708]
armv7 SMP=4 sem PASS ns [6582167, 5762875, 5055458, 4941167, 5299833]
armv7 SMP=4 clock PASS ns [23208084, 23552833, 23976167, 25158167, 24776250]
armv7 SMP=4 fork PASS ns [8997709, 5300292, 3768250, 2869459, 2844667]
armv7 SMP=4 cancel PASS ns [15488125, 13059833, 12157417, 12599167, 15368125]
armv7 SMP=8 lifecycle PASS ns [29039709, 26241667, 21254834, 24697917, 24768625]
armv7 SMP=8 sync PASS ns [11440833, 10057000, 12297042, 14073209, 11374166]
armv7 SMP=8 keys PASS ns [8720083, 7334791, 7158834, 7017125, 6861792]
armv7 SMP=8 sem PASS ns [12286917, 9208000, 9819000, 10324458, 10698333]
armv7 SMP=8 clock PASS ns [29431291, 27513666, 26879000, 26417208, 26471417]
armv7 SMP=8 fork PASS ns [6100334, 4147417, 4457583, 3975375, 4454208]
armv7 SMP=8 cancel PASS ns [15372750, 14357208, 13923791, 15069333, 16846583]
armv7-thumb SMP=1 lifecycle PASS ns [7759167, 5364167, 4782292, 4295542, 4188875]
armv7-thumb SMP=1 sync PASS ns [3942417, 3354042, 2863583, 2940500, 2948042]
armv7-thumb SMP=1 keys PASS ns [4940583, 2911375, 2586417, 5131583, 2779792]
armv7-thumb SMP=1 sem PASS ns [5135917, 3573083, 3133750, 2512041, 3117084]
armv7-thumb SMP=1 clock PASS ns [22978625, 22385500, 21627458, 22017666, 20595334]
armv7-thumb SMP=1 fork PASS ns [3806667, 1818834, 1596666, 1655292, 1548125]
armv7-thumb SMP=1 cancel PASS ns [9720791, 8780500, 8041625, 9067375, 8327958]
armv7-thumb SMP=4 lifecycle PASS ns [16959458, 13039459, 9213250, 9248500, 8627792]
armv7-thumb SMP=4 sync PASS ns [6080167, 6136709, 5769750, 5793584, 6004667]
armv7-thumb SMP=4 keys PASS ns [6826375, 4764125, 4051500, 5617584, 4394000]
armv7-thumb SMP=4 sem PASS ns [11470208, 8824834, 8671875, 8064000, 8709916]
armv7-thumb SMP=4 clock PASS ns [30384416, 29529250, 31625083, 26510625, 29894208]
armv7-thumb SMP=4 fork PASS ns [24298000, 4337042, 8645750, 6042250, 6341708]
armv7-thumb SMP=4 cancel PASS ns [23977791, 15796708, 16043917, 15318083, 15268167]
armv7-thumb SMP=8 lifecycle PASS ns [34279084, 27964167, 25638500, 23521125, 26685375]
armv7-thumb SMP=8 sync PASS ns [8615459, 8872083, 8734167, 8452041, 9513750]
armv7-thumb SMP=8 keys PASS ns [13701000, 10461167, 15970125, 9359292, 8510875]
armv7-thumb SMP=8 sem PASS ns [11368000, 9165833, 14883000, 13968666, 15875417]
armv7-thumb SMP=8 clock PASS ns [25420625, 26346333, 25592750, 25333417, 24330625]
armv7-thumb SMP=8 fork PASS ns [5542792, 3505417, 3588875, 3650125, 3394334]
armv7-thumb SMP=8 cancel PASS ns [14249416, 13322833, 13858333, 13099125, 13876750]
arm64 SMP=1 lifecycle PASS ns [11685958, 8380875, 7375833, 7724250, 7013667]
arm64 SMP=1 sync PASS ns [7357166, 4005375, 3711583, 3709375, 3755208]
arm64 SMP=1 keys PASS ns [9026834, 4365709, 4177417, 4339583, 3910458]
arm64 SMP=1 sem PASS ns [5800292, 3739625, 3274750, 3140125, 3491375]
arm64 SMP=1 clock PASS ns [25580667, 21770458, 21850750, 22230542, 21389208]
arm64 SMP=1 fork PASS ns [15890084, 6614333, 5076291, 4194584, 7631959]
arm64 SMP=1 cancel PASS ns [45926292, 39729875, 36787208, 36656125, 33600750]
arm64 SMP=4 lifecycle PASS ns [48146375, 33582083, 30996042, 30413875, 24682792]
arm64 SMP=4 sync PASS ns [11675916, 8822667, 7080958, 8770875, 9759875]
arm64 SMP=4 keys PASS ns [14142375, 8324708, 8584500, 8649750, 9574750]
arm64 SMP=4 sem PASS ns [12040208, 9897791, 8719500, 9770250, 9266750]
arm64 SMP=4 clock PASS ns [26354500, 25030666, 27802125, 26193334, 29500375]
arm64 SMP=4 fork PASS ns [9811708, 5818792, 6203375, 6279041, 5868500]
arm64 SMP=4 cancel PASS ns [14334625, 11619417, 10081583, 13806333, 12372666]
arm64 SMP=8 lifecycle PASS ns [99714875, 48890125, 44778834, 107345333, 52916458]
arm64 SMP=8 sync PASS ns [14019834, 13086250, 12553709, 12766833, 11898500]
arm64 SMP=8 keys PASS ns [15492916, 12838875, 12133333, 12290917, 11760958]
arm64 SMP=8 sem PASS ns [16187000, 11062625, 12726042, 12988458, 10953667]
arm64 SMP=8 clock PASS ns [29873041, 29566959, 29138125, 29103583, 28521333]
arm64 SMP=8 fork PASS ns [15796125, 10268708, 10839958, 8900792, 8689583]
arm64 SMP=8 cancel PASS ns [22123000, 19716000, 34219084, 17564459, 19966625]
x86 SMP=1 lifecycle PASS ns [9691042, 5361417, 5386417, 6306333, 6411750]
x86 SMP=1 sync PASS ns [9650750, 7075917, 4248625, 7492916, 7168166]
x86 SMP=1 keys PASS ns [23459083, 16634833, 4436125, 9796916, 3323292]
x86 SMP=1 sem PASS ns [5047166, 4796500, 3339375, 4370416, 7411209]
x86 SMP=1 clock PASS ns [26457375, 24274042, 23242250, 24174208, 23659750]
x86 SMP=1 fork PASS ns [6829458, 3041417, 2375833, 2816375, 2431166]
x86 SMP=1 cancel PASS ns [15128541, 12988292, 11506667, 10180417, 11552708]
x86 SMP=4 lifecycle PASS ns [53092333, 35305292, 14268042, 23901625, 16517375]
x86 SMP=4 sync PASS ns [13070541, 10509625, 10522667, 10972583, 10562875]
x86 SMP=4 keys PASS ns [12389167, 11387208, 9308167, 12657167, 12556000]
x86 SMP=4 sem PASS ns [12144125, 9161416, 7147958, 8277500, 7861042]
x86 SMP=4 clock PASS ns [30476625, 27145166, 29858875, 29425250, 30781083]
x86 SMP=4 fork PASS ns [13809500, 6127792, 7494542, 7649875, 7203125]
x86 SMP=4 cancel PASS ns [22132167, 17737375, 16427792, 22650708, 68454125]
x86 SMP=8 lifecycle PASS ns [34273833, 16143500, 60701625, 18860250, 18987375]
x86 SMP=8 sync PASS ns [17966208, 17370750, 17328750, 16763709, 99640459]
x86 SMP=8 keys PASS ns [13107750, 15337667, 8364084, 12744750, 25534583]
x86 SMP=8 sem PASS ns [12340041, 107623834, 26249875, 8606583, 8335125]
x86 SMP=8 clock PASS ns [31426375, 28995542, 29350625, 28739416, 31006958]
x86 SMP=8 fork PASS ns [8402375, 4480417, 4362042, 4903500, 4712708]
x86 SMP=8 cancel PASS ns [12522334, 13847959, 13866458, 14750459, 14144625]
x64 SMP=1 lifecycle PASS ns [11673000, 6097833, 5628709, 5391833, 4825958]
x64 SMP=1 sync PASS ns [5237833, 2941791, 3128667, 3355416, 2992084]
x64 SMP=1 keys PASS ns [5147000, 2734125, 2498500, 2457833, 2349166]
x64 SMP=1 sem PASS ns [9421083, 4829250, 4674209, 4348875, 4620542]
x64 SMP=1 clock PASS ns [32760333, 27851167, 25928541, 26372208, 26905166]
x64 SMP=1 fork PASS ns [8352666, 3597375, 3373584, 3315917, 3686125]
x64 SMP=1 cancel PASS ns [16568750, 10163417, 8826708, 9500625, 9144375]
x64 SMP=4 lifecycle PASS ns [13163292, 8887584, 8495708, 9591333, 9137250]
x64 SMP=4 sync PASS ns [6592958, 6329000, 35676750, 8323917, 5807083]
x64 SMP=4 keys PASS ns [8980166, 6572583, 5700584, 5123333, 5054625]
x64 SMP=4 sem PASS ns [10936500, 5923584, 5492667, 4936709, 5308584]
x64 SMP=4 clock PASS ns [38083125, 25856583, 24287375, 23210917, 23731083]
x64 SMP=4 fork PASS ns [5994083, 2878458, 2505500, 2467500, 2788375]
x64 SMP=4 cancel PASS ns [11307584, 10405083, 8746542, 10162417, 9792084]
x64 SMP=8 lifecycle PASS ns [21582500, 25477000, 18129500, 18126792, 46026042]
x64 SMP=8 sync PASS ns [5604583, 6251709, 6013042, 6034250, 6295292]
x64 SMP=8 keys PASS ns [12023583, 31043958, 12018417, 12821958, 20120583]
x64 SMP=8 sem PASS ns [6793333, 5503292, 5635834, 5583542, 5552917]
x64 SMP=8 clock PASS ns [25454959, 24843833, 25115792, 25405792, 26599083]
x64 SMP=8 fork PASS ns [5292791, 3267541, 3063417, 3029750, 3059917]
x64 SMP=8 cancel PASS ns [10835459, 11560375, 11246500, 13049084, 11110375]
mips SMP=1 lifecycle PASS ns [18159458, 4268209, 4510708, 4513625, 4484042]
mips SMP=1 sync PASS ns [15143583, 3424208, 3367334, 3203833, 3375000]
mips SMP=1 keys PASS ns [14430708, 2620750, 2558500, 2448709, 2475959]
mips SMP=1 sem PASS ns [14879917, 2381625, 2398000, 2176083, 2425000]
mips SMP=1 clock PASS ns [36398875, 24210083, 28662917, 33053875, 26824459]
mips SMP=1 fork PASS ns [14913500, 1934000, 2006625, 2164209, 2024083]
mips SMP=1 cancel PASS ns [25854875, 10616875, 9391583, 9455875, 9652333]
mips SMP=4 lifecycle PASS ns [22897208, 9686833, 9834750, 8562041, 9016292]
mips SMP=4 sync PASS ns [16427208, 5456375, 6517792, 6562625, 7283625]
mips SMP=4 keys PASS ns [16693583, 5527125, 4294708, 4844083, 4555708]
mips SMP=4 sem PASS ns [15809459, 5098250, 5252333, 3877958, 4319417]
mips SMP=4 clock PASS ns [37535291, 23604708, 23813375, 23556333, 23718500]
mips SMP=4 fork PASS ns [17116000, 4427458, 4162417, 4135542, 3655834]
mips SMP=4 cancel PASS ns [28065000, 14366167, 14964458, 15098708, 15725291]
mips SMP=8 lifecycle PASS ns [26662416, 24979542, 29655625, 25580875, 27758125]
mips SMP=8 sync PASS ns [49783167, 48156083, 40452000, 50461500, 37424667]
mips SMP=8 keys PASS ns [14134791, 10883000, 11268375, 10065625, 13756042]
mips SMP=8 sem PASS ns [87781333, 83763375, 127008042, 124482375, 116835833]
mips SMP=8 clock PASS ns [34168375, 30499084, 30801000, 29389416, 30570167]
mips SMP=8 fork PASS ns [8230625, 5021125, 5482959, 3636417, 5811583]
mips SMP=8 cancel PASS ns [22898583, 15692667, 15737792, 14631375, 15705083]
mipsel SMP=1 lifecycle PASS ns [58159125, 8768125, 9240083, 8827458, 8864000]
mipsel SMP=1 sync PASS ns [15611833, 6678500, 6431667, 6934125, 6708208]
mipsel SMP=1 keys PASS ns [15049875, 4048833, 5830250, 5979291, 5805416]
mipsel SMP=1 sem PASS ns [16004125, 5277833, 5496875, 4873500, 4433458]
mipsel SMP=1 clock PASS ns [37079459, 28234333, 26764834, 26830916, 26268667]
mipsel SMP=1 fork PASS ns [18858083, 4153125, 3891958, 3984458, 3943125]
mipsel SMP=1 cancel PASS ns [23868041, 12914542, 13232625, 11883209, 12115542]
mipsel SMP=4 lifecycle PASS ns [30838750, 12082125, 13031291, 13260333, 12692458]
mipsel SMP=4 sync PASS ns [19597500, 9591708, 8080375, 8483458, 10922208]
mipsel SMP=4 keys PASS ns [16877375, 7714292, 7319958, 6661583, 7288375]
mipsel SMP=4 sem PASS ns [16542500, 3962250, 3862167, 4206792, 3821042]
mipsel SMP=4 clock PASS ns [38860667, 26475458, 24591167, 25284958, 25741167]
mipsel SMP=4 fork PASS ns [16254791, 3706041, 4642125, 2678083, 4643750]
mipsel SMP=4 cancel PASS ns [23165084, 12923916, 12672292, 12174500, 11857042]
mipsel SMP=8 lifecycle PASS ns [36424500, 27837917, 24297084, 35500833, 36612625]
mipsel SMP=8 sync PASS ns [71570000, 36195500, 45993583, 50211250, 50109959]
mipsel SMP=8 keys PASS ns [11729708, 10289667, 8912541, 12331375, 15544833]
mipsel SMP=8 sem PASS ns [86167375, 66179042, 71985416, 70219750, 70154417]
mipsel SMP=8 clock PASS ns [29141375, 27111208, 27749083, 24920750, 25010375]
mipsel SMP=8 fork PASS ns [11862666, 3741125, 4189791, 4201917, 5162000]
mipsel SMP=8 cancel PASS ns [15428209, 12865042, 12739084, 13707833, 15017709]
```

</details>

额外八核专项与整机回归并行时通过 139/140。ARMv7 第 17 次返回 124，耗时 72873000 ns。其他六个多核目标全部通过。ARMv7 随后独立启动三次，每次 50 轮全部通过。未确定超时原因。下面的第二条命令重复三次。

```sh
python3 benchmark/minios/thread-life.py --program cancel --cores 8 --repeat 20 armv7 armv7-thumb arm64 x86 x64 mips mipsel
python3 benchmark/minios/thread-life.py --program cancel --cores 8 --repeat 50 armv7
```

<details>
<summary>八核压力测试、单独复测和 AArch64 原生测量</summary>

末尾原生 cancel-cleanup 数据来自 8 MiB 整机回归，使用 MiniOS 运行库。cancel ns 是另一个包含阻塞管道和资源限制测试的完整程序。两者均不计入共用静态 ELF 的性能倍数。

```text
armv7 SMP=8 cancel FAIL ns [23763375, 25326292, 21039875, 24081042, 20416417, 21736500, 24295667, 24532958, 22652583, 24873541, 30993583, 25215542, 23096208, 24474292, 23928875, 24491292, 21297208, 19697958, 46152292]
armv7 SMP=8 cancel errors [(16, b'user: status 124', 72873000)]
armv7-thumb SMP=8 cancel PASS ns [22499917, 16249000, 20451500, 16641000, 19412792, 19303834, 17815542, 19120250, 17046250, 20022000, 15495875, 15559125, 15197417, 14957833, 14977583, 19050833, 17849125, 14296708, 13853541, 14400834]
arm64 SMP=8 cancel PASS ns [18499250, 17103250, 16678709, 16361292, 16970500, 17123291, 17887459, 17550292, 14912541, 14718250, 16682917, 20821625, 14138042, 16447917, 15177125, 14216375, 16091667, 15872084, 29401042, 22654708]
x86 SMP=8 cancel PASS ns [11833291, 13109750, 12113209, 11865416, 13168916, 12946750, 12420750, 12226583, 12095000, 12429625, 13059709, 12683667, 12056875, 12125125, 12294916, 12096209, 13070417, 12243833, 12318917, 11951167]
x64 SMP=8 cancel PASS ns [10505291, 11065334, 10833125, 10913250, 11051750, 10887708, 10906625, 11020250, 10989875, 10948000, 10984709, 10867250, 10776458, 11226167, 10973458, 11086000, 11055458, 10955625, 10969375, 10833084]
mips SMP=8 cancel PASS ns [12783708, 12405292, 12071667, 12320709, 12075416, 12276500, 12237667, 12497000, 12302625, 12613708, 12584541, 12201416, 12249542, 11817375, 12462542, 12355666, 12125875, 12254792, 12472958, 12429750]
mipsel SMP=8 cancel PASS ns [14434083, 12628209, 12359834, 12047250, 12525542, 11970625, 11196500, 12353917, 12386459, 12394750, 12384334, 12552417, 12006709, 11080083, 12093791, 12190958, 12006167, 12125000, 11375875, 11155916]
armv7 SMP=8 cancel PASS ns [10719709, 12132625, 11580625, 11684208, 11925791, 11957583, 11743375, 11762750, 11675541, 11661833, 11637583, 11872000, 11900291, 11517042, 11887291, 11901875, 11674166, 11614792, 11809958, 11856167, 11595459, 11856000, 11919083, 11631209, 11805542, 11766125, 11633750, 11994916, 11877458, 11905291, 11751166, 11808125, 11749708, 11813375, 11511084, 11785625, 11502250, 11534459, 12030708, 11988250, 12219833, 12165459, 11639625, 12091459, 12963583, 12466916, 11907375, 11664041, 11507833, 11891125]
armv7 SMP=8 cancel PASS ns [12250917, 12461916, 12068875, 11793167, 11862750, 11731959, 11834750, 11892917, 11828542, 11810791, 11789959, 11690125, 11666958, 11822667, 11775666, 11613291, 11756541, 11949125, 11595292, 11584708, 11622125, 11558584, 11722875, 11649958, 11805042, 11965583, 11550375, 11438125, 12073458, 14219917, 12754125, 12229250, 11977167, 11868083, 11666792, 11772333, 11772167, 13535791, 12069458, 12710417, 12042625, 11717042, 11628417, 11569959, 12149208, 11836291, 11954459, 11816917, 11822875, 11881458]
armv7 SMP=8 cancel PASS ns [11388583, 12231292, 11935042, 11769875, 12049166, 11803084, 11587584, 11784458, 11806000, 11764208, 12146500, 11809417, 11593541, 11567500, 11892958, 11673333, 11862292, 12054417, 11884000, 11937667, 11686291, 11957958, 11689250, 11601792, 11756416, 11825333, 11588625, 11644042, 11693875, 11830167, 11562500, 11957875, 11835000, 11989458, 11830166, 11820375, 11966333, 11805125, 11714125, 11837417, 11641792, 11718208, 11666583, 11595084, 11473792, 11811625, 11519083, 11829125, 11813834, 11808041]
arm64 QEMU SMP=1 8 MiB cancel-cleanup: 74124 ns/op
arm64 QEMU SMP=4 8 MiB cancel-cleanup: 74376 ns/op
arm64 QEMU SMP=4 8 MiB cancel-cleanup: 51874 ns/op
arm64 QEMU SMP=4 8 MiB cancel-cleanup: 68624 ns/op
arm64 SMP=1 cancel ns [73164416, 65755708, 69418541, 68399458, 72217500]
arm64 SMP=4 cancel ns [47356875, 44654000, 42211792, 44565958, 44515375]
```

</details>

## 进程派生与线程回调

在仓库根目录运行以下命令。第一条在 8 MiB 下逐目标编译 [C17 签名检查](thread-headers.h) 与 [原生 C++20 测试](thread-fork.cc)，核对首次派生、父子身份、退出回收、回调顺序、注册边界、_Fork 绕过、并发发布。前台另核对有对等线程时 EAGAIN、表满 ENOMEM 和失败后的可用性。42 表示整个程序通过。

```sh
python3 benchmark/minios/thread-life.py --program fork
python3 benchmark/minios/thread-life.py --program fork --repeat 50 arm64
python3 benchmark/minios/smoke.py --timeout 15
python3 benchmark/minios/smoke.py x86 --timeout 15
```

首轮 AArch64 四核并发注册时的用户态异常位于程序偏移 0xd4c 的 stlxr，地址低位 0x200d0，异常综合寄存器 0x9200004f。两个核心可在同一页恢复写权限前先后报告写保护异常。现在仅当当前映射有效、允许用户访问且已可写时，才对已经解除保护的页重试写入。仍为只读且没有写时复制标记的页拒绝写入。整机回归包含只读映射写入触发 SIGSEGV 的检查。

调整后第一条 22 种配置各五次。单位 ns，含串口、加载和整个程序，不能与下方静态程序直接比较。

| 目标 | 核数 | 五次用时 | 中位数 |
|---|---:|---|---:|
| armv6 | 1 | [3747208, 1943750, 1626042, 1544792, 1503917] | 1626042 |
| armv7 | 1 | [3579708, 2113000, 1810458, 1756667, 1739375] | 1810458 |
| armv7 | 4 | [4248291, 2778416, 2484291, 2487875, 2362292] | 2487875 |
| armv7 | 8 | [5060833, 3625583, 3424292, 3440791, 3381667] | 3440791 |
| armv7-thumb | 1 | [4061084, 2027791, 1721042, 1741084, 1755750] | 1755750 |
| armv7-thumb | 4 | [4342250, 2640083, 2677667, 2433500, 2372792] | 2640083 |
| armv7-thumb | 8 | [5131750, 3376750, 3128125, 3228250, 3227708] | 3228250 |
| arm64 | 1 | [6872208, 3173083, 3222000, 3170750, 3234084] | 3222000 |
| arm64 | 4 | [9064750, 5612625, 5676292, 5561625, 5565750] | 5612625 |
| arm64 | 8 | [10933958, 7939875, 7859042, 7999000, 7794042] | 7939875 |
| x86 | 1 | [5512208, 2374000, 2282291, 2254875, 2241291] | 2282291 |
| x86 | 4 | [5208208, 2681125, 2605542, 2643458, 2681459] | 2681125 |
| x86 | 8 | [5598458, 3611708, 3566083, 3455292, 3419542] | 3566083 |
| x64 | 1 | [4196708, 1659917, 1447875, 1458625, 1490792] | 1490792 |
| x64 | 4 | [5517125, 2546459, 2546958, 2411666, 2343500] | 2546459 |
| x64 | 8 | [5638125, 3327750, 3233917, 3165375, 3194542] | 3233917 |
| mips | 1 | [15212667, 1916250, 1862458, 1849083, 1810875] | 1862458 |
| mips | 4 | [16029333, 3384000, 3302208, 2281542, 4726500] | 3384000 |
| mips | 8 | [6052708, 4763500, 6174167, 3702250, 2594917] | 4763500 |
| mipsel | 1 | [14945458, 1772208, 1798834, 1752459, 1739500] | 1772208 |
| mipsel | 4 | [15733917, 3172084, 2053583, 3334125, 2044042] | 3172084 |
| mipsel | 8 | [5398750, 4888292, 4346542, 4675125, 4969042] | 4888292 |

第二条 AArch64 单核、四核和八核各 50 次，全部通过。第三条首次 7/8，x86 双核 migrate 返回 124。第四条独立复测通过，含双、四、八核各 20 轮迁移及异常回收。未确定首次超时的根因。

<details>
<summary>AArch64 重复派生及 x86 迁移复测，单位 ns</summary>

```text
arm64 SMP=1 fork PASS ns [6383166, 3091583, 2954791, 2944458, 2908083, 3050250, 2929709, 2990084, 2995583, 3019416, 2817334, 2844709, 2911292, 2979416, 3135458, 5907083, 3308375, 3191125, 3263125, 3454875, 3517500, 3199708, 3131042, 3085250, 3291625, 3277083, 3127875, 3240417, 3554916, 3344250, 3342500, 3130167, 3257541, 3185625, 3252375, 3137209, 3007917, 3079959, 3100792, 3106583, 3095875, 2988916, 3154750, 3120125, 3132584, 2922042, 2859750, 2951458, 2919541, 2884167]
arm64 SMP=4 fork PASS ns [8045208, 4989125, 4879792, 4738708, 4626458, 4572500, 4746958, 4611167, 4613125, 4662000, 4542917, 4591250, 4539458, 4673166, 4631333, 4613292, 4545584, 4573459, 4471583, 4556209, 4570792, 4590000, 4580875, 4836250, 4866416, 4597459, 6517541, 4926083, 4743000, 4771375, 4749500, 4611208, 4832125, 4645667, 4647209, 4520541, 4694791, 4727375, 4562666, 4650584, 4569417, 4549917, 4581708, 4594709, 4493000, 4512459, 4676584, 4587250, 4621959, 4634000]
arm64 SMP=8 fork PASS ns [9661958, 7100291, 6669750, 6914667, 6683625, 6571583, 6798958, 6860125, 6768041, 6563833, 6646000, 6705459, 6563959, 6826167, 6513083, 6532000, 6683459, 6486292, 6889500, 6764208, 6866292, 6764458, 7186250, 6476083, 6564208, 6676875, 6670458, 7167792, 6624750, 6612583, 6624334, 6715750, 6601208, 6552417, 6623542, 6604792, 6866500, 6614375, 6534709, 6635583, 6641584, 6719250, 6776042, 6737750, 6729166, 6802291, 6701792, 6619458, 6601375, 6688666]
x86 SMP=2 migrate ns [1721459, 3324542, 3361250, 3419583, 3312875, 3342750, 3484583, 3526417, 3432750, 3426958, 3361792, 3391834, 3400167, 3358375, 3382583, 3373417, 3319875, 3336292, 3463041, 3295583]
x86 SMP=4 migrate ns [2895875, 4065916, 3988167, 3871541, 4030583, 3927792, 3988208, 4086500, 3948500, 3940000, 4002500, 4171250, 4201792, 4412000, 4130833, 4166833, 3939792, 3967667, 4179625, 3985625]
x86 SMP=8 migrate ns [2760209, 5199875, 5109708, 5114292, 5121709, 5139250, 5114375, 5108292, 5094292, 5139334, 5167084, 5217500, 5127375, 5125125, 5187458, 5109125, 5130250, 5107584, 5185917, 5130375]
```

</details>

[静态共用负载](resource-cycle.cc) fork-cow-writers 在计时前注册两组处理函数。每批八次派生，检查父子回调轨迹，子进程检查旧数据，父进程启动一个线程，与主线程同步后写同一页的两个字节，再检查写入结果、连接线程并回收子进程。单、四、八核分别为 2.00、1.09 和 1.03 倍，均未达到目标。负载不保证每次都出现两个待处理异常。共用静态 ELF 使用自带运行库，无法衡量原生回调注册开销。部分性能采样与其他编译、QEMU 回归重叠，宿主机竞争会影响结果。

<details>
<summary>整套线程与进程复测 660 次，单位 ns</summary>

从仓库根目录执行 python3 benchmark/minios/thread-life.py，六个程序各覆盖 22 种配置，每种五次。

```text
armv6 SMP=1 lifecycle PASS ns [6309416, 3607500, 3419500, 3569000, 3309541]
armv6 SMP=1 sync PASS ns [3473125, 2446292, 2282917, 2194417, 2146333]
armv6 SMP=1 keys PASS ns [3338291, 2110583, 1928292, 1922500, 1988333]
armv6 SMP=1 sem PASS ns [3135250, 1893334, 1728375, 1686041, 1598167]
armv6 SMP=1 clock PASS ns [22403708, 20899375, 20964458, 21832208, 21129708]
armv6 SMP=1 fork PASS ns [3390666, 1706375, 1636583, 1473500, 1412834]
armv7 SMP=1 lifecycle PASS ns [6957875, 4972083, 5130417, 5146167, 8768416]
armv7 SMP=1 sync PASS ns [3546417, 3236250, 3073833, 2970000, 3023458]
armv7 SMP=1 keys PASS ns [3283125, 2615667, 2385167, 2274500, 2563833]
armv7 SMP=1 sem PASS ns [3068667, 2323084, 2226333, 2130209, 2147625]
armv7 SMP=1 clock PASS ns [22211000, 21590041, 21800500, 21973375, 22116625]
armv7 SMP=1 fork PASS ns [3411333, 2011667, 1814917, 1648375, 1658042]
armv7 SMP=4 lifecycle PASS ns [9427500, 8327834, 7885750, 7814792, 7688875]
armv7 SMP=4 sync PASS ns [4883500, 4783541, 5022167, 4794417, 4718333]
armv7 SMP=4 keys PASS ns [4482791, 3761208, 3516917, 3481417, 3552417]
armv7 SMP=4 sem PASS ns [5015375, 4360875, 4192542, 3901000, 3945667]
armv7 SMP=4 clock PASS ns [23228625, 23192292, 23428542, 23645125, 24344875]
armv7 SMP=4 fork PASS ns [4061084, 2569292, 2559916, 2290709, 2246750]
armv7 SMP=8 lifecycle PASS ns [12764209, 12373333, 11622000, 12733000, 11714750]
armv7 SMP=8 sync PASS ns [6223625, 7370334, 7270709, 7089166, 6979375]
armv7 SMP=8 keys PASS ns [5274500, 5391250, 5197375, 4870500, 5116750]
armv7 SMP=8 sem PASS ns [6558125, 6535708, 6182333, 6577708, 6105541]
armv7 SMP=8 clock PASS ns [23806875, 25203708, 25366333, 24397083, 25269417]
armv7 SMP=8 fork PASS ns [6065708, 3866750, 3904042, 3566333, 3388209]
armv7-thumb SMP=1 lifecycle PASS ns [6909834, 4290833, 4211666, 3943958, 3988542]
armv7-thumb SMP=1 sync PASS ns [6898250, 6401917, 6021208, 6177458, 4253708]
armv7-thumb SMP=1 keys PASS ns [7498708, 6187000, 5367708, 5100958, 5455584]
armv7-thumb SMP=1 sem PASS ns [7597625, 2535459, 2347042, 2178750, 2361959]
armv7-thumb SMP=1 clock PASS ns [23980000, 23338791, 22744500, 25398459, 25368166]
armv7-thumb SMP=1 fork PASS ns [7964208, 2890459, 2262625, 3350916, 2158000]
armv7-thumb SMP=4 lifecycle PASS ns [12148875, 9138000, 10921542, 14106959, 13374333]
armv7-thumb SMP=4 sync PASS ns [14660166, 8271333, 7606333, 6148958, 5861584]
armv7-thumb SMP=4 keys PASS ns [9342333, 7058709, 4000125, 4296125, 6466958]
armv7-thumb SMP=4 sem PASS ns [9407041, 8498375, 4752875, 6343666, 4413292]
armv7-thumb SMP=4 clock PASS ns [27308167, 27058917, 24337208, 25684375, 24095959]
armv7-thumb SMP=4 fork PASS ns [9110500, 5189291, 5092292, 2556291, 4025125]
armv7-thumb SMP=8 lifecycle PASS ns [14212000, 12002959, 12549084, 24389333, 26135916]
armv7-thumb SMP=8 sync PASS ns [11054084, 11109958, 10552458, 11580208, 9523458]
armv7-thumb SMP=8 keys PASS ns [6891625, 6268750, 5689125, 5286084, 5623917]
armv7-thumb SMP=8 sem PASS ns [8350208, 7377125, 6912958, 6935208, 6331292]
armv7-thumb SMP=8 clock PASS ns [26839708, 26717000, 27595083, 26613916, 27155333]
armv7-thumb SMP=8 fork PASS ns [5603208, 3620542, 3411084, 3435875, 3572542]
arm64 SMP=1 lifecycle PASS ns [10883375, 6591084, 6676750, 6738375, 6771458]
arm64 SMP=1 sync PASS ns [5734875, 3534916, 3215917, 3219291, 3220125]
arm64 SMP=1 keys PASS ns [7058209, 4139917, 4043875, 3851958, 3751375]
arm64 SMP=1 sem PASS ns [5575291, 3153625, 3124833, 3087209, 2990083]
arm64 SMP=1 clock PASS ns [24332792, 21652584, 21207208, 21498916, 21512375]
arm64 SMP=1 fork PASS ns [6918875, 3370667, 3212542, 3229167, 3416125]
arm64 SMP=4 lifecycle PASS ns [22338375, 19622875, 19301209, 18964417, 19040250]
arm64 SMP=4 sync PASS ns [8848750, 6627334, 6364500, 6531833, 6535500]
arm64 SMP=4 keys PASS ns [9379208, 6703833, 6625875, 6359750, 6765667]
arm64 SMP=4 sem PASS ns [9407417, 6390834, 6812000, 6963709, 6525709]
arm64 SMP=4 clock PASS ns [25459917, 23841958, 23749250, 23733417, 23796458]
arm64 SMP=4 fork PASS ns [8892833, 5038125, 5259125, 5062250, 5030791]
arm64 SMP=8 lifecycle PASS ns [25870166, 22292500, 22521458, 24430625, 23121542]
arm64 SMP=8 sync PASS ns [9963833, 9235167, 9256875, 9356417, 9096500]
arm64 SMP=8 keys PASS ns [10226209, 9676542, 9377583, 9516042, 9673625]
arm64 SMP=8 sem PASS ns [9677084, 9186667, 8772250, 9166042, 8848459]
arm64 SMP=8 clock PASS ns [28147500, 27038125, 27000459, 27345125, 27525250]
arm64 SMP=8 fork PASS ns [13310166, 7474666, 7986708, 6991416, 7773000]
x86 SMP=1 lifecycle PASS ns [8104000, 4838416, 4699542, 4614833, 4692333]
x86 SMP=1 sync PASS ns [4660583, 3395333, 3384708, 3341917, 3251000]
x86 SMP=1 keys PASS ns [4410167, 3085208, 2944333, 2916833, 2902875]
x86 SMP=1 sem PASS ns [4179792, 2511042, 2558042, 2474750, 2490875]
x86 SMP=1 clock PASS ns [27356875, 24163500, 25117917, 28300042, 25277959]
x86 SMP=1 fork PASS ns [4761125, 2106708, 1975000, 1975084, 1948959]
x86 SMP=4 lifecycle PASS ns [10201125, 7618875, 7483750, 7500958, 8049208]
x86 SMP=4 sync PASS ns [5727250, 5279959, 5069542, 5432417, 5180834]
x86 SMP=4 keys PASS ns [10401042, 5356250, 4841125, 7832000, 4862791]
x86 SMP=4 sem PASS ns [5576375, 4114250, 3900709, 4015166, 4304083]
x86 SMP=4 clock PASS ns [29558750, 31633041, 28014625, 33090459, 29057959]
x86 SMP=4 fork PASS ns [6833041, 7432917, 7197667, 2920500, 4630000]
x86 SMP=8 lifecycle PASS ns [10537500, 9592750, 9731333, 9382833, 9395667]
x86 SMP=8 sync PASS ns [5969583, 7020833, 7030833, 6730792, 6939667]
x86 SMP=8 keys PASS ns [5723625, 5757917, 5714458, 5528000, 5625625]
x86 SMP=8 sem PASS ns [11095542, 8157042, 6822416, 8442292, 7559917]
x86 SMP=8 clock PASS ns [24524708, 25191708, 25108709, 24877917, 25570375]
x86 SMP=8 fork PASS ns [5804875, 3818917, 3629125, 3630625, 4930125]
x64 SMP=1 lifecycle PASS ns [7006208, 4110458, 3853791, 3815625, 3702250]
x64 SMP=1 sync PASS ns [4317125, 2659583, 2547000, 2591208, 2518792]
x64 SMP=1 keys PASS ns [4161958, 2464417, 2354625, 2295958, 2285042]
x64 SMP=1 sem PASS ns [3969125, 2084458, 1971583, 2152959, 2151000]
x64 SMP=1 clock PASS ns [23327833, 21788875, 22761833, 22028417, 24771083]
x64 SMP=1 fork PASS ns [4192792, 1569208, 1449459, 1497208, 1412458]
x64 SMP=4 lifecycle PASS ns [16023708, 10501792, 8774875, 11982000, 9351459]
x64 SMP=4 sync PASS ns [8992833, 6098917, 6376334, 5504292, 5547458]
x64 SMP=4 keys PASS ns [7418792, 4726875, 6604000, 4226000, 3857083]
x64 SMP=4 sem PASS ns [5143625, 3586250, 3600458, 3868416, 3527500]
x64 SMP=4 clock PASS ns [29546125, 26987792, 25828000, 28341000, 25507833]
x64 SMP=4 fork PASS ns [4810417, 2335458, 2091125, 2083667, 2034917]
x64 SMP=8 lifecycle PASS ns [9790500, 8373791, 8212000, 8114458, 8328834]
x64 SMP=8 sync PASS ns [7843875, 10116833, 6231667, 6016542, 6140333]
x64 SMP=8 keys PASS ns [5528166, 5349250, 4983417, 5255083, 5139041]
x64 SMP=8 sem PASS ns [5549416, 4993083, 4792417, 4499875, 4579375]
x64 SMP=8 clock PASS ns [24417875, 24449000, 24416833, 24488333, 25138291]
x64 SMP=8 fork PASS ns [5176708, 3050583, 2939417, 2870083, 2880333]
mips SMP=1 lifecycle PASS ns [17154875, 4033667, 3902041, 4090792, 3947041]
mips SMP=1 sync PASS ns [14426791, 3155584, 3041375, 2964625, 2979500]
mips SMP=1 keys PASS ns [14318958, 2568375, 2464167, 2465167, 2473667]
mips SMP=1 sem PASS ns [13957666, 2187208, 2155500, 2120250, 2096208]
mips SMP=1 clock PASS ns [33098584, 21701750, 21776875, 22287875, 21977250]
mips SMP=1 fork PASS ns [14190416, 1789708, 1751166, 1657666, 1681209]
mips SMP=4 lifecycle PASS ns [19774958, 7286375, 8558334, 7347625, 7388708]
mips SMP=4 sync PASS ns [16662625, 4813375, 5998750, 4966625, 5218042]
mips SMP=4 keys PASS ns [15836750, 3967750, 3636375, 3567334, 3645667]
mips SMP=4 sem PASS ns [14896292, 3468250, 2260792, 3479042, 2351666]
mips SMP=4 clock PASS ns [34769833, 23592958, 23810250, 23613041, 25120583]
mips SMP=4 fork PASS ns [15697125, 3134417, 1991042, 3289166, 1901792]
mips SMP=8 lifecycle PASS ns [18700542, 8774875, 22891125, 16126667, 10550708]
mips SMP=8 sync PASS ns [41281042, 42682250, 42684417, 45191292, 39840167]
mips SMP=8 keys PASS ns [10290708, 8333042, 7302875, 9606708, 8257792]
mips SMP=8 sem PASS ns [72252834, 69876291, 9854750, 9892542, 67947708]
mips SMP=8 clock PASS ns [24839166, 25262042, 25327625, 25446084, 24151250]
mips SMP=8 fork PASS ns [6349292, 3405708, 2160667, 2071125, 2056583]
mipsel SMP=1 lifecycle PASS ns [17033625, 3985750, 3870333, 4024250, 3974167]
mipsel SMP=1 sync PASS ns [14482958, 3044709, 3044666, 3002875, 3002000]
mipsel SMP=1 keys PASS ns [14214625, 2637584, 2537125, 2407459, 2377000]
mipsel SMP=1 sem PASS ns [13900041, 2315959, 2072334, 2135542, 2051250]
mipsel SMP=1 clock PASS ns [33145125, 21655708, 21643125, 21765458, 22269125]
mipsel SMP=1 fork PASS ns [14106125, 1820917, 1753459, 1654500, 1632250]
mipsel SMP=4 lifecycle PASS ns [20110416, 7263958, 7343167, 7351917, 7247000]
mipsel SMP=4 sync PASS ns [15763667, 4696792, 4955625, 4957084, 4970083]
mipsel SMP=4 keys PASS ns [15636291, 3683541, 3550709, 4828958, 3545208]
mipsel SMP=4 sem PASS ns [14707000, 3708500, 2275334, 2255584, 2254792]
mipsel SMP=4 clock PASS ns [34759416, 23814333, 23633834, 23789834, 23713167]
mipsel SMP=4 fork PASS ns [15724083, 3112833, 1973833, 1773459, 1903000]
mipsel SMP=8 lifecycle PASS ns [18968708, 8926333, 10148334, 16336917, 10895250]
mipsel SMP=8 sync PASS ns [38054542, 42493125, 37428375, 42668125, 42603125]
mipsel SMP=8 keys PASS ns [10647708, 8374542, 9437542, 9608708, 9411334]
mipsel SMP=8 sem PASS ns [54772792, 68088083, 37420667, 36125583, 62657542]
mipsel SMP=8 clock PASS ns [25157208, 24350583, 24122250, 24149167, 24098167]
mipsel SMP=8 fork PASS ns [5334708, 4454667, 2107709, 3098916, 4274083]
```

</details>

## 双线程交接

前台调度器在链表只有两个线程且对端可运行时复用上次派发的工作核，第三个线程加入后恢复轮转。Malta 工作核没有核间中断，空闲后靠本地计时器唤醒。复用工作核可以减少等待唤醒的机会。看门狗和测试的退出条件不变。未直接跟踪每次唤醒，不能归因全部历史超时。

在仓库根目录执行以下程序。第一条改前一次，改后五次，每次为每个目标启动一个新的 8 MiB 八核虚拟机。计时包含串口及加载，单位 ns。每行取同一次启动内 50 轮成功用时的中位数。改前 MIPS 有 13 次返回 124，另有 37 次返回 86（目录预读或替换准备失败）。同一次启动内若中途退出，独占创建的测试文件可能保留并影响后续轮次。没有成功样本，不能计算成功加速比。两种字节序及多次启动的时间差异较大。

```sh
python3 benchmark/minios/thread-life.py --program lifecycle --cores 8 --repeat 50 mips mipsel
python3 benchmark/minios/worker-coverage.py --rounds 50 mips mipsel armv7 armv7-thumb x86 x64
python3 benchmark/minios/thread-life.py
```

| 启动 | 目标 | 通过 | 中位数 |
|---|---|---:|---:|
| 调整前 | mips | 0/50 | 无 |
| 调整前 | mipsel | 50/50 | 9362749.5 |
| 调整后 1 | mips | 50/50 | 11857687.5 |
| 调整后 1 | mipsel | 50/50 | 12922708.5 |
| 调整后 2 | mips | 50/50 | 12748666.5 |
| 调整后 2 | mipsel | 50/50 | 11561958.5 |
| 调整后 3 | mips | 50/50 | 12709083.0 |
| 调整后 3 | mipsel | 50/50 | 13057895.5 |
| 调整后 4 | mips | 50/50 | 12241729.0 |
| 调整后 4 | mipsel | 50/50 | 16027396.0 |
| 调整后 5 | mips | 50/50 | 31717728.5 |
| 调整后 5 | mipsel | 50/50 | 32655958.0 |

第二条逐次核验八个核心的覆盖、退出状态和最终空闲页，两个程序各 50 轮，六个目标共 600 次通过。第三条覆盖 ARMv6 单核和其余七架构各单、四、八核，五个程序各五次，共 550 次通过。部分回归与打包并行，不能用于跨架构排名。AArch64 使用独立调度器，共用静态程序的 156 组比值无法衡量这条前台路径。目标板实测和同平台基准内核对照仍缺失。

<details>
<summary>八核生命周期逐次结果、核心覆盖汇总和完整线程专项用时</summary>

```text
调整前
mips SMP=8 lifecycle FAIL ns []
mips SMP=8 lifecycle errors [(0, b'user: status 124', 132975167), (1, b'user: status 124', 79329583), (2, b'user: status 124', 140702666), (3, b'user: status 124', 80352750), (4, b'user: status 86', 59620584), (5, b'user: status 86', 97729292), (6, b'user: status 124', 76980000), (7, b'user: status 86', 141940417), (8, b'user: status 86', 106602083), (9, b'user: status 124', 132999833), (10, b'user: status 124', 106799584), (11, b'user: status 86', 81332041), (12, b'user: status 86', 91357667), (13, b'user: status 86', 89960083), (14, b'user: status 124', 128111333), (15, b'user: status 86', 141956292), (16, b'user: status 86', 91915625), (17, b'user: status 86', 86647000), (18, b'user: status 124', 94665750), (19, b'user: status 124', 82883542), (20, b'user: status 86', 122373917), (21, b'user: status 86', 104432167), (22, b'user: status 124', 95855292), (23, b'user: status 86', 132340250), (24, b'user: status 86', 116320791), (25, b'user: status 86', 87931375), (26, b'user: status 86', 128200084), (27, b'user: status 124', 88202125), (28, b'user: status 86', 125806625), (29, b'user: status 86', 89087458), (30, b'user: status 124', 75669083), (31, b'user: status 86', 82387042), (32, b'user: status 86', 84925833), (33, b'user: status 86', 7801583), (34, b'user: status 86', 8184208), (35, b'user: status 86', 7911250), (36, b'user: status 86', 7962083), (37, b'user: status 86', 8049208), (38, b'user: status 86', 8129458), (39, b'user: status 86', 8197042), (40, b'user: status 86', 8050375), (41, b'user: status 86', 8240000), (42, b'user: status 86', 7562084), (43, b'user: status 86', 67354333), (44, b'user: status 86', 7924500), (45, b'user: status 86', 7999125), (46, b'user: status 86', 7059458), (47, b'user: status 86', 7338000), (48, b'user: status 86', 6877792), (49, b'user: status 86', 6904459)]
mipsel SMP=8 lifecycle PASS ns [12624167, 10776917, 9101834, 10158834, 10455458, 8794416, 7838625, 9438250, 9466083, 9542791, 8276042, 9565208, 10492375, 7691583, 10501875, 6656666, 7775000, 9362166, 9146583, 10683667, 8711750, 7779334, 9054250, 10606042, 9739125, 9401666, 8853667, 8111708, 9015625, 9289250, 9613625, 9363333, 7679666, 9171584, 8112333, 8022416, 8980083, 9946125, 8822584, 9542709, 10443375, 7961625, 9058917, 8978917, 9954000, 10806125, 10499291, 9440416, 10571333, 9438333]
调整后 1
mips SMP=8 lifecycle PASS ns [12667667, 18763958, 8922666, 10572500, 10812750, 9971291, 12921958, 10317833, 20918291, 13792750, 10434667, 12094542, 13477792, 12166000, 13815500, 9087917, 23545458, 20349417, 8877125, 8781625, 10621417, 10345291, 10501250, 10025750, 13521333, 10577459, 13290333, 16341209, 11620833, 8799417, 13457709, 13543875, 12972334, 10398750, 15149750, 10277625, 15325416, 10468542, 8846250, 13320500, 9238416, 13311333, 14097375, 8831833, 13128958, 10990916, 13757584, 9933708, 12670500, 10372500]
mipsel SMP=8 lifecycle PASS ns [20045000, 12675834, 9321333, 10728667, 14403042, 14772125, 9285792, 18985750, 9554917, 14458625, 11509042, 12430417, 20137500, 10147250, 9076083, 9099917, 11877209, 12651000, 9857625, 9111084, 13152708, 15152584, 12884875, 11947166, 10153084, 14889333, 17809708, 15098667, 10063833, 14694459, 13062458, 13627833, 20829125, 13447792, 9950000, 13497209, 14967875, 11190375, 8277625, 12236500, 26410584, 16488042, 10216917, 10024708, 12592667, 13463917, 13584750, 16702333, 15207458, 12960542]
调整后 2
mips SMP=8 lifecycle PASS ns [12647333, 19671833, 16191625, 13851792, 19429708, 13654167, 13605541, 13989083, 14500458, 12733000, 22675542, 13214125, 13767083, 10746875, 13232375, 17437208, 9065167, 9243917, 10728292, 12599917, 9593542, 13797666, 11414584, 12365958, 21477417, 12764333, 23174000, 18032917, 9557000, 8985708, 13781625, 12128250, 9592875, 10274333, 12725583, 10495000, 18660000, 9108250, 22310958, 20467542, 10893625, 9728458, 8130209, 11200333, 12265709, 20179750, 11954750, 13548167, 20337417, 9804708]
mipsel SMP=8 lifecycle PASS ns [17975208, 9652041, 9105250, 13455125, 9404666, 9919375, 14060666, 8113500, 14119084, 9140167, 16677292, 9109833, 9990833, 9502291, 12125334, 10694709, 12357250, 9190750, 10157833, 12609417, 9096417, 13013209, 10998583, 21832208, 8805417, 13106958, 13341167, 13158000, 9785250, 21078458, 14223000, 14185167, 14345583, 10407250, 9078834, 13046958, 13701084, 9683083, 13637584, 8904167, 13138041, 9985958, 10615708, 10202417, 13139958, 10256292, 14893334, 9745750, 15965083, 14790125]
调整后 3
mips SMP=8 lifecycle PASS ns [15813000, 17682167, 12500500, 10481625, 13225792, 9190041, 9644375, 13070000, 12046875, 13263875, 9510583, 9726000, 13786166, 12661416, 16569041, 13723375, 15217125, 11007125, 8957250, 10420584, 9345375, 14683084, 12756750, 18615584, 10864250, 15456542, 10920958, 14316625, 13290042, 14720542, 10707792, 9402666, 9646541, 15555167, 13363917, 22640542, 16969333, 9080000, 9475417, 20732250, 10837667, 10518792, 9032292, 12870875, 11868292, 13793958, 9672375, 19647125, 15150042, 9664625]
mipsel SMP=8 lifecycle PASS ns [18184000, 13027791, 10446125, 20023750, 8787250, 13167208, 13557333, 17973209, 16718667, 13582709, 18020083, 7190583, 22827167, 13577625, 24983292, 14187792, 13246917, 20364625, 10174792, 8873250, 11701625, 13321500, 10867583, 9422334, 10621292, 10061875, 10359167, 13867708, 10554083, 13088000, 9984167, 14856625, 8631292, 10608166, 13091041, 22183792, 10425750, 13913792, 10913916, 11767958, 14858750, 11493333, 13333166, 11941291, 13180750, 10304833, 10556875, 9649709, 12907333, 13569292]
调整后 4
mips SMP=8 lifecycle PASS ns [19844708, 13003958, 13893541, 12520250, 13328000, 19639625, 9400834, 14891125, 20010917, 11755125, 9762083, 9972083, 13252916, 9662750, 19229167, 9313750, 17314125, 12380791, 11897291, 18239417, 15980541, 10110625, 20435667, 10402209, 10109542, 10814250, 12304625, 9335625, 14211833, 10621875, 9949166, 12005958, 13592042, 11322750, 19904458, 9098209, 9776959, 21079875, 12496125, 20791708, 10058917, 11475542, 8638083, 10039167, 20905250, 9863334, 10016000, 15885333, 12178833, 14861458]
mipsel SMP=8 lifecycle PASS ns [14733333, 12523625, 13123625, 7745334, 9658625, 14931625, 10080041, 10725459, 17256333, 12374667, 21038542, 17815417, 17646750, 12550542, 12326875, 9752959, 12734000, 9216083, 13389333, 19046667, 10807375, 17506167, 12132958, 10119750, 15552916, 10124167, 14480250, 16930791, 20636666, 22950792, 24853625, 19791666, 15915792, 22202500, 26884916, 18503750, 19224875, 16139000, 18646917, 21487375, 20959042, 21012500, 13022625, 21151208, 11484875, 21093667, 15732500, 20109666, 17041917, 19522416]
调整后 5
mips SMP=8 lifecycle PASS ns [35384458, 30227167, 29482416, 25350583, 30344083, 30118542, 27310833, 31532416, 63150834, 26326541, 25113125, 92461583, 31903041, 48679625, 43603917, 26385416, 61918667, 35513584, 29801500, 76976250, 24526791, 28678208, 64096542, 45539667, 32561625, 45625417, 35590625, 23374625, 68449042, 28936167, 166835917, 27545125, 30126958, 22253125, 29865666, 49693833, 30133834, 32257334, 78189250, 34959208, 48891041, 51690584, 26993625, 29484625, 70699583, 30716292, 34355833, 52602459, 30867125, 28281500]
mipsel SMP=8 lifecycle PASS ns [36743292, 28288791, 29436167, 28216083, 25431625, 30292375, 30360375, 28879375, 76915458, 33048083, 28497917, 95570000, 29464958, 44523416, 31095209, 29054000, 29856125, 74365250, 30171542, 57125541, 42770458, 26063333, 61312000, 38355459, 27686000, 54619459, 32263833, 31361583, 58935916, 32150666, 29366750, 23748042, 82866125, 32021000, 63264083, 34022791, 33620417, 54565416, 38218125, 60214500, 41706167, 28250125, 26836208, 95409667, 28246292, 63007625, 29720083, 33818750, 73127250, 37129250]
mips parallel 50 50 median ns 1744729.5
mips compute 50 50 median ns 5682562.5
mips failures []
mipsel parallel 50 50 median ns 1694500.0
mipsel compute 50 50 median ns 5939646.0
mipsel failures []
armv7 parallel 50 50 median ns 1982354.5
armv7 compute 50 50 median ns 4059375.0
armv7 failures []
armv7-thumb parallel 50 50 median ns 1990021.0
armv7-thumb compute 50 50 median ns 4048625.0
armv7-thumb failures []
x86 parallel 50 50 median ns 1378229.0
x86 compute 50 50 median ns 3545833.5
x86 failures []
x64 parallel 50 50 median ns 1175479.0
x64 compute 50 50 median ns 1448770.5
x64 failures []
armv6 SMP=1 lifecycle PASS ns [6795375, 3950333, 3624666, 3680583, 3650125]
armv6 SMP=1 sync PASS ns [3802666, 2592042, 2375667, 2449416, 2431583]
armv6 SMP=1 keys PASS ns [3629333, 2429250, 2197334, 2013375, 2077000]
armv6 SMP=1 sem PASS ns [3269500, 1981000, 1914292, 1719667, 1885917]
armv6 SMP=1 clock PASS ns [22416584, 20669708, 20589000, 20645833, 20633917]
armv7 SMP=1 lifecycle PASS ns [6926375, 4858208, 4857125, 4638959, 4540167]
armv7 SMP=1 sync PASS ns [3614334, 3291125, 3171084, 3019417, 3156292]
armv7 SMP=1 keys PASS ns [3509083, 2847209, 2465375, 2412625, 2520625]
armv7 SMP=1 sem PASS ns [3404125, 2572500, 2391250, 2251000, 2211625]
armv7 SMP=1 clock PASS ns [22148958, 21639750, 21307542, 21200208, 21325375]
armv7 SMP=4 lifecycle PASS ns [9681875, 8424791, 8187334, 8050250, 7778125]
armv7 SMP=4 sync PASS ns [5096958, 5501250, 5298166, 5145875, 6532500]
armv7 SMP=4 keys PASS ns [4742125, 4050625, 3720042, 3974084, 3766584]
armv7 SMP=4 sem PASS ns [5389250, 4649792, 4473000, 4320125, 4335708]
armv7 SMP=4 clock PASS ns [23291916, 23317084, 22966292, 23626375, 23768958]
armv7 SMP=8 lifecycle PASS ns [12269291, 11868708, 11901875, 12701625, 12936459]
armv7 SMP=8 sync PASS ns [6155333, 7791292, 7279667, 7461375, 7400167]
armv7 SMP=8 keys PASS ns [5492084, 5351000, 5300792, 4944666, 4973042]
armv7 SMP=8 sem PASS ns [7359958, 6824042, 6468500, 6251875, 6325458]
armv7 SMP=8 clock PASS ns [24067416, 25363042, 25278416, 25610375, 25943333]
armv7-thumb SMP=1 lifecycle PASS ns [6475958, 4381084, 4037292, 3922750, 4006667]
armv7-thumb SMP=1 sync PASS ns [3678792, 3160417, 2855000, 2736833, 2722208]
armv7-thumb SMP=1 keys PASS ns [3474334, 2638333, 2594000, 2353125, 2312916]
armv7-thumb SMP=1 sem PASS ns [3259083, 2335042, 2097000, 2215875, 2061209]
armv7-thumb SMP=1 clock PASS ns [22421458, 21627667, 21461625, 21313792, 22037125]
armv7-thumb SMP=4 lifecycle PASS ns [9572666, 7845583, 7542084, 7264417, 7303416]
armv7-thumb SMP=4 sync PASS ns [5003000, 5253250, 4887667, 4823167, 4924875]
armv7-thumb SMP=4 keys PASS ns [4782459, 4170750, 3746291, 3597500, 3544541]
armv7-thumb SMP=4 sem PASS ns [5353000, 4360458, 4123833, 4540542, 4239375]
armv7-thumb SMP=4 clock PASS ns [23109833, 23070333, 23101208, 22948666, 23019083]
armv7-thumb SMP=8 lifecycle PASS ns [13405792, 11786542, 11449084, 11815666, 11146416]
armv7-thumb SMP=8 sync PASS ns [6663667, 7885667, 7840584, 7860375, 7584417]
armv7-thumb SMP=8 keys PASS ns [5598375, 5726958, 5271917, 5083125, 5125000]
armv7-thumb SMP=8 sem PASS ns [6839833, 6895208, 6126459, 6265917, 6126125]
armv7-thumb SMP=8 clock PASS ns [23842000, 24796000, 24958042, 25213458, 25619458]
arm64 SMP=1 lifecycle PASS ns [10640500, 6768583, 6639625, 6656208, 6615166]
arm64 SMP=1 sync PASS ns [5637125, 3214667, 3142250, 3600416, 3308083]
arm64 SMP=1 keys PASS ns [6271500, 3694000, 3581625, 3635000, 3831667]
arm64 SMP=1 sem PASS ns [5462750, 2974750, 2989792, 2930583, 2911375]
arm64 SMP=1 clock PASS ns [24359125, 21646750, 21704209, 21981625, 22193917]
arm64 SMP=4 lifecycle PASS ns [21356458, 18043209, 17664625, 18887833, 19134416]
arm64 SMP=4 sync PASS ns [8572750, 6358458, 6359958, 6346000, 6309792]
arm64 SMP=4 keys PASS ns [8347291, 6280250, 6139583, 6203666, 6014917]
arm64 SMP=4 sem PASS ns [8090209, 5889959, 5982250, 6109708, 5976250]
arm64 SMP=4 clock PASS ns [26787416, 24904166, 24507500, 24549792, 24980291]
arm64 SMP=8 lifecycle PASS ns [26015750, 23400666, 23029416, 23586250, 22310792]
arm64 SMP=8 sync PASS ns [11654208, 11054041, 9856208, 10266709, 11862500]
arm64 SMP=8 keys PASS ns [10068833, 9345375, 9314250, 9255042, 9192292]
arm64 SMP=8 sem PASS ns [9700916, 8416042, 8526958, 8349167, 8450208]
arm64 SMP=8 clock PASS ns [27288375, 27054334, 27215500, 27818167, 28197291]
x86 SMP=1 lifecycle PASS ns [8001000, 4795250, 4576791, 4749958, 4632667]
x86 SMP=1 sync PASS ns [4521042, 3235958, 4216333, 7819125, 8123250]
x86 SMP=1 keys PASS ns [4404084, 2972041, 2870250, 2894584, 2792250]
x86 SMP=1 sem PASS ns [4028334, 2520333, 2439791, 2504750, 2571375]
x86 SMP=1 clock PASS ns [23820125, 21876000, 21967792, 22357583, 22608417]
x86 SMP=4 lifecycle PASS ns [9843459, 7065708, 7229500, 7127833, 7190583]
x86 SMP=4 sync PASS ns [5472375, 4982583, 5050584, 5052667, 5005458]
x86 SMP=4 keys PASS ns [5415667, 4292875, 4203417, 4270000, 4150416]
x86 SMP=4 sem PASS ns [5469875, 3907417, 3931000, 3807583, 3911375]
x86 SMP=4 clock PASS ns [24274291, 23342834, 23578625, 23943416, 24612625]
x86 SMP=8 lifecycle PASS ns [10344458, 9103292, 9043792, 9037709, 9025958]
x86 SMP=8 sync PASS ns [5847709, 6866875, 6837583, 6717250, 6705500]
x86 SMP=8 keys PASS ns [5880791, 5615125, 5695750, 5691958, 5696083]
x86 SMP=8 sem PASS ns [6035417, 5816833, 6393334, 7096583, 6311458]
x86 SMP=8 clock PASS ns [25744208, 25457000, 25488500, 25235667, 25253792]
x64 SMP=1 lifecycle PASS ns [6936333, 3829125, 3672750, 3664500, 3516917]
x64 SMP=1 sync PASS ns [4298333, 2785750, 2713792, 2528916, 2451167]
x64 SMP=1 keys PASS ns [4258625, 2641041, 2486833, 2343833, 2237458]
x64 SMP=1 sem PASS ns [3819458, 2085916, 1953708, 1903666, 1895584]
x64 SMP=1 clock PASS ns [23131375, 21001833, 20833125, 20679583, 20704917]
x64 SMP=4 lifecycle PASS ns [8781875, 6174292, 6020625, 5761083, 5789875]
x64 SMP=4 sync PASS ns [5466084, 4470500, 4490042, 4303459, 4132375]
x64 SMP=4 keys PASS ns [6505750, 6349667, 4763292, 4405959, 4742417]
x64 SMP=4 sem PASS ns [5427041, 3613083, 3345041, 3328167, 3400084]
x64 SMP=4 clock PASS ns [23822417, 22608625, 22599083, 22686709, 23215541]
x64 SMP=8 lifecycle PASS ns [10115000, 9194458, 8811208, 8202416, 8700375]
x64 SMP=8 sync PASS ns [5496250, 5960292, 5820459, 5815542, 5797709]
x64 SMP=8 keys PASS ns [11986375, 9530750, 5913041, 8670208, 8861375]
x64 SMP=8 sem PASS ns [5123042, 4834459, 4491500, 4440916, 4423250]
x64 SMP=8 clock PASS ns [24293917, 25040875, 25170458, 24619916, 24204083]
mips SMP=1 lifecycle PASS ns [18063375, 4099209, 4108666, 4048208, 4032792]
mips SMP=1 sync PASS ns [14543000, 2997750, 2888916, 2909166, 3013208]
mips SMP=1 keys PASS ns [14432792, 2534417, 2428208, 2496917, 2380000]
mips SMP=1 sem PASS ns [13921291, 2269625, 2084375, 2046125, 2137000]
mips SMP=1 clock PASS ns [33142916, 21565916, 21847916, 22226541, 22301000]
mips SMP=4 lifecycle PASS ns [20342250, 7274000, 7389250, 7312417, 8732250]
mips SMP=4 sync PASS ns [15873666, 4841000, 4998750, 4974791, 5268375]
mips SMP=4 keys PASS ns [15372458, 3658166, 3489125, 3548875, 3684000]
mips SMP=4 sem PASS ns [14852042, 3457208, 2213000, 2438500, 2345417]
mips SMP=4 clock PASS ns [35063334, 23705541, 23891583, 23797250, 23688167]
mips SMP=8 lifecycle PASS ns [21680708, 9538584, 11923333, 14765500, 11212042]
mips SMP=8 sync PASS ns [41803458, 40959083, 41071750, 40916375, 39908625]
mips SMP=8 keys PASS ns [7402125, 9395333, 6981208, 9667459, 8321042]
mips SMP=8 sem PASS ns [67840709, 73966417, 58622292, 55079458, 63693958]
mips SMP=8 clock PASS ns [25291083, 24024375, 25504916, 25469375, 25632041]
mipsel SMP=1 lifecycle PASS ns [17820916, 4101375, 3952916, 3965333, 4057375]
mipsel SMP=1 sync PASS ns [14511917, 3311250, 3245416, 3005875, 2928583]
mipsel SMP=1 keys PASS ns [14188959, 2550000, 2381500, 2493125, 2362208]
mipsel SMP=1 sem PASS ns [13901584, 2192625, 2048500, 2043834, 2161541]
mipsel SMP=1 clock PASS ns [33143500, 21552833, 21733792, 22454542, 22417458]
mipsel SMP=4 lifecycle PASS ns [20913917, 7316292, 7335375, 8528042, 7217041]
mipsel SMP=4 sync PASS ns [15674459, 4713166, 5004208, 4944792, 4997708]
mipsel SMP=4 keys PASS ns [15318416, 3633250, 4712208, 4780250, 4829792]
mipsel SMP=4 sem PASS ns [14747208, 3413000, 2187667, 2257792, 2313583]
mipsel SMP=4 clock PASS ns [35018416, 23559125, 23787000, 25059125, 25001791]
mipsel SMP=8 lifecycle PASS ns [21749250, 11858875, 13336584, 10640125, 10396500]
mipsel SMP=8 sync PASS ns [43084500, 42507583, 38359000, 42108917, 41193916]
mipsel SMP=8 keys PASS ns [5637334, 8910458, 9560417, 7002791, 10943792]
mipsel SMP=8 sem PASS ns [74221334, 56652875, 35089625, 30228625, 63635375]
mipsel SMP=8 clock PASS ns [25217250, 24450709, 24142500, 24181333, 24202292]
```

</details>

## 时钟与阻塞期限

从仓库根目录执行 python3 benchmark/minios/thread-life.py --program clock。用 C17 校验四个时间接口的声明，链接各架构 SDK 执行相同的 [C++20 程序](thread-clock.cc)。程序检查时钟读数、分辨率、非法参数、相对与绝对睡眠、过期重试、互斥锁与读锁竞争到期、条件变量超时后持锁、信号量到期及两个正常唤醒。七段 2 ms 等待逐一核对没有提前结束。串口回报实时时钟与单调时钟，宿主端检查实时时钟误差在五秒内，连续两次运行的单调时间至少相隔 14 ms。41 为成功标志。ARMv6 只测单核，其他架构各测单、四、八核，内存均为 8 MiB。下表单位 ns，含串口和程序加载。前六个目标取全套程序运行数据，MIPS 取双目标复测，MIPSel 取独立时钟专项。

| 架构 | 核数 | 五次耗时 ns | 中位数 ns |
|---|---:|---|---:|
| armv6 | 1 | 24608500、22088916、23574916、21945500、21120541 | 22088916 |
| armv7 | 1 | 25195542、23403000、23141166、22026667、23068292 | 23141166 |
| armv7 | 4 | 44600459、65059541、26428875、28599667、28606750 | 28606750 |
| armv7 | 8 | 24842875、25676709、25381792、25890917、26733583 | 25676709 |
| armv7-thumb | 1 | 22662834、21591292、21162209、21290583、21404792 | 21404792 |
| armv7-thumb | 4 | 23978458、23803875、22865667、22596584、22193917 | 22865667 |
| armv7-thumb | 8 | 24101792、26048083、25020416、25030041、25718458 | 25030041 |
| arm64 | 1 | 23342375、21802750、21419458、21577834、21480875 | 21577834 |
| arm64 | 4 | 35744000、31546500、31369125、31324250、32046458 | 31546500 |
| arm64 | 8 | 36334208、33668125、34698125、34720000、58975375 | 34720000 |
| x86 | 1 | 31194542、26689750、27260208、25806250、26323041 | 26689750 |
| x86 | 4 | 31704416、29266958、29195916、26756792、30513625 | 29266958 |
| x86 | 8 | 32656583、42320541、42021541、47743250、30653500 | 42021541 |
| x64 | 1 | 27688334、24091542、24098958、23320709、23876541 | 24091542 |
| x64 | 4 | 30605667、26732625、36985209、57966667、54878292 | 36985209 |
| x64 | 8 | 32455417、36367250、35370334、25353958、24146292 | 32455417 |
| mips | 1 | 33746167、22874959、22230750、21857167、23043334 | 22874959 |
| mips | 4 | 39132625、27869500、26729291、29390250、26451542 | 27869500 |
| mips | 8 | 27667500、26630792、26328625、26061292、26017417 | 26328625 |
| mipsel | 1 | 39140084、27124083、30023250、29736791、23563708 | 29736791 |
| mipsel | 4 | 35297125、27545166、29278375、32422958、29974750 | 29974750 |
| mipsel | 8 | 34908625、31009625、32080833、34206000、28023583 | 32080833 |

执行 python3 benchmark/minios/thread-life.py --wrap，在单核 Malta 连续两次运行之间空闲 29 秒。160 MHz 的 32 位 CP0 Count 约 26.84 秒回绕一次，检查差值在 28 至 32 秒内。两次启动间的差值包含第一次运行的耗时。

- mips 单调时间差 29041908000 ns。
- mipsel 单调时间差 29029105000 ns。

[共用静态程序](resource-cycle.cc)每批 64 次读取单调时间并用刚读取的时间作绝对睡眠期限，五轮取中位数。clock-expired 在单、四、八核的基准内核耗时均约 1.3 ms，MiniOS 为 3.6 至 3.8 µs。该比值只反映已到期请求。未来期限的实际阻塞、唤醒精度和其他架构均不适用该比值。独立对照与部分编译、模拟器任务并行进行，宿主机争用可能影响样本。后续调整限于前台架构的计数器和期限选择，AArch64 计时与对照负载未变。

## 无名信号量与公开限值

在仓库根目录运行 make -C components/minios thread-check 或仅执行 python3 benchmark/minios/thread-life.py --program sem。C17 [编译用例](thread-headers.h)检查 13 个签名、整数范围、公开限值和 sem_t 大小。[C++20 程序](thread-sem.cc)先验证非法初值、溢出、销毁重用、空计数、过期和错误时钟，再执行八轮四线程令牌传递。每轮先等待一个应答再发送三个令牌，校验每个读者的回传值和最终计数。状态 40 表示完成。八架构在 8 MiB 下各配置五次，ARMv6 仅单核。时间包含串口、启动、校验和退出，单位 ns。调度修改后的首批运行在 MIPS 八核生命周期测试触发看门狗，和整机回归同时进行的第二批 MIPS 复测也返回 124。下表采用前六个目标的首批数据和 MIPS、MIPSel 独立重跑的结果。四组程序合计 440 次成功，未把两次中断计入成功数。

| 架构 | 核数 | 五次耗时 ns | 中位数 ns |
|---|---:|---|---:|
| armv6 | 1 | 3456000、2150541、1891125、1802542、1852458 | 1891125 |
| armv7 | 1 | 4802833、3412958、3100000、2436958、2829375 | 3100000 |
| armv7 | 4 | 6994958、5525542、5633458、5512916、4904458 | 5525542 |
| armv7 | 8 | 9896833、7324875、6529250、9695291、10995625 | 9695291 |
| armv7-thumb | 1 | 3551250、2463125、2137417、2247666、2135709 | 2247666 |
| armv7-thumb | 4 | 12449083、8479791、8449000、8268542、8388250 | 8449000 |
| armv7-thumb | 8 | 22268458、13945958、12803250、12395167、12344916 | 12803250 |
| arm64 | 1 | 5670833、3060083、3029792、3449750、3085375 | 3085375 |
| arm64 | 4 | 11355625、7465292、7720833、7739167、6859917 | 7720833 |
| arm64 | 8 | 11500833、9688333、10618834、9247833、10379166 | 10379166 |
| x86 | 1 | 3993542、2641625、2560250、2535334、2486250 | 2560250 |
| x86 | 4 | 5247709、4129209、4494250、4391625、4127709 | 4391625 |
| x86 | 8 | 5437500、5470833、5833459、5598459、5664750 | 5598459 |
| x64 | 1 | 3546792、2097708、1954916、1868583、1908333 | 1954916 |
| x64 | 4 | 5094625、3740667、3684667、3632541、3603125 | 3684667 |
| x64 | 8 | 7559750、6110125、6196958、6201500、5941125 | 6196958 |
| mips | 1 | 13602958、2147042、2222375、2099500、2101208 | 2147042 |
| mips | 4 | 14669833、3247125、2231459、2161250、2173125 | 2231459 |
| mips | 8 | 50206250、47760750、39603958、73849542、9647959 | 47760750 |
| mipsel | 1 | 13512250、2175416、2083083、2079166、2050417 | 2083083 |
| mipsel | 4 | 14933042、3508917、2223167、2147541、2195333 | 2223167 |
| mipsel | 8 | 63712167、9700292、51052250、68658083、27426125 | 51052250 |

原生信号量在 32 位目标使用高位唤醒标记，唤醒后的工作线程通过原子操作竞争已发布的令牌。64 位目标使用一个原子字保存等待数和可用数。无名信号量的进程共享、正值绝对期限阻塞等待与取消在前台目标仍有缺口。AArch64 共用静态程序的 semaphore-roundtrip 单核、四核、八核分别为 1.17×、1.18×、1.19×。程序使用自带的信号量库，仅能比较内核等待路径。该对照在公开头文件及前台调度修订前运行，修订未改变 AArch64 的静态程序或其内核等待实现。测量时另有编译和模拟器任务，数据不适用于实机推断。

### 八核工作线程覆盖

[复测程序](worker-coverage.py)在八核、8 MiB 下交替运行 parallel 和 compute，每个程序创建六个工作线程，各做八次计算与让出，核对结果、完成次数、CPU 位图以及退出后的空闲页数。最初整机回归 ARMv7 Thumb compute 一次返回 75。补充位图诊断后，按下面两条命令同时启动两个进程，另以第一条命令改为 200 轮进行非配对检查。表内记录成功样本的串口耗时中位数，单位 ns，失败独立列出。

```sh
python3 benchmark/minios/worker-coverage.py armv7 armv7-thumb --rounds 500
python3 benchmark/minios/worker-coverage.py armv7-thumb armv7 --rounds 500
```

| 轮次 | 架构 | 负载 | 成功 | 总数 | 中位数 ns |
|---|---|---|---:|---:|---:|
| 修改前单组 | armv7 | parallel | 200 | 200 | 2262166.5 |
| 修改前单组 | armv7 | compute | 200 | 200 | 4585979.0 |
| 修改前单组 | armv7-thumb | parallel | 200 | 200 | 2171916.5 |
| 修改前单组 | armv7-thumb | compute | 200 | 200 | 4473812.5 |
| 修改前并发 A | armv7 | parallel | 499 | 500 | 2741167 |
| 修改前并发 A | armv7 | compute | 500 | 500 | 5235999.5 |
| 修改前并发 A | armv7-thumb | parallel | 500 | 500 | 2663791.5 |
| 修改前并发 A | armv7-thumb | compute | 498 | 500 | 5130167.0 |
| 修改前并发 B | armv7-thumb | parallel | 500 | 500 | 2672250.0 |
| 修改前并发 B | armv7-thumb | compute | 500 | 500 | 5217792.0 |
| 修改前并发 B | armv7 | parallel | 499 | 500 | 2713792 |
| 修改前并发 B | armv7 | compute | 500 | 500 | 5182896.0 |
| 修改后并发 A | armv7 | parallel | 499 | 500 | 4939000 |
| 修改后并发 A | armv7 | compute | 498 | 500 | 12327687.5 |
| 修改后并发 A | armv7-thumb | parallel | 500 | 500 | 4567812.5 |
| 修改后并发 A | armv7-thumb | compute | 499 | 500 | 12353167 |
| 修改后并发 B | armv7-thumb | parallel | 500 | 500 | 4914292.0 |
| 修改后并发 B | armv7-thumb | compute | 500 | 500 | 12353229.5 |
| 修改后并发 B | armv7 | parallel | 500 | 500 | 4726687.5 |
| 修改后并发 B | armv7 | compute | 500 | 500 | 12430270.5 |
| 修改后单组 | armv7 | parallel | 200 | 200 | 2392687.5 |
| 修改后单组 | armv7 | compute | 200 | 200 | 5090854.5 |
| 修改后单组 | armv7-thumb | parallel | 200 | 200 | 2592229.5 |
| 修改后单组 | armv7-thumb | compute | 200 | 200 | 5287437.0 |

修改前并发 A 的 ARMv7 parallel 第 69 轮位图 fb，Thumb compute 第 465、470 轮分别为 f7、fb。并发 B 的 ARMv7 parallel 第 261 轮为 bf。轮号从 0 起计。返回 75 的四次均完成了六个线程，但采样点未覆盖全部 CPU。调度器改为先找可运行线程，再轮转选择空闲核心，避免在无任务时消耗轮次。修改后并发 A 的 ARMv7 compute 第 165、369 轮、parallel 第 487 轮和 Thumb compute 第 209 轮返回 124，未调大看门狗。修改后两组并发 3996/4000 通过，单组 800/800 通过。未证明高负载下的超时已经解决，也不能从这一轮推断性能改善。

## 线程特定数据与系统配置

从仓库根目录运行 python3 benchmark/minios/thread-life.py --program keys，在 8 MiB 下编译并运行相同的 [C++20 原生程序](thread-keys.cc)。本轮同时运行生命周期、同步和线程键三组程序，22 种配置各五次，330 次通过。下表只记录线程键组的端到端耗时，含串口请求、程序装载、系统配置查询、两轮 128 键耗尽和回收、四线程并发创建和跨线程替换、退出清理及析构内重建。程序以 39 标记成功。ARMv6 仅单核。

线程键绑定由原生 SDK 执行，静态 musl 自带线程库，无法通过相同静态程序直接比较这项实现。该轮 51 项内核负载为独立回归，未增加线程键倍数。部分编译及 QEMU 测试同时运行，宿主机争用可能影响尾部样本。使用 llvm-nm -S 查看各目标 user/pthread-local.o 的 g_slots、g_values 和 g_tags，前台 32 位合计 9216 字节，x64 合计 18432 字节。默认启动包各架构大小均与前轮一致。

全架构整机回归首次七个通过。ARMv7 八核在迁移后的 parallel 返回 75，表示完成线程数或 CPU 位图检查失败。相同命令追加 armv7 单独复测通过，包括八核 20 轮故障和复用，未确定首次失败的原因。

| 架构 | 核数 | 五次耗时 ns | 中位数 ns |
|---|---:|---|---:|
| armv6 | 1 | 20178958、4776292、3583917、4963583、5259084 | 4963583 |
| armv7 | 1 | 8007541、5579750、5652583、5688833、5833750 | 5688833 |
| armv7 | 4 | 11129084、9060500、8399500、7698417、7800459 | 8399500 |
| armv7 | 8 | 12880500、13428209、10513875、10463625、12473459 | 12473459 |
| armv7-thumb | 1 | 8054291、5650375、5212625、5869000、5314209 | 5650375 |
| armv7-thumb | 4 | 11970375、9960459、8643541、5758666、9506000 | 9506000 |
| armv7-thumb | 8 | 5933667、5654208、5342250、5620750、5353000 | 5620750 |
| arm64 | 1 | 6642042、4070708、4080292、3847084、3933250 | 4070708 |
| arm64 | 4 | 12543042、11947917、8481250、11015500、10175792 | 11015500 |
| arm64 | 8 | 23622000、20267500、18392791、20335125、23431750 | 20335125 |
| x86 | 1 | 8789500、4751667、6619334、6234167、4873500 | 6234167 |
| x86 | 4 | 11034875、9691625、9047958、9694834、9478542 | 9691625 |
| x86 | 8 | 7180542、7201584、6900000、6511583、6666208 | 6900000 |
| x64 | 1 | 5555791、2647667、2402959、4495458、5054333 | 4495458 |
| x64 | 4 | 7075000、4528250、5333541、5123750、5377917 | 5333541 |
| x64 | 8 | 5672250、6996625、7010792、6738208、6221000 | 6738208 |
| mips | 1 | 19176875、12084083、6440500、7206250、5699584 | 7206250 |
| mips | 4 | 19174375、4598291、4513792、4096292、4108458 | 4513792 |
| mips | 8 | 11171958、9367667、8432958、7195916、7975083 | 8432958 |
| mipsel | 1 | 14266292、2673417、2591375、2445541、2477667 | 2591375 |
| mipsel | 4 | 15444042、4864042、5492875、5371375、3948958 | 5371375 |
| mipsel | 8 | 6578500、8606292、5263541、5496208、7381792 | 6578500 |

## 八架构线程同步

在仓库根目录运行 make -C components/minios thread-check。每个架构用 C17 检查 pthread.h，再用 C++20 链接原生 SDK。[同步程序](thread-sync.cc)以四个工作线程竞争同一个初始化对象，检查前一次初始化提前退出后的重试和数据发布。互斥锁保护两个条件变量的谓词，四线程每轮依次经过写入、屏障、读取校验、屏障，共六轮。最后检查串行返回次数、清理次数和连接结果。同步程序以 38 标记成功，避免把默认退出路径当作成功。

[运行脚本](thread-life.py)在 8 MiB 下每个配置分别运行生命周期和同步程序各五次。下表为同步程序的串口往返时间，包含启动和退出。ARMv6 仅单核。前台目标的正值绝对期限、跨进程等待和取消不在通过范围内。

| 架构 | 核数 | 五次耗时 ns | 中位数 ns |
|---|---:|---|---:|
| armv6 | 1 | 3920834、2787125、2395750、2350042、2551500 | 2551500 |
| armv7 | 1 | 3916042、3470875、3237708、3418708、3321125 | 3418708 |
| armv7 | 4 | 6985375、6746875、6668291、6801375、6716667 | 6746875 |
| armv7 | 8 | 7531417、9706417、8777333、8211792、8801625 | 8777333 |
| armv7-thumb | 1 | 3682917、3413125、3106708、2983667、2872750 | 3106708 |
| armv7-thumb | 4 | 5912625、6615917、6400875、6185833、6004334 | 6185833 |
| armv7-thumb | 8 | 9773917、11389125、9668416、9564750、8682375 | 9668416 |
| arm64 | 1 | 5507584、3430167、3132834、3411084、3313167 | 3411084 |
| arm64 | 4 | 10308417、8155917、8164333、8549458、7698750 | 8164333 |
| arm64 | 8 | 13419291、11421875、11267250、10709708、11350542 | 11350542 |
| x86 | 1 | 4348750、3433708、3361750、3511084、3439250 | 3439250 |
| x86 | 4 | 7012000、6404417、6577042、6301958、6563500 | 6563500 |
| x86 | 8 | 6713833、7901250、7892416、7598875、7900666 | 7892416 |
| x64 | 1 | 4310542、3118458、4249875、3162542、3653666 | 3653666 |
| x64 | 4 | 9472750、7050000、8126625、7693667、7862917 | 7862917 |
| x64 | 8 | 7649667、7049917、6885500、7068958、7342333 | 7068958 |
| mips | 1 | 14444375、3117959、3140292、3022875、3056625 | 3117959 |
| mips | 4 | 16868334、6111459、6870916、7127292、6596209 | 6870916 |
| mips | 8 | 30530000、26906458、31147792、30601166、32203083 | 30601166 |
| mipsel | 1 | 14646333、3522916、3630792、3630625、3620500 | 3630625 |
| mipsel | 4 | 17692042、6402750、7859459、6884084、9130792 | 7859459 |
| mipsel | 8 | 34671250、41923334、7416708、40945958、22412833 | 34671250 |

[静态程序](resource-cycle.cc)的 condition-handoff 由两个线程分别提交和确认序号。每批 32 次，排除创建、预热和回收。AArch64 单核、四核、八核耗时比分别为 3.65×、4.03×、6.31×。此对照通过同一个静态 ELF 测量内核等待和唤醒，不能代替原生 SDK 语义测试或其他架构的对照。首轮与编译和模拟器任务重叠，三项为 3.53×、4.59×、4.98×。该轮数据见线程键扩展前的原始测量。复测期间仍有部分编译和线程测试并行运行，宿主机负载可能影响结果。

## 线程生命周期与属性

从仓库根目录执行 make -C components/minios thread-check。[脚本](thread-life.py)用 C17 检查头文件，链接各架构静态库，在 8 MiB QEMU 上每种配置运行五次相同的 [C++20 程序](thread-life.cc)。ARMv6 为单核，其他七个目标分别为单核、四核和八核。程序核对启动核数。每次计时包含串口请求、程序启动、属性验证、嵌套创建、两轮逆序回收、18 次分离、并发目录读取和最终退出。AArch64 通过 Shell 执行，其他目标由控制台直接运行。不同架构的栈容量和读线程数不同，时间仅供各自回归。

[目录用例](directory-threads.cc)由前台四个读者或 AArch64 八个读者共享目录流。比较串行和并行读取的节点号及最终游标，同时检查错误缓冲区不推进游标、跨线程工作目录和替换文件的可见性。初始线程先退出，最后一个工作线程成功收集初始线程的结果后才发出约定状态。前台在栈窗口满时收集已经退出的分离线程并重新查找空槽。

上一轮[共用负载](resource-cycle.cc)增加 thread-detach。两边运行相同静态 ELF，创建后由调用方分离仍在等待的线程，经信号量释放工作线程并收到确认。每批八次，五批取中位数。确认只表明工作线程已到达返回之前，不保证异步销毁完成。AArch64 单核、四核、八核比值依次为 0.48×、0.49×、0.71×，均慢于基准。静态程序使用其自带的线程库，不能据此推算七个前台目标的性能。测量期间另有编译与 QEMU 任务，尤其八核存在离群值。

| 架构 | 核数 | 五次耗时 ns | 中位数 ns |
|---|---:|---|---:|
| armv6 | 1 | 7159875、4278334、4168333、3893250、3855958 | 4168333 |
| armv7 | 1 | 7137708、4934083、4787708、4901750、4642334 | 4901750 |
| armv7 | 4 | 10625750、8931042、8713667、8320291、9373584 | 8931042 |
| armv7 | 8 | 15500625、15792958、13524333、13061958、13138917 | 13524333 |
| armv7-thumb | 1 | 6614166、4499209、4089083、4252666、4062417 | 4252666 |
| armv7-thumb | 4 | 11425083、9067583、9924125、8637958、8384625 | 9067583 |
| armv7-thumb | 8 | 13264417、13309833、12740542、13407000、12828292 | 13264417 |
| arm64 | 1 | 11292000、6745583、6922458、6819667、7197958 | 6922458 |
| arm64 | 4 | 34159875、32798917、30572000、28446417、30824417 | 30824417 |
| arm64 | 8 | 44802000、34177000、28280917、27563416、25156125 | 28280917 |
| x86 | 1 | 7713917、4962708、4731292、4707791、4614083 | 4731292 |
| x86 | 4 | 10760083、8282042、7527542、7587042、7932625 | 7932625 |
| x86 | 8 | 10511625、10636792、9276542、9856208、10050208 | 10050208 |
| x64 | 1 | 13394333、5743625、4317833、5810000、4711542 | 5743625 |
| x64 | 4 | 9817125、6831125、6329125、7760458、6925458 | 6925458 |
| x64 | 8 | 10883750、11168166、10554584、11617041、12080791 | 11168166 |
| mips | 1 | 17376250、4765625、4243625、4130250、5318000 | 4765625 |
| mips | 4 | 26345500、11025958、8986292、10891417、9676875 | 10891417 |
| mips | 8 | 20388959、10367834、11918167、12800917、11126667 | 11918167 |
| mipsel | 1 | 19299458、8244916、8241167、8017416、7866333 | 8241167 |
| mipsel | 4 | 21291375、10088458、9712916、8536209、10922041 | 10088458 |
| mipsel | 8 | 17178042、9868625、55483333、10218333、10982500 | 10982500 |

最初 MIPS 和 MIPSel 八核在 run threads 触发看门狗，MIPS 合并目录测试也超时。轮询改动后 MIPS 一批 40 次有 1 次状态 124。尝试跨调度复用比较器时两种字节序共 160 次中有 4 次超时，已撤回该试验。改为主动让出时只取回已停止的工作核后，原时限下每个目标两批各 40 次未超时。随后回归中仍出现过 MIPS 串口等待超时、x64 远端故障测试返回 124，以及 ARMv7 分离后容量暂未恢复。最终版又增加比较器错过时限的检查和栈耗尽前回收。以下四批数据来自这两处补充前，只反映调度改动，不能断言偶发超时已消除。

- mips 八核，中位数 13521.0 µs，最大 22764 µs。原始耗时 µs [15188, 13820, 14366, 10783, 11489, 14250, 12062, 15082, 19714, 14873, 11967, 15394, 13342, 18266, 21286, 11837, 15195, 13528, 11372, 12743, 21874, 12176, 10944, 10822, 15261, 14180, 11981, 13514, 12411, 12806, 11367, 10953, 14751, 12815, 14649, 19936, 22764, 13167, 16129, 13086]。
- mips 八核，中位数 17193.0 µs，最大 25516 µs。原始耗时 µs [17178, 19303, 16423, 20764, 18955, 14560, 16896, 14984, 15068, 23558, 16512, 15517, 17474, 13326, 15577, 21572, 19803, 24494, 12301, 24434, 12044, 20893, 19594, 22929, 22768, 17001, 18443, 17208, 18386, 13886, 22079, 16922, 15130, 18580, 14182, 11666, 21165, 11217, 25516, 14105]。
- mipsel 八核，中位数 16073.0 µs，最大 35847 µs。原始耗时 µs [26978, 15744, 35847, 30124, 14614, 17953, 13238, 12214, 26028, 14877, 17309, 15269, 14499, 14563, 20427, 15283, 14411, 15382, 21282, 27546, 14546, 19465, 16604, 22677, 19425, 15112, 13138, 14992, 18652, 14100, 21818, 23368, 14853, 22075, 11414, 16402, 23250, 17585, 15586, 13861]。
- mipsel 八核，中位数 13223.5 µs，最大 26793 µs。原始耗时 µs [19824, 13413, 18747, 11607, 24938, 19791, 20146, 14910, 20252, 13610, 12606, 15043, 12010, 11332, 10744, 14991, 18031, 11157, 10462, 12801, 13212, 10547, 15877, 11178, 17492, 26793, 11144, 10993, 12539, 11142, 13235, 16277, 11967, 13546, 11592, 12592, 17368, 10798, 12051, 21558]。

复测时保留相同看门狗时限和断言。第二轮 22 组再次全部通过。最终整机测试中六个多核前台目标在八核下各完成 20 次故障和复用循环，未再次触发上述失败。此前的异常仍需长期复测。

| 架构 | 核数 | 第二轮五次耗时 ns | 中位数 ns |
|---|---:|---|---:|
| armv6 | 1 | 6928583、4068459、4082208、6854459、3784834 | 4082208 |
| armv7 | 1 | 7052125、4955542、4688291、4570291、4816333 | 4816333 |
| armv7 | 4 | 9719208、8370875、8380417、8045875、8302833 | 8370875 |
| armv7 | 8 | 12399917、26370375、15925250、13364708、14047583 | 14047583 |
| armv7-thumb | 1 | 6865250、4321625、4209500、4128042、4218041 | 4218041 |
| armv7-thumb | 4 | 11853125、10527125、11307000、10912208、10288584 | 10912208 |
| armv7-thumb | 8 | 12105292、13230542、14223459、14118250、14684458 | 14118250 |
| arm64 | 1 | 11259417、6947375、7063583、7497583、6864000 | 7063583 |
| arm64 | 4 | 25079500、22834125、20182625、20173500、19840291 | 20182625 |
| arm64 | 8 | 28292250、25091291、25714209、27030209、26119000 | 26119000 |
| x86 | 1 | 7613250、4789958、4658666、4629792、4835750 | 4789958 |
| x86 | 4 | 12807583、9420541、9273875、7324417、8108375 | 9273875 |
| x86 | 8 | 10119125、10276458、9620584、9364833、9595875 | 9620584 |
| x64 | 1 | 6819584、3602542、3548583、4100916、4056167 | 4056167 |
| x64 | 4 | 9396959、6625500、6479000、6122417、7057666 | 6625500 |
| x64 | 8 | 9706083、8573167、8725083、8686958、8749125 | 8725083 |
| mips | 1 | 17178250、4185250、3937291、4309334、4119250 | 4185250 |
| mips | 4 | 23962375、7770333、10443375、9765291、8083417 | 9765291 |
| mips | 8 | 72765167、10417792、9136417、12730917、10213500 | 10417792 |
| mipsel | 1 | 16920583、4033500、3966917、4024167、3939166 | 4024167 |
| mipsel | 4 | 20510167、9294000、7867167、7756458、8888792 | 8888792 |
| mipsel | 8 | 15741833、14736791、12423250、11159708、10857042 | 12423250 |

## Shell 退出状态

运行 python3 benchmark/minios/posix-conformance.py。AArch64 QEMU 8 MiB 下的[交互测试](smoke.py)按顺序传入 0、1、42、127、255。下表各项为启动一次 sh -c、退出并用 echo 读取两种状态展开的耗时，包含串口往返。不是单个系统调用基准。另验证脚本退出、管道、错误状态和引号。控制台显示编码后的等待状态，因此退出码 99 对应 25344。

| vCPU | 0（ns） | 1（ns） | 42（ns） | 127（ns） | 255（ns） |
|---|---:|---:|---:|---:|---:|
| 1 | 2188458 | 2047333 | 1882500 | 1834542 | 1926541 |
| 4 | 3129292 | 2600583 | 2546667 | 2735250 | 2761667 |

发行包中 sh.elf 的 SHA256 为 74d4a024c0caf8e1c8b7433507b0f4d27bfb2b06583bbba862035362c0efd690。内核对照在修改 Shell 前启动，独立运行相同静态程序，未对 Shell 性能计分。

## 字符分类与整数转换

从仓库根目录运行 make -C components/minios string-check。单核 8 MiB QEMU 下，每次命令重复 32 轮[字符、整数和字符串检查](string-check.cc)，每个目标执行五次。覆盖所有字节、EOF、2 至 36 进制、自动识别、正负号、无转换、溢出后扫描到末尾、errno 和返回指针。时间含程序启动和既有字符串用例，无法直接从两轮差值推算单次转换成本。

[独立整数测试](integer-oracle.cc)在宿主机将已知数值逆向编码为混合大小写数字，对每个进制使用 2048 个幅值与两种符号，共 143360 组输入。逐一检查 strtoll 和 strtoull 的值、停止位置和 errno，UBSan 通过。八架构[线程测试](rename-parity.h)同时触发写线程溢出和读线程成功转换，跨让出检查各自的错误指示器。首轮前台回归因测试改写调用方的 errno 标记报状态 40，修正测试以恢复写线程原值后七个前台目标均通过，AArch64 通过单核和四核 POSIX 子集。

共用静态 ELF 自带运行库，不能用它直接比较这批用户态函数。下方内核对照独立计分。

| 目标 | 五次耗时 ns | 中位数 ns |
|---|---|---:|
| armv6 | 6639583、7432625、6899542、6810333、6757625 | 6810333 |
| armv7 | 6749583、8913291、8928291、8687042、8581208 | 8687042 |
| armv7-thumb | 7750209、9795333、9005375、8860208、8744875 | 8860208 |
| arm64 | 7362875、6627500、6779791、6698834、6630125 | 6698834 |
| x86 | 7687000、9773000、9461625、9578208、9423625 | 9461625 |
| x64 | 7085125、8024666、7923708、7796959、7699208 | 7796959 |
| mips | 16418750、7452083、7474584、7327625、7410833 | 7452083 |
| mipsel | 16953000、7905459、7950000、8046333、8003084 | 8003084 |

## 字符串与内存接口

从仓库根目录执行 make -C components/minios string-check。[八架构测试](string-check.py)先以 C17 检查头文件，再于单核 8 MiB QEMU 内各运行五次[用户程序](string-check.cc)。每次循环 32 轮，覆盖重叠移动、二进制搜索、截断、填充、分词和消息。AArch64 还检查字符串分配与释放。时间含命令调度和程序启动，不能推算单次调用成本。宿主机 [memmem 对照](string-oracle.cc)通过 521985 组穷举和 100000 组随机输入及 UBSan。ASan 初始化停滞，未验证。相同静态 ELF 会自带字符串实现，无法借此比较两套运行库。当时的 49 项内核对照独立计分，测量期间存在其他构建任务。

MIPSel 八核执行 run threads 两次触发看门狗。将空闲工作核读取 CP0 Count 的频率降至每 64 次轮询一次，每轮仍检查任务。保持超时上限，MIPS 与 MIPSel 各通过两轮八核回归，每轮含 20 次故障及复用循环。MIPSel 八核另测每批 40 次命令，调整前一次完整批次中位数 21050.5 µs，调整后两批分别为 20430.5 和 21226.5 µs。调整前另有采样中断。尚不能断言消除偶发超时或取得加速。

| 目标 | 五次耗时 ns | 中位数 ns |
|---|---|---:|
| armv6 | 3105708、3000958、2774041、2731334、2838458 | 2838458 |
| armv7 | 3247500、3909250、3881708、3635958、3850125 | 3850125 |
| armv7-thumb | 3443625、4085916、3748333、3664208、3662333 | 3664208 |
| arm64 | 4599625、3550833、3468250、3556084、3518500 | 3550833 |
| x86 | 4195083、4544750、4352375、4470292、4539541 | 4470292 |
| x64 | 3714208、3620833、3475083、3430000、3437583 | 3475083 |
| mips | 13905666、3875709、3804209、3902958、3899417 | 3899417 |
| mipsel | 13647042、3837458、3732458、3670000、3840208 | 3837458 |

## 重命名与替换

[描述符专项](descriptor-parity.h)验证两条独立路径、无效参数回滚、同名操作、覆盖后旧描述符保留原内容及带空格和多字节字符的文件名。[线程专项](rename-parity.h)检查多个线程在替换前后读取同一名称时不出现缺失、零链接或长度倒退。[临时卷程序](tmp-volume.cc)验证工作目录改名、目录描述符跟随、移动子文件、非空目录拒绝、跨卷失败以及前台目标在存储页耗尽时移动文件。

AArch64 的单核和四核数据是 [原生子集](posix-conformance.py) 中的描述符用例，其他目标分别计量前台派生和线程程序。临时卷行包含单核 8 MiB 下整段用户程序和串口命令。首次并行回归时 x86 外置卷程序返回 124，保持原超时设置重跑 [media.py](media.py) 全部 48 组通过。前台目标本轮新增的原生系统调用缺少等价基准程序，不计算逐接口倍数。AArch64 的 49 项共用 ELF 仅作回归，部分轮次与其他构建及 QEMU 任务重叠。

| 目标 | 场景 | 五次耗时 ns | 中位数 ns |
|---|---|---|---:|
| arm64 | 1 核描述符 | 3001008、502000、488000、532000、478000 | 502000 |
| arm64 | 4 核描述符 | 3202000、696000、684000、600992、623008 | 684000 |
| armv6 | 派生 | 4242750、4087334、4308292、4055583、4258000 | 4242750 |
| armv7 | 派生 | 4246750、5422291、5365833、5234167、5503167 | 5365833 |
| armv7-thumb | 派生 | 4580166、5708792、5583459、5559250、5453333 | 5559250 |
| x86 | 派生 | 6107791、7567917、7775459、7707250、7416500 | 7567917 |
| x64 | 派生 | 4941625、5457667、4869959、5560875、5501583 | 5457667 |
| mips | 派生 | 4638958、5252708、5643167、6052167、6071250 | 5643167 |
| mipsel | 派生 | 4672792、5444083、5311375、5481667、5399833 | 5399833 |
| armv6 | 线程 | 7636500、6528375、6518125、6576875、6644667 | 6576875 |
| armv7 | 线程 | 7676458、6852750、6970833、6858375、6843833 | 6858375 |
| armv7-thumb | 线程 | 8053625、6959875、7138125、6928459、6997333 | 6997333 |
| x86 | 线程 | 9935167、8474958、8577000、8350125、8110500 | 8474958 |
| x64 | 线程 | 8570292、7892875、7879250、7763542、8030417 | 7892875 |
| mips | 线程 | 8432084、7168625、7358791、7292583、7280416 | 7292583 |
| mipsel | 线程 | 8307292、7355208、7126000、7371917、7316458 | 7355208 |
| armv6 | 临时卷 | 6832750、3834167、3518958、3550625、3454833 | 3550625 |
| armv7 | 临时卷 | 6758625、5164667、4848833、4713334、4806041 | 4848833 |
| armv7-thumb | 临时卷 | 7055083、5082084、4899708、4955792、4701292 | 4955792 |
| arm64 | 临时卷 | 7881250、3960500、4040916、3838750、3806750 | 3960500 |
| x86 | 临时卷 | 8950250、5965625、5734584、5728875、5725708 | 5734584 |
| x64 | 临时卷 | 7753167、4242542、4144625、4009125、4169167 | 4169167 |
| mips | 临时卷 | 17925417、5257250、5336416、5330666、5162958 | 5330666 |
| mipsel | 临时卷 | 17776375、5237875、5258000、5086708、5260958 | 5258000 |

## 进程工作目录

[派生测试](descriptor-parity.h)验证 chdir、fchdir、getcwd 的失败回滚和父子独立工作目录。AArch64 的单核与四核结果来自 [原生子集](posix-conformance.py) 的描述符测试，其余目标测量包含命令、派生和回收的整个前台程序。[线程测试](foreground.cc)让已有的三个工作线程观察主线程的目录变更，计时包括抢占和回收。[临时卷测试](tmp-volume.cc)通过跨页缓冲区核对路径，在关闭目录描述符后核对挂载占用，使用相对路径切换目录并创建文件。八架构存储回归在单核 8 MiB 下完成全部 48 组。

计量范围不同，各行不能直接比较。新增代码运行在七个前台架构，没有相同 ABI 的基准工作目录负载。AArch64 沿用已有内核实现，当时的 49 项共用 ELF 仅作为回归。测试与其他构建和 QEMU 活动有重叠。

| 目标 | 场景 | 五次耗时 ns | 中位数 ns |
|---|---|---|---:|
| arm64 | 1 核描述符 | 2546000、444000、446992、434000、413008 | 444000 |
| arm64 | 4 核描述符 | 2632992、510000、504000、504992、492000 | 504992 |
| armv6 | 派生 | 4040583、3579583、3573459、3490750、3452583 | 3573459 |
| armv7 | 派生 | 3877625、4702459、4644375、4707834、4564792 | 4644375 |
| armv7-thumb | 派生 | 3887000、4566584、4688125、4915375、4807334 | 4688125 |
| x86 | 派生 | 4877083、5736791、5638291、5673500、5597750 | 5638291 |
| x64 | 派生 | 3929500、3972375、4010584、3943584、3976625 | 3972375 |
| mips | 派生 | 4200041、4786541、4641625、4699958、4677458 | 4677458 |
| mipsel | 派生 | 4181875、4747167、4652709、4742542、4649333 | 4652709 |
| armv6 | 线程 | 7229375、7062333、7056417、7050708、7086208 | 7062333 |
| armv7 | 线程 | 7762792、7229083、7349458、7276458、7338458 | 7338458 |
| armv7-thumb | 线程 | 7959208、7291000、7321834、7216375、7262875 | 7291000 |
| x86 | 线程 | 7545583、7075041、8345334、6966459、7057000 | 7075041 |
| x64 | 线程 | 8531792、6849750、6909208、6782792、6813208 | 6849750 |
| mips | 线程 | 8852000、6834667、6787375、6831042、6831625 | 6831625 |
| mipsel | 线程 | 7320708、8157958、6875875、6828250、6821958 | 6875875 |
| armv6 | 临时卷 | 6124875、3527042、3230916、3120667、3278458 | 3278458 |
| armv7 | 临时卷 | 6114792、4846500、4572500、4624959、4465875 | 4624959 |
| armv7-thumb | 临时卷 | 6375125、4272667、4821625、4200792、3932375 | 4272667 |
| arm64 | 临时卷 | 7876125、3696166、3592875、3536625、3496708 | 3592875 |
| x86 | 临时卷 | 7941041、4760375、4684958、4650667、4921375 | 4760375 |
| x64 | 临时卷 | 7070542、3729792、3706666、3677250、3667333 | 3706666 |
| mips | 临时卷 | 17043958、4560625、4540333、4454417、4506750 | 4540333 |
| mipsel | 临时卷 | 17470000、4734875、4937291、4682667、4575709 | 4734875 |

## 目录流与游标

[八架构存储程序](tmp-volume.cc)检查目录流接管和释放、错误回滚、独立缓冲、可恢复的游标、末尾返回值和只读系统卷。七个前台目标还会占满 32 个目录流槽，验证失败后仍可使用原描述符并回收全部槽。下表由 [media.py](media.py) 在单核 8 MiB QEMU 中运行临时卷用例，计入串口、启动和其余临时卷操作。首次并行回归时 x64 外置卷程序返回 124。保持看门狗设置，独立重跑全部 48 组均通过，每组五次。

[并发程序](directory-threads.cc)在 AArch64 单核和四核验证八个线程分别提供缓冲区并读取同一目录。原生目录调用缺少同 ABI 的基准程序，不给出逐接口加速比。当时的 49 项静态 ELF 对照测量了本轮内核游标变更，未覆盖后续用户库的 readdir_r 封装。部分轮次同时进行交叉编译及其他 QEMU 测试，存在宿主调度噪声。

| 目标 | tmpfs 五轮耗时 ns | 中位数 ns |
|---|---|---:|
| armv6 | 5843125、3053666、2766000、2849708、2824709 | 2849708 |
| armv7 | 5369833、3830667、3729125、3669208、3624500 | 3729125 |
| armv7-thumb | 5494084、3763541、3551167、3422709、3496667 | 3551167 |
| arm64 | 6820209、3048917、3115250、3061583、2900291 | 3061583 |
| x86 | 7408458、4176916、4118042、4276625、4157834 | 4176916 |
| x64 | 5959291、3065875、2936542、2853541、2933750 | 2936542 |
| mips | 16173833、3946584、3837792、3850417、3742041 | 3850417 |
| mipsel | 16094916、3843291、3846708、3801375、3877333 | 3846708 |

## 文件属性与目录描述符

[原生程序](descriptor-parity.h)通过根目录描述符创建文件，核对路径和打开对象的类型、权限、设备号、节点号及字节数。验证绝对路径忽略无效目录描述符、相对路径拒绝普通文件和无效描述符、错误标志及无效目的地址。移除名字后保留打开文件，使用原名称重新创建时旧文件与新文件独立。

前八行在 AArch64 计量描述符专项，其他目标计量完整派生程序。其余行来自 [media.py](media.py)，使用 QEMU 单核 8 MiB，计入串口命令和程序启动。[tmpfs](tmp-volume.cc) 覆盖普通目录、非空删除错误、目录占用、跨页状态写入以及卸载回收。[外置卷](media-file.cc) 在原有读写回验上增加 stat、lstat 与 fstat 核对。七个前台目标仍依赖宿主扇区转发。五次耗时和中位数的单位为 ns。

新增调用使用各自的原生 ABI，外置盘格式、挂载方式及目录能力不同，未获得与基准系统同条件的逐接口倍数。当时的 49 项静态 ELF 测试只衡量已有共用负载，测量中有交叉构建和专项测试，未隔离宿主调度噪声。

| 目标 | 场景 | 五轮耗时 ns | 中位数 ns |
|---|---|---|---:|
| arm64 | 描述符 | 2540992、630992、630000、661008、626000 | 630992 |
| armv6 | 派生 | 3423666、3118958、3095416、3081750、3197875 | 3118958 |
| armv7 | 派生 | 3555000、4120917、4030084、4002833、4066375 | 4030084 |
| armv7-thumb | 派生 | 3490417、3894792、3991667、3977291、3916750 | 3916750 |
| x86 | 派生 | 4590583、5225417、5371500、5027167、5057125 | 5057125 |
| x64 | 派生 | 3758792、3628167、3651916、3465708、3566125 | 3628167 |
| mips | 派生 | 3835792、4066000、4039875、4114291、4118334 | 4066000 |
| mipsel | 派生 | 3728959、3992458、4075833、3962375、3950292 | 3962375 |
| armv6 | tmpfs | 4505083、1535417、1326125、1305709、1224542 | 1326125 |
| armv6 | ext2 | 11592542、8909917、8675250、8554000、8529833 | 8675250 |
| armv6 | exfat | 9714000、6949250、6676250、6543083、6565583 | 6676250 |
| armv6 | exfat-chain | 10659375、8275125、7506209、7762959、7784500 | 7784500 |
| armv6 | ext4 | 11129709、8172958、7940375、7840083、7876166 | 7940375 |
| armv6 | fat32 | 6812625、4028834、3680292、3753459、3672416 | 3753459 |
| armv7 | tmpfs | 4253042、1780709、1616459、1406959、1461417 | 1616459 |
| armv7 | ext2 | 11900625、9044791、8703417、8680666、8563292 | 8703417 |
| armv7 | exfat | 9716625、7084250、6737292、6585875、6622041 | 6737292 |
| armv7 | exfat-chain | 10273208、7701334、7439334、7438833、7411958 | 7439334 |
| armv7 | ext4 | 10888583、8388250、7964333、7950666、7934375 | 7964333 |
| armv7 | fat32 | 6531917、4053458、3904625、3779541、3742375 | 3904625 |
| armv7-thumb | tmpfs | 4354375、1568625、1424416、1286416、1265583 | 1424416 |
| armv7-thumb | ext2 | 11924959、8911583、8683541、8600417、8524583 | 8683541 |
| armv7-thumb | exfat | 9520375、7012375、6625792、6572417、6542292 | 6625792 |
| armv7-thumb | exfat-chain | 10696584、7549250、7519958、7340167、7371750 | 7519958 |
| armv7-thumb | ext4 | 11076958、8164917、7920875、7952959、7818709 | 7952959 |
| armv7-thumb | fat32 | 6677041、3909083、3804042、3710250、3717292 | 3804042 |
| arm64 | tmpfs | 5780125、2364792、2326833、2276083、2155542 | 2326833 |
| arm64 | ext2 | 7210625、3129709、3080959、3156542、3045625 | 3129709 |
| arm64 | exfat | 6936625、2910042、2656042、2729125、2778208 | 2778208 |
| arm64 | exfat-chain | 6977792、3054250、2900542、2899167、2873375 | 2900542 |
| arm64 | ext4 | 6981250、3071792、2933833、2905292、2888541 | 2933833 |
| arm64 | fat32 | 5892333、2141125、2190667、2257291、2171375 | 2190667 |
| x86 | tmpfs | 5629541、2068000、2011042、2104916、2107334 | 2104916 |
| x86 | ext2 | 12566625、9144542、9099000、9212083、8865375 | 9144542 |
| x86 | exfat | 10263041、7202334、6845375、6950875、6848792 | 6950875 |
| x86 | exfat-chain | 11569500、7920167、7880167、7763834、7928500 | 7920167 |
| x86 | ext4 | 11751625、8217500、8356875、8322500、8413333 | 8356875 |
| x86 | fat32 | 7489583、4136916、4208958、4133041、4120042 | 4136916 |
| x64 | tmpfs | 5027583、1721291、1601333、1739209、1660709 | 1721291 |
| x64 | ext2 | 11857709、8918292、8923458、8710208、8757958 | 8918292 |
| x64 | exfat | 9910709、6969042、6742292、6775875、6730000 | 6775875 |
| x64 | exfat-chain | 10810583、8258750、7616334、7653583、7596667 | 7653583 |
| x64 | ext4 | 11421708、8381625、8079083、8045375、8038375 | 8079083 |
| x64 | fat32 | 7160334、4334959、3982500、3898416、3875833 | 3982500 |
| mips | tmpfs | 14914666、1758250、1655667、1687958、1625584 | 1687958 |
| mips | ext2 | 22178209、8806625、8860792、9047167、8872959 | 8872959 |
| mips | exfat | 20358542、7026334、6766042、6893458、6834916 | 6893458 |
| mips | exfat-chain | 21023541、7719083、7583875、7644000、7716958 | 7716958 |
| mips | ext4 | 21683709、8335000、8185750、8100791、8140416 | 8185750 |
| mips | fat32 | 16920709、4098709、3977792、3935459、3970000 | 3977792 |
| mipsel | tmpfs | 14655833、1853291、1796791、1705166、1616000 | 1796791 |
| mipsel | ext2 | 21896000、8891709、8905625、8816667、8772959 | 8891709 |
| mipsel | exfat | 20078583、6987375、6888250、6789209、6824750 | 6888250 |
| mipsel | exfat-chain | 20975375、7705834、7767666、7531959、7590083 | 7705834 |
| mipsel | ext4 | 21479167、8512292、8080417、8047916、8122292 | 8122292 |
| mipsel | fat32 | 17269417、4079875、3976583、4004584、4058959 | 4058959 |

## 向量读写与文件长度

[八架构原生测试](descriptor-parity.h)通过别名执行 writev、按路径缩短、按描述符延长、readv 短读，检查重新扩展的字节为零、共享偏移保持、非法总长度和只读描述符拒绝，以及文件移除后按描述符截断。前八行中 AArch64 计量描述符专项，七个前台目标计量整个派生程序。后续 [tmpfs 测试](tmp-volume.cc) 在单核 8 MiB 上运行，包含 1024 项向量和串口启动往返。前台系统还耗尽文件页，再释放一页，强制多页向量导入中途失败并检查回收与游标。每组五次，单位 ns。外置卷测试复用前轮路径，只验证回归。

七个前台目标缺少同 ABI 的基准系统，原生接口没有单列加速倍数。当时的 49 项为 AArch64 原有静态 ELF 对照，包含管道和本地套接字向量传输，不能外推文件截断性能。对照期间另有专项测试和构建活动，未隔离宿主调度噪声。

| 目标 | 场景 | 五轮耗时 ns | 中位数 ns |
|---|---|---|---:|
| arm64 | 描述符 | 1664992、446000、532000、468000、563008 | 532000 |
| armv6 | 派生 | 2830959、2553834、2624917、2511709、2609625 | 2609625 |
| armv7 | 派生 | 2970459、3326667、3340250、3480333、3414125 | 3340250 |
| armv7-thumb | 派生 | 2637750、3109166、3116042、3197500、3077708 | 3109166 |
| x86 | 派生 | 3575458、4029292、4055500、4075375、3992250 | 4029292 |
| x64 | 派生 | 2838125、2859500、2857917、2763750、2734542 | 2838125 |
| mips | 派生 | 3156292、3329291、3380958、3226250、3328416 | 3328416 |
| mipsel | 派生 | 3028250、3196917、3174083、3256583、3361125 | 3196917 |
| armv6 | tmpfs | 7047834、2743375、2084083、2400875、2089708 | 2400875 |
| armv7 | tmpfs | 3522958、1184292、1032791、1134875、915666 | 1134875 |
| armv7-thumb | tmpfs | 3669084、1164375、914333、861833、1099583 | 1099583 |
| arm64 | tmpfs | 5262625、2014417、1936334、2022166、1862542 | 2014417 |
| x86 | tmpfs | 4950791、1521833、1488958、1444625、1455042 | 1488958 |
| x64 | tmpfs | 8442625、2816750、2866000、3102583、2607625 | 2866000 |
| mips | tmpfs | 23014417、6563375、6899041、6408292、1647791 | 6563375 |
| mipsel | tmpfs | 14079542、1240084、1236917、1145167、1164667 | 1236917 |

## 定位读写与父进程查询

[同一份原生用例](descriptor-parity.h)在八架构验证 creat 的只写、创建和截断，pread 和 pwrite 的负偏移、EOF、零长度、追加模式下定位写入、描述符别名与父子进程共享游标，以及 fdatasync 和子进程 getppid。AArch64 既有定位读写内核路径没有变动。七个前台架构使用三个参数寄存器，额外参数通过检查过的用户内存传递。当前没有在这七个目标上运行相同 ABI 的基准系统，以下为独立的原生程序耗时，不能由静态对照推算这些新增接口的倍数。

前八行在 AArch64 计量描述符专项，其他目标计量包含该专项的整个派生程序。其余行由 [media-file.cc](media-file.cc) 在单核 8 MiB 机器上执行，含跨扇区定位覆盖、同步、读回、还原以及检查共享位置。每次计时包含串口命令和程序启动，外部回读在计时结束后完成。并发回归期间 ARMv7 的 ext2 有一次触发 50 ms 看门狗，下表保留停止其他测试后整批独立复跑的结果，未改变超时。静态对照期间存在并行构建和 QEMU 回归，未控制宿主负载。

| 目标 | 场景 | 五轮耗时 ns | 中位数 ns |
|---|---|---|---:|
| arm64 | 描述符 | 2307008、804992、610992、612000、826000 | 804992 |
| armv6 | 派生 | 5528125、5004959、4765167、4825625、4874625 | 4874625 |
| armv7 | 派生 | 5085125、6117500、5950792、5670083、5673917 | 5673917 |
| armv7-thumb | 派生 | 2225625、2577667、2521541、2699791、2515250 | 2521541 |
| x86 | 派生 | 3106333、3907125、3528083、3476333、3414583 | 3476333 |
| x64 | 派生 | 2340750、2333459、2345917、2393375、2373084 | 2345917 |
| mips | 派生 | 2425667、2717833、2618750、2618500、2603875 | 2618500 |
| mipsel | 派生 | 5658333、2688959、3293000、7697542、9821792 | 5658333 |
| armv6 | tmpfs | 2806833、790667、555000、514916、473167 | 555000 |
| armv6 | ext2 | 9537250、6978709、6962292、6729334、6729917 | 6962292 |
| armv6 | exfat | 7569334、4829500、4642667、4563333、4559291 | 4642667 |
| armv6 | exfat-chain | 8289167、5561125、5406875、5354292、5356667 | 5406875 |
| armv6 | ext4 | 9073375、6266291、6093084、6078125、6028541 | 6093084 |
| armv6 | fat32 | 6018083、3484250、3303583、3144875、3206125 | 3303583 |
| armv7 | tmpfs | 2848209、753875、650084、577250、574042 | 650084 |
| armv7 | ext2 | 9329916、6994416、6833125、6742042、6692542 | 6833125 |
| armv7 | exfat | 7392916、5080292、4580709、4624000、4648125 | 4648125 |
| armv7 | exfat-chain | 7724875、5756250、5564792、5426459、5392291 | 5564792 |
| armv7 | ext4 | 8982916、6445667、6148500、6300542、6181958 | 6300542 |
| armv7 | fat32 | 6245375、3997500、3405125、3715459、3813125 | 3813125 |
| armv7-thumb | tmpfs | 5706250、1691333、1675709、1363625、1164167 | 1675709 |
| armv7-thumb | ext2 | 13741083、9867166、9514042、9710167、10041750 | 9867166 |
| armv7-thumb | exfat | 12923375、7234041、7015917、6838000、6469750 | 7015917 |
| armv7-thumb | exfat-chain | 12057750、7838917、7325834、7362541、7426625 | 7426625 |
| armv7-thumb | ext4 | 13194958、8549125、8623500、8050250、9124166 | 8623500 |
| armv7-thumb | fat32 | 9344125、5643833、5192291、4753291、4914458 | 5192291 |
| arm64 | tmpfs | 9033500、3379166、2912792、3002750、3509666 | 3379166 |
| arm64 | ext2 | 15466208、8754541、8518792、9853792、9646750 | 9646750 |
| arm64 | exfat | 14507750、6936375、8379791、6827708、7337625 | 7337625 |
| arm64 | exfat-chain | 14148667、9482125、6377875、7792458、6816125 | 7792458 |
| arm64 | ext4 | 13486583、7992375、8563375、7804667、8404583 | 8404583 |
| arm64 | fat32 | 11922709、5375792、5856000、6034959、6458708 | 6034959 |
| x86 | tmpfs | 3692417、878541、965666、902209、873000 | 902209 |
| x86 | ext2 | 10448750、7138708、7240459、7065416、7062208 | 7138708 |
| x86 | exfat | 9081083、5829458、5590791、5698125、5522541 | 5698125 |
| x86 | exfat-chain | 9099083、5881208、6052792、6354500、6010625 | 6052792 |
| x86 | ext4 | 9719375、6787708、6457625、6377208、6794125 | 6787708 |
| x86 | fat32 | 6943417、3936541、3768083、3723125、3930250 | 3930250 |
| x64 | tmpfs | 3304416、857291、757459、731667、753792 | 757459 |
| x64 | ext2 | 9738542、7006917、6914208、7017667、6933958 | 7006917 |
| x64 | exfat | 8027208、4977417、4984375、4820458、4811334 | 4977417 |
| x64 | exfat-chain | 8640791、6129333、5886000、5703709、6026417 | 6026417 |
| x64 | ext4 | 9078541、6411000、6230917、6571917、6274084 | 6411000 |
| x64 | fat32 | 6345333、3626375、3347542、3345833、3353042 | 3353042 |
| mips | tmpfs | 13163166、796583、800292、727708、760167 | 796583 |
| mips | ext2 | 19978500、6987375、6923167、6920833、6941542 | 6941542 |
| mips | exfat | 17967000、4940375、5278208、4871292、4778791 | 4940375 |
| mips | exfat-chain | 19751750、6543750、6459083、6513708、6502375 | 6513708 |
| mips | ext4 | 20518458、7580375、7401583、7342084、7283666 | 7401583 |
| mips | fat32 | 17106833、4097292、3930000、3899416、4014458 | 4014458 |
| mipsel | tmpfs | 13133500、822458、737458、755750、724750 | 755750 |
| mipsel | ext2 | 21042917、8198000、8151833、8095584、8107958 | 8151833 |
| mipsel | exfat | 18290208、5574667、5556292、5546792、5553125 | 5556292 |
| mipsel | exfat-chain | 19149917、6586709、6531667、6510375、6553708 | 6553708 |
| mipsel | ext4 | 20085000、7561375、7660084、7656084、7335750 | 7656084 |
| mipsel | fat32 | 16807083、3920833、3896042、3902792、3944125 | 3920833 |

## 八架构存储与远程盘

[存储验收](media.py)在 QEMU 单核、8 MiB RAM 上按目标启动六种场景。计时从串口启动程序到收到退出结果，包含进程启动和模拟设备往返。AArch64 用 VirtIO，其余架构用共享内存扇区转发。每组在一次开机中运行五次，单位 ns。与当时的 49 项静态 ELF 测试的程序、传输和挂载方式不同，未计算跨系统倍数。

tmpfs 验证两个挂载隔离、忙碌拒绝和卸载回收。磁盘样本为独立格式化的 64 MiB 外置卷。跨 4096 字节边界覆盖文件内容，执行 fsync、越界失败和重新打开，关机后用独立工具回读全部字节。ext2 还跨越一级和二级间接块边界。ext2 和 ext4 通过 e2fsck，FAT32 通过 fsck_msdos。exFAT 使用 FATtools 1.1.23 检查连续与非连续分配以及完整文件。宿主 fsck_exfat 无法对普通文件执行设备查询，未取得该检查结果。

| 架构 | 场景 | 五次用时 | 中位数 |
|---|---|---|---:|
| armv6 | tmpfs | 2781791、822667、605125、499166、501417 | 605125 |
| armv6 | ext2 | 8217083、6074458、6032208、6111375、5890792 | 6074458 |
| armv6 | exfat | 7055250、4615542、4400125、4460167、4301000 | 4460167 |
| armv6 | exfat-chain | 7507250、5261750、4905042、4779708、4896542 | 4905042 |
| armv6 | ext4 | 7461000、5420334、5189500、5102708、5281208 | 5281208 |
| armv6 | fat32 | 4618209、2606416、2267375、2235916、2243667 | 2267375 |
| armv7 | tmpfs | 2745209、747709、652792、566292、563875 | 652792 |
| armv7 | ext2 | 8416042、6192500、6105292、5969458、5913000 | 6105292 |
| armv7 | exfat | 6769375、4543958、4568000、4318208、4335417 | 4543958 |
| armv7 | exfat-chain | 7400125、5081291、4978333、4805875、4798667 | 4978333 |
| armv7 | ext4 | 7571583、5344250、5227541、5118792、5107250 | 5227541 |
| armv7 | fat32 | 4393000、2492167、2296917、2225667、2209833 | 2296917 |
| armv7-thumb | tmpfs | 2636708、766334、558542、482042、527000 | 558542 |
| armv7-thumb | ext2 | 8472667、6203541、5988250、5944791、5920459 | 5988250 |
| armv7-thumb | exfat | 7329458、4558625、4425834、4266083、4326375 | 4425834 |
| armv7-thumb | exfat-chain | 7580125、5016459、4819125、4803875、4787458 | 4819125 |
| armv7-thumb | ext4 | 7644166、5354500、5190000、5208500、5247750 | 5247750 |
| armv7-thumb | fat32 | 4793792、2659541、2316042、2257042、2185709 | 2316042 |
| arm64 | tmpfs | 4291000、1390334、1279125、1335458、1327209 | 1335458 |
| arm64 | ext2 | 5948083、2233458、2150583、2230500、2138459 | 2230500 |
| arm64 | exfat | 5316583、1892750、2015208、1887791、1828125 | 1892750 |
| arm64 | exfat-chain | 5333167、1984875、2082167、1975417、1956833 | 1984875 |
| arm64 | ext4 | 5489583、1983125、2106792、2038042、2097000 | 2097000 |
| arm64 | fat32 | 4821417、1750791、1573542、1629125、1628083 | 1629125 |
| x86 | tmpfs | 3825459、875416、892500、853250、817500 | 875416 |
| x86 | ext2 | 9052666、6232459、6144417、6173666、6146833 | 6173666 |
| x86 | exfat | 18691083、10551167、8815208、10692417、12550584 | 10692417 |
| x86 | exfat-chain | 9132292、5521000、5223667、5393792、5185750 | 5393792 |
| x86 | ext4 | 13572750、9212167、11326792、11604750、16933875 | 11604750 |
| x86 | fat32 | 5580417、2727917、2576542、2607541、2618292 | 2618292 |
| x64 | tmpfs | 7499000、3700042、1906333、1484750、1799250 | 1906333 |
| x64 | ext2 | 15433167、11059042、12186708、8716709、7234709 | 11059042 |
| x64 | exfat | 7297667、4777750、4775958、4675125、4496209 | 4775958 |
| x64 | exfat-chain | 7813625、5262167、5125375、5057125、5094750 | 5125375 |
| x64 | ext4 | 8313916、5644375、5802250、5771167、5350292 | 5771167 |
| x64 | fat32 | 14955083、3899125、9617583、4363750、4034917 | 4363750 |
| mips | tmpfs | 13040291、844333、709916、722458、741417 | 741417 |
| mips | ext2 | 19253125、6164667、6157583、6066083、6059916 | 6157583 |
| mips | exfat | 17396625、4634375、4555541、4540458、4541125 | 4555541 |
| mips | exfat-chain | 18082417、5394208、5607083、5222667、5682000 | 5607083 |
| mips | ext4 | 18155250、5372166、5286416、5278792、5310042 | 5310042 |
| mips | fat32 | 15247084、2439542、2484709、2367125、2376916 | 2439542 |
| mipsel | tmpfs | 13145292、738042、670042、655917、744750 | 738042 |
| mipsel | ext2 | 18886959、6085750、6208584、6144541、6079333 | 6144541 |
| mipsel | exfat | 17488333、4570458、4531959、4489500、4495708 | 4531959 |
| mipsel | exfat-chain | 22226166、8311583、7743166、7721250、9655875 | 8311583 |
| mipsel | ext4 | 18541916、5856500、5462875、5600208、5434542 | 5600208 |
| mipsel | fat32 | 17006292、6859333、6399541、7040250、4808417 | 6859333 |

[远程盘验收](webdav.py)使用 AArch64 单核、16 MiB RAM、VirtIO TCP 和回环端口转发。macOS 原生挂载后读取文件、新建文件并写入，卸载后由独立客户端回读。内核与系统卷、1 MiB 数据盘共 3,431,080 字节，只读配置共 3,426,936 字节。独立客户端新建连接、认证并读回 8192 字节的五次用时为 1150250、1636292、852750、1200625、1058250 ns，中位数 1150250 ns。重启只读版保留上传内容并拒绝 PUT 和 DELETE。未测试跨物理主机的网络或其他桌面系统。

[CPython 配置测试](cpython.py)使用 64 MiB，单核五次为 199186333、240685209、244902167、238588709、273794500 ns，四核五次为 214800916、355284541、356647334、357143375、353970708 ns。32 MiB 出现初始化内存不足，另一次 64 MiB 启动出现随机数初始化失败，后续通过，原因待查。

以下描述符专项为前一阶段记录。内核对照在本轮存储改动期间运行，后续 exFAT 名称匹配修正及独立 WebDAV 应用不在静态负载中。测量期间存在其他构建任务，未隔离宿主调度噪声。

## 八架构描述符与派生

[应用测试](descriptor-parity.h)在八个目标链接各自的原生静态库，执行相同的 15 个公开接口。AArch64 样本只计这段程序，其他目标计入整个前台 fork 测试，包括串口、内存耗尽、故障和回收。不同计时范围不能进行横向排名。以下单位均为纳秒。

| 目标 | 五次用时 | 中位数 |
|---|---|---:|
| arm64 SMP=1 | 908992、204992、195008、202000、204000 | 204000 |
| arm64 SMP=4 | 1030000、282000、300000、314000、278000 | 300000 |
| armv6 | 1881375、1787834、1814291、1770000、1747542 | 1787834 |
| armv7 | 1840250、2284625、2210625、2271583、2216458 | 2216458 |
| armv7-thumb | 1806125、1933417、1969000、1991250、1909209 | 1933417 |
| x86 | 2373000、2808125、2775125、2743208、2734125 | 2743208 |
| x64 | 4345334、3311416、4561459、3163000、4943458 | 4345334 |
| mips | 1969417、2141708、2160084、2120583、2244209 | 2141708 |
| mipsel | 2120958、2284417、2255667、2240083、2126541 | 2240083 |

[静态对照](resource-cycle.cc)使用 F_DUPFD_CLOEXEC 建立副本，检查源和副本的标志，再经副本设置 O_APPEND，从源确认并清除，最后从副本确认并关闭。基准系统不支持 F_DUPFD_CLOFORK，跨派生排除只在原生测试验证。单核与四核在第一轮执行，八核单独执行，静态 ELF 与基准镜像哈希相同。报告保留第一轮的低内存校验，第二轮低内存数据依下表列序为

53、5106、8718、5284、5749、13034、10168、10873、10736、1829、46137、8166、7885、134437、5028、1852、11691、2689、1256000、27078、1022000、75812、3585、9048、41562、182752、3357、1890、3683、3762、3962、906、968、1875、9953、13046、3109、3835、16406、7393、5744、8346、11172、6126、7770、7378、3696、3099、3307、14478。

## 五类资源限制与双队列网卡

[共用 C++20 负载](resource-cycle.cc)新增三种操作。文件锁在已打开并解除路径关联的文件上独占前 4 KiB 再解锁。优先级设置为 0 后读回。锁页在已写入的对齐 4 KiB 页上执行 mlock、munlock 并检查原值。文件创建、缺页及退出清理均在计时段外。基准程序相同，调度和内存政策可能不同。

[原生测试](ipc.cc)使用独立的 AArch64 单核和四核 8 MiB 虚拟机。下表每组五次样本以纳秒计，包含各自的建立、失败检查与清理，不能直接和上面的单次调用组合比较。RSS 计入原有页可用性验证，锁页计入两个环的部分注册回滚，文件锁包含跨进程冲突，转储包含三次派生和异常退出。另测父进程用 prlimit 更改阻塞子进程的五类上限，子进程恢复后逐项验证。

| 操作 | 核数 | 五次用时 | 中位数 |
|---|---:|---|---:|
| 驻留页 | 1 | 126000、22000、18992、18992、18000 | 18992 |
| 驻留页 | 4 | 126000、24000、36000、33008、24000 | 33008 |
| 锁页与注册 | 1 | 1610000、92992、86992、84000、82992 | 86992 |
| 锁页与注册 | 4 | 1548000、134992、121008、124000、113008 | 124000 |
| 调度调节 | 1 | 154992、20992、20000、20000、20000 | 20000 |
| 调度调节 | 4 | 136992、20000、19008、18992、18992 | 19008 |
| 文件锁 | 1 | 822000、200992、188000、185008、182992 | 188000 |
| 文件锁 | 4 | 758000、236000、242992、232992、232000 | 236000 |
| 异常转储 | 1 | 984000、472992、514000、510000、453008 | 510000 |
| 异常转储 | 4 | 1017008、585008、574000、564000、566992 | 574000 |

[双队列专项](net-machine.md)使用带本地数据报后端适配的 QEMU 10.2.0，单核与四核各五轮共核对 327,680 对请求及回复。该环境与共用程序不同，不计入 168 组比值。

## 本轮内核对照未达标项

- 1 核未达标 43 项，包括管道、查询、事件、往返、流、数据报、有序报文、让出、保护区、单请求、256 等待、不等量让出、信号量、定位读、20 线程、文件缺页、UDP 16 包、换出后同步、换出读回、子进程换出、线程掩码、共享页同步、跨进程限制、消息往返、写入同步、单字节读取、16 页驻留、传递描述符、完成通知、整页转移、定时收发、UDP 向量、本地整帧、超时选项、队列通知、文件锁、进程权重、描述符副本、线程分离、派生同页写、取消清理、策略往返、替换回收。
- 4 核未达标 45 项，包括管道、查询、事件、往返、流、数据报、有序报文、让出、保护区、单请求、256 等待、静态区 fork、不等量让出、信号量、定位读、20 线程、文件缺页、七子进程、UDP 16 包、冷页、换出读回、子进程换出、线程掩码、共享页同步、跨进程限制、消息往返、写入同步、单字节读取、16 页驻留、传递描述符、完成通知、整页转移、定时收发、UDP 向量、本地整帧、超时选项、队列通知、文件锁、进程权重、描述符副本、线程分离、派生同页写、取消清理、策略往返、替换回收。
- 8 核未达标 44 项，包括管道、查询、事件、往返、流、数据报、有序报文、让出、保护区、单请求、256 等待、静态区 fork、不等量让出、信号量、定位读、20 线程、文件缺页、七子进程、UDP 16 包、换出读回、子进程换出、线程掩码、共享页同步、跨进程限制、消息往返、写入同步、单字节读取、16 页驻留、传递描述符、完成通知、整页转移、定时收发、UDP 向量、本地整帧、超时选项、队列通知、文件锁、进程权重、描述符副本、线程分离、派生同页写、取消清理、策略往返、替换回收。

## 套接字超时

[共用 C++20 负载](network-cycle.cc)在已连接的本地流上设置 1 秒接收和 2 秒发送超时，分别读回并检查长度、秒和微秒。每次操作包含四次系统调用。另设 3 毫秒接收超时验证空读返回 EAGAIN，等待时间不计入性能比值。

[原生测试](net-posix.cc)另查描述符共享、非法参数回滚、短缓冲区、TCP 监听与继承、双栈 UDP、本地流背压及 MSG_WAITALL 部分返回。以下为 8 MiB 下本地流空读的实际用时，含调度延迟。

- 1 核五次用时为 3921008、3854000、3806000、3794992、3826000 纳秒，中位数为 3826000 纳秒。
- 4 核五次用时为 3900992、3806992、3808000、3824000、3805008 纳秒，中位数为 3808000 纳秒。

## 流套接字整帧接收

[共用 C++20 负载](network-cycle.cc)在一条已连接的 TCP 回环流或本地流上先发送 2 字节，再发送 6 字节，以一次带 MSG_WAITALL 的 recv 接收 8 字节，逐字节校验。两次发送和一次接收均在计时内，连接建立和关闭在计时外。此负载衡量已有数据时的处理时间，不含等待第二批数据的调度延迟。

[原生测试](net-posix.cc)在单核和四核 8 MiB 下另测阻塞路径。子进程确认前三个字节已被取走，才发送剩余五字节。接收方一次 recvmsg 跨十个向量槽续读，并验证中间零长向量、非阻塞、预读和半关闭。TCP 另测 6144 字节跨接收窗口，逐字节核对。本地流在部分接收后发送信号，检查 SA_RESTART 下仍返回已得字节。本地数据报保持报文边界。另验证 TCP recvfrom 返回对端地址、本地流在 SCM_RIGHTS 附件边界返回并保留下批数据。

8 MiB 原生回归计时单独记录。单核 TCP 和本地流为 29122 和 8516 ns/op。四核三次冷启动 TCP 为 12052、44208、61615 ns/op，本地流为 6796、18960、10128 ns/op。期间宿主机同时运行其他架构的回归，波动较大，不纳入五轮静态程序对照。

## 反向解析与网络数据库

以下是整帧接收扩展前的原生库测试。

在 AArch64 virt、Cortex-A53、QEMU 11.1.4 下执行 [C++20 专项](net-posix.cc)。单核和四核各启动一次，内存均为 8 MiB，单调时钟计时五批。可用 posix-conformance.py 复测。内核 ELF 与双栈解析时逐字节相同。静态 musl 自带解析函数，以下测量只针对原生库，不纳入跨系统的内核比值。

- reverse-dns 每批 8 轮，每轮分别执行一次 IPv4 和 IPv6 反向解析，包含回环 UDP、子进程应答、压缩 CNAME 与 PTR 解析、服务名和结果核对。单次查询的批中位数折算为单核 106.437 微秒、四核 144.125 微秒。
- net-database 每批 64 轮，每轮 12 次服务或协议查找，含按名称、端口、编号和别名查询、类型不匹配、无结果和字段验证。

| vCPU | 原生操作 | 每批中位数 ns | 五批原始值 ns |
|---:|---|---:|---|
| 1 | net-database | 64992 | [503008, 64992, 64000, 64000, 66000] |
| 1 | reverse-dns | 1702992 | [1928992, 1702992, 1674000, 1630000, 1718000] |
| 4 | net-database | 65008 | [551008, 66992, 65008, 64000, 64000] |
| 4 | reverse-dns | 2306000 | [2582000, 2306000, 2308000, 2272992, 2286992] |

- minios.elf，1,945,976 字节，SHA256 `88ae3770573295135749938b02baa10e4087d01814f46793a7ecd0e76c2a4be9`
- system.img，272,576 字节，SHA256 `499cdf3ba21aa7ee464e9873896860e77997259a1b57b5d588abe8ba78595445`
- expanded.img，1,146,828 字节，SHA256 `c0443a7886cac71e7459afc581c3c753cba65cdf1b7f313b7835f2039d8c0516`
- net-posix.elf，61,312 字节，SHA256 `ce27a5a8917134c1ea700e13f03c855965ea90838fae7e4af11602e65c066f99`

## 双栈解析与低内存进程创建

AArch64 virt、QEMU 11.1.4、Cortex-A53。8 MiB [原生专项](net-posix.cc)分别启动单核和四核，每项计时五批。dual-dns 每批 8 次 getaddrinfo 和 freeaddrinfo，每次查询 A 和 AAAA，接收压缩别名和重复地址，再验证四个不同地址、规范名和 inet_ntop 输出。子进程在回环 UDP 53 端口应答，测试程序只替换读取服务器地址的函数。addrinfo 每批 64 次 localhost 查询，tcp-message 每批 64 次 6 字节回环收发。静态 musl 使用自己的解析器，双栈数据仅作原生测量。

低内存压力测试中，线程及映射操作后的七子进程负载偶发 fork 失败。一次诊断记录到 128 页内还有 60 页空闲，最长连续段不足 6 页。调整固定页池的地址选择后，在 8 MiB 四核下独立启动 20 次，每次按顺序运行完整原生内核负载并检查正常退出，均通过。常规回归增加到三次四核冷启动，七子进程负载分别为 1,537,504、1,616,000 和 1,591,000 ns/op，三次均通过页耗尽、回滚及回收检查。128 MiB 的五轮跨系统对照并不触发相同的页池压力，不能用于推断 8 MiB 下的加速比。

| vCPU | 原生操作 | 中位数 ns | 五次原始值 ns |
|---:|---|---:|---|
| 1 | addrinfo | 114000 | [607008, 116000, 112000, 112000, 114000] |
| 1 | dual-dns | 2218992 | [2426000, 2470000, 2218992, 2160992, 2169008] |
| 1 | tcp-message | 710000 | [793008, 710000, 716000, 709008, 707008] |
| 4 | addrinfo | 128000 | [692000, 130000, 128000, 127008, 126992] |
| 4 | dual-dns | 3226000 | [3912000, 3458992, 3226000, 3058000, 2848992] |
| 4 | tcp-message | 773008 | [848992, 786000, 773008, 744000, 752000] |

## 网络消息和队列通知

以下原生数据来自双栈扩展前。

在 QEMU 11.1.4、AArch64 virt、Cortex-A53、8 MiB 下运行 [C++20 原生专项](net-posix.cc)。每种配置启动一次，计时五批。另验证 TCP 读到 EOF 时清空标记、地址和控制数据长度。addrinfo 每批执行 64 次 localhost 和 domain 查询，每次核对并释放四个结果。静态 musl 使用自己的解析库，这项原生测试不作内核速度对照。tcp-message 每批执行 64 次回环向量收发，有效数据为 6 字节。

[共用 C++20 负载](network-cycle.cc)另行使用相同静态 ELF 做内核对照。UDP 和 TCP 各通过 IPv4 回环发送两个 4 字节向量，按 3 和 5 字节接收并核对内容。队列通知每轮注册 SIGUSR1，发送一字节，等待并检查 SI_MESGQ 和通知值，再接收并核对消息。套接字和队列的创建不计时。

| vCPU | 原生操作 | 中位数 ns | 五次原始值 ns |
|---:|---|---:|---|
| 1 | addrinfo | 114000 | [998000, 118992, 114000, 112992, 113008] |
| 1 | tcp-message | 1050992 | [1342000, 1187008, 1050992, 1049008, 1050000] |
| 4 | addrinfo | 98000 | [764000, 103008, 98000, 98000, 98000] |
| 4 | tcp-message | 1045008 | [1257008, 1035008, 1028000, 1102992, 1045008] |

## 共享内存、环境与消息队列

以下为 IPC 扩展时的历史数据。

从仓库根目录运行 python3 benchmark/minios/posix-conformance.py。QEMU 11.1.4、AArch64 virt、Cortex-A53、8 MiB。每种配置启动一次，[C++20 客户端](ipc.cc)使用单调时钟各计时五次。原生环境变量和有名共享内存没有使用相同程序的跨系统对照。静态 musl 自带环境函数，且其共享内存依赖不同的文件路径。

- environment 每批 64 轮，核对复制、拒绝覆盖、借用与修改、覆盖和删除。
- shared-memory 每批创建两个同名但不同生命周期的 4 KiB 对象。包含调整大小、映射、访问、关闭、移除名称及解除映射，并验证旧映射内容不变。
- queue-wait 每次请求 2 ms 的绝对接收期限，包含实际等待。超时返回时检查实时时钟已经到达期限。PL031 初始化只提供整秒精度，物理计数器补足启动后的亚秒变化。

| vCPU | 原生操作 | 中位数 ns | 五次原始值 ns |
|---:|---|---:|---|
| 1 | environment | 64000 | [524000, 62000, 64000, 62000, 66000] |
| 1 | shared-memory | 46000 | [54992, 48000, 46000, 45008, 45008] |
| 1 | queue-wait | 2610000 | [2606000, 2626000, 2618000, 2551008, 2610000] |
| 4 | environment | 86000 | [738000, 86992, 86000, 86000, 86000] |
| 4 | shared-memory | 66000 | [78000, 67008, 64000, 66000, 64000] |
| 4 | queue-wait | 2609008 | [2620000, 2574000, 2624000, 2604000, 2609008] |

当时 8 MiB 原生消息队列到期与收发循环在单核和四核分别为 7430、7942 ns/op。以下跨系统对照使用静态 musl 共用程序，分开统计。

## 原生程序启动

以下为程序启动扩展时的历史数据。

在仓库根目录运行 python3 benchmark/minios/posix-conformance.py。QEMU 11.1.4、AArch64 virt、Cortex-A53、8 MiB。每种配置启动一次，使用[原生 C++20 客户端](launch.cc)和单调时钟测量五次。PATH 依次包含不存在的目录、普通文件和 /bin/。每次均检查启动结果、自定义 argv[0]、子进程环境及回收状态。spawnp 传入独立环境，fork-execvp 继承调用者环境，计时包括等待子进程退出。两者工作量不同。共用静态 ELF 不调用这些原生库入口，未验收相对速度。

首次完整回归在交互式 Shell 回显后按 Ctrl+C 时超时。改为通过 ppoll 原子切换信号掩码后，八次单独启动均通过连续四次中断和后续命令测试。另一次完整回归通过。第一次性能测量与单独回归部分重叠，保留原始结果，主表使用回归结束后串行执行的完整复测。

| vCPU | 启动路径 | 中位数 ns | 五次原始值 ns |
|---:|---|---:|---|
| 1 | spawnp | 266000 | [262992, 271008, 266000, 264000, 286000] |
| 1 | fork-execvp | 414992 | [466000, 434000, 414992, 410992, 412000] |
| 4 | spawnp | 438000 | [364992, 518992, 422992, 451008, 438000] |
| 4 | fork-execvp | 698992 | [714000, 592992, 698992, 582000, 906992] |

### 程序启动扩展时的共用系统调用表回归

其他七个目标运行各自的回归。ARMv7 Thumb 四核首次运行 migrate 时返回 124，触发前台任务看门狗。原样单独复测三轮均通过，每轮包含四核 20 次迁移和故障回收。首次失败原因未确认。其余六个目标首轮通过。这些结果不计入新接口覆盖数。

- 复测 1 四核迁移原始值（ns，含控制台往返）[1728916, 1815917, 1808208, 1813708, 1822250, 1802333, 1827375, 1798000, 1808041, 1811458, 1805208, 1805958, 1809541, 1811208, 1898750, 1823375, 1805625, 1810792, 1807542, 1813583]
- 复测 2 四核迁移原始值（ns，含控制台往返）[1927750, 1863625, 1919625, 1826250, 1875458, 1919500, 1794542, 2807625, 2032458, 1911458, 1878333, 1880958, 2092250, 1988167, 1840417, 1905458, 1980250, 2178292, 2010709, 2013208]
- 复测 3 四核迁移原始值（ns，含控制台往返）[1980542, 1979000, 2008584, 1946417, 1849833, 1885708, 1832542, 1822209, 1945333, 2018791, 1864792, 1836583, 1885500, 1880667, 1837417, 1876916, 1877167, 1959834, 1836834, 2200542]

## 原生 pthread 同步与派生

以下是此前的独立测量。

运行 `python3 benchmark/minios/posix-conformance.py`，使用 QEMU 11.1.4、AArch64 virt、Cortex-A53、GICv3 和 8 MiB RAM。[独立 C17 程序](pthread-group.c)使用单调时钟计时。每种配置启动一次，各测五批。

- pthread-group 每批含创建和回收五个线程，主线程同时参与。六个线程竞争一次初始化，执行 32 轮读写锁和 96 次屏障，逐轮核对数据和唯一串行返回值。每个工作线程退出时执行四轮线程键析构。
- atfork 每次执行一次带三组注册记录的 fork，核对回调顺序并等待子进程退出。资源不足时的恢复、_Fork、取消重试和进程间同步另行验证，不计时。
- 四核两项中位数均高于单核。执行模式随核数变化，不能推断实机扩展性。共用静态程序自带 musl 的线程实现，无法直接测这些原生库入口，未验证它们相对基准的倍数。

| vCPU | 批次 | 中位数 ns | 原始值 ns |
|---:|---|---:|---|
| 1 | atfork | 110000 | [154992, 115008, 104000, 110000, 110000] |
| 1 | pthread-group | 1834000 | [4822000, 1887008, 1834000, 1812000, 1797008] |
| 4 | atfork | 188000 | [226000, 188000, 185008, 198992, 166000] |
| 4 | pthread-group | 10972992 | [12494992, 11692000, 10927008, 10972992, 10678000] |

## 多核与系统接口专项

以下为上轮测量，未达标项也对应当时配置。

在仓库根目录运行 `python3 benchmark/minios/smoke.py --timeout 60 --smp-scan 257 --network --uefi --desktop`，CPython 单独按[构建说明](../../components/minios/README.md#aarch64-静态-cpython)运行。以下基于 QEMU 11.1.4 和宿主机模拟测试。各架构的系统调用约定、模拟板卡或设备后端不同，未与基准内核直接配对。不能以这些结果证明达到十倍。

- [六线程负载](smp-work.h)每线程跑八轮，parallel 和 compute 每轮分别计算 8192 和 131072 步。检查最终递推值和 CPU 位图。migrate 包含无主动让出的抢占迁移，后续异常和回收单独验证。计时含串口和程序调度，单位 ns。
- [取消测试](cancel.c)每批包含六类取消、16 类限制的本地及跨进程交换、子进程超时信号和失败回收。两种配置均为 8 MiB。[CPython](cpython.py)使用 32 MiB，五轮依次执行程序装载、解释器初始化、工作线程导入、文件读写和退出。24 MiB 测试未通过。保留首轮。
- [IPv6](ipv6_peer.py)的 udp6 为对端提交两片乱序 UDP 至验证 513 字节应答，tcp6 为一次握手、5 字节回显、关闭至程序退出。实际外部网络走单队列。双队列使用[宿主驱动测试](net-queues.cc)，模拟 MMIO 和 DMA，验证协商、拒绝与资源回滚。两个线程各自驱动一组真实收发环，每批共 262144 帧，检查 16 位回绕、反压和内容，未测整机双队列吞吐。
- [PCI 随机数](hotplug.py)按首次插入和重新插入分别测 16 次，各次包含串口及 64 字节 DMA。[流式 DMA](driver-platform.cc)每批测 1024 次映射、方向及长度错误检查、双向同步、释放和页计数校验，表中为 ns/次。

| 目标 | vCPU 或轮次 | 测试 | 中位数 | 原始 ns |
|---|---:|---|---:|---|
| 宿主 | — | 双队列每批 | 5426083 | [5347958, 5485583, 5583708, 5412708, 5426083] |
| 宿主 | — | 流式 DMA 每次 | 7722 | [10740, 7722, 5746] |
| armv7 | 1 | parallel | 1072792 | [2962666, 1228334, 1072792, 968750, 953375] |
| armv7 | 1 | compute | 8229458 | [8311375, 8229458, 8221875, 8175416, 8256625] |
| armv7 | 2 | parallel | 1146250 | [3431416, 1331875, 1146250, 1115375, 1027166] |
| armv7 | 2 | compute | 5101750 | [5283292, 5079042, 5130583, 5011750, 5101750] |
| armv7 | 2 | migrate | 1917874.5 | [1904625, 1939667, 1914917, 1935125, 1956417, 1926541, 1913542, 1931167, 1936417, 1935542, 1905667, 1923042, 1910041, 1919291, 1916000, 2023250, 1911125, 1915375, 1909459, 1916458] |
| armv7 | 4 | parallel | 1400750 | [3872333, 1531292, 1400750, 1314875, 1196000] |
| armv7 | 4 | compute | 3326958 | [3299875, 3435166, 3322125, 3326958, 3539292] |
| armv7 | 4 | migrate | 2086562.5 | [1986250, 2090167, 2084750, 2075042, 2089125, 2073375, 2054250, 2093750, 2090042, 2078750, 2078250, 2104084, 2088375, 2081875, 2089541, 2082208, 2090875, 2095333, 2083625, 2090667] |
| armv7 | 8 | parallel | 2313417 | [5412333, 2851000, 2313417, 2254416, 2228916] |
| armv7 | 8 | compute | 4178708 | [4222625, 4276708, 4132417, 4178708, 4088916] |
| armv7 | 8 | migrate | 2395333.5 | [1940167, 2403792, 2397959, 2428875, 2417666, 2402500, 2394459, 2365083, 2396208, 2398750, 2385459, 2386250, 2390875, 2408583, 2364459, 2411667, 2394042, 2380791, 2400000, 2393084] |
| armv7-thumb | 1 | parallel | 1023709 | [3044875, 1136375, 1023709, 963791, 998250] |
| armv7-thumb | 1 | compute | 8272375 | [8420208, 8272375, 8236917, 8278916, 8253958] |
| armv7-thumb | 2 | parallel | 1149666 | [3349667, 1314500, 1149666, 1006208, 1007041] |
| armv7-thumb | 2 | compute | 5110125 | [5170875, 5049583, 5110125, 5179292, 5083792] |
| armv7-thumb | 2 | migrate | 1895708.0 | [1851666, 1906458, 1903375, 1884708, 1900958, 1898875, 1906334, 1917375, 1890333, 1890792, 1883834, 1898083, 1898708, 1899916, 1563416, 1886958, 1872333, 1893333, 1905625, 1867084] |
| armv7-thumb | 4 | parallel | 1356292 | [4036250, 1612208, 1356292, 1231250, 1246750] |
| armv7-thumb | 4 | compute | 3322917 | [3567750, 3322917, 3329584, 3278416, 3248375] |
| armv7-thumb | 4 | migrate | 2066021.0 | [1967416, 2064875, 2068084, 2059000, 2073250, 2059042, 2077459, 2072042, 2068000, 2074208, 2058375, 2068208, 2080208, 2055375, 2067167, 2057167, 2062667, 2048833, 2070791, 2056292] |
| armv7-thumb | 8 | parallel | 2342458 | [5795458, 2809375, 2342458, 2212750, 2139667] |
| armv7-thumb | 8 | compute | 4244041 | [4173250, 4257292, 4244041, 4224292, 4247166] |
| armv7-thumb | 8 | migrate | 2369812.0 | [2167709, 2408041, 2386833, 2367708, 2375667, 2372875, 2373875, 2368458, 2357958, 2367584, 2368208, 2363167, 2371750, 2410750, 2359083, 2379875, 2371166, 2360708, 2352375, 2378416] |
| arm64 | 1 | cancel | 77149875 | [80682125, 77231958, 77149875, 75093208, 74590708] |
| arm64 | 4 | cancel | 49107625 | [54797334, 49179917, 48163042, 49107625, 47025750] |
| arm64 | 1 | parallel | 1916750 | [4364041, 1935833, 1916750, 1859833, 1895292] |
| arm64 | 1 | compute | 3761416 | [3761416, 3730833, 3746375, 3796959, 3787459] |
| arm64 | 2 | parallel | 2200500 | [5296458, 2250708, 2200500, 2140292, 2124750] |
| arm64 | 2 | compute | 3028917 | [3079500, 3028917, 3053458, 3016666, 3013833] |
| arm64 | 4 | parallel | 2778125 | [5852959, 2797375, 2712625, 2777833, 2778125] |
| arm64 | 4 | compute | 3023750 | [2996916, 3023750, 3111708, 3045292, 3006083] |
| arm64 | 1 | udp6 | 153417 | [1016250, 180917, 153417, 139459, 144833] |
| arm64 | 1 | tcp6 | 2203709 | [2203709] |
| arm64 | 4 | udp6 | 136208 | [1011042, 180958, 136208, 124625, 113417] |
| arm64 | 4 | tcp6 | 2484125 | [2484125] |
| x86 | 1 | parallel | 1130458 | [3588958, 1217334, 1118834, 1130458, 1126000] |
| x86 | 1 | compute | 8613792 | [8778583, 8632792, 8596208, 8598875, 8613792] |
| x86 | 2 | parallel | 1324208 | [4052375, 1324208, 1348875, 1264000, 1209875] |
| x86 | 2 | compute | 5475083 | [5512792, 5554208, 5390375, 5475083, 5372416] |
| x86 | 2 | migrate | 2807229.5 | [2665708, 2699541, 2662334, 2747083, 2830292, 2833542, 2728417, 2818292, 2814709, 2713625, 2613042, 2676875, 2816041, 2847583, 2682833, 2842250, 2819833, 2799750, 2829958, 2833542] |
| x86 | 4 | parallel | 1246208 | [4063375, 1314792, 1214458, 1246208, 1204709] |
| x86 | 4 | compute | 3220541 | [3197584, 3207125, 3220541, 3261875, 3230166] |
| x86 | 4 | migrate | 2789937.5 | [2873333, 2847208, 2818750, 2741958, 2818208, 2760250, 2720208, 2845583, 2839709, 2788125, 2654625, 2769000, 2781083, 2720458, 2811959, 2791750, 2812041, 2764625, 2714583, 2999834] |
| x86 | 8 | parallel | 1509791 | [4496042, 1630541, 1509791, 1469958, 1413583] |
| x86 | 8 | compute | 3810250 | [3810250, 3788917, 3790292, 3825625, 3840041] |
| x86 | 8 | migrate | 2818291.5 | [2873125, 2822458, 2811458, 2691041, 2847333, 2644042, 2751792, 2837833, 2673000, 2815417, 2689083, 2600166, 2829458, 2833958, 2689167, 2834750, 2683583, 2821166, 2843750, 2830917] |
| x64 | 1 | parallel | 720167 | [2970292, 780834, 720167, 703292, 679250] |
| x64 | 1 | compute | 2037250 | [2033375, 2040083, 1973917, 2037250, 2067583] |
| x64 | 2 | parallel | 1030583 | [3783958, 1142792, 1030583, 1004917, 1011375] |
| x64 | 2 | compute | 1672708 | [1822458, 1672708, 1639375, 1808625, 1655208] |
| x64 | 2 | migrate | 2743666.5 | [1618750, 2825041, 2748291, 2816042, 2755708, 2733875, 2642625, 2765792, 2796875, 2767167, 2721500, 2748875, 2704334, 2606708, 2739042, 1583833, 2794250, 2590334, 2807292, 2679625] |
| x64 | 4 | parallel | 1102417 | [3803625, 1149209, 1102417, 1030875, 1054917] |
| x64 | 4 | compute | 1370709 | [1401458, 1363042, 1424333, 1370709, 1354750] |
| x64 | 4 | migrate | 2803833.5 | [2892292, 2750000, 2831291, 2703375, 2707833, 2819000, 2831125, 2643084, 2806625, 2602417, 2683792, 2801042, 2676000, 2607041, 2835000, 2828375, 2881459, 2756084, 2811417, 2854125] |
| x64 | 8 | parallel | 1389834 | [4538417, 1513083, 1389834, 1361958, 1352291] |
| x64 | 8 | compute | 1630250 | [1621875, 1648500, 1630250, 1669041, 1619083] |
| x64 | 8 | migrate | 2828521.0 | [2708917, 2665625, 2846666, 2835959, 2848167, 2677292, 2689709, 2824834, 2840875, 2848417, 2624750, 2792292, 2858625, 2854791, 2839167, 2729833, 2856459, 2668083, 2832208, 2728333] |
| mips | 1 | parallel | 1155917 | [13396875, 1155917, 1231000, 1129208, 1091750] |
| mips | 1 | compute | 9778000 | [9765458, 9778000, 9797417, 9787417, 9698458] |
| mips | 2 | parallel | 853667 | [14534250, 870833, 853667, 807541, 815625] |
| mips | 2 | compute | 5955084 | [5939583, 6037208, 5955084, 5970792, 5890458] |
| mips | 2 | migrate | 2772854.0 | [1518917, 2775750, 2789458, 2783541, 2706500, 2813792, 2774625, 2794833, 2811166, 2762458, 2735750, 2801917, 2723875, 2780417, 2769417, 2695459, 2782417, 2769583, 2709667, 2771083] |
| mips | 4 | parallel | 903750 | [13445292, 903750, 862500, 808459, 944291] |
| mips | 4 | compute | 3266166 | [3396792, 3271917, 3266166, 3226042, 3201834] |
| mips | 4 | migrate | 2778708.5 | [1679083, 2810541, 2813583, 2822500, 2792125, 2731084, 2765083, 2826250, 2774125, 2834375, 2803833, 2783292, 2636500, 2666667, 2794500, 2633417, 2771459, 2754666, 2770916, 2846208] |
| mips | 8 | parallel | 3231875 | [6483833, 16946667, 3231875, 1556959, 1515750] |
| mips | 8 | compute | 7095709 | [6629250, 14291042, 7095709, 13434667, 7004875] |
| mips | 8 | migrate | 2878875.0 | [2991834, 2927875, 2734375, 2958917, 2831459, 2861833, 2979375, 2683958, 2901708, 2870208, 2890292, 2933083, 2811000, 2684292, 2912375, 2815791, 2887542, 2714375, 2970125, 2867500] |
| mipsel | 1 | parallel | 1136708 | [13432667, 1168083, 1136708, 1099458, 1106166] |
| mipsel | 1 | compute | 9822666 | [9721791, 9822666, 9835083, 9831416, 9791875] |
| mipsel | 2 | parallel | 826041 | [13169583, 871917, 826041, 814250, 805375] |
| mipsel | 2 | compute | 5889917 | [5850250, 6068375, 5937250, 5885542, 5889917] |
| mipsel | 2 | migrate | 2787270.5 | [1533875, 2812084, 2785833, 2740625, 2795291, 2790875, 2782667, 2727333, 2787125, 2732708, 2710417, 2859083, 2796375, 2804833, 2784958, 2796667, 2787416, 2787625, 2799125, 2707292] |
| mipsel | 4 | parallel | 791583 | [13547250, 893917, 791583, 773833, 723334] |
| mipsel | 4 | compute | 3294917 | [3529084, 3294917, 3267333, 3242416, 5229084] |
| mipsel | 4 | migrate | 2790041.5 | [1683000, 2789083, 2795875, 2844042, 2795833, 2791000, 2706584, 2798292, 2794625, 2767333, 2788917, 2853166, 2779959, 2802500, 2825250, 2605667, 2811458, 2644125, 2781500, 2718083] |
| mipsel | 8 | parallel | 1660375 | [5868792, 1446834, 1660375, 1479250, 2018000] |
| mipsel | 8 | compute | 4713750 | [4884250, 4713750, 4764166, 4700125, 4693291] |
| mipsel | 8 | migrate | 2897188.0 | [3015292, 2890292, 2768750, 2803792, 2861709, 2818500, 2915125, 2904084, 2961292, 2929292, 2939083, 2888417, 2807500, 2771042, 2943042, 3004250, 2888625, 2768458, 2959125, 2926000] |
| arm64 | 1 | cpython | 202939791 | [156546208, 206267750, 203670583, 202939791, 201346125] |
| arm64 | 4 | cpython | 315881458 | [165706541, 315881458, 321323583, 320554666, 306240625] |
| x86 | 1 | PCI RNG | 607417.0 | [1970375, 584083, 606625, 579084, 608209, 642209, 609083, 655666, 649000, 628875, 629667, 589000, 564584, 498958, 540542, 582000] |
| x86 | 2 | PCI RNG | 402979.0 | [509000, 460709, 462958, 416334, 464667, 397750, 401291, 397917, 399625, 389708, 391875, 411083, 404667, 399458, 382750, 412000] |
| x64 | 1 | PCI RNG | 544292.0 | [2130542, 626125, 594083, 561917, 584333, 589625, 575000, 559750, 525500, 528834, 465459, 495459, 505291, 508084, 470708, 493959] |
| x64 | 2 | PCI RNG | 380729.5 | [401083, 376459, 403708, 391167, 364959, 386833, 408583, 367500, 380167, 357500, 389583, 381292, 385583, 358916, 322709, 347958] |

首轮单核对照的基准映射中位数为 173806 ns，五次启动相差超过八倍。为检查波动，重新执行全部核数的五轮对照。上轮采用完整复测，首轮不做删点，另列全部原始值。两次均未通过性能门槛。

- 1 核未达标 38 项，包括单页、管道、查询、事件、往返、流、数据报、有序报文、让出、保护区、单请求、256 等待、静态区 fork、四进程映射、不等量让出、信号量、定位读、20 线程、文件缺页、七子进程、UDP 16 包、冷页、换出后同步、换出读回、子进程换出、线程掩码、共享页同步、跨进程限制、消息往返、启动时钟、写入同步、单字节读取、16 页驻留、路径连接、传递描述符、固定缓冲链、完成通知、整页转移。
- 4 核未达标 37 项，包括单页、管道、查询、事件、往返、流、数据报、有序报文、让出、保护区、单请求、256 等待、静态区 fork、四进程映射、不等量让出、信号量、定位读、20 线程、文件缺页、七子进程、UDP 16 包、冷页、换出后同步、换出读回、子进程换出、线程掩码、共享页同步、跨进程限制、消息往返、启动时钟、写入同步、单字节读取、16 页驻留、路径连接、传递描述符、完成通知、整页转移。
- 8 核未达标 36 项，包括管道、查询、事件、往返、流、数据报、有序报文、让出、保护区、单请求、256 等待、静态区 fork、四进程映射、不等量让出、信号量、定位读、20 线程、文件缺页、七子进程、UDP 16 包、冷页、换出后同步、换出读回、子进程换出、线程掩码、共享页同步、跨进程限制、消息往返、启动时钟、写入同步、单字节读取、16 页驻留、路径连接、传递描述符、完成通知、整页转移。

## 可挂载文件卷

在仓库根目录执行 `python3 benchmark/minios/smoke.py arm64`。[挂载测试](mount.c)在 8 MiB RAM、GICv3 和 1 MiB 数据盘下运行。首次启动执行共享映射回写、损坏卷拒绝、空间不足后恢复、双卷读写和同步。重启后每组测五批，每批 32 次，单位为 ns/次，包含第一批冷启动开销。

- minivol 每次重新解析、校验并挂载文件卷，经符号链接读取及逐字节验证 4096 字节，再关闭和卸载。计时不含重启及写盘。
- tmpfs 每次新挂载、独占创建文件、写入和读回 4096 字节、检查首字节、关闭并卸载。
- 基准内核没有 MV01 驱动。这里的 tmpfs 共用固定 inode 与数据区，测试程序依赖同一次启动恢复的 MV01 数据。两项仅记录原生路径耗时，跨系统倍数均未验证。

| vCPU | 文件系统 | 五批原始值 | 中位数 |
|---:|---|---|---:|
| 1 | minivol | [92844, 38750, 38593, 38656, 38781] | 38750 |
| 1 | tmpfs | [39125, 24969, 24906, 24906, 25000] | 24969 |
| 4 | minivol | [106031, 51531, 51344, 52000, 51375] | 51531 |
| 4 | tmpfs | [52906, 37687, 37531, 37594, 37562] | 37594 |

## 块设备工作队列与完成通知

以下为挂载功能加入前的测量。

[共享负载](ring-bench.c)用同一份静态 musl 程序注册 eventfd，预热一次，每次启动测五批，每批 256 次。每次提交一条 NOP、等待完成、读取计数器并校验 CQE。建环、注册及注销在计时外。该负载比较通知开销。固定缓冲链和整页转移均预热一次，每批 64 次。

[设备专项](block-queues.c)只测 MiniOS 原生快照读取，没有等价的基准内核接口。运行 `python3 benchmark/minios/smoke.py arm64 --timeout 60` 可复测一次。下表单独执行五轮 smoke.check_block_queues，每轮依次启动三种配置，内存 8 MiB。两个提交环各发 16 个 512 字节定位读取，共享一个 eventfd。按标签核对乱序完成、完整内容和通知数。预热一轮后测五批，每批 32 轮，单批总时间除以 1024，含提交、等待、读取通知和数据核对。该数值反映吞吐量，不能当作单个 I/O 的响应延迟。QEMU 运行在宿主机的文件后端，受缓存和调度影响。

| vCPU | 硬件队列 | 每队列成功 DMA 数 | 五批原始值（ns/read） | 中位数 |
|---:|---:|---|---|---:|
| 1 | 1 | [5162] | [17958, 24875, 24838, 24796, 24721] | 24796 |
| 4 | 1 | [5162] | [18213, 25885, 26058, 25858, 25619] | 25858 |
| 4 | 4 | [1291, 1291, 1290, 1290] | [8717, 9908, 11013, 10800, 10211] | 10211 |
| 1 | 1 | [5162] | [17167, 25138, 25098, 25180, 24976] | 25098 |
| 4 | 1 | [5162] | [18917, 26928, 25990, 25572, 25699] | 25699 |
| 4 | 4 | [1291, 1291, 1290, 1290] | [8391, 9954, 10249, 10746, 10639] | 10249 |
| 1 | 1 | [5162] | [24513, 24980, 24809, 25447, 25108] | 24980 |
| 4 | 1 | [5162] | [18759, 25478, 25199, 24907, 25204] | 25199 |
| 4 | 4 | [1291, 1291, 1290, 1290] | [8694, 10285, 10676, 10519, 10638] | 10519 |
| 1 | 1 | [5162] | [19001, 25620, 25235, 25038, 24784] | 25038 |
| 4 | 1 | [5162] | [19312, 25468, 25153, 25376, 25734] | 25376 |
| 4 | 4 | [1291, 1291, 1290, 1290] | [8542, 10259, 10717, 10668, 10580] | 10580 |
| 1 | 1 | [5162] | [15408, 24222, 24876, 24833, 24769] | 24769 |
| 4 | 1 | [5162] | [19872, 25881, 25645, 25728, 25617] | 25645 |
| 4 | 4 | [1291, 1291, 1290, 1290] | [8520, 9977, 10744, 10698, 10696] | 10696 |

对每种配置的五次启动中位数再取中位数。单核单队列、四核单队列及四核四队列的摊销耗时为 24980、25645 和 10519 ns/read。四核四队列吞吐量为四核单队列的 2.44 倍。每次启动的 5162 个设备完成包括 5120 个计时读取、32 个预热读取，以及提交后取消、目标地址无效和同步提交交错的 10 个读取。另在内存用尽和仅余一页时验证失败回滚，测试结束重新耗尽内存核对可用页数。

## 配置和计时

QEMU 11.1.4 的 virt 机器，Cortex-A53，GICv3，128 MiB RAM，4 KiB 页。单核配置使用单线程 TCG，四核和八核使用多线程 TCG。基准内核 使用 Alpine 6.12.121-0-virt，MiniOS 使用 arm64 目标。Zig 0.17.0 以 `-O2` 编译一份静态 musl 程序。基准内核 在 initramfs 中作为 PID 1 运行，MiniOS 从 Shell 用 exec 启动。两边的内核和启动环境有差异。

[负载](kernel-bench.c)默认预热 50 次，连续测量 5 批，每批 1000 次。每次启动取 5 批平均单次耗时的中位数。下表再按系统取五次启动的中位数，单位为 ns/op。比值为 基准内核 耗时除以 MiniOS 耗时。两边均在计时区间外完成[资源限制、本地套接字和事件语义测试](events.c)。

- 分配项使用同一个 musl 分配器，排除在内核验收之外。管道和本地套接字向量传输均为两个 4 字节段，单次操作包含一次写和一次读。
- 查询项包含 F_GETFD、调度策略、优先级和轮转时间查询。保护区项预留 33 页，保留首个保护页，开放其余页读写权限，写两页并检查隔离和零值。
- 线程往返使用两个线程。等量调度项让八个线程各预热 50 次，每批各执行 1000 次让出操作。不等量项前四个线程各预热 12 次，每批各执行 250 次，后四个线程各预热 88 次，每批各执行 1750 次。两项均将每批总耗时除以 8000，包含批次同步开销。该值反映吞吐量，不能作为单次切换延迟。线程创建和回收位于计时范围外。
- 定位读取项让八个线程共用一个只读描述符，对可执行文件开头的 4 KiB 轮流定位读取 256 字节，逐字节与预先读出的内容比对，最终验证共享偏移保持在 4096。基准内核 使用 initramfs，MiniOS 使用只读系统卷。计时包含同步与内容校验，未涉及块设备。
- 信号量项使用两个进程内无名信号量。发送线程逐次写序号，回复线程核对后逐位取反，发送线程验证结果。计时包含两次发布、两次等待和数据检查。是否进入内核取决于两端的执行顺序。
- [io_uring 测试](ring-bench.c)对一个 eventfd 提交一次性读就绪监听，写入计数、等待完成并核对返回记录，随后读取计数。第二项同时保留 256 个独立 eventfd 的等待请求，在计时结束后逐个逆序触发并验证。两项都使用相同大小的环。
- fork 项使用额外的 544 KiB BSS。先预热一次，再测量五批，每批 16 次。计时包含创建、子进程写入、退出、等待和父进程数据检查。该值不代表单独加载 ELF 的耗时。
- 四进程映射项用父进程和三个子进程，每个进程独立分配、验证首尾字节清零、写入进程标记、读回并解除映射。每批总耗时除以 4000，包含进程间信号量同步，创建与等待退出在计时范围外。单进程映射项执行相同的首尾读写。
- 线程扩容项每次创建 20 个线程，信号量保证全部同时存在后才依次放行，逆序回收并逐个比对返回地址。单次预热后测量五批，每批两次，每次报告整批 20 个线程的耗时。共享 ELF 显式设置 16 KiB 线程栈。
- 文件缺页项准备 32 KiB 文件，每次共享映射八页，读取末页、读写首页、取消映射并通过描述符读取校验。单次预热后测量五批，每批 64 次。MiniOS 使用内存文件卷，基准内核 使用 initramfs，均未计入块设备持久化。
- 七子进程项通过管道保持所有子进程同时存活，逐个写入私有页，核对父子数据隔离和退出状态。预热一次，每批两次，计时单位为七个子进程的整批耗时。
- UDP 项在 IPv4 回环上设置 SO_RCVBUF 为 32768，核对返回预算 65536。连续发送 16 个四字节序号，再逐个读取并校验。预热一次，每批 16 次，每次报告 16 包总耗时。基准内核 启动回环接口以及两端的建套接字和绑定均在计时外。未经过网卡，不代表外部网络吞吐。
- 冷页项对同一块八页私有匿名映射依次执行 MADV_COLD 和 MADV_NORMAL。预热一次，五批各 128 次。计时单位是一次标记和撤销。
- 换出后同步项对这八页执行 MADV_PAGEOUT，保留映射，以另一块内存上的进程内无名信号量测试双线程往返。同步次数和数据检查与普通信号量项相同，计时不含换出。
- 换出读回项每次对八页私有映射执行 MADV_PAGEOUT，随后逐页检查首尾字节，五批各 32 次，每次报告完整八页的耗时。基准内核 测试机没有配置交换设备，建议可以被忽略。该项只比较相同接口调用及读回操作，不用它推算相同换出量下的速度。
- 子进程换出项先预热一次，再测量五批，每批四次。子进程修改八个继承页各自的首字节，调用 MADV_PAGEOUT，检查四个偶数页的首尾字节后退出。父进程等待并校验全部八页原始内容。每次报告一次完整 fork、写时复制、换出提示、部分读取和回收的时间。基准内核 未配置交换设备，不能从该项推算换页算法速度。
- 信号掩码项让八个线程交替选择 SIGUSR1 或 SIGUSR2。每个线程预热 50 次，五批各执行 1000 次，每次屏蔽、恢复并验证两次返回的旧掩码，按每对调用计时。
- 共享页同步项预热一次，每批 64 次。在 4 KiB 共享映射中改写一个字节，调用 msync(MS_SYNC)，从文件描述符读回并核对。本项使用内存文件卷，磁盘持久化另外测量。
- 跨进程限制项由子进程等待管道，父进程将子进程的 NOFILE 软限制降为 32 再恢复，核对每次交换返回的软硬限制。每对交换计一次。计时外验证子进程看到新限制、父进程未改变以及回收后的 ESRCH。原生程序另检验输出地址错误时目标限制不变。独立的 [限制测试](descriptor-capacity.c)在单核 8 MiB 和双核 16 MiB 下修改子进程 AS 和 FSIZE 后，验证子进程 mmap 和 pwrite 分别返回 ENOMEM 和 EFBIG。
- [定时收发](timed-queue.cc)使用容量一条的阻塞队列和已过期的绝对期限。一次操作先验证空队列超时，再发送 4 字节、验证满队列超时、接收并核对内容与优先级。这一项衡量到期处理和收发，不含调度休眠。
- 消息队列项发送 4 字节数据，优先级为 7，再用 16 字节缓冲区接收，核对长度、内容和优先级。创建、删除、跨进程等待和队列满检查在计时外。
- 启动时钟项复用一个 CLOCK_BOOTTIME 定时器，设置绝对到期时间为启动后 1 ns，立即读取并核对唯一一次到期。只测到期处理与读取，不计入真实挂起或唤醒延迟。
- 新增的共享页分项及 16 页驻留项各预热一次，每批 64 次。
- 其余负载使用一个线程。数据只适用于本次 QEMU 配置，不能据此推断实机速度、整机吞吐量或运行时内存节省比例。

| 项目 | 单核 基准内核 | 单核 MiniOS | 耗时比 | 四核 基准内核 | 四核 MiniOS | 耗时比 | 八核 基准内核 | 八核 MiniOS | 耗时比 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| musl 分配、写入并释放 64 字节 | 54 | 52 | 1.04× | 60 | 61 | 0.98× | 58 | 61 | 0.95× |
| 4 KiB 匿名映射、首次读写、解除映射 | 34733 | 4864 | 7.14× | 43722 | 5172 | 8.45× | 63280 | 5207 | 12.15× |
| 管道 writev 和 readv | 7598 | 4478 | 1.70× | 5812 | 4776 | 1.22× | 5746 | 4778 | 1.20× |
| 描述符标志和当前调度参数查询 | 7198 | 5450 | 1.32× | 7106 | 5958 | 1.19× | 6981 | 5998 | 1.16× |
| eventfd 写入、epoll 等待、读取 | 7704 | 5724 | 1.35× | 7564 | 6084 | 1.24× | 7505 | 6035 | 1.24× |
| 双线程经管道往返 1 字节 | 20124 | 8894 | 2.26× | 44724 | 22172 | 2.02× | 46458 | 23004 | 2.02× |
| 本地流 writev 和 readv | 8512 | 4634 | 1.84× | 8394 | 4918 | 1.71× | 8310 | 4932 | 1.68× |
| 本地数据报 writev 和 readv | 9348 | 4692 | 1.99× | 8634 | 4942 | 1.75× | 8533 | 4954 | 1.72× |
| 本地有序报文 writev 和 readv | 9344 | 4689 | 1.99× | 8485 | 4906 | 1.73× | 8502 | 4922 | 1.73× |
| 八线程 sched_yield | 4943 | 1846 | 2.68× | 2014 | 1776 | 1.13× | 3435 | 2157 | 1.59× |
| 预留保护区、改权限、触碰和解除映射 | 75432 | 46138 | 1.63× | 140026 | 104084 | 1.35× | 487500 | 189324 | 2.57× |
| io_uring 单请求轮询 | 12587 | 8190 | 1.54× | 11508 | 8846 | 1.30× | 11702 | 8940 | 1.31× |
| io_uring 轮询及 256 个空闲请求 | 12697 | 7908 | 1.61× | 11478 | 8410 | 1.36× | 11820 | 8550 | 1.38× |
| 父子进程写入隔离及回收 | 590875 | 136000 | 4.34× | 642562 | 216125 | 2.97× | 823875 | 325375 | 2.53× |
| 四进程并发映射、检查和释放 4 KiB 页 | 35978 | 4870 | 7.39× | 36295 | 5714 | 6.35× | 51856 | 10804 | 4.80× |
| 八线程不等量 sched_yield | 4681 | 1992 | 2.35× | 1861 | 1521 | 1.22× | 2459 | 1612 | 1.53× |
| 双线程信号量往返及数据校验 | 13742 | 10950 | 1.25× | 39956 | 34525 | 1.16× | 40995 | 34543 | 1.19× |
| 八线程共享描述符 pread 256 字节 | 3548 | 2835 | 1.25× | 1514 | 1931 | 0.78× | 3202 | 2683 | 1.19× |
| 20 线程创建、唤醒及回收 | 3280000 | 1261000 | 2.60× | 2974496 | 2431000 | 1.22× | 4276504 | 3927000 | 1.09× |
| 共享文件映射八页，访问两页 | 40328 | 27125 | 1.49× | 63281 | 36125 | 1.75× | 167156 | 60218 | 2.78× |
| 七子进程创建、写时复制及回收 | 3908000 | 1028000 | 3.80× | 2934504 | 1927000 | 1.52× | 3689000 | 2467504 | 1.50× |
| UDP 回环收发 16 个数据报 | 227000 | 79125 | 2.87× | 216750 | 81625 | 2.66× | 217625 | 83062 | 2.62× |
| 八页冷页提示及取消 | 12086 | 3687 | 3.28× | 11476 | 3921 | 2.93× | 12093 | 3937 | 3.07× |
| 申请换出后双线程信号量往返 | 13932 | 9418 | 1.48× | 40356 | 10428 | 3.87× | 41188 | 10475 | 3.93× |
| 八页 PAGEOUT 请求及读回 | 18468 | 40843 | 0.45× | 18312 | 48625 | 0.38× | 18312 | 74406 | 0.25× |
| fork 后八页写时复制、PAGEOUT 和部分读回 | 578252 | 195752 | 2.95× | 749500 | 309000 | 2.43× | 967000 | 481500 | 2.01× |
| 八线程信号屏蔽和恢复 | 3638 | 3618 | 1.01× | 2873 | 3001 | 0.96× | 5386 | 4966 | 1.08× |
| 共享页修改、同步和读取 | 4812 | 1968 | 2.45× | 4625 | 1875 | 2.47× | 4750 | 1922 | 2.47× |
| 跨进程 NOFILE 修改和恢复 | 4178 | 3840 | 1.09× | 4165 | 4010 | 1.04× | 4624 | 4048 | 1.14× |
| 优先级消息发送和接收 | 5765 | 4177 | 1.38× | 5707 | 4488 | 1.27× | 5862 | 4466 | 1.31× |
| 启动时钟绝对到期及读取 | 27328 | 4099 | 6.67× | 26380 | 4397 | 6.00× | 26666 | 4401 | 6.06× |
| 共享页写入和同步 | 2000 | 906 | 2.21× | 1968 | 906 | 2.17× | 1984 | 921 | 2.15× |
| 共享页单字节定位读取 | 2656 | 1000 | 2.66× | 2578 | 1000 | 2.58× | 2593 | 1015 | 2.55× |
| 16 页驻留时同步一页和读回 | 4765 | 1906 | 2.50× | 4625 | 1922 | 2.41× | 4656 | 1922 | 2.42× |
| 本地流路径连接、接收和关闭 | 41531 | 10265 | 4.05× | 43125 | 10859 | 3.97× | 43625 | 10953 | 3.98× |
| 本地传递计数器并验证共享状态 | 20390 | 13093 | 1.56× | 21047 | 13921 | 1.51× | 21343 | 13859 | 1.54× |
| 注册缓冲区链接写读 64 字节 | 23328 | 3187 | 7.32× | 50625 | 3468 | 14.60× | 50781 | 3437 | 14.77× |
| 环完成通知和 eventfd 读取 | 5125 | 3773 | 1.36× | 5117 | 4039 | 1.27× | 5093 | 4046 | 1.26× |
| 管道与本地流双向转移 4 KiB | 26062 | 16515 | 1.58× | 26406 | 17078 | 1.55× | 26609 | 17000 | 1.57× |
| 限时消息队列到期与成功收发 | 11460 | 7740 | 1.48× | 11292 | 8444 | 1.34× | 11256 | 8442 | 1.33× |
| UDP 双向量发送与接收 | 16263 | 5728 | 2.84× | 15799 | 6034 | 2.62× | 15612 | 6080 | 2.57× |
| TCP 双向量发送与接收 | 31196 | 8372 | 3.73× | 29338 | 8538 | 3.44× | 29166 | 8604 | 3.39× |
| TCP 双写后整帧接收 | 53210 | 11034 | 4.82× | 50956 | 11356 | 4.49× | 50746 | 11384 | 4.46× |
| 本地流双写后整帧接收 | 12227 | 6382 | 1.92× | 12004 | 6818 | 1.76× | 12008 | 6745 | 1.78× |
| 套接字收发超时设置与查询 | 9782 | 8038 | 1.22× | 9662 | 8589 | 1.12× | 9547 | 8563 | 1.11× |
| 消息队列注册、信号与接收 | 12357 | 7960 | 1.55× | 12331 | 8454 | 1.46× | 12220 | 8463 | 1.44× |
| 文件范围加锁与解锁 | 7311 | 3872 | 1.89× | 7338 | 4156 | 1.77× | 7312 | 4130 | 1.77× |
| 进程 nice 设置及查询 | 3405 | 3182 | 1.07× | 3369 | 3465 | 0.97× | 3322 | 3452 | 0.96× |
| 单页锁定与解锁 | 24322 | 3310 | 7.35× | 24256 | 3602 | 6.73× | 24074 | 3578 | 6.73× |
| 描述符复制、标志操作与关闭 | 17052 | 14539 | 1.17× | 16764 | 15776 | 1.06× | 16431 | 15751 | 1.04× |
| 创建、分离与信号量往返 | 181250 | 394250 | 0.46× | 208000 | 460374 | 0.45× | 247874 | 593124 | 0.42× |
| 互斥锁和条件变量往返 | 30312 | 8781 | 3.45× | 43906 | 9875 | 4.45× | 46312 | 10062 | 4.60× |
| 读取单调时钟并按当前时间绝对休眠 | 1298047 | 3359 | 386.44× | 1328718 | 3671 | 361.95× | 1330484 | 3625 | 367.03× |
| 派生回调与父进程双线程同页写 | 959000 | 488000 | 1.97× | 1139500 | 724876 | 1.57× | 1332500 | 870376 | 1.53× |
| 线程创建、延迟自取消、清理与回收 | 190750 | 349500 | 0.55× | 196750 | 382500 | 0.51× | 234876 | 437000 | 0.54× |
| 轮转与普通调度设置及回读 | 36031 | 23687 | 1.52× | 39500 | 25469 | 1.55× | 41656 | 25437 | 1.64× |
| 派生、替换程序和回收 | 1070000 | 1168252 | 0.92× | 1170748 | 1541748 | 0.76× | 1364500 | 2209248 | 0.62× |

## 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 | 派生同页写 | 取消清理 | 策略往返 | 替换回收 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 52 | 4668 | 8622 | 5328 | 5408 | 12846 | 9827 | 10290 | 10336 | 1775 | 44968 | 7812 | 7556 | 134250 | 4695 | 1928 | 11787 | 2717 | 1197000 | 26734 | 1026504 | 74313 | 3648 | 9049 | 39750 | 186000 | 3456 | 1875 | 3654 | 4049 | 4031 | 921 | 1015 | 1968 | 9906 | 12547 | 3078 | 3656 | 16093 | 7599 | 5464 | 8032 | 10600 | 6194 | 7792 | 7583 | 3680 | 3036 | 3156 | 14159 | 347624 | 8437 | 3218 | 476876 | 341126 | 22875 | 999500 |

## 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 | 派生同页写 | 取消清理 | 策略往返 | 替换回收 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 54 | 30420 | 5692 | 7098 | 7419 | 19892 | 8359 | 8498 | 8462 | 4443 | 66626 | 11498 | 11522 | 513000 | 33033 | 4414 | 13684 | 3366 | 2805000 | 35437 | 3594504 | 218688 | 12086 | 13542 | 17437 | 558748 | 3514 | 4609 | 4178 | 5608 | 26098 | 1968 | 2593 | 4609 | 41218 | 20390 | 24437 | 5000 | 24937 | 11230 | 15730 | 28962 | 50661 | 11948 | 9584 | 12204 | 7311 | 3405 | 24230 | 16868 | 181250 | 30312 | 1310656 | 836250 | 189374 | 34219 | 1070000 |
| 2 | MiniOS | 52 | 4789 | 4390 | 5353 | 5724 | 8894 | 4622 | 4588 | 4601 | 1827 | 46072 | 8190 | 7792 | 132312 | 4664 | 1919 | 11544 | 2748 | 1219496 | 26703 | 1002000 | 77500 | 3656 | 9060 | 39781 | 183248 | 3567 | 1906 | 3795 | 4064 | 4084 | 906 | 1000 | 1937 | 10109 | 13093 | 3187 | 3773 | 16375 | 7734 | 5608 | 8215 | 10842 | 6342 | 7954 | 7709 | 3760 | 3092 | 3238 | 14400 | 394250 | 8812 | 3359 | 483874 | 342874 | 23468 | 1168252 |
| 3 | MiniOS | 52 | 4858 | 4372 | 5373 | 5518 | 8776 | 4541 | 4538 | 4590 | 1813 | 46138 | 8100 | 7908 | 136000 | 4695 | 1920 | 11444 | 2764 | 1261000 | 27125 | 1002000 | 74563 | 3586 | 9099 | 40656 | 186248 | 3465 | 1890 | 3750 | 4082 | 4157 | 890 | 1000 | 1906 | 10265 | 12765 | 3156 | 3675 | 16515 | 7604 | 5573 | 8178 | 10912 | 6232 | 7826 | 7676 | 3872 | 3114 | 3292 | 14451 | 359750 | 8562 | 3265 | 483250 | 349500 | 23750 | 1094000 |
| 4 | 基准内核 | 53 | 32762 | 5958 | 7198 | 7704 | 20124 | 8512 | 8688 | 8599 | 4506 | 70950 | 11637 | 11640 | 576125 | 35978 | 4681 | 13742 | 3548 | 3319496 | 38109 | 3908000 | 227000 | 11976 | 13932 | 18468 | 664500 | 3638 | 4812 | 4142 | 5765 | 27141 | 2000 | 2687 | 4765 | 43250 | 21687 | 23328 | 5285 | 26062 | 11460 | 16263 | 31196 | 53210 | 12498 | 9782 | 12357 | 7302 | 3361 | 24322 | 17052 | 149250 | 29531 | 1298047 | 1102374 | 180250 | 36031 | 1007500 |
| 5 | 基准内核 | 59 | 35856 | 17950 | 7127 | 7495 | 19782 | 8922 | 9348 | 9344 | 4943 | 75432 | 12587 | 12697 | 610750 | 38426 | 4909 | 14779 | 3849 | 3862000 | 45609 | 4579000 | 246313 | 12593 | 14726 | 21406 | 722752 | 3847 | 5078 | 4440 | 6200 | 39366 | 2187 | 3062 | 5109 | 50906 | 23187 | 27468 | 5621 | 31531 | 12997 | 17593 | 31798 | 55196 | 13414 | 10966 | 13656 | 8324 | 3684 | 26559 | 19144 | 197500 | 37875 | 1270781 | 943374 | 209000 | 44250 | 1371500 |
| 6 | MiniOS | 54 | 5327 | 4939 | 5946 | 8368 | 11244 | 5032 | 4926 | 5200 | 2100 | 51412 | 8940 | 8636 | 184813 | 5245 | 2162 | 10950 | 3224 | 1548000 | 32015 | 1307000 | 89500 | 4179 | 10132 | 46469 | 241000 | 4081 | 2125 | 4258 | 4652 | 4744 | 1031 | 1140 | 2140 | 11671 | 13172 | 3812 | 4335 | 19609 | 8688 | 6468 | 9676 | 12217 | 7027 | 9293 | 8962 | 4386 | 3566 | 3728 | 16100 | 442624 | 8719 | 3672 | 591874 | 433250 | 26031 | 1210752 |
| 7 | MiniOS | 52 | 4864 | 4478 | 5450 | 5583 | 8877 | 4634 | 4692 | 4689 | 1846 | 46034 | 8078 | 7780 | 189625 | 5088 | 2318 | 9520 | 3136 | 1862504 | 27031 | 1967504 | 80188 | 3687 | 10392 | 40843 | 195752 | 4124 | 1968 | 3840 | 4293 | 4096 | 906 | 1000 | 1906 | 10078 | 12937 | 3172 | 3742 | 16515 | 7740 | 5728 | 8372 | 11034 | 6382 | 8038 | 8744 | 3858 | 3182 | 3310 | 14539 | 479126 | 8781 | 3343 | 488000 | 562000 | 23125 | 1326252 |
| 8 | 基准内核 | 53 | 46685 | 8292 | 10782 | 10242 | 29882 | 14896 | 12332 | 12958 | 6285 | 106572 | 14076 | 22456 | 590875 | 37967 | 5302 | 22752 | 4508 | 3280000 | 40328 | 3951504 | 282313 | 12148 | 18095 | 18218 | 578252 | 3901 | 4734 | 4387 | 6216 | 83334 | 2015 | 2656 | 4765 | 41531 | 20218 | 23218 | 5015 | 26281 | 12236 | 18946 | 32711 | 62108 | 12227 | 10842 | 14554 | 8686 | 3418 | 26014 | 18986 | 237374 | 30843 | 1069187 | 959000 | 203376 | 40937 | 1122000 |
| 9 | 基准内核 | 70 | 34733 | 7598 | 16206 | 10932 | 23386 | 8474 | 9571 | 9658 | 5453 | 80089 | 14792 | 12718 | 594125 | 32198 | 4263 | 13028 | 3434 | 2839000 | 46015 | 3336504 | 217750 | 11507 | 13268 | 19250 | 562000 | 3495 | 4906 | 4134 | 5703 | 27328 | 2000 | 2578 | 4687 | 39890 | 19515 | 23297 | 5125 | 24984 | 11373 | 15644 | 28205 | 49288 | 11724 | 9612 | 12140 | 7099 | 3396 | 23429 | 16982 | 165750 | 29469 | 1337593 | 1190250 | 190750 | 35594 | 963248 |
| 10 | MiniOS | 52 | 4938 | 4558 | 5552 | 5738 | 9065 | 4768 | 4728 | 4762 | 1895 | 46353 | 8332 | 8044 | 135000 | 4870 | 1992 | 9413 | 2835 | 1253000 | 27234 | 1028000 | 79125 | 3734 | 9418 | 40843 | 199252 | 3618 | 1968 | 3915 | 4177 | 4099 | 906 | 1000 | 1906 | 10546 | 13609 | 3328 | 3828 | 16875 | 8002 | 5865 | 8466 | 11206 | 6440 | 8104 | 7960 | 3916 | 3257 | 3350 | 15000 | 354374 | 8937 | 3359 | 493500 | 341250 | 23687 | 1094248 |

## 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 | 派生同页写 | 取消清理 | 策略往返 | 替换回收 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 61 | 46674 | 5851 | 7072 | 7576 | 44988 | 8359 | 8634 | 8496 | 1994 | 140026 | 11526 | 11498 | 642562 | 35913 | 1862 | 33658 | 1385 | 2974496 | 64859 | 2872000 | 218312 | 11625 | 36961 | 18781 | 752000 | 2873 | 4953 | 4165 | 5707 | 26138 | 2000 | 2625 | 4625 | 43734 | 22265 | 51109 | 5070 | 26578 | 11377 | 15852 | 29338 | 51695 | 12068 | 9822 | 12331 | 7338 | 3416 | 24386 | 16886 | 203750 | 46000 | 1316265 | 724000 | 170250 | 36031 | 1141000 |
| 2 | MiniOS | 59 | 5214 | 4776 | 5980 | 6084 | 22374 | 4900 | 4905 | 4906 | 1771 | 104146 | 8792 | 8410 | 216125 | 5714 | 1508 | 34582 | 1962 | 2514000 | 36671 | 1927000 | 83500 | 3953 | 10743 | 48625 | 305000 | 3054 | 1875 | 4038 | 4797 | 4420 | 937 | 1000 | 1984 | 11015 | 14203 | 3562 | 4062 | 17062 | 8518 | 6064 | 8560 | 11458 | 6818 | 8589 | 8534 | 4138 | 3465 | 3772 | 16146 | 463874 | 10031 | 3672 | 721874 | 383250 | 25000 | 1551752 |
| 3 | MiniOS | 61 | 5172 | 4756 | 5954 | 6084 | 22331 | 4936 | 4955 | 4946 | 1776 | 103482 | 8828 | 8310 | 214687 | 5705 | 1579 | 34077 | 1931 | 2414000 | 36015 | 1943496 | 80875 | 3914 | 10368 | 48375 | 312500 | 3001 | 1875 | 3968 | 4417 | 4380 | 906 | 1015 | 1906 | 10890 | 13921 | 3515 | 4042 | 17203 | 8404 | 6034 | 8514 | 11320 | 6781 | 8631 | 8454 | 4156 | 3484 | 3602 | 15805 | 454250 | 9875 | 3593 | 724500 | 379500 | 25750 | 1539252 |
| 4 | 基准内核 | 60 | 43722 | 5812 | 7106 | 7458 | 44695 | 8360 | 8501 | 8408 | 2075 | 138806 | 11454 | 11452 | 640188 | 35424 | 1848 | 39956 | 1527 | 2778000 | 62968 | 2942504 | 216437 | 11476 | 26862 | 18625 | 749500 | 2850 | 4609 | 4284 | 5715 | 25682 | 2015 | 2578 | 4578 | 41828 | 21047 | 49968 | 5117 | 26406 | 11370 | 15920 | 29585 | 50956 | 12004 | 9662 | 12356 | 7446 | 3369 | 24256 | 16764 | 207000 | 43437 | 1348281 | 1120000 | 205750 | 40156 | 1183500 |
| 5 | 基准内核 | 60 | 42986 | 5761 | 6934 | 7406 | 44724 | 8394 | 8416 | 8364 | 2005 | 140692 | 11373 | 11262 | 631937 | 36889 | 1853 | 40097 | 1396 | 2889000 | 64343 | 2797496 | 206688 | 11382 | 40356 | 17781 | 712500 | 2873 | 4515 | 4081 | 5572 | 26380 | 1922 | 2531 | 4562 | 40687 | 20890 | 49375 | 4949 | 24828 | 10984 | 15006 | 27572 | 48580 | 11856 | 9480 | 11930 | 7202 | 3280 | 23978 | 16324 | 208000 | 42968 | 1339515 | 1139500 | 196750 | 37781 | 1117000 |
| 6 | MiniOS | 61 | 5126 | 4762 | 5988 | 5980 | 22083 | 4938 | 4942 | 4934 | 1793 | 104084 | 8986 | 8688 | 383813 | 5822 | 1722 | 34525 | 1941 | 2402000 | 36125 | 1942000 | 81625 | 3953 | 10428 | 48156 | 309000 | 2985 | 1875 | 4039 | 4446 | 4444 | 906 | 1000 | 1906 | 10859 | 13906 | 3437 | 4015 | 17078 | 8444 | 6024 | 8526 | 11356 | 6843 | 8589 | 8420 | 4155 | 3439 | 3590 | 15776 | 460374 | 9875 | 3671 | 724876 | 383000 | 25469 | 1536248 |
| 7 | MiniOS | 61 | 5240 | 4792 | 5948 | 6065 | 21746 | 4918 | 4894 | 4894 | 1739 | 103958 | 8876 | 8376 | 215312 | 5648 | 1500 | 34350 | 1689 | 2448000 | 36468 | 1877504 | 82250 | 3890 | 10296 | 49344 | 308248 | 2933 | 1953 | 3980 | 4488 | 4387 | 906 | 1031 | 1922 | 10843 | 13921 | 3390 | 4023 | 16968 | 8422 | 6054 | 8629 | 11344 | 6732 | 8503 | 8344 | 4160 | 3452 | 3544 | 15756 | 455126 | 9781 | 3656 | 734126 | 382500 | 25406 | 1541748 |
| 8 | 基准内核 | 58 | 42936 | 5886 | 7263 | 7792 | 34239 | 8515 | 8848 | 8485 | 2014 | 139980 | 11508 | 11478 | 661500 | 36295 | 1888 | 40616 | 1537 | 3113504 | 61531 | 3013000 | 216750 | 12046 | 40762 | 17875 | 749000 | 2874 | 4625 | 4200 | 5667 | 26750 | 1968 | 2906 | 4703 | 43125 | 21078 | 50625 | 5144 | 26234 | 11240 | 15774 | 29162 | 50718 | 11828 | 9545 | 12192 | 7260 | 3366 | 24218 | 16673 | 222750 | 43906 | 1328718 | 1183874 | 216250 | 39500 | 1170748 |
| 9 | 基准内核 | 59 | 44720 | 5776 | 7161 | 7564 | 48882 | 8826 | 8856 | 8542 | 2160 | 143078 | 11594 | 11524 | 648500 | 36386 | 1861 | 22785 | 1514 | 3008504 | 63281 | 2934504 | 219500 | 11359 | 41148 | 18312 | 760748 | 2970 | 4750 | 4162 | 5862 | 26498 | 1968 | 2578 | 4718 | 43875 | 20578 | 50781 | 5156 | 27093 | 11292 | 15799 | 29496 | 51330 | 12186 | 9837 | 12483 | 7542 | 3462 | 24710 | 16990 | 223750 | 46250 | 1314578 | 1244000 | 196750 | 39844 | 1665252 |
| 10 | MiniOS | 60 | 5104 | 4780 | 5958 | 6133 | 22172 | 4916 | 4970 | 4880 | 1780 | 104889 | 8846 | 8454 | 218625 | 5804 | 1521 | 34824 | 1903 | 2431000 | 35921 | 1914000 | 81500 | 3921 | 10530 | 50062 | 313752 | 3061 | 1890 | 4010 | 4696 | 4397 | 937 | 1000 | 1937 | 10843 | 13890 | 3468 | 4039 | 17140 | 8447 | 6009 | 8538 | 11618 | 7024 | 8570 | 9258 | 4174 | 3482 | 3608 | 15768 | 462376 | 10187 | 3843 | 736374 | 380874 | 25969 | 1549500 |

## 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 | 派生同页写 | 取消清理 | 策略往返 | 替换回收 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 58 | 65349 | 5746 | 6981 | 7514 | 47914 | 8216 | 8507 | 8502 | 3671 | 518674 | 11797 | 12631 | 3422437 | 77107 | 3029 | 40330 | 6927 | 6896504 | 132015 | 3960496 | 215000 | 12578 | 41188 | 18906 | 967000 | 6947 | 5437 | 10554 | 14562 | 52616 | 1968 | 2593 | 4656 | 46031 | 22593 | 46015 | 5242 | 26218 | 11256 | 15612 | 29166 | 50396 | 11752 | 9428 | 12220 | 7287 | 3312 | 23718 | 16334 | 247874 | 46312 | 1346125 | 1402626 | 234876 | 42844 | 1310248 |
| 2 | MiniOS | 61 | 5126 | 4730 | 5945 | 6035 | 22464 | 4892 | 4878 | 4896 | 2228 | 189126 | 9124 | 8600 | 314188 | 11490 | 1589 | 34253 | 2630 | 3868000 | 57015 | 2454504 | 81813 | 3890 | 10391 | 72750 | 479500 | 4853 | 1922 | 3948 | 4391 | 4388 | 906 | 1015 | 1922 | 10781 | 13687 | 3390 | 4035 | 17000 | 8370 | 5966 | 8432 | 11206 | 6745 | 8506 | 8310 | 4128 | 3420 | 3558 | 15542 | 593376 | 9937 | 3609 | 855000 | 434124 | 25562 | 2167752 |
| 3 | MiniOS | 60 | 5162 | 4750 | 6076 | 6158 | 23004 | 4932 | 4954 | 4939 | 2157 | 189174 | 8935 | 8586 | 325375 | 10847 | 1612 | 34576 | 2683 | 3952496 | 61484 | 2443000 | 83062 | 3953 | 10530 | 73719 | 475252 | 4966 | 1953 | 4067 | 4481 | 4424 | 922 | 1031 | 1968 | 11203 | 14250 | 3453 | 4105 | 17156 | 8626 | 6110 | 8604 | 11544 | 6871 | 8698 | 8617 | 4216 | 3496 | 3616 | 16104 | 587000 | 10125 | 3703 | 871874 | 441250 | 26000 | 2215748 |
| 4 | 基准内核 | 59 | 63427 | 5836 | 7173 | 7505 | 45372 | 8445 | 8594 | 8493 | 3346 | 467808 | 11702 | 11820 | 782313 | 50083 | 2208 | 40658 | 3033 | 4386000 | 168828 | 3689000 | 218875 | 12093 | 40900 | 18125 | 928500 | 5238 | 4765 | 4262 | 5793 | 25699 | 1984 | 2547 | 4609 | 43218 | 21343 | 52734 | 5093 | 26125 | 11440 | 15889 | 29310 | 51492 | 12008 | 9797 | 12330 | 7312 | 3411 | 24424 | 16830 | 255374 | 46187 | 1357703 | 1399126 | 260750 | 42344 | 1528000 |
| 5 | 基准内核 | 58 | 63280 | 5811 | 7117 | 7690 | 48152 | 8520 | 8940 | 8604 | 3364 | 487500 | 11858 | 11895 | 829125 | 51856 | 2459 | 41642 | 3202 | 4276504 | 169578 | 4229496 | 223375 | 13195 | 41655 | 20281 | 1031752 | 5289 | 4687 | 4306 | 5916 | 26056 | 2000 | 2640 | 4703 | 46312 | 21718 | 52171 | 5210 | 26765 | 11539 | 15876 | 30222 | 52350 | 12432 | 9794 | 12556 | 7488 | 3544 | 25427 | 17204 | 266126 | 46531 | 1309906 | 1107124 | 250124 | 41656 | 1435752 |
| 6 | MiniOS | 61 | 5207 | 4778 | 6086 | 6072 | 23050 | 5015 | 5020 | 4908 | 2128 | 189379 | 9078 | 8326 | 345375 | 8194 | 1907 | 34182 | 2679 | 3876496 | 57265 | 2522000 | 81375 | 3937 | 10314 | 74406 | 481500 | 4907 | 1922 | 4010 | 4402 | 4401 | 890 | 1000 | 1906 | 10843 | 13781 | 3437 | 4046 | 16921 | 8376 | 5988 | 8493 | 11270 | 6688 | 8563 | 8363 | 4130 | 3452 | 3578 | 15718 | 593124 | 10062 | 3625 | 873374 | 437000 | 25437 | 2209248 |
| 7 | MiniOS | 62 | 5212 | 4780 | 5998 | 6023 | 23128 | 4912 | 4928 | 4922 | 2042 | 189324 | 8876 | 8360 | 311437 | 10804 | 1579 | 34543 | 2740 | 3927000 | 62093 | 2485504 | 83937 | 3953 | 10475 | 74969 | 485252 | 4977 | 1890 | 4057 | 4466 | 4388 | 921 | 1000 | 1890 | 10953 | 13859 | 3437 | 4039 | 16953 | 8442 | 6080 | 8642 | 11384 | 6744 | 8504 | 8463 | 4128 | 3441 | 3552 | 15751 | 591000 | 9937 | 3593 | 870376 | 442126 | 25406 | 2202000 |
| 8 | 基准内核 | 58 | 62100 | 5662 | 6916 | 7416 | 45088 | 8172 | 8320 | 8292 | 3516 | 469423 | 11216 | 11254 | 757250 | 49487 | 2391 | 42070 | 3069 | 3910000 | 167156 | 3494496 | 217625 | 11734 | 40432 | 18093 | 905000 | 5386 | 4750 | 4624 | 5650 | 26666 | 1953 | 2515 | 4562 | 43625 | 20828 | 50781 | 4964 | 27234 | 11230 | 15096 | 28104 | 49300 | 11710 | 9521 | 11940 | 7198 | 3322 | 23581 | 16431 | 228000 | 46562 | 1330484 | 1332500 | 213626 | 40625 | 1303748 |
| 9 | 基准内核 | 61 | 62113 | 5672 | 6902 | 7326 | 46458 | 8310 | 8533 | 8544 | 3435 | 509736 | 11556 | 11480 | 823875 | 58593 | 3034 | 40995 | 3660 | 4097496 | 164375 | 3453496 | 212188 | 11828 | 41392 | 18312 | 970252 | 6193 | 4718 | 4761 | 5862 | 27188 | 2109 | 2671 | 4671 | 43093 | 21125 | 50578 | 4898 | 26609 | 11208 | 15335 | 28606 | 50746 | 12307 | 9547 | 12208 | 7666 | 3320 | 24074 | 16270 | 226250 | 44062 | 1283015 | 906750 | 212376 | 37219 | 1364500 |
| 10 | MiniOS | 60 | 5212 | 4864 | 5975 | 6030 | 22746 | 4990 | 4964 | 5026 | 2239 | 198466 | 8940 | 8550 | 337562 | 9627 | 2124 | 35155 | 3038 | 4049496 | 60218 | 2467504 | 83062 | 3921 | 10620 | 76062 | 483752 | 5555 | 1922 | 4048 | 4521 | 4406 | 937 | 1031 | 1953 | 11047 | 13953 | 3422 | 4113 | 17359 | 8594 | 6169 | 8619 | 11530 | 6788 | 8678 | 8495 | 4189 | 3476 | 3638 | 15964 | 600000 | 10094 | 3640 | 869000 | 431876 | 25187 | 2344000 |


### 用户堆扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 | 派生同页写 | 取消清理 | 策略往返 | 替换回收 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 52 | 4897 | 10538 | 5482 | 5750 | 14422 | 10265 | 10771 | 10932 | 1925 | 47794 | 8016 | 7718 | 132688 | 4696 | 1964 | 8944 | 2713 | 1231000 | 26890 | 1014504 | 77125 | 3679 | 9095 | 39781 | 184748 | 3473 | 1921 | 3726 | 4004 | 4012 | 890 | 984 | 1859 | 9937 | 12515 | 3140 | 3675 | 16203 | 7675 | 5728 | 18126 | 10862 | 6267 | 7819 | 7534 | 3800 | 3062 | 3272 | 14282 | 355500 | 8781 | 3297 | 484874 | 347500 | 23312 | 1044748 |

### 用户堆扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 | 派生同页写 | 取消清理 | 策略往返 | 替换回收 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 50 | 30022 | 5618 | 6878 | 7286 | 18882 | 8116 | 8242 | 8218 | 4272 | 68842 | 11066 | 11062 | 495375 | 33804 | 4195 | 12842 | 3364 | 2949000 | 39718 | 3353000 | 222000 | 11453 | 12958 | 16906 | 534252 | 3438 | 4593 | 4075 | 5558 | 27919 | 1953 | 2547 | 4531 | 41062 | 19343 | 23656 | 5027 | 24890 | 11192 | 15176 | 27782 | 49804 | 11683 | 9598 | 11960 | 7196 | 3324 | 24398 | 16838 | 168626 | 28906 | 1322047 | 1292124 | 179500 | 37094 | 1029248 |
| 2 | MiniOS | 52 | 4723 | 4330 | 5257 | 5473 | 8778 | 4530 | 4541 | 4548 | 1802 | 45213 | 8100 | 7766 | 133875 | 4654 | 1912 | 11722 | 2808 | 1208504 | 26265 | 989000 | 75125 | 3554 | 9112 | 39000 | 185000 | 3464 | 1812 | 3726 | 4004 | 3980 | 921 | 1000 | 1812 | 9781 | 12640 | 3140 | 3675 | 16203 | 7682 | 5612 | 8150 | 10636 | 6221 | 7792 | 7718 | 3721 | 3082 | 3236 | 14163 | 353000 | 8812 | 3328 | 482626 | 344124 | 22875 | 1069000 |
| 3 | MiniOS | 52 | 4836 | 4441 | 5411 | 5572 | 8944 | 4668 | 4643 | 4702 | 1889 | 45088 | 8056 | 7899 | 138187 | 4681 | 2033 | 12068 | 2743 | 1260000 | 26453 | 1002504 | 77375 | 3648 | 9242 | 39937 | 184252 | 3565 | 1937 | 3804 | 4072 | 4150 | 906 | 1000 | 1906 | 10250 | 12937 | 3172 | 3730 | 16218 | 7654 | 5624 | 8161 | 10923 | 6400 | 7933 | 7694 | 3767 | 3167 | 3316 | 14615 | 352626 | 8875 | 3343 | 479874 | 346624 | 23562 | 1057000 |
| 4 | 基准内核 | 51 | 32025 | 6094 | 7100 | 7816 | 19754 | 8428 | 8445 | 8653 | 4510 | 70346 | 11630 | 11590 | 535500 | 37244 | 4480 | 14052 | 3508 | 3219496 | 37625 | 3883496 | 216625 | 11703 | 13620 | 18719 | 590500 | 3550 | 4640 | 4192 | 5706 | 25876 | 1968 | 2578 | 4734 | 42031 | 21609 | 24765 | 5199 | 27078 | 11451 | 15924 | 29574 | 51444 | 12259 | 9779 | 12500 | 7554 | 3463 | 24652 | 17376 | 222876 | 31906 | 1321718 | 1169124 | 182250 | 35656 | 1110000 |
| 5 | 基准内核 | 52 | 31884 | 5642 | 6889 | 7332 | 18880 | 8190 | 8314 | 8162 | 4319 | 68012 | 11206 | 11435 | 480875 | 34061 | 4215 | 12845 | 3375 | 2911000 | 36578 | 3581000 | 212062 | 11664 | 12793 | 17375 | 603252 | 3454 | 4531 | 4069 | 5504 | 27334 | 1922 | 2531 | 4562 | 41718 | 20547 | 23187 | 5035 | 24734 | 11140 | 15091 | 27592 | 49830 | 12009 | 9607 | 12337 | 7366 | 3411 | 24250 | 17260 | 159876 | 30718 | 1282453 | 814626 | 162250 | 34687 | 1078752 |
| 6 | MiniOS | 52 | 4970 | 4558 | 5542 | 5682 | 9051 | 4722 | 4686 | 4698 | 1865 | 46319 | 8174 | 7926 | 133625 | 4786 | 2037 | 11808 | 2766 | 1230000 | 27062 | 1012496 | 78937 | 3664 | 9360 | 41125 | 191500 | 3672 | 2000 | 3788 | 4286 | 4210 | 937 | 1047 | 1984 | 10140 | 13296 | 3203 | 3777 | 16640 | 7918 | 5728 | 8376 | 10942 | 6540 | 8072 | 7999 | 3880 | 3208 | 3337 | 14730 | 355124 | 9156 | 3390 | 485750 | 344500 | 23781 | 1088000 |
| 7 | MiniOS | 160 | 9085 | 4579 | 8878 | 12964 | 23002 | 4716 | 4686 | 4680 | 1880 | 46623 | 8085 | 8148 | 408063 | 4846 | 2023 | 9412 | 2805 | 1241000 | 27031 | 1031504 | 80437 | 3757 | 9428 | 39218 | 189752 | 3534 | 1921 | 3920 | 4112 | 4190 | 890 | 968 | 1859 | 10265 | 13093 | 3172 | 3800 | 16390 | 7928 | 5736 | 8488 | 11328 | 11818 | 8428 | 8201 | 4006 | 3266 | 3389 | 14854 | 358626 | 9281 | 3562 | 490250 | 349000 | 24093 | 1083500 |
| 8 | 基准内核 | 54 | 32354 | 5948 | 7291 | 7834 | 20659 | 8720 | 8870 | 8704 | 4824 | 72076 | 12319 | 11722 | 557750 | 36115 | 4570 | 13802 | 3495 | 2999000 | 41968 | 3928000 | 226938 | 12148 | 14226 | 19531 | 675248 | 3625 | 4828 | 4252 | 5770 | 20244 | 2156 | 2718 | 4734 | 44750 | 20968 | 26250 | 5183 | 26125 | 11501 | 16250 | 29804 | 56157 | 12636 | 10129 | 12723 | 7444 | 3518 | 25109 | 17195 | 197500 | 31906 | 1285093 | 817000 | 175500 | 35656 | 1061500 |
| 9 | 基准内核 | 54 | 29892 | 5718 | 7086 | 7454 | 19452 | 8276 | 8419 | 8408 | 4411 | 70611 | 11529 | 11434 | 546250 | 32549 | 4323 | 13627 | 3445 | 2853504 | 37140 | 3571000 | 220188 | 11414 | 13286 | 17969 | 589248 | 3549 | 4687 | 4164 | 5676 | 19027 | 1968 | 2578 | 4734 | 41172 | 20547 | 25453 | 5152 | 26031 | 13697 | 15394 | 28142 | 49726 | 11872 | 9761 | 12148 | 7412 | 3412 | 23788 | 17312 | 178876 | 33437 | 1283718 | 786624 | 159376 | 36343 | 1076748 |
| 10 | MiniOS | 55 | 4815 | 4400 | 5452 | 5570 | 8791 | 4630 | 4700 | 4659 | 1844 | 46240 | 8074 | 7872 | 133250 | 4763 | 1987 | 9281 | 2815 | 1178504 | 26422 | 1007504 | 76437 | 3632 | 9094 | 39687 | 192500 | 3624 | 2265 | 4252 | 4302 | 11145 | 922 | 1015 | 1937 | 28687 | 43453 | 3187 | 6093 | 48234 | 7760 | 5615 | 8238 | 10889 | 6259 | 7883 | 7646 | 3807 | 3211 | 3254 | 14502 | 352750 | 8843 | 3343 | 486250 | 347750 | 23375 | 1090752 |

### 用户堆扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 | 派生同页写 | 取消清理 | 策略往返 | 替换回收 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 60 | 44546 | 5915 | 7312 | 7640 | 34682 | 8549 | 8814 | 8679 | 2329 | 218092 | 11904 | 11980 | 618938 | 31863 | 1940 | 25936 | 1704 | 2818000 | 84671 | 2874000 | 219250 | 12492 | 32459 | 19344 | 752000 | 2987 | 4734 | 4314 | 5862 | 18832 | 2078 | 2671 | 4812 | 46031 | 21796 | 34765 | 5316 | 26750 | 11540 | 16282 | 30458 | 55251 | 12394 | 9986 | 12674 | 7580 | 3528 | 25246 | 17241 | 192000 | 34750 | 1288390 | 733876 | 179876 | 37000 | 1233252 |
| 2 | MiniOS | 59 | 5294 | 4752 | 5980 | 6061 | 19672 | 4950 | 4929 | 5020 | 1959 | 103192 | 8758 | 8312 | 219750 | 5870 | 1592 | 34828 | 1880 | 2464000 | 36703 | 1924000 | 80438 | 3796 | 9987 | 47375 | 315000 | 2952 | 1859 | 4002 | 4386 | 4335 | 890 | 1000 | 1906 | 10578 | 13468 | 3359 | 3945 | 16812 | 8182 | 5902 | 8314 | 11049 | 6633 | 8377 | 8134 | 4036 | 3377 | 3484 | 15454 | 462250 | 9656 | 3500 | 728374 | 386124 | 24937 | 1536748 |
| 3 | MiniOS | 65 | 5067 | 4605 | 5928 | 5910 | 44147 | 5128 | 5128 | 5120 | 2796 | 104502 | 8777 | 8393 | 219813 | 5840 | 1713 | 34602 | 1803 | 2610496 | 36437 | 1956496 | 80375 | 3843 | 10234 | 48843 | 310000 | 2992 | 1953 | 4102 | 4686 | 4559 | 921 | 1078 | 2000 | 11281 | 14359 | 3531 | 4183 | 17468 | 8295 | 5880 | 8487 | 11166 | 6666 | 8561 | 8316 | 4096 | 3360 | 3503 | 15649 | 466250 | 10344 | 3515 | 726874 | 383250 | 26156 | 1585000 |
| 4 | 基准内核 | 60 | 44206 | 5775 | 7102 | 7556 | 49716 | 8400 | 8500 | 8436 | 2057 | 143414 | 11626 | 11594 | 637750 | 36269 | 1886 | 40886 | 1434 | 2884504 | 67203 | 2913504 | 221750 | 11968 | 38685 | 18906 | 755500 | 2876 | 4640 | 4222 | 5714 | 26532 | 1953 | 2562 | 4656 | 43687 | 20359 | 51984 | 5332 | 26937 | 11397 | 16070 | 29120 | 50846 | 12044 | 9694 | 12356 | 7332 | 3400 | 24162 | 16910 | 220000 | 44750 | 1318812 | 1099000 | 195250 | 40406 | 1167000 |
| 5 | 基准内核 | 60 | 41953 | 5703 | 6923 | 7381 | 49820 | 8150 | 8292 | 8287 | 2109 | 140799 | 11397 | 11454 | 616563 | 36316 | 1878 | 41364 | 1405 | 2705000 | 62265 | 2800000 | 209125 | 11656 | 40676 | 18343 | 724752 | 2941 | 4562 | 4218 | 6014 | 18407 | 2000 | 2593 | 4734 | 44875 | 20734 | 51718 | 5003 | 26359 | 11084 | 15328 | 28000 | 49169 | 11882 | 9552 | 12036 | 7214 | 3316 | 23776 | 16614 | 203374 | 44719 | 1322437 | 1132000 | 192500 | 38812 | 1082000 |
| 6 | MiniOS | 58 | 5068 | 4589 | 5856 | 5854 | 21374 | 4810 | 4804 | 4798 | 1819 | 105501 | 8674 | 8211 | 216188 | 5804 | 1710 | 35199 | 1921 | 2458496 | 35906 | 1916504 | 81750 | 3921 | 10263 | 49156 | 332500 | 3036 | 1843 | 3930 | 4338 | 4296 | 890 | 984 | 1859 | 10781 | 13797 | 3484 | 4113 | 17437 | 8538 | 6042 | 8596 | 11330 | 6849 | 8628 | 8456 | 4154 | 3538 | 3624 | 16013 | 462874 | 9531 | 3515 | 730626 | 387374 | 24531 | 1542500 |
| 7 | MiniOS | 60 | 5174 | 4679 | 5941 | 6037 | 22618 | 4927 | 4936 | 4890 | 1789 | 105722 | 8808 | 8425 | 219250 | 5800 | 1664 | 34986 | 1955 | 2544504 | 35953 | 1941000 | 83313 | 3929 | 10557 | 44312 | 302748 | 3255 | 1875 | 4208 | 4517 | 4521 | 922 | 1015 | 1922 | 11265 | 14312 | 3593 | 4117 | 17343 | 8632 | 6242 | 8680 | 11391 | 6862 | 8653 | 8359 | 4143 | 3438 | 3551 | 15800 | 467000 | 10000 | 3734 | 731250 | 385750 | 25656 | 1554000 |
| 8 | 基准内核 | 62 | 43778 | 5804 | 7110 | 7508 | 48666 | 8462 | 8915 | 8687 | 2150 | 172156 | 11944 | 11903 | 661688 | 36786 | 1890 | 34167 | 1598 | 3081496 | 65406 | 2911504 | 219063 | 11640 | 40394 | 18437 | 758748 | 2910 | 4703 | 4196 | 5724 | 26036 | 2015 | 2656 | 4859 | 44453 | 22093 | 50375 | 5093 | 26703 | 11396 | 15944 | 29211 | 52633 | 12070 | 9663 | 12445 | 7394 | 3384 | 24692 | 16802 | 212500 | 43937 | 1311140 | 1077626 | 203126 | 38906 | 1192500 |
| 9 | 基准内核 | 59 | 43238 | 6692 | 7592 | 7920 | 44935 | 8150 | 8333 | 8360 | 2103 | 143389 | 11285 | 11315 | 672437 | 36403 | 1912 | 40758 | 2583 | 2782496 | 70937 | 2899504 | 213313 | 11421 | 32646 | 18031 | 741500 | 2891 | 4703 | 4199 | 5618 | 26183 | 1937 | 2562 | 4625 | 42453 | 20578 | 35437 | 5050 | 26734 | 11294 | 15598 | 28544 | 49564 | 11908 | 9522 | 12034 | 7303 | 3310 | 23958 | 16751 | 235126 | 43906 | 1310562 | 1079626 | 200624 | 36812 | 1398000 |
| 10 | MiniOS | 60 | 5166 | 4707 | 5990 | 5980 | 21346 | 5111 | 5059 | 5140 | 1850 | 104544 | 8730 | 8222 | 216500 | 5810 | 1578 | 34150 | 1898 | 2415000 | 35796 | 1912496 | 80625 | 3843 | 10230 | 48500 | 309748 | 2974 | 1828 | 3950 | 4390 | 4407 | 890 | 1015 | 1890 | 10593 | 14015 | 3390 | 4054 | 16843 | 8274 | 5876 | 8401 | 11108 | 6636 | 8425 | 8220 | 4062 | 3379 | 3512 | 15399 | 461876 | 9562 | 3546 | 722500 | 376750 | 24812 | 1527252 |

### 用户堆扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 | 派生同页写 | 取消清理 | 策略往返 | 替换回收 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 59 | 62880 | 5677 | 7036 | 7345 | 46792 | 8188 | 8304 | 8290 | 3411 | 463492 | 11794 | 11958 | 714937 | 46489 | 2464 | 23854 | 3160 | 3652000 | 147734 | 3167000 | 214750 | 11953 | 21670 | 18719 | 856748 | 5441 | 4828 | 4454 | 5839 | 18428 | 2109 | 2640 | 4781 | 41812 | 21281 | 33968 | 5273 | 26484 | 11718 | 15896 | 28765 | 50424 | 12046 | 9862 | 12379 | 7348 | 3440 | 23700 | 16942 | 203124 | 33656 | 1281437 | 846500 | 207624 | 39562 | 1258500 |
| 2 | MiniOS | 60 | 5219 | 4691 | 6018 | 6029 | 19198 | 4926 | 4963 | 4880 | 1990 | 155389 | 8885 | 8493 | 277625 | 9490 | 1800 | 28406 | 2748 | 3488496 | 48265 | 2133000 | 83438 | 3976 | 10378 | 67437 | 401748 | 5114 | 1906 | 4063 | 4415 | 4401 | 906 | 1015 | 1906 | 10953 | 13953 | 3500 | 4062 | 17468 | 8422 | 6041 | 8660 | 11498 | 6776 | 8620 | 8440 | 4151 | 3472 | 3594 | 15774 | 549000 | 9906 | 3656 | 790750 | 411500 | 25656 | 2165752 |
| 3 | MiniOS | 61 | 5206 | 4826 | 6097 | 6036 | 19558 | 4968 | 4950 | 4960 | 2090 | 156702 | 8866 | 8484 | 268750 | 9338 | 1662 | 28214 | 2793 | 3636000 | 49656 | 2149496 | 81937 | 3921 | 10244 | 65406 | 394752 | 4954 | 1921 | 4027 | 4462 | 4416 | 937 | 1015 | 1922 | 10828 | 13937 | 3468 | 4128 | 17281 | 8472 | 6057 | 8506 | 11272 | 6750 | 8640 | 8408 | 4125 | 3437 | 3600 | 15791 | 545876 | 9969 | 3593 | 784750 | 412624 | 25312 | 2162748 |
| 4 | 基准内核 | 59 | 63216 | 5674 | 6942 | 7318 | 45991 | 8320 | 8428 | 8364 | 3362 | 461653 | 11411 | 11279 | 701062 | 44250 | 2387 | 31466 | 3124 | 3653000 | 146968 | 3273504 | 217750 | 12039 | 23286 | 19687 | 877500 | 5268 | 4640 | 4234 | 5765 | 17714 | 2000 | 2625 | 4703 | 43093 | 21515 | 34718 | 5101 | 27047 | 11476 | 15564 | 28942 | 50387 | 12675 | 9681 | 12384 | 7830 | 3341 | 25153 | 16506 | 219874 | 35281 | 1289875 | 882126 | 199250 | 40687 | 1316000 |
| 5 | 基准内核 | 61 | 66626 | 5846 | 7304 | 7470 | 49422 | 8436 | 8589 | 8824 | 3270 | 480080 | 12305 | 12391 | 778500 | 49948 | 2320 | 25586 | 3152 | 3674496 | 167781 | 3476496 | 217000 | 11718 | 40237 | 18843 | 972000 | 5242 | 4672 | 4187 | 5737 | 26018 | 2000 | 2578 | 4609 | 42156 | 20640 | 49422 | 5109 | 26125 | 11261 | 15876 | 29206 | 51768 | 12639 | 9865 | 12664 | 7421 | 3504 | 25580 | 17572 | 277500 | 47343 | 1343734 | 1336874 | 221126 | 43406 | 1345000 |
| 6 | MiniOS | 60 | 5134 | 4705 | 5916 | 5972 | 22268 | 5190 | 5142 | 5156 | 1922 | 188798 | 9054 | 8552 | 319250 | 10568 | 1592 | 34362 | 2657 | 3836504 | 59343 | 2486000 | 87938 | 3929 | 10384 | 72406 | 481500 | 4940 | 1843 | 4043 | 4454 | 4462 | 968 | 1000 | 1890 | 10828 | 13796 | 3468 | 3976 | 16968 | 8400 | 5937 | 8390 | 11358 | 6740 | 8482 | 8317 | 4121 | 3436 | 3538 | 15672 | 581874 | 9812 | 3593 | 857000 | 446750 | 25125 | 2173500 |
| 7 | MiniOS | 61 | 5161 | 4746 | 5952 | 6036 | 22924 | 4886 | 4929 | 4870 | 1984 | 187287 | 8899 | 8351 | 307250 | 10732 | 1551 | 34066 | 2628 | 3780000 | 58828 | 2454000 | 84187 | 3906 | 10472 | 74593 | 469248 | 4834 | 1875 | 3983 | 4545 | 4459 | 921 | 1000 | 1922 | 10828 | 13671 | 3437 | 4031 | 16937 | 8440 | 5964 | 8520 | 11264 | 6743 | 8450 | 8297 | 4158 | 3450 | 3587 | 15476 | 576876 | 9875 | 3656 | 860750 | 433750 | 25531 | 2183748 |
| 8 | 基准内核 | 58 | 62606 | 5622 | 6977 | 7413 | 46460 | 8302 | 8772 | 8390 | 3400 | 457046 | 11258 | 11240 | 750250 | 50530 | 2204 | 42060 | 3099 | 3485000 | 163312 | 3217496 | 218500 | 11320 | 40368 | 18312 | 933000 | 5263 | 4609 | 4170 | 5652 | 25658 | 1937 | 2547 | 4672 | 42078 | 20937 | 50656 | 4937 | 25968 | 11160 | 15484 | 29422 | 51819 | 11756 | 9554 | 12014 | 7234 | 3341 | 23372 | 16564 | 229124 | 45531 | 1333109 | 1312624 | 220000 | 42812 | 1304500 |
| 9 | 基准内核 | 60 | 67186 | 5758 | 6901 | 7400 | 51801 | 8350 | 8590 | 8464 | 3398 | 470852 | 11910 | 11860 | 728063 | 51391 | 2873 | 37388 | 3580 | 3924496 | 159781 | 3561496 | 220188 | 11523 | 30590 | 18468 | 894500 | 5931 | 4656 | 4234 | 5824 | 18403 | 2047 | 2609 | 4718 | 42890 | 21265 | 36812 | 5281 | 26312 | 11526 | 15811 | 29489 | 51256 | 12359 | 9704 | 12318 | 7468 | 3438 | 25290 | 16439 | 244000 | 47219 | 1354375 | 976874 | 219750 | 41281 | 1341000 |
| 10 | MiniOS | 63 | 5246 | 4802 | 6109 | 6138 | 21680 | 4992 | 5028 | 5026 | 2313 | 196991 | 9046 | 8621 | 328750 | 9626 | 2185 | 34988 | 3112 | 3893496 | 49203 | 2179000 | 83625 | 4000 | 10668 | 74593 | 513752 | 5520 | 1890 | 4059 | 4497 | 4461 | 937 | 1015 | 1906 | 11125 | 14187 | 3437 | 4097 | 17218 | 8674 | 6042 | 8658 | 11434 | 6887 | 8653 | 8512 | 4208 | 3510 | 3616 | 15946 | 608376 | 10031 | 3656 | 857750 | 440500 | 25656 | 2267252 |


### 启动扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 | 派生同页写 | 取消清理 | 策略往返 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 52 | 5049 | 9340 | 5509 | 5983 | 13964 | 11690 | 12410 | 12361 | 1818 | 47224 | 8513 | 8155 | 138937 | 4873 | 1903 | 12284 | 2618 | 1300000 | 29078 | 1047000 | 78500 | 3820 | 9475 | 43531 | 200748 | 3760 | 2015 | 3956 | 4224 | 4142 | 890 | 984 | 2093 | 10812 | 13500 | 3297 | 3996 | 16672 | 7934 | 5834 | 8236 | 11107 | 6554 | 8266 | 8484 | 3944 | 3320 | 3414 | 15094 | 373124 | 8781 | 3375 | 506624 | 369376 | 24437 |

### 启动扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 | 派生同页写 | 取消清理 | 策略往返 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 55 | 30560 | 5810 | 7062 | 7434 | 19272 | 8307 | 8462 | 8576 | 4400 | 69224 | 11465 | 11785 | 601875 | 34505 | 4396 | 15370 | 3960 | 5586000 | 53140 | 5335000 | 346000 | 13914 | 13550 | 19062 | 626752 | 3582 | 4734 | 4256 | 5904 | 20811 | 1984 | 2640 | 4796 | 41218 | 21375 | 25468 | 5320 | 27140 | 11564 | 15613 | 28226 | 49621 | 11994 | 9664 | 12448 | 7294 | 3485 | 26643 | 17180 | 185500 | 32469 | 1303531 | 740124 | 162750 | 37375 |
| 2 | MiniOS | 52 | 5058 | 4662 | 5454 | 5920 | 9034 | 4788 | 4811 | 4803 | 1818 | 46862 | 8578 | 8316 | 137500 | 4889 | 1909 | 9934 | 2657 | 1220000 | 28062 | 1069496 | 78625 | 3867 | 9629 | 42687 | 197000 | 3881 | 2000 | 4038 | 4276 | 4350 | 953 | 1046 | 2015 | 11109 | 13421 | 3515 | 4085 | 17078 | 8391 | 6022 | 8420 | 11806 | 6616 | 8424 | 8518 | 4036 | 3341 | 3501 | 15371 | 389626 | 9000 | 3453 | 527876 | 378250 | 24562 |
| 3 | MiniOS | 53 | 4966 | 6205 | 9164 | 6164 | 9762 | 5028 | 16382 | 24284 | 36077 | 965986 | 166150 | 143926 | 3225562 | 61873 | 37581 | 178799 | 41270 | 5642000 | 125343 | 5932496 | 364438 | 3812 | 87300 | 106781 | 1146000 | 48563 | 2125 | 37222 | 12174 | 72379 | 2437 | 2937 | 4750 | 224125 | 62312 | 12953 | 26230 | 124984 | 128758 | 26146 | 12794 | 11454 | 6480 | 8252 | 8385 | 3872 | 3239 | 3396 | 14966 | 498126 | 8656 | 3328 | 776000 | 444376 | 23812 |
| 4 | 基准内核 | 53 | 31552 | 5824 | 7184 | 7741 | 20516 | 8652 | 8823 | 9050 | 4736 | 84205 | 13702 | 13485 | 941437 | 41926 | 5401 | 15986 | 4359 | 6067496 | 51718 | 6389000 | 235125 | 12015 | 14479 | 20062 | 1205748 | 3808 | 4828 | 4483 | 6073 | 29939 | 2031 | 2734 | 4796 | 47015 | 21906 | 26796 | 5574 | 29484 | 12228 | 16870 | 31662 | 55447 | 13539 | 11116 | 14878 | 7940 | 3631 | 30620 | 18512 | 288250 | 36312 | 1329156 | 1797124 | 302124 | 40687 |
| 5 | 基准内核 | 53 | 37451 | 6345 | 7655 | 8310 | 22166 | 8820 | 9974 | 9728 | 4680 | 73506 | 12009 | 11966 | 726188 | 39257 | 4477 | 13876 | 3489 | 3390496 | 43875 | 5745000 | 228438 | 12132 | 13955 | 18781 | 711500 | 3676 | 4718 | 4302 | 5760 | 27341 | 2047 | 2672 | 4843 | 47140 | 23640 | 25468 | 5324 | 26515 | 11578 | 16788 | 30620 | 53642 | 12296 | 9898 | 12664 | 7480 | 3527 | 25231 | 17136 | 196376 | 32094 | 1284984 | 866500 | 182374 | 35344 |
| 6 | MiniOS | 52 | 4988 | 4516 | 5578 | 5981 | 9032 | 4792 | 4824 | 4759 | 1845 | 47234 | 8540 | 8331 | 137062 | 4884 | 1898 | 12062 | 2626 | 1267504 | 27687 | 1027504 | 79125 | 3757 | 9247 | 42406 | 189000 | 3847 | 2140 | 4011 | 4246 | 4193 | 937 | 1031 | 1953 | 10656 | 13125 | 3312 | 4050 | 16656 | 8123 | 5842 | 8281 | 11201 | 6557 | 8094 | 8190 | 3862 | 3332 | 3438 | 15020 | 369500 | 8937 | 3343 | 493124 | 363000 | 24875 |
| 7 | MiniOS | 51 | 4866 | 4420 | 5386 | 5706 | 8574 | 4632 | 4624 | 4624 | 1759 | 46341 | 8156 | 8032 | 139000 | 4735 | 1847 | 10974 | 2592 | 1270000 | 27718 | 1034504 | 76312 | 3742 | 8930 | 40875 | 189248 | 3630 | 1937 | 3798 | 4107 | 3984 | 875 | 968 | 1937 | 10640 | 12562 | 3375 | 3918 | 16718 | 7876 | 5668 | 8062 | 10812 | 6394 | 7870 | 7989 | 3746 | 3244 | 3346 | 14514 | 364376 | 8906 | 3375 | 493250 | 363500 | 23093 |
| 8 | 基准内核 | 51 | 28967 | 5734 | 7034 | 7478 | 19180 | 8308 | 8411 | 8352 | 4436 | 74036 | 11328 | 11488 | 547562 | 35578 | 4739 | 14722 | 3649 | 3221000 | 39343 | 4237000 | 224500 | 11609 | 13274 | 17906 | 570000 | 3577 | 5156 | 4208 | 5761 | 27884 | 2031 | 2656 | 4765 | 41656 | 20078 | 23265 | 5242 | 25937 | 11378 | 15401 | 28864 | 50858 | 11976 | 9873 | 12394 | 7836 | 3416 | 24021 | 17163 | 185500 | 29500 | 1299125 | 1098500 | 201126 | 35625 |
| 9 | 基准内核 | 52 | 33056 | 5917 | 7206 | 7624 | 20968 | 8556 | 8762 | 8974 | 4577 | 70120 | 11887 | 11810 | 531625 | 36098 | 4670 | 13781 | 3422 | 3152000 | 39406 | 4356504 | 231250 | 12015 | 14078 | 18375 | 599252 | 3585 | 4687 | 4222 | 5764 | 27302 | 2062 | 2609 | 4906 | 43000 | 21593 | 23984 | 5277 | 27906 | 11566 | 16778 | 30102 | 53444 | 12624 | 9814 | 12870 | 8100 | 3554 | 25858 | 16966 | 166874 | 32562 | 1294593 | 871376 | 191500 | 36875 |
| 10 | MiniOS | 52 | 5195 | 4626 | 5580 | 6018 | 9290 | 4838 | 4834 | 4804 | 1820 | 47873 | 8740 | 8460 | 135688 | 5000 | 1912 | 9244 | 2645 | 1255000 | 27875 | 1029000 | 80875 | 3843 | 9292 | 42500 | 191252 | 3799 | 2000 | 3992 | 4245 | 4169 | 937 | 1015 | 1953 | 10828 | 14203 | 3578 | 4101 | 17281 | 8280 | 6162 | 8609 | 11259 | 6686 | 8590 | 8494 | 4000 | 3319 | 3468 | 15471 | 370876 | 8781 | 3421 | 501250 | 362876 | 24406 |

### 启动扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 | 派生同页写 | 取消清理 | 策略往返 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 59 | 45504 | 5977 | 7176 | 7904 | 38399 | 8588 | 8838 | 8657 | 2177 | 155696 | 11919 | 11803 | 668437 | 36919 | 2002 | 38478 | 1678 | 3285000 | 81828 | 3134496 | 224563 | 12226 | 42425 | 19187 | 797000 | 3211 | 4781 | 4220 | 5846 | 26524 | 2000 | 2640 | 4687 | 45859 | 22047 | 51546 | 5394 | 26421 | 11694 | 16128 | 30150 | 51949 | 12254 | 10094 | 12928 | 7451 | 3464 | 25386 | 17158 | 233250 | 48812 | 1302703 | 766126 | 214500 | 41687 |
| 2 | MiniOS | 58 | 5300 | 4818 | 5870 | 6138 | 20759 | 4976 | 5000 | 4966 | 1919 | 106480 | 8991 | 8600 | 225125 | 5944 | 1610 | 34852 | 1916 | 2460000 | 36656 | 1883000 | 81000 | 3992 | 10268 | 49594 | 312500 | 3218 | 1968 | 4143 | 4452 | 4392 | 906 | 1000 | 1906 | 11328 | 13531 | 3531 | 4164 | 17359 | 8424 | 6065 | 8442 | 11254 | 6862 | 8634 | 8812 | 4191 | 3536 | 3660 | 16096 | 481500 | 10031 | 3640 | 764750 | 402626 | 26000 |
| 3 | MiniOS | 64 | 5282 | 4904 | 6098 | 6312 | 21796 | 5102 | 5172 | 5086 | 1853 | 111188 | 9372 | 8944 | 225500 | 6520 | 1822 | 29698 | 2213 | 2448000 | 40656 | 1971000 | 85313 | 4125 | 10558 | 56125 | 321500 | 4138 | 2000 | 4202 | 4676 | 4594 | 937 | 1047 | 2031 | 11984 | 14265 | 3593 | 4351 | 17937 | 8844 | 6333 | 8882 | 11802 | 7134 | 8941 | 9038 | 4303 | 3668 | 3789 | 16691 | 484876 | 9906 | 3687 | 758374 | 399750 | 28969 |
| 4 | 基准内核 | 58 | 47500 | 6023 | 7154 | 7622 | 49506 | 8534 | 8643 | 8664 | 2355 | 171978 | 11538 | 11611 | 671938 | 40445 | 3310 | 35761 | 1506 | 2947496 | 67687 | 2986000 | 222688 | 11453 | 34054 | 19000 | 885752 | 3062 | 4765 | 4222 | 5732 | 27214 | 2062 | 2593 | 4750 | 44578 | 20437 | 51640 | 5156 | 26437 | 11412 | 15514 | 28352 | 50248 | 12153 | 9666 | 12316 | 7354 | 3343 | 24198 | 16588 | 224626 | 44875 | 1302828 | 824750 | 187876 | 46218 |
| 5 | 基准内核 | 62 | 43216 | 5656 | 6922 | 7411 | 45960 | 8229 | 8417 | 8355 | 2168 | 148137 | 11366 | 11252 | 636500 | 37612 | 1988 | 41480 | 1556 | 2929000 | 66531 | 2945496 | 215062 | 11523 | 41503 | 18187 | 822000 | 3065 | 4656 | 4148 | 5563 | 26998 | 2172 | 2656 | 4687 | 44250 | 20781 | 49812 | 5046 | 26781 | 11189 | 15473 | 28464 | 50174 | 11994 | 9874 | 12361 | 7320 | 3348 | 23850 | 16722 | 230876 | 44219 | 1289140 | 813250 | 201000 | 41000 |
| 6 | MiniOS | 61 | 5493 | 4921 | 6046 | 6394 | 20041 | 5088 | 5076 | 5026 | 3028 | 134198 | 8964 | 8568 | 223563 | 6826 | 1784 | 35208 | 1993 | 3111496 | 37484 | 2672000 | 82625 | 4164 | 10176 | 50000 | 319252 | 3217 | 1937 | 4058 | 4453 | 4336 | 890 | 1000 | 1922 | 11375 | 13718 | 3609 | 4203 | 17312 | 8521 | 6216 | 8414 | 12978 | 6783 | 8714 | 8738 | 4142 | 3533 | 3680 | 15953 | 478374 | 9937 | 3625 | 754750 | 398126 | 26437 |
| 7 | MiniOS | 60 | 5207 | 4730 | 5855 | 6234 | 19521 | 4953 | 4958 | 4982 | 1835 | 106131 | 9022 | 8627 | 219500 | 7066 | 1750 | 34786 | 1909 | 2567000 | 38515 | 1975000 | 82250 | 4093 | 10210 | 50562 | 316252 | 3183 | 1922 | 4102 | 4448 | 4408 | 1000 | 968 | 1953 | 11078 | 13906 | 3484 | 4273 | 17031 | 8518 | 6020 | 8406 | 11205 | 6796 | 8618 | 8637 | 4163 | 3562 | 3668 | 16111 | 480000 | 9968 | 3656 | 747250 | 398624 | 25812 |
| 8 | 基准内核 | 69 | 45503 | 5920 | 7204 | 7610 | 49980 | 8506 | 8764 | 8649 | 2299 | 167992 | 12491 | 12499 | 701625 | 42469 | 2945 | 31404 | 1954 | 3302000 | 96015 | 3676496 | 224188 | 12226 | 8160 | 19187 | 977500 | 5702 | 5062 | 4465 | 6482 | 26794 | 2015 | 2656 | 4718 | 46812 | 22047 | 53250 | 6675 | 94734 | 35953 | 127075 | 274818 | 540750 | 39204 | 28138 | 42223 | 21494 | 8623 | 179187 | 101918 | 1929876 | 173312 | 1326812 | 4961126 | 1029876 | 49000 |
| 9 | 基准内核 | 61 | 206837 | 13416 | 10421 | 14966 | 110700 | 17752 | 17748 | 16454 | 5312 | 269736 | 11626 | 11464 | 705375 | 38629 | 3011 | 39884 | 2286 | 3692504 | 86765 | 2998504 | 220062 | 12093 | 41251 | 18844 | 790500 | 4947 | 4687 | 4170 | 5678 | 26632 | 1937 | 2625 | 4734 | 43172 | 20515 | 49531 | 5144 | 26078 | 11302 | 15364 | 33446 | 50531 | 11912 | 9660 | 12309 | 7448 | 3374 | 25204 | 16716 | 237124 | 33562 | 1283906 | 850876 | 192374 | 37468 |
| 10 | MiniOS | 59 | 5428 | 4867 | 6050 | 6401 | 20764 | 5130 | 5040 | 5111 | 2511 | 126506 | 9249 | 8906 | 243437 | 8856 | 2183 | 29715 | 2429 | 3793496 | 38890 | 2240496 | 84375 | 4101 | 10608 | 52281 | 362000 | 4547 | 1937 | 4154 | 4584 | 4478 | 937 | 1015 | 1937 | 11390 | 13890 | 3578 | 4250 | 17484 | 8656 | 6200 | 8570 | 11637 | 7022 | 8862 | 8916 | 4278 | 3611 | 3790 | 16609 | 502000 | 9969 | 3718 | 805874 | 407126 | 27219 |

### 启动扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 | 派生同页写 | 取消清理 | 策略往返 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 60 | 70254 | 5899 | 7274 | 7692 | 45446 | 8880 | 9110 | 9114 | 4091 | 724735 | 12274 | 12444 | 1083937 | 75212 | 3494 | 43369 | 4288 | 5177000 | 254390 | 5514000 | 236500 | 12687 | 31150 | 19187 | 1354752 | 6800 | 4765 | 4366 | 6544 | 29604 | 2031 | 2656 | 4750 | 48609 | 22750 | 58578 | 5355 | 27125 | 12249 | 18238 | 31060 | 53348 | 12707 | 9956 | 13454 | 8072 | 3518 | 27524 | 17556 | 360876 | 57219 | 1289640 | 1438626 | 257750 | 43937 |
| 2 | MiniOS | 60 | 5454 | 5011 | 6190 | 6460 | 19558 | 5136 | 5150 | 5242 | 2324 | 263356 | 9442 | 9098 | 476187 | 15158 | 2577 | 35375 | 3353 | 5128000 | 68437 | 3068000 | 85688 | 4179 | 10735 | 84312 | 634500 | 5602 | 2000 | 4208 | 4712 | 4501 | 984 | 1093 | 2078 | 11640 | 14078 | 3640 | 4441 | 17687 | 8820 | 6286 | 8718 | 11782 | 7179 | 8830 | 8998 | 4328 | 3725 | 3812 | 16744 | 625124 | 9843 | 3703 | 1104000 | 525000 | 27094 |
| 3 | MiniOS | 60 | 5291 | 4816 | 6004 | 6233 | 20786 | 5016 | 4986 | 5022 | 2486 | 250374 | 9107 | 8645 | 415063 | 15472 | 2287 | 35060 | 3384 | 5192000 | 70297 | 3044000 | 83063 | 4039 | 10102 | 84875 | 641500 | 5690 | 1906 | 4050 | 4398 | 4344 | 906 | 984 | 1937 | 11109 | 13797 | 3531 | 4160 | 17468 | 8436 | 6070 | 8496 | 11477 | 6837 | 8679 | 8738 | 4135 | 3510 | 3662 | 15959 | 652124 | 9719 | 3562 | 1070876 | 528126 | 25937 |
| 4 | 基准内核 | 61 | 74037 | 5783 | 7024 | 7714 | 41530 | 8430 | 9010 | 8654 | 4303 | 565106 | 11674 | 11669 | 863250 | 65008 | 3267 | 40970 | 3784 | 4135000 | 195296 | 4096000 | 221063 | 11882 | 40949 | 18687 | 1051500 | 6441 | 4797 | 4216 | 5666 | 25836 | 2062 | 2593 | 4640 | 45234 | 21718 | 51343 | 5253 | 26406 | 11254 | 15470 | 28288 | 50608 | 12022 | 9791 | 12564 | 7402 | 3404 | 24418 | 16806 | 255000 | 51718 | 1281703 | 1080876 | 234124 | 38437 |
| 5 | 基准内核 | 58 | 78696 | 5917 | 7236 | 7703 | 49762 | 9156 | 8612 | 8590 | 4258 | 567544 | 11883 | 12106 | 869375 | 62907 | 3201 | 39640 | 3690 | 4079000 | 204343 | 3847496 | 217938 | 12742 | 31954 | 19468 | 1044248 | 6274 | 4875 | 4239 | 5770 | 26288 | 2000 | 2593 | 4734 | 44375 | 21390 | 51500 | 5132 | 25250 | 11538 | 15851 | 29144 | 50743 | 12128 | 9858 | 12518 | 7555 | 3352 | 24538 | 17218 | 300626 | 51000 | 1284187 | 1041874 | 230750 | 41687 |
| 6 | MiniOS | 60 | 5441 | 5704 | 6117 | 6353 | 21501 | 5149 | 5126 | 5108 | 2291 | 218592 | 9452 | 8925 | 358250 | 10893 | 2167 | 35024 | 3082 | 4485000 | 64375 | 2668000 | 84000 | 4289 | 10484 | 77750 | 521500 | 5474 | 2031 | 4219 | 4664 | 4478 | 953 | 1015 | 2062 | 11593 | 14140 | 3625 | 4320 | 17672 | 8802 | 6256 | 8866 | 11848 | 7062 | 9070 | 9174 | 4334 | 3628 | 3854 | 16634 | 502000 | 9812 | 3765 | 817250 | 431750 | 27281 |
| 7 | MiniOS | 60 | 5342 | 4904 | 6052 | 6308 | 18881 | 5094 | 5062 | 5083 | 1586 | 191306 | 9276 | 8928 | 312062 | 12503 | 1990 | 31278 | 3264 | 4400504 | 51031 | 2419496 | 82375 | 4015 | 10268 | 75156 | 447500 | 5612 | 1953 | 4120 | 4558 | 4419 | 922 | 984 | 2015 | 11390 | 14000 | 3593 | 4203 | 17468 | 8633 | 6034 | 8468 | 11544 | 6944 | 8786 | 8872 | 4256 | 3580 | 3670 | 16364 | 582876 | 9687 | 3656 | 892250 | 431250 | 27593 |
| 8 | 基准内核 | 59 | 73442 | 5951 | 7210 | 7786 | 49640 | 8542 | 8780 | 8606 | 3808 | 552112 | 12012 | 12125 | 928813 | 59911 | 3705 | 38664 | 4310 | 4805496 | 202906 | 4729000 | 224688 | 11750 | 39094 | 19000 | 1408752 | 6634 | 4859 | 4502 | 6093 | 25286 | 2218 | 2687 | 4672 | 47765 | 22422 | 54390 | 5265 | 28828 | 11490 | 16360 | 29771 | 52599 | 12257 | 9830 | 12618 | 7483 | 3492 | 25604 | 17202 | 255876 | 52906 | 1307546 | 1405374 | 246500 | 40875 |
| 9 | 基准内核 | 60 | 74217 | 5862 | 7224 | 7629 | 45264 | 8398 | 8564 | 8536 | 3723 | 525281 | 11724 | 11770 | 846250 | 57266 | 2326 | 40870 | 3349 | 4120000 | 202687 | 3821504 | 223375 | 12078 | 41084 | 19219 | 1025252 | 5761 | 4812 | 4473 | 5806 | 25904 | 2046 | 2625 | 4843 | 42640 | 22109 | 50750 | 5253 | 26718 | 11432 | 16052 | 29219 | 51188 | 11934 | 9950 | 12468 | 7326 | 3459 | 24186 | 17130 | 253376 | 47437 | 1327234 | 1282500 | 208624 | 42375 |
| 10 | MiniOS | 60 | 5347 | 4855 | 6024 | 6319 | 21176 | 5058 | 5104 | 5085 | 2289 | 215636 | 9242 | 8734 | 377125 | 12074 | 2189 | 32810 | 3253 | 4275000 | 63515 | 2618000 | 84938 | 4125 | 10648 | 77062 | 557000 | 5504 | 1937 | 4152 | 4554 | 4405 | 937 | 1015 | 1968 | 11437 | 14172 | 3578 | 4238 | 17515 | 8726 | 6244 | 8572 | 11524 | 7028 | 9002 | 8824 | 4216 | 3534 | 3728 | 15944 | 614376 | 10031 | 3578 | 955126 | 494376 | 25937 |


### 管道扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 | 派生同页写 | 取消清理 | 策略往返 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 54 | 4956 | 9440 | 5474 | 5900 | 14698 | 11950 | 12588 | 12147 | 1831 | 47610 | 8462 | 8212 | 136375 | 4859 | 1915 | 9334 | 2641 | 1290000 | 28343 | 1032000 | 78813 | 3835 | 9518 | 42375 | 199500 | 3749 | 1984 | 3939 | 4280 | 4198 | 937 | 1031 | 2000 | 10890 | 13312 | 3406 | 4000 | 16843 | 8266 | 5886 | 8406 | 11178 | 6514 | 8170 | 8325 | 3904 | 3328 | 3470 | 15328 | 375374 | 8843 | 3359 | 504876 | 368874 | 24312 |

### 管道扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 | 派生同页写 | 取消清理 | 策略往返 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 53 | 31356 | 5971 | 7290 | 7679 | 20377 | 8690 | 8772 | 8804 | 4536 | 67966 | 12030 | 11557 | 516937 | 33777 | 4439 | 13890 | 3389 | 3008504 | 41312 | 3755496 | 222062 | 11539 | 13856 | 18687 | 598748 | 3662 | 4703 | 4237 | 5621 | 26773 | 2000 | 2593 | 4797 | 41890 | 21500 | 24765 | 5171 | 26422 | 11456 | 16044 | 30111 | 52648 | 12072 | 9720 | 12632 | 8097 | 3426 | 24258 | 17196 | 160876 | 31969 | 1321859 | 1152376 | 176126 | 36375 |
| 2 | MiniOS | 51 | 4974 | 4458 | 5366 | 5828 | 8796 | 4698 | 4673 | 4697 | 1801 | 47754 | 8445 | 8216 | 135375 | 4787 | 1870 | 11686 | 2605 | 1227000 | 27281 | 1016496 | 80125 | 3828 | 9102 | 42281 | 188000 | 3697 | 1968 | 3881 | 4172 | 4082 | 890 | 968 | 1890 | 10390 | 12968 | 3609 | 3921 | 16484 | 7994 | 5739 | 8224 | 11088 | 6484 | 8122 | 8033 | 3787 | 3323 | 3453 | 14930 | 363250 | 8750 | 3437 | 496124 | 358000 | 25000 |
| 3 | MiniOS | 52 | 4938 | 4470 | 5350 | 5770 | 8810 | 4772 | 4800 | 4784 | 1783 | 46361 | 8443 | 8196 | 132500 | 4795 | 1875 | 11690 | 2570 | 1221504 | 28078 | 994000 | 76812 | 3742 | 9255 | 40906 | 185500 | 3742 | 1953 | 3934 | 4214 | 4195 | 906 | 1015 | 1968 | 10718 | 13187 | 3515 | 3984 | 16843 | 8052 | 5745 | 8427 | 11281 | 6464 | 8129 | 8196 | 3890 | 3278 | 3381 | 14938 | 363126 | 8656 | 3437 | 499874 | 362750 | 24281 |
| 4 | 基准内核 | 53 | 31987 | 5960 | 7256 | 7646 | 20800 | 8546 | 8596 | 8532 | 4489 | 71158 | 11649 | 11590 | 538125 | 37002 | 4598 | 13988 | 3428 | 3183496 | 36312 | 3679504 | 227750 | 11976 | 13896 | 19593 | 663748 | 3661 | 4968 | 4281 | 5824 | 26550 | 2078 | 2656 | 4781 | 41984 | 20718 | 25687 | 5074 | 26734 | 11311 | 16424 | 30418 | 51792 | 12086 | 9704 | 12678 | 7376 | 3510 | 25242 | 17239 | 186750 | 31750 | 1280328 | 852874 | 203876 | 34625 |
| 5 | 基准内核 | 51 | 30694 | 5796 | 7120 | 7500 | 19500 | 8397 | 8712 | 8505 | 4515 | 69673 | 11457 | 12028 | 744000 | 35424 | 4287 | 13126 | 3452 | 3025504 | 39047 | 3586000 | 217500 | 11625 | 13139 | 17000 | 589252 | 3468 | 4687 | 4112 | 5714 | 26594 | 2000 | 2625 | 4687 | 40828 | 21671 | 24593 | 5207 | 26140 | 11640 | 15494 | 29314 | 49526 | 12352 | 9740 | 12678 | 7376 | 3358 | 23826 | 17050 | 167750 | 27500 | 1280812 | 798876 | 165000 | 33562 |
| 6 | MiniOS | 52 | 4945 | 4463 | 5398 | 5778 | 8689 | 4666 | 4705 | 4692 | 1773 | 47050 | 8336 | 8073 | 142000 | 4836 | 1870 | 9186 | 2575 | 1228000 | 27406 | 1015000 | 76750 | 3750 | 11144 | 55719 | 214248 | 3814 | 1953 | 3898 | 4181 | 4191 | 922 | 1031 | 1968 | 10797 | 13406 | 3359 | 4367 | 17265 | 8727 | 6740 | 9390 | 11948 | 6558 | 8078 | 8138 | 3856 | 3412 | 3417 | 14648 | 369376 | 8625 | 3312 | 499250 | 363500 | 23781 |
| 7 | MiniOS | 52 | 5136 | 4529 | 5484 | 5918 | 8918 | 4776 | 4832 | 4732 | 1813 | 46862 | 8362 | 8113 | 133812 | 4840 | 1900 | 9338 | 2579 | 1223000 | 27234 | 1022504 | 76938 | 3882 | 9155 | 41531 | 184000 | 3770 | 1984 | 3950 | 4130 | 4092 | 922 | 1062 | 1953 | 10437 | 13250 | 3468 | 3988 | 16812 | 8052 | 6134 | 8486 | 11380 | 6854 | 8452 | 8226 | 3852 | 3191 | 3356 | 14650 | 369624 | 8719 | 3375 | 487500 | 357376 | 24062 |
| 8 | 基准内核 | 52 | 37891 | 5739 | 7054 | 7489 | 19868 | 8223 | 8500 | 8430 | 4378 | 66366 | 11447 | 11426 | 489625 | 34524 | 4352 | 13332 | 3354 | 3005000 | 36953 | 3357504 | 214062 | 12054 | 13510 | 18219 | 570748 | 3609 | 4953 | 4230 | 5580 | 26522 | 2234 | 2578 | 4672 | 42046 | 20140 | 24062 | 5007 | 27078 | 11224 | 15476 | 28900 | 49902 | 11782 | 9622 | 12222 | 7138 | 3402 | 23774 | 16732 | 179874 | 30750 | 1339734 | 1178000 | 200750 | 37781 |
| 9 | 基准内核 | 50 | 29848 | 5662 | 6942 | 7457 | 19568 | 8404 | 8460 | 8420 | 4371 | 69744 | 26097 | 36466 | 3744438 | 249347 | 14569 | 51597 | 10219 | 32936000 | 360656 | 21971496 | 977000 | 37312 | 47306 | 53343 | 4627748 | 8772 | 14953 | 8388 | 7708 | 49396 | 2328 | 2984 | 5375 | 46859 | 35937 | 24531 | 9558 | 34750 | 17844 | 22040 | 43030 | 72938 | 35854 | 11066 | 13074 | 7326 | 3440 | 28184 | 17593 | 199250 | 30406 | 1349765 | 871376 | 550000 | 80094 |
| 10 | MiniOS | 52 | 5021 | 4620 | 5432 | 5911 | 9171 | 4898 | 5182 | 5038 | 1834 | 47452 | 8916 | 8471 | 134250 | 4809 | 1860 | 11842 | 2599 | 1257496 | 27875 | 1012504 | 79562 | 3867 | 9426 | 41531 | 186752 | 3804 | 1984 | 3998 | 4278 | 4236 | 922 | 1015 | 1984 | 11046 | 13484 | 3500 | 4140 | 17171 | 8290 | 6062 | 8314 | 11232 | 6609 | 8220 | 8343 | 3996 | 3274 | 3426 | 14952 | 377500 | 8968 | 3453 | 515874 | 376500 | 24406 |

### 管道扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 | 派生同页写 | 取消清理 | 策略往返 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 58 | 40800 | 5692 | 6838 | 7334 | 48787 | 8288 | 8450 | 8369 | 2198 | 194406 | 12367 | 12456 | 690250 | 42366 | 2602 | 39687 | 2138 | 3255504 | 69468 | 3050496 | 218062 | 11976 | 38976 | 18406 | 829748 | 3885 | 4750 | 4254 | 5631 | 27017 | 1968 | 2609 | 4625 | 42156 | 21812 | 45046 | 5136 | 27015 | 11227 | 15610 | 29224 | 51605 | 11966 | 9651 | 12368 | 7336 | 3380 | 23234 | 16842 | 221250 | 44312 | 1323203 | 814124 | 190874 | 37437 |
| 2 | MiniOS | 60 | 5352 | 4758 | 5914 | 6177 | 18644 | 4969 | 4976 | 5012 | 2746 | 113164 | 8782 | 8466 | 214188 | 7296 | 1658 | 28178 | 1941 | 2365496 | 41093 | 1907000 | 80750 | 4031 | 10251 | 50094 | 306752 | 2976 | 1953 | 4018 | 4438 | 4271 | 890 | 1015 | 1953 | 11250 | 13375 | 3468 | 4148 | 17718 | 8342 | 5879 | 8212 | 11211 | 6696 | 8494 | 8479 | 4158 | 3534 | 3632 | 15732 | 472374 | 9718 | 3562 | 731374 | 397374 | 26437 |
| 3 | MiniOS | 61 | 5291 | 4830 | 5976 | 6299 | 21688 | 5037 | 5010 | 5043 | 1768 | 106391 | 9140 | 8736 | 220937 | 5714 | 1694 | 34884 | 1876 | 2411000 | 36093 | 1927496 | 82312 | 4062 | 10543 | 50468 | 309752 | 3117 | 1968 | 4260 | 4589 | 4455 | 922 | 1000 | 1953 | 11437 | 14125 | 3609 | 4234 | 17359 | 8651 | 6207 | 8509 | 11510 | 6995 | 8812 | 8828 | 4290 | 3624 | 3807 | 16362 | 501500 | 9812 | 3687 | 757626 | 427124 | 41219 |
| 4 | 基准内核 | 60 | 50812 | 7132 | 9402 | 7789 | 36465 | 8316 | 8542 | 8442 | 2053 | 143816 | 11874 | 11928 | 641812 | 36963 | 1890 | 41797 | 1421 | 2947000 | 68109 | 2875000 | 218687 | 12007 | 41565 | 18562 | 770500 | 2993 | 4843 | 4218 | 5636 | 27008 | 1968 | 2593 | 4640 | 45156 | 21531 | 51203 | 5210 | 27218 | 11379 | 15874 | 29342 | 52202 | 12523 | 9964 | 12841 | 7462 | 3451 | 25211 | 17516 | 238500 | 49281 | 1285109 | 810750 | 183626 | 37250 |
| 5 | 基准内核 | 61 | 47618 | 6254 | 7506 | 8076 | 44344 | 8762 | 9327 | 8910 | 3683 | 766784 | 39025 | 49468 | 4045687 | 175622 | 5365 | 155836 | 6215 | 27774000 | 284234 | 21230000 | 1017750 | 33968 | 156632 | 15000 | 4127000 | 6689 | 17875 | 11658 | 15744 | 139768 | 5359 | 6703 | 11468 | 295781 | 80500 | 422859 | 15015 | 105953 | 34598 | 120362 | 264956 | 129544 | 13077 | 10710 | 13713 | 8578 | 3775 | 26536 | 19014 | 271874 | 44562 | 1291296 | 1280750 | 204876 | 38375 |
| 6 | MiniOS | 60 | 5339 | 4869 | 6052 | 6274 | 19118 | 5122 | 5010 | 5070 | 2591 | 111782 | 9049 | 8734 | 237938 | 7985 | 2020 | 31672 | 2833 | 2947000 | 37468 | 2070000 | 81750 | 4046 | 10430 | 47500 | 328248 | 5248 | 1953 | 4099 | 4431 | 4334 | 953 | 1062 | 1906 | 11672 | 14375 | 3781 | 4246 | 17859 | 8437 | 6074 | 8539 | 11628 | 6974 | 8822 | 8780 | 4156 | 3582 | 3896 | 16152 | 495626 | 10187 | 3609 | 857876 | 421874 | 30531 |
| 7 | MiniOS | 60 | 5420 | 4804 | 6280 | 6194 | 17654 | 5191 | 5124 | 4941 | 3107 | 144308 | 10881 | 11954 | 532625 | 12400 | 2570 | 71643 | 3672 | 3941000 | 49593 | 2641000 | 120063 | 3976 | 17566 | 81437 | 645500 | 6610 | 2703 | 5298 | 5528 | 5768 | 968 | 1203 | 2062 | 15922 | 15453 | 4093 | 5042 | 21859 | 9243 | 6719 | 9062 | 11964 | 9490 | 9673 | 8976 | 4284 | 3639 | 3758 | 18981 | 701624 | 10094 | 3593 | 861750 | 399000 | 26625 |
| 8 | 基准内核 | 62 | 54937 | 6412 | 7774 | 8166 | 45013 | 8528 | 8707 | 8824 | 2828 | 205206 | 11564 | 11435 | 687125 | 47760 | 2939 | 40983 | 2472 | 3337000 | 88140 | 3183496 | 223187 | 12375 | 41019 | 17718 | 977500 | 4020 | 4703 | 4234 | 5746 | 25438 | 1968 | 2625 | 4687 | 43593 | 20687 | 47750 | 5000 | 27109 | 11340 | 15612 | 28524 | 51252 | 12158 | 9816 | 12697 | 7498 | 3368 | 24822 | 16958 | 241500 | 51031 | 1285672 | 887000 | 200000 | 40062 |
| 9 | 基准内核 | 60 | 49835 | 5994 | 7082 | 7654 | 41952 | 8304 | 8682 | 8838 | 3696 | 193638 | 11676 | 11526 | 717687 | 44881 | 3173 | 42106 | 2578 | 3885000 | 87968 | 3203000 | 228750 | 11500 | 36160 | 4000 | 859252 | 4339 | 5031 | 5000 | 6512 | 36364 | 2015 | 2593 | 4640 | 49343 | 22281 | 52593 | 5078 | 28422 | 11788 | 15900 | 29405 | 51107 | 12114 | 9705 | 12519 | 7408 | 3404 | 25048 | 16902 | 224500 | 45937 | 1285047 | 739376 | 189750 | 36406 |
| 10 | MiniOS | 62 | 5411 | 4916 | 6130 | 6352 | 20873 | 5160 | 5176 | 5183 | 2944 | 108048 | 9364 | 8983 | 230250 | 7640 | 1666 | 36005 | 2163 | 2684504 | 36515 | 2041000 | 85500 | 4195 | 10694 | 50875 | 337248 | 3386 | 1984 | 4205 | 4666 | 4664 | 953 | 1000 | 1984 | 11703 | 14109 | 3546 | 4394 | 17531 | 8856 | 6241 | 8680 | 11741 | 7084 | 8952 | 8970 | 4268 | 3738 | 3804 | 16720 | 502874 | 10094 | 3671 | 751376 | 410000 | 26562 |

### 管道扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 | 派生同页写 | 取消清理 | 策略往返 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 60 | 66076 | 5913 | 7148 | 7752 | 51344 | 8623 | 8980 | 8744 | 4006 | 489102 | 12278 | 12204 | 942312 | 80416 | 2383 | 32322 | 3330 | 4072504 | 175203 | 3750000 | 225375 | 12586 | 40830 | 19594 | 988500 | 5650 | 4734 | 4346 | 5784 | 26356 | 2046 | 2578 | 4703 | 43156 | 20875 | 51593 | 5171 | 26453 | 11685 | 16053 | 29897 | 53022 | 12469 | 10029 | 13001 | 7538 | 3442 | 25012 | 16988 | 265124 | 47219 | 1305312 | 1158000 | 229624 | 43031 |
| 2 | MiniOS | 58 | 5204 | 4786 | 5937 | 6202 | 19704 | 4950 | 4883 | 4903 | 2073 | 176582 | 8965 | 8684 | 282875 | 10284 | 1903 | 28253 | 2864 | 3917000 | 54468 | 2282504 | 83625 | 4078 | 10314 | 81625 | 464500 | 5238 | 2000 | 4160 | 4505 | 4372 | 937 | 1015 | 2000 | 11359 | 13922 | 3531 | 4226 | 17422 | 8550 | 6033 | 8453 | 11502 | 6892 | 8724 | 8747 | 4171 | 3662 | 3730 | 16120 | 507874 | 9906 | 3562 | 824500 | 422874 | 26219 |
| 3 | MiniOS | 61 | 5332 | 4830 | 6008 | 6265 | 18566 | 5016 | 5032 | 5004 | 2141 | 164724 | 9157 | 8773 | 307813 | 9551 | 2324 | 30382 | 3234 | 3849000 | 54656 | 2449504 | 83750 | 4085 | 10390 | 72969 | 482000 | 5551 | 1968 | 4247 | 4532 | 4446 | 922 | 1047 | 1953 | 11453 | 14172 | 3656 | 4300 | 17500 | 8682 | 6084 | 8612 | 11610 | 6996 | 8857 | 8784 | 4214 | 3570 | 3772 | 16360 | 528750 | 9656 | 3625 | 861126 | 441250 | 28562 |
| 4 | 基准内核 | 61 | 62009 | 5842 | 7185 | 7762 | 41352 | 8714 | 8758 | 8772 | 4079 | 453830 | 12052 | 11950 | 871375 | 63246 | 3200 | 35632 | 4012 | 4291496 | 152812 | 4463504 | 233313 | 12539 | 8792 | 18469 | 1249500 | 6323 | 5140 | 4199 | 5763 | 18526 | 2187 | 2625 | 4750 | 46296 | 24343 | 43671 | 5285 | 26531 | 11552 | 15664 | 28470 | 50980 | 11994 | 9666 | 12318 | 7462 | 3326 | 24236 | 16726 | 248250 | 47437 | 1302734 | 1108000 | 229000 | 42781 |
| 5 | 基准内核 | 59 | 65520 | 5887 | 7243 | 7658 | 46206 | 8714 | 8952 | 8890 | 3618 | 536592 | 12168 | 12090 | 921937 | 58432 | 2612 | 41778 | 3454 | 4204000 | 192672 | 3906000 | 228125 | 12562 | 42260 | 19062 | 1082500 | 5879 | 4906 | 4614 | 6131 | 26830 | 2015 | 2625 | 4875 | 45797 | 22437 | 52172 | 5417 | 27921 | 12076 | 16434 | 29965 | 52624 | 12648 | 9943 | 13491 | 8228 | 3566 | 26072 | 20356 | 274126 | 42625 | 1307203 | 1092374 | 256250 | 40187 |
| 6 | MiniOS | 61 | 5406 | 4948 | 6055 | 6278 | 21006 | 5106 | 5138 | 5135 | 2220 | 209032 | 9321 | 8872 | 356562 | 12289 | 1747 | 35018 | 2917 | 4404000 | 64172 | 2709000 | 82813 | 4140 | 10478 | 76500 | 525752 | 5275 | 1906 | 4146 | 4547 | 4536 | 906 | 1015 | 1953 | 11562 | 14343 | 3500 | 4324 | 17609 | 8700 | 6204 | 8540 | 11612 | 6900 | 8684 | 9186 | 4292 | 3628 | 3796 | 16340 | 581374 | 10406 | 3625 | 962376 | 494000 | 26344 |
| 7 | MiniOS | 58 | 5286 | 4840 | 5945 | 6218 | 20884 | 5034 | 5053 | 4998 | 2145 | 207247 | 9164 | 8650 | 351625 | 9542 | 1826 | 35206 | 2895 | 4443000 | 65531 | 2734000 | 80813 | 4078 | 10406 | 77250 | 547748 | 5305 | 1875 | 4132 | 4679 | 4412 | 968 | 1015 | 1968 | 11484 | 14000 | 3672 | 4316 | 17156 | 8719 | 6110 | 8558 | 11576 | 6933 | 8711 | 8715 | 4258 | 3564 | 3682 | 16142 | 569374 | 10000 | 3609 | 962750 | 476624 | 25687 |
| 8 | 基准内核 | 64 | 73984 | 5898 | 7238 | 7734 | 47236 | 8798 | 8692 | 8685 | 3793 | 533436 | 41420 | 65408 | 5716000 | 219713 | 6154 | 206697 | 6308 | 24524496 | 529953 | 22233000 | 971688 | 38539 | 118596 | 66250 | 4525252 | 7573 | 18015 | 10404 | 23032 | 180622 | 4703 | 6578 | 15422 | 295890 | 21828 | 152265 | 10277 | 73484 | 36204 | 77369 | 42674 | 56952 | 12898 | 10222 | 13202 | 7760 | 3558 | 27863 | 20542 | 389750 | 50531 | 1300296 | 2493500 | 630874 | 47031 |
| 9 | 基准内核 | 62 | 66006 | 6197 | 7712 | 8004 | 40086 | 8746 | 8858 | 10118 | 4294 | 501178 | 12515 | 12636 | 1017937 | 60339 | 2823 | 41611 | 3562 | 4117000 | 159921 | 4064504 | 227563 | 12086 | 42422 | 20375 | 1118748 | 5972 | 4812 | 4413 | 5870 | 26519 | 2031 | 2609 | 4828 | 46890 | 20906 | 52531 | 5398 | 26968 | 11676 | 16333 | 30810 | 54230 | 12470 | 9970 | 12916 | 7606 | 3485 | 25418 | 17505 | 305874 | 47000 | 1304687 | 1103000 | 241124 | 44406 |
| 10 | MiniOS | 68 | 5262 | 4844 | 5944 | 6233 | 19186 | 5008 | 5000 | 5036 | 2176 | 210222 | 9168 | 8750 | 347687 | 12577 | 1853 | 34727 | 3008 | 4470000 | 64922 | 2678504 | 81375 | 4046 | 10387 | 77750 | 553500 | 5366 | 1937 | 4076 | 4480 | 4357 | 937 | 1047 | 1953 | 11562 | 14078 | 3500 | 4242 | 17843 | 8678 | 6160 | 8548 | 11549 | 6930 | 8630 | 8708 | 4206 | 3604 | 3751 | 16285 | 590500 | 9781 | 4140 | 1020500 | 493250 | 26093 |


### 调度策略扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 | 派生同页写 | 取消清理 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 54 | 6022 | 11384 | 5424 | 6096 | 14768 | 12067 | 12510 | 12728 | 2185 | 91762 | 36826 | 19464 | 259313 | 9196 | 3815 | 25608 | 4923 | 2248000 | 32218 | 2100000 | 213000 | 3961 | 23590 | 84875 | 284500 | 9250 | 4625 | 8824 | 5862 | 4218 | 937 | 1031 | 4312 | 30531 | 13312 | 3406 | 4039 | 17734 | 8228 | 7272 | 18862 | 24400 | 12126 | 12220 | 16696 | 4128 | 3345 | 3494 | 15456 | 929250 | 25531 | 8047 | 1664374 | 1108124 |

### 调度策略扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 | 派生同页写 | 取消清理 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 146 | 104486 | 17608 | 14616 | 11308 | 32610 | 9682 | 9147 | 8704 | 4580 | 72927 | 11994 | 11948 | 567063 | 37862 | 4561 | 14229 | 3445 | 3463496 | 40343 | 4356000 | 223625 | 11664 | 14189 | 32062 | 693252 | 3665 | 4750 | 4331 | 5968 | 39262 | 2047 | 2640 | 4750 | 46046 | 20765 | 24296 | 5296 | 28484 | 11996 | 16560 | 30952 | 192305 | 47326 | 28881 | 21743 | 15198 | 6334 | 99640 | 37350 | 976126 | 220750 | 1253281 | 5976250 | 1915000 |
| 2 | MiniOS | 146 | 5738 | 7393 | 5372 | 8044 | 11704 | 5788 | 6925 | 4744 | 3300 | 56813 | 8511 | 8863 | 325375 | 6001 | 3488 | 9848 | 3610 | 3155000 | 28984 | 1770000 | 76750 | 3750 | 9124 | 42437 | 222248 | 5499 | 2093 | 3910 | 4082 | 4223 | 937 | 1046 | 1984 | 11250 | 13406 | 3343 | 3988 | 16984 | 7940 | 5838 | 8229 | 10928 | 6402 | 8300 | 8086 | 3882 | 3355 | 3414 | 14848 | 362250 | 8594 | 4984 | 511126 | 366376 |
| 3 | MiniOS | 52 | 4999 | 4537 | 5192 | 6011 | 9126 | 4752 | 4796 | 4750 | 1865 | 47730 | 8650 | 8236 | 143000 | 5167 | 1947 | 10256 | 2630 | 1264496 | 27484 | 1008504 | 77438 | 3750 | 9169 | 41344 | 195500 | 3830 | 1906 | 3974 | 4162 | 4098 | 906 | 1000 | 1906 | 10484 | 13375 | 3406 | 4023 | 17953 | 8297 | 6022 | 8396 | 11061 | 6446 | 8354 | 8125 | 3876 | 3284 | 3432 | 14943 | 376000 | 8718 | 3359 | 504876 | 362624 |
| 4 | 基准内核 | 52 | 65086 | 8344 | 9955 | 10452 | 24286 | 9640 | 9326 | 9724 | 5224 | 74276 | 12164 | 12361 | 591625 | 36968 | 4792 | 14096 | 3574 | 3637000 | 44109 | 4312496 | 231625 | 13648 | 14242 | 20781 | 700252 | 3773 | 5000 | 4352 | 5974 | 28440 | 2125 | 2687 | 4906 | 44672 | 22062 | 26218 | 5472 | 28015 | 12350 | 16626 | 30998 | 54754 | 12698 | 10294 | 13218 | 7658 | 3537 | 25748 | 18647 | 196000 | 32093 | 1294922 | 879750 | 176374 |
| 5 | 基准内核 | 54 | 40196 | 6555 | 7761 | 15672 | 31928 | 9974 | 9348 | 9774 | 4835 | 74286 | 12060 | 12124 | 554562 | 38445 | 4650 | 14314 | 3508 | 3554000 | 40734 | 4109000 | 233625 | 11570 | 14753 | 48406 | 3236752 | 3757 | 4843 | 4588 | 6304 | 26791 | 2062 | 2671 | 4812 | 42984 | 20500 | 25156 | 5250 | 27078 | 11819 | 16747 | 31195 | 54988 | 12492 | 9906 | 12748 | 8424 | 3454 | 25401 | 17594 | 172750 | 33062 | 1363609 | 4874000 | 1451626 |
| 6 | MiniOS | 53 | 6030 | 4984 | 5202 | 10456 | 21900 | 5869 | 4818 | 4808 | 2968 | 64454 | 10976 | 8307 | 316313 | 8908 | 3670 | 15860 | 4333 | 2680000 | 29250 | 2295496 | 179313 | 8617 | 14200 | 68281 | 438748 | 6758 | 4390 | 5068 | 6128 | 4134 | 906 | 984 | 1890 | 10437 | 12984 | 3437 | 8742 | 17156 | 12120 | 6016 | 15716 | 20100 | 10216 | 14924 | 15443 | 5383 | 3234 | 4388 | 20975 | 770000 | 18031 | 3547 | 1499250 | 906750 |
| 7 | MiniOS | 54 | 5066 | 4780 | 5504 | 6188 | 9683 | 4934 | 4936 | 4933 | 1907 | 48758 | 8896 | 8538 | 140937 | 5078 | 1965 | 9604 | 2712 | 1505504 | 29875 | 1111496 | 85500 | 4156 | 10154 | 43937 | 205748 | 4074 | 1921 | 4057 | 4436 | 4298 | 922 | 1015 | 1937 | 10906 | 13500 | 3422 | 4128 | 17593 | 8235 | 6058 | 8776 | 12101 | 6742 | 8712 | 8362 | 4026 | 3324 | 3416 | 15311 | 390750 | 9031 | 3437 | 523374 | 386124 |
| 8 | 基准内核 | 52 | 32090 | 5976 | 7111 | 7599 | 19948 | 8702 | 9038 | 9775 | 11891 | 201046 | 23775 | 25570 | 1163938 | 38415 | 4637 | 13855 | 3732 | 4328504 | 53296 | 4778000 | 250750 | 13328 | 15434 | 22250 | 796000 | 3974 | 4781 | 4621 | 6366 | 60725 | 2062 | 3109 | 5297 | 89140 | 52515 | 36062 | 5882 | 44578 | 13701 | 17605 | 33568 | 76556 | 12734 | 10312 | 12770 | 7992 | 3444 | 25848 | 17979 | 194500 | 30906 | 1284687 | 930250 | 246500 |
| 9 | 基准内核 | 52 | 31364 | 5961 | 7103 | 7486 | 28894 | 9178 | 8664 | 8318 | 4422 | 68369 | 12223 | 11794 | 576313 | 34656 | 4362 | 13688 | 3449 | 3034000 | 37781 | 3819496 | 221687 | 11632 | 13104 | 18062 | 635000 | 3543 | 4734 | 5213 | 8842 | 24126 | 2078 | 2859 | 4828 | 59125 | 35375 | 50500 | 5535 | 27437 | 13923 | 16824 | 29641 | 51307 | 12144 | 9743 | 12390 | 8136 | 3384 | 24696 | 16890 | 165750 | 30281 | 1286562 | 775000 | 170250 |
| 10 | MiniOS | 58 | 6354 | 6438 | 9848 | 7570 | 15224 | 5872 | 6992 | 9136 | 3968 | 56679 | 27824 | 12700 | 412813 | 10815 | 2255 | 17602 | 3659 | 2084496 | 27640 | 2451496 | 82188 | 3992 | 11156 | 42593 | 683000 | 6474 | 4484 | 5466 | 4310 | 4368 | 937 | 1046 | 2015 | 11093 | 13609 | 3718 | 4253 | 18687 | 8917 | 6194 | 8807 | 11890 | 7024 | 9152 | 8712 | 4071 | 3456 | 3406 | 15652 | 388000 | 8937 | 3453 | 533376 | 378876 |

### 调度策略扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 | 派生同页写 | 取消清理 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 154 | 76136 | 9473 | 7902 | 9107 | 141698 | 17338 | 20183 | 25060 | 9102 | 2471545 | 188151 | 37590 | 6864750 | 475582 | 13684 | 236076 | 5938 | 107880496 | 221968 | 101334504 | 3173875 | 538101 | 63932 | 11562 | 3949000 | 23443 | 14375 | 12207 | 18358 | 621701 | 2125 | 4625 | 23390 | 269781 | 102984 | 911328 | 14777 | 181203 | 37964 | 247788 | 486784 | 350534 | 29994 | 21628 | 24912 | 13216 | 5259 | 118965 | 43405 | 1919000 | 144968 | 2237875 | 5547124 | 1939626 |
| 2 | MiniOS | 60 | 5471 | 4940 | 6016 | 8527 | 36412 | 10560 | 13568 | 15076 | 3424 | 507114 | 56508 | 14712 | 706500 | 12575 | 2861 | 60911 | 4891 | 12996496 | 118031 | 4984496 | 308937 | 10046 | 204127 | 181687 | 1217500 | 6921 | 4375 | 7238 | 8008 | 5976 | 922 | 1015 | 1922 | 32734 | 21640 | 11687 | 9476 | 58359 | 18526 | 7798 | 10414 | 14802 | 11152 | 24850 | 45676 | 20633 | 22783 | 12802 | 34199 | 1814750 | 19062 | 7031 | 2274374 | 1069126 |
| 3 | MiniOS | 64 | 5420 | 4985 | 6742 | 8196 | 91252 | 5483 | 5398 | 5442 | 4128 | 157071 | 11420 | 9058 | 291625 | 10857 | 3014 | 54123 | 2676 | 5306000 | 80546 | 4148504 | 92375 | 5218 | 12232 | 70375 | 621500 | 6989 | 1984 | 4660 | 4883 | 4470 | 937 | 1015 | 1953 | 11250 | 14390 | 3578 | 4269 | 18890 | 8908 | 7488 | 10387 | 12188 | 7082 | 11029 | 14764 | 4685 | 3729 | 4082 | 20433 | 955000 | 10562 | 3671 | 1549874 | 953876 |
| 4 | 基准内核 | 199 | 180473 | 10555 | 13654 | 14618 | 113662 | 13236 | 12405 | 11736 | 5558 | 383272 | 12620 | 15594 | 1466875 | 73171 | 4093 | 56080 | 4536 | 6512496 | 88875 | 3840504 | 227312 | 12304 | 69858 | 40156 | 3014000 | 7480 | 4859 | 8509 | 9608 | 56626 | 4109 | 3546 | 13203 | 133500 | 53843 | 139578 | 15191 | 45281 | 21504 | 36368 | 54118 | 110743 | 15284 | 10916 | 12957 | 7814 | 3541 | 27435 | 18454 | 503500 | 92844 | 1317578 | 1351000 | 218000 |
| 5 | 基准内核 | 60 | 53656 | 7530 | 7560 | 7998 | 61223 | 10337 | 10279 | 10916 | 3936 | 254409 | 22194 | 21154 | 4593250 | 173630 | 5852 | 173908 | 5045 | 5617000 | 141312 | 5902496 | 307875 | 21335 | 57162 | 21031 | 1913500 | 6920 | 4984 | 4608 | 6134 | 35062 | 3671 | 3078 | 7422 | 273078 | 76281 | 173156 | 9890 | 103672 | 27545 | 46892 | 92356 | 114244 | 14386 | 11458 | 14530 | 10111 | 8305 | 40460 | 18150 | 225624 | 44094 | 1324828 | 1403500 | 205250 |
| 6 | MiniOS | 84 | 5473 | 4989 | 5998 | 6717 | 21158 | 5314 | 5688 | 6521 | 2921 | 123505 | 9854 | 9882 | 331937 | 12055 | 2973 | 43256 | 3570 | 4104504 | 87218 | 3375000 | 86750 | 4164 | 25664 | 54781 | 359000 | 5987 | 2000 | 4516 | 6248 | 6148 | 937 | 1062 | 1968 | 12375 | 15578 | 3953 | 4347 | 25109 | 9266 | 6742 | 9290 | 11862 | 7100 | 9242 | 9120 | 4629 | 3746 | 4100 | 17895 | 1401500 | 11031 | 23937 | 1067124 | 590376 |
| 7 | MiniOS | 61 | 5512 | 4946 | 5900 | 6499 | 30928 | 12703 | 6009 | 11106 | 3570 | 258270 | 16626 | 21457 | 692313 | 13809 | 3321 | 79682 | 4440 | 6782504 | 93468 | 3281000 | 83875 | 4078 | 12452 | 68875 | 631748 | 6639 | 1968 | 4104 | 4846 | 4826 | 921 | 1031 | 1953 | 11187 | 13968 | 3875 | 4218 | 17843 | 8732 | 6857 | 9516 | 11770 | 7012 | 9665 | 9210 | 4908 | 3596 | 3711 | 17498 | 639000 | 9625 | 4218 | 1007500 | 565000 |
| 8 | 基准内核 | 60 | 72556 | 6606 | 7653 | 9040 | 75486 | 9208 | 10846 | 9621 | 5816 | 285013 | 12224 | 13265 | 1637937 | 112624 | 5006 | 46405 | 4867 | 5022000 | 118718 | 5321496 | 230187 | 12546 | 64450 | 22187 | 2120752 | 6386 | 5093 | 7186 | 7028 | 40843 | 2078 | 2656 | 4781 | 45015 | 23906 | 100687 | 5453 | 31000 | 12244 | 16708 | 34488 | 58618 | 13652 | 11034 | 12786 | 8084 | 4018 | 30198 | 17928 | 629500 | 113375 | 1117203 | 2155500 | 475750 |
| 9 | 基准内核 | 63 | 54599 | 5935 | 7038 | 8030 | 121536 | 17694 | 14564 | 17582 | 5855 | 567206 | 20080 | 19844 | 1302812 | 113058 | 7052 | 208823 | 6287 | 45701000 | 448312 | 17701000 | 1305375 | 77093 | 246175 | 10906 | 5432000 | 6806 | 15234 | 11120 | 16684 | 244932 | 12531 | 8609 | 18828 | 216500 | 97687 | 419765 | 17824 | 115375 | 44197 | 132974 | 324616 | 816756 | 72724 | 27266 | 55433 | 21034 | 7034 | 137794 | 34006 | 1387500 | 149375 | 1309984 | 5631624 | 4183124 |
| 10 | MiniOS | 162 | 10736 | 14876 | 27534 | 19857 | 132602 | 19830 | 26815 | 17942 | 4207 | 220967 | 17735 | 12566 | 602188 | 11234 | 3102 | 65379 | 3994 | 6040496 | 51468 | 2515000 | 93812 | 4945 | 14557 | 96531 | 669252 | 6218 | 1953 | 5677 | 5831 | 4533 | 953 | 1000 | 2031 | 15203 | 14859 | 3562 | 7496 | 19812 | 9606 | 6803 | 9574 | 14114 | 7804 | 10897 | 10299 | 4864 | 4000 | 4972 | 18622 | 790626 | 9750 | 3625 | 1070126 | 415876 |

### 调度策略扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 | 派生同页写 | 取消清理 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 61 | 77772 | 9994 | 8228 | 8216 | 62712 | 8577 | 8688 | 8576 | 4117 | 1140228 | 12160 | 13344 | 1812938 | 99126 | 4756 | 49364 | 6038 | 9303496 | 193250 | 6056496 | 231313 | 17015 | 46746 | 42375 | 3233248 | 7519 | 4968 | 5002 | 6607 | 41162 | 2125 | 2828 | 4781 | 46906 | 26515 | 97984 | 5734 | 30906 | 12992 | 16466 | 31314 | 59202 | 12752 | 10694 | 13131 | 7724 | 3442 | 27393 | 17482 | 244750 | 47312 | 1320500 | 2038250 | 295624 |
| 2 | MiniOS | 63 | 5454 | 5062 | 6037 | 6511 | 20868 | 5194 | 5220 | 5238 | 2384 | 244608 | 9378 | 9004 | 319563 | 12018 | 2226 | 31934 | 3133 | 4475496 | 58390 | 2761000 | 87563 | 4226 | 11341 | 85875 | 443752 | 6016 | 4343 | 9661 | 10494 | 4774 | 953 | 1015 | 1953 | 13797 | 14796 | 3546 | 4332 | 18015 | 9068 | 6540 | 9062 | 11936 | 7092 | 9140 | 8866 | 4334 | 3665 | 3739 | 16494 | 561126 | 10062 | 3734 | 939500 | 482376 |
| 3 | MiniOS | 61 | 5399 | 4896 | 5918 | 6626 | 19468 | 5204 | 5176 | 5416 | 2249 | 228374 | 9058 | 8644 | 411313 | 11488 | 2208 | 33363 | 3908 | 4366504 | 56640 | 3129504 | 85125 | 4046 | 10798 | 92843 | 541500 | 5775 | 1906 | 4186 | 4542 | 4476 | 922 | 1062 | 2000 | 11187 | 14031 | 3609 | 4347 | 18015 | 8722 | 6182 | 8544 | 11422 | 7022 | 9056 | 8850 | 4232 | 3570 | 3696 | 16428 | 586250 | 9344 | 3593 | 928750 | 462750 |
| 4 | 基准内核 | 98 | 176535 | 6826 | 8448 | 8800 | 71916 | 11640 | 11742 | 10251 | 4294 | 457182 | 13098 | 13851 | 1363375 | 82952 | 3551 | 38803 | 4601 | 5740000 | 271984 | 9590504 | 348187 | 35460 | 90592 | 55000 | 3843500 | 8158 | 17203 | 6800 | 10248 | 64094 | 5031 | 7562 | 7312 | 137609 | 46890 | 217156 | 13425 | 35109 | 22604 | 34390 | 61626 | 60032 | 16455 | 15894 | 17979 | 12082 | 5572 | 38526 | 28540 | 916250 | 86031 | 1314640 | 3240000 | 1154750 |
| 5 | 基准内核 | 161 | 989423 | 19216 | 23423 | 25790 | 387565 | 30399 | 35463 | 70982 | 5761 | 3046151 | 34066 | 39475 | 2827687 | 130064 | 5220 | 78588 | 5279 | 5743496 | 166703 | 5684504 | 224000 | 12515 | 55284 | 23937 | 1390500 | 6470 | 4968 | 4632 | 6138 | 32434 | 2078 | 2906 | 4875 | 45172 | 28765 | 89718 | 5578 | 27609 | 12580 | 16910 | 31574 | 66592 | 13748 | 10434 | 13338 | 7987 | 3619 | 35050 | 18568 | 637000 | 80594 | 1326109 | 6263750 | 1545374 |
| 6 | MiniOS | 60 | 5668 | 6123 | 6429 | 6560 | 193274 | 9404 | 5340 | 10762 | 2879 | 290100 | 10398 | 9068 | 850188 | 14563 | 2382 | 47344 | 3236 | 5624496 | 64640 | 3456496 | 86188 | 4211 | 12292 | 137250 | 701252 | 6152 | 2172 | 4568 | 6181 | 5368 | 906 | 1000 | 1890 | 11062 | 13984 | 3547 | 4261 | 17703 | 9160 | 6861 | 10894 | 11836 | 7046 | 9011 | 9122 | 5044 | 3564 | 3690 | 16958 | 815500 | 10625 | 3640 | 1088500 | 688000 |
| 7 | MiniOS | 61 | 5551 | 5367 | 6318 | 6829 | 17732 | 5321 | 5273 | 5174 | 2658 | 203696 | 9516 | 12399 | 912937 | 14610 | 3401 | 116098 | 3918 | 14095496 | 85031 | 4093504 | 84563 | 4101 | 10696 | 83469 | 481748 | 5693 | 1968 | 4160 | 4462 | 4436 | 937 | 1031 | 1984 | 11031 | 14187 | 3453 | 4242 | 18078 | 8608 | 6226 | 8670 | 11758 | 6930 | 9142 | 8906 | 4255 | 3662 | 3742 | 16538 | 630250 | 9687 | 3672 | 939250 | 462750 |
| 8 | 基准内核 | 61 | 82711 | 6078 | 7015 | 7510 | 49462 | 8694 | 9141 | 8646 | 4264 | 446337 | 12666 | 12071 | 1084562 | 85772 | 3937 | 41896 | 3715 | 4715000 | 163656 | 3948504 | 219813 | 12648 | 24604 | 18750 | 4873748 | 7003 | 5328 | 4292 | 5905 | 28018 | 2156 | 2656 | 4750 | 45015 | 21046 | 47531 | 5292 | 31093 | 11764 | 16192 | 30130 | 52867 | 12289 | 9978 | 12638 | 7526 | 3427 | 80902 | 44104 | 1735000 | 104312 | 1352546 | 2383876 | 229750 |
| 9 | 基准内核 | 60 | 82181 | 7454 | 8056 | 8190 | 85925 | 13594 | 10094 | 9549 | 4144 | 521400 | 12620 | 12851 | 1454812 | 109961 | 3611 | 51464 | 4374 | 7140000 | 409109 | 6139000 | 239000 | 13500 | 33395 | 21750 | 1796000 | 6761 | 5250 | 5062 | 6551 | 70946 | 2078 | 2671 | 4875 | 61562 | 26234 | 104437 | 5789 | 31906 | 13880 | 20100 | 39774 | 66836 | 15814 | 16442 | 15078 | 8750 | 3716 | 27828 | 19521 | 388500 | 51187 | 1237718 | 1476124 | 310374 |
| 10 | MiniOS | 60 | 5422 | 4964 | 5806 | 6452 | 20604 | 5138 | 5166 | 5120 | 2475 | 485994 | 15393 | 9498 | 385312 | 12439 | 2163 | 82956 | 4007 | 9936000 | 168218 | 6133000 | 88938 | 9476 | 25864 | 150406 | 823748 | 5303 | 2062 | 5650 | 6042 | 6711 | 922 | 1015 | 1937 | 11656 | 14796 | 3500 | 4261 | 18093 | 10854 | 8095 | 13405 | 16180 | 16490 | 11095 | 11874 | 11621 | 11236 | 4529 | 21437 | 2025500 | 24656 | 9578 | 2107000 | 386000 |


### 取消扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 | 派生同页写 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 52 | 5020 | 9272 | 5318 | 5956 | 14438 | 11819 | 12343 | 12298 | 1873 | 47210 | 8412 | 8138 | 133750 | 5000 | 1960 | 9416 | 2050 | 1256000 | 27687 | 1038000 | 80312 | 3757 | 9352 | 41843 | 195000 | 3773 | 1875 | 3857 | 4316 | 4208 | 1015 | 984 | 1859 | 10718 | 13703 | 3468 | 4050 | 17781 | 8106 | 5901 | 8332 | 11190 | 6590 | 8632 | 8160 | 3914 | 3398 | 3482 | 15487 | 369750 | 8625 | 3437 | 510500 |

### 取消扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 | 派生同页写 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 51 | 30462 | 5952 | 7171 | 7274 | 18807 | 8256 | 8369 | 8260 | 4318 | 69072 | 11110 | 11025 | 518750 | 33075 | 4314 | 13147 | 3319 | 3477504 | 37953 | 3508000 | 217375 | 11500 | 13433 | 17437 | 597000 | 3517 | 4593 | 4168 | 5604 | 27374 | 2000 | 2562 | 4906 | 38859 | 19750 | 23750 | 5085 | 25890 | 11344 | 16131 | 28921 | 51364 | 11630 | 9562 | 11896 | 7836 | 3344 | 23596 | 16875 | 159500 | 29094 | 1307046 | 741124 |
| 2 | MiniOS | 52 | 4800 | 4420 | 5196 | 5664 | 8814 | 4656 | 4694 | 4663 | 1815 | 46003 | 8308 | 7914 | 136750 | 4879 | 1892 | 11454 | 1986 | 1236000 | 27640 | 997000 | 76625 | 3757 | 8985 | 41062 | 189752 | 3624 | 1890 | 3835 | 4040 | 4350 | 1078 | 1375 | 1890 | 10234 | 12812 | 3281 | 3902 | 16609 | 7750 | 5720 | 8346 | 11058 | 6314 | 8245 | 7850 | 3845 | 3288 | 3290 | 15056 | 371500 | 8437 | 3359 | 503124 |
| 3 | MiniOS | 55 | 5043 | 4637 | 5418 | 5978 | 9222 | 4788 | 4816 | 4811 | 1834 | 46602 | 8390 | 8046 | 138063 | 5101 | 2010 | 14654 | 2172 | 1239504 | 27718 | 1036504 | 78500 | 3820 | 9314 | 41781 | 189752 | 3685 | 1843 | 3789 | 4112 | 4075 | 890 | 968 | 1859 | 10343 | 13234 | 3296 | 3941 | 16750 | 8018 | 6174 | 8672 | 11566 | 6498 | 9478 | 9956 | 6588 | 3347 | 3468 | 15865 | 513000 | 8812 | 3500 | 573250 |
| 4 | 基准内核 | 52 | 30384 | 5656 | 7016 | 7336 | 19157 | 8448 | 8608 | 8358 | 4334 | 68507 | 11246 | 11142 | 501937 | 32591 | 4273 | 13242 | 3345 | 3051504 | 41906 | 3682504 | 235313 | 12695 | 13326 | 18656 | 576248 | 3491 | 4593 | 4134 | 5533 | 27438 | 2062 | 2531 | 4547 | 40750 | 20765 | 23734 | 5003 | 25296 | 11072 | 15582 | 28394 | 50764 | 11826 | 9607 | 12103 | 7858 | 3388 | 23680 | 17062 | 154000 | 29281 | 1282890 | 1009876 |
| 5 | 基准内核 | 148 | 33300 | 7275 | 8696 | 9331 | 35608 | 8597 | 22384 | 9282 | 4937 | 129730 | 11543 | 11450 | 554313 | 91516 | 9645 | 14153 | 4100 | 14068504 | 47000 | 3960000 | 229375 | 11875 | 14122 | 19500 | 677500 | 8017 | 14765 | 10814 | 12942 | 26031 | 2031 | 2671 | 4843 | 45937 | 22031 | 25172 | 5207 | 26234 | 22377 | 51188 | 30158 | 57528 | 30628 | 10494 | 12674 | 8309 | 3488 | 40420 | 35432 | 1142626 | 82062 | 1154093 | 821250 |
| 6 | MiniOS | 52 | 5032 | 4526 | 5389 | 6274 | 16534 | 9090 | 4946 | 5769 | 3278 | 85431 | 12881 | 11930 | 403250 | 10323 | 3359 | 18422 | 3792 | 2570496 | 58187 | 3133000 | 80438 | 3968 | 14480 | 93781 | 407500 | 4734 | 1859 | 3809 | 4162 | 4059 | 890 | 1000 | 1906 | 10578 | 13156 | 3359 | 3996 | 16890 | 7985 | 5826 | 13280 | 15847 | 10599 | 9178 | 16558 | 5554 | 5200 | 7112 | 24888 | 620874 | 9000 | 4484 | 535500 |
| 7 | MiniOS | 148 | 6870 | 4550 | 5182 | 5876 | 9128 | 4670 | 4688 | 4696 | 2093 | 87225 | 13772 | 18362 | 375688 | 5638 | 1942 | 9293 | 2452 | 3426000 | 63250 | 2933000 | 206437 | 9265 | 23188 | 41687 | 522000 | 8045 | 4718 | 6256 | 4132 | 4275 | 859 | 968 | 1797 | 10203 | 12906 | 3281 | 3941 | 16828 | 8693 | 5771 | 8304 | 11072 | 6438 | 8354 | 7968 | 3878 | 3239 | 3356 | 15080 | 364750 | 8406 | 3281 | 504500 |
| 8 | 基准内核 | 52 | 29573 | 5565 | 6965 | 7292 | 18779 | 8110 | 8294 | 8291 | 4242 | 66337 | 11046 | 10818 | 494500 | 34078 | 4269 | 13462 | 3301 | 2803000 | 42796 | 3583496 | 217312 | 11578 | 13084 | 17531 | 550752 | 3442 | 4515 | 4100 | 5603 | 27048 | 1984 | 2562 | 4547 | 39593 | 20078 | 22500 | 4945 | 25609 | 11110 | 15100 | 27564 | 49573 | 11926 | 9607 | 12152 | 7188 | 3293 | 23327 | 16579 | 166250 | 29969 | 1322203 | 1185876 |
| 9 | 基准内核 | 53 | 30456 | 5685 | 6935 | 7293 | 19074 | 8308 | 8416 | 8334 | 4356 | 67782 | 10856 | 10904 | 503875 | 32934 | 4184 | 13146 | 3262 | 2964496 | 37500 | 3518504 | 230750 | 11593 | 12866 | 17500 | 571000 | 3397 | 4437 | 4076 | 5376 | 27704 | 1890 | 2609 | 4453 | 41718 | 19703 | 28109 | 4960 | 24281 | 10948 | 15408 | 28740 | 50826 | 11639 | 9448 | 11810 | 7680 | 3354 | 23733 | 16630 | 149874 | 29469 | 1321172 | 1155626 |
| 10 | MiniOS | 51 | 4900 | 4401 | 5100 | 5650 | 8726 | 4555 | 4562 | 4700 | 1817 | 44988 | 8160 | 7792 | 134375 | 4742 | 1834 | 11198 | 1945 | 1186496 | 26828 | 1008504 | 75000 | 3656 | 8798 | 41375 | 184252 | 3581 | 1828 | 3731 | 3994 | 3950 | 875 | 968 | 1828 | 10109 | 12640 | 3250 | 3878 | 16343 | 7644 | 5580 | 7944 | 10651 | 6230 | 8110 | 7766 | 3680 | 3220 | 3307 | 14592 | 362000 | 8250 | 3250 | 487750 |

### 取消扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 | 派生同页写 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 60 | 43876 | 5838 | 7068 | 7350 | 46343 | 8350 | 8512 | 8414 | 2163 | 146824 | 11334 | 11469 | 632625 | 36325 | 1852 | 41778 | 1578 | 2979496 | 72500 | 2932000 | 219625 | 12476 | 41992 | 20625 | 860500 | 3677 | 4687 | 4318 | 6026 | 26934 | 1984 | 2640 | 4750 | 44687 | 22375 | 49968 | 5105 | 26312 | 11549 | 15972 | 31199 | 53908 | 12146 | 9773 | 12718 | 7550 | 3516 | 26320 | 17544 | 258500 | 44187 | 1279843 | 818126 |
| 2 | MiniOS | 62 | 5324 | 4910 | 6122 | 6322 | 21660 | 5420 | 5382 | 5385 | 2724 | 112533 | 9156 | 8710 | 236750 | 7594 | 1984 | 33111 | 2146 | 2839000 | 40047 | 1986496 | 83500 | 4156 | 11143 | 55812 | 375252 | 4982 | 1906 | 4212 | 4599 | 4526 | 968 | 1031 | 1937 | 11578 | 14609 | 3703 | 4589 | 17859 | 8748 | 6240 | 8916 | 11738 | 7010 | 8980 | 8756 | 4180 | 3635 | 3762 | 16606 | 468500 | 9594 | 3672 | 736750 |
| 3 | MiniOS | 60 | 5388 | 4872 | 5997 | 6366 | 21694 | 5152 | 5142 | 5152 | 2732 | 112751 | 9288 | 8879 | 239625 | 7314 | 2066 | 34643 | 1905 | 2585504 | 38578 | 2019000 | 90250 | 4367 | 10559 | 52437 | 344248 | 4732 | 1906 | 4302 | 4555 | 4536 | 890 | 1031 | 1922 | 11234 | 14328 | 3609 | 4308 | 17671 | 8794 | 6198 | 8598 | 11614 | 6977 | 9138 | 8835 | 4294 | 3685 | 3822 | 16688 | 485000 | 9656 | 3703 | 748250 |
| 4 | 基准内核 | 60 | 48376 | 5719 | 7020 | 7392 | 45272 | 8529 | 8686 | 8564 | 2705 | 188960 | 11160 | 11110 | 664250 | 42904 | 2675 | 41252 | 2423 | 3504504 | 79297 | 2952504 | 217625 | 12312 | 41106 | 17718 | 838500 | 4297 | 4593 | 4244 | 5556 | 26675 | 2015 | 2562 | 4593 | 43703 | 22547 | 51312 | 5031 | 26437 | 11205 | 15548 | 28554 | 50678 | 12269 | 9776 | 12427 | 7359 | 3384 | 23906 | 17096 | 217250 | 60437 | 1282812 | 782500 |
| 5 | 基准内核 | 60 | 49928 | 5766 | 7179 | 7515 | 45359 | 8477 | 8946 | 8566 | 2588 | 157964 | 12523 | 11668 | 660875 | 38853 | 2709 | 40904 | 1434 | 2896504 | 78656 | 2969504 | 226500 | 12187 | 41375 | 17937 | 836000 | 4421 | 4734 | 4298 | 5718 | 26180 | 1953 | 2562 | 4578 | 43062 | 21437 | 49765 | 5140 | 26046 | 11266 | 15767 | 29574 | 51600 | 12402 | 9854 | 12374 | 7514 | 3509 | 26246 | 17124 | 221874 | 45312 | 1321984 | 812250 |
| 6 | MiniOS | 62 | 5423 | 4926 | 5950 | 6448 | 19524 | 5131 | 5152 | 5134 | 1941 | 107175 | 9336 | 8908 | 256062 | 6984 | 1628 | 35086 | 2138 | 2529504 | 43968 | 1948000 | 84313 | 4085 | 10296 | 50187 | 325500 | 2977 | 1906 | 4093 | 4558 | 4608 | 906 | 1078 | 1922 | 11437 | 14468 | 3875 | 4335 | 17718 | 8690 | 6264 | 8845 | 11690 | 6940 | 9036 | 8885 | 4260 | 3603 | 3748 | 16769 | 484750 | 9781 | 3671 | 781126 |
| 7 | MiniOS | 163 | 8486 | 8864 | 10235 | 11990 | 45964 | 5536 | 5494 | 5502 | 2754 | 109765 | 9163 | 8842 | 240000 | 7360 | 2138 | 35392 | 2072 | 2533504 | 36859 | 1928000 | 83812 | 4101 | 10416 | 53062 | 337752 | 4302 | 1906 | 4213 | 4554 | 4636 | 906 | 1031 | 1922 | 11515 | 14375 | 3656 | 4347 | 17718 | 8712 | 6236 | 8752 | 11593 | 7088 | 9146 | 16334 | 6958 | 4030 | 4484 | 23742 | 1368124 | 34781 | 9968 | 2251624 |
| 8 | 基准内核 | 60 | 50977 | 6012 | 7454 | 7648 | 46670 | 8570 | 8918 | 8830 | 3056 | 187015 | 11974 | 12030 | 686062 | 48476 | 2751 | 41679 | 2457 | 3802000 | 104578 | 3554000 | 231688 | 12062 | 35462 | 20187 | 946000 | 5028 | 5125 | 4300 | 6164 | 32260 | 2031 | 2672 | 4843 | 45593 | 23890 | 52203 | 5246 | 27343 | 11766 | 16244 | 29540 | 65363 | 28984 | 10237 | 12636 | 7560 | 3484 | 25492 | 17390 | 228500 | 48156 | 1324000 | 3693376 |
| 9 | 基准内核 | 71 | 49933 | 5931 | 7172 | 7560 | 47342 | 8674 | 9020 | 8829 | 2843 | 192655 | 12132 | 12098 | 732625 | 53274 | 3332 | 38800 | 2309 | 3195000 | 81500 | 3116496 | 222563 | 11625 | 41104 | 18719 | 2629000 | 6751 | 15750 | 7790 | 14529 | 74820 | 2453 | 6828 | 11297 | 167593 | 61656 | 239531 | 10652 | 65609 | 25095 | 46686 | 46999 | 53588 | 12211 | 9966 | 12164 | 7350 | 3418 | 24587 | 18632 | 236250 | 46594 | 1283062 | 774124 |
| 10 | MiniOS | 61 | 5298 | 4827 | 5918 | 6249 | 22001 | 5055 | 5040 | 5106 | 2693 | 112321 | 9204 | 8884 | 240625 | 7579 | 2077 | 32172 | 1915 | 2901000 | 38578 | 1937496 | 85875 | 4211 | 10512 | 51750 | 339500 | 4635 | 1953 | 4245 | 4626 | 4496 | 906 | 1062 | 1953 | 11625 | 14218 | 3922 | 4292 | 17547 | 8720 | 6246 | 8866 | 11670 | 7052 | 9254 | 8914 | 4284 | 3658 | 3796 | 16849 | 489250 | 9687 | 3687 | 743000 |

### 取消扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 | 派生同页写 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 60 | 72718 | 5718 | 6952 | 7425 | 46016 | 8542 | 8736 | 8680 | 3703 | 547556 | 11454 | 11610 | 810750 | 62583 | 3183 | 41762 | 3815 | 4250000 | 203093 | 4029496 | 218812 | 12132 | 41356 | 18656 | 1050248 | 6442 | 4687 | 4160 | 5845 | 32786 | 2297 | 3078 | 5359 | 49281 | 24484 | 52625 | 5765 | 31172 | 13178 | 18252 | 33329 | 55862 | 15016 | 11672 | 14925 | 8304 | 3651 | 26321 | 18310 | 311376 | 59437 | 1280547 | 929376 |
| 2 | MiniOS | 62 | 5404 | 4962 | 5891 | 6389 | 20974 | 5072 | 5083 | 5100 | 2304 | 230974 | 10524 | 9968 | 352812 | 12612 | 2397 | 35204 | 3230 | 5186000 | 66265 | 2835496 | 92750 | 4085 | 10599 | 83593 | 615000 | 6101 | 2031 | 4275 | 4548 | 4434 | 890 | 968 | 1859 | 11468 | 14297 | 3672 | 4324 | 17703 | 8684 | 6198 | 8674 | 11703 | 7200 | 9012 | 8788 | 4400 | 3679 | 3741 | 16700 | 577376 | 9937 | 3718 | 952876 |
| 3 | MiniOS | 60 | 5310 | 4800 | 5774 | 6139 | 21148 | 4994 | 4982 | 4955 | 2309 | 229788 | 9892 | 9130 | 391063 | 12269 | 2157 | 36250 | 3143 | 4257496 | 62468 | 2545000 | 83000 | 4015 | 10358 | 80968 | 518748 | 5470 | 1875 | 4089 | 4426 | 4343 | 859 | 984 | 1828 | 11047 | 13921 | 3656 | 4265 | 17750 | 9473 | 6059 | 8405 | 11359 | 6797 | 8900 | 8777 | 4238 | 3596 | 3620 | 16470 | 582126 | 9437 | 3609 | 978250 |
| 4 | 基准内核 | 62 | 72288 | 6024 | 7336 | 7609 | 49870 | 8840 | 8882 | 8810 | 4171 | 597397 | 11746 | 11521 | 874687 | 65337 | 3061 | 40284 | 3744 | 4209504 | 201547 | 4157000 | 226875 | 12851 | 41770 | 21375 | 1044500 | 6389 | 4765 | 4543 | 5806 | 25303 | 2046 | 2640 | 4750 | 43156 | 21453 | 50765 | 5164 | 26281 | 11962 | 16777 | 30582 | 53440 | 12266 | 9940 | 12606 | 7577 | 3478 | 26482 | 17602 | 339000 | 45500 | 1283234 | 985876 |
| 5 | 基准内核 | 60 | 73008 | 5790 | 7164 | 7500 | 45590 | 8622 | 8982 | 8690 | 3708 | 536062 | 11853 | 11728 | 862500 | 61023 | 3221 | 41534 | 4118 | 4445000 | 202203 | 3987000 | 222313 | 12398 | 41037 | 20593 | 1053248 | 6370 | 4703 | 4360 | 5910 | 25834 | 2047 | 2625 | 4812 | 45890 | 23609 | 39578 | 5195 | 29171 | 12152 | 19462 | 30334 | 54148 | 12682 | 10067 | 12932 | 7920 | 3436 | 25754 | 17626 | 300250 | 46343 | 1285718 | 954750 |
| 6 | MiniOS | 62 | 5413 | 4953 | 5889 | 6289 | 21464 | 5118 | 5150 | 5480 | 2368 | 216968 | 9354 | 8806 | 365500 | 12491 | 2150 | 35164 | 3113 | 4377000 | 66015 | 2694504 | 86125 | 4140 | 10646 | 82187 | 544500 | 5605 | 1984 | 4147 | 4647 | 4460 | 906 | 1031 | 1906 | 11437 | 14547 | 3625 | 4265 | 17687 | 8773 | 6106 | 8660 | 11626 | 6948 | 9062 | 8950 | 4204 | 3598 | 3768 | 16615 | 619874 | 9656 | 3718 | 954000 |
| 7 | MiniOS | 60 | 5480 | 4782 | 5829 | 6159 | 20706 | 4966 | 4964 | 4928 | 2342 | 214694 | 8994 | 8562 | 373562 | 12724 | 2177 | 34936 | 3028 | 4468000 | 62156 | 2681504 | 81813 | 4093 | 10319 | 78187 | 554748 | 5510 | 1859 | 4112 | 4441 | 4291 | 875 | 968 | 1812 | 10828 | 13656 | 3640 | 4277 | 17343 | 8424 | 6026 | 8414 | 11284 | 6758 | 8884 | 8598 | 4398 | 3624 | 3654 | 16142 | 614750 | 9687 | 3625 | 959126 |
| 8 | 基准内核 | 60 | 76822 | 5838 | 6991 | 7975 | 49106 | 8890 | 8968 | 9077 | 4255 | 542473 | 11346 | 11296 | 858687 | 63410 | 3181 | 44314 | 3911 | 4359000 | 192562 | 4050496 | 210812 | 12468 | 40029 | 18750 | 1078500 | 6351 | 4781 | 4246 | 5854 | 26542 | 2062 | 2671 | 4703 | 44812 | 21187 | 50640 | 5175 | 27531 | 11678 | 16158 | 29406 | 50770 | 12388 | 9587 | 12535 | 7778 | 3394 | 24848 | 17283 | 272624 | 48781 | 1144609 | 5369876 |
| 9 | 基准内核 | 62 | 68786 | 5718 | 6894 | 7267 | 45216 | 8955 | 8624 | 8384 | 3996 | 504513 | 36916 | 38334 | 4076750 | 209960 | 5410 | 123890 | 5445 | 22805504 | 360843 | 29440496 | 1001125 | 38234 | 171110 | 11937 | 4179748 | 7702 | 21671 | 10764 | 16270 | 139740 | 4312 | 6359 | 11593 | 427047 | 73297 | 460515 | 14289 | 156031 | 53346 | 122016 | 139906 | 107611 | 17568 | 15738 | 18910 | 9222 | 4292 | 30554 | 18496 | 314250 | 47094 | 1282000 | 1209874 |
| 10 | MiniOS | 63 | 5458 | 5342 | 6321 | 6784 | 18058 | 5583 | 5597 | 5496 | 2614 | 216494 | 18757 | 21564 | 1246938 | 17691 | 2464 | 31459 | 3166 | 4504000 | 64703 | 2700496 | 84687 | 4148 | 10467 | 74781 | 536752 | 6378 | 1937 | 4191 | 4706 | 4518 | 953 | 1046 | 1968 | 11484 | 17234 | 3734 | 4828 | 20156 | 9040 | 6564 | 9006 | 11973 | 7556 | 9541 | 9504 | 4373 | 4023 | 4002 | 17966 | 596250 | 9812 | 3797 | 982750 |


### 派生扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 52 | 4872 | 9178 | 5145 | 5733 | 14153 | 12280 | 12368 | 12155 | 1821 | 46458 | 8298 | 8628 | 133000 | 4795 | 1889 | 11783 | 2013 | 1219000 | 27093 | 1016000 | 77500 | 3773 | 9148 | 40625 | 194752 | 3705 | 1906 | 3818 | 4208 | 4070 | 921 | 1015 | 1890 | 10453 | 12750 | 3281 | 3894 | 16734 | 7890 | 5744 | 8194 | 10922 | 6437 | 8347 | 8027 | 3836 | 3296 | 3430 | 14772 | 370000 | 8781 | 3422 |

### 派生扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 51 | 31448 | 5609 | 6824 | 7244 | 18621 | 8162 | 8361 | 8292 | 4207 | 67689 | 12346 | 10931 | 520938 | 34805 | 4298 | 12688 | 3919 | 2827504 | 39000 | 3431504 | 217125 | 12078 | 13242 | 18625 | 602000 | 3529 | 4531 | 4124 | 5679 | 26949 | 1953 | 2500 | 4547 | 39172 | 19843 | 21140 | 4910 | 25672 | 11259 | 15264 | 27622 | 48516 | 11684 | 9438 | 11860 | 7074 | 3313 | 23536 | 17504 | 216376 | 33125 | 1320421 |
| 2 | MiniOS | 52 | 4985 | 4586 | 5249 | 5838 | 9220 | 4670 | 4732 | 4682 | 1823 | 45785 | 8306 | 8106 | 138000 | 4845 | 1923 | 12177 | 2013 | 1247496 | 27484 | 1012496 | 79625 | 3796 | 9316 | 42469 | 191752 | 3788 | 1953 | 3884 | 4202 | 4160 | 906 | 1046 | 1890 | 10672 | 12937 | 3328 | 3925 | 17125 | 8002 | 5822 | 8326 | 11262 | 6532 | 8609 | 8460 | 3988 | 3318 | 3434 | 15004 | 363876 | 8906 | 3468 |
| 3 | MiniOS | 52 | 4970 | 4532 | 5239 | 5862 | 8906 | 4776 | 4755 | 4737 | 1832 | 45790 | 8310 | 8058 | 134313 | 4819 | 1891 | 9360 | 2041 | 1266000 | 27812 | 1007504 | 78375 | 3742 | 9106 | 40906 | 186252 | 3707 | 1875 | 3786 | 4148 | 4045 | 890 | 1015 | 1921 | 10578 | 12906 | 3312 | 3882 | 16672 | 7870 | 5758 | 8218 | 10923 | 6864 | 8289 | 8013 | 3818 | 3280 | 3322 | 14788 | 366876 | 8875 | 3468 |
| 4 | 基准内核 | 61 | 31546 | 5768 | 7056 | 7424 | 19420 | 8285 | 8420 | 8368 | 4489 | 68420 | 11355 | 11391 | 516875 | 34554 | 4456 | 13912 | 3331 | 3097000 | 41828 | 3853000 | 225125 | 11460 | 13594 | 17875 | 595748 | 3555 | 4703 | 4174 | 5635 | 26362 | 2109 | 2578 | 4609 | 42796 | 19687 | 23171 | 5066 | 25500 | 11316 | 16591 | 29374 | 52266 | 11977 | 9630 | 12275 | 8102 | 3411 | 24782 | 16784 | 163126 | 29562 | 1323437 |
| 5 | 基准内核 | 56 | 31804 | 5778 | 7063 | 7491 | 19498 | 8200 | 8368 | 8336 | 4467 | 76934 | 11342 | 11284 | 501813 | 35429 | 4367 | 13752 | 3462 | 4769000 | 36640 | 3917504 | 220938 | 11398 | 13478 | 17406 | 572248 | 3552 | 4625 | 4133 | 5726 | 26617 | 1953 | 2609 | 4609 | 43593 | 21031 | 24375 | 5093 | 25187 | 11527 | 15934 | 28744 | 52079 | 11950 | 9786 | 12596 | 7303 | 3372 | 24550 | 17330 | 172124 | 32531 | 1315156 |
| 6 | MiniOS | 52 | 5020 | 4456 | 5283 | 5687 | 8918 | 4740 | 4743 | 4746 | 1817 | 45818 | 8244 | 7959 | 134125 | 4843 | 1919 | 12046 | 1992 | 1221000 | 27828 | 1001000 | 77125 | 3718 | 9530 | 41093 | 187000 | 3696 | 1890 | 3838 | 4214 | 4282 | 890 | 1047 | 1953 | 10687 | 13125 | 3343 | 3898 | 16843 | 7925 | 5794 | 8308 | 11018 | 6504 | 8410 | 8209 | 3835 | 3315 | 3412 | 14918 | 366500 | 9062 | 3578 |
| 7 | MiniOS | 51 | 4814 | 4390 | 5019 | 5572 | 8626 | 4556 | 4530 | 4566 | 1774 | 45686 | 8168 | 7896 | 133875 | 4704 | 1844 | 11320 | 1960 | 1210000 | 27468 | 1007000 | 74875 | 3632 | 8837 | 40812 | 184500 | 3615 | 1875 | 3712 | 4002 | 3924 | 859 | 984 | 1890 | 10625 | 12640 | 3203 | 3789 | 16375 | 7696 | 5827 | 8076 | 10923 | 6462 | 8326 | 8064 | 3796 | 3270 | 3415 | 14383 | 366626 | 8656 | 3359 |
| 8 | 基准内核 | 54 | 30186 | 5746 | 7040 | 7392 | 19400 | 8342 | 8412 | 8337 | 4349 | 67278 | 11145 | 11230 | 513500 | 33413 | 4289 | 13244 | 3393 | 2905000 | 37140 | 4020000 | 229875 | 12507 | 13158 | 17094 | 596000 | 3539 | 4718 | 4147 | 5637 | 19290 | 2000 | 2593 | 4781 | 41109 | 20859 | 25265 | 5074 | 25265 | 11330 | 15760 | 29377 | 51091 | 11914 | 9662 | 12216 | 7869 | 3412 | 24004 | 17072 | 182250 | 28625 | 1287468 |
| 9 | 基准内核 | 53 | 31969 | 5860 | 7186 | 7577 | 20089 | 8504 | 8644 | 8600 | 4567 | 70814 | 11533 | 11556 | 546438 | 36456 | 4620 | 14018 | 3437 | 3232000 | 42046 | 3786504 | 229313 | 12093 | 14020 | 18812 | 602500 | 3627 | 5031 | 4213 | 5732 | 19557 | 2062 | 2656 | 4797 | 44797 | 21500 | 26609 | 5195 | 26718 | 11437 | 16342 | 30352 | 52700 | 12446 | 10008 | 12770 | 7416 | 3507 | 24746 | 17198 | 158000 | 32000 | 1283656 |
| 10 | MiniOS | 52 | 5006 | 4632 | 5316 | 5858 | 9046 | 4838 | 4834 | 4844 | 1867 | 46900 | 8518 | 8039 | 135375 | 4923 | 1941 | 9474 | 2025 | 1192504 | 27953 | 1024000 | 77375 | 3781 | 9290 | 42219 | 191500 | 3769 | 1922 | 3882 | 4209 | 4162 | 953 | 1078 | 1937 | 11203 | 13296 | 3343 | 4003 | 16953 | 8101 | 5995 | 8535 | 11445 | 6609 | 8722 | 8282 | 3924 | 3371 | 3468 | 15215 | 365624 | 9156 | 3515 |

### 派生扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 60 | 45013 | 5895 | 7302 | 7478 | 35784 | 8334 | 8428 | 8400 | 2291 | 218618 | 11338 | 11916 | 735687 | 32494 | 2057 | 31708 | 1648 | 2855496 | 85156 | 2782000 | 216312 | 11828 | 7672 | 18750 | 739000 | 3317 | 4765 | 4210 | 5673 | 19540 | 1984 | 2625 | 4765 | 43578 | 21531 | 35843 | 5054 | 26250 | 11236 | 15636 | 29326 | 51850 | 11972 | 9744 | 12556 | 7384 | 3372 | 24316 | 16853 | 197000 | 33437 | 1279718 |
| 2 | MiniOS | 63 | 5384 | 4969 | 5876 | 6279 | 19483 | 5132 | 5154 | 5139 | 1891 | 104126 | 9390 | 8958 | 226062 | 6872 | 1858 | 28276 | 1492 | 2442496 | 40156 | 1805000 | 85250 | 4304 | 10560 | 56469 | 317252 | 3204 | 2000 | 4270 | 4694 | 4666 | 921 | 1093 | 2078 | 11609 | 14328 | 3562 | 4359 | 17812 | 8868 | 6303 | 8966 | 11665 | 7007 | 9292 | 9026 | 4356 | 3694 | 3830 | 16662 | 487000 | 10281 | 3812 |
| 3 | MiniOS | 61 | 5228 | 4820 | 5748 | 6200 | 18573 | 5090 | 4974 | 4988 | 2015 | 103010 | 8938 | 8648 | 234187 | 6471 | 1691 | 28149 | 1446 | 2360000 | 40453 | 1862496 | 82938 | 4031 | 10250 | 56781 | 315000 | 3344 | 1968 | 4158 | 4540 | 4436 | 890 | 1062 | 1937 | 11218 | 13906 | 3593 | 4222 | 17234 | 8494 | 6128 | 8594 | 11437 | 6742 | 8883 | 8614 | 4128 | 3534 | 3644 | 15904 | 495626 | 10031 | 3718 |
| 4 | 基准内核 | 62 | 44469 | 5900 | 7300 | 7826 | 49013 | 8452 | 8726 | 8646 | 2071 | 168600 | 11643 | 11637 | 733250 | 37715 | 1854 | 32917 | 1413 | 2953504 | 64546 | 2927000 | 210625 | 12257 | 41266 | 19062 | 736248 | 2890 | 4703 | 4176 | 5652 | 25938 | 2125 | 2578 | 4656 | 45922 | 20703 | 50156 | 5015 | 27468 | 11410 | 16204 | 29464 | 52301 | 12178 | 9604 | 12245 | 7324 | 3406 | 22654 | 16669 | 213500 | 43375 | 1317062 |
| 5 | 基准内核 | 58 | 43879 | 5740 | 7018 | 7362 | 44460 | 8874 | 9947 | 8624 | 2088 | 144580 | 11272 | 11240 | 618250 | 35648 | 1836 | 40930 | 1497 | 2893000 | 64672 | 2904000 | 216562 | 11453 | 41314 | 18375 | 732000 | 3118 | 4734 | 4181 | 5734 | 25872 | 2000 | 2562 | 4609 | 42375 | 20843 | 51718 | 5050 | 25656 | 11223 | 15208 | 28146 | 49730 | 11862 | 9684 | 12171 | 7247 | 3396 | 24082 | 16800 | 194750 | 44656 | 1315468 |
| 6 | MiniOS | 60 | 5226 | 4892 | 5724 | 6142 | 20354 | 5028 | 4995 | 4998 | 1740 | 104952 | 8976 | 8564 | 219063 | 5651 | 1579 | 34838 | 1270 | 2567504 | 36750 | 1919000 | 82250 | 3968 | 10359 | 50500 | 311752 | 3149 | 1953 | 4091 | 4584 | 4396 | 875 | 1062 | 1937 | 11218 | 13968 | 3468 | 4191 | 17265 | 8536 | 6049 | 8544 | 11376 | 6822 | 8894 | 8711 | 4138 | 3546 | 3664 | 16042 | 470250 | 10094 | 3812 |
| 7 | MiniOS | 58 | 5236 | 4878 | 5779 | 6489 | 20384 | 5046 | 5016 | 5034 | 1759 | 105094 | 9134 | 8667 | 216937 | 5723 | 1720 | 34829 | 1277 | 2399000 | 36375 | 1927496 | 88188 | 4062 | 10487 | 50375 | 317500 | 3016 | 1921 | 4114 | 4502 | 4428 | 890 | 1031 | 1922 | 11609 | 13890 | 3515 | 4175 | 17640 | 8628 | 6140 | 8611 | 11522 | 6914 | 8898 | 8737 | 4191 | 3570 | 3710 | 16230 | 472624 | 10031 | 3687 |
| 8 | 基准内核 | 61 | 45323 | 5843 | 7122 | 7520 | 42308 | 8507 | 8588 | 8609 | 2255 | 148327 | 11650 | 11842 | 655937 | 36185 | 1867 | 41114 | 1394 | 2968504 | 78046 | 3053496 | 219500 | 11632 | 40990 | 18437 | 762500 | 2961 | 4625 | 4250 | 6243 | 25756 | 1984 | 2562 | 4656 | 43921 | 22203 | 35062 | 5105 | 26046 | 12389 | 16030 | 30018 | 52783 | 12471 | 9984 | 13514 | 7650 | 3482 | 25308 | 17369 | 195000 | 31500 | 1284093 |
| 9 | 基准内核 | 62 | 46260 | 5827 | 7096 | 7545 | 51283 | 8470 | 8634 | 8606 | 2006 | 140828 | 11754 | 11680 | 645500 | 37585 | 1867 | 40884 | 1503 | 2985000 | 71062 | 2950504 | 223687 | 12601 | 40856 | 19375 | 755748 | 2887 | 4671 | 4284 | 5806 | 25456 | 2046 | 2578 | 4671 | 44734 | 22296 | 51515 | 5058 | 26797 | 11486 | 16615 | 30452 | 52567 | 12080 | 9864 | 12612 | 7576 | 3432 | 25064 | 17090 | 221750 | 44218 | 1338062 |
| 10 | MiniOS | 58 | 5224 | 4790 | 5740 | 6154 | 20310 | 4976 | 4964 | 4998 | 1778 | 104628 | 8899 | 8594 | 217375 | 5622 | 1518 | 34489 | 1234 | 2559496 | 35968 | 1912504 | 80250 | 3953 | 10124 | 49812 | 309000 | 2967 | 1890 | 4133 | 4454 | 4324 | 859 | 1031 | 1875 | 11109 | 13890 | 3437 | 4285 | 17921 | 8645 | 6144 | 8736 | 11618 | 6902 | 8868 | 8570 | 4070 | 3468 | 3618 | 15736 | 470000 | 9968 | 3625 |

### 派生扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 62 | 64630 | 5824 | 7114 | 7534 | 50078 | 8341 | 8598 | 8515 | 3541 | 476560 | 11604 | 12133 | 787563 | 52459 | 2284 | 40704 | 3160 | 4126496 | 170843 | 3764000 | 219000 | 11929 | 40775 | 18281 | 986248 | 5548 | 4750 | 4454 | 5660 | 25543 | 2109 | 2656 | 4640 | 44968 | 20875 | 51234 | 5097 | 27578 | 11292 | 16084 | 29712 | 51605 | 11916 | 9705 | 12402 | 7330 | 3410 | 24185 | 17146 | 259500 | 45093 | 1325593 |
| 2 | MiniOS | 75 | 5220 | 4840 | 5736 | 6166 | 21954 | 5020 | 5069 | 5046 | 2046 | 188156 | 9008 | 8596 | 327750 | 11361 | 1620 | 34696 | 2590 | 4102000 | 59984 | 2434000 | 86375 | 4046 | 10386 | 76906 | 486000 | 4997 | 1906 | 4066 | 4459 | 4398 | 906 | 1031 | 1921 | 13468 | 13953 | 3515 | 4296 | 17218 | 8792 | 6107 | 8557 | 11492 | 6994 | 9055 | 8930 | 4235 | 3577 | 3716 | 16126 | 605500 | 10093 | 3828 |
| 3 | MiniOS | 58 | 5128 | 4728 | 5630 | 6072 | 19500 | 4890 | 4930 | 4894 | 2055 | 192500 | 8720 | 8384 | 326375 | 11099 | 1604 | 34226 | 2564 | 3859496 | 58297 | 2474000 | 81000 | 3937 | 10042 | 65000 | 463248 | 4845 | 1812 | 3984 | 4344 | 4194 | 859 | 984 | 1828 | 11000 | 13390 | 3406 | 4097 | 17000 | 8278 | 5892 | 8460 | 11203 | 6641 | 8680 | 8556 | 4102 | 3467 | 3598 | 15688 | 619626 | 10094 | 3593 |
| 4 | 基准内核 | 58 | 65613 | 5648 | 6923 | 7327 | 49960 | 8151 | 8338 | 8276 | 3501 | 469533 | 11334 | 11432 | 850875 | 52121 | 2552 | 40965 | 3536 | 3721000 | 173828 | 3555000 | 210937 | 11617 | 30088 | 18531 | 961252 | 5393 | 4531 | 4140 | 5511 | 26217 | 1922 | 2531 | 4562 | 40515 | 20328 | 49453 | 5000 | 25625 | 11064 | 15049 | 28014 | 49602 | 11880 | 9568 | 12112 | 7284 | 3284 | 23680 | 16666 | 244624 | 45937 | 1314578 |
| 5 | 基准内核 | 58 | 73598 | 5926 | 6940 | 7490 | 50520 | 8475 | 8644 | 8563 | 3649 | 527844 | 11366 | 11226 | 807437 | 53872 | 2291 | 41785 | 3568 | 4100504 | 191109 | 3735000 | 213750 | 11617 | 42246 | 17843 | 1027252 | 5711 | 4562 | 4220 | 5616 | 26272 | 1890 | 2531 | 4546 | 44734 | 21500 | 51797 | 4941 | 25703 | 11192 | 15282 | 28928 | 49703 | 12032 | 9456 | 12016 | 7196 | 3317 | 23574 | 16559 | 234374 | 47031 | 1316047 |
| 6 | MiniOS | 60 | 5146 | 4754 | 5706 | 6116 | 20897 | 4918 | 4942 | 4953 | 2135 | 205358 | 8900 | 8664 | 314375 | 9372 | 1647 | 34640 | 2699 | 4226496 | 65250 | 2627504 | 81187 | 4007 | 10224 | 77781 | 545748 | 5087 | 1875 | 4181 | 4407 | 4322 | 875 | 1015 | 1890 | 11156 | 13687 | 3656 | 4089 | 17203 | 8430 | 6002 | 8404 | 11278 | 6744 | 8854 | 8550 | 4123 | 3542 | 3660 | 15958 | 606626 | 9625 | 3718 |
| 7 | MiniOS | 58 | 5086 | 4683 | 5602 | 6004 | 19462 | 4886 | 4861 | 4862 | 1995 | 204546 | 8682 | 8410 | 374750 | 12534 | 1595 | 34841 | 2656 | 3870496 | 59797 | 2595000 | 80000 | 3937 | 10020 | 77594 | 490748 | 4961 | 1875 | 3992 | 4364 | 4268 | 859 | 1000 | 1843 | 10937 | 13593 | 3390 | 4039 | 17047 | 8236 | 5918 | 8296 | 11141 | 6634 | 8728 | 8530 | 4050 | 3448 | 3604 | 15714 | 601750 | 10562 | 3593 |
| 8 | 基准内核 | 60 | 70629 | 5865 | 7169 | 7629 | 52277 | 9182 | 8557 | 8432 | 3738 | 513798 | 11533 | 11414 | 852000 | 53816 | 2409 | 41563 | 3321 | 4042504 | 190265 | 3839000 | 221687 | 11828 | 42967 | 18906 | 1083752 | 5740 | 4750 | 4264 | 5796 | 25875 | 2031 | 2672 | 4812 | 46468 | 21718 | 52265 | 5226 | 27703 | 11484 | 16238 | 29626 | 53232 | 12080 | 9826 | 12585 | 7405 | 3428 | 24926 | 17545 | 282626 | 48437 | 1321156 |
| 9 | 基准内核 | 58 | 70206 | 5759 | 6932 | 7464 | 54312 | 8704 | 8904 | 9220 | 3648 | 520642 | 11353 | 11480 | 891812 | 54478 | 2254 | 34078 | 3241 | 3716000 | 200281 | 3677496 | 222000 | 11601 | 40756 | 18187 | 1016000 | 5592 | 4531 | 4170 | 5574 | 25852 | 2109 | 2531 | 4609 | 45406 | 21343 | 50484 | 5058 | 25875 | 11141 | 15473 | 28568 | 49773 | 11868 | 9525 | 11958 | 7216 | 3363 | 23368 | 16496 | 240626 | 47062 | 1323547 |
| 10 | MiniOS | 60 | 5200 | 4804 | 5698 | 6204 | 21656 | 5007 | 5010 | 5012 | 2116 | 201944 | 8980 | 8538 | 347000 | 11557 | 1639 | 34946 | 2745 | 4042000 | 64015 | 2700504 | 83500 | 3992 | 10372 | 77218 | 542500 | 5225 | 1937 | 4107 | 4449 | 4354 | 875 | 1000 | 1875 | 11531 | 13687 | 3468 | 4187 | 17500 | 8680 | 6058 | 8493 | 11374 | 6861 | 8950 | 8825 | 4170 | 3521 | 3684 | 15958 | 613624 | 9719 | 3656 |


### 调度调整前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 53 | 5029 | 9465 | 5661 | 6019 | 17280 | 20136 | 21644 | 25864 | 7963 | 269306 | 70490 | 59842 | 578938 | 37295 | 16816 | 91364 | 19330 | 3401000 | 27937 | 3492496 | 271125 | 9117 | 116638 | 383844 | 600500 | 43690 | 4703 | 17418 | 95298 | 26718 | 922 | 1062 | 4359 | 10687 | 13187 | 3343 | 4058 | 17406 | 107734 | 94006 | 124442 | 144204 | 73185 | 60064 | 114535 | 55757 | 49882 | 56962 | 172336 | 1497124 | 23375 | 8125 |

### 调度调整前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 146 | 1137715 | 22944 | 18781 | 27620 | 321823 | 28072 | 216492 | 18686 | 72861 | 2636169 | 58617 | 54604 | 4168188 | 235926 | 16382 | 20808 | 6369 | 6590000 | 44531 | 6556504 | 486500 | 12406 | 15056 | 20500 | 665500 | 3844 | 4922 | 4702 | 6238 | 33918 | 2187 | 2640 | 6250 | 63531 | 27250 | 59265 | 6531 | 43078 | 14491 | 18374 | 45748 | 55546 | 37973 | 25386 | 44384 | 24228 | 4060 | 98626 | 46136 | 1549000 | 52344 | 1421828 |
| 2 | MiniOS | 144 | 4977 | 4568 | 5160 | 5816 | 37114 | 21098 | 27342 | 24579 | 7288 | 111198 | 35640 | 44416 | 438875 | 28780 | 12580 | 68676 | 12504 | 3040000 | 85781 | 2816504 | 193938 | 3757 | 16853 | 42750 | 524500 | 19093 | 1937 | 9229 | 11760 | 23960 | 890 | 2734 | 4343 | 29578 | 12812 | 3375 | 3894 | 16922 | 23996 | 22284 | 11872 | 21866 | 6429 | 18692 | 19890 | 6418 | 6913 | 5904 | 22637 | 377124 | 25719 | 7859 |
| 3 | MiniOS | 144 | 5606 | 4744 | 5307 | 6145 | 9407 | 5971 | 7397 | 5371 | 4906 | 131824 | 14236 | 17519 | 249563 | 10633 | 5023 | 10166 | 3885 | 1267504 | 29203 | 949496 | 160500 | 8554 | 20554 | 104093 | 201000 | 3896 | 1906 | 4022 | 4313 | 4205 | 922 | 1062 | 1968 | 10797 | 13343 | 3421 | 4003 | 17578 | 11970 | 12542 | 10945 | 22926 | 12064 | 16606 | 17858 | 9568 | 7958 | 3466 | 23066 | 1117500 | 23031 | 10390 |
| 4 | 基准内核 | 146 | 139588 | 14323 | 14521 | 19110 | 61520 | 26768 | 26340 | 24262 | 13617 | 282466 | 41072 | 32924 | 2359813 | 138022 | 12248 | 39715 | 8835 | 10517000 | 39593 | 17788000 | 244250 | 17429 | 44402 | 21562 | 694500 | 8251 | 9656 | 16977 | 17984 | 348280 | 1953 | 2593 | 4672 | 50422 | 23031 | 24546 | 5230 | 26140 | 30114 | 15848 | 29232 | 95934 | 12029 | 24520 | 12385 | 7940 | 3516 | 93184 | 17472 | 2002250 | 58218 | 1125750 |
| 5 | 基准内核 | 51 | 30582 | 5772 | 7059 | 7520 | 19354 | 8318 | 8646 | 8746 | 4540 | 69044 | 11512 | 11558 | 519063 | 34146 | 4478 | 13680 | 3438 | 3161496 | 37421 | 3694504 | 243000 | 11546 | 13546 | 17656 | 600000 | 3552 | 4672 | 4170 | 5775 | 26626 | 1953 | 2578 | 4984 | 41359 | 21640 | 26500 | 5238 | 26500 | 11565 | 17018 | 30990 | 54412 | 12910 | 9852 | 12569 | 8124 | 3436 | 24223 | 17360 | 165626 | 32250 | 1301125 |
| 6 | MiniOS | 52 | 5016 | 4529 | 5212 | 5756 | 8834 | 4737 | 4736 | 4742 | 1832 | 47237 | 8246 | 8052 | 136812 | 4860 | 1908 | 11836 | 2033 | 1233504 | 28218 | 1032504 | 79687 | 3765 | 9254 | 42031 | 185000 | 3703 | 1984 | 3901 | 4142 | 4142 | 921 | 1062 | 1937 | 10750 | 13078 | 3281 | 3992 | 17296 | 8078 | 5872 | 8527 | 11160 | 6530 | 8390 | 8185 | 3848 | 3284 | 3433 | 15059 | 373750 | 9437 | 3562 |
| 7 | MiniOS | 52 | 4976 | 4584 | 5191 | 5736 | 8955 | 4791 | 4907 | 4856 | 1833 | 48412 | 8502 | 8490 | 137875 | 5013 | 1920 | 10341 | 2066 | 1345000 | 28140 | 1082496 | 83437 | 3750 | 9497 | 43594 | 198000 | 3711 | 1968 | 3870 | 4388 | 4290 | 875 | 1109 | 2015 | 11140 | 13234 | 3343 | 4093 | 18203 | 7930 | 5838 | 8446 | 11019 | 6725 | 8496 | 8315 | 3890 | 3266 | 3475 | 15552 | 390624 | 8625 | 3390 |
| 8 | 基准内核 | 54 | 30462 | 5740 | 7104 | 7432 | 18974 | 8324 | 8311 | 8322 | 4292 | 67080 | 11205 | 11161 | 495688 | 33863 | 4256 | 13304 | 3962 | 3028000 | 38531 | 3736504 | 216687 | 11343 | 13159 | 19406 | 579748 | 3562 | 4640 | 4148 | 5824 | 19460 | 2031 | 2578 | 4640 | 41656 | 20500 | 25171 | 5042 | 25515 | 11354 | 15850 | 29808 | 50989 | 11834 | 9663 | 12144 | 8064 | 3426 | 23926 | 16744 | 167374 | 27875 | 1300968 |
| 9 | 基准内核 | 53 | 30382 | 5730 | 7046 | 7418 | 19128 | 8196 | 8426 | 8430 | 4269 | 68932 | 11358 | 11296 | 502813 | 34056 | 4329 | 13607 | 4015 | 2875504 | 38297 | 3694000 | 208187 | 11781 | 13238 | 18468 | 558752 | 3522 | 4796 | 4163 | 5603 | 27849 | 1937 | 2562 | 4765 | 40531 | 20156 | 23875 | 4945 | 26140 | 11266 | 15534 | 28632 | 49994 | 11963 | 9718 | 12424 | 7367 | 3437 | 27534 | 16756 | 163374 | 29031 | 1300453 |
| 10 | MiniOS | 52 | 4990 | 4566 | 5170 | 5776 | 8979 | 4694 | 4738 | 4692 | 1815 | 46532 | 8366 | 8045 | 137250 | 4903 | 1884 | 10706 | 1987 | 1235504 | 27250 | 1010504 | 77250 | 3757 | 9231 | 42031 | 184752 | 3840 | 1937 | 3739 | 4102 | 4062 | 968 | 2343 | 1984 | 10500 | 12734 | 3328 | 3972 | 16937 | 7971 | 5798 | 8183 | 11058 | 6402 | 8350 | 8036 | 3800 | 3264 | 3392 | 14902 | 367000 | 8594 | 3281 |

### 调度调整前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 60 | 46972 | 5844 | 7082 | 7918 | 42979 | 8272 | 8640 | 8512 | 2290 | 159431 | 11594 | 11694 | 664187 | 38123 | 2102 | 39456 | 1649 | 3174000 | 70390 | 3109496 | 228875 | 12570 | 39682 | 19000 | 1040752 | 3071 | 4718 | 4280 | 5804 | 26678 | 2140 | 2718 | 4687 | 44343 | 20500 | 50859 | 5113 | 26562 | 11454 | 16364 | 31050 | 52876 | 12358 | 10112 | 12642 | 7443 | 3467 | 24754 | 17070 | 237250 | 41750 | 1303031 |
| 2 | MiniOS | 60 | 5420 | 4948 | 5927 | 6346 | 20894 | 5129 | 5164 | 5142 | 1905 | 110542 | 9270 | 8892 | 226125 | 6356 | 1728 | 33209 | 1499 | 2588504 | 38531 | 1974000 | 85312 | 4156 | 10541 | 50250 | 341500 | 3395 | 1968 | 4253 | 4640 | 4533 | 906 | 1047 | 2015 | 11859 | 13859 | 3640 | 4292 | 17547 | 8816 | 6276 | 8757 | 11677 | 7076 | 9186 | 8949 | 4301 | 3646 | 3794 | 16473 | 480874 | 10281 | 4156 |
| 3 | MiniOS | 60 | 5313 | 4924 | 5914 | 6390 | 20296 | 5161 | 5177 | 5150 | 1882 | 111512 | 9248 | 8835 | 241562 | 6196 | 1736 | 33554 | 1437 | 2547000 | 36750 | 1961496 | 84813 | 4132 | 10539 | 52437 | 341500 | 3240 | 1984 | 4207 | 4860 | 4549 | 890 | 1062 | 2078 | 11828 | 14375 | 3531 | 4222 | 17515 | 8734 | 6282 | 8782 | 11694 | 6976 | 9154 | 8966 | 4224 | 3701 | 3770 | 16465 | 472250 | 10406 | 3750 |
| 4 | 基准内核 | 62 | 46570 | 5970 | 7241 | 7962 | 35518 | 8757 | 8864 | 8900 | 2842 | 275766 | 36918 | 34828 | 3767562 | 199481 | 5752 | 150388 | 7104 | 22517504 | 331968 | 10490000 | 804562 | 23625 | 179468 | 107281 | 3539752 | 6512 | 5265 | 5613 | 9768 | 41175 | 2031 | 2625 | 4750 | 51718 | 22203 | 46875 | 5343 | 26625 | 12045 | 16605 | 30979 | 53962 | 12324 | 9846 | 12646 | 7428 | 3442 | 25366 | 17156 | 226374 | 34125 | 1279093 |
| 5 | 基准内核 | 60 | 49384 | 5905 | 7654 | 7588 | 37808 | 8224 | 8450 | 8382 | 2079 | 168107 | 11656 | 11684 | 705062 | 42516 | 1860 | 40218 | 2155 | 3261000 | 82203 | 3284496 | 212375 | 11585 | 29470 | 19281 | 851000 | 3767 | 4640 | 4406 | 5744 | 27432 | 2015 | 2578 | 5046 | 46062 | 21984 | 51281 | 5167 | 27703 | 11384 | 16502 | 29728 | 51194 | 12060 | 9780 | 12418 | 7656 | 3407 | 25266 | 17006 | 227750 | 43781 | 1290562 |
| 6 | MiniOS | 60 | 5366 | 4957 | 6038 | 6441 | 21028 | 5112 | 5072 | 5150 | 2493 | 108960 | 9476 | 8905 | 231937 | 7068 | 1950 | 35152 | 1922 | 2660000 | 37406 | 1927000 | 84500 | 4179 | 10712 | 50219 | 322752 | 4356 | 1968 | 4164 | 4625 | 4500 | 906 | 1047 | 2000 | 11593 | 14156 | 3625 | 4324 | 17890 | 8768 | 6316 | 8919 | 11804 | 7085 | 9414 | 9030 | 4260 | 3678 | 3803 | 16604 | 474250 | 10093 | 3843 |
| 7 | MiniOS | 60 | 5292 | 4878 | 5787 | 6313 | 18790 | 5070 | 5063 | 5010 | 2164 | 109328 | 8979 | 8645 | 236750 | 6910 | 1973 | 34522 | 1921 | 2553000 | 37672 | 1927000 | 82188 | 4000 | 10238 | 48562 | 331748 | 4167 | 1922 | 4120 | 4398 | 4392 | 859 | 1031 | 1921 | 11109 | 13547 | 3437 | 4230 | 17546 | 8406 | 6004 | 8417 | 11328 | 6754 | 8818 | 8591 | 4182 | 3637 | 3666 | 15925 | 468126 | 9843 | 3656 |
| 8 | 基准内核 | 185 | 67587 | 5870 | 7208 | 7616 | 40593 | 8618 | 8890 | 8742 | 3095 | 164573 | 11729 | 11694 | 679313 | 42538 | 2452 | 32313 | 2202 | 3276496 | 80375 | 3035496 | 227125 | 12211 | 41969 | 19031 | 822000 | 3648 | 4734 | 4458 | 5804 | 27112 | 2000 | 2593 | 4734 | 44687 | 21828 | 52031 | 5207 | 26609 | 11524 | 16544 | 30132 | 52323 | 12359 | 9904 | 12766 | 7379 | 3467 | 26224 | 17553 | 227000 | 44531 | 1282375 |
| 9 | 基准内核 | 61 | 44838 | 5876 | 7080 | 7559 | 38287 | 8590 | 8794 | 8914 | 2543 | 220730 | 11530 | 11848 | 969750 | 41091 | 2647 | 16398 | 2576 | 3154000 | 96422 | 3156000 | 222563 | 12750 | 29776 | 18281 | 738748 | 3514 | 4640 | 4938 | 5976 | 23392 | 1953 | 2562 | 4812 | 46203 | 20734 | 43000 | 5250 | 27609 | 11598 | 17264 | 29234 | 51807 | 12704 | 10244 | 12982 | 7853 | 3466 | 24942 | 16866 | 209624 | 36906 | 1297406 |
| 10 | MiniOS | 61 | 5538 | 5156 | 6291 | 6580 | 19712 | 5144 | 5132 | 5112 | 2370 | 113796 | 9232 | 8806 | 227187 | 7920 | 2268 | 32236 | 2221 | 2964504 | 43562 | 2240496 | 85313 | 4156 | 11130 | 55937 | 364752 | 5209 | 2062 | 4459 | 4801 | 4684 | 906 | 1047 | 1953 | 11656 | 14312 | 3562 | 4312 | 17906 | 8791 | 6234 | 8753 | 11818 | 7010 | 9140 | 9209 | 4424 | 3858 | 3956 | 16509 | 486376 | 10062 | 3812 |

### 调度调整前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 | 已到期睡眠 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 61 | 69264 | 6066 | 7348 | 7754 | 46512 | 8766 | 9024 | 9164 | 3975 | 484618 | 12568 | 13806 | 923125 | 67228 | 4456 | 34514 | 3893 | 4720000 | 177750 | 4144496 | 223562 | 11882 | 33738 | 18812 | 1263752 | 6804 | 5640 | 4544 | 6121 | 32976 | 2078 | 2812 | 4843 | 46531 | 32359 | 73297 | 5441 | 28156 | 31458 | 49416 | 46224 | 201294 | 24322 | 12766 | 16924 | 18442 | 8342 | 92206 | 29992 | 875376 | 109000 | 1548656 |
| 2 | MiniOS | 62 | 14004 | 8520 | 6278 | 11489 | 135708 | 78428 | 11630 | 14046 | 3382 | 594554 | 9658 | 9629 | 2468250 | 17347 | 2691 | 56139 | 3136 | 5243000 | 69671 | 3177496 | 84187 | 4132 | 10659 | 68375 | 552748 | 5596 | 4500 | 6900 | 8425 | 4787 | 921 | 1047 | 1937 | 11734 | 14265 | 3593 | 4246 | 17890 | 8972 | 6264 | 9041 | 11996 | 7042 | 9309 | 9298 | 4448 | 3721 | 3776 | 16607 | 591750 | 10062 | 3797 |
| 3 | MiniOS | 60 | 5777 | 4976 | 5870 | 6380 | 20342 | 5216 | 5110 | 5202 | 2787 | 198958 | 9112 | 8726 | 382313 | 15184 | 2680 | 35552 | 3255 | 4672000 | 62546 | 3057000 | 83125 | 4109 | 11030 | 95812 | 532252 | 5878 | 1984 | 4286 | 4580 | 4546 | 937 | 1047 | 1937 | 11640 | 13953 | 3703 | 4214 | 18187 | 8994 | 6284 | 8874 | 12188 | 6986 | 9042 | 11066 | 15114 | 15855 | 10184 | 17474 | 698126 | 10031 | 3765 |
| 4 | 基准内核 | 59 | 248548 | 7778 | 8740 | 9803 | 135830 | 14772 | 10251 | 10483 | 8093 | 1064871 | 15553 | 19466 | 2045188 | 108686 | 4428 | 55078 | 5029 | 9676496 | 249312 | 7339504 | 269500 | 14445 | 56116 | 26093 | 2383500 | 7290 | 8234 | 5530 | 8358 | 42301 | 2000 | 2593 | 4781 | 59187 | 22890 | 112125 | 5937 | 29906 | 13112 | 17475 | 37016 | 67879 | 14902 | 10381 | 13498 | 8556 | 4442 | 28254 | 18422 | 309000 | 51094 | 1300328 |
| 5 | 基准内核 | 60 | 81282 | 6332 | 7577 | 8171 | 122383 | 9106 | 9514 | 9606 | 4160 | 480431 | 12421 | 12230 | 1039625 | 82339 | 3778 | 10432 | 4454 | 5243000 | 172031 | 5064000 | 220250 | 13093 | 37128 | 19312 | 1075248 | 6162 | 4703 | 4422 | 6078 | 33084 | 2125 | 2718 | 4890 | 53406 | 22953 | 55812 | 5320 | 28937 | 12132 | 20319 | 33432 | 57112 | 12999 | 10111 | 13169 | 8063 | 3618 | 28548 | 18880 | 342500 | 50187 | 1306656 |
| 6 | MiniOS | 63 | 5400 | 5180 | 6728 | 6978 | 30578 | 5118 | 5228 | 5222 | 2602 | 207004 | 9527 | 9198 | 375625 | 13475 | 2254 | 34111 | 3257 | 5420000 | 77718 | 3044504 | 86625 | 4250 | 11722 | 87156 | 582248 | 6020 | 2000 | 4314 | 4749 | 4584 | 890 | 1062 | 1968 | 11625 | 14343 | 3765 | 4425 | 18828 | 9504 | 6348 | 8926 | 11986 | 7122 | 9384 | 9223 | 4342 | 3725 | 3908 | 17166 | 745750 | 9906 | 3796 |
| 7 | MiniOS | 62 | 5353 | 5072 | 5892 | 6334 | 20554 | 5163 | 5438 | 5319 | 2540 | 201680 | 9421 | 9044 | 396312 | 20083 | 2517 | 58556 | 3143 | 4978496 | 73687 | 3393000 | 88563 | 4140 | 11488 | 78531 | 506000 | 5745 | 1984 | 4186 | 4734 | 4598 | 937 | 1109 | 1937 | 12140 | 14593 | 4062 | 4394 | 18765 | 9125 | 6443 | 9152 | 12069 | 7519 | 9598 | 9552 | 4456 | 3704 | 3852 | 17174 | 541126 | 11593 | 4000 |
| 8 | 基准内核 | 165 | 117974 | 7018 | 7528 | 7968 | 50294 | 9088 | 9174 | 9010 | 4046 | 491786 | 32299 | 33252 | 3190125 | 137285 | 4682 | 95840 | 5088 | 13492000 | 198250 | 15174496 | 729313 | 33781 | 106238 | 56156 | 3338752 | 7044 | 13125 | 10036 | 15502 | 67525 | 4312 | 6250 | 12515 | 155062 | 70578 | 186922 | 13082 | 85625 | 33482 | 35390 | 107246 | 142762 | 40771 | 27560 | 40458 | 25862 | 7988 | 83843 | 40232 | 1369000 | 120375 | 1482640 |
| 9 | 基准内核 | 160 | 174252 | 20180 | 16893 | 21280 | 157776 | 25928 | 28567 | 30182 | 4977 | 569807 | 28033 | 25105 | 1606500 | 129263 | 4896 | 121162 | 6222 | 16077000 | 236515 | 15199504 | 676062 | 34234 | 110066 | 51937 | 3856000 | 7148 | 14843 | 10358 | 12932 | 24984 | 5156 | 6343 | 11062 | 140750 | 60531 | 166156 | 13281 | 73922 | 31442 | 18839 | 31922 | 87412 | 12532 | 31863 | 14950 | 7842 | 3430 | 78566 | 17972 | 2043374 | 231875 | 1050984 |
| 10 | MiniOS | 158 | 10070 | 9990 | 12085 | 10878 | 120482 | 8832 | 9216 | 7239 | 3053 | 236807 | 14171 | 18358 | 790437 | 16583 | 3523 | 79580 | 3641 | 6543000 | 99812 | 4594504 | 211937 | 9351 | 18809 | 86125 | 445500 | 5882 | 1968 | 5309 | 5252 | 4739 | 922 | 1062 | 1984 | 32250 | 32500 | 24093 | 11398 | 18172 | 21649 | 10277 | 13372 | 33063 | 36360 | 41384 | 22188 | 5754 | 8615 | 7768 | 27204 | 3307250 | 35062 | 10234 |


### 时钟扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 58 | 4884 | 9994 | 5236 | 6448 | 14636 | 12832 | 14278 | 16680 | 2488 | 55155 | 8878 | 8214 | 174250 | 6866 | 2728 | 10879 | 2742 | 1928496 | 27515 | 1507496 | 77375 | 4211 | 13176 | 50469 | 311000 | 3734 | 1875 | 3741 | 4418 | 3950 | 875 | 1000 | 1859 | 10250 | 12593 | 3250 | 3808 | 16547 | 7740 | 5688 | 8127 | 10834 | 6346 | 8288 | 7924 | 3756 | 3204 | 3316 | 14421 | 364626 | 8406 |

### 时钟扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 50 | 29793 | 5701 | 6978 | 7290 | 28018 | 11783 | 12379 | 11407 | 6522 | 103160 | 15688 | 11040 | 517688 | 32740 | 4910 | 14793 | 4234 | 2827496 | 38375 | 3487000 | 213375 | 11234 | 13036 | 18593 | 569000 | 3468 | 4875 | 4174 | 5599 | 27216 | 2015 | 2718 | 4640 | 59593 | 33062 | 23062 | 5316 | 26125 | 12086 | 17478 | 34062 | 66162 | 17868 | 15410 | 12484 | 7424 | 4361 | 37003 | 26808 | 221500 | 34594 |
| 2 | MiniOS | 54 | 5154 | 5224 | 6677 | 6282 | 9692 | 4969 | 5152 | 4958 | 2200 | 52624 | 8760 | 8995 | 142625 | 5267 | 2152 | 10144 | 2129 | 1422496 | 28531 | 1212000 | 81875 | 3984 | 9802 | 44219 | 204248 | 3741 | 1922 | 3944 | 4204 | 4242 | 906 | 1093 | 1984 | 13843 | 13156 | 3343 | 3910 | 17218 | 8010 | 5810 | 8398 | 11214 | 6538 | 8574 | 8166 | 3920 | 3361 | 3441 | 14907 | 373250 | 8656 |
| 3 | MiniOS | 52 | 5038 | 4779 | 5646 | 5952 | 9590 | 4852 | 4766 | 4820 | 1869 | 46404 | 8433 | 7950 | 133938 | 4924 | 1928 | 11718 | 2005 | 1247000 | 28218 | 1016000 | 78500 | 3828 | 9614 | 42250 | 192752 | 3689 | 1906 | 3847 | 4164 | 4066 | 875 | 1015 | 1890 | 10609 | 13000 | 3281 | 3882 | 17000 | 7937 | 5822 | 8264 | 11124 | 6464 | 8346 | 8074 | 3820 | 3235 | 3401 | 14830 | 384000 | 8875 |
| 4 | 基准内核 | 56 | 36843 | 7112 | 8306 | 9232 | 25644 | 11492 | 10770 | 14784 | 6180 | 92004 | 15337 | 11536 | 528125 | 33826 | 5246 | 17852 | 4924 | 4153504 | 83609 | 4846496 | 280750 | 15390 | 18829 | 21312 | 603252 | 4977 | 5031 | 5891 | 8008 | 55703 | 1984 | 2578 | 4765 | 40312 | 20593 | 24281 | 5191 | 26343 | 11470 | 15636 | 28748 | 50455 | 11998 | 9678 | 12570 | 7265 | 3390 | 24128 | 17218 | 196250 | 31594 |
| 5 | 基准内核 | 51 | 29518 | 5584 | 6834 | 7164 | 18787 | 8102 | 8190 | 8152 | 4214 | 65401 | 11360 | 11302 | 513312 | 32906 | 4146 | 13006 | 4011 | 2895000 | 34484 | 3519504 | 215375 | 11343 | 12822 | 18187 | 564752 | 3435 | 4531 | 4119 | 5443 | 27694 | 1984 | 2531 | 4500 | 39703 | 19468 | 24515 | 5050 | 26703 | 11372 | 15226 | 28216 | 49484 | 11680 | 9531 | 11948 | 7907 | 3314 | 22971 | 16728 | 166124 | 28781 |
| 6 | MiniOS | 52 | 4864 | 4509 | 5218 | 5684 | 8834 | 4676 | 4714 | 4706 | 1800 | 45555 | 8196 | 7970 | 134937 | 4880 | 1892 | 11862 | 1983 | 1241000 | 27328 | 1005504 | 78313 | 3765 | 9180 | 41437 | 184752 | 3641 | 1843 | 3822 | 4095 | 4086 | 890 | 1015 | 1859 | 10546 | 12968 | 3250 | 3917 | 16734 | 7968 | 5710 | 8258 | 10931 | 6410 | 8422 | 8093 | 3872 | 3308 | 3398 | 14758 | 368250 | 8469 |
| 7 | MiniOS | 52 | 4819 | 4448 | 5099 | 5688 | 8610 | 4572 | 4613 | 4582 | 1764 | 45426 | 8146 | 8023 | 135125 | 4739 | 1873 | 11753 | 1978 | 1235504 | 27125 | 1011000 | 75625 | 3695 | 9084 | 40875 | 188748 | 3571 | 1828 | 3742 | 4008 | 4052 | 875 | 1015 | 1859 | 10343 | 12547 | 3359 | 3785 | 16422 | 7750 | 5638 | 8096 | 10668 | 6330 | 8204 | 7848 | 4062 | 3424 | 4264 | 14900 | 370750 | 8687 |
| 8 | 基准内核 | 52 | 30192 | 5772 | 7173 | 7431 | 19798 | 8444 | 8492 | 8506 | 4433 | 67340 | 11309 | 11214 | 538000 | 34069 | 4445 | 13790 | 3335 | 3034504 | 40297 | 3548000 | 211812 | 11671 | 13304 | 18562 | 554248 | 3519 | 4547 | 4164 | 5576 | 27228 | 2000 | 2562 | 4656 | 42703 | 20156 | 23734 | 5152 | 25109 | 11224 | 15826 | 28588 | 49966 | 11828 | 9610 | 12132 | 7110 | 3410 | 23812 | 16839 | 157126 | 32594 |
| 9 | 基准内核 | 51 | 29664 | 5620 | 6882 | 7206 | 18684 | 8120 | 8248 | 8201 | 4186 | 71016 | 10834 | 10808 | 502375 | 33129 | 4251 | 13094 | 3308 | 2928000 | 36578 | 3607000 | 213750 | 11296 | 13014 | 18062 | 553000 | 3460 | 4656 | 4145 | 5565 | 26542 | 2047 | 2547 | 4531 | 38640 | 21000 | 23297 | 5222 | 25375 | 11205 | 15372 | 28360 | 50268 | 11690 | 9530 | 12025 | 7982 | 3403 | 23934 | 16786 | 178500 | 29593 |
| 10 | MiniOS | 53 | 5196 | 4850 | 6003 | 5835 | 9332 | 4864 | 4783 | 4775 | 1842 | 45404 | 8461 | 7971 | 134500 | 4863 | 1930 | 11864 | 2012 | 1227496 | 27515 | 1004496 | 77375 | 3789 | 9242 | 41750 | 191500 | 3716 | 1968 | 4011 | 4152 | 4089 | 906 | 1062 | 1937 | 10703 | 13031 | 3375 | 4066 | 17046 | 8053 | 5779 | 8279 | 11517 | 6490 | 8408 | 8122 | 3906 | 3322 | 3456 | 14881 | 365000 | 8625 |

### 时钟扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 62 | 43232 | 5906 | 7144 | 7404 | 46869 | 8312 | 8534 | 8516 | 2194 | 140260 | 11426 | 11396 | 637938 | 35669 | 1881 | 41048 | 1502 | 3000000 | 69703 | 2868000 | 210750 | 11851 | 41028 | 18750 | 756000 | 3139 | 4765 | 4438 | 5926 | 25908 | 2078 | 6312 | 14875 | 155172 | 49968 | 333125 | 12164 | 84500 | 28380 | 50030 | 32822 | 56096 | 13085 | 10164 | 13108 | 7784 | 5996 | 94607 | 40344 | 425750 | 68469 |
| 2 | MiniOS | 61 | 5206 | 4823 | 5794 | 6170 | 20243 | 5078 | 5031 | 5043 | 2720 | 111967 | 8800 | 8500 | 236063 | 8169 | 2273 | 27561 | 4174 | 6108000 | 45468 | 2431504 | 84188 | 4078 | 10589 | 48594 | 321248 | 4693 | 1937 | 4064 | 4475 | 4374 | 875 | 1046 | 1937 | 11046 | 13765 | 3531 | 4175 | 17359 | 8442 | 6058 | 8478 | 11476 | 6806 | 8944 | 8732 | 4124 | 3508 | 3664 | 16284 | 457376 | 9375 |
| 3 | MiniOS | 60 | 5311 | 4968 | 5791 | 6186 | 21420 | 5424 | 5434 | 5465 | 2586 | 223292 | 9868 | 11918 | 657812 | 12979 | 2221 | 44300 | 1998 | 2599000 | 38687 | 1994504 | 81875 | 4046 | 10826 | 50000 | 338248 | 4728 | 1922 | 4166 | 4536 | 4452 | 875 | 1046 | 1922 | 11250 | 13812 | 3656 | 4296 | 17718 | 8668 | 6089 | 8630 | 11634 | 6830 | 8996 | 8954 | 4181 | 3514 | 3754 | 15868 | 476376 | 9781 |
| 4 | 基准内核 | 166 | 47758 | 6010 | 7544 | 7814 | 44162 | 8541 | 8802 | 8820 | 3741 | 203881 | 12176 | 12139 | 4621250 | 81417 | 2840 | 41421 | 2645 | 3324504 | 79078 | 3094000 | 220625 | 12109 | 41656 | 18906 | 813000 | 4463 | 4765 | 4424 | 5796 | 72244 | 5953 | 6250 | 11140 | 98218 | 51984 | 252750 | 13718 | 71281 | 29444 | 16552 | 29624 | 51563 | 12054 | 9750 | 12365 | 7436 | 3405 | 25644 | 17093 | 247874 | 44750 |
| 5 | 基准内核 | 58 | 48882 | 6318 | 7850 | 8094 | 106874 | 24140 | 25362 | 19398 | 2942 | 187034 | 11604 | 11704 | 661250 | 43250 | 2689 | 39781 | 1940 | 2790000 | 66422 | 2829504 | 208500 | 11890 | 37124 | 18094 | 726500 | 2878 | 4562 | 4166 | 5564 | 26272 | 1906 | 2515 | 4546 | 41937 | 21218 | 49203 | 5117 | 26156 | 11072 | 15022 | 29177 | 50336 | 11773 | 9454 | 11940 | 7203 | 3338 | 24086 | 16278 | 219874 | 45062 |
| 6 | MiniOS | 58 | 5111 | 4766 | 5724 | 6410 | 21142 | 4956 | 4948 | 4924 | 1768 | 105028 | 8724 | 8494 | 216937 | 5674 | 1662 | 34816 | 1368 | 2478504 | 38000 | 1906504 | 81562 | 3968 | 10422 | 49937 | 309252 | 3007 | 1906 | 4002 | 4538 | 4379 | 921 | 1172 | 1906 | 11000 | 13531 | 3703 | 4167 | 17156 | 8327 | 5970 | 8386 | 11223 | 6721 | 8747 | 8526 | 4056 | 3531 | 3656 | 16171 | 480124 | 11187 |
| 7 | MiniOS | 59 | 5216 | 4768 | 5737 | 6100 | 20170 | 4885 | 4874 | 4933 | 1776 | 105409 | 8713 | 8404 | 217063 | 5738 | 1706 | 34786 | 1332 | 2416496 | 36500 | 1938496 | 85125 | 3953 | 10245 | 53812 | 308500 | 2970 | 1875 | 4146 | 4417 | 4330 | 875 | 1000 | 1875 | 11125 | 13578 | 3390 | 4085 | 17109 | 8302 | 5934 | 8376 | 11291 | 6736 | 8778 | 8472 | 4058 | 3460 | 3639 | 15800 | 476000 | 9281 |
| 8 | 基准内核 | 62 | 43855 | 5863 | 7108 | 7437 | 47110 | 8338 | 8565 | 8502 | 2132 | 160904 | 11518 | 11463 | 667375 | 36236 | 1894 | 41295 | 1545 | 2863000 | 64843 | 3203000 | 214812 | 11820 | 39370 | 19156 | 821748 | 2891 | 4671 | 4286 | 5708 | 26092 | 1968 | 2609 | 4656 | 44297 | 20687 | 51187 | 5203 | 26453 | 11556 | 15898 | 29275 | 50892 | 12110 | 9750 | 12470 | 7366 | 3420 | 24483 | 17129 | 229126 | 45250 |
| 9 | 基准内核 | 58 | 43472 | 5828 | 7074 | 7450 | 44962 | 8274 | 8547 | 8547 | 2144 | 143084 | 11522 | 11537 | 632125 | 35743 | 1883 | 40871 | 1514 | 2793496 | 65781 | 2893496 | 214812 | 11562 | 41025 | 18468 | 770500 | 2880 | 4656 | 4242 | 5685 | 26332 | 2015 | 2609 | 4625 | 42922 | 21156 | 50515 | 5105 | 26062 | 11715 | 16339 | 30806 | 54164 | 12250 | 9872 | 12462 | 7423 | 3459 | 26179 | 17390 | 223126 | 33531 |
| 10 | MiniOS | 63 | 5280 | 5024 | 6050 | 6453 | 21856 | 5134 | 5148 | 5459 | 3579 | 112820 | 9228 | 9012 | 231438 | 7210 | 1992 | 34971 | 2128 | 2857496 | 41218 | 1978000 | 84437 | 4242 | 10802 | 58062 | 320752 | 4475 | 1953 | 4131 | 4574 | 4526 | 890 | 1047 | 1922 | 11421 | 13922 | 3515 | 4289 | 17828 | 8730 | 6210 | 8749 | 11800 | 7104 | 9293 | 8954 | 4293 | 3630 | 3837 | 16685 | 504250 | 9687 |

### 时钟扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 60 | 76746 | 6540 | 7980 | 8116 | 237994 | 30620 | 62041 | 29751 | 5253 | 2687636 | 61068 | 33572 | 4632500 | 257948 | 4544 | 92111 | 5145 | 7029000 | 290015 | 5285000 | 219750 | 12765 | 40900 | 19187 | 1429752 | 6910 | 4765 | 4876 | 6870 | 48680 | 1984 | 2656 | 4718 | 50015 | 24468 | 42593 | 5140 | 28562 | 12180 | 16800 | 29354 | 52340 | 12392 | 9916 | 12842 | 7988 | 3434 | 24830 | 17113 | 293750 | 39406 |
| 2 | MiniOS | 62 | 5478 | 5163 | 6113 | 6571 | 20317 | 5211 | 5201 | 5182 | 2360 | 208463 | 9320 | 9008 | 357250 | 14965 | 1789 | 35434 | 3310 | 11722000 | 142140 | 3945504 | 84250 | 4125 | 10750 | 116125 | 601500 | 5259 | 5328 | 14701 | 9312 | 8294 | 2812 | 1062 | 1922 | 11422 | 30812 | 3531 | 8066 | 17953 | 9110 | 6248 | 9121 | 12044 | 7425 | 11298 | 18150 | 6054 | 6494 | 4762 | 33253 | 1823500 | 43594 |
| 3 | MiniOS | 60 | 9358 | 12157 | 9786 | 6912 | 18728 | 5188 | 5033 | 5011 | 2089 | 341648 | 9112 | 8932 | 490312 | 14217 | 3219 | 112748 | 3289 | 12438504 | 160500 | 6959504 | 95625 | 4054 | 77468 | 83437 | 529752 | 6179 | 1906 | 4225 | 4610 | 4472 | 921 | 1093 | 2000 | 11140 | 14718 | 3593 | 4511 | 18218 | 8889 | 6399 | 9466 | 12448 | 7256 | 10004 | 9183 | 4294 | 3616 | 3814 | 17018 | 815124 | 9468 |
| 4 | 基准内核 | 60 | 83624 | 6480 | 7612 | 7848 | 63998 | 9064 | 9324 | 9520 | 4362 | 472550 | 13204 | 13106 | 937938 | 75784 | 4053 | 46482 | 4175 | 4693496 | 205484 | 4631504 | 223312 | 12281 | 35625 | 20312 | 1675000 | 6654 | 4828 | 5018 | 5990 | 24902 | 2093 | 2703 | 4828 | 45125 | 22781 | 50625 | 6097 | 27000 | 11828 | 16976 | 31139 | 55297 | 12600 | 10160 | 13044 | 8030 | 3840 | 26694 | 17678 | 283000 | 42094 |
| 5 | 基准内核 | 62 | 72141 | 5979 | 7338 | 7634 | 43204 | 8537 | 8922 | 8851 | 4154 | 528602 | 11778 | 11691 | 905063 | 63440 | 3134 | 38729 | 3790 | 4757496 | 202328 | 4211000 | 223500 | 12953 | 41210 | 20375 | 1185248 | 6399 | 4890 | 4431 | 5916 | 25784 | 2109 | 2609 | 4672 | 45453 | 23718 | 50281 | 5351 | 26593 | 11656 | 16634 | 30536 | 53233 | 12148 | 9922 | 13076 | 7615 | 3442 | 26711 | 17366 | 328500 | 46687 |
| 6 | MiniOS | 63 | 5332 | 4909 | 5930 | 6430 | 21092 | 5161 | 5128 | 5105 | 2345 | 205368 | 9271 | 8892 | 290250 | 10470 | 2213 | 34912 | 3003 | 4530000 | 55781 | 2698504 | 84812 | 4179 | 10778 | 78375 | 513000 | 5564 | 1921 | 4182 | 4591 | 4486 | 906 | 1062 | 1953 | 11546 | 14156 | 3828 | 4312 | 17687 | 8778 | 6294 | 8744 | 11820 | 7066 | 9222 | 8958 | 4383 | 3618 | 3796 | 16660 | 580250 | 9625 |
| 7 | MiniOS | 60 | 5286 | 4849 | 5848 | 6214 | 21243 | 5058 | 5033 | 5102 | 2292 | 212103 | 8990 | 8970 | 337562 | 10354 | 2217 | 34351 | 3071 | 4329504 | 63953 | 2581496 | 82562 | 4000 | 10502 | 68281 | 495252 | 5510 | 1906 | 4080 | 4436 | 4321 | 890 | 1047 | 1921 | 11250 | 13640 | 3453 | 4113 | 17734 | 8512 | 6110 | 8532 | 11423 | 6926 | 9140 | 8890 | 4192 | 3561 | 3726 | 16192 | 592500 | 9687 |
| 8 | 基准内核 | 60 | 72850 | 5882 | 7049 | 7570 | 44888 | 8505 | 8626 | 8582 | 4178 | 552372 | 11535 | 11512 | 843000 | 63403 | 3229 | 41834 | 4032 | 4234000 | 206734 | 3788496 | 221312 | 12007 | 41121 | 19312 | 1079000 | 6480 | 4703 | 4332 | 6152 | 25724 | 1953 | 2562 | 4609 | 46343 | 21234 | 34593 | 5210 | 27515 | 11516 | 15708 | 29710 | 52702 | 12705 | 9834 | 12833 | 8742 | 3416 | 30110 | 16670 | 292874 | 54125 |
| 9 | 基准内核 | 58 | 71612 | 5870 | 7028 | 7453 | 50153 | 9329 | 8488 | 8765 | 4182 | 528226 | 11293 | 11227 | 816812 | 52299 | 2343 | 41770 | 3448 | 3734000 | 191922 | 3559000 | 217313 | 11929 | 42715 | 18906 | 1030500 | 5714 | 4547 | 4266 | 6030 | 25953 | 1968 | 2547 | 4578 | 43375 | 21234 | 51343 | 5097 | 25484 | 11954 | 15239 | 28262 | 49035 | 11802 | 9503 | 12136 | 7292 | 3318 | 23760 | 16710 | 244874 | 43250 |
| 10 | MiniOS | 60 | 5198 | 4858 | 5905 | 6230 | 21644 | 5088 | 5056 | 5070 | 2107 | 207192 | 9017 | 8658 | 374062 | 12159 | 1582 | 35170 | 2646 | 4260000 | 63640 | 2547496 | 83562 | 4054 | 10562 | 80750 | 492500 | 5054 | 1875 | 4112 | 4437 | 4384 | 890 | 1047 | 1890 | 11718 | 13968 | 3453 | 4164 | 17593 | 8736 | 6202 | 8646 | 11582 | 6922 | 9106 | 8883 | 4228 | 3574 | 3702 | 16257 | 619374 | 9718 |


### 信号量扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 52 | 4946 | 9100 | 5378 | 5829 | 14086 | 11589 | 11984 | 12486 | 1868 | 46882 | 8495 | 8226 | 135875 | 4891 | 1928 | 12157 | 2028 | 1236504 | 26781 | 1029504 | 77563 | 3734 | 9336 | 41031 | 189748 | 3733 | 1859 | 3812 | 4256 | 4102 | 984 | 1031 | 1890 | 10625 | 12953 | 3343 | 3960 | 16937 | 7936 | 5756 | 8310 | 11132 | 6486 | 8438 | 8110 | 3835 | 3316 | 3439 | 14820 | 368750 | 8594 |

### 信号量扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 51 | 30924 | 5903 | 7122 | 7732 | 20123 | 8420 | 8502 | 8402 | 4476 | 67347 | 11368 | 11401 | 516875 | 34573 | 4631 | 13619 | 4647 | 4082000 | 54125 | 7204504 | 303250 | 12937 | 14115 | 20844 | 816248 | 3965 | 4812 | 4294 | 5970 | 20269 | 1984 | 2578 | 4781 | 43328 | 21953 | 28703 | 5375 | 27093 | 11770 | 19026 | 30024 | 53358 | 12464 | 10007 | 13022 | 8026 | 3450 | 25080 | 17311 | 183376 | 31750 |
| 2 | MiniOS | 52 | 4982 | 4496 | 5248 | 5678 | 8846 | 4663 | 4680 | 4636 | 1785 | 45451 | 8158 | 7766 | 134437 | 4671 | 1856 | 11267 | 1978 | 1234000 | 27140 | 999504 | 75625 | 3625 | 8930 | 40687 | 185000 | 3560 | 1859 | 3709 | 3974 | 3997 | 859 | 1015 | 1890 | 10343 | 12437 | 3171 | 3804 | 16343 | 7650 | 5590 | 7976 | 10645 | 6227 | 8126 | 7864 | 3759 | 3230 | 3314 | 14456 | 361250 | 8312 |
| 3 | MiniOS | 52 | 4954 | 4556 | 5214 | 5824 | 9023 | 4724 | 4725 | 4746 | 1829 | 46278 | 8290 | 8018 | 132625 | 4827 | 1907 | 11935 | 2012 | 1231496 | 27734 | 1020000 | 79250 | 3804 | 9248 | 42156 | 187000 | 3704 | 1906 | 3860 | 4142 | 4145 | 890 | 1015 | 1890 | 10531 | 13125 | 3281 | 3921 | 16750 | 7923 | 5820 | 8216 | 11002 | 6434 | 8402 | 8108 | 3868 | 3272 | 3401 | 14914 | 363376 | 8406 |
| 4 | 基准内核 | 52 | 31006 | 5866 | 7192 | 7386 | 19692 | 8420 | 8510 | 8432 | 4503 | 69543 | 11432 | 11576 | 522312 | 34787 | 4505 | 13621 | 3430 | 2897000 | 40125 | 3579504 | 216563 | 11461 | 13595 | 18781 | 561252 | 3649 | 4890 | 4308 | 5783 | 26550 | 2046 | 2656 | 5046 | 42156 | 21156 | 25296 | 5335 | 27109 | 11696 | 15915 | 28952 | 50321 | 12554 | 10013 | 12465 | 7222 | 3460 | 24028 | 17773 | 174750 | 31562 |
| 5 | 基准内核 | 51 | 30724 | 5737 | 7083 | 7333 | 19483 | 8272 | 8422 | 8402 | 4429 | 68076 | 11325 | 11202 | 508562 | 33182 | 4391 | 13192 | 3364 | 3039504 | 38859 | 3530504 | 218563 | 11414 | 13388 | 17812 | 585248 | 3618 | 4625 | 4126 | 5634 | 26569 | 1937 | 2578 | 4625 | 39796 | 20703 | 24453 | 5187 | 26515 | 11520 | 15756 | 28984 | 49796 | 11788 | 9647 | 12254 | 7326 | 3360 | 23983 | 17156 | 166750 | 30562 |
| 6 | MiniOS | 51 | 4811 | 4478 | 5130 | 5652 | 8762 | 4661 | 4631 | 4626 | 1781 | 45634 | 8210 | 7770 | 135812 | 4820 | 1870 | 11688 | 1968 | 1208000 | 27297 | 1002504 | 75125 | 3757 | 9014 | 40625 | 186000 | 3560 | 1859 | 3778 | 4020 | 4005 | 875 | 1015 | 1890 | 10312 | 12531 | 3203 | 3781 | 16531 | 7710 | 5594 | 8028 | 10772 | 6252 | 8136 | 7874 | 3749 | 3164 | 3287 | 14346 | 362500 | 8219 |
| 7 | MiniOS | 51 | 4820 | 4457 | 5071 | 5716 | 8682 | 4619 | 4602 | 4630 | 1779 | 45420 | 8186 | 7877 | 133875 | 4876 | 1871 | 11460 | 1961 | 1208000 | 28000 | 1002000 | 75438 | 3609 | 9090 | 42687 | 191748 | 3688 | 1890 | 3690 | 3996 | 3936 | 859 | 1000 | 1843 | 10187 | 12593 | 3187 | 3785 | 16375 | 7686 | 5584 | 8050 | 10664 | 6246 | 8186 | 7802 | 3685 | 3179 | 3329 | 14464 | 370626 | 8406 |
| 8 | 基准内核 | 55 | 31223 | 5894 | 7293 | 7496 | 20239 | 8720 | 8798 | 8704 | 4563 | 68989 | 11512 | 11439 | 523687 | 34465 | 4637 | 13978 | 3486 | 3042000 | 39953 | 3606000 | 225625 | 11632 | 13952 | 19687 | 587252 | 3660 | 4765 | 4352 | 5745 | 26368 | 2015 | 2593 | 4890 | 45906 | 20890 | 23515 | 5222 | 26031 | 11579 | 16160 | 29755 | 52562 | 12244 | 9871 | 12618 | 8305 | 3459 | 24688 | 17314 | 148876 | 32781 |
| 9 | 基准内核 | 52 | 32012 | 5937 | 7555 | 7702 | 20130 | 8287 | 8468 | 8480 | 4582 | 68773 | 11254 | 11218 | 501438 | 34441 | 4482 | 13530 | 3382 | 2992504 | 37453 | 3617496 | 219937 | 11711 | 13582 | 18281 | 583000 | 3589 | 5031 | 4224 | 5764 | 27016 | 2000 | 2672 | 4734 | 43406 | 21109 | 26109 | 5253 | 26968 | 11824 | 16296 | 71228 | 59684 | 16952 | 12595 | 13224 | 7821 | 3612 | 27402 | 18616 | 185376 | 31875 |
| 10 | MiniOS | 54 | 5169 | 5016 | 5370 | 5994 | 9592 | 4899 | 4804 | 4866 | 1881 | 47180 | 8636 | 8158 | 138125 | 4897 | 1937 | 11878 | 2042 | 1207000 | 28156 | 1016000 | 78625 | 3789 | 9494 | 42593 | 198000 | 3789 | 1890 | 3830 | 4222 | 4072 | 890 | 1031 | 1906 | 10812 | 13218 | 3328 | 3918 | 16921 | 7911 | 5749 | 8280 | 11167 | 6423 | 8326 | 8086 | 3893 | 3321 | 3460 | 15092 | 876000 | 8719 |

### 信号量扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 60 | 51294 | 6302 | 7428 | 7906 | 42696 | 8984 | 9142 | 9025 | 3698 | 365472 | 11974 | 12116 | 762437 | 44772 | 2774 | 39732 | 2433 | 3290000 | 83343 | 3120000 | 219750 | 12296 | 41205 | 19343 | 787000 | 7287 | 15828 | 11124 | 14135 | 42420 | 2031 | 2672 | 4859 | 46109 | 22281 | 37984 | 5308 | 27421 | 11996 | 16807 | 30814 | 55966 | 13254 | 10589 | 13997 | 8135 | 3574 | 28224 | 18242 | 290874 | 102750 |
| 2 | MiniOS | 61 | 5181 | 4814 | 5780 | 6167 | 21082 | 5017 | 4993 | 10838 | 3655 | 111823 | 8878 | 8544 | 249750 | 7585 | 1937 | 31431 | 1926 | 2656000 | 38390 | 1914504 | 80875 | 4054 | 10550 | 53593 | 350252 | 4610 | 2015 | 4252 | 4432 | 4378 | 875 | 1031 | 1921 | 11062 | 13718 | 3468 | 4250 | 17640 | 8572 | 6084 | 8582 | 11466 | 6874 | 8826 | 8560 | 4094 | 3471 | 3642 | 15820 | 489626 | 9406 |
| 3 | MiniOS | 164 | 8230 | 6376 | 8498 | 9192 | 53993 | 5527 | 5474 | 5504 | 2644 | 116751 | 9513 | 8976 | 258563 | 8827 | 2207 | 30688 | 2631 | 2708000 | 40656 | 2039496 | 84375 | 4125 | 10782 | 50437 | 354248 | 4964 | 1953 | 4215 | 4633 | 4588 | 922 | 1109 | 2015 | 11640 | 14343 | 3609 | 4300 | 17859 | 8737 | 6263 | 8878 | 12632 | 7529 | 15743 | 20437 | 8995 | 9154 | 4542 | 30233 | 1680250 | 33218 |
| 4 | 基准内核 | 146 | 50168 | 5976 | 7255 | 7790 | 51448 | 9112 | 10001 | 9304 | 4259 | 197694 | 11649 | 11706 | 700813 | 37328 | 1924 | 41977 | 1572 | 3338000 | 82406 | 3162496 | 229312 | 12320 | 41992 | 18875 | 785752 | 2972 | 4984 | 4420 | 6038 | 26696 | 2000 | 2828 | 4718 | 43890 | 21609 | 50984 | 5312 | 27156 | 11424 | 16306 | 29967 | 52470 | 12201 | 9804 | 12574 | 7448 | 3434 | 24913 | 17057 | 232500 | 45093 |
| 5 | 基准内核 | 60 | 49028 | 6016 | 7220 | 7500 | 48511 | 8588 | 8834 | 8712 | 2218 | 163503 | 11310 | 11357 | 651750 | 37066 | 1885 | 40280 | 1857 | 2927504 | 66859 | 3024000 | 216187 | 11687 | 41787 | 18562 | 775748 | 3104 | 4812 | 4256 | 5729 | 26192 | 1968 | 2734 | 4812 | 46046 | 21593 | 51203 | 5253 | 26640 | 11442 | 15710 | 29243 | 51480 | 12058 | 9667 | 12353 | 7486 | 3528 | 24554 | 16748 | 218374 | 43906 |
| 6 | MiniOS | 61 | 5206 | 4854 | 5828 | 6253 | 20960 | 5080 | 5084 | 5018 | 1837 | 106951 | 8944 | 8834 | 247375 | 5909 | 1712 | 34972 | 1379 | 2520000 | 37515 | 1906504 | 82375 | 4195 | 10438 | 50031 | 318500 | 3085 | 1968 | 4202 | 4711 | 4552 | 3718 | 2437 | 1968 | 38218 | 66281 | 10656 | 8015 | 28359 | 8682 | 6102 | 8505 | 11562 | 6853 | 8994 | 8850 | 4218 | 3550 | 3689 | 16143 | 471874 | 9750 |
| 7 | MiniOS | 58 | 5144 | 4709 | 5718 | 6065 | 20182 | 4952 | 4912 | 4965 | 1815 | 105592 | 8840 | 8547 | 216188 | 5903 | 1619 | 34820 | 1363 | 2446496 | 36656 | 1944496 | 80125 | 4023 | 10264 | 51031 | 317000 | 3100 | 1875 | 4217 | 4472 | 4335 | 859 | 1015 | 1906 | 10796 | 13578 | 3453 | 4101 | 17000 | 8364 | 5953 | 8264 | 11184 | 6785 | 8750 | 8521 | 4084 | 3500 | 3630 | 15793 | 470626 | 9468 |
| 8 | 基准内核 | 60 | 45165 | 5916 | 7245 | 7480 | 44870 | 8400 | 8754 | 8548 | 2074 | 150074 | 11620 | 11462 | 640562 | 36743 | 1901 | 36534 | 1501 | 2975496 | 68734 | 2939496 | 223250 | 11586 | 23128 | 18875 | 773500 | 2955 | 4656 | 4304 | 5770 | 26115 | 1953 | 2578 | 4734 | 43859 | 22453 | 51218 | 5222 | 27718 | 11868 | 16525 | 29962 | 51131 | 12158 | 9750 | 12554 | 7433 | 3439 | 24914 | 16993 | 218876 | 44687 |
| 9 | 基准内核 | 60 | 47616 | 5924 | 6976 | 7500 | 38749 | 8515 | 8744 | 8674 | 3628 | 208675 | 68804 | 57396 | 4859063 | 349680 | 7700 | 205284 | 7373 | 43429504 | 382515 | 23242504 | 870375 | 365000 | 286950 | 11718 | 3716748 | 12408 | 23000 | 10480 | 17270 | 263658 | 4390 | 7172 | 15703 | 215515 | 58125 | 307593 | 14027 | 110625 | 37886 | 219816 | 338304 | 568246 | 37797 | 25817 | 106834 | 56505 | 8562 | 140483 | 44220 | 1645624 | 168187 |
| 10 | MiniOS | 127 | 7170 | 11044 | 9138 | 17458 | 82034 | 21765 | 18936 | 21392 | 3657 | 275974 | 23786 | 16801 | 1232250 | 13103 | 2531 | 112042 | 2887 | 4868000 | 112765 | 5445000 | 91312 | 4328 | 41233 | 61093 | 415000 | 5987 | 4609 | 11822 | 17675 | 10049 | 953 | 3937 | 5500 | 32921 | 40765 | 3640 | 8808 | 35640 | 19734 | 9096 | 17693 | 19376 | 7448 | 15950 | 12714 | 4590 | 3778 | 12764 | 16916 | 621124 | 10093 |

### 信号量扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 63 | 99092 | 15908 | 21604 | 21926 | 341474 | 9511 | 9610 | 9474 | 4268 | 513378 | 15148 | 46480 | 3967625 | 225593 | 5675 | 187149 | 6082 | 26713000 | 482125 | 23941000 | 1351250 | 32773 | 56140 | 13281 | 4457748 | 7286 | 11187 | 11373 | 18888 | 145346 | 4406 | 6578 | 12171 | 358734 | 85968 | 378672 | 17117 | 117000 | 34654 | 142518 | 250077 | 601210 | 19157 | 12356 | 20449 | 10038 | 4350 | 34378 | 21429 | 446874 | 65531 |
| 2 | MiniOS | 60 | 5356 | 4946 | 6007 | 6606 | 76710 | 5708 | 5612 | 5626 | 2768 | 325772 | 9526 | 8968 | 716437 | 18385 | 3697 | 47796 | 3392 | 4822000 | 67031 | 2901000 | 85000 | 4164 | 11064 | 81562 | 447000 | 6005 | 1968 | 4292 | 4638 | 4460 | 906 | 1062 | 1953 | 11625 | 14437 | 3547 | 4343 | 17953 | 8821 | 6216 | 10264 | 12385 | 7440 | 9500 | 9275 | 4309 | 3784 | 3754 | 16480 | 782750 | 9656 |
| 3 | MiniOS | 62 | 5374 | 5002 | 6070 | 6576 | 114072 | 5628 | 5658 | 6196 | 2495 | 205680 | 9281 | 9280 | 711188 | 16363 | 2749 | 32568 | 3369 | 4300496 | 68234 | 3040000 | 89687 | 4179 | 11416 | 102656 | 493500 | 6011 | 1953 | 4191 | 4560 | 4417 | 890 | 1031 | 1906 | 11531 | 14156 | 3547 | 4296 | 17781 | 9159 | 6565 | 9166 | 12261 | 7153 | 11250 | 13122 | 4224 | 3670 | 3774 | 17074 | 794250 | 9719 |
| 4 | 基准内核 | 62 | 163453 | 11908 | 10744 | 10194 | 161280 | 8560 | 8604 | 8765 | 4216 | 549178 | 20508 | 22215 | 3149688 | 102232 | 3790 | 54832 | 4042 | 4675000 | 182921 | 5461000 | 219438 | 13421 | 72146 | 27750 | 2288500 | 7269 | 11687 | 6368 | 7652 | 97160 | 4828 | 6750 | 11468 | 49625 | 26218 | 108109 | 7367 | 43718 | 14505 | 24166 | 41168 | 65517 | 15890 | 11794 | 15240 | 8838 | 4726 | 32912 | 20650 | 582624 | 95844 |
| 5 | 基准内核 | 58 | 69568 | 5818 | 7206 | 8916 | 43196 | 8638 | 8742 | 8605 | 4190 | 406910 | 11440 | 11624 | 930875 | 99258 | 3047 | 41764 | 3780 | 4161000 | 183578 | 3968000 | 210688 | 11750 | 35391 | 18187 | 1853000 | 5740 | 6031 | 5358 | 7000 | 80228 | 3015 | 2953 | 5265 | 71734 | 48640 | 172203 | 11117 | 52000 | 17184 | 22791 | 42772 | 50702 | 11996 | 9698 | 12265 | 7410 | 3375 | 24472 | 16915 | 255500 | 46937 |
| 6 | MiniOS | 62 | 5331 | 4972 | 5874 | 6478 | 22622 | 5128 | 5137 | 5126 | 2173 | 195130 | 9256 | 8859 | 346187 | 10728 | 1719 | 34926 | 2681 | 3972504 | 64578 | 2589504 | 84437 | 4218 | 10780 | 76906 | 523000 | 5082 | 1922 | 4208 | 4592 | 4522 | 890 | 1156 | 1922 | 11609 | 14187 | 3484 | 4351 | 17812 | 8912 | 6258 | 8742 | 11756 | 7036 | 9206 | 9032 | 4376 | 3726 | 3850 | 16844 | 555250 | 9969 |
| 7 | MiniOS | 60 | 5284 | 4920 | 5900 | 6346 | 22287 | 5142 | 5092 | 5066 | 2173 | 196858 | 9236 | 8894 | 339000 | 8567 | 1689 | 34730 | 2996 | 3769000 | 54734 | 2411504 | 86063 | 4164 | 10912 | 77156 | 482248 | 5005 | 1984 | 4256 | 4638 | 4536 | 890 | 1047 | 1937 | 11515 | 14343 | 3593 | 4265 | 17812 | 8846 | 8162 | 8884 | 11986 | 8478 | 9653 | 9052 | 4398 | 4586 | 3796 | 16771 | 955250 | 10593 |
| 8 | 基准内核 | 58 | 65978 | 5820 | 7087 | 7358 | 46372 | 8340 | 8526 | 8454 | 3645 | 486357 | 11394 | 11422 | 873125 | 61027 | 3148 | 45050 | 3698 | 4306000 | 177890 | 4437496 | 216812 | 12468 | 41684 | 19656 | 1107000 | 6091 | 4750 | 4657 | 5772 | 27440 | 1984 | 2578 | 4718 | 52359 | 22937 | 58234 | 5398 | 27437 | 11901 | 15927 | 29269 | 52649 | 12456 | 9908 | 12940 | 7775 | 3516 | 31370 | 17068 | 256624 | 44375 |
| 9 | 基准内核 | 62 | 67752 | 6012 | 7324 | 7888 | 371036 | 20457 | 25410 | 9306 | 4212 | 500990 | 11974 | 11982 | 872875 | 63767 | 3067 | 39748 | 4120 | 4428496 | 178156 | 4319000 | 227687 | 12695 | 7738 | 20687 | 1051748 | 5860 | 4875 | 4901 | 6182 | 25900 | 2015 | 2609 | 4656 | 45156 | 22359 | 51718 | 5386 | 28687 | 11655 | 16224 | 31795 | 55799 | 12322 | 9906 | 12701 | 7756 | 3490 | 26696 | 17178 | 272500 | 49094 |
| 10 | MiniOS | 62 | 5326 | 5018 | 5979 | 6344 | 21704 | 5174 | 5152 | 5124 | 2415 | 199242 | 9208 | 8876 | 342875 | 11238 | 1817 | 33594 | 3081 | 4263504 | 60515 | 2542496 | 83500 | 4171 | 10828 | 77469 | 507748 | 5609 | 1906 | 4212 | 4661 | 4502 | 906 | 1047 | 1937 | 11703 | 14250 | 3609 | 4304 | 17906 | 8801 | 6286 | 8891 | 11829 | 7065 | 9238 | 9053 | 4276 | 3747 | 3835 | 16663 | 567624 | 9750 |


### 线程键扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 66 | 5325 | 9749 | 5550 | 6190 | 15155 | 12558 | 12863 | 12828 | 2032 | 50643 | 8970 | 8764 | 168813 | 7233 | 2089 | 10010 | 2388 | 1827496 | 27578 | 1251000 | 83063 | 4140 | 11968 | 46437 | 228000 | 5125 | 1953 | 3996 | 4952 | 4150 | 906 | 1031 | 1937 | 10828 | 13484 | 3343 | 3910 | 17890 | 8245 | 6099 | 8883 | 11716 | 7012 | 9180 | 9260 | 4785 | 3676 | 5818 | 17613 | 402124 | 8625 |

### 线程键扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 58 | 34915 | 6576 | 7475 | 8206 | 21266 | 8983 | 9057 | 9262 | 4621 | 76856 | 14758 | 15977 | 647063 | 41309 | 7031 | 24469 | 5460 | 3941504 | 39093 | 4840000 | 257188 | 12562 | 14524 | 19750 | 654248 | 4283 | 4984 | 4429 | 5976 | 37366 | 2015 | 2625 | 4765 | 46781 | 22109 | 26562 | 5316 | 26828 | 12124 | 16272 | 29248 | 56658 | 12749 | 10555 | 13592 | 9076 | 3991 | 29546 | 18280 | 173250 | 34906 |
| 2 | MiniOS | 53 | 5008 | 4622 | 5367 | 5884 | 9166 | 4860 | 4838 | 4885 | 3419 | 49248 | 8716 | 8404 | 143500 | 5093 | 3386 | 12100 | 2101 | 1308504 | 28375 | 1021504 | 79375 | 4000 | 10590 | 51312 | 218748 | 3979 | 2453 | 4106 | 4802 | 4266 | 890 | 1062 | 1937 | 11031 | 13547 | 3390 | 3996 | 17359 | 8086 | 5980 | 8487 | 11388 | 6606 | 8633 | 8376 | 3974 | 3358 | 3480 | 15227 | 363874 | 10719 |
| 3 | MiniOS | 54 | 5044 | 4672 | 5546 | 6030 | 9484 | 4910 | 4822 | 4884 | 1943 | 47404 | 8840 | 8321 | 135563 | 4995 | 1992 | 10241 | 2085 | 1229000 | 28453 | 1019496 | 79625 | 3836 | 10058 | 43031 | 194000 | 4060 | 1953 | 4098 | 4446 | 4401 | 921 | 1093 | 2015 | 11203 | 13609 | 3437 | 4035 | 17484 | 8439 | 6152 | 8740 | 11814 | 6854 | 8924 | 8480 | 4152 | 3382 | 3566 | 15663 | 368374 | 9000 |
| 4 | 基准内核 | 53 | 32975 | 5955 | 7282 | 7618 | 20712 | 8738 | 9152 | 8936 | 4655 | 74792 | 11903 | 11818 | 560563 | 36347 | 4626 | 14568 | 3530 | 3756496 | 40828 | 4331000 | 234375 | 12226 | 14460 | 19500 | 648000 | 3838 | 4781 | 4364 | 5943 | 26918 | 2046 | 2656 | 4781 | 43046 | 22765 | 26890 | 5500 | 27078 | 12104 | 17149 | 31211 | 54084 | 12424 | 9942 | 12743 | 7611 | 3486 | 25565 | 17772 | 170376 | 32969 |
| 5 | 基准内核 | 53 | 31912 | 5875 | 7233 | 7661 | 20260 | 8484 | 8702 | 8620 | 4566 | 68818 | 11498 | 11435 | 535187 | 34887 | 4560 | 14470 | 3504 | 3141000 | 40765 | 3930496 | 231125 | 11789 | 14470 | 21219 | 671248 | 3665 | 4828 | 4295 | 5974 | 25220 | 2000 | 2672 | 4734 | 42250 | 21359 | 24922 | 5253 | 28015 | 11823 | 16103 | 30286 | 53076 | 12590 | 9972 | 12866 | 8087 | 3507 | 25154 | 17607 | 188874 | 31781 |
| 6 | MiniOS | 52 | 4960 | 4591 | 5332 | 5854 | 9129 | 4762 | 4768 | 4742 | 1825 | 47324 | 8482 | 8112 | 134000 | 4943 | 1918 | 9398 | 2028 | 1173000 | 28015 | 961000 | 80125 | 3804 | 9492 | 41937 | 187000 | 3709 | 1953 | 3841 | 4182 | 4112 | 906 | 1062 | 1953 | 10625 | 13078 | 3343 | 3941 | 17125 | 8073 | 5892 | 8398 | 11222 | 6549 | 8568 | 8143 | 3876 | 3290 | 3426 | 14964 | 362874 | 8656 |
| 7 | MiniOS | 53 | 4950 | 4522 | 5186 | 5746 | 9114 | 4722 | 4704 | 4672 | 1809 | 47224 | 8315 | 7929 | 134625 | 4878 | 1897 | 9296 | 2018 | 1176496 | 27890 | 961496 | 79437 | 3804 | 9384 | 42375 | 185248 | 3722 | 1906 | 3832 | 4144 | 4204 | 890 | 1015 | 1859 | 10468 | 12921 | 3250 | 3878 | 16968 | 8052 | 5798 | 8244 | 11080 | 6406 | 8452 | 8070 | 3840 | 3278 | 3440 | 14836 | 361000 | 8625 |
| 8 | 基准内核 | 54 | 35358 | 6740 | 7394 | 7616 | 26840 | 9195 | 10018 | 16066 | 5816 | 73178 | 11804 | 11812 | 553250 | 36003 | 4487 | 13951 | 3482 | 3365504 | 39625 | 4262000 | 230625 | 11867 | 14205 | 19562 | 660252 | 3682 | 4750 | 4350 | 6100 | 25622 | 2031 | 2640 | 4765 | 44609 | 21359 | 26312 | 5648 | 27765 | 12816 | 20158 | 32152 | 62544 | 12553 | 10202 | 13166 | 7658 | 3525 | 27400 | 17768 | 213376 | 32031 |
| 9 | 基准内核 | 52 | 29994 | 5788 | 7046 | 7342 | 19442 | 8451 | 8560 | 8638 | 4371 | 67928 | 11192 | 11470 | 552187 | 35106 | 4313 | 13240 | 3968 | 3087496 | 39343 | 3942000 | 210062 | 11437 | 13209 | 19250 | 648500 | 3505 | 4640 | 4258 | 5713 | 24644 | 1937 | 2687 | 4625 | 44890 | 21187 | 24671 | 6070 | 28109 | 11444 | 15411 | 28824 | 50100 | 12328 | 9832 | 12318 | 7380 | 3384 | 24015 | 16986 | 172876 | 29750 |
| 10 | MiniOS | 52 | 5092 | 4659 | 5448 | 5920 | 9184 | 4882 | 4877 | 4850 | 1853 | 47184 | 8544 | 8160 | 132687 | 4938 | 1929 | 9411 | 2030 | 1173000 | 28062 | 951496 | 78875 | 3828 | 9566 | 43312 | 184000 | 3749 | 1921 | 3876 | 4180 | 4202 | 906 | 1047 | 1937 | 10922 | 13218 | 3375 | 4003 | 17265 | 8104 | 5925 | 8498 | 11476 | 6494 | 8526 | 8278 | 3944 | 3365 | 3484 | 15226 | 367750 | 8781 |

### 线程键扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 61 | 47730 | 5938 | 7442 | 7557 | 44631 | 12764 | 9872 | 9761 | 3640 | 208056 | 46510 | 30490 | 669500 | 47636 | 4870 | 28313 | 2980 | 3449000 | 77859 | 3452000 | 210313 | 12171 | 36770 | 54969 | 2885000 | 5380 | 4671 | 4356 | 5814 | 25044 | 1984 | 2671 | 4703 | 48031 | 21390 | 36531 | 5167 | 26781 | 11502 | 15514 | 29300 | 53568 | 12014 | 9846 | 12450 | 7598 | 3461 | 27150 | 18735 | 230374 | 45094 |
| 2 | MiniOS | 60 | 5245 | 4856 | 5884 | 6256 | 16554 | 5061 | 5044 | 5035 | 2879 | 105238 | 9002 | 8688 | 217750 | 8403 | 2103 | 29411 | 2188 | 2574496 | 36437 | 1930000 | 83562 | 4101 | 10584 | 50250 | 304252 | 5105 | 1937 | 4180 | 4498 | 4380 | 890 | 1062 | 1922 | 11281 | 13875 | 3500 | 4277 | 17703 | 8523 | 6140 | 8750 | 11740 | 6951 | 9016 | 8698 | 4206 | 3595 | 3720 | 16191 | 483374 | 9594 |
| 3 | MiniOS | 62 | 5376 | 5076 | 6004 | 6385 | 16659 | 5186 | 5136 | 5136 | 2822 | 104737 | 9344 | 9156 | 233375 | 7968 | 2159 | 29942 | 2333 | 2630000 | 37421 | 1965000 | 90750 | 4132 | 10798 | 48437 | 327248 | 5021 | 1984 | 4356 | 6403 | 4762 | 937 | 1093 | 2031 | 11828 | 15031 | 4484 | 4664 | 18718 | 9290 | 6339 | 8952 | 11986 | 7105 | 9274 | 9216 | 4478 | 3687 | 3906 | 17158 | 490126 | 10031 |
| 4 | 基准内核 | 60 | 44244 | 6154 | 7142 | 7456 | 39768 | 8441 | 8580 | 9246 | 3529 | 173784 | 11974 | 12414 | 952125 | 51802 | 2969 | 32078 | 2984 | 3413000 | 77421 | 3426000 | 224062 | 12453 | 33049 | 18656 | 890500 | 7233 | 13406 | 10712 | 13837 | 23941 | 1968 | 2593 | 4625 | 44171 | 21484 | 37093 | 5265 | 27734 | 11981 | 16320 | 30800 | 51520 | 12329 | 9801 | 12625 | 7503 | 5728 | 99276 | 17303 | 283000 | 43656 |
| 5 | 基准内核 | 60 | 47139 | 5915 | 7114 | 7694 | 47322 | 8688 | 8872 | 9052 | 3687 | 185114 | 11310 | 11350 | 671313 | 46819 | 3274 | 34738 | 3046 | 3218000 | 74062 | 3456504 | 209313 | 11836 | 34841 | 18750 | 785500 | 4487 | 4640 | 4464 | 5797 | 25358 | 1968 | 2593 | 4703 | 43312 | 20687 | 43750 | 5238 | 26609 | 11464 | 15751 | 28668 | 50352 | 12011 | 9720 | 12319 | 7294 | 3348 | 24274 | 16893 | 212124 | 37125 |
| 6 | MiniOS | 62 | 5330 | 4976 | 6096 | 6480 | 16881 | 5248 | 5271 | 5226 | 2591 | 105194 | 9352 | 8966 | 227750 | 7743 | 2086 | 29852 | 2215 | 2382000 | 36015 | 1942000 | 84812 | 4164 | 10808 | 48687 | 318500 | 5123 | 1984 | 4290 | 4630 | 4574 | 921 | 1093 | 2031 | 11718 | 14375 | 3672 | 4332 | 18093 | 8925 | 6353 | 10232 | 11976 | 7199 | 9242 | 9041 | 4320 | 3675 | 3878 | 16442 | 470750 | 9875 |
| 7 | MiniOS | 62 | 5557 | 4948 | 5927 | 6380 | 16920 | 5126 | 5108 | 5159 | 2911 | 103050 | 9238 | 8888 | 233250 | 7731 | 2302 | 29612 | 2293 | 2528000 | 37062 | 1984504 | 85062 | 4109 | 10596 | 48906 | 312000 | 5053 | 1968 | 4204 | 4562 | 4483 | 890 | 1047 | 1953 | 11562 | 14484 | 3578 | 4277 | 17765 | 8709 | 6256 | 8844 | 11907 | 7037 | 9176 | 8893 | 4285 | 3654 | 3792 | 16533 | 475500 | 10093 |
| 8 | 基准内核 | 61 | 45819 | 5942 | 7014 | 7542 | 41946 | 8848 | 9066 | 8707 | 3580 | 182374 | 11678 | 11652 | 740125 | 47315 | 3253 | 35408 | 3098 | 3730000 | 78343 | 3677000 | 214750 | 12296 | 25129 | 20968 | 900500 | 4477 | 4656 | 4416 | 5773 | 24979 | 1968 | 2625 | 4672 | 42734 | 21937 | 44093 | 5156 | 26609 | 11222 | 15498 | 29296 | 50362 | 12167 | 9828 | 12244 | 7392 | 3341 | 24868 | 16701 | 246000 | 40343 |
| 9 | 基准内核 | 59 | 45520 | 5906 | 7025 | 7496 | 43040 | 8626 | 8665 | 8550 | 3320 | 180133 | 11565 | 11494 | 683813 | 48961 | 3562 | 35886 | 3091 | 3590000 | 79156 | 3678496 | 210125 | 11578 | 35637 | 20812 | 986500 | 5916 | 5156 | 4570 | 5915 | 28300 | 1984 | 2828 | 4750 | 48703 | 22593 | 47718 | 5257 | 26468 | 11932 | 17862 | 32159 | 52488 | 12310 | 9861 | 12488 | 7518 | 3384 | 25192 | 17028 | 273874 | 40468 |
| 10 | MiniOS | 61 | 5254 | 4976 | 5884 | 6464 | 17166 | 5552 | 5582 | 5568 | 2903 | 106002 | 9289 | 8940 | 226000 | 7773 | 2159 | 30806 | 2389 | 3975504 | 54672 | 2425000 | 85812 | 4140 | 11228 | 55750 | 363000 | 4718 | 1984 | 4286 | 4714 | 4738 | 921 | 1078 | 2000 | 11750 | 14406 | 3672 | 4289 | 17953 | 8840 | 6250 | 8829 | 11867 | 6999 | 9145 | 12181 | 9470 | 4028 | 5043 | 16964 | 473374 | 10312 |

### 线程键扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 | 条件往返 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 60 | 62915 | 5980 | 7170 | 7481 | 41822 | 8630 | 8646 | 8666 | 4157 | 455744 | 11578 | 11657 | 924375 | 71628 | 3466 | 17470 | 4220 | 4668504 | 157359 | 4404000 | 229500 | 12171 | 36648 | 20187 | 1050252 | 6472 | 4672 | 4411 | 6138 | 25360 | 1968 | 2593 | 4812 | 49906 | 25265 | 50843 | 5210 | 27343 | 12204 | 18896 | 33193 | 57073 | 12913 | 10372 | 13168 | 8620 | 3776 | 27363 | 18119 | 338500 | 49531 |
| 2 | MiniOS | 62 | 6888 | 7758 | 8192 | 7169 | 54378 | 5520 | 6282 | 5552 | 2956 | 276685 | 9948 | 9300 | 629750 | 19736 | 2781 | 69048 | 3322 | 7821496 | 112281 | 5194000 | 90938 | 4086 | 13411 | 142437 | 998500 | 6539 | 6328 | 17644 | 16518 | 7056 | 2093 | 2390 | 5578 | 17781 | 46781 | 10359 | 4214 | 42922 | 20931 | 18344 | 9155 | 12018 | 7596 | 10511 | 25970 | 5616 | 8291 | 4096 | 24732 | 1407376 | 31375 |
| 3 | MiniOS | 61 | 7116 | 5222 | 6204 | 7420 | 29536 | 5364 | 5288 | 5290 | 3268 | 209404 | 9645 | 9340 | 436062 | 10519 | 2561 | 30447 | 3263 | 4357496 | 52859 | 2379000 | 87125 | 4203 | 10871 | 76781 | 528000 | 5874 | 1953 | 4297 | 4671 | 4565 | 921 | 1046 | 1953 | 11656 | 14203 | 3640 | 4468 | 18156 | 8898 | 6292 | 8790 | 11992 | 7219 | 9533 | 9170 | 4441 | 3708 | 3930 | 16813 | 557500 | 10250 |
| 4 | 基准内核 | 60 | 63725 | 5887 | 6966 | 7419 | 41372 | 8368 | 8669 | 8642 | 4132 | 435681 | 11994 | 11678 | 845438 | 69341 | 3610 | 36604 | 4272 | 5431496 | 149125 | 4348000 | 212938 | 12468 | 35834 | 19781 | 1142752 | 6258 | 4671 | 4419 | 5789 | 24357 | 1984 | 2609 | 4656 | 43796 | 21890 | 44015 | 5074 | 27062 | 11444 | 15956 | 28796 | 50758 | 12020 | 9654 | 12298 | 7355 | 3378 | 24348 | 16769 | 285250 | 40031 |
| 5 | 基准内核 | 78 | 85540 | 6332 | 7572 | 8029 | 64230 | 8866 | 9184 | 9190 | 4017 | 345675 | 12841 | 12584 | 1662125 | 92068 | 4463 | 59074 | 4033 | 6953496 | 197921 | 8266000 | 226563 | 12523 | 58670 | 20218 | 1880500 | 6741 | 4843 | 4562 | 6313 | 37173 | 3015 | 3312 | 4750 | 57625 | 32687 | 116531 | 7019 | 30593 | 12228 | 17292 | 32348 | 54688 | 12673 | 10320 | 13490 | 7686 | 4598 | 28994 | 18526 | 380626 | 77687 |
| 6 | MiniOS | 61 | 5366 | 5033 | 5820 | 6240 | 20130 | 5066 | 5090 | 5061 | 2739 | 187137 | 9412 | 8898 | 583500 | 13832 | 2667 | 49090 | 3187 | 4438504 | 62953 | 2695000 | 83437 | 4062 | 11298 | 85844 | 575252 | 5818 | 1937 | 4186 | 4527 | 4434 | 890 | 1047 | 1937 | 11281 | 13843 | 3562 | 4203 | 18047 | 8606 | 6581 | 8931 | 11896 | 6817 | 9139 | 9106 | 4290 | 3599 | 3758 | 16965 | 635376 | 10031 |
| 7 | MiniOS | 61 | 5544 | 5115 | 6163 | 6606 | 22359 | 5225 | 5232 | 5256 | 2670 | 215440 | 9864 | 9120 | 601875 | 12798 | 2727 | 48616 | 3606 | 6491504 | 91500 | 5136000 | 152625 | 5984 | 13963 | 105218 | 580748 | 6201 | 2015 | 4508 | 4734 | 4776 | 906 | 1062 | 2015 | 11640 | 14359 | 3562 | 4429 | 18718 | 9320 | 6463 | 9313 | 12008 | 7180 | 9316 | 9179 | 4376 | 3740 | 4382 | 16949 | 746126 | 11937 |
| 8 | 基准内核 | 66 | 103198 | 6426 | 7638 | 8028 | 74753 | 9178 | 9328 | 9496 | 3608 | 616634 | 12408 | 12964 | 1459750 | 93542 | 4035 | 51230 | 5448 | 5922000 | 204640 | 6259000 | 213250 | 13000 | 44694 | 19094 | 1699752 | 6608 | 4750 | 4502 | 5918 | 46868 | 2031 | 3000 | 4781 | 46140 | 22922 | 77937 | 5570 | 30937 | 12118 | 16795 | 31616 | 53700 | 12792 | 10148 | 13481 | 8876 | 3590 | 26122 | 17823 | 389374 | 71968 |
| 9 | 基准内核 | 60 | 97704 | 6896 | 7334 | 8010 | 62871 | 9054 | 13074 | 12200 | 4464 | 499750 | 20527 | 20386 | 2543625 | 106398 | 4934 | 45040 | 5713 | 7004504 | 177281 | 10637496 | 260250 | 12500 | 64086 | 24094 | 2879748 | 9319 | 4656 | 4930 | 6507 | 47794 | 5187 | 4547 | 4922 | 48328 | 24484 | 107046 | 5449 | 31265 | 12350 | 16952 | 38309 | 61063 | 12456 | 10062 | 12672 | 7756 | 3510 | 31752 | 17764 | 383124 | 64719 |
| 10 | MiniOS | 63 | 5503 | 5096 | 6220 | 6624 | 76188 | 5608 | 5740 | 5532 | 2489 | 215584 | 10426 | 10708 | 368500 | 13707 | 2316 | 30250 | 3337 | 4572000 | 63578 | 2649000 | 85562 | 4132 | 10637 | 82219 | 557248 | 5907 | 1906 | 4206 | 4590 | 4473 | 906 | 1031 | 1968 | 11515 | 14125 | 3625 | 4402 | 18234 | 9089 | 6330 | 8927 | 11912 | 6986 | 9154 | 9694 | 4978 | 4234 | 4539 | 16778 | 628376 | 9812 |


### 同步扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 51 | 4980 | 9026 | 5086 | 5576 | 14050 | 11450 | 11986 | 11776 | 1778 | 45851 | 7944 | 7900 | 136812 | 4831 | 1866 | 11730 | 1964 | 1199000 | 26734 | 1006496 | 74750 | 3671 | 8996 | 40437 | 182000 | 3605 | 1890 | 3693 | 4062 | 3918 | 859 | 1015 | 1859 | 10109 | 12531 | 3281 | 3812 | 16437 | 7780 | 5694 | 8066 | 10706 | 6310 | 8228 | 7886 | 3735 | 3224 | 3446 | 15152 | 364750 |

### 同步扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 52 | 30928 | 5706 | 7069 | 7370 | 19458 | 8335 | 8460 | 8438 | 4500 | 67322 | 11364 | 11343 | 507313 | 35088 | 4401 | 13374 | 3347 | 2894496 | 38875 | 3464496 | 219250 | 11570 | 13244 | 17812 | 552000 | 3531 | 4640 | 4166 | 5642 | 27210 | 1968 | 2562 | 4656 | 39906 | 20296 | 24250 | 4992 | 26515 | 11244 | 15868 | 29400 | 51962 | 12714 | 9732 | 12432 | 8057 | 3384 | 25814 | 16832 | 173624 |
| 2 | MiniOS | 52 | 5083 | 4534 | 5180 | 5826 | 8957 | 4734 | 4692 | 4726 | 1823 | 45586 | 8360 | 7938 | 134938 | 5004 | 1912 | 11935 | 2015 | 1209504 | 27484 | 1011000 | 77312 | 3796 | 9134 | 41937 | 183748 | 3704 | 1906 | 3778 | 4020 | 4017 | 875 | 1015 | 1890 | 10515 | 13109 | 3281 | 3859 | 16859 | 7854 | 5784 | 8190 | 10994 | 6570 | 8718 | 8014 | 3835 | 3252 | 3396 | 14871 | 365124 |
| 3 | MiniOS | 50 | 4903 | 4420 | 5004 | 5582 | 8716 | 4595 | 4599 | 4604 | 1777 | 45315 | 8140 | 7831 | 134813 | 4834 | 1848 | 11674 | 1978 | 1205000 | 27859 | 1000504 | 72813 | 3625 | 9030 | 40937 | 183000 | 3588 | 1843 | 3646 | 3990 | 3980 | 875 | 1078 | 1968 | 10703 | 12875 | 3312 | 3878 | 17250 | 7928 | 5920 | 8272 | 11000 | 6286 | 8070 | 7845 | 3704 | 3192 | 3328 | 14464 | 363376 |
| 4 | 基准内核 | 50 | 29372 | 5586 | 6831 | 7190 | 18711 | 8310 | 8263 | 8196 | 4250 | 65878 | 10964 | 10910 | 514062 | 32717 | 4162 | 12984 | 3314 | 2889504 | 40953 | 3553000 | 208500 | 11320 | 12914 | 16844 | 578748 | 3447 | 4500 | 4040 | 5553 | 26722 | 1922 | 2562 | 4625 | 39468 | 20218 | 23156 | 4988 | 24375 | 11048 | 15041 | 28148 | 49105 | 11680 | 9490 | 12013 | 7220 | 3312 | 23545 | 16763 | 166876 |
| 5 | 基准内核 | 53 | 31440 | 5730 | 7096 | 7392 | 19666 | 8293 | 8468 | 8592 | 4504 | 67886 | 11308 | 11336 | 515563 | 34717 | 4498 | 13684 | 3350 | 3088000 | 42453 | 3429496 | 230000 | 12148 | 13801 | 18531 | 601500 | 3522 | 5156 | 4300 | 5564 | 27172 | 2000 | 2578 | 4609 | 40437 | 20109 | 23672 | 5015 | 25687 | 11312 | 16304 | 29551 | 52212 | 11892 | 9666 | 12332 | 7924 | 3420 | 24816 | 16944 | 179126 |
| 6 | MiniOS | 52 | 4930 | 4462 | 5074 | 5579 | 8692 | 4558 | 4578 | 4586 | 1756 | 45480 | 8184 | 7766 | 135313 | 4811 | 1845 | 11858 | 1981 | 1230000 | 27343 | 1009504 | 74750 | 3664 | 9126 | 40750 | 185752 | 3556 | 1828 | 3640 | 3970 | 3880 | 859 | 968 | 1843 | 10234 | 12859 | 3234 | 3796 | 16515 | 7683 | 5735 | 8013 | 10678 | 6331 | 8054 | 7832 | 3677 | 3144 | 3302 | 14427 | 363126 |
| 7 | MiniOS | 50 | 4907 | 4428 | 5104 | 5660 | 8665 | 4634 | 4622 | 4600 | 1797 | 45290 | 8146 | 7760 | 131750 | 4840 | 1854 | 11766 | 1986 | 1193504 | 27015 | 1000000 | 74687 | 3687 | 8990 | 40906 | 184500 | 3585 | 2031 | 3750 | 4016 | 4011 | 890 | 1000 | 2625 | 10515 | 12984 | 3343 | 3898 | 16484 | 7779 | 5661 | 8078 | 10700 | 6292 | 8154 | 7765 | 3730 | 3160 | 3264 | 14378 | 363376 |
| 8 | 基准内核 | 53 | 30392 | 5690 | 7073 | 7379 | 19627 | 8276 | 8432 | 8300 | 4459 | 70886 | 11512 | 11514 | 538125 | 34068 | 4617 | 13780 | 3351 | 3080000 | 37093 | 3601000 | 221937 | 11562 | 13528 | 17094 | 576000 | 3520 | 4609 | 4142 | 5577 | 26748 | 1968 | 2547 | 4578 | 40843 | 20265 | 24125 | 5074 | 26640 | 11092 | 15862 | 29407 | 51344 | 12020 | 9967 | 12666 | 7932 | 3470 | 24502 | 16902 | 174126 |
| 9 | 基准内核 | 53 | 31539 | 5815 | 7184 | 7404 | 20036 | 8396 | 8548 | 8460 | 4487 | 67002 | 11548 | 11482 | 530188 | 35682 | 4393 | 13346 | 3395 | 2953504 | 39531 | 3623000 | 219500 | 11976 | 13354 | 17281 | 576000 | 3585 | 5015 | 4216 | 5708 | 26944 | 2031 | 2593 | 4781 | 44297 | 20875 | 24109 | 5250 | 26421 | 11600 | 15976 | 29395 | 52329 | 12027 | 9776 | 12464 | 8381 | 3462 | 24362 | 17465 | 156750 |
| 10 | MiniOS | 53 | 4972 | 4553 | 5206 | 5799 | 9106 | 4780 | 4720 | 4734 | 1847 | 45810 | 8484 | 8020 | 135000 | 5011 | 1921 | 12071 | 2042 | 1228000 | 27672 | 1026000 | 76625 | 3804 | 9349 | 43031 | 183500 | 3864 | 1953 | 3886 | 4138 | 4147 | 906 | 1015 | 1968 | 10953 | 13453 | 3406 | 4062 | 17297 | 8169 | 5963 | 8461 | 11485 | 6512 | 8741 | 8440 | 4942 | 3336 | 3406 | 14940 | 366250 |

### 同步扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 61 | 48144 | 5818 | 7162 | 7490 | 36915 | 8602 | 8940 | 8853 | 3394 | 1114658 | 68036 | 38868 | 3595062 | 223539 | 6209 | 135387 | 6250 | 26328000 | 505156 | 18365496 | 1098375 | 39742 | 88141 | 53437 | 2729752 | 6816 | 4750 | 4671 | 5900 | 39705 | 1984 | 2625 | 4796 | 43750 | 23406 | 74906 | 5312 | 29156 | 11812 | 16637 | 30841 | 53346 | 12062 | 9967 | 12971 | 7620 | 3610 | 28731 | 17493 | 263000 |
| 2 | MiniOS | 62 | 5502 | 5034 | 5986 | 6515 | 20962 | 5338 | 5310 | 5261 | 3039 | 119783 | 9382 | 8802 | 306375 | 8563 | 2256 | 30726 | 2323 | 2744000 | 40484 | 1994000 | 87875 | 4187 | 11118 | 55156 | 384000 | 5157 | 1937 | 4242 | 4582 | 4531 | 906 | 1046 | 1937 | 11515 | 14047 | 3625 | 4289 | 17875 | 8812 | 6396 | 8817 | 12278 | 7046 | 9458 | 9025 | 4374 | 3706 | 3858 | 16727 | 516750 |
| 3 | MiniOS | 67 | 5543 | 5058 | 6058 | 6350 | 20123 | 5114 | 5142 | 5052 | 2660 | 111569 | 9120 | 8620 | 243813 | 7563 | 2131 | 35179 | 2094 | 2661000 | 40328 | 2102504 | 83438 | 4140 | 11168 | 49219 | 378248 | 4605 | 1922 | 4163 | 4552 | 4478 | 937 | 1031 | 1906 | 11593 | 14203 | 3593 | 4296 | 17656 | 8894 | 6251 | 8583 | 11604 | 6980 | 9050 | 8848 | 4246 | 3690 | 3832 | 16832 | 495500 |
| 4 | 基准内核 | 60 | 50326 | 5898 | 7168 | 7497 | 43609 | 8743 | 8686 | 8699 | 2809 | 160720 | 11664 | 11542 | 634813 | 36113 | 1939 | 41945 | 1492 | 2912504 | 65922 | 2954496 | 218813 | 11859 | 30666 | 18344 | 747752 | 2950 | 4640 | 4250 | 5777 | 26240 | 1968 | 2671 | 4656 | 44687 | 21797 | 51437 | 5234 | 27515 | 11266 | 15908 | 29348 | 50938 | 12227 | 9717 | 12197 | 7382 | 3378 | 24584 | 16858 | 244376 |
| 5 | 基准内核 | 56 | 43281 | 5724 | 6866 | 7284 | 44828 | 8162 | 8400 | 8301 | 2069 | 143682 | 11184 | 11150 | 625688 | 36412 | 2168 | 40617 | 1452 | 2711000 | 68140 | 2872000 | 208500 | 11218 | 40792 | 18281 | 746500 | 2836 | 4609 | 4131 | 5540 | 26566 | 2031 | 2593 | 4593 | 42171 | 21718 | 53312 | 4898 | 26172 | 11024 | 15213 | 27842 | 49047 | 11775 | 9548 | 11964 | 7355 | 3304 | 23918 | 16559 | 194124 |
| 6 | MiniOS | 60 | 5266 | 4742 | 5709 | 6017 | 20962 | 4917 | 4900 | 4914 | 1772 | 105530 | 8858 | 8470 | 221438 | 5720 | 1538 | 34744 | 1387 | 2460504 | 36515 | 1917504 | 79125 | 4062 | 10372 | 49781 | 312000 | 3007 | 1875 | 4022 | 4280 | 4256 | 859 | 1015 | 1890 | 11093 | 13718 | 3421 | 4113 | 17093 | 8336 | 5995 | 8434 | 11278 | 6732 | 8782 | 8519 | 4126 | 3496 | 3642 | 15928 | 471750 |
| 7 | MiniOS | 62 | 5252 | 4760 | 5735 | 6064 | 20903 | 4922 | 4956 | 4952 | 1800 | 105848 | 8824 | 8452 | 226812 | 5787 | 1644 | 34942 | 1296 | 2411496 | 37140 | 1960000 | 79375 | 3953 | 10322 | 49656 | 319500 | 2997 | 1875 | 4000 | 4288 | 4272 | 859 | 1000 | 1843 | 11062 | 13609 | 3390 | 4097 | 17218 | 8290 | 6104 | 8373 | 11288 | 6782 | 8818 | 8802 | 4226 | 3463 | 3666 | 15889 | 473750 |
| 8 | 基准内核 | 58 | 43012 | 5621 | 6836 | 7291 | 51369 | 8114 | 8316 | 8182 | 2100 | 140422 | 11128 | 11084 | 612688 | 36005 | 1910 | 39870 | 1527 | 2707496 | 67140 | 2796000 | 207000 | 11789 | 41242 | 17812 | 736252 | 2945 | 4547 | 4336 | 5468 | 26226 | 1953 | 2531 | 4515 | 43765 | 21375 | 48625 | 5031 | 25703 | 10986 | 15142 | 31478 | 54380 | 11814 | 9546 | 12182 | 7368 | 3327 | 21902 | 16374 | 205374 |
| 9 | 基准内核 | 60 | 45386 | 5802 | 7086 | 7482 | 45033 | 8354 | 8632 | 8409 | 2205 | 144410 | 11765 | 11444 | 646250 | 35595 | 1939 | 40532 | 1661 | 3374504 | 69015 | 3126000 | 220813 | 12671 | 41201 | 19218 | 806000 | 3157 | 4672 | 4246 | 5746 | 27676 | 2125 | 2609 | 4703 | 45234 | 23015 | 51234 | 5136 | 26593 | 11414 | 15848 | 29832 | 52650 | 12311 | 9810 | 12498 | 7634 | 3420 | 24802 | 17038 | 233876 |
| 10 | MiniOS | 60 | 5229 | 4732 | 5668 | 6010 | 20762 | 5001 | 4962 | 4936 | 1797 | 105588 | 8957 | 8515 | 225063 | 7462 | 1799 | 19753 | 1373 | 2409496 | 36515 | 1934496 | 79875 | 3976 | 10298 | 49875 | 322252 | 3024 | 1859 | 3998 | 4312 | 4348 | 859 | 1000 | 1828 | 10984 | 14031 | 3484 | 4164 | 17250 | 8408 | 6084 | 8438 | 11331 | 6812 | 8884 | 8491 | 4098 | 3484 | 3630 | 15908 | 472000 |

### 同步扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 | 线程分离 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 61 | 73954 | 5816 | 7103 | 7416 | 45042 | 8522 | 8714 | 8614 | 3683 | 525530 | 11524 | 11548 | 848000 | 55163 | 3182 | 41416 | 3509 | 3936496 | 182375 | 3748504 | 226688 | 13461 | 41658 | 18500 | 1050748 | 5900 | 4656 | 4327 | 5948 | 26018 | 1984 | 2625 | 4718 | 45797 | 22062 | 51203 | 5136 | 26968 | 11582 | 16056 | 29871 | 52334 | 12310 | 9822 | 12736 | 7880 | 3418 | 25821 | 16929 | 280750 |
| 2 | MiniOS | 61 | 5340 | 4912 | 5912 | 6283 | 22725 | 5010 | 5058 | 5064 | 2157 | 206194 | 9119 | 8648 | 353000 | 12820 | 1660 | 34919 | 2703 | 4323000 | 63250 | 2695000 | 82000 | 4046 | 10770 | 79250 | 522000 | 5262 | 1953 | 4120 | 4661 | 4510 | 890 | 1015 | 1890 | 11843 | 13968 | 3531 | 4406 | 18890 | 8796 | 6204 | 8565 | 11479 | 7026 | 9382 | 10414 | 4302 | 3587 | 3732 | 16382 | 608500 |
| 3 | MiniOS | 59 | 5398 | 4843 | 5896 | 6330 | 21864 | 5041 | 5057 | 5070 | 2122 | 208824 | 9232 | 8748 | 358000 | 12291 | 1669 | 34762 | 2736 | 4175000 | 61922 | 2590000 | 80750 | 4054 | 10673 | 78500 | 551752 | 5125 | 1875 | 4111 | 4430 | 4411 | 890 | 1000 | 1875 | 11390 | 13953 | 3609 | 4296 | 17531 | 8659 | 6290 | 8661 | 11497 | 6940 | 8962 | 8804 | 4205 | 3592 | 3734 | 16463 | 606250 |
| 4 | 基准内核 | 57 | 71290 | 5672 | 6855 | 7270 | 46271 | 8094 | 8337 | 8244 | 3695 | 524494 | 11196 | 11120 | 855000 | 54574 | 2353 | 38599 | 3839 | 4648504 | 198547 | 5031496 | 225188 | 12585 | 44362 | 19312 | 1099000 | 6431 | 4687 | 4244 | 5694 | 24300 | 1984 | 2625 | 4609 | 46671 | 21140 | 52281 | 5105 | 26312 | 11231 | 16069 | 28672 | 51056 | 12162 | 10046 | 13097 | 7870 | 3432 | 27150 | 17948 | 430876 |
| 5 | 基准内核 | 60 | 569722 | 15924 | 16797 | 28006 | 245946 | 29537 | 31356 | 30582 | 5318 | 1329866 | 11379 | 11316 | 890250 | 61708 | 3208 | 41104 | 3785 | 4230000 | 189656 | 4276504 | 241563 | 13070 | 40396 | 19500 | 1197500 | 6448 | 4922 | 4216 | 5640 | 25997 | 1968 | 2562 | 4609 | 42921 | 20328 | 49890 | 5093 | 25625 | 11210 | 15946 | 29573 | 51220 | 12232 | 9784 | 12171 | 7521 | 3420 | 24260 | 16797 | 278750 |
| 6 | MiniOS | 60 | 5366 | 4788 | 5850 | 6122 | 19832 | 4943 | 4941 | 5242 | 2343 | 210395 | 8957 | 8496 | 342000 | 10509 | 2199 | 34935 | 3082 | 4511000 | 63656 | 2672504 | 79437 | 4015 | 10490 | 80031 | 505500 | 5504 | 1875 | 4020 | 4328 | 4263 | 875 | 1000 | 1890 | 11203 | 13609 | 3484 | 4136 | 17562 | 8414 | 6061 | 8484 | 11346 | 6839 | 9262 | 8603 | 4166 | 3576 | 3688 | 16200 | 608250 |
| 7 | MiniOS | 62 | 5368 | 4964 | 5898 | 6286 | 21882 | 5044 | 5074 | 5010 | 2316 | 212336 | 9254 | 8684 | 374562 | 10745 | 2214 | 34986 | 3052 | 4306000 | 64281 | 2661496 | 84125 | 4101 | 10804 | 78000 | 531752 | 5533 | 1937 | 4137 | 4482 | 4546 | 890 | 1078 | 1984 | 11609 | 14000 | 3547 | 4277 | 17640 | 8694 | 6390 | 8782 | 11756 | 6982 | 8994 | 8807 | 4230 | 3586 | 3730 | 16426 | 599250 |
| 8 | 基准内核 | 59 | 71676 | 5735 | 6994 | 7337 | 47678 | 8290 | 8606 | 8388 | 4118 | 1127128 | 35479 | 34638 | 5130687 | 203429 | 5557 | 136606 | 5624 | 24468000 | 339640 | 23055000 | 875937 | 36148 | 165210 | 43875 | 4160252 | 7355 | 16968 | 10850 | 16634 | 141036 | 4218 | 6218 | 14468 | 312015 | 64703 | 350609 | 15308 | 100687 | 32034 | 115267 | 194134 | 351608 | 37175 | 25820 | 49009 | 21702 | 9041 | 101854 | 43812 | 1933374 |
| 9 | 基准内核 | 240 | 470815 | 17316 | 17958 | 21328 | 218252 | 27924 | 27972 | 27394 | 5852 | 1526718 | 134528 | 36938 | 3766375 | 204378 | 5853 | 72440 | 6084 | 24338504 | 388546 | 23430000 | 886625 | 34320 | 214416 | 10125 | 3802500 | 6966 | 17984 | 11108 | 16056 | 103883 | 4312 | 8593 | 16281 | 191875 | 68953 | 335671 | 14996 | 89953 | 33052 | 122604 | 226396 | 715699 | 37306 | 26794 | 96255 | 18466 | 8612 | 202956 | 46570 | 4463874 |
| 10 | MiniOS | 61 | 9938 | 26168 | 59542 | 47320 | 253368 | 22379 | 31696 | 6384 | 2752 | 810525 | 26209 | 24820 | 1696625 | 22987 | 4230 | 67906 | 3798 | 10404000 | 145797 | 6068504 | 224625 | 10765 | 93028 | 187468 | 1440252 | 6518 | 4312 | 11042 | 46338 | 41789 | 906 | 1047 | 1953 | 11984 | 192187 | 9937 | 4378 | 55328 | 40720 | 30646 | 25480 | 59334 | 34890 | 20168 | 29847 | 15406 | 10636 | 5616 | 52272 | 2573876 |


### 线程扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 53 | 5254 | 13384 | 7651 | 8625 | 63896 | 29110 | 28358 | 22348 | 7114 | 182880 | 30760 | 28279 | 474313 | 16450 | 5989 | 50646 | 7063 | 3479000 | 106796 | 3773000 | 200125 | 3726 | 20536 | 43312 | 222500 | 10511 | 4265 | 9240 | 9882 | 18868 | 890 | 1031 | 1922 | 10796 | 12906 | 10328 | 10605 | 18484 | 13926 | 19507 | 20130 | 24036 | 14020 | 25982 | 21392 | 20191 | 9283 | 9279 | 23956 |

### 线程扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 52 | 336848 | 20103 | 20167 | 19897 | 82923 | 37682 | 56708 | 29171 | 20218 | 783671 | 34118 | 33686 | 5387562 | 330039 | 19991 | 55222 | 16986 | 42608000 | 329515 | 43985000 | 796250 | 42890 | 63326 | 61531 | 2673500 | 11269 | 4718 | 10724 | 14426 | 137026 | 4312 | 8672 | 10031 | 323890 | 74812 | 118031 | 18242 | 92609 | 40698 | 98109 | 206268 | 374637 | 42748 | 46730 | 38450 | 25138 | 8899 | 144197 | 63050 |
| 2 | MiniOS | 52 | 8223 | 6976 | 13521 | 24554 | 53440 | 9176 | 4717 | 12517 | 5124 | 173816 | 32402 | 14970 | 128312 | 15596 | 5758 | 26524 | 12491 | 4253000 | 68578 | 3795504 | 465687 | 8226 | 23390 | 131500 | 629000 | 14354 | 3312 | 21153 | 8419 | 10469 | 859 | 984 | 1828 | 10328 | 12671 | 3265 | 3847 | 16953 | 25360 | 14404 | 16256 | 38183 | 15118 | 41076 | 24886 | 15348 | 4268 | 13077 | 40976 |
| 3 | MiniOS | 148 | 5320 | 4557 | 5165 | 6820 | 18866 | 10602 | 15402 | 18348 | 10452 | 134834 | 31530 | 12018 | 469687 | 20337 | 5788 | 47208 | 9694 | 3624496 | 76265 | 3199000 | 196437 | 8640 | 34056 | 125937 | 604248 | 13688 | 4218 | 4572 | 6742 | 4147 | 875 | 984 | 1859 | 10453 | 13015 | 3390 | 3918 | 22672 | 28681 | 30387 | 44684 | 34944 | 14156 | 30128 | 20244 | 10538 | 6313 | 12152 | 41718 |
| 4 | 基准内核 | 150 | 184782 | 23200 | 19696 | 35924 | 101022 | 28912 | 29184 | 36777 | 19100 | 733092 | 39700 | 39402 | 3359687 | 419601 | 20150 | 70956 | 13738 | 34512000 | 298297 | 18461504 | 783313 | 53562 | 81932 | 67250 | 3593500 | 10372 | 14750 | 11637 | 19618 | 125862 | 4562 | 12218 | 13468 | 200968 | 84750 | 73828 | 16234 | 26312 | 31362 | 60883 | 224806 | 401188 | 37030 | 25874 | 41010 | 18404 | 3976 | 73817 | 33024 |
| 5 | 基准内核 | 53 | 83667 | 8186 | 18569 | 19446 | 31510 | 20396 | 13990 | 19846 | 10277 | 253099 | 27150 | 22910 | 2201000 | 104185 | 8954 | 24402 | 5416 | 5601000 | 68718 | 6203504 | 678125 | 25195 | 28506 | 19281 | 2304748 | 7463 | 10203 | 6671 | 10909 | 69318 | 2015 | 2656 | 5890 | 99484 | 22828 | 54671 | 10515 | 26250 | 21530 | 27205 | 60554 | 117332 | 20464 | 16543 | 21736 | 11205 | 6010 | 49449 | 28336 |
| 6 | MiniOS | 54 | 5837 | 9279 | 26692 | 7315 | 16134 | 7787 | 7868 | 6958 | 3418 | 58654 | 10824 | 11366 | 324750 | 9936 | 3532 | 22826 | 5770 | 3312496 | 28140 | 2672000 | 81813 | 3898 | 14777 | 50718 | 512500 | 7513 | 1890 | 3925 | 4066 | 7055 | 906 | 1031 | 1922 | 10843 | 13468 | 3453 | 3929 | 50390 | 10746 | 10238 | 13147 | 12242 | 6868 | 14119 | 13419 | 4037 | 3351 | 3469 | 21930 |
| 7 | MiniOS | 54 | 5214 | 6462 | 7552 | 5727 | 9322 | 4996 | 4786 | 5052 | 2741 | 59882 | 8709 | 8521 | 403313 | 10304 | 3365 | 12002 | 4458 | 2653496 | 29140 | 2357496 | 76313 | 3757 | 16382 | 43844 | 495752 | 5638 | 1890 | 4401 | 4027 | 4219 | 890 | 1000 | 1890 | 10593 | 12906 | 3375 | 4296 | 16968 | 7902 | 5945 | 10318 | 13792 | 6718 | 8358 | 8268 | 3938 | 3295 | 4637 | 15468 |
| 8 | 基准内核 | 152 | 80197 | 9860 | 13340 | 16715 | 38666 | 18060 | 19408 | 16190 | 8433 | 212574 | 17376 | 25751 | 1476563 | 82344 | 9646 | 22871 | 4757 | 6236504 | 71828 | 8716000 | 240938 | 36789 | 24619 | 18031 | 805000 | 7205 | 13750 | 7860 | 7660 | 58050 | 2000 | 2625 | 6140 | 72484 | 54281 | 32984 | 5929 | 47484 | 16662 | 29215 | 66640 | 121221 | 18733 | 16138 | 25018 | 16148 | 8196 | 52404 | 25554 |
| 9 | 基准内核 | 52 | 69903 | 14536 | 12618 | 14544 | 47544 | 18260 | 16450 | 18640 | 8807 | 160463 | 25726 | 20532 | 1692000 | 54343 | 6296 | 14403 | 3541 | 4217000 | 40203 | 4937504 | 233250 | 12734 | 14076 | 19031 | 604248 | 3756 | 4812 | 4678 | 6510 | 26786 | 1984 | 2547 | 5031 | 47250 | 19609 | 24531 | 5050 | 26140 | 11370 | 15762 | 30538 | 52298 | 11702 | 9656 | 11872 | 7652 | 3278 | 24766 | 16605 |
| 10 | MiniOS | 51 | 5024 | 4472 | 5052 | 5645 | 8890 | 4645 | 4659 | 4668 | 1799 | 45738 | 8336 | 7890 | 141813 | 5113 | 1876 | 11386 | 2578 | 1189000 | 26922 | 991504 | 74750 | 3781 | 9189 | 106125 | 176000 | 3711 | 1859 | 3708 | 4088 | 3903 | 875 | 1047 | 1875 | 10218 | 12500 | 3265 | 3851 | 16812 | 7818 | 5740 | 13904 | 11136 | 6471 | 8339 | 14964 | 3885 | 3211 | 3278 | 14322 |

### 线程扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 58 | 50441 | 5849 | 7097 | 7506 | 43706 | 8417 | 8929 | 8594 | 2906 | 178086 | 11588 | 11483 | 657625 | 37203 | 1924 | 40330 | 1477 | 2789504 | 70890 | 2957000 | 216437 | 12445 | 41614 | 19343 | 799000 | 4216 | 4765 | 4372 | 5756 | 26410 | 2062 | 2609 | 4687 | 42453 | 21031 | 50093 | 6496 | 30468 | 11458 | 16340 | 30529 | 56935 | 12458 | 9851 | 21941 | 7669 | 3515 | 25692 | 17164 |
| 2 | MiniOS | 61 | 5500 | 4874 | 5904 | 6380 | 21772 | 5032 | 5056 | 5160 | 2068 | 111588 | 9210 | 8596 | 234438 | 7458 | 2164 | 34746 | 2470 | 2672496 | 38765 | 1957504 | 84437 | 4164 | 10379 | 50468 | 359752 | 5366 | 1922 | 4599 | 4935 | 5140 | 906 | 1047 | 1937 | 11468 | 13906 | 3734 | 4328 | 17765 | 8729 | 6483 | 8931 | 11910 | 7100 | 9066 | 8544 | 4420 | 3660 | 3794 | 16446 |
| 3 | MiniOS | 59 | 5432 | 4866 | 5813 | 6326 | 22148 | 5048 | 4986 | 5008 | 1934 | 111003 | 9198 | 8734 | 244187 | 7545 | 2066 | 31979 | 1936 | 5800496 | 36468 | 1900504 | 80625 | 4015 | 10315 | 49937 | 329748 | 3295 | 1843 | 4100 | 4424 | 4484 | 922 | 1093 | 1953 | 29531 | 14031 | 3562 | 10543 | 17828 | 8451 | 6140 | 8562 | 21986 | 6862 | 8943 | 8566 | 4336 | 3616 | 3896 | 16368 |
| 4 | 基准内核 | 58 | 43690 | 5816 | 6978 | 7338 | 45508 | 8184 | 8308 | 8292 | 2054 | 143856 | 11144 | 11216 | 637250 | 36567 | 1900 | 41001 | 1532 | 3087496 | 68515 | 2739504 | 217625 | 12382 | 36949 | 18500 | 796748 | 2893 | 4671 | 4422 | 5586 | 26976 | 1937 | 2625 | 4687 | 42953 | 20218 | 50875 | 4957 | 26328 | 11186 | 15388 | 28528 | 50146 | 11906 | 9610 | 12300 | 7248 | 3356 | 24427 | 16678 |
| 5 | 基准内核 | 59 | 43574 | 5804 | 6984 | 7444 | 44755 | 8360 | 8547 | 8548 | 2152 | 146342 | 11425 | 11448 | 675125 | 37583 | 1922 | 41960 | 1527 | 3589000 | 92109 | 3549000 | 252563 | 13218 | 41494 | 19219 | 793748 | 2940 | 4593 | 4212 | 5790 | 25534 | 2015 | 2562 | 4625 | 43468 | 22031 | 50453 | 5097 | 26640 | 11376 | 15848 | 29704 | 50920 | 12730 | 9704 | 12486 | 7374 | 3400 | 24592 | 16933 |
| 6 | MiniOS | 60 | 5467 | 4862 | 5860 | 6273 | 22488 | 5036 | 5015 | 5027 | 1805 | 106731 | 9108 | 8611 | 224625 | 5645 | 1662 | 34975 | 1959 | 2455000 | 37515 | 1959504 | 81000 | 4031 | 10304 | 51312 | 316000 | 3006 | 1875 | 4144 | 4448 | 4468 | 875 | 1015 | 1890 | 11484 | 13859 | 3703 | 4187 | 17515 | 8649 | 6184 | 8578 | 11510 | 6982 | 9048 | 8669 | 4291 | 3696 | 3868 | 16348 |
| 7 | MiniOS | 64 | 5569 | 5024 | 14860 | 6238 | 22376 | 5035 | 4960 | 4958 | 1792 | 106434 | 9053 | 8590 | 222375 | 5761 | 1664 | 34741 | 1913 | 2452000 | 36562 | 1937000 | 87063 | 4210 | 10681 | 50656 | 348252 | 3042 | 1921 | 4266 | 4518 | 4402 | 890 | 1015 | 1875 | 11281 | 13656 | 3453 | 4187 | 17640 | 8571 | 6164 | 8605 | 11466 | 6877 | 9016 | 8672 | 4296 | 3580 | 3755 | 16328 |
| 8 | 基准内核 | 60 | 44496 | 5878 | 7034 | 7473 | 44486 | 8886 | 8916 | 8837 | 2159 | 143280 | 11518 | 11438 | 640875 | 35874 | 1846 | 40110 | 1456 | 2876496 | 88843 | 3290496 | 219125 | 12117 | 40432 | 18250 | 770000 | 2973 | 4797 | 4254 | 5866 | 25622 | 2031 | 2547 | 4640 | 45109 | 21718 | 51640 | 5207 | 26406 | 11481 | 15884 | 29930 | 52604 | 12165 | 9830 | 12462 | 7416 | 3426 | 24530 | 16992 |
| 9 | 基准内核 | 59 | 45589 | 5916 | 7082 | 7435 | 45266 | 8417 | 8720 | 9034 | 2681 | 150142 | 11620 | 11483 | 656375 | 37060 | 1927 | 40407 | 1470 | 2777504 | 71875 | 2937000 | 214438 | 11570 | 17924 | 18250 | 757000 | 2979 | 4547 | 4309 | 5647 | 26410 | 1953 | 2547 | 4578 | 43500 | 21031 | 49812 | 5070 | 27125 | 11108 | 15892 | 29778 | 51600 | 11934 | 9680 | 12386 | 7342 | 3404 | 24328 | 17415 |
| 10 | MiniOS | 60 | 5471 | 4796 | 5642 | 6022 | 21292 | 4918 | 4928 | 4932 | 2061 | 108711 | 9329 | 8776 | 241562 | 7782 | 2166 | 31654 | 2578 | 2881504 | 51000 | 2296504 | 81375 | 4085 | 10774 | 49812 | 325748 | 5235 | 1953 | 4203 | 4576 | 4419 | 875 | 1047 | 1922 | 11359 | 13859 | 4015 | 4238 | 17672 | 8780 | 12377 | 13190 | 18175 | 11227 | 11774 | 16911 | 6339 | 3659 | 6686 | 54972 |

### 线程扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 246 | 552286 | 17506 | 18274 | 20983 | 242368 | 26708 | 29704 | 30482 | 5250 | 1156566 | 11951 | 11874 | 1335625 | 73774 | 2970 | 20324 | 4536 | 5241000 | 227937 | 5404496 | 226688 | 12203 | 7918 | 18531 | 963000 | 6211 | 5187 | 4636 | 6111 | 27276 | 2343 | 2781 | 4718 | 46328 | 24578 | 39593 | 4996 | 26984 | 11396 | 16164 | 29174 | 51314 | 11956 | 9664 | 12390 | 7304 | 3375 | 24320 | 16776 |
| 2 | MiniOS | 63 | 5577 | 4968 | 6098 | 6580 | 22078 | 5209 | 10448 | 6641 | 2023 | 225162 | 24338 | 31249 | 1174312 | 22116 | 3366 | 128564 | 3316 | 4862504 | 70281 | 3048504 | 94750 | 4367 | 10510 | 79844 | 619000 | 5926 | 1921 | 4110 | 4470 | 4424 | 906 | 1031 | 1890 | 11875 | 14078 | 3609 | 4328 | 17734 | 8736 | 6194 | 8788 | 11718 | 7059 | 9143 | 8922 | 4424 | 3636 | 3748 | 16751 |
| 3 | MiniOS | 63 | 5485 | 4812 | 5788 | 6188 | 21115 | 5024 | 5048 | 5038 | 2287 | 197810 | 9413 | 8644 | 319688 | 11294 | 2199 | 33090 | 2875 | 4778000 | 64718 | 2636496 | 89750 | 4343 | 10446 | 74375 | 451748 | 5401 | 1875 | 4063 | 4352 | 4306 | 890 | 1000 | 1875 | 11390 | 13922 | 3562 | 4171 | 17640 | 8514 | 6156 | 8590 | 11664 | 6939 | 8998 | 8669 | 4484 | 3570 | 3721 | 16284 |
| 4 | 基准内核 | 61 | 77563 | 6118 | 7339 | 7948 | 52208 | 9062 | 9260 | 9078 | 3769 | 529395 | 12002 | 11926 | 799125 | 58693 | 3372 | 35190 | 4030 | 5068000 | 146421 | 3962496 | 228563 | 12695 | 38082 | 21062 | 1017748 | 5969 | 4765 | 4523 | 5822 | 25834 | 2031 | 2656 | 4843 | 48296 | 24515 | 45062 | 5285 | 27937 | 11517 | 16463 | 30981 | 53316 | 12282 | 9918 | 12820 | 7646 | 3478 | 26056 | 17270 |
| 5 | 基准内核 | 64 | 69170 | 5918 | 7253 | 7602 | 49234 | 8770 | 8877 | 8714 | 3800 | 489561 | 11712 | 11690 | 795063 | 56412 | 3002 | 40568 | 3802 | 4329504 | 182781 | 3953496 | 220313 | 12351 | 37524 | 18812 | 1006252 | 5912 | 4828 | 4742 | 5850 | 26078 | 2031 | 2593 | 4718 | 44562 | 22359 | 52000 | 5226 | 26531 | 11392 | 15908 | 29895 | 52056 | 12233 | 9792 | 12712 | 7432 | 3458 | 24724 | 17164 |
| 6 | MiniOS | 61 | 5334 | 4894 | 5739 | 6092 | 21368 | 4986 | 4952 | 4932 | 2292 | 194562 | 8893 | 8396 | 321000 | 11375 | 2140 | 34322 | 3031 | 3988504 | 59218 | 2477000 | 81625 | 4101 | 10255 | 78750 | 466752 | 5500 | 1875 | 4107 | 4333 | 4320 | 890 | 1000 | 1875 | 11297 | 13953 | 3437 | 4144 | 17562 | 8547 | 6178 | 8558 | 11478 | 6838 | 8939 | 8630 | 4266 | 3574 | 3658 | 16296 |
| 7 | MiniOS | 62 | 5438 | 4876 | 5730 | 6187 | 20226 | 5120 | 5155 | 5103 | 2290 | 194182 | 9428 | 8844 | 324125 | 10460 | 2047 | 30041 | 3017 | 3939504 | 57562 | 2537000 | 81250 | 4078 | 10434 | 75062 | 484500 | 5613 | 1890 | 4060 | 4496 | 4378 | 875 | 1015 | 1859 | 11453 | 13797 | 3515 | 4199 | 17562 | 8668 | 6180 | 8683 | 11638 | 6906 | 9106 | 8690 | 4333 | 3680 | 3756 | 17158 |
| 8 | 基准内核 | 63 | 66530 | 5980 | 7195 | 7683 | 42887 | 8404 | 8661 | 8584 | 3816 | 496950 | 12062 | 12121 | 802500 | 58220 | 2963 | 40900 | 3904 | 5516000 | 178593 | 3806000 | 222125 | 11570 | 40006 | 18812 | 996748 | 5893 | 4656 | 4238 | 5698 | 25518 | 2047 | 2687 | 4859 | 70609 | 124062 | 52343 | 5425 | 26797 | 11456 | 15930 | 29874 | 51732 | 12150 | 9792 | 12547 | 7487 | 3466 | 25043 | 17223 |
| 9 | 基准内核 | 62 | 65416 | 6080 | 7338 | 7689 | 50308 | 8938 | 8942 | 8762 | 3892 | 510350 | 12059 | 12084 | 832438 | 56681 | 3045 | 39955 | 3701 | 3989496 | 201125 | 3748000 | 229375 | 12250 | 38970 | 19437 | 994248 | 5938 | 4921 | 4480 | 6016 | 25270 | 2140 | 2671 | 4875 | 46093 | 23984 | 51109 | 5324 | 28109 | 12034 | 16511 | 31689 | 53390 | 12592 | 10059 | 13004 | 7536 | 3556 | 24858 | 17696 |
| 10 | MiniOS | 61 | 5461 | 4880 | 5748 | 6135 | 19596 | 4984 | 4978 | 4968 | 2222 | 191557 | 8938 | 8592 | 316562 | 9485 | 2240 | 35661 | 2923 | 3999000 | 58468 | 2441504 | 80625 | 4031 | 10238 | 72718 | 479500 | 5562 | 1953 | 4049 | 4356 | 4366 | 875 | 1015 | 1875 | 11078 | 13703 | 3515 | 4187 | 17343 | 8535 | 6108 | 8543 | 11411 | 6840 | 8986 | 8579 | 4294 | 3594 | 3736 | 16427 |


### 整数扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 52 | 5019 | 8840 | 5262 | 5766 | 13532 | 10224 | 10550 | 10566 | 1819 | 46308 | 9288 | 7993 | 136250 | 5136 | 1917 | 11701 | 2629 | 1232496 | 27328 | 1031000 | 76500 | 3742 | 9129 | 41906 | 195000 | 3817 | 1890 | 3810 | 4163 | 4087 | 890 | 1031 | 1922 | 10578 | 14562 | 3312 | 4023 | 17140 | 8224 | 5746 | 8200 | 11068 | 6455 | 8432 | 7957 | 3910 | 3288 | 3360 | 14916 |

### 整数扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 52 | 31350 | 5716 | 7100 | 7343 | 19704 | 8309 | 8520 | 8404 | 4438 | 67621 | 11178 | 11294 | 513500 | 34246 | 4392 | 13279 | 3360 | 3064496 | 38875 | 3819000 | 223313 | 11679 | 13288 | 17937 | 581748 | 3531 | 5062 | 4162 | 5659 | 26906 | 1937 | 2562 | 4625 | 42390 | 21718 | 27078 | 5257 | 27093 | 11352 | 15866 | 30008 | 50712 | 11978 | 9720 | 12658 | 7356 | 3428 | 24496 | 17360 |
| 2 | MiniOS | 52 | 5170 | 4718 | 5132 | 5594 | 8951 | 4592 | 4660 | 4622 | 1788 | 45587 | 8190 | 8084 | 147187 | 5052 | 1877 | 11214 | 2575 | 1219504 | 27156 | 1018000 | 74187 | 3671 | 8916 | 41593 | 187500 | 3693 | 1875 | 3748 | 3950 | 3833 | 828 | 953 | 1781 | 10031 | 12312 | 3547 | 3785 | 16500 | 7777 | 5702 | 8130 | 10819 | 6279 | 8236 | 7895 | 3836 | 3188 | 3310 | 14448 |
| 3 | MiniOS | 52 | 5039 | 4376 | 5126 | 5546 | 9051 | 4656 | 4642 | 4620 | 1774 | 45947 | 8270 | 7728 | 136688 | 4992 | 1846 | 11114 | 2578 | 1214496 | 27203 | 1001000 | 74188 | 3640 | 8864 | 42031 | 186248 | 3700 | 1843 | 3664 | 3860 | 3852 | 875 | 984 | 1828 | 10047 | 12468 | 3203 | 3769 | 16625 | 7733 | 5638 | 8070 | 10806 | 6238 | 8128 | 7828 | 3840 | 3154 | 3312 | 14565 |
| 4 | 基准内核 | 53 | 31480 | 5826 | 7106 | 7421 | 19751 | 8512 | 8664 | 8564 | 4483 | 68810 | 11456 | 11279 | 528062 | 34530 | 4452 | 13962 | 3353 | 3008000 | 38437 | 3626000 | 220750 | 11250 | 14002 | 18000 | 555500 | 3573 | 4625 | 4248 | 5631 | 26824 | 1953 | 2578 | 4656 | 42734 | 21484 | 23828 | 5164 | 25406 | 11344 | 15970 | 29832 | 52291 | 12088 | 9737 | 12446 | 7311 | 3410 | 24768 | 17216 |
| 5 | 基准内核 | 51 | 30789 | 5664 | 7314 | 7508 | 19940 | 8596 | 8792 | 8797 | 4497 | 71921 | 11470 | 11474 | 550812 | 35654 | 5117 | 31008 | 8559 | 39734504 | 523296 | 41741496 | 1117812 | 34070 | 74406 | 65719 | 9343000 | 14024 | 11468 | 11124 | 23414 | 136705 | 4359 | 9031 | 16578 | 536234 | 72312 | 126703 | 15234 | 101750 | 41132 | 111643 | 289523 | 587604 | 49024 | 30802 | 47001 | 23363 | 8686 | 219938 | 18734 |
| 6 | MiniOS | 53 | 5134 | 4542 | 5237 | 5676 | 9058 | 4719 | 4721 | 4753 | 1821 | 45732 | 8140 | 7746 | 133000 | 4957 | 1903 | 9411 | 2609 | 1244000 | 27875 | 992000 | 75062 | 3703 | 9434 | 44812 | 212252 | 3733 | 1797 | 3708 | 3966 | 3992 | 875 | 984 | 1843 | 10781 | 12828 | 3468 | 3925 | 16781 | 7814 | 5782 | 8152 | 10954 | 6351 | 8196 | 7881 | 3890 | 3287 | 3395 | 14928 |
| 7 | MiniOS | 52 | 5278 | 4646 | 5458 | 5906 | 9402 | 4920 | 4846 | 4930 | 1896 | 47112 | 8655 | 8109 | 137563 | 5204 | 1915 | 11438 | 2666 | 1244000 | 27843 | 1033000 | 76875 | 3960 | 9324 | 41468 | 188252 | 3793 | 1859 | 3782 | 4044 | 4069 | 890 | 1062 | 1859 | 10531 | 12875 | 3281 | 3906 | 16781 | 7902 | 5940 | 8398 | 11316 | 6644 | 8639 | 8075 | 3949 | 3274 | 3408 | 15133 |
| 8 | 基准内核 | 52 | 29976 | 5692 | 6978 | 7274 | 19358 | 8364 | 8700 | 8496 | 4363 | 69034 | 11234 | 11288 | 532625 | 33212 | 4383 | 13108 | 3399 | 3033000 | 38968 | 3764504 | 210313 | 11664 | 13124 | 17343 | 559000 | 3504 | 4609 | 4160 | 5614 | 27348 | 1953 | 2656 | 4703 | 43968 | 19968 | 22578 | 5089 | 25656 | 11378 | 15523 | 29994 | 53546 | 12256 | 9734 | 12434 | 8112 | 3410 | 24609 | 17464 |
| 9 | 基准内核 | 52 | 30868 | 5740 | 7029 | 7523 | 19430 | 8817 | 8915 | 8366 | 4413 | 71488 | 10858 | 10938 | 554438 | 39529 | 4509 | 13584 | 3551 | 3884504 | 44140 | 4922000 | 379750 | 25812 | 36701 | 25531 | 2773748 | 3717 | 4656 | 4110 | 5630 | 25362 | 2000 | 2609 | 4656 | 46375 | 20984 | 24031 | 5066 | 25312 | 11368 | 14964 | 29260 | 121694 | 12130 | 9776 | 12706 | 7368 | 3382 | 23560 | 16970 |
| 10 | MiniOS | 52 | 5944 | 8580 | 8369 | 8765 | 13478 | 4846 | 6734 | 6149 | 3289 | 76051 | 17410 | 12884 | 376687 | 10107 | 1888 | 10672 | 2628 | 1221000 | 27093 | 1031496 | 75438 | 3796 | 9069 | 42250 | 188248 | 3713 | 1812 | 3667 | 3940 | 4020 | 859 | 1093 | 1828 | 10406 | 12781 | 3328 | 3851 | 16797 | 7828 | 6808 | 12626 | 21577 | 8531 | 11964 | 20796 | 3910 | 3756 | 3811 | 14790 |

### 整数扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 64 | 49744 | 5978 | 7252 | 7648 | 42375 | 9313 | 11874 | 10702 | 4101 | 189162 | 28297 | 32662 | 2683688 | 44240 | 1900 | 41412 | 1507 | 2923496 | 68281 | 3055504 | 218812 | 11898 | 41410 | 18750 | 777752 | 2941 | 4625 | 4186 | 5685 | 26780 | 2015 | 2625 | 4672 | 43422 | 22312 | 51093 | 5152 | 26547 | 11334 | 15782 | 29470 | 51852 | 11978 | 9762 | 12598 | 7372 | 3436 | 23639 | 18008 |
| 2 | MiniOS | 59 | 5508 | 4858 | 5802 | 6206 | 22468 | 5072 | 5051 | 5012 | 1857 | 106366 | 9004 | 8532 | 221813 | 5743 | 1591 | 34903 | 1959 | 2676504 | 36812 | 1959496 | 81000 | 4125 | 10906 | 50906 | 323748 | 2997 | 1921 | 4054 | 4423 | 4356 | 875 | 1015 | 1937 | 11218 | 13875 | 3515 | 4261 | 17359 | 8528 | 6144 | 8540 | 11532 | 6884 | 8960 | 8621 | 4322 | 3572 | 3681 | 16244 |
| 3 | MiniOS | 58 | 5328 | 4742 | 5708 | 6182 | 20394 | 4926 | 4946 | 4945 | 1798 | 106822 | 9010 | 8396 | 221375 | 5724 | 1599 | 34822 | 1928 | 2437000 | 36437 | 1950000 | 80375 | 3968 | 10162 | 50375 | 319500 | 3075 | 1859 | 4028 | 4319 | 4316 | 875 | 1015 | 1875 | 11093 | 13640 | 3437 | 4128 | 17875 | 8394 | 6058 | 8493 | 11370 | 6806 | 8902 | 8579 | 4252 | 3502 | 3684 | 15904 |
| 4 | 基准内核 | 60 | 45194 | 5840 | 7115 | 7448 | 45753 | 8614 | 8786 | 8665 | 2104 | 143974 | 11617 | 11742 | 655688 | 50891 | 4265 | 60438 | 9011 | 30127000 | 142343 | 5315504 | 273000 | 13632 | 61520 | 30781 | 1397500 | 7464 | 4812 | 4504 | 6658 | 46444 | 2015 | 3031 | 12406 | 213406 | 68797 | 156890 | 9597 | 39640 | 16380 | 18878 | 80362 | 61793 | 13416 | 10355 | 12914 | 7915 | 3501 | 26274 | 40300 |
| 5 | 基准内核 | 60 | 96448 | 16857 | 20000 | 9004 | 70504 | 9615 | 9640 | 8899 | 4493 | 184548 | 14772 | 12000 | 744687 | 50919 | 3103 | 40732 | 2279 | 3238000 | 91296 | 3625000 | 227188 | 12976 | 38132 | 19594 | 985752 | 4639 | 4765 | 4364 | 5907 | 26320 | 1968 | 2547 | 4703 | 46203 | 21875 | 50203 | 5183 | 26484 | 11480 | 16532 | 174808 | 210117 | 31156 | 24424 | 13360 | 7701 | 3525 | 26220 | 17918 |
| 6 | MiniOS | 61 | 5620 | 4978 | 6070 | 6366 | 18296 | 5324 | 5256 | 5240 | 2903 | 129210 | 10204 | 9258 | 254438 | 8634 | 2233 | 34978 | 2392 | 2716504 | 42203 | 2039496 | 232688 | 9453 | 31014 | 55562 | 345500 | 5374 | 1953 | 4228 | 4526 | 4534 | 890 | 1031 | 2015 | 11828 | 14187 | 4359 | 4355 | 17843 | 9488 | 6614 | 9496 | 12820 | 7326 | 9339 | 9056 | 4528 | 3632 | 3758 | 16438 |
| 7 | MiniOS | 62 | 5628 | 4946 | 5988 | 6211 | 17949 | 5316 | 5468 | 5532 | 2964 | 124086 | 9452 | 9227 | 263063 | 9435 | 2459 | 36087 | 2849 | 3303000 | 39109 | 2255000 | 81625 | 4101 | 10754 | 51219 | 364252 | 5019 | 1953 | 4170 | 4548 | 4492 | 875 | 1031 | 1875 | 11062 | 13515 | 3734 | 4375 | 17578 | 8774 | 6125 | 8526 | 11432 | 6772 | 9101 | 8590 | 4262 | 3533 | 3668 | 17357 |
| 8 | 基准内核 | 61 | 53756 | 6157 | 7326 | 7593 | 49592 | 9157 | 10148 | 9725 | 2890 | 206628 | 12116 | 12258 | 739688 | 53771 | 3464 | 36578 | 3279 | 3731504 | 94625 | 3845496 | 230125 | 13492 | 41007 | 21093 | 924000 | 4575 | 5156 | 4870 | 6256 | 38798 | 2078 | 3093 | 4812 | 52375 | 31140 | 76515 | 9019 | 33953 | 12350 | 17650 | 32104 | 55944 | 13314 | 10321 | 13624 | 7756 | 3519 | 26480 | 17634 |
| 9 | 基准内核 | 62 | 50996 | 6039 | 7278 | 7592 | 40816 | 8966 | 8884 | 27967 | 9796 | 255784 | 12134 | 13544 | 810688 | 53533 | 2824 | 40434 | 3250 | 3868000 | 79890 | 4439496 | 218562 | 12523 | 39102 | 20500 | 874252 | 4822 | 4797 | 4891 | 5740 | 28076 | 2218 | 2906 | 4828 | 45046 | 23578 | 63765 | 5472 | 29000 | 11762 | 16250 | 30812 | 55512 | 12952 | 10164 | 12796 | 7762 | 3566 | 27580 | 17591 |
| 10 | MiniOS | 166 | 5917 | 5476 | 6216 | 6790 | 60664 | 5666 | 5812 | 5910 | 3214 | 124582 | 9380 | 9282 | 292812 | 9416 | 2480 | 37624 | 3190 | 3709000 | 40671 | 2372000 | 83375 | 4211 | 10801 | 56968 | 334748 | 5418 | 2062 | 4208 | 4526 | 4598 | 922 | 1078 | 1968 | 11640 | 14375 | 3625 | 4316 | 18015 | 8862 | 6396 | 9088 | 13308 | 7204 | 9370 | 9078 | 4672 | 3723 | 3852 | 16907 |

### 整数扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 60 | 69626 | 5958 | 7208 | 7602 | 40874 | 8306 | 8503 | 8486 | 4518 | 550344 | 11754 | 11448 | 921000 | 73992 | 3917 | 39875 | 4329 | 4920000 | 194234 | 4635504 | 217625 | 11898 | 37112 | 19625 | 1072752 | 6891 | 5047 | 5826 | 7082 | 31260 | 1968 | 2625 | 4828 | 46593 | 21671 | 47484 | 5257 | 30640 | 11601 | 16277 | 31142 | 52631 | 12144 | 9772 | 12711 | 7417 | 3456 | 24722 | 17698 |
| 2 | MiniOS | 62 | 5550 | 4854 | 5814 | 6370 | 55076 | 5227 | 5190 | 5171 | 2538 | 387646 | 9326 | 11742 | 770063 | 18849 | 3117 | 161807 | 5033 | 16254000 | 211671 | 9808000 | 283250 | 13515 | 65546 | 135687 | 979000 | 5526 | 4312 | 5624 | 16116 | 9083 | 875 | 1031 | 1906 | 11297 | 43531 | 11031 | 10722 | 53234 | 8996 | 6339 | 8884 | 13288 | 6969 | 17187 | 14746 | 6559 | 5642 | 5918 | 26864 |
| 3 | MiniOS | 62 | 9686 | 5444 | 6732 | 7712 | 50167 | 19423 | 14896 | 9102 | 3307 | 236852 | 9462 | 8985 | 387562 | 13396 | 2599 | 69105 | 3579 | 7765504 | 102812 | 4984504 | 83000 | 4156 | 12740 | 126093 | 916248 | 7367 | 1953 | 4186 | 4534 | 4395 | 890 | 1015 | 1906 | 11453 | 14078 | 3562 | 4273 | 17765 | 9040 | 6285 | 8726 | 11868 | 7410 | 9352 | 8916 | 5103 | 4094 | 3826 | 20458 |
| 4 | 基准内核 | 162 | 79460 | 5956 | 7408 | 7922 | 41199 | 8910 | 9002 | 8858 | 4278 | 532214 | 12054 | 12280 | 944000 | 81346 | 3618 | 37478 | 4145 | 4666496 | 199953 | 4581496 | 228313 | 13062 | 38335 | 19468 | 1108500 | 6631 | 4796 | 4392 | 5794 | 25082 | 2031 | 2671 | 4796 | 44750 | 22609 | 48797 | 5386 | 27906 | 11764 | 16958 | 31201 | 55615 | 12470 | 10134 | 12894 | 7852 | 3560 | 32535 | 81867 |
| 5 | 基准内核 | 60 | 82930 | 6482 | 7924 | 8322 | 70066 | 9542 | 9992 | 9748 | 4191 | 500561 | 12054 | 11934 | 940500 | 75141 | 3738 | 19050 | 4224 | 4696504 | 201343 | 4435000 | 223125 | 12804 | 42767 | 20594 | 1176752 | 6682 | 4781 | 4916 | 6250 | 30060 | 2031 | 2625 | 4781 | 45578 | 21797 | 48406 | 5707 | 26500 | 11868 | 17022 | 33232 | 62675 | 12998 | 10332 | 13127 | 7814 | 3770 | 29678 | 18273 |
| 6 | MiniOS | 62 | 5364 | 4883 | 5803 | 6214 | 21595 | 5088 | 5014 | 5021 | 2301 | 213274 | 8922 | 8476 | 397688 | 13424 | 2218 | 34420 | 3134 | 4267496 | 62734 | 2491504 | 80187 | 4070 | 10176 | 76719 | 488252 | 5697 | 1875 | 4032 | 4338 | 4260 | 875 | 984 | 1843 | 11375 | 13734 | 3468 | 4203 | 17437 | 8449 | 6063 | 8538 | 11378 | 6784 | 8910 | 8552 | 4251 | 3540 | 3679 | 16177 |
| 7 | MiniOS | 60 | 5460 | 4789 | 5818 | 6323 | 20504 | 5056 | 5014 | 5063 | 2322 | 212904 | 8884 | 8402 | 351062 | 10656 | 2160 | 34610 | 3195 | 4330000 | 65093 | 2597000 | 81188 | 4031 | 10124 | 75250 | 542752 | 5718 | 1906 | 4048 | 4344 | 4268 | 875 | 1015 | 1890 | 11515 | 13625 | 3484 | 4156 | 17421 | 8392 | 6046 | 8458 | 11364 | 6818 | 8788 | 8586 | 4282 | 3543 | 3716 | 15943 |
| 8 | 基准内核 | 61 | 72133 | 5840 | 7114 | 7576 | 46762 | 25498 | 24670 | 22320 | 4121 | 552338 | 12091 | 11912 | 862125 | 70919 | 4189 | 41762 | 3709 | 8047000 | 231187 | 6682000 | 244813 | 13336 | 50919 | 48250 | 2126752 | 6793 | 4718 | 5000 | 6078 | 26392 | 1968 | 2562 | 4656 | 46671 | 21984 | 51281 | 5152 | 27093 | 12336 | 16619 | 30296 | 52830 | 12842 | 9710 | 12846 | 8003 | 3436 | 24522 | 17412 |
| 9 | 基准内核 | 60 | 70334 | 5748 | 6930 | 7328 | 50713 | 8192 | 8374 | 8362 | 3663 | 525184 | 11337 | 11567 | 837437 | 57326 | 2437 | 40797 | 3251 | 4155504 | 188562 | 3748000 | 208563 | 12429 | 41660 | 18906 | 1028500 | 5630 | 4625 | 4120 | 5547 | 26017 | 1968 | 2515 | 4547 | 40796 | 20343 | 50546 | 4957 | 25718 | 11098 | 15493 | 29972 | 51672 | 12117 | 9748 | 12104 | 7276 | 3327 | 25585 | 17018 |
| 10 | MiniOS | 59 | 5454 | 4792 | 5746 | 6145 | 21284 | 5010 | 4994 | 5047 | 2089 | 206224 | 8820 | 8477 | 393375 | 10505 | 1592 | 34932 | 3179 | 4522000 | 63015 | 2549504 | 80000 | 4085 | 10326 | 65562 | 398752 | 5933 | 1937 | 3992 | 4334 | 4272 | 890 | 1000 | 2172 | 11890 | 16484 | 4062 | 4898 | 17718 | 8566 | 6076 | 8570 | 11519 | 6885 | 8948 | 8598 | 4206 | 3521 | 3590 | 15870 |


### 字符串扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 52 | 6468 | 20378 | 14066 | 16530 | 55388 | 41778 | 33691 | 19994 | 4935 | 149214 | 28522 | 18220 | 516125 | 20731 | 5633 | 35830 | 8447 | 3396496 | 77187 | 3234504 | 257125 | 8265 | 25497 | 222437 | 758752 | 12532 | 1906 | 5410 | 10617 | 15855 | 921 | 1000 | 1937 | 10046 | 12734 | 3421 | 3835 | 17078 | 25374 | 18967 | 10608 | 25908 | 9338 | 21326 | 30091 | 5190 | 8044 | 7826 | 48918 |

### 字符串扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 193 | 223480 | 14394 | 19216 | 20052 | 106676 | 36324 | 32364 | 26754 | 30171 | 784481 | 33817 | 63120 | 6864875 | 450829 | 18055 | 49331 | 14334 | 14231000 | 445359 | 31790496 | 661875 | 36734 | 39428 | 56062 | 2726500 | 9687 | 13422 | 8660 | 17102 | 125145 | 4531 | 6187 | 6078 | 355703 | 167187 | 213297 | 14027 | 71703 | 34517 | 76511 | 213212 | 300917 | 30314 | 20387 | 56686 | 17472 | 6917 | 145963 | 51440 |
| 2 | MiniOS | 53 | 8870 | 6214 | 8244 | 7980 | 23293 | 11430 | 13508 | 12809 | 3916 | 162888 | 32180 | 28034 | 452375 | 52674 | 7107 | 28846 | 10400 | 2852504 | 87375 | 2545504 | 70938 | 3593 | 31012 | 81062 | 380752 | 10816 | 1859 | 8347 | 4471 | 9116 | 890 | 953 | 1875 | 9937 | 40390 | 4609 | 8640 | 17328 | 19542 | 19338 | 28401 | 27290 | 12816 | 28597 | 31172 | 3656 | 7170 | 9382 | 37775 |
| 3 | MiniOS | 96 | 7066 | 5913 | 7854 | 6290 | 21108 | 13809 | 12312 | 10485 | 4969 | 158587 | 25025 | 22153 | 509000 | 15495 | 6107 | 24668 | 9505 | 6009000 | 69109 | 3446496 | 333375 | 9718 | 17065 | 100062 | 667252 | 11663 | 4218 | 8620 | 11432 | 15322 | 875 | 2187 | 4593 | 28906 | 35859 | 4765 | 10847 | 50812 | 23758 | 19369 | 26149 | 34156 | 18826 | 24710 | 32302 | 9735 | 7786 | 4682 | 40462 |
| 4 | 基准内核 | 147 | 261601 | 28810 | 17661 | 23206 | 96038 | 19276 | 33175 | 36249 | 20181 | 700946 | 75967 | 39712 | 5604500 | 163853 | 8368 | 23562 | 5756 | 8771000 | 131156 | 13425504 | 465250 | 39218 | 35525 | 62750 | 1553000 | 6360 | 7781 | 4268 | 6659 | 62760 | 4437 | 6515 | 4625 | 117828 | 31125 | 24797 | 9738 | 36125 | 19135 | 22898 | 54534 | 99480 | 24387 | 20386 | 24186 | 10307 | 5085 | 49934 | 29869 |
| 5 | 基准内核 | 52 | 71430 | 12837 | 12368 | 13246 | 34728 | 9995 | 18788 | 20238 | 7340 | 165356 | 16025 | 14354 | 1233563 | 76766 | 8148 | 20512 | 5662 | 6278000 | 50000 | 8608000 | 316125 | 15671 | 24546 | 49875 | 2194248 | 7876 | 4687 | 6893 | 9093 | 56314 | 2031 | 2703 | 7546 | 53765 | 22390 | 26297 | 5308 | 61109 | 21370 | 28386 | 65417 | 98385 | 18066 | 11236 | 33759 | 18269 | 5858 | 44502 | 30426 |
| 6 | MiniOS | 54 | 4998 | 4540 | 5274 | 6140 | 10916 | 5650 | 4460 | 4461 | 2317 | 59910 | 7981 | 10252 | 216812 | 8186 | 3073 | 10957 | 3208 | 2016000 | 27812 | 1864504 | 70125 | 3539 | 9114 | 42500 | 532252 | 6141 | 4359 | 3859 | 7280 | 3902 | 906 | 968 | 1906 | 9843 | 12422 | 10172 | 9019 | 44437 | 8268 | 10358 | 15372 | 12170 | 6132 | 8974 | 8734 | 3786 | 3153 | 3273 | 17912 |
| 7 | MiniOS | 144 | 5002 | 6382 | 6172 | 7774 | 9284 | 4487 | 4532 | 4810 | 2240 | 57884 | 8454 | 9872 | 303062 | 8079 | 2290 | 9892 | 4279 | 2475496 | 48797 | 1355504 | 70625 | 8085 | 11126 | 41125 | 187748 | 6848 | 4312 | 4685 | 4302 | 4398 | 890 | 968 | 1890 | 9718 | 23015 | 4984 | 3597 | 16484 | 7676 | 7974 | 11216 | 17624 | 10749 | 10100 | 12296 | 3670 | 3532 | 4780 | 19454 |
| 8 | 基准内核 | 54 | 80237 | 11600 | 13045 | 12774 | 50220 | 17745 | 15555 | 17433 | 32157 | 1007400 | 31206 | 32898 | 1999313 | 128143 | 4959 | 15497 | 11527 | 7381000 | 45859 | 5229504 | 244125 | 13062 | 14821 | 20812 | 1084500 | 5210 | 13875 | 6632 | 7658 | 54832 | 2359 | 2843 | 4718 | 60890 | 25250 | 34187 | 6554 | 35203 | 16514 | 20048 | 45350 | 69608 | 14098 | 10374 | 13558 | 7860 | 3610 | 26146 | 17825 |
| 9 | 基准内核 | 52 | 30803 | 5937 | 7084 | 7416 | 19139 | 8314 | 8350 | 8363 | 4356 | 77351 | 11660 | 11142 | 532813 | 38843 | 5038 | 13445 | 3851 | 3040000 | 34937 | 3921000 | 221688 | 12335 | 13346 | 18469 | 589500 | 3844 | 4812 | 4188 | 5710 | 27009 | 1906 | 2546 | 4593 | 42484 | 20046 | 23656 | 5085 | 25046 | 11262 | 15683 | 29435 | 57082 | 12124 | 9742 | 14563 | 10754 | 3464 | 26900 | 17402 |
| 10 | MiniOS | 56 | 4930 | 4326 | 5026 | 5619 | 19208 | 4516 | 4496 | 4530 | 1744 | 47652 | 7832 | 7560 | 137438 | 4877 | 1808 | 18464 | 3312 | 1117000 | 27859 | 3014000 | 72188 | 3671 | 14788 | 42031 | 175500 | 4350 | 1906 | 3767 | 3836 | 3894 | 906 | 1078 | 1859 | 9718 | 12609 | 3172 | 3617 | 16437 | 7774 | 12524 | 11478 | 11674 | 6215 | 7897 | 7558 | 3735 | 3052 | 3268 | 14066 |

### 字符串扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 58 | 43423 | 5730 | 6915 | 7353 | 45948 | 8248 | 8515 | 8420 | 2121 | 147731 | 11314 | 11444 | 876875 | 36236 | 1943 | 40863 | 1400 | 2818000 | 69640 | 3137000 | 212688 | 11429 | 40036 | 17937 | 806748 | 2963 | 4547 | 4121 | 5580 | 26536 | 1953 | 2547 | 4578 | 41172 | 21875 | 48609 | 4968 | 25937 | 11072 | 15401 | 28664 | 49880 | 12104 | 9573 | 12180 | 7332 | 3322 | 23201 | 16554 |
| 2 | MiniOS | 60 | 5066 | 4454 | 5376 | 5652 | 19259 | 4494 | 4489 | 4502 | 1730 | 107572 | 8244 | 7782 | 221875 | 5831 | 2101 | 33070 | 1921 | 2624496 | 35578 | 1958496 | 74125 | 3710 | 9362 | 48531 | 335752 | 3022 | 1843 | 3708 | 4368 | 4206 | 859 | 1328 | 1843 | 10437 | 12812 | 3328 | 3820 | 16656 | 7914 | 5902 | 8239 | 11008 | 6384 | 8053 | 7646 | 3758 | 3276 | 3402 | 14752 |
| 3 | MiniOS | 59 | 5124 | 4506 | 5510 | 5778 | 19320 | 4657 | 4678 | 4664 | 1805 | 108446 | 8489 | 8090 | 226375 | 5803 | 1629 | 33276 | 1888 | 2440504 | 35406 | 1925000 | 75375 | 3828 | 9720 | 49437 | 321000 | 2971 | 1922 | 3799 | 4182 | 4200 | 859 | 953 | 1859 | 10531 | 13140 | 3422 | 3906 | 17140 | 7986 | 5988 | 8457 | 11224 | 6513 | 8294 | 7810 | 3892 | 3351 | 3504 | 15123 |
| 4 | 基准内核 | 60 | 47189 | 5862 | 7284 | 7999 | 43017 | 8336 | 8670 | 8394 | 2013 | 142888 | 11440 | 11520 | 645687 | 36817 | 1861 | 39376 | 1467 | 2941504 | 69484 | 2972000 | 215000 | 12179 | 38829 | 17718 | 738500 | 2859 | 4656 | 4186 | 5728 | 25468 | 2000 | 2578 | 4578 | 43515 | 20093 | 48984 | 5093 | 26578 | 11221 | 15574 | 29180 | 50914 | 11896 | 9538 | 12229 | 7293 | 3392 | 24598 | 16642 |
| 5 | 基准内核 | 58 | 42543 | 5686 | 6745 | 7177 | 48572 | 8176 | 8295 | 8231 | 2145 | 150770 | 11132 | 11388 | 633875 | 34485 | 2093 | 21828 | 1904 | 3336000 | 91906 | 2927504 | 219750 | 11843 | 31422 | 18844 | 760252 | 3458 | 4859 | 4198 | 5688 | 18950 | 1968 | 2562 | 4625 | 42328 | 21546 | 35015 | 5117 | 27015 | 11254 | 15357 | 28868 | 49206 | 11828 | 9564 | 12378 | 7364 | 3388 | 24498 | 16945 |
| 6 | MiniOS | 62 | 5324 | 4684 | 5620 | 6034 | 19218 | 4768 | 4802 | 4809 | 1963 | 102614 | 8757 | 8214 | 235438 | 7205 | 1751 | 27810 | 2066 | 2344504 | 40421 | 1812000 | 77438 | 3929 | 9982 | 54937 | 316748 | 3168 | 1953 | 3998 | 4378 | 4460 | 890 | 1015 | 1937 | 10640 | 13593 | 3547 | 3976 | 17296 | 8212 | 6166 | 8500 | 11386 | 6510 | 8394 | 7864 | 3976 | 3378 | 3623 | 15450 |
| 7 | MiniOS | 62 | 5352 | 4660 | 5738 | 6046 | 18948 | 4825 | 5262 | 4838 | 1986 | 104130 | 8762 | 8363 | 230875 | 6586 | 1718 | 27902 | 1993 | 2407000 | 41109 | 1870496 | 77187 | 3929 | 9976 | 54437 | 319248 | 3433 | 2000 | 3934 | 4278 | 4376 | 921 | 1031 | 1984 | 10859 | 13718 | 3578 | 4031 | 17297 | 8255 | 6232 | 8777 | 11612 | 6685 | 8560 | 8228 | 4080 | 3482 | 3584 | 15573 |
| 8 | 基准内核 | 62 | 44152 | 5772 | 6872 | 7401 | 32848 | 8280 | 8545 | 8656 | 2152 | 229004 | 11398 | 11342 | 613750 | 32437 | 1998 | 25002 | 1718 | 3081504 | 84671 | 2888496 | 214687 | 11640 | 15064 | 19562 | 719752 | 3092 | 4656 | 4151 | 5610 | 18108 | 1953 | 2609 | 4656 | 42140 | 20672 | 34500 | 5054 | 26000 | 11118 | 15206 | 29412 | 50412 | 11964 | 9650 | 12220 | 7282 | 3328 | 24524 | 16642 |
| 9 | 基准内核 | 61 | 44842 | 5950 | 7182 | 7673 | 33817 | 8610 | 8823 | 8824 | 2302 | 241063 | 11904 | 11793 | 623313 | 33837 | 1988 | 31471 | 1814 | 3334000 | 84812 | 2784000 | 228750 | 11765 | 31764 | 18937 | 753500 | 3078 | 4765 | 4306 | 5776 | 18826 | 2156 | 2578 | 4750 | 44812 | 22062 | 35375 | 5105 | 26750 | 11444 | 16186 | 30525 | 53438 | 12299 | 9836 | 12716 | 7516 | 3457 | 24952 | 17188 |
| 10 | MiniOS | 60 | 5455 | 4606 | 5616 | 5982 | 18892 | 4742 | 4750 | 4766 | 1848 | 109388 | 8756 | 8164 | 222188 | 6136 | 1718 | 32231 | 1579 | 2447496 | 36687 | 2009504 | 75250 | 3835 | 9590 | 53562 | 317500 | 3041 | 2015 | 3826 | 4176 | 4228 | 875 | 968 | 1859 | 10468 | 13390 | 3203 | 3847 | 16703 | 7926 | 6004 | 8338 | 11214 | 6422 | 8210 | 7821 | 4129 | 3427 | 3615 | 14982 |

### 字符串扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 56 | 73108 | 5678 | 6746 | 7166 | 43009 | 8104 | 8484 | 8268 | 3741 | 559039 | 11304 | 11093 | 831438 | 59997 | 2354 | 35234 | 3186 | 3950504 | 202531 | 4209504 | 207000 | 11968 | 30050 | 20000 | 969000 | 6058 | 4640 | 4494 | 5804 | 23622 | 2078 | 2656 | 4640 | 43515 | 22343 | 38953 | 5058 | 27468 | 11398 | 17212 | 32364 | 59391 | 14201 | 10586 | 13002 | 7624 | 3613 | 26257 | 17000 |
| 2 | MiniOS | 60 | 5278 | 4580 | 5678 | 5916 | 20037 | 4768 | 4778 | 4840 | 2221 | 215834 | 8908 | 8342 | 371563 | 12334 | 1679 | 31671 | 2916 | 4463504 | 65890 | 2731496 | 76250 | 4015 | 9682 | 80281 | 547248 | 5150 | 1703 | 3870 | 4270 | 4318 | 890 | 953 | 1859 | 10781 | 13500 | 3562 | 4085 | 16968 | 8111 | 6120 | 8632 | 11469 | 6596 | 8486 | 7878 | 3976 | 3452 | 3608 | 15519 |
| 3 | MiniOS | 56 | 5045 | 4416 | 5376 | 5700 | 18126 | 4585 | 4578 | 4564 | 2090 | 214116 | 8288 | 7795 | 360000 | 11689 | 1645 | 31528 | 2842 | 4365000 | 65218 | 2730496 | 73750 | 3695 | 9308 | 77969 | 544000 | 5109 | 1781 | 3678 | 3934 | 3972 | 859 | 937 | 1812 | 10203 | 12765 | 3375 | 3808 | 16468 | 7764 | 5865 | 8210 | 10980 | 6300 | 8130 | 7636 | 3723 | 3254 | 3426 | 14697 |
| 4 | 基准内核 | 58 | 73620 | 5624 | 6802 | 7172 | 48510 | 8149 | 8356 | 8232 | 3765 | 946638 | 28986 | 13504 | 1191437 | 121926 | 3930 | 47007 | 4035 | 4665000 | 314531 | 6282000 | 342937 | 17546 | 53192 | 21687 | 1763752 | 7197 | 4953 | 4292 | 7658 | 25961 | 2062 | 2625 | 8031 | 172250 | 71937 | 368921 | 16710 | 26781 | 11484 | 19887 | 30722 | 53273 | 11993 | 9624 | 12100 | 7178 | 3328 | 24908 | 16651 |
| 5 | 基准内核 | 60 | 74160 | 5967 | 7346 | 7556 | 44334 | 8522 | 8704 | 8610 | 3858 | 556564 | 11614 | 11457 | 1048750 | 63066 | 3338 | 41705 | 3764 | 4396000 | 192437 | 4615504 | 217438 | 12492 | 34847 | 20125 | 1126500 | 6882 | 4843 | 4580 | 5818 | 25740 | 1953 | 2578 | 4640 | 45625 | 23687 | 51500 | 5171 | 27765 | 11540 | 16014 | 29820 | 52904 | 12180 | 9807 | 12536 | 7440 | 3442 | 25706 | 17155 |
| 6 | MiniOS | 64 | 5277 | 4590 | 5706 | 6034 | 19379 | 4826 | 4779 | 4786 | 2395 | 211130 | 8632 | 8022 | 348250 | 10692 | 2270 | 34397 | 3275 | 4876504 | 59609 | 2993504 | 74750 | 4171 | 20950 | 78531 | 520000 | 5557 | 1859 | 3926 | 4128 | 4305 | 859 | 953 | 1843 | 10437 | 13703 | 3500 | 4003 | 17171 | 8093 | 6056 | 8560 | 11354 | 6743 | 8566 | 7904 | 4148 | 3306 | 3494 | 14953 |
| 7 | MiniOS | 62 | 8463 | 8562 | 7510 | 8380 | 53393 | 4944 | 4872 | 4881 | 2334 | 216734 | 8882 | 8232 | 357500 | 10580 | 1685 | 34162 | 3231 | 4351000 | 63218 | 2692000 | 77875 | 3906 | 9966 | 76312 | 516000 | 5541 | 2515 | 3842 | 4248 | 4226 | 890 | 1000 | 1906 | 10609 | 13265 | 3562 | 4007 | 17172 | 8034 | 6159 | 8632 | 11910 | 6893 | 8748 | 8216 | 4124 | 3466 | 3726 | 16092 |
| 8 | 基准内核 | 62 | 73192 | 5824 | 7030 | 7348 | 47352 | 8967 | 9142 | 8840 | 4302 | 548946 | 11251 | 11715 | 1051938 | 65760 | 4833 | 73602 | 5870 | 7496000 | 153953 | 5789000 | 231250 | 12836 | 60488 | 20594 | 2253000 | 6756 | 4843 | 4738 | 5834 | 40686 | 1984 | 2968 | 4640 | 46500 | 22609 | 69718 | 5238 | 26812 | 11234 | 16030 | 31082 | 53122 | 12714 | 9802 | 12597 | 7712 | 3407 | 24930 | 16604 |
| 9 | 基准内核 | 72 | 427724 | 7914 | 10372 | 10418 | 101556 | 9334 | 9092 | 9020 | 4407 | 405986 | 18778 | 30819 | 2213062 | 90439 | 3939 | 33668 | 4002 | 4903000 | 174187 | 4670000 | 219125 | 11851 | 25016 | 19062 | 1256752 | 6663 | 20109 | 5892 | 6014 | 23633 | 2406 | 6500 | 12671 | 170218 | 64328 | 385250 | 10949 | 83875 | 31247 | 21543 | 31918 | 54992 | 12522 | 9999 | 12872 | 8102 | 3383 | 25410 | 19153 |
| 10 | MiniOS | 60 | 5163 | 4552 | 5624 | 5936 | 24272 | 4721 | 4684 | 4712 | 2710 | 240920 | 8627 | 8031 | 559875 | 14621 | 2839 | 45744 | 3557 | 8142000 | 70203 | 3357000 | 76250 | 3836 | 10829 | 77937 | 552252 | 5999 | 1890 | 4134 | 4191 | 4176 | 906 | 1250 | 1875 | 10390 | 13422 | 3515 | 3996 | 17234 | 8674 | 6050 | 8654 | 11674 | 6434 | 8303 | 7804 | 3934 | 3408 | 3578 | 15500 |


### 重命名扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 50 | 4762 | 8560 | 4901 | 5298 | 12434 | 9736 | 10480 | 10316 | 1716 | 46258 | 7626 | 7418 | 136937 | 4773 | 1761 | 11290 | 2529 | 1191000 | 27031 | 1008496 | 70688 | 3492 | 8734 | 40875 | 183000 | 3269 | 1828 | 3436 | 3810 | 3780 | 828 | 937 | 1797 | 9593 | 12203 | 3343 | 3605 | 16093 | 7256 | 5672 | 8078 | 10619 | 5896 | 7526 | 7284 | 3601 | 3040 | 3139 | 13664 |

### 重命名扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 58 | 29400 | 5526 | 6799 | 7141 | 19209 | 8320 | 8324 | 8387 | 4346 | 67954 | 11418 | 11332 | 503375 | 33698 | 4235 | 12607 | 3281 | 2846000 | 37906 | 3338496 | 213250 | 11781 | 12733 | 17437 | 559748 | 3550 | 4640 | 4114 | 5510 | 27066 | 1968 | 2547 | 4656 | 40921 | 20000 | 22062 | 4968 | 25687 | 10987 | 14912 | 28272 | 49342 | 11758 | 9544 | 11904 | 7045 | 3293 | 24207 | 16426 |
| 2 | MiniOS | 52 | 4844 | 4262 | 4900 | 5398 | 8368 | 4427 | 4428 | 4480 | 1729 | 48446 | 7752 | 7306 | 136312 | 4819 | 1780 | 11144 | 2511 | 1238496 | 27984 | 1058000 | 72187 | 3617 | 8637 | 40750 | 183748 | 3330 | 1921 | 3505 | 3814 | 3828 | 890 | 968 | 1875 | 9625 | 12265 | 3234 | 3578 | 16125 | 7258 | 5708 | 8126 | 11098 | 6124 | 7614 | 7387 | 3647 | 3078 | 3264 | 21138 |
| 3 | MiniOS | 52 | 4834 | 4196 | 4890 | 5398 | 8596 | 4550 | 4410 | 4431 | 1713 | 46026 | 7866 | 7455 | 134750 | 4801 | 1768 | 11264 | 2526 | 1215496 | 27281 | 995504 | 69750 | 3484 | 8682 | 40218 | 185000 | 3286 | 1843 | 3429 | 3782 | 3818 | 875 | 984 | 1890 | 10140 | 12593 | 3281 | 3628 | 16312 | 7363 | 5782 | 8262 | 10974 | 6026 | 7748 | 7846 | 3658 | 3034 | 3192 | 13662 |
| 4 | 基准内核 | 54 | 29058 | 5590 | 6829 | 7193 | 18864 | 8116 | 8154 | 8130 | 4224 | 66444 | 10911 | 10842 | 483250 | 29539 | 4206 | 12788 | 3292 | 2859504 | 38140 | 3382496 | 213812 | 11281 | 12658 | 17375 | 549248 | 3421 | 4515 | 4064 | 5442 | 26976 | 1890 | 2547 | 4547 | 41343 | 19843 | 22953 | 4953 | 24281 | 11042 | 15119 | 28000 | 48635 | 11688 | 9464 | 12526 | 7164 | 3478 | 22926 | 16676 |
| 5 | 基准内核 | 51 | 29997 | 5574 | 6820 | 7199 | 18676 | 8098 | 8266 | 8272 | 4310 | 65774 | 11072 | 10883 | 508562 | 33006 | 4176 | 13024 | 3251 | 2849504 | 40422 | 3473000 | 214562 | 11382 | 13108 | 17375 | 571748 | 3422 | 4500 | 4055 | 5346 | 27384 | 1890 | 2484 | 4718 | 38906 | 19968 | 23984 | 4855 | 24562 | 10811 | 15198 | 28356 | 50249 | 11886 | 9363 | 12001 | 7855 | 3322 | 23024 | 16418 |
| 6 | MiniOS | 51 | 4823 | 4934 | 5712 | 5528 | 8531 | 4448 | 4382 | 4342 | 1731 | 45828 | 7902 | 7451 | 134375 | 4822 | 1808 | 11216 | 2547 | 1225000 | 27078 | 1046000 | 73875 | 3515 | 8666 | 39312 | 178752 | 3256 | 1843 | 3403 | 3764 | 3893 | 859 | 953 | 1875 | 9640 | 11968 | 3187 | 3566 | 15890 | 7212 | 5576 | 8046 | 10650 | 6014 | 7668 | 7410 | 3628 | 3016 | 3186 | 13650 |
| 7 | MiniOS | 52 | 4856 | 4231 | 4917 | 5388 | 8430 | 4348 | 4345 | 4332 | 1704 | 45434 | 7760 | 7376 | 135312 | 4811 | 1792 | 11154 | 2554 | 1248504 | 27750 | 1017496 | 69250 | 3414 | 8728 | 40531 | 180000 | 3276 | 1953 | 3446 | 3748 | 3806 | 859 | 937 | 1890 | 9640 | 12218 | 3281 | 3558 | 16031 | 7314 | 5706 | 8104 | 10661 | 5977 | 7644 | 7389 | 3662 | 3039 | 3181 | 13727 |
| 8 | 基准内核 | 56 | 29278 | 5564 | 6896 | 7206 | 18894 | 8219 | 8306 | 8162 | 4361 | 65391 | 10999 | 11457 | 488313 | 32281 | 4365 | 13304 | 3438 | 3002496 | 39406 | 3554496 | 205750 | 11359 | 12855 | 16875 | 545748 | 3434 | 4625 | 4074 | 5500 | 27850 | 1890 | 2531 | 4484 | 39562 | 20218 | 23062 | 5027 | 24375 | 10982 | 15278 | 29084 | 49548 | 11700 | 9498 | 12014 | 7892 | 3316 | 23434 | 17626 |
| 9 | 基准内核 | 56 | 29957 | 5582 | 6816 | 7161 | 18560 | 8072 | 8170 | 8132 | 4175 | 64026 | 10876 | 10861 | 492750 | 32265 | 4176 | 12771 | 3306 | 3030000 | 38984 | 3491496 | 226000 | 12390 | 12914 | 17500 | 585752 | 3444 | 4625 | 4067 | 5523 | 27192 | 1922 | 2531 | 4531 | 39922 | 19500 | 22281 | 5035 | 25968 | 10976 | 14890 | 27972 | 48484 | 11682 | 9536 | 11917 | 7143 | 3340 | 23999 | 16752 |
| 10 | MiniOS | 52 | 4806 | 4334 | 5211 | 5544 | 8430 | 4348 | 4286 | 4338 | 1700 | 45500 | 7808 | 7361 | 135438 | 4819 | 1776 | 11294 | 2499 | 1197496 | 26968 | 993496 | 69688 | 3484 | 8680 | 40469 | 185248 | 3298 | 1937 | 3410 | 3780 | 3792 | 890 | 984 | 1875 | 9765 | 12281 | 3218 | 3609 | 15953 | 7194 | 5648 | 7941 | 10706 | 5902 | 7691 | 7376 | 3602 | 3015 | 3184 | 13756 |

### 重命名扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 63 | 45288 | 5914 | 7150 | 7570 | 44140 | 8372 | 8474 | 8500 | 2001 | 140031 | 11622 | 11724 | 777500 | 36305 | 1851 | 40733 | 1521 | 2875504 | 65937 | 2917000 | 227125 | 11554 | 40710 | 17812 | 737248 | 2892 | 4625 | 4195 | 5700 | 26666 | 1953 | 2562 | 4578 | 41468 | 21656 | 50578 | 5035 | 26812 | 11216 | 15868 | 29308 | 51204 | 11949 | 9564 | 12256 | 7316 | 3352 | 22629 | 16806 |
| 2 | MiniOS | 60 | 5110 | 4410 | 5476 | 5676 | 18933 | 4538 | 4528 | 4512 | 1706 | 103156 | 8236 | 7802 | 219937 | 5834 | 1681 | 33993 | 1873 | 2394000 | 34859 | 1935000 | 73250 | 3820 | 9332 | 49812 | 308248 | 3086 | 1859 | 3682 | 4116 | 4142 | 875 | 953 | 1843 | 10343 | 12781 | 3343 | 3863 | 16593 | 7916 | 5904 | 8358 | 11102 | 6374 | 8156 | 7683 | 3902 | 3257 | 3468 | 14820 |
| 3 | MiniOS | 60 | 5094 | 4474 | 5483 | 5779 | 18811 | 4614 | 4600 | 4617 | 1890 | 104086 | 8358 | 7900 | 222125 | 5788 | 1548 | 33952 | 1826 | 2441000 | 35125 | 1889496 | 74375 | 3796 | 9580 | 48594 | 309252 | 2984 | 1968 | 3707 | 4173 | 4102 | 875 | 953 | 1828 | 10375 | 13015 | 3375 | 3839 | 16687 | 7839 | 5924 | 8406 | 11006 | 6336 | 8212 | 7585 | 3908 | 3284 | 3440 | 14959 |
| 4 | 基准内核 | 58 | 42050 | 5801 | 6901 | 7325 | 46428 | 8210 | 8384 | 8312 | 2162 | 138524 | 11089 | 11318 | 613000 | 35732 | 1866 | 40746 | 1437 | 2765000 | 65265 | 2877000 | 210938 | 12140 | 40776 | 18156 | 721500 | 2943 | 4515 | 4124 | 5542 | 25980 | 1922 | 2562 | 4547 | 41703 | 20609 | 50140 | 4992 | 25172 | 11092 | 15250 | 28837 | 49676 | 11877 | 9530 | 12106 | 7210 | 3335 | 24224 | 16452 |
| 5 | 基准内核 | 59 | 44458 | 6080 | 7425 | 7579 | 45129 | 8704 | 8660 | 8600 | 2115 | 141066 | 11606 | 11602 | 628188 | 35900 | 1810 | 40338 | 1541 | 2839504 | 67937 | 2929496 | 214125 | 11914 | 40448 | 18281 | 749000 | 2921 | 4734 | 4292 | 5808 | 26498 | 2000 | 2812 | 4718 | 41953 | 21062 | 50656 | 5207 | 26468 | 11422 | 15878 | 30496 | 50738 | 12082 | 9778 | 12584 | 7497 | 3473 | 24689 | 17201 |
| 6 | MiniOS | 58 | 5144 | 4438 | 5484 | 5796 | 21252 | 4622 | 4636 | 4658 | 1717 | 104772 | 8582 | 8032 | 218938 | 5745 | 1627 | 34596 | 1845 | 2367000 | 35562 | 1934000 | 76500 | 3820 | 9712 | 49875 | 315500 | 3096 | 1875 | 3786 | 4228 | 4186 | 875 | 968 | 1875 | 10625 | 13265 | 3453 | 3898 | 16796 | 7966 | 6057 | 8509 | 11174 | 6557 | 8297 | 7797 | 3940 | 3364 | 3480 | 15150 |
| 7 | MiniOS | 60 | 5186 | 4502 | 5474 | 5960 | 20148 | 4768 | 4832 | 4770 | 1713 | 103896 | 8542 | 8144 | 228938 | 7447 | 1549 | 34467 | 1911 | 2415000 | 35797 | 1916504 | 76062 | 3820 | 9648 | 49656 | 316500 | 2934 | 1875 | 3876 | 4170 | 4264 | 875 | 968 | 1875 | 10390 | 13140 | 3500 | 3921 | 16656 | 7948 | 6016 | 8346 | 11170 | 6434 | 8383 | 7766 | 3951 | 3332 | 3502 | 15036 |
| 8 | 基准内核 | 62 | 44734 | 5800 | 7023 | 7436 | 44987 | 8603 | 8642 | 8676 | 2161 | 140147 | 11580 | 11634 | 632187 | 36377 | 1860 | 39200 | 1431 | 2930000 | 67046 | 2860504 | 220625 | 11968 | 41448 | 18781 | 748752 | 2894 | 4687 | 4316 | 5656 | 26596 | 2015 | 2593 | 4656 | 42125 | 21390 | 50562 | 5210 | 26031 | 11212 | 15585 | 29515 | 50969 | 12086 | 9712 | 12444 | 7407 | 3492 | 24644 | 16926 |
| 9 | 基准内核 | 60 | 42778 | 5806 | 6940 | 7372 | 44942 | 8278 | 8512 | 8458 | 2124 | 143718 | 11378 | 11332 | 632375 | 36375 | 1890 | 41100 | 1489 | 2692000 | 64390 | 2869496 | 220875 | 11546 | 41122 | 18343 | 752252 | 2914 | 4718 | 4242 | 5633 | 26100 | 1968 | 2562 | 4593 | 43015 | 21047 | 50437 | 5066 | 26000 | 11154 | 15530 | 28408 | 49422 | 11964 | 9599 | 12342 | 7290 | 3383 | 24196 | 16714 |
| 10 | MiniOS | 58 | 5083 | 4436 | 5376 | 5710 | 19912 | 4719 | 4718 | 4720 | 1730 | 104650 | 8263 | 7756 | 218000 | 5700 | 1517 | 34304 | 1893 | 2474504 | 35750 | 1907504 | 72937 | 3718 | 9354 | 48875 | 312500 | 3001 | 1843 | 3678 | 4220 | 4164 | 859 | 968 | 1937 | 10250 | 12734 | 3359 | 3808 | 16703 | 7705 | 5845 | 8238 | 11028 | 6379 | 8175 | 7522 | 3852 | 3234 | 3409 | 14788 |

### 重命名扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 58 | 70220 | 5802 | 6946 | 7378 | 52415 | 8534 | 8862 | 8588 | 3627 | 523290 | 11448 | 11482 | 881313 | 54763 | 2327 | 40598 | 3314 | 3749496 | 187968 | 4240496 | 221187 | 11461 | 39479 | 18437 | 1071752 | 5653 | 4640 | 4680 | 6103 | 25831 | 1953 | 2562 | 4672 | 43593 | 21078 | 54281 | 5109 | 26468 | 12228 | 16192 | 30372 | 52904 | 12380 | 9556 | 12268 | 7244 | 3320 | 24059 | 16482 |
| 2 | MiniOS | 58 | 5064 | 4410 | 5404 | 5744 | 18234 | 4568 | 4581 | 4590 | 2008 | 204118 | 8354 | 7926 | 346938 | 11951 | 1590 | 34304 | 2811 | 3956000 | 61000 | 2683504 | 72938 | 3828 | 9362 | 75781 | 529000 | 5055 | 1812 | 3709 | 4040 | 4056 | 859 | 937 | 1812 | 10187 | 12875 | 3328 | 3808 | 16656 | 7819 | 5832 | 8253 | 11032 | 6320 | 8245 | 7686 | 3872 | 3246 | 3453 | 14893 |
| 3 | MiniOS | 61 | 5145 | 4550 | 5677 | 5864 | 20213 | 4666 | 4711 | 4674 | 2113 | 203836 | 8860 | 8290 | 323500 | 10373 | 2188 | 34294 | 3368 | 4356504 | 61625 | 2562000 | 75563 | 3820 | 9672 | 79437 | 482000 | 5254 | 1937 | 3980 | 4249 | 4312 | 906 | 1015 | 1968 | 10609 | 13515 | 3578 | 4125 | 17218 | 8314 | 6228 | 8710 | 11593 | 6670 | 8523 | 8077 | 3815 | 3378 | 3528 | 15290 |
| 4 | 基准内核 | 58 | 70625 | 5628 | 6819 | 7241 | 45124 | 8065 | 8270 | 8216 | 3597 | 520944 | 11056 | 11033 | 813750 | 62047 | 3737 | 20962 | 3556 | 4025504 | 194875 | 3802000 | 210625 | 11617 | 32091 | 18343 | 1040500 | 6171 | 4656 | 4808 | 5722 | 18657 | 1953 | 2593 | 4656 | 41718 | 21281 | 49093 | 5023 | 26984 | 11236 | 15398 | 28564 | 52232 | 11819 | 10778 | 12711 | 7526 | 3432 | 45034 | 30690 |
| 5 | 基准内核 | 60 | 67318 | 5910 | 7100 | 7646 | 42466 | 8674 | 8781 | 8798 | 4024 | 970469 | 12178 | 11928 | 917750 | 72678 | 5035 | 41111 | 3967 | 4920000 | 166093 | 5597000 | 282813 | 13773 | 33502 | 19000 | 1080500 | 6269 | 4906 | 4374 | 5894 | 23585 | 2015 | 2781 | 4781 | 47703 | 22328 | 48187 | 5203 | 27000 | 11558 | 16117 | 29998 | 52574 | 12279 | 9788 | 12670 | 7991 | 3670 | 25048 | 28229 |
| 6 | MiniOS | 60 | 5222 | 4529 | 5588 | 5882 | 21706 | 4740 | 4836 | 4694 | 2115 | 204780 | 8697 | 8286 | 306313 | 10271 | 1973 | 27938 | 2836 | 2993496 | 49078 | 2142504 | 77688 | 4000 | 9826 | 75750 | 516752 | 5248 | 1922 | 3947 | 4281 | 4220 | 890 | 984 | 1953 | 10609 | 13453 | 3578 | 4105 | 17140 | 8174 | 6250 | 8715 | 12064 | 6974 | 8578 | 8058 | 4320 | 3972 | 3650 | 15738 |
| 7 | MiniOS | 61 | 5228 | 4726 | 6148 | 6040 | 19466 | 4717 | 4702 | 4814 | 2233 | 193672 | 8334 | 7898 | 360312 | 12526 | 2026 | 30690 | 3108 | 4450504 | 64047 | 2375000 | 73313 | 3757 | 9462 | 77375 | 502500 | 5101 | 1843 | 3714 | 4066 | 4074 | 875 | 937 | 1828 | 10296 | 13265 | 3406 | 3871 | 16859 | 8034 | 5967 | 8396 | 11293 | 6420 | 8278 | 7541 | 3900 | 3270 | 3438 | 14876 |
| 8 | 基准内核 | 60 | 75754 | 5904 | 6960 | 7649 | 41192 | 8611 | 8852 | 8696 | 3945 | 533037 | 11568 | 11658 | 889250 | 60504 | 2904 | 35703 | 3234 | 3868496 | 186343 | 4393000 | 209375 | 12195 | 41874 | 18156 | 959252 | 6183 | 4578 | 4309 | 5749 | 26568 | 1953 | 2593 | 4671 | 43921 | 22093 | 50687 | 5027 | 26547 | 11363 | 15423 | 28928 | 50762 | 12272 | 9624 | 12547 | 7836 | 3542 | 71364 | 17020 |
| 9 | 基准内核 | 63 | 71967 | 6068 | 7268 | 7589 | 51185 | 8578 | 8856 | 8648 | 4039 | 550833 | 12100 | 12024 | 1039188 | 73162 | 5055 | 38046 | 3723 | 4219000 | 210000 | 4506000 | 222750 | 12015 | 20033 | 19093 | 955248 | 6337 | 26609 | 6884 | 5821 | 25503 | 1984 | 2640 | 4812 | 44547 | 23000 | 52515 | 5293 | 27984 | 11724 | 16111 | 30952 | 54074 | 12040 | 9820 | 12545 | 7403 | 3448 | 24549 | 16975 |
| 10 | MiniOS | 64 | 5372 | 4662 | 5730 | 6056 | 19484 | 4829 | 4932 | 4867 | 2286 | 212519 | 8615 | 8036 | 375938 | 10987 | 2171 | 34241 | 3245 | 4683000 | 63750 | 3007504 | 75813 | 3804 | 9890 | 74218 | 654500 | 5660 | 1922 | 4026 | 4190 | 4455 | 875 | 1015 | 1875 | 10468 | 13531 | 3656 | 4015 | 16968 | 8096 | 6272 | 8758 | 11621 | 6664 | 8544 | 7908 | 4081 | 3416 | 3630 | 14990 |


### 工作目录扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 52 | 4914 | 8806 | 5244 | 5424 | 18165 | 9834 | 10408 | 10286 | 1719 | 46674 | 7827 | 7504 | 135312 | 4738 | 1800 | 11254 | 2553 | 1208000 | 28046 | 1060000 | 72625 | 3570 | 9032 | 40812 | 183000 | 3398 | 1875 | 3514 | 4067 | 4048 | 890 | 1000 | 1922 | 10187 | 12843 | 3421 | 3644 | 16468 | 7609 | 5758 | 8254 | 10894 | 6092 | 7742 | 7492 | 3696 | 3088 | 3210 | 14092 |

### 工作目录扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 50 | 30307 | 5918 | 6895 | 7223 | 18808 | 8170 | 8341 | 8264 | 4236 | 64000 | 10785 | 10793 | 488250 | 32755 | 4209 | 12900 | 3333 | 2775000 | 38234 | 3661000 | 214750 | 11195 | 13038 | 17312 | 557252 | 3459 | 4625 | 4136 | 5524 | 26656 | 1937 | 2562 | 4578 | 41859 | 20078 | 23031 | 4976 | 24406 | 11159 | 15306 | 28275 | 49614 | 11588 | 9497 | 12004 | 9907 | 3398 | 23612 | 16832 |
| 2 | MiniOS | 56 | 4796 | 4178 | 4886 | 5358 | 8520 | 4344 | 4358 | 4356 | 1714 | 45408 | 7809 | 7414 | 135125 | 4862 | 1842 | 11504 | 2495 | 1182504 | 26922 | 995000 | 69375 | 3429 | 8785 | 39687 | 183000 | 3280 | 1843 | 3416 | 3747 | 3816 | 890 | 953 | 1875 | 9796 | 12172 | 3218 | 3609 | 16047 | 7404 | 5674 | 8158 | 10686 | 6026 | 7757 | 7352 | 3615 | 3056 | 3164 | 13716 |
| 3 | MiniOS | 52 | 4732 | 4079 | 4804 | 5250 | 8133 | 4299 | 4262 | 4218 | 1653 | 45304 | 7668 | 7294 | 136812 | 4738 | 1783 | 10856 | 2475 | 1179000 | 26812 | 986496 | 68688 | 3500 | 8554 | 39125 | 190248 | 3264 | 1875 | 3388 | 3741 | 3762 | 875 | 953 | 1812 | 9484 | 11734 | 3156 | 3519 | 15937 | 7070 | 5586 | 7854 | 10541 | 5876 | 7608 | 7224 | 3569 | 2994 | 3138 | 13511 |
| 4 | 基准内核 | 51 | 28988 | 5616 | 6780 | 7158 | 19231 | 8052 | 8240 | 8190 | 4216 | 66910 | 10814 | 10780 | 508125 | 31877 | 4136 | 12944 | 3249 | 2724000 | 36828 | 3473504 | 215000 | 11484 | 13013 | 18375 | 556000 | 3515 | 4578 | 4020 | 5377 | 26732 | 1890 | 2593 | 4468 | 38562 | 19171 | 23953 | 4828 | 24625 | 10786 | 15168 | 28302 | 48822 | 11511 | 9328 | 11752 | 7788 | 3292 | 23530 | 16153 |
| 5 | 基准内核 | 50 | 29874 | 6009 | 7182 | 7318 | 20342 | 8442 | 8518 | 8488 | 4464 | 101302 | 16018 | 13915 | 700375 | 79551 | 9075 | 31956 | 7315 | 7571000 | 109453 | 11200000 | 233937 | 16195 | 17388 | 22625 | 1693252 | 7289 | 6500 | 9586 | 8675 | 51769 | 4500 | 7421 | 5078 | 121531 | 61828 | 28828 | 10636 | 48359 | 17622 | 31156 | 64602 | 93244 | 20752 | 12518 | 23479 | 11351 | 9042 | 64952 | 24692 |
| 6 | MiniOS | 145 | 5002 | 4333 | 5540 | 8517 | 9080 | 6162 | 4482 | 5158 | 2392 | 55976 | 8232 | 7684 | 149937 | 6322 | 2086 | 15502 | 4090 | 3154000 | 38718 | 1279496 | 72625 | 3570 | 18286 | 41875 | 383248 | 5026 | 1968 | 3534 | 3950 | 3976 | 890 | 984 | 1906 | 10437 | 32656 | 5000 | 15664 | 16422 | 7690 | 5868 | 9418 | 11466 | 7018 | 8802 | 13298 | 5288 | 3146 | 3340 | 17528 |
| 7 | MiniOS | 150 | 4990 | 4327 | 7627 | 6350 | 11170 | 5952 | 4511 | 4592 | 3020 | 57633 | 9258 | 9034 | 308187 | 6196 | 2612 | 10638 | 3837 | 2130496 | 31046 | 1871000 | 70750 | 3515 | 11716 | 41094 | 261748 | 5525 | 4093 | 3798 | 3987 | 3917 | 890 | 968 | 1890 | 9875 | 12531 | 3375 | 3734 | 17265 | 8183 | 6098 | 8878 | 20408 | 6474 | 10072 | 7864 | 3928 | 3178 | 3490 | 19276 |
| 8 | 基准内核 | 145 | 49840 | 12378 | 12020 | 11263 | 36860 | 14332 | 11914 | 19992 | 8254 | 132532 | 17710 | 21399 | 2329438 | 131678 | 8175 | 26437 | 4991 | 5502504 | 118765 | 10601496 | 806563 | 21539 | 21406 | 19937 | 1577500 | 5583 | 13922 | 8689 | 6654 | 58950 | 3562 | 7640 | 4656 | 72703 | 23265 | 43093 | 13257 | 82484 | 16614 | 31248 | 58150 | 103946 | 20700 | 16488 | 26150 | 13482 | 8779 | 43624 | 32847 |
| 9 | 基准内核 | 52 | 69024 | 10543 | 9555 | 13040 | 42341 | 11303 | 19849 | 17338 | 7598 | 211592 | 24054 | 30404 | 1965375 | 95442 | 6319 | 22591 | 7913 | 9012000 | 40109 | 8159000 | 225438 | 11640 | 21487 | 36562 | 845000 | 5910 | 4640 | 7605 | 11325 | 76758 | 4406 | 6047 | 11843 | 52328 | 22828 | 33281 | 8804 | 69781 | 17306 | 23520 | 52043 | 99542 | 20594 | 11197 | 16745 | 13817 | 7587 | 71650 | 35860 |
| 10 | MiniOS | 55 | 4940 | 4204 | 5749 | 5562 | 10188 | 4358 | 4629 | 6342 | 2520 | 54580 | 11532 | 7686 | 137188 | 6510 | 2239 | 14257 | 4360 | 2619504 | 27859 | 1143504 | 78750 | 3500 | 10359 | 89375 | 316748 | 5651 | 4172 | 3496 | 3776 | 3860 | 890 | 968 | 1890 | 9781 | 12109 | 3265 | 3636 | 16406 | 7394 | 6640 | 11083 | 12078 | 6066 | 7892 | 10573 | 4754 | 3043 | 3328 | 14920 |

### 工作目录扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 66 | 145542 | 11924 | 15931 | 9476 | 114306 | 16310 | 21530 | 11664 | 5553 | 676888 | 19518 | 20890 | 2454375 | 96640 | 5213 | 108644 | 5179 | 11276000 | 226984 | 8486000 | 323687 | 14718 | 104288 | 54594 | 2514500 | 7618 | 13734 | 6084 | 12438 | 50762 | 2062 | 3109 | 12968 | 135078 | 42593 | 150187 | 8277 | 94890 | 28880 | 26314 | 59384 | 107182 | 18279 | 16235 | 19932 | 10038 | 4400 | 43182 | 29232 |
| 2 | MiniOS | 164 | 6896 | 4766 | 6437 | 6978 | 125496 | 5198 | 8246 | 4853 | 4162 | 212490 | 13375 | 12868 | 622500 | 16511 | 3586 | 72376 | 4209 | 6853000 | 74828 | 4391496 | 130500 | 8953 | 16332 | 60343 | 716500 | 7556 | 4656 | 3984 | 4286 | 4286 | 906 | 1031 | 2031 | 11156 | 14203 | 3765 | 4066 | 17484 | 8568 | 6318 | 8802 | 12729 | 11161 | 14566 | 12761 | 7228 | 4112 | 3602 | 19369 |
| 3 | MiniOS | 61 | 6937 | 4632 | 8423 | 5944 | 133795 | 4946 | 4852 | 4956 | 4272 | 210056 | 10621 | 8748 | 529313 | 16862 | 3554 | 79576 | 4708 | 6217000 | 84578 | 4499000 | 76312 | 3921 | 13912 | 111281 | 502000 | 7503 | 4421 | 3906 | 4256 | 4284 | 890 | 1000 | 1937 | 10593 | 13343 | 3484 | 3976 | 17109 | 8130 | 6352 | 9846 | 17591 | 6463 | 8496 | 10834 | 4033 | 3492 | 4852 | 16044 |
| 4 | 基准内核 | 62 | 129544 | 10764 | 13122 | 9943 | 120141 | 13705 | 12939 | 11485 | 5940 | 630826 | 23514 | 44866 | 2982437 | 105064 | 5099 | 53426 | 6455 | 13969000 | 239250 | 12452000 | 285312 | 28156 | 67242 | 22219 | 3240752 | 7283 | 11843 | 8991 | 11590 | 102084 | 5640 | 6531 | 4750 | 119812 | 36343 | 228062 | 6160 | 53812 | 22354 | 36494 | 57750 | 141956 | 21256 | 20257 | 21524 | 17360 | 7538 | 48660 | 30175 |
| 5 | 基准内核 | 62 | 459601 | 24338 | 89099 | 36944 | 146358 | 19964 | 15190 | 15926 | 6001 | 547927 | 11940 | 11908 | 783250 | 40063 | 1914 | 40926 | 1406 | 2904496 | 70062 | 2957504 | 223500 | 11718 | 41722 | 18312 | 801000 | 2939 | 4547 | 4264 | 5682 | 26429 | 2046 | 2671 | 4718 | 44640 | 21031 | 52171 | 5207 | 28484 | 11736 | 16108 | 29643 | 51446 | 12031 | 9718 | 12468 | 7538 | 3419 | 24723 | 16881 |
| 6 | MiniOS | 60 | 5254 | 4522 | 5550 | 5842 | 20692 | 4678 | 4678 | 4665 | 1826 | 104130 | 8560 | 8033 | 220750 | 5762 | 1630 | 28690 | 2407 | 2476000 | 41750 | 1882496 | 77437 | 4007 | 10190 | 55312 | 324248 | 4765 | 1953 | 3838 | 4459 | 4310 | 906 | 1015 | 1953 | 10625 | 13703 | 3578 | 4011 | 17703 | 8221 | 6283 | 8819 | 11970 | 6683 | 8733 | 17032 | 4764 | 5896 | 5803 | 25210 |
| 7 | MiniOS | 66 | 8919 | 7019 | 8825 | 11236 | 116298 | 6613 | 7604 | 7280 | 2997 | 151958 | 9674 | 9563 | 747500 | 11542 | 2894 | 34675 | 2351 | 5013496 | 90875 | 5193504 | 196688 | 4000 | 69182 | 101875 | 690748 | 5435 | 4515 | 16616 | 18752 | 9866 | 875 | 2093 | 4484 | 31625 | 13109 | 10468 | 4199 | 31515 | 12514 | 6366 | 9475 | 14602 | 6810 | 8442 | 10014 | 4294 | 3278 | 3554 | 18072 |
| 8 | 基准内核 | 58 | 86716 | 6417 | 8654 | 8902 | 66086 | 8780 | 10324 | 12892 | 4674 | 250688 | 12031 | 12565 | 1936312 | 73544 | 3359 | 38459 | 3430 | 5330000 | 108843 | 5925496 | 217000 | 12726 | 54877 | 19375 | 807500 | 3592 | 4609 | 4229 | 5624 | 25450 | 2109 | 2609 | 5218 | 42031 | 21343 | 45843 | 5203 | 25984 | 11620 | 47862 | 143237 | 250130 | 12308 | 9812 | 12522 | 7396 | 3376 | 24756 | 16772 |
| 9 | 基准内核 | 192 | 124978 | 6864 | 7516 | 9942 | 61583 | 8697 | 8682 | 8680 | 3264 | 202938 | 11598 | 11634 | 794250 | 53329 | 3571 | 38778 | 3208 | 3479000 | 104703 | 4624000 | 232000 | 13234 | 41284 | 20062 | 931748 | 5408 | 4796 | 4226 | 5838 | 23091 | 2015 | 2640 | 4765 | 45687 | 22297 | 56484 | 5085 | 28687 | 11512 | 15707 | 29300 | 59171 | 12636 | 10142 | 13296 | 7744 | 3434 | 25243 | 17591 |
| 10 | MiniOS | 60 | 5158 | 4528 | 5606 | 5950 | 19033 | 4826 | 6578 | 9868 | 3509 | 117736 | 8592 | 8222 | 229875 | 7660 | 2062 | 29838 | 2848 | 2700000 | 39093 | 2098000 | 76000 | 3906 | 9714 | 55375 | 322500 | 5158 | 1937 | 3776 | 4128 | 4280 | 906 | 1000 | 1922 | 10593 | 13156 | 3593 | 4183 | 17578 | 8038 | 6040 | 8636 | 11248 | 6538 | 8371 | 7820 | 3964 | 3348 | 3502 | 15326 |

### 工作目录扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 60 | 72923 | 6096 | 7446 | 7892 | 62717 | 8702 | 9048 | 8982 | 4287 | 669734 | 11872 | 12370 | 1005750 | 76001 | 4844 | 35779 | 4374 | 4389496 | 192562 | 3849504 | 216188 | 12953 | 41477 | 20312 | 1177000 | 6626 | 4765 | 4475 | 5750 | 24791 | 2031 | 2625 | 4797 | 44062 | 21609 | 46750 | 5289 | 27218 | 11628 | 16025 | 31522 | 64764 | 12793 | 10234 | 13210 | 7606 | 3512 | 26326 | 17628 |
| 2 | MiniOS | 60 | 5320 | 4662 | 5668 | 6084 | 31962 | 4862 | 4894 | 4871 | 2462 | 214058 | 8762 | 8138 | 364500 | 12739 | 2286 | 29530 | 3372 | 4628496 | 57562 | 2684504 | 76187 | 4054 | 9777 | 75875 | 538500 | 5877 | 1906 | 3775 | 4144 | 4200 | 906 | 1000 | 1906 | 10625 | 13437 | 3890 | 3968 | 17031 | 8184 | 6137 | 8592 | 11532 | 6517 | 8545 | 7895 | 4032 | 3388 | 3519 | 15310 |
| 3 | MiniOS | 63 | 5306 | 4644 | 5794 | 5988 | 17110 | 4839 | 4799 | 4812 | 2580 | 218270 | 8591 | 8086 | 382000 | 11504 | 2354 | 32778 | 3182 | 4522000 | 64515 | 2717000 | 76625 | 3945 | 9766 | 76375 | 534000 | 5613 | 1968 | 3862 | 4255 | 4332 | 922 | 1015 | 1968 | 10828 | 13515 | 3578 | 4058 | 17296 | 8149 | 6186 | 8453 | 11502 | 6660 | 8476 | 8008 | 4044 | 5303 | 7183 | 18416 |
| 4 | 基准内核 | 62 | 71036 | 6150 | 7542 | 7860 | 49914 | 9030 | 9221 | 9048 | 4202 | 489931 | 12688 | 12742 | 1172563 | 87008 | 4201 | 51902 | 5105 | 7310496 | 205515 | 11237504 | 961375 | 42421 | 65728 | 22719 | 3613752 | 8016 | 5687 | 5651 | 8384 | 51198 | 2062 | 2703 | 6093 | 46625 | 31156 | 99297 | 7140 | 40468 | 14895 | 56861 | 47040 | 116541 | 16251 | 11190 | 13658 | 11038 | 4224 | 30928 | 18454 |
| 5 | 基准内核 | 161 | 169251 | 9586 | 11204 | 15840 | 86184 | 17277 | 16524 | 19675 | 4230 | 665710 | 12630 | 12494 | 1177000 | 94627 | 4448 | 59195 | 4826 | 6736000 | 142437 | 7277000 | 230687 | 21257 | 66764 | 20343 | 3113000 | 6731 | 4765 | 4808 | 6342 | 49258 | 2047 | 3734 | 4718 | 46625 | 22859 | 86672 | 5308 | 28047 | 12068 | 16770 | 33041 | 69678 | 15504 | 10515 | 14530 | 8262 | 3557 | 27525 | 19948 |
| 6 | MiniOS | 60 | 5485 | 4700 | 5802 | 6164 | 80742 | 4907 | 4949 | 4942 | 2510 | 257004 | 57556 | 43496 | 917750 | 30403 | 2142 | 11132 | 4077 | 10915000 | 70203 | 5261496 | 81813 | 3961 | 10664 | 84093 | 961252 | 6349 | 1906 | 3808 | 4184 | 4206 | 890 | 968 | 1859 | 10797 | 13765 | 3765 | 4101 | 18625 | 8218 | 6511 | 9136 | 12265 | 7096 | 8630 | 8709 | 4039 | 3666 | 3658 | 18269 |
| 7 | MiniOS | 62 | 5368 | 4830 | 5841 | 5833 | 41888 | 5904 | 4820 | 5469 | 2627 | 207702 | 8616 | 8158 | 458875 | 13891 | 2568 | 47924 | 3466 | 5667000 | 72906 | 3993000 | 76188 | 3984 | 10034 | 76656 | 466248 | 6060 | 1906 | 3778 | 4176 | 4200 | 890 | 984 | 1906 | 10562 | 13187 | 3500 | 3972 | 17500 | 8046 | 6019 | 8788 | 11372 | 6623 | 8613 | 8721 | 4200 | 3410 | 3544 | 15440 |
| 8 | 基准内核 | 61 | 87066 | 6152 | 7588 | 8008 | 66828 | 9066 | 9376 | 9408 | 4424 | 511431 | 11870 | 12034 | 913688 | 71652 | 3683 | 37706 | 4132 | 4541504 | 208609 | 4580496 | 232438 | 12664 | 38408 | 22812 | 1133500 | 6688 | 4781 | 4428 | 5918 | 25672 | 2046 | 2672 | 4812 | 45453 | 20921 | 47031 | 5167 | 26625 | 11692 | 16204 | 31216 | 55008 | 12587 | 10070 | 13028 | 8590 | 3593 | 27593 | 17539 |
| 9 | 基准内核 | 62 | 71032 | 6092 | 7406 | 7859 | 49604 | 8810 | 8792 | 8864 | 4391 | 542880 | 12550 | 12836 | 951875 | 77787 | 3325 | 41590 | 3901 | 4546496 | 208031 | 4619000 | 246625 | 13421 | 36359 | 20406 | 1216752 | 6779 | 4921 | 4690 | 5964 | 24299 | 2062 | 2734 | 4906 | 48312 | 21281 | 67203 | 5695 | 62921 | 11992 | 17706 | 35973 | 64141 | 12825 | 10232 | 13471 | 7808 | 3582 | 29326 | 18069 |
| 10 | MiniOS | 61 | 5293 | 4669 | 5692 | 5972 | 17142 | 4794 | 5424 | 4766 | 2459 | 234369 | 8902 | 8368 | 359937 | 12087 | 2154 | 60766 | 4395 | 11866496 | 81343 | 3180504 | 77687 | 3968 | 10397 | 72875 | 435500 | 5927 | 1906 | 3855 | 4241 | 4277 | 922 | 1015 | 1906 | 10656 | 13531 | 3531 | 4066 | 17281 | 8252 | 6212 | 8668 | 11640 | 6618 | 8500 | 8100 | 4038 | 3452 | 3600 | 15635 |


### 目录流扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 52 | 4866 | 8649 | 4974 | 5259 | 12720 | 9826 | 10247 | 10287 | 1700 | 46658 | 7739 | 7382 | 141000 | 4797 | 1815 | 10858 | 2494 | 1200000 | 26984 | 1020000 | 70000 | 3398 | 8512 | 40625 | 188748 | 3258 | 1843 | 3400 | 3768 | 3836 | 859 | 953 | 1859 | 9453 | 12078 | 3171 | 3582 | 16140 | 7304 | 5692 | 8070 | 10694 | 5982 | 7757 | 7439 | 3639 | 3013 | 3137 | 13920 |

### 目录流扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 50 | 29492 | 5704 | 7013 | 7358 | 19254 | 8410 | 8430 | 8404 | 4353 | 68496 | 11130 | 11162 | 510812 | 33163 | 4322 | 13258 | 3364 | 2878000 | 37640 | 3679504 | 207375 | 11742 | 13398 | 17656 | 572500 | 3481 | 4906 | 4149 | 5490 | 27130 | 2047 | 2593 | 4718 | 39562 | 20296 | 23906 | 5054 | 25265 | 11175 | 15256 | 28304 | 49362 | 11985 | 9494 | 12083 | 7268 | 3408 | 24262 | 16450 |
| 2 | MiniOS | 52 | 4904 | 4265 | 5030 | 5374 | 8562 | 4428 | 4459 | 4412 | 1729 | 46164 | 7667 | 7414 | 135500 | 4811 | 1782 | 11131 | 2489 | 1213000 | 27281 | 1011504 | 70875 | 3461 | 8546 | 40843 | 183500 | 3316 | 1937 | 3540 | 4019 | 4083 | 875 | 1187 | 1875 | 9609 | 12046 | 3203 | 3578 | 16000 | 7356 | 5696 | 8062 | 10724 | 6083 | 7818 | 7443 | 3562 | 3014 | 3198 | 13643 |
| 3 | MiniOS | 53 | 4942 | 4300 | 5538 | 9122 | 8442 | 4285 | 4294 | 4288 | 1659 | 45054 | 7510 | 7286 | 135063 | 4826 | 1745 | 11251 | 2480 | 1169000 | 26140 | 977000 | 69000 | 3500 | 8521 | 39531 | 181500 | 3270 | 1875 | 3390 | 3721 | 3736 | 875 | 968 | 1859 | 9890 | 11906 | 3140 | 3492 | 16000 | 7179 | 5584 | 7852 | 10528 | 5878 | 7643 | 7192 | 3602 | 3008 | 3146 | 13434 |
| 4 | 基准内核 | 51 | 29208 | 5586 | 6908 | 7246 | 19109 | 8087 | 8194 | 8127 | 4400 | 65622 | 11012 | 10940 | 508875 | 32978 | 4354 | 13475 | 3292 | 2804496 | 36875 | 3548504 | 204813 | 11226 | 13446 | 17500 | 586500 | 3497 | 4609 | 4098 | 5461 | 27320 | 1937 | 2531 | 4656 | 40843 | 20078 | 23703 | 4843 | 25406 | 11008 | 15329 | 27725 | 48700 | 11583 | 9423 | 11910 | 7060 | 3330 | 23559 | 16376 |
| 5 | 基准内核 | 50 | 29040 | 5572 | 6808 | 7208 | 19232 | 7998 | 8152 | 8120 | 4257 | 64989 | 10945 | 10862 | 498125 | 32616 | 4249 | 12994 | 3312 | 2933000 | 40515 | 3513504 | 208125 | 11132 | 12665 | 17250 | 544000 | 3507 | 4531 | 4045 | 5442 | 27358 | 2000 | 2546 | 4578 | 38937 | 19750 | 24281 | 4980 | 24812 | 11034 | 15244 | 28394 | 49926 | 11697 | 9480 | 11984 | 7684 | 3333 | 23372 | 16804 |
| 6 | MiniOS | 50 | 4780 | 4158 | 4836 | 5166 | 8280 | 4264 | 4314 | 4303 | 1703 | 45332 | 7601 | 7224 | 134562 | 4724 | 1763 | 10780 | 2484 | 1167000 | 26765 | 990000 | 69250 | 3453 | 8458 | 39250 | 183748 | 3245 | 1843 | 3410 | 3773 | 3826 | 875 | 968 | 1859 | 9625 | 12062 | 3218 | 3574 | 15828 | 7316 | 5600 | 8010 | 10656 | 5943 | 7700 | 7453 | 3586 | 2998 | 3168 | 13570 |
| 7 | MiniOS | 52 | 4856 | 4218 | 4933 | 5360 | 8562 | 4406 | 4345 | 4364 | 1713 | 45854 | 7760 | 7390 | 136063 | 4836 | 1770 | 11095 | 2504 | 1223504 | 27328 | 989504 | 70625 | 3523 | 8642 | 40219 | 186000 | 3380 | 1859 | 3523 | 3882 | 3988 | 922 | 984 | 1922 | 10218 | 12656 | 3375 | 3703 | 16406 | 7466 | 5718 | 7976 | 10708 | 6034 | 7742 | 7518 | 3680 | 3066 | 3196 | 13966 |
| 8 | 基准内核 | 147 | 35236 | 6072 | 7164 | 7735 | 81252 | 30242 | 43414 | 39741 | 21942 | 1074760 | 40901 | 52259 | 8932250 | 537019 | 14644 | 54337 | 14011 | 31862504 | 210046 | 27817000 | 558000 | 14015 | 51206 | 75625 | 5316748 | 9790 | 14437 | 14736 | 18160 | 285736 | 4390 | 6422 | 16984 | 250250 | 103843 | 215500 | 6851 | 119937 | 43690 | 69869 | 236198 | 366548 | 56097 | 28356 | 40822 | 29743 | 9317 | 110381 | 50230 |
| 9 | 基准内核 | 54 | 249072 | 19238 | 24717 | 22416 | 76418 | 20688 | 27069 | 33090 | 16619 | 429974 | 35805 | 41464 | 1846812 | 240020 | 21425 | 41204 | 11356 | 16483496 | 42390 | 23967504 | 977188 | 37945 | 41499 | 19593 | 2669000 | 10944 | 4718 | 9085 | 17164 | 234002 | 4687 | 6406 | 14484 | 237453 | 57609 | 32390 | 13582 | 114312 | 33238 | 56018 | 134314 | 287502 | 45652 | 23496 | 40858 | 19618 | 9134 | 155126 | 45524 |
| 10 | MiniOS | 53 | 12549 | 11756 | 9230 | 10909 | 17674 | 7690 | 11332 | 5755 | 4690 | 89884 | 17261 | 13594 | 461375 | 12339 | 3788 | 26064 | 6033 | 3132496 | 69031 | 2901504 | 204687 | 3640 | 19578 | 110281 | 570500 | 9027 | 5203 | 9188 | 9854 | 11551 | 906 | 1000 | 1906 | 9937 | 34906 | 10109 | 3851 | 17515 | 17695 | 9876 | 16225 | 18162 | 7964 | 18527 | 22229 | 9989 | 3198 | 3896 | 27761 |

### 目录流扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 60 | 212536 | 19782 | 17911 | 22172 | 355120 | 25466 | 30505 | 31317 | 6962 | 718498 | 37154 | 35174 | 4442125 | 191296 | 5201 | 167727 | 6656 | 14731504 | 217953 | 38589000 | 1081687 | 40257 | 239744 | 15250 | 4608252 | 7368 | 16859 | 11130 | 17028 | 117174 | 4406 | 9140 | 21109 | 151593 | 115750 | 506453 | 12277 | 83625 | 31327 | 59710 | 206522 | 319561 | 42476 | 25486 | 46905 | 21818 | 8568 | 116690 | 35467 |
| 2 | MiniOS | 62 | 5864 | 5095 | 5867 | 6078 | 19064 | 4794 | 4796 | 4860 | 3512 | 114736 | 9288 | 8544 | 362687 | 8955 | 2591 | 32616 | 2994 | 2926000 | 46796 | 2915504 | 76875 | 3914 | 10056 | 55031 | 333248 | 5488 | 1922 | 3948 | 4535 | 4348 | 906 | 1000 | 1937 | 10734 | 13593 | 3484 | 4058 | 17203 | 8217 | 6219 | 8740 | 11566 | 6714 | 8582 | 8176 | 4062 | 3361 | 3524 | 15417 |
| 3 | MiniOS | 60 | 5574 | 4800 | 5842 | 6114 | 54267 | 5007 | 5027 | 5096 | 1962 | 108671 | 8834 | 8091 | 220312 | 5830 | 1754 | 34599 | 1903 | 2441000 | 35812 | 1928504 | 78312 | 4000 | 10083 | 53093 | 332500 | 3386 | 1968 | 3822 | 4278 | 4360 | 890 | 1000 | 1922 | 10734 | 13375 | 3531 | 4035 | 17265 | 8252 | 6222 | 8582 | 11392 | 6610 | 8534 | 8034 | 4057 | 3414 | 3589 | 15514 |
| 4 | 基准内核 | 58 | 48970 | 5834 | 7026 | 7824 | 51894 | 9720 | 9433 | 8714 | 2952 | 175618 | 11482 | 11576 | 676187 | 65270 | 2133 | 41271 | 2518 | 5369496 | 121218 | 6652504 | 216625 | 12406 | 69308 | 19031 | 1606000 | 5739 | 4718 | 4320 | 5671 | 40125 | 1968 | 2765 | 4703 | 44515 | 20734 | 102593 | 5144 | 26750 | 13971 | 25058 | 30712 | 53088 | 12035 | 9752 | 12380 | 7306 | 3368 | 25234 | 17589 |
| 5 | 基准内核 | 60 | 43747 | 5770 | 6974 | 7444 | 44672 | 8408 | 8800 | 8721 | 2246 | 155916 | 11466 | 11386 | 622750 | 36162 | 1943 | 40974 | 1585 | 2865496 | 63453 | 3005000 | 214438 | 11898 | 40524 | 18125 | 732000 | 2987 | 4890 | 4161 | 5639 | 26159 | 2218 | 2546 | 4625 | 41781 | 21593 | 50359 | 5164 | 26812 | 11363 | 15498 | 28640 | 50220 | 11899 | 9681 | 12298 | 7414 | 3364 | 24388 | 16778 |
| 6 | MiniOS | 58 | 5076 | 4448 | 5479 | 5605 | 17976 | 4645 | 4630 | 4552 | 1788 | 104441 | 8268 | 7875 | 223188 | 5923 | 1576 | 34214 | 1889 | 2621000 | 36593 | 2005496 | 79688 | 3890 | 10754 | 51969 | 352000 | 3259 | 1906 | 4007 | 4184 | 4348 | 1047 | 1140 | 2078 | 11250 | 13953 | 3500 | 3902 | 16937 | 8101 | 6106 | 8526 | 11275 | 6395 | 8123 | 7725 | 3885 | 3258 | 3392 | 14838 |
| 7 | MiniOS | 58 | 5243 | 4476 | 5595 | 5762 | 20266 | 4910 | 4968 | 4853 | 2798 | 105876 | 8469 | 8071 | 224750 | 5725 | 1594 | 34216 | 1886 | 2450496 | 37047 | 1932000 | 75687 | 3867 | 9542 | 49187 | 315500 | 2998 | 1859 | 3727 | 4172 | 4266 | 890 | 984 | 1890 | 10593 | 13421 | 3484 | 3945 | 17140 | 8032 | 6053 | 8429 | 11276 | 6421 | 8363 | 7857 | 3959 | 3410 | 3540 | 15250 |
| 8 | 基准内核 | 59 | 45304 | 5846 | 7036 | 7422 | 44897 | 8481 | 8624 | 8540 | 2153 | 147378 | 11500 | 11400 | 652875 | 36675 | 1889 | 41010 | 1494 | 3009504 | 70343 | 2957000 | 217312 | 12039 | 40912 | 18531 | 762252 | 2884 | 4578 | 4221 | 5576 | 25848 | 2031 | 2609 | 4765 | 44203 | 21140 | 37062 | 5054 | 26406 | 11204 | 15718 | 29426 | 51404 | 12066 | 9652 | 12374 | 7399 | 3394 | 24522 | 17328 |
| 9 | 基准内核 | 58 | 41932 | 5756 | 6820 | 7218 | 45568 | 8121 | 8313 | 8358 | 1978 | 142294 | 11310 | 11409 | 621938 | 36177 | 1871 | 39759 | 1393 | 2780000 | 65703 | 2813000 | 216875 | 11343 | 39940 | 18125 | 748752 | 2885 | 4500 | 4106 | 5564 | 26715 | 2031 | 2546 | 4609 | 39984 | 20359 | 47375 | 5007 | 26000 | 10947 | 14728 | 27934 | 48884 | 11817 | 9536 | 12076 | 7162 | 3304 | 23754 | 16395 |
| 10 | MiniOS | 61 | 5176 | 4484 | 5643 | 5738 | 19430 | 4706 | 4704 | 4732 | 1788 | 108696 | 8184 | 7728 | 224063 | 5802 | 1522 | 32364 | 1881 | 2466000 | 34703 | 1950000 | 74125 | 3750 | 9316 | 50250 | 311000 | 2992 | 1859 | 3676 | 4125 | 4180 | 875 | 984 | 1828 | 10234 | 12781 | 3375 | 3839 | 16484 | 7783 | 5869 | 8358 | 11020 | 6289 | 8130 | 7584 | 3728 | 3327 | 3373 | 14812 |

### 目录流扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 63 | 75509 | 5804 | 7023 | 7359 | 44495 | 8350 | 8537 | 8430 | 3681 | 540560 | 11422 | 11412 | 848125 | 57220 | 2385 | 26489 | 3362 | 4231000 | 203484 | 3868000 | 221312 | 12093 | 38257 | 17750 | 1045248 | 5754 | 4797 | 4690 | 5768 | 25330 | 1984 | 2578 | 4781 | 44000 | 21125 | 50625 | 5113 | 25703 | 11302 | 15701 | 29772 | 51450 | 11928 | 9656 | 12295 | 7372 | 3387 | 24023 | 16718 |
| 2 | MiniOS | 59 | 5256 | 4592 | 5530 | 5816 | 18885 | 4683 | 4727 | 6233 | 2859 | 199490 | 8385 | 7881 | 352625 | 12354 | 2173 | 34169 | 3208 | 3854000 | 47875 | 2732504 | 75875 | 3929 | 9479 | 76906 | 531248 | 5631 | 1921 | 3877 | 4354 | 4237 | 875 | 984 | 1843 | 10578 | 13312 | 3437 | 3984 | 16922 | 8030 | 6090 | 8526 | 11359 | 6520 | 8346 | 7800 | 3890 | 3360 | 3536 | 15537 |
| 3 | MiniOS | 60 | 6340 | 5892 | 8580 | 9792 | 189566 | 6683 | 5754 | 6056 | 2401 | 214122 | 8548 | 7869 | 375812 | 12575 | 2157 | 34309 | 3216 | 4374504 | 62062 | 2796496 | 76625 | 3890 | 9730 | 74500 | 545748 | 5468 | 1922 | 3762 | 4179 | 4129 | 875 | 968 | 1875 | 10406 | 13078 | 3547 | 3914 | 16875 | 8050 | 6066 | 8536 | 11306 | 6454 | 8224 | 7774 | 3856 | 3308 | 3520 | 15038 |
| 4 | 基准内核 | 60 | 73904 | 5740 | 6824 | 7228 | 46548 | 8250 | 8297 | 8242 | 3768 | 544915 | 11455 | 11590 | 860750 | 67466 | 2386 | 39362 | 3362 | 3983496 | 200062 | 3843000 | 209813 | 13046 | 38448 | 19187 | 1024748 | 5731 | 4765 | 4541 | 5487 | 25974 | 1843 | 2562 | 4578 | 43906 | 19781 | 52593 | 4878 | 26093 | 11008 | 15162 | 28438 | 49108 | 11628 | 9360 | 11936 | 7146 | 3306 | 23650 | 16316 |
| 5 | 基准内核 | 58 | 74673 | 5566 | 6728 | 7203 | 44236 | 8234 | 8394 | 8265 | 3704 | 538520 | 11587 | 11672 | 919187 | 180288 | 5758 | 269438 | 5522 | 57224496 | 499171 | 61822496 | 1208313 | 19687 | 179180 | 12625 | 4530500 | 8061 | 15265 | 11052 | 13762 | 237140 | 4437 | 7312 | 14546 | 171875 | 102281 | 308390 | 14390 | 98890 | 100180 | 188270 | 485854 | 846224 | 38417 | 28194 | 42612 | 21985 | 9962 | 217691 | 60464 |
| 6 | MiniOS | 62 | 5387 | 6261 | 10336 | 14394 | 231011 | 4975 | 11461 | 17013 | 3967 | 335054 | 20039 | 22250 | 2543625 | 16564 | 2228 | 118835 | 4008 | 14036496 | 129312 | 7316000 | 235250 | 9757 | 56515 | 187562 | 1636000 | 6918 | 5797 | 7649 | 9660 | 4824 | 890 | 1000 | 1937 | 10703 | 15328 | 3562 | 4031 | 17156 | 9784 | 22262 | 19308 | 38684 | 7646 | 15234 | 17024 | 10772 | 11362 | 9692 | 25051 |
| 7 | MiniOS | 61 | 5484 | 4554 | 5668 | 5674 | 20156 | 4716 | 4682 | 4710 | 2547 | 201373 | 8430 | 7973 | 329500 | 11068 | 2169 | 34643 | 3406 | 4358496 | 60109 | 2620000 | 75875 | 3836 | 9686 | 83906 | 580748 | 5635 | 1922 | 3852 | 4153 | 4252 | 875 | 953 | 1843 | 10437 | 13343 | 3484 | 3992 | 17000 | 8034 | 6012 | 8482 | 11401 | 6504 | 8360 | 7848 | 3965 | 3368 | 3540 | 15246 |
| 8 | 基准内核 | 62 | 72066 | 6338 | 7291 | 7714 | 48207 | 9116 | 9593 | 9492 | 4096 | 540538 | 11764 | 11708 | 921750 | 59787 | 2367 | 40600 | 3356 | 4064000 | 197421 | 4431000 | 232063 | 12078 | 41292 | 20125 | 1126752 | 6109 | 4750 | 4321 | 5990 | 21622 | 2015 | 2671 | 4859 | 49125 | 23468 | 127812 | 5984 | 30875 | 12368 | 17292 | 33255 | 57540 | 13900 | 11248 | 14024 | 8254 | 3544 | 26796 | 17359 |
| 9 | 基准内核 | 59 | 68512 | 5776 | 6962 | 7371 | 45539 | 8592 | 8778 | 8874 | 4133 | 546307 | 11634 | 11272 | 908500 | 54496 | 2419 | 42518 | 3379 | 4537000 | 207500 | 5681000 | 241000 | 11929 | 41251 | 18625 | 1120252 | 5779 | 4687 | 4164 | 5722 | 25990 | 2015 | 2515 | 4781 | 45218 | 21250 | 52921 | 4992 | 25625 | 11638 | 15936 | 29843 | 52222 | 12437 | 9690 | 12732 | 7872 | 3406 | 24984 | 16726 |
| 10 | MiniOS | 58 | 5146 | 4504 | 5514 | 5734 | 19029 | 4690 | 4646 | 4616 | 2287 | 214684 | 8354 | 7922 | 361750 | 11451 | 1665 | 32867 | 2863 | 4125496 | 62765 | 2701000 | 73688 | 3882 | 9399 | 78156 | 543748 | 5111 | 1812 | 3740 | 4172 | 4386 | 906 | 937 | 1859 | 10281 | 14531 | 3500 | 4191 | 17703 | 7968 | 5999 | 8409 | 11344 | 6494 | 8295 | 7724 | 3940 | 3304 | 3482 | 15054 |


### 文件属性扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 53 | 4770 | 8520 | 4994 | 5248 | 12780 | 9828 | 10142 | 10366 | 1725 | 45641 | 7576 | 7441 | 136062 | 4772 | 1771 | 11479 | 2576 | 1199496 | 26796 | 1011000 | 70063 | 3437 | 8850 | 40187 | 181000 | 3325 | 1890 | 3479 | 3867 | 3875 | 890 | 1000 | 1906 | 9765 | 12031 | 3125 | 3546 | 16125 | 7422 | 5662 | 8088 | 10750 | 6013 | 7750 | 11072 | 3702 | 3096 | 3274 | 13800 |

### 文件属性扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 50 | 29264 | 5562 | 6808 | 7170 | 18304 | 8072 | 8677 | 8264 | 4230 | 65497 | 10868 | 10888 | 497188 | 33909 | 4292 | 12700 | 3276 | 2849000 | 38812 | 3532000 | 212250 | 11867 | 12510 | 17250 | 558752 | 3417 | 4515 | 4288 | 5622 | 27282 | 1937 | 2546 | 4515 | 39375 | 19547 | 23000 | 4855 | 25093 | 10895 | 14740 | 27398 | 48314 | 11603 | 9698 | 11976 | 7145 | 3274 | 23244 | 16308 |
| 2 | MiniOS | 51 | 4736 | 4070 | 4793 | 5106 | 8196 | 4258 | 4239 | 4254 | 1666 | 45257 | 7583 | 7122 | 137688 | 4690 | 1730 | 11202 | 2459 | 1176000 | 26750 | 993000 | 67750 | 3375 | 8629 | 40187 | 181752 | 3215 | 1843 | 3360 | 3643 | 3708 | 843 | 937 | 1797 | 9422 | 11703 | 3156 | 3507 | 15890 | 7160 | 5502 | 8014 | 10486 | 5860 | 7481 | 7180 | 3508 | 2927 | 3077 | 13298 |
| 3 | MiniOS | 52 | 4800 | 4231 | 4940 | 5274 | 8441 | 4349 | 4396 | 4354 | 1720 | 45868 | 7740 | 7428 | 134500 | 4818 | 1792 | 11578 | 2509 | 1194000 | 26968 | 986504 | 71687 | 3468 | 8822 | 39406 | 184248 | 3297 | 1859 | 3462 | 3779 | 3830 | 875 | 937 | 1906 | 9953 | 12281 | 3234 | 3628 | 16359 | 7401 | 5718 | 8136 | 10762 | 6114 | 7716 | 7345 | 3670 | 3013 | 3198 | 13880 |
| 4 | 基准内核 | 50 | 31534 | 5797 | 7012 | 7364 | 19716 | 8320 | 8538 | 8564 | 4415 | 68116 | 11332 | 11283 | 537312 | 31933 | 4410 | 13334 | 3388 | 3062496 | 41484 | 3809000 | 216750 | 11742 | 13432 | 18812 | 605248 | 3559 | 4718 | 4158 | 5562 | 26226 | 1953 | 2546 | 4547 | 40297 | 20234 | 26125 | 4976 | 25937 | 11128 | 15376 | 29006 | 50520 | 11760 | 9566 | 12076 | 7176 | 3382 | 24803 | 16678 |
| 5 | 基准内核 | 52 | 30822 | 5786 | 7019 | 7386 | 19544 | 8444 | 8540 | 8480 | 4440 | 75759 | 11282 | 11221 | 510938 | 34515 | 4476 | 13364 | 3366 | 2958496 | 40578 | 3501504 | 225750 | 11484 | 13290 | 18343 | 567748 | 3533 | 4578 | 4140 | 5669 | 26024 | 1953 | 2562 | 4593 | 43406 | 20312 | 24359 | 5125 | 25187 | 11407 | 16316 | 29732 | 51908 | 12055 | 9690 | 12582 | 7290 | 3402 | 24488 | 17315 |
| 6 | MiniOS | 50 | 4742 | 4102 | 4852 | 5208 | 8246 | 4296 | 4242 | 4264 | 1680 | 45576 | 7574 | 7162 | 133813 | 4731 | 1744 | 10758 | 2466 | 1181000 | 26937 | 993000 | 68625 | 3351 | 8555 | 40218 | 185500 | 3249 | 1875 | 3402 | 3666 | 3787 | 859 | 922 | 1812 | 9562 | 12047 | 3093 | 3507 | 15828 | 7139 | 5556 | 7952 | 10459 | 5836 | 7528 | 7261 | 3658 | 3049 | 3189 | 13390 |
| 7 | MiniOS | 52 | 4873 | 4228 | 4926 | 5388 | 8347 | 4418 | 4375 | 4341 | 1704 | 45372 | 7819 | 7410 | 133688 | 4836 | 1793 | 11457 | 2516 | 1193000 | 26859 | 1014000 | 71188 | 3476 | 9084 | 40906 | 204248 | 3366 | 1828 | 3455 | 3829 | 3892 | 875 | 984 | 1875 | 9734 | 12203 | 3187 | 3613 | 16015 | 7304 | 5672 | 8088 | 10680 | 6038 | 7731 | 7458 | 3732 | 3262 | 3290 | 13836 |
| 8 | 基准内核 | 56 | 30124 | 5810 | 7106 | 7384 | 19684 | 8426 | 8504 | 8508 | 4477 | 74161 | 11444 | 11538 | 533875 | 33281 | 4422 | 13340 | 3346 | 2952000 | 36468 | 3692000 | 212500 | 11820 | 13278 | 17781 | 615500 | 3546 | 4625 | 4186 | 5622 | 25979 | 1953 | 2609 | 4656 | 39984 | 21390 | 25937 | 5031 | 25390 | 11290 | 15596 | 29150 | 52913 | 12374 | 18099 | 27900 | 16516 | 6432 | 25012 | 17216 |
| 9 | 基准内核 | 52 | 30508 | 5758 | 7094 | 7454 | 20330 | 8698 | 8848 | 8730 | 4671 | 68941 | 11549 | 11636 | 547188 | 36350 | 4726 | 14374 | 3494 | 3610000 | 53109 | 4183496 | 230562 | 11906 | 14250 | 18468 | 655748 | 3675 | 4765 | 4264 | 5772 | 25706 | 2000 | 2593 | 4703 | 42890 | 20562 | 26468 | 5199 | 28406 | 11534 | 17206 | 30730 | 53330 | 12307 | 10169 | 12902 | 7569 | 3440 | 27062 | 17398 |
| 10 | MiniOS | 52 | 4967 | 4304 | 5004 | 6006 | 18015 | 4586 | 4526 | 4500 | 1767 | 49321 | 20704 | 12946 | 373125 | 8913 | 3674 | 17301 | 6722 | 3136504 | 27937 | 3123504 | 168625 | 7921 | 20608 | 52281 | 459500 | 8129 | 4218 | 5226 | 4914 | 3804 | 890 | 968 | 1843 | 9703 | 12078 | 3171 | 3683 | 16265 | 7373 | 5772 | 8252 | 10744 | 6071 | 7800 | 7572 | 3670 | 3080 | 3330 | 13965 |

### 文件属性扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 61 | 50012 | 6062 | 7266 | 7697 | 42581 | 8656 | 8824 | 8854 | 3585 | 190570 | 12178 | 12006 | 687687 | 46027 | 2892 | 40591 | 2471 | 3031496 | 85062 | 3155496 | 226312 | 11773 | 41106 | 19656 | 882748 | 4411 | 4687 | 4392 | 5784 | 25922 | 2046 | 2640 | 4781 | 44781 | 20890 | 52484 | 5410 | 27343 | 11728 | 17031 | 31228 | 55828 | 13094 | 9903 | 12888 | 7657 | 3480 | 26354 | 17451 |
| 2 | MiniOS | 61 | 5120 | 4418 | 5506 | 5710 | 18394 | 4587 | 4650 | 4650 | 2717 | 112149 | 8515 | 7938 | 224688 | 7475 | 1699 | 35704 | 2395 | 2622504 | 40062 | 1996504 | 74000 | 3843 | 9794 | 50125 | 330000 | 4643 | 1906 | 3801 | 4073 | 4150 | 890 | 984 | 1953 | 10531 | 12890 | 3375 | 3867 | 17031 | 7915 | 5968 | 8380 | 11132 | 6434 | 8259 | 7728 | 3924 | 3303 | 3483 | 14936 |
| 3 | MiniOS | 60 | 5132 | 4413 | 5416 | 5664 | 19200 | 4626 | 4588 | 4606 | 1849 | 106280 | 8376 | 7848 | 231250 | 7770 | 2023 | 35336 | 2386 | 2657504 | 40750 | 2092496 | 74000 | 3750 | 9665 | 50000 | 342252 | 4683 | 1843 | 3772 | 4130 | 4148 | 859 | 968 | 1843 | 10312 | 13000 | 3375 | 3875 | 16828 | 7832 | 6020 | 8452 | 11108 | 6373 | 8238 | 7682 | 3896 | 3317 | 3476 | 15068 |
| 4 | 基准内核 | 60 | 46905 | 6150 | 7516 | 8024 | 45294 | 8503 | 8828 | 8657 | 2919 | 177911 | 11910 | 11976 | 659687 | 36928 | 2731 | 40876 | 2429 | 3034000 | 88890 | 3092000 | 225000 | 12195 | 40387 | 19343 | 782748 | 4500 | 4672 | 4297 | 5880 | 25199 | 2046 | 2734 | 4797 | 43375 | 21531 | 50656 | 5269 | 26296 | 11666 | 16684 | 30542 | 52316 | 12374 | 9898 | 13119 | 7657 | 3496 | 24868 | 17676 |
| 5 | 基准内核 | 60 | 49480 | 5780 | 6900 | 7411 | 45034 | 8224 | 8373 | 8442 | 2215 | 185836 | 12012 | 12126 | 907687 | 55044 | 2639 | 41008 | 2313 | 3049000 | 76593 | 2989000 | 209813 | 12031 | 40522 | 18750 | 786748 | 3971 | 4656 | 4240 | 5681 | 26189 | 1984 | 2703 | 4687 | 48265 | 23515 | 37953 | 5531 | 28375 | 11235 | 15540 | 29814 | 51725 | 12140 | 9624 | 12452 | 7399 | 3376 | 25099 | 16785 |
| 6 | MiniOS | 60 | 5194 | 4443 | 5510 | 5684 | 18702 | 5086 | 4750 | 4782 | 2630 | 111954 | 8322 | 7898 | 237125 | 7604 | 1935 | 33972 | 2417 | 2549000 | 36609 | 2201000 | 77375 | 3960 | 9730 | 49531 | 342748 | 4150 | 1843 | 3750 | 4114 | 4149 | 859 | 984 | 1875 | 10297 | 14265 | 3515 | 3859 | 17218 | 8042 | 5982 | 8394 | 11140 | 6416 | 8268 | 7678 | 3929 | 3294 | 3435 | 14854 |
| 7 | MiniOS | 62 | 5328 | 4634 | 5624 | 5944 | 20588 | 4877 | 4893 | 4927 | 2401 | 112018 | 8842 | 8316 | 227938 | 6362 | 1669 | 35576 | 2134 | 2521000 | 36922 | 1942504 | 76062 | 3859 | 9948 | 48906 | 313500 | 3134 | 1890 | 3776 | 4218 | 4352 | 906 | 1000 | 1922 | 10875 | 13656 | 3484 | 4043 | 17593 | 8483 | 6424 | 8968 | 11574 | 6644 | 8556 | 8048 | 4007 | 3362 | 3509 | 15394 |
| 8 | 基准内核 | 59 | 49488 | 5639 | 6992 | 7683 | 45042 | 8262 | 8519 | 8422 | 2643 | 175536 | 11279 | 11232 | 661375 | 43391 | 2609 | 36718 | 2053 | 3255504 | 84750 | 3150000 | 216375 | 11336 | 39611 | 18469 | 766752 | 4041 | 4656 | 4347 | 5649 | 26979 | 2000 | 2578 | 4625 | 41296 | 20281 | 50531 | 5046 | 26765 | 11245 | 15053 | 29028 | 51440 | 11986 | 9621 | 12644 | 7411 | 3360 | 24626 | 16587 |
| 9 | 基准内核 | 60 | 51474 | 5830 | 6975 | 7384 | 47765 | 8680 | 8604 | 8576 | 2718 | 178784 | 11528 | 11472 | 792500 | 40494 | 1961 | 42438 | 2350 | 3163496 | 81297 | 3190496 | 211125 | 11750 | 40146 | 18625 | 827000 | 4327 | 4609 | 4168 | 5586 | 26854 | 1984 | 2562 | 4609 | 41875 | 21546 | 49843 | 5054 | 26718 | 11230 | 15595 | 29814 | 51974 | 11835 | 9699 | 12272 | 7314 | 3341 | 24608 | 17217 |
| 10 | MiniOS | 60 | 5167 | 4543 | 5490 | 5766 | 18586 | 4588 | 4584 | 4606 | 2600 | 111778 | 8391 | 7946 | 232437 | 7389 | 2256 | 34129 | 2371 | 2659504 | 40015 | 1947504 | 74750 | 3835 | 9748 | 52187 | 359500 | 4405 | 1875 | 3736 | 4274 | 4234 | 875 | 968 | 1859 | 10359 | 13078 | 3359 | 3875 | 16796 | 7873 | 5928 | 8454 | 11200 | 6433 | 8237 | 7740 | 3884 | 3287 | 3447 | 15466 |

### 文件属性扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 62 | 76204 | 5922 | 7396 | 7634 | 46118 | 8786 | 8757 | 8694 | 4009 | 573582 | 12544 | 12922 | 798562 | 57459 | 2537 | 38702 | 3483 | 3669000 | 179687 | 3914000 | 212813 | 12445 | 38471 | 19906 | 1051752 | 5908 | 4734 | 4308 | 5907 | 20818 | 2000 | 2687 | 5734 | 53250 | 31140 | 40125 | 5195 | 26765 | 11498 | 16532 | 29946 | 53842 | 13846 | 10193 | 15097 | 8000 | 3560 | 31590 | 18099 |
| 2 | MiniOS | 60 | 5192 | 4620 | 5556 | 5736 | 32429 | 4859 | 4932 | 4836 | 2548 | 220179 | 8480 | 8044 | 356125 | 10941 | 1705 | 32566 | 2973 | 3966000 | 61062 | 2502504 | 73563 | 3742 | 9660 | 73656 | 472248 | 5204 | 1843 | 3790 | 4044 | 4076 | 890 | 968 | 1859 | 10375 | 12843 | 3359 | 3914 | 16750 | 7944 | 6024 | 8400 | 11194 | 6460 | 8400 | 7812 | 3933 | 3316 | 3450 | 14881 |
| 3 | MiniOS | 63 | 5244 | 4554 | 5660 | 5890 | 18057 | 4704 | 4767 | 4743 | 2189 | 200242 | 8704 | 8177 | 359062 | 9204 | 1630 | 33960 | 2957 | 4080496 | 60187 | 2470496 | 78937 | 3968 | 9955 | 73937 | 491752 | 5336 | 1906 | 3808 | 4278 | 4250 | 906 | 968 | 1875 | 10671 | 13672 | 3484 | 3945 | 17312 | 8212 | 6116 | 8675 | 11522 | 6586 | 8549 | 8004 | 4045 | 3438 | 3560 | 15458 |
| 4 | 基准内核 | 138 | 65294 | 5659 | 6948 | 7350 | 47924 | 8290 | 8470 | 8442 | 3783 | 511876 | 11363 | 11481 | 780812 | 57210 | 2489 | 7737 | 3559 | 3841504 | 183140 | 3655000 | 217625 | 11539 | 37652 | 18093 | 999248 | 5880 | 4609 | 4168 | 5670 | 24644 | 1937 | 2546 | 4593 | 40859 | 21000 | 49375 | 5160 | 27187 | 11198 | 15574 | 29358 | 50736 | 11942 | 9628 | 12228 | 7354 | 3343 | 23939 | 16648 |
| 5 | 基准内核 | 60 | 65789 | 5724 | 6924 | 7190 | 44098 | 8272 | 8248 | 8279 | 3774 | 513286 | 26018 | 22320 | 961750 | 58231 | 2524 | 37652 | 3340 | 3647504 | 179375 | 3613496 | 211437 | 11492 | 37147 | 17094 | 957752 | 5799 | 4484 | 4549 | 5668 | 25229 | 2062 | 2500 | 4453 | 39687 | 21000 | 49406 | 4976 | 25203 | 10858 | 14815 | 27906 | 48804 | 11658 | 9544 | 11994 | 7172 | 3347 | 23980 | 16493 |
| 6 | MiniOS | 60 | 5263 | 4614 | 5630 | 5798 | 18714 | 4704 | 4704 | 4767 | 2137 | 201547 | 8594 | 8142 | 336875 | 11527 | 1701 | 32096 | 2925 | 4266000 | 60125 | 2607000 | 76688 | 3836 | 9778 | 75218 | 489248 | 5299 | 1859 | 3730 | 4084 | 4129 | 890 | 953 | 1859 | 10640 | 13078 | 3468 | 3878 | 16828 | 8004 | 6000 | 8400 | 11183 | 6494 | 8242 | 8032 | 4070 | 3390 | 3568 | 15284 |
| 7 | MiniOS | 62 | 5187 | 4533 | 5511 | 5934 | 18060 | 4587 | 4634 | 4634 | 2118 | 203487 | 8280 | 7828 | 337437 | 11773 | 1643 | 31950 | 2972 | 3998496 | 60140 | 2527000 | 74875 | 3937 | 9536 | 73500 | 510748 | 5123 | 1890 | 3761 | 4168 | 4150 | 859 | 937 | 1812 | 10250 | 13281 | 3375 | 3867 | 16937 | 7888 | 5960 | 8386 | 11118 | 6295 | 8264 | 7660 | 3849 | 3227 | 3412 | 14843 |
| 8 | 基准内核 | 60 | 65992 | 5656 | 7108 | 7257 | 44428 | 8488 | 8606 | 8474 | 3557 | 507894 | 11235 | 11216 | 778750 | 56581 | 2514 | 40126 | 3369 | 3631000 | 187718 | 3531000 | 209688 | 12132 | 41778 | 18406 | 969248 | 5900 | 4718 | 4229 | 5660 | 25964 | 1937 | 2562 | 4546 | 43093 | 21437 | 47562 | 4968 | 26437 | 11212 | 15336 | 28746 | 49538 | 11743 | 9712 | 12246 | 7361 | 3354 | 24340 | 16880 |
| 9 | 基准内核 | 62 | 68218 | 6106 | 7238 | 7572 | 49128 | 8788 | 8962 | 8849 | 3811 | 532256 | 11590 | 11630 | 820500 | 56813 | 2488 | 40947 | 3529 | 4073504 | 179312 | 3802000 | 234938 | 12171 | 38882 | 19094 | 988500 | 5875 | 4906 | 4708 | 5648 | 25055 | 2015 | 2625 | 4750 | 43156 | 21422 | 50750 | 5382 | 26765 | 11372 | 16804 | 30805 | 55580 | 12292 | 9842 | 12695 | 7694 | 3449 | 25116 | 17214 |
| 10 | MiniOS | 60 | 5302 | 4549 | 5570 | 5864 | 19972 | 4735 | 4674 | 4754 | 2154 | 202289 | 8530 | 8206 | 345875 | 9027 | 1676 | 32009 | 3004 | 4081496 | 60500 | 2484000 | 79063 | 3968 | 10046 | 77031 | 501748 | 5304 | 1843 | 3858 | 4296 | 4198 | 875 | 953 | 1843 | 10984 | 13281 | 3531 | 3921 | 17484 | 8196 | 6131 | 8638 | 11342 | 6560 | 8439 | 7823 | 3982 | 3457 | 3528 | 15406 |


### 向量读写扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 51 | 4664 | 8478 | 4783 | 5248 | 12446 | 9660 | 10118 | 10128 | 1663 | 45611 | 7596 | 7220 | 140062 | 4700 | 1726 | 10615 | 2470 | 1179000 | 26750 | 1001504 | 69563 | 3398 | 8508 | 40094 | 187000 | 3247 | 1843 | 3400 | 3798 | 3800 | 875 | 968 | 1828 | 9718 | 12156 | 3109 | 3535 | 16031 | 7231 | 5365 | 7993 | 10670 | 5878 | 7452 | 7248 | 3576 | 2964 | 3062 | 13328 |

### 向量读写扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 50 | 30423 | 5716 | 7053 | 7320 | 19741 | 8294 | 8392 | 8346 | 4451 | 68890 | 11258 | 11226 | 541250 | 33937 | 4558 | 13725 | 3342 | 3054496 | 39234 | 3724496 | 229250 | 11640 | 13760 | 17750 | 572248 | 3546 | 4609 | 4171 | 5652 | 26230 | 1953 | 2578 | 4656 | 44234 | 20468 | 24187 | 5152 | 25968 | 11306 | 15938 | 29244 | 50882 | 11994 | 9580 | 12395 | 7306 | 3420 | 24370 | 17221 |
| 2 | MiniOS | 52 | 4769 | 4199 | 4896 | 5402 | 8396 | 4370 | 4426 | 4436 | 1713 | 45395 | 7740 | 7396 | 132563 | 4774 | 1787 | 11232 | 2498 | 1204496 | 27359 | 1001504 | 72250 | 3445 | 8724 | 40406 | 183000 | 3280 | 1828 | 3465 | 3847 | 3850 | 890 | 984 | 1875 | 9984 | 12500 | 3281 | 3675 | 16250 | 7355 | 5444 | 7982 | 10628 | 6016 | 7668 | 7492 | 3599 | 3012 | 3174 | 13602 |
| 3 | MiniOS | 52 | 4838 | 4314 | 4959 | 5445 | 8887 | 4496 | 4478 | 4422 | 1714 | 45550 | 7896 | 7382 | 135250 | 4810 | 1791 | 11104 | 2527 | 1205000 | 27453 | 996496 | 72937 | 3546 | 8894 | 40344 | 183248 | 3360 | 1875 | 3540 | 3822 | 3930 | 890 | 984 | 1875 | 10046 | 12281 | 3172 | 3660 | 16656 | 7406 | 5572 | 8172 | 11042 | 6088 | 7896 | 7433 | 3670 | 3090 | 3228 | 13934 |
| 4 | 基准内核 | 52 | 32738 | 5824 | 7032 | 7228 | 19108 | 7998 | 8198 | 8164 | 4268 | 65485 | 10941 | 10918 | 491812 | 32850 | 4218 | 12635 | 3309 | 3005504 | 35312 | 3546000 | 213813 | 11671 | 12720 | 17469 | 575252 | 3469 | 4515 | 4052 | 5466 | 26532 | 1953 | 2546 | 4515 | 39437 | 19609 | 23343 | 5015 | 25359 | 11069 | 15300 | 28490 | 49374 | 11700 | 9511 | 12020 | 7669 | 3311 | 23184 | 16667 |
| 5 | 基准内核 | 50 | 29734 | 5576 | 6858 | 7188 | 18615 | 8110 | 8215 | 8100 | 4215 | 64948 | 10848 | 10896 | 490562 | 32741 | 4233 | 12986 | 3293 | 2794496 | 36765 | 3594000 | 214750 | 11218 | 12933 | 16750 | 579748 | 3444 | 4718 | 4182 | 5497 | 26616 | 1921 | 2531 | 4531 | 40125 | 20218 | 22718 | 4980 | 24468 | 11002 | 15474 | 28704 | 50484 | 11690 | 9558 | 11894 | 8038 | 3364 | 23779 | 16750 |
| 6 | MiniOS | 52 | 4766 | 4272 | 4992 | 5394 | 8380 | 4362 | 4372 | 4376 | 1718 | 45532 | 7808 | 7400 | 131688 | 4797 | 1781 | 10698 | 2526 | 1202496 | 26984 | 989496 | 71812 | 3484 | 8807 | 40875 | 185500 | 3365 | 1797 | 3474 | 3910 | 3924 | 890 | 968 | 1859 | 9875 | 12734 | 3125 | 3636 | 16218 | 7508 | 5460 | 8017 | 10834 | 6133 | 7780 | 7579 | 3626 | 3022 | 3172 | 13964 |
| 7 | MiniOS | 51 | 4706 | 4088 | 4770 | 5296 | 8146 | 4240 | 4274 | 4260 | 1647 | 45277 | 7616 | 7206 | 130688 | 4678 | 1720 | 9675 | 2465 | 1134496 | 26703 | 994504 | 69563 | 3382 | 8435 | 39875 | 191000 | 3209 | 1718 | 3364 | 3903 | 3810 | 875 | 937 | 1828 | 9546 | 12031 | 3125 | 3617 | 16203 | 7179 | 5324 | 7890 | 10525 | 5858 | 7470 | 7309 | 3474 | 2974 | 3091 | 13400 |
| 8 | 基准内核 | 62 | 31222 | 5935 | 7411 | 7512 | 19738 | 8348 | 8510 | 8455 | 4427 | 71726 | 12096 | 11810 | 573375 | 547375 | 20323 | 75678 | 8183 | 6859000 | 43000 | 4121000 | 232438 | 13273 | 14029 | 18531 | 631248 | 3678 | 4937 | 4270 | 5873 | 26518 | 1968 | 2656 | 4797 | 48734 | 22297 | 24843 | 5269 | 26703 | 11518 | 16653 | 29154 | 51568 | 12294 | 9854 | 12710 | 7506 | 3436 | 24904 | 17458 |
| 9 | 基准内核 | 51 | 31368 | 5863 | 7180 | 7504 | 19886 | 8390 | 8524 | 8610 | 4552 | 72936 | 11302 | 11388 | 497687 | 33723 | 4554 | 13639 | 3444 | 3183000 | 48765 | 3519000 | 220500 | 11812 | 13386 | 17656 | 610748 | 3587 | 4703 | 4370 | 5864 | 25588 | 1984 | 2671 | 4718 | 44171 | 20953 | 24187 | 5199 | 26687 | 11601 | 15922 | 30118 | 51006 | 12778 | 9849 | 12308 | 7302 | 3442 | 25072 | 17564 |
| 10 | MiniOS | 57 | 4934 | 4224 | 5102 | 5648 | 8716 | 4628 | 4438 | 4579 | 1748 | 46386 | 8008 | 7588 | 135937 | 4996 | 1858 | 9272 | 2653 | 2079496 | 27828 | 1059000 | 73125 | 3570 | 9378 | 43406 | 198252 | 3852 | 1890 | 4284 | 4834 | 4088 | 906 | 984 | 1890 | 10375 | 12625 | 3234 | 3882 | 17187 | 7874 | 5810 | 22538 | 18320 | 7486 | 10134 | 8297 | 3860 | 3239 | 4132 | 16022 |

### 向量读写扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 59 | 47272 | 6020 | 7154 | 7620 | 45296 | 8682 | 8926 | 8854 | 2144 | 150115 | 11566 | 11527 | 676313 | 44969 | 2782 | 41257 | 2421 | 3480504 | 87671 | 3140504 | 227187 | 12593 | 40592 | 21344 | 794500 | 5262 | 4922 | 4540 | 6176 | 26138 | 1968 | 2578 | 5015 | 45078 | 21640 | 50609 | 5375 | 27375 | 11860 | 16654 | 34112 | 62816 | 13690 | 10354 | 14953 | 10406 | 3744 | 30062 | 17240 |
| 2 | MiniOS | 66 | 5350 | 4686 | 5803 | 6057 | 31892 | 4952 | 5049 | 5027 | 2795 | 147894 | 9188 | 10244 | 1219125 | 15492 | 3310 | 10032 | 4887 | 2605000 | 37812 | 1952000 | 74813 | 3843 | 9828 | 51593 | 431752 | 4507 | 1890 | 3911 | 4336 | 4331 | 906 | 1015 | 1953 | 10781 | 13203 | 3312 | 4043 | 16718 | 8016 | 5718 | 8256 | 11188 | 6428 | 8249 | 7813 | 3912 | 3326 | 3480 | 15136 |
| 3 | MiniOS | 62 | 5276 | 4481 | 5610 | 6358 | 17228 | 4738 | 13619 | 10499 | 4209 | 213187 | 41016 | 25390 | 894625 | 12585 | 3105 | 104814 | 4228 | 7164496 | 94171 | 5033496 | 210188 | 3804 | 85212 | 125594 | 771000 | 6825 | 4156 | 9542 | 7308 | 9786 | 1968 | 2234 | 1906 | 10296 | 13015 | 10140 | 11679 | 91046 | 24306 | 23042 | 35294 | 39186 | 21655 | 13395 | 38608 | 14400 | 17296 | 12102 | 44822 |
| 4 | 基准内核 | 164 | 260474 | 5959 | 7244 | 7704 | 42822 | 8910 | 9030 | 9007 | 3567 | 155006 | 11578 | 11428 | 695563 | 38102 | 1897 | 40553 | 1469 | 2974504 | 70812 | 3254496 | 218812 | 11921 | 25600 | 18406 | 836500 | 3049 | 5031 | 4228 | 5815 | 26072 | 2140 | 2578 | 4953 | 44062 | 22765 | 52343 | 5160 | 25593 | 11616 | 15973 | 29912 | 52614 | 12230 | 9893 | 12647 | 7518 | 3430 | 24727 | 17156 |
| 5 | 基准内核 | 61 | 53320 | 6048 | 7360 | 7729 | 46826 | 8764 | 8862 | 8674 | 2844 | 169393 | 11846 | 11768 | 671625 | 39930 | 1982 | 40690 | 1593 | 3045000 | 71718 | 3007000 | 226875 | 12570 | 40485 | 18531 | 788000 | 3040 | 4984 | 4342 | 5794 | 26039 | 2078 | 2718 | 4859 | 42984 | 21812 | 53484 | 5113 | 27172 | 11397 | 16128 | 29800 | 51540 | 12089 | 9855 | 12638 | 7464 | 3508 | 25219 | 17128 |
| 6 | MiniOS | 61 | 5094 | 4443 | 5632 | 5824 | 20039 | 4640 | 4630 | 4652 | 1767 | 105630 | 8652 | 8130 | 225500 | 5809 | 1534 | 33444 | 1904 | 2445496 | 35640 | 1977000 | 76688 | 3796 | 9790 | 48781 | 319248 | 2978 | 1843 | 3797 | 4168 | 4262 | 890 | 984 | 1843 | 10531 | 13343 | 3312 | 3992 | 16734 | 7997 | 5762 | 8353 | 11120 | 6430 | 8156 | 7766 | 3816 | 3294 | 3420 | 15048 |
| 7 | MiniOS | 180 | 9018 | 5428 | 7556 | 8732 | 52912 | 4893 | 4944 | 5015 | 3012 | 130051 | 21127 | 16574 | 854938 | 14498 | 2977 | 113995 | 4131 | 8778000 | 116343 | 4570000 | 95625 | 9453 | 132384 | 202750 | 1147252 | 7111 | 4312 | 10691 | 13918 | 10708 | 906 | 1000 | 1906 | 10656 | 13390 | 3406 | 4125 | 17140 | 18146 | 8306 | 13675 | 25057 | 12825 | 22202 | 17314 | 16607 | 8096 | 3674 | 27660 |
| 8 | 基准内核 | 208 | 202610 | 16227 | 18770 | 21508 | 45900 | 8482 | 8652 | 8573 | 2096 | 148810 | 11520 | 11423 | 638625 | 36343 | 1899 | 40716 | 1479 | 2925000 | 67656 | 2918000 | 218437 | 11859 | 39868 | 18937 | 789252 | 2913 | 4609 | 4202 | 5569 | 26254 | 2046 | 2593 | 4703 | 47750 | 23812 | 50297 | 5156 | 27547 | 11800 | 16166 | 30792 | 54496 | 12552 | 10016 | 12722 | 7514 | 3464 | 26014 | 18196 |
| 9 | 基准内核 | 61 | 47986 | 5866 | 7295 | 7814 | 46506 | 8850 | 9144 | 8732 | 3322 | 181352 | 11969 | 11722 | 685937 | 47730 | 2735 | 30193 | 2334 | 3376000 | 64125 | 2971000 | 222312 | 11710 | 39671 | 19250 | 852000 | 4840 | 4734 | 4460 | 6092 | 27886 | 2015 | 2640 | 4734 | 43875 | 21906 | 56062 | 5171 | 26937 | 11633 | 15918 | 30624 | 54131 | 12504 | 10102 | 13056 | 7745 | 3452 | 31730 | 18196 |
| 10 | MiniOS | 59 | 5285 | 4574 | 5538 | 5822 | 17792 | 4660 | 4756 | 4726 | 3351 | 209233 | 17596 | 33112 | 941375 | 13351 | 2936 | 121310 | 4214 | 6948000 | 92515 | 5746496 | 205812 | 3820 | 116218 | 126812 | 770252 | 6625 | 4156 | 7554 | 15636 | 13410 | 2734 | 3078 | 4218 | 10218 | 12921 | 3390 | 3964 | 56562 | 26286 | 15571 | 34309 | 89962 | 55214 | 55692 | 15192 | 9766 | 13393 | 3820 | 99466 |

### 向量读写扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 60 | 448668 | 17800 | 51200 | 20199 | 241320 | 11439 | 9510 | 9050 | 4395 | 419252 | 12406 | 21212 | 2480438 | 87238 | 4104 | 52224 | 4616 | 17282496 | 270609 | 6604496 | 216813 | 12460 | 53464 | 19656 | 1562248 | 5987 | 4687 | 4422 | 5660 | 32320 | 2000 | 2609 | 4718 | 46484 | 21859 | 48093 | 5480 | 26921 | 11894 | 16727 | 31521 | 53184 | 12172 | 9719 | 12780 | 7476 | 3425 | 26694 | 17528 |
| 2 | MiniOS | 61 | 5352 | 4598 | 5752 | 6036 | 75820 | 5072 | 4986 | 4974 | 2897 | 247012 | 8868 | 8406 | 521812 | 15538 | 2660 | 52429 | 3233 | 5803496 | 83578 | 3336504 | 78750 | 4109 | 10732 | 101656 | 805000 | 5553 | 1937 | 4014 | 4466 | 4444 | 953 | 1046 | 1890 | 10875 | 14390 | 3734 | 4371 | 18703 | 8213 | 6086 | 8665 | 11628 | 6649 | 8634 | 15073 | 8988 | 6443 | 4729 | 23935 |
| 3 | MiniOS | 61 | 5276 | 4536 | 5779 | 6010 | 20371 | 4781 | 4756 | 4757 | 2443 | 237469 | 9143 | 8090 | 515625 | 14025 | 2997 | 44858 | 3602 | 6224000 | 89578 | 3083504 | 84063 | 4218 | 10553 | 101500 | 634000 | 5816 | 1875 | 3912 | 4326 | 4210 | 921 | 968 | 1875 | 10546 | 13875 | 3593 | 4230 | 18203 | 8439 | 6206 | 8475 | 11110 | 6526 | 8194 | 7858 | 4023 | 3392 | 3548 | 15302 |
| 4 | 基准内核 | 65 | 82655 | 6604 | 7669 | 8751 | 92572 | 9358 | 9024 | 9319 | 4280 | 480278 | 11999 | 12303 | 1205875 | 88588 | 4107 | 57324 | 4008 | 4460000 | 196843 | 4789000 | 238125 | 13578 | 48206 | 20687 | 1304000 | 6374 | 4734 | 4372 | 6089 | 29613 | 2015 | 2703 | 4765 | 45203 | 22000 | 49031 | 5164 | 26922 | 11805 | 16154 | 30401 | 54518 | 29158 | 10478 | 13434 | 7917 | 3818 | 26989 | 18020 |
| 5 | 基准内核 | 60 | 84660 | 5986 | 7202 | 7638 | 66616 | 8588 | 9163 | 9046 | 4375 | 456922 | 11660 | 11812 | 1150500 | 84262 | 4414 | 61814 | 4019 | 4707496 | 185218 | 4482000 | 221187 | 12445 | 36932 | 20437 | 960752 | 6305 | 4734 | 4435 | 5780 | 45010 | 4796 | 6500 | 6750 | 88390 | 35406 | 65312 | 5187 | 26656 | 11551 | 16088 | 30328 | 51263 | 12093 | 9708 | 12318 | 7526 | 3466 | 24955 | 17538 |
| 6 | MiniOS | 64 | 5346 | 4578 | 5756 | 6046 | 98448 | 4922 | 5134 | 5154 | 2729 | 271936 | 9142 | 8606 | 601625 | 13339 | 3285 | 75240 | 3565 | 5462000 | 100531 | 4397000 | 134000 | 9148 | 19610 | 133969 | 809500 | 6092 | 1937 | 3899 | 4338 | 4332 | 953 | 1062 | 1922 | 10578 | 13281 | 3750 | 4054 | 17187 | 8304 | 6085 | 8706 | 12571 | 7026 | 9037 | 8142 | 4280 | 3446 | 3528 | 16026 |
| 7 | MiniOS | 63 | 5255 | 4488 | 5598 | 5838 | 38042 | 14280 | 12180 | 12230 | 2237 | 211080 | 9516 | 8218 | 496438 | 13200 | 2568 | 41278 | 3456 | 4518504 | 58187 | 2765000 | 76062 | 3867 | 9964 | 106187 | 462248 | 6096 | 1875 | 3790 | 4164 | 4186 | 890 | 984 | 1875 | 10312 | 13015 | 3390 | 3976 | 16875 | 7966 | 5800 | 8440 | 11434 | 6491 | 8262 | 7842 | 3932 | 3320 | 3520 | 15086 |
| 8 | 基准内核 | 60 | 148994 | 6716 | 11358 | 9450 | 188612 | 20912 | 18628 | 16898 | 4913 | 587176 | 15221 | 15433 | 3009187 | 83154 | 4384 | 52994 | 4537 | 5172000 | 175718 | 5796504 | 223125 | 11773 | 43084 | 18906 | 1092000 | 6637 | 4781 | 4312 | 5651 | 24506 | 1968 | 2593 | 4750 | 45984 | 21656 | 43234 | 5171 | 26468 | 11269 | 15931 | 29440 | 50624 | 12220 | 9723 | 12645 | 7518 | 3448 | 24858 | 16808 |
| 9 | 基准内核 | 62 | 68519 | 5994 | 7235 | 7716 | 40495 | 8692 | 8850 | 8775 | 4129 | 526544 | 11813 | 11883 | 1004250 | 71263 | 2314 | 43059 | 3314 | 4133000 | 194609 | 3803496 | 225625 | 11789 | 40658 | 18937 | 1143000 | 5826 | 5093 | 4693 | 5680 | 25698 | 2078 | 2609 | 4625 | 46890 | 21593 | 53640 | 5230 | 27265 | 11370 | 15958 | 29954 | 53452 | 12300 | 9812 | 12792 | 7404 | 3455 | 24939 | 17216 |
| 10 | MiniOS | 59 | 5136 | 4419 | 5396 | 5786 | 19841 | 4590 | 4630 | 4622 | 2167 | 209188 | 8487 | 7984 | 372063 | 12399 | 1622 | 34214 | 2891 | 4004496 | 59875 | 2610000 | 75188 | 3726 | 9856 | 81031 | 532500 | 5068 | 1781 | 3694 | 4205 | 4240 | 859 | 1000 | 1828 | 10609 | 12843 | 3265 | 3855 | 16781 | 7753 | 5681 | 8285 | 11066 | 6319 | 8071 | 7756 | 3774 | 3265 | 3346 | 14938 |


### 定位读写扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 53 | 4882 | 8861 | 5022 | 5448 | 13024 | 10070 | 10498 | 10315 | 1756 | 47638 | 7895 | 7604 | 140500 | 4953 | 1852 | 10643 | 2691 | 1236000 | 28546 | 1041000 | 73625 | 3664 | 8932 | 42156 | 197248 | 3446 | 1843 | 3554 | 4084 | 3976 | 906 | 1000 | 1906 | 9984 | 12656 | 3234 | 3675 | 16203 | 7507 | 5752 | 8078 | 10962 | 6168 | 7828 | 7806 | 3732 | 3106 | 3268 | 14080 |

### 定位读写扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 53 | 32922 | 5991 | 7184 | 7533 | 20387 | 8545 | 8624 | 9572 | 4669 | 70163 | 11467 | 11508 | 562125 | 40231 | 4892 | 14897 | 3931 | 3513504 | 41859 | 4757000 | 228750 | 12343 | 14640 | 17625 | 664000 | 3863 | 11484 | 7966 | 10718 | 115340 | 4390 | 7390 | 17375 | 232422 | 159406 | 131171 | 15808 | 143484 | 33250 | 90218 | 235484 | 436097 | 39026 | 26916 | 43919 | 39653 | 6766 | 221802 | 46858 |
| 2 | MiniOS | 54 | 5154 | 4354 | 6126 | 13487 | 40458 | 18671 | 28595 | 12926 | 6851 | 176742 | 23655 | 22545 | 464625 | 15419 | 3312 | 14994 | 3541 | 1844496 | 31968 | 1373504 | 98063 | 3765 | 10628 | 42687 | 219748 | 4204 | 2156 | 3720 | 4357 | 4476 | 890 | 984 | 1890 | 10031 | 12687 | 3547 | 3812 | 16453 | 7829 | 7249 | 8736 | 11350 | 6196 | 8510 | 8213 | 4722 | 3273 | 3292 | 15766 |
| 3 | MiniOS | 144 | 6192 | 5866 | 6238 | 8552 | 22884 | 8016 | 10897 | 7101 | 2088 | 50912 | 8522 | 7680 | 138500 | 5319 | 1935 | 9212 | 2743 | 1193000 | 32875 | 1130496 | 70063 | 3531 | 9414 | 41375 | 185000 | 3513 | 1921 | 3718 | 3975 | 4100 | 859 | 937 | 1797 | 9984 | 15906 | 3140 | 5339 | 16453 | 8102 | 6460 | 8557 | 11524 | 6088 | 8062 | 7520 | 3818 | 3252 | 3203 | 13752 |
| 4 | 基准内核 | 53 | 33734 | 5912 | 7348 | 7624 | 20144 | 8420 | 8830 | 8552 | 4713 | 74764 | 11968 | 11406 | 535625 | 36450 | 4630 | 13838 | 3488 | 3359000 | 41672 | 3926000 | 239812 | 12039 | 13722 | 20312 | 624000 | 3654 | 4734 | 4240 | 5835 | 26628 | 2015 | 2921 | 4687 | 46234 | 20656 | 24843 | 5210 | 27062 | 11667 | 16334 | 30618 | 53082 | 12188 | 9859 | 12674 | 8289 | 3428 | 25458 | 17961 |
| 5 | 基准内核 | 50 | 29808 | 5678 | 6974 | 7326 | 19254 | 8285 | 8488 | 8304 | 4394 | 69335 | 11002 | 11034 | 499500 | 32659 | 4491 | 14058 | 3441 | 3047000 | 41922 | 3853000 | 222812 | 11750 | 14002 | 18844 | 644752 | 3552 | 4687 | 4342 | 5818 | 21602 | 1953 | 2671 | 4812 | 41484 | 21281 | 26359 | 5054 | 25359 | 11563 | 15724 | 29250 | 51454 | 12064 | 9818 | 12472 | 7445 | 3379 | 24306 | 17314 |
| 6 | MiniOS | 54 | 4947 | 4366 | 5174 | 5572 | 8680 | 4501 | 4486 | 4478 | 1760 | 46423 | 7956 | 7637 | 136063 | 4890 | 1837 | 11348 | 2517 | 1206000 | 27609 | 1016000 | 72687 | 3492 | 8832 | 41250 | 183248 | 3371 | 1937 | 3544 | 3985 | 4088 | 890 | 1015 | 1843 | 9984 | 12531 | 3140 | 3808 | 18656 | 7560 | 5578 | 8316 | 10916 | 6093 | 7856 | 7604 | 3757 | 3128 | 3242 | 14048 |
| 7 | MiniOS | 52 | 4870 | 4233 | 5026 | 5510 | 8617 | 4411 | 4454 | 4505 | 1763 | 45698 | 7956 | 7598 | 133875 | 4873 | 1835 | 9862 | 2553 | 1205000 | 27234 | 991504 | 71750 | 3546 | 8838 | 41094 | 183000 | 3350 | 1812 | 3420 | 3862 | 3924 | 890 | 968 | 1843 | 9796 | 12343 | 3218 | 3730 | 16047 | 7409 | 5496 | 8144 | 10618 | 6030 | 7656 | 7537 | 3722 | 3063 | 3218 | 13940 |
| 8 | 基准内核 | 54 | 31566 | 5750 | 7024 | 7331 | 19509 | 8591 | 8644 | 8666 | 4433 | 68846 | 11162 | 11166 | 540312 | 35046 | 4413 | 13110 | 3346 | 2962504 | 39328 | 3491496 | 218625 | 11359 | 14568 | 23375 | 625500 | 3529 | 4625 | 4142 | 5574 | 26184 | 1953 | 2578 | 4625 | 41765 | 21781 | 23671 | 5082 | 25781 | 11127 | 15842 | 29710 | 50821 | 11960 | 9859 | 12796 | 8004 | 3452 | 24762 | 17652 |
| 9 | 基准内核 | 52 | 30319 | 5798 | 7114 | 7393 | 19266 | 8232 | 8426 | 8396 | 4401 | 65914 | 11146 | 11258 | 491500 | 33760 | 4482 | 13319 | 3360 | 2926000 | 38250 | 3454496 | 218187 | 11718 | 13298 | 18062 | 561252 | 3516 | 4593 | 4102 | 5662 | 25698 | 1937 | 2593 | 4609 | 43125 | 21437 | 23281 | 5414 | 26000 | 11508 | 15742 | 30068 | 50866 | 29250 | 10473 | 13510 | 7382 | 3489 | 27606 | 20527 |
| 10 | MiniOS | 53 | 4900 | 4228 | 5045 | 5556 | 10962 | 4346 | 4606 | 4498 | 1752 | 47768 | 8212 | 7884 | 179313 | 5780 | 2214 | 11158 | 3112 | 1397000 | 31593 | 1286000 | 71437 | 3562 | 9445 | 42312 | 257248 | 3704 | 1843 | 3621 | 3965 | 3964 | 906 | 984 | 1875 | 10171 | 12515 | 3468 | 3730 | 16796 | 7694 | 6116 | 8926 | 11691 | 5980 | 7956 | 7890 | 3701 | 3210 | 3184 | 14412 |

### 定位读写扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 58 | 45924 | 6184 | 7354 | 7813 | 45380 | 8398 | 8594 | 9226 | 4182 | 193220 | 11440 | 11434 | 659500 | 41860 | 3006 | 30009 | 2571 | 4131000 | 99046 | 3242504 | 220188 | 11914 | 39753 | 19156 | 803752 | 4512 | 4656 | 4253 | 5705 | 19554 | 2000 | 2625 | 4922 | 45062 | 19922 | 54515 | 5273 | 28390 | 12171 | 17622 | 34738 | 61530 | 12480 | 10130 | 12870 | 7760 | 3554 | 27013 | 17417 |
| 2 | MiniOS | 69 | 13408 | 13502 | 15097 | 15811 | 41048 | 23756 | 9744 | 18234 | 4314 | 239708 | 42676 | 31846 | 971625 | 11785 | 2953 | 103381 | 4574 | 7405504 | 96750 | 4954000 | 211687 | 3859 | 94681 | 122781 | 899000 | 6964 | 4203 | 9110 | 15062 | 9489 | 2000 | 2234 | 4875 | 10515 | 13453 | 10437 | 10550 | 23812 | 18102 | 32592 | 20550 | 26256 | 30378 | 19875 | 32409 | 11554 | 11386 | 8494 | 45633 |
| 3 | MiniOS | 160 | 8667 | 4608 | 5674 | 5929 | 199052 | 8784 | 21921 | 14314 | 3627 | 248674 | 49014 | 22636 | 1030375 | 11636 | 3047 | 102247 | 4367 | 7326496 | 97859 | 4865000 | 188250 | 3843 | 95189 | 122343 | 855752 | 6809 | 4797 | 6717 | 7426 | 6909 | 890 | 984 | 1843 | 10796 | 30187 | 10265 | 6175 | 17125 | 13308 | 10067 | 12492 | 26118 | 19298 | 18150 | 18100 | 10426 | 7532 | 4144 | 35309 |
| 4 | 基准内核 | 185 | 293810 | 19614 | 17584 | 20876 | 209938 | 28736 | 30995 | 27892 | 7599 | 496699 | 12314 | 12362 | 798438 | 59839 | 3158 | 36728 | 2929 | 3732000 | 92625 | 3630000 | 227875 | 11875 | 32664 | 18875 | 755000 | 4859 | 4718 | 4802 | 6972 | 26104 | 2172 | 2968 | 4797 | 48046 | 23000 | 84906 | 5605 | 32390 | 13872 | 16715 | 30364 | 53697 | 13758 | 9922 | 12486 | 7410 | 3501 | 24861 | 17236 |
| 5 | 基准内核 | 62 | 44678 | 5811 | 7070 | 7382 | 42176 | 8401 | 8442 | 8486 | 2156 | 140912 | 11148 | 11136 | 650063 | 37431 | 2007 | 39008 | 1680 | 2895496 | 70515 | 2840000 | 217563 | 11445 | 39597 | 17843 | 775248 | 3351 | 4562 | 4210 | 5706 | 25997 | 1953 | 2640 | 4703 | 43968 | 23015 | 44093 | 5156 | 27437 | 12373 | 15602 | 28996 | 50943 | 12081 | 10042 | 12312 | 7396 | 3383 | 87556 | 42817 |
| 6 | MiniOS | 160 | 13324 | 7385 | 5482 | 5929 | 70086 | 23482 | 14138 | 15108 | 4238 | 233072 | 30813 | 20752 | 922313 | 11243 | 3007 | 60100 | 4359 | 7602000 | 86140 | 5212000 | 261563 | 15437 | 96326 | 133656 | 976000 | 7108 | 4140 | 4056 | 9215 | 11812 | 2000 | 2140 | 4359 | 15703 | 40593 | 10797 | 13914 | 17015 | 15422 | 20861 | 28082 | 56821 | 31772 | 27164 | 20831 | 13580 | 13924 | 14612 | 44719 |
| 7 | MiniOS | 162 | 8453 | 5746 | 13691 | 13640 | 178571 | 18580 | 15938 | 18082 | 4184 | 144580 | 8851 | 8421 | 235813 | 9074 | 2389 | 32517 | 2492 | 2978000 | 39125 | 1982000 | 79063 | 4039 | 10241 | 47531 | 333248 | 4867 | 1890 | 3900 | 4329 | 4352 | 906 | 1015 | 1890 | 10875 | 13484 | 3437 | 4140 | 17484 | 8259 | 5968 | 8642 | 11710 | 6616 | 8631 | 8350 | 13812 | 4752 | 4636 | 15968 |
| 8 | 基准内核 | 62 | 44148 | 5908 | 7117 | 7558 | 43314 | 8588 | 8905 | 8913 | 3178 | 176244 | 11844 | 12074 | 763750 | 48080 | 3129 | 39690 | 2576 | 3529000 | 85625 | 3306000 | 216437 | 12796 | 40293 | 18594 | 872000 | 4721 | 4765 | 4520 | 5800 | 25818 | 2031 | 2640 | 4734 | 43765 | 22859 | 50484 | 5289 | 27156 | 11730 | 16310 | 30604 | 54018 | 14167 | 10450 | 13367 | 7948 | 3458 | 26813 | 19010 |
| 9 | 基准内核 | 58 | 48436 | 5768 | 7202 | 8187 | 47194 | 8532 | 8601 | 9142 | 3541 | 196962 | 12538 | 12152 | 722688 | 50150 | 2266 | 38759 | 2008 | 2979504 | 74812 | 3277496 | 213188 | 11570 | 38089 | 18468 | 771752 | 3583 | 4750 | 4212 | 5640 | 26388 | 1984 | 2578 | 4625 | 42156 | 20828 | 49343 | 5085 | 25672 | 11276 | 15913 | 29408 | 50284 | 12000 | 9686 | 12370 | 7372 | 3388 | 24240 | 17182 |
| 10 | MiniOS | 60 | 5125 | 4434 | 5509 | 5780 | 18254 | 4734 | 4808 | 4804 | 1791 | 103148 | 8406 | 8130 | 270875 | 7683 | 1795 | 32763 | 2054 | 2451504 | 37187 | 1944504 | 78625 | 3843 | 9874 | 48812 | 303000 | 3539 | 1875 | 3928 | 4250 | 4202 | 906 | 1015 | 1906 | 10593 | 13125 | 3265 | 4109 | 17140 | 8194 | 5917 | 8434 | 11268 | 6464 | 8167 | 7790 | 3970 | 3362 | 3512 | 15017 |

### 定位读写扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 59 | 68598 | 5712 | 6850 | 7350 | 46196 | 8449 | 8671 | 8630 | 3914 | 559444 | 11490 | 11472 | 819563 | 61380 | 2763 | 38098 | 3593 | 4066504 | 188125 | 3992504 | 219563 | 12515 | 38045 | 18843 | 1034252 | 6236 | 4687 | 4241 | 5799 | 25296 | 1937 | 2515 | 4703 | 42500 | 21406 | 49406 | 5101 | 26546 | 11506 | 15942 | 29013 | 50999 | 12529 | 9758 | 12554 | 7828 | 3363 | 24162 | 16560 |
| 2 | MiniOS | 66 | 5278 | 4542 | 5665 | 5973 | 19660 | 4719 | 4839 | 4718 | 2238 | 207706 | 8836 | 8320 | 346625 | 9847 | 1884 | 33576 | 3153 | 4103000 | 62437 | 2692000 | 77062 | 3890 | 10098 | 74875 | 531500 | 5532 | 1921 | 3848 | 4274 | 4294 | 922 | 1031 | 1875 | 10890 | 13922 | 3484 | 4039 | 17265 | 8194 | 5870 | 8545 | 11481 | 6589 | 8454 | 8114 | 3974 | 3478 | 3606 | 15742 |
| 3 | MiniOS | 60 | 5304 | 4568 | 5620 | 6008 | 19072 | 4732 | 4864 | 4843 | 2298 | 209394 | 8816 | 8356 | 346750 | 9476 | 2143 | 33071 | 3044 | 4243000 | 61734 | 2709504 | 79188 | 3890 | 10146 | 70781 | 527252 | 5634 | 2015 | 3754 | 4184 | 4256 | 953 | 1000 | 2062 | 11453 | 13359 | 3468 | 4132 | 17203 | 8068 | 5916 | 8587 | 11468 | 6885 | 8958 | 8220 | 4104 | 3438 | 3640 | 16562 |
| 4 | 基准内核 | 60 | 70300 | 5850 | 6952 | 7319 | 47546 | 8192 | 8492 | 8267 | 3838 | 538002 | 11469 | 11457 | 827625 | 60398 | 2665 | 38140 | 3586 | 4051504 | 197562 | 3966000 | 216000 | 11937 | 40550 | 17843 | 1018500 | 5968 | 4703 | 4632 | 5640 | 25016 | 2062 | 2515 | 4906 | 43953 | 20828 | 49484 | 5164 | 25672 | 11218 | 15838 | 28944 | 50876 | 11926 | 9630 | 12520 | 7308 | 3418 | 24472 | 16722 |
| 5 | 基准内核 | 58 | 69122 | 5818 | 7121 | 7454 | 44181 | 8540 | 8752 | 8710 | 3914 | 538992 | 11544 | 11468 | 819563 | 64248 | 2664 | 38688 | 3620 | 3954496 | 207156 | 4109000 | 220000 | 12375 | 39120 | 18969 | 996748 | 6084 | 4500 | 4294 | 6038 | 24936 | 2000 | 2578 | 4625 | 44968 | 22593 | 38109 | 5320 | 27906 | 11936 | 16002 | 29248 | 50259 | 12194 | 9764 | 12736 | 8031 | 3414 | 25028 | 17075 |
| 6 | MiniOS | 60 | 5250 | 4548 | 5644 | 5872 | 17828 | 4678 | 4774 | 4743 | 2181 | 211034 | 8600 | 8076 | 334375 | 11564 | 1771 | 31788 | 1592 | 2761496 | 60734 | 2780000 | 76312 | 3921 | 10022 | 76719 | 536000 | 5475 | 1859 | 3844 | 4191 | 4248 | 890 | 953 | 1843 | 10359 | 13297 | 3437 | 3949 | 17078 | 8024 | 5812 | 8371 | 11360 | 6459 | 8184 | 7942 | 3998 | 3326 | 3568 | 15149 |
| 7 | MiniOS | 60 | 5181 | 4494 | 5546 | 5948 | 17547 | 4645 | 4618 | 4658 | 2202 | 212270 | 8512 | 8081 | 346625 | 10076 | 1849 | 33090 | 3024 | 4437504 | 61609 | 2553000 | 77063 | 4062 | 9952 | 75687 | 524500 | 5464 | 1843 | 3839 | 4166 | 4254 | 859 | 968 | 1843 | 10562 | 13156 | 3281 | 3996 | 16609 | 7907 | 5773 | 8326 | 11142 | 6482 | 8232 | 7946 | 3972 | 3378 | 3566 | 15294 |
| 8 | 基准内核 | 59 | 68352 | 5861 | 7086 | 7346 | 53366 | 9202 | 8508 | 8466 | 3914 | 538345 | 11288 | 11363 | 820313 | 60566 | 2919 | 32642 | 3575 | 4225504 | 193500 | 3790000 | 217062 | 12789 | 38614 | 18906 | 1041252 | 6050 | 4703 | 4392 | 5702 | 25254 | 1968 | 2656 | 4625 | 42078 | 21156 | 51125 | 5105 | 26593 | 11484 | 15509 | 28774 | 50503 | 12152 | 9909 | 12429 | 7359 | 3440 | 24347 | 16880 |
| 9 | 基准内核 | 60 | 71019 | 6045 | 7126 | 7569 | 43068 | 8428 | 8912 | 8719 | 3593 | 539444 | 11526 | 11607 | 820562 | 61276 | 2742 | 39630 | 3522 | 4149496 | 191843 | 4034000 | 226188 | 12070 | 38934 | 20500 | 1054000 | 6019 | 4828 | 4350 | 6044 | 25494 | 2031 | 2609 | 4984 | 45156 | 21859 | 50875 | 5265 | 25984 | 11694 | 16784 | 30414 | 53448 | 12494 | 10014 | 12912 | 7580 | 3476 | 25218 | 17406 |
| 10 | MiniOS | 60 | 6562 | 6664 | 8208 | 7194 | 24190 | 5578 | 5206 | 6122 | 2640 | 219162 | 10225 | 8816 | 358375 | 11365 | 2267 | 38136 | 3468 | 5099496 | 69890 | 3264000 | 77875 | 5140 | 10630 | 77156 | 570748 | 5818 | 1890 | 3934 | 4758 | 4348 | 906 | 1312 | 2156 | 10843 | 14625 | 3609 | 3949 | 18359 | 8219 | 5855 | 8799 | 12106 | 6852 | 8851 | 8351 | 3939 | 3410 | 3610 | 16310 |


### 存储扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 52 | 4898 | 8464 | 5030 | 5463 | 12617 | 9685 | 10054 | 10034 | 1743 | 45334 | 7919 | 7669 | 132500 | 4814 | 1753 | 11201 | 2631 | 1177000 | 26687 | 995504 | 74312 | 3507 | 8713 | 39937 | 179748 | 3274 | 1859 | 3614 | 3656 | 3926 | 922 | 968 | 1843 | 9922 | 13625 | 3265 | 3613 | 16078 | 7176 | 5657 | 8148 | 10920 | 5864 | 7644 | 7176 | 3588 | 3030 | 3204 | 13890 |

### 存储扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 50 | 29529 | 5576 | 6879 | 7306 | 18466 | 8163 | 8234 | 8245 | 4244 | 66678 | 11142 | 11220 | 492313 | 34398 | 4420 | 14582 | 3542 | 3636000 | 37781 | 3871000 | 217813 | 11601 | 44355 | 57562 | 5769748 | 12267 | 19156 | 10828 | 16371 | 114325 | 4578 | 8984 | 17781 | 528609 | 64859 | 105296 | 14789 | 98312 | 34322 | 108967 | 231390 | 477561 | 68477 | 24389 | 70101 | 23660 | 8458 | 245272 | 66744 |
| 2 | MiniOS | 52 | 4982 | 4246 | 5104 | 5504 | 8476 | 4398 | 4384 | 4372 | 1752 | 45582 | 7998 | 7790 | 138562 | 5060 | 1759 | 8910 | 2624 | 2446000 | 64875 | 1871496 | 144562 | 8351 | 15198 | 106968 | 421752 | 7815 | 4187 | 6569 | 3740 | 3898 | 906 | 953 | 1828 | 9890 | 12343 | 3140 | 3691 | 16093 | 10812 | 10978 | 11456 | 18160 | 6076 | 7935 | 7374 | 3762 | 3134 | 3270 | 14465 |
| 3 | MiniOS | 52 | 5030 | 4360 | 5194 | 5608 | 8735 | 4533 | 4471 | 4484 | 1807 | 46158 | 8534 | 17080 | 133625 | 5110 | 1817 | 10934 | 2626 | 1232496 | 27390 | 977504 | 76188 | 3789 | 9318 | 40531 | 182252 | 3417 | 1875 | 3676 | 3805 | 3920 | 906 | 937 | 1875 | 9843 | 12609 | 3125 | 3742 | 16078 | 7348 | 5792 | 8580 | 11422 | 6332 | 8047 | 7439 | 3739 | 3185 | 3262 | 14732 |
| 4 | 基准内核 | 50 | 29212 | 5545 | 6852 | 7312 | 18768 | 8179 | 8446 | 8323 | 4382 | 67307 | 10912 | 10842 | 518312 | 32128 | 4233 | 13098 | 3286 | 2981496 | 37421 | 3623496 | 207187 | 11250 | 12875 | 17593 | 574248 | 3466 | 4937 | 4080 | 5456 | 27222 | 1937 | 2500 | 4531 | 39812 | 20562 | 22578 | 4843 | 24343 | 10852 | 14920 | 27997 | 49242 | 11623 | 9498 | 11802 | 7094 | 3328 | 23092 | 16418 |
| 5 | 基准内核 | 51 | 30924 | 5761 | 7091 | 7391 | 19710 | 8286 | 8445 | 8470 | 4439 | 69042 | 11224 | 11220 | 501750 | 33193 | 4376 | 13258 | 3368 | 3142504 | 40515 | 3715000 | 217500 | 11804 | 13120 | 17062 | 579000 | 3504 | 4703 | 4088 | 5594 | 26372 | 2015 | 2562 | 4656 | 40734 | 19875 | 23390 | 5023 | 25078 | 11185 | 15473 | 29340 | 50096 | 11818 | 9710 | 12191 | 7272 | 3416 | 24509 | 16731 |
| 6 | MiniOS | 52 | 5022 | 4325 | 5322 | 5658 | 8581 | 4385 | 4383 | 4392 | 1773 | 45096 | 8060 | 7592 | 135187 | 4888 | 1782 | 11517 | 2603 | 1219000 | 26515 | 974000 | 73750 | 3570 | 8860 | 39500 | 180248 | 3321 | 1890 | 3628 | 3688 | 3859 | 906 | 968 | 1859 | 9578 | 12359 | 3109 | 3660 | 16046 | 7256 | 5584 | 8317 | 11075 | 6014 | 7680 | 7318 | 3676 | 3100 | 3220 | 14176 |
| 7 | MiniOS | 52 | 5048 | 4451 | 5488 | 5692 | 8634 | 4478 | 4470 | 4474 | 1783 | 45435 | 8231 | 7886 | 133000 | 5021 | 1782 | 11482 | 2621 | 1235504 | 27156 | 990000 | 74938 | 3617 | 8949 | 39812 | 183000 | 3382 | 1906 | 3724 | 3691 | 3952 | 921 | 953 | 1843 | 9734 | 12453 | 3093 | 3636 | 16000 | 7164 | 5614 | 8261 | 11047 | 5951 | 7734 | 7252 | 3724 | 3094 | 3286 | 14300 |
| 8 | 基准内核 | 51 | 29540 | 5586 | 6808 | 7202 | 19041 | 8161 | 8195 | 8210 | 4353 | 67002 | 11034 | 10976 | 504250 | 32944 | 4270 | 13048 | 3283 | 2812000 | 37187 | 3528504 | 215750 | 11796 | 13013 | 16656 | 554752 | 3434 | 4562 | 4075 | 5504 | 27045 | 1921 | 2547 | 4578 | 41265 | 20703 | 23562 | 5011 | 24718 | 11502 | 15406 | 29020 | 50298 | 11760 | 9462 | 12029 | 7985 | 3330 | 23047 | 16837 |
| 9 | 基准内核 | 52 | 30495 | 5765 | 7084 | 7472 | 19653 | 8667 | 8762 | 8884 | 4533 | 67980 | 11434 | 11304 | 522688 | 36260 | 4478 | 14009 | 3407 | 3358496 | 39593 | 3647496 | 216375 | 11437 | 13398 | 17906 | 612248 | 3568 | 4796 | 4176 | 5728 | 26518 | 2031 | 2578 | 4671 | 43953 | 20578 | 25921 | 5144 | 26109 | 11524 | 15652 | 29338 | 52334 | 12142 | 9826 | 12479 | 7331 | 3430 | 24889 | 17232 |
| 10 | MiniOS | 51 | 4802 | 4208 | 5162 | 5428 | 8380 | 4321 | 4333 | 4322 | 1727 | 44539 | 8111 | 7692 | 134063 | 4841 | 1731 | 11229 | 2577 | 1204504 | 26672 | 952504 | 73812 | 3500 | 8706 | 39812 | 184248 | 3256 | 1828 | 3548 | 3656 | 3920 | 890 | 984 | 1859 | 9625 | 12328 | 3171 | 3710 | 15859 | 7180 | 5584 | 8190 | 10934 | 5886 | 7584 | 7104 | 3644 | 3082 | 3235 | 13938 |

### 存储扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 58 | 43472 | 5788 | 7008 | 7324 | 45562 | 8272 | 8478 | 8454 | 2177 | 140504 | 11267 | 11258 | 618000 | 36218 | 1886 | 40343 | 1556 | 2801000 | 65578 | 2866000 | 214562 | 11554 | 40285 | 18656 | 717748 | 2915 | 4625 | 4169 | 5695 | 26222 | 1968 | 2531 | 4687 | 40140 | 20031 | 49484 | 5097 | 26359 | 11270 | 15541 | 28512 | 49232 | 11871 | 9788 | 12224 | 7251 | 3423 | 23840 | 16870 |
| 2 | MiniOS | 59 | 5225 | 4635 | 5674 | 5986 | 19710 | 4738 | 4660 | 4696 | 1779 | 104136 | 8818 | 8196 | 218313 | 5709 | 1538 | 34440 | 1869 | 2438496 | 37093 | 1912496 | 80563 | 3843 | 10313 | 54906 | 326252 | 3198 | 1953 | 3905 | 4092 | 4199 | 921 | 968 | 1859 | 10296 | 13297 | 3328 | 4035 | 16687 | 7910 | 5944 | 8592 | 11668 | 6534 | 8442 | 8161 | 4166 | 3502 | 3668 | 16296 |
| 3 | MiniOS | 60 | 5403 | 4592 | 5724 | 6112 | 54546 | 4908 | 4911 | 4934 | 2340 | 104074 | 8690 | 8224 | 245375 | 8487 | 2069 | 30366 | 2720 | 2528496 | 39843 | 1916504 | 78938 | 3835 | 19722 | 128281 | 809752 | 6782 | 4218 | 6232 | 10352 | 18006 | 922 | 984 | 1875 | 32375 | 78672 | 3468 | 3984 | 16890 | 22262 | 11830 | 20494 | 41741 | 28488 | 35376 | 33548 | 14572 | 9649 | 10530 | 41316 |
| 4 | 基准内核 | 164 | 406909 | 17636 | 18664 | 21649 | 254357 | 27634 | 29739 | 32352 | 7697 | 557370 | 37765 | 35289 | 4179375 | 218990 | 7035 | 124202 | 6218 | 22558496 | 364359 | 19376496 | 959750 | 33343 | 166188 | 11562 | 3696500 | 5872 | 15984 | 13678 | 16944 | 84572 | 1984 | 2578 | 4625 | 46265 | 22640 | 46703 | 5187 | 29546 | 11458 | 15485 | 28956 | 50932 | 11994 | 9561 | 12348 | 7308 | 3412 | 24522 | 16610 |
| 5 | 基准内核 | 60 | 51574 | 5936 | 7182 | 7600 | 45022 | 8555 | 8698 | 8614 | 2936 | 189217 | 12458 | 12334 | 896750 | 42158 | 2745 | 33740 | 1639 | 2950496 | 69687 | 2950504 | 215812 | 11445 | 40770 | 18875 | 809000 | 4359 | 4984 | 4276 | 5818 | 26104 | 2047 | 2625 | 4765 | 42828 | 21422 | 49875 | 5125 | 27218 | 11498 | 15952 | 29354 | 52060 | 12300 | 9819 | 12703 | 7534 | 3487 | 25480 | 17238 |
| 6 | MiniOS | 61 | 5382 | 4640 | 5833 | 6215 | 21131 | 4778 | 4766 | 4794 | 2566 | 111965 | 9080 | 8573 | 235063 | 7700 | 2175 | 34885 | 2677 | 2635000 | 38015 | 1991496 | 81187 | 4000 | 10260 | 49812 | 345000 | 4701 | 1953 | 3954 | 4162 | 4310 | 937 | 1000 | 1906 | 10718 | 13687 | 3343 | 4054 | 16906 | 8168 | 6053 | 8758 | 11847 | 6560 | 8480 | 8054 | 4100 | 3472 | 3620 | 15830 |
| 7 | MiniOS | 60 | 5243 | 4609 | 5740 | 5972 | 19988 | 4740 | 4788 | 4749 | 2692 | 110876 | 8738 | 8358 | 239062 | 7875 | 2955 | 34924 | 2458 | 2803000 | 38531 | 1949496 | 79313 | 3898 | 9994 | 48656 | 355000 | 4681 | 1890 | 3914 | 4122 | 4248 | 921 | 984 | 1859 | 10546 | 13500 | 3343 | 3996 | 16953 | 8076 | 6004 | 8652 | 11564 | 6551 | 8434 | 8019 | 4086 | 3438 | 3549 | 15668 |
| 8 | 基准内核 | 60 | 52206 | 5728 | 6937 | 7415 | 44332 | 8045 | 8480 | 8458 | 3496 | 241879 | 13620 | 18546 | 1002938 | 51586 | 2704 | 31884 | 3952 | 10487000 | 180250 | 18217496 | 870875 | 21671 | 128816 | 43562 | 2341248 | 6209 | 6359 | 10577 | 27480 | 288198 | 7531 | 8672 | 14953 | 167093 | 56656 | 258406 | 15351 | 116125 | 37590 | 54538 | 112543 | 71422 | 12343 | 10494 | 13997 | 7878 | 3498 | 27610 | 17108 |
| 9 | 基准内核 | 62 | 51972 | 7333 | 8078 | 9299 | 77798 | 10171 | 10052 | 9790 | 3866 | 208790 | 12393 | 11986 | 851375 | 43023 | 3513 | 47516 | 2571 | 3291504 | 91609 | 3218496 | 225000 | 12320 | 22555 | 18843 | 843000 | 4404 | 4718 | 4506 | 6490 | 25986 | 1984 | 2640 | 4859 | 44531 | 23546 | 51734 | 5164 | 26890 | 11544 | 16279 | 31220 | 52902 | 12323 | 9920 | 12822 | 7596 | 3521 | 25734 | 18098 |
| 10 | MiniOS | 70 | 5802 | 4965 | 6216 | 6484 | 20720 | 5100 | 5440 | 5309 | 3202 | 114365 | 8842 | 8743 | 264187 | 9604 | 2556 | 41493 | 3418 | 3390496 | 50937 | 2247000 | 81000 | 3945 | 10384 | 57187 | 464500 | 6241 | 1859 | 4104 | 4157 | 4262 | 1437 | 968 | 1859 | 10562 | 13625 | 3343 | 4070 | 17531 | 8484 | 6134 | 9638 | 12250 | 6882 | 8722 | 8168 | 4052 | 3434 | 3620 | 15965 |

### 存储扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 | 描述符副本 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 62 | 79588 | 5964 | 7374 | 7671 | 50246 | 8742 | 9200 | 8964 | 3692 | 507282 | 11611 | 11590 | 853125 | 57378 | 2361 | 14024 | 3495 | 4531504 | 181156 | 3965504 | 225687 | 11664 | 49412 | 23406 | 1296748 | 7583 | 13093 | 6099 | 6250 | 28238 | 2015 | 2625 | 4734 | 51531 | 22203 | 53437 | 5292 | 42625 | 15116 | 30390 | 33830 | 65795 | 13470 | 11024 | 14092 | 8206 | 3614 | 25920 | 18116 |
| 2 | MiniOS | 60 | 5799 | 4958 | 5785 | 6132 | 17532 | 5123 | 5184 | 4814 | 2570 | 215455 | 10121 | 8308 | 380875 | 11607 | 2624 | 35176 | 3228 | 4377504 | 64422 | 3316504 | 81250 | 4054 | 35242 | 82593 | 556748 | 5526 | 1875 | 4040 | 4065 | 4315 | 921 | 968 | 1859 | 10265 | 13328 | 3968 | 4171 | 17375 | 9122 | 6074 | 9576 | 17242 | 9188 | 9786 | 11145 | 4924 | 3986 | 3642 | 15758 |
| 3 | MiniOS | 70 | 5672 | 4870 | 6059 | 6371 | 17872 | 4953 | 5055 | 5055 | 2570 | 216011 | 10823 | 9333 | 407500 | 12284 | 2340 | 34639 | 3332 | 4347504 | 62000 | 2518000 | 80062 | 3921 | 10640 | 77000 | 509248 | 5576 | 1937 | 4048 | 4284 | 4324 | 953 | 1000 | 1921 | 11015 | 13750 | 3625 | 4214 | 18047 | 8585 | 6150 | 9216 | 11804 | 6621 | 8529 | 8160 | 4094 | 3499 | 3644 | 15890 |
| 4 | 基准内核 | 60 | 71358 | 5960 | 7221 | 7869 | 47657 | 8540 | 8790 | 8630 | 4073 | 542680 | 41404 | 36463 | 1349875 | 79014 | 3432 | 32115 | 3784 | 5261000 | 171359 | 3715504 | 229563 | 11929 | 29517 | 19656 | 1018500 | 6507 | 4765 | 4378 | 5873 | 25626 | 2093 | 2656 | 4812 | 45672 | 22172 | 50703 | 5199 | 27172 | 11694 | 16486 | 30830 | 53656 | 12492 | 9886 | 12825 | 7874 | 3498 | 25992 | 17260 |
| 5 | 基准内核 | 58 | 72877 | 5872 | 7044 | 7392 | 52120 | 8538 | 8430 | 8495 | 4100 | 549898 | 11219 | 11293 | 852500 | 61603 | 3170 | 40808 | 3779 | 4048000 | 198765 | 4072000 | 211312 | 11742 | 41260 | 18625 | 1030248 | 6403 | 4750 | 4348 | 5756 | 25902 | 2031 | 2562 | 4750 | 42000 | 21250 | 51484 | 5164 | 26312 | 11204 | 15570 | 29142 | 50680 | 12122 | 9656 | 12252 | 7350 | 3404 | 23954 | 16878 |
| 6 | MiniOS | 59 | 5303 | 4565 | 5674 | 5920 | 36183 | 4852 | 4836 | 4792 | 2271 | 212013 | 8646 | 8264 | 358562 | 12267 | 2124 | 34520 | 3205 | 4319000 | 63109 | 2519496 | 79938 | 3828 | 9912 | 77062 | 517752 | 5464 | 1875 | 3918 | 4034 | 4191 | 922 | 953 | 1843 | 10328 | 13296 | 3312 | 3918 | 16797 | 7904 | 5908 | 8690 | 11667 | 6443 | 8299 | 7918 | 4036 | 3426 | 3524 | 15456 |
| 7 | MiniOS | 60 | 5294 | 4614 | 5683 | 5958 | 18680 | 4657 | 4624 | 4672 | 2338 | 210207 | 8654 | 8255 | 336500 | 12221 | 2190 | 34191 | 3238 | 4381000 | 61265 | 2666496 | 78625 | 3804 | 9834 | 76250 | 559500 | 5495 | 1812 | 3868 | 4014 | 4140 | 890 | 953 | 1828 | 10406 | 13093 | 3343 | 3968 | 16718 | 7961 | 5924 | 8570 | 11459 | 6392 | 8282 | 7878 | 4070 | 3414 | 3524 | 15418 |
| 8 | 基准内核 | 61 | 70719 | 6028 | 7240 | 7644 | 50385 | 8850 | 8696 | 8660 | 4134 | 567983 | 11761 | 11993 | 911938 | 61888 | 3283 | 38564 | 3799 | 4149496 | 197390 | 4076000 | 220813 | 13086 | 41552 | 18875 | 1078500 | 6408 | 4890 | 4445 | 5841 | 25871 | 2015 | 2672 | 4781 | 43187 | 22000 | 51843 | 5242 | 26578 | 11584 | 16163 | 30080 | 52157 | 12256 | 9906 | 12740 | 7536 | 3462 | 25093 | 17320 |
| 9 | 基准内核 | 66 | 71648 | 5984 | 7074 | 7506 | 48965 | 8860 | 8826 | 8826 | 4123 | 551256 | 11624 | 11602 | 925500 | 62958 | 3295 | 41120 | 4514 | 4376504 | 200297 | 3951504 | 232750 | 13132 | 41102 | 19937 | 1105748 | 6355 | 4750 | 4262 | 5922 | 26107 | 2109 | 2609 | 4734 | 44000 | 21625 | 50672 | 5242 | 28671 | 11640 | 16234 | 29996 | 52293 | 12474 | 9840 | 13134 | 8034 | 3454 | 25802 | 17147 |
| 10 | MiniOS | 80 | 5284 | 4578 | 5686 | 6018 | 18450 | 4704 | 4742 | 4748 | 2340 | 208053 | 8775 | 8660 | 348063 | 13831 | 2853 | 31148 | 3469 | 4830496 | 59078 | 2790000 | 79000 | 4023 | 10520 | 84656 | 596500 | 5486 | 1859 | 3918 | 4056 | 4182 | 906 | 937 | 1812 | 10437 | 13359 | 3265 | 3902 | 16796 | 7977 | 6004 | 8584 | 11591 | 6494 | 8298 | 7956 | 4044 | 3402 | 3546 | 15574 |


### 描述符扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 52 | 5080 | 9010 | 5220 | 5556 | 13064 | 10310 | 10786 | 10712 | 1747 | 45540 | 7950 | 7676 | 134875 | 4984 | 1750 | 11774 | 2568 | 1208504 | 26656 | 1007504 | 73000 | 3460 | 8881 | 40312 | 182252 | 3323 | 1843 | 3569 | 3624 | 3938 | 890 | 1047 | 1890 | 9578 | 12172 | 3093 | 3687 | 15968 | 7240 | 5716 | 8328 | 10947 | 5996 | 7652 | 7316 | 3596 | 3033 | 3138 |

### 描述符扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 51 | 29902 | 5730 | 6954 | 7458 | 18650 | 8239 | 8382 | 8256 | 4407 | 68897 | 11274 | 11404 | 538750 | 33737 | 4261 | 12964 | 3347 | 2865000 | 35593 | 3467496 | 212125 | 11296 | 12877 | 17062 | 550248 | 3520 | 4562 | 4126 | 5524 | 26336 | 1921 | 2484 | 4765 | 40984 | 21750 | 22968 | 5343 | 26140 | 11168 | 15126 | 28708 | 50452 | 11656 | 9650 | 12112 | 7816 | 3406 | 23964 |
| 2 | MiniOS | 50 | 4944 | 4360 | 5232 | 5574 | 8452 | 4434 | 4472 | 4467 | 1805 | 45363 | 8315 | 7913 | 132875 | 4948 | 1815 | 11959 | 2578 | 1220496 | 27031 | 985496 | 75250 | 3562 | 9218 | 40187 | 181500 | 3387 | 1859 | 3664 | 3714 | 4026 | 921 | 968 | 1890 | 9812 | 12468 | 3187 | 3714 | 15922 | 7344 | 5770 | 8537 | 11106 | 6104 | 7868 | 7458 | 3606 | 3126 | 3265 |
| 3 | MiniOS | 52 | 4936 | 4368 | 5214 | 5604 | 8546 | 4467 | 4475 | 4472 | 1792 | 45970 | 8300 | 7920 | 133000 | 5047 | 1841 | 12116 | 2587 | 1209000 | 26890 | 998496 | 74188 | 3539 | 9203 | 40562 | 182748 | 3390 | 1843 | 3734 | 3758 | 3980 | 922 | 984 | 1906 | 9922 | 12547 | 3203 | 3714 | 15890 | 7306 | 5814 | 8642 | 11344 | 6199 | 7952 | 7618 | 3618 | 3193 | 3284 |
| 4 | 基准内核 | 54 | 29166 | 5606 | 6756 | 7293 | 18776 | 8308 | 8312 | 8212 | 4232 | 65237 | 10980 | 10976 | 513063 | 33420 | 4169 | 12949 | 3259 | 2849496 | 40015 | 3731504 | 302188 | 11687 | 13129 | 17625 | 591500 | 3477 | 4531 | 4021 | 5368 | 27366 | 2093 | 2468 | 4468 | 40218 | 19390 | 21562 | 4996 | 25140 | 10817 | 14769 | 28582 | 48862 | 11608 | 9328 | 11883 | 7040 | 3329 | 23912 |
| 5 | 基准内核 | 53 | 30092 | 5705 | 6954 | 7287 | 18732 | 8282 | 8330 | 8313 | 4298 | 68116 | 11141 | 11090 | 506313 | 34638 | 4372 | 13478 | 3339 | 3010496 | 35828 | 3465504 | 208875 | 11523 | 12940 | 17593 | 535000 | 3513 | 4640 | 4148 | 5561 | 26450 | 1984 | 2578 | 4734 | 40875 | 20937 | 24421 | 5156 | 25671 | 11244 | 15400 | 27977 | 48794 | 11782 | 9503 | 12012 | 7086 | 3412 | 23178 |
| 6 | MiniOS | 52 | 4838 | 4286 | 5106 | 5422 | 8268 | 4372 | 4398 | 4397 | 1735 | 44705 | 7957 | 7572 | 130625 | 4833 | 1738 | 11560 | 2529 | 1179000 | 26531 | 967000 | 73000 | 3500 | 8926 | 39500 | 177500 | 3297 | 1812 | 3578 | 3623 | 3950 | 890 | 953 | 1843 | 9562 | 12000 | 3140 | 3605 | 15797 | 7164 | 5586 | 8270 | 10841 | 5914 | 7616 | 7208 | 3590 | 3081 | 3182 |
| 7 | MiniOS | 53 | 5104 | 4350 | 5285 | 5510 | 8440 | 4384 | 4442 | 4414 | 1750 | 44932 | 8230 | 7844 | 133062 | 4979 | 1789 | 9406 | 2639 | 1167504 | 32921 | 985504 | 74688 | 3585 | 9310 | 40968 | 182748 | 3425 | 1906 | 3673 | 3720 | 3979 | 937 | 1015 | 1937 | 10265 | 35828 | 11546 | 14488 | 73140 | 26050 | 20730 | 16648 | 29649 | 21564 | 25368 | 19163 | 9715 | 9018 | 9280 |
| 8 | 基准内核 | 388 | 397348 | 19346 | 20174 | 22820 | 120306 | 32473 | 31872 | 31375 | 20610 | 139490 | 11406 | 11459 | 540562 | 35346 | 4490 | 13596 | 3442 | 3832504 | 41984 | 3833000 | 216188 | 11914 | 13624 | 20937 | 592748 | 3572 | 4718 | 4172 | 5720 | 25214 | 2031 | 2640 | 4812 | 42593 | 20218 | 23515 | 5089 | 25359 | 11242 | 15942 | 29406 | 51956 | 12062 | 9698 | 12212 | 8081 | 3514 | 24908 |
| 9 | 基准内核 | 52 | 31392 | 5779 | 7318 | 7926 | 21362 | 9435 | 9346 | 9254 | 4755 | 71364 | 12284 | 11578 | 491625 | 31455 | 4423 | 13607 | 3408 | 3104000 | 37562 | 3666000 | 216813 | 11812 | 13868 | 20656 | 610252 | 3596 | 4718 | 4214 | 5700 | 26481 | 2000 | 2609 | 4781 | 41421 | 20843 | 26609 | 5168 | 25484 | 11543 | 15742 | 29664 | 51108 | 12344 | 9924 | 12771 | 7467 | 3486 | 24353 |
| 10 | MiniOS | 52 | 4946 | 4260 | 5027 | 5490 | 8398 | 4396 | 4431 | 4376 | 1759 | 45648 | 8040 | 7705 | 134187 | 4985 | 1763 | 11658 | 2574 | 1220496 | 27406 | 1002504 | 74312 | 3507 | 9078 | 39625 | 186000 | 3349 | 1875 | 3664 | 3686 | 4053 | 890 | 937 | 1812 | 9828 | 12297 | 3125 | 3691 | 16015 | 7183 | 5624 | 8428 | 11070 | 6068 | 7800 | 7280 | 3646 | 3116 | 3214 |

### 描述符扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 62 | 50344 | 5914 | 7185 | 7640 | 46592 | 8928 | 8778 | 8699 | 2898 | 176516 | 11988 | 11982 | 681500 | 44176 | 2707 | 41368 | 1473 | 2940000 | 66609 | 2978496 | 221313 | 11812 | 39142 | 19875 | 899252 | 3230 | 5000 | 4516 | 5970 | 27454 | 2125 | 2734 | 4906 | 47734 | 22500 | 53125 | 5394 | 27312 | 11654 | 16152 | 29921 | 52746 | 12488 | 9950 | 12794 | 7552 | 3500 | 25233 |
| 2 | MiniOS | 66 | 5290 | 4604 | 5836 | 6108 | 20234 | 4848 | 4846 | 4844 | 1846 | 106748 | 9004 | 8626 | 247875 | 7482 | 1659 | 35262 | 1914 | 2511496 | 38546 | 2006496 | 79937 | 3851 | 10328 | 53125 | 308000 | 3133 | 1906 | 4052 | 4118 | 4393 | 922 | 984 | 1890 | 11234 | 13843 | 3390 | 4039 | 17265 | 8250 | 6163 | 8846 | 11650 | 6528 | 8452 | 8150 | 4020 | 3470 | 3616 |
| 3 | MiniOS | 59 | 5442 | 4784 | 5906 | 6080 | 20646 | 4869 | 4858 | 4920 | 1833 | 107157 | 9123 | 8582 | 231500 | 6040 | 1734 | 30126 | 1819 | 2670000 | 36359 | 1924496 | 79750 | 3867 | 10281 | 48687 | 314500 | 4666 | 1906 | 4064 | 4162 | 4430 | 953 | 1093 | 1906 | 11062 | 13359 | 3484 | 3964 | 17375 | 8035 | 6095 | 8860 | 11572 | 6644 | 8604 | 8242 | 4034 | 3472 | 3528 |
| 4 | 基准内核 | 62 | 50778 | 6018 | 7348 | 7594 | 40854 | 8716 | 8966 | 8892 | 2227 | 215226 | 11963 | 11960 | 643187 | 37791 | 1989 | 35214 | 1537 | 3250000 | 72484 | 3008496 | 224750 | 12523 | 41310 | 20406 | 880000 | 3090 | 4687 | 4236 | 5740 | 26490 | 2250 | 2765 | 4781 | 48422 | 21562 | 52593 | 5234 | 26953 | 11458 | 16041 | 30178 | 52762 | 12346 | 9914 | 12672 | 7422 | 3458 | 24772 |
| 5 | 基准内核 | 60 | 43266 | 5844 | 7110 | 7562 | 45070 | 8648 | 8995 | 8699 | 2094 | 150438 | 11557 | 11456 | 646250 | 36692 | 1882 | 41672 | 1524 | 3086000 | 69750 | 2927496 | 218500 | 11586 | 41391 | 18625 | 757248 | 2942 | 4640 | 4198 | 5698 | 26494 | 2046 | 2562 | 4656 | 43812 | 22671 | 49921 | 5230 | 26140 | 11978 | 16146 | 29678 | 51744 | 12040 | 9608 | 12390 | 7300 | 3381 | 24438 |
| 6 | MiniOS | 60 | 5447 | 4600 | 5657 | 5824 | 19754 | 4751 | 5754 | 9846 | 1792 | 105100 | 8468 | 8176 | 215063 | 5807 | 1605 | 34827 | 1554 | 2434000 | 37906 | 1901000 | 77000 | 3812 | 9942 | 48906 | 310500 | 3042 | 1890 | 3914 | 3982 | 4270 | 906 | 968 | 1875 | 10484 | 13046 | 3343 | 3929 | 16500 | 7744 | 5959 | 8788 | 11314 | 6446 | 8369 | 7834 | 3856 | 3364 | 3520 |
| 7 | MiniOS | 59 | 5246 | 4678 | 5698 | 6014 | 22208 | 4744 | 4870 | 4844 | 1828 | 106150 | 8800 | 8402 | 218125 | 5824 | 1655 | 35012 | 1857 | 2499000 | 37218 | 1911504 | 82188 | 3960 | 10172 | 48125 | 305748 | 3069 | 1937 | 3928 | 4046 | 4432 | 937 | 1000 | 1906 | 10672 | 13562 | 3390 | 3937 | 16656 | 7849 | 6238 | 8742 | 11560 | 6550 | 8549 | 8026 | 3961 | 3384 | 3503 |
| 8 | 基准内核 | 59 | 49577 | 6098 | 8302 | 9322 | 76786 | 8572 | 8770 | 9463 | 2346 | 197548 | 12656 | 12628 | 727312 | 52718 | 3657 | 40824 | 4601 | 6247496 | 91046 | 6491000 | 251938 | 13601 | 49670 | 20000 | 915500 | 6139 | 5375 | 4386 | 5798 | 27448 | 1984 | 2578 | 4765 | 47484 | 25750 | 50187 | 5347 | 31015 | 11346 | 15821 | 30090 | 63300 | 14887 | 10572 | 12596 | 7540 | 3709 | 26378 |
| 9 | 基准内核 | 63 | 52350 | 6630 | 7229 | 7615 | 47388 | 9156 | 9126 | 9757 | 3287 | 190160 | 12883 | 12164 | 687687 | 51905 | 3435 | 41148 | 2699 | 4100496 | 84562 | 3920504 | 236438 | 13312 | 41572 | 19344 | 864500 | 4638 | 5718 | 5252 | 6332 | 27322 | 2250 | 2890 | 5265 | 46781 | 22828 | 50672 | 5332 | 26890 | 12426 | 17902 | 32825 | 55582 | 13398 | 10108 | 13076 | 7596 | 3528 | 25851 |
| 10 | MiniOS | 62 | 5481 | 4750 | 5941 | 6238 | 21964 | 5548 | 5484 | 4927 | 2110 | 150805 | 15070 | 16058 | 402938 | 10853 | 2615 | 35860 | 3092 | 2550000 | 42875 | 2038000 | 81188 | 3953 | 10836 | 58906 | 323500 | 4991 | 1890 | 4046 | 4129 | 4500 | 937 | 953 | 1890 | 11765 | 13546 | 3484 | 4363 | 17453 | 8750 | 6481 | 9499 | 12571 | 7310 | 9294 | 8379 | 4170 | 3640 | 4060 |

### 描述符扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 | 文件锁 | 进程权重 | 内存锁 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 62 | 83587 | 6116 | 7522 | 7831 | 53034 | 9530 | 9761 | 9660 | 4266 | 625884 | 12372 | 12510 | 905687 | 70001 | 3266 | 42494 | 4188 | 4393496 | 186218 | 4153504 | 223250 | 12921 | 41104 | 19375 | 981000 | 6210 | 4875 | 4546 | 6448 | 27023 | 2015 | 2656 | 4843 | 45046 | 22734 | 52672 | 5281 | 27656 | 13038 | 17680 | 30780 | 53296 | 13285 | 10238 | 13813 | 8244 | 3614 | 26050 |
| 2 | MiniOS | 68 | 5362 | 4774 | 5778 | 6048 | 19362 | 4718 | 4728 | 4740 | 2349 | 215316 | 8838 | 8504 | 386500 | 10354 | 2370 | 34261 | 3324 | 4859000 | 66156 | 2923000 | 79375 | 3882 | 10041 | 78562 | 501500 | 5720 | 1906 | 4056 | 3975 | 4246 | 922 | 968 | 1859 | 10437 | 13078 | 3281 | 3957 | 16703 | 8225 | 6140 | 8702 | 12402 | 6844 | 8444 | 7932 | 3924 | 3390 | 3491 |
| 3 | MiniOS | 61 | 5262 | 4720 | 5815 | 6331 | 19363 | 4727 | 4724 | 4751 | 2355 | 215012 | 9049 | 8962 | 359500 | 11534 | 2168 | 34797 | 2840 | 4426000 | 67187 | 2887000 | 78812 | 3882 | 10324 | 78469 | 556500 | 5456 | 1921 | 4024 | 4330 | 4316 | 921 | 968 | 1890 | 10562 | 13297 | 3390 | 3992 | 16625 | 7938 | 6054 | 8668 | 11810 | 6948 | 8788 | 8087 | 3869 | 3364 | 3526 |
| 4 | 基准内核 | 69 | 71493 | 6098 | 8205 | 8676 | 45210 | 8803 | 8662 | 8580 | 4136 | 608023 | 11858 | 12159 | 1043563 | 68819 | 3171 | 38280 | 4634 | 4805000 | 272468 | 5682000 | 213437 | 11937 | 40677 | 20125 | 1251500 | 5937 | 4672 | 4298 | 6011 | 19676 | 2000 | 2625 | 4625 | 43406 | 21500 | 35765 | 5132 | 26578 | 11328 | 16104 | 30697 | 51986 | 12334 | 9685 | 12344 | 7363 | 3352 | 23924 |
| 5 | 基准内核 | 61 | 94148 | 6014 | 7230 | 7838 | 48948 | 8672 | 8856 | 8748 | 3883 | 608256 | 11440 | 11472 | 908000 | 57896 | 2339 | 40241 | 3487 | 3956504 | 207062 | 3707496 | 217687 | 11890 | 40925 | 18625 | 1034500 | 5962 | 4656 | 4198 | 5713 | 25925 | 2015 | 2562 | 4609 | 138218 | 28781 | 50578 | 5152 | 26203 | 11270 | 15574 | 30329 | 52666 | 12099 | 9746 | 12516 | 7362 | 3430 | 24230 |
| 6 | MiniOS | 60 | 5172 | 4506 | 5647 | 5801 | 18696 | 4638 | 4658 | 4672 | 2179 | 205312 | 8591 | 8228 | 341500 | 11893 | 1690 | 34106 | 2959 | 4144504 | 63172 | 2536000 | 76375 | 3773 | 9946 | 73187 | 501752 | 5283 | 1859 | 3946 | 3922 | 4201 | 906 | 984 | 1843 | 10437 | 13031 | 3359 | 3921 | 16500 | 7707 | 5960 | 8551 | 11264 | 6412 | 8320 | 7817 | 3902 | 3378 | 3503 |
| 7 | MiniOS | 58 | 5179 | 4558 | 5690 | 5922 | 18537 | 4800 | 4805 | 4844 | 2181 | 207614 | 8782 | 8394 | 344000 | 9222 | 1654 | 34232 | 2883 | 4249000 | 62515 | 2584000 | 78000 | 3882 | 9954 | 75656 | 499500 | 5219 | 1859 | 3946 | 3947 | 4236 | 890 | 937 | 1797 | 10437 | 13172 | 3375 | 3960 | 16547 | 7850 | 6034 | 8715 | 11527 | 6647 | 8350 | 7936 | 3889 | 3364 | 3488 |
| 8 | 基准内核 | 59 | 67806 | 5628 | 6867 | 7278 | 44752 | 8185 | 8236 | 8214 | 3815 | 536042 | 11198 | 11232 | 821875 | 57655 | 2513 | 38100 | 3604 | 4041000 | 190578 | 3705496 | 213375 | 11703 | 41005 | 18187 | 964500 | 5708 | 4547 | 4838 | 5874 | 22396 | 1953 | 2703 | 4546 | 42515 | 21984 | 51343 | 4945 | 25750 | 11244 | 15284 | 28023 | 48982 | 11748 | 9450 | 11983 | 7217 | 3356 | 23452 |
| 9 | 基准内核 | 58 | 69831 | 5644 | 6846 | 7299 | 45221 | 8167 | 8302 | 8238 | 3686 | 504384 | 11196 | 11330 | 801687 | 53537 | 2481 | 25283 | 3267 | 3691496 | 161625 | 3673504 | 208938 | 12453 | 39985 | 18437 | 1040000 | 5567 | 4625 | 4224 | 5510 | 26084 | 1953 | 2500 | 4484 | 41672 | 20156 | 52109 | 4914 | 26234 | 11014 | 15010 | 28570 | 49244 | 11628 | 9438 | 11958 | 7332 | 3287 | 23742 |
| 10 | MiniOS | 59 | 5169 | 4513 | 5596 | 5866 | 19681 | 4650 | 4666 | 4644 | 2107 | 202662 | 8620 | 8324 | 340313 | 11765 | 1661 | 34342 | 2809 | 4276504 | 63437 | 2589504 | 77062 | 3750 | 10012 | 76656 | 504748 | 5061 | 1812 | 3933 | 3910 | 4237 | 906 | 937 | 1828 | 10640 | 13125 | 3390 | 3972 | 16422 | 7853 | 6011 | 8579 | 11322 | 6366 | 8324 | 7838 | 3859 | 3385 | 3486 |


### 资源限制扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 55 | 4405 | 8570 | 5286 | 5404 | 12822 | 9807 | 10228 | 10227 | 1780 | 48288 | 8006 | 7470 | 130250 | 4749 | 1851 | 10640 | 2592 | 1228496 | 28625 | 1013504 | 74125 | 3632 | 8951 | 40625 | 179500 | 3328 | 1921 | 3652 | 4093 | 3907 | 875 | 968 | 1906 | 9609 | 12218 | 3187 | 3546 | 16515 | 7849 | 5622 | 8148 | 10834 | 5869 | 7478 | 7896 |

### 资源限制扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 56 | 30040 | 5680 | 6980 | 7291 | 19618 | 8348 | 8424 | 8434 | 4430 | 66402 | 11158 | 11170 | 548250 | 33303 | 4455 | 13286 | 3319 | 3272000 | 39781 | 3863496 | 220125 | 11765 | 14348 | 20531 | 705248 | 3511 | 4562 | 4069 | 5478 | 27016 | 2672 | 2750 | 4671 | 41172 | 19906 | 22843 | 4996 | 25812 | 11068 | 15460 | 28382 | 49917 | 11943 | 9674 | 12074 |
| 2 | MiniOS | 54 | 4417 | 4224 | 4989 | 5405 | 8396 | 4282 | 4298 | 4284 | 1781 | 47358 | 8103 | 7566 | 133625 | 4765 | 1818 | 10496 | 2581 | 1214496 | 28984 | 1003504 | 72625 | 3609 | 8904 | 41062 | 182748 | 3338 | 1968 | 3567 | 4030 | 3866 | 890 | 984 | 1906 | 9484 | 12078 | 3187 | 3617 | 16484 | 7871 | 5626 | 8274 | 10928 | 5880 | 7628 | 7946 |
| 3 | MiniOS | 54 | 4312 | 4140 | 4966 | 5168 | 8248 | 4282 | 4255 | 4260 | 1728 | 47028 | 7778 | 7373 | 130000 | 4629 | 1730 | 9845 | 2553 | 1208000 | 27125 | 986000 | 71125 | 3445 | 8696 | 40531 | 181252 | 3251 | 1859 | 3546 | 3947 | 3879 | 859 | 1000 | 1890 | 9406 | 11890 | 3187 | 3496 | 16031 | 7624 | 5532 | 8080 | 10799 | 5786 | 7420 | 7629 |
| 4 | 基准内核 | 55 | 30994 | 5743 | 7044 | 7370 | 19752 | 8326 | 8431 | 8462 | 4434 | 66868 | 11215 | 11110 | 513938 | 33183 | 4460 | 13196 | 3320 | 2920000 | 39671 | 3615504 | 218063 | 11796 | 13254 | 18000 | 569000 | 3540 | 4640 | 4144 | 5622 | 26451 | 2015 | 2547 | 4625 | 42859 | 20609 | 23875 | 4996 | 26015 | 11230 | 15482 | 29090 | 50412 | 11960 | 9614 | 12212 |
| 5 | 基准内核 | 55 | 30036 | 5684 | 6985 | 7300 | 19460 | 8298 | 8461 | 8370 | 4540 | 70712 | 11166 | 11228 | 515938 | 34380 | 4435 | 13314 | 3359 | 3049000 | 42515 | 3639000 | 218000 | 12117 | 13363 | 17875 | 555000 | 3555 | 5078 | 4449 | 6018 | 27160 | 1984 | 2593 | 4609 | 43265 | 21406 | 23625 | 5148 | 25453 | 11334 | 15734 | 29298 | 50940 | 11909 | 9706 | 12659 |
| 6 | MiniOS | 54 | 4370 | 4136 | 4855 | 5258 | 8234 | 4230 | 4253 | 4252 | 1717 | 47589 | 7873 | 7395 | 131312 | 4666 | 1739 | 10818 | 2557 | 1217496 | 27859 | 994000 | 72750 | 3546 | 8842 | 39812 | 181248 | 3278 | 1922 | 3540 | 3971 | 3853 | 875 | 984 | 1859 | 9297 | 11890 | 3140 | 3488 | 15953 | 7611 | 5470 | 7944 | 10512 | 5758 | 7352 | 7754 |
| 7 | MiniOS | 55 | 4448 | 4196 | 4958 | 5393 | 8404 | 4366 | 4325 | 4337 | 1778 | 46794 | 8041 | 7644 | 132750 | 4771 | 1805 | 10971 | 2586 | 1206000 | 28281 | 999504 | 72562 | 3539 | 8939 | 40437 | 178248 | 3334 | 1859 | 3577 | 4056 | 3976 | 890 | 1000 | 1937 | 9734 | 12265 | 3234 | 3617 | 16421 | 7811 | 5612 | 8126 | 10913 | 5956 | 7546 | 7930 |
| 8 | 基准内核 | 55 | 30855 | 5818 | 7176 | 7448 | 21527 | 8349 | 8504 | 8403 | 4525 | 68922 | 11353 | 11260 | 498688 | 33720 | 4448 | 13373 | 3357 | 2995000 | 38625 | 3529496 | 220875 | 11726 | 13344 | 19219 | 579752 | 3546 | 4625 | 4138 | 5802 | 26412 | 1968 | 2578 | 4687 | 41875 | 20781 | 23843 | 5187 | 26640 | 11560 | 16000 | 29906 | 52525 | 12022 | 9774 | 12782 |
| 9 | 基准内核 | 56 | 30613 | 5852 | 7006 | 7366 | 19674 | 8448 | 8562 | 8522 | 4541 | 69045 | 11380 | 11456 | 604500 | 35169 | 4657 | 14304 | 3422 | 3109496 | 40906 | 3971504 | 227500 | 11718 | 13634 | 19531 | 577500 | 3589 | 4656 | 4179 | 5742 | 26747 | 2000 | 2593 | 4656 | 41312 | 21187 | 23343 | 5289 | 25812 | 11490 | 15948 | 30018 | 51953 | 12108 | 9856 | 12452 |
| 10 | MiniOS | 55 | 4474 | 4114 | 4958 | 5288 | 8321 | 4249 | 4244 | 4280 | 1748 | 47134 | 7926 | 7460 | 133813 | 4767 | 1754 | 8710 | 2579 | 1228000 | 27531 | 994504 | 72438 | 3500 | 8858 | 40906 | 180252 | 3294 | 1859 | 3665 | 4222 | 3818 | 859 | 968 | 1875 | 9593 | 12109 | 3156 | 3492 | 16000 | 7707 | 5531 | 8048 | 10766 | 5762 | 7436 | 7885 |

### 资源限制扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 66 | 50530 | 5913 | 7156 | 8027 | 48130 | 8579 | 8690 | 8741 | 2842 | 146324 | 11606 | 11801 | 643250 | 37534 | 2093 | 41102 | 1502 | 2951000 | 66640 | 2999000 | 222125 | 11968 | 40333 | 19937 | 756500 | 2966 | 4921 | 4218 | 5840 | 26648 | 2000 | 2625 | 4718 | 45343 | 22453 | 49312 | 5339 | 27218 | 11822 | 16106 | 31099 | 51896 | 12258 | 9934 | 12882 |
| 2 | MiniOS | 66 | 4941 | 4800 | 5984 | 6126 | 16958 | 5546 | 11465 | 9518 | 3998 | 261399 | 31192 | 34742 | 1015250 | 11455 | 3002 | 124438 | 4646 | 8782496 | 96984 | 5732000 | 423750 | 10359 | 129362 | 149937 | 915252 | 7356 | 4406 | 5144 | 8432 | 8951 | 921 | 1031 | 1953 | 29484 | 13796 | 3578 | 4023 | 17656 | 35262 | 16670 | 18012 | 33514 | 23250 | 27800 | 31698 |
| 3 | MiniOS | 176 | 10384 | 4794 | 11289 | 10840 | 210081 | 15688 | 11684 | 9772 | 3240 | 261094 | 35420 | 26696 | 1028688 | 12638 | 2890 | 90796 | 2315 | 2919496 | 43718 | 2309000 | 103250 | 4023 | 11106 | 67875 | 641500 | 4772 | 2000 | 4029 | 4548 | 4260 | 875 | 984 | 1890 | 10640 | 13406 | 3515 | 3957 | 17422 | 8615 | 6104 | 8610 | 12032 | 7212 | 8584 | 8668 |
| 4 | 基准内核 | 62 | 44339 | 5714 | 6858 | 7266 | 45002 | 8268 | 8609 | 8516 | 2276 | 158496 | 11432 | 11463 | 652875 | 39467 | 2177 | 41218 | 1909 | 3307000 | 81437 | 3120000 | 220688 | 12359 | 9246 | 18656 | 827252 | 3449 | 5031 | 4238 | 5622 | 27479 | 1953 | 2609 | 4843 | 42640 | 21250 | 50546 | 5238 | 27125 | 21019 | 15864 | 28932 | 50456 | 11935 | 9759 | 12518 |
| 5 | 基准内核 | 66 | 50108 | 6002 | 7254 | 7710 | 48562 | 8696 | 8861 | 8744 | 2190 | 177838 | 11830 | 11801 | 747250 | 53931 | 2849 | 41974 | 2380 | 3323000 | 84578 | 3081000 | 227375 | 12171 | 38428 | 19343 | 880500 | 4264 | 4734 | 4226 | 5904 | 26852 | 2047 | 2640 | 4750 | 46906 | 23953 | 56812 | 5531 | 28328 | 11562 | 16362 | 29448 | 54056 | 12349 | 9927 | 13094 |
| 6 | MiniOS | 64 | 4866 | 5034 | 6340 | 6551 | 22416 | 5666 | 5050 | 5205 | 3796 | 142405 | 9131 | 8466 | 244000 | 6725 | 2113 | 23464 | 2484 | 2898000 | 39000 | 2123504 | 84063 | 3937 | 10598 | 49843 | 400000 | 5263 | 1968 | 4102 | 4796 | 4266 | 906 | 1000 | 2359 | 10671 | 13406 | 3500 | 3992 | 17375 | 8723 | 6140 | 8732 | 11816 | 6477 | 8419 | 8565 |
| 7 | MiniOS | 64 | 4872 | 4706 | 5842 | 6136 | 17710 | 4922 | 4874 | 4850 | 2998 | 119642 | 9302 | 8804 | 269750 | 9475 | 2366 | 32530 | 2689 | 2637496 | 41062 | 2005496 | 81937 | 4265 | 10632 | 56281 | 323500 | 5192 | 1984 | 4039 | 4626 | 4381 | 906 | 1015 | 1937 | 10734 | 13937 | 3578 | 4042 | 17890 | 8808 | 6292 | 9047 | 12288 | 6776 | 8929 | 9031 |
| 8 | 基准内核 | 63 | 49291 | 5990 | 7080 | 7454 | 43237 | 8714 | 8740 | 8567 | 3653 | 202262 | 11676 | 11521 | 746187 | 63015 | 4096 | 38308 | 3183 | 3351496 | 95515 | 4273504 | 227312 | 13437 | 21060 | 19093 | 857248 | 4359 | 4734 | 4262 | 5826 | 21243 | 1984 | 2593 | 4718 | 45218 | 22296 | 39750 | 5148 | 27515 | 11950 | 15884 | 29620 | 51878 | 12390 | 9906 | 12772 |
| 9 | 基准内核 | 65 | 53446 | 6012 | 7394 | 7676 | 46551 | 8628 | 8866 | 8828 | 3041 | 181880 | 11433 | 11496 | 664313 | 36850 | 1945 | 41376 | 1530 | 3011496 | 69265 | 2960504 | 217063 | 12273 | 41347 | 19094 | 755252 | 2921 | 4796 | 4276 | 5798 | 26770 | 1984 | 2578 | 4625 | 47375 | 22218 | 49109 | 5097 | 26718 | 11510 | 17312 | 30226 | 53569 | 12174 | 9738 | 12338 |
| 10 | MiniOS | 60 | 4706 | 4482 | 5708 | 5876 | 18913 | 4605 | 4584 | 4593 | 1783 | 108077 | 8647 | 8144 | 221250 | 7217 | 1581 | 35160 | 1858 | 2371000 | 37218 | 1909504 | 77375 | 3961 | 9788 | 49125 | 301252 | 2969 | 1859 | 3930 | 4328 | 4189 | 859 | 968 | 1859 | 10437 | 13187 | 3375 | 3835 | 21203 | 9290 | 6273 | 8738 | 11397 | 6354 | 8216 | 8574 |

### 资源限制扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 超时选项 | 队列通知 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 64 | 73346 | 5746 | 6948 | 7436 | 45223 | 8288 | 8524 | 8424 | 3710 | 530238 | 11493 | 11440 | 820062 | 55404 | 2364 | 40647 | 3344 | 3842000 | 192796 | 3649000 | 218000 | 11703 | 41138 | 17469 | 980252 | 5758 | 4609 | 4274 | 5663 | 27245 | 1984 | 2593 | 4671 | 44000 | 22359 | 49093 | 5156 | 27109 | 11262 | 16123 | 29527 | 50362 | 11796 | 9582 | 12074 |
| 2 | MiniOS | 64 | 4800 | 4603 | 5830 | 5988 | 21376 | 4754 | 4826 | 4824 | 2160 | 209480 | 8912 | 8431 | 361687 | 9221 | 1670 | 35680 | 2854 | 4213000 | 65750 | 2589504 | 79625 | 3961 | 9972 | 77656 | 486500 | 5130 | 1937 | 3968 | 4548 | 4287 | 890 | 1000 | 1906 | 10781 | 13484 | 3437 | 3914 | 17281 | 8680 | 6072 | 8572 | 11436 | 6536 | 8383 | 8578 |
| 3 | MiniOS | 64 | 4686 | 4431 | 5696 | 5722 | 18887 | 4635 | 4645 | 4628 | 2102 | 209450 | 8684 | 8186 | 349625 | 9246 | 1665 | 35282 | 2817 | 4178496 | 66234 | 2609000 | 77125 | 3851 | 9916 | 79031 | 496500 | 4938 | 1890 | 3870 | 4397 | 4218 | 875 | 984 | 1890 | 10656 | 13875 | 3578 | 3910 | 17531 | 8522 | 5850 | 8415 | 11249 | 6370 | 8182 | 8286 |
| 4 | 基准内核 | 63 | 72880 | 5756 | 6913 | 7295 | 45280 | 8286 | 8498 | 8334 | 3721 | 528825 | 11136 | 11110 | 806625 | 55620 | 2387 | 25643 | 3289 | 4058496 | 187968 | 3593000 | 221500 | 11898 | 41824 | 18187 | 984752 | 5619 | 4687 | 4279 | 5562 | 26000 | 1953 | 2547 | 4640 | 42047 | 20906 | 51093 | 5000 | 26422 | 11139 | 15456 | 29404 | 50724 | 11825 | 9758 | 12196 |
| 5 | 基准内核 | 67 | 71074 | 5786 | 7084 | 7786 | 46076 | 8326 | 8602 | 8449 | 3841 | 527666 | 11554 | 11636 | 860937 | 55644 | 2385 | 44202 | 3491 | 3990496 | 184109 | 3823496 | 217437 | 12461 | 33552 | 22031 | 1151748 | 5703 | 4609 | 4183 | 5796 | 25864 | 1968 | 2593 | 4625 | 43625 | 21859 | 51750 | 5097 | 27156 | 11363 | 16328 | 29331 | 52186 | 12424 | 10163 | 12944 |
| 6 | MiniOS | 64 | 4812 | 4524 | 5793 | 5970 | 20249 | 4759 | 4733 | 4708 | 2130 | 208696 | 9038 | 8536 | 373437 | 11615 | 1669 | 35676 | 2805 | 4260496 | 66218 | 2667504 | 80812 | 4000 | 10228 | 76500 | 410000 | 5131 | 1937 | 4029 | 4652 | 4408 | 890 | 1000 | 1937 | 10640 | 13593 | 3515 | 4019 | 17359 | 8752 | 6129 | 8612 | 11597 | 6520 | 8362 | 8542 |
| 7 | MiniOS | 64 | 4791 | 4593 | 5751 | 5956 | 20588 | 4716 | 4914 | 4787 | 2517 | 206708 | 8886 | 8273 | 351750 | 12832 | 1641 | 35522 | 2868 | 4359496 | 63343 | 2556496 | 79625 | 4046 | 10050 | 78719 | 549000 | 5108 | 1906 | 4008 | 4560 | 4278 | 890 | 1000 | 1906 | 10578 | 13484 | 3468 | 3996 | 17062 | 8628 | 6100 | 8856 | 11554 | 6560 | 8417 | 8526 |
| 8 | 基准内核 | 66 | 71239 | 5652 | 6862 | 7382 | 46264 | 8116 | 8372 | 8262 | 3714 | 521752 | 11069 | 10990 | 832688 | 54553 | 2399 | 43166 | 3338 | 4119000 | 200000 | 3768504 | 217063 | 12250 | 41173 | 17906 | 1009748 | 5673 | 4546 | 4158 | 5509 | 27658 | 1890 | 2515 | 4859 | 45437 | 22015 | 52922 | 5089 | 26328 | 10910 | 15420 | 28340 | 49316 | 11822 | 9452 | 12190 |
| 9 | 基准内核 | 62 | 69898 | 5628 | 6876 | 7348 | 46094 | 8176 | 8450 | 8265 | 3687 | 541230 | 11210 | 11225 | 881813 | 52801 | 2260 | 41838 | 3248 | 3995496 | 184484 | 4088504 | 211250 | 11507 | 41294 | 18062 | 1099752 | 5712 | 4843 | 4658 | 5608 | 25748 | 1968 | 2515 | 4734 | 44125 | 20297 | 49609 | 4968 | 27734 | 11063 | 15594 | 28030 | 51913 | 12269 | 9986 | 12703 |
| 10 | MiniOS | 65 | 4896 | 4770 | 5854 | 6086 | 17161 | 4872 | 4860 | 4928 | 2666 | 205886 | 29854 | 30251 | 1150750 | 18418 | 3057 | 138148 | 3884 | 11159000 | 133296 | 6357000 | 250063 | 11179 | 30448 | 207843 | 1684000 | 7167 | 4593 | 10914 | 16793 | 12000 | 2328 | 2906 | 4703 | 29547 | 40578 | 3593 | 4187 | 54203 | 27264 | 23610 | 24664 | 53796 | 14247 | 28384 | 34630 |


### 套接字超时扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 队列通知 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 144 | 4610 | 9152 | 5399 | 5406 | 52268 | 34482 | 29644 | 30806 | 7068 | 201956 | 19280 | 19740 | 428813 | 18776 | 8165 | 27432 | 4833 | 1439496 | 30031 | 1025000 | 73062 | 3406 | 9216 | 41469 | 182248 | 3243 | 1812 | 3510 | 3932 | 4045 | 875 | 953 | 1843 | 9531 | 12343 | 3156 | 3570 | 16281 | 7504 | 5679 | 8246 | 10864 | 5807 | 7578 |

### 套接字超时扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 队列通知 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 52 | 30755 | 5761 | 7116 | 7468 | 19810 | 8318 | 8476 | 8518 | 4431 | 73792 | 11368 | 11334 | 524187 | 33304 | 4423 | 13229 | 3332 | 2897000 | 51703 | 3727504 | 224875 | 11812 | 13288 | 17906 | 600000 | 3551 | 4640 | 4164 | 5522 | 27203 | 1984 | 2562 | 4718 | 39265 | 19921 | 24171 | 5121 | 25765 | 11288 | 15940 | 28988 | 50404 | 11774 | 12272 |
| 2 | MiniOS | 52 | 4570 | 4370 | 5171 | 5381 | 9030 | 4487 | 4454 | 4462 | 1851 | 47784 | 8164 | 7705 | 131875 | 4890 | 1863 | 12248 | 2673 | 1243000 | 28265 | 1015000 | 76250 | 3539 | 9285 | 41093 | 187000 | 3328 | 1890 | 3550 | 3987 | 4003 | 906 | 984 | 1859 | 9968 | 12562 | 3312 | 3632 | 16250 | 7736 | 5759 | 8304 | 11020 | 6020 | 7802 |
| 3 | MiniOS | 52 | 4479 | 4336 | 5080 | 5327 | 8959 | 4480 | 4448 | 4446 | 1863 | 47871 | 8085 | 7659 | 133500 | 4853 | 1869 | 12180 | 2724 | 1270504 | 28406 | 1011496 | 74875 | 3492 | 9178 | 41156 | 187500 | 3295 | 1843 | 3492 | 3900 | 4170 | 937 | 1031 | 1890 | 10078 | 13031 | 3390 | 3785 | 17797 | 7872 | 5739 | 8334 | 11044 | 5904 | 7856 |
| 4 | 基准内核 | 52 | 30502 | 5713 | 7066 | 7424 | 19467 | 8259 | 8435 | 8379 | 4476 | 68050 | 11302 | 11250 | 513375 | 32873 | 4389 | 13362 | 3342 | 3011496 | 40453 | 3690496 | 228438 | 11601 | 13246 | 18344 | 570248 | 3511 | 4656 | 4148 | 5572 | 27064 | 2000 | 2593 | 4765 | 41656 | 19812 | 22922 | 5308 | 25390 | 11415 | 15844 | 29364 | 51972 | 11922 | 12334 |
| 5 | 基准内核 | 52 | 30687 | 5708 | 7016 | 7368 | 19273 | 8558 | 8724 | 8328 | 4349 | 67016 | 11310 | 11246 | 517625 | 34583 | 4348 | 13229 | 3383 | 3162000 | 42781 | 4675496 | 221750 | 11406 | 13351 | 17125 | 585500 | 3607 | 4656 | 4133 | 5682 | 26485 | 1937 | 2593 | 4625 | 42109 | 20859 | 22953 | 5230 | 25703 | 11545 | 15884 | 28642 | 50167 | 11940 | 12332 |
| 6 | MiniOS | 52 | 4519 | 4254 | 5098 | 5362 | 9068 | 4449 | 4436 | 4445 | 1868 | 47954 | 8088 | 7574 | 132813 | 5034 | 1851 | 11754 | 2713 | 1220504 | 28546 | 1005000 | 74312 | 3453 | 9169 | 40375 | 192500 | 3289 | 1843 | 3520 | 3968 | 3974 | 875 | 1093 | 1875 | 9562 | 12328 | 3218 | 3578 | 16140 | 7587 | 5692 | 8168 | 10921 | 5994 | 7760 |
| 7 | MiniOS | 52 | 4536 | 4321 | 5145 | 5462 | 8926 | 4496 | 4416 | 4440 | 1848 | 47909 | 8150 | 7638 | 129750 | 4854 | 1913 | 11843 | 2678 | 1224000 | 28484 | 1009496 | 74375 | 3578 | 9230 | 40750 | 182752 | 3330 | 1859 | 3504 | 3971 | 4010 | 890 | 984 | 1859 | 9703 | 12515 | 3218 | 3601 | 16421 | 7636 | 5702 | 8299 | 10963 | 5975 | 7831 |
| 8 | 基准内核 | 51 | 30272 | 5764 | 7112 | 7548 | 19561 | 8376 | 8582 | 8720 | 4420 | 68550 | 11612 | 11604 | 514062 | 33955 | 4436 | 13710 | 3387 | 2954000 | 41937 | 3521504 | 217937 | 12062 | 13591 | 19531 | 584500 | 3650 | 4672 | 4198 | 5620 | 26630 | 2000 | 2609 | 4687 | 41218 | 20359 | 25953 | 5168 | 27234 | 11406 | 16102 | 29388 | 52202 | 11916 | 12296 |
| 9 | 基准内核 | 51 | 29175 | 5538 | 6824 | 7669 | 18824 | 8134 | 8236 | 8214 | 4271 | 66819 | 11026 | 11048 | 527750 | 29893 | 4263 | 12857 | 3294 | 2903000 | 41968 | 3655504 | 209687 | 11242 | 12888 | 18093 | 618000 | 3426 | 4562 | 4114 | 5498 | 27190 | 1953 | 2546 | 4515 | 39187 | 20375 | 22609 | 5105 | 25109 | 11192 | 15014 | 27214 | 48422 | 11666 | 11992 |
| 10 | MiniOS | 51 | 4432 | 4206 | 4940 | 5195 | 8661 | 4326 | 4354 | 4375 | 1785 | 47574 | 7942 | 7486 | 134563 | 4809 | 1799 | 11456 | 2631 | 1219000 | 27921 | 1012000 | 72063 | 3453 | 9030 | 40968 | 185752 | 3253 | 1781 | 3430 | 3864 | 3924 | 859 | 968 | 1828 | 9750 | 12187 | 3125 | 3519 | 16297 | 7450 | 5602 | 8090 | 10738 | 5866 | 7606 |

### 套接字超时扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 队列通知 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 58 | 45018 | 5864 | 7058 | 7669 | 46910 | 8430 | 8972 | 8630 | 2056 | 151582 | 11528 | 11542 | 637625 | 36767 | 1895 | 40882 | 1513 | 2958000 | 69468 | 2919000 | 216750 | 11664 | 41428 | 18000 | 789252 | 2990 | 4656 | 4228 | 5710 | 26556 | 2093 | 2578 | 4609 | 44703 | 21703 | 50250 | 5257 | 27578 | 11844 | 16046 | 29182 | 52686 | 12122 | 12356 |
| 2 | MiniOS | 60 | 4764 | 4538 | 5666 | 5831 | 20764 | 4700 | 4748 | 4756 | 1766 | 107905 | 8644 | 8183 | 216313 | 5765 | 1720 | 36115 | 1870 | 2485000 | 37703 | 1897504 | 78125 | 3812 | 9912 | 50156 | 310000 | 2995 | 1859 | 3830 | 4242 | 4279 | 875 | 1015 | 1859 | 10437 | 13234 | 3297 | 3949 | 16781 | 8253 | 5981 | 8722 | 11574 | 6368 | 8138 |
| 3 | MiniOS | 60 | 4950 | 4682 | 5813 | 5939 | 21550 | 4884 | 4854 | 4854 | 1770 | 108964 | 8838 | 8322 | 240250 | 5819 | 1612 | 36041 | 1660 | 2590496 | 40984 | 1964000 | 81875 | 4007 | 10288 | 51281 | 323752 | 2959 | 1859 | 3892 | 4350 | 4333 | 890 | 968 | 1859 | 10890 | 13562 | 3406 | 3968 | 17250 | 8448 | 6168 | 8789 | 11712 | 6532 | 8346 |
| 4 | 基准内核 | 59 | 42164 | 5730 | 7014 | 7524 | 46338 | 8723 | 8603 | 8566 | 2333 | 142597 | 11767 | 11764 | 649125 | 36199 | 1894 | 41575 | 1564 | 3035000 | 71687 | 3056504 | 214313 | 11921 | 41129 | 18687 | 743748 | 2884 | 4625 | 4271 | 5910 | 20565 | 1968 | 2562 | 4890 | 44609 | 21593 | 52172 | 5214 | 26000 | 11517 | 15882 | 29584 | 51954 | 12064 | 12456 |
| 5 | 基准内核 | 58 | 46208 | 5854 | 7061 | 7879 | 45404 | 8283 | 8542 | 8421 | 2174 | 148034 | 11896 | 11870 | 632313 | 37336 | 1928 | 41120 | 1445 | 2904496 | 68140 | 2895496 | 214187 | 11343 | 41078 | 18906 | 758500 | 2943 | 4734 | 4183 | 5697 | 27168 | 2031 | 2578 | 4625 | 43281 | 20671 | 51250 | 5183 | 26875 | 11852 | 16046 | 28512 | 50714 | 11960 | 12436 |
| 6 | MiniOS | 60 | 4766 | 4601 | 5678 | 5824 | 44742 | 4754 | 4881 | 4972 | 1957 | 108546 | 8798 | 8152 | 219250 | 7197 | 1715 | 35698 | 1868 | 2331504 | 37312 | 1874496 | 79375 | 3781 | 9950 | 50219 | 311252 | 2989 | 1890 | 3793 | 4302 | 4332 | 875 | 1015 | 1875 | 10609 | 13250 | 3297 | 3882 | 16890 | 8183 | 6200 | 8502 | 11486 | 6424 | 8104 |
| 7 | MiniOS | 60 | 4904 | 4641 | 5848 | 5986 | 22295 | 4866 | 4846 | 4854 | 1748 | 109884 | 8990 | 8471 | 219875 | 5773 | 1528 | 36056 | 1876 | 2482000 | 39609 | 1890000 | 81187 | 3968 | 10326 | 50500 | 341252 | 3402 | 1890 | 3958 | 4424 | 4390 | 906 | 984 | 1890 | 10515 | 13562 | 3343 | 3917 | 17031 | 8450 | 6170 | 8714 | 11620 | 6548 | 8278 |
| 8 | 基准内核 | 60 | 45828 | 6063 | 7559 | 7766 | 44977 | 8434 | 8620 | 8445 | 2154 | 146165 | 11646 | 11640 | 689687 | 36970 | 1906 | 39027 | 1402 | 3096000 | 68312 | 3294000 | 221438 | 11960 | 24348 | 19187 | 821000 | 3117 | 4859 | 4266 | 5873 | 26890 | 1984 | 2593 | 4765 | 44140 | 21984 | 50859 | 5347 | 26500 | 11702 | 16126 | 31666 | 52974 | 12244 | 12744 |
| 9 | 基准内核 | 58 | 45724 | 5843 | 7066 | 7502 | 45546 | 8253 | 8426 | 8354 | 2158 | 144596 | 11924 | 11760 | 657000 | 34651 | 3203 | 43276 | 4051 | 4988000 | 100015 | 4912504 | 249500 | 14429 | 44438 | 21344 | 1179000 | 4656 | 4984 | 5468 | 6096 | 26123 | 2015 | 2703 | 4828 | 48125 | 23984 | 39843 | 5543 | 29703 | 12140 | 17066 | 31132 | 56128 | 12714 | 13870 |
| 10 | MiniOS | 61 | 5054 | 4872 | 6452 | 6630 | 22392 | 5016 | 5488 | 5448 | 2600 | 123058 | 9321 | 8800 | 239187 | 8600 | 1900 | 36938 | 2558 | 3476496 | 45218 | 2141504 | 85187 | 4062 | 10659 | 52593 | 346000 | 3960 | 1843 | 3988 | 4605 | 4436 | 906 | 1000 | 1890 | 10812 | 13718 | 3500 | 4031 | 17468 | 8570 | 6166 | 8902 | 11829 | 6855 | 8579 |

### 套接字超时扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | TCP 整帧 | 本地整帧 | 队列通知 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 58 | 75663 | 5764 | 7022 | 7501 | 52030 | 8528 | 8782 | 8705 | 4105 | 567153 | 11310 | 11264 | 817313 | 55686 | 2351 | 41200 | 3305 | 3969000 | 184781 | 3871000 | 211812 | 11867 | 40610 | 18687 | 1114252 | 5725 | 4671 | 4212 | 5537 | 25435 | 1906 | 2578 | 4578 | 41187 | 21703 | 51296 | 5109 | 25953 | 11282 | 15214 | 27998 | 49662 | 11778 | 12110 |
| 2 | MiniOS | 60 | 4929 | 4699 | 5971 | 6019 | 22259 | 4864 | 4864 | 4862 | 2169 | 210849 | 9340 | 8636 | 374875 | 9316 | 1759 | 36668 | 2942 | 4125000 | 64296 | 2762000 | 82312 | 4015 | 10683 | 77687 | 489252 | 5190 | 1937 | 4031 | 4412 | 4440 | 906 | 984 | 1859 | 10953 | 13859 | 3593 | 4203 | 17421 | 8631 | 6200 | 8617 | 11647 | 6586 | 8469 |
| 3 | MiniOS | 62 | 4902 | 4571 | 5885 | 5758 | 20078 | 4684 | 4690 | 4658 | 2120 | 208263 | 8774 | 8241 | 377062 | 9323 | 1607 | 35881 | 2846 | 4694504 | 49625 | 2241000 | 80625 | 3976 | 10328 | 71750 | 420252 | 5085 | 1797 | 3745 | 4191 | 4178 | 843 | 937 | 1781 | 10390 | 13218 | 3406 | 3859 | 16750 | 8216 | 6194 | 8454 | 11282 | 6318 | 8024 |
| 4 | 基准内核 | 61 | 71300 | 5838 | 7080 | 7620 | 46080 | 8526 | 8676 | 8944 | 3665 | 526655 | 11806 | 11744 | 822500 | 57296 | 2355 | 41658 | 3411 | 3817000 | 195296 | 3753504 | 223125 | 11929 | 41798 | 18375 | 1058752 | 5768 | 6078 | 4379 | 5696 | 26691 | 2000 | 2609 | 4703 | 45453 | 21531 | 52109 | 5293 | 25890 | 11582 | 16524 | 29823 | 54074 | 12510 | 13129 |
| 5 | 基准内核 | 64 | 71138 | 5796 | 7026 | 7546 | 46118 | 8232 | 8419 | 8372 | 3665 | 552409 | 11642 | 11859 | 843625 | 56123 | 2338 | 43136 | 3453 | 4070496 | 226656 | 3758496 | 223875 | 11836 | 41689 | 19375 | 1028752 | 5730 | 4656 | 4354 | 5654 | 25906 | 2015 | 2687 | 4687 | 43734 | 21265 | 53078 | 5273 | 27421 | 11434 | 15762 | 28988 | 51034 | 11960 | 12390 |
| 6 | MiniOS | 61 | 4898 | 4766 | 5999 | 6040 | 21752 | 4870 | 4865 | 4882 | 2101 | 208920 | 8854 | 8238 | 359813 | 9208 | 1654 | 35800 | 2844 | 4209000 | 66734 | 2550504 | 80500 | 3890 | 10424 | 78094 | 527000 | 5073 | 1921 | 3933 | 4356 | 4387 | 953 | 968 | 1859 | 10828 | 13781 | 3625 | 4082 | 17203 | 8496 | 6162 | 8647 | 11676 | 6610 | 8480 |
| 7 | MiniOS | 60 | 4932 | 4653 | 5889 | 5902 | 22454 | 4888 | 4870 | 4886 | 2206 | 208782 | 9872 | 8921 | 364875 | 11677 | 1738 | 35976 | 2860 | 4226504 | 64500 | 2665000 | 83063 | 3984 | 10350 | 78719 | 540500 | 5206 | 1859 | 3942 | 4606 | 4456 | 906 | 968 | 1906 | 11125 | 13562 | 3437 | 4031 | 17203 | 8382 | 6196 | 8688 | 11650 | 6462 | 8418 |
| 8 | 基准内核 | 60 | 73542 | 5796 | 7127 | 7640 | 44658 | 8547 | 8828 | 8606 | 3662 | 537963 | 11698 | 11706 | 868500 | 55124 | 2530 | 45340 | 3537 | 4059000 | 194515 | 3906000 | 220687 | 11757 | 40824 | 18593 | 1066500 | 5769 | 4781 | 4289 | 5714 | 26390 | 1984 | 2578 | 4656 | 42953 | 21422 | 52125 | 5328 | 26625 | 11502 | 16248 | 29464 | 51744 | 12267 | 12628 |
| 9 | 基准内核 | 60 | 66324 | 6580 | 8718 | 8426 | 92971 | 12854 | 20470 | 20090 | 4583 | 626715 | 12438 | 12664 | 1203750 | 71876 | 3428 | 24137 | 3946 | 4292000 | 182015 | 4063000 | 246375 | 12812 | 32330 | 18406 | 1011500 | 6140 | 4781 | 4240 | 5850 | 26473 | 2015 | 2640 | 4750 | 45328 | 20890 | 50953 | 5296 | 26484 | 11554 | 16051 | 30073 | 55502 | 12110 | 12832 |
| 10 | MiniOS | 63 | 4860 | 4666 | 5767 | 5755 | 20698 | 4759 | 4800 | 4727 | 2101 | 208757 | 8806 | 8246 | 350938 | 12321 | 1979 | 35542 | 2835 | 4261000 | 64875 | 2668000 | 79625 | 3820 | 10162 | 77969 | 525752 | 5113 | 2125 | 3872 | 4259 | 4256 | 875 | 953 | 1828 | 10468 | 13406 | 3359 | 3890 | 17015 | 8380 | 6012 | 8516 | 11692 | 6457 | 8118 |


### 整帧接收扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | 队列通知 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 52 | 4494 | 8835 | 5121 | 5525 | 13044 | 10376 | 10914 | 10897 | 1820 | 47925 | 8236 | 7826 | 139562 | 5044 | 1840 | 11164 | 2672 | 1254496 | 28703 | 1051496 | 77250 | 3679 | 9002 | 44843 | 187000 | 3412 | 1906 | 3661 | 4110 | 4138 | 906 | 984 | 1937 | 10218 | 13343 | 3437 | 3718 | 16547 | 7809 | 5960 | 8472 | 8098 |

### 整帧接收扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | 队列通知 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 53 | 31498 | 5917 | 7118 | 7602 | 19980 | 8721 | 8730 | 8830 | 4562 | 68956 | 12124 | 11842 | 537875 | 32700 | 4568 | 13902 | 3445 | 3188496 | 39203 | 3920000 | 232063 | 11898 | 13812 | 18625 | 602248 | 3636 | 4734 | 4336 | 5668 | 19576 | 2203 | 2640 | 4750 | 40031 | 21078 | 26765 | 5238 | 25468 | 11524 | 16068 | 30516 | 12513 |
| 2 | MiniOS | 52 | 4524 | 4488 | 5272 | 5608 | 8565 | 4694 | 4699 | 4738 | 1821 | 47911 | 8454 | 7966 | 139187 | 5064 | 1858 | 9814 | 2726 | 1259000 | 29140 | 1051496 | 76563 | 3789 | 9172 | 44312 | 192252 | 3502 | 1906 | 3630 | 4132 | 4212 | 906 | 1015 | 1937 | 10187 | 13125 | 3468 | 3785 | 17172 | 7926 | 6051 | 8407 | 8594 |
| 3 | MiniOS | 52 | 4526 | 4416 | 5064 | 5488 | 8138 | 4575 | 4554 | 4584 | 1754 | 48060 | 8339 | 7733 | 135125 | 4869 | 1783 | 9032 | 2659 | 1212000 | 28859 | 1034000 | 76250 | 3664 | 8950 | 45469 | 189000 | 3410 | 1859 | 3572 | 4044 | 4122 | 875 | 984 | 1906 | 10000 | 13031 | 3375 | 3726 | 16875 | 7698 | 5986 | 8483 | 7910 |
| 4 | 基准内核 | 52 | 30152 | 5754 | 6986 | 7445 | 19209 | 8280 | 8530 | 8534 | 4421 | 70390 | 11460 | 11410 | 526937 | 32619 | 4284 | 13028 | 3321 | 3033496 | 37343 | 3507496 | 211937 | 11171 | 12896 | 17906 | 567748 | 3459 | 4656 | 4122 | 5496 | 27507 | 1968 | 2546 | 4593 | 40125 | 20015 | 23390 | 4988 | 25015 | 10992 | 15806 | 28871 | 11862 |
| 5 | 基准内核 | 52 | 30150 | 5838 | 7097 | 7440 | 19490 | 8550 | 8630 | 8508 | 4482 | 68072 | 11757 | 11804 | 534625 | 33039 | 4504 | 13798 | 3475 | 3117496 | 37671 | 3629496 | 227000 | 11632 | 14062 | 19219 | 605248 | 3662 | 4796 | 4308 | 5707 | 26376 | 2078 | 2640 | 4750 | 43609 | 20265 | 26359 | 5359 | 26250 | 11417 | 15819 | 30006 | 12365 |
| 6 | MiniOS | 52 | 4576 | 4418 | 5215 | 5527 | 8239 | 4584 | 4596 | 4685 | 1774 | 47255 | 8314 | 7770 | 135625 | 4969 | 1820 | 11381 | 2641 | 1249504 | 28953 | 1024496 | 77563 | 3625 | 8921 | 44969 | 195500 | 3558 | 2000 | 3844 | 4133 | 4256 | 3656 | 984 | 2078 | 10031 | 12703 | 3312 | 3691 | 16453 | 7758 | 6048 | 8542 | 8225 |
| 7 | MiniOS | 52 | 4579 | 4404 | 5156 | 5499 | 8418 | 4604 | 4514 | 4544 | 1773 | 47904 | 8262 | 7742 | 136187 | 4905 | 1810 | 11569 | 2647 | 1242504 | 29140 | 1024504 | 76563 | 3695 | 9024 | 43468 | 198000 | 3446 | 1859 | 3644 | 4070 | 4128 | 890 | 968 | 1859 | 10109 | 13250 | 3328 | 3703 | 16640 | 7758 | 5952 | 8228 | 8138 |
| 8 | 基准内核 | 54 | 41458 | 6399 | 8165 | 8476 | 25076 | 10238 | 9849 | 10100 | 5363 | 80032 | 13759 | 11706 | 520187 | 50190 | 5102 | 15764 | 4016 | 4690504 | 47875 | 5778000 | 270125 | 13398 | 15038 | 23000 | 642500 | 4063 | 4781 | 5178 | 6285 | 25567 | 2047 | 2656 | 4812 | 46671 | 23500 | 36312 | 5203 | 27531 | 12752 | 18886 | 35714 | 13834 |
| 9 | 基准内核 | 52 | 52836 | 7072 | 8180 | 7986 | 27580 | 13549 | 19912 | 8812 | 4512 | 68072 | 11376 | 11556 | 516063 | 35275 | 22363 | 58627 | 15654 | 38122000 | 266234 | 40756504 | 1049812 | 51984 | 90388 | 98906 | 5468500 | 14873 | 15843 | 11564 | 16506 | 126704 | 5203 | 8718 | 14625 | 427156 | 84750 | 118250 | 15699 | 251031 | 34656 | 116100 | 234564 | 67132 |
| 10 | MiniOS | 146 | 9145 | 8182 | 8588 | 7215 | 33798 | 11690 | 14654 | 9176 | 3070 | 54002 | 8985 | 8435 | 136750 | 4889 | 1786 | 10619 | 2639 | 1251000 | 29078 | 1019496 | 75312 | 3632 | 8770 | 43062 | 190000 | 3339 | 1859 | 3590 | 4012 | 4124 | 968 | 1078 | 2078 | 9906 | 12828 | 3312 | 3664 | 16546 | 7713 | 5841 | 8252 | 7930 |

### 整帧接收扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | 队列通知 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 58 | 50930 | 5862 | 7058 | 7468 | 44210 | 8376 | 8541 | 8586 | 2120 | 145486 | 11204 | 11138 | 622875 | 36230 | 1851 | 40956 | 1531 | 2893496 | 66125 | 2821000 | 213563 | 11390 | 40851 | 18656 | 726752 | 2929 | 4578 | 4194 | 5494 | 26792 | 1937 | 2515 | 4906 | 40984 | 20625 | 49828 | 5011 | 25343 | 10968 | 15097 | 28184 | 11950 |
| 2 | MiniOS | 61 | 4874 | 4752 | 5849 | 6215 | 20450 | 5174 | 5020 | 5066 | 1950 | 110081 | 9489 | 8936 | 224437 | 5579 | 1696 | 35288 | 1574 | 2517000 | 39422 | 1941000 | 85938 | 4210 | 10380 | 54562 | 320752 | 3011 | 1906 | 4176 | 4666 | 4742 | 890 | 968 | 1875 | 11250 | 14562 | 3656 | 4183 | 18140 | 8716 | 6450 | 8814 | 8730 |
| 3 | MiniOS | 60 | 4977 | 4858 | 5806 | 6102 | 21120 | 5116 | 5060 | 5050 | 1805 | 110761 | 9618 | 8891 | 223063 | 5606 | 1526 | 35482 | 1853 | 2448000 | 38234 | 1966000 | 85125 | 4234 | 10243 | 53281 | 322252 | 3082 | 1828 | 4085 | 4625 | 4656 | 875 | 953 | 1890 | 11296 | 14437 | 3656 | 4109 | 17453 | 8626 | 6415 | 9117 | 8686 |
| 4 | 基准内核 | 58 | 42058 | 5604 | 6859 | 7272 | 44945 | 8349 | 8604 | 8556 | 2198 | 144348 | 11420 | 11846 | 647063 | 35986 | 1890 | 40656 | 1403 | 2810496 | 64843 | 2924496 | 214375 | 12140 | 40725 | 17812 | 750252 | 2972 | 4656 | 4220 | 5647 | 26970 | 2062 | 2515 | 4578 | 42265 | 19843 | 49000 | 5148 | 25562 | 11076 | 15400 | 28587 | 12094 |
| 5 | 基准内核 | 62 | 44390 | 5712 | 7100 | 7418 | 45109 | 8279 | 8604 | 8862 | 2132 | 144722 | 11668 | 11600 | 645875 | 36589 | 1903 | 41904 | 1535 | 3054496 | 76515 | 3083000 | 219188 | 12085 | 41314 | 19281 | 787000 | 3156 | 4953 | 4270 | 5762 | 26882 | 2140 | 2593 | 4843 | 43578 | 22797 | 52484 | 5214 | 26562 | 11486 | 16194 | 29864 | 12394 |
| 6 | MiniOS | 61 | 4919 | 4777 | 5788 | 6020 | 20532 | 5000 | 5022 | 5024 | 1777 | 109878 | 9356 | 8734 | 225500 | 5623 | 1724 | 35577 | 1583 | 2593000 | 124875 | 4406000 | 85125 | 4156 | 10204 | 54469 | 329748 | 3099 | 1890 | 4162 | 4574 | 4625 | 890 | 953 | 1859 | 11140 | 14500 | 3625 | 4105 | 17250 | 8644 | 6510 | 8756 | 8566 |
| 7 | MiniOS | 60 | 4888 | 4732 | 5812 | 6342 | 19678 | 4981 | 5106 | 5052 | 1818 | 111000 | 9478 | 8839 | 239750 | 6387 | 1559 | 34888 | 1874 | 2556000 | 37921 | 1953000 | 83375 | 4218 | 10262 | 53625 | 325500 | 3041 | 1859 | 4059 | 4608 | 4670 | 890 | 953 | 1859 | 10953 | 14062 | 3656 | 4062 | 17578 | 8628 | 6430 | 8662 | 8602 |
| 8 | 基准内核 | 60 | 45648 | 5941 | 7184 | 7516 | 47630 | 8594 | 9114 | 8764 | 2241 | 146094 | 11806 | 11890 | 639250 | 42581 | 1859 | 40616 | 1453 | 2902496 | 65422 | 2925000 | 221375 | 11781 | 40492 | 18531 | 759248 | 2920 | 4812 | 4401 | 5764 | 26186 | 2046 | 2578 | 4718 | 47172 | 21828 | 53078 | 5425 | 27078 | 11358 | 15830 | 29848 | 12459 |
| 9 | 基准内核 | 58 | 43046 | 5626 | 6820 | 7267 | 44782 | 8282 | 8582 | 8500 | 2096 | 141242 | 11345 | 11348 | 610812 | 35903 | 1888 | 41400 | 1511 | 2926496 | 68046 | 2899000 | 211125 | 11515 | 40702 | 18812 | 807252 | 4340 | 4718 | 4354 | 5843 | 26488 | 2172 | 2547 | 4547 | 42140 | 20640 | 50375 | 5000 | 25703 | 11098 | 15336 | 28674 | 12582 |
| 10 | MiniOS | 60 | 4868 | 4686 | 5920 | 6012 | 202000 | 25128 | 12992 | 17548 | 3984 | 264086 | 29649 | 31992 | 932937 | 12035 | 3045 | 111660 | 4097 | 7859000 | 98328 | 5037496 | 222000 | 10523 | 135666 | 139687 | 894748 | 6767 | 4265 | 7976 | 6702 | 22634 | 1968 | 2172 | 4234 | 166593 | 13953 | 11890 | 14445 | 58859 | 34184 | 13706 | 31294 | 38860 |

### 整帧接收扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | 队列通知 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 164 | 178602 | 6112 | 7300 | 7712 | 42278 | 8750 | 9179 | 8924 | 4204 | 497905 | 18858 | 12258 | 1023687 | 58542 | 2368 | 33116 | 3372 | 3773000 | 191609 | 4154496 | 232625 | 11984 | 41565 | 19437 | 1106752 | 5850 | 4890 | 4290 | 5876 | 25898 | 2203 | 2609 | 4765 | 44812 | 21687 | 52515 | 5160 | 26906 | 11503 | 16226 | 31057 | 12746 |
| 2 | MiniOS | 58 | 4858 | 4716 | 5771 | 5978 | 19150 | 4952 | 4994 | 4995 | 2106 | 208432 | 8970 | 8711 | 351563 | 11691 | 1688 | 34974 | 2856 | 4339000 | 67359 | 2644504 | 83063 | 4039 | 10024 | 81437 | 516000 | 5257 | 1812 | 3954 | 4510 | 4504 | 875 | 937 | 1828 | 10718 | 13765 | 3671 | 3988 | 17015 | 8346 | 6300 | 8890 | 8627 |
| 3 | MiniOS | 59 | 4736 | 4628 | 5666 | 5820 | 18340 | 4890 | 4888 | 4854 | 2138 | 210072 | 9050 | 8504 | 354750 | 11150 | 1619 | 35384 | 2847 | 4072000 | 65484 | 2611000 | 84937 | 4132 | 9893 | 80906 | 529000 | 5168 | 1843 | 3966 | 4502 | 4530 | 859 | 937 | 1843 | 10609 | 13687 | 3500 | 3957 | 17015 | 8308 | 6227 | 8386 | 8375 |
| 4 | 基准内核 | 58 | 72643 | 5766 | 7107 | 7610 | 50714 | 8883 | 9014 | 9030 | 3618 | 532110 | 11892 | 11884 | 819812 | 55370 | 2312 | 40852 | 3302 | 4016504 | 184156 | 3832504 | 219625 | 12359 | 18289 | 18125 | 1006748 | 5634 | 4625 | 4305 | 5758 | 25447 | 2031 | 2578 | 4656 | 41828 | 20312 | 54453 | 5265 | 27453 | 11364 | 16086 | 29199 | 12436 |
| 5 | 基准内核 | 60 | 72202 | 5789 | 7038 | 7554 | 50939 | 8760 | 9002 | 8983 | 3717 | 483432 | 11732 | 11752 | 875625 | 53428 | 2344 | 37080 | 3263 | 3960000 | 184593 | 3762000 | 215563 | 11890 | 40814 | 18937 | 1062000 | 5584 | 6421 | 4440 | 5941 | 26071 | 2062 | 2593 | 4984 | 43015 | 20718 | 51609 | 5191 | 26906 | 11367 | 15793 | 29064 | 12460 |
| 6 | MiniOS | 60 | 4848 | 4718 | 5831 | 6091 | 20282 | 5014 | 4993 | 4950 | 2184 | 206488 | 9168 | 8532 | 365375 | 12890 | 1639 | 35228 | 2824 | 4231000 | 65312 | 2644504 | 86937 | 4171 | 10155 | 83125 | 526252 | 5243 | 1890 | 4093 | 4666 | 4610 | 875 | 984 | 1937 | 11062 | 14468 | 3687 | 4085 | 17531 | 8512 | 6412 | 8616 | 8512 |
| 7 | MiniOS | 60 | 4838 | 4850 | 5882 | 6054 | 20551 | 4996 | 4996 | 5025 | 2115 | 205717 | 9546 | 8768 | 362125 | 12199 | 1661 | 35301 | 2727 | 4125504 | 66062 | 2696000 | 85500 | 4281 | 10242 | 80437 | 547252 | 5240 | 1859 | 4091 | 4744 | 4540 | 890 | 953 | 1859 | 11031 | 14187 | 3765 | 4105 | 17343 | 8636 | 6396 | 8593 | 8653 |
| 8 | 基准内核 | 69 | 69900 | 5776 | 7040 | 7554 | 45679 | 8490 | 9000 | 8782 | 3698 | 519190 | 11748 | 11892 | 837313 | 56432 | 2324 | 42702 | 3289 | 3791496 | 200515 | 3679496 | 214875 | 11718 | 30686 | 18812 | 1039252 | 5681 | 4656 | 4290 | 5686 | 26255 | 2000 | 2609 | 4703 | 43984 | 22422 | 51734 | 5140 | 26562 | 11543 | 15894 | 31034 | 12608 |
| 9 | 基准内核 | 62 | 57537 | 5924 | 7252 | 7644 | 39728 | 8752 | 9014 | 8956 | 3725 | 550948 | 11866 | 11832 | 866500 | 55637 | 2421 | 39894 | 3331 | 4107000 | 202406 | 3846000 | 222187 | 12867 | 41526 | 20000 | 1039748 | 5748 | 4859 | 4334 | 5724 | 26536 | 2015 | 2562 | 4672 | 44312 | 22781 | 51546 | 5289 | 25625 | 11338 | 15921 | 29120 | 12444 |
| 10 | MiniOS | 59 | 4792 | 4672 | 5674 | 5861 | 18726 | 4878 | 4858 | 4928 | 2062 | 208832 | 9068 | 8511 | 366875 | 12561 | 1670 | 34904 | 2843 | 4253000 | 64484 | 2631000 | 82937 | 4117 | 9828 | 81906 | 524000 | 5490 | 1968 | 4008 | 4482 | 4490 | 859 | 922 | 1812 | 10859 | 13812 | 3484 | 4003 | 16875 | 8236 | 6200 | 8380 | 8394 |


### 双栈扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | 队列通知 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 52 | 4566 | 4508 | 5044 | 5768 | 8622 | 4700 | 4650 | 4673 | 1778 | 46557 | 8522 | 8090 | 135188 | 4928 | 1811 | 11466 | 2716 | 1274000 | 29640 | 1023496 | 76500 | 3625 | 8838 | 43968 | 188748 | 3417 | 1828 | 3606 | 4104 | 4154 | 875 | 968 | 1828 | 10156 | 13203 | 3421 | 3847 | 16718 | 7896 | 5910 | 8404 | 8188 |

### 双栈扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | 队列通知 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 52 | 32116 | 5726 | 7144 | 7552 | 19948 | 8395 | 8632 | 8560 | 4469 | 72058 | 11550 | 11481 | 510063 | 33820 | 4497 | 13692 | 3351 | 3123504 | 33703 | 3523504 | 217437 | 11914 | 13502 | 17406 | 550248 | 3550 | 4640 | 4267 | 5578 | 26526 | 2172 | 2578 | 4765 | 42156 | 21750 | 24609 | 5121 | 25343 | 11190 | 15751 | 29469 | 12232 |
| 2 | MiniOS | 51 | 4506 | 4369 | 5010 | 5638 | 8374 | 4556 | 4618 | 4568 | 1713 | 46582 | 8282 | 7888 | 135750 | 4894 | 1762 | 11182 | 2660 | 1221496 | 28734 | 1009000 | 73375 | 3601 | 8780 | 43312 | 185500 | 3311 | 1797 | 3564 | 4048 | 4246 | 859 | 953 | 1797 | 9859 | 13640 | 3609 | 3710 | 16375 | 7735 | 5786 | 8310 | 8042 |
| 3 | MiniOS | 52 | 4438 | 4392 | 5036 | 5682 | 8367 | 4599 | 4604 | 4614 | 1730 | 46896 | 8314 | 8629 | 136062 | 4815 | 1765 | 10938 | 2645 | 1228496 | 28859 | 1018000 | 74063 | 3601 | 8738 | 43531 | 192752 | 3372 | 1843 | 3472 | 4064 | 4039 | 875 | 984 | 1828 | 9843 | 12828 | 3328 | 3691 | 16250 | 7664 | 5798 | 8414 | 8153 |
| 4 | 基准内核 | 50 | 29782 | 5682 | 7008 | 7372 | 19773 | 8136 | 8321 | 8156 | 4244 | 66460 | 11168 | 11033 | 501313 | 33638 | 4214 | 13106 | 3281 | 2903000 | 37750 | 3527000 | 208875 | 11343 | 12802 | 17156 | 547000 | 3417 | 4640 | 4072 | 5424 | 27057 | 1906 | 2531 | 4484 | 40875 | 19390 | 24218 | 4988 | 24171 | 11217 | 14990 | 27490 | 11806 |
| 5 | 基准内核 | 51 | 29612 | 5591 | 6824 | 7262 | 18994 | 8085 | 8325 | 8279 | 4276 | 65382 | 11196 | 11153 | 499562 | 33113 | 4221 | 12786 | 3260 | 2884496 | 39031 | 3604496 | 213562 | 11570 | 12660 | 16875 | 565248 | 3446 | 4531 | 4128 | 5432 | 26655 | 2000 | 2515 | 4640 | 40453 | 19468 | 21609 | 4914 | 25656 | 10936 | 15446 | 28432 | 11908 |
| 6 | MiniOS | 50 | 4430 | 4385 | 4982 | 5641 | 8316 | 4542 | 4575 | 4588 | 1714 | 46320 | 8335 | 7896 | 136188 | 4828 | 1753 | 10879 | 2648 | 1246504 | 28890 | 1008504 | 76313 | 3718 | 8676 | 43125 | 191252 | 3363 | 1859 | 3530 | 3978 | 4070 | 875 | 953 | 1828 | 9843 | 12672 | 3234 | 3761 | 16312 | 7612 | 5776 | 8292 | 7996 |
| 7 | MiniOS | 52 | 4466 | 4373 | 4978 | 5652 | 8361 | 4780 | 4876 | 4581 | 1727 | 46717 | 8362 | 7906 | 136875 | 4839 | 1757 | 10931 | 2719 | 1219000 | 28406 | 1020000 | 72375 | 3570 | 8678 | 43156 | 186248 | 3312 | 1765 | 3545 | 4024 | 4100 | 859 | 968 | 1797 | 9921 | 12828 | 3265 | 3656 | 16328 | 7616 | 5722 | 8286 | 8004 |
| 8 | 基准内核 | 52 | 31326 | 5746 | 7050 | 7442 | 19762 | 8356 | 8542 | 8518 | 4442 | 67322 | 11553 | 11598 | 533437 | 35774 | 4470 | 13272 | 3366 | 3417000 | 41578 | 4092504 | 225938 | 12109 | 14015 | 18781 | 593000 | 3558 | 4640 | 4224 | 5616 | 26558 | 2078 | 2640 | 4640 | 41781 | 20265 | 24015 | 5050 | 25172 | 11266 | 16222 | 29015 | 12348 |
| 9 | 基准内核 | 52 | 31457 | 5718 | 6972 | 7400 | 19847 | 8483 | 8786 | 8678 | 4421 | 68264 | 11413 | 11433 | 520375 | 33623 | 4340 | 13646 | 3348 | 2864000 | 39234 | 3796000 | 221250 | 11546 | 13280 | 17219 | 593500 | 3507 | 4734 | 4256 | 5721 | 26392 | 1984 | 2578 | 4734 | 43687 | 19890 | 24671 | 5093 | 26093 | 11312 | 15938 | 29387 | 12352 |
| 10 | MiniOS | 54 | 4488 | 4356 | 5014 | 5599 | 8320 | 4542 | 4543 | 4554 | 1715 | 46315 | 8607 | 7856 | 135438 | 4799 | 1737 | 10566 | 2628 | 1251496 | 28750 | 1017000 | 73438 | 3554 | 8578 | 42500 | 183500 | 3295 | 1828 | 3448 | 3977 | 3978 | 859 | 953 | 1797 | 9734 | 12797 | 3250 | 3671 | 16375 | 7519 | 5683 | 8186 | 7962 |

### 双栈扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | 队列通知 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 58 | 42264 | 5648 | 6932 | 7318 | 46000 | 8208 | 8542 | 8382 | 2032 | 140400 | 11667 | 11644 | 610438 | 36648 | 1860 | 40668 | 1464 | 2877000 | 64859 | 2792496 | 213438 | 11585 | 31278 | 18343 | 762500 | 2888 | 4547 | 4180 | 5496 | 27323 | 1984 | 2578 | 4593 | 42781 | 21203 | 50218 | 5058 | 27312 | 10994 | 15356 | 28386 | 11952 |
| 2 | MiniOS | 59 | 4878 | 4788 | 5944 | 6460 | 20200 | 5130 | 5116 | 5139 | 1845 | 109790 | 9574 | 8991 | 222000 | 5685 | 1557 | 35452 | 1873 | 2528496 | 38250 | 1971496 | 85375 | 4218 | 10156 | 54281 | 331500 | 3002 | 1843 | 4121 | 4697 | 4704 | 953 | 968 | 1828 | 11093 | 14265 | 3625 | 4160 | 17484 | 8728 | 6358 | 8878 | 8734 |
| 3 | MiniOS | 59 | 4973 | 4845 | 5832 | 6284 | 20736 | 5054 | 5080 | 5072 | 1790 | 110652 | 9546 | 8994 | 224375 | 5724 | 1546 | 35306 | 1585 | 2511000 | 38218 | 1964504 | 86437 | 4125 | 10086 | 53906 | 321248 | 3029 | 1859 | 4200 | 4684 | 4677 | 875 | 1000 | 1922 | 11093 | 14375 | 3625 | 4226 | 17453 | 8704 | 6296 | 8808 | 8778 |
| 4 | 基准内核 | 58 | 42106 | 5650 | 6880 | 7292 | 48536 | 8272 | 8462 | 8494 | 2110 | 157116 | 11518 | 11626 | 628062 | 38220 | 2762 | 40848 | 3191 | 3765000 | 88203 | 4019000 | 216063 | 12000 | 16090 | 18812 | 869748 | 7510 | 18375 | 13572 | 17980 | 117712 | 4437 | 6281 | 11750 | 166468 | 33187 | 241750 | 14699 | 107625 | 32431 | 96023 | 213054 | 39381 |
| 5 | 基准内核 | 163 | 264056 | 34198 | 18317 | 21708 | 221167 | 28360 | 74565 | 31230 | 7559 | 190738 | 12197 | 12136 | 685750 | 43662 | 2735 | 37814 | 2302 | 3679000 | 90296 | 4127000 | 223000 | 12976 | 36701 | 19937 | 1256752 | 4720 | 4843 | 4442 | 5906 | 27084 | 2078 | 2640 | 4765 | 46765 | 23078 | 50843 | 5296 | 26734 | 11586 | 16542 | 29672 | 12494 |
| 6 | MiniOS | 60 | 4915 | 4798 | 5818 | 6312 | 18753 | 5016 | 5062 | 5034 | 2678 | 114507 | 9548 | 8896 | 236875 | 7855 | 2326 | 34971 | 2496 | 3004496 | 40031 | 2059000 | 88562 | 4140 | 10780 | 56656 | 380752 | 4624 | 1812 | 4026 | 4600 | 4662 | 875 | 968 | 1812 | 11172 | 14422 | 3546 | 4121 | 17562 | 9584 | 7636 | 9015 | 9482 |
| 7 | MiniOS | 61 | 4990 | 4942 | 6048 | 6547 | 20628 | 5138 | 5170 | 5187 | 2756 | 115340 | 9568 | 8998 | 250062 | 7669 | 2252 | 35228 | 2430 | 2711496 | 42953 | 1979504 | 89750 | 4117 | 10090 | 54406 | 321500 | 3650 | 1875 | 4053 | 4795 | 4690 | 890 | 1000 | 1890 | 11156 | 14609 | 3812 | 4332 | 17656 | 8855 | 6383 | 8954 | 9057 |
| 8 | 基准内核 | 58 | 46654 | 5772 | 7016 | 7486 | 48282 | 8226 | 8498 | 8492 | 2287 | 152738 | 11760 | 11554 | 716562 | 37475 | 2045 | 41875 | 1694 | 2976496 | 74312 | 3099504 | 218125 | 11367 | 42995 | 18218 | 794752 | 4379 | 4687 | 4417 | 5697 | 27329 | 2156 | 2578 | 4625 | 46375 | 20531 | 52484 | 5140 | 26328 | 11102 | 15410 | 28477 | 12433 |
| 9 | 基准内核 | 58 | 49584 | 5753 | 7003 | 7564 | 46268 | 8367 | 8504 | 8524 | 2747 | 171344 | 11472 | 11454 | 650750 | 42820 | 2664 | 40246 | 2411 | 3090000 | 80203 | 2934000 | 215563 | 12156 | 40717 | 18406 | 760752 | 4310 | 4750 | 4221 | 5599 | 26898 | 1984 | 2578 | 4672 | 46468 | 20031 | 51390 | 5050 | 25718 | 11176 | 15740 | 29157 | 12110 |
| 10 | MiniOS | 60 | 4992 | 4832 | 5876 | 6339 | 19290 | 5030 | 5038 | 5043 | 2672 | 115128 | 9366 | 8995 | 247438 | 7622 | 2145 | 33028 | 2316 | 2626000 | 38203 | 1978504 | 84625 | 4132 | 9995 | 54344 | 334500 | 4611 | 1843 | 4148 | 5270 | 4702 | 875 | 968 | 1812 | 10922 | 14390 | 3578 | 4210 | 17265 | 8416 | 6206 | 8743 | 8834 |

### 双栈扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 | UDP 向量 | TCP 向量 | 队列通知 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 59 | 69392 | 5656 | 6912 | 7588 | 45026 | 8378 | 8674 | 8532 | 3977 | 498759 | 11616 | 11542 | 880375 | 57515 | 2485 | 37190 | 3767 | 3915000 | 192734 | 4130496 | 215250 | 11515 | 21388 | 18093 | 1077000 | 6046 | 4562 | 4266 | 5724 | 26630 | 2156 | 2640 | 4765 | 43437 | 20500 | 49984 | 5031 | 26515 | 11162 | 15514 | 28877 | 12476 |
| 2 | MiniOS | 60 | 4880 | 4784 | 5752 | 6342 | 20177 | 5276 | 5366 | 5252 | 2312 | 216210 | 9694 | 8966 | 349875 | 12243 | 2214 | 35327 | 3004 | 4529000 | 67968 | 2900000 | 89000 | 4171 | 10248 | 81093 | 538248 | 5401 | 1843 | 4115 | 4682 | 4720 | 875 | 1015 | 1953 | 11093 | 14453 | 3671 | 4179 | 17750 | 8651 | 6443 | 8890 | 8850 |
| 3 | MiniOS | 64 | 4961 | 4888 | 5902 | 6454 | 20176 | 5064 | 5077 | 5090 | 2245 | 213528 | 9486 | 8958 | 357750 | 10257 | 2133 | 34974 | 3041 | 4342000 | 64078 | 2594000 | 85188 | 4242 | 10129 | 79187 | 545248 | 5590 | 1859 | 4086 | 4626 | 4615 | 953 | 968 | 1812 | 11046 | 14343 | 3640 | 4168 | 17437 | 8720 | 6414 | 9070 | 8904 |
| 4 | 基准内核 | 64 | 82136 | 6365 | 7720 | 8307 | 53228 | 8786 | 9504 | 9734 | 4469 | 536120 | 14054 | 18936 | 1783062 | 104658 | 4020 | 33640 | 4497 | 5007504 | 216265 | 4008000 | 221750 | 12976 | 48481 | 30187 | 2681248 | 7330 | 14250 | 5544 | 9263 | 79476 | 2453 | 3406 | 5078 | 102172 | 32890 | 168359 | 13527 | 94093 | 18318 | 20662 | 34902 | 16964 |
| 5 | 基准内核 | 62 | 73918 | 12621 | 7540 | 7977 | 48490 | 8845 | 9348 | 9390 | 4312 | 492170 | 12694 | 12722 | 897187 | 66977 | 3468 | 41825 | 3848 | 4178000 | 199875 | 4083000 | 228938 | 13453 | 41860 | 20594 | 1061000 | 6162 | 4797 | 4398 | 5764 | 26235 | 2000 | 2625 | 4781 | 47625 | 22406 | 56203 | 5328 | 27031 | 11538 | 16456 | 30490 | 12842 |
| 6 | MiniOS | 62 | 5042 | 4919 | 5942 | 6450 | 19348 | 5142 | 5132 | 5168 | 2274 | 206902 | 9577 | 9026 | 271687 | 12706 | 2142 | 35490 | 3126 | 3871504 | 57390 | 2731504 | 85937 | 4257 | 10320 | 79812 | 509748 | 5604 | 1843 | 4330 | 4742 | 4766 | 890 | 984 | 1859 | 11218 | 14656 | 3656 | 4242 | 17718 | 8825 | 6442 | 8940 | 8889 |
| 7 | MiniOS | 58 | 4830 | 4841 | 5694 | 6205 | 18552 | 4861 | 4866 | 4877 | 2109 | 207093 | 9236 | 8677 | 339375 | 9035 | 1709 | 35119 | 2816 | 4263000 | 65625 | 2629000 | 81687 | 4070 | 9776 | 79843 | 538252 | 5225 | 1843 | 3984 | 4533 | 4536 | 890 | 953 | 1921 | 10843 | 14203 | 3578 | 4117 | 17890 | 8639 | 6482 | 8728 | 8637 |
| 8 | 基准内核 | 58 | 69828 | 5652 | 6872 | 7490 | 45816 | 8464 | 8859 | 8880 | 3544 | 510148 | 12038 | 11431 | 798063 | 55924 | 2594 | 41590 | 3408 | 4685496 | 211703 | 4253000 | 219438 | 14007 | 40288 | 18937 | 1051752 | 5518 | 4578 | 4677 | 5746 | 26074 | 2187 | 2531 | 4562 | 43968 | 20687 | 52609 | 5011 | 25984 | 11417 | 15589 | 29040 | 12534 |
| 9 | 基准内核 | 58 | 68452 | 5976 | 7016 | 7504 | 52490 | 8746 | 9025 | 8952 | 3470 | 521584 | 11869 | 12036 | 902688 | 102316 | 5660 | 79720 | 5814 | 20870496 | 401593 | 22255496 | 896688 | 35914 | 167312 | 62968 | 4775500 | 8284 | 16531 | 11275 | 17097 | 140548 | 4718 | 2656 | 4750 | 197328 | 68468 | 311265 | 16445 | 101937 | 34244 | 74424 | 222286 | 57325 |
| 10 | MiniOS | 163 | 5120 | 4896 | 9360 | 13538 | 154110 | 21422 | 20416 | 14222 | 3347 | 295152 | 9924 | 9170 | 348937 | 10769 | 2219 | 35804 | 3218 | 5894496 | 56484 | 2114000 | 86187 | 4242 | 49720 | 78156 | 560252 | 6076 | 1922 | 4162 | 4732 | 4752 | 906 | 1000 | 1859 | 11406 | 14625 | 3703 | 4378 | 17750 | 9020 | 6432 | 8950 | 8994 |


### 网络消息扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 52 | 4568 | 4266 | 5263 | 5465 | 8588 | 4578 | 4674 | 4495 | 1812 | 48424 | 8049 | 7658 | 135750 | 4714 | 1817 | 11116 | 2085 | 1270504 | 29547 | 1007000 | 78500 | 3664 | 9024 | 43000 | 185000 | 3522 | 2000 | 3633 | 4106 | 3844 | 890 | 1000 | 1906 | 10078 | 12922 | 3453 | 3640 | 16687 | 7701 |

### 网络消息扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 51 | 29843 | 5702 | 6998 | 7366 | 19488 | 8592 | 8611 | 8478 | 4408 | 69040 | 11650 | 11057 | 508188 | 33137 | 4264 | 12770 | 3410 | 3002504 | 38000 | 3639000 | 223813 | 11765 | 13179 | 18687 | 754000 | 3503 | 4531 | 4212 | 5580 | 28278 | 1937 | 2578 | 4656 | 41062 | 19750 | 23171 | 4980 | 25734 | 11362 |
| 2 | MiniOS | 52 | 4804 | 5048 | 5864 | 5844 | 8934 | 4700 | 4987 | 4699 | 1860 | 48517 | 8592 | 7978 | 143188 | 4913 | 1882 | 11620 | 2128 | 1278000 | 28843 | 1016000 | 77250 | 3750 | 9355 | 43375 | 190748 | 3690 | 2062 | 3738 | 4046 | 4180 | 922 | 1031 | 1984 | 10625 | 13140 | 3672 | 3808 | 17062 | 7964 |
| 3 | MiniOS | 52 | 4531 | 4232 | 5249 | 5486 | 8562 | 4496 | 4512 | 4522 | 1791 | 48167 | 8144 | 7797 | 129000 | 4716 | 1837 | 11187 | 2059 | 1212504 | 28609 | 997000 | 75313 | 3789 | 9046 | 43281 | 183000 | 3447 | 2109 | 3620 | 3898 | 3953 | 937 | 1078 | 1859 | 10359 | 12922 | 3375 | 3750 | 16703 | 7928 |
| 4 | 基准内核 | 51 | 29126 | 5582 | 6792 | 7190 | 18540 | 8376 | 8384 | 8266 | 4337 | 67068 | 10983 | 10990 | 502375 | 33083 | 4276 | 13696 | 3296 | 2673496 | 39172 | 3455504 | 213125 | 11406 | 12784 | 17125 | 546252 | 3499 | 4562 | 4185 | 5436 | 26287 | 1734 | 2453 | 4546 | 37890 | 19453 | 22093 | 4902 | 25281 | 10860 |
| 5 | 基准内核 | 52 | 30474 | 5800 | 7180 | 7663 | 19906 | 8482 | 8548 | 8530 | 4512 | 69612 | 11472 | 11371 | 502687 | 32944 | 4563 | 14356 | 3467 | 3487000 | 53234 | 3660000 | 236563 | 12539 | 13620 | 17781 | 584252 | 3572 | 4687 | 4216 | 5648 | 25576 | 1953 | 2625 | 4703 | 40937 | 20093 | 24125 | 5152 | 25546 | 11406 |
| 6 | MiniOS | 50 | 4418 | 4208 | 5110 | 5576 | 8390 | 4501 | 4464 | 4475 | 1749 | 47052 | 8024 | 7625 | 130063 | 4640 | 1784 | 10538 | 2030 | 1204000 | 27843 | 993496 | 72063 | 3593 | 8852 | 42062 | 178748 | 3381 | 1953 | 3554 | 3759 | 3804 | 906 | 1015 | 1937 | 9734 | 12421 | 3234 | 3566 | 15922 | 7212 |
| 7 | MiniOS | 51 | 4570 | 4288 | 5275 | 5493 | 8541 | 4590 | 4632 | 4614 | 1799 | 47084 | 8226 | 7811 | 135312 | 4665 | 1852 | 11237 | 2078 | 1235000 | 29218 | 997504 | 75250 | 3695 | 9076 | 41875 | 174000 | 3453 | 2047 | 3668 | 3973 | 3990 | 922 | 1203 | 1968 | 10484 | 18922 | 3609 | 3839 | 25484 | 7850 |
| 8 | 基准内核 | 52 | 30520 | 5754 | 7010 | 7388 | 19458 | 8300 | 8502 | 8432 | 4452 | 68662 | 11352 | 11352 | 511375 | 33507 | 4490 | 13420 | 3371 | 2921496 | 41234 | 3592496 | 217437 | 11648 | 13619 | 17281 | 598748 | 3566 | 4781 | 4212 | 5718 | 26050 | 2109 | 2812 | 4593 | 41593 | 20687 | 26859 | 5023 | 25750 | 11325 |
| 9 | 基准内核 | 51 | 30220 | 5715 | 6998 | 7540 | 19354 | 8190 | 8368 | 8348 | 4376 | 67044 | 11147 | 11100 | 492938 | 33689 | 4533 | 13364 | 3408 | 2857504 | 38531 | 3583000 | 232375 | 11382 | 13550 | 17906 | 566000 | 3542 | 4859 | 4230 | 5770 | 26432 | 1953 | 2593 | 4703 | 40765 | 21187 | 23734 | 5199 | 25531 | 11460 |
| 10 | MiniOS | 52 | 4525 | 4486 | 6072 | 5651 | 8812 | 4610 | 4570 | 4549 | 1817 | 47361 | 8262 | 7788 | 132750 | 4790 | 1860 | 11172 | 2112 | 1240000 | 30937 | 1059000 | 79750 | 3890 | 9212 | 42968 | 173752 | 3542 | 2031 | 3748 | 5092 | 4065 | 953 | 1593 | 1984 | 10250 | 13328 | 3547 | 3769 | 16671 | 7844 |

### 网络消息扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 58 | 46276 | 5828 | 7078 | 7368 | 43550 | 8428 | 8636 | 8590 | 2284 | 161294 | 11671 | 11500 | 685313 | 36988 | 1938 | 40265 | 1458 | 2841504 | 70125 | 3034000 | 218812 | 11515 | 39218 | 19406 | 779748 | 3036 | 4687 | 4263 | 5697 | 25770 | 2031 | 2625 | 4750 | 43218 | 21515 | 50406 | 5203 | 27343 | 11352 |
| 2 | MiniOS | 58 | 4701 | 4417 | 5570 | 5718 | 37059 | 4912 | 4912 | 4940 | 1781 | 115018 | 8735 | 8432 | 237750 | 9163 | 1630 | 32943 | 1392 | 2777000 | 38937 | 1968000 | 80187 | 4007 | 9791 | 55312 | 325252 | 2968 | 1968 | 3894 | 4118 | 4282 | 953 | 1031 | 1953 | 10656 | 13687 | 3343 | 3753 | 16781 | 7785 |
| 3 | MiniOS | 58 | 4909 | 4559 | 5822 | 6014 | 19516 | 4838 | 4852 | 4822 | 1817 | 116844 | 9104 | 8544 | 236500 | 6321 | 1673 | 33406 | 1429 | 2497496 | 42984 | 2009000 | 85125 | 4164 | 10327 | 52687 | 330000 | 3117 | 2125 | 4026 | 4356 | 4348 | 937 | 1046 | 2031 | 10875 | 13547 | 3437 | 3937 | 17078 | 9278 |
| 4 | 基准内核 | 58 | 43729 | 5727 | 6910 | 7250 | 44272 | 8165 | 8274 | 8282 | 2139 | 144362 | 11175 | 11112 | 621562 | 35928 | 1894 | 39726 | 1899 | 2738000 | 66812 | 2900000 | 216500 | 11687 | 39454 | 20000 | 890500 | 3068 | 4843 | 4298 | 5642 | 25996 | 1953 | 2531 | 4562 | 41156 | 21187 | 47750 | 4898 | 25750 | 10943 |
| 5 | 基准内核 | 60 | 43230 | 5802 | 7020 | 7376 | 42772 | 8400 | 8598 | 8594 | 2124 | 145678 | 11437 | 11406 | 700188 | 36540 | 1891 | 40342 | 1626 | 3079496 | 71203 | 3452000 | 228500 | 11875 | 39623 | 18031 | 832500 | 2946 | 4859 | 4378 | 5766 | 25799 | 1953 | 2687 | 4812 | 42781 | 21531 | 50625 | 5203 | 26484 | 11405 |
| 6 | MiniOS | 60 | 4728 | 4453 | 5956 | 5961 | 17920 | 4714 | 4710 | 4719 | 1788 | 113402 | 8657 | 8182 | 221437 | 5763 | 1494 | 34205 | 1320 | 2481000 | 38703 | 1970000 | 77938 | 3937 | 9964 | 52719 | 320000 | 2931 | 1984 | 3879 | 4144 | 4206 | 968 | 1015 | 2015 | 10750 | 13671 | 3562 | 4054 | 16875 | 8260 |
| 7 | MiniOS | 59 | 4680 | 4503 | 5564 | 5748 | 18199 | 4729 | 4744 | 4684 | 1824 | 112898 | 8678 | 8220 | 221000 | 5783 | 1629 | 32965 | 1362 | 2418496 | 38390 | 1938000 | 77688 | 3898 | 9706 | 51250 | 316752 | 2952 | 1953 | 3854 | 4166 | 4500 | 922 | 1031 | 2000 | 11484 | 13296 | 3312 | 3757 | 17062 | 7844 |
| 8 | 基准内核 | 60 | 45146 | 6752 | 7197 | 7470 | 43725 | 8418 | 8520 | 8562 | 2198 | 156004 | 11554 | 11654 | 644125 | 35793 | 2219 | 39526 | 2363 | 3031000 | 65078 | 2938496 | 223125 | 12007 | 39897 | 18437 | 775500 | 2963 | 4875 | 4430 | 6004 | 26789 | 2000 | 2625 | 4828 | 43500 | 21328 | 50859 | 5109 | 27437 | 11393 |
| 9 | 基准内核 | 61 | 41776 | 5748 | 6880 | 7264 | 44396 | 8169 | 8334 | 9114 | 2095 | 147351 | 11192 | 11222 | 638375 | 36175 | 1815 | 40097 | 1665 | 2909504 | 69265 | 2934504 | 217312 | 11429 | 40175 | 17718 | 738000 | 3006 | 4640 | 4319 | 5598 | 26264 | 1922 | 2531 | 4640 | 42500 | 20656 | 49593 | 4953 | 26125 | 11086 |
| 10 | MiniOS | 60 | 4670 | 4476 | 5606 | 5720 | 18740 | 4890 | 4898 | 4925 | 1752 | 112093 | 8619 | 8221 | 221750 | 5957 | 1515 | 34244 | 1347 | 2403504 | 38578 | 1964000 | 78563 | 3984 | 9846 | 51625 | 314248 | 3034 | 2062 | 3888 | 4182 | 4306 | 937 | 1078 | 2000 | 10890 | 13562 | 3437 | 3855 | 16984 | 7866 |

### 网络消息扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 | 定时收发 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 58 | 73606 | 5736 | 6988 | 7292 | 51576 | 8108 | 8223 | 8192 | 3713 | 533392 | 11700 | 11509 | 889688 | 144746 | 5130 | 153341 | 6454 | 19108000 | 402218 | 20382496 | 775688 | 37437 | 157405 | 59031 | 4139500 | 5848 | 16796 | 9576 | 15560 | 102876 | 1968 | 6297 | 14187 | 191312 | 65000 | 255968 | 14140 | 102281 | 32213 |
| 2 | MiniOS | 61 | 9436 | 4684 | 11356 | 18406 | 122030 | 17774 | 16548 | 11858 | 3636 | 278756 | 26620 | 25628 | 1452375 | 16736 | 3210 | 101934 | 3117 | 8351000 | 110984 | 5332000 | 87375 | 9031 | 23809 | 100687 | 516248 | 5418 | 2015 | 3970 | 4265 | 4312 | 937 | 1046 | 1984 | 10593 | 13250 | 3422 | 3878 | 16812 | 7943 |
| 3 | MiniOS | 60 | 4860 | 4549 | 5804 | 6178 | 18106 | 4870 | 4862 | 4946 | 2554 | 208465 | 9096 | 8580 | 282625 | 11552 | 2435 | 35254 | 3086 | 4606000 | 68406 | 2850000 | 81562 | 4179 | 12120 | 108843 | 838752 | 5529 | 2093 | 4056 | 4402 | 4313 | 937 | 1046 | 2031 | 10797 | 14187 | 3578 | 3925 | 17500 | 8168 |
| 4 | 基准内核 | 60 | 73596 | 5674 | 6834 | 7216 | 44760 | 8104 | 8324 | 8366 | 3721 | 541764 | 11098 | 11088 | 874000 | 54422 | 2321 | 41334 | 3514 | 3965000 | 205546 | 3987000 | 222563 | 12765 | 41764 | 18656 | 1018252 | 5726 | 4703 | 4215 | 5602 | 26492 | 2062 | 2578 | 4578 | 43265 | 19984 | 51672 | 4945 | 26312 | 11238 |
| 5 | 基准内核 | 62 | 72899 | 5856 | 7112 | 7500 | 45692 | 8501 | 8764 | 8595 | 3710 | 532095 | 11597 | 11722 | 865187 | 57748 | 2382 | 29508 | 3267 | 4242000 | 184984 | 3988000 | 233625 | 12437 | 41204 | 18437 | 1072000 | 5772 | 4656 | 4330 | 5744 | 25886 | 2156 | 3156 | 4750 | 45125 | 21125 | 51359 | 5179 | 30218 | 11616 |
| 6 | MiniOS | 60 | 4870 | 4611 | 5770 | 5994 | 59918 | 5037 | 5070 | 4990 | 2166 | 207902 | 9231 | 8634 | 338375 | 9116 | 1893 | 47041 | 3446 | 8873000 | 103515 | 5202000 | 108438 | 6492 | 35760 | 78031 | 541752 | 5774 | 2125 | 4256 | 4576 | 4616 | 937 | 1062 | 3062 | 11187 | 14265 | 3546 | 6109 | 17578 | 9780 |
| 7 | MiniOS | 62 | 6576 | 9686 | 8850 | 6753 | 21424 | 4959 | 6518 | 7540 | 2807 | 237360 | 11244 | 11613 | 405562 | 15899 | 2080 | 36164 | 2939 | 4799496 | 66781 | 2927000 | 79562 | 4117 | 10580 | 78718 | 737248 | 5853 | 2015 | 4245 | 9368 | 7502 | 953 | 1031 | 2172 | 18297 | 25656 | 4921 | 3902 | 17906 | 10742 |
| 8 | 基准内核 | 99 | 75578 | 8648 | 8848 | 7797 | 51470 | 9289 | 9429 | 11980 | 3767 | 563770 | 11945 | 11965 | 912250 | 56389 | 2387 | 42604 | 3745 | 4759000 | 195390 | 3935496 | 221000 | 12789 | 41920 | 19000 | 1055500 | 5744 | 6687 | 4365 | 5742 | 27384 | 1984 | 2781 | 5000 | 43781 | 22187 | 54031 | 5097 | 27218 | 11553 |
| 9 | 基准内核 | 59 | 73254 | 5756 | 6966 | 7568 | 46767 | 8371 | 8754 | 8415 | 3673 | 523896 | 11564 | 11690 | 854250 | 60108 | 2681 | 35648 | 3999 | 22175000 | 338437 | 18382000 | 815312 | 37601 | 95899 | 59437 | 4595248 | 7541 | 11781 | 10587 | 16904 | 132838 | 5593 | 8218 | 116515 | 260984 | 69140 | 229093 | 17894 | 74281 | 30740 |
| 10 | MiniOS | 60 | 7914 | 7135 | 12038 | 10382 | 35480 | 14680 | 5255 | 20228 | 3187 | 299082 | 36582 | 29270 | 1260437 | 14472 | 3078 | 109128 | 3319 | 8794000 | 111328 | 5570504 | 220687 | 4265 | 104510 | 191437 | 1820252 | 6926 | 4578 | 5974 | 5893 | 10169 | 2109 | 2484 | 4609 | 49359 | 45140 | 3609 | 3910 | 38703 | 21106 |


### IPC 扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 52 | 4718 | 4414 | 5410 | 5991 | 9601 | 4546 | 4576 | 4576 | 1714 | 47481 | 8978 | 8093 | 136250 | 4812 | 1704 | 11108 | 2154 | 1262496 | 30203 | 1024496 | 78000 | 3789 | 9352 | 42187 | 211500 | 3549 | 2031 | 3765 | 3995 | 4240 | 937 | 1047 | 2000 | 10422 | 12953 | 3390 | 3808 | 16547 |

### IPC 扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 54 | 31712 | 5858 | 7032 | 7468 | 20063 | 8998 | 9211 | 8716 | 4515 | 71386 | 11747 | 11706 | 626125 | 37729 | 4816 | 14664 | 3562 | 3313504 | 45359 | 4476496 | 231562 | 11960 | 13984 | 18125 | 604000 | 3600 | 4953 | 4222 | 5856 | 27316 | 2218 | 2656 | 4828 | 43500 | 21812 | 25484 | 5265 | 27890 |
| 2 | MiniOS | 52 | 4650 | 4310 | 5161 | 5647 | 8692 | 4409 | 4504 | 4460 | 1786 | 49476 | 8910 | 8134 | 141125 | 4926 | 1753 | 9454 | 2148 | 1250000 | 30750 | 999496 | 81938 | 3781 | 9232 | 42031 | 195248 | 3500 | 1968 | 3706 | 4013 | 4253 | 953 | 1062 | 2000 | 10281 | 12703 | 3500 | 3765 | 16562 |
| 3 | MiniOS | 52 | 4886 | 4383 | 5294 | 5780 | 9059 | 4580 | 4654 | 4616 | 1806 | 47884 | 8517 | 8417 | 132062 | 4938 | 1796 | 9530 | 2156 | 1281000 | 29156 | 987000 | 78688 | 3828 | 9156 | 41906 | 185500 | 3488 | 2015 | 3772 | 4080 | 4211 | 922 | 1046 | 1937 | 10625 | 13390 | 3453 | 3832 | 16593 |
| 4 | 基准内核 | 54 | 35160 | 6225 | 7352 | 7564 | 21749 | 8766 | 8998 | 9182 | 4924 | 74388 | 11786 | 12231 | 581875 | 36157 | 4445 | 13847 | 3452 | 3035496 | 36859 | 3554000 | 224875 | 11343 | 14026 | 17219 | 601748 | 3560 | 4890 | 4204 | 5796 | 27162 | 2218 | 2640 | 4781 | 40875 | 20781 | 24500 | 5257 | 26500 |
| 5 | 基准内核 | 54 | 29350 | 5628 | 6841 | 7262 | 18853 | 8610 | 8378 | 8184 | 4268 | 78906 | 11827 | 11596 | 491687 | 34725 | 4365 | 13902 | 3403 | 3305000 | 39156 | 3712000 | 207813 | 11320 | 12768 | 17281 | 570752 | 3451 | 4546 | 4060 | 5636 | 26211 | 1890 | 2593 | 4453 | 39046 | 19343 | 27343 | 4921 | 27281 |
| 6 | MiniOS | 52 | 4598 | 4264 | 5178 | 5624 | 8652 | 4435 | 4487 | 4462 | 1771 | 46389 | 8492 | 8102 | 134438 | 4817 | 1804 | 11640 | 2073 | 1219000 | 28406 | 993000 | 77250 | 3781 | 8968 | 40875 | 183000 | 3424 | 2000 | 3727 | 3928 | 4291 | 953 | 1062 | 2015 | 10562 | 13328 | 3906 | 3867 | 16437 |
| 7 | MiniOS | 51 | 4518 | 4284 | 5078 | 5925 | 8662 | 4411 | 4466 | 4450 | 1662 | 48172 | 8432 | 7810 | 136312 | 4615 | 1660 | 10896 | 2085 | 1260496 | 28515 | 998496 | 74938 | 3695 | 8600 | 41062 | 190248 | 3355 | 1968 | 3648 | 3880 | 4112 | 937 | 1062 | 2031 | 10375 | 12921 | 3625 | 3925 | 16312 |
| 8 | 基准内核 | 51 | 30420 | 5565 | 6869 | 7224 | 18528 | 8085 | 8184 | 8112 | 4268 | 67036 | 11128 | 11114 | 504000 | 31914 | 4571 | 13206 | 3333 | 3077496 | 44968 | 4171000 | 211750 | 11125 | 13258 | 20281 | 559000 | 3903 | 4515 | 4076 | 5440 | 27352 | 1953 | 2500 | 4546 | 39468 | 19656 | 26375 | 4914 | 24984 |
| 9 | 基准内核 | 54 | 30682 | 5784 | 7086 | 7378 | 19700 | 8756 | 8439 | 8326 | 4429 | 72584 | 11734 | 11714 | 506812 | 34491 | 4443 | 13900 | 3374 | 3061504 | 41078 | 3658000 | 219812 | 11500 | 13879 | 19625 | 567000 | 3539 | 4625 | 4135 | 5650 | 26090 | 1968 | 2593 | 4765 | 42234 | 20218 | 23984 | 5136 | 27000 |
| 10 | MiniOS | 52 | 4604 | 4309 | 5222 | 5648 | 8666 | 4444 | 4490 | 4502 | 1704 | 46060 | 8315 | 7946 | 133000 | 4747 | 1709 | 11458 | 2057 | 1237496 | 28406 | 988000 | 78750 | 3789 | 8878 | 41062 | 182748 | 3411 | 1984 | 3714 | 4004 | 4386 | 906 | 1015 | 1890 | 10281 | 12703 | 3406 | 3820 | 17156 |

### IPC 扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 60 | 44269 | 5740 | 7054 | 7454 | 45904 | 8308 | 8464 | 8486 | 2011 | 139424 | 11557 | 11556 | 637500 | 36263 | 1907 | 41410 | 2450 | 3030000 | 97234 | 3079000 | 221250 | 12492 | 25972 | 19281 | 794000 | 3452 | 4828 | 4284 | 5808 | 18829 | 2031 | 2609 | 4781 | 44140 | 21125 | 37578 | 5175 | 26828 |
| 2 | MiniOS | 61 | 5004 | 4667 | 5812 | 6228 | 20214 | 4824 | 4894 | 4920 | 2485 | 109582 | 9314 | 8852 | 240125 | 6903 | 1953 | 29162 | 1693 | 2492000 | 41531 | 1808000 | 84750 | 4117 | 10232 | 52750 | 313748 | 3397 | 1968 | 4080 | 4367 | 4615 | 953 | 1078 | 2000 | 11968 | 14281 | 3703 | 4171 | 17484 |
| 3 | MiniOS | 59 | 4854 | 4600 | 5663 | 6056 | 19138 | 4769 | 4730 | 4759 | 2229 | 109122 | 8964 | 8575 | 242312 | 6104 | 1937 | 30360 | 1675 | 2394000 | 40812 | 1847000 | 81312 | 4054 | 9970 | 51250 | 323000 | 3928 | 1906 | 3984 | 4194 | 4470 | 906 | 1031 | 1921 | 11093 | 13625 | 3578 | 4054 | 17093 |
| 4 | 基准内核 | 62 | 46801 | 6281 | 7238 | 7648 | 38424 | 8545 | 8770 | 8679 | 2610 | 204640 | 11824 | 11785 | 675875 | 37966 | 2331 | 36220 | 1947 | 3060000 | 93406 | 3227504 | 226875 | 12195 | 13356 | 20000 | 828252 | 3539 | 4703 | 4250 | 5909 | 18764 | 2015 | 2640 | 4796 | 45125 | 21750 | 51750 | 5265 | 26843 |
| 5 | 基准内核 | 60 | 46243 | 5828 | 7058 | 7422 | 35806 | 8374 | 8429 | 8470 | 2737 | 196092 | 11556 | 11529 | 648375 | 39045 | 2571 | 33820 | 2046 | 3104000 | 92922 | 2959000 | 215375 | 12406 | 34732 | 18687 | 807000 | 4018 | 4734 | 4172 | 5720 | 21638 | 1968 | 2640 | 4687 | 43687 | 20812 | 49718 | 5082 | 25562 |
| 6 | MiniOS | 60 | 4986 | 4572 | 5778 | 6008 | 18646 | 4744 | 4741 | 4807 | 2131 | 107816 | 9020 | 8598 | 233875 | 7193 | 2010 | 29806 | 1629 | 2425000 | 40843 | 1931504 | 81938 | 4093 | 9987 | 55062 | 315748 | 4068 | 1937 | 4018 | 4214 | 4518 | 937 | 1062 | 1968 | 11203 | 13562 | 3656 | 4046 | 17156 |
| 7 | MiniOS | 60 | 4946 | 4612 | 5677 | 6100 | 20089 | 4770 | 4806 | 4821 | 2362 | 108996 | 9339 | 8814 | 232500 | 6533 | 1869 | 31194 | 1874 | 2456000 | 40547 | 1828000 | 83625 | 4086 | 10258 | 57437 | 354000 | 3847 | 1968 | 4066 | 4307 | 4581 | 953 | 1047 | 1968 | 11343 | 13984 | 3687 | 4152 | 17312 |
| 8 | 基准内核 | 60 | 46524 | 5924 | 7208 | 7694 | 45182 | 8586 | 8808 | 8584 | 2767 | 189234 | 11920 | 11898 | 667687 | 44291 | 2925 | 40950 | 2857 | 3351504 | 83765 | 3170496 | 231312 | 11593 | 38422 | 18781 | 837252 | 4521 | 4812 | 4255 | 5732 | 26606 | 2015 | 2625 | 4796 | 44156 | 21921 | 51312 | 5148 | 26922 |
| 9 | 基准内核 | 60 | 49530 | 5865 | 7180 | 7636 | 44872 | 8433 | 8688 | 8622 | 2866 | 182570 | 11810 | 11796 | 678750 | 44491 | 2896 | 32140 | 2472 | 3167000 | 87562 | 3071496 | 217500 | 11671 | 41640 | 18750 | 836252 | 4560 | 4765 | 4341 | 5732 | 25578 | 2000 | 2609 | 4703 | 43171 | 21640 | 50531 | 5210 | 27547 |
| 10 | MiniOS | 60 | 4872 | 4500 | 5658 | 6038 | 19161 | 4696 | 4696 | 4730 | 2747 | 112584 | 8932 | 8714 | 270813 | 8678 | 2129 | 34449 | 1978 | 2660000 | 40437 | 1982504 | 80750 | 4023 | 9900 | 50594 | 330000 | 4671 | 1937 | 3952 | 4204 | 4438 | 922 | 1015 | 1890 | 10906 | 13515 | 3515 | 4039 | 16843 |

### IPC 扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 59 | 69119 | 5866 | 7082 | 7408 | 51654 | 8426 | 8408 | 8400 | 4120 | 531608 | 11552 | 11472 | 838000 | 62649 | 3343 | 40828 | 3963 | 4052504 | 183625 | 3861000 | 222187 | 11789 | 41288 | 17750 | 1094000 | 6324 | 4765 | 4376 | 5858 | 19096 | 2015 | 2609 | 4796 | 41687 | 23734 | 37015 | 5343 | 27687 |
| 2 | MiniOS | 68 | 5400 | 4906 | 5944 | 6236 | 18113 | 4862 | 4903 | 4910 | 2635 | 221672 | 12643 | 10560 | 453688 | 15029 | 2206 | 99256 | 3035 | 8746000 | 118156 | 5414496 | 235750 | 6250 | 80130 | 116625 | 904500 | 6023 | 4609 | 9326 | 11242 | 14869 | 2171 | 2437 | 3812 | 31906 | 64734 | 6562 | 9109 | 51484 |
| 3 | MiniOS | 160 | 8687 | 9275 | 7094 | 14501 | 47974 | 14591 | 13424 | 23316 | 2305 | 397528 | 18783 | 30148 | 1150125 | 17474 | 3027 | 112174 | 3722 | 9824000 | 134297 | 5540000 | 241250 | 9796 | 92434 | 192000 | 1796500 | 6878 | 4546 | 12593 | 16454 | 4620 | 1281 | 1265 | 6687 | 87265 | 44422 | 14156 | 10578 | 94312 |
| 4 | 基准内核 | 61 | 466726 | 18020 | 17834 | 21388 | 193279 | 27326 | 36148 | 30418 | 5288 | 891928 | 33168 | 32820 | 3996375 | 178318 | 5448 | 151316 | 5414 | 20375496 | 358625 | 19890504 | 339625 | 34179 | 65611 | 64000 | 4081500 | 7537 | 14797 | 10970 | 15996 | 89140 | 4281 | 2687 | 4734 | 163062 | 63203 | 270500 | 14164 | 33750 |
| 5 | 基准内核 | 160 | 293798 | 12317 | 19410 | 19995 | 201672 | 23851 | 28503 | 26845 | 5076 | 774952 | 22027 | 16470 | 2175687 | 103332 | 4873 | 39706 | 4620 | 13439496 | 356390 | 9726000 | 473125 | 26289 | 87016 | 48593 | 2789252 | 7765 | 5187 | 7798 | 8730 | 58186 | 5062 | 6843 | 11687 | 88406 | 57078 | 175281 | 8632 | 83328 |
| 6 | MiniOS | 60 | 5040 | 4802 | 7702 | 6214 | 43988 | 5002 | 5348 | 5534 | 3187 | 281497 | 10889 | 10752 | 577063 | 14956 | 2529 | 29172 | 3068 | 6028496 | 86109 | 3887000 | 86000 | 4187 | 10683 | 99375 | 797752 | 5395 | 2031 | 4356 | 4838 | 4701 | 968 | 1062 | 2031 | 11609 | 14640 | 3765 | 4320 | 17843 |
| 7 | MiniOS | 63 | 4981 | 4676 | 5851 | 6210 | 26293 | 4842 | 4900 | 4892 | 2370 | 287757 | 9459 | 8854 | 503000 | 14981 | 2472 | 43258 | 3061 | 6165000 | 81453 | 3765496 | 84875 | 4234 | 10806 | 100093 | 774248 | 5334 | 2015 | 4144 | 4369 | 4690 | 968 | 1062 | 2000 | 11547 | 14187 | 3734 | 4203 | 17468 |
| 8 | 基准内核 | 61 | 113966 | 5992 | 7708 | 7870 | 62628 | 8947 | 9407 | 9036 | 4043 | 944083 | 12518 | 12534 | 1342812 | 93438 | 4063 | 4644 | 3796 | 6213504 | 319922 | 5402504 | 222125 | 11984 | 2332 | 20093 | 1507000 | 5914 | 4781 | 4637 | 6100 | 37315 | 2031 | 2640 | 4781 | 46734 | 26781 | 75437 | 5308 | 28265 |
| 9 | 基准内核 | 61 | 114473 | 6029 | 7434 | 7796 | 60794 | 9068 | 9236 | 9012 | 4191 | 902854 | 12309 | 12175 | 1309250 | 87500 | 3819 | 11024 | 3858 | 7200504 | 325453 | 5894504 | 233187 | 16203 | 21564 | 19218 | 1652500 | 6037 | 4812 | 5153 | 9454 | 35737 | 2625 | 2703 | 4922 | 48281 | 22390 | 78968 | 5371 | 29390 |
| 10 | MiniOS | 60 | 5067 | 4754 | 5936 | 6298 | 27876 | 6930 | 7512 | 6379 | 2584 | 289608 | 9568 | 8957 | 503000 | 13940 | 2499 | 15060 | 2997 | 5922000 | 83781 | 3816000 | 88125 | 4421 | 11044 | 91562 | 757748 | 5549 | 2078 | 4328 | 4452 | 4958 | 984 | 1093 | 2093 | 11609 | 14453 | 3765 | 4265 | 17531 |


## Shell 信号修正前的首次对照

### 首次 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 54 | 4731 | 4354 | 5304 | 5792 | 8780 | 4511 | 4629 | 4572 | 1728 | 48376 | 8581 | 8512 | 138875 | 4896 | 1742 | 11414 | 2101 | 1261496 | 29390 | 1008504 | 79187 | 3836 | 8917 | 42094 | 187500 | 3475 | 2000 | 3762 | 4106 | 4452 | 953 | 1062 | 2046 | 10718 | 13031 | 3453 | 3867 | 16796 |

### 首次 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 52 | 31668 | 6148 | 7442 | 7588 | 19722 | 9224 | 8854 | 8780 | 4560 | 72041 | 12038 | 11755 | 545625 | 36955 | 4640 | 13898 | 3557 | 3123496 | 37843 | 3985000 | 230812 | 11867 | 14036 | 18625 | 657252 | 3677 | 4781 | 4330 | 5838 | 26810 | 2031 | 2687 | 4937 | 44078 | 22250 | 26281 | 5460 | 26203 |
| 2 | MiniOS | 52 | 4645 | 4278 | 5118 | 5558 | 8597 | 4397 | 4480 | 4488 | 1701 | 46934 | 8578 | 8050 | 134687 | 4792 | 1701 | 10556 | 2082 | 1274504 | 28781 | 998504 | 78000 | 3828 | 8861 | 41562 | 186752 | 3595 | 1968 | 3854 | 4026 | 4414 | 937 | 1047 | 1953 | 11312 | 19875 | 3562 | 3957 | 17875 |
| 3 | MiniOS | 53 | 4614 | 4296 | 5174 | 5610 | 8576 | 4477 | 4512 | 4512 | 1693 | 46962 | 8309 | 7934 | 134312 | 4749 | 1722 | 9016 | 2079 | 1262496 | 29078 | 1008496 | 75187 | 3726 | 8941 | 41531 | 194500 | 3457 | 1953 | 3639 | 3948 | 4203 | 1000 | 1047 | 1953 | 10422 | 13015 | 3390 | 3753 | 16671 |
| 4 | 基准内核 | 54 | 32101 | 5808 | 7120 | 7456 | 19812 | 8344 | 8584 | 8508 | 4478 | 69071 | 11647 | 11614 | 521250 | 32756 | 4506 | 13469 | 4168 | 3238504 | 42859 | 3916496 | 219563 | 11750 | 13665 | 18812 | 657748 | 3605 | 4687 | 4221 | 5684 | 27105 | 2000 | 2609 | 4718 | 44031 | 21750 | 24140 | 5289 | 26921 |
| 5 | 基准内核 | 52 | 31583 | 5854 | 7154 | 7488 | 20054 | 8394 | 8568 | 8536 | 4559 | 71182 | 11702 | 11536 | 530187 | 35086 | 4541 | 13448 | 3473 | 3493000 | 41531 | 3653504 | 232250 | 11703 | 13824 | 19062 | 589752 | 3654 | 4937 | 4283 | 5801 | 27156 | 2125 | 2890 | 5171 | 44359 | 21234 | 25312 | 5285 | 27125 |
| 6 | MiniOS | 52 | 4674 | 4404 | 5378 | 5748 | 8973 | 4554 | 4648 | 4649 | 1756 | 47089 | 8588 | 8263 | 137000 | 4873 | 1787 | 11505 | 2137 | 1310000 | 28937 | 997504 | 78125 | 3796 | 9201 | 41562 | 192000 | 3515 | 2047 | 3820 | 4123 | 4357 | 937 | 1078 | 2015 | 11265 | 13218 | 3390 | 3921 | 17031 |
| 7 | MiniOS | 52 | 4700 | 4442 | 5426 | 5802 | 8829 | 4530 | 4507 | 4542 | 1737 | 47282 | 8460 | 8043 | 136750 | 4731 | 1740 | 11340 | 2101 | 1282496 | 28968 | 1009000 | 78563 | 3953 | 8890 | 41937 | 195000 | 3489 | 1968 | 3760 | 3952 | 4250 | 922 | 1015 | 1921 | 10750 | 12968 | 3437 | 3843 | 16859 |
| 8 | 基准内核 | 62 | 31430 | 5938 | 7327 | 7636 | 20264 | 8716 | 8760 | 8784 | 4549 | 72852 | 11761 | 11636 | 559750 | 34784 | 4491 | 13726 | 3431 | 3139000 | 39875 | 3903504 | 222875 | 11750 | 13936 | 18969 | 640000 | 3601 | 4859 | 4446 | 6149 | 28410 | 2062 | 2703 | 5000 | 50015 | 21656 | 24078 | 5433 | 26796 |
| 9 | 基准内核 | 54 | 31022 | 5904 | 7153 | 7490 | 19600 | 8473 | 8554 | 8414 | 4456 | 69816 | 11766 | 11706 | 522312 | 34042 | 4439 | 13924 | 4037 | 3027000 | 40031 | 3659000 | 219500 | 12125 | 13378 | 17312 | 582748 | 3619 | 4843 | 4267 | 5798 | 26624 | 2171 | 2828 | 4703 | 43375 | 20812 | 23656 | 5292 | 27687 |
| 10 | MiniOS | 54 | 4705 | 4324 | 5164 | 5673 | 8631 | 4454 | 4524 | 4513 | 1691 | 46802 | 8303 | 8070 | 135625 | 4736 | 1681 | 11052 | 2084 | 1233000 | 29375 | 1022496 | 75125 | 3781 | 8915 | 41594 | 184500 | 3393 | 2015 | 3626 | 3963 | 4292 | 906 | 1031 | 1953 | 10500 | 13140 | 3328 | 3824 | 16656 |

### 首次 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 63 | 47078 | 5839 | 7206 | 7633 | 46630 | 8719 | 8748 | 8744 | 3068 | 157580 | 11938 | 11838 | 670438 | 38722 | 2096 | 41233 | 1699 | 3150496 | 83734 | 3079496 | 227750 | 12632 | 41502 | 18531 | 836752 | 3246 | 5000 | 4332 | 5764 | 26220 | 2234 | 2593 | 4750 | 44609 | 21375 | 52156 | 5339 | 27406 |
| 2 | MiniOS | 59 | 5036 | 4610 | 5856 | 6216 | 21362 | 4886 | 4754 | 4886 | 1950 | 110354 | 9297 | 8872 | 228875 | 6628 | 1803 | 34863 | 1520 | 2606504 | 39562 | 1952504 | 82125 | 4289 | 10388 | 52875 | 327252 | 3486 | 2015 | 4020 | 4302 | 4696 | 1000 | 1078 | 1937 | 11312 | 14500 | 3640 | 4230 | 17078 |
| 3 | MiniOS | 60 | 4947 | 4686 | 5927 | 6310 | 21555 | 4866 | 4904 | 4952 | 2022 | 111019 | 9339 | 8866 | 238250 | 7995 | 1799 | 35265 | 1544 | 2642504 | 41328 | 1992000 | 85063 | 4250 | 10448 | 51593 | 322000 | 3331 | 1953 | 4115 | 4369 | 4626 | 968 | 1078 | 2031 | 11265 | 14500 | 3640 | 4144 | 17828 |
| 4 | 基准内核 | 59 | 48528 | 5791 | 7037 | 7513 | 34103 | 8284 | 8522 | 8512 | 2391 | 219370 | 11588 | 11542 | 621063 | 34047 | 2361 | 32438 | 2973 | 5874000 | 102296 | 4817504 | 230438 | 12390 | 36006 | 20750 | 868000 | 3497 | 4656 | 4424 | 5724 | 19570 | 1984 | 2625 | 4718 | 43031 | 22922 | 38797 | 5140 | 26750 |
| 5 | 基准内核 | 62 | 44991 | 5954 | 7252 | 7704 | 34978 | 8658 | 8817 | 8798 | 2855 | 221576 | 11997 | 12094 | 671250 | 35559 | 2323 | 40970 | 2793 | 3401496 | 93906 | 3107504 | 232062 | 11968 | 4338 | 19312 | 802000 | 3666 | 4968 | 4388 | 6104 | 19971 | 2031 | 2656 | 4781 | 45093 | 21609 | 36093 | 5230 | 28937 |
| 6 | MiniOS | 62 | 5042 | 4721 | 5996 | 6213 | 20946 | 4872 | 4860 | 4794 | 2006 | 109312 | 9326 | 8862 | 227625 | 6570 | 1703 | 31728 | 1485 | 2883000 | 40156 | 1950504 | 84000 | 4070 | 10332 | 52781 | 324000 | 3336 | 2093 | 4086 | 4404 | 4626 | 937 | 1031 | 1968 | 11859 | 14390 | 3890 | 4203 | 17671 |
| 7 | MiniOS | 58 | 4913 | 4550 | 5838 | 5922 | 20178 | 4724 | 4696 | 4748 | 1803 | 109058 | 10074 | 8779 | 225125 | 6118 | 1632 | 35006 | 1395 | 2644496 | 40671 | 1938504 | 81750 | 3961 | 10065 | 49906 | 315000 | 3136 | 1937 | 3938 | 4174 | 4442 | 968 | 1046 | 2062 | 10906 | 13921 | 3547 | 4054 | 16922 |
| 8 | 基准内核 | 64 | 44762 | 5737 | 6906 | 7326 | 48564 | 8882 | 9426 | 9240 | 2464 | 149678 | 11596 | 11402 | 632688 | 36576 | 1959 | 40170 | 2069 | 2857504 | 74296 | 2946496 | 219312 | 11445 | 40807 | 18406 | 764248 | 3121 | 4546 | 4233 | 5628 | 26378 | 1906 | 2531 | 4625 | 41640 | 21578 | 50312 | 5253 | 26406 |
| 9 | 基准内核 | 58 | 45709 | 5676 | 6888 | 7309 | 46026 | 8198 | 8386 | 8291 | 1980 | 139792 | 11336 | 11266 | 665250 | 35604 | 1920 | 40916 | 1457 | 2829496 | 63968 | 2806504 | 210437 | 11968 | 37146 | 18375 | 757248 | 2925 | 4562 | 4147 | 5603 | 26209 | 1968 | 2578 | 4625 | 42265 | 20125 | 50531 | 5160 | 26000 |
| 10 | MiniOS | 58 | 4893 | 4544 | 5820 | 6044 | 20364 | 4664 | 4744 | 4700 | 1780 | 106800 | 9060 | 8698 | 217687 | 5751 | 1748 | 35279 | 1372 | 2541496 | 37406 | 1913504 | 81375 | 4234 | 10170 | 50250 | 318748 | 3030 | 1953 | 4038 | 4241 | 4526 | 906 | 1031 | 1937 | 11031 | 13875 | 3593 | 4011 | 17312 |

### 首次 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 59 | 71219 | 5566 | 6812 | 7277 | 49674 | 8218 | 8384 | 8110 | 3754 | 504438 | 11290 | 11361 | 807375 | 53811 | 2337 | 40719 | 3342 | 3764504 | 195328 | 3619000 | 212312 | 11984 | 41704 | 17437 | 1040000 | 5617 | 4531 | 4605 | 5478 | 25690 | 1968 | 2547 | 4578 | 39922 | 19843 | 51781 | 5000 | 26203 |
| 2 | MiniOS | 59 | 4744 | 4472 | 5579 | 5857 | 18604 | 4619 | 4641 | 4668 | 2127 | 206993 | 8721 | 8206 | 369188 | 12031 | 1651 | 34546 | 2664 | 4207000 | 65437 | 2696000 | 79750 | 3890 | 9794 | 77687 | 550752 | 5324 | 1984 | 3938 | 4236 | 4383 | 906 | 1015 | 1906 | 10703 | 13468 | 3671 | 3933 | 16656 |
| 3 | MiniOS | 61 | 4878 | 4604 | 5642 | 6086 | 20727 | 5044 | 5099 | 4876 | 2147 | 198934 | 9098 | 8648 | 356375 | 11144 | 1661 | 34698 | 2681 | 4168000 | 63750 | 2647496 | 82000 | 4070 | 10182 | 78312 | 497000 | 5028 | 1937 | 3972 | 4200 | 4437 | 922 | 1031 | 1953 | 11031 | 13578 | 3796 | 4132 | 17000 |
| 4 | 基准内核 | 60 | 68802 | 5816 | 7114 | 7690 | 51228 | 8665 | 8935 | 8849 | 3639 | 527372 | 11745 | 12350 | 767500 | 54684 | 2479 | 38608 | 3215 | 3942000 | 180843 | 4001000 | 226687 | 11875 | 28786 | 20750 | 1257252 | 6489 | 4797 | 4326 | 5760 | 26151 | 2015 | 2640 | 5406 | 44656 | 21953 | 51343 | 5226 | 27203 |
| 5 | 基准内核 | 162 | 72311 | 5888 | 7268 | 7696 | 48729 | 8571 | 8892 | 8832 | 3871 | 534342 | 12718 | 12184 | 828875 | 53577 | 2298 | 42170 | 3422 | 3984000 | 192437 | 4164000 | 219687 | 12179 | 32136 | 19250 | 1038252 | 5629 | 4640 | 4288 | 5766 | 26235 | 2031 | 2609 | 4734 | 44843 | 21812 | 52609 | 5089 | 26765 |
| 6 | MiniOS | 58 | 4798 | 4501 | 5560 | 5925 | 19122 | 4654 | 4718 | 4696 | 2051 | 202772 | 8872 | 8446 | 355625 | 10576 | 1811 | 35026 | 2607 | 3925000 | 61078 | 2374000 | 88000 | 4000 | 10082 | 79125 | 531248 | 5066 | 1906 | 3962 | 4178 | 4432 | 906 | 1000 | 1890 | 11062 | 13468 | 3546 | 3992 | 16656 |
| 7 | MiniOS | 58 | 5078 | 4571 | 5878 | 6144 | 19470 | 4718 | 4748 | 4800 | 2088 | 208566 | 9048 | 8662 | 355188 | 11542 | 1626 | 34874 | 4065 | 7777504 | 100218 | 4573000 | 110812 | 4984 | 13970 | 112312 | 814000 | 7479 | 2062 | 6065 | 6002 | 5684 | 906 | 1015 | 2000 | 11640 | 13812 | 3609 | 4101 | 17234 |
| 8 | 基准内核 | 60 | 71403 | 6210 | 7168 | 7586 | 53556 | 8530 | 10397 | 11507 | 4216 | 552388 | 37873 | 41988 | 4646438 | 144378 | 5790 | 71796 | 6331 | 23488000 | 591062 | 18527000 | 870625 | 31070 | 167502 | 24844 | 3640752 | 7589 | 12953 | 7334 | 13180 | 67156 | 4718 | 7765 | 19297 | 207953 | 64125 | 233265 | 7640 | 49609 |
| 9 | 基准内核 | 182 | 239800 | 14931 | 15718 | 17086 | 169782 | 27668 | 23012 | 18549 | 5243 | 566781 | 11847 | 12058 | 961312 | 64002 | 3548 | 21628 | 3662 | 4492000 | 159359 | 4462504 | 229125 | 11937 | 39020 | 18375 | 999752 | 6151 | 4828 | 4425 | 5818 | 25194 | 2031 | 3015 | 5546 | 49328 | 37093 | 88171 | 14460 | 27187 |
| 10 | MiniOS | 60 | 5048 | 4657 | 5924 | 6271 | 20154 | 4814 | 4860 | 4912 | 2436 | 205694 | 9264 | 8756 | 358000 | 12610 | 1673 | 34974 | 2690 | 4210000 | 64171 | 2674504 | 83437 | 4132 | 10350 | 79187 | 544500 | 5500 | 2000 | 4022 | 4380 | 4528 | 921 | 1047 | 1953 | 11109 | 14187 | 3578 | 4082 | 17218 |

### 程序启动初测（与对照部分重叠）

- 1 核 spawnp 原始值（ns）[276000, 297008, 276000, 301008, 294992]
- 1 核 fork-execvp 原始值（ns）[463008, 455008, 466000, 464000, 495008]
- 4 核 spawnp 原始值（ns）[640992, 818000, 798000, 790992, 707008]
- 4 核 fork-execvp 原始值（ns）[1134992, 946000, 926000, 948000, 866992]

### PATH 扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 51 | 4679 | 4465 | 5198 | 5398 | 8300 | 4361 | 4428 | 4431 | 1652 | 46282 | 7937 | 7578 | 131375 | 4632 | 1666 | 10754 | 2032 | 1215000 | 27875 | 992496 | 72688 | 3804 | 8540 | 40062 | 182748 | 3354 | 1968 | 3638 | 3838 | 4054 | 922 | 1031 | 1953 | 9718 | 12250 | 3281 | 3617 | 16156 |

### PATH 扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 51 | 29824 | 5731 | 6963 | 7386 | 19202 | 8406 | 8446 | 8390 | 13547 | 96597 | 11256 | 11250 | 527250 | 35647 | 4305 | 13063 | 3963 | 2964000 | 39562 | 3714496 | 211500 | 11367 | 13042 | 18656 | 588252 | 3493 | 4718 | 4137 | 5602 | 27592 | 1906 | 2531 | 4578 | 41703 | 20156 | 24484 | 5074 | 26140 |
| 2 | MiniOS | 52 | 4750 | 4313 | 5266 | 5612 | 8912 | 4574 | 4570 | 4568 | 1748 | 47211 | 8441 | 8200 | 142437 | 4881 | 1743 | 19696 | 4769 | 3307000 | 29031 | 2971496 | 116125 | 3929 | 15453 | 42031 | 541000 | 7189 | 2031 | 7886 | 4092 | 4253 | 922 | 1062 | 1953 | 10265 | 12953 | 3406 | 3793 | 16640 |
| 3 | MiniOS | 52 | 4608 | 4279 | 5188 | 5548 | 8754 | 4410 | 4502 | 4474 | 1712 | 47095 | 8262 | 7786 | 133062 | 4761 | 1705 | 8830 | 2043 | 1215000 | 28015 | 1026504 | 74875 | 3820 | 8874 | 40750 | 188500 | 3412 | 2109 | 3624 | 3868 | 4114 | 921 | 1015 | 1921 | 9890 | 12484 | 3297 | 3625 | 16046 |
| 4 | 基准内核 | 51 | 30914 | 5654 | 6898 | 7282 | 19158 | 8122 | 8702 | 8322 | 4251 | 66596 | 11574 | 11286 | 518625 | 33146 | 4183 | 13040 | 3376 | 2705496 | 37297 | 3570504 | 221750 | 11875 | 13048 | 19437 | 580500 | 3469 | 4562 | 4112 | 5540 | 26741 | 1937 | 2515 | 4500 | 40531 | 19984 | 23437 | 4878 | 24734 |
| 5 | 基准内核 | 52 | 31808 | 5790 | 7103 | 7463 | 19971 | 8511 | 8714 | 9023 | 4483 | 84966 | 11704 | 11994 | 560875 | 34715 | 4380 | 13692 | 3361 | 3045504 | 49156 | 3495000 | 224313 | 12210 | 13652 | 18343 | 592752 | 3646 | 4687 | 4115 | 5576 | 26133 | 2125 | 2562 | 4625 | 42812 | 20031 | 27062 | 5078 | 25328 |
| 6 | MiniOS | 52 | 4642 | 4344 | 5414 | 5550 | 8447 | 4418 | 4517 | 4724 | 1790 | 46262 | 8454 | 7920 | 132688 | 5212 | 1753 | 11322 | 2124 | 1253496 | 28406 | 1013496 | 84938 | 3945 | 8935 | 41844 | 184752 | 3425 | 1968 | 3655 | 4054 | 4171 | 937 | 1062 | 2000 | 10593 | 12843 | 3562 | 3953 | 16515 |
| 7 | MiniOS | 50 | 4590 | 4170 | 5176 | 5426 | 8282 | 4310 | 4383 | 4383 | 1671 | 46732 | 7888 | 7616 | 133250 | 4687 | 1704 | 11020 | 2034 | 1238000 | 28375 | 1000496 | 72750 | 3843 | 8720 | 40250 | 184248 | 3346 | 1937 | 3676 | 3934 | 4089 | 906 | 1015 | 1922 | 9859 | 12781 | 3312 | 3605 | 16250 |
| 8 | 基准内核 | 52 | 31225 | 5714 | 6986 | 7312 | 19615 | 8316 | 8457 | 8408 | 4410 | 67624 | 11899 | 11498 | 508688 | 34472 | 4432 | 13598 | 3401 | 3007496 | 37922 | 3689504 | 219063 | 11750 | 13671 | 18843 | 584252 | 3530 | 4672 | 4110 | 5618 | 26501 | 1953 | 2609 | 4547 | 43531 | 20140 | 24437 | 5273 | 26578 |
| 9 | 基准内核 | 52 | 30780 | 5726 | 7096 | 7508 | 20050 | 8330 | 8454 | 8636 | 4463 | 65800 | 11436 | 11420 | 515687 | 34331 | 4344 | 13890 | 3333 | 2856496 | 37750 | 3486504 | 218875 | 11445 | 13278 | 17781 | 581748 | 3536 | 4687 | 4166 | 5590 | 26100 | 1968 | 2578 | 4625 | 41109 | 20953 | 23718 | 5066 | 25172 |
| 10 | MiniOS | 52 | 4712 | 4270 | 5177 | 5522 | 8430 | 4430 | 4492 | 4474 | 1721 | 46008 | 8170 | 7686 | 133500 | 4745 | 1718 | 11370 | 2134 | 1236504 | 28406 | 1013504 | 74687 | 3914 | 8875 | 40469 | 181248 | 3496 | 2000 | 3773 | 3952 | 4130 | 937 | 1046 | 1953 | 9921 | 12500 | 3328 | 3628 | 16109 |

### PATH 扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 61 | 44122 | 5752 | 7017 | 7416 | 44766 | 8314 | 8457 | 8428 | 2083 | 139859 | 11403 | 18620 | 642813 | 36438 | 1997 | 40902 | 1892 | 2893496 | 69765 | 3056000 | 218000 | 12289 | 41052 | 20406 | 794748 | 2936 | 4656 | 4316 | 5680 | 26485 | 1953 | 2578 | 4609 | 45937 | 21125 | 51156 | 5054 | 26875 |
| 2 | MiniOS | 58 | 4874 | 4510 | 5711 | 5828 | 18452 | 4665 | 4667 | 4743 | 1887 | 107616 | 9012 | 8387 | 222875 | 6028 | 1568 | 34506 | 1464 | 2480496 | 38203 | 1966496 | 78312 | 4007 | 9903 | 50000 | 320500 | 3105 | 2031 | 3948 | 4180 | 4428 | 890 | 1015 | 1906 | 10812 | 13250 | 3609 | 3937 | 17140 |
| 3 | MiniOS | 60 | 5110 | 4805 | 5860 | 6048 | 21602 | 4912 | 4986 | 4988 | 1833 | 109040 | 9724 | 9073 | 224438 | 7235 | 1579 | 35088 | 1430 | 2545000 | 38312 | 1979000 | 81562 | 4414 | 10362 | 51781 | 330500 | 3029 | 1953 | 4173 | 4315 | 4490 | 922 | 1046 | 1953 | 10859 | 13859 | 3718 | 4007 | 17156 |
| 4 | 基准内核 | 61 | 47010 | 5998 | 7370 | 7971 | 45773 | 8684 | 8883 | 8801 | 2311 | 160914 | 12087 | 12063 | 675500 | 39890 | 2200 | 41528 | 1752 | 3214504 | 79843 | 3058000 | 228500 | 12461 | 16650 | 20562 | 809248 | 3395 | 4812 | 4354 | 5986 | 26674 | 2140 | 2734 | 4984 | 47437 | 23015 | 52843 | 5398 | 28937 |
| 5 | 基准内核 | 60 | 48624 | 6001 | 7396 | 9022 | 46701 | 8592 | 8790 | 8896 | 2478 | 164625 | 11978 | 11793 | 682750 | 38924 | 2161 | 39546 | 1712 | 3094504 | 78156 | 2974504 | 222438 | 12718 | 29281 | 20125 | 830000 | 3245 | 4953 | 4278 | 5818 | 26619 | 1984 | 2703 | 5015 | 45687 | 21953 | 50437 | 5421 | 28109 |
| 6 | MiniOS | 63 | 5075 | 4782 | 5952 | 6084 | 19618 | 4850 | 4818 | 4808 | 1976 | 109714 | 9053 | 8625 | 232500 | 7121 | 1851 | 34717 | 1539 | 2485496 | 39890 | 2056504 | 80625 | 4250 | 10368 | 50468 | 338752 | 3433 | 1953 | 4134 | 4372 | 4546 | 968 | 1078 | 2234 | 10922 | 14047 | 3562 | 4125 | 17609 |
| 7 | MiniOS | 60 | 5048 | 4704 | 5962 | 6139 | 20180 | 4855 | 4926 | 4846 | 1900 | 109370 | 9386 | 8822 | 231875 | 8383 | 1718 | 34678 | 1450 | 2761504 | 40578 | 1949496 | 81250 | 4257 | 10408 | 50906 | 328500 | 3384 | 1968 | 4154 | 4410 | 4544 | 937 | 1046 | 1953 | 11890 | 14187 | 3734 | 4097 | 18000 |
| 8 | 基准内核 | 63 | 46072 | 5870 | 7183 | 7590 | 45477 | 8440 | 8844 | 8628 | 2303 | 156962 | 11836 | 11810 | 660750 | 38791 | 2144 | 41154 | 1674 | 3236000 | 70609 | 3082000 | 223375 | 12367 | 41460 | 18750 | 812752 | 3387 | 4828 | 4339 | 5876 | 27613 | 2297 | 2562 | 4703 | 43500 | 22203 | 51984 | 5363 | 27500 |
| 9 | 基准内核 | 64 | 45769 | 5720 | 6992 | 7374 | 45262 | 8288 | 8625 | 8367 | 2287 | 161723 | 11716 | 11764 | 644125 | 38788 | 2065 | 41262 | 1659 | 3079000 | 73406 | 2967000 | 215062 | 11484 | 41260 | 19312 | 794500 | 3290 | 4781 | 4174 | 5640 | 26903 | 1906 | 2546 | 4531 | 40765 | 20953 | 49843 | 4996 | 25187 |
| 10 | MiniOS | 60 | 4961 | 4557 | 5774 | 5865 | 20188 | 4674 | 4710 | 4713 | 1760 | 105670 | 9138 | 8608 | 498812 | 8199 | 1659 | 34623 | 1313 | 2484000 | 38406 | 1936000 | 78500 | 4234 | 10076 | 50156 | 314252 | 2939 | 1922 | 3988 | 4300 | 4397 | 922 | 1015 | 1922 | 10797 | 13890 | 3531 | 3953 | 16781 |

### PATH 扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 58 | 74102 | 5714 | 6937 | 7359 | 44958 | 8316 | 8544 | 8382 | 3780 | 541906 | 11665 | 11586 | 822000 | 56623 | 2435 | 43177 | 3245 | 4120496 | 206531 | 4188504 | 214000 | 11336 | 41280 | 18968 | 1044000 | 5713 | 4562 | 4162 | 5595 | 25411 | 1968 | 2515 | 4531 | 42296 | 20093 | 51390 | 5035 | 26109 |
| 2 | MiniOS | 58 | 4827 | 4505 | 5628 | 5772 | 18017 | 4638 | 4680 | 4674 | 2088 | 211146 | 8544 | 8134 | 353375 | 9333 | 1642 | 34364 | 2718 | 4405000 | 64734 | 2672496 | 79750 | 4257 | 9768 | 78406 | 557500 | 5043 | 1906 | 3947 | 4220 | 4352 | 906 | 1047 | 1953 | 10593 | 13187 | 3437 | 3906 | 16562 |
| 3 | MiniOS | 60 | 4898 | 4598 | 5840 | 5928 | 19907 | 4728 | 4723 | 4792 | 2120 | 213982 | 8942 | 8400 | 373250 | 11420 | 1677 | 34621 | 2734 | 4580504 | 63859 | 2675000 | 80562 | 4195 | 10140 | 76968 | 550752 | 5067 | 1953 | 4062 | 4292 | 4440 | 937 | 1047 | 1937 | 11453 | 13922 | 3531 | 4007 | 17000 |
| 4 | 基准内核 | 60 | 73338 | 5898 | 7025 | 7401 | 49490 | 8490 | 8920 | 8504 | 3768 | 548586 | 11837 | 11899 | 877562 | 57919 | 3501 | 41647 | 4245 | 4710000 | 199984 | 4234496 | 218375 | 12015 | 40938 | 18594 | 941000 | 5722 | 4765 | 4664 | 5665 | 26974 | 2015 | 2578 | 4781 | 45672 | 21671 | 51047 | 5312 | 26015 |
| 5 | 基准内核 | 60 | 72508 | 5886 | 7270 | 7492 | 50018 | 8450 | 8493 | 8406 | 3778 | 507260 | 11782 | 11770 | 864625 | 56775 | 2393 | 41894 | 3525 | 4041000 | 185812 | 3584000 | 220062 | 12039 | 42202 | 19719 | 1020500 | 5981 | 4656 | 4721 | 5666 | 25712 | 1984 | 2609 | 4687 | 43484 | 21546 | 51547 | 5210 | 26500 |
| 6 | MiniOS | 60 | 4830 | 4474 | 5532 | 5748 | 17579 | 4609 | 4662 | 4654 | 2189 | 201449 | 8602 | 8152 | 360875 | 11987 | 1669 | 34044 | 2859 | 4075496 | 62703 | 2458000 | 77312 | 4031 | 9763 | 75312 | 497248 | 5154 | 1859 | 3859 | 4074 | 4284 | 890 | 1000 | 1859 | 10562 | 13187 | 3437 | 3832 | 16422 |
| 7 | MiniOS | 60 | 4980 | 4606 | 5716 | 5896 | 58542 | 4916 | 4938 | 4950 | 2060 | 212315 | 9002 | 8566 | 367312 | 12021 | 1649 | 34664 | 2726 | 4384000 | 63656 | 2659000 | 79813 | 4164 | 10165 | 79969 | 535500 | 5163 | 1937 | 4062 | 4264 | 4438 | 921 | 1031 | 1921 | 10875 | 13547 | 3547 | 3949 | 16875 |
| 8 | 基准内核 | 58 | 71379 | 5686 | 6921 | 7300 | 45850 | 8164 | 8377 | 8264 | 3813 | 564523 | 11510 | 11472 | 848562 | 60997 | 3359 | 40617 | 4044 | 4106000 | 210046 | 4290000 | 228750 | 12945 | 31410 | 19469 | 1161252 | 6318 | 4687 | 4296 | 5573 | 26082 | 1968 | 2578 | 4625 | 42031 | 20593 | 49718 | 5203 | 27265 |
| 9 | 基准内核 | 58 | 74854 | 6445 | 7297 | 7660 | 52378 | 8438 | 8614 | 8672 | 4106 | 532838 | 13759 | 15476 | 1186813 | 58845 | 2318 | 43414 | 3343 | 3934496 | 196625 | 4128504 | 221375 | 11882 | 40996 | 17812 | 1159500 | 5717 | 4812 | 4358 | 5726 | 25180 | 2000 | 2578 | 4703 | 42390 | 21140 | 50656 | 5132 | 25953 |
| 10 | MiniOS | 60 | 4902 | 4614 | 5728 | 5908 | 20192 | 4782 | 4828 | 4790 | 2179 | 197156 | 8800 | 14882 | 358813 | 11237 | 1676 | 34638 | 2651 | 4181504 | 61906 | 2586496 | 80875 | 4125 | 10206 | 75625 | 497000 | 5283 | 1968 | 4056 | 4282 | 4491 | 937 | 1047 | 1953 | 11062 | 13812 | 3625 | 4074 | 17046 |

### pthread 扩展前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 51 | 4646 | 4422 | 5262 | 5532 | 8530 | 4629 | 4598 | 4584 | 1715 | 47226 | 8308 | 7841 | 137000 | 4801 | 1719 | 10998 | 2106 | 1311496 | 29500 | 1024496 | 75063 | 3898 | 8908 | 41125 | 188248 | 3652 | 2000 | 3758 | 4116 | 4196 | 921 | 1062 | 1968 | 10609 | 13109 | 3406 | 3734 | 16859 |

### pthread 扩展前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 52 | 30722 | 5837 | 7226 | 7571 | 20196 | 8426 | 8590 | 8600 | 4534 | 76909 | 11750 | 11678 | 528063 | 34483 | 4604 | 13840 | 3404 | 3014504 | 45812 | 3775000 | 222562 | 12031 | 13865 | 19312 | 644000 | 3588 | 4734 | 4220 | 5746 | 26931 | 2187 | 2562 | 4687 | 43093 | 21484 | 24297 | 5246 | 25984 |
| 2 | MiniOS | 52 | 4706 | 4565 | 5410 | 5732 | 8748 | 4695 | 4700 | 4694 | 1777 | 47878 | 8526 | 8062 | 131562 | 4883 | 1772 | 11332 | 2108 | 1268000 | 29859 | 1027504 | 78438 | 4195 | 9280 | 41406 | 187000 | 3690 | 2187 | 3880 | 4155 | 4364 | 2218 | 3125 | 2031 | 14343 | 13218 | 3578 | 3917 | 17328 |
| 3 | MiniOS | 51 | 4624 | 4370 | 5290 | 5526 | 8576 | 4594 | 4592 | 4654 | 1706 | 47429 | 8264 | 7838 | 135125 | 4832 | 1730 | 10986 | 2084 | 1272504 | 29453 | 990000 | 74438 | 3898 | 8938 | 40906 | 191748 | 3572 | 2000 | 3694 | 4032 | 4164 | 906 | 1140 | 2031 | 10093 | 13140 | 3359 | 3695 | 16578 |
| 4 | 基准内核 | 50 | 29960 | 5647 | 6948 | 7352 | 18944 | 8190 | 8269 | 8282 | 4303 | 66998 | 11394 | 11460 | 535813 | 33506 | 4418 | 14846 | 3410 | 3041000 | 39578 | 3717000 | 218438 | 11429 | 14900 | 17375 | 602500 | 3496 | 4828 | 4138 | 5562 | 28065 | 2359 | 2968 | 4984 | 41656 | 19687 | 23078 | 5167 | 25125 |
| 5 | 基准内核 | 54 | 30622 | 5727 | 7080 | 7434 | 19440 | 8318 | 8429 | 8587 | 4350 | 68998 | 11638 | 11526 | 525250 | 34780 | 4303 | 13451 | 3404 | 3062496 | 39937 | 3621000 | 216625 | 11593 | 13290 | 18844 | 587000 | 3562 | 4781 | 4190 | 5616 | 27248 | 1968 | 2609 | 4625 | 42031 | 20234 | 23515 | 4957 | 26671 |
| 6 | MiniOS | 52 | 4764 | 4430 | 5378 | 5645 | 8688 | 4656 | 4688 | 4713 | 1766 | 47224 | 8569 | 7984 | 138625 | 4902 | 1783 | 11591 | 2112 | 1286496 | 30234 | 1027000 | 74750 | 3828 | 9216 | 42375 | 189500 | 3738 | 2015 | 3792 | 4202 | 4342 | 937 | 1093 | 1968 | 10859 | 13546 | 3703 | 3707 | 16609 |
| 7 | MiniOS | 51 | 4758 | 4326 | 5185 | 5532 | 8539 | 4592 | 4725 | 4784 | 1710 | 47428 | 8154 | 7870 | 137250 | 4691 | 1707 | 11000 | 2053 | 1252496 | 29297 | 1004000 | 75250 | 3757 | 8844 | 40937 | 195500 | 3560 | 1937 | 3770 | 4020 | 4213 | 921 | 1047 | 1906 | 10343 | 12797 | 3390 | 3675 | 16797 |
| 8 | 基准内核 | 54 | 31950 | 5840 | 7334 | 7557 | 20018 | 8392 | 8587 | 8536 | 4536 | 71678 | 11757 | 11688 | 544937 | 34800 | 4547 | 14291 | 3477 | 3078000 | 38484 | 3669000 | 228750 | 11984 | 13782 | 17562 | 586000 | 3611 | 4718 | 4296 | 5641 | 26530 | 1953 | 2703 | 5000 | 43156 | 20812 | 24922 | 5168 | 26953 |
| 9 | 基准内核 | 55 | 31694 | 5780 | 7182 | 7479 | 20170 | 8628 | 8764 | 9025 | 4525 | 70246 | 11774 | 11722 | 526375 | 34474 | 4463 | 14197 | 3438 | 3161000 | 38125 | 3882000 | 226125 | 11687 | 13914 | 18625 | 642500 | 3661 | 4640 | 4242 | 5650 | 27084 | 2031 | 2671 | 4765 | 45922 | 22718 | 23968 | 5160 | 26625 |
| 10 | MiniOS | 52 | 4858 | 4459 | 5422 | 5649 | 8636 | 4668 | 4658 | 4688 | 1753 | 47390 | 8382 | 8004 | 137938 | 4899 | 1761 | 11442 | 2109 | 1274496 | 28750 | 1013504 | 77812 | 3867 | 9048 | 42281 | 195752 | 3611 | 2000 | 3806 | 4190 | 4328 | 922 | 1109 | 2000 | 10625 | 12750 | 3578 | 3675 | 16718 |

### pthread 扩展前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 60 | 46348 | 5846 | 7054 | 7494 | 38710 | 8192 | 8468 | 8493 | 2354 | 155492 | 11664 | 11430 | 662813 | 39252 | 2120 | 40782 | 1879 | 3004000 | 71922 | 2914000 | 218000 | 11586 | 41048 | 17625 | 773252 | 3370 | 4703 | 4228 | 5692 | 28486 | 1968 | 2484 | 4515 | 43562 | 20515 | 50562 | 5140 | 26093 |
| 2 | MiniOS | 60 | 5151 | 4802 | 5920 | 6094 | 20474 | 4985 | 4960 | 4998 | 1962 | 110121 | 9210 | 8752 | 231625 | 6414 | 1762 | 34440 | 1543 | 2755000 | 40515 | 2020000 | 82312 | 4257 | 10434 | 52281 | 326248 | 3546 | 2000 | 4120 | 4583 | 4730 | 953 | 1187 | 2031 | 12000 | 14343 | 3671 | 4105 | 17609 |
| 3 | MiniOS | 60 | 5082 | 4834 | 5934 | 6210 | 19520 | 4937 | 5018 | 5004 | 2039 | 109836 | 9198 | 8712 | 229500 | 6915 | 1761 | 34544 | 1622 | 2666000 | 40062 | 1986000 | 84375 | 4289 | 10356 | 51375 | 322748 | 3404 | 2000 | 4134 | 4454 | 4610 | 906 | 1047 | 1968 | 11359 | 14000 | 3672 | 4003 | 17062 |
| 4 | 基准内核 | 60 | 46857 | 5989 | 7120 | 7694 | 45120 | 8464 | 8766 | 8628 | 2292 | 158558 | 11891 | 11772 | 660688 | 38358 | 2215 | 40862 | 1621 | 3001000 | 68281 | 3164000 | 241312 | 12328 | 41150 | 19000 | 835000 | 3295 | 4781 | 4352 | 5884 | 26642 | 2156 | 2578 | 4625 | 44750 | 20437 | 52078 | 5277 | 28125 |
| 5 | 基准内核 | 64 | 48722 | 5988 | 7198 | 7688 | 45573 | 8726 | 8925 | 8774 | 2296 | 159625 | 12406 | 12030 | 669813 | 38967 | 2130 | 39997 | 1749 | 2994504 | 72687 | 3066496 | 224313 | 12531 | 42048 | 19656 | 802500 | 3853 | 4671 | 4386 | 5889 | 28137 | 2203 | 2812 | 4890 | 47953 | 23515 | 51875 | 5289 | 27000 |
| 6 | MiniOS | 62 | 5003 | 5006 | 6138 | 5951 | 18530 | 4940 | 4950 | 4984 | 1968 | 108973 | 8954 | 8551 | 232562 | 6526 | 1737 | 34365 | 1536 | 2731504 | 40687 | 1969496 | 81375 | 4093 | 10152 | 50937 | 325252 | 3394 | 1968 | 3977 | 4375 | 4496 | 921 | 1125 | 1922 | 11125 | 13859 | 3640 | 4070 | 17328 |
| 7 | MiniOS | 61 | 5078 | 4778 | 5997 | 6117 | 20010 | 4968 | 4992 | 4993 | 2080 | 110852 | 9194 | 8576 | 233813 | 7823 | 1784 | 35037 | 1500 | 2528496 | 40531 | 1942000 | 80125 | 4335 | 10436 | 53594 | 330000 | 3415 | 2047 | 4128 | 4449 | 4526 | 906 | 1062 | 1984 | 11359 | 13750 | 3765 | 3984 | 16984 |
| 8 | 基准内核 | 60 | 46748 | 5854 | 7162 | 7534 | 45400 | 8440 | 8758 | 8598 | 2366 | 159449 | 11838 | 11776 | 681250 | 39335 | 2335 | 40826 | 1658 | 3143000 | 78797 | 3068496 | 224500 | 12218 | 41324 | 18750 | 822500 | 3342 | 4796 | 4305 | 5773 | 26670 | 1968 | 2578 | 4765 | 43359 | 21312 | 51687 | 5203 | 27265 |
| 9 | 基准内核 | 62 | 48442 | 5838 | 7260 | 7667 | 45533 | 8554 | 8924 | 8649 | 2344 | 163358 | 11924 | 11946 | 678250 | 39282 | 2117 | 21020 | 2147 | 3051496 | 73187 | 2992504 | 230813 | 12406 | 41729 | 18562 | 822500 | 3418 | 4937 | 4290 | 5868 | 27208 | 2078 | 2640 | 4937 | 43062 | 21453 | 50468 | 5222 | 27265 |
| 10 | MiniOS | 58 | 4966 | 4628 | 5764 | 5989 | 18516 | 4896 | 4898 | 4908 | 1963 | 108828 | 8906 | 8507 | 223938 | 7748 | 1716 | 34372 | 1442 | 2643000 | 40218 | 1935000 | 79187 | 4086 | 10132 | 50625 | 339000 | 3325 | 1984 | 4128 | 4420 | 4650 | 906 | 1078 | 2031 | 10906 | 14000 | 3593 | 3996 | 17015 |

### pthread 扩展前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 62 | 69030 | 5720 | 7005 | 7488 | 47796 | 8268 | 8411 | 8256 | 3926 | 542927 | 11576 | 11546 | 887375 | 139472 | 5708 | 135773 | 5228 | 16278000 | 275265 | 16382000 | 789938 | 34398 | 119023 | 11500 | 3582500 | 7493 | 14547 | 10866 | 16557 | 86234 | 4328 | 7046 | 8000 | 146140 | 77297 | 287609 | 15023 | 97953 |
| 2 | MiniOS | 58 | 4898 | 5152 | 6104 | 6353 | 78082 | 18680 | 24612 | 5951 | 2931 | 348094 | 29218 | 26934 | 1105937 | 18600 | 3162 | 113741 | 3287 | 7873504 | 120515 | 5416496 | 312625 | 4195 | 97180 | 184000 | 1540748 | 6354 | 4484 | 6186 | 14580 | 12098 | 921 | 1062 | 1937 | 11578 | 61500 | 12250 | 10675 | 27531 |
| 3 | MiniOS | 71 | 6436 | 4994 | 7672 | 6426 | 80467 | 5160 | 5147 | 5128 | 2405 | 194120 | 8956 | 8602 | 347062 | 10894 | 2179 | 33592 | 3149 | 4131504 | 55671 | 2520504 | 80375 | 4179 | 10272 | 74718 | 509248 | 5751 | 1953 | 4032 | 4314 | 4542 | 937 | 1093 | 2000 | 11078 | 13797 | 3765 | 4058 | 17437 |
| 4 | 基准内核 | 60 | 62874 | 5750 | 6962 | 7572 | 44086 | 8248 | 8326 | 8235 | 3507 | 462958 | 11290 | 11218 | 752812 | 50259 | 2264 | 40768 | 3028 | 3590000 | 166047 | 3487000 | 205188 | 11421 | 39674 | 17843 | 940248 | 5326 | 4500 | 4228 | 5646 | 25378 | 1921 | 2500 | 4500 | 40109 | 20437 | 51375 | 5078 | 25422 |
| 5 | 基准内核 | 64 | 63454 | 5627 | 6840 | 7216 | 48142 | 8048 | 8178 | 8226 | 3489 | 477447 | 11570 | 11503 | 760063 | 51522 | 2233 | 39948 | 3017 | 3632496 | 167109 | 3514496 | 212688 | 11226 | 40554 | 18500 | 939248 | 5312 | 4531 | 4454 | 5500 | 25274 | 1921 | 2500 | 4515 | 46140 | 20437 | 49843 | 5003 | 25906 |
| 6 | MiniOS | 57 | 4849 | 4580 | 5714 | 5814 | 17979 | 4731 | 4764 | 4781 | 2032 | 189778 | 8793 | 8310 | 319125 | 10742 | 1550 | 33661 | 2503 | 3922000 | 61515 | 2459000 | 79313 | 4054 | 10090 | 75094 | 463248 | 4987 | 1921 | 3934 | 4201 | 4417 | 922 | 1093 | 1922 | 10937 | 13406 | 3547 | 3859 | 16765 |
| 7 | MiniOS | 60 | 4865 | 4628 | 5812 | 5952 | 19386 | 4812 | 4827 | 4870 | 2111 | 189430 | 9019 | 8532 | 312250 | 10776 | 1623 | 34198 | 2491 | 3831496 | 62953 | 2395000 | 79500 | 4125 | 10232 | 73718 | 465252 | 5044 | 1968 | 4040 | 4317 | 4457 | 953 | 1062 | 1922 | 11093 | 13687 | 3640 | 3976 | 16922 |
| 8 | 基准内核 | 58 | 62861 | 5601 | 6802 | 7290 | 44637 | 8048 | 8271 | 8172 | 3444 | 463063 | 11353 | 11334 | 767563 | 49554 | 2317 | 40442 | 3047 | 3483000 | 165734 | 3543000 | 227813 | 11289 | 40580 | 17968 | 971000 | 5180 | 4515 | 4640 | 5584 | 25737 | 2000 | 2546 | 4531 | 43000 | 20765 | 50609 | 5136 | 26437 |
| 9 | 基准内核 | 63 | 64954 | 5818 | 7140 | 7454 | 50594 | 8460 | 8556 | 8564 | 3443 | 472298 | 11564 | 11489 | 775500 | 51244 | 2301 | 41148 | 3313 | 3782496 | 169843 | 3574504 | 216500 | 12484 | 39162 | 19625 | 976752 | 5372 | 4640 | 4273 | 5658 | 25410 | 1968 | 2578 | 4734 | 42218 | 21718 | 52078 | 5511 | 28234 |
| 10 | MiniOS | 60 | 4882 | 4662 | 5754 | 5913 | 18556 | 4810 | 4766 | 4871 | 2094 | 189986 | 9354 | 8248 | 309125 | 11329 | 1533 | 33986 | 2511 | 3796000 | 65281 | 2446000 | 79375 | 4070 | 9950 | 73875 | 472500 | 5109 | 1953 | 3966 | 4313 | 4424 | 906 | 1062 | 1937 | 11062 | 13672 | 3625 | 3910 | 16922 |

## 上轮首次测量

共 38 项内核负载，单核、四核和八核合计 114 组对照，其中 9 组达到 10 倍。达标项目为 1 核的 4 KiB 匿名映射、首次读写、解除映射（33.64×）、1 核的 父子进程写入隔离及回收（10.99×）、1 核的 四进程并发映射、检查和释放 4 KiB 页（22.64×）、1 核的 启动时钟绝对到期及读取（11.71×）、1 核的 本地流路径连接、接收和关闭（23.27×）、1 核的 注册缓冲区链接写读 64 字节（19.18×）、4 核的 注册缓冲区链接写读 64 字节（13.25×）、8 核的 4 KiB 匿名映射、首次读写、解除映射（13.31×）、8 核的 注册缓冲区链接写读 64 字节（14.04×）。未达标 105 组。按未舍入的中位数计算，有 104/114 组的 MiniOS 耗时低于基准内核。

### 首轮 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 52 | 4545 | 4282 | 5220 | 5480 | 8350 | 4492 | 4485 | 4517 | 1661 | 46486 | 8144 | 7720 | 132188 | 4722 | 1670 | 10982 | 2024 | 1206504 | 28687 | 980504 | 74375 | 3726 | 8782 | 40750 | 184500 | 3498 | 1937 | 3698 | 3962 | 4086 | 906 | 1031 | 1890 | 10187 | 12718 | 3437 | 3625 | 16281 |

### 首轮 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 50 | 31262 | 5694 | 7012 | 7408 | 19536 | 8662 | 8828 | 8421 | 4399 | 68380 | 11414 | 11396 | 505063 | 33894 | 4475 | 13506 | 3306 | 2965504 | 42203 | 3737496 | 218688 | 11953 | 13266 | 18125 | 618000 | 3602 | 4703 | 4312 | 5816 | 26595 | 1968 | 2578 | 4609 | 39547 | 20062 | 24937 | 5113 | 26140 |
| 2 | MiniOS | 52 | 4593 | 4388 | 5231 | 5653 | 8538 | 4546 | 4598 | 4593 | 1717 | 46246 | 8178 | 7941 | 134062 | 4740 | 1725 | 11216 | 2048 | 1233000 | 28703 | 989504 | 76688 | 3851 | 8960 | 40500 | 184248 | 3578 | 1937 | 3736 | 4025 | 4149 | 906 | 1047 | 1906 | 10250 | 12953 | 3468 | 3746 | 16687 |
| 3 | MiniOS | 52 | 4692 | 4452 | 5284 | 5538 | 8760 | 4658 | 4657 | 4610 | 1755 | 46066 | 8338 | 7885 | 132437 | 4754 | 1741 | 11630 | 2391 | 1336000 | 40328 | 2823496 | 81313 | 4632 | 9137 | 42000 | 188500 | 3622 | 1968 | 3748 | 4083 | 4218 | 922 | 1062 | 1953 | 10359 | 12796 | 3484 | 3753 | 16578 |
| 4 | 基准内核 | 53 | 32876 | 5624 | 6874 | 7216 | 18492 | 8094 | 8130 | 8112 | 4280 | 70680 | 12282 | 12096 | 674812 | 222587 | 15201 | 48006 | 12886 | 25766496 | 434281 | 22329496 | 962688 | 45257 | 48324 | 87781 | 4282000 | 9353 | 15187 | 15062 | 17788 | 121479 | 4422 | 7500 | 14453 | 279859 | 60359 | 57625 | 5078 | 82687 |
| 5 | 基准内核 | 148 | 259610 | 16860 | 15368 | 15798 | 71042 | 28726 | 30342 | 37788 | 15758 | 620667 | 39422 | 40690 | 4195437 | 329214 | 13094 | 50710 | 11223 | 30544000 | 302015 | 18138000 | 1120312 | 43086 | 52686 | 85906 | 3827748 | 9595 | 15328 | 10958 | 14292 | 81028 | 5422 | 6562 | 13156 | 341875 | 63796 | 158468 | 15531 | 109953 |
| 6 | MiniOS | 151 | 5166 | 5610 | 10504 | 13889 | 27950 | 12456 | 7381 | 8226 | 4644 | 86521 | 22356 | 12636 | 465188 | 12734 | 4489 | 15260 | 4814 | 3913504 | 29000 | 3051000 | 207750 | 5640 | 22954 | 43437 | 637000 | 8944 | 2062 | 9736 | 12506 | 12007 | 953 | 1093 | 2015 | 10609 | 13297 | 3531 | 3832 | 17109 |
| 7 | MiniOS | 66 | 5579 | 7607 | 7398 | 5878 | 23596 | 8512 | 8138 | 4740 | 3429 | 93737 | 17660 | 14217 | 340688 | 9830 | 4092 | 22273 | 5179 | 3615000 | 84640 | 3427000 | 240687 | 9742 | 25028 | 42594 | 623500 | 9619 | 4547 | 10492 | 4346 | 7604 | 2593 | 2484 | 4656 | 30703 | 37265 | 3500 | 3820 | 53203 |
| 8 | 基准内核 | 182 | 221522 | 18892 | 18760 | 22282 | 82848 | 24421 | 29872 | 17408 | 14959 | 525163 | 38180 | 29060 | 3745437 | 319157 | 14750 | 46607 | 10803 | 21643000 | 254781 | 25248000 | 1569500 | 40585 | 49430 | 64031 | 5558000 | 10088 | 12046 | 9844 | 17441 | 191653 | 4562 | 6750 | 14906 | 228859 | 47890 | 217140 | 16312 | 56156 |
| 9 | 基准内核 | 146 | 173806 | 15956 | 18192 | 19412 | 76908 | 27978 | 29504 | 25978 | 15742 | 484104 | 36376 | 41360 | 4077812 | 212174 | 14092 | 45017 | 10150 | 25151000 | 202687 | 19600000 | 825250 | 39773 | 43734 | 58812 | 4061500 | 9257 | 14640 | 10364 | 15698 | 89043 | 5156 | 8656 | 13297 | 246843 | 68140 | 66812 | 17289 | 25906 |
| 10 | MiniOS | 146 | 12306 | 10164 | 10306 | 6738 | 21256 | 7752 | 7618 | 9699 | 4072 | 109499 | 24590 | 9860 | 371313 | 14331 | 3965 | 29655 | 5448 | 4361000 | 113765 | 3057504 | 135500 | 3875 | 17632 | 74750 | 589752 | 8804 | 4593 | 8959 | 13452 | 11114 | 922 | 1500 | 4547 | 10703 | 46531 | 3484 | 3714 | 16812 |

### 首轮 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 270 | 263326 | 14812 | 16852 | 15938 | 263416 | 23040 | 41979 | 28628 | 6635 | 728994 | 35196 | 37381 | 3795625 | 188258 | 5934 | 122932 | 6377 | 17062000 | 315828 | 10375496 | 382250 | 17328 | 90764 | 56218 | 4365500 | 6845 | 5031 | 6898 | 11264 | 68842 | 4578 | 2656 | 6046 | 104703 | 41687 | 147859 | 9734 | 62500 |
| 2 | MiniOS | 161 | 5102 | 4938 | 6061 | 6196 | 37368 | 5062 | 5041 | 5954 | 4108 | 198812 | 10568 | 10216 | 527812 | 14014 | 3400 | 74040 | 3558 | 6647504 | 90656 | 4395496 | 85813 | 9773 | 16242 | 115593 | 837500 | 7777 | 3750 | 5090 | 8218 | 4489 | 937 | 1109 | 2000 | 11296 | 14015 | 3765 | 4027 | 17578 |
| 3 | MiniOS | 62 | 5070 | 4845 | 5829 | 6020 | 105706 | 5066 | 5108 | 5437 | 4035 | 213750 | 9798 | 8742 | 500437 | 14328 | 3055 | 69014 | 3523 | 8022496 | 96172 | 4779000 | 80875 | 4336 | 15063 | 87812 | 812252 | 7440 | 4468 | 4348 | 4326 | 4548 | 953 | 1093 | 1953 | 16125 | 13906 | 3718 | 4035 | 17171 |
| 4 | 基准内核 | 62 | 44119 | 5902 | 7218 | 7542 | 45027 | 8376 | 9040 | 9098 | 2215 | 140948 | 11576 | 11515 | 641813 | 35888 | 1927 | 41259 | 1585 | 3078504 | 64171 | 2885504 | 218312 | 11656 | 40937 | 18500 | 779248 | 2912 | 4781 | 4244 | 5694 | 25930 | 1968 | 2593 | 4734 | 46625 | 22000 | 51140 | 5164 | 27375 |
| 5 | 基准内核 | 68 | 43482 | 5762 | 7068 | 7446 | 46540 | 8283 | 8460 | 8436 | 2078 | 147991 | 11663 | 11669 | 639312 | 37126 | 1926 | 41286 | 1497 | 2938496 | 68672 | 2933504 | 218375 | 11609 | 40952 | 20750 | 770248 | 2903 | 4656 | 4246 | 5801 | 18784 | 2109 | 2796 | 4797 | 48000 | 22234 | 44968 | 5265 | 26468 |
| 6 | MiniOS | 60 | 4936 | 4664 | 5763 | 5962 | 18786 | 4941 | 4830 | 4848 | 2128 | 163184 | 10426 | 9518 | 282312 | 9200 | 2479 | 66944 | 2683 | 4898504 | 45453 | 2699504 | 89438 | 6531 | 12926 | 55843 | 331500 | 6095 | 4671 | 4222 | 4474 | 4644 | 1031 | 1078 | 1968 | 11203 | 14015 | 3703 | 4109 | 17625 |
| 7 | MiniOS | 67 | 5108 | 4896 | 5964 | 6165 | 17382 | 5240 | 5300 | 5323 | 3015 | 113122 | 9426 | 8918 | 240875 | 8107 | 1766 | 34816 | 2029 | 2602496 | 39218 | 1988000 | 81875 | 4195 | 10348 | 49437 | 336252 | 3030 | 1968 | 4020 | 4361 | 4492 | 922 | 1062 | 2078 | 11078 | 13640 | 3640 | 3929 | 17046 |
| 8 | 基准内核 | 60 | 43547 | 5847 | 6950 | 7550 | 48060 | 8408 | 8615 | 8611 | 2048 | 145186 | 11724 | 11790 | 631125 | 36675 | 1895 | 42261 | 1427 | 2847504 | 63203 | 3015000 | 220437 | 12039 | 39693 | 18406 | 758000 | 2990 | 4750 | 4266 | 5792 | 26132 | 2000 | 2593 | 4734 | 42390 | 21921 | 49265 | 5242 | 26687 |
| 9 | 基准内核 | 60 | 44236 | 5712 | 7046 | 7370 | 34732 | 8152 | 8416 | 8416 | 2263 | 218586 | 11450 | 11496 | 606250 | 31535 | 1948 | 30714 | 1627 | 2898000 | 87140 | 3007000 | 214000 | 11789 | 30330 | 19437 | 757252 | 3025 | 4640 | 4270 | 5669 | 18028 | 2000 | 2593 | 4640 | 40953 | 20968 | 36906 | 5066 | 26250 |
| 10 | MiniOS | 61 | 5067 | 4768 | 5922 | 6131 | 19168 | 4883 | 4960 | 4962 | 1896 | 102704 | 9208 | 8716 | 214188 | 7184 | 1758 | 28150 | 1425 | 2364504 | 41312 | 1822504 | 82313 | 4250 | 10276 | 54812 | 310752 | 3275 | 2046 | 4114 | 4566 | 4664 | 937 | 1125 | 2047 | 11437 | 14265 | 3781 | 4070 | 17640 |

### 首轮 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 62 | 54924 | 5872 | 7212 | 7512 | 34974 | 8488 | 8642 | 8572 | 3612 | 430078 | 11741 | 11725 | 762438 | 51837 | 2404 | 39298 | 3088 | 3517504 | 175031 | 3482504 | 220000 | 11781 | 29285 | 18375 | 965752 | 5452 | 4781 | 4902 | 5875 | 25416 | 2031 | 2593 | 4656 | 42734 | 20875 | 52547 | 5128 | 27093 |
| 2 | MiniOS | 58 | 4848 | 4610 | 5656 | 5756 | 17541 | 4774 | 4800 | 4808 | 2028 | 197117 | 8750 | 8344 | 325313 | 10879 | 1541 | 33112 | 2515 | 3865496 | 66031 | 2517000 | 79000 | 4039 | 9963 | 76625 | 494500 | 4987 | 1890 | 3910 | 4204 | 4380 | 906 | 1062 | 1890 | 10812 | 13422 | 3609 | 3902 | 16734 |
| 3 | MiniOS | 60 | 4822 | 4600 | 5758 | 5874 | 18385 | 4774 | 4810 | 4827 | 2052 | 197485 | 8844 | 8413 | 319188 | 8535 | 1630 | 31872 | 2634 | 4003496 | 66297 | 2504000 | 79375 | 4086 | 10101 | 65937 | 379748 | 5186 | 1906 | 4005 | 4242 | 4458 | 890 | 1047 | 1968 | 11000 | 13531 | 3765 | 4035 | 17172 |
| 4 | 基准内核 | 58 | 64509 | 5650 | 6879 | 7278 | 48432 | 8180 | 8300 | 8315 | 3628 | 472128 | 11424 | 11319 | 808188 | 52387 | 2594 | 38409 | 3106 | 3360000 | 171468 | 3926496 | 209563 | 12156 | 38895 | 18062 | 1020500 | 5448 | 4578 | 4314 | 5630 | 24775 | 1937 | 2531 | 4625 | 43000 | 20500 | 50656 | 5125 | 25890 |
| 5 | 基准内核 | 58 | 64809 | 5641 | 6827 | 7264 | 43511 | 8356 | 8513 | 8421 | 3552 | 483786 | 11320 | 11286 | 754250 | 49823 | 2356 | 38920 | 3319 | 3845496 | 173812 | 3572000 | 214250 | 11953 | 38118 | 17656 | 944500 | 5363 | 4578 | 4129 | 5690 | 25036 | 1875 | 2500 | 4828 | 43968 | 20359 | 46875 | 4976 | 26343 |
| 6 | MiniOS | 58 | 4874 | 4569 | 5727 | 5862 | 21682 | 4990 | 5062 | 5043 | 2070 | 198104 | 8746 | 8340 | 330000 | 8656 | 1656 | 31898 | 2630 | 3940496 | 67156 | 2450000 | 78938 | 4109 | 9910 | 78062 | 482500 | 5087 | 1890 | 3926 | 4280 | 4441 | 890 | 1062 | 1953 | 10765 | 13453 | 3562 | 3882 | 16734 |
| 7 | MiniOS | 62 | 4830 | 4569 | 5688 | 5877 | 16750 | 4776 | 4790 | 4794 | 2049 | 197663 | 8810 | 8366 | 333813 | 11054 | 1619 | 31709 | 2602 | 3812000 | 66625 | 2559000 | 77750 | 4054 | 9940 | 76250 | 497752 | 5086 | 1937 | 3928 | 4210 | 4384 | 921 | 1093 | 1937 | 10984 | 13406 | 3593 | 3886 | 16797 |
| 8 | 基准内核 | 61 | 65996 | 5768 | 7015 | 7401 | 42628 | 8350 | 8499 | 8474 | 3599 | 477626 | 11645 | 11540 | 777562 | 53562 | 2297 | 38928 | 3055 | 3560000 | 170140 | 3621504 | 216750 | 12242 | 39389 | 19219 | 970000 | 5451 | 4609 | 4193 | 5604 | 24344 | 1890 | 2703 | 4625 | 43265 | 21109 | 49031 | 5171 | 25843 |
| 9 | 基准内核 | 58 | 64204 | 5728 | 6971 | 7378 | 48052 | 8304 | 8436 | 8413 | 3511 | 480402 | 11484 | 11477 | 762562 | 52533 | 2224 | 39995 | 3086 | 3986504 | 175000 | 3630000 | 231125 | 12156 | 40192 | 18875 | 1031500 | 5539 | 4625 | 4186 | 5636 | 24934 | 2000 | 2578 | 4656 | 44375 | 20312 | 51406 | 5082 | 25812 |
| 10 | MiniOS | 54 | 4950 | 4626 | 5922 | 5953 | 18614 | 4828 | 4886 | 4906 | 2038 | 196399 | 8920 | 8481 | 327875 | 11279 | 1647 | 31988 | 2594 | 3792496 | 67156 | 2544496 | 79937 | 4156 | 10062 | 77781 | 501252 | 5121 | 1906 | 4047 | 4368 | 4530 | 922 | 1062 | 1953 | 11234 | 13781 | 3765 | 3980 | 17047 |

### 多核更新前 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 52 | 4521 | 4204 | 5186 | 5532 | 8494 | 4366 | 4415 | 4380 | 1692 | 46426 | 7962 | 7780 | 133688 | 4573 | 1716 | 10977 | 1954 | 1212000 | 27328 | 999000 | 73813 | 3718 | 8741 | 40125 | 179500 | 3327 | 2109 | 3596 | 3862 | 4075 | 953 | 1062 | 1984 | 9671 | 12515 | 3468 | 3832 | 16531 |

### 多核更新前 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 51 | 30348 | 5739 | 7008 | 7348 | 19440 | 8355 | 8410 | 8352 | 4430 | 66662 | 11636 | 11546 | 502625 | 33740 | 4360 | 13255 | 3395 | 2941000 | 37109 | 3518496 | 220375 | 11968 | 13470 | 18281 | 590000 | 3522 | 5078 | 4143 | 5642 | 25624 | 1984 | 2593 | 4672 | 41734 | 20421 | 24109 | 5269 | 25265 |
| 2 | MiniOS | 52 | 4464 | 4208 | 5156 | 5427 | 8185 | 4376 | 4299 | 4340 | 1667 | 46082 | 8307 | 8156 | 131625 | 4522 | 1690 | 11548 | 1933 | 1238504 | 28093 | 993000 | 77562 | 3914 | 8764 | 41531 | 183752 | 3273 | 2047 | 3568 | 3839 | 4088 | 937 | 1015 | 1937 | 9547 | 13172 | 3312 | 3792 | 17031 |
| 3 | MiniOS | 52 | 4408 | 4112 | 4962 | 5258 | 8018 | 4262 | 4256 | 4249 | 1613 | 46739 | 7646 | 7468 | 131000 | 4445 | 1660 | 10644 | 1897 | 1213504 | 28203 | 1005496 | 69250 | 3593 | 8378 | 40656 | 179248 | 3223 | 1953 | 3458 | 3690 | 3886 | 937 | 984 | 1906 | 9406 | 11812 | 3218 | 3667 | 16125 |
| 4 | 基准内核 | 50 | 29388 | 5632 | 6852 | 7208 | 18628 | 8209 | 8265 | 8258 | 4229 | 64744 | 11171 | 11126 | 479875 | 32719 | 4193 | 12684 | 3892 | 2833000 | 37078 | 3424000 | 211625 | 11539 | 12614 | 18093 | 559252 | 3423 | 4515 | 4091 | 5514 | 26990 | 1953 | 2547 | 4531 | 40125 | 20578 | 22500 | 4996 | 24781 |
| 5 | 基准内核 | 52 | 31556 | 5681 | 7036 | 7359 | 19640 | 8282 | 8324 | 8280 | 4395 | 66794 | 11404 | 11446 | 534250 | 34601 | 4366 | 13176 | 3358 | 2901000 | 38125 | 3635504 | 218000 | 11695 | 13172 | 18437 | 597748 | 3621 | 4703 | 4179 | 5557 | 26134 | 1984 | 2609 | 4625 | 40328 | 20812 | 30296 | 5136 | 25437 |
| 6 | MiniOS | 51 | 4400 | 4151 | 4998 | 5397 | 8182 | 4303 | 4280 | 4308 | 1649 | 46262 | 7729 | 7452 | 132563 | 4593 | 1673 | 10748 | 1900 | 1174504 | 27218 | 1001504 | 69000 | 3625 | 8418 | 39937 | 184748 | 3241 | 2031 | 3482 | 3830 | 3942 | 937 | 1031 | 1968 | 9468 | 12047 | 3250 | 3718 | 16078 |
| 7 | MiniOS | 51 | 4418 | 4140 | 5009 | 5368 | 8110 | 4292 | 4294 | 4288 | 1639 | 46253 | 7750 | 7528 | 131437 | 4405 | 1654 | 10497 | 1879 | 1213496 | 27687 | 980000 | 69750 | 3593 | 8436 | 40375 | 181248 | 3242 | 2312 | 3643 | 3776 | 3916 | 1062 | 1031 | 1953 | 9468 | 12078 | 3297 | 3730 | 16171 |
| 8 | 基准内核 | 50 | 30102 | 5634 | 6930 | 7256 | 19259 | 8203 | 8282 | 8261 | 4354 | 68272 | 11784 | 11278 | 518500 | 33110 | 4323 | 13661 | 3351 | 2987496 | 40781 | 3640504 | 218438 | 11586 | 13261 | 18500 | 595748 | 3514 | 4797 | 4148 | 5599 | 26190 | 1968 | 2578 | 4718 | 42968 | 21125 | 25578 | 5292 | 26047 |
| 9 | 基准内核 | 54 | 29696 | 5697 | 7014 | 7350 | 19358 | 8312 | 8378 | 8327 | 4340 | 68438 | 11407 | 11443 | 507125 | 33198 | 4408 | 13357 | 3335 | 2953504 | 39390 | 3550000 | 215750 | 11695 | 13262 | 19000 | 575248 | 3523 | 4593 | 4170 | 5569 | 26097 | 1968 | 2547 | 4593 | 41640 | 19953 | 24140 | 5035 | 26828 |
| 10 | MiniOS | 52 | 4528 | 4264 | 5076 | 5477 | 8296 | 4368 | 4352 | 4423 | 1690 | 46726 | 7861 | 7646 | 134250 | 4526 | 1710 | 11002 | 1932 | 1215000 | 28156 | 993496 | 70500 | 3687 | 8648 | 40625 | 185252 | 3297 | 2031 | 3569 | 3807 | 4064 | 953 | 1062 | 2015 | 9828 | 12421 | 3328 | 3792 | 16562 |

### 多核更新前 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 58 | 41167 | 5710 | 6857 | 7229 | 42838 | 8211 | 8326 | 8274 | 2138 | 141068 | 11316 | 11288 | 615813 | 35917 | 1906 | 39306 | 1539 | 2851000 | 65687 | 2805000 | 211125 | 11836 | 30420 | 17781 | 760748 | 2898 | 4640 | 4122 | 5512 | 25762 | 1953 | 2718 | 4687 | 41156 | 20640 | 48609 | 4972 | 25734 |
| 2 | MiniOS | 60 | 4670 | 4428 | 5402 | 5831 | 17934 | 4561 | 4573 | 4568 | 1768 | 108344 | 8526 | 8119 | 218562 | 5947 | 1618 | 34056 | 1366 | 2422504 | 37125 | 1971000 | 76625 | 4000 | 9698 | 48750 | 315748 | 3028 | 1984 | 3763 | 4039 | 4204 | 968 | 1031 | 1984 | 10046 | 12812 | 3375 | 4101 | 16703 |
| 3 | MiniOS | 58 | 4638 | 4382 | 5358 | 5730 | 17766 | 4491 | 4595 | 4702 | 1875 | 108544 | 8384 | 8095 | 221812 | 5781 | 1653 | 33437 | 1264 | 2497496 | 36906 | 1951000 | 74000 | 3828 | 9474 | 49031 | 321248 | 2938 | 1937 | 3728 | 4022 | 4208 | 937 | 1015 | 1953 | 9812 | 12656 | 3406 | 3910 | 16406 |
| 4 | 基准内核 | 60 | 46774 | 5825 | 6998 | 7341 | 45278 | 8354 | 8630 | 8608 | 2173 | 149581 | 11599 | 11520 | 648625 | 38061 | 2209 | 36776 | 1556 | 2824504 | 67093 | 3002000 | 220937 | 12711 | 42324 | 22593 | 1257500 | 4892 | 4968 | 4296 | 5914 | 22702 | 2031 | 2609 | 4687 | 44422 | 22531 | 43125 | 5234 | 27515 |
| 5 | 基准内核 | 58 | 52918 | 5744 | 6916 | 7436 | 44574 | 8272 | 8428 | 8416 | 2370 | 199369 | 11398 | 11324 | 643750 | 40442 | 2302 | 39846 | 1787 | 3021496 | 96109 | 2975000 | 209750 | 11968 | 23328 | 18843 | 800500 | 3178 | 4578 | 4147 | 5674 | 24829 | 1937 | 2562 | 4593 | 44265 | 20656 | 46265 | 5132 | 25609 |
| 6 | MiniOS | 61 | 4732 | 4580 | 5557 | 5804 | 23994 | 4632 | 4611 | 4653 | 2160 | 121334 | 8650 | 8187 | 258438 | 6579 | 1869 | 33284 | 1523 | 3066000 | 42875 | 2148496 | 75875 | 4015 | 9841 | 55812 | 359752 | 3575 | 2031 | 3838 | 4118 | 4208 | 968 | 1047 | 2015 | 10187 | 12953 | 3500 | 3933 | 17093 |
| 7 | MiniOS | 62 | 4682 | 4360 | 5354 | 5654 | 23358 | 4510 | 4488 | 4491 | 2104 | 119703 | 8244 | 7851 | 258062 | 6631 | 1979 | 33276 | 1568 | 2874000 | 42984 | 2072496 | 73187 | 3804 | 9628 | 55750 | 373252 | 3538 | 1968 | 3758 | 3942 | 4099 | 937 | 1000 | 1937 | 10125 | 12937 | 3437 | 4027 | 16562 |
| 8 | 基准内核 | 59 | 54144 | 6032 | 7018 | 7464 | 48974 | 8520 | 8697 | 8805 | 2435 | 213962 | 11487 | 11516 | 652000 | 41362 | 2270 | 39628 | 1805 | 3065496 | 96312 | 2962496 | 215125 | 11289 | 39412 | 18219 | 803000 | 3220 | 4625 | 4180 | 5526 | 25609 | 1953 | 2547 | 4578 | 42546 | 21734 | 44312 | 5011 | 25765 |
| 9 | 基准内核 | 61 | 53090 | 5760 | 6968 | 7510 | 46446 | 8402 | 8560 | 8524 | 2363 | 202167 | 11412 | 11314 | 661188 | 40575 | 2120 | 38382 | 1770 | 3022000 | 96875 | 2904496 | 212375 | 11671 | 40729 | 18531 | 812748 | 3198 | 4640 | 4246 | 5757 | 25026 | 2031 | 2593 | 4672 | 43265 | 21656 | 45125 | 5140 | 26265 |
| 10 | MiniOS | 62 | 4665 | 4365 | 5344 | 5620 | 23568 | 4463 | 4492 | 4472 | 2111 | 120812 | 8256 | 7905 | 253750 | 6542 | 1800 | 33204 | 1515 | 3115000 | 42140 | 2097000 | 72813 | 3875 | 9540 | 55219 | 374500 | 3574 | 1968 | 3658 | 3994 | 4094 | 922 | 1000 | 1937 | 9828 | 12468 | 3359 | 3750 | 16297 |

### 多核更新前 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 59 | 65635 | 5786 | 6948 | 7312 | 42840 | 8258 | 8338 | 8329 | 3992 | 578232 | 11306 | 11496 | 805812 | 59460 | 2653 | 25904 | 3539 | 4052496 | 195578 | 3813496 | 213688 | 11453 | 39767 | 18406 | 1038248 | 6097 | 4578 | 4182 | 5648 | 24952 | 1937 | 2625 | 4547 | 41609 | 20203 | 49140 | 5113 | 26453 |
| 2 | MiniOS | 60 | 4728 | 4373 | 5358 | 5715 | 22968 | 4544 | 4576 | 4577 | 2150 | 209287 | 8424 | 8082 | 346938 | 12403 | 1909 | 33145 | 2854 | 4237504 | 62578 | 2708000 | 73688 | 3875 | 9558 | 77062 | 537500 | 5270 | 2078 | 3926 | 4201 | 4226 | 953 | 1047 | 2000 | 10172 | 12922 | 3640 | 4109 | 16500 |
| 3 | MiniOS | 60 | 4604 | 4316 | 5274 | 5616 | 22920 | 4456 | 4496 | 4501 | 2183 | 207968 | 8246 | 7934 | 364812 | 12002 | 1913 | 32784 | 3214 | 4253000 | 60984 | 2681496 | 73750 | 3851 | 9518 | 74812 | 510500 | 5359 | 1953 | 3768 | 3944 | 4106 | 937 | 1000 | 1937 | 10046 | 12484 | 3265 | 3847 | 16640 |
| 4 | 基准内核 | 60 | 68763 | 6059 | 7284 | 7742 | 49552 | 8806 | 8931 | 8874 | 4076 | 597478 | 12348 | 12006 | 849312 | 61164 | 2753 | 39991 | 3885 | 4493504 | 215609 | 3717504 | 225313 | 12554 | 39596 | 19812 | 1063248 | 6163 | 4812 | 4306 | 6060 | 25418 | 2140 | 2687 | 4781 | 49609 | 21890 | 48234 | 5390 | 26609 |
| 5 | 基准内核 | 61 | 69073 | 5934 | 7152 | 7598 | 46190 | 8874 | 8868 | 8657 | 3976 | 584805 | 11922 | 11812 | 820500 | 68582 | 4007 | 35190 | 4100 | 4543504 | 206875 | 3964000 | 249000 | 11820 | 39820 | 19781 | 1076752 | 6650 | 6578 | 6180 | 7690 | 39316 | 2000 | 5765 | 4750 | 47593 | 24234 | 70859 | 5316 | 27234 |
| 6 | MiniOS | 62 | 4782 | 4490 | 5600 | 5852 | 21834 | 4650 | 4655 | 4576 | 2456 | 224022 | 8762 | 8284 | 382500 | 14601 | 2326 | 31294 | 3185 | 4461496 | 63218 | 2600504 | 75187 | 4023 | 9818 | 76219 | 589000 | 5524 | 2031 | 3896 | 4362 | 4430 | 984 | 1031 | 2015 | 10156 | 13000 | 3359 | 3953 | 17093 |
| 7 | MiniOS | 63 | 4908 | 4463 | 5628 | 6003 | 19805 | 4686 | 4694 | 4630 | 2413 | 220430 | 8908 | 8456 | 376687 | 13991 | 2324 | 33344 | 3307 | 4700000 | 67859 | 2875000 | 79375 | 4023 | 10458 | 79219 | 590500 | 5755 | 2078 | 4222 | 4368 | 4594 | 968 | 1062 | 2015 | 10546 | 14500 | 3531 | 4179 | 17047 |
| 8 | 基准内核 | 61 | 75164 | 6020 | 7276 | 7676 | 45524 | 8554 | 8813 | 8772 | 4339 | 586344 | 11952 | 11985 | 826625 | 60800 | 2742 | 26558 | 3567 | 4138000 | 215718 | 3851496 | 221812 | 12093 | 10266 | 18750 | 1048500 | 6037 | 4718 | 4318 | 5721 | 24898 | 2062 | 2656 | 4750 | 48765 | 22296 | 46718 | 5214 | 26953 |
| 9 | 基准内核 | 62 | 69152 | 5808 | 7179 | 7655 | 49216 | 9064 | 9044 | 8623 | 3955 | 582918 | 11899 | 11963 | 1016937 | 59723 | 2719 | 39064 | 3634 | 4156000 | 195000 | 3954496 | 221563 | 12320 | 41484 | 19406 | 1016748 | 6133 | 4687 | 4696 | 5696 | 24462 | 2000 | 2578 | 4843 | 44765 | 21843 | 46265 | 5199 | 26328 |
| 10 | MiniOS | 62 | 4712 | 4448 | 5502 | 5740 | 24756 | 4591 | 4600 | 4564 | 2264 | 208146 | 8530 | 8072 | 351687 | 10037 | 1974 | 33182 | 2860 | 4295000 | 62328 | 2653000 | 74063 | 3882 | 9666 | 75250 | 515000 | 5295 | 1984 | 3774 | 4028 | 4296 | 953 | 1046 | 1984 | 11843 | 13406 | 3312 | 3906 | 17375 |

### 挂载前历史 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 53 | 4695 | 4251 | 5228 | 5670 | 8700 | 4404 | 4336 | 4288 | 1654 | 47768 | 7835 | 7581 | 135687 | 5101 | 1747 | 8888 | 1969 | 1161000 | 29765 | 962000 | 69500 | 3500 | 8568 | 39969 | 181248 | 3220 | 2000 | 3520 | 3578 | 3778 | 953 | 1062 | 2015 | 9703 | 12297 | 3265 | 3722 | 16359 |

### 挂载前历史 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 53 | 31506 | 5860 | 7190 | 7570 | 20100 | 8444 | 8668 | 8642 | 4647 | 71960 | 11837 | 11773 | 565063 | 35249 | 4551 | 13887 | 3433 | 3144000 | 38187 | 3830496 | 226250 | 11765 | 13869 | 17968 | 634748 | 3611 | 4687 | 4244 | 5645 | 25490 | 2000 | 2640 | 4781 | 41671 | 20468 | 25625 | 5273 | 27343 |
| 2 | MiniOS | 54 | 4574 | 4180 | 5084 | 5386 | 8376 | 4342 | 4348 | 4369 | 1678 | 47292 | 7776 | 7495 | 130437 | 4634 | 1706 | 8782 | 1961 | 1185496 | 30328 | 927000 | 70437 | 3546 | 8820 | 39531 | 178252 | 3225 | 2015 | 3453 | 3684 | 3853 | 937 | 1062 | 2000 | 9484 | 12312 | 3234 | 3730 | 16375 |
| 3 | MiniOS | 53 | 4636 | 4310 | 5244 | 5496 | 8672 | 4503 | 4504 | 4510 | 1768 | 50530 | 8096 | 7826 | 143938 | 4769 | 1788 | 9094 | 2049 | 1397496 | 30109 | 1091000 | 72938 | 3640 | 9023 | 40781 | 203000 | 5168 | 4968 | 3512 | 5184 | 3999 | 953 | 1078 | 4703 | 9890 | 30500 | 3297 | 3832 | 16672 |
| 4 | 基准内核 | 147 | 68724 | 9657 | 12858 | 13710 | 46838 | 17130 | 18447 | 15833 | 9784 | 174500 | 19354 | 15826 | 650437 | 36045 | 5143 | 15367 | 3881 | 5057000 | 44843 | 8421504 | 275562 | 20054 | 20900 | 22906 | 635000 | 4089 | 4781 | 4954 | 5895 | 26082 | 1984 | 2640 | 4703 | 45781 | 21672 | 24250 | 5406 | 26093 |
| 5 | 基准内核 | 54 | 40852 | 6766 | 9440 | 10248 | 26732 | 9236 | 8850 | 9086 | 4460 | 73600 | 11898 | 11994 | 564063 | 36978 | 4468 | 13357 | 3502 | 2951000 | 41656 | 3874496 | 220500 | 12929 | 13672 | 18156 | 650248 | 3691 | 4734 | 4216 | 5653 | 41168 | 1953 | 2687 | 4625 | 42453 | 21797 | 23609 | 5285 | 26593 |
| 6 | MiniOS | 58 | 4735 | 4234 | 5302 | 5458 | 8652 | 4420 | 4518 | 4472 | 1747 | 48719 | 8002 | 7716 | 145875 | 4780 | 1788 | 9098 | 2046 | 1720000 | 30125 | 1172504 | 74000 | 3656 | 9304 | 56406 | 362500 | 3478 | 2093 | 3676 | 3892 | 3970 | 1015 | 1093 | 2062 | 9750 | 12625 | 3562 | 3898 | 17453 |
| 7 | MiniOS | 54 | 4614 | 4137 | 5070 | 5398 | 8427 | 4403 | 4359 | 4392 | 1719 | 47855 | 8080 | 7814 | 153313 | 4667 | 1759 | 9042 | 2041 | 1373000 | 31718 | 1154496 | 72937 | 3695 | 8936 | 40969 | 199252 | 3333 | 2156 | 3522 | 3745 | 3872 | 937 | 1078 | 2031 | 9718 | 12406 | 3281 | 3769 | 17000 |
| 8 | 基准内核 | 55 | 32656 | 5988 | 7412 | 7676 | 20554 | 8662 | 8694 | 8652 | 4704 | 72180 | 12000 | 12006 | 553437 | 36362 | 4909 | 14934 | 4406 | 6072000 | 131187 | 5988000 | 303375 | 13609 | 16690 | 20219 | 677748 | 4147 | 4781 | 4550 | 6094 | 51815 | 3046 | 2640 | 4812 | 42578 | 21468 | 27125 | 5445 | 29828 |
| 9 | 基准内核 | 98 | 33144 | 6061 | 7818 | 8083 | 20940 | 8702 | 9277 | 8822 | 14857 | 72739 | 11854 | 12163 | 3246313 | 62621 | 27028 | 80165 | 17448 | 40766000 | 631890 | 43855000 | 993250 | 35585 | 95650 | 54906 | 8883252 | 15242 | 17984 | 12048 | 20975 | 154104 | 4593 | 2750 | 11718 | 303953 | 69546 | 171375 | 14914 | 112656 |
| 10 | MiniOS | 152 | 11543 | 4384 | 5588 | 11795 | 52436 | 20913 | 18116 | 16268 | 6965 | 111016 | 16672 | 8624 | 316000 | 5692 | 2103 | 9116 | 2140 | 1504496 | 35140 | 1324496 | 70687 | 3601 | 12496 | 40937 | 397252 | 4515 | 2062 | 3568 | 4170 | 4050 | 1046 | 1203 | 2109 | 9890 | 12562 | 3359 | 3890 | 34593 |

### 挂载前历史 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 146 | 54336 | 5880 | 7206 | 7634 | 66171 | 8690 | 8942 | 9262 | 5083 | 202640 | 12134 | 12170 | 941125 | 69870 | 5392 | 67786 | 4153 | 4078504 | 90406 | 4328000 | 219813 | 13210 | 53344 | 19437 | 1061752 | 4796 | 4609 | 4207 | 5979 | 46792 | 2390 | 2968 | 4640 | 64531 | 23468 | 98703 | 4886 | 52968 |
| 2 | MiniOS | 166 | 5354 | 6150 | 6685 | 6006 | 26058 | 4608 | 4640 | 4613 | 2167 | 142487 | 8642 | 8114 | 346750 | 9477 | 3630 | 41989 | 2852 | 6739000 | 65875 | 4464504 | 133063 | 9250 | 14396 | 69406 | 653000 | 6638 | 1984 | 3736 | 4068 | 4209 | 953 | 1093 | 2047 | 10359 | 13453 | 3765 | 3937 | 17093 |
| 3 | MiniOS | 61 | 4818 | 4499 | 5528 | 5726 | 25923 | 4813 | 4562 | 4667 | 4082 | 176577 | 8327 | 8132 | 393500 | 11144 | 2997 | 45162 | 3627 | 3920504 | 52125 | 2274504 | 74938 | 3742 | 10072 | 59625 | 463248 | 6483 | 2015 | 3742 | 3852 | 4030 | 937 | 1062 | 2000 | 10000 | 12593 | 3562 | 3996 | 16781 |
| 4 | 基准内核 | 61 | 55250 | 6194 | 7111 | 7774 | 61461 | 8522 | 8827 | 8776 | 4652 | 192488 | 11750 | 11840 | 725500 | 52770 | 3466 | 37622 | 3239 | 3728504 | 100921 | 3413000 | 227938 | 11765 | 35552 | 18625 | 833000 | 4851 | 4656 | 4372 | 5986 | 24978 | 2000 | 2656 | 4687 | 43047 | 20484 | 44297 | 5207 | 26750 |
| 5 | 基准内核 | 61 | 50596 | 5850 | 6999 | 7574 | 42714 | 8378 | 8641 | 8516 | 3732 | 208680 | 11522 | 11582 | 712250 | 52199 | 3601 | 37024 | 3221 | 3773000 | 98640 | 4003496 | 227750 | 13125 | 36165 | 19437 | 889500 | 4711 | 4703 | 4337 | 5921 | 26257 | 2609 | 2672 | 4718 | 43343 | 21078 | 43468 | 5277 | 26359 |
| 6 | MiniOS | 60 | 4866 | 4456 | 5586 | 5752 | 17696 | 4644 | 4646 | 4639 | 3089 | 121234 | 8616 | 8060 | 229625 | 8696 | 2137 | 30681 | 2371 | 2865496 | 42968 | 2121000 | 75125 | 3859 | 10252 | 55000 | 347248 | 5358 | 2015 | 3778 | 4042 | 4108 | 953 | 1062 | 2015 | 10140 | 13000 | 3609 | 4183 | 17218 |
| 7 | MiniOS | 61 | 4778 | 4301 | 5379 | 5624 | 18130 | 4454 | 4548 | 4549 | 2982 | 121854 | 8502 | 7936 | 250250 | 9913 | 2195 | 29533 | 2598 | 3090496 | 43578 | 2086504 | 74500 | 3710 | 9744 | 49344 | 366000 | 5318 | 1984 | 3582 | 4098 | 4016 | 953 | 1047 | 2047 | 9781 | 13375 | 4187 | 4421 | 17234 |
| 8 | 基准内核 | 71 | 64192 | 6396 | 7656 | 8170 | 92026 | 9492 | 9028 | 8966 | 5006 | 218560 | 12302 | 12148 | 752688 | 64031 | 3971 | 59014 | 4425 | 3974504 | 102250 | 5703000 | 227188 | 13546 | 39082 | 20344 | 1491748 | 7487 | 6015 | 5302 | 7384 | 28188 | 2015 | 2718 | 4812 | 53203 | 24031 | 46171 | 5500 | 29859 |
| 9 | 基准内核 | 60 | 52832 | 6001 | 7478 | 7900 | 52706 | 9375 | 9208 | 9185 | 4024 | 229218 | 13312 | 12612 | 763375 | 52693 | 3363 | 37690 | 4360 | 4435000 | 180000 | 8625000 | 301438 | 15046 | 31874 | 20250 | 966500 | 4609 | 4750 | 4612 | 6240 | 20913 | 2015 | 2640 | 4750 | 48015 | 21468 | 36281 | 5378 | 27265 |
| 10 | MiniOS | 62 | 4888 | 4435 | 5584 | 5778 | 70410 | 4682 | 4660 | 4641 | 3173 | 170914 | 28658 | 17385 | 626625 | 8487 | 2043 | 33546 | 2674 | 3276000 | 44703 | 2268504 | 77688 | 4031 | 10502 | 56000 | 368500 | 5655 | 2015 | 3814 | 4050 | 4242 | 968 | 1062 | 2015 | 10078 | 13093 | 3406 | 3953 | 16984 |

### 挂载前历史 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 完成通知 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 61 | 72268 | 5858 | 6998 | 7550 | 41790 | 8564 | 8607 | 8596 | 4419 | 450108 | 11792 | 11678 | 996937 | 81921 | 3905 | 36580 | 3978 | 4479496 | 161984 | 4763496 | 210500 | 11789 | 16012 | 20812 | 1102000 | 6656 | 4687 | 4296 | 5792 | 25952 | 1968 | 2625 | 4718 | 46265 | 22187 | 45687 | 5222 | 27359 |
| 2 | MiniOS | 62 | 4883 | 4484 | 5466 | 5698 | 17404 | 4586 | 4584 | 4577 | 2549 | 224198 | 8458 | 8110 | 375313 | 11591 | 2350 | 31690 | 3078 | 4479496 | 50781 | 2454496 | 76000 | 3882 | 10162 | 72812 | 491248 | 5656 | 2015 | 3785 | 3962 | 4232 | 937 | 1062 | 2000 | 10250 | 13593 | 3547 | 4152 | 17031 |
| 3 | MiniOS | 61 | 4908 | 4486 | 5610 | 5788 | 17507 | 4644 | 4615 | 4612 | 2633 | 199944 | 8591 | 8442 | 346125 | 10335 | 2419 | 32012 | 3017 | 4042000 | 56015 | 2512496 | 75938 | 3875 | 10452 | 76812 | 478252 | 6013 | 2078 | 3968 | 4100 | 4175 | 953 | 1062 | 2000 | 10140 | 13203 | 3515 | 4109 | 17359 |
| 4 | 基准内核 | 62 | 265735 | 15081 | 19975 | 23261 | 279319 | 29969 | 61450 | 63884 | 5154 | 1566442 | 12814 | 12442 | 1215312 | 87757 | 5151 | 96362 | 8212 | 17713504 | 320609 | 15898000 | 619000 | 27445 | 168053 | 19500 | 3484248 | 7000 | 19765 | 6583 | 13406 | 36004 | 2000 | 2656 | 4687 | 52359 | 25578 | 80656 | 5617 | 32875 |
| 5 | 基准内核 | 60 | 61563 | 5991 | 7303 | 7676 | 46484 | 8672 | 9192 | 9097 | 4187 | 458712 | 12392 | 12697 | 1527125 | 68728 | 3773 | 29642 | 4758 | 4713000 | 156687 | 4762000 | 224812 | 12414 | 37080 | 20406 | 1147748 | 6140 | 4781 | 4357 | 5894 | 24696 | 2046 | 3015 | 4781 | 48281 | 21937 | 47547 | 5199 | 27921 |
| 6 | MiniOS | 61 | 4724 | 4362 | 5444 | 5674 | 18030 | 4542 | 4545 | 4542 | 2500 | 199902 | 8729 | 8076 | 278687 | 11543 | 2259 | 28374 | 3022 | 4117000 | 68125 | 2896000 | 75688 | 3765 | 12379 | 81656 | 440000 | 5989 | 1968 | 3680 | 3946 | 4011 | 937 | 1047 | 2031 | 10093 | 12703 | 3343 | 3828 | 16859 |
| 7 | MiniOS | 61 | 4780 | 4410 | 5471 | 5782 | 18162 | 4580 | 5234 | 4946 | 2511 | 190814 | 8218 | 8030 | 297000 | 9935 | 2241 | 29390 | 3180 | 4065496 | 52000 | 2413504 | 72937 | 3734 | 9687 | 70031 | 440748 | 5686 | 2000 | 4402 | 5528 | 6486 | 953 | 2406 | 5703 | 15906 | 25703 | 10172 | 6421 | 28468 |
| 8 | 基准内核 | 60 | 73134 | 6482 | 7419 | 7867 | 49272 | 8940 | 9507 | 8992 | 4091 | 406349 | 13162 | 13476 | 1545625 | 88783 | 4670 | 54336 | 5392 | 6101000 | 124125 | 5710000 | 229813 | 14304 | 47154 | 20750 | 1460500 | 6774 | 4812 | 4864 | 6309 | 27130 | 2062 | 2750 | 4843 | 49640 | 23718 | 56937 | 5550 | 30421 |
| 9 | 基准内核 | 61 | 94781 | 6673 | 7258 | 7882 | 48090 | 9425 | 8956 | 9011 | 3878 | 481700 | 11523 | 11508 | 845312 | 56508 | 2991 | 40158 | 5478 | 3789496 | 169390 | 3878496 | 214187 | 11656 | 25378 | 18594 | 966252 | 5778 | 4656 | 4693 | 5670 | 25710 | 2015 | 2593 | 4750 | 40859 | 21890 | 50937 | 5136 | 27671 |
| 10 | MiniOS | 60 | 4692 | 4285 | 5340 | 5540 | 17532 | 4468 | 4482 | 4497 | 2252 | 192254 | 8143 | 7834 | 303375 | 9391 | 2134 | 33860 | 2968 | 4048000 | 53687 | 2815000 | 73375 | 3703 | 9534 | 72312 | 497500 | 5331 | 1921 | 3544 | 3867 | 3906 | 922 | 1062 | 1953 | 9765 | 12547 | 3500 | 3832 | 17250 |

## 注册缓冲区与跨设备传输

以下为上轮历史数据。共用 ELF SHA256 为 `4b47ba9ea50e303b1a4fbbdf19b108a5bd34bb02539bc28c962988434ba11b35`。

[新增负载](ring-bench.c)使用同一份静态 musl ELF，分别预热一次，每次启动测五批，每批 64 次。两个系统在每种核数下各启动五次。各批、各次启动均取中位数，详见下表。

- 固定缓冲链在内存卷使用两段已注册的 64 字节内存。每次提交一条 WRITE_FIXED 和 READ_FIXED 组成的软链接，检查两个完成记录的顺序、长度、标志及全部数据。计时不含注册、注销和建环。
- 整页转移先写入管道，用两次 splice 经本地流套接字送回管道，再读出并校验 4096 个字节。计时包含两次用户态复制。此处测量的是本地流。
- [设备专项](file-dma.c)单独运行 `python3 benchmark/minios/smoke.py arm64 --network --timeout 60`。8 MiB 下，宿主机通过本地 UDP 转发请求，块设备同步读入 VirtIO 网卡发送槽，CPU 验证数据并计算校验和，网卡直接发送所选区间。长度依次为 1、17、511、512、513、1024 字节，重复四轮，各轮偏移不同。每个回复均逐字节检查。下列宿主机往返时间包含虚拟设备及网络转发，首包还含错误路径和 fsync。原生扩展缺少同语义对照，不计入 10 倍目标，未测实机。

- 1 核，去掉首包后 23 次中位数 91750 ns。含首包的原始值（ns）为 [2533875, 154000, 155250, 144625, 119291, 123167, 141459, 118458, 127542, 121208, 116708, 107791, 85875, 90667, 91750, 86667, 84958, 86791, 87916, 79875, 85709, 81417, 79167, 83333]。
- 4 核，去掉首包后 23 次中位数 104667 ns。含首包的原始值（ns）为 [2148416, 163958, 133333, 121500, 108416, 107917, 112917, 102542, 104500, 100584, 107458, 106042, 100292, 100917, 101166, 99750, 98959, 101959, 104667, 97791, 99958, 109750, 119625, 112375]。

### 固定缓冲区历史数据 · 低内存验收

单核 8 MiB 静态 musl 验证，单位 ns/op，不计入比值。

| musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 整页转移 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 51 | 4298 | 4155 | 5121 | 5063 | 8270 | 4286 | 4280 | 4270 | 1714 | 45967 | 7548 | 6917 | 131875 | 4529 | 1722 | 11376 | 2026 | 1190000 | 27547 | 1022504 | 70125 | 3461 | 8442 | 42187 | 190752 | 3284 | 1968 | 3272 | 3569 | 3754 | 921 | 984 | 1828 | 9468 | 12000 | 3062 | 16422 |

### 固定缓冲区历史数据 · 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 52 | 31374 | 5844 | 7024 | 7378 | 20680 | 8365 | 8913 | 8718 | 4599 | 70666 | 11649 | 11744 | 586000 | 35249 | 4558 | 14262 | 3411 | 3087000 | 39031 | 3578504 | 231000 | 11781 | 13912 | 18718 | 615252 | 3872 | 6656 | 6374 | 7628 | 59654 | 4437 | 6578 | 13531 | 152781 | 62484 | 23625 | 26421 |
| 2 | MiniOS | 52 | 4300 | 4148 | 5126 | 5165 | 8163 | 4339 | 4355 | 4378 | 1745 | 45366 | 7262 | 7089 | 141812 | 5041 | 1748 | 11732 | 4944 | 3447496 | 47578 | 2561496 | 73688 | 3640 | 18054 | 43094 | 213500 | 3404 | 1953 | 3372 | 3699 | 3791 | 890 | 1031 | 1937 | 9703 | 12203 | 3234 | 16468 |
| 3 | MiniOS | 52 | 4336 | 4226 | 5040 | 5079 | 8111 | 4380 | 4404 | 4364 | 1733 | 46254 | 19431 | 13134 | 323937 | 6903 | 1770 | 10153 | 2011 | 1221000 | 26812 | 1005000 | 76062 | 3492 | 8434 | 42531 | 183500 | 3260 | 1906 | 3455 | 3837 | 4032 | 875 | 1047 | 1922 | 9672 | 12734 | 3171 | 16750 |
| 4 | 基准内核 | 52 | 32884 | 5865 | 7786 | 7818 | 20424 | 9270 | 9250 | 9398 | 4650 | 74030 | 11333 | 11460 | 536063 | 35642 | 4430 | 13224 | 3429 | 2990000 | 37015 | 8673496 | 708875 | 34195 | 37650 | 52500 | 2339252 | 6944 | 16468 | 5052 | 14286 | 58810 | 4578 | 7875 | 13421 | 133265 | 21421 | 77328 | 81781 |
| 5 | 基准内核 | 56 | 90864 | 10304 | 14110 | 14400 | 40717 | 17650 | 17802 | 19926 | 10416 | 171909 | 18362 | 21396 | 1112562 | 112123 | 9824 | 28442 | 6341 | 8559000 | 135765 | 8255496 | 600812 | 23796 | 27220 | 20656 | 3185000 | 7724 | 7562 | 6886 | 11238 | 64245 | 4984 | 4375 | 13797 | 194593 | 57625 | 48625 | 91797 |
| 6 | MiniOS | 58 | 4408 | 7134 | 5096 | 6872 | 13136 | 5306 | 9862 | 12121 | 11478 | 79456 | 9519 | 7072 | 344500 | 6237 | 3290 | 18418 | 2963 | 2746504 | 27515 | 1975000 | 157250 | 8054 | 14210 | 71718 | 271500 | 5630 | 4390 | 4288 | 3626 | 7088 | 1812 | 2218 | 1890 | 9437 | 12234 | 3265 | 17203 |
| 7 | MiniOS | 53 | 6783 | 4580 | 5255 | 7331 | 14012 | 5653 | 4820 | 5218 | 3190 | 69029 | 9500 | 10433 | 297000 | 7068 | 2754 | 14004 | 2557 | 2725496 | 39312 | 2218000 | 72375 | 3468 | 11184 | 53531 | 252748 | 5132 | 3703 | 4238 | 5436 | 5080 | 1984 | 2343 | 4515 | 26906 | 12296 | 3281 | 17390 |
| 8 | 基准内核 | 53 | 31868 | 5923 | 7059 | 7528 | 20099 | 19082 | 14810 | 15858 | 9178 | 209543 | 27225 | 20428 | 1704375 | 88757 | 4625 | 14215 | 4064 | 3271504 | 44156 | 3813496 | 230000 | 11562 | 13398 | 18781 | 581748 | 3507 | 4687 | 4182 | 11506 | 56632 | 4390 | 6453 | 5078 | 182797 | 23312 | 26828 | 27390 |
| 9 | 基准内核 | 52 | 33110 | 5831 | 7198 | 7491 | 49544 | 28278 | 12814 | 8627 | 4570 | 70512 | 11444 | 11548 | 526250 | 36736 | 4653 | 14180 | 3459 | 3073496 | 41703 | 3706000 | 224875 | 11757 | 13814 | 18375 | 626752 | 3604 | 4640 | 4262 | 5752 | 26638 | 1968 | 2640 | 4750 | 44281 | 20515 | 24140 | 25672 |
| 10 | MiniOS | 52 | 4353 | 4157 | 5021 | 5022 | 7920 | 4254 | 4256 | 4321 | 1680 | 45094 | 7396 | 6800 | 133750 | 4491 | 1681 | 11018 | 1978 | 1196000 | 26671 | 1005504 | 68688 | 3336 | 8329 | 42844 | 187748 | 3241 | 1906 | 3336 | 3581 | 3728 | 859 | 1000 | 1859 | 9375 | 12031 | 3015 | 16312 |

### 固定缓冲区历史数据 · 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 58 | 46348 | 5976 | 6938 | 7400 | 43952 | 8327 | 8571 | 8414 | 3041 | 185350 | 11460 | 11169 | 647063 | 44449 | 1994 | 41190 | 2813 | 2859000 | 68734 | 2902000 | 216687 | 11937 | 40271 | 17500 | 771252 | 3135 | 4859 | 4176 | 5593 | 27128 | 1937 | 2547 | 4656 | 42390 | 20875 | 50406 | 26968 |
| 2 | MiniOS | 62 | 4717 | 4448 | 5612 | 5508 | 18162 | 4560 | 4562 | 4690 | 2638 | 113274 | 7978 | 7534 | 234875 | 7916 | 1574 | 33004 | 1467 | 2471496 | 37218 | 1952000 | 73687 | 3601 | 9551 | 50375 | 350500 | 5034 | 1890 | 3715 | 3935 | 3952 | 906 | 1015 | 1906 | 10422 | 13531 | 3187 | 17000 |
| 3 | MiniOS | 61 | 4632 | 4382 | 5479 | 5438 | 18022 | 4466 | 4514 | 4580 | 2849 | 115572 | 16463 | 7648 | 264375 | 7727 | 1636 | 33749 | 1342 | 2362496 | 37281 | 1810000 | 74625 | 3687 | 9520 | 50500 | 308248 | 3455 | 1843 | 3570 | 3928 | 4000 | 875 | 1000 | 1875 | 10218 | 13093 | 3171 | 16734 |
| 4 | 基准内核 | 59 | 51764 | 5836 | 6932 | 7470 | 48087 | 8709 | 8755 | 8259 | 2287 | 174298 | 11500 | 11775 | 665438 | 42657 | 2155 | 35821 | 2634 | 3609504 | 91718 | 4155000 | 211187 | 11710 | 33850 | 18969 | 850748 | 4453 | 4672 | 4418 | 5956 | 25415 | 1984 | 2593 | 4656 | 43203 | 21859 | 51515 | 26640 |
| 5 | 基准内核 | 59 | 47526 | 5952 | 7293 | 7895 | 45266 | 8546 | 8690 | 8602 | 2170 | 183160 | 11902 | 11537 | 650375 | 39893 | 5322 | 40764 | 1745 | 3242000 | 70968 | 3226000 | 220000 | 12046 | 40726 | 19906 | 807752 | 4017 | 4953 | 4250 | 5694 | 26502 | 2109 | 2656 | 4796 | 43656 | 21781 | 51062 | 27828 |
| 6 | MiniOS | 60 | 4578 | 4400 | 5542 | 5423 | 17858 | 4508 | 4488 | 4488 | 2434 | 105455 | 7822 | 7446 | 220437 | 6518 | 2296 | 33156 | 2008 | 2494504 | 37562 | 1947504 | 71563 | 3523 | 9428 | 50000 | 319252 | 3032 | 1859 | 3518 | 3820 | 3901 | 843 | 1000 | 1859 | 9843 | 12672 | 3078 | 16375 |
| 7 | MiniOS | 58 | 4656 | 4412 | 5476 | 5401 | 18958 | 4584 | 4578 | 4630 | 2508 | 106476 | 7795 | 7498 | 234438 | 8328 | 1643 | 33370 | 1788 | 2600496 | 36812 | 1953000 | 74750 | 3640 | 9440 | 49469 | 329000 | 4334 | 1828 | 3633 | 3832 | 3961 | 875 | 1000 | 1859 | 10078 | 12937 | 3109 | 17203 |
| 8 | 基准内核 | 58 | 48828 | 5734 | 6979 | 7452 | 45998 | 8210 | 8614 | 8404 | 2674 | 168191 | 11243 | 11115 | 618938 | 38858 | 2857 | 40618 | 2280 | 3163000 | 81672 | 3075504 | 215813 | 12117 | 32203 | 18781 | 839500 | 4397 | 4671 | 4343 | 5687 | 26934 | 1953 | 2625 | 4812 | 45656 | 20859 | 50312 | 25578 |
| 9 | 基准内核 | 58 | 49125 | 5691 | 6984 | 7304 | 48108 | 8680 | 8922 | 8728 | 2614 | 162354 | 11318 | 11279 | 627813 | 41513 | 2859 | 41517 | 2757 | 3354000 | 91703 | 3187504 | 223313 | 11796 | 37554 | 18531 | 833000 | 3201 | 4593 | 4152 | 5574 | 26912 | 1984 | 2609 | 4640 | 42406 | 20859 | 53078 | 27609 |
| 10 | MiniOS | 61 | 4682 | 4486 | 5638 | 5530 | 20204 | 4694 | 4712 | 4662 | 2793 | 112467 | 8092 | 7768 | 236312 | 7554 | 2204 | 34550 | 1366 | 2574000 | 37031 | 1965000 | 75687 | 3789 | 9786 | 50312 | 326500 | 4898 | 1984 | 3608 | 4008 | 4072 | 890 | 1015 | 1890 | 10328 | 12781 | 3250 | 16828 |

### 固定缓冲区历史数据 · 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 58 | 64556 | 5788 | 7026 | 7448 | 44314 | 8282 | 8565 | 8528 | 6223 | 492030 | 11822 | 11868 | 881687 | 66988 | 3206 | 37966 | 3641 | 4044504 | 168828 | 4473496 | 208063 | 11882 | 37393 | 22437 | 1068000 | 5545 | 4734 | 4584 | 5696 | 26042 | 2047 | 2656 | 4718 | 41937 | 20734 | 49687 | 26468 |
| 2 | MiniOS | 62 | 4676 | 4498 | 5666 | 5550 | 18457 | 4631 | 4639 | 4588 | 2019 | 195553 | 8042 | 7666 | 322000 | 10605 | 2165 | 32272 | 2907 | 3956000 | 58906 | 2300496 | 75750 | 3687 | 9699 | 72812 | 505748 | 5231 | 1875 | 3650 | 3922 | 3998 | 875 | 1000 | 1859 | 10187 | 12937 | 3390 | 17843 |
| 3 | MiniOS | 58 | 4457 | 4372 | 5462 | 5318 | 17902 | 4566 | 4578 | 4580 | 2292 | 190936 | 7825 | 7493 | 293812 | 9672 | 2106 | 33522 | 2912 | 3917000 | 47750 | 2487000 | 73375 | 3531 | 9230 | 76125 | 536000 | 5783 | 1859 | 3596 | 3788 | 3808 | 843 | 953 | 1781 | 9906 | 12593 | 3187 | 17296 |
| 4 | 基准内核 | 122 | 65776 | 5744 | 6934 | 7376 | 53938 | 8276 | 8524 | 8432 | 6080 | 499362 | 11764 | 11610 | 835312 | 57637 | 3217 | 23199 | 3498 | 4509000 | 210171 | 4333000 | 247375 | 12429 | 44803 | 18812 | 1097000 | 6079 | 4593 | 4201 | 5674 | 25938 | 1968 | 2671 | 4656 | 44468 | 21312 | 53671 | 26578 |
| 5 | 基准内核 | 61 | 64028 | 5911 | 7114 | 7410 | 50564 | 8291 | 8506 | 8479 | 3844 | 502626 | 11670 | 11670 | 786875 | 63556 | 3262 | 41942 | 5554 | 4234000 | 177328 | 3780000 | 234313 | 12109 | 43308 | 19562 | 1032500 | 5449 | 4718 | 4253 | 5672 | 26384 | 1953 | 2640 | 4781 | 49265 | 21687 | 51125 | 27172 |
| 6 | MiniOS | 60 | 4890 | 4424 | 5540 | 5520 | 18769 | 4546 | 4584 | 4579 | 2513 | 190195 | 7832 | 7556 | 320000 | 9825 | 2156 | 32521 | 2685 | 3932496 | 61765 | 2399000 | 71813 | 3515 | 9280 | 81750 | 427000 | 5455 | 1890 | 3662 | 3885 | 3877 | 843 | 1047 | 1890 | 9718 | 12546 | 3172 | 16515 |
| 7 | MiniOS | 61 | 4528 | 4416 | 5512 | 5586 | 18406 | 4516 | 4489 | 4512 | 2123 | 191746 | 7610 | 7350 | 310688 | 10846 | 2048 | 33918 | 2613 | 4377000 | 58062 | 2552000 | 77375 | 3601 | 9509 | 73812 | 470748 | 5398 | 1828 | 3500 | 3768 | 3888 | 828 | 968 | 1812 | 9656 | 12953 | 3140 | 17765 |
| 8 | 基准内核 | 57 | 63334 | 5818 | 7116 | 7510 | 47458 | 8220 | 8482 | 8356 | 3712 | 479616 | 11881 | 11670 | 804375 | 58267 | 2458 | 41256 | 3476 | 4512496 | 183187 | 3699000 | 217000 | 12265 | 40866 | 17969 | 1036752 | 5569 | 4562 | 4174 | 5710 | 25784 | 1968 | 2593 | 4609 | 41890 | 22015 | 54812 | 26484 |
| 9 | 基准内核 | 60 | 71916 | 6123 | 7180 | 7554 | 44365 | 8528 | 8688 | 8600 | 3992 | 567524 | 11836 | 11836 | 805375 | 55257 | 4929 | 39050 | 3122 | 3982000 | 187937 | 4042000 | 230188 | 12625 | 40703 | 18968 | 1178000 | 5368 | 4656 | 4242 | 5716 | 25466 | 2062 | 2718 | 4859 | 46453 | 21672 | 102750 | 40562 |
| 10 | MiniOS | 60 | 4581 | 4432 | 5560 | 5459 | 19308 | 4540 | 4548 | 4550 | 2097 | 203590 | 8008 | 7480 | 327813 | 9294 | 1682 | 33933 | 3028 | 4075496 | 62640 | 2531000 | 74000 | 3578 | 9460 | 75437 | 497000 | 5675 | 1906 | 3614 | 3960 | 4048 | 890 | 1000 | 1906 | 10265 | 13312 | 3265 | 16968 |

## 单核波动复测

单核路径连接在主测试中基准内核的五个样本介于 44281 和 194593 ns/op，波动较大。八架构回归结束后，用同一程序和镜像、PERF_CPUS="1" 独立再测五轮。注册缓冲区链式读写、整页转移、路径连接和启动时钟的复测比值分别为 7.51、1.61、4.63 和 7.12 倍。主表保留首次完整三组结果，单次达标不能说明稳定达到 10 倍。

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 | 固定缓冲链 | 整页转移 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 52 | 34564 | 6018 | 7274 | 7364 | 19706 | 8472 | 8784 | 8574 | 4425 | 72064 | 12968 | 12954 | 530437 | 33662 | 4250 | 13144 | 3337 | 2954000 | 41781 | 3687000 | 222563 | 11812 | 13472 | 19062 | 611000 | 3439 | 4546 | 4128 | 5470 | 26989 | 1937 | 2562 | 4609 | 41812 | 20156 | 22859 | 25172 |
| 2 | MiniOS | 52 | 4320 | 4159 | 4967 | 5096 | 7902 | 4246 | 4273 | 4310 | 1690 | 45435 | 7266 | 6948 | 132313 | 4462 | 1677 | 11245 | 1986 | 1199504 | 27109 | 999000 | 68875 | 3382 | 8357 | 41906 | 193000 | 3217 | 2046 | 3286 | 3626 | 3656 | 828 | 984 | 1828 | 9297 | 12125 | 3203 | 16156 |
| 3 | MiniOS | 54 | 4406 | 4278 | 5212 | 5184 | 8145 | 4340 | 4443 | 4374 | 1702 | 45450 | 7354 | 7145 | 136875 | 4499 | 1723 | 11843 | 2044 | 1241504 | 27171 | 1040504 | 71938 | 3414 | 8582 | 42687 | 189752 | 3327 | 1937 | 3366 | 3778 | 3791 | 906 | 1046 | 1937 | 9953 | 12937 | 3187 | 16703 |
| 4 | 基准内核 | 51 | 29430 | 5544 | 6938 | 7268 | 18826 | 8292 | 8370 | 8295 | 4299 | 69360 | 11027 | 11020 | 500937 | 33284 | 4257 | 13277 | 3453 | 2811000 | 41265 | 3641504 | 214937 | 11976 | 13126 | 19875 | 565000 | 3515 | 4547 | 4144 | 5630 | 27520 | 2000 | 2609 | 4672 | 39468 | 20421 | 22484 | 25172 |
| 5 | 基准内核 | 53 | 31756 | 5858 | 7217 | 7509 | 19840 | 8379 | 8649 | 8956 | 4604 | 96466 | 12406 | 12082 | 658438 | 38653 | 5026 | 13626 | 3456 | 3254000 | 39640 | 3773504 | 228062 | 11656 | 13826 | 18406 | 590252 | 3569 | 4687 | 4166 | 5632 | 23938 | 1984 | 2640 | 5484 | 44656 | 20359 | 24797 | 26687 |
| 6 | MiniOS | 52 | 4385 | 4337 | 5172 | 5164 | 8283 | 4419 | 4388 | 4321 | 1713 | 45162 | 7308 | 6970 | 135812 | 4442 | 1718 | 11523 | 2012 | 1211504 | 27000 | 1006504 | 69375 | 3492 | 8578 | 42531 | 191500 | 3355 | 1922 | 3349 | 3740 | 3792 | 890 | 1031 | 1906 | 9515 | 12250 | 3047 | 16422 |
| 7 | MiniOS | 52 | 4407 | 4267 | 5162 | 5196 | 8196 | 4424 | 4400 | 4330 | 1775 | 46436 | 13486 | 7550 | 167937 | 5603 | 1993 | 11882 | 2268 | 1258000 | 27421 | 1020496 | 70812 | 3453 | 8656 | 43468 | 187252 | 3350 | 1984 | 3360 | 3751 | 3912 | 906 | 1046 | 1937 | 9640 | 16234 | 3171 | 16437 |
| 8 | 基准内核 | 54 | 31207 | 5941 | 7522 | 7635 | 20982 | 8697 | 8898 | 8822 | 4689 | 72505 | 11818 | 11660 | 520500 | 34477 | 4552 | 14804 | 3509 | 3109000 | 40062 | 3671000 | 228125 | 11585 | 13984 | 17531 | 616252 | 3638 | 4703 | 4238 | 5765 | 26956 | 2093 | 2656 | 4812 | 44812 | 20937 | 23922 | 26515 |
| 9 | 基准内核 | 52 | 31136 | 5862 | 10820 | 9520 | 25536 | 9336 | 10165 | 8900 | 4529 | 73756 | 11277 | 11407 | 523812 | 33970 | 4435 | 13214 | 3471 | 3201504 | 39687 | 3679000 | 221187 | 11554 | 13494 | 19531 | 618500 | 3569 | 4750 | 4244 | 5634 | 27835 | 2015 | 2609 | 4672 | 44875 | 20500 | 25734 | 31047 |
| 10 | MiniOS | 58 | 4396 | 4367 | 5249 | 5232 | 8624 | 4608 | 4430 | 4432 | 1752 | 45840 | 7469 | 7200 | 136250 | 4583 | 1731 | 8453 | 2024 | 1213496 | 26953 | 1005496 | 71500 | 3382 | 8490 | 42468 | 187500 | 3321 | 1984 | 3362 | 3706 | 3802 | 875 | 1015 | 1890 | 9718 | 12359 | 3187 | 16422 |
| — | 基准内核中位数 | 52 | 31207 | 5862 | 7274 | 7509 | 19840 | 8472 | 8784 | 8822 | 4529 | 72505 | 11818 | 11660 | 523812 | 33970 | 4435 | 13277 | 3456 | 3109000 | 40062 | 3679000 | 222563 | 11656 | 13494 | 19062 | 611000 | 3569 | 4687 | 4166 | 5632 | 26989 | 2000 | 2609 | 4672 | 44656 | 20421 | 23922 | 26515 |
| — | MiniOS 中位数 | 52 | 4396 | 4278 | 5172 | 5184 | 8196 | 4419 | 4400 | 4330 | 1713 | 45450 | 7354 | 7145 | 136250 | 4499 | 1723 | 11523 | 2024 | 1213496 | 27109 | 1006504 | 70812 | 3414 | 8578 | 42531 | 189752 | 3327 | 1984 | 3360 | 3740 | 3792 | 890 | 1031 | 1906 | 9640 | 12359 | 3187 | 16422 |
| — | 耗时比 | 1.00 | 7.10 | 1.37 | 1.41 | 1.45 | 2.42 | 1.92 | 2.00 | 2.04 | 2.64 | 1.60 | 1.61 | 1.63 | 3.84 | 7.55 | 2.57 | 1.15 | 1.71 | 2.56 | 1.48 | 3.66 | 3.14 | 3.41 | 1.57 | 0.45 | 3.22 | 1.07 | 2.36 | 1.24 | 1.51 | 7.12 | 2.25 | 2.53 | 2.45 | 4.63 | 1.65 | 7.51 | 1.61 |

## Unix 域路径监听和描述符传递

以下为上一轮历史记录。共享程序 SHA256 为 `bf3ef49b7304bbb0f099796f5a893374310d4ed2af95385ccd8bab17b83e1065`。

[程序](kernel-bench.c)在内存卷上使用一个线程，分别预热一次，每次启动测五批，每批 64 次。各配置下两个系统分别启动五次，报告五次结果的中位数，单位为 ns/op。倍率为基准内核中位数除以 MiniOS 中位数。

- 路径连接复用绑定好的监听端，每次新建流套接字、连接、接收连接、关闭两端。计时不含监听端的绑定与删除。
- 描述符传递复用已连接的流，每次发送一个字节及一个 eventfd，核对接收内容和关闭标志，通过收到的别名写入 7，再从原描述符读取并核对，最后关闭别名。
- 计时外由[功能测试](events.c)执行跨进程文件传递、发送方退出、窥读、截断、排队引用释放和进程描述符耗尽。原生 8 MiB 单核、四核的路径连接分别为 9437、9625 ns/op，描述符传递分别为 11812、12234 ns/op。这些原生结果不参与倍率计算。

| 负载 | vCPU | 基准内核 | MiniOS | 耗时比 |
|---|---:|---:|---:|---:|
| 本地流路径连接、接收和关闭 | 1 | 47125 | 9359 | 5.04× |
| 本地流路径连接、接收和关闭 | 4 | 47203 | 9765 | 4.83× |
| 本地流路径连接、接收和关闭 | 8 | 44984 | 9828 | 4.58× |
| 本地传递计数器并验证共享状态 | 1 | 21640 | 13015 | 1.66× |
| 本地传递计数器并验证共享状态 | 4 | 21125 | 12906 | 1.64× |
| 本地传递计数器并验证共享状态 | 8 | 21687 | 12750 | 1.70× |

首轮测量与其他回归部分重叠，单核路径连接的基准内核样本在 71625 至 190046 ns/op 之间。为降低宿主负载影响，在回归完成后重跑全部配置，上表和验收结论统一采用复测结果。两轮的共享 ELF 与基准镜像哈希一致。首轮数据保留在后文。

### 路径监听复测 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 54 | 30223 | 5796 | 7040 | 7358 | 19554 | 8336 | 8601 | 8491 | 4439 | 68630 | 11537 | 11510 | 511687 | 33587 | 4532 | 13598 | 3371 | 3012504 | 39625 | 3679000 | 214250 | 11945 | 13596 | 17531 | 581752 | 3540 | 4609 | 4169 | 5610 | 24130 | 1984 | 2703 | 4656 | 40125 | 20984 |
| 2 | MiniOS | 56 | 4680 | 3994 | 4918 | 5063 | 8060 | 4089 | 4136 | 4140 | 1659 | 45356 | 7287 | 7048 | 126000 | 4522 | 1652 | 8423 | 1927 | 1129496 | 26015 | 909504 | 68125 | 3421 | 8398 | 39500 | 177248 | 3285 | 1859 | 3609 | 3534 | 3858 | 859 | 984 | 1843 | 9093 | 12156 |
| 3 | MiniOS | 57 | 4806 | 4098 | 5092 | 5132 | 8520 | 4248 | 4254 | 4262 | 1678 | 45362 | 7566 | 7228 | 127750 | 4643 | 1704 | 8632 | 1982 | 1198000 | 26390 | 924496 | 69625 | 3453 | 8654 | 39812 | 179500 | 3355 | 1937 | 3707 | 3658 | 4040 | 906 | 1031 | 1953 | 9437 | 13281 |
| 4 | 基准内核 | 56 | 30792 | 5769 | 7312 | 7770 | 20589 | 8728 | 8878 | 11195 | 4724 | 69384 | 12037 | 12100 | 548687 | 44383 | 24010 | 70982 | 17153 | 41356000 | 201390 | 40562000 | 2088063 | 38953 | 69608 | 63625 | 8831500 | 15819 | 14375 | 10580 | 17290 | 185594 | 4343 | 6375 | 13797 | 315875 | 152640 |
| 5 | 基准内核 | 165 | 216475 | 6007 | 7524 | 7782 | 21133 | 10464 | 11602 | 11112 | 6523 | 112890 | 14877 | 13580 | 727938 | 80003 | 7107 | 14508 | 3576 | 3680504 | 50031 | 4430504 | 235937 | 12210 | 14229 | 19656 | 702000 | 3839 | 5062 | 4334 | 6030 | 28824 | 2250 | 3515 | 4922 | 46203 | 21640 |
| 6 | MiniOS | 58 | 4992 | 4202 | 5159 | 5306 | 8559 | 4307 | 4282 | 4340 | 1755 | 46755 | 7518 | 7422 | 137937 | 4688 | 1773 | 13378 | 2031 | 1474496 | 26453 | 984496 | 71250 | 3554 | 8785 | 42500 | 192000 | 3493 | 1922 | 3700 | 3688 | 4117 | 1390 | 1281 | 2000 | 9343 | 13109 |
| 7 | MiniOS | 56 | 4801 | 4170 | 5104 | 5249 | 8575 | 4285 | 4246 | 4300 | 1733 | 45594 | 7594 | 7344 | 130500 | 4686 | 1732 | 8634 | 2010 | 1172000 | 26671 | 926000 | 71500 | 3476 | 8636 | 41031 | 177752 | 3423 | 1906 | 3696 | 3670 | 3952 | 890 | 1031 | 1937 | 9359 | 12031 |
| 8 | 基准内核 | 58 | 31160 | 5810 | 7370 | 7622 | 20223 | 8403 | 8772 | 8774 | 4665 | 72722 | 11676 | 11842 | 565938 | 34791 | 5319 | 16236 | 3786 | 3518000 | 51734 | 4989496 | 342000 | 12031 | 15423 | 20594 | 676252 | 3919 | 4859 | 4588 | 6177 | 30532 | 2000 | 2687 | 4781 | 49046 | 21593 |
| 9 | 基准内核 | 58 | 34150 | 5856 | 7167 | 7580 | 20402 | 8722 | 8935 | 8831 | 5500 | 94943 | 12934 | 12334 | 548875 | 37101 | 4617 | 15726 | 3592 | 3650000 | 44593 | 4938000 | 242437 | 12757 | 15039 | 20406 | 689000 | 3788 | 4718 | 4266 | 5764 | 27424 | 2234 | 2656 | 4890 | 47125 | 22031 |
| 10 | MiniOS | 56 | 13606 | 4103 | 5118 | 5278 | 8549 | 4530 | 4796 | 4644 | 1750 | 46810 | 15440 | 8829 | 146000 | 6097 | 1855 | 9045 | 2006 | 1517496 | 26906 | 1001000 | 71250 | 3554 | 8974 | 40906 | 190500 | 3504 | 1921 | 3779 | 3675 | 4126 | 1234 | 1015 | 1953 | 9547 | 13015 |

### 路径监听复测 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 62 | 52322 | 14920 | 16303 | 20301 | 44262 | 31682 | 33567 | 21836 | 3732 | 216036 | 12038 | 12120 | 810875 | 53588 | 3206 | 35851 | 3162 | 3469000 | 85328 | 3468496 | 216250 | 12257 | 39515 | 19125 | 930500 | 4990 | 4609 | 4174 | 5758 | 26348 | 1968 | 2562 | 4625 | 44187 | 20984 |
| 2 | MiniOS | 65 | 5038 | 4304 | 5497 | 5582 | 17788 | 4481 | 4473 | 4488 | 3078 | 123773 | 8165 | 7878 | 244125 | 8638 | 2359 | 28992 | 2601 | 3209000 | 39531 | 2109000 | 74250 | 3640 | 9506 | 50250 | 348248 | 5337 | 1906 | 4046 | 4270 | 4362 | 1203 | 1078 | 2047 | 10062 | 13468 |
| 3 | MiniOS | 65 | 5158 | 4463 | 6377 | 5580 | 18020 | 4474 | 4566 | 4458 | 2999 | 124332 | 8220 | 7892 | 230687 | 8056 | 2333 | 27778 | 2175 | 2961000 | 53078 | 2400000 | 75812 | 3812 | 9924 | 64219 | 408000 | 5904 | 1890 | 3914 | 3859 | 4136 | 875 | 1015 | 1906 | 9781 | 12906 |
| 4 | 基准内核 | 66 | 58167 | 5896 | 7132 | 7658 | 45800 | 8576 | 8844 | 8600 | 3551 | 206084 | 11778 | 11799 | 782063 | 52871 | 3203 | 40812 | 3279 | 4559000 | 114672 | 5990000 | 232687 | 11976 | 35223 | 18375 | 922500 | 4532 | 4593 | 4202 | 5650 | 26962 | 2000 | 2609 | 4718 | 51422 | 24109 |
| 5 | 基准内核 | 62 | 49279 | 5786 | 6956 | 7488 | 40624 | 8379 | 9030 | 8476 | 3545 | 206393 | 11824 | 11930 | 705312 | 52719 | 4259 | 42402 | 3501 | 3593000 | 88515 | 3547504 | 217125 | 12445 | 25248 | 18562 | 906252 | 4519 | 4718 | 4230 | 5760 | 38552 | 1968 | 2593 | 4593 | 44093 | 20609 |
| 6 | MiniOS | 62 | 5010 | 4384 | 5344 | 5420 | 18172 | 4414 | 4421 | 4434 | 3140 | 128989 | 8321 | 7744 | 285187 | 8899 | 2168 | 29234 | 2363 | 2824504 | 38859 | 2059496 | 72938 | 3687 | 9400 | 55406 | 312752 | 5224 | 1875 | 3808 | 3725 | 4044 | 859 | 1000 | 1890 | 9734 | 13140 |
| 7 | MiniOS | 64 | 5009 | 4353 | 5312 | 5558 | 18890 | 4592 | 4742 | 5194 | 3358 | 124398 | 8193 | 7609 | 249687 | 8527 | 3123 | 29454 | 3603 | 4415496 | 48906 | 2566000 | 73437 | 3656 | 12094 | 75156 | 483500 | 5134 | 1890 | 3844 | 3758 | 4028 | 890 | 1031 | 1890 | 9718 | 12640 |
| 8 | 基准内核 | 65 | 51970 | 5862 | 7298 | 7714 | 41620 | 8706 | 8844 | 8788 | 3643 | 214026 | 17310 | 13202 | 1017375 | 57766 | 4771 | 56618 | 3659 | 5124000 | 104250 | 4282504 | 232875 | 13000 | 34840 | 20000 | 990752 | 4907 | 4687 | 4660 | 6080 | 29872 | 2312 | 2734 | 4765 | 47609 | 25156 |
| 9 | 基准内核 | 64 | 51456 | 6016 | 7432 | 8108 | 62718 | 9456 | 9469 | 8922 | 3775 | 203534 | 12078 | 11946 | 677375 | 45085 | 2891 | 37462 | 2500 | 3181000 | 85172 | 3031000 | 224875 | 12218 | 42074 | 19562 | 828500 | 4347 | 4718 | 4321 | 5792 | 26782 | 2625 | 2640 | 4734 | 47203 | 21125 |
| 10 | MiniOS | 62 | 4940 | 4236 | 5358 | 5458 | 18306 | 4372 | 4396 | 4392 | 2535 | 110768 | 7918 | 7483 | 223250 | 7748 | 2107 | 33541 | 2094 | 2585000 | 38484 | 1987504 | 73625 | 3585 | 9477 | 50469 | 324500 | 4703 | 1875 | 3720 | 3714 | 4024 | 859 | 1000 | 1859 | 9765 | 12562 |

### 路径监听复测 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 63 | 72534 | 6003 | 7356 | 8044 | 46400 | 8596 | 8691 | 8750 | 4176 | 569132 | 11945 | 11876 | 861437 | 62861 | 3249 | 20852 | 3934 | 4262504 | 205468 | 4064496 | 224688 | 12765 | 42498 | 19750 | 1145252 | 6385 | 4703 | 4614 | 5888 | 26054 | 1984 | 2593 | 4718 | 44375 | 22625 |
| 2 | MiniOS | 60 | 4995 | 4301 | 5374 | 5480 | 54548 | 4416 | 4388 | 4374 | 2356 | 213863 | 7865 | 7482 | 353875 | 10671 | 2237 | 33805 | 3071 | 4235000 | 60687 | 2700000 | 73000 | 3586 | 9434 | 75812 | 549000 | 5495 | 1797 | 3765 | 3762 | 4255 | 984 | 1015 | 1906 | 9750 | 12906 |
| 3 | MiniOS | 64 | 4967 | 4346 | 5470 | 5518 | 18614 | 4390 | 4406 | 4422 | 2197 | 211397 | 8064 | 7520 | 343625 | 12491 | 2253 | 34125 | 2822 | 4202496 | 63265 | 2692496 | 74500 | 3664 | 9436 | 75562 | 547000 | 5932 | 1937 | 3849 | 3786 | 4115 | 875 | 1000 | 1890 | 9828 | 12672 |
| 4 | 基准内核 | 64 | 59526 | 5976 | 7241 | 7874 | 36708 | 8802 | 9012 | 9176 | 4136 | 506232 | 12068 | 11810 | 980375 | 64839 | 3264 | 41425 | 4024 | 5228496 | 226078 | 5542000 | 231062 | 13351 | 43614 | 19625 | 1362500 | 7052 | 4750 | 4755 | 6255 | 26568 | 2015 | 2656 | 4843 | 48796 | 21687 |
| 5 | 基准内核 | 63 | 70376 | 6092 | 7006 | 7470 | 42734 | 8683 | 8800 | 8806 | 4381 | 530703 | 12023 | 12040 | 907063 | 74519 | 3791 | 37046 | 4147 | 5301000 | 206297 | 4875504 | 215563 | 13890 | 36662 | 19718 | 1211500 | 6690 | 4687 | 4351 | 5977 | 25576 | 2015 | 2625 | 4640 | 45218 | 21797 |
| 6 | MiniOS | 64 | 5095 | 4240 | 5364 | 5532 | 18489 | 4382 | 4394 | 4341 | 2497 | 214158 | 8062 | 7534 | 359875 | 13513 | 2330 | 29005 | 3333 | 4020000 | 53921 | 2661504 | 73687 | 3648 | 9664 | 84844 | 497752 | 6021 | 2125 | 3790 | 3899 | 3998 | 859 | 1015 | 1906 | 10031 | 12750 |
| 7 | MiniOS | 63 | 4968 | 4243 | 5368 | 5345 | 19230 | 4366 | 4346 | 4442 | 2707 | 216545 | 7882 | 7442 | 363000 | 13895 | 2368 | 29342 | 3353 | 4298496 | 56578 | 2594496 | 72187 | 3593 | 9348 | 82687 | 526500 | 6025 | 1828 | 3722 | 3704 | 4002 | 859 | 968 | 1843 | 9656 | 12593 |
| 8 | 基准内核 | 62 | 71706 | 5948 | 7352 | 8038 | 45030 | 8904 | 8713 | 8562 | 4393 | 565595 | 11792 | 11641 | 848312 | 65933 | 3218 | 41056 | 3756 | 4241000 | 211593 | 5229000 | 223375 | 12648 | 15354 | 19812 | 1114500 | 6476 | 4828 | 4354 | 5768 | 26414 | 2031 | 2578 | 4828 | 42687 | 21234 |
| 9 | 基准内核 | 60 | 62215 | 5718 | 7009 | 7562 | 45562 | 8410 | 8465 | 8550 | 3983 | 526812 | 11814 | 11736 | 810250 | 69039 | 3257 | 35432 | 4267 | 4880504 | 200281 | 3670504 | 210875 | 11890 | 40402 | 18843 | 954248 | 6055 | 4672 | 4226 | 5593 | 26317 | 2000 | 2593 | 4703 | 44984 | 21468 |
| 10 | MiniOS | 65 | 5025 | 4340 | 5516 | 5542 | 54110 | 4451 | 4498 | 4427 | 2357 | 193335 | 8280 | 7716 | 321313 | 11318 | 2203 | 33543 | 2907 | 4140496 | 62593 | 2790000 | 75875 | 3742 | 9688 | 71594 | 515752 | 5406 | 1984 | 3890 | 3905 | 4216 | 890 | 1047 | 1937 | 10187 | 13328 |

## 路径监听与传递的首轮原始数据

单核 8 MiB 验证，按上表各负载顺序排列。

56, 5338, 8673, 10117, 9263, 25874, 13490, 9881, 18020, 6626, 137950, 11415, 20477, 401125, 11714, 5025, 22178, 7706, 3116000, 26953, 2991496, 198312, 9296, 39202, 106187, 507000, 12595, 4156, 8796, 10512, 48284, 2562, 2297, 192390, 59953, 31218

### 首轮 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 209 | 465475 | 17137 | 24142 | 20942 | 130188 | 27748 | 39216 | 23937 | 27769 | 252096 | 28114 | 19518 | 983875 | 130473 | 12559 | 45892 | 8856 | 15376000 | 129859 | 13529000 | 637750 | 24086 | 37726 | 56531 | 3467248 | 8433 | 15187 | 8514 | 17028 | 121192 | 6078 | 6734 | 13812 | 190046 | 41328 |
| 2 | MiniOS | 153 | 9271 | 6063 | 11304 | 6808 | 23058 | 8772 | 4190 | 7144 | 3580 | 76006 | 13778 | 9100 | 400875 | 13173 | 4223 | 20302 | 5144 | 3461000 | 83453 | 2382496 | 187875 | 11304 | 21433 | 40625 | 458252 | 8335 | 4703 | 8411 | 5088 | 6342 | 875 | 1000 | 1890 | 9750 | 11953 |
| 3 | MiniOS | 58 | 5808 | 4784 | 13183 | 9521 | 25544 | 5566 | 5857 | 7006 | 3286 | 64558 | 11480 | 10909 | 312313 | 8633 | 3078 | 14576 | 3876 | 2433496 | 73703 | 2933000 | 190188 | 8171 | 13985 | 89031 | 551748 | 6708 | 4265 | 3806 | 5170 | 4080 | 1312 | 1015 | 4296 | 21859 | 12468 |
| 4 | 基准内核 | 158 | 126633 | 18348 | 16898 | 22797 | 77864 | 35428 | 30693 | 26958 | 38249 | 1712080 | 86694 | 40350 | 12594812 | 713368 | 28733 | 38978 | 17255 | 10840496 | 171453 | 20454000 | 1071500 | 67703 | 89576 | 61281 | 8366500 | 14989 | 13906 | 11113 | 16549 | 97136 | 4562 | 3078 | 4984 | 97172 | 61296 |
| 5 | 基准内核 | 168 | 107741 | 13036 | 14070 | 15690 | 51600 | 17090 | 24859 | 21368 | 10719 | 234236 | 27994 | 33524 | 1983125 | 113158 | 10436 | 32590 | 7091 | 10848504 | 143359 | 11875000 | 729438 | 30093 | 32312 | 20406 | 2657500 | 6836 | 5187 | 6264 | 13472 | 73387 | 1937 | 3000 | 11640 | 114859 | 61234 |
| 6 | MiniOS | 60 | 10382 | 9284 | 10701 | 11179 | 17094 | 7908 | 4372 | 5996 | 4362 | 78670 | 13120 | 10528 | 421312 | 13078 | 3418 | 18317 | 3266 | 3353000 | 75171 | 4558000 | 181000 | 3492 | 22459 | 40437 | 557252 | 7844 | 1953 | 4250 | 7775 | 9914 | 2109 | 3046 | 4484 | 12937 | 12172 |
| 7 | MiniOS | 156 | 4832 | 4032 | 4968 | 5112 | 27594 | 9012 | 9349 | 10358 | 4546 | 81248 | 11136 | 13502 | 366750 | 11382 | 3267 | 18084 | 4623 | 3562504 | 38750 | 1357000 | 138312 | 3632 | 20050 | 51625 | 697500 | 8422 | 1875 | 3585 | 3524 | 13340 | 2015 | 2437 | 4625 | 25281 | 37218 |
| 8 | 基准内核 | 193 | 126300 | 13272 | 12092 | 16226 | 78316 | 22920 | 19637 | 25392 | 12743 | 204628 | 37784 | 35886 | 2627500 | 279607 | 29455 | 59448 | 12795 | 16058000 | 288875 | 28858000 | 762563 | 41125 | 41300 | 53687 | 6656000 | 11727 | 16843 | 10562 | 15561 | 96668 | 1922 | 6734 | 11218 | 124921 | 34906 |
| 9 | 基准内核 | 344 | 86179 | 10342 | 15078 | 15335 | 43468 | 16101 | 17161 | 12498 | 7961 | 151210 | 19089 | 21899 | 1589375 | 93506 | 9090 | 24811 | 8554 | 7299504 | 122578 | 10869000 | 321000 | 15945 | 21024 | 21718 | 620500 | 5533 | 4734 | 6659 | 10712 | 59020 | 2312 | 2640 | 6609 | 71625 | 44156 |
| 10 | MiniOS | 57 | 5702 | 8736 | 8421 | 7684 | 12249 | 6358 | 6893 | 5479 | 2983 | 62854 | 12472 | 8585 | 134312 | 15617 | 7354 | 24632 | 5415 | 2469000 | 104734 | 2690504 | 400813 | 5132 | 48013 | 105125 | 595752 | 18043 | 1906 | 5260 | 9749 | 9150 | 875 | 984 | 1906 | 34671 | 12406 |

### 首轮 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 196 | 534420 | 18134 | 18369 | 23230 | 246098 | 31724 | 75260 | 33808 | 7484 | 1544994 | 40719 | 79720 | 3418813 | 118587 | 5128 | 51342 | 4669 | 8968504 | 126500 | 6440000 | 345438 | 23656 | 65410 | 32844 | 2585500 | 7513 | 4625 | 6336 | 9616 | 52452 | 5140 | 2593 | 12468 | 120953 | 63718 |
| 2 | MiniOS | 185 | 8164 | 9634 | 9614 | 9065 | 42202 | 4822 | 4494 | 6476 | 4167 | 125204 | 7981 | 7534 | 334875 | 9066 | 2962 | 42410 | 2859 | 6205000 | 50781 | 3028496 | 72437 | 3593 | 9606 | 63437 | 478748 | 5360 | 1843 | 3890 | 3725 | 4020 | 859 | 984 | 1828 | 9718 | 12422 |
| 3 | MiniOS | 64 | 4950 | 4342 | 7572 | 5456 | 33893 | 4420 | 4346 | 4443 | 3074 | 127228 | 8169 | 7508 | 312563 | 15204 | 3489 | 9552 | 3838 | 4493496 | 43093 | 2524504 | 73813 | 3578 | 9593 | 59312 | 462248 | 6322 | 1906 | 3826 | 3660 | 4014 | 875 | 1000 | 1890 | 9593 | 12406 |
| 4 | 基准内核 | 66 | 79862 | 6170 | 7379 | 7972 | 110628 | 8967 | 9230 | 9454 | 5486 | 163130 | 12095 | 12854 | 977812 | 129702 | 4902 | 88088 | 4985 | 6979504 | 231562 | 9616496 | 308625 | 12406 | 65144 | 49437 | 2565000 | 7409 | 12953 | 7610 | 8784 | 54688 | 2031 | 2609 | 4672 | 74781 | 29234 |
| 5 | 基准内核 | 62 | 49886 | 9395 | 9026 | 8308 | 54622 | 8283 | 8502 | 8592 | 4755 | 141238 | 11832 | 11858 | 979937 | 63127 | 4353 | 50676 | 4279 | 4538496 | 83156 | 5222000 | 222375 | 12914 | 48430 | 18500 | 1138000 | 4708 | 5500 | 4695 | 6107 | 37798 | 1968 | 2625 | 4703 | 43422 | 20781 |
| 6 | MiniOS | 65 | 4982 | 5504 | 5954 | 5664 | 18060 | 4498 | 4561 | 4464 | 3426 | 105402 | 8089 | 7676 | 270062 | 7775 | 2559 | 32696 | 2767 | 2896000 | 42968 | 2190496 | 77625 | 3703 | 9563 | 46125 | 316500 | 5723 | 1937 | 3800 | 3893 | 4242 | 906 | 1078 | 1984 | 9812 | 12625 |
| 7 | MiniOS | 64 | 4990 | 4354 | 5314 | 5525 | 19938 | 4436 | 4446 | 4460 | 2877 | 98764 | 7923 | 7481 | 213437 | 7485 | 2220 | 28391 | 2247 | 2462496 | 35500 | 1911000 | 74000 | 3632 | 9270 | 46062 | 303252 | 4976 | 1906 | 3816 | 3772 | 4064 | 859 | 1046 | 1890 | 9687 | 12828 |
| 8 | 基准内核 | 63 | 51383 | 5834 | 7190 | 7835 | 58132 | 8628 | 8644 | 8526 | 3382 | 176798 | 11464 | 11604 | 694313 | 45404 | 3027 | 34460 | 2937 | 3229000 | 77750 | 3272496 | 223625 | 11656 | 35593 | 19218 | 841248 | 4309 | 4656 | 4204 | 5696 | 25559 | 2015 | 2578 | 4656 | 44312 | 21203 |
| 9 | 基准内核 | 63 | 43491 | 5820 | 6995 | 7442 | 39178 | 8412 | 8714 | 8904 | 4801 | 146272 | 11498 | 11428 | 663625 | 46568 | 3044 | 35664 | 3020 | 3239496 | 75953 | 3369000 | 213875 | 11984 | 34892 | 18687 | 742248 | 4158 | 4672 | 4188 | 5866 | 24622 | 1968 | 2625 | 4672 | 42640 | 26968 |
| 10 | MiniOS | 66 | 5049 | 4295 | 5489 | 5682 | 17542 | 4465 | 4542 | 4544 | 3028 | 99626 | 8126 | 7804 | 214250 | 7704 | 2171 | 29034 | 2192 | 2570000 | 34047 | 2092496 | 75375 | 3726 | 9775 | 46906 | 308752 | 4963 | 1906 | 3867 | 3816 | 4186 | 906 | 1046 | 1968 | 9968 | 13015 |

### 首轮 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 | 路径连接 | 传递描述符 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 64 | 63420 | 6240 | 7056 | 7533 | 42212 | 9192 | 8846 | 8620 | 4145 | 373740 | 11890 | 11856 | 889813 | 69570 | 3758 | 31552 | 5024 | 4773504 | 152203 | 4342000 | 219937 | 12750 | 21732 | 18781 | 1122500 | 6365 | 4671 | 4906 | 5800 | 25458 | 2000 | 2625 | 4734 | 41015 | 20875 |
| 2 | MiniOS | 64 | 5117 | 4380 | 5594 | 7070 | 19744 | 4600 | 4936 | 4504 | 2401 | 223756 | 8273 | 7684 | 287188 | 10376 | 2436 | 30203 | 3005 | 4133496 | 52015 | 2800504 | 78813 | 3734 | 11390 | 131594 | 576500 | 6189 | 1875 | 4132 | 4240 | 4500 | 906 | 1031 | 1937 | 10437 | 13812 |
| 3 | MiniOS | 63 | 5047 | 4238 | 5598 | 5526 | 18079 | 4554 | 4752 | 4833 | 2535 | 173892 | 8154 | 7861 | 444437 | 10591 | 2176 | 35491 | 2991 | 5014000 | 66718 | 3288000 | 76375 | 3632 | 11017 | 75094 | 468000 | 5785 | 1922 | 3813 | 4354 | 4752 | 859 | 1031 | 2109 | 9797 | 12812 |
| 4 | 基准内核 | 63 | 74334 | 5912 | 7053 | 7712 | 46418 | 8421 | 8796 | 8690 | 3517 | 465958 | 11906 | 11872 | 1417625 | 77241 | 3396 | 38494 | 4561 | 5830504 | 176015 | 11262000 | 473750 | 22484 | 60004 | 20281 | 1448000 | 6381 | 4750 | 4908 | 6286 | 28895 | 2015 | 2671 | 4750 | 55578 | 24890 |
| 5 | 基准内核 | 109 | 169600 | 6613 | 9100 | 9406 | 45284 | 9962 | 22297 | 9190 | 3657 | 457992 | 12128 | 12078 | 839812 | 62898 | 4499 | 17450 | 5548 | 4711000 | 154906 | 4997000 | 250500 | 13023 | 41598 | 20156 | 1321248 | 6120 | 4781 | 4329 | 6102 | 26012 | 2078 | 2687 | 5156 | 46250 | 23281 |
| 6 | MiniOS | 63 | 5018 | 4331 | 5402 | 5395 | 17429 | 4368 | 4368 | 4371 | 2489 | 208877 | 7954 | 7496 | 346437 | 13727 | 2408 | 31078 | 3129 | 4402496 | 60031 | 2579504 | 72688 | 3648 | 9146 | 72812 | 542000 | 5394 | 1906 | 3802 | 3700 | 3992 | 875 | 984 | 1828 | 9640 | 12406 |
| 7 | MiniOS | 62 | 4972 | 4248 | 5427 | 5438 | 18008 | 4407 | 4381 | 4383 | 2508 | 176075 | 7968 | 7627 | 374437 | 11811 | 2388 | 33318 | 3009 | 4484496 | 63797 | 2586504 | 72813 | 3711 | 9408 | 75031 | 515500 | 5793 | 1875 | 3746 | 3752 | 3978 | 875 | 1000 | 1859 | 9796 | 12656 |
| 8 | 基准内核 | 63 | 67984 | 5724 | 6982 | 7491 | 47625 | 8642 | 8716 | 8656 | 3931 | 420798 | 12206 | 12050 | 1260563 | 72813 | 3584 | 35048 | 4481 | 4697000 | 156562 | 4542504 | 224375 | 12085 | 23058 | 18562 | 991000 | 6267 | 4843 | 4366 | 5794 | 24944 | 2015 | 2687 | 4656 | 44375 | 20531 |
| 9 | 基准内核 | 64 | 301266 | 5852 | 7081 | 7544 | 40948 | 8401 | 8474 | 8469 | 3981 | 396048 | 11777 | 11850 | 1737938 | 68463 | 2926 | 38028 | 4817 | 5726000 | 193203 | 3758000 | 224312 | 13406 | 30418 | 19844 | 983000 | 6335 | 5406 | 4805 | 5988 | 19689 | 2015 | 2593 | 4687 | 41468 | 21343 |
| 10 | MiniOS | 63 | 4905 | 4260 | 5398 | 5368 | 18315 | 4414 | 4448 | 4462 | 2508 | 207850 | 8091 | 7582 | 409250 | 11810 | 2326 | 30208 | 3280 | 4586000 | 59781 | 2715000 | 73750 | 3664 | 9509 | 71062 | 531500 | 6324 | 1859 | 3882 | 3686 | 4063 | 890 | 984 | 1843 | 10000 | 12578 |

## 共享页同步专项

这是上次优化共享页时的历史数据，对照使用内存卷。优化前后两次运行的基准镜像与共享程序 SHA256 分别相同，当时的共享 ELF SHA256 为 `97a5610732e26aa643b520300b46cef96924eb660b8572a15b7c62d1e863563d`，基准镜像与本轮相同。两轮均包含三种 CPU 配置，每种配置下两个系统分别启动五次，单位为 ns/op。每项每次启动测五批，每批 64 次。

- 原负载保持不变。修改 4 KiB 共享页内偏移 107 的一个字节，执行 MS_SYNC，再用 pread 读回核对。新增测试将写入同步与定位读取分开，另在同一文件已驻留 16 页时重复原操作，解除映射后验证所有页。
- 旧实现每次同步遍历所有 inode。修改偏移 107 后复制余下 3989 字节，未按机器字对齐时逐字节复制。随后定位读为获得连续文件内容，再比较该 inode 的所有驻留页。
- 现在单页数据直接来自缓存帧。无盘且无文件监听时，完整检查映射并完成内存屏障即可。普通定位读可直接复制到驻留私有页。只有调用不阻塞、无任务切换或信号处理需求时，才从现有异常帧返回。网络和定时器仍接受检查。

| 负载 | vCPU | 旧 MiniOS | 新 MiniOS | 旧对照 | 新对照 | 旧版耗时 / 新版耗时 | 新对照耗时 / 新版耗时 |
|---|---:|---:|---:|---:|---:|---:|---:|
| 共享页修改、同步和读取 | 1 | 8625 | 1859 | 4672 | 4812 | 4.64× | 2.59× |
| 共享页修改、同步和读取 | 4 | 8937 | 1953 | 4625 | 4796 | 4.58× | 2.46× |
| 共享页修改、同步和读取 | 8 | 23781 | 1968 | 16828 | 5031 | 12.08× | 2.56× |
| 共享页写入和同步 | 1 | 5796 | 921 | 1984 | 2203 | 6.29× | 2.39× |
| 共享页写入和同步 | 4 | 5859 | 906 | 1984 | 2062 | 6.47× | 2.28× |
| 共享页写入和同步 | 8 | 6093 | 937 | 2000 | 2031 | 6.50× | 2.17× |
| 共享页单字节定位读取 | 1 | 2875 | 984 | 2593 | 2687 | 2.92× | 2.73× |
| 共享页单字节定位读取 | 4 | 3031 | 1031 | 2593 | 2656 | 2.94× | 2.58× |
| 共享页单字节定位读取 | 8 | 3734 | 1078 | 3125 | 2703 | 3.46× | 2.51× |
| 16 页驻留时同步一页和读回 | 1 | 42312 | 1875 | 4671 | 4812 | 22.57× | 2.57× |
| 16 页驻留时同步一页和读回 | 4 | 42734 | 1953 | 4703 | 4734 | 21.88× | 2.42× |
| 16 页驻留时同步一页和读回 | 8 | 106687 | 2000 | 12531 | 4890 | 53.34× | 2.44× |

优化前八核样本波动明显，对照系统的耗时也升高。此配置跨轮变化可能包含宿主负载影响，判断相对性能应优先看同轮配对数据。原共享页项目此前另一次五轮测量，单核、四核和八核分别为 8500、8828、8843 ns/op。

### 低内存与数据盘

原生单核和四核 8 MiB 的组合操作分别耗时 1812、1843 ns/op，16 页驻留时分别为 1875、2062 ns/op。磁盘持久化另用 [fs-capacity.c](fs-capacity.c) 测试，交替执行映射写入后同步及描述符写入后刷盘，重启后核对全部八页偏移 33 和 4095 的值。两个配置各记录到 8 次同步、65 次设备请求，均无同步或设备错误。磁盘测试不参与内存卷倍率计算。

### 优化前共享页原始数据

每行按各系统的五次启动顺序排列，优化后的完整原始数据见后文。

| vCPU | 系统 | 组合操作 | 写入同步 | 定位读取 | 16 页驻留 |
|---:|---|---|---|---|---|
| 1 | 基准内核 | 4734、4734、4672、4593、4672 | 1984、1984、2047、1937、1968 | 2578、2609、2593、2562、2609 | 4718、4640、4671、4578、4687 |
| 1 | MiniOS | 8625、8328、8453、8734、8984 | 5796、5656、5750、5921、5875 | 2843、3125、2890、2875、2875 | 42312、44531、42172、43093、42312 |
| 4 | 基准内核 | 4609、4640、4562、4968、4625 | 1968、1968、2140、2109、1984 | 2578、2531、2734、2593、2609 | 4671、4656、5047、4718、4703 |
| 4 | MiniOS | 8687、8937、8906、9656、9000 | 5765、5906、5843、5890、5859 | 2984、3046、3093、3031、3031 | 42734、43265、44484、42078、42562 |
| 8 | 基准内核 | 14234、17093、16828、12750、20921 | 4359、5234、1984、1968、2000 | 7421、5562、2625、2562、3125 | 11375、15172、4718、12531、13390 |
| 8 | MiniOS | 25047、8937、23781、24046、23625 | 6093、6031、19656、16515、5937 | 4843、3062、3734、8500、2953 | 107375、90750、125937、106687、43875 |

### 共享页优化后 1 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 58 | 30037 | 5862 | 7088 | 7453 | 19189 | 8304 | 8382 | 8472 | 4345 | 68964 | 11402 | 11389 | 510625 | 33494 | 4371 | 26034 | 4351 | 4361000 | 45234 | 4893504 | 245062 | 12414 | 14269 | 19656 | 581252 | 3711 | 4687 | 4396 | 5965 | 28184 | 2375 | 3062 | 5531 |
| 2 | MiniOS | 54 | 5801 | 7631 | 6115 | 5790 | 9348 | 4374 | 4520 | 4461 | 1738 | 48069 | 7890 | 7488 | 131875 | 5498 | 1943 | 10554 | 2524 | 1156504 | 26062 | 924504 | 70062 | 3500 | 8406 | 39312 | 185000 | 3173 | 1843 | 3427 | 3666 | 3681 | 875 | 953 | 1843 |
| 3 | MiniOS | 52 | 4684 | 4174 | 5170 | 5348 | 8510 | 4211 | 4186 | 4216 | 1689 | 45920 | 7340 | 7028 | 127125 | 4653 | 1685 | 10588 | 2592 | 1158000 | 26578 | 969000 | 70688 | 3515 | 8486 | 39187 | 189248 | 3200 | 1859 | 3382 | 3618 | 3682 | 921 | 984 | 1875 |
| 4 | 基准内核 | 140 | 31568 | 5726 | 7140 | 7475 | 19668 | 8402 | 8628 | 8550 | 4512 | 68954 | 11716 | 11472 | 519500 | 35627 | 6350 | 19514 | 3806 | 4015496 | 47125 | 4969000 | 272187 | 13273 | 15438 | 20906 | 721500 | 3878 | 5515 | 4908 | 5824 | 26280 | 2203 | 2562 | 4734 |
| 5 | 基准内核 | 52 | 32226 | 5754 | 7190 | 7673 | 19792 | 8510 | 8632 | 8646 | 4534 | 69672 | 11494 | 11496 | 555563 | 41733 | 4724 | 14507 | 3955 | 3803000 | 43046 | 3892000 | 236875 | 11882 | 13934 | 18468 | 599252 | 3644 | 4812 | 4202 | 5882 | 26552 | 2000 | 2687 | 4812 |
| 6 | MiniOS | 54 | 4768 | 4286 | 5342 | 5474 | 11228 | 4422 | 4271 | 4318 | 1985 | 45604 | 7524 | 7270 | 126188 | 4764 | 1720 | 11142 | 2575 | 1158504 | 26687 | 938000 | 73500 | 3609 | 8546 | 39750 | 183500 | 3218 | 1937 | 3588 | 3730 | 3802 | 1047 | 1078 | 1890 |
| 7 | MiniOS | 53 | 4726 | 4302 | 5256 | 5297 | 8501 | 4290 | 4315 | 4300 | 1686 | 45044 | 7265 | 7027 | 127125 | 4720 | 1691 | 10688 | 3722 | 1156504 | 26062 | 952496 | 71688 | 3500 | 9384 | 80031 | 356500 | 3626 | 1921 | 3620 | 3682 | 3847 | 1937 | 984 | 1890 |
| 8 | 基准内核 | 55 | 39986 | 6622 | 7409 | 8582 | 21024 | 8801 | 10051 | 10098 | 4673 | 74763 | 11686 | 11718 | 515250 | 36538 | 4490 | 13841 | 3426 | 3174000 | 41843 | 3930504 | 225875 | 11890 | 13880 | 18094 | 627752 | 3602 | 4703 | 4212 | 5638 | 27674 | 2015 | 2625 | 4718 |
| 9 | 基准内核 | 52 | 32504 | 5786 | 7137 | 7558 | 19774 | 8578 | 8680 | 8634 | 4517 | 67118 | 11365 | 11408 | 524875 | 35338 | 4471 | 13892 | 3377 | 2785000 | 37468 | 3647496 | 226250 | 11804 | 13752 | 19781 | 592248 | 3670 | 4906 | 5714 | 7100 | 26898 | 2343 | 5797 | 4984 |
| 10 | MiniOS | 55 | 4948 | 4396 | 5526 | 5530 | 9852 | 5044 | 5032 | 5042 | 1787 | 46177 | 7606 | 7256 | 129750 | 4666 | 1687 | 11132 | 2513 | 1168000 | 26406 | 939504 | 73500 | 3570 | 8574 | 40031 | 180000 | 3243 | 1859 | 3582 | 3765 | 3761 | 906 | 984 | 1875 |

### 共享页优化后 4 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 62 | 50333 | 6046 | 7538 | 7877 | 71815 | 9138 | 9013 | 11458 | 2952 | 220999 | 12086 | 11980 | 735625 | 43356 | 2390 | 41060 | 2272 | 3314000 | 79359 | 3287000 | 219938 | 11632 | 40796 | 19719 | 869252 | 3762 | 4796 | 4332 | 5955 | 26786 | 2078 | 2750 | 4734 |
| 2 | MiniOS | 63 | 4994 | 4395 | 5640 | 5670 | 50224 | 4520 | 4553 | 4560 | 1822 | 108627 | 10658 | 8382 | 222813 | 7364 | 2230 | 34228 | 1973 | 2423504 | 39812 | 1848504 | 81312 | 3890 | 9768 | 49437 | 320748 | 4601 | 1953 | 3690 | 4150 | 4076 | 922 | 1062 | 1953 |
| 3 | MiniOS | 62 | 5034 | 4445 | 5884 | 6892 | 23529 | 5110 | 4891 | 4970 | 2713 | 113350 | 8630 | 7900 | 233375 | 7956 | 1942 | 33425 | 1995 | 2373504 | 35062 | 1918496 | 80563 | 3718 | 9430 | 50250 | 313248 | 3541 | 1937 | 3782 | 4112 | 4064 | 906 | 1031 | 1937 |
| 4 | 基准内核 | 58 | 45468 | 5804 | 6964 | 7417 | 46376 | 8544 | 8748 | 8760 | 2869 | 175370 | 11264 | 11141 | 619375 | 41559 | 2822 | 38439 | 2438 | 3186504 | 76890 | 3030504 | 213063 | 12000 | 14134 | 17937 | 750252 | 3031 | 4578 | 4134 | 5640 | 27169 | 1937 | 2578 | 4625 |
| 5 | 基准内核 | 60 | 50948 | 5733 | 6974 | 7590 | 44152 | 8366 | 8594 | 8514 | 2796 | 166506 | 11288 | 11351 | 645500 | 41886 | 2668 | 39890 | 2273 | 4361000 | 89921 | 5971504 | 284250 | 15835 | 18507 | 19312 | 1078500 | 3997 | 4890 | 4268 | 5876 | 27828 | 2047 | 2656 | 4734 |
| 6 | MiniOS | 61 | 5048 | 4472 | 5800 | 5805 | 18828 | 4683 | 4608 | 4714 | 2253 | 104122 | 8591 | 8060 | 219500 | 7343 | 2218 | 30875 | 2759 | 2449000 | 34937 | 1997000 | 77188 | 3820 | 9708 | 62250 | 331000 | 5014 | 2015 | 3792 | 4265 | 4214 | 922 | 1047 | 1984 |
| 7 | MiniOS | 60 | 4990 | 4506 | 5779 | 5802 | 18240 | 4600 | 4572 | 4554 | 2525 | 105075 | 8349 | 7944 | 218062 | 6137 | 1727 | 33286 | 2014 | 2453496 | 36609 | 1840496 | 77312 | 3757 | 9530 | 48375 | 307500 | 3487 | 2000 | 3790 | 4140 | 4042 | 906 | 1031 | 1984 |
| 8 | 基准内核 | 59 | 46536 | 6361 | 8086 | 8776 | 45052 | 8706 | 8749 | 14548 | 4321 | 198380 | 11780 | 12096 | 630938 | 37407 | 2390 | 39709 | 2350 | 3118000 | 80562 | 3263000 | 208313 | 11828 | 40994 | 17344 | 756252 | 3265 | 4797 | 4188 | 5699 | 26702 | 2062 | 2531 | 4547 |
| 9 | 基准内核 | 60 | 46909 | 5883 | 7295 | 7566 | 44744 | 8508 | 8682 | 8607 | 2218 | 170426 | 11738 | 11708 | 716375 | 39568 | 2666 | 38523 | 2411 | 3272000 | 77703 | 3208504 | 218625 | 12570 | 38576 | 19812 | 788248 | 3433 | 4796 | 4378 | 5820 | 26088 | 2062 | 2687 | 4765 |
| 10 | MiniOS | 60 | 4994 | 4493 | 5834 | 5890 | 20324 | 5384 | 5417 | 4960 | 2250 | 103493 | 8388 | 8040 | 212875 | 6034 | 1764 | 33930 | 2025 | 2430000 | 35734 | 1850496 | 76875 | 3750 | 9524 | 49219 | 322748 | 3264 | 1890 | 3743 | 4099 | 4056 | 906 | 1031 | 1922 |

### 共享页优化后 8 个 vCPU 的各次启动结果

| 顺序 | 系统 | musl | 单页 | 管道 | 查询 | 事件 | 往返 | 流 | 数据报 | 有序报文 | 让出 | 保护区 | 单请求 | 256 等待 | 静态区 fork | 四进程映射 | 不等量让出 | 信号量 | 定位读 | 20 线程 | 文件缺页 | 七子进程 | UDP 16 包 | 冷页 | 换出后同步 | 换出读回 | 子进程换出 | 线程掩码 | 共享页同步 | 跨进程限制 | 消息往返 | 启动时钟 | 写入同步 | 单字节读取 | 16 页驻留 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 基准内核 | 60 | 66346 | 5824 | 7211 | 7725 | 45040 | 8910 | 15036 | 12417 | 3842 | 489190 | 12385 | 12324 | 823125 | 61815 | 3238 | 39068 | 4081 | 5436000 | 299343 | 9147496 | 274188 | 14679 | 35654 | 19843 | 1053500 | 5989 | 5031 | 4694 | 5856 | 25646 | 2125 | 2593 | 4765 |
| 2 | MiniOS | 59 | 5042 | 4457 | 5780 | 5697 | 18186 | 4452 | 4498 | 4537 | 2302 | 200475 | 8206 | 7708 | 348562 | 10624 | 1836 | 33435 | 3005 | 4246000 | 49578 | 2328496 | 75688 | 3687 | 9206 | 72187 | 475748 | 5182 | 1968 | 3603 | 4028 | 3980 | 922 | 1078 | 2000 |
| 3 | MiniOS | 59 | 4885 | 4546 | 5850 | 5846 | 18254 | 4529 | 4516 | 4511 | 2182 | 194826 | 8092 | 7626 | 340437 | 9328 | 2151 | 28826 | 2988 | 3909504 | 63062 | 2469000 | 77000 | 3820 | 9497 | 67312 | 499000 | 5021 | 1937 | 5316 | 6261 | 6460 | 937 | 1015 | 1937 |
| 4 | 基准内核 | 59 | 64824 | 6016 | 7088 | 7668 | 36955 | 8512 | 8684 | 8752 | 3928 | 514831 | 11210 | 11160 | 768750 | 62560 | 3016 | 55224 | 5462 | 5342504 | 207406 | 4137000 | 226375 | 12476 | 34381 | 18937 | 1137000 | 5110 | 4703 | 4440 | 5850 | 25883 | 2078 | 2562 | 4687 |
| 5 | 基准内核 | 61 | 67974 | 5809 | 7231 | 7614 | 46717 | 8847 | 9523 | 9236 | 3742 | 489072 | 11608 | 11578 | 816250 | 54334 | 2969 | 42958 | 5412 | 5883504 | 188328 | 4437496 | 243000 | 14304 | 35387 | 22031 | 1171252 | 5800 | 5000 | 4232 | 5917 | 26139 | 2031 | 2703 | 4890 |
| 6 | MiniOS | 62 | 4930 | 4449 | 5640 | 5774 | 18522 | 4554 | 4549 | 4622 | 2190 | 192829 | 21890 | 21734 | 1016250 | 25082 | 1803 | 39686 | 3247 | 10053496 | 104640 | 12677000 | 165313 | 10586 | 79593 | 259656 | 1633500 | 5203 | 4422 | 14735 | 10236 | 13100 | 2890 | 3546 | 5390 |
| 7 | MiniOS | 158 | 4962 | 4358 | 5625 | 14260 | 107708 | 12629 | 9043 | 10585 | 2954 | 511322 | 32900 | 34003 | 1185625 | 17351 | 1465 | 34990 | 2784 | 4796000 | 62828 | 2751000 | 76063 | 3820 | 9500 | 68281 | 444000 | 4627 | 1890 | 3649 | 4019 | 4006 | 922 | 1015 | 1953 |
| 8 | 基准内核 | 60 | 67780 | 6061 | 7130 | 7788 | 44278 | 11922 | 12938 | 9762 | 5102 | 835300 | 31864 | 29500 | 4089875 | 131007 | 5357 | 69690 | 5249 | 17871504 | 208718 | 9744000 | 539938 | 16921 | 66002 | 23719 | 3569252 | 7164 | 13968 | 7926 | 12713 | 78845 | 1968 | 2828 | 12297 |
| 9 | 基准内核 | 62 | 204072 | 11343 | 10750 | 13612 | 147623 | 23636 | 23034 | 27484 | 5148 | 780608 | 12646 | 12120 | 910813 | 121119 | 5674 | 66060 | 5867 | 33649504 | 399890 | 29333496 | 1056000 | 50070 | 113397 | 15687 | 4503000 | 7193 | 9671 | 12110 | 15922 | 194934 | 2015 | 6203 | 25062 |
| 10 | MiniOS | 61 | 5096 | 7568 | 5980 | 5901 | 74125 | 10826 | 13585 | 14293 | 3084 | 419841 | 15062 | 18356 | 1616875 | 15814 | 3216 | 170618 | 3877 | 6597000 | 69359 | 2975000 | 79125 | 3836 | 9998 | 83906 | 550000 | 5640 | 4656 | 3761 | 14764 | 6386 | 2125 | 2781 | 5047 |

## 历史对照 · 原生动态链接和挂起恢复

以下专项使用 MiniOS 的原生 ABI。对照镜像没有相同的解释器和挂起系统调用，因此只记录宿主侧单次总耗时，计时包含串口命令与应答，不能据此判断 10 倍目标。

| 配置 | 四轮动态链接检查（ns） | 四次定时挂起及设备恢复（ns） | 重启核对磁盘（ns） |
|---|---:|---:|---:|
| 单核 8 MiB | 21,724,375 | 133,363,875 | 2,790,333 |
| 双核 16 MiB | 33,899,625 | 未测 | 未测 |
| 四核 8 MiB | 44,855,750 | 111,426,333 | 3,124,625 |

[动态加载](dynamic-loader.c)包括缺失或循环依赖拒绝、四线程 TLS、共享对象引用和卸载、错误解释器拒绝、fork 及 PIE 执行。每次[挂起](suspend.cc)请求等待 10 ms，整组含六个工作线程、熵源、周期定时器和文件同步。原生启动时钟绝对到期及读取在单核和四核 8 MiB 下分别为 3797 和 4099 ns/op。

## 历史对照 · AArch64 原生容器和有名 IPC

[容器测试](container.c)在 8 MiB 下执行有名信号量、队列、两轮并发实例和 40 次异常销毁。单核、四核从发送命令到收到退出结果分别耗时 21,085,375 和 28,428,958 ns。重启复查持久卷分别耗时 3,861,083 和 4,883,833 ns。这是包含串口的单次宿主计时。实例使用 MiniOS 自定义系统调用，有名信号量使用原生库，未做相同 ELF 的 基准内核 对比。原生消息收发单核、四核分别为 4624、3615 ns/op。

## PC 多核前台线程

在仓库根目录运行 `python3 benchmark/minios/smoke.py --timeout 30 x86 x64`。QEMU 11.1.4，pc，8 MiB，x86 使用 qemu32 加 PAE 与 NX，x64 使用 qemu64。下表保留七目标回归和 PC 专项两轮。每个配置在同一次启动内连续运行五次，计入首次执行、串口、加载、创建、校验、回收和返回提示符的时间。每行加速比使用同批次同目标同程序的单核中位数除以本行中位数。与 AArch64 基准内核的静态 musl 程序使用不同指令集和 ABI，无法直接复用该对照。未验证跨系统 10 倍。

[前台负载](foreground.cc)与 ARMv7 共用六个计算线程，短任务 parallel 和长任务 compute 每个线程分别执行八批 8192 次和八批 131072 次递推。独立核对结果、共享计数、CPUID 返回的 APIC ID 覆盖位图。八核轮流执行全部用户线程，测试没有八个同时计算的线程。短任务的调度、跨核中断和串口开销会影响结果。不同架构的代码生成不同，不能用这个表横向比较处理器。

| 批次 | 目标 | 核数 | 负载 | 五次原始值（ns） | 中位数（ns） | 相对单核 |
|---|---|---:|---|---|---:|---:|
| 回归 | x86 | 1 | parallel | [3439292, 1144958, 1106917, 1096333, 1073084] | 1106917 | 1.00× |
| 回归 | x86 | 1 | compute | [8636042, 8582250, 8504417, 8556375, 8569416] | 8569416 | 1.00× |
| 回归 | x86 | 2 | parallel | [4127459, 1228083, 1208541, 1190875, 1197208] | 1208541 | 0.92× |
| 回归 | x86 | 2 | compute | [5413375, 5453542, 5605958, 5461000, 5432833] | 5453542 | 1.57× |
| 回归 | x86 | 4 | parallel | [4087875, 1184208, 1111125, 1081250, 1080625] | 1111125 | 1.00× |
| 回归 | x86 | 4 | compute | [3215583, 3213791, 3234167, 3136125, 3110125] | 3213791 | 2.67× |
| 回归 | x86 | 8 | parallel | [4439458, 1407333, 1393708, 1395167, 1324959] | 1395167 | 0.79× |
| 回归 | x86 | 8 | compute | [3680625, 3867166, 3791875, 3716042, 3769459] | 3769459 | 2.27× |
| 回归 | x64 | 1 | parallel | [2826208, 734250, 664833, 605084, 562208] | 664833 | 1.00× |
| 回归 | x64 | 1 | compute | [1934458, 1911083, 1846208, 1846125, 1874875] | 1874875 | 1.00× |
| 回归 | x64 | 2 | parallel | [3548209, 1038958, 902833, 805167, 848958] | 902833 | 0.74× |
| 回归 | x64 | 2 | compute | [1666584, 1553667, 1590542, 1659917, 1632750] | 1632750 | 1.15× |
| 回归 | x64 | 4 | parallel | [3674875, 1117417, 996208, 961667, 915334] | 996208 | 0.67× |
| 回归 | x64 | 4 | compute | [1238000, 1230375, 1238875, 1205208, 1208625] | 1230375 | 1.52× |
| 回归 | x64 | 8 | parallel | [4376417, 1327250, 1202667, 1185542, 1139875] | 1202667 | 0.55× |
| 回归 | x64 | 8 | compute | [1504209, 1523333, 1533583, 1572167, 1518917] | 1523333 | 1.23× |
| 专项 | x86 | 1 | parallel | [3487667, 1115959, 1059042, 1047042, 1047667] | 1059042 | 1.00× |
| 专项 | x86 | 1 | compute | [8685333, 8518709, 8553791, 8551292, 8515583] | 8551292 | 1.00× |
| 专项 | x86 | 2 | parallel | [4175625, 1262625, 1203667, 1200542, 1197750] | 1203667 | 0.88× |
| 专项 | x86 | 2 | compute | [5543875, 5457875, 5439292, 5299375, 5491583] | 5457875 | 1.57× |
| 专项 | x86 | 4 | parallel | [4000084, 1142875, 1122000, 1111750, 1097041] | 1122000 | 0.94× |
| 专项 | x86 | 4 | compute | [3126458, 3110875, 3175542, 3360542, 3193666] | 3175542 | 2.69× |
| 专项 | x86 | 8 | parallel | [4359458, 1548833, 1352708, 1375541, 1341666] | 1375541 | 0.77× |
| 专项 | x86 | 8 | compute | [3693291, 3714625, 3724709, 3747625, 3713209] | 3714625 | 2.30× |
| 专项 | x64 | 1 | parallel | [2825000, 741791, 622083, 596500, 574208] | 622083 | 1.00× |
| 专项 | x64 | 1 | compute | [1940625, 1842167, 1847625, 1890042, 1892500] | 1890042 | 1.00× |
| 专项 | x64 | 2 | parallel | [3557333, 981458, 941958, 811375, 901292] | 941958 | 0.66× |
| 专项 | x64 | 2 | compute | [1706959, 1643708, 1669708, 1630583, 1592958] | 1643708 | 1.15× |
| 专项 | x64 | 4 | parallel | [3902292, 1311084, 1179500, 1071875, 1079084] | 1179500 | 0.53× |
| 专项 | x64 | 4 | compute | [1554708, 1587833, 1574959, 1635625, 1628125] | 1587833 | 1.19× |
| 专项 | x64 | 8 | parallel | [4304875, 1355167, 1240125, 1157958, 1214334] | 1240125 | 0.50× |
| 专项 | x64 | 8 | compute | [1548209, 1529375, 1501042, 1485959, 1548833] | 1529375 | 1.24× |

### 工作核抢占和恢复

migrate 启动的用户线程先观察到非零核，再等待回到 CPU 0。循环内只读 CPU 编号，无系统调用和主动让出。主线程 join 并核对栈上保存的标记。每个多核配置重复 20 轮，同时校验短长计算、线程回收、工作核访问内核页引发的异常、后续 fork 以及 16 页内核池回收。下表只计每轮运行 migrate 命令至返回提示符的总时间，包含程序启动与串口往返，不能作为中断延迟。

| 批次 | 目标 | 核数 | 二十次原始值（ns） | 中位数（ns） |
|---|---|---:|---|---:|
| 回归 | armv7 | 2 | [1763000, 1694458, 1656417, 1672167, 1679250, 1678417, 1677667, 1666041, 1670875, 1689459, 1676583, 1688750, 1690834, 1692750, 1681125, 1669750, 1686292, 1667958, 1682417, 1703750] | 1.68019e+06 |
| 回归 | armv7 | 4 | [1940291, 1837292, 1829000, 1890250, 1845750, 1841917, 1823666, 1825709, 1828209, 1825583, 1833166, 1833208, 1836500, 1827750, 1837541, 1831500, 1833375, 1833625, 1817542, 1824542] | 1.83319e+06 |
| 回归 | armv7 | 8 | [2279041, 2155292, 2173625, 2161791, 2148292, 2191458, 2247459, 2213125, 2174042, 2217708, 2167041, 2161917, 2132667, 2158750, 2182208, 2136084, 2189541, 2186834, 2203209, 2170542] | 2.17383e+06 |
| 回归 | armv7-thumb | 2 | [1625708, 1638875, 1653417, 1650666, 1643917, 1622709, 1632542, 1662208, 1650125, 1649458, 1638000, 1648541, 1649750, 1653375, 1640375, 1647375, 1630834, 1642459, 1642500, 1649792] | 1.64565e+06 |
| 回归 | armv7-thumb | 4 | [1710250, 1829417, 1811292, 1804375, 1840833, 1827666, 1827791, 1809000, 1803959, 1810167, 1804584, 1814541, 1814375, 1810458, 1806792, 1815667, 1797417, 1784542, 1807209, 1795375] | 1.80958e+06 |
| 回归 | armv7-thumb | 8 | [1923917, 2139167, 2126667, 2109500, 2130083, 2118541, 2120541, 2133334, 2131250, 2102791, 2134250, 2116583, 2124625, 2102750, 2116459, 2114542, 2135375, 2110209, 2124583, 2134708] | 2.12256e+06 |
| 回归 | x86 | 2 | [1561833, 2759709, 2637209, 2612500, 2774666, 2764084, 2751375, 2719541, 2754333, 2735000, 2761125, 2754875, 2543791, 2673833, 2753541, 2745291, 2545541, 2723209, 2734875, 2750583] | 2.74015e+06 |
| 回归 | x86 | 4 | [2809417, 2769166, 2661875, 2785292, 2766583, 2744458, 2754333, 2678083, 2754208, 2758167, 2578000, 2618458, 2579042, 2751000, 2734042, 2737833, 2796542, 2691334, 2766250, 2723458] | 2.74773e+06 |
| 回归 | x86 | 8 | [2836417, 2639875, 2708500, 2731500, 2660542, 2780667, 2599750, 2716000, 2775333, 2784583, 2773792, 2788291, 2666917, 2753084, 2681625, 2550959, 2765042, 2761708, 2783500, 2765625] | 2.7574e+06 |
| 回归 | x64 | 2 | [1512041, 1516833, 1496417, 2702959, 2727291, 2664917, 2692666, 2694292, 2749542, 2604042, 2653708, 2724833, 1492125, 1509166, 2746625, 2623792, 1488709, 1491250, 1499500, 2763791] | 2.63875e+06 |
| 回归 | x64 | 4 | [2804458, 2605666, 2770083, 2759250, 2767833, 2602916, 2744583, 2658333, 2772917, 2663458, 2562583, 2756583, 2678167, 2760916, 2597125, 2682542, 2706666, 2751792, 2765458, 2756083] | 2.74819e+06 |
| 回归 | x64 | 8 | [2721583, 2768542, 2751875, 2589834, 2598916, 2757292, 2721458, 2614166, 2744708, 2763417, 2786417, 2771625, 2712209, 2691041, 2769958, 2766917, 2741750, 2624875, 2775833, 2753542] | 2.74829e+06 |
| 专项 | x86 | 2 | [1551083, 2777292, 2757916, 2762083, 2609208, 2574792, 2758500, 2749000, 2761958, 2724458, 2762583, 2750709, 2624958, 2760625, 2774208, 2708083, 2779917, 2736084, 2733583, 2716292] | 2.74985e+06 |
| 专项 | x86 | 4 | [2800583, 2747708, 2743334, 2742208, 2753917, 2758250, 2701791, 2756917, 2760833, 2678709, 2768292, 2709542, 2754250, 2692042, 2676750, 2735000, 2742541, 2690958, 2649416, 2777292] | 2.74294e+06 |
| 专项 | x86 | 8 | [2814500, 2757625, 2748500, 2598250, 2763959, 2741458, 2716458, 2705667, 2690708, 2783250, 2746042, 2749000, 2721958, 2775250, 2753500, 2737000, 2772166, 2757208, 2776042, 2769875] | 2.75125e+06 |
| 专项 | x64 | 2 | [1562333, 2659084, 2718500, 2721458, 2748333, 2720042, 1503917, 2777250, 2760834, 2752292, 2755708, 2740875, 2675333, 2749417, 2743667, 2659000, 2709708, 2870125, 2632709, 1521000] | 2.72075e+06 |
| 专项 | x64 | 4 | [2780875, 2745750, 2578292, 2747667, 2744875, 2748083, 2743291, 2761958, 2754750, 2679208, 2683750, 2744375, 2746250, 2754208, 2747167, 2687166, 2725917, 2702875, 2729375, 2758042] | 2.74531e+06 |
| 专项 | x64 | 8 | [2835125, 2769208, 2746666, 2765292, 2663584, 2765625, 2764833, 2530917, 2694167, 2696209, 2533000, 2770208, 2583708, 2748584, 2721875, 2557625, 2739958, 2637083, 2704958, 2782375] | 2.73092e+06 |

- x86 默认 minios.bin 为 46613 字节，嵌入测试系统卷后为 140821 字节，专项 SHA256 `04b0a809c5aeffeed78da3daeb08ea7f75a69b37652ca4ad7f0d71a877f73671`。
- x64 默认 minios.bin 为 51873 字节，嵌入测试系统卷后为 146081 字节，专项 SHA256 `70e5e3f07eaa11db4c847b13caf111435038e9bfa5665cde803bbb709da0a3da`。

## ARMv7 多核前台线程

复测命令为 `python3 benchmark/minios/smoke.py --timeout 30 armv7 armv7-thumb`。QEMU 11.1.4，Cortex-A15 virt，GICv2，8 MiB。每种配置在一次启动内连续执行五次，耗时包含宿主串口、程序加载、线程创建、调度、结果验证、回收及返回提示符。第一轮含首次使用的开销。保留七架构回归和随后独立专项的两组原始值，宿主负载对串口计时有明显影响。

[测试程序](foreground.cc)由主线程创建六个计算线程，每线程八批，每批读取当前 CPU、原子更新共享位图、执行 8192 次（parallel）或 131072 次（compute）32 位递推并主动让出。用独立的仿射变换求幂核对六个结果及退出计数。八核通过轮换覆盖全部 CPU，不能据此推断八个线程同时计算。每种多核配置另跑 20 轮短负载、长负载、线程抢占、工作核异常、fork 和空闲页检查。

耗时比只比较同一目标、同一批次、同一负载的单核中位数与相应核数的中位数。使用原生三参数 ABI、专用线程入口和串口回收路径，无法直接在现有 AArch64 基准环境执行相同 ELF。跨系统 10 倍目标未验证。短任务和八核的调度开销仍需优化。

| 批次 | 目标 | 核数 | 负载 | 五次原始值（ns） | 中位数（ns） | 相对单核 |
|---|---|---:|---|---|---:|---:|
| 回归 | armv7 | 1 | parallel | [8575125, 4194250, 2047042, 4303375, 4764167] | 4303375 | 1.00× |
| 回归 | armv7 | 1 | compute | [17628959, 23869375, 23366667, 22345458, 10419083] | 22345458 | 1.00× |
| 回归 | armv7 | 2 | parallel | [7953042, 3329917, 3126375, 2720750, 2989708] | 3126375 | 1.38× |
| 回归 | armv7 | 2 | compute | [16500250, 16416542, 15570542, 15659791, 17599041] | 16416542 | 1.36× |
| 回归 | armv7 | 4 | parallel | [17665334, 4161500, 3597125, 3492667, 3345125] | 3597125 | 1.20× |
| 回归 | armv7 | 4 | compute | [9652916, 11215000, 12780667, 11525958, 9342292] | 11215000 | 1.99× |
| 回归 | armv7 | 8 | parallel | [12314416, 5795166, 4706292, 4789750, 4795541] | 4795541 | 0.90× |
| 回归 | armv7 | 8 | compute | [11564875, 10831917, 10374750, 11470208, 12604209] | 11470208 | 1.95× |
| 回归 | armv7-thumb | 1 | parallel | [7181000, 3082833, 2755000, 2493500, 2576833] | 2755000 | 1.00× |
| 回归 | armv7-thumb | 1 | compute | [22358916, 22687458, 22630041, 21725042, 20655500] | 22358916 | 1.00× |
| 回归 | armv7-thumb | 2 | parallel | [7484709, 2903500, 2784125, 2593458, 2662833] | 2784125 | 0.99× |
| 回归 | armv7-thumb | 2 | compute | [15490083, 15819750, 15334709, 16178667, 15769125] | 15769125 | 1.42× |
| 回归 | armv7-thumb | 4 | parallel | [14079083, 3441417, 3396417, 3028167, 2926708] | 3396417 | 0.81× |
| 回归 | armv7-thumb | 4 | compute | [9506292, 11436833, 10589875, 10617750, 9415333] | 10589875 | 2.11× |
| 回归 | armv7-thumb | 8 | parallel | [10898500, 4580959, 3852834, 4557000, 4075000] | 4557000 | 0.60× |
| 回归 | armv7-thumb | 8 | compute | [10792000, 8842667, 10166084, 9963666, 8938083] | 9963666 | 2.24× |
| 专项 | armv7 | 1 | parallel | [3139458, 1374917, 1206125, 1130625, 1241542] | 1241542 | 1.00× |
| 专项 | armv7 | 1 | compute | [8450666, 8424375, 8457083, 8485375, 8466709] | 8457083 | 1.00× |
| 专项 | armv7 | 2 | parallel | [3638583, 1547500, 1309583, 1274208, 1246167] | 1309583 | 0.95× |
| 专项 | armv7 | 2 | compute | [5308583, 5269625, 5671708, 5337625, 5454083] | 5337625 | 1.58× |
| 专项 | armv7 | 4 | parallel | [3989709, 1770250, 1625125, 1482750, 1495541] | 1625125 | 0.76× |
| 专项 | armv7 | 4 | compute | [3621416, 3522792, 3625208, 3489125, 3648750] | 3621416 | 2.34× |
| 专项 | armv7 | 8 | parallel | [5667459, 3152416, 2843917, 2666292, 2681333] | 2843917 | 0.44× |
| 专项 | armv7 | 8 | compute | [4566292, 4626500, 4589417, 4568208, 4553833] | 4568208 | 1.85× |
| 专项 | armv7-thumb | 1 | parallel | [3195875, 1222709, 1007042, 996083, 946042] | 1007042 | 1.00× |
| 专项 | armv7-thumb | 1 | compute | [8348208, 8282708, 8437083, 8270250, 8288375] | 8288375 | 1.00× |
| 专项 | armv7-thumb | 2 | parallel | [3637709, 1269500, 1180208, 1024500, 1043000] | 1180208 | 0.85× |
| 专项 | armv7-thumb | 2 | compute | [5130541, 5104083, 5052708, 5186666, 5127000] | 5127000 | 1.62× |
| 专项 | armv7-thumb | 4 | parallel | [4176208, 1549458, 1287000, 1234792, 1275916] | 1287000 | 0.78× |
| 专项 | armv7-thumb | 4 | compute | [3188833, 3328875, 3524667, 3338667, 3253833] | 3328875 | 2.49× |
| 专项 | armv7-thumb | 8 | parallel | [5669333, 2588916, 2470667, 2176000, 2281000] | 2470667 | 0.41× |
| 专项 | armv7-thumb | 8 | compute | [4138709, 4213417, 4310292, 4239500, 4145875] | 4213417 | 1.97× |

- armv7 专项 ELF 含测试系统卷，347292 字节，SHA256 `991309f0705f66f9ca6d14e68d799792c18da814077d53f4dd931d104b9459cf`。
- armv7-thumb 专项 ELF 含测试系统卷，330720 字节，SHA256 `cb1ee672b8d0a4b4ab2a9928f357aa9fcaadc43527d64b1f4803678ff0364164`。

## 七个前台目标的进程隔离和抢占

从仓库根目录运行 `python3 benchmark/minios/smoke.py --timeout 60 --smp-scan 257`。[测试程序](foreground.cc)通过各目标的原生陷入指令运行。每个目标启动一次，在同一次 QEMU 会话内分别执行五次 `run threads` 和五次 `run fork`。单位为 ns，宿主机计时从发送命令到收到退出状态和提示符，包括串口、映像加载、用户程序和清理。没有单独排除首轮。七个目标尚不能运行同一份基准系统程序，这些时间不能用于判断 10 倍性能目标，也不能作为单次切换耗时。

- 线程程序创建到栈空间耗尽。三个线程在不执行系统调用的循环中等待主线程放行。每个工作线程再让出 64 次并校验线程号和栈。检查错误地址、自连接、回收、重复连接和重新创建。
- 进程程序核对父子私有栈和数据、继承描述符的共享偏移与独立关闭、写代码页造成的子进程异常、按 PID 及任意子进程等待、内存耗尽和重新创建。两个程序运行后分别检查页池恢复至 16/16。
- 串口专项还验证了子进程等待输入时父进程可继续运行，收到输入后再计时等待并退出，最后检查父进程的看门狗。

| 目标 | 线程五次原始值 | 线程中位数 | 进程五次原始值 | 进程中位数 |
|---|---|---:|---|---:|
| armv6 | [6121666, 5794334, 5782250, 5789459, 5789625] | 5789625 | [1180375, 832209, 866666, 864750, 819666] | 864750 |
| armv7 | [6941334, 6294917, 5829750, 6483917, 6543792] | 6483917 | [1712542, 1389583, 968875, 856583, 897583] | 968875 |
| armv7-thumb | [6555584, 5940959, 5969250, 5988417, 6000375] | 5988417 | [1142750, 751834, 721750, 715917, 709750] | 721750 |
| x86 | [7362666, 5908167, 5843208, 5842208, 6991958] | 5908167 | [1387000, 931458, 926542, 924000, 921458] | 926542 |
| x64 | [7315209, 6805041, 5702917, 5692375, 5671000] | 5702917 | [1153042, 609750, 608959, 609000, 612167] | 609750 |
| mips | [7290833, 6530917, 5651625, 5771000, 5963875] | 5963875 | [1218042, 915667, 795875, 779833, 760250] | 795875 |
| mipsel | [7313667, 5658125, 5688250, 5735167, 5693750] | 5693750 | [1211750, 759542, 759834, 755916, 750875] | 759542 |

## 历史对照 · 七个前台目标的阻塞等待

[前台测试](foreground.cc)依次执行 12 ms 串口超时和 65 ms 空集合等待。两个别名同时报告串口可读，重复检查不消耗输入。随后阻塞读第二个字节并忙等，检查内核看门狗恢复。下表由宿主机单调时钟计时，包含 QEMU、命令传输和调度开销。第一列从发出运行命令计到就绪报告。第二列从发送首个字节计到读完该字节并收到下一条提示。各目标本轮各启动一次，不计入 基准内核 耗时比。

| 目标 | 两次计时等待及启动 ns | 串口响应 ns |
|---|---:|---:|
| armv6 | 84308333 | 396042 |
| armv7 | 84574792 | 437334 |
| armv7-thumb | 85440667 | 256417 |
| x86 | 86891333 | 241583 |
| x64 | 87199041 | 360125 |
| mips | 83300209 | 134458 |
| mipsel | 83406875 | 161917 |

## 历史对照 · 脏页回写、采样与 I/O 延迟

[块设备故障注入](writeback.cc)运行实际快照写入代码。256 KiB 数据首次写入每槽 520 个扇区。初始化两个槽位后，对同一字节进行 32 次修改和提交，每次写入 16 个扇区，包括数据、元数据和提交记录。七个提交阶段逐个模拟单次失败并重试。设备持续故障两次后返回失败，恢复设备并重新提交。重新挂载后比对 256 KiB 全部内容。宿主机内存设备测得每次提交平均 2773392 ns。校验仍遍历整个有效区间，写盘量的减少不能换算为同等加速。

补充测试在写入首个有效载荷扇区后模拟设备断电，丢弃未提交的内存改动，重新挂载后全部 256 KiB 内容与前一次成功提交相符。普通构建和 UBSan 构建均通过。测试覆盖模拟块接口，实机断电时设备缓存的行为仍需验证。

[原生负载](fs-capacity.c)在 8 MiB 下使用 1 MiB VirtIO 卷，交替通过映射和描述符更新八页并同步，每次启动用干净的卷。另测 2048 对管道读写、错误描述符和等待子进程约 30 ms 的阻塞读取。最后重启检查八页。下表的耗时来自宿主机，包含命令传输和主动等待，只用于确认采样开关两种状态下均运行完整负载。单次差异无法估计稳定开销。基准内核 对照未配置等价设备或相同采样器，这两项单独记录。

| 核数 | 关闭 ns | 开启 ns | 样本 | 总分派 |
|---:|---:|---:|---:|---:|
| 1 | 58537791 | 58765708 | 143 | 4190 |
| 4 | 57227208 | 63784917 | 134 | 4190 |

开启时的完成次数按微秒分组。各列左闭右开。设备行统计单次块请求，不能与上层同步行相加。

| 核数 | 通道 | 0–2 | 2–8 | 8–32 | 32–128 | 128–512 | 512–2048 | 2048–8192 | ≥8192 | 错误 | 入队 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | read | 2047 | 22 | 1 | 1 | 1 | 0 | 0 | 1 | 1 | 1 |
| 1 | write | 2046 | 23 | 4 | 2 | 3 | 0 | 0 | 0 | 0 | 0 |
| 1 | sync | 0 | 0 | 0 | 0 | 0 | 7 | 1 | 0 | 0 | 0 |
| 1 | device | 0 | 0 | 5 | 57 | 3 | 0 | 0 | 0 | 0 | 0 |
| 4 | read | 2043 | 25 | 1 | 2 | 1 | 0 | 0 | 1 | 1 | 1 |
| 4 | write | 1904 | 164 | 6 | 1 | 3 | 0 | 0 | 0 | 0 | 0 |
| 4 | sync | 0 | 0 | 0 | 0 | 0 | 7 | 1 | 0 | 0 | 0 |
| 4 | device | 0 | 0 | 4 | 60 | 1 | 0 | 0 | 0 | 0 | 0 |

## 内存压力回收和压缩换页

[压缩编码](compressed-page.cc)在宿主机运行 4096 组不同填充值、位置和密度的样本，校验 247 个例外字的容量边界、可压缩页的逐字恢复和不可压缩页的回退，UBSan 复测通过。

[资源压力测试](task-capacity.c)在单核和四核 8 MiB 下各测一次。先分配八个稀疏页，标记再撤销后可分配页数不变。重新标记并耗尽内存时可多分配四帧。另在没有空闲帧时触发写时复制和压缩页缺页，两次再回收两帧。两组的 stats 均记录到压缩 18 页、恢复 15 页、压力回收并复用 6 帧。恢复数包含 fork 后子进程读取，直接解除映射或进程退出释放的页不计为恢复。全部测试结束后可分配帧数回到初始值。

同一用例检查 PROT_NONE 访问触发 SIGSEGV、只读映射、跨页管道读写、共享页写入可见、不可压缩页保留、换入失败后重试及局部解除映射。16 MiB 和 128 MiB 的扩展映射测试还覆盖跨两个页表的换出和 fork。对照负载中的 madvise 为同一静态程序对两套内核发出的提示。MiniOS 单核及四核 8 MiB 原生回归通过 stats 核对各压缩 1456 页、恢复 1372 页。同步和换出读回负载合计压缩 1288 页并全部恢复，21 个子进程合计压缩 168 页、恢复 84 页，其他 84 页在退出时直接回收。

### 历史八页换出读回基线

历史静态 ELF SHA256 为 `b2217e1d13a2e3f6fb0272c97dfc7870c8226040e32e0b26a21a47bc6a175a16`。下表列出该版本的 MiniOS 五次启动的数据，单位为 ns/批，每批指一次八页换出及读回。新增子进程用例改变了程序布局。不同轮次宿主机负载也可能不同，不能把耗时差异全部归因于编码改动。

| 核数 | 各次启动 | 中位数 |
|---:|---|---:|
| 1 | 42375, 42437, 42437, 41969, 42281 | 42375 |
| 4 | 64656, 73781, 65250, 66437, 67750 | 66437 |
| 8 | 79156, 75094, 78500, 76531, 91562 | 78500 |

## 历史对照 · 自动回收专项

在 8 MiB 下运行 [task-capacity idle](task-capacity.c)，两个进程分别写入八页和四页普通私有匿名内存后阻塞，不进行任何冷页标记。申请方等待 40 ms，再耗尽可用内存。每次启动共三轮，核对新页清零、写入标记和每轮结束时可用帧数。前两轮唤醒后逐字节验证原内容，最后一轮直接解除映射和退出。12 次启动均记录压缩 36 页、恢复 24 页，跨进程复用 18 帧，全部属于自动回收。另测显式标记路径，三个配置中自动回收均为 0。

下表按每次启动的 18 次成功回收取平均耗时，单位为 ns/帧。计时包含优先检查显式标记的进程和查找可压缩页，不含等待及分配失败。基准内核 对照环境未启用等价换页配置，这项单独列出。

| 核数 | 第一次 | 第二次 | 第三次 | 第四次 | 四次中位数 |
|---:|---:|---:|---:|---:|---:|
| 1 | 49440 | 46160 | 49936 | 49152 | 49296 |
| 4 | 83712 | 82832 | 83824 | 88544 | 83768 |
| 8 | 118720 | 144160 | 120496 | 110272 | 119608 |

该阶段两轮完整回归也分别测量了显式和自动回收。每个配置在同一轮中独立启动两次，分别运行 `task-capacity remote` 和 `task-capacity idle`。每次均回收 18 帧，计时单位为 ns/帧。两轮差异较大，不能用它们估算实机延迟。

| 核数 | 首轮显式 | 首轮自动 | 复测显式 | 复测自动 |
|---:|---:|---:|---:|---:|
| 1 | 31328 | 43440 | 49488 | 21984 |
| 4 | 69264 | 75824 | 40832 | 32544 |
| 8 | 92544 | 88272 | 54880 | 69824 |

## 历史对照 · 显式标记的跨进程回收

[跨进程压力用例](task-capacity.c)在 8 MiB 下启动三轮父子进程。父进程标记八页，另一个进程标记四页，申请方耗尽物理内存直至 ENOMEM，逐字节验证新映射清零并检查写入标记。前两轮恢复数据并逐字节验证，第三轮通过解除映射和退出直接释放。每次启动累计压缩 36 页、恢复 24 页、复用 18 个其他进程提供的帧。每轮结束后可用帧数恢复到初始值。

耗时来自 `stats` 的 `mean-ns`，单位为纳秒。每次启动记录 18 次成功跨进程回收的平均值，含查找、编码、失效处理和更新队列，不含分配器首次尝试、本进程回收、失败查找和新映射清零。计时为 QEMU 内部物理计数器刻度均值换算，包含首次执行时的翻译开销。基准内核 对照机没有等量的压缩换页配置，以下数据不计入 10 倍验收。

| 核数 | 第一次 | 第二次 | 第三次 | 第四次 | 四次中位数 |
|---:|---:|---:|---:|---:|---:|
| 1 | 21104 | 20992 | 21216 | 22944 | 21160 |
| 4 | 32992 | 34544 | 36496 | 32496 | 33768 |
| 8 | 35440 | 58320 | 56384 | 53824 | 55104 |

## 历史对照 · 线程创建与回收

前次共用静态 ELF 的 SHA256 为 `d55f539e0800184f35be837c143ee4a5b4e2da24f866e8baa4d1da96a4f8fca3`。下表保留每次启动的 20 线程负载耗时，单位为 ns/批。新程序增加了信号掩码测试，程序布局和宿主负载可能造成波动。四核中位数有改善，八核没有改善，无法从这组数据单独判断本地处理信号掩码的贡献。

| 核数 | 前次 MiniOS 五轮 | 前次中位数 | 该阶段中位数 |
|---:|---|---:|---:|
| 1 | 1149496, 1151496, 1197000, 1153496, 1218496 | 1153496 | 1122000 |
| 4 | 5081504, 3376000, 2603000, 4015000, 3049496 | 3376000 | 2462504 |
| 8 | 4346000, 4240504, 8511496, 4376000, 4353504 | 4353504 | 4453000 |

## 历史对照 · 多核派发、连续页和 UDP 接收

下列记录来自引入压缩换页之前的版本。该阶段共用 ELF 的 SHA256 为 `af17a22c191d45388d52fb944d7bdcfd34ec4c358eaeb116b62f7b1a33aae2f1`。

[线程测试](smp.c)在双核和四核分别连续启动五次，通过 64 轮并发握手和多线程进程替换。创建窗口到期时，优先将新线程分派给空闲核，避免直接把创建者迁出原核。工作核召回统计只计成功请求中断的次数。第一次改动在双核握手中触发创建者迁移，修复后沿用原来的 8 毫秒限时和 CPU 编号检查。

上轮共用 ELF 的 SHA256 为 `3fd4dd417c502b4186fa92a87d864c2aa1b474597e99682cd38338d714c3b297`。该阶段增加两个负载，ELF 标识已变，20 线程用例沿用相同操作和计时方法。下表保留上一轮 MiniOS 的五次启动结果，单位为 ns/批。各轮的 基准内核 比较均在轮内使用同一份 ELF。跨轮耗时还受代码布局与宿主机负载影响。

| 核数 | 上轮五次 MiniOS 耗时 | 上轮中位数 | 该阶段中位数 |
|---:|---|---:|---:|
| 1 | 1145496, 1264000, 1149000, 1086000, 1138000 | 1145496 | 1149496 |
| 4 | 5944000, 6092000, 5950000, 6100000, 5919000 | 5950000 | 3037000 |
| 8 | 7215000, 6993000, 7299000, 7019504, 5476504 | 7019504 | 4475504 |

[任务表故障注入](task-table.cc)覆盖一页和六页两种记录，宿主机 UBSan 复测通过。六页场景重复三轮，验证仅剩六页时索引页回滚、十三页容纳两条记录和一页索引，以及部分回收和全量释放。七子进程负载包含任务表扩容和回收，不能单独量化物理页分配器的耗时。

[UDP 接收队列测试](descriptor-capacity.c)验证 32 包顺序、溢出丢包、缩容与别名、空数据报计费、跨进程默认值和内存耗尽后的重用。sysctlbyname 是原生入口，当前没有 基准内核 同接口性能数据。表中的 UDP 项仅比较两边都能执行的套接字操作。

## 任务扩容和共享文件缺页

[任务容量测试](task-capacity.c)在 8 MiB 下分别运行 7 个子进程和 20 个带超时等待的子线程，三轮后每次可分配帧数与初始值一致。八核迁移专项在 8 MiB 和 16 MiB 下均完成 8 轮 22 线程测试，两组各记录到 48 次直接迁移，同批最多 4 个目的核。此前 8 MiB 配置只有 16 个线程槽。

[文件映射测试](descriptor-capacity.c)在首次访问前后比较可用页数，确认异步同步请求不会提前装入页面。核对权限错误、截断后的 SIGBUS、父子进程别名失效、重新扩展后的零值，以及在已关闭并删除文件后首次访问尚未装入的页面。私有文件快照保留创建时复制的语义。

## 历史对照与迁移专项

以下迁移和队列测试在任务表按需扩容前完成。当时的共享 ELF SHA256 为 `a73c49504fb986d3469e0033c458f7fffe1f2869d6463b1e5ba8ba4a0bc7e6b7`。后续章节中若列出其他 ELF，以各章节标识为准。

### 同批迁移到多个空闲核

[八核测试](smp.c)让选定核的线程阻塞在管道上，其他线程反复让出 CPU。每次启动 8 轮，核对每轮参与人数、线程返回值、TLS、浮点寄存器与管道回收。下表记录同一配置 12 次独立启动，单次峰值为一个分派批次内实际接收任务的最大核数。8 MiB 测试在第 17 个线程申请失败后用已创建的线程继续运行。这些计数来自 MiniOS 内核，基准内核 负载无法直接读出同义的迁移批次。

| RAM | 参与线程 | 每次启动迁移总数 | 每次启动同批峰值 |
|---|---:|---|---|
| 8 MiB | 16 | 25、26、26、26、27、28、27、25、30、28、28、24 | 4、4、4、4、4、3、4、3、4、3、4、3 |
| 16 MiB | 22 | 48、47、48、48、48、48、48、48、46、47、47、48 | 4、4、4、4、4、4、4、4、4、4、4、4 |

[空闲核队列独立测试](idle-queue.cc)在宿主机上使用 8 个并发线程、256 个可用位置，交替争抢最后一个位置和提前关闭分派，检查队列顺序、重复领取和回绕。完整回归中 10000 轮共领取 380885 个位置，平均每轮 3264.6 ns。每轮领取数随线程交错顺序变化。这项测量包括线程同步，不代表内核迁移耗时。

以下对照沿用同一静态 ELF，每项为五次启动的中位数，单位为 ns/op。单核和四核沿用前一轮的对照配置。八核为新增配置。八线程让出负载与上方的八核迁移测试不同，无法从让出耗时单独推断直接迁移的开销。

| 配置 | 负载 | 之前 基准内核 | 之前 MiniOS | 迁移改动后 基准内核 | 迁移改动后 MiniOS |
|---|---|---:|---:|---:|---:|
| 1 核 | 八线程 sched_yield | 4459 | 1726 | 4474 | 1751 |
| 1 核 | 八线程不等量 sched_yield | 4487 | 1718 | 4401 | 1766 |
| 1 核 | 双线程信号量往返及数据校验 | 13438 | 11292 | 13700 | 8989 |
| 4 核 | 八线程 sched_yield | 2796 | 2947 | 2329 | 1784 |
| 4 核 | 八线程不等量 sched_yield | 2935 | 2325 | 2020 | 1606 |
| 4 核 | 双线程信号量往返及数据校验 | 40924 | 34308 | 34836 | 28835 |

## 只读卷、私有 futex 和全局队列的阶段对照

四核 128 MiB，每阶段使用与迁移专项同期的静态 ELF。数据为 ns/op。仅工作核支持定位读时，CPU 0 上的同类请求依然会召回同进程线程。引入共用读取路径后下降。信号量往返同时涉及用户态同步、唤醒和线程切换，无法分离单个 futex 操作的开销。各阶段分时测量，基准内核 也有波动。

| 负载 | MiniOS 版本 | MiniOS 各次启动 | 中位数 | 基准内核 各次启动 | 中位数 |
|---|---|---|---:|---|---:|
| 八线程共享描述符 pread 256 字节 | 改动前 | 4731、5449、5430 | 5430 | 1479、1508、1462 | 1479 |
| 八线程共享描述符 pread 256 字节 | 仅工作核定位读 | 20000、19866、13530 | 19866 | 1501、1494、1454 | 1494 |
| 八线程共享描述符 pread 256 字节 | 各核定位读 | 1899、1626、2032 | 1899 | 1587、1439、1565 | 1565 |
| 八线程共享描述符 pread 256 字节 | 工作核私有等待 | 2560、1781、1980 | 1980 | 2923、1529、1627 | 1627 |
| 八线程共享描述符 pread 256 字节 | 加入就绪队列索引 | 3024、2518、2455、2591、2492 | 2518 | 1974、2582、2508、2500、2533 | 2508 |
| 双线程信号量往返及数据校验 | 各核定位读 | 32042、30823、33470 | 32042 | 40680、41516、39098 | 40680 |
| 双线程信号量往返及数据校验 | 工作核私有等待 | 49435、32836、33728 | 33728 | 41376、41318、40650 | 41318 |
| 双线程信号量往返及数据校验 | 加入就绪队列索引 | 31868、36166、34298、34483、34308 | 34308 | 38782、40924、40888、41884、41484 | 40924 |
| 八线程 sched_yield | 各核定位读 | 1828、1837、1802 | 1828 | 2330、2292、2256 | 2292 |
| 八线程 sched_yield | 工作核私有等待 | 4015、1829、2839 | 2839 | 2198、2421、2094 | 2198 |
| 八线程 sched_yield | 加入就绪队列索引 | 2739、2945、2947、3036、2957 | 2947 | 2262、2992、2745、2796、2895 | 2796 |

此前的[就绪队列独立测试](ready-index.cc)对同一组 4096 个节点执行 32768 次前驱查找，比对索引与原双端扫描的结果。宿主机 C++20 -O2 单次测量分别为 17.1 和 3967.9 ns/次，不含插入、移除、上下文切换或锁竞争。八线程负载达不到启用索引所需的 33 项，无法用它衡量大队列调度性能。这项测试不计入 基准内核 性能对照。

## 调度改动的阶段对照

四核 128 MiB 使用旧版 ELF（SHA256 为 `5321e21c85d70bd10b95fc54dc0b3b0410261bb937da3fc64160f7c05de01911`）。第一阶段已有直接迁移和 futex 原子读，第二阶段在此基础上合并同进程连续唤醒，最后一阶段让工作核完成普通线程的主动让出，再按需交回全局队列。下表列出各次启动的 ns/op。各阶段分时测量，基准内核 基线也有波动，无法把全部差异归因于单项代码改动。

| 负载 | MiniOS 版本 | MiniOS 各次启动 | 中位数 | 基准内核 各次启动 | 中位数 |
|---|---|---|---:|---|---:|
| 八线程 sched_yield | 合并前 | 2827、2725、2542 | 2725 | 3050、2997、3008 | 3008 |
| 八线程 sched_yield | 合并唤醒 | 2929、2951、2981、2582、3061 | 2951 | 2885、3188、2819、2865、3070 | 2885 |
| 八线程 sched_yield | 工作核完成让出 | 2025、2152、2903、2105、1770 | 2105 | 2270、2338、2199、2335、2246 | 2270 |
| 八线程不等量 sched_yield | 合并前 | 2225、2477、2244 | 2244 | 2810、2810、2622 | 2810 |
| 八线程不等量 sched_yield | 合并唤醒 | 2515、2524、2563、2503、2142 | 2515 | 2827、2989、3050、3016、2746 | 2989 |
| 八线程不等量 sched_yield | 工作核完成让出 | 1672、1851、1766、1600、1649 | 1672 | 1893、2095、1960、2206、2900 | 2095 |
| 双线程信号量往返及数据校验 | 合并前 | 81331、85023、77718 | 81331 | 41076、37047、32552 | 37047 |
| 双线程信号量往返及数据校验 | 合并唤醒 | 31510、32700、32516、32394、32468 | 32468 | 41835、41074、41754、30157、41208 | 41208 |
| 双线程信号量往返及数据校验 | 工作核完成让出 | 25158、25328、25386、25006、31598 | 25328 | 18580、30916、30749、41656、41881 | 30916 |

## 四进程映射的 TLB 实验

在加入空闲核重新分配前，用四核 128 MiB 配置和旧版 ELF（SHA256 为 `5efe619141ba69b4dba2e1f7fb5580c820d62c7001638349291db1bb12199e7c`） 测试两种失效范围。每种独立启动三次，单位为 ns/op。仅当当前独占工作核刚建立映射、且没有迁移时，才对原始映射区使用本地失效。两组 基准内核 耗时波动明显，这些数据仅作调试记录，正式验收以上表五轮为准。

| 失效方式 | MiniOS 三次 | 中位数 | 基准内核 三次 | 中位数 |
|---|---|---:|---|---:|
| 跨核 | 13183、13511、12811 | 13183 | 44595、71189、69287 | 69287 |
| 符合条件时本地 | 6237、7511、7243 | 7243 | 63124、37856、36283 | 37856 |

## io_uring 优化前后

为了单独核对优化前后的差异，使用添加额外 BSS 和 fork 负载前的同一份基准 ELF 复测，SHA256 为 `fbcc358d4671da3c5c10d3ba06d8e8898f5dfce67c6ad65337b142fe5cd94371`。下表每行各有五次启动，单位为 ns/op。这里的加速比比较两个 MiniOS 版本。这是此前版本的独立实验。

| 配置 | 负载 | MiniOS 优化前 | MiniOS 优化后 | 优化前 / 优化后 |
|---|---|---:|---:|---:|
| 1 核 | 单请求 | 7674 | 7190 | 1.07× |
| 1 核 | 256 等待 | 72714 | 6920 | 10.51× |
| 4 核 | 单请求 | 7365 | 7416 | 0.99× |
| 4 核 | 256 等待 | 70522 | 7172 | 9.83× |

| 配置 | MiniOS 版本 | 单请求的五次启动 | 256 个等待请求的五次启动 |
|---|---|---|---|
| 1 核 | 优化前 | 7168、6918、7674、7906、9590 | 69316、69209、76762、72714、75545 |
| 4 核 | 优化前 | 7828、7226、7212、7365、7468 | 69825、69312、71360、71156、70522 |
| 1 核 | 优化后 | 7190、7144、7742、7231、6999 | 7534、6874、7118、6920、6780 |
| 4 核 | 优化后 | 7416、7369、7531、7358、7660 | 7172、7164、7334、7108、7372 |

## 文件标识

- 本轮共用 ELF SHA256 8ce3d1a4f6c9f3cbfebcb68afc65d64d6464203ece67aac1c4089f987d026b10，基准镜像 SHA256 1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb

- 启动扩展前共用 ELF SHA256 aef95e1f8892a7f625fd632132b8aa5b7527d3dab343950948386153079ee51a，基准镜像 SHA256 1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb

- 管道扩展前共用 ELF SHA256 aef95e1f8892a7f625fd632132b8aa5b7527d3dab343950948386153079ee51a，基准镜像 SHA256 1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb

- 调度策略扩展前共用 ELF SHA256 aecf07ec4856b561351fb0cbed94c49998b1e60a29b6cb7bba9d7e3390dcb8e4，基准镜像 SHA256 1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb

- 取消扩展前共用 ELF SHA256 a48657e7b663b983151195099935646a7b88f33fde55d9f250502437c87c6a4a，基准镜像 SHA256 1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb

- 派生扩展前共用 ELF SHA256 c875e51174deea271793be1f084dc2b4cde54e14d294c8068c57de749c6a0b94，基准镜像 SHA256 1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb

- 调度调整前共用 ELF SHA256 c875e51174deea271793be1f084dc2b4cde54e14d294c8068c57de749c6a0b94，基准镜像 SHA256 1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb
- 时钟专项 arm64 thread-clock.elf，21144 字节，SHA256 ff6de776ce201a36a87a2126e237398503bf6b24eb754b809e12d045f8b9383d
- 时钟专项 armv6 thread-clock.elf，16888 字节，SHA256 3a4bf9ff671d6a3f49cd39e6c5f5362e1b0d76d1e9c68d0bc1207d71358c10b8
- 时钟专项 armv7 thread-clock.elf，16896 字节，SHA256 edeb4c31d94664c256c7bcd9cf642e980656118e5d4fe4322976c91c62a29bda
- 时钟专项 armv7-thumb thread-clock.elf，12800 字节，SHA256 90968b6d9d7d0b1a13e2e737a5b6685ea8c2b4e3e5cec0b9a9c6567eabd8843f
- 时钟专项 mips thread-clock.elf，16848 字节，SHA256 a96cc74b6848ee79ea07294a2438b36ae823c821b5d6c76f15a4d7c55aa1b833
- 时钟专项 mipsel thread-clock.elf，16848 字节，SHA256 d233a2a815528caeffbafecad24f4ab51788995c699459387d08678f09709c4f
- 时钟专项 x64 thread-clock.elf，12792 字节，SHA256 ac6d0204beef05e590c3e8b4a1f538db71af682578025fc246603ea2f05c91f5
- 时钟专项 x86 thread-clock.elf，12672 字节，SHA256 decde5503fe6718810b57a60edab6d0e968ec9eb3ffe0f5d6fa6499bb646a0df

- 时钟扩展前共用 ELF SHA256 19c2e24e9a3affc28f87fb3fa3495567631d5456226752ae9ef2df823106d539，基准镜像 SHA256 1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb
- 信号量专项 arm64 thread-sem.elf，17048 字节，SHA256 2f81cdd78094e58dfc64b6c47699d5c58678df8990f9c9cd2ed3ba54d5b1a355
- 信号量专项 armv6 thread-sem.elf，12792 字节，SHA256 5443b4204d26acb8af3d1eb837876f7bf3f1ab95574874ff3ef51f8445a8adf8
- 信号量专项 armv7 thread-sem.elf，12800 字节，SHA256 3ad5dd5c192c5803dc6ab9d278c8b7c78453a556725937d68e5604891fdb0f18
- 信号量专项 armv7-thumb thread-sem.elf，8704 字节，SHA256 413d36a1d3fbd7fa116e3ec9c99366d268f344ad746765d2899128932b604693
- 信号量专项 mips thread-sem.elf，12752 字节，SHA256 f58bad967d8479cbb88248b9713466f6232a2039ec2c10b29233b08d8c93d10e
- 信号量专项 mipsel thread-sem.elf，12752 字节，SHA256 236982401d101ffc3e6aa447ff5a602d5f78554c3ed9379ad797c0eec104e6cd
- 信号量专项 x64 thread-sem.elf，12792 字节，SHA256 16a402cf9a01cbd3dee3a4e30f765c5f39a04a858f89a5c59abdac15a48a4864
- 信号量专项 x86 thread-sem.elf，8576 字节，SHA256 709e3870caec84fa259f19903a401b83e291da7a97c231db3652e35ea4f577c4

- 信号量扩展前共用 ELF SHA256 19c2e24e9a3affc28f87fb3fa3495567631d5456226752ae9ef2df823106d539，基准镜像 SHA256 1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb
- 线程键专项 arm64 thread-keys.elf，17048 字节，SHA256 47666ad529b159ef93e81ff00ece06963a1e05b32e806b61fd92f0f754413563
- 线程键专项 armv6 thread-keys.elf，12792 字节，SHA256 755fa5a36ee8567865c1f551e2dfba03d158b02de6ac6901a5fc809b521db391
- 线程键专项 armv7 thread-keys.elf，12800 字节，SHA256 7a99dbe88739c6b4d78d76bc509a77cb97ef8d2e80527e4bca1b2fc56e080701
- 线程键专项 armv7-thumb thread-keys.elf，8704 字节，SHA256 44269661d2c3238ddfe27cb9bee67b50e9608afdb3d18005b4a647e6ed82b808
- 线程键专项 mips thread-keys.elf，12752 字节，SHA256 1b5a4e9e472413f5b43dad9de46c4e852482d00fbaa4329281d19cd3715a051d
- 线程键专项 mipsel thread-keys.elf，12752 字节，SHA256 785de31bdcab52eaef492927ad23f480ba6f4be211f4309f9c69d43a8e3005ff
- 线程键专项 x64 thread-keys.elf，12792 字节，SHA256 38c6ca13b5c8aca39216187b7a6560553c417a71c01ee6fb597fd452cf4ec3e6
- 线程键专项 x86 thread-keys.elf，12672 字节，SHA256 cc90525e7b117f45947c92a12135f10285a5bf0b420f64ebcecec4677d6a6a7b

- 线程键扩展前共用 ELF SHA256 19c2e24e9a3affc28f87fb3fa3495567631d5456226752ae9ef2df823106d539，基准镜像 SHA256 1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb
- 同步专项 arm64 thread-sync.elf，17048 字节，SHA256 33a4f9e220b71e3c798e0c2a7c5b766c70436ed668df637963a2fa698d0d0f92
- 同步专项 armv6 thread-sync.elf，12792 字节，SHA256 9ce88a78154d5284229c1a1bffb2dede7e192e21f0e28111be8bc37b59bbf028
- 同步专项 armv7 thread-sync.elf，12800 字节，SHA256 8af4b9f236cdbb740d72b79c4278df304cfae998b46fd1985f3bafd2729e006c
- 同步专项 armv7-thumb thread-sync.elf，12800 字节，SHA256 c33f5442338d0d1f04290f8f1a5df0754b2fbf1099517814223dea9764391cc9
- 同步专项 mips thread-sync.elf，16848 字节，SHA256 30e9e86c7e04dbd2941ed6e172f2a117978545fe94a042536a12c1dbba890285
- 同步专项 mipsel thread-sync.elf，16848 字节，SHA256 d28d9dffb4ecac65c22d6fb6691fcf47f8775cccc7dbdb0ae649f17933e5a07b
- 同步专项 x64 thread-sync.elf，12792 字节，SHA256 ac5dd8c1b79d5646a757a2c6546ac1927157211beea992018af6ddf490f1203b
- 同步专项 x86 thread-sync.elf，12672 字节，SHA256 ccdcd63a70aad88bd74e856f29d4ef87420c8c7e095bb80c1339bbc5a8f1492f

- 同步扩展前共用 ELF SHA256 68485384e018c96d0a133a24628b1ccfa2845d050c07caf4ae8a01ace312cc7b，基准镜像 SHA256 1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb
- 线程专项 arm64 thread-life.elf，17048 字节，SHA256 6ede65f1c91351ee654d04ae619c2ba1b07e1e4260d775f977e0f6d5b050b472
- 线程专项 armv6 thread-life.elf，16888 字节，SHA256 47bec8e1b76e4bd6c2f30e2b3fe47d121021fba7365454c9df96f4bd9cfc96e2
- 线程专项 armv7 thread-life.elf，16896 字节，SHA256 cfe0497c398deb955d6692a3ccc13756db72ddc0ae014ea19d7001d393c78406
- 线程专项 armv7-thumb thread-life.elf，12800 字节，SHA256 6abb9efa5045ee3390ffdc679394d73923d82bd6db64864d1a00f2a925e42968
- 线程专项 mips thread-life.elf，16848 字节，SHA256 c8f6b98531dea86240e7fa92fb96d5cf3ab99dbe6ff6f3f35859c1f687022fbd
- 线程专项 mipsel thread-life.elf，16848 字节，SHA256 f6e26faa5982d1b839eabdb25b077023faa725299ec7408c122d1edd65f69d9f
- 线程专项 x64 thread-life.elf，16888 字节，SHA256 5457f22ed17b28d3d5dc24dc50164e44bdea59b9dda68a4804da68c08d64ab39
- 线程专项 x86 thread-life.elf，12672 字节，SHA256 e1334f239a55130991bb23be3943b1edda271ae9094d224a1162cee8267bdd36

- 线程扩展前共用 ELF SHA256 3f53c7131e6419463edf7af09df1acc90792366282d7c116a89d8eb50b2cbd8e，基准镜像 SHA256 1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb
- 整数专项 minios.elf，2088248 字节，SHA256 72aaa1ea8b8ca4e831a5c20cfd4774191c416aea27e4af5cf0815a6d13af2cd0
- 整数专项 system.img，272576 字节，SHA256 2cc855c21a33ec4303d9ead58b0ad6b85c6c84639406880087ab12f84b8d252b
- 整数专项 strings.img，297848 字节，SHA256 6a2e007dfc12674ff820497191cb4a6116e2535b476f041c552ff1d4cdfdf7ed

- 整数扩展前共用 ELF SHA256 3f53c7131e6419463edf7af09df1acc90792366282d7c116a89d8eb50b2cbd8e，基准镜像 SHA256 1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb
- 字符串专项 minios.elf，2088248 字节，SHA256 72aaa1ea8b8ca4e831a5c20cfd4774191c416aea27e4af5cf0815a6d13af2cd0
- 字符串专项 system.img，272576 字节，SHA256 2cc855c21a33ec4303d9ead58b0ad6b85c6c84639406880087ab12f84b8d252b
- 字符串专项 strings.img，293752 字节，SHA256 8f0bc3916924156de8735a92bbf24094ac818f7e5a7fdedfec5aec2b457289bd

- 字符串扩展前共用 ELF SHA256 3f53c7131e6419463edf7af09df1acc90792366282d7c116a89d8eb50b2cbd8e，基准镜像 SHA256 1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb
- 重命名专项 minios.elf，2088248 字节，SHA256 72aaa1ea8b8ca4e831a5c20cfd4774191c416aea27e4af5cf0815a6d13af2cd0
- 重命名专项 system.img，272576 字节，SHA256 2cc855c21a33ec4303d9ead58b0ad6b85c6c84639406880087ab12f84b8d252b
- 重命名专项 media.img，302640 字节，SHA256 72f05b1151b99fbf0b36a66057be5b7ba81de9692f9f465efb40616ddd6e4531

- 重命名扩展前共用 ELF SHA256 3f53c7131e6419463edf7af09df1acc90792366282d7c116a89d8eb50b2cbd8e，基准镜像 SHA256 1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb
- 工作目录专项 minios.elf，2089896 字节，SHA256 da0c4fced3612f4bab3fccafeef7a481fb149e017ba96866c90398751ebc6f98
- 工作目录专项 system.img，272576 字节，SHA256 2cc855c21a33ec4303d9ead58b0ad6b85c6c84639406880087ab12f84b8d252b
- 工作目录专项 media.img，302640 字节，SHA256 80262db960b6767cae12b46a509f49f21ea7d9507dff5d0e8e7f3225be571a41

- 工作目录扩展前共用 ELF SHA256 3f53c7131e6419463edf7af09df1acc90792366282d7c116a89d8eb50b2cbd8e，基准镜像 SHA256 1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb
- 目录流专项 minios.elf，2089896 字节，SHA256 da0c4fced3612f4bab3fccafeef7a481fb149e017ba96866c90398751ebc6f98
- 目录流专项 system.img，272576 字节，SHA256 2cc855c21a33ec4303d9ead58b0ad6b85c6c84639406880087ab12f84b8d252b
- 目录流专项 media.img，302640 字节，SHA256 aeaa183f5be8b90fb07a4b585eccc40175788916d083bda2c255973446244e31

- 目录流扩展前共用 ELF SHA256 3f53c7131e6419463edf7af09df1acc90792366282d7c116a89d8eb50b2cbd8e，基准镜像 SHA256 1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb
- 文件属性专项 minios.elf，2089904 字节，SHA256 8f7795b34683a7cf0c81513593ff9595ae1248c3ff4a8dfcbb64a5cfd4aeb751
- 文件属性专项 system.img，272576 字节，SHA256 1212694a1e1228e475d8cb60f0bcce0d2b64b647a35ccf2bb99293f6dcb4e232
- 文件属性专项 media.img，298544 字节，SHA256 4b35c5d2de4d1996d1c4803ef149f0cc33f434513c1d66834b010496d81bb640

- 文件属性扩展前共用 ELF SHA256 3f53c7131e6419463edf7af09df1acc90792366282d7c116a89d8eb50b2cbd8e，基准镜像 SHA256 1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb
- 向量读写专项 minios.elf，2087208 字节，SHA256 1866cbfc3a50927c915e7fa26831d87a2f8820a350f12afdfb47eefaee35ca09
- 向量读写专项 system.img，272576 字节，SHA256 1212694a1e1228e475d8cb60f0bcce0d2b64b647a35ccf2bb99293f6dcb4e232
- 向量读写专项 media.img，298544 字节，SHA256 093418c87c95a1ca8bd90d79a5502c9142628c8cf542421b41cf936a5b25615f

- 向量读写扩展前共用 ELF SHA256 3f53c7131e6419463edf7af09df1acc90792366282d7c116a89d8eb50b2cbd8e，基准镜像 SHA256 1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb
- 定位读写专项 minios.elf，2084608 字节，SHA256 35566f236bb3467483d990015c7a0df96fe65e93ce4e2abb3e87c9b72cd0279f
- 定位读写专项 system.img，272576 字节，SHA256 1212694a1e1228e475d8cb60f0bcce0d2b64b647a35ccf2bb99293f6dcb4e232
- 定位读写专项 media.img，298544 字节，SHA256 d2b662f6abd55a4a5592a63d573a01f30d3fcdc0fdd28b59327fb76223471542

- 定位读写扩展前共用 ELF SHA256 3f53c7131e6419463edf7af09df1acc90792366282d7c116a89d8eb50b2cbd8e，基准镜像 SHA256 1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb
- 存储专项 minios.elf，2084608 字节，SHA256 718e778c22dba48a3c7392a6638109aa005d763119735cf5b7c0156497f88a78
- 存储专项 system.img，272576 字节，SHA256 1212694a1e1228e475d8cb60f0bcce0d2b64b647a35ccf2bb99293f6dcb4e232
- 存储专项 media.img，298544 字节，SHA256 f721db10e51633d38c005a333eb8e84598afa10256eac5744c8f53b815dac25b

- 存储扩展前共用 ELF SHA256 `3f53c7131e6419463edf7af09df1acc90792366282d7c116a89d8eb50b2cbd8e`，基准镜像 SHA256 `1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb`
- 描述符专项 minios.elf，2017752 字节，SHA256 `8b434fb4366273766f32de79fcaf3967d60b9b41cbc467d904d2d87bb5cf57bb`
- 描述符专项 system.img，272576 字节，SHA256 `cfdc610843ba11624cfc00f63b0b8e00b3187bd76c6b3fb35284cb396a272c40`
- 描述符专项 expanded.img，1171596 字节，SHA256 `bb11cbab0d60ae02bdb3876388dd9c639fe14bcbc36f95458b05a37cb893f0e0`
- 描述符专项 ipc.elf，41680 字节，SHA256 `764e555ea41a3e2a5be8d90633757927d89da4a415ba9a9f20ab401b2bc4d631`

- 描述符扩展前共用 ELF SHA256 `a8bac6cf7cb14dc748d963aeac4d12eecdf4aec38fdf639e5957c79a2d5b06cb`，基准镜像 SHA256 `1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb`
- 资源专项 minios.elf，2017000 字节，SHA256 `c9a8f8dd0e7cfc03f7818a385be69b41bb7d819ac6be8a8ee937201beb697b97`
- 资源专项 expanded.img，1166604 字节，SHA256 `fcb852e3b8596644fc98d9060f29afd8e96a3c8da98b31cdbd9b3846265b8f75`
- 资源专项 ipc.elf，36784 字节，SHA256 `f872e987b6060aea54949a845f91ad8666c12e8b639ceae69263996a5d9c6b69`

- 资源限制扩展前共用 ELF SHA256 `baadf53f7f57015fea7faf65919a57a58071b8a04484575e9b2357078a4618b8`，基准镜像 SHA256 `1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb`
- 超时专项 minios.elf，1962032 字节，SHA256 `1a0a85d1a135e70c89fc2486f7bac05351a68d282d31a088f3ee8d7f448dd487`
- 超时专项 expanded.img，1156356 字节，SHA256 `d33bf34a919759d4f0c597062ebd0bcdea0e72eec9690eb3e7653b5c062f47f6`
- 超时专项 net-posix.elf，70584 字节，SHA256 `8f8255cb814cb53cbf730ab943a7b49934ba4c09037cd27649fc37a136fdf37c`

- 套接字超时扩展前共用 ELF SHA256 `f88fcac82b4d8122ffb6ac92a5883101afba108f426dd4ae4d794056e1bdca36`，基准镜像 SHA256 `1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb`
- 整帧接收专项 minios.elf，1954168 字节，SHA256 `900aa3e119b484655254b440496628539c68da15382b7f2a81d7eecb594941a9`
- 整帧接收专项 expanded.img，1151756 字节，SHA256 `f78b320ead75ed7b8e82a47a695a6d3d1c2b6414cb2c6f3cecc5ca57c64a7ef3`
- 整帧接收专项 net-posix.elf，66072 字节，SHA256 `726dbef90392e2024cce9c195a2d2ce550901b920c072f5268b6533b99bd24c7`

- 整帧接收扩展前共用 ELF SHA256 `22dafec3edac3bbfb4df04a22b9d5fc6af178544ca8a1029d519d376e3fd5d62`，基准镜像 SHA256 `1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb`
- 双栈专项 minios.elf，1945976 字节，SHA256 `88ae3770573295135749938b02baa10e4087d01814f46793a7ecd0e76c2a4be9`
- 双栈专项 expanded.img，1131460 字节，SHA256 `b819da2c40341c3b7dccc27035b617583aa3d1548bfc8e8f9ab791784a74f4b8`
- 双栈专项 net-posix.elf，45944 字节，SHA256 `326d903dcecfe2cc8ccc19e671638a99e2fc01a39943f6b706013a90fb27c571`

- 双栈扩展前共用 ELF SHA256 `22dafec3edac3bbfb4df04a22b9d5fc6af178544ca8a1029d519d376e3fd5d62`，基准镜像 SHA256 `1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb`
- 网络专项 minios.elf，1945672 字节，SHA256 `a93a6df3606f2d2b29d4a99a2791b54746ce4d025157890f8cd8e265eb40ac1e`
- 网络专项 expanded.img，1233804 字节，SHA256 `47a26f696872f63274a59a8c8fbd397bdef10e0d01d9a5ec932f5a2e1c15948c`
- 网络专项 net-posix.elf，37552 字节，SHA256 `b338ceb074a2356d624b8c3f91ddfb58364145cc92e5437c811fba36962a4d33`

- IPC 扩展时共用 ELF SHA256 `091a8cce8a1a60a638f5a1ff2b3641f6654d3871dda44d3454f3777ec1acffaa`，基准镜像 SHA256 `1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb`
- IPC 专项 minios.elf，1934048 字节，SHA256 `a5ab1e52a82b38dbe5617a0f4bafa4d968cf7821df862cfee398d4dd5665c1f7`
- IPC 专项 expanded.img，1172924 字节，SHA256 `04bd9583651b6f9f2284b50eb4f9b73c8d01e696958d04afd58155a896a5fc3d`
- IPC 专项 ipc.elf，31368 字节，SHA256 `dc1ab93adfb0b4b11bca777a6c1b2a122013bf3f50546d5179b04a657c0dea09`

- 程序启动专项 minios.elf，1919024 字节，SHA256 `ec1ec2191304ec1ce2851d472c74a600c360fa59b42b00f440690e96fdeaa9bf`
- 程序启动专项 expanded.img，1136348 字节，SHA256 `961ea658da442f9755a86f0828ecb1f986172c348f5ab8b30849d0e03c1f2295`
- 程序启动专项 launch.elf，25640 字节，SHA256 `adbd56fda4ee5a0a783893016703ce28d22b16ddb1bb624f5bcbb06e0369cd51`

- 原生 pthread 专项 minios.elf，1918440 字节，SHA256 `eb24e53ac33d59a317c53031d62a1e542ec55ed9614d88004f1879020a3fdedd`
- 原生 pthread 专项 expanded.img，1100780 字节，SHA256 `6c84584301f221397478b970a476e24b215207fda6c27cbbab39622c40f82efb`
- 原生 pthread 专项 pthread-group.elf，32952 字节，SHA256 `7bc10c21fa93a80127327de45d419486427220c77f8bf1cafd98f7f74d55b4ea`

以下含历史专项文件。

- 解释器专项 python.elf，3872792 字节，SHA256 `613be977682dd621794bb2c51db2fea875521ab38bd7b6c956c6c9a5ce716608`
- 解释器专项 minios.elf，1918264 字节，SHA256 `b44d6a2a739b14c34f1c37b95dbcae1f981546ad4619b467076ad8343a8195d0`
- 解释器专项 interpreter.img，4209912 字节，SHA256 `c090587afd9ef221d312d671921711f505449ccc862b0425c872c8a909f07887`
- 常规专项 ipv6-test.elf，14896 字节，SHA256 `52c4652a8d77f1766e33503bf1149a88ad9e655261d43ce34612ecd8e62f8c2f`
- 常规专项 cancel-test.elf，27480 字节，SHA256 `372f80be4aec3ba0179b9c90d324ac6e332569d49304485c1cd70db3b2adf487`
- 常规专项 minios.elf，1918080 字节，SHA256 `a70beda3b2db9ba76672c8d1689a2ab3b9f99f512de8d6b312417576dbf482b3`
- 常规专项 expanded.img，1037220 字节，SHA256 `671178af29efc8c9e0e43713ebde0ce5c2dd43ba2fa62ffcc46750ba4671b6d9`
- 挂载专项 minios.elf SHA256 `d08e7616d52464090166a17d3389a3024f9e210451c889152043bae448d2316b`
- 挂载专项 mount-test.elf SHA256 `0c9adab2a6052e1a80bbcb3a740eb73adb2e278f713573d1ef59a8d9e07ff1a1`
- 基准镜像 SHA256 `1bfc38af2c13874df2c4e5ae5242cd44d619b7ddf1773fe1019a73067231bdcb`
- IPC 扩展前共用 ELF SHA256 `78285c31b5cfa409b9a2f1a2929f6035cc1750e996a28ba3d2c582657b06843a`
- 设备专项 minios.elf SHA256 `8b42a4d43f286ff5cdeac50ff17611c2b35989bb4b9899cd0d8284fc9d6ba407`
- 设备专项 block-queues.elf SHA256 `69788909ce16cafa9ab4159d7c93a52974636313e80c775ba9630df2b8fffa33`
- 设备专项 expanded.img SHA256 `29c3c7f1cebea9e13c8e60b13cd40a0cf0a74758b6d89386ceabcb1f4a6f4b8c`
