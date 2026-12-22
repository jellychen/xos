# 记录求值与轮廓分段

[RecordCurve](../../../components/turbo-shape/solid/curve/record-curve.h)、[RecordSurface](../../../components/turbo-shape/solid/surface/record-surface.h) 和 [SegmentSpans](../../../components/turbo-shape/solid/sketch/profile.h) 对应 SolidCraft 版本 `2e34587e` 的 `RecordEval.curve`、`RecordEval.surface`、`Profiles.curve_pieces`、`Profiles.seg_spans`。原生 SMLib 版本为 `3fd5b954`。测试程序各自链接参考实现，产品代码不依赖参考仓库。

## 输入和返回值

- 草图段保留开口，依次输出齐次控制点。直线、双向圆弧、三次曲线、二次有理圆锥曲线和四至九次 Bézier 均参加对照。闭合轮廓仍由原来的遍历入口补齐连接边。
- 直线可外推，折线以顶点序号为参数。圆保留解析角度，椭圆以有理二次曲线输出。裁剪区间按递增方向给出。两曲面交线由引导线和两个投影面迭代求点，奇异时失败，交线没有一阶导数和扫掠段输出。
- 曲面记录保留解析轴向域、周期及圆环的起始角。验证三点平面、圆柱、圆锥、球、圆环、非方形有理控制网、交换参数前后的带变换旋转面。比较参数域、点、一阶导数、总阶数不超过四的全部偏导和点投影。
- API 使用 `std::optional` 表示失败。参考实现细分的失败原因尚未逐条映射。一般曲面的交线、偏斜坐标系、任意多重节点和非夹持样条未穷尽。旋转面复用本地样条母线。

## 对照结果

每条记录按完整输出比较，包含返回状态、数量、顺序以及浮点符号位。误差按各字段 `abs(a-b)/max(1,abs(b))` 统计，阈值为 1e-10。每批均分为 20 类，其中包含固定的边界回归输入。

| 数据 | 条数 | 对 SolidCraft 逐位相同 | 最大绝对误差 | 最大归一化误差 | 通过校验的 SMLib 椭圆网逐位相同 |
| --- | ---: | ---: | ---: | ---: | ---: |
| [基础](results/release/records.json) | 10,240 | 7,549 | 2.28e-13 以内 | 7.11e-15 以内 | 467 / 467 |
| [压力](results/release/records-stress.json) | 100,000 | 73,967 | 9.10e-13 以内 | 1.25e-14 以内 | 4,561 / 4,561 |

两批均无超差、长度或状态差异。压力测试独立检查 40,000 个曲面投影往返、9,485 个交线点和 515 条奇异引导线。线段端点、样条系数、解析曲面偏导和角度函数仍有尾差。原生 SMLib 仅对照轴对齐椭圆的全部齐次控制点、次数和完整节点序列。没有把其他接口计入原生逐位一致。

椭圆构造按 SMLib 的角度归一化、分段、切线求交和缩放流程进行，之后按 SolidCore 的隐式二次方程检查每段的全部 Bernstein 系数。有两种边界要单独处理。

- 359.99001° 可能被原生构造器提前闭合，使末段偏离椭圆。压力集中 179 个固定回归输入在此处被本地及 SolidCraft 同时拒绝。原生返回的原始网未列入通过校验的分母。
- 0.0000001° 的极短弧会被参考算法扩展为整圈。压力集中 179 条复现此行为。本地保留该行为，使用方应检查请求区间和返回曲线覆盖的范围，避免误作短弧使用。

串行与 TBB 发布版输出逐字节相同。ASan 和 UBSan 构建独立通过误差和几何检查，基础集有 5 条、压力集有 22 条与发布版存在尾差，最大绝对差 1.78e-15 以内。未启用泄漏检测。复用原来 9,216 条[区域回归](results/release/regions.json)的输入，发布版输出 SHA-256 未改变。

## 复现

先按[构建步骤](README.md)生成独立参考程序及两个本地版本。下列命令只依赖发布版。生成包含内存检查结果的报告时另传 `--sanitized` 和启用 ASan、UBSan 的同一驱动路径。`--strict` 强制所有结果逐位一致，目前会报告差异并返回非零。

```sh
python3 -B "$SUITE/records.py" --native "$OUT/records-serial" --repeat "$OUT/records-tbb" \
    --rust "$OUT/records-reference" --smlib "$OUT/smlib-records" --out "$OUT/records.json"
python3 -B "$SUITE/records.py" --native "$OUT/records-serial" --repeat "$OUT/records-tbb" \
    --rust "$OUT/records-reference" --smlib "$OUT/smlib-records" --count 100000 --seed 518910 \
    --out "$OUT/records-stress.json"
```
