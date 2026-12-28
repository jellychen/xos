# DXF 路径转换和包围盒

[DxfPath](../../../components/turbo-shape/solid/io/dxf-path.h) 和 [DxfGeometry](../../../components/turbo-shape/solid/io/dxf-geometry.h) 为 SolidCraft `2e34587e` 中的 25 个 DXF 方法提供部分映射。[用法](../../../components/turbo-shape/doc/solid/guide.md)包括精确转换、闭环识别和带凸度的多段线。输出为内存图元，已有 `SaveGeometry` 曲线写出仍使用 SPLINE。没有把图元识别计为完整 DXF 文件格式支持。

在固定版本 NVIDIA SMLib 中没有找到与 DXF 路径准入、压缩或编码检查相同的接口。本页使用[独立 Rust 进程](dxf-path-reference.rs)调用原版 `solidcore_ops::dxf::export`。[C++ 进程](../solid-dxf-path-compare.cc)只调用本地内核。产品编译和运行均无需 Rust。

## 路径行为

- `AdmitPath` 先检查样式、拟合容差和 200,000 个输入段的预算，再逐段执行 `AdmitPiece`。支持直线、有向圆弧、正权二次有理曲线、三次曲线及 4 至 9 次贝塞尔曲线。分段错误保留原始下标和总数。
- `ExactPiece` 使用写出再解码的回调检查精度，在输出图元内保留原坐标。圆弧按逆时针角度输出。椭圆参数以弧度表示。圆锥曲线无法保留为椭圆时尝试保留原始控制点和权重。C++ 对独立传入的分段也先执行准入检查。原版该入口假定上层已完成准入。
- `RecognizedPath` 对开路径直接返回无匹配。闭路径先尝试整圆，再检查由四段等权四分之一弧或不等分有理二次曲线构成的椭圆。对不等分椭圆，按最长弦确定支撑，验证端点、切线交点、权重舍入区间和单圈绕序。不能确认整圈时保留分段处理机会。
- `PathShapes` 的多段线模式按原顺序聚合连续边。超过半圈的圆弧尝试拆为两段。只有两个端点在写出后仍可区分、凸度非零，且区间运算证明支撑残差满足预算时才使用凸度。无法压缩时保留独立圆弧。闭合标记要求首尾相接且无中断。已折叠的连续零长度边在下一次需要其坐标时统一更新。
- `BulgedBounds` 使用输入切片的长度，无需单独声明顶点数。检查每条边 512 个工作单位和每个顶点一个单位的预算，再遍历图元。每条弧按整个支撑圆保守外扩。开路径末点不能带凸度，闭路径不能额外重复首点。

## 逐项结果

[路径对照脚本](dxf-paths.py)使用 100,000 组固定种子输入，另加 20,000 组闭环和精度测试。[结果](results/release/dxf-paths.json)覆盖以下 120,000 次调用。成功、拒绝和无匹配分开处理。数值逐位比较还原的 binary64，文字字段、实体顺序、闭合标记、节点、控制点、权重、错误定位和原因分别核对。两个进程的数字打印格式不同，原始文本摘要可以不同。

| 接口 | 调用 | 双方拒绝 | 结果一致 |
| --- | ---: | ---: | ---: |
| AdmitPiece | 10,000 | 6,000 | 10,000 |
| AdmitPath | 10,000 | 8,000 | 10,000 |
| ExactPiece | 12,000 | 1,820 | 12,000 |
| RecognizedPath | 22,000 | 0 | 22,000 |
| PathShapes | 46,000 | 9,733 | 46,000 |
| BulgedBounds | 20,000 | 12,000 | 20,000 |

1. 8,000 个不等分椭圆全部识别并核对主轴方向及轴比。8,000 个权重扰动、控制点偏移或重复绕行样本均未误认成整椭圆。以弦法向和圆心到端点距离独立检查 33,039 个支撑圆，全部落在对应的包围盒内。
2. [既有 19 个接口](results/release/dxf.json)各 100,000 组输入逐位一致。共享角度还原和长度计算后，`BulgeArc` 与 `BulgedEdgePoints` 由[原有的](results/release/dxf-before-dxf-paths.json) 89,491 和 95,577 组一致增至各 100,000 组。另查 141,666 个弧端点、91,666 个圆包围盒和 79,166 个椭圆包围盒。
3. 路径和既有接口均核对串行、TBB 及 ASan/UBSan 输出。固定检查另覆盖超限路径、预算临界值、非有限输入、拒绝时不返回部分路径及返回控制点的所有权。macOS leaks 在串行路径程序执行固定检查和 6,000 组输入后报告 0 字节泄漏。
4. 同一轮还复测了投影图纸、轮廓和螺纹，除重放次数外结果与原归档一致。[截交及投影综合测试](sections.md)仍有 2,098 项差异。这里的有限样本无法证明任意输入等价。

## 转换耗时

[逐轮记录](results/release/dxf-path-time.json)使用 macOS arm64 的串行 Release 构建和固定版本的优化 Rust 参考进程。对照集中的 46,000 次 `PathShapes` 调用含 9,733 次拒绝。两边各预热一次，交替运行五轮，每轮逐项核对全部输出。计时从传入已解析的原始分段开始，到取得结果或错误为止，包含接口内的转换和分配，排除测试进程解析文本、打印结果和释放返回值。

| 实现 | 46,000 次累计耗时中位数 | 按调用数平均 |
| --- | ---: | ---: |
| SolidCore | 55.65 ms | 1,210 ns |
| C++20 | 33.16 ms | 721 ns |

本组耗时比约 1.68。主要输入为短路径，计时包含逐次读取时钟的成本。没有对完整 DXF 文件读写速度、长路径或 SMLib 性能作推断。

## 复测

按[构建说明](README.md)生成驱动和外部参考程序。额外的 `--repeat` 可指定同一驱动的消毒器版本。

```sh
python3 -B "$SUITE/dxf.py" --native "$OUT/dxf-serial" --repeat "$OUT/dxf-tbb" \
    --rust "$OUT/dxf-reference" --out "$OUT/dxf.json" --strict
python3 -B "$SUITE/dxf-paths.py" "$OUT/dxf-path-serial" "$OUT/dxf-path-reference" \
    "$OUT/dxf-paths.json" --repeat "$OUT/dxf-path-tbb" --strict --timings "$OUT/dxf-path-time.json"
```
