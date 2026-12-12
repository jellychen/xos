# MiniOS 开发与验收

MiniOS 面向超低资源设备。每项内核能力的长期目标是在相同硬件配置、相同程序和相同语义下，达到 Linux 的 **10 倍性能**。内核与系统镜像合计必须小于 10,000,000 字节。镜像大小和运行时 RAM 分开验证。

- 使用原创 C++20 实现，遵守仓库的 code-style。可以参考 Linux 的接口和设计，禁止复制 Linux 代码。架构相关代码按架构分目录，头文件从 components/minios 起算。
- 每实现或修改一项内核能力，当次就补充或复用直接覆盖该路径的功能测试与性能负载，测量后记录结果。测试应验证返回值和数据内容，并覆盖资源耗尽、失败回滚和回收。不要为跑分跳过真实工作。
- AArch64 的共用负载放在 benchmark/minios/kernel-bench.c，并同步更新 smoke.py 中的 KERNEL_WORKLOADS。先验证单核 8 MiB 的 MiniOS，再用相同静态 ELF 在相同 RAM、CPU 和加速配置下交替测量 MiniOS 和 Linux。新能力无法直接对照时，说明原因并记录独立测量，保留未验证状态。
- 从仓库根目录执行 `make -C components/minios performance-check REFERENCE_IMAGE=/path/to/Image`。每个核心数分别测五轮，逐项验证 Linux 耗时除以 MiniOS 耗时是否至少为 10。任一内核项目低于目标均算未达标。保留原始数据、工具与镜像标识和未达标项，更新 benchmark/minios/kernel-comparison.md 与 STATUS.md。
- 每完成一项能力，核对证据并更新 MILESTONES.md，运行 `python3 ../../benchmark/minios/progress.py --write`，在 STATUS.md 记录增量和剩余项。分别报告跨架构覆盖与性能达标数，不能将清单比例视为整套系统的完成度。
- 执行受影响架构的 QEMU 回归，跨架构变更覆盖所有受影响目标。多核变更还要测线程数多于 CPU 的情况和大核数拓扑。报告测试环境及局限，不能用模拟器结果推算实机、其他架构或系统整体性能。
