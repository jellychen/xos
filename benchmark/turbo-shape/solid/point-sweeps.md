# 点路径扫掠

[公开接口](../../../components/turbo-shape/solid/construct/point-sweep.h) · [调用示例](../../../components/turbo-shape/doc/solid/guide.md) · [复测命令](README.md) · [输入生成器](point_sweeps.py)

## 实现与对照范围

固定版本只定位到 [Modelling.sweep_points 的接口声明](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/crates/kernel-api/src/modelling.rs#L475)，未定位到完整的上层调度。[Rust 对照程序](point-reference.rs)按输入分别调用 [折线拐角](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-sweep/src/sweep/cornered.rs)、[受控扫掠](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-ops/src/sweep/controlled.rs) 和曲线扫掠，要求闭壳。另参照 [截面站点](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-sweep/src/sweep/stations.rs) 和 [原版测试](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-ops/tests/sweep.rs#L4784)。两端独立把样条路径点转换成三次曲线。这批结果只验证列出的几何能力，接口仍记作部分对应。

- `SweepPoints` 接收区域或闭合曲线链。路径可以直接传折线点，也可以按顺序给出空间线段、曲线和向心 Catmull–Rom 样条，支持反向。带孔区域沿开放路径扫掠后保留通孔。
- [路径构造](../../../components/turbo-shape/solid/construct/point-sweep.cc)在折角处共用角平分截面。平面侧壁直接连接，避免相邻两段先各自封口再缝合。转入下一段时补完旋转，避免在不同平面的连续折角上累积额外扭转。
- 朝向可跟随路径、固定平移或参考指定方向。可按弧长扭转及缩放。单导轨或双导轨可控制等比缩放或单向拉伸，不能同时指定扭转、缩放或其他标架。平移样条保留原路径控制点，跟随样条用分段切向和三次插值近似。
- 缩放范围为 0.01 至 100，总扭角绝对值不超过 8π。尖角处不支持扭转或导轨，导轨闭环、闭合后仍有残余转角、独立内腔以及无法验证侧壁分离的情况可能返回空实体。调用方需检查返回值。

## 逐项验算

[10 万次 C++ 压测](results/release/point-sweeps-stress.json)使用种子 882751，按顺序轮换普通弯管、空心弯管、变径折角、缩放、扭转、单导轨、单向拉伸、双导轨、指定方向、样条平移和样条跟随。前十组各 9,091 次，最后一组 9,090 次。随机抽样允许重复，主要覆盖居中矩形及矩形环截面、直线、空间折线和缓弯样条。

- 对截面积 A、路径长度 L、末端缩放 s，等比缩放的预期体积为 AL(1+s+s²)/3，单向拉伸为 AL(1+s)/2。平移样条取法向投影长度，跟随样条用独立高斯积分算弧长。普通与空心弯管另查表面积 2A+PL，其中 P 含内环周长。
- 按轮廓边数、路径接头及连续性预测顶点、边、面数。[C++ 验算](body-compare.cc)复查实体、闭壳流形、邻接及渲染三角化，检查焊接后的每条边恰好被反向使用两次，并核对欧拉示性数。固定回归还验证撤销和重做。
- 10 万次未发现超差、拓扑计数不符或意外拒绝。相对理论体积的最大误差为 2.08×10⁻⁹，出现在样条跟随。抽取同一序列的前 4,096 次做 [Rust 逐件对照](results/release/point-sweeps.json)，拓扑计数均相同。下表列两端差值的最大值，均以未舍入值判定。

| 组别 | 表面积相对差 | 体积相对差 | 质心单坐标绝对差 | 三项容差 |
| --- | ---: | ---: | ---: | ---: |
| 前十类共 3,724 件 | 1.12×10⁻¹⁵ | 2.49×10⁻¹⁴ | 2.03×10⁻¹³ | 10⁻⁸ |
| 样条跟随 372 件 | 6.12×10⁻⁷ | 1.49×10⁻⁶ | 1.41×10⁻⁵ | 10⁻⁴ |

样条跟随另要求体积相对理论值误差不超过 2×10⁻⁵，其余为 10⁻⁸。样条跟随这组 C++ 最大相对误差为 1.89×10⁻⁹，Rust 为 1.49×10⁻⁶。两端曲面拟合不同。上述指标无法证明曲面逐点重合，也未逐一验证面编号与后续选面行为。

串行、线程池、TBB 以及 ASan 与 UBSan 联合构建的 4,096 行输出逐字节一致。三种 Release 配置各检测 13 个进程，系统 leaks 工具均未报告泄漏。

## 边界与未对齐项

[20 个边界用例](point_limits.py)保留了[双方输出与输入坐标](results/release/point-sweeps-limits.json)。其中 16 个用例要求拒绝，包括几何冲突、参数越界和接缝落在折角上的闭环，C++ 均按预期拒绝。Rust 在路径穿插、两种间距不足的折返、回折和短边越界共 5 例返回了实体。其余 4 例中，刚好留有间隙的折返、略长于临界值的短边和实心截面闭环均通过。带孔截面沿闭合方框扫掠时，预期体积为 150，需要外壳和独立内腔两个连通分量，当前单壳实现拒绝该合法输入，仍需补齐。

## 单线程构造耗时

每组 32 件，预热后交替执行 5 轮，取每轮累计构造时间的中位数。Rust 设置 `RAYON_NUM_THREADS=1`，C++ 使用串行 Release。两端都排除进程启动、输入解析、构造后的额外校验、渲染和质量查询。Rust 预先准备截面曲线，C++ 在构造中转换区域。折角的缝合方式和样条跟随的近似方式不同。倍率仅适用于表内样本。

| 类型 | C++ 毫秒 | Rust 毫秒 | Rust 耗时 / C++ 耗时 |
| --- | ---: | ---: | ---: |
| [折角](results/release/point-sweeps-elbow-time.json) | 0.485 | 101.460 | 209.38× |
| [变径折角](results/release/point-sweeps-taper_corner-time.json) | 5.228 | 186.555 | 35.68× |
| [扭转](results/release/point-sweeps-twist-time.json) | 47.602 | 399.925 | 8.40× |
| [单向拉伸](results/release/point-sweeps-stretch-time.json) | 10.050 | 228.958 | 22.78× |
| [样条跟随](results/release/point-sweeps-follow_spline-time.json) | 196.007 | 2327.604 | 11.88× |

扭转仍未达 10 倍目标。更复杂的路径和截面需要分开验证。
