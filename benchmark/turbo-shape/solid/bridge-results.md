# 两条开放边链之间的连续桥面

[HeldKernel::BlendBetween](../../../components/turbo-shape/solid/held/bridge.cc) 通过 `BridgeMethod::STATIONS` 对照 [SolidCraft 2e34587e 的桥接求解](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-solidcore/src/bridge.rs)。Held 入口采用不缝合路径。返回值 `BridgeSheet` 含一个以 U 沿边链、V 横跨两侧的开放张量面和边界距离 `gap_`，两侧各取 257 点。距离是采样值，不能代替两条边界在连续参数域上的保证。输入的两个实体保持不变。

```cpp
using namespace XOS::TS::Solid;
const auto left = HeldKernel::Hold(Box({10., 8., 3.}));
const auto right = HeldKernel::Hold(Box({10., 8., 3.}, {20., 0., 1.}));
const std::array a{glm::dvec3(10., 4., 3.)};
const std::array b{glm::dvec3(20., 4., 4.)};
if (left && right) {
    const auto result = HeldKernel::BlendBetween(*left, a, *right, b,
        {Continuity::G2, Continuity::G3});
}
```

## 验证范围

- [独立驱动](bridge-reference.py) 核对固定提交的 Git 对象。它编译原版的选边、边链、支撑选择、配对、站点、五点差分、截面、曲线插值和边界间隙代码，用真实 SolidCore 箱体记录作为输入。它在 `tensor_sheet` 之前截取解出的控制网，使用原版 `EvalSurface` 求值。测试适配层只接受 G0 至 G3，未经过应用路由、命名和面拓扑封装。
- C++ 在直线段上直接计算弧长、选边采样槽与最近点。平面支撑沿世界坐标中的参数直线执行中心五点差分。各个截面的端部独立指定 G0 至 G3。沿边链的三次插值使用相同的平均结点、选主元和消元顺序，所有横向控制点共享一次带状消元。每个站仅存 7 个系数。
- 全域几何检查对两个方向的控制点差分作投影，要求两个主方向严格正向且其下界乘积大于交叉项绝对值的上界乘积。导数及沿坐标线的平均导数也满足该条件，因而参数方形上没有重叠或折叠。端点连线无法证明时，另试起止切向的平分方向。未证明时返回空值。此项只检查新面本身，尚未检查它与输入实体其他面的干涉。
- 暂限平面实体上的直线开放边链。混合曲面、曲边、闭链周期插值、显式开放壳拓扑、缝合及跨内核编号对应仍缺失。双精度差分、直线最近点及边序的不同都会影响结果，不能外推到任意实体。本表仅记录 SolidCraft 求解链。默认模式的等阶直轨分支按 [SMLib 的 SmSurface::CreateBlendSurface](bridge-smlib-results.md) 验收，BRep 缝合仍需另做对照。

## 串行 C++20 对照

[测试程序](../solid-bridge-compare.cc) 与[逐项比较](bridge-compare.py)核对 155 个请求，其中 145 个成功、10 个拒绝，结论均一致。覆盖 16 种阶数组合、两侧独立拱度、方向和起点、重复选取、48 组直角折线、5 至 401 站边界、越界参数、空选取、断链及远离边界的点。

| 项目 | 结果 |
| --- | --- |
| 两向次数、完整结点 | 全部一致 |
| 16,408 个控制点 | 最大单坐标差 7.52390328 × 10⁻⁹ |
| 各组边界距离 | 最大差 1.77635684 × 10⁻¹⁵ |
| 对照输出 SHA-256 | `9ecdcb4bafff28729fde2e023ecb7c07957425e2216da27f37680ae36b7d22c6` |

独立本地断言复核 16 种阶数组合，每侧 33 个参数处的端部位置和所要求的各阶法向导数。另测非有限选取、拱度、对齐、起点及反向扭折。没有用速度比替代几何误差。原版参考程序以调试库运行，不能据此评价性能增益。

## 重放

在仓库根目录运行，`TARGET` 指向固定版 Rust 构建产物中包含 `deps` 的目录，`NATIVE` 指向已链接本地内核的 C++ 对照程序，`WORK` 是临时目录。

```sh
bench=benchmark/turbo-shape/solid
python3 -B "$bench/bridge-reference.py" "$SOLIDCRAFT" "$TARGET" "$WORK/bridge-rust"
python3 -B "$bench/bridge-compare.py" "$WORK/bridge-rust" "$NATIVE" "$WORK/bridge-reference.txt"
python3 -B "$bench/bridge-compare.py" "$WORK/bridge-reference.txt" "$NATIVE"
```
