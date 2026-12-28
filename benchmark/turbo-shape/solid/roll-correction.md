# 双半径倒圆的边界候选校正

[内核入口](../../../components/turbo-shape/solid/blend/roll-correction.h) · [原版观测](correction-capture.h) · [本地驱动](../solid-roll-correction.cc) · [回放脚本](roll-correction.py) · [结果摘要](results/release/roll-correction.json) · [整件基线](surface-pairs.md)

## 验证范围

在 NVIDIA USD BRep 固定提交 `3fd5b954` 的 `SmSurface::LocalSurfaceIntersect` 中，记录做过边界测试且已选出初始候选的调用。4,000 个相邻边半径不同的长方体都执行了原版倒圆。观测版与未经改动的独立原版程序返回的 4,000 行实体记录逐字节相同。

本地从原版的球心线和两条接触线重建 8,000 张圆柱面。每次校正另输入初始候选的两对 UV、首次建平面时的单位法向和距离容差。初始候选已经过牛顿迭代和边界解的选择。这组回放没有验证前一步如何找到这些 UV。完整实体与局部回放分开计数。

| 原版候选和处理结果 | 次数 |
| --- | ---: |
| 已进入校正阶段的边界候选 | 2,917 |
| 初始间隙大于或等于 0.00004 | 539 |
| 截面约束求解返回候选 | 1,333 |
| 截面约束求解缩小间隙 | 1,317 |
| 全域公共法线求解返回候选 | 1,555 |
| 全域公共法线求解进一步缩小间隙 | 1,516 |
| 最终接受 | 2,858 |
| 最终拒绝 | 59 |

两次校正可以在同一条记录上都有效。1,614 次初始间隙超过 `1e-12`。两面近乎平行时，先沿原平面法向把截面移到第一张面的初始点。按 `SmSSINormalizeENFO` 的实际计算顺序，对裁剪到 UV 单位区间的两侧样本做有限差分，再求解截面约束。只要当前间隙仍非零，继续在两张面的完整参数域求公共法线。每次只保留严格缩小间隙的结果。最后用严格小于距离容差的条件判断是否接受。

每条结果逐位比较初始距离、截面修正后的距离、最后的两对 UV 和距离，并核对两次求解的返回状态及最终接受标志。2,917 条均一致。59 条拒绝来自 17 个实体，包括[分支定位表](results/release/mitre-branches.csv)的全部 14 个 `native_gap_reject` 实体。同一条交线缩短步长后可能重试多次，拒绝一次候选不等同于拒绝整个倒圆。

## 整件接入试验

以下为独立临时构建的诊断结果。各试验沿用同一批 4,000 件输入和 [mitres.py](mitres.py) 的验收标准。

- 在旧步进器上直接增加最终间隙判定，改善了 11 个既有差异，却使 290 个原已通过的实体超差。初始间隙超差时仍然需要二次校正。
- 用本地角点和半径构造直线轨迹，在裁剪分支接入两面牛顿求解及本次校正，原有 7 个差异恢复，编号 15322 出现新的控制点数量差异。该实体半径为 2.375，原版清理后的一条轨迹坐标为 2.3749999999999996。
- 在相同试验中加入原版的逐位小数清理后，共有 42 行整件输出变化，其中 10 个原有差异恢复，没有新增超差。3,858 件全部达标，75 件控制点数量不同，67 件数量相同但曲线超差。质量属性仍有原来的 5 件超差。该试验只覆盖下角点为原点、与坐标轴对齐的长方体，尚需验证一般平面坐标系与实际接触轨迹。

末项经[另 4,000 件独立复核](mitre-boundary.md)后已接入坐标轴对齐的裁剪分支。保留其余方向的原有分支。局部回放不提供完整倒圆加速比。

## 复测

按[构建说明](README.md)准备 `SUITE` 和 `OUT`。参考构建脚本在临时目录生成 `smlib-roll-correction`。把本地 `ts-solid-roll-correction` 的串行和 TBB 构建分别保存为 `roll-correction-serial` 和 `roll-correction-tbb`。先生成与[曲面求交回归](surface-pairs.md#复测)相同的输入。

```bash
set -e
cd "$SUITE"
python3 -B - <<'PY' > "$OUT/pair-bodies.in"
import radii
for kind, source, _ in radii.cases(24000):
    if kind == "two_distinct":
        print(source)
PY
"$OUT/smlib-operations" --mitres < "$OUT/pair-bodies.in" > "$OUT/smlib-operations.out"
"$OUT/smlib-roll-correction" --mitres < "$OUT/pair-bodies.in" \
    > "$OUT/correction.out" 2> "$OUT/correction.trace"
python3 -B roll-correction.py --trace "$OUT/correction.trace" \
    --reference-bodies "$OUT/smlib-operations.out" --observed-bodies "$OUT/correction.out" \
    --serial "$OUT/roll-correction-serial" --tbb "$OUT/roll-correction-tbb" \
    --output "$OUT/roll-correction.json"
```

复验已有采集结果时只需重新执行最后一步。可传入 `--sanitized` 追加带检测的驱动。原版输入与期望结果分开传递，任何一个状态或数值不同都会报告对应的实体编号和记录位置。
