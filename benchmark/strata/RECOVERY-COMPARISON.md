# Strata 和 LayerFS 故障恢复对照

2026-12-15 · Apple M4 · macOS 26.6.2 · APFS · arm64 Release

**双方在 10,414 组有效配对强杀中均未观察到已确认历史丢失、混合内容或重开失败。** 这个样本不能证明任何一方可靠性更高。LayerFS 在此组计划内另有 6 次创建 Store 时被拒绝，均发生在强杀之前。没有把这些初始化失败算成数据损坏，也没有算作通过。

## 一致的进程强杀条件

- [Strata 写入器](receipt.cc) 使用默认 LOG 缓冲配置，调用 `File::WriteAt` 和 `CreateVersion`。[LayerFS 写入器](layerfs-receipt.rs) 使用 [4ae22f3](https://github.com/Ephemeral-AI-Lab/layerfs/tree/4ae22f344b03be114a1fbb05c16fb16df08614dc) 公开 SDK，通过本地 SQLite Store 调用 `file.write`。进程内 VFS 性能测试没有用于验证持久化。
- [控制器](compare-recovery.py) 为每次尝试建立独立目录。先写两版 4 KiB 文件，分别由重复字节 a 和 b 组成。父进程取得两个已确认 ID 后通知子进程开始覆盖为 c。两个后端的每对测试使用同一个计划延迟，先后顺序轮换。延迟从 0、50、250、500、1,000、2,000、4,000、8,000、16,000、32,000 微秒中抽取。实际调度时间见 CSV。单次延迟不保证两个后端恰好位于同一个内部阶段。
- 主轮 10,000 组随机延迟和 200 组确认后强杀，独立补充轮 200 组随机延迟和 20 组确认后强杀。每个有效样本均检查进程确实由 `SIGKILL` 终止。若第三次操作在计划强杀前已经交付回执，也按已确认记录处理。
- 新读进程逐字节校验所有已收到的历史 ID。无第三次回执时，活动文件允许完整的 b 或 c。有回执时，活动文件和第三份历史必须都是 c。任何不完整内容、无法读取的已确认版本、重开失败都视为异常。Strata 同时执行 `VerifyStorage`。LayerFS 的存储级 `store.verify` 另外在定点和半写扫测执行。
- 下表前三个数字按各自尝试计数。恢复状态和最右列只统计双方都成功进入强杀和重开流程的配对。最后一列包含在已确认新版中。旧版和新版占比受执行速度影响，不代表可靠性排名。

| 引擎 | 计划 | 初始化失败 | 有效强杀 | 配对中未确认、回到旧版 | 配对中未确认、保留新版 | 配对中已确认、保留新版 | 其中专门等回执后强杀 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Strata | 10420 | 0 | 10420 | 7833 | 1863 | 718 | 220 |
| LayerFS | 10420 | 6 | 10414 | 10125 | 38 | 251 | 220 |

[主轮 CSV](results/20261215-default/paired.csv) · [补充轮 CSV](results/20261215-default/supplement.csv) · [建库拒绝原文](results/20261215-default/setup-refusals.txt)

## 指定实际 I/O 边界

[观察器](receipt-io.cc) 使用两个引擎各自链接的 SQLite VFS，作用范围仅为测试写进程。Strata LOG 通过 VFS 访问单文件。LayerFS 追踪主库、回滚日志及 WAL。先在独立卷完整执行一次校准，再按各自实际调用次数选择第一次、中间和最后一次读、写、同步、缩尾前后。半写用同一层的原始写函数，只交付请求的前一半字节，随后阻止该调用返回并由父进程强杀。仅对这组测试启用插桩。

重开后检查两版已确认内容、当前文件名集合、大小和字节，批量事务要求两项修改同时可见或同时缺失。Strata 检查 `VerifyStorage`，LayerFS 运行 `store.verify` 并要求 `status=ok`。双方通过的有效强杀分别为 **127 次和 245 次**，包含半写 25 次和 27 次。各自 I/O 数量和文件布局不同，强杀位置按事件类别匹配，未发生的边界不计入有效样本。LayerFS 有 19 个校准位置在正式执行时未出现，另 2 次建库时拒绝。Strata 此轮没有这两类记录。

| 逻辑操作 | Strata 有效 | LayerFS 有效 | Strata 其中半写 | LayerFS 其中半写 | LayerFS 未命中 | LayerFS 建库拒绝 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 覆盖文件 | 17 | 23 | 3 | 1 | 0 | 2 |
| 新建文件 | 13 | 24 | 3 | 3 | 0 | 0 |
| 创建目录 | 10 | 21 | 2 | 2 | 3 | 0 |
| 改名 | 10 | 23 | 2 | 3 | 0 | 0 |
| 删除 | 10 | 23 | 2 | 3 | 2 | 0 |
| 文件复制 | 10 | 25 | 2 | 3 | 0 | 0 |
| 缩至 251 B | 13 | 20 | 3 | 2 | 4 | 0 |
| 清零 | 10 | 25 | 2 | 3 | 0 | 0 |
| 写文件并建目录的单个事务 | 17 | 25 | 3 | 3 | 0 | 0 |
| 读旧版 | 2 | 10 | 0 | 2 | 9 | 0 |
| 整理存储 | 15 | 26 | 3 | 2 | 1 | 0 |

| 底层事件 | Strata 强杀 | LayerFS 强杀 |
| --- | ---: | ---: |
| before-read | 5 | 33 |
| after-read | 5 | 32 |
| before-write | 25 | 29 |
| after-write | 25 | 27 |
| before-sync | 21 | 27 |
| after-sync | 21 | 29 |
| before-truncate | 0 | 20 |
| after-truncate | 0 | 21 |
| half-write | 25 | 27 |

LayerFS 用 `file.write` 写回保留前缀或空内容来实现缩短和清零，Strata 用 `Truncate`。批量操作使用 `Batch` 与 `file.apply`，整理使用 `Compact` 与 `store.compact`。两者具体算法不同。上表的底层 truncate 指宿主文件的物理截短，不等同于应用层的逻辑缩短。

### 半写补测和测试装置说明

单独对一次完整替换逐个扫描校准得到的所有写序号。Strata 有效 3 次，LayerFS 有效 74 次，均通过校验。LayerFS 未命中 3 次、建库拒绝 0 次。前一轮未完成的 LayerFS 第 1、38 次写入在本轮均实际截断并通过。原始记录见 [定点 CSV](results/20261215-default/boundaries.csv) 与 [半写扫描 CSV](results/20261215-default/torn-writes.csv)。

更早的测试装置一次在等待 SIGSTOP 和 SIGKILL 时停滞，另有三次后台线程报出定点事件后，主线程在父进程发信号前结束。已改成阻塞命中线程，并在发布事件和完成通知之间互斥。无效尝试未计入上表。[较早的 I/O 复核](results/20261215-default/io-verified.csv) 另有一次建库拒绝，不计入本轮定点统计。所有建库拒绝均报 `store.create` 的 `seal allocation extent transfer: EPERM`。这是本机对 [LayerFS 文件区间转移](https://github.com/Ephemeral-AI-Lab/layerfs/blob/4ae22f344b03be114a1fbb05c16fb16df08614dc/engine/crates/layerfs-persistence/src/backend/sqlite/lifecycle/seal_allocation.rs#L104-L148) 的拒绝，未确定根因。

## 各自额外覆盖的故障

- Strata 默认参数在 [20 类任务](faults.cc) 各 500 次共 [10,000 次随机强杀](results/20261215-default/faults.csv)，加 [200 次确认后强杀](results/20261215-default/ack.csv) 全部通过。随机组 1,138 次命中工作线程，2,470 次维护后再次重开。首次恢复共对照 20,005 份历史镜像。默认组未人为缩小写回预算，交替写场景没有强制耗尽 128 MiB。另有 [14 项回归](results/20261215-default/checks.txt)，覆盖多种后端和故障模型。
- LayerFS 的 [SQLite 提交中断测试](https://github.com/Ephemeral-AI-Lab/layerfs/blob/4ae22f344b03be114a1fbb05c16fb16df08614dc/engine/crates/layerfs-store-service/tests/commit_abort/sqlite_fused_aborts.rs) 实际运行通过，9 个表分别触发事务中止并检查后续提交与审计。[本机输出](results/20261215-default/layer-aborts.txt)
- 两套接口无法逐项等同。Strata 的工作区回滚、保留数裁剪、写回定时器、后台 GC 和文件描述符同步等没有在 LayerFS 上进行一一等价的内部故障对照。此轮未覆盖真实断电、硬件缓存掉电、所有可能的写入重排、长期硬盘损坏、PostgreSQL 或挂载式守护进程故障。没有证据推断零故障概率或全面优于另一引擎。

## 复测

在仓库根目录设置 `LF` 为指定提交的本地检出路径。脚本使用临时目录，所有强杀限于控制器自己启动的子进程。以下命令每次单独运行一个矩阵。若有建库拒绝或校验失败，程序返回非零并保留已完成的逐项结果。未命中的序号单独记录。跑下一矩阵前先检查本次失败原因。

```sh
export LF=/path/to/layerfs
export OUT="$(mktemp -d)"
export SELECT=paired
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
  xmake build -j 6 strata_receipt
  b="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
  case "$SELECT" in
    paired) set -- --count 10000 --confirmed 200 --jobs 7 --seed 1215 ;;
    supplement) set -- --count 200 --confirmed 20 --jobs 2 --seed 1216 ;;
    boundaries) set -- --native --jobs 2 ;;
    torn-writes) set -- --write-sweep --jobs 1 ;;
  esac
  python3 -B benchmark/strata/compare-recovery.py "$b/strata_receipt" --checkout "$LF" --output "$OUT/$SELECT.csv" "$@"
'
```

Strata 独立测试用 `STRATA_TEST_BACKEND=default strata_faults 10000 301215` 和 `STRATA_TEST_BACKEND=default strata_faults 200 301216 acknowledged`。LayerFS 单项测试在外部检出内运行 `cargo test --locked --release -p layerfs-store-service --test commit_abort sqlite_fused_aborts::a_sqlite_commit_aborted_at_each_table -- --exact --nocapture`。
