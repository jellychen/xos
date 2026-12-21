# MiniOS 内核驱动开发

驱动核心采用[设备绑定](https://docs.kernel.org/driver-api/driver-model/binding.html) 和 [托管资源](https://docs.kernel.org/driver-api/driver-model/devres.html) 的设计思路。MiniOS 提供自己的 C++20 内核接口，平台驱动可以静态链接，AArch64 另支持自有动态格式。不能直接加载 `.ko` 文件。

## 一分钟运行时钟驱动

先用 [clock.cc](examples/clock.cc) 读一次 QEMU 的 PL031 时钟。在 `components/minios` 目录复制 `xmake.config.lua` 为 `/tmp/clock.lua`，把 `devices.driver_modules` 改为 `true`。示例默认单独链接成 `clock.drv`，不改内核驱动表。

```sh
make ARCH=arm64 SMP=4 MODULE_CONFIG=/tmp/clock.lua run
```

在 `mini>` 依次输入以下命令。第一步把代码装入内核，第二步让原来的驱动交出时钟。此时 `drivers` 应显示 `pl031 dynamic 1`，数字表示已绑定一个设备。调用会打印秒数。最后两步恢复原驱动。

```text
driver insert clock.drv
driver unload board-reg
drivers
driver call pl031 0 0
driver unload pl031
driver load board-reg
```

也可以执行 `python3 ../../benchmark/minios/driver-modules.py` 自动编译并验证这个过程，包括错误镜像、重复装入、命令错误和反复卸载。

## 写自己的驱动

复制示例，改最后一行 `MINIOS_DRIVER(Clock, "pl031");` 中的类型与板级设备名。编译时传 `DRIVER_MODULE=/absolute/path/to/sensor.cc`，再用 `driver insert sensor.drv` 装入。驱动名来自注册语句，文件名来自源码。板级必须已经提供匹配的设备和资源。加载成功但绑定数为 0 时，先检查设备名、原驱动和探测结果。

- 只需包含 [drivers/platform.h](platform.h)。首个成员是 `XOS::MiniOS::DriverDevice device_;`，其余成员给出默认值。每个设备有独立的对象，含填充在内最多 512 字节，最大对齐 16 字节。探测成功返回 0，失败返回负错误码，等待依赖返回 `-EPROBE_DEFER`，依赖就绪时输入 `driver retry`。
- `Probe()` 中使用 `device_.Map(字节数)` 检查寄存器窗口。长度为 4 的正整数倍。用 `Read`、`Write` 访问已映射的 32 位小端寄存器，调用方负责不越界。需要 DMA 时用 `Dma` 并检查空指针，缓冲区跟随绑定释放。
- 可选 `void Interrupt() noexcept` 自动申请独占 IRQ。只进行有界操作，不阻塞。可选析构函数负责停止硬件，探测失败也会执行。每次成功构造对应一次析构。控制器解绑时先屏蔽中断，再释放对象和 DMA。
- 可选 `int Command(u32 operation, u32 argument, u32& reply) noexcept` 实现通信。成功返回 0，失败时调用者的输出保持原值。控制台使用十进制无符号 32 位数。直接调用 [minios_driver_call](../compat/driver/include/driver/channel.h) 可按实例号选择设备，传空指针要求唯一绑定。未绑定返回 `-ENODEV`，缺少处理器返回 `-EOPNOTSUPP`，歧义或回调内重入返回 `-EBUSY`。驱动请求只允许在 CPU 0 的串行控制点发起，禁止从中断和其他核并发操作注册表。
- 内核代码通过 [LoadDriver、UnloadDriver、LoadedDriver](module.h) 管理独立模块。卸载先注销所有实例、完成清理，随后撤销执行权限并清零代码页。内置版本可用 `make ARCH=arm64 DRIVER_SOURCE=drivers/examples/clock.cc run`，通过 `driver load` 与 `driver unload` 控制绑定，代码常驻。

### 模块格式与信任边界

独立模块仅支持 AArch64，每次可装入一个，当前构建打包一个。`.drv` 由[链接脚本](module.ld)生成，头部 64 字节，整个文件最多 4096 字节。代码位置无关，禁止可写全局状态和未解析的外部引用。回调使用[版本化服务表](services.h)。[装载器](module.cc)检查文件来源、类型、机器、长度、版本和名称。[页权限切换](../arch/arm64/mmu.cc)将写入与执行分开，装载后内核只读可执行，用户态无权执行。

只装入与内核一同审核的可信系统卷文件。卷校验码只能检测损坏，未做签名认证或故障隔离。驱动在内核权限运行，可影响整个系统。没有开放通过可写目录、网络上传或用户态系统调用装入内核代码的入口。没有通用目标文件重定位、任意数量模块、跨核异步调用、设备文件会话或通用内核工作线程。

## 接入现有平台驱动源码

`DRIVER_SOURCE` 选择一个额外的 .c 或 .cc 源文件，`DRIVER_PREFIX` 设置原源码尖括号 include 的首级目录名。若原文件包含 `<vendor/platform_device.h>`，使用下面的命令。只改变这个翻译单元的虚拟头文件搜索路径，不复制第三方头文件，也不需要修改原始 include。缺少的头文件、结构字段或符号仍需逐项适配。

```sh
make ARCH=arm64 DRIVER_SOURCE=/absolute/path/to/device.c DRIVER_PREFIX=vendor all
```

[兼容头](../compat/driver/include/driver)提供名称和索引资源查询、可选 IRQ、按名称和索引映射、8/16/32 位 MMIO、托管内存复制和数组申请、清理动作及 DMA。`devm_add_action` 失败时资源仍归调用者，`devm_add_action_or_reset` 失败时立即清理。兼容驱动在 probe 时可调用 `minios_set_command`，处理器的第一个参数来自 drvdata。外部 C 源由 C 编译器前端处理，适配器与新驱动使用 C++20。已用仓库自研 C 驱动改换头文件前缀进行绑定测试，仍需针对具体厂商源码和硬件逐个验证。

## 先看现有设备

在内核串口 `mini>` 输入 `devices`。默认 AArch64 配置的一次输出如下。

```text
platform 1 irq 33 pl011
virtio-mmio 4 irq 79 virtio-rng
```

每行依次列出总线、总线内的设备 ID、中断号和驱动名。设备没有匹配或探测失败时显示 `unbound`，等待依赖时显示 `deferred`。IRQ 会随板卡和 QEMU 设备顺序变化。

| 入口 | 职责 |
| --- | --- |
| [driver.h](driver.h) | 驱动名、ID、探测、移除和中断回调 |
| [device.h](device.h) | 硬件资源、驱动私有数据、逆序清理和中断分发 |
| [driver-bus.h](driver-bus.h) | 注册、枚举、绑定、重试及解绑 |
| [platform-bus.cc](platform-bus.cc) | 九个目标都在页分配器启动前绑定串口 |
| [virt-devices.cc](../arch/arm64/virt-devices.cc) | AArch64 的板级地址、槽位、GIC 映射和驱动表 |
| [virtio-mmio.cc](virtio-mmio.cc) | 现代 VirtIO 特性协商、复位和中断确认 |
| [virtio-input.cc](virtio-input.cc) | 多实例驱动、DMA 队列、失败回滚示例 |

## 添加一个内置驱动

1. 在 `drivers/` 创建头文件和实现，以 `components/minios` 为 include 根。在相应架构的 Makefile 对象列表里加入实现。AArch64 自动收集 `drivers/virtio-*.cc`。
2. 在板级代码提供稳定的 `Device` 存储和 `DeviceResource`。同一总线拥有一个地址域和一个 IRQ 域，地址范围不能重叠，中断线独占。轮询设备填 `UINT32_MAX`。没有映射的物理地址须先由板级代码建立映射。
3. 调用 `Register` 注册静态驱动描述符，调用 `Add` 枚举设备。两者任意顺序均可。两者返回值只表示注册或枚举成功，可用 `Owner()` 查询实际绑定。
4. 在 `probe_` 回调检查资源大小和硬件能力。用 `SetData` 保存实例指针，用 `Manage` 登记释放动作。每个动作必须检查返回值，登记失败时自行释放本次资源。依赖暂时不可用时返回 `DEFER`，依赖就绪后由总线拥有者调用 `RetryDeferred()` 做一轮有界重试。
5. IRQ 入口先由板级代码识别设备，再调用 `Dispatch()`。回调只确认中断、记录事件和执行有界的唤醒，避免在中断里阻塞。控制器的中断结束操作由板级代码负责。

下例是轮询驱动的注册片段。硬件实现负责提供 `ProbeSensor` 和 `StopSensor`，板级代码提供真实的设备 ID 和地址。对已枚举过的总线，只需注册一次驱动。

```cpp
#include "drivers/driver-bus.h"

namespace XOS::MiniOS::Detail {

ProbeResult ProbeSensor(Device& device) noexcept;
void StopSensor(Device& device) noexcept;

constinit const Driver kSensor{"sensor", 7, ProbeSensor, StopSensor};
constinit Device g_sensor{};

bool AttachSensor(DriverBus& bus, uintptr_t base) noexcept {
    if (!bus.Register(kSensor)) {
        return false;
    }
    if (!bus.Add(g_sensor, {7, UINT32_MAX, base, 0x100})) {
        static_cast<void>(bus.Unregister(kSensor));
        return false;
    }
    return g_sensor.Owner() == &kSensor;
}

}  // namespace XOS::MiniOS::Detail
```

## 块设备队列

AArch64 [块驱动](virtio-block.cc)协商多队列，按设备公布的队列数、CPU 数和可用内存配置。第一个队列静态保留，其余队列使用按需分配的对象池。无多队列能力或分配失败时仍可用单队列。运行磁盘镜像时可以设置 `BLOCK_QUEUES=4 SMP=4`，启动后在串口输入 `block-queues` 查看各队列成功完成的异步 DMA 读取数。数据按硬件队列编号排列，计数包括已经发往设备后又被取消的读取，不含同步访问。

每个队列有独立的描述符、可用环、已用环及软件 FIFO，同一队列一次向设备提交一条请求。同步读写和刷新在第一个队列上等待当前传输结束后执行，再继续分派排队的读取。异步读取轮流使用各队列，每个请求持有一个私有 DMA 页。中断处理只确认设备通知，调度器在 CPU 0 收集活动队列的完成项、推进等待队列并发布 CQE。当前没有每核中断分配或独立内核工作线程。

[测试程序](../../../benchmark/minios/block-queues.c)让两个 io_uring 共用一个 eventfd，以标签识别乱序完成。用 `python3 benchmark/minios/smoke.py arm64 --timeout 60` 可运行单核单队列、四核单队列、四核四队列测试。

## 生命周期与内存

- 总线借用设备和驱动，直到 `Remove` 和 `Unregister`。调用方在 CPU 0 屏蔽本地 IRQ，并确保已有消费者停止访问。回调不能递归修改同一总线。当前每条总线容纳 8 个驱动，每个设备内联 3 个释放动作。枚举节点由板级提供，核心不申请堆内存。
- 探测返回 `BOUND` 后才发布中断处理函数。`REJECT` 会逆序回滚并尝试下一个匹配项。`DEFER` 同样回滚，但保留等待状态。解绑先停止分发，再调用 `remove_`，随后逆序释放资源并清空私有数据。失败的探测不会调用 `remove_`。
- VirtIO 驱动先登记 DMA 存储清理，再调用 `BeginVirtio` 登记传输复位，完成队列后调用 `StartVirtio`。回滚时先屏蔽 IRQ 并等待设备完成复位，再归还物理页。网卡使用 8 个 4 KiB 页，每个输入设备使用 1 页。没有对应设备时不分配这些页。
- AArch64 当前绑定一块可写磁盘、一张网卡、一个随机数设备和至多两个输入设备。只读启动盘不会作为可写数据盘绑定。这些 VirtIO 设备仍在启动期枚举。本板 PCI 枚举、共享 IRQ 和打开文件的设备引用回收仍未实现。

## Linux 和 Android 通用内核驱动源码

[兼容头文件](../compat/driver/include/driver) 与 [C++20 适配器](../compat/driver/platform.cc) 覆盖 Linux 6.1 风格的 [platform_driver](https://docs.kernel.org/driver-api/driver-model/platform.html) 子集。以 [board-reg.c](ported/board-reg.c) 或 [pci-uart.c](ported/pci-uart.c) 为入口，在 `drivers/ported/` 增加 C 源文件，把文件名去掉 `.c` 后追加到 Makefile 的 `ported_drivers`。移植源码时将驱动头文件改为 `#include <driver/...>`。仅编译这些 C 文件时添加 `compat/driver/include` 搜索路径。内核继续以 `components/minios` 为 include 根。

- 用 `module_platform_driver` 将描述符放进静态注册表。启动时登记，运行时重新绑定。板级负责提供生命周期稳定的 `platform_device`、设备树 compatible 字符串、一个已映射的 MMIO 或端口区间和可选的专用 IRQ。匹配先检查 OF 表，再按名称匹配。当前只有 Arm virt 为兼容层开放了 PL031 的 IRQ 34。
- `probe` 可使用 `platform_get_resource`、`platform_get_irq`、`devm_platform_ioremap_resource`、`devm_kzalloc`、`devm_kcalloc`、`devm_request_irq`、`devm_add_action_or_reset` 及 drvdata 接口。兼容总线有 8 个设备槽和 8 个驱动槽，每次探测有 512 字节内存和 6 个清理回调。探测失败和 `-EPROBE_DEFER` 都会回滚，成功解绑先屏蔽 IRQ，再调用 `remove_new` 或 `remove`，最后逆序清理。
- [一致性 DMA](../compat/driver/include/driver/dma-mapping.h) 提供 `dma_set_mask_and_coherent`、`dma_alloc_coherent`、`dma_free_coherent` 和 `dmam_alloc_coherent`。Arm virt 和 PC 每次可申请一个 4 KiB 页以内的缓冲区，使用至少 32 位的连续地址掩码。托管分配随设备解绑和探测回滚回收。其他板型尚未定义 DMA 地址转换和缓存策略。
- Linux 和 Android 通用内核驱动需要用这里的头文件重新编译，超出子集的接口要移植。没有 Linux 模块装载器、[Android GKI 二进制接口](https://source.android.com/docs/core/architecture/kernel/stable-kmi)、HAL、IOMMU 或厂商电源管理回调。测试使用本仓库的 C 驱动和模拟板卡，尚未验证外部厂商驱动。

`dma_map_single` 通过单页中转区支持 TO_DEVICE、FROM_DEVICE 和 BIDIRECTIONAL。先检查 `dma_mapping_error`，设备完成后用 `dma_sync_single_for_cpu` 取回所有权，再交还时使用 `dma_sync_single_for_device`。最后一次 `dma_unmap_single` 应使用原设备、长度和方向。当前不提供散列表 DMA 或跨页直映。

## 运行中卸载和设备热插拔

在内核串口执行 `drivers`，每行显示内置驱动、注册状态和已绑定设备数。Arm 的 `board` 读取 PL031 时间，MIPS 的 `board` 读取 Malta FPGA 开关，RV64 的 [`board`](../arch/riscv64/driver-board.cc) 读取 Goldfish RTC 的低位计数。卸载后 `board` 返回 `unavailable`，重载后可再次读取。代码仍驻留镜像，启动串口独立于兼容总线。

```text
drivers
board
driver unload board-reg
board
driver load board-reg
driver retry
```

x86 和 x64 的 QEMU `pc` 使用配置机制 1。`pci` 遍历多功能设备和已经配置的 PCI 桥，按总线位图避免重复访问。只对根总线受支持的设备编程 BAR，各允许一个串口和一个传统接口的 VirtIO 随机数设备。串口使用 0xd800，随机数设备使用 0xd820。设备复位、解绑并恢复原配置后，再确认 ACPI 弹出。尚无通用 BAR 分配器或桥后热插拔。

[热插拔验证](../../../benchmark/minios/hotplug.py)用 QMP 检查整个设备列表，串口在槽 5、6 收发，随机数设备在槽 8、9 分别通过 `pci-rng` 读取 16 批数据。每次弹出后检查页池恢复。兼容层按本仓库自研 C 驱动验证，外部厂商设备和二进制模块不在本轮验收范围。

## 验证

在仓库根目录运行 `python3 benchmark/minios/smoke.py --timeout 35 --uefi --desktop --network`。宿主测试覆盖两种注册顺序、冲突、回滚、延迟重试和解绑后的中断屏蔽。QEMU 校验每个目标的串口绑定，并在 AArch64 接入重复的 RNG、只读磁盘和未支持的设备。网络用例需要本机回环端口。
