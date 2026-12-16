# Strata 本地复验

从仓库根目录运行。命令使用临时构建目录，结果目录应由本次运行独占。所有压力测试只操作新建测试卷和子进程。大规模强杀、覆盖率收集和吞吐对照应分开运行，以免把并发负载带入性能数据。以下为 macOS arm64 的 Release 路径。

## 真实图片、音频与视频

[媒体测试结果和原始数据](results/20261216-media/README.md)区分整库导入导出、实际磁盘分配、重复内容以及打开文件后的随机和顺序访问。使用独立临时目录，保留足够空间容纳原始样本、整库副本、存储和导出。设置 `LAYERFS_CHECKOUT` 和 `LAYERFS_BIN` 指向同一版本的外部源码及 Release CLI。需要 Python 3.10 以上、Rust 构建工具和足够的打开文件数上限，原生测试同时打开同一类别中的全部文件。

```sh
export OUT="$(mktemp -d)"
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
  b="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
  xmake build -j 6 strata_media
  xmake build -j 6 strata_media-io
  cp "$b/strata_media" "$b/strata_media-io" "$OUT/"
'
python3 -B benchmark/strata/media-corpus.py "$OUT/data" "$PWD" /System/Library /System/Applications
python3 -B benchmark/strata/compare-media.py "$OUT/data" "$OUT/strata_media" "$LAYERFS_BIN" "$OUT/stores.csv"
python3 -B benchmark/strata/compare-media.py "$OUT/data" "$OUT/strata_media" "$LAYERFS_BIN" "$OUT/mixed.csv" --kinds mixed
python3 -B benchmark/strata/compare-media.py "$OUT/data" "$OUT/strata_media" "$LAYERFS_BIN" "$OUT/duplicates.csv" --rounds 1 --kinds mixed double
python3 -B benchmark/strata/compare-media-io.py "$OUT/data" "$OUT/strata_media-io" "$LAYERFS_CHECKOUT" "$OUT/io"
```

可用自选素材目录替换采集命令中 `"$OUT/data"` 之后的路径。脚本按扩展名分类、按内容去重，同一批次共享一份清单。跨机器对照前先比较 `manifest.csv`。随机写仅更改临时库中的字节，原始素材始终只读。

## 大批修改后的回读和同步延迟

[完整报告与原始数据](results/20261216-replay/README.md)采用首节的绝对路径 `OUT`、同一份素材和同一份外部 LayerFS 源码。以下命令都从项目根目录执行，按顺序独占运行。常规与加压套件各跑五轮。

在独立源码副本中运行第一段。只还原本轮引擎改动以保留同一份尾延迟测试程序。旧版媒体程序和本版使用同一份测试源码。两目录通过同一绝对路径 `OUT` 共享素材和程序。

```sh
git apply --check benchmark/strata/results/20261216-replay/baseline.patch
git apply --include='components/strata/fs/*' benchmark/strata/results/20261216-replay/baseline.patch
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
  b="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
  for name in media media-io writeback
  do
    xmake build -j 6 "strata_$name"
    cp "$b/strata_$name" "$OUT/before-$name"
  done
'
```

回到未回退的源码，运行以下命令。首节已经编译常规 Release 媒体程序。写入压力程序使用独立的 4 MiB 缓存和 4 MiB 写回额度，关闭测试卷的计时写回与定时 GC。每一组都新建卷，使用 6 MiB 不重复的随机覆盖，重新打开后核对 12 MiB 当前内容和 12 MiB 历史内容。常规媒体测试保持默认配置。

```sh
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
  b="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
  xmake build -j 6
  cp "$b/strata_writeback" "$OUT/after-writeback"
  xmake test -v -j 2
  "$b/strata_wal" 64
'
python3 -B benchmark/strata/compare-media-io.py "$OUT/data" "$OUT/strata_media-io" "$LAYERFS_CHECKOUT" "$OUT/replay-heavy" --baseline "$OUT/before-media-io" --rounds 5 --kinds audio image video --revisit --requests 32768
python3 -B benchmark/strata/compare-media-io.py "$OUT/data" "$OUT/strata_media-io" "$LAYERFS_CHECKOUT" "$OUT/replay-normal" --baseline "$OUT/before-media-io" --rounds 5 --kinds audio image video
python3 -B benchmark/strata/media-compat.py "$OUT/data" "$OUT/before-media" "$OUT/strata_media" "$OUT/replay-compat.csv"
python3 -B benchmark/strata/flush-tail.py "$OUT/before-writeback" "$OUT/after-writeback" "$OUT/replay-tail.csv" --rounds 300
```

以下两条验收命令分别输出各项倍数。任意一轮未达标时退出码为 1。另行分析调用次数时，按下文方法为两个版本分别编译 `--strata_io_costs=y`，再运行 `media-costs.py`，使用 `--controls default --rounds 2 --kinds audio image video --revisit --requests 32768`。

```sh
python3 -B benchmark/strata/media-targets.py "$OUT/replay-heavy/trials.csv" --rounds 5 --revisit --require-3x
python3 -B benchmark/strata/media-targets.py "$OUT/replay-normal/trials.csv" --rounds 5 --require-3x
```

## 缓存压力下的顺序读写

复验这一节和更早的历史版本时，在独立副本中先完整运行 `git apply benchmark/strata/results/20261216-replay/baseline.patch`，然后再按各节说明还原更早的改动。

[五轮对照、扩展随机访问与导出校验](results/20261216-stream/README.md)沿用首节中的绝对路径 `OUT`、素材和常规 Release 构建。在独立的本地源码副本中，将引擎恢复到本轮改动之前。保留测试程序以便两边使用同样的诊断开关。不要在日常工作目录里回退文件。

```sh
git apply --check benchmark/strata/results/20261216-stream/baseline.patch
git apply --include='components/strata/fs/*' benchmark/strata/results/20261216-stream/baseline.patch
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
  b="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
  xmake build -j 6 strata_media-io
  xmake build -j 6 strata_media
  cp "$b/strata_media-io" "$OUT/before-media-io"
  cp "$b/strata_media" "$OUT/before-media"
'
```

回到本版源码，依次执行以下命令。将 `--rounds` 和 `--revisit` 同步传给验收脚本。脚本检查每轮样本是否配对，逐行报告最慢轮和最快轮的倍数。加上 `--require-3x` 后只要任一分类、阶段或轮次低于三倍就以 1 退出，完整报告仍可读取。这个门槛只验证前台工作区操作。

```sh
python3 -B benchmark/strata/compare-media-io.py "$OUT/data" "$OUT/strata_media-io" "$LAYERFS_CHECKOUT" "$OUT/flow" --baseline "$OUT/before-media-io" --rounds 5 --kinds audio image video
python3 -B benchmark/strata/media-targets.py "$OUT/flow/trials.csv" --rounds 5
python3 -B benchmark/strata/compare-media-io.py "$OUT/data" "$OUT/strata_media-io" "$LAYERFS_CHECKOUT" "$OUT/extended" --baseline "$OUT/before-media-io" --rounds 3 --kinds audio image video --revisit --requests 32768
python3 -B benchmark/strata/media-targets.py "$OUT/extended/trials.csv" --rounds 3 --revisit
python3 -B benchmark/strata/compare-media-io.py "$OUT/data" "$OUT/strata_media-io" "$LAYERFS_CHECKOUT" "$OUT/traffic" --rounds 1 --kinds audio image video --traffic --layer-traffic
python3 -B benchmark/strata/media-read-settings.py "$OUT/data" "$OUT/strata_media-io" "$OUT/stream-reopen.csv" --baseline "$OUT/before-media-io" --settings default --rounds 3 --requests 32768 --kinds audio image video
python3 -B benchmark/strata/media-compat.py "$OUT/data" "$OUT/before-media" "$OUT/strata_media" "$OUT/compat-stream.csv"
python3 -B benchmark/strata/compare-media.py "$OUT/data" "$OUT/strata_media" "$LAYERFS_BIN" "$OUT/stream-committed.csv" --rounds 3 --kinds audio image video
```

在两份源码中分别使用下节的 `--strata_io_costs=y` 命令，输出到各自独立的路径。使用 `media-costs.py` 并传入 `--controls default spill512 --rounds 3 --kinds audio image video`。诊断组 `spill512` 只改变 `spill_wal_bytes_`，不增加内存额度。本版可在下节的常规测试命令中追加 `"$b/strata_wal" 32`，只向本次测试的子进程发送终止信号。

## 前缀试压、串行和并行帧

复验以下历史版本时，先在独立副本中完整应用 `git apply benchmark/strata/results/20261216-stream/baseline.patch`，再从该副本准备两套源码。

[前缀策略实测与数据范围](results/20261216-prefix/README.md)使用上面的素材准备步骤。对比两个版本时，在独立的源码副本中按下列命令构建改动前的程序。补丁会删除该副本里的新并行头文件。两个源码目录共用同一个绝对路径 `OUT`，原工作目录保持当前源码。

```sh
git apply --check benchmark/strata/results/20261216-prefix/baseline.patch
git apply benchmark/strata/results/20261216-prefix/baseline.patch
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
  b="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
  xmake build -j 6 strata_media-io
  xmake build -j 6 strata_media
  cp "$b/strata_media-io" "$OUT/before-media-io"
  cp "$b/strata_media" "$OUT/before-media"
'
```

回到当前源码，使用首节生成的常规 Release 程序。编解码对照不执行卷读写，输入取自上面生成的单个平铺分类目录，单类最多 1 GiB。四种组合轮换八轮，每个压缩页都解码并逐字节比较。`legacy` 为直方图加串行，`histogram` 为直方图加并行，`serial` 为前缀试压加串行，`default` 为前缀试压加并行。这里的串行路径也使用修正后的单帧缓冲区，整卷对照里的 `before` 才是改动前的二进制。

```sh
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
  b="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
  xmake build -j 6 strata_slices
  xmake build -j 6 strata_compression
  "$b/strata_slices"
  for kind in audio image video
  do
    "$b/strata_compression" --codecs "$OUT/data/$kind" > "$OUT/$kind-codec.csv"
  done
  xmake build -j 6
  xmake test -v -j 2
'
python3 -B benchmark/strata/compare-media-io.py "$OUT/data" "$OUT/strata_media-io" "$LAYERFS_CHECKOUT" "$OUT/paired5" --baseline "$OUT/before-media-io" --rounds 5 --kinds audio image video
python3 -B benchmark/strata/media-read-settings.py "$OUT/data" "$OUT/strata_media-io" "$OUT/reopen.csv" --baseline "$OUT/before-media-io" --settings default --rounds 3 --requests 32768 --kinds audio image video
python3 -B benchmark/strata/media-compat.py "$OUT/data" "$OUT/before-media" "$OUT/strata_media" "$OUT/compat-prefix.csv"
python3 -B benchmark/strata/compare-media.py "$OUT/data" "$OUT/strata_media" "$LAYERFS_BIN" "$OUT/committed.csv" --rounds 3 --kinds audio image video
```

`media-read-settings.py --baseline` 对每个类别和种子交替两个版本的先后顺序，在 CSV 末尾增加 `build` 字段。省略时保持原有单版本列。带计时器的 `media-costs.py --controls` 也接受前述四组开关以及 `whole`（关闭分帧写入）。各个命令使用全新的输出路径，已存在的结果不会被重复追加。

单独测量宿主传输、编解码和同步所用的时间。这个构建只用于分阶段归因。

```sh
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n --strata_io_costs=y -- sh -ec '
  xmake build -j 6 strata_media-io
  cp "$NXR_TEST_RUN_DIR/build/macosx/arm64/release/strata_media-io" "$OUT/prefix-costs"
'
python3 -B benchmark/strata/media-costs.py "$OUT/data" "$OUT/prefix-costs" "$OUT/prefix-times" --controls default legacy --rounds 3 --kinds audio image video
```

## 压缩页局部读取与新旧版本兼容性

复验此历史结果时，在两份独立副本中先应用上一节的 `20261216-prefix/baseline.patch` 回到分帧版。以下步骤从分帧版开始。

[结果及边界](results/20261216-seekable/README.md)使用上面生成的 `OUT/data` 和同一份 LayerFS 源码。请在另一份包含本次代码的独立副本里运行以下命令编译本轮优化前的基准，`OUT` 指向同一个临时目录。补丁会改动该副本中的引擎和切片测试。

```sh
git apply --check benchmark/strata/results/20261216-seekable/baseline.patch
git apply benchmark/strata/results/20261216-seekable/baseline.patch
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
  b="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
  xmake build -j 6 strata_media-io
  xmake build -j 6 strata_media
  cp "$b/strata_media-io" "$OUT/before-media-io"
  cp "$b/strata_media" "$OUT/before-media"
'
```

回到本轮源码，用上一节的常规 Release 构建。以下命令分开运行，避免把导入导出和回归测试带来的磁盘压力算进读取吞吐。三方加旧版一共四个参与者，每轮按类别轮换顺序。

```sh
python3 -B benchmark/strata/compare-media-io.py "$OUT/data" "$OUT/strata_media-io" "$LAYERFS_CHECKOUT" "$OUT/ab5" --baseline "$OUT/before-media-io" --rounds 5 --kinds audio image video
python3 -B benchmark/strata/media-compat.py "$OUT/data" "$OUT/before-media" "$OUT/strata_media" "$OUT/compat.csv"
for build in before-media-io strata_media-io
do
  python3 -B benchmark/strata/media-read-settings.py "$OUT/data" "$OUT/$build" "$OUT/$build-reopen.csv" --settings default --rounds 3 --requests 32768 --kinds audio image video
done
```

## 缓存阈值和媒体读取复验

[分档、实测表格与原始记录](results/20261216-media-reads/README.md)使用上一节的 `OUT`、`data`、`strata_media-io` 和 `LAYERFS_CHECKOUT`。每个输出目录或 CSV 需要使用新名字。只测当前版本时可去掉所有 `--baseline "$BEFORE"`，这样只运行 APFS、Strata 和 LayerFS。复现本节原始版本时，先在独立副本按上一节应用一次 `20261216-seekable/baseline.patch` 退回压缩子帧优化之前。需要更早的旧版对照时，再在这一副本根目录运行 `git apply --check benchmark/strata/results/20261216-media-reads/baseline.patch`，再在该副本执行 `git apply` 应用同一补丁，按上一节编译另一个 `strata_media-io` 并将 `BEFORE` 指向它。补丁仅撤去本轮读取优化，仍保留动态额度逻辑，在这批小于 10 GiB 的卷上仍为 128 MiB。另一个 `without-stream.patch` 可单独用于对照预读窗口变更，两个补丁不能叠加。

```sh
python3 -B benchmark/strata/compare-media-io.py "$OUT/data" "$OUT/strata_media-io" "$LAYERFS_CHECKOUT" "$OUT/tiered" --traffic --baseline "$BEFORE"
python3 -B benchmark/strata/media-layout.py "$OUT/data" "$OUT/parts"
python3 -B benchmark/strata/compare-media-io.py "$OUT/parts" "$OUT/strata_media-io" "$LAYERFS_CHECKOUT" "$OUT/controlled" --revisit --traffic --baseline "$BEFORE"
python3 -B benchmark/strata/compare-media-io.py "$OUT/parts" "$OUT/strata_media-io" "$LAYERFS_CHECKOUT" "$OUT/repeat" --revisit --traffic --baseline "$BEFORE" --rounds 5 --kinds video-512-16 video-512-2048
python3 -B benchmark/strata/media-read-settings.py "$OUT/data" "$OUT/strata_media-io" "$OUT/geometry.csv" --kinds audio image video
python3 -B benchmark/strata/media-read-settings.py "$OUT/data" "$OUT/strata_media-io" "$OUT/geometry-long.csv" --settings default page16 page32 --requests 32768
```

`--revisit` 在第一次顺序扫描之前增加首次随机读与相同轨迹复读。测试顺序和旧媒体报告不同。只在相同阶段和相同请求下比较。`--traffic` 生成独立的 `traffic.csv`，其中 `content_bytes` 统计 Strata 从内容流提取的字节。

常规 `strata_workspaces` 已覆盖档位边界、并发申请、降档保留待写内容、实际工作区共享预算和逻辑稀疏文件。以下可选测试还会在临时文件内构造跨度超过 50 GiB 的稀疏 M4 内容区，包含 320 MiB 可压缩工作集。只在支持稀疏文件的 POSIX 宿主上开启。不要在不支持稀疏文件的卷上设置这个环境变量。

```sh
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
  b="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
  xmake build -j 6 strata_workspaces
  xmake build -j 6 strata_slices
  STRATA_TEST_SPARSE_TIERS=1 "$b/strata_workspaces"
  "$b/strata_slices"
  xmake build -j 6
  xmake test -v -j 2
'
```

## 区分元数据、压缩和工作区命中

[媒体访问归因结果和原始记录](results/20261216-io-costs/README.md)沿用上两节的 `OUT`、`data`、`parts`、`strata_media-io` 和 `LAYERFS_CHECKOUT`。外部 LayerFS 版本为 `4ae22f344b03be114a1fbb05c16fb16df08614dc`。先编译常规 Release，再单独打开耗时统计。两种构建都保持正常的持久化和校验策略。

```sh
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n --strata_io_costs=y -- sh -ec '
  xmake build -j 6 strata_media-io
  cp "$NXR_TEST_RUN_DIR/build/macosx/arm64/release/strata_media-io" "$OUT/strata-costs"
'
python3 -B benchmark/strata/media-costs.py "$OUT/data" "$OUT/strata-costs" "$OUT/media-costs" --release "$OUT/strata_media-io"
python3 -B benchmark/strata/media-costs.py "$OUT/parts" "$OUT/strata-costs" "$OUT/size-costs" --release "$OUT/strata_media-io" --revisit --kinds video-64-16 video-512-16 video-512-2048 --controls default release
python3 -B benchmark/strata/compare-media-io.py "$OUT/data" "$OUT/strata_media-io" "$LAYERFS_CHECKOUT" "$OUT/origin" --layer-traffic --traffic --kinds audio image video
python3 -B benchmark/strata/compare-media-io.py "$OUT/data" "$OUT/strata_media-io" "$LAYERFS_CHECKOUT" "$OUT/retest" --rounds 5 --kinds audio image video
python3 -B benchmark/strata/layerfs-codec.py "$OUT/data" "$LAYERFS_CHECKOUT" "$OUT/codec.csv"
```

`--layer-traffic` 在每个阶段的计时区间外取上游计数差。最后一条命令独立调用上游对象编码器和解码器，检查独立对象的存储方式和无缓存解码字节数。它不打开数据库，不测已提交仓库的吞吐。两条命令的 `--probe` 参数分别对应 `layerfs-media` 和 `layerfs-codec`，复用时需要同一源码版本与对应的探针。

## 百万文件随机访问

[百万文件分批写回与 LayerFS 对照](results/20261216-latency/README.md)包含逐轮计时和故障复验。[句柄与持续写入复验](results/20261216-descriptors/README.md)使用三个种子对比同一份卷上的新旧引擎。[先前的分散访问测试](results/20261216-fanout/README.md)按活跃文件数、寻址范围、请求量分别统计。以下命令为共享卷模式。每个测试目录只创建一次种子，每次运行复制到新的临时文件。请预留原卷、测试副本和写入增长所需的空间。关闭其他负载并串行运行以减少时间波动。

```sh
export OUT="$(mktemp -d)" STRATA_TEST_WORKSPACES=1
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
    xmake build -j 6 strata_grouped strata_fanout
    "$NXR_TEST_RUN_DIR/build/macosx/arm64/release/strata_grouped"
    cp "$NXR_TEST_RUN_DIR/build/macosx/arm64/release/strata_fanout" "$OUT/fanout"
'
for n in 65536 1000000
do
    "$OUT/fanout" seed "$OUT/seed-$n" "$n"
done
"$OUT/fanout" verify "$OUT/seed-65536" 65536
python3 -B benchmark/strata/fanout-faults.py "$OUT/fanout" "$OUT/faults.csv" --rounds 5
python3 -B benchmark/strata/fanout-faults.py "$OUT/fanout" "$OUT/timer.csv" --rounds 3 --timed
for seed in 6321 6322 6323
do
    for active in 4096 65536
    do
        for n in 65536 1000000
        do
            "$OUT/fanout" run "$OUT/seed-$n" 65536 "$active" 65536 "$seed" > "$OUT/$n-65536-$active-$seed.csv"
        done
        "$OUT/fanout" run "$OUT/seed-1000000" 1000000 "$active" 65536 "$seed" > "$OUT/1000000-1000000-$active-$seed.csv"
    done
    "$OUT/fanout" run "$OUT/seed-1000000" 1000000 1000000 65536 "$seed" > "$OUT/full-$seed.csv"
    "$OUT/fanout" run "$OUT/seed-1000000" 1000000 1000000 262144 "$seed" > "$OUT/long-$seed.csv"
done
STRATA_TEST_ENTROPY=1 "$OUT/fanout" seed "$OUT/raw" 1000000
STRATA_TEST_ENTROPY=1 "$OUT/fanout" run "$OUT/raw" 1000000 1000000 65536 6321 > "$OUT/raw.csv"
```

`run` 在种子目录后依次接收可选取的文件范围、随机抽出的常驻打开文件数、各稳态阶段的请求数、随机种子。首次读取阶段随机排列所有选中文件，后续阶段允许重复抽取。混合阶段一次操作包括一次写和一次独立选址的读。程序计入生成期望数据、比对和逐请求计时的开销。首次读取和重新打开均保留系统页缓存。每轮结束后关闭全部句柄，创建第二个快照，重新打开工作区，逐字节核对选中路径的当前状态与两份快照。

`run` 默认使用引擎原有配置。对比写回策略时可通过 `STRATA_FANOUT_FILES` 和 `STRATA_FANOUT_SLICE` 分别修改槽位上限和目标批量。计时表中的 `front_s`、`full_s` 为每秒操作数，后者含阶段末同步。`peak_batch` 统计前台最大批的槽位数，`materialize_ms` 和 `finish_ms` 分别统计写回准备和提交的总时间。`flush_` 前缀对应阶段末同步。计时包括期间的索引合并和磁盘等待，各列不可直接相加。后台批次只通过实际耗时和等待反映在结果中。

`--timed` 模式先写入 17,000 个文件，再跨批覆盖 5 个文件，在首片完成时、其后随机时间及同步回执后强杀。两次独立重开必须恢复到相同的完整前缀，核对当前字节、保留版本及存储一致性。最终前缀才可含第 2 次改写的内容。

`verify` 关闭定时提交来固定组边界，单测压缩缓存释放后编号失效、交错更新 17 个父目录的版本、别名、相同内容写入、部分改写、批量撤销、删除重建、快照和回滚。故障脚本仅在 POSIX 系统执行，使用独立子进程及临时目录。它在待提交、提交附近和同步确认后发送 SIGKILL，在两次独立打开中逐文件核对结果。对照本轮改动前的引擎时，在独立的源码副本上使用[本轮回退补丁](results/20261216-latency/baseline.patch)，保留同一测试程序和种子。更早的[首次测试补丁](results/20261216-fanout/baseline.patch)仅适用于当时的代码。补丁仅供测试源码副本使用。

### 给 LayerFS 重放百万文件请求

在上面的种子卷与可执行文件仍存在时，设置 `LF` 为下节指定版本的源码根目录。在安装了 Rust 和 LayerFS 所需依赖的环境中运行。脚本通过 Cargo 构建上游库，调用上游的工作区测试接口。需要额外的临时空间存放一百万个 4 KiB 文件的 Overlay 和构建产物。

```sh
"$OUT/fanout" run "$OUT/seed-1000000" 1000000 1000000 262144 6321 > "$OUT/shared-trace.csv"
python3 -B benchmark/strata/compare-fanout.py "$LF" "$OUT/fanout" "$OUT/layer-fanout" \
    --files 1000000 --requests 262144 --seed 6321
```

`fanout trace - 1000000 1000000 262144 6321` 将同一个生成函数产生的打乱顺序、目标编号与配对编号写到标准输出。对照脚本保存请求序列的 SHA-256、计时及逐文件校验结果。两边都使用可压缩记录。LayerFS 用默认工作区缓存和当前 Overlay，操作后读取全部当前文件。Strata 另有持久化种子卷、旧快照、每阶段 Flush 和重开后的完整历史校验。这里仅比较各自的前台数据调用，查路径和私有句柄的开关语义不同，未给出该操作的倍率。

## 与 LayerFS 比较

准备 [LayerFS 4ae22f3](https://github.com/Ephemeral-AI-Lab/layerfs/tree/4ae22f344b03be114a1fbb05c16fb16df08614dc) 的本地工作区和相同版本的发行 CLI，设置 `LF`、`LF_CLI`、`OUT`、`INPUT` 为绝对路径。先创建空的 `OUT`，`INPUT` 为待测真实文件。可重复提供 `--file`。脚本会复用同一次编译的上游库并分别创建全新存储。

```sh
export LF LF_CLI OUT INPUT
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
    xmake build -j 6
    b="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
    python3 -B benchmark/strata/compare-release.py "$LF" "$LF_CLI" "$OUT/matrix" --file "$INPUT"
    python3 -B benchmark/strata/compare-history-space.py "$b/strata_daily" "$LF_CLI" --versions 32 > "$OUT/history.csv"
'
```

[compare-release.py](compare-release.py) 对 39 项 VFS 循环、16 档多文件交替读写、6 项分支 API 和 6 项真实文件合并的前台中位数做逐项判断。任何一项低于 3 倍、缺少测量或任何一份 Strata 卷实际占用不小于对应 LayerFS 存储都会以非零状态退出。读回校验失败也会终止。分支涉及两种不同的 API 开销。对方没有对应的 Flush 测量，同步结果单列。历史空间比较脚本单独检查所有保留版本与整库实占。

本轮共享卷使用 `--workspaces --default-only`。后一个选项只略过额外的逐请求 WAL 对照，保留默认配置的前台与同步测量。复验时把上面的 `--file "$INPUT"` 换成以下参数。

```sh
--workspaces --default-only \
    --file components/strata/fs/database/sqlite/sqlite3.c \
    --file benchmark/ui/samples/chat/assets/coast.jpg \
    --file components/strata/README.md \
    --file benchmark/ui/samples/chat/assets/avatar-gu.jpg
```

### 多文件写回压力与旧版本

[交替读写基准](wal-perf.cc)和 [LayerFS 程序](layerfs-mixed.rs)对 64、65、128、256、512、1,024、2,048、2,049、4,096、4,097、8,192 个文件各测三轮，固定每轮 8,192 对。另对 16,384、16,385 和 32,768 个文件各测三轮，每轮 32,768 对。32,769 和 65,536 文件两档每轮 65,536 对，分别覆盖刚超过 128 MiB 及其两倍的活跃数据。每次对当前文件写 4 KiB，再读上一文件的 4 KiB。三分之一的读取命中上次写入位置，其余由同一种子独立选择。每个文件预填 `max(4096, floor(8 MiB / 文件数))` 字节，最后一个不完整的 64 KiB 数据段也会写入。两端在测量前各自预计算全部期望字节，每次读取均核对。测量后验证全部文件。Strata 另做关闭重开检查、存储结构检查和重开后重复计时。LayerFS 的 VFS 基准没有同等的同步或重开步骤。自动验收使用两边热缓存的前台吞吐，重开和显式同步后吞吐单列。

完整验收会生成 `wide-comparison.csv` 和两端的原始读数。可单独复算并检查三轮是否齐全、计时是否相符，以及每项是否达到三倍。

```sh
python3 -B benchmark/strata/compare-wide.py "$OUT/matrix/layer-default/wide.txt" "$OUT/matrix/default/wide.csv" "$OUT/check.csv"
```

用以下命令单独对比配置和检验恢复。选项 `limit64` 只将写文件上限改回 64，仍运行新引擎。`fixed` 对最大五档强制使用 32,768 个写文件槽位，可用于和旧版引擎在相同配置下比较。两个模式都不代替默认配置验收。固定 32,769 文件的试验从空文件快照开始，每个文件写入 1 字节或 4 KiB。写完再打版本，关卷重开、回滚、同步、再次重开后，核对当前文件、两份快照和离线 Doctor 结果。输出的提交耗时包含确定性数据生成，单次最慢写入只测 `Pwrite`。达到上限后同步次数可能受元数据检查点和实际内容布局影响。

```sh
export OUT
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
    xmake build -j 6 strata_wal-perf strata_pressure
    b="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
    export STRATA_TEST_BACKEND=default STRATA_TEST_WORKSPACES=1
    "$b/strata_wal-perf" limit64 > "$OUT/limit64.csv"
    "$b/strata_wal-perf" fixed > "$OUT/fixed.csv" 2> "$OUT/fixed.log"
    for width in 1 4096
    do
        for limit in 4096 1024 32768 8192 2048 16384 64
        do
            /usr/bin/time -l "$b/strata_pressure" ceiling "$width" "$limit" > "$OUT/grid-$width-$limit.csv" 2> "$OUT/grid-$width-$limit.log"
        done
    done
    "$b/strata_pressure"
    for trial in 1 2 3
    do
        case "$trial" in
            1) modes="4096:0 16384:0 16384:4096" ;;
            2) modes="16384:0 16384:4096 4096:0" ;;
            3) modes="16384:4096 4096:0 16384:0" ;;
        esac
        for mode in $modes
        do
            file="$OUT/test-$trial-${mode%:*}-${mode#*:}"
            /usr/bin/time -l "$b/strata_pressure" ceiling 4096 "${mode%:*}" "${mode#*:}" > "$file.csv" 2> "$file.log"
        done
    done
    python3 -B benchmark/strata/reference-faults.py "$b/strata_pressure" "$OUT/spill.csv" --jobs spill sliced-spill linked-spill rewrite-spill
    python3 -B benchmark/strata/reference-faults.py "$b/strata_pressure" "$OUT/timed-spill.csv" --jobs timed-spill
    python3 -B benchmark/strata/reference-faults.py "$b/strata_pressure" "$OUT/checkpoint-spill.csv" --jobs checkpoint-spill
    python3 -B benchmark/strata/reference-faults.py "$b/strata_pressure" "$OUT/wide-spill.csv" --jobs wide-spill --per-event 8
'
```

`ceiling` 可接每文件字节数、缓冲文件数和批量目标三个参数，后两者省略时使用默认值。上例每轮轮换顺序。三档都使用当前引擎，分别测试两档整组提交与分批模式。单独比较写入槽位时，在源码副本上应用[旧引擎补丁](results/20261216-compact-writers/baseline.patch)，分别构建旧版和新版的 `strata_pressure`、`strata_wal-perf`。旧版使用 `fixed` 与新版默认的最大五档比对。内存复验使用 `/usr/bin/time -l` 记录进程峰值，按旧版 32,768、新版 16,384、新版 32,768 的顺序调用 `ceiling 4096 文件上限 4096`，共三轮，每轮把首项移到末尾。

故障试验固定两个完整组和最后一个独立文件。第一个组前已有同步成功的快照和分支。为精确复现 I/O 序号，关闭定时写回和定时 GC。小组上限 67，逐个覆盖当次观测到的全部调用，宽组固定为 4,096。宽组的 `--per-event 8` 对每个事件类别最多取八个序号，含首尾和固定种子选出的内部位置。省略此参数则遍历全部。确认同步前只允许回到原状态、第一组完整、前两组完整或全部写入。同步确认后只能回到全部写入。必须命中指定事件、收到 SIGKILL、两次重开结果完全相同，才能通过。旧快照始终需逐字节匹配。

`sliced-spill` 和 `linked-spill` 都写 135 个文件，上限 134，批量目标 67。前者只允许恢复到 0、67 或 135 个更新，后者在写入第 68、69 个文件后依次覆盖第 1、68 个文件，只允许恢复到 0、69 或 135 个更新。两种模式都必须在同步完成后恢复全部 135 个文件，不能保留被覆盖的临时字节。

`rewrite-spill` 在 641 个文件上进行 641 次整文件写入，跨多批覆盖第 1、128、129 个文件。上限 512 个槽位，目标 128 个。只接受旧状态、前 128 次、前 256 次或完整结果。检查同名句柄读取、快照和净变化数。常规压力测试另覆盖关闭后重新打开写句柄的情况。

`checkpoint-spill` 从已同步且有分支保护的 75 个文件开始。文件数上限 37，元数据检查点阈值 4 KiB。强制产生两次私有检查点，验证没有提前同步和可重放的追加标记。最后一个文件先留在缓冲区。读取全部 75 个文件后才调用显式同步。中断重启只允许恢复到 0 或 75 个新文件，收到同步回执后必须是 75 个。两次重开都要核对旧版本的每个文件、分支、活动树和内容字节。最后运行离线 Doctor。

`timed-spill` 开启 100 毫秒写回定时器，写入 135 个文件后由后台按 67、67、1 个文件提交。前台只观察待写量，要求当前线程没有提交，全部写回后才显式同步。故障控制器会在后台执行的宿主 I/O 上暂停并强杀，验证规则与 `spill` 相同。

额外诊断可在相同 Release 目录下运行，输出单独保存。交替读写的阶段计时使用写线程的累计值，元数据提交内可能包括同步和合并时间。分段顺序读检查保留每一次内容对照。诊断时的计时开销和宿主状态与正式验收不同，不合并样本。

```sh
export STRATA_TEST_BACKEND=default STRATA_TEST_WORKSPACES=1
echo "state,trial,files,pairs,submit_ms,commit_ms,sync_ms,merge_ms,content_ms,content_bytes,flush_ms,flush_commit_ms,flush_sync_ms,flush_merge_ms,flush_content_ms,flush_content_bytes" > "$OUT/stages.csv"
STRATA_TEST_STAGE_TIMES=1 "$b/strata_wal-perf" wide > "$OUT/profile-wide.csv" 2> "$OUT/stage-log.txt"
grep -E '^(warm|reopen),' "$OUT/stage-log.txt" >> "$OUT/stages.csv"
echo "type,state,trial,files,private_commits" > "$OUT/private.csv"
grep '^private,' "$OUT/stage-log.txt" >> "$OUT/private.csv" || test "$?" = 1
for t in 1 2 3
do
    STRATA_TEST_SCAN_PROFILE=1 "$b/strata_bulk" group-profile > "$OUT/scan-$t.txt" 2> "$OUT/parts-$t.txt"
done
```

[上轮验收](results/20261216-pressure/README.md)记录 11 档读写。这次[分批写回验收](results/20261216-slices-wide/README.md)增加越界测试与跨批覆盖。

### 同名重建与合并方向

独立运行以下两条命令中的一条。`b` 指向构建好的 Release 目录。第一条重新创建 LayerFS 数据库并导出全部输入和结果。第二条直接使用[已导出的目录、文件内容和冲突](results/20261216-merge/recreate-oracle.json)，核对操作序列后复测 Strata，不需要安装 LayerFS。

```sh
python3 -B benchmark/strata/compare-recreate.py "$b/strata_merge-tree" "$LF_CLI" "$LF" "$OUT/recreated"
python3 -B benchmark/strata/compare-recreate.py "$b/strata_merge-tree" "$OUT/replayed" --replay benchmark/strata/results/20261216-merge/recreate-oracle.json
```

另有 24 组针对内层目录 `/docs/sub` 的测试，覆盖其父目录的删除、重建和移动，兄弟目录前缀、空文件和二进制文件。在第一条命令末尾添加 `--nested` 并更换输出目录即可独立运行。第二条命令也可用 `--nested`，同时把输入替换为[内层目录样本](results/20261216-compact-writers/nested-oracle.json)，更换输出目录。

默认在 Strata 侧按版本边界把操作放进 `Batch`。四套样本都可在新目录加 `--individual`，逐条提交相同输入。保留原有打版本时机，两轮的 `results.csv` 应逐字节相同。

使用 `--identical` 单独验证递归删除后按原名、原层次和全部原字节重建整棵目录。它与 `--nested` 互斥。另一侧会修改文本或二进制、删除、写空、增加文件或空目录、移动父目录或子目录，或者也重建目录。12 组场景各有两个方向、两种打版本时机和两种卷布局，共 96 条比较。

使用 `--mixed` 验证 32 组复合修改，包括改写后移动、移动后改写、同名文件重建、文件换目录、删掉旧路径、改动兄弟项、两个分支各自重建等。以下两条命令只读取本地导出，不需要 LayerFS 环境。重新生成参考数据时，在第一条带上游程序的命令末尾加对应开关并使用新目录。

```sh
python3 -B benchmark/strata/compare-recreate.py "$b/strata_merge-tree" "$OUT/identity" --identical --replay benchmark/strata/results/20261216-writeback/identity-oracle.json
python3 -B benchmark/strata/compare-recreate.py "$b/strata_merge-tree" "$OUT/mixed" --mixed --replay benchmark/strata/results/20261216-writeback/mixed-oracle.json
```

四套样本依次有 40、24、12 和 32 组场景。每组跑两个合并方向、两种卷布局和两种提交安排。`split` 对以递归删除并重建目录开头的一侧在删除后额外打版本，`one` 在一个版本里完成删除和重建。只操作文件的场景没有中间目录版本，两种安排相同。实际次数见 `checkpoints` 列。`target` 表示第一组修改发生在目标分支，`source` 表示第一组修改发生在来源分支。`--start` 和 `--stop` 按场景序号选取左闭右开区间，每次使用新目录。结果在各目录的 `results.csv` 中。

上游返回内部错误时，检查目标分支未改变，要求 Strata 返回有明细的冲突并验证所有历史。仅有这类错误时，脚本保留退出码 3 并标为 `upstream-error`，因为此时缺少可直接比较的正常决定和冲突路径。四套样本分别有 20、12、16 和 0 条属于这种情况。任何额外的决定、路径或内容差异也会导致失败。

### 交叉合并、过期基线与重新打开

以下命令使用上文的 `LF_CLI`、`OUT` 和独立构建。命令执行完后可按 [交叉合并结果](results/20261216-lineage/README.md) 核对两个布局、基线和保留版本的内容。用额外参数 `--strata_cache=n` 再构建一次，指定新的输出目录，可比较关闭缓存后的 `graph.csv`。全量性能对照使用 `--workspaces --default-only`，传入 `components/strata/fs/database/sqlite/sqlite3.c`、`benchmark/ui/samples/chat/assets/coast.jpg`、`components/strata/README.md`、`benchmark/ui/samples/chat/assets/avatar-gu.jpg` 四个 `--file` 参数。

```sh
export LF_CLI OUT
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
    xmake build -j 6 strata_lineage strata_lineage-graph strata_branches strata_doctor
    b="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
    export STRATA_TEST_BACKEND=default
    "$b/strata_doctor"
    "$b/strata_lineage-graph" 32 > "$OUT/graph.csv"
    python3 -B benchmark/strata/compare-lineage.py "$b/strata_lineage" "$LF_CLI" "$OUT/compared" --depths 2 3 5 9 17 33
    for layout in single shared; do
        unset STRATA_TEST_WORKSPACES
        if [ "$layout" = shared ]; then export STRATA_TEST_WORKSPACES=1; fi
        "$b/strata_lineage" cycles 1024 > "$OUT/$layout-1024.csv"
        "$b/strata_lineage" interrupt 1200 > "$OUT/cross-$layout.csv"
        STRATA_TEST_RECREATED=1 "$b/strata_branches" boundaries > "$OUT/boundaries-$layout.csv"
        STRATA_TEST_RECREATED=1 "$b/strata_branches" interrupt 1000 121622 > "$OUT/interrupt-$layout.csv"
    done
    python3 -B benchmark/strata/compare-lineage.py "$b/strata_lineage" "$LF_CLI" "$OUT/ties" --depths 1
'
```

交叉合并的 `interrupt` 仅在 macOS 和 Linux 的测试构建启用。每次使用关闭且已同步的模板副本。`stage` 0～5 依次在降低保留数量前、同步前、同步成功后准备合并、合并后准备同步、合并同步成功后准备 GC、GC 完成后准备整理时发送信号。父进程在收到信号后随机延迟再强杀，信号只确定已完成的下限。重开两次逐个核查所有保留版本、分支头和当前视图，再用 Doctor 检查。

最后一条独立检查等深情形。两端都必须按本地标识的升序打破平局。若最终文件字节不同，脚本保留 CSV 并以非零状态退出。不同运行中 LayerFS 的标识和对应结果可能变化。`pruned` 为 0 表示全部保留，1 表示仅保留五个分支头，2 表示删除两条原分支后保留三个头和必要的基线。`deep` 和 `shallow` 对应 a、b 的提交，深度为 1 时两者等深。

### 主线覆盖、重试和祖先排序

`LF_CLI` 指向与对照版本一致的 LayerFS 程序。`OUT` 使用新建的空目录。以下步骤适用于 macOS arm64。Linux 按构建目录调整 `b`。在关闭缓存的构建中复验时，加入 `--strata_cache=n` 并对比两组图测试的 CSV。

```sh
export OUT LF_CLI
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
    xmake build -j 6 strata_publication strata_lineage-graph strata_branch-stress
    b="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
    export STRATA_TEST_BACKEND=default
    unset STRATA_TEST_WORKSPACES STRATA_TEST_LEGACY
    python3 -B benchmark/strata/compare-publication.py "$b/strata_publication" "$LF_CLI" "$OUT/published"
    "$b/strata_lineage-graph" 32 > "$OUT/known.csv"
    "$b/strata_lineage-graph" layers 64 > "$OUT/graph.csv"
    "$b/strata_branch-stress" 33271 96 128 > "$OUT/model-128.csv"
    for layout in single shared; do
        if [ "$layout" = shared ]; then export STRATA_TEST_WORKSPACES=1; fi
        gzip -dc "benchmark/strata/results/20261216-publication/legacy-$layout.gz" > "$OUT/seed-$layout"
        "$b/strata_publication" legacy "$OUT/seed-$layout" > "$OUT/legacy-$layout.csv"
        "$b/strata_publication" interrupt 600 > "$OUT/cut-$layout.csv"
    done
'
```

独立卷还会篡改 12 种发布关系，在保留物理校验和有效的前提下，要求 Doctor 检查和恢复都返回 `IO_ERROR`，且不改写卷。旧卷输入只读取副本。`interrupt` 的 `stage` 从 0 到 5 分别在第一次发布前、第一次发布后、第一次同步成功后、强制发布后、第二次同步成功后、GC 完成后发信号。父进程延迟后发送 `SIGKILL`，信号给出故障发生时已完成的下限。每次重开两次并检查所有保留文件与发布关系。详见[数据与限制](results/20261216-publication/README.md)。

### 主线版本重复出现和并发发布

以下命令使用 macOS arm64 的测试目录。在 Linux 改用实际二进制目录。故障控制器只适用于这两个平台。先设置 `LF_CLI` 为同一上游版本的可执行文件，`OUT` 为新的空目录。可在第二次构建时传入 `--strata_cache=n --strata_sqlite=y`，再使用 `STRATA_TEST_BACKEND=sqlite` 和 `STRATA_TEST_BACKEND=default-wal` 单独运行 `strata_references`。Doctor 检查只适用于 LOG。

```sh
export LF_CLI OUT
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
    xmake build -j 6 strata_references
    b="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
    export STRATA_TEST_BACKEND=default
    unset STRATA_TEST_WORKSPACES STRATA_TEST_LEGACY
    python3 -B benchmark/strata/compare-references.py "$b/strata_references" "$LF_CLI" "$OUT/oracle"
    "$b/strata_references" race 682 4 > "$OUT/race.csv"
    for mode in default default-wal; do
        python3 -B benchmark/strata/reference-faults.py "$b/strata_references" "$OUT/$mode.csv" --backend "$mode" --workers 3
    done
'
```

`race 682 4` 使用同一物理卷内四个工作区。每个工作区有两个初始版本，每轮从三个分支各提交一次。六个线程持有相同的主线条件，两两重复提交同一个请求。每轮检查只有一次推进和一次重复回执，其他四个请求被拒绝。读者只可看到旧主线或胜者。重开后检查全部 2,048 个文件版本，再降到 6 个并复查。

`reference-faults.py` 先用预先同步的卷副本触发一次正常提交。在 `Flush` 成功后立即强杀写入进程并检查结果，再从同一初始卷分别重放每个实际 I/O 事件。某个位置没有命中、进程未因 SIGKILL 退出、连续两次打开有矛盾或 Doctor 报错都会使测试失败。原始输出和具体检查范围见[发布身份与故障数据](results/20261216-references/README.md)。

## 分支同操作验证与中断点

[本轮结果](results/20261216-merge/README.md)保留早期差异和修复后的原始行。`LF`、`LF_CLI` 和 `OUT` 与上节一致。`compare-tree-batch.py` 的第三个参数可以直接传 LayerFS 源目录，脚本在临时目录编译进程内合并探针。如果已有从相同源码编出的 `layerfs-branch` 探针，可以传它的绝对路径来复用。

```sh
export LF LF_CLI OUT
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
    xmake build -j 6 strata_merge-tree strata_branch-stress strata_branches strata_wal strata_forest strata_compact-crash
    b="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
    export STRATA_TEST_BACKEND=default
    unset STRATA_TEST_WORKSPACES STRATA_TEST_LEGACY STRATA_TREE_BATCH
    python3 -B benchmark/strata/compare-tree.py "$b/strata_merge-tree" "$LF_CLI" "$OUT/trees.csv" --oracle "$OUT/oracle.json"
    python3 -B benchmark/strata/compare-merge.py "$b/strata_branch-stress" "$LF_CLI" "$OUT/text.csv" --random 128
    python3 -B benchmark/strata/compare-tree-batch.py "$b/strata_merge-tree" "$LF_CLI" "$LF" "$OUT/oracle.json" "$OUT/individual.csv" --rounds 256 --width 20 --jobs 4
    export STRATA_TREE_BATCH=1
    python3 -B benchmark/strata/compare-tree-batch.py "$b/strata_merge-tree" "$LF_CLI" "$LF" "$OUT/oracle.json" "$OUT/paired.csv" --rounds 256 --width 20 --jobs 4
    cmp "$OUT/individual.csv" "$OUT/paired.csv"
    python3 -B benchmark/strata/tree-stress.py "$b/strata_merge-tree" "$OUT/oracle.json" "$OUT/replay.csv" --reference "$OUT/paired.csv" --rounds 256 --width 20 --jobs 4
    python3 -B benchmark/strata/tree-stress.py "$b/strata_merge-tree" "$OUT/oracle.json" "$OUT/grouped.csv" --rounds 1024 --width 64 --jobs 8
    "$b/strata_wal" 4
    "$b/strata_branches" boundaries > "$OUT/sweep-single.csv"
    STRATA_TEST_WORKSPACES=1 "$b/strata_branches" boundaries > "$OUT/sweep-shared.csv"
    STRATA_TEST_WORKSPACES=1 "$b/strata_forest" 20000 256 601218 retention-full 4 > "$OUT/forest.csv" 2> "$OUT/forest.txt"
    cd "$NXR_TEST_RUN_DIR"
    mkdir "$OUT/interrupt"
    for i in 1 2 3 4 5
    do
        "$b/strata_branches" interrupt 1000 "$((641120+i))" > "$OUT/interrupt/single-$i.csv"
        STRATA_TEST_WORKSPACES=1 "$b/strata_branches" interrupt 1000 "$((641220+i))" > "$OUT/interrupt/shared-$i.csv"
        "$b/strata_compact-crash" 1000 "$((641320+i))" > "$OUT/interrupt/part-$i.csv" 2> "$OUT/interrupt/part-$i.err"
    done
'
python3 -B benchmark/strata/report-compaction.py "$OUT/interrupt" "$OUT/compact-summary.csv" --shards 5 --trials 1000
```

- `compare-tree.py` 每组操作取一次 LayerFS 结果，分别对照独立卷和共享卷。`compare-tree-batch.py` 每个种子重新创建两边的库，双方每个分支各提交一个版本。LayerFS 用 `file.apply`。Strata 默认逐文件修改，设置 `STRATA_TREE_BATCH=1` 后在一次 `Volume::Batch` 中应用同一组修改，再打版本。递归删除在 Strata 侧按子项先于父目录的顺序执行。
- 两边都导出基线、两个输入版本和最终目标分支。按路径和类型比较完整集合，普通文件直接比较字节，空目录、空文件和不存在分别处理。摘要用于留证。冲突总数和路径集合都要相同。每轮最多 20 组，避免路径报告被截断。`--start` 指定首个种子序号，`--rounds` 指定本次新增轮数。重试前保留旧文件并使用新的输出名。
- `tree-stress.py` 用已导出的 LayerFS 子树组成独立预期，再测试 Strata 的多组组合。提供 `--reference` 时，运行前还要核对两端实际运行留下的基线、两个分支头和结果摘要，以及冲突数和完整路径集。64 个冲突均要计数，返回的 20 条路径必须互异且全部属于预期集合。这些场景与两边实际各跑一次的样本分开统计。
- `boundaries` 先校准一次，再命中每个观察到的宿主调用。事件 0～7 依次是读、写、同步、截断各自的前后，8 为半写。事件 -1 为校准，不计入强杀。`interrupt` 另用默认定时器和随机延时，阶段表示已收到的最后一个指定进度信号。精确中断关闭定时器以便稳定复现。两种路径都先在原始副本上运行 Doctor，再重开两次检查所有版本。只有检查到冗余根损伤时才允许 `NEEDS_REPAIR`，此时还要求正常重开后复查通过。强杀只作用于每个控制器自己创建的子进程。
- 上面的分片循环便于低负载复验。压力实测同时运行了 5 个独立卷控制器、5 个共享卷控制器和 5 个整理控制器。每个进程的临时目录与输出文件相互隔离，调度和恢复的新旧版本比例会变化。

### 同名目录重建期间的强杀

额外设置 `STRATA_TEST_RECREATED=1` 会在同一笔合并里增加两棵重建子树，各自对应一个合并方向。对照目录清单和文件内容，要求已删除的旧文件保持缺失。`b` 和 `OUT` 使用前一节的绝对路径。如果需要还原原来的强杀输入，去掉这个开关即可。

```sh
(
    set -e
    export STRATA_TEST_BACKEND=default STRATA_TEST_RECREATED=1
    unset STRATA_TEST_WORKSPACES
    mkdir "$OUT/interrupt-rebuilt"
    "$b/strata_branches" boundaries > "$OUT/rebuilt-single.csv"
    STRATA_TEST_WORKSPACES=1 "$b/strata_branches" boundaries > "$OUT/rebuilt-shared.csv"
    for i in 1 2 3 4
    do
        "$b/strata_branches" interrupt 250 "$((741120+i))" > "$OUT/interrupt-rebuilt/single-$i.csv"
        STRATA_TEST_WORKSPACES=1 "$b/strata_branches" interrupt 250 "$((741220+i))" > "$OUT/interrupt-rebuilt/shared-$i.csv"
    done
)
```

若还设置 `STRATA_TEST_DISPLACED=1`，会再增加两棵三层目录树。其中一方重建目录和文件，另一方把原文件移出并改写。两个方向在同一笔合并出现。合并前要求准确报告二进制文件、原路径、新路径三个冲突，显式选择后才允许提交。每次恢复都核对两个父版本、共同祖先、已发布的合并版本以及每层目录的完整名称集合。每组 500 次，独立卷和共享卷各十组。可并行运行不同种子，计时测试需另行运行。

```sh
(
    set -e
    export STRATA_TEST_BACKEND=default STRATA_TEST_RECREATED=1 STRATA_TEST_DISPLACED=1
    unset STRATA_TEST_WORKSPACES STRATA_TEST_LEGACY
    mkdir "$OUT/paired"
    "$b/strata_branches" boundaries > "$OUT/paired/single-cuts.csv"
    STRATA_TEST_WORKSPACES=1 "$b/strata_branches" boundaries > "$OUT/paired/shared-cuts.csv"
    for i in 1 2 3 4 5 6 7 8 9 10
    do
        "$b/strata_branches" interrupt 500 "$((961120+i))" > "$OUT/paired/single-$i.csv"
        STRATA_TEST_WORKSPACES=1 "$b/strata_branches" interrupt 500 "$((961220+i))" > "$OUT/paired/shared-$i.csv"
    done
)
```

### 并发读写的线程等待

`strata_stress compare` 在 16 MiB 文件内划分 4 个独立区域。每轮运行 32 组，每个线程每组执行 1,024 对 4 KiB 的随机写与立即读回。每组开始、结束时四个工作线程和主线程都要会合。前台用时包含两次等待，全程用时还包含每组完成后的同步。两条路径都逐次核对刚写入的内容，结束后重开核对整个文件。LayerFS 使用相同的线程数、偏移序列和数据，只提供前台数据。

默认用条件变量唤醒休眠的线程。设置 `STRATA_TEST_STD_BARRIER=1` 可复现先前的 `std::barrier`。以下命令按原版、新版、新版、原版顺序运行各三轮。`STRATA_TEST_PHASES=1` 输出阶段时间，正式发布测速不设置该开关。`last_start_ms` 是各组从计时开始到最后一个工作线程开始的时间之和，可能与先启动的线程工作重叠。`after_work_ms` 是最后一个工作线程完成到主线程离开会合点的时间之和。两列都未从成绩扣除。

```sh
(
    set -e
    export STRATA_TEST_BACKEND=default STRATA_TEST_WORKSPACES=1 STRATA_TEST_PHASES=1
    mkdir "$OUT/phases"
    for tag in std-1 condition-1 condition-2 std-2
    do
        case "$tag" in
            std-*) export STRATA_TEST_STD_BARRIER=1 ;;
            *) unset STRATA_TEST_STD_BARRIER ;;
        esac
        "$b/strata_stress" compare > "$OUT/phases/$tag.txt" 2> "$OUT/phases/$tag.times"
    done
)
```

### 反复对照 256 MiB 顺序和随机读写

`compare-bulk.py` 使用和全量基准相同的 LayerFS 源码与默认配置，在新建的独立目录中交替安排两端先后顺序。默认 4 批，每批每端各跑 3 次，每批取各自的中位数相除。每次都校验内容，任一批任一指标达不到 3 倍就以非零状态退出。每批还保留 APFS 和含同步的写入数据。单独的分段计时会改变计时开销，不进入验收结果。

```sh
export OUT LF
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
    xmake build -j 6 strata_bulk
    b="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
    STRATA_TEST_BACKEND=default STRATA_TEST_WORKSPACES=1 STRATA_TEST_SCAN_PROFILE=1 \
        "$b/strata_bulk" group-profile > "$OUT/scan.txt" 2> "$OUT/intervals.log"
    python3 -B benchmark/strata/compare-bulk.py "$LF" "$b/strata_bulk" "$OUT/paired"
'
```

## 随机写复核

使用本机 macOS arm64、同一份工作区、Xmake 和 Apple Clang。等待其他吞吐测试、构建和故障注入退出后再执行。下列命令只解出本次私有实验的两个脚本，读取当前构建输出的编译参数，临时生成对照目标。脚本对源码结构和工具链有版本要求，匹配失败时会中止。实验只在临时目录编译，对照不修改工作区。先将 `OUT` 指向已创建的空目录。

```sh
export OUT
tar -xzf benchmark/strata/results/20261215-packed/release-trials.tar.gz -C "$OUT" ab/compare.py hot/compare.py
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
    xmake build -v -j 4 strata_bulk strata_wal-perf > "$OUT/ab/build.txt"
    python3 -B "$OUT/ab/compare.py"
'
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
    xmake build -v -j 5 strata_wal-perf > "$OUT/hot/build.txt"
    python3 -B "$OUT/hot/compare.py"
'
```

`ab` 的 `plain` 跳过大文件扩展前的 EOF 设置，`exact` 保留当前实现。等级 1 固定压缩，`auto` 开启默认选级。每组 12 轮。`early` 行记录提交前的正文读、正文写、宿主同步、提交次数和索引写字节数。`hot` 仅跑 8 文件，按三种实现的全部六种顺序各跑两组，每组三轮。`original` 沿用直接追加与 1 级，`release` 用默认配置，`direct` 为未合入的实验。两者都输出 `detail.csv` 和 `summary.csv`。重新测试要用新的结果目录。

## 强杀矩阵

```sh
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
    xmake build -j 6 strata_faults
    export STRATA_TEST_BACKEND=default
    bin="$NXR_TEST_RUN_DIR/build/macosx/arm64/release/strata_faults"
    mkdir "$OUT/dense" "$OUT/ack" "$OUT/cascade"
    for i in $(seq 1 20)
    do
        "$bin" 15000 "$((2712150+i))" dense > "$OUT/dense/faults-$i.csv"
        "$bin" 200 "$((2812150+i))" acknowledged > "$OUT/ack/faults-$i.csv"
    done
    for i in $(seq 1 5)
    do
        "$bin" 400 "$((2512050+i))" cascade > "$OUT/cascade/faults-$i.csv" 2> "$OUT/cascade/retries-$i.csv"
    done
'
python3 -B benchmark/strata/check-faults.py "$OUT/dense" --modes default --shards 20 --count 15000 --minimum 275000
python3 -B benchmark/strata/check-faults.py "$OUT/ack" --modes default --shards 20 --count 200 --acknowledged
python3 -B benchmark/strata/check-faults.py "$OUT/cascade" --modes default --shards 5 --count 400 --minimum 1750 --cascade
```

示例串行执行分片。原始压力测试有 20 个并行控制器，进程调度和延时命中会变化。每个场景先校准实际可观测的读写、同步、截断或应用事件，再选择中断点。控制器记录真实命中，`--minimum` 只计算确切边界。高压测试版本之间可能扩充输入范围，分片编号和种子不能替代同一构建的原始证据。

## 对执行过的代码位置逐点强杀

```sh
mkdir "$OUT/sites"
python3 benchmark/run-clean.py --strata_only=y -m release --strata_fault_sites=y -- sh -ec '
    xmake build -j 6 strata_faults
    export STRATA_TEST_BACKEND=default
    bin="$NXR_TEST_RUN_DIR/build/macosx/arm64/release/strata_faults"
    rc=0
    for i in $(seq 0 19)
    do
        "$bin" sites "$i" "$((452160+i))" > "$OUT/sites/test-$i.csv" 2>> "$OUT/sites/census.txt" || rc=1
    done
    exit "$rc"
'
python3 -B benchmark/strata/check-sites.py "$OUT/sites" "$OUT/sites/census.txt"
```

仅插桩 Strata 库，控制器自身无插桩。每次 exec 重新分配确定的编号，重复访问去重。复跑更改调度或复现校准的通知流量，只有目标编号和线程同时匹配才记命中。命中失败时仍可运行核验脚本定位遗漏的任务与线程。不同编译选项和源码产生的编号不能相加作为覆盖率。

## 源码覆盖率

```sh
STRATA_TEST_RECREATED=1 STRATA_TREE_BATCH=1 \
    python3 benchmark/run-clean.py --strata_only=y -m release --strata_coverage=y --strata_unsafe_bench=n -- \
    python3 -B benchmark/strata/source-coverage.py "$OUT/coverage" --require-full \
    --tree-oracle benchmark/strata/results/20261216-merge/oracle.json \
    --recreate-oracle benchmark/strata/results/20261216-merge/recreate-oracle.json
```

使用 Clang、LLVM 和本机构建的完整 Strata 静态库，包含编译进来的平台适配层。可选 `--layerfs "$LF_CLI"` 增加跨实现合并对照。脚本先保留逐文件、逐行和分支数据，再检查 100% 要求。存在未覆盖位置或 LLVM 诊断时，`--require-full` 返回失败。同名重建只缺少上游决定时，继续导出覆盖率数据并保留非零退出状态。进程被强杀可能来不及写回计数，插桩强杀和源码覆盖率需独立解读。

## 全量历史及追加故障

设置并导出 `OUT`，指向现有的空结果目录。首次验证会产生 20 万个初始文件及 2,000 个不同版本，历史和回滚各遍历一次每个保留版本的完整文件树。并发分片仅共享只读预期数据，各自独占闭卷副本。以下命令将故障测试串行执行以减少宿主压力。归档中故障分片采用 5 个并行控制器。

```sh
export OUT
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
    xmake build -j 6 strata_forest strata_faults strata_retention-crash strata_branch-stress strata_branch-large
    b="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
    export STRATA_TEST_BACKEND=default
    "$b/strata_forest" 200000 2000 207721 full 5 > "$OUT/lease-full.csv" 2> "$OUT/lease-full.err"
    "$b/strata_forest" 200000 2000 207721 retention-full 4 > "$OUT/lease-ret.csv" 2> "$OUT/lease-ret.err"
    "$b/strata_branch-stress" 188323 512 12 > "$OUT/cpu-branches.csv"
    "$b/strata_branch-large" 256 1024 > "$OUT/cpu-large.csv"
    mkdir "$OUT/lease-stress" "$OUT/lease-stress-ack" "$OUT/cpu-retention" "$OUT/cpu-cascade"
    for i in 1 2 3 4 5
    do
        "$b/strata_faults" 3000 "$((1822150+i))" dense > "$OUT/lease-stress/faults-$i.csv"
        "$b/strata_faults" 40 "$((1822250+i))" acknowledged > "$OUT/lease-stress-ack/faults-$i.csv"
        "$b/strata_retention-crash" 500 "$((1832350+i))" > "$OUT/cpu-retention/faults-$i.csv"
        "$b/strata_faults" 400 "$((1832450+i))" cascade > "$OUT/cpu-cascade/faults-$i.csv" 2> "$OUT/cpu-cascade/retries-$i.csv"
    done
'
python3 -B benchmark/strata/check-faults.py "$OUT/lease-stress" --modes default --shards 5 --count 3000 --minimum 13000
python3 -B benchmark/strata/check-faults.py "$OUT/lease-stress-ack" --modes default --shards 5 --count 40 --minimum 200 --acknowledged
python3 -B benchmark/strata/check-faults.py "$OUT/cpu-cascade" --modes default --shards 5 --count 400 --minimum 1750 --cascade
```

混合后端验证要同时编译 LOG 和 SQLite，故障程序没有指定后端时按轮次切换配置。

```sh
python3 benchmark/run-clean.py --strata_only=y -m release --strata_sqlite=y -- sh -ec '
    xmake build -j 6 strata_forest strata_faults
    b="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
    unset STRATA_TEST_BACKEND
    STRATA_TEST_BACKEND=sqlite "$b/strata_forest" 4000 36 207721 full 2 > "$OUT/lease-sqlite.csv" 2> "$OUT/lease-sqlite.err"
    mkdir "$OUT/lease-mixed"
    for i in 1 2 3
    do
        "$b/strata_faults" 1200 "$((1822350+i))" dense > "$OUT/lease-mixed/faults-$i.csv"
    done
'
```

## 共享卷与原单卷对照

[逐项结果](WORKSPACES.md)保留独立宿主文件、共享容器中打开一个工作区、共享容器中四个工作区同时运行的样本。默认只编译 LOG。下列命令在仓库根目录运行。`OUT` 指向新建空目录，`LF` 和 `LF_CLI` 分别指向上文所述的本地 LayerFS 源码和可执行文件。`cpu-workload` 为加入共享卷前的归档。整表采用 `results/20261215-packed/release-trials.tar.gz` 中的 `verified` 样本。

```sh
export OUT LF LF_CLI
tar -xzf benchmark/strata/results/20261215-workspaces/traces.tar.gz -C "$OUT" cpu-workload
python3 -B benchmark/strata/compare-layerfs.py "$LF" --defaults --vfs-only --rounds 6 --multi --mixed --samples "$OUT/ws-layer-vfs.csv"
python3 -B benchmark/strata/compare-layerfs.py "$LF" --defaults --mixed-long --samples "$OUT/ws-layer-long.csv"
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
    xmake build -j 6 strata_workspace-perf strata_perf strata_checkout strata_wal-perf strata_bulk strata_stress strata_edit strata_resize strata_branches strata_compression
    b="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
    "$b/strata_workspace-perf" 1 > "$OUT/warm.csv"
    python3 -B benchmark/strata/measure-workspaces.py "$OUT/ws-latest" --history "$OUT/cpu-workload" --layerfs "$LF"
    python3 -B benchmark/strata/report-workspaces.py "$OUT/ws-latest" "$OUT/cpu-workload" --layer "$OUT/ws-layer-vfs.csv" "$OUT/ws-layer-long.csv"
    python3 -B benchmark/strata/compare-workspace-history.py "$OUT/ws-latest"
    STRATA_TEST_WORKSPACES=1 python3 -B benchmark/strata/compare-space.py "$b/strata_compression" "$LF_CLI" "$OUT/ws-latest/synthetic.csv"
'
```

`measure-workspaces.py` 中的 `writes` 为同旧版 CPU 实验一致的 MT19937 输入。`matched` 使用与 LayerFS 相同的 xorshift 次序。`operations.csv` 使用后者，`summary.csv` 原样保留前者。`hosts.csv` 的 LayerFS 样本单独跑了 6 组，`operations.csv` 使用同一批 39 项验收中的 LayerFS 三轮中位数。正式的 `compare-release.py` 也支持 `--workspaces`，会对共享卷执行原有 39 项吞吐、6 项分支、空间和逐请求 WAL 对照。

### 历史、恢复和真实文件

`STRATA_TEST_WORKSPACES=1` 选择共享容器，保留为未设置时仍走普通单卷。只在选择新建共享卷的测试中设置。故障测试的目录应为空，输出重定向路径必须位于被测宿主文件之外。下列强杀命令全部只操作测试程序创建的子进程。

```sh
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
    xmake build -j 6 strata_workspaces strata_workspace-crash strata_receipt strata_faults strata_forest strata_daily strata_compression
    b="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
    "$b/strata_workspaces"
    python3 -B benchmark/strata/workspace-boundaries.py "$b/strata_receipt" "$OUT/ws-exact-io.csv"
    export STRATA_TEST_BACKEND=default STRATA_TEST_WORKSPACES=1
    pids=""
    for i in 1 2 3 4 5; do
        (
            "$b/strata_workspace-crash" 700 "$((9894000+i))" > "$OUT/workspaces-$i.csv"
            "$b/strata_faults" 240 "$((9893000+i))" cascade > "$OUT/cascade-$i.csv" 2> "$OUT/retries-$i.csv"
            "$b/strata_faults" 300 "$((9891000+i))" dense > "$OUT/dense-$i.csv" 2> "$OUT/dense-$i.err"
            "$b/strata_faults" 40 "$((9892000+i))" acknowledged > "$OUT/ack-$i.csv" 2> "$OUT/ack-$i.err"
        ) &
        pids="$pids $!"
    done
    rc=0
    for pid in $pids; do wait "$pid" || rc=1; done
    test "$rc" = 0
    "$b/strata_forest" 200000 2000 207721 full 5 > "$OUT/forest.csv" 2> "$OUT/forest.err"
    "$b/strata_forest" 200000 2000 207721 retention-full 4 > "$OUT/retention.csv" 2> "$OUT/retention.err"
    python3 -B benchmark/strata/daily-use.py "$b/strata_daily" --versions 2048 > "$OUT/daily.csv"
    python3 -B benchmark/strata/compare-history-space.py "$b/strata_daily" "$LF_CLI" --versions 32 > "$OUT/history-shared.csv"
    for layout in shared single; do
        if [ "$layout" = single ]; then unset STRATA_TEST_WORKSPACES; fi
        python3 -B benchmark/strata/compare-space.py "$b/strata_compression" "$LF_CLI" "$OUT/$layout.csv" --file components/strata/fs/database/sqlite/sqlite3.c --file benchmark/ui/samples/chat/assets/coast.jpg --file components/strata/README.md --file benchmark/ui/samples/chat/assets/avatar-gu.jpg
    done
'
```


### 分片整理和中断恢复

将 `OUT` 设为本次测试专用的空目录的绝对路径并导出。以下命令在 20 个独立临时目录里各完成 5,000 次实际强杀，等待所有进程正常退出后再做汇总。运行性能测试前先让强杀和恢复任务结束。

```sh
python3 benchmark/run-clean.py --strata_only=y -m release --strata_unsafe_bench=n -- sh -ec '
    xmake build -j 6 strata_workspaces strata_compact-crash strata_compact-history strata_reclaim-space
    b="$NXR_TEST_RUN_DIR/build/macosx/arm64/release"
    "$b/strata_workspaces"
    python3 -B benchmark/strata/compact-controls.py "$b/strata_compact-crash" > "$OUT/ws-controls.csv"
    python3 -B benchmark/strata/workspace-boundaries.py "$b/strata_compact-history" "$OUT/ws-inside.csv" --compact-history
    STRATA_TEST_COMPACT_LATENCY=1 "$b/strata_reclaim-space" > "$OUT/ws-clean-compact.csv"
    "$b/strata_reclaim-space" > "$OUT/ws-verified-single.csv"
    STRATA_TEST_WORKSPACES=1 "$b/strata_reclaim-space" > "$OUT/ws-verified-shared.csv"
    mkdir "$OUT/ws-verified-cuts"
    cd "$NXR_TEST_RUN_DIR"
    pids=""
    for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do
        "$b/strata_compact-crash" 5000 "$((913100+913*i))" \
            > "$OUT/ws-verified-cuts/part-$i.csv" 2> "$OUT/ws-verified-cuts/part-$i.err" &
        pids="$pids $!"
    done
    rc=0
    for pid in $pids; do wait "$pid" || rc=1; done
    exit "$rc"
'
python3 -B benchmark/strata/report-compaction.py "$OUT/ws-verified-cuts" "$OUT/compact-cuts.csv"
```

`compact-crash` 每组先创建两个独立基准卷，校准各路径实际发出的宿主调用数。父进程只杀自己的测试子进程，确认信号后用新句柄重开，检查目录、历史、数据字节和分支。`unreached` 表示这次实际调用数少于预选序号，验证重开后不计入有效数，再试同一位置。`resumed` 样本还会完成整理并再次重开。每组使用独立的文件内容和故障随机序列。第 9 类事件在受检的整理成功返回后终止。验收保留的是宿主 I/O 前后、半写和完成边界上的样本。

`compact-history` 另建 12 MiB 的退役内容，以 4 KiB 页跨多个分片整理，在每类宿主事件中从首个到最后一个均匀选取至多 17 个位置。独立读进程在继续整理前先逐字节检查，再切换版本、关闭和重开。`compact-controls.py` 只更改验证用的期望值，在有效样本上分别翻转当前文件及旧版本的一个比特，必须准确地在相应字节比较处失败。

同一构建的附加交叉检查可以用上节的 `strata_workspace-crash 350 740131`、`strata_faults 400 740132 dense` 和 `daily-use.py --versions 2048` 重跑。它们的计数与 10 万次专项验收分开。详细结果见[工作区和整理实测](WORKSPACES.md)。
