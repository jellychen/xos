# CPU 指令、内存对齐与压缩页读取

2026-12-15，Apple M4，macOS 26.6.2，APFS，arm64 Release。这里记录单工作区的分阶段实验。多工作区的最新数据见[工作区对照](WORKSPACES.md)。

## 测到的变化

显式指令对字节扫描和校验的收益很大。整套 15 项操作计入同步后的总时间从 110.074 ms 变为 112.025 ms，增加 1.77%。本次没有观察到整套操作加速。连续读取压缩文件时，减少宿主读调用的收益更明显。

| 64 KiB 操作，ns/次，越低越好 | 关闭显式指令 | 仅 CRC | 自动 | 关闭耗时 ÷ 自动耗时 |
| --- | ---: | ---: | ---: | ---: |
| CRC32C | 113,125.3 | 1,942.6 | 1,905.2 | 59.38× |
| 共同前缀比较 | 15,369.8 | 15,368.6 | 1,097.2 | 14.01× |
| 全零页尾扫描 | 14,883.7 | 15,169.3 | 1,597.6 | 9.32× |
| 片段候选筛选 | 2,359.6 | 2,400.0 | 1,566.1 | 1.51× |
| 随机数据压缩采样 | 430.1 | 437.3 | 432.2 | 1.00× |
| 全零数据压缩判定 | 17.0 | 17.4 | 2.6 | 6.64× |

[完整内核数据](results/20261215-packed/acceleration.csv)包括 4 KiB 和 64 KiB 两档。59.38× 的参照物是软件 CRC。以旧的硬件串行实现 5,587.9 ns 为参照，新的四路 CRC32C 为 2.93×。校验多项式、字节顺序和落盘指纹不变。压缩判定只决定是否值得尝试压缩，编码器用时另计。

[实际负载](results/20261215-packed/workload.csv)中，8 文件共 8,192 次随机写，含 Flush 从 478,750 到 478,958 次/秒。热缓存下 8,192 对交替读写从 455,200 到 467,246 对/秒。每项 18 个样本。单次操作吞吐高并不保证整体更快。

### 写入、Flush 和回读 1 GiB

每组分别取 6 轮总耗时的中位数，单位秒。每轮使用三种配置的不同执行顺序，完整覆盖 6 种排列。输入生成和逐字节比对在计时区外。两组结果都在压缩页合并读取之前采集。

| 数据 | 第一组关闭 | 第一组自动 | 第二组关闭 | 第二组自动 |
| --- | ---: | ---: | ---: | ---: |
| 生成的日志文本 | 1.906 | 2.142 | 1.928 | 1.928 |
| 混合内容 | 1.343 | 1.342 | 1.342 | 1.347 |
| 随机字节 | 0.885 | 1.026 | 0.854 | 0.961 |
| 重复内容 | 0.696 | 0.692 | 0.679 | 0.725 |

随机输入的总耗时两次都上升。仅开启硬件 CRC 的随机数据耗时也受波动影响。没有足够的隔离证据把变化归因到某个指令集。[第二组分项](results/20261215-packed/compression.csv)和[原始记录](results/20261215-packed/kernel-checks.tar.gz)中的 `cpu-final`、`cpu-repeat` 可复核。

### 内存对齐和连续读取

[对齐探针](alignment.cc)在 64 MiB 工作集上分别测量偏移 0、1、8、16、32、64、127 字节，每处 5 轮。64 KiB 指纹耗时中位数落在 9.27 至 9.38 µs 之间，差约 1.2%。没有根据这组数据强制对齐所有用户缓冲区。

[页读取](../../components/strata/fs/pages.cc)通过 `compressed_readahead_` 合并相邻的完整页，每组最多四页。读取后按页解码并校验。关闭该项时仍然可以合并纯原始页。以下[对照](results/20261215-packed/compare-reads.csv)在同一份已关闭的 1 GiB 卷上轮换开关后重开，每个模式各 6 次，36 次全部逐字节通过。宿主读取次数为逻辑调用数，操作系统缓存仍可能命中。

| 内容 | 关闭，ms | 开启，ms | 关闭读取次数 | 开启读取次数 | 吞吐倍率 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 日志文本 | 626.876 | 500.870 | 16,388 | 4,103 | 1.252× |
| 混合内容 | 373.427 | 311.672 | 10,244 | 4,103 | 1.198× |
| 随机字节 | 116.818 | 117.594 | 4,099 | 4,099 | 0.993× |

## 开关和复验

[配置](../../components/strata/OPTIONS.md)中，`--strata_simd=n` 关闭 Strata 自己的显式指令路径。编译器自动向量化、标准库、zlib 和 Zstandard 的内部调度各自独立。`--strata_neon=n --strata_sse2=n --strata_avx2=n` 用于仅保留 CRC 的对照。`--strata_crc32=n` 可单独禁用硬件 CRC。ARM 使用目标架构允许的指令，x86 按运行环境检查 AVX2 和 SSE4.2。不具备对应指令时走通用路径，无单独的 MMX 实现。

本机原生 arm64 和 Rosetta x86_64 互读了含三份快照的测试卷。Rosetta 未验证原生 AVX2 性能。另有 20 个交叉编译目标通过 5 个相关编译单元的检查，WASI 仅检查 3 个单元。交叉编译不证明在设备上运行正确。未在 Android 设备或 Windows 真机上测量。

从仓库根目录运行。`OUT` 指向已创建的输出目录，子目录需为新路径。两次运行分别测试内核和全流程。

```sh
python3 benchmark/run-clean.py --strata_only=y -m release -- python3 -B benchmark/strata/measure-acceleration.py "$OUT/kernels"
python3 benchmark/run-clean.py --strata_only=y -m release -- python3 -B benchmark/strata/measure-acceleration.py "$OUT/operations" --workload
python3 benchmark/run-clean.py --strata_only=y -m release -- sh -ec '
    xmake build -j 4 strata_compression strata_alignment
    b="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
    "$b/strata_alignment" > "$OUT/alignment.csv"
    STRATA_TEST_BACKEND=default "$b/strata_compression" --read-groups > "$OUT/groups.csv"
'
```
