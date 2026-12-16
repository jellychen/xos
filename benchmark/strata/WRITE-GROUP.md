# 多文件写缓冲、批量提交与大文件顺序写

> 本文保留历史数据。当前版本见 [交替读写、页大小与全量对比](THROUGHPUT.md)。

2026 年 12 月 15 日 · Apple M4 · macOS 26.6.2 arm64 · 本机 APFS · Release · 保留日志和同步

**8 个文件交替写 8,192 次，默认 SQLite 含同步吞吐从 61.4 提高到 136,938 次/秒。** 原来每次切换文件都会提交。现在这批写入只需一个事务，写入期间没有主文件同步。计入最后的同步后，SQLite 和 LOG 的长批次吞吐分别达到 APFS 的 87.8% 和 84.6%。

[多文件汇总](results/20261215-write-group/multi-summary.csv) · [多文件逐轮数据](results/20261215-write-group/multi.csv) · [旧版逐轮数据](results/20261215-complete/multi.csv) · [大文件配对明细](results/20261215-write-group/bulk-paired.csv) · [LayerFS 逐轮数据](results/20261215-write-group/layer.csv) · [测试结果](results/20261215-write-group/tests.txt) · [恢复记录](results/20261215-write-group/recovery.txt)

## 8 文件交替随机写

每次写 4 KiB，预填充 8 个 1 MiB 文件。前台吞吐计到最后一次 `Pwrite` 返回，含同步吞吐计到组末 `Flush` 或全部 8 次 `F_FULLFSYNC` 返回。Strata 对一个卷同步，APFS 对 8 个文件分别同步。表中同步次数只计主文件，未计 SQLite 回滚日志的同步。速率单位为次/秒。

| 写入次数 | 实现 | 前台 | 含同步 | 末次同步耗时 ms | 写入期间同步次数 | 全部同步次数 |
| ---: | --- | ---: | ---: | ---: | ---: | ---: |
| 128 | APFS | 320,134 | 3,596 | 35.31 | 0 | 8 |
| 128 | LayerFS | 93,550 | — | — | — | — |
| 128 | SQLite 旧版 | 62.6 | 62.1 | 16.06 | 127 | 128 |
| 128 | **SQLite 新版** | **643,889** | **6,729** | 18.81 | 0 | 1 |
| 128 | LOG 旧版 | 118.8 | 118.0 | 8.02 | 254 | 256 |
| 128 | **LOG 新版** | **778,116** | **9,945** | 12.72 | 0 | 2 |
| 128 | LOG 逐笔 WAL | 33,437 | 7,930 | 12.31 | 0 | 2 |
| 8,192 | APFS | 642,522 | 155,916 | 39.79 | 0 | 8 |
| 8,192 | LayerFS | 95,517 | — | — | — | — |
| 8,192 | SQLite 旧版 | 61.4 | 61.4 | 15.91 | 8,191 | 8,192 |
| 8,192 | **SQLite 新版** | **973,105** | **136,938** | 51.01 | 0 | 1 |
| 8,192 | LOG 旧版 | 112.8 | 112.8 | 7.99 | 16,382 | 16,384 |
| 8,192 | **LOG 新版** | **1,790,243** | **131,941** | 57.02 | 0 | 2 |
| 8,192 | LOG 逐笔 WAL | 10,154 | 10,017 | 8.94 | 16 | 18 |

前台吞吐相对 LayerFS，SQLite 在短批次和长批次分别为 6.88 倍和 10.19 倍，LOG 分别为 8.32 倍和 18.74 倍。LayerFS 的进程内 Workspace 探针没有等价的持久化确认点，无法用它计算含同步倍率。

长批次中，SQLite 用约 8.42 ms 接受 32 MiB 输入，末次提交的中位耗时为 51.01 ms。LOG 分别为 4.58 ms 和 57.02 ms。原先的末次提交只处理最后一笔，其他等待已分散在前 8,191 次写入中。当前进一步优化长批次，应重点看页合并、校验、元数据发布和主文件同步。各列独立取中位数，耗时相加可能与吞吐反推的总时间略有差异。

[多文件基准](wal-perf.cc) 在计时外生成相同的随机输入和位置，关闭后台定时提交及定时 GC。新版、APFS 和 [LayerFS](layerfs-multi.rs) 各跑 3 组，每组 3 轮，取全部 9 个样本的中位数。旧版取同日[前一轮对照](COMPARISON.md)的 3 个样本。Strata 和 APFS 重开后比对每个字节，Strata 还执行 `VerifyStorage`。LayerFS 在工作区内比对全部字节。汇总中也保留单文件对照，单文件的部分指标低于前次测量。

## 256 MiB 顺序写

使用 4,096 次 64 KiB 写入，文件大小是默认写回预算的两倍。每个后端在同机交替运行新旧引擎 4 组，每组 3 轮。奇数组先跑旧版，偶数组先跑新版。旧版来自修改前保留的引擎源码，沿用新版计时程序和计数器声明，未移植写入优化。每轮同时运行原生 APFS 对照。

| 实现 | 旧版前台 MiB/s | 新版前台 MiB/s | 旧版含同步 MiB/s | 新版含同步 MiB/s | 逐对含同步增幅 | 提交次数 | 主文件同步次数 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| SQLite | 1,494 | **1,872** | 890 | **1,053** | +15.6% | 3 → 2 | 3 → 2 |
| 同轮 APFS | 4,912 | 4,868 | 1,730 | 1,754 | +2.4% | — | 1 → 1 |
| LOG | 1,027 | **1,312** | 537 | **655** | +16.9% | 3 → 2 | 6 → 4 |
| 同轮 APFS | 4,705 | 4,671 | 1,659 | 1,668 | +2.9% | — | 1 → 1 |

吞吐列为各自 12 个样本的中位数。增幅列先按组号和轮次配对，计算每对新版相对旧版的变化，再取 12 个百分比的中位数。因此用两列吞吐直接相除会得到不同的值。SQLite 的 12 对含同步结果中有 12 对提高，LOG 有 11 对提高。独立重测的 [LayerFS](layerfs-bulk.rs) 前台中位数为 886 MiB/s。新版 SQLite 和 LOG 前台分别为它的 2.11 倍、1.48 倍，均低于 3 倍。两种后端含同步吞吐也都低于同轮 APFS。

- 原来完整文件超过缓存上限时会多走一次直接写。现在前 128 MiB 和后 128 MiB 各自成批。计时到最后一次写返回时，前一批的同步已经完成。
- 每轮 256 MiB 数据中有 254.5 MiB 直接从未压缩的稳定输入写入容器，少了一次正文拷贝。宿主写调用次数没有下降。扣除主文件同步的总耗时中位数，SQLite 从 174.7 降至 146.4 ms，LOG 从 118.4 降至 83.0 ms。剩余耗时仍包含其他 I/O。
- 主文件同步时间占每轮总时间的比例取中位数，新版 SQLite 约为 40%，新版 LOG 约为 79%。初测时 APFS 出现明显波动，最慢一组的中位数只有 279 MiB/s。已另存[初测全部样本](results/20261215-write-group/bulk-initial.csv)，上表只使用随后完整的交替对照，各组均未删除慢样本。

[大文件汇总](results/20261215-write-group/bulk-summary.csv) 还包含顺序读、随机读写和写后复读。`front_rate` 只计写调用，`rate` 在写测试中计入组末同步。顺序操作的单位为 MiB/s，随机操作为次/秒。`sync_us` 和 `total_us` 分别是主文件同步耗时和总耗时，单位为微秒。`direct_bytes` 是省掉中间拷贝的正文大小。`host_writes` 是内容区宿主写调用计数。

## 写回边界与恢复

- [写缓冲](../../components/strata/fs/write-buffer.cc) 按写句柄保存独立的页、覆盖区间和可见长度。默认最多 64 个不同文件共用 128 MiB 写回预算。可通过 [Options](../../components/strata/fs/options.h) 的 `writeback_files_`、`writeback_bytes_` 和 `writeback_interval_ms_` 设置。整文件缓存和元数据缓存另计。修改无需迁移磁盘格式。
- 同组文件保留独立的写时复制修订号，一个数据库事务提交所有引用。其他句柄在提交前也能读到对应文件的最新内容。超过预算、切换到同一文件的另一写句柄、部分元数据操作、同步操作及版本操作可能提前提交。关闭写句柄可以只提交对应文件。需要明确事务范围时使用 `Batch`。
- 大文件按整页追加时先记录连续字节范围，随机覆盖或提交时再生成页记录。[内容分配器](../../components/strata/fs/arena.cc) 只在本次合并期间借用稳定的整页输入。压缩数据和临时页保留独立缓冲。每个文件合并结束前写出借用的数据，失败可撤销时保留各文件的写入以供重试。
- 普通缓冲写返回后仍可能丢失未持久化的尾部。需确认落盘时检查 `Flush` 或 `Fsync` 的返回值。逐笔 LOG WAL、同步写和关闭写缓冲的会话继续沿用各自的策略。测试未开启免同步模式。
- [分组回归](grouped.cc) 覆盖 8 文件重叠写、跨页读取、独立句柄、追加、不同预算、空间不足后重试、快照切换、回滚和重开比对。[中断测试](recovery.cc) 覆盖 575 个中断位置，其中多文件事务在 SQLite 有 32 个位置、LOG 有 7 个。多文件场景在每处检查进程被杀、仅保留上次同步镜像和部分写入三种情况。117 个多文件恢复检查均只读到完整旧状态或完整新状态。未做物理断电实验，也未覆盖硬件损坏。
- Release 的 13 项测试通过。另在 LOG 上运行基础与分组测试。关闭历史、读缓存、性能计数、压缩和去重后，两种后端仍通过分组测试。Apple Clang 17 的 ASan 在本机启动时卡住，改用 Apple Clang 21，在禁用 mimalloc 和泄漏检测的构建中用 ASan 和 UBSan 检查 C++ 分组写路径，两个后端都通过。

## 复测

从仓库根目录运行以下命令。测试仅创建临时卷。三次执行各生成三轮样本，保留正常同步策略。若要做新旧配对，需要在修改前后分别保留对应版本，并使用相同的 [bulk.cc](bulk.cc) 和 [profile.h](../../components/strata/fs/profile.h) 构建。LayerFS 使用[上轮相同的源码提交](COMPARISON.md) `4ae22f344b03be114a1fbb05c16fb16df08614dc`，通过 [compare-layerfs.py](compare-layerfs.py) 的 `build` 和 `probe` 各跑三组 `layerfs-multi` 与 `layerfs-bulk`。各方均直接调用接口，未经过挂载层。

```sh
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
    xmake build -j 8
    xmake test -j 1
    cd "$NXR_TEST_RUN_DIR"
    b="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
    STRATA_TEST_BACKEND=log "$b/strata_grouped"
    STRATA_TEST_BACKEND=log "$b/strata_tests"
    "$b/strata_recovery"
    for n in 1 2 3; do
        "$b/strata_wal-perf" compare
        if test "$n" = 2; then modes="sqlite log"; else modes="log sqlite"; fi
        for mode in $modes; do
            STRATA_TEST_BACKEND=$mode "$b/strata_bulk" group-profile
        done
    done
'
```
