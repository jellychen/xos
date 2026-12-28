# 不等半径倒圆的初始交点与步进

[内核计算](../../../components/turbo-shape/solid/blend/roll-station.cc) · [SMLib 观测点](roll-station-capture.h) · [本地驱动](../solid-roll-station.cc) · [数据核验](roll-stations.py) · [实测摘要](results/release/roll-stations.json)

## 样本和比较范围

在 NVIDIA USD BRep `3fd5b954` 的 `SmSurfaceIntersector::ComputeNextPoint` 内，在调用 `RefinePoint` 之前记录常规交点的每次试探，包含最终被拒绝的试探。用同样的 8,000 件箱体重跑未插桩的原版，核对两个批次的全部实体记录。插桩前后输出逐字节相同。

| 输入 | 独立计算的字段 | 结果 |
| --- | --- | --- |
| 两个半径及各自六个已求出导轨端点 | 重建两个圆柱，沿小半径圆柱侧边求大半径圆柱上的第一个交点。不给定初始 UV | 8,000 件初始参数逐位一致，3,995 次从 V 下界进入，4,005 次从上界进入 |
| 上述圆柱、当前 UV 与试探步长 | 位置、切向量、两张面的参数变化率、裁剪步长及下一对预测 UV | 223,029 次逐位一致，其中 20,316 次缩短了步长 |

每次输出 19 个双精度数，包含当前 UV，合计 4,237,551 个数。对比时保留零的符号。串行、TBB 与 ASan/UBSan 构建的结果均通过逐字节检查。负例覆盖错误半径顺序、重复圆柱、非法 UV、向外越界的切向量和无效步长。

第一个交点以外的每次试探都使用原版记录的当前 UV。没有把上一次本地预测当作校正后的解。测试不包含奇异重启、角度判定、步长选择与成品交线拟合。完整流程另见[从箱体求导轨](rail-seeds.md)和[整件回归](mitre-march.md)。

## 复测

按[构建说明](README.md)准备程序，按[完整倒圆](mitre-boundary.md)生成 `boundary.in`。在本目录执行以下命令。

```bash
set -e
"$OUT/smlib-operations" --mitres < "$OUT/boundary.in" > "$OUT/native.out"
"$OUT/smlib-roll-station" --mitres < "$OUT/boundary.in" \
    > "$OUT/observed.out" 2> "$OUT/stations.trace"
python3 -B roll-stations.py --trace "$OUT/stations.trace" \
    --observed "$OUT/observed.out" --native "$OUT/native.out" \
    --serial "$OUT/roll-station-serial" --tbb "$OUT/roll-station-tbb" \
    --output "$OUT/stations.json" --save-inputs "$OUT/stations.bin"
python3 -B roll-stations.py --prepared "$OUT/stations.bin" -j 10 \
    --serial "$OUT/roll-station-serial" --tbb "$OUT/roll-station-tbb" \
    --output "$OUT/stations-repeat.json"
```

可追加 `--sanitized` 和插桩构建的程序路径。首次全量比较通过后保存的本机字节序文件只有输入。复测先核对输入摘要，再按圆柱对切分任务，每次都重新生成两套结果，按原顺序核对全部字节的摘要。若参考数据或实现行为改变，用全量模式定位首个不同字段。

## 复验耗时

[五轮计时](results/release/roll-station-time.json)在 macOS arm64 上轮换三种模式，每轮都运行串行和 TBB 两个程序。计入脚本启动、读取输入、进程启动、全部计算和核验，均不含 SMLib 采集时间。完整模式中位数 1.735 秒，固定输入单进程 0.698 秒，固定输入最多 10 个进程 0.215 秒。后者相对完整模式快 8.08 倍，单看并发收益约 3.25 倍。这个比值只衡量同一批样本的重复验证。

本次在同一批 223,029 次预测上增加分程序并发核验，单个程序内仍按原顺序计算摘要。[五轮交替实测](results/release/roll-verify-time.json)均包含两套构建和脚本启动。原完整模式中位数 2.284 秒，已有输入时原并发模式 0.365 秒，优化后 0.347 秒。相同输入准备方式下约 1.05 倍。从完整模式到复测约 6.58 倍，其中包含省去原版观测文本解析的收益。未达到十倍。两次测量的机器负载不同，不能跨批次计算加速比。
