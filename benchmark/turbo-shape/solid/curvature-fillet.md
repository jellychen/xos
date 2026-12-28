# 直边 G2 与双距离圆角的原版对照

[两个公开入口](../../../components/turbo-shape/solid/held/held-kernel.h)对不可变实体选边，结果通过 `Body::FromPatches` 和 `HeldKernel::Hold` 的完整检查后才返回。当前支持平面实体上互不共顶点、两端为垂直切面的凸直边。在轴对齐长方体上，单边圆角恰好消耗一侧或两侧完整平面时，新的接触线复用相应的原顶点，移除被完全消耗的侧面。倒角阶段没有提交到原实体。

以下测试支持这些路径的局部验收。**两个接口都未达到全功能或逐位一致。** 斜切端面、凹边、共享角点、原有曲面及圆弧轨道均缺少同等支持。无法完整生成的选择返回空值。复选未涵盖沿相切链传播第一侧、邻接边混合求交或自动补角。

## 对照来源

- `HeldKernel::FilletG2` 取滚动半径确定两条接触线，沿用 NVIDIA SMLib 的 [SmBlendCurveCrossSectionFSG](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmFilletStandardSolver.cpp#L4035) 和 [FairBlendCurveDerivatives](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmBSplineCurve.cpp#L3392) 的等距控制柄二次方程。两平面的二阶导数为零，截面采用五次 Hermite 插值，轴向为三次。对照程序运行原生 `SmFilletExecutive`，使用 `SM_FSG_BLEND_CURVE`、`SM_FS_CONST_RADIUS`、连续阶数 2 和 NVIDIA 默认导数缩放 1。
- `HeldKernel::FilletTwoDistances` 对应 [SolidCore 的原始入口](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-ops/src/blend.rs#L7833)。该版本 SMLib 未找到同义的双距离相切圆角入口。按向上的法向分量确定第一侧，轴对齐方块的竖边取下降方向的边用，`flip` 交换距离。按 [tangent_conic](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-blend/src/blend/fillet_solver/p2.rs#L1321) 求两条切线的交点和权重，形成轴向一次、截面有理二次的曲面。两条截面曲线均由相邻面共享。
- [SolidCraft 的 G2 路由](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src/blend_smlib.rs#L80) 使用 SolidCore 的等面积参数。NVIDIA 将参数值 2 当作普通缩放，直接传入 2 会使下表半径 1 的样例被拒绝。本实现遵守 NVIDIA 的默认语义。SolidCore 的 G2 数值另列，不计入同算法统计。

## 448 组同输入实测

[本地验证程序](../solid-curvature-compare.cc)、[NVIDIA 驱动](curvature-smlib.cc)、[SolidCore 驱动](curvature-reference.rs)和[批量对照程序](curvature-compare.py)采用四种长方体尺寸的全部 12 个物理边、多个半径、两种侧序、相等与不等距离，另有两边同时选择、侧面消失、超大距离、非正距离与重复边等专例。原生与本地独立建模。下表的控制点差为齐次四维欧氏距离，顶点差为世界坐标距离，单位为 mm。原生 SMLib 的面支撑可能在修剪域外另有一侧或两侧短延伸，按原生顶点确定唯一有效三次段。比较覆盖整个有效段的控制网，保持实际 U、V 方向。壳体内部的顶点编号和独立曲面的顺序允许重排。逐位统计涵盖顶点、控制网、拓扑计数和体积的双精度表示。

| 核查项 | G2 对 NVIDIA | 双距离对 SolidCore |
| --- | ---: | ---: |
| 输入数 | 148 | 300 |
| 双方均成功且闭合 | 146 | 293 |
| 双方均拒绝 | 2 | 7 |
| 状态或拓扑计数分歧 | 0 | 0 |
| 成功记录全部逐位一致 | 0 | 0 |
| 比较的齐次控制点 | 3,504 | 1,770 |
| 最大顶点差 | 2.010×10⁻¹⁴ | 3.554×10⁻¹⁵ |
| 最大单控制点差 | 7.455×10⁻⁷ | 2.566×10⁻¹² |
| 最大相对体积差 | 1.245×10⁻⁷ | 1.341×10⁻¹⁵ |
| 控制网差超过 10⁻⁹ 的输入 | 11 | 0 |
| 相对体积差超过 10⁻⁹ 的输入 | 45 | 0 |
| 控制网差超过 10⁻⁷ 的输入 | 5 | 0 |
| 相对体积差超过 10⁻⁷ 的输入 | 4 | 0 |

G2 直纹面从恒定的端截面生成。NVIDIA 个别轴向控制点偏离该直纹构造。逐个控制点偏差乘相应 Bernstein 基函数最大值后求和，得到单位权重张量面全域位置偏差的保守上界。146 例中最高为 2.754×10⁻⁷ mm，有 1 例上界超过 10⁻⁷ mm。驱动记录 10⁻⁹ 和 10⁻⁷ 两档超出数，G2 的 10⁻⁶ 回归上限仅用于阻止误差扩大。不能据此将差异计为输出一致。

### 可复现的差异

- `G 20 5 5 5 1 0 10 0 5` 同时消耗两个侧面，双方拓扑为 6 个顶点、9 条边、5 个面。归一化有效段 `(u, v) = (0.75, 0.6)`，本地 Y 为 1.7426057090381686，NVIDIA 为 1.7426055338183732，实际位置差约 1.7522×10⁻⁷ mm。两个体积分别为 432.33508524700852 和 432.33508988102034 mm³。
- `G 20 10 5 2 1 0 0 10 2.5` 给出最大相对体积差，本地 997.2934034098804 mm³，NVIDIA 997.29327934291985 mm³。原始属性查询参数为 10⁻⁹，参数值不等于输出精度保证。

同一 20 × 10 × 5 mm 实体，在 `(10, 0, 5)` 选边，三个版本报告的体积如下。

| 半径 | 本地 | NVIDIA | SolidCore 等面积 |
| --- | ---: | ---: | ---: |
| 1 | 997.29340340988051 | 997.29340340967872 | 995.7079632679487 |
| 5 | 932.33508524700846 | 932.3350852470669 | 892.6990816987185 |

## 独立检查和复测

无参数运行本地程序时，覆盖 108 个单边解析体积检查，以及两条独立边、单侧和双侧消失、五边形棱柱、非法选择、取消与原实体保持。四分之一椭圆的移除体积为 `L ab (1 − π/4)`。直角 G2 令 `h = 3(2 − √2)/5`，对五次 Bernstein 截面积分得到移除体积 `L r² (1/2 − 55 h/42 + 65 h²/84)`。另外检查流形、每条圆角两条非线性截面边、曲面阶次、接触切平面和 G2 的二阶导数。

下面在本文档目录运行。令 `NV` 和 `SMLIB` 分别指向固定提交的 NVIDIA 源码目录与静态库，`SC` 指向固定提交的 SolidCraft 仓库，`D` 指向同一工具链编译的 SolidCore 原版 debug 输出目录，`LOCAL` 指向链接项目内核的本地测试程序。Rust 辅助文件直接取自上游测试目录，留在临时目录中。

```sh
scratch=$(mktemp -d)
xcrun clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -I "$NV/inc" \
  -w curvature-smlib.cc "$SMLIB" -o "$scratch/native"
cp curvature-reference.rs "$scratch/"
git -C "$SC" show 2e34587e:solidcore/crates/solidcore-ops/tests/common/mod.rs \
  > "$scratch/native-edges.rs"
rustc --edition=2024 -L dependency="$D/deps" \
  --extern solidcore_ops="$D/libsolidcore_ops.rlib" \
  --extern solidcore_record="$D/libsolidcore_record.rlib" \
  --extern solidcore="$D/libsolidcore.rlib" \
  "$scratch/curvature-reference.rs" -o "$scratch/ops"
"$LOCAL"
python3 -B curvature-compare.py "$LOCAL" "$scratch/native" "$scratch/ops" --jobs 4
```

本轮 4 个独立原版 Rust 进程并行重放，整体对照耗时 34.56 秒。此时间包括建模、原版调试库、跨进程输入输出和 Python 检查，仅代表本轮验证耗时。
