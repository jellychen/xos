# 基准几何与点测量

[接口](../../../components/turbo-shape/solid/datum) · [使用示例](../../../components/turbo-shape/doc/solid/guide.md) · [复测命令](README.md) · [逐项结果](results/release/datums.json)

## 计算约定

[基准面](../../../components/turbo-shape/solid/datum/construction.cc)沿用 [SolidCore 构造规则](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/geom/datum.rs)。默认线性容差为 10⁻⁵ 模型单位，默认模型尺寸为 50。倾斜角的正弦乘以模型尺寸与输入点包围盒对角线长度之和，与线性容差比较。对角线长度至少取线性容差。三平面求交先平移到第一个原点，减少大坐标中的抵消。

[参数求解](../../../components/turbo-shape/solid/datum/line.cc)依据[直线求解器](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/geom/geom_utility/p1.rs)单独保留方向向量的长度。传入同一直线时，参数与几何点有不同的量纲和退化阈值。基准面由原点和两个正交单位方向表示，向量叉积给出法向。两线最近点查询还返回间距。

[点测量](../../../components/turbo-shape/solid/datum/points.cc)在计算距离的减法、平方、求和与开方时向外舍入，给出绝对误差上界。包围盒只考虑有限点。归一化先按最大分量缩放，减少平方时出现的溢出和下溢。

## 逐项对照

[输入与校验](datums.py)使用种子 766703，4,608 组输入每组分别调用 28 个接口。两端输入包括一般坐标、重合点、共线点、平行和反向、零方向、极小方向、临界距离与近乎平行的方向。[原版进程](datum-reference.rs)直接调用固定版本的 `datum`、`measure` 和 `lines`。[本地进程](body-compare.cc)只包含 C++ 内核。

| 类别 | 接口数 | 已核对操作 |
| --- | ---: | --- |
| Points | 8 | 单位方向、点距、容差重合、包围盒中心、平面位移、质心与平均半径、折线最近点、线面交点 |
| Lines | 2 | 两条直线的最近参数、线面相交参数 |
| Datums | 18 | 两点定线、点集质心、线面交点、最近点中点、两面交线、三面交点、线与点定面、三点定面、两线定面、中分面、垂直面、过点平行面、转角面、路径基准面、解析轴、中心、垂足与法向、朝向选点 |

共 129,024 次对照，双方接受 112,252 次，共同拒绝 16,772 次，未见单方拒绝。逐分量使用绝对差除以两端绝对值与 1 的最大值，最大差 1.81×10⁻¹³，阈值 10⁻⁸。点距离的误差界允许两端数值不同，另用 60 位十进制计算验证 C++ 的界。对构造结果另查方向单位长度、正交关系和指定点到平面的距离。

[解析曲面基准](../../../components/turbo-shape/solid/datum/support.cc)使用 [SolidCore 的解析面规则](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/geom/datum/surface.rs)。平面、圆柱、圆锥、球面和圆环面轮换。固定回归还覆盖下降锥面的反向轴、裁剪范围之外的垂足、退化法线和歧义选点。解析支撑面查询不执行面内判定。

这些样本的基准面输入以正交坐标系及其旋转为主。路径基准面接收预先采好的方向，尚缺原版回调中的自适应取样。失败使用空值，未区分所有原版错误码。公开接口清单仍记作部分对应。

## 构建复核

串行、内置线程池、oneTBB 三种 Release 配置及串行 ASan、UBSan 联合构建的 129,024 行输出逐字节一致。新增的面片查询在[固定回归](../solid-patch-test.cc)中另查圆锥轴向、圆柱裁剪范围外的垂足、圆环管心歧义、球心和无效支撑面。
