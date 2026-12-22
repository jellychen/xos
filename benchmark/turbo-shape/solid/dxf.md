# DXF 几何转换和包围盒

[DxfGeometry](../../../components/turbo-shape/solid/io/dxf-geometry.h) 对应 SolidCraft `2e34587e` 中 19 个 DXF 接口。保留现有文件及内存读写入口。这些独立操作可在组装或读取图元时调用。尚未对接整个路径的准入和识别、精确分段编码、含凸度多段线的保守区间包围盒。

## 调用约定

- 读取坐标和标量用普通乘法。输出锚点和变换点对每个分量做一次融合乘加。`ScalePoint`、`ScaleValue` 和 `TransformAnchor` 保留原始浮点结果。检查过的入口遇到溢出返回空值。角度字段以度为单位，重建得到的圆弧以弧度为单位。
- `PointBounds` 直接遍历借用的点列，保留原版 64 MiB 输入上限。`SupportingCircle` 和 `EllipseBounds` 向外舍入，始终包住完整支撑曲线。`EllipseSupport` 区分主轴无效和次轴下溢。
- `BulgeArc` 只接受非零、绝对值不大于 1 的有向凸度。`BulgedEdgePoints` 也接受直线，先放两个端点，再按正 X、正 Y、负 X、负 Y 顺序加入经过的极值。固定六点容量，无堆分配。极值点不等价于全路径的区间包围盒证明。

## 数值核对

[100,000 组结果](results/release/dxf.json)包含 24 类输入，涵盖零向量、正负半圆、退化弦、整圈、极大值、次正规数、坐标下溢、融合乘加抵消以及非法半径和轴比。通过[独立 Rust 程序](dxf-reference.rs)直接调用 SolidCore 的 DXF 读写操作。这组没有独立 SMLib 原生调用。

| 接口 | 逐位相同 | 最大逐字段归一化误差 |
| --- | ---: | ---: |
| 17 个角度、换算、包围盒和支撑判断接口 | 各 100,000 / 100,000 | 0 |
| BulgeArc | 89,491 / 100,000 | 5.69e-14 以内 |
| BulgedEdgePoints | 95,577 / 100,000 | 4.69e-13 以内 |

判定状态和点数逐位比较。弧段数值按 `abs(a-b)/max(1,abs(b))` 逐字段检查，阈值 1e-10。两项弧段运算使用系统数学函数，参考库使用 Rust libm。当前样本中没有超差。额外验证 141,666 个弧端点、91,666 个圆包围盒和 79,166 个椭圆包围盒。串行、TBB 及 ASan 和 UBSan 构建的完整输出逐字节一致。未启用泄漏检测。

按[构建步骤](README.md)生成驱动和参考程序。使用相同机器的原生双精度字节序。附加第二个 `--repeat` 可对照内存检查版本，附加 `--strict` 可重现逐位差异。

```sh
python3 -B "$SUITE/dxf.py" --native "$OUT/dxf-serial" --repeat "$OUT/dxf-tbb" \
    --rust "$OUT/dxf-reference" --out "$OUT/dxf.json"
```
