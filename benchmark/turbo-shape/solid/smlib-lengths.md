# 曲线测量与 SMLib 逐位核对

**逐位对照通过，独立几何精度检查失败。** 固定 [NVIDIA USD BRep v1.0.1](https://github.com/NVIDIA-Omniverse/usd-brep/tree/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib) 为参考。[同一测试入口](../solid-length-compare.cc)分别链接原版和本地实现，生产组件不链接原库。[重放命令](README.md)包含两批随机曲线、边界集和计时。

## 已有实现与原版的差别

- [ArcLength](../../../components/turbo-shape/solid/curve/arc-length.cc) 原来按节点做 Gauss–Kronrod 积分。现在按 SmCurve::Length 的五段弦长估计、贝塞尔控制多边形弦高和累计转角建立有序区间。一次样条累加端点距离。高次样条走 SmIntegrator::IntegrateIt 实际启用的 Cash–Karp 五阶路径。原版的 Romberg 分支已被预处理排除。精度参数由调用者传入，原 C++ 入口省略时采用 10⁻¹⁰，均分到叶区间。
- [FindParameterAtArcLength](../../../components/turbo-shape/solid/curve/arc-parameter.cc) 对应 SmCurve 的同名函数。它从任意域内参数出发，合并近重节点，沿指定方向扣除弧长，再按原版做牛顿迭代。旧实现从低端累计并把迭代约束在当前节点区间。原版使用整个参数域、反向步长减半和无符号越界计数。
- [三个组合入口](../../../components/turbo-shape/solid/curve/measure.cc)保留本地接口。PointAtArcLength 对照完整参数域上的有符号反求、单侧 Evaluate 和 Unitize。LengthAndMidpoint 对照 Length、半长反求、限制到请求区间和 EvaluatePoint。TangentAndCurvature 对照 EvaluateGeometric 二阶结果并把速度归一化。曲率按两次叉积除以速度四次方计算。
- 各次查询就地保存最多 32 个叶区间、64 个节点和 17 个齐次控制点的临时行。更多叶区间或节点采用动态存储。积分过程只需要单个标量状态。计算顺序保持从低参数到高参数。

SMLib 的 Length 必须显式传入精度。参考源码在调试模式下要求精度值大于五段估计长度的 10⁻¹⁰ 倍。本次按 Release 路径比较，包括比这一建议更紧的输入。C++ 默认值用于兼容原来省略精度的调用，不保证对各种尺寸都达到 10⁻¹⁰ 的几何精度。

## 对照结果

[生成器](smlib-lengths.py)生成 1 至 16 次夹持样条，使用不同权重、坐标尺度、参数域、节点重数、方向和四种积分精度。[主批次](results/release/smlib-lengths.json)与[换种子复测](results/release/smlib-lengths-holdout.json)各 10,000 条。[边界集](results/release/smlib-lengths-edges.json)含 514 条保留单位域的正反圆、257 条旧负参数域的反向圆、420 条退化和短区间、30 条长控制网以及 3,277 条来自 SolidCore 测试的合法区间。每条比较 26 个双精度字段，包含成功标志、参数、越界标志、位置、单位切线和曲率。失败时比较是否返回值，无效载荷统一清零。

| 入口 | 比较记录 | 两边均无值 | 任意位不同 |
| --- | ---: | ---: | ---: |
| ArcLength | 24,498 | 0 | 0 |
| FindParameterAtArcLength | 24,498 | 0 | 0 |
| PointAtArcLength | 24,498 | 4 | 0 |
| LengthAndMidpoint | 24,498 | 1,029 | 0 |
| TangentAndCurvature | 24,498 | 210 | 0 |

验证范围不含任意非夹持支持、负权重、越域起点、断裂曲线和全部极端浮点输入。完整域之外的 PointAtArcLength 还执行本地裁剪约定。失败时原版输出参数的残值和错误码不在可空返回类型的对照范围内。

## 独立几何检查

[独立积分及 SolidCore 比较](curves.md)保留原阈值。区间长度有 8 次超限，中点有 1,986 次，按距离取点有 115 次。原版积分失败会返回零贡献。第 775 例中，SMLib 和本地弧长均为 75.95076309720017，SolidCore 为 87.26872542687897。

20 次超程误报全部在原版复现。第 35 例长度为 72.77096903044672，从起点前进 2.721545700349975，两个版本都返回参数零并标记超程。牛顿步越过下界时，原版无符号计数器从零减一，触发超程退出。此处保留兼容行为。几何编辑不能只依据这类查询的成功状态确认距离正确。

圆上双向 514 次取点里，437 次到解析目标的距离达到或超过 10⁻⁹，最大偏差约 1.673×10⁻⁷。[反转算法](smlib-orientation.md)保留单位域后，两组摘要分别为 `0xb9c20e6870c4b4e9` 和 `0xba74b760687b3ec5`。前者对应当前正反方向，后者对应正向和原有负参数域。[固定回归](../solid-patch-test.cc)默认核对原版参数和坐标的逐位摘要，并验证半径、平面和实际位置处的曲率。原有解析目标检查可用 `--strict-curve` 单独执行。下面两项严格检查都会返回 1。

```sh
"$OUT/generator-serial" --strict-curve
python3 -B "$SUITE/smlib-lengths.py" "$OUT/length-serial" "$OUT/smlib-lengths" "$OUT/strict-lengths.json" --edges --strict-shape
```

## 性能与稳定性

[串行 Release 计时](results/release/smlib-lengths-timing.json)每轮执行 1,024 条曲线的五组调用。两端都独立执行中点需要的第二次总长积分，排除解析输入、构造曲线和写文件。交替顺序运行六轮，每轮比较二进制输出。去掉第一轮后中位数为本地 699.95 毫秒、SMLib 1,084.24 毫秒，约 1.55 倍。尚未达到 10 倍目标。

边界集在串行 Release、oneTBB Release、ASan 和 UBSan 联合插桩下的输出都与原版逐位相同。macOS leaks 在测量对照、实体基础和曲面回归三个进程中均报告零泄漏。
