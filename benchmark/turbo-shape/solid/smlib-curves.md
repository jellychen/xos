# NURBS 曲线与 SMLib 逐位核对

[对照程序](../solid-curve-compare.cc)分别链接本地内核和 NVIDIA USD BRep v1.0.1 的 SMLib。生产组件没有包含或链接原仓库。主测试和更换随机种子后的复测共 20,000 条曲线，覆盖 1 到 16 次、四组原生参数域、单位权重及正的非单位权重、重复节点、左右极限和相邻可表示的参数。

## 对照结果

[修改前](results/release/smlib-curves-before.json)与[主测试](results/release/smlib-curves.json)的输入摘要相同。旧程序只比较下表中有旧数据的项目，空间四阶求导使用底层 `sm_CrvDerivs`。最终空间曲线测试直接调用 `SmBSplineCurve::EvaluatePoint` 和 `Evaluate`，不强制把零切向量替换成非零向量。另用[新种子复测](results/release/smlib-curves-holdout.json)。表中列出整项输出有任意位不同的记录数。

| 内容 | 每批记录数 | 旧实现差异 | 现在差异 | 新种子差异 |
| --- | ---: | ---: | ---: | ---: |
| 基函数及四阶导数表 | 200,000 | 188,193 | 0 | 0 |
| 曲线位置 | 100,000 | 62,035 | 0 | 0 |
| 零阶 Jet | 100,000 | 62,035 | 0 | 0 |
| 一至三阶 Jet 分别调用 | 600,000 | 未测 | 0 | 0 |
| 四阶 Jet | 200,000 | 197,822 | 0 | 0 |
| 单侧切向量 | 200,000 | 185,543 | 0 | 0 |
| 有理 UV 四阶求导 | 200,000 | 197,751 | 0 | 0 |
| 有理 UV 位置和一阶 Jet | 400,000 | 未测 | 0 | 0 |
| 多项式 UV 四阶求导 | 200,000 | 未测 | 0 | 0 |
| 插结 | 10,000 | 0 | 0 | 0 |
| 切分的左、右结果各自 | 10,000 | 5,696 | 0 | 0 |
| 区间提取 | 10,000 | 0 | 0 | 0 |

[生成器](smlib-curves.py)逐块核对长度与全部双精度字节，包含正负零、节点、控制点和权重。每批共 2,240,000 块。插结时已有节点重数达到次数，主测试和复测分别拒绝 1,323 和 1,310 次。吸附到端点的切分每批拒绝 2,848 次。拒绝以空块比较，未算成有效几何体。

## 源码核对

- [SmNurbsCrv.cpp](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmNurbsCrv.cpp#L1023) 的曲线算法先将左右距离除以节点宽度，再乘上一级系数。[基函数表](../../../components/turbo-shape/solid/nurbs/basis-rows.h)分别保留曲线和曲面的乘除顺序，仅需一、二阶时只保留最后几层系数和宽度。
- [SmBSplineCurve.cpp](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmBSplineCurve.cpp#L2997) 将零阶和带导数的计算分开。[本地求值](../../../components/turbo-shape/solid/curve/curve-values.h)按 `sm_CrvRationalBasisDerivs` 先算分母各阶导数，再算单个控制点的有理系数，按原索引顺序累加笛卡尔坐标。公开接口的 `left=true` 取前一段。在 SMLib 的命名中对应 `NL_RIGHT` 和 `bFromLeft=FALSE`。UV 多项式按无权重分支计算，显式有理输入保留权重。
- [NL_CrvTool.cpp](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvTool.cpp#L253) 的 `N_CrvSplit` 按节点顺序选择第一个与切点距离严格小于域长乘 1e-6 的节点。若吸附到端点则拒绝。[本地切分](../../../components/turbo-shape/solid/curve/curve.cc)用同一行临时控制点同时形成左右多边形。插结和区间提取沿用既有的[齐次插值](../../../components/turbo-shape/solid/nurbs/refinement.cc)，分别对照 `N_CrvInsertKnot` 和 `N_CrvExtractCrvSeg`。

## 独立几何和回归

两批共 397,925 个位置检查。用独立 de Boor 插值复算原控制多边形，核对单点及每个有效编辑结果的两个端点和区间内 37.5% 处。距离误差除以输入笛卡尔控制点到坐标原点的最大距离，阈值为 1e-11。单点最大归一化误差为 6.47e-14，编辑后最大为 1.72e-15 以内。这个尺度与模型在坐标系中的位置有关。导数的独立解析检查另见[圆弧回归](../solid-test.cc)。

主测试的串行、oneTBB 及 ASan、UBSan 版本与同一参考输出逐字节相同。macOS leaks 对 oneTBB 版实体和曲面回归进程均报告零泄漏。张量面复测仍与原版逐位相同。原有 13 个张量面接缝导数超限和 126 个原始屋顶实体的解析漏解仍存在。另见 [SolidCore 的曲线比较](curves.md)，弧长定位与中点仍有差异。

本批逐位结论限于域内、夹持和正权重。空间曲线越界时仍保留原接口的端段延拓，UV 曲线保留域限制。单个控制点权重为零时，有理导数路径无法形成笛卡尔控制点，会返回空值。非夹持曲线和完全断开的节点保留独立区间提取分支，尚未完成原版逐位验证。未验证任意周期曲线、所有极端权重或全部失败路径。

## 性能和复现

在本机串行 Release 上，用主测试前 256 条曲线各取 10 个参数，逐条重复 100 次二阶求导。五轮交替执行，两边执行相同的输出累加并核对校验值，排除输入解析和输出写盘。每轮 256,000 次，C++ 中位数 26.117 ms，SMLib 中位数 41.380 ms，约 1.58 倍。重复使用同一组输入有利于缓存命中，这个结果只适用于本项求导。

按[构建步骤](README.md)生成独立程序后运行以下命令。

```sh
python3 -B "$SUITE/smlib-curves.py" "$OUT/curve-serial" "$OUT/smlib-curves" "$OUT/smlib-curves.json" --shape --timing
python3 -B "$SUITE/smlib-curves.py" "$OUT/curve-serial" "$OUT/smlib-curves" "$OUT/smlib-curves-holdout.json" --shape --seed 99371
```
