# MiniOS 原生 POSIX 接口与已知缺口

## 长期验收目标

九架构完整构建以 POSIX.1-2024 为基准，逐项核对标准必选要求和已声明支持的选项。各架构的配置、测试程序、结果和遗留限制都需要可复测记录。关闭模块的精简构建单独列出能力范围。

| 验收范围 | 完成依据 | 当前证据 |
|---|---|---|
| 头文件、类型和接口 | 各架构的声明、类型、常量、宏与链接行为逐项验证 | [独立包含](#头文件独立编译)和部分签名、布局已检验，特性宏和接口语义仍需系统检查 |
| 系统接口和运行库 | 正常路径、错误码、边界条件与副作用符合要求 | AArch64 子集测试及九架构共享用例 |
| 进程、线程和信号 | 共享状态、阻塞、中断、取消与回收通过适用用例 | 部分行为已验证，跨架构覆盖不全 |
| Shell 和实用程序 | 语法、选项、输入输出和退出状态通过标准行为用例 | 九架构已验证[命令行子集](#系统标识与命令行)、状态、管道与重定向。复合命令、展开及工具选项仍待逐项验收 |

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

## C 线程与断言

完整配置的九个目标均增加 27 个标准索引同名入口。[线程头文件](user/include/threads.h)和[断言头文件](user/include/assert.h)由不同的编译开关控制。[C17 原型检查](../../benchmark/minios/thread-headers.h)覆盖新增函数的参数及返回类型。线程测试分别用真正的 C17 翻译单元和 C++20 程序访问各自的线程局部变量。

| 标准要求 | 已测行为 | 保留的差距 |
|---|---|---|
| [线程创建](https://pubs.opengroup.org/onlinepubs/9799919799/functions/thrd_create.html)、[退出](https://pubs.opengroup.org/onlinepubs/9799919799/functions/thrd_exit.html)与[收集](https://pubs.opengroup.org/onlinepubs/9799919799/functions/thrd_join.html) | [生命周期程序](../../benchmark/minios/thread-cthread.cc)验证线程 ID 发布、信号掩码、初始待处理信号、独立语言环境、正负整数边界、显式退出、空结果指针、分离和最后一个线程退出时的进程状态。限制线程数或栈大小后创建失败，解除后可重新创建 | 未验证浮点环境继承、所有创建失败原因、全部退出清理和分离回收交错。八个前台目标仍有固定用户地址窗口限制 |
| [一次初始化](https://pubs.opengroup.org/onlinepubs/9799919799/functions/call_once.html)、[互斥量](https://pubs.opengroup.org/onlinepubs/9799919799/functions/mtx_init.html)与[条件变量](https://pubs.opengroup.org/onlinepubs/9799919799/functions/cnd_wait.html) | [同步程序](../../benchmark/minios/thread-cwait.cc)验证四种互斥量配置、竞争返回忙、过期期限、超时重新持锁、单唤醒、广播及并发发布。初始化线程中途退出后可重试 | 取消、信号与期限同时到达时的顺序，罕见资源不足和实机弱内存序仍需专项验证 |
| [线程局部存储](https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/threads.h.html) | [局部变量程序](../../benchmark/minios/thread-tlocal.cc)检查初始值、零初始化、64 和 256 字节对齐、扩容后地址稳定、栈复用和退出析构。两类线程共享键表，已验证 128 个键耗尽、回收与四轮析构重绑 | 当前使用 Clang 的 `-femulated-tls`。未验证非平凡 C++ 对象的动态构造与析构、异步信号处理器重入和动态库卸载。编译器取址接口没有错误返回通道，首次分配或扩容失败时以 127 结束进程 |
| [日历时间](https://pubs.opengroup.org/onlinepubs/9799919799/functions/timespec_get.html)与[休眠](https://pubs.opengroup.org/onlinepubs/9799919799/functions/thrd_sleep.html) | 检查 `TIME_UTC`、错误时间基准、非法纳秒、睡眠时长和 `EINTR`。相对休眠的请求与余量允许共用一个地址，绝对休眠被打断不写余量 | 实时时钟跳变、32 位秒数溢出和长时间睡眠边界仍待验证 |
| [断言](https://pubs.opengroup.org/onlinepubs/9799919799/functions/assert.html)与[异常终止](https://pubs.opengroup.org/onlinepubs/9799919799/functions/abort.html) | [子进程程序](../../benchmark/minios/thread-assertion.cc)验证重含头文件时的 `NDEBUG` 切换、表达式求值次数、完整诊断、标准错误被关闭、屏蔽和忽略信号、处理器返回后父进程观察到的 `SIGABRT` | 尚未验证多线程并发变更信号处置、长诊断与非阻塞通道、满管道等极端条件 |

这次修复了[前台休眠入口](user/foreground-posix.cc)丢弃余量指针的问题。八个前台目标通过[调度器](process/foreground.cc)共用相对休眠调用，复用互斥等待状态已有的输出地址。在运行信号处理器之前按单调时钟计算剩余纳秒。原有调用号和绝对时间路径保留。

```sh
python3 ../../benchmark/minios/sdk-parity.py --check-c-threads
python3 ../../benchmark/minios/locale-profiles.py --threads --repeat 2
for program in cthread cwait tlocal assertion
do
    python3 ../../benchmark/minios/thread-life.py --program "$program" --repeat 5
done
```

[样本和复现记录](../../benchmark/minios/c-thread-samples.txt)分别列出完整构建、裁剪与恢复结果。首轮综合回归有 7 次失败，最终单独执行的完整矩阵通过 3,675/3,675 次。尚不能排除宿主高负载下的间歇性问题，详见[回归范围](STATUS.md#c-线程与断言)。关闭 `runtime.c_threads` 移除 26 个入口并在编译命令中定义 `__STDC_NO_THREADS__=1`，保留 pthread 接口。关闭 `runtime.assertions` 移除 `abort` 和启用状态的 `assert`。关闭 `runtime.stdio` 可继续使用上述两组接口。本次未扩大 Shell 语法和实用程序的标准符合性范围。

## 宽字符流与内存流

九个目标的完整配置均增加 13 个标准索引同名入口。[公开签名测试](../../benchmark/minios/thread-headers.h)检查 C17 声明。[SDK 检查](../../benchmark/minios/sdk-parity.py)核对 `wide_io`、`memstream`、`stdio` 分别关闭和恢复时的导出差集、C17 与 C++20 头文件可见名称以及三条标准流宏。两项新开关均依赖 `stdio`，仅 `open_wmemstream` 同时依赖两项新开关。宽字符串和分类可单独关闭。

| 范围与规范 | 已测行为 | 仍需注意 |
|---|---|---|
| [fwide](https://pubs.opengroup.org/onlinepubs/9799919799/functions/fwide.html)、[fgetwc](https://pubs.opengroup.org/onlinepubs/9799919799/functions/fgetwc.html) 与 [fputwc](https://pubs.opengroup.org/onlinepubs/9799919799/functions/fputwc.html) | [宽字符流测试](../../benchmark/minios/thread-wideio.cc)覆盖定向、重新打开、编码捕获、标准流重定向、行与单字符读写、空字符、EOF、EILSEQ、EBADF、非阻塞半字符与取消后的锁回收 | 仅验证 POSIX 单字节和可选的 UTF-8。尚未验证所有编码错误与中断顺序 |
| [ungetwc](https://pubs.opengroup.org/onlinepubs/9799919799/functions/ungetwc.html)、[fgetpos](https://pubs.opengroup.org/onlinepubs/9799919799/functions/fgetpos.html) | 保存、恢复偏移和解码状态。成功刷新缓冲管道后丢弃回推的宽字符，保留已预读但未返回的字节 | 保证一个宽字符回推。位置对象扩大，调用方和库需要一起重新编译 |
| [fmemopen](https://pubs.opengroup.org/onlinepubs/9799919799/functions/fmemopen.html) | [固定与增长缓冲区测试](../../benchmark/minios/thread-memoryio.cc)覆盖借用和内部申请、只读保护、截断、追加、更新、嵌入零、容量边界和 ENOSPC | 二进制标记与文本模式相同。长度为零或空缓冲指针搭配非更新模式时返回 EINVAL |
| [open_memstream 与 open_wmemstream](https://pubs.opengroup.org/onlinepubs/9799919799/functions/open_memstream.html) | 成功刷新或关闭时更新地址和有效前缀长度，按字节或宽字符计数。前跳后写入时补零，SEEK_END 相对最长已写长度。[并发测试](../../benchmark/minios/thread-widemem.cc)覆盖三个写线程和全局刷新。另测 EOVERFLOW、ENOMEM 后恢复和 fileno 的 EBADF | 仅内存流申请额外存储。继续写入可能重新分配结果。关闭后调用者释放最终缓冲区。进程级流数上限及 EMFILE 路径仍待实现和验收 |

[原始记录](../../benchmark/minios/stream-samples.txt)覆盖 25 种架构与核数组合、5 个程序各 5 轮共 625 次，另有 252 次单核裁剪和恢复验证。最初 ARMv7 Thumb、AArch64 与 MIPS 在缓冲管道刷新后仍读到回推字符，修复后通过。[独立存储模型](../../benchmark/minios/stream-model.cc)在宿主上检查 65,536 个定位、写入与发布步骤，分别让预留扩容和精确扩容失败再重试。模型跳过注册表，线程锁、实际刷新与关闭通过目标程序另测。

```sh
for name in wideio memoryio widemem utfout utfscan
do
    python3 ../../benchmark/minios/thread-life.py --program "$name" --repeat 5 || exit 1
done
python3 ../../benchmark/minios/locale-profiles.py --streams --repeat 2
python3 ../../benchmark/minios/sdk-parity.py --check-streams
PYTHONPATH=../../benchmark/minios python3 -c 'import tempfile, smoke
with tempfile.TemporaryDirectory() as root:
    smoke.check_memory_streams(root)'
```

[九目标回归](../../benchmark/minios/stream-samples.txt)还保留了原生多核迁移、远端故障和 AArch64 异步回写的首轮异常。[整机测试](../../benchmark/minios/smoke.py)现等待磁盘可识别的有效提交再验证重启。该用例只验证特定快照卷的共享映射更新和私有映射隔离。完整映射、同步和持久化语义仍未覆盖。

## 语言环境与宽字符

九个目标共用同一套原生 C++20 实现。完整构建增加 122 个标准索引同名入口。[C17 签名](../../benchmark/minios/thread-headers.h)覆盖这批函数的类型。独立包含检查还会用 C++20 编译五个新增公开头文件。接口名称、签名和下列行为分别统计。

| 范围 | 通过的检查 | 仍开放 |
|---|---|---|
| [locale.h](user/include/locale.h) 与 [语言环境对象](user/locale.cc) | 7 个入口。C 与 POSIX 同义，按 LC_ALL、单项环境变量、LANG、默认 C 的顺序解析空名称。混合类别快照恢复、复制后独立释放、无效掩码 EINVAL、未知名称 ENOENT 和失败回滚。三个线程共用只读对象且各自保留未完成的序列。八个前台目标还验证分配失败 ENOMEM 及释放重试 | AArch64 同等内存耗尽，进程派生后的显式选择、环境变量并发修改及完整的区域数据 |
| [langinfo.h](user/include/langinfo.h) 与 [字节操作](user/locale-byte.cc) | 2 个信息查询入口及 19 个显式区域入口。核对编码、星期、月份、小数点、未知项、字符分类、比较、变换和错误消息 | 其余选择项的值、其他语言的时间、货币、排序和消息目录 |
| [uchar.h](user/include/uchar.h)、[wchar.h](user/include/wchar.h)、[stdlib.h](user/include/stdlib.h) | [19 个字符转换入口](user/multibyte.cc)。C 环境的全部字节、空字符、截断后续读、独立隐式状态、UTF-16 代理对、非法序列 EILSEQ、查询长度不移动输入、输出不足时保留下一字符 | 完整的并发取消和所有错误状态组合。宿主穷举不代替每个 ABI 的运行测试 |
| [wctype.h](user/include/wctype.h) 和 [宽字符串](user/wide.cc) | 36 个分类与转换入口、39 个内存和字符串等入口。全部字节逐项对比分类，另测 WEOF、类名、映射、重叠复制、零填充、精确容量、截断、交错分词、整数溢出和部分终端列宽 | UTF-8 扩展分类、大小写和列宽只覆盖部分范围。宽格式输入输出、宽字符串浮点转换、wcsftime 仍缺失 |
| [字节格式输出](user/format.cc) 和 [输入](user/scanf.cc) | `%lc`、`%ls` 输出精度只保留完整字符，字段宽度按字节。输入宽度按字符，`%n` 仍按字节。`%l[` 以码点匹配含汉字的范围与否定集合，非匹配的四字节字符可从无缓冲管道完整读回。非法或不完整输入检查 EILSEQ 和分配回收 | 复杂排序元素、全部取消时序、其他编码及宽流定向 |

单独对照 [Issue 8 的 wchar.h 声明](https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/wchar.h.html)，76 个函数名中已有 60 个。其余 16 个包括 12 个宽格式化入口、3 个浮点转换入口和 `wcsftime`。这里只按头文件列名，不判定选项归属。

[字符集定义](https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/V1_chap06.html)要求 POSIX 环境接受全部单字节值。MiniOS 的 C 环境采用字节到同值宽字符的映射，高位字节不额外归为字母。`C.UTF-8` 是可裁剪扩展，数字和排序仍沿用 C 规则。行为依据包括 [setlocale](https://pubs.opengroup.org/onlinepubs/9799919799/functions/setlocale.html)、[newlocale](https://pubs.opengroup.org/onlinepubs/9799919799/functions/newlocale.html)、[mbrtowc](https://pubs.opengroup.org/onlinepubs/9799919799/functions/mbrtowc.html)、[mbrtoc16](https://pubs.opengroup.org/onlinepubs/9799919799/functions/mbrtoc16.html) 和 [fscanf](https://pubs.opengroup.org/onlinepubs/9799919799/functions/fscanf.html)。

[专项样本](../../benchmark/minios/locale-samples.txt)包含完整构建 25 种核数组合、5 个程序各 5 轮共 625 次通过。九个目标单核分别裁掉一个模块并恢复默认，在保留的接口上通过 396 次运行。五个开关逐个关闭与恢复，共核对 90 次导出集合。最先出现的相邻汉字误匹配在 MIPS 和 AArch64 回归中均已修复。[宿主枚举](../../benchmark/minios/character-model.cc)覆盖 1,112,064 个有效标量、每个输入切分点、UTF-16 往返和 65,536 个两字节前缀。启用未定义行为检查器及堆保护后通过。

```sh
for name in locale codec wide utfout utfscan
do
    python3 ../../benchmark/minios/thread-life.py --program "$name" --repeat 5 || exit 1
done
python3 ../../benchmark/minios/locale-profiles.py --repeat 2
python3 ../../benchmark/minios/sdk-parity.py --check-locale --group-missing
```

## 整数和格式化输入

适用于 ARMv6、ARMv7、Thumb、AArch64、x86、x64、MIPS 双端序和 RV64 的完整原生 SDK。四个运行库选项的移除规则见[编译配置](README.md#整数和格式化输入)。实现依据 [inttypes.h](https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/inttypes.h.html)、[商与余数](https://pubs.opengroup.org/onlinepubs/9799919799/functions/div.html)、[最大宽度转换](https://pubs.opengroup.org/onlinepubs/9799919799/functions/strtoimax.html)、[宽字符串转换](https://pubs.opengroup.org/onlinepubs/9799919799/functions/wcstoimax.html)、[格式化输入](https://pubs.opengroup.org/onlinepubs/9799919799/functions/fscanf.html)和[浮点数语法](https://pubs.opengroup.org/onlinepubs/9799919799/functions/strtod.html)。仅验证表列范围。

| 入口或类型 | 已验证的行为 | 仍待验证或实现 |
|---|---|---|
| [div_t、ldiv_t、lldiv_t](user/include/stdlib.h) 与 [imaxdiv_t](user/include/inttypes.h) | C17 调用签名和 C++20 实际结构返回。abs、labs、llabs、imaxabs、div、ldiv、lldiv、imaxdiv 的正负数、边界、截断方向、余数符号及还原等式 | 只测试操作数和结果有定义的范围，除数为零和有符号结果不可表示不计入 |
| [strtoimax、strtoumax、wcstoimax、wcstoumax](user/inttypes.cc) | 自动进制、2 至 36 进制、正负号、首个未消费字符、失败返回、EINVAL、溢出继续消费与 ERANGE、线程隔离、宽字符高位不截断 | C locale 之外的空白分类与本地化数字待实现 |
| [PRI 和 SCN 格式宏](user/include/inttypes.h) | 14 组类型的 84 个输出与 70 个输入宏在九种 ABI 上接受 C17 和 C++20 格式类型检查。运行时另测定宽和最大宽度整数 | 154 个宏的每一种运行组合及宽字符流仍未穷尽 |
| [scanf、vscanf、fscanf、vfscanf、sscanf、vsscanf](user/scanf.cc) | 整数、指针、`%n`、位置参数、抑制赋值、字段宽度、扫描集、`%m` 动态分配与释放、嵌入零字节、前缀失败后位置、EOF、EAGAIN、EILSEQ、取消后重获流锁。八个前台目标另测 ENOMEM 与释放后重试 | AArch64 同等内存耗尽、全部取消时序、其他编码与复杂扫描集仍开放。普通扫描集按字节，UTF-8 宽扫描集按码点。首尾连字符为字面值 |
| [浮点输入](user/scan-float.cc) | 十进制和十六进制、宽度、无穷、NaN、负零、次正规数、半值舍入。ARM 32 位与 MIPS 的 long double 使用 binary64，PC 使用扩展精度，AArch64 和 RV64 使用 binary128 | 舍入为最近偶数。动态浮点环境、所有异常和范围条件尚未覆盖。当前仅提供扫描转换，独立的 strtof、strtod、strtold 接口仍缺失 |

[三个程序](../../benchmark/minios/thread-life.py)在 8 MiB 下覆盖 25 种架构与核数组合。ARMv6 单核，其余目标各 1、4、8 核。每个组合各执行五次，共 375 次通过。另在九架构单核关闭 `float_input` 各执行两次，18 次通过，浮点转换有输入时返回 ENOTSUP。宿主[独立对照](../../benchmark/minios/scan-model.cc)对 binary32 和 binary64 逐位比较与消费长度共 16,404 次通过。与未定义行为检查器联用及启用宿主堆保护选项时均通过。宿主地址检查器在空程序上也未完成初始化，该项未验证。[计时及复测记录](../../benchmark/minios/numbers-samples.txt)与[独立内核对照](../../benchmark/minios/kernel-comparison.md#整数和格式化输入)分开统计。

```sh
python3 ../../benchmark/minios/sdk-parity.py --index /path/to/functions.html \
    --header-index /path/to/head.html --group-missing --check-numbers
for program in numbers scan floating; do
    python3 ../../benchmark/minios/thread-life.py --program "$program" --repeat 5
done
python3 ../../benchmark/minios/module-check.py
```

使用板级配置复测精简输入时，在 `xmake.config.lua` 的副本中仅设置 `runtime.float_input = false`，其余字段保持默认。使用以下命令核对生效开关并运行同一个用户程序。

```sh
xmake minios --list-groups --modules=/path/to/scan-nofloat.lua
MODULE_CONFIG=/path/to/scan-nofloat.lua python3 ../../benchmark/minios/thread-life.py \
    --program scan --cores 1 --repeat 2
```

## 系统标识与命令行

适用于九架构完整构建。原八个目标与 RV64 共用 [C17 声明检查](../../benchmark/minios/thread-headers.h)、[C++20 行为测试](../../benchmark/minios/thread-identity.cc)及[串口命令测试](../../benchmark/minios/smoke.py)。原始数据见[接口与启动记录](../../benchmark/minios/identity-samples.txt)。这些用例验证下表列出的行为，未覆盖完整标准。

| 对照要求 | 已实现并测试的行为 | 范围与缺口 |
|---|---|---|
| [uname](https://pubs.opengroup.org/onlinepubs/9799919799/functions/uname.html) 与 [gethostname](https://pubs.opengroup.org/onlinepubs/9799919799/functions/gethostname.html) | 比对五个字段和目标机器名。检查并发、零长度、逐字节截断、完整终止符、只读边界的 EFAULT、写入失败无副作用和恢复 | 节点名固定为 minios。短缓冲区写满可用长度，放不下时不追加零。仅 AArch64 另有六字段兼容记录 |
| [libgen.h](https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/libgen.h.html) | XSI 路径函数使用可写字符串。测试空指针、空串、根、末尾斜线、连续分隔符和不解析点组件 | 双斜线根按单根处理。未验收所有地区设置 |
| [endian.h](https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/endian.h.html) | 预处理检查 BYTE_ORDER，直接检查三种宽度的字节表示及逆转换，包括大端 MIPS | 具体函数的检查不能替代头文件全部可见性要求 |
| [uname 命令](https://pubs.opengroup.org/onlinepubs/9799919799/utilities/uname.html)、[basename](https://pubs.opengroup.org/onlinepubs/9799919799/utilities/basename.html)、[dirname](https://pubs.opengroup.org/onlinepubs/9799919799/utilities/dirname.html) | 默认输出、固定字段顺序、选项组合与重复、选项结束标记、后缀删除与相等后缀保留、错误与退出状态 | 仍需完整的选项、诊断、地区设置和异常 I/O 组合验证 |
| Shell 和文件工具 | 八个前台目标共用 AArch64 的 Shell 与 18 个命令源码。覆盖独立启动、参数边界、管道、重定向、通配、非零状态、目录与文件操作和资源回收 | AArch64 独有的动态装载、容器及更完整的进程层级仍有差距。复合语法、命令替换、所有内建命令和作业控制未全面验收 |

用 `runtime.identity`、`runtime.libgen` 和 `runtime.endian` 分别裁剪接口。关闭 `commands.foreground_tools` 只影响前台目标的程序打包。关闭组或单项的配置不计入默认符合性通过数。以下命令在本目录执行，标准索引文件使用下文的两个来源。

```sh
python3 ../../benchmark/minios/sdk-parity.py --check-identity --header-index /path/to/head.html --index /path/to/functions.html --group-missing
python3 ../../benchmark/minios/thread-life.py --program identity --repeat 5
python3 ../../benchmark/minios/thread-life.py --program messages --repeat 5
python3 ../../benchmark/minios/module-check.py
python3 ../../benchmark/minios/smoke.py --timeout 45 --smp-scan 257
```

在 8 MiB 下，ARMv6 使用单核，其余目标使用 1、4 和 8 核。系统标识和消息队列各执行 125 次，检查通过。一次系统标识计时包含两次查询、两次路径分解、十二次转换及数据核验，25 组五轮中位值为 6094 至 17781 ns。消息队列测试曾报告状态 133，原因是新增的主机名选择器截断了 `_SC_MQ_OPEN_MAX` 到 `_SC_OPEN_MAX` 的共用分支。修正两套运行库并新增选择器回归后，两个上限均按描述符软限制返回。

前台用例先占满 16 个内存盘页，验证创建管道失败并回收，再释放文件并重试。固定页按虚拟页号绑定时，子映像只能与文件争用剩余页。改成可回收的程序页后，即使存在多个文件也能创建管道。连续命令曾在第 24 至 26 次成功后被旧看门狗终止。仅在读取真实控制台输入后续期，写输出和自发的伪终端流量不会续期。单任务从一次长定时改成十段计时，总预算仍为 50 ms。八个前台目标在打包镜像中各连续完成 64 次双进程管道，退出后均恢复 16 个可用页。整机测试另验死循环返回 124。

第一次综合测试中，850 个程序与拓扑组合有 28 个至少一轮失败。复测使用 `python3 ../../benchmark/minios/thread-life.py --repeat 3`，对每个程序复用同一份卷，每种拓扑单独启动模拟器。34 个程序 × 25 种配置 × 3 轮共 2550 次通过。长时间高负载、真实硬件和测试未覆盖的交错仍待验证。

## 进程资源与优先级

九个目标共用 [C++20 入口](user/resource.cc)和[优先级选择规则](process/priority.h)。按 Issue 8 的 [getrlimit、setrlimit](https://pubs.opengroup.org/onlinepubs/9799919799/functions/getrlimit.html)、[getpriority、setpriority](https://pubs.opengroup.org/onlinepubs/9799919799/functions/getpriority.html) 和 [nice](https://pubs.opengroup.org/onlinepubs/9799919799/functions/nice.html) 分别核对。优先级接口属于 XSI。`prlimit` 和部分资源编号属于系统扩展。

```sh
python3 ../../benchmark/minios/thread-life.py --program resources --repeat 5
MODULE_CONFIG=/path/to/all-off.lua python3 ../../benchmark/minios/thread-life.py --program resources --repeat 2
```

第二条使用 [配置模板](xmake.config.lua)中九组 `enabled` 全部改为 `false` 的副本，保留基础 VFS。两次都向测试卷单独加入同一个[原生程序](../../benchmark/minios/thread-resources.cc)。ARMv6 测单核，另外八个目标各测 1、4、8 核，均用 8 MiB。默认配置通过 125 次，全裁剪通过 50 次。关闭本地套接字、消息队列后，相应分支不参与验收。[测试与计时记录](../../benchmark/minios/resource-samples.txt)包含编译器、镜像和原始数据。

| 范围 | 已执行检查 | 尚待验证或实现 |
|---|---|---|
| 接口和交换 | [C17 签名](../../benchmark/minios/thread-headers.h)、C++20 类型、64 位软硬限制、16 类查询、同一地址交换、非法参数、写回失败及硬限制提升拒绝。跨进程修改 NOFILE 和 NICE，子进程退出后返回 ESRCH | 尚缺 getrusage。交换通过只覆盖读写限制值，不能证明各资源都按值执行 |
| 文件描述符 | 编号 1025、降低限制后保留已有描述符、原位 dup2、单槽和双槽失败、失败不创建文件、回收复用、sysconf 动态读回 | 仍需交叉验证所有设备的分配失败及传递路径 |
| 文件与内存 | 普通文件边界短写、pwrite、两种截断、忽略和默认 SIGXFSZ、私有映射的 AS 和 DATA、重复锁页计费和释放 | 尚缺所有持久介质、向量短写和共享空洞的组合验证。前台 RSS 按页预留，线程栈固定分配，未验证栈自动增长和溢出信号 |
| 并发与替换 | 两个线程各增量两次、任务及线程栈配额失败后恢复、实时优先级拒绝、实时信号消费、已取消名称的队列最后关闭、exec 栈不足回滚、成功替换后保留两级限制和 nice | 前台仍用运行看门狗，CPU 和 RTTIME 未按进程和实时线程分别执行，缺少 CORE 转储及 LOCKS 区间锁 |
| 进程选择 | 按 PID、组和当前用户选择。组查询返回最小 nice，组内拒绝时没有成员被部分修改。合法返回 -1 保留 errno，另测 EINVAL、ESRCH、EPERM、EACCES 和整数两端饱和 | 当前有效用户为 0。未验证多种长期负载下的调度权重或完整 XSI 一致性 |

首次启用程序替换检查时，x86 直接启动读取 argc 触发越界。修正 [i386 入口](arch/pc-common/user-entry.S)的栈预留后，x86 和 x64 在三种核数下各复测四轮通过。AArch64 在替换映像前也检查初始栈限制，拒绝后保留原程序。

## RISC-V

RV64 完整构建运行与其他前台目标相同的 [32 个用户程序](../../benchmark/minios/thread-life.py)。单核、四核和八核每个程序各执行五轮，共 480 次通过。其余五种核数各追加五次线程生命周期测试。覆盖线程同步及取消、进程派生与替换、匿名和具名共享内存、截断、锁页、信号、文件、终端、消息队列和本地套接字。另测硬浮点 ABI 拒绝、用户特权指令触发 SIGILL、跨核访问保护和故障后回收。关闭 PTY 后验证描述符多路复用，精简配置保留 PTY 后验证终端。详见[原始记录](../../benchmark/minios/riscv64-samples.txt)。

RV64 首次验收时，完整 SDK 在 452 个 AArch64 公开名中提供 417 个。当时差集含 9 个标准索引名。[最新差集](#八架构共同缺少的导出名)另行更新。C17 与 C++20 各有 44/86 个头文件可独立编译。原有 AArch64 专项和历史八目标数据保持各自范围。RV64 未验证完整 Shell、实用程序、动态链接和互联网传输。进程仍限直接子进程，硬件异常可以终止进程，尚不能通过用户处理器恢复同步故障。

在本目录复测，文件系统测试需要 e2fsprogs 和 FATtools。

```sh
python3 ../../benchmark/minios/smoke.py --timeout 45 riscv64
python3 ../../benchmark/minios/thread-life.py --repeat 5 riscv64
for n in 2 3 5 6 7
do
    python3 ../../benchmark/minios/thread-life.py --cores "$n" --program lifecycle --repeat 5 riscv64
done
python3 ../../benchmark/minios/media.py riscv64
```

## Shell 退出状态

对照 [POSIX Shell 特殊参数](https://pubs.opengroup.org/onlinepubs/9799919799/utilities/V3_chap02.html#tag_19_05_02) 和 [exit](https://pubs.opengroup.org/onlinepubs/9799919799/utilities/V3_chap02.html#exit)。[AArch64 测试](../../benchmark/minios/smoke.py)在交互式 Shell、脚本和 sh -c 验证初始状态、显式十进制退出码与无参数退出。$? 和 ${?} 展开上次管道的状态，双引号保留展开，单引号及转义美元符号保留原文。空行、注释行不改变状态。交互式测试中命令不存在返回 127，目标不可执行返回 126，打开重定向文件失败返回 1。超出 0 至 255 的操作数采用项目诊断策略，不作为标准要求计分。

在仓库根目录执行 python3 benchmark/minios/posix-conformance.py 可复测[单核和四核结果](../../benchmark/minios/kernel-comparison.md#shell-退出状态)。未覆盖 trap、复合命令、通用参数展开、带重定向或管道的 exit 内建命令及全部非交互错误路径。其余七架构尚无等效 Shell。

## 终端与伪终端

[原生接口](user/terminal.cc)和[行规程](process/terminal.cc)由八个目标共用。七个前台目标新增原来仅 AArch64 支持的 14 个入口，包括 `ioctl`。八个目标另增 `ttyname`、`ttyname_r`、`cfgetispeed`、`cfgetospeed`、`cfsetispeed`、`cfsetospeed`、`tcflow`、`tcgetwinsize`、`tcsetwinsize`。本轮没有增加 Shell 语法或实用程序。

| 对照条目 | 当前可复测的行为 | 留待验证或实现 |
|---|---|---|
| [termios.h](https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/termios.h.html) 与 [ttyname](https://pubs.opengroup.org/onlinepubs/9799919799/functions/ttyname.html) | [C17 检查](../../benchmark/minios/thread-headers.h)覆盖函数类型、控制字符索引和布局。可识别串口、主端和编号从端，短缓冲区返回 ERANGE，管道返回 ENOTTY。独立打开串口时不共享 O_NONBLOCK | 头文件名称空间及特性测试宏的全部组合 |
| [posix_openpt](https://pubs.opengroup.org/onlinepubs/9799919799/functions/posix_openpt.html)、[grantpt](https://pubs.opengroup.org/onlinepubs/9799919799/functions/grantpt.html) 与 [ptsname_r](https://pubs.opengroup.org/onlinepubs/9799919799/functions/ptsname.html) | 主端按需创建。从端权限从 0600 变为 0620，解锁后可打开。验证 CLOFORK、描述符耗尽回滚、最后关闭后的挂断与编号回收。名称查询直接返回错误号 | 权限只验证单用户模型。尚未验证异步信号与所有关闭顺序的组合 |
| [tcsetattr](https://pubs.opengroup.org/onlinepubs/9799919799/functions/tcsetattr.html) 与 [tcflow](https://pubs.opengroup.org/onlinepubs/9799919799/functions/tcflow.html) | 支持部分设置生效，不修改调用者副本。串口保留固定速率，PTY 记录独立输入输出速率。仅请求不支持的改动时返回 EINVAL 并保留待处理输入。验证规范行边界、擦除、EOF、OCRNL 与 ONLCR、超时、向量读取失败回滚、读取消、停止和恢复写入、VSTART 与 VSTOP | 尚缺 [tcsendbreak](https://pubs.opengroup.org/onlinepubs/9799919799/functions/tcsendbreak.html)、硬件变速、B0 调制解调器控制、奇偶校验、自动 IXOFF 和输出延时。尚未完整验证暂停期间的回显、硬件队列与并发取消 |
| [tcgetsid](https://pubs.opengroup.org/onlinepubs/9799919799/functions/tcgetsid.html)、[tcsetpgrp](https://pubs.opengroup.org/onlinepubs/9799919799/functions/tcsetpgrp.html) 与 [tcsetwinsize](https://pubs.opengroup.org/onlinepubs/9799919799/functions/tcsetwinsize.html) | 控制终端按会话查找。主端可用 TIOCGSID 查询对端，不能用作调用者的控制终端。验证后台改窗口收到 SIGTTOU，恢复后移交前台组，后台读收到 SIGTTIN，屏蔽时返回 EIO。窗口尺寸改变通知一次，输入中断交给前台进程组 | 七个前台目标仅覆盖初始进程与直接子进程，嵌套进程组和全部孤儿组转换仍待验证 |

从本目录运行下列命令。[C++20 专项](../../benchmark/minios/thread-terminal.cc)使用 8 MiB，ARMv6 测单核，其余七个目标各测单核、四核和八核。[耗尽测试](../../benchmark/minios/thread-reserve.cc)在 ARMv6 的仅 PTY 配置与 AArch64 的完整配置中检查主端和从端分配失败、重试、数据内容及回收。[测试记录](../../benchmark/minios/terminal-samples.txt)保留各项原始结果和早期失败。

```sh
python3 ../../benchmark/minios/sdk-parity.py --check-pty --group-missing
python3 ../../benchmark/minios/thread-life.py --program terminal --repeat 5
python3 ../../benchmark/minios/adaptive-memory.py
```

`io.pty` 关闭时同时移除 `posix_openpt`、`grantpt`、`unlockpt`、`ptsname`、`ptsname_r` 和依赖 PTY 的桌面。标准内存配置仍有串口行规程。ARMv6 默认小内存配置保留原始串口，不能按完整终端功能计分。

## 本地套接字

八个目标通过 `io.local_sockets` 共用[用户入口](user/socket.cc)和[本地传输](net/local-socket.cc)。对照 [Issue 8 套接字头文件](https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/sys_socket.h.html)、[socketpair](https://pubs.opengroup.org/onlinepubs/9799919799/functions/socketpair.html)、[accept](https://pubs.opengroup.org/onlinepubs/9799919799/functions/accept.html) 和 [recvmsg](https://pubs.opengroup.org/onlinepubs/9799919799/functions/recvmsg.html)，将接口存在、类型和行为分别核对。

| 范围 | 八架构证据 |
|---|---|
| [C17 头文件检查](../../benchmark/minios/thread-headers.h) | 18 个函数指针签名，`sockaddr_storage` 容量、对齐和地址族偏移，`linger` 的时长类型，创建标志互斥，控制消息常量表达式。`msg_iovlen` 为 int，`msg_controllen` 与 `cmsg_len` 为 socklen_t。64 位保留原始控制头和消息头布局 |
| socket、socketpair、shutdown | 流、数据报和有序报文的无名端点，非阻塞、半关闭、EOF、MSG_NOSIGNAL 抑制信号及 EPIPE。子进程无法使用标记 SOCK_CLOFORK 的两端。仅余一个描述符槽时 EMFILE，调用方数组保持原值且该槽可立即重用 |
| bind、listen、connect、accept、accept4、getsockname、getpeername | 流与有序报文的路径监听，stat 套接字类型、空队列 EAGAIN、错误地址长度指针 EFAULT 后原连接仍可接受、原子标志及普通 accept 的独立标志、名称长度、残留节点拒绝连接和删除后重绑 |
| send、recv、sendto、recvfrom | 连接两端的数据和返回值、文件向量读写、poll 和 select、预读、截断、空报文、无效缓冲区重试、分段 MSG_WAITALL 和超时后的部分接收、阻塞接收取消与复用。sendto 和 recvfrom 仅在已连接的端点上测试空地址 |
| [sendmsg、recvmsg](net/local-message.cc) | 子进程在 fork 后创建管道并发送读端，退出后父进程仍能读到原数据。验证无效附件 EBADF、无效接收控制区 EFAULT 后重试、MSG_CTRUNC、MSG_CMSG_CLOEXEC 和 MSG_CMSG_CLOFORK、CMSG_NXTHDR 空起点与末尾、负向量计数及有序报文结束标记 |
| getsockopt、setsockopt | SO_TYPE、SO_DOMAIN、SO_PROTOCOL、监听前后的 SO_ACCEPTCONN、别名共享 SO_RCVTIMEO、超时 EAGAIN 和未知选项 ENOPROTOOPT |

[同一 C++20 用例](../../benchmark/minios/thread-sockets.cc)在 8 MiB 下覆盖 22 种架构和核心数组合，每种五次。AArch64 的[网络用例](../../benchmark/minios/net-posix.cc)另测 IPv4 TCP 的 accept4、继承标志与无效标志回滚，以及 IPv4 和 IPv6 UDP 选项。详见[原始结果](../../benchmark/minios/socket-samples.txt)及[独立性能对照](../../benchmark/minios/kernel-comparison.md#本地套接字)。

```sh
python3 ../../benchmark/minios/thread-life.py --program sockets --repeat 5
python3 ../../benchmark/minios/sdk-parity.py --check-local-sockets --check-network --group-missing
python3 ../../benchmark/minios/posix-conformance.py
python3 ../../benchmark/minios/module-check.py
```

[低内存用例](../../benchmark/minios/thread-budget.cc)在 ARMv6 仅启用 `io.local_sockets` 的裁剪配置上逐页耗尽内存。验证 socketpair 返回 ENOMEM 后输出保持不变，释放一页后能建立连接。进一步扩展接收队列失败时原字节仍可预读，再释放一页后可原序读回全部 161 个字节。关闭后重新耗尽内存得到相同页数，继续验证线程创建失败、重试、回收。用 `python3 ../../benchmark/minios/adaptive-memory.py` 复测。192 KiB 和 200 KiB 各执行十次，完整套接字专项另用 8 MiB。测试会同时构建内核与程序，核对分派目标文件中的本地套接字入口，避免切换配置时混入旧内核。

当前仅支持无名数据报对。路径数据报、抽象地址、传递本地套接字本身、带外数据和 SO_LINGER 等选项的运行语义仍有缺口。控制数据最多传递 253 个描述符。新增常量和结构声明不代表所有选项可用。七个前台目标使用 RAM 文件系统和 64 字节路径缓冲区，仍无 IPv4、IPv6 传输及 `minios_sendfileto`。未逐项验证多等待者竞争、信号与超时竞态、所有地址截断规则、完整报文分段和全部取消点。Shell 与实用程序本轮仅回归已有的 AArch64 子集。

## 优先级消息队列

八架构完整构建共用 [C++20 用户入口](user/mqueue.cc)和[内核队列](process/message-queue.cc)。`io.mqueue` 默认开启，可独立关闭。关闭时静态库移除十个入口，专项按配置排除。[裁剪测试](../../benchmark/minios/thread-mux.cc)验证关闭后的两个上限查询均返回 -1 且保留 errno。单独关闭 io.select 时，队列专项保留 poll 路径并排除 select。两种配置分别在八架构单核通过 16 次。对照 Issue 8 的 [mq_open](https://pubs.opengroup.org/onlinepubs/9799919799/functions/mq_open.html)、[mq_send](https://pubs.opengroup.org/onlinepubs/9799919799/functions/mq_send.html)、[mq_receive](https://pubs.opengroup.org/onlinepubs/9799919799/functions/mq_receive.html) 和 [mq_notify](https://pubs.opengroup.org/onlinepubs/9799919799/functions/mq_notify.html) 检查下列行为。

| 范围 | 八架构已测行为 |
|---|---|
| 头文件与限制 | [C17 类型检查](../../benchmark/minios/thread-headers.h)覆盖十个签名、mq_attr 布局和最小限值。C++20 调用 sysconf 验证 _SC_MQ_PRIO_MAX 为 32768，_SC_MQ_OPEN_MAX 与进程描述符上限一致 |
| mq_open、mq_close、mq_unlink | 两个线程竞争独占创建，错误属性回滚，按所有者位限制重开，拒绝非队列描述符，删除后同名重建与旧队列互不影响。耗尽描述符返回 EMFILE，释放后可立即独占创建 |
| mq_getattr、mq_setattr | 独立打开的阻塞标志互不影响，复制描述符共享标志。旧属性输出地址错误时不改变标志，修改标志不改变容量 |
| mq_send、mq_receive | 优先级降序、同级先进先出、零长度和优先级边界，满与空时的 EAGAIN，方向错误 EBADF，长度错误 EMSGSIZE，拷贝失败 EFAULT 后仍可接收原消息。poll 和 select 观察空、部分占用与满队列 |
| mq_timedsend、mq_timedreceive | 立即可用时接受已过期的绝对时间，阻塞时检查纳秒字段和超时。另测阻塞发送与接收唤醒、信号中断 EINTR、延迟取消及其后续收发 |
| mq_notify | SIGEV_SIGNAL 和 SIGEV_NONE，重复注册 EBUSY，关闭注册描述符释放订阅，子进程发送后父进程收到 SI_MESGQ、发送者编号和载荷。空转非空时触发一次，已有阻塞接收者优先 |
| 内存回收 | 8 MiB 系统中连续发送 4080 字节消息直到 ENOMEM，核对队列长度，释放一个记录后重新发送，再排空并关闭 |

[专项程序](../../benchmark/minios/thread-messages.cc)以相同源码覆盖 22 种配置，每种执行五次。[原始结果](../../benchmark/minios/message-samples.txt)与[性能对照](../../benchmark/minios/kernel-comparison.md#优先级消息队列)分开记录。可在当前目录复测。

```sh
python3 ../../benchmark/minios/thread-life.py --program messages --repeat 5
python3 ../../benchmark/minios/sdk-parity.py --index /path/to/functions.html --check-mqueue --group-missing
```

当前名称限单组件和 63 字节，单条上限 4080 字节，每队列最多 65536 条，实际可用容量还受内存限制。SIGEV_THREAD 返回 ENOTSUP。未实现完整创建掩码及多用户权限处理。未验证多个等待者间的调度优先级、信号队列耗尽时的通知和全套中断重启语义。AArch64 之外未实现按进程的消息队列字节额度。以上限制继续保留，未声明整个消息传递选项符合标准。

## 符号链接

八架构默认开启 `storage.symlinks`。七个前台目标新增四个公开接口并在内存根和 tmpfs 中实现符号链接。AArch64 改为保存空目标，并修正已有文件名带尾随斜杠时的创建错误。共用的[用户字符串读取](kernel/user-text.h)按页核对映射，避免逐字节查询页表。各架构保留独立的内存访问和路径解析方式。

| 核对依据 | 已有行为证据 | 尚未验证或缺失 |
|---|---|---|
| [symlink、symlinkat](https://pubs.opengroup.org/onlinepubs/9799919799/functions/symlink.html) | 从 AT_FDCWD、目录描述符或绝对路径创建。原样保存空字符串、相对目标和 255 字节目标。四线程争用同名对象只有一个成功。EBADF、EEXIST、ELOOP、ENAMETOOLONG、ENOENT、ENOSPC、ENOTDIR 和 EROFS，耗尽后原名可重试 | O_SEARCH、搜索与写入权限、属主和时间戳更新。未注入底层 EIO，未验证字符集和 EILSEQ |
| [readlink、readlinkat](https://pubs.opengroup.org/onlinepubs/9799919799/functions/readlink.html) | 绝对路径忽略无效目录描述符，按可用字节截断，未追加终止符。验证 EBADF、非链接 EINVAL，跨页 EFAULT 时不写入前缀。空目标读取返回零，跟随返回 ENOENT | 访问时间、全部目录权限组合和大于 SSIZE_MAX 的缓冲区。零容量选择返回 EINVAL |
| [open 和 openat](https://pubs.opengroup.org/onlinepubs/9799919799/functions/open.html) | 普通创建跟随悬空链接，O_CREAT 与 O_EXCL 合用返回 EEXIST，O_NOFOLLOW 返回 ELOOP。链接目录用作路径前缀，从链接所在目录处理相对目标和上级目录 | 未覆盖所有创建标志、权限和挂载点交错。七架构路径缓冲区含终止符共 64 字节，AArch64 为 256 字节 |
| [limits.h](https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/limits.h.html) | [C17 编译](../../benchmark/minios/thread-headers.h)核对函数指针、SYMLINK_MAX 和 SYMLOOP_MAX。第 40 次替换成功，第 41 次返回 ELOOP。最后一段不跟随时仍可获取链接属性 | 目标存储长度和展开后路径长度分别受限。尚缺 pathconf 和 sysconf 查询的完整核对 |
| [原生目录、挂载与进程](../../benchmark/minios/thread-links.cc) | lstat、fstatat 和 DT_LNK 的节点号一致。子进程通过继承的描述符删除改名后的链接，目标保留。tmpfs 跨卷改名返回 EXDEV，卸载后原卷目标仍可访问 | 前台目标限根及一级内存目录。外置介质不能创建链接。仅 AArch64 验证[重启后读取空目标与普通链接](../../benchmark/minios/symlink-check.c) |

[逐次记录与复测](../../benchmark/minios/kernel-comparison.md#符号链接)区分完整构建、关闭 symlinks 和关闭 tmpfs。关闭 symlinks 移除四个静态库导出及创建、读取和替换路径。旧配置缺失该选项时默认开启，仍受 storage 总开关控制。仅关闭 tmpfs 时保留根上的链接。Shell 和实用程序未增加 ln 或 readlink 命令。

## 格式化输出

八架构默认构建在 `runtime.stdio` 下增加 12 个 [stdio.h](user/include/stdio.h) 入口。[C17 类型检查](../../benchmark/minios/thread-headers.h)覆盖普通和 va_list 签名。[八架构程序](../../benchmark/minios/thread-format.cc)检查内容、返回值、错误、资源不足和并发行为。对照规范见 [fprintf 系列](https://pubs.opengroup.org/onlinepubs/9799919799/functions/fprintf.html)和 [vfprintf 系列](https://pubs.opengroup.org/onlinepubs/9799919799/functions/vfprintf.html)。

| 目的地 | 普通与可变参数入口 | 已验证的行为 |
|---|---|---|
| 标准输出与文件流 | printf、vprintf、fprintf、vfprintf | 三个写入者，7 字节缓冲区跨记录刷新，读端写入失败后的 EBADF、流错误标志及重新加锁 |
| 借用的描述符 | dprintf、vdprintf | 写后保留所有权，关闭后写入有内容的请求返回 EBADF |
| 调用方的数组 | snprintf、vsnprintf、sprintf、vsprintf | 零容量计数、单字节缓冲、截断、嵌入零字节、终止符、%n 与返回长度 |
| 库分配的数组 | asprintf、vasprintf | 空结果、增长、失败释放、ENOMEM、重新申请和调用方释放 |

[格式解析器](user/format.cc)支持顺序参数、1 到 `NL_ARGMAX`（32）的编号参数、编号宽度和精度、整数长度修饰符、字节串、单个字符、指针与计数回写。已测重复使用、缺号和混用拒绝、动态负宽度与负精度、符号及补零。`snprintf` 依据完整输出长度返回计数，超过 INT_MAX 返回 EOVERFLOW。计数模式下的超大填充不会逐字节循环。格式非法时的拒绝是本实现的保护行为，未将标准未定义的输入计作符合性要求。

[浮点转换](user/format-float.cc)按 binary64 位模式展开十进制有效数字，采用最接近且中点取偶的舍入。覆盖 f、e、g、a 及大写，测试包含负零、最小正次正规数、最大有限值、无穷、NaN、进位和溢出到栈的参数。浮点小数点采用 C 规则。`%lc` 和 `%ls` 使用[当前线程的编码](#语言环境与宽字符)，无法表示的字符返回 EILSEQ。仅在 long double 与 binary64 精度相同的目标支持 `%L` 浮点格式，对其他精度返回 ENOTSUP。尚未完成扩展精度、其他舍入模式、区域分组、完整字符集和所有 I/O 取消路径验收。

AArch64 [printf 命令](user/programs/printf.cc)支持 d、i、u、o、x、X、c、s、b、百分号、反斜杠转义、位置参数和格式复用。已验证八进制和十六进制常量、引号字符值、缺省参数、`\c`、二进制管道、遇到非法数字仍输出已转换部分并继续处理、最终非零状态。按[实用程序规范](https://pubs.opengroup.org/onlinepubs/9799919799/utilities/printf.html)单独跟踪，命令未实现可选浮点操作数，仍缺完整选项与非 C 区域验证。其余七架构没有相同的 Shell 执行环境。关闭 `commands.printf` 或 `commands.utilities` 可独立移除命令，关闭 `runtime.stdio` 同时移除命令及库。详见[复测命令和失败记录](../../benchmark/minios/kernel-comparison.md#格式化输出)。

## 文件流与控制台

八架构默认开启 `runtime.stdio`，增加 [stdio.h](user/include/stdio.h) 和 [C++20 实现](user/stream.cc) 的 39 个公共名字。关闭后不链接文件流实现，tail 和 printf 命令一并关闭。标准签名用 [C17 编译测试](../../benchmark/minios/thread-headers.h) 核对，行为由 [streams](../../benchmark/minios/thread-streams.cc) 在原生程序中验证。

| 范围 | 接口 | 已验证的代表行为 |
|---|---|---|
| [打开文件](https://pubs.opengroup.org/onlinepubs/9799919799/functions/fopen.html)与[绑定描述符](https://pubs.opengroup.org/onlinepubs/9799919799/functions/fdopen.html) | fopen、fdopen、freopen、fclose、fileno | 排他创建、模式冲突、保留原内容、失败时描述符所有权与重试 |
| [缓冲与刷新](https://pubs.opengroup.org/onlinepubs/9799919799/functions/fflush.html) | fflush、setbuf、setvbuf、feof、ferror、clearerr | 全部输出流刷新，非阻塞管道写满后重试，区分 EOF 与错误 |
| [定位](https://pubs.opengroup.org/onlinepubs/9799919799/functions/fseek.html) | fseek、fseeko、ftell、ftello、fgetpos、fsetpos、rewind | 读取预取数据后定位，管道 ESPIPE |
| [流互斥](https://pubs.opengroup.org/onlinepubs/9799919799/functions/flockfile.html) | flockfile、ftrylockfile、funlockfile | 递归持锁、竞争、三个写入者和阻塞读取取消后的锁释放 |
| [二进制与字符读写](https://pubs.opengroup.org/onlinepubs/9799919799/functions/fread.html) | fgetc、getc、getchar、getc_unlocked、getchar_unlocked、ungetc、fputc、putc、putchar、putc_unlocked、putchar_unlocked、fread、fwrite | 读写包含零字节的数据、回推 255、完整元素计数 |
| [行与分隔符](https://pubs.opengroup.org/onlinepubs/9799919799/functions/getdelim.html) | fgets、fputs、puts、getline、getdelim | 缓冲扩容、行结束与最后一条不完整记录 |

这张表按行为归类，未覆盖每种接口的所有组合。七个前台目标另测内存耗尽时 fdopen 失败的回滚。只保证单字节回推，freopen 空路径不支持更改模式，[格式化输入](#整数和格式化输入)已覆盖常用字段，[宽字符流与内存流](#宽字符流与内存流)已有专项。完整宽格式化、退出处理器和取消点语义仍开放。用户入口正常返回时刷新输出，直接退出路径独立处理。

八架构串口的 cp、mv 和 wc -c 只操作内存根文件。AArch64 Shell 增加 cp、rm、rmdir、head、tail 和 tee，并扩展 wc、mkdir 和 ls。验收覆盖同文件保护、管道、目录、末行无换行、追加和多文件计数。尚缺递归复制删除、完整选项、非 C 区域多字节字符及其他七个目标的通用 Shell。详见[命令与复测结果](../../benchmark/minios/kernel-comparison.md#文件流控制台与存储)。驱动加载与通信属内核扩展，不计入标准接口数量。

## 文件名匹配和路径展开

八架构默认构建提供 [fnmatch.h](user/include/fnmatch.h) 和 [glob.h](user/include/glob.h)。关闭 runtime 组会移除两者，关闭 fnmatch 会同时关闭 glob。[C17 头文件检查](../../benchmark/minios/thread-headers.h)核对函数指针签名、`glob_t` 的三个公开字段类型和大小写标志别名。[C++20 原生用例](../../benchmark/minios/thread-paths.cc)检查返回值、内容、并发和错误回滚。

| 依据 | 已验证 | 未覆盖和实现选择 |
|---|---|---|
| [fnmatch](https://pubs.opengroup.org/onlinepubs/9799919799/functions/fnmatch.html) | 整串匹配、连续星号、问号、分隔符、首点、转义、范围、否定、字符类、单字节等价与排序元素、FNM_CASEFOLD 和 FNM_IGNORECASE | 仅单字节 C locale。首点要求模式中有显式点，未验证多字节字符、多字符排序元素和其他 locale |
| [glob 和 globfree](https://pubs.opengroup.org/onlinepubs/9799919799/functions/glob.html) | 绝对和相对路径、多级展开、目录标记、无匹配、保留原模式、转义、按批排序和不排序、前置空槽、追加、向量终止、回调中止、过长路径及释放时保留 errno | ENOENT 和 ENOTDIR 视为无匹配。八架构验证目录链接和悬空链接。七个前台目标验证页耗尽时保留旧批次并可重试。未穷举同批次部分失败、访问权限和并发重命名 |
| [Shell 路径展开](https://pubs.opengroup.org/onlinepubs/9799919799/utilities/V3_chap02.html#tag_19_06_06) | AArch64 交互、脚本、sh -c、命令名、混合引号、反斜杠、含空格名称、隐藏项、未匹配保留、管道、参数溢出恢复和 noglob 开关 | 暂限既有词法与 12 项参数预算，尚未实现完整字段拆分、set 的其他选项、复合命令和其他七架构的 Shell |

[独立模型](../../benchmark/minios/pattern-model.cc)枚举短输入和所有 16 种标志组合，对照所有可行的星号分割。模型仅覆盖固定词表内至多三个模式单元与三个输入字节。[复测命令与逐次记录](../../benchmark/minios/kernel-comparison.md#文件名匹配和路径展开)另列运行环境、早期失败和后续复测。新增三个共享接口未缩小目标间的导出差距。

## 头文件独立编译

以 [Issue 8 头文件索引](https://pubs.opengroup.org/onlinepubs/9799919799/idx/head.html) 的 86 个路径为基准。使用目标编译器、独立环境和 `_POSIX_C_SOURCE=202405L`，每个头文件在独立翻译单元内包含两次，分别验证 C17 与 C++20。检查脚本对项目提供的头文件要求全部通过，对工具链只提供转发层的文件记录缺失依赖。未声明宏可见性、接口语义或所有选项均符合标准。

```sh
python3 ../../benchmark/minios/sdk-parity.py --header-index /path/to/head.html
python3 ../../benchmark/minios/sdk-parity.py --header-index /path/to/head.html --require-headers
```

九个目标的两种语言均为 55 个可独立编译的路径。项目提供 46 个，工具链另提供 9 个。30 个路径查找失败，另有 `tgmath.h` 能查到包装文件但缺少 `math.h`。本轮新增 `threads.h` 和 `assert.h`。包含所有选项的严格模式仍返回 1。

### 缺失头文件的范围

依据 [Issue 8 的标记说明](https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/V1_chap01.html)和[符合性要求](https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/V1_chap02.html)，逐页核对无法独立编译的 31 个路径。只识别包围整个 `#include` 的选项标记。单个声明的条件仍需逐条审查。完整构建不采用裁剪配置或子配置豁免，`complex.h` 仍列入基础范围。SDK 尚未声明完整 XSI 或 DC 选项，亦未达到声明 `_POSIX_VERSION=202405L` 的条件。

| 整个头文件的范围 | 未通过数 | 路径 |
|---|---:|---|
| 基础要求 | 20 | aio.h、complex.h、cpio.h、fenv.h、grp.h、iconv.h、libintl.h、math.h、monetary.h、net/if.h、netinet/tcp.h、nl_types.h、pwd.h、regex.h、setjmp.h、sys/statvfs.h、sys/times.h、tar.h、tgmath.h、wordexp.h |
| XSI | 10 | fmtmsg.h、ftw.h、ndbm.h、search.h、sys/ipc.h、sys/msg.h、sys/sem.h、sys/shm.h、syslog.h、utmpx.h |
| 设备控制 DC | 1 | devctl.h |

复测时保留官方站点 `basedefs` 下的文件名，例如 `net_if.h.html`。`--header-pages` 要求提供所有缺失路径对应的 Issue 8 说明，缺页、页面与名称不符或出现未识别的整页条件均会报错。[原始数据](../../benchmark/minios/c-thread-samples.txt)包含每个页面的 SHA256。`--require-header-scope base` 只检查基础路径，追加 `--require-header-scope XSI` 或 `--require-header-scope DC` 可扩大范围。本轮普通报告返回 0，要求基础路径及全部头文件与名称时返回 1。基础路径未通过即会阻止该范围的验收。

```sh
python3 ../../benchmark/minios/sdk-parity.py --header-index /path/to/head.html \
    --header-pages /path/to/basedefs --require-header-scope base
```

## 标准索引核对

下载 [The Open Group Issue 8 系统接口索引](https://pubs.opengroup.org/onlinepubs/9799919799/idx/functions.html)后，在本目录执行以下命令。第一条检查已承诺的共享接口，并列出各目标未匹配的名字。第二条额外要求九架构导出集合一致且索引名称全部匹配，目前预期失败。

```sh
python3 ../../benchmark/minios/sdk-parity.py --index /path/to/functions.html --list-missing
python3 ../../benchmark/minios/sdk-parity.py --index /path/to/functions.html --require-index --strict
```

本轮索引 SHA256 为 `71601d6bfd38bba9838a5644daf4928892fb627fa481e26762734ac6a2c1963c`。1243 个索引条目中有 1227 个带括号的名称，其余 16 个未纳入静态库函数比较。脚本检查条目数并拒绝未识别的页面。

| 目标 | 匹配的函数式名称 | 静态库未匹配 |
|---|---:|---:|
| AArch64 | 617 | 610 |
| 其余八架构各自 | 612 | 615 |

名称可能属于宏、内联接口、可选组或独立的 C 运行库。匹配不会验证签名、结构布局、错误码、取消点或并发行为。未匹配项也不能直接等同于缺少的必选功能。尚需按标准选项分类，验证各架构的头文件和运行行为，以及 Shell 和实用程序。未完成完整符合性认证。

## 九架构公开接口

在本目录执行 `make ARCH=x86 user-sdk` 可生成目标对应的 `user/libminios-posix.a`。运行 `python3 ../../benchmark/minios/sdk-parity.py --list-missing` 逐目标构建静态库并列出缺项。加 `--strict` 时，只要九个库导出集合存在差异就返回失败。

[检查脚本](../../benchmark/minios/sdk-parity.py)统计用户头文件中出现的函数名与静态库外部 T、W 符号的交集，排除 MiniOS 前缀和双下划线开头的内部名字。AArch64 匹配 649 个，ARMv6、ARMv7、ARMv7 Thumb、x86、x64、MIPS、MIPSel、RV64 各匹配 619 个，相对 AArch64 各缺 30 个。计数包含扩展，无法判断签名、宏、内联函数和错误语义是否符合标准。

### 八架构共同缺少的导出名

运行 `python3 ../../benchmark/minios/sdk-parity.py --group-missing --strict` 可复测。当前严格核对返回 1。八个前台目标缺少相同的 30 个名字，分布在 11 个公开头文件。按声明所在文件列出，多个头文件同时声明的名字只计一次。这里包括系统扩展，未包含九个目标都缺少的标准接口。

将差集与 Issue 8 索引取交集得到 5 个名称，包括动态装载的 `dlopen`、`dlsym`、`dlerror`、`dlclose` 及 `getentropy`。其余 25 个名字不在该索引的函数式名称中。九架构共同未匹配的 610 个名称另计。使用 `--index /path/to/functions.html --group-missing` 可复查交集。

| 头文件 | 数量 | 相对 AArch64 缺少的名字 |
|---|---:|---|
| sys/epoll.h | 6 | epoll_create, epoll_create1, epoll_ctl, epoll_pwait, epoll_pwait2, epoll_wait |
| unistd.h | 4 | close_range, getentropy, minios_container_fork, minios_suspend |
| dlfcn.h | 4 | dlclose, dlerror, dlopen, dlsym |
| sys/eventfd.h | 3 | eventfd, eventfd_read, eventfd_write |
| sys/io_uring.h | 3 | io_uring_enter, io_uring_register, io_uring_setup |
| sys/timerfd.h | 3 | timerfd_create, timerfd_gettime, timerfd_settime |
| sys/event.h | 2 | kevent, kqueue |
| fcntl.h | 2 | splice, tee |
| sys/mman.h | 1 | madvise |
| sys/socket.h | 1 | minios_sendfileto |
| sys/sysctl.h | 1 | sysctlbyname |

### 具名信号量

八个完整构建都提供 [sem_open](https://pubs.opengroup.org/onlinepubs/9799919799/functions/sem_open.html)、[sem_close](https://pubs.opengroup.org/onlinepubs/9799919799/functions/sem_close.html) 和 [sem_unlink](https://pubs.opengroup.org/onlinepubs/9799919799/functions/sem_unlink.html)。`io.named_semaphore` 默认开启。名字以单个斜杠起始，含斜杠最长 63 字节。创建时检查 `SEM_VALUE_MAX`。同进程重复打开同一对象返回同一地址并分别计数，已有对象保留原计数。名称与各进程映射分别持有引用，删除名称不影响旧句柄，再次创建同名对象独立计数。

[并发与错误测试](../../benchmark/minios/thread-gate.cc)覆盖四线程排他创建、不同地址的跨进程唤醒、子进程退出、超时、取消、关闭、删除重建和权限错误。七个前台目标另验证内存耗尽时创建失败不残留新名称。[复测记录](../../benchmark/minios/kernel-comparison.md#具名信号量与自适应内存)区分具名共享内存与信号量的独立裁剪。

当前按单一身份检查再次打开所需的所有者读写位。未实现完整的 UID、GID 与 umask 语义。尚未专项验证 exec 后自动关闭、AArch64 创建时内存耗尽及所有信号中断路径。低内存构建的启动或高物理地址测试不代表 POSIX 全量通过。Shell 与实用程序的验收范围不变。

### 描述符多路复用

八个目标的完整构建均导出 [select 和 pselect](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pselect.html) 及 [poll 和 ppoll](https://pubs.opengroup.org/onlinepubs/9799919799/functions/poll.html)。七个前台目标新增 select、pselect 和 ppoll。关闭 `io.select` 后保留 poll 和 ppoll，移除两个集合接口以及 AArch64 兼容入口 pselect6。[复测步骤和逐次记录](../../benchmark/minios/kernel-comparison.md#描述符多路复用)区分默认构建、只关闭集合接口和关闭全部可选分组。

| 用例 | 已验证行为 |
|---|---|
| [C 头文件](../../benchmark/minios/thread-headers.h) | 四个函数的指针类型、fd_set 容量、POLLRDBAND 和 POLLWRBAND 与普通读写事件的位值区分 |
| [集合和数组](../../benchmark/minios/thread-mux.cc) | 编号 1023、同一普通文件的两个描述符同时置位读写和异常集合，返回 6。超时清空集合，EBADF、EFAULT 保留输入，非法范围和微秒值返回 EINVAL。覆盖跨页集合、跨页 pollfd、负数和重复项、POLLNVAL、读完前后挂断、EOF 和写端 POLLERR |
| [等待和信号](../../benchmark/minios/thread-muxwait.cc) | 等待前已待决和等待中到达的信号、EINTR 保留输出、临时屏蔽及恢复、错误返回、延期递送一次、空集合取消、无限期等待由管道唤醒、2 毫秒下界和超长时限下立即就绪 |

AArch64 原生接口修复了普通文件异常集合漏报。兼容入口保留可变位图长度和原有普通文件语义。七个前台目标能探测普通文件、媒体、控制台、管道和本地套接字，仍缺互联网套接字。未验证全部设备、带外及优先数据、事件与信号同时到达的所有竞态、长期等待和完整取消语义。头文件有事件常量不能证明设备能产生对应事件。Shell 与实用程序本轮没有新增覆盖。

### 异步信号处理

完整构建和关闭全部可选分组的八个目标均能执行 `sigaction`、`signal`、`sigaltstack`、`sigsuspend` 和 `pause`。七个前台目标新增这五个导出名。C 头文件签名检查和 SDK 共享导出检查覆盖这些入口以及 `posix_spawnattr_setsigdefault` 和 `posix_spawnattr_getsigdefault`。与标准的差距仍按行为单独记录。复测见[测试和性能记录](../../benchmark/minios/kernel-comparison.md#异步信号处理)。

| 用例和标准条目 | 实际验证的行为 |
|---|---|
| [处理器](../../benchmark/minios/thread-handlers.cc)及 [sigaction](https://pubs.opengroup.org/onlinepubs/9799919799/functions/sigaction.html) | SIGKILL、SIGSTOP 和无效编号返回 EINVAL。检查 SA_SIGINFO 的发送者和载荷、SA_ONSTACK、SA_RESETHAND、处理器掩码、递归与延迟递送、SIG_IGN 清除待决信号和 fork 后修改隔离。SIGCHLD 覆盖停止和正常退出通知、SA_NOCLDSTOP、SA_NOCLDWAIT、waitpid 重启和 ECHILD |
| [并发备用栈](../../benchmark/minios/thread-sigstack.cc)及 [sigaltstack](https://pubs.opengroup.org/onlinepubs/9799919799/functions/sigaltstack.html) | 两个工作线程分别注册和释放栈，逐次检查栈范围和 errno 地址。检查过小的栈、栈上修改、不可写的旧值地址、临时掩码不可读、未知动作标志不覆盖旧设置，以及取消等待中的线程 |
| [中断与恢复](../../benchmark/minios/thread-interrupt.cc)及 [sigsuspend](https://pubs.opengroup.org/onlinepubs/9799919799/functions/sigsuspend.html)、[pause](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pause.html) | 已待决信号在临时解除屏蔽时执行，返回 EINTR 后恢复原掩码。通过 pthread_kill 唤醒另一线程，验证无 SA_RESTART 的管道读取返回 EINTR，启用后读取到处理器执行完才写入的字节 |
| [启动程序](../../benchmark/minios/thread-exec.cc)和[接收程序](../../benchmark/minios/exec-receiver.cc) | 检查捕获动作在 exec 和 spawn 后恢复默认，显式忽略的 SIGPIPE 在替换程序后保留，设置 POSIX_SPAWN_SETSIGDEF 时指定信号恢复默认，父进程设置不变 |

七个前台目标的 SA_SIGINFO 第三个参数提供原生整数寄存器副本，尚缺标准 ucontext_t 布局、浮点上下文和同步访存故障的用户处理器。系统调用重启仅验证管道读取和等待子进程。控制终端、外部唤醒、所有中断与取消竞争、低内存时的通知保证及异步信号安全性均未完整验收。处理器仍受前台栈容量及看门狗约束。本轮未扩展 Shell 和实用程序的验证范围。

### 信号与作业控制

本轮在八架构 SDK 补上 `wait`，七个前台目标另增加 15 个信号接口和 5 个进程组与会话接口。已将这些名字纳入共享接口检查。以下仅记录[八架构复测](../../benchmark/minios/kernel-comparison.md#信号与作业控制)覆盖的行为。

| 用例和标准条目 | 已验证的行为 |
|---|---|
| [信号集与屏蔽](../../benchmark/minios/thread-sigmask.cc)及 [pthread_sigmask](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_sigmask.html) | 检查信号编号边界、增删和查询、不可屏蔽的 SIGKILL 和 SIGSTOP、返回错误码与 errno、输出地址不可写时不修改掩码、fork 和线程继承及线程间隔离 |
| [发送与等待](../../benchmark/minios/thread-sigwait.cc)及 [sigtimedwait](https://pubs.opengroup.org/onlinepubs/9799919799/functions/sigtimedwait.html) | 普通信号合并、实时信号编号顺序、同号先进先出、整数与指针载荷、队满 EAGAIN、无效输出重试、空队列轮询与超时、双接收者竞争、线程定向发送、等待取消、子进程通知父进程、解除屏蔽后的默认终止、断管产生 SIGPIPE |
| [进程组和会话](../../benchmark/minios/thread-jobs.cc)及 [wait 和 waitpid](https://pubs.opengroup.org/onlinepubs/9799919799/functions/wait.html) | 组与会话继承、建立会话、组长限制、按组发送和等待、停止与继续只报告一次、WNOHANG、不消耗事件的 EFAULT、强制终止已停止子进程和无子进程时的 ECHILD |
| [程序替换](../../benchmark/minios/thread-exec.cc)及 [posix_spawn](https://pubs.opengroup.org/onlinepubs/9799919799/functions/posix_spawn.html) | 派生时继承或显式设置屏蔽集、进程组或新会话。[接收程序](../../benchmark/minios/exec-receiver.cc)检查工作线程 exec 后的掩码、线程私有和进程待决信号及载荷 |

后续新增的[异步信号处理](#异步信号处理)覆盖用户处理器、备用栈、暂停和部分重启路径。SIGCONT 恢复执行并清除停止请求。SIGCHLD、SIGURG 和 SIGWINCH 默认忽略。仍未穷举全部来源、信号投递顺序和屏蔽后排队情形。

### 映射截断与锁页

八架构完整构建均导出 `mlock`、`munlock` 和 `msync`，并已加入[共享接口检查](../../benchmark/minios/sdk-parity.py)。七个前台目标在 sys/mman.h 中相对 AArch64 还缺 madvise。下表按照实际测到的行为记录，标准允许实现选择或没有规定的结果只作为项目回归条件。复测环境和原始数据见[映射测试记录](../../benchmark/minios/kernel-comparison.md#映射截断与锁页)。

| 测试与接口 | 已验证的行为 | 尚未验证或实现 |
|---|---|---|
| [截断与重新映射](../../benchmark/minios/thread-truncate.cc)涉及 [ftruncate](https://pubs.opengroup.org/onlinepubs/9799919799/functions/ftruncate.html)、mmap、shm_open | 零长度对象可先保留地址。截短移除的整页不可读写，重新扩展后读取零。父子进程的共享与私有映射均失效。每轮用 waitpid 核对五次 SIGBUS 和一次 PROT_NONE 引发的 SIGSEGV。覆盖 O_TRUNC、尾页清零、文件位置、失败回滚和两个线程交替读写 | 七个前台目标仅核对默认终止，尚缺同步访存故障的用户态递送和 siginfo_t。屏障安排访问次序，不能覆盖无同步的并发访问与截断 |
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
| 共享读写锁、屏障与 [sem_init](https://pubs.opengroup.org/onlinepubs/9799919799/functions/sem_init.html) | 写锁与读锁互斥、父子进程屏障、匿名页信号量、同一具名对象在不同虚拟地址的双向信号量唤醒 | 共享内存中的无名信号量与 sem_open 的具名信号量分别验收。后者见[具名信号量](#具名信号量) |

`io.named_memory` 控制具名对象。关闭后八架构各少 shm_open 和 shm_unlink 两个导出，重新启用恢复原集合。仅关闭具名对象、关闭全部可选分组后，匿名共享用例分别通过 44 次。全裁剪 AArch64 使用临时测试镜像直接加载该程序，未验证 Shell。旧版平铺和分组配置若无此字段，默认开启，仍受 io 分组总开关控制。

### 私有映射与用户堆

完整配置下七个前台目标增加 19 个外部函数，其中 18 个匹配标准索引，clearenv 为扩展。新增名称与完整行为分开核对。参见 [C17 声明](../../benchmark/minios/thread-headers.h)、[八架构原生测试](../../benchmark/minios/thread-heap.cc)和[复测记录](../../benchmark/minios/kernel-comparison.md#私有映射与用户堆)。

| 接口 | 已验证的行为 | 尚有限制 |
|---|---|---|
| mmap、munmap、mprotect | 匿名私有页清零、非整页长度、部分解除、跨空洞回滚、只读及不可访问页、子进程越权读写终止、父进程恢复、内核拷贝失败保留管道数据 | 前台窗口 32 页，每页 4096 字节。代码、数据和带保护页的栈占用其中一部分。映射立即取得物理页，地址提示可忽略。仅接受无权限、只读、读写。缺普通文件映射、按需提交、固定地址及任意可执行权限 |
| malloc、free、calloc、realloc、aligned_alloc、posix_memalign | 溢出、清零、扩容失败保留旧值、跨线程释放、工作线程退出后保留活动对象、对齐、错误码 | 线程缓存和栈竞争同一前台窗口。虚拟连续区耗尽时返回 ENOMEM。未系统验证所有边界尺寸及异步取消 |
| strdup、strndup、setenv、putenv、unsetenv、clearenv | 长度截断、借用和复制、覆盖控制、非法键、派生隔离。七个前台目标另验耗尽时保留原值 | 环境并发修改需应用同步。执行新程序时仍受启动参数总量和单项长度限制 |
| getaddrinfo、freeaddrinfo、getnameinfo、gai_strerror | 本机名、数字地址、IPv4 映射、IPv6 数字作用域、服务、短缓冲区及错误结果 | 七个前台目标仅有本地数据库，无外部 DNS 或互联网套接字收发。未逐项验证所有标志组合 |

### 网络地址与服务数据库

完整构建的八架构共用 [18 个 C 接口的签名检查](../../benchmark/minios/thread-headers.h)和[原生用例](../../benchmark/minios/thread-inet.cc)。四个字节序转换函数由内联改为外部 C 符号，修正大端 MIPS 的地址和服务端口。inet_pton 与 inet_ntop 不依赖 DNS。另有 inet_addr、inet_ntoa 及两组数据库的打开、迭代、结束、按名和按编号查询。七架构各增加 18 个导出，AArch64 增加 12 个，其中四个此前已有内联实现。详见[原始记录](../../benchmark/minios/kernel-comparison.md#网络地址与服务数据库)。

依据 [IPv4 历史格式](https://pubs.opengroup.org/onlinepubs/9799919799/functions/inet_addr.html)和[严格地址转换](https://pubs.opengroup.org/onlinepubs/9799919799/functions/inet_ntop.html)分别测试不同进制、分段宽度、非法格式、短缓冲区、错误码和写入边界。按 [netinet/in.h](https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/netinet_in.h.html)补充 12 个 IPv6 判断宏、两个外部地址常量和 ipv6_mreq 布局。覆盖所有 256 个组播标志与作用域组合。未验证组播入组、离组和完整套接字选项。

[协议](https://pubs.opengroup.org/onlinepubs/9799919799/functions/getprotoent.html)和[服务](https://pubs.opengroup.org/onlinepubs/9799919799/functions/getservent.html)数据库常驻进程内，各有六条记录，无外部文件连接。验证游标重置、重复到尾、未知键、协议别名和并发竞争。inet_ntoa 使用静态结果，不承诺跨线程保留。七个前台架构支持本机与数字地址查询。关闭 networking 组时，以上 18 个函数、4 个地址解析函数和两个地址常量不参与链接。

### 程序替换与派生启动

八架构原生 SDK 均提供[六种 exec 调用](https://pubs.opengroup.org/onlinepubs/9799919799/functions/exec.html)、getenv、environ、[posix_spawn 和 posix_spawnp](https://pubs.opengroup.org/onlinepubs/9799919799/functions/posix_spawn.html)。共用 [PATH 搜索](user/launch.cc)和[派生属性及文件操作](user/spawn-options.cc)。七个前台目标新增 28 个函数名。environ 是变量，不计入函数导出数。

[启动测试](../../benchmark/minios/thread-exec.cc)与[独立接收程序](../../benchmark/minios/exec-receiver.cc)核对 argc、argv、envp、环境查询、零初始化数据、工作线程替换整个进程、调度策略和 waitpid 状态。派生排除 FD_CLOFORK，然后按顺序执行 dup2、close、open，最后关闭仍带 FD_CLOEXEC 的描述符。失败检查包括查找失败、参数超长、打开失败、父进程内存和描述符保留以及 PID 输出未修改。复测命令为 `python3 ../../benchmark/minios/thread-life.py --program exec --repeat 20`。见[逐次记录](../../benchmark/minios/kernel-comparison.md#程序替换与派生启动)。

七个前台目标只装载 /bin 中已登记的静态原生 ELF。启动时参数与环境各限 12 项，每项含终止符最多 96 字节。前台路径缓冲区 64 字节，派生文件操作最多 8 项。仅单线程初始进程可以创建直接子进程，尚不支持嵌套派生、解释器脚本、动态链接及 POSIX_SPAWN_RESETIDS 等属性。未实现的派生属性标志返回不支持。尚未逐一验收全部属性访问器、所有启动失败条件、信号继承和异步信号安全性。Shell 与实用程序范围未扩大。

### 匿名管道

按 [POSIX.1-2024 pipe 和 pipe2](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pipe.html) 核对描述符分配、继承和失败处理。八架构原生 SDK 提供 pipe、pipe2、PIPE_BUF、S_IFIFO 和 S_ISFIFO。两个端点可在创建时同时设置 O_NONBLOCK、O_CLOEXEC 和 O_CLOFORK。AArch64 原生入口也识别 O_CLOFORK，兼容 ABI 单独验收。

[管道回归](../../benchmark/minios/thread-pipe.cc)检查仅余一个描述符时 EMFILE 不消耗槽位或修改输出、取消空管道读取后重新收发、无效标志保留输出、继承位、fork 排除、非阻塞读、不可定位、向量写入空间不足时不拆分、写满后阻塞和恢复、读端竞争、最后一个写端关闭、先读到 EOF 再 waitpid。复测命令为 `python3 ../../benchmark/minios/thread-life.py --program pipe --repeat 20`，见[逐次证据](../../benchmark/minios/kernel-comparison.md#匿名管道)。

前台 sysconf(_SC_OPEN_MAX) 和描述符分配器共用 RLIMIT_NOFILE 软限制，初始为 1024。前台实现按首次写入分配 4096 字节环形页，数据和端点变化会触发等待者重新检查就绪条件。失去读端的非空写会向调用线程发送 SIGPIPE。屏蔽该信号时，写入返回 EPIPE，可用 sigwaitinfo 取出信号。大于 PIPE_BUF 的阻塞写可能短写。前台等待受程序看门狗限制，已验证读取时的信号中断与重启，尚缺阻塞写入重启、描述符并发替换、所有取消竞争及系统级 ENFILE 的验收。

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

九个完整构建均可链接 clock_gettime、clock_getres、nanosleep 和 clock_nanosleep。八个前台目标使用[硬件时钟与期限换算](process/foreground-clock.cc)，AArch64 保留原有计时路径。前台程序的绝对等待按单调纳秒记录，提前唤醒会撤销期限。全部线程休眠时，调度器按最近期限启动一次性定时器。板级计数分辨率与实际调度延迟分别核对。

| 规范与检查 | 实测范围 |
|---|---|
| [时钟读数与分辨率](https://pubs.opengroup.org/onlinepubs/9799919799/functions/clock_gettime.html) | 实时与单调读数、规范化纳秒、分辨率、空分辨率指针、非法时钟的 EINVAL。QEMU 实时时钟与宿主偏差小于等于五秒，连续启动检查单调时钟前进 |
| [相对睡眠](https://pubs.opengroup.org/onlinepubs/9799919799/functions/nanosleep.html)和[绝对睡眠](https://pubs.opengroup.org/onlinepubs/9799919799/functions/clock_nanosleep.html) | 相对睡眠和两种时钟的未来绝对期限均未提前返回。已到期的绝对睡眠成功，不更改剩余时间。核对非法纳秒、标志及两种错误报告方式 |
| [互斥锁](https://pubs.opengroup.org/onlinepubs/9799919799/functions/pthread_mutex_clocklock.html)、读写锁、条件变量和信号量 | 单调时钟互斥锁与实时读锁竞争超时，条件变量超时后重新持锁，实时信号量等待超时，其他线程在截止前正常发布令牌和发出条件通知，随后完成回收 |
| 短计数器 | 单核 MIPS 与 MIPSel 在两次程序启动之间空闲 29 秒，跨过一次 CP0 Count 回绕，单调时钟分别前进 29.041908 和 29.029105 秒 |

[复测程序](../../benchmark/minios/thread-clock.cc)与[各配置样本](../../benchmark/minios/kernel-comparison.md#时钟与阻塞期限)未覆盖所有时间边界。[信号中断专项](#c-线程与断言)已验证相对休眠返回剩余时间、绝对休眠不写回。前台目标已测相对休眠取消，仍缺取消与期限同时到达、实时钟调整和挂起恢复的完整语义。32 位 time_t 受 2038 年范围限制。ARMv6 长时间回绕、时钟漂移、其他硬件型号和所有竞争次序尚未验证。静态库名称匹配不代表时钟选项已经符合标准。

### 无名信号量与公开限值

完整构建中八个目标均可链接 sem_init、sem_destroy、sem_wait、sem_trywait、sem_post、sem_getvalue、sem_timedwait 和 sem_clockwait。进程共享对象须放在共享映射中，验证范围见[跨进程共享内存](#跨进程共享内存)。详见[逐次数据](../../benchmark/minios/kernel-comparison.md#无名信号量与公开限值)。

| 核对依据 | 实测范围 |
|---|---|
| [初始化](https://pubs.opengroup.org/onlinepubs/9799919799/functions/sem_init.html)、[发布](https://pubs.opengroup.org/onlinepubs/9799919799/functions/sem_post.html)及[读值](https://pubs.opengroup.org/onlinepubs/9799919799/functions/sem_getvalue.html) | 超过 SEM_VALUE_MAX 的初值返回 EINVAL，满计数发布返回 EOVERFLOW 并保留原值，销毁后同一地址可重新初始化 |
| [等待](https://pubs.opengroup.org/onlinepubs/9799919799/functions/sem_wait.html)及[限时等待](https://pubs.opengroup.org/onlinepubs/9799919799/functions/sem_clockwait.html) | 无可用令牌时非阻塞等待返回 EAGAIN，非法纳秒及无效时钟返回 EINVAL。实时与单调时钟的负期限返回 ETIMEDOUT，可立即获得令牌时过期仍成功 |
| [并发程序](../../benchmark/minios/thread-sem.cc) | 每轮先发一个令牌并核对成功次数，再发三个。四个工作线程重复八轮，检查负载可见性、返回值、errno、最终计数和回收 |
| [limits.h](https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/limits.h.html)与[头文件检查](../../benchmark/minios/thread-headers.h) | C17 编译核对整数范围、线程与信号量限值、向量容量、原生 sem_t 大小及 13 个函数签名。C++20 运行核对 sysconf(_SC_SEM_VALUE_MAX) 与 SEM_VALUE_MAX 一致 |

具名对象的覆盖范围见[具名信号量](#具名信号量)。取消已覆盖私有等待和令牌保留。32 位目标会唤醒所有竞争者重新争用令牌，尚未验证优先级唤醒、异步信号处理及全部中断路径。limits.h 仍缺完整的系统与路径相关限值，不能据此声明标准符合性。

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

字节与宽字符的显式区域参数见[语言环境与宽字符](#语言环境与宽字符)。独立浮点数转换仍待补充。关闭全部分组仅验证构建，未计入行为验证。

### 字符串与内存接口

对照 [string.h](https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/string.h.html)、[memmem](https://pubs.opengroup.org/onlinepubs/9799919799/functions/memmem.html) 和 [strlcat](https://pubs.opengroup.org/onlinepubs/9799919799/functions/strlcat.html)。默认配置下，八架构公开 string.h 和 strings.h，复用 memcpy 和 memset。新增二进制查找、重叠移动、字符串复制与拼接、比较、分词及消息接口。[原生测试](../../benchmark/minios/string-check.cc)检查返回指针、零长度、截断、边界字节、错误号与缓冲区状态。[并发测试](../../benchmark/minios/rename-parity.h)在让出处理器后继续使用各线程自己的 strtok_r 状态。strtok 共享状态，调用者需要串行化。

显式区域参数已验证 C 与 C.UTF-8 共同使用的字节规则，完整错误和信号消息仍待核对。八架构均检查 strdup、strndup 与释放。全部分组关闭时仅验证编译。[原始计时与限制](../../benchmark/minios/kernel-comparison.md#字符串与内存接口)。

### 重命名与替换

默认配置在八个目标上运行 [重命名和覆盖用例](../../benchmark/minios/descriptor-parity.h)。rename 和 renameat 支持相对路径的独立目录描述符以及绝对路径忽略描述符。验证同名成功，EBADF、ENOTDIR、EFAULT、ENOENT 时原有名称不变，覆盖后旧目标链接数为零，原描述符仍能读取旧内容。检查空格和多字节文件名往返。

[并发用例](../../benchmark/minios/rename-parity.h)在七个前台目标使用三个参与线程，在 AArch64 单核与四核使用八个参与线程。一个线程替换目标，所有参与者循环检查目标长度与链接数，结束后核对内容。有限次运行未观察到名称缺失，不能据此排除所有并发交错。

[挂载用例](../../benchmark/minios/tmp-volume.cc)验证普通目录间移动、目录替换、工作目录和打开描述符跟随改名、ENOTEMPTY、EISDIR、EINVAL、EBUSY 和 EXDEV。前台目标在文件页耗尽时额外检查无需新增页面即可改名。关闭全部分组时仅验证构建。七个前台目标尚不支持将目录移入另一子目录和外置卷重命名。跨挂载点和只读卷上所有错误优先级尚未核对。[计时与复测](../../benchmark/minios/kernel-comparison.md#重命名与替换)。

### 进程工作目录

默认构建的八个目标均在 [派生测试](../../benchmark/minios/descriptor-parity.h) 中调用 chdir、fchdir、getcwd。运行 `python3 ../../benchmark/minios/smoke.py` 验证精确容量、EINVAL、ERANGE、EFAULT、EBADF、ENOTDIR、ENOENT、错误后保留原目录、关闭来源描述符、继承 /bin 及子进程返回根目录后父目录不变。

[临时卷用例](../../benchmark/minios/tmp-volume.cc)由 `python3 ../../benchmark/minios/media.py` 执行。验证跨页写入、显式目录与当前目录相对查找、普通文件作为中间分量、没有打开描述符时工作目录阻止卸载、切换后解除占用。关闭全部模块时只验证构建。

[前台线程](../../benchmark/minios/foreground.cc)先启动三个读取者，主线程切换至 /bin 后通知它们读取路径。[AArch64 线程](../../benchmark/minios/directory-threads.cc)在单核及四核 8 MiB 运行八个线程，验证子线程切换目录对主线程可见且不干扰已有目录流。已记录[专项数据](../../benchmark/minios/kernel-comparison.md#进程工作目录)。

七个前台架构仍限根目录与一级子目录，路径缓冲区为 64 字节，外置卷不能作为工作目录。尚未验证所有路径长度边界、路径搜索权限、移动祖先目录及符号链接与并发改名的交错。

### 目录流与游标

依据 [opendir 和 fdopendir](https://pubs.opengroup.org/onlinepubs/9799919799/functions/opendir.html) 及 [readdir 和 readdir_r](https://pubs.opengroup.org/onlinepubs/9799919799/functions/readdir.html) 的接口约定检查下列行为。readdir_r 是标准标记为过时的兼容接口。

- 默认配置运行 `python3 ../../benchmark/minios/media.py`。[同一用户程序](../../benchmark/minios/tmp-volume.cc)在八个目标调用 opendir、fdopendir、dirfd、readdir、readdir_r、telldir、seekdir、rewinddir 和 closedir。检查打开时的 FD_CLOEXEC、失败后保留原描述符、EBADF、ENOTDIR、点目录项、文件节点号、EOF 保留 errno、恢复位置和释放所有权。
- [并发检查](../../benchmark/minios/directory-threads.cc)由 C17 程序打开 /bin，在 C++20 端先验证 EFAULT 不消耗条目，再把 8 个线程各读一个记录的节点号及最终游标与串行结果比较。AArch64 单核和四核 8 MiB 通过，七个前台架构通过线程专项以四个读者复用该用例，AArch64 线程专项另覆盖八核。
- 前台程序按需分配目录流，已验证 40 个流同时存活、内存不足返回 ENOMEM、fdopendir 失败保留描述符及回收后复用。外置卷不提供此遍历路径。访问时间更新、完整权限检查、路径解析错误及目录修改期间的可见性仍未全面验证。关闭 tmpfs 后保留根和 /bin 的遍历代码，仅做裁剪构建验证。

### 文件属性与目录描述符

[八架构专项](../../benchmark/minios/kernel-comparison.md#文件属性与目录描述符)覆盖 stat、fstat、lstat、fstatat、openat、mkdirat 和 unlinkat。默认构建在八个目标上以同一套用例验证设备号和节点号一致性、解除链接后继续访问、重建同名文件、相对路径的描述符校验和绝对路径忽略目录描述符。对临时卷还验证了目录引用阻止卸载、跨页写回和非空目录删除错误。

七个前台目标按当前进程工作目录解析 AT_FDCWD。支持根目录、只读 /bin、一级内存目录和 tmpfs 根的目录描述符。创建目录需启用 tmpfs。普通文件记录创建权限，但没有实际的多用户授权、时间戳更新或完整的父目录链接数。lstat 已覆盖普通文件、目录和符号链接。外置卷按绝对路径查询，不提供目录描述符。磁盘块数按逻辑长度折算，未实现稀疏文件的实际块数统计。文件长度不能由本机 off_t 表示时返回 EOVERFLOW。

## 已知缺口

以下按 [MiniOS 原生头文件](user/include)统计。静态 musl 自带的库函数不计为原生 API。此表列出已确认的缺项，未列出的接口仍需逐项检查。

| 范围 | 缺失或部分支持 |
|---|---|
| 线程 | 兼容 ABI 的取消语义、读写锁的实时优先级排序、异步取消时一次初始化的完整性验证 |
| 进程与资源 | 参数和环境各限 12 项，脚本回退仅支持现有 Shell 子集。[资源专项](#进程资源与优先级)已覆盖单用户及进程组选择。AArch64 的转储只含寄存器，驻留集按映射计数。前台 CPU 时间和转储等限制仍有缺口。尚缺 getrusage、mlockall、阻塞式 F_SETLKW 和非 SEEK_SET 区间 |
| IPC | mq_notify 尚缺 SIGEV_THREAD。AArch64 具名共享内存受可写卷容量限制，七个前台目标受内核页池与用户窗口限制。有名 IPC 尚无多用户权限检查 |
| 网络 | IPv6 DNS 服务器传输、跨响应 CNAME 追查、AI_ADDRCONFIG、完整服务和协议数据库、接口名作用域、本地域名配置、Unix 域地址的 getnameinfo、Unix 域抽象地址与路径数据报、凭据、本地套接字作为 SCM_RIGHTS 附件、网络辅助控制消息、套接字接收低水位、通用 IPv6 路由及 IPv6 TCP 回环 |
| 终端 | [终端与伪终端](#终端与伪终端)的硬件控制、通信时序和嵌套作业控制仍有缺口 |
| 运行库 | 进程环境并发修改需要应用同步。完整区域数据、非 UTF-8 多字节编码、宽格式化与消息目录 |

Unix 域流和有序报文的路径监听、跨进程 SCM_RIGHTS、控制截断、有名信号量、消息队列和多实例回收另由[完整回归](../../benchmark/minios/smoke.py)覆盖。其他架构的本地套接字由[共用原生程序](#本地套接字)另行验证。
