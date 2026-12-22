# 贴合接触与平面质心

## 验收结果

| 计算 | 样本数 | 对照结果 |
| --- | ---: | --- |
| [线面求交、两直线最近参数、线段求交](results/release/segments.json) | 100,000 组 | NVIDIA 参考程序和内核的状态、参数、交点数、交点顺序与坐标逐位相同 |
| [共享平面和 UV 曲线](results/release/centroids.json) | 4,096 个端面 | 面积及质心三个分量全部逐位相同 |
| [长方体 UV 参数](results/release/box-charts.json) | 120,000 个面 | 对每个面按 71 个双精度字段序列化，整批逐位相同 |
| [长方体面积和质心](results/release/box-faces.json) | 120,000 个面 | 六个朝向全部逐位相同。与解析值相比最大面积相对误差 1.515×10⁻¹⁰，最大质心距离 2.058×10⁻¹¹ |
| [独立构造长方体、圆柱、圆台](results/release/centroids.json) | 4,096 个端面 | 与[修改前](results/release/centroids-before.json)复用相同的输入和原版输出。原来存在位差异的 2,730 个底面全部对齐，4,096 个底面的面积及质心均逐位相同 |
| [圆柱与圆台上下端面](results/release/round-caps.json) | 4,096 个实体共 8,192 个端面 | [修改前](results/release/round-caps-before.json)每个端面都有位差异。独立构造后 61 个参数字段及面积、质心全部逐位相同 |
| [另一组圆柱与圆台](results/release/round-holdout.json) | 16,384 个实体共 32,768 个端面 | 参数、面积和质心逐位相同。与解析值相比最大面积相对误差 7.006×10⁻¹¹，最大质心距离 4.629×10⁻⁹ |
| [接近圆柱的圆台](results/release/round-near.json) | 29,520 个实体共 59,040 个端面 | 参数、面积和质心逐位相同。与解析值相比最大面积相对误差 7.422×10⁻¹¹，最大质心距离 4.627×10⁻⁹ |
| [倾斜轴与旋转接缝](results/release/round-tilt.json) | 4,096 个实体共 8,192 个端面 | [修改前](results/release/round-tilt-before.json)有 3,336 个端面的参数域、3,301 个端面的面积或质心存在位差异。相同输入复测后两项均为零 |
| [第二组倾斜轴](results/release/round-tilt-hold.json)及[压力测试](results/release/round-tilt-stress.json) | 45,904 个实体共 91,808 个端面 | 61 个字段及面积、质心全部逐位相同，最大面积相对误差 1.648×10⁻¹⁰，最大质心距离 3.807×10⁻⁸ |
| [实体贴合接触](results/release/flush-contacts.json) | 100,000 对实体 | 与 SolidCore 和独立解析判定都一致。53,671 对命中，46,329 对未命中。相对 SolidCore 的最大返回点距离 8.992×10⁻⁹ |

[线段驱动](segment-check.py)覆盖平行、反向、近似平行、零长度、极短方向、相交、端点、重叠、区间外和远离原点等情况。两端各输出十二个双精度值，直接比较二进制。无交点 29,453 组，单点 50,604 组，两点 19,943 组。

[端面驱动](centroid-check.py)独立调用 [SmFace::ComputePreciseProperties](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmFace.cpp#L6144)，请求面积和面积一阶矩。共享输入时从原版导出平面基、缩放、计算包围盒、积分下限和定向裁剪环，保留多项式与有理曲线的区别。按 [N_BasisFindSpan](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_BasisBasic.cpp#L1503) 的实际分支在内节点选择以该节点为起点的区间。内外层均用 [Cash-Karp 自适应积分](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmIntegrator.cpp#L372)。

[长方体驱动](box-face-check.py)用独立种子 59443 生成 20,000 个长方体，包括远离原点的薄壁尺寸、等边和边界恰好落在零点的输入。边长在 0.125 至 256 之间，原点各分量绝对值至多 100,000。两端分别构造实体，按外法向配对六个面，用输入尺寸和原点独立计算面积与质心。另一次按有向基配对，检查每面的平面原点、两根坐标轴、缩放、包围盒、V 下界、曲线数及四条边的阶次、节点、权重与控制点。此组没有共享几何数据。

[长方体裁剪](../../../components/turbo-shape/solid/query/box-trim.cc)从草图原始尺寸和高度恢复 [CreateBox](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmPrimitiveCreation.cpp#L270) 的参数域。每边独立裁剪，四条边全部用固定大小数组保存。原始方向的直线按 [SmLine::Evaluate](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmLine.cpp#L1036) 处理，交换 UV 的面按 [SwapUV](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmFace.cpp#L13983) 重建镜像样条。积分时限制平面求值坐标，保留边曲线的原始参数和导数。这条路径适用于具有原生轴对齐矩形截面、正高度且保留原始参数的拉伸体。另测了改高、撤销、重做及非矩形四边形回退。

[圆形裁剪](../../../components/turbo-shape/solid/query/round-trim.cc)保留原壳上两条半圆边，查询时由旋转母线重建单条有理二次圆。圆弧使用相邻切线的交点计算中间极点。母线与旋转轴夹角小于 0.001 度时，按基圆的弧长重排节点，完整圆和各象限按原版分别取样。普通圆台沿用四等分节点。由起点、参数比例 0.3 和 0.6 的点求平面法向，按控制多边形范围生成双线性平面，再投影、镜像和定向。接缝处保留母线顶点与圆端点间的距离对顶点容差的影响。算法参见 [SmBSplineSurface](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmBSplineSurface.cpp#L2224)、[N_CrvGetType](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/NL_CrvNurb.cpp#L3531) 和 [SmSurface](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmSurface.cpp#L9940)。

[双端面驱动](round-face-check.py)按外法向及 UV 基方向配对，检查本地闭合流形、两端独立构造的参数域和有理控制点、面积与质心、解析误差及原版 UV 回放。前两组种子为 82773 和 301511，各有一半圆柱和一半圆台。第三组种子 188279 交替生成上大下小与上小下大的圆台，设计倾角为 0.0005、0.000999999、0.001、0.001000001 和 0.0015 度。构造半径再计算方向会引入浮点舍入，临界分支以实际母线为准。三组合计 50,000 个实体、100,000 个圆形端面。原点各分量绝对值不超过 10,000，半径和高度在 0.25 至 128 之间。面积相对误差上限为 10⁻⁸，质心距离上限为 10⁻⁷ 模型单位。独立构造或共享输入出现位差异时，脚本写出报告并返回 1。这三组仅验证轴沿正 Z、起始方向沿正 X 的无孔实体。

另外三组在球面均匀抽取旋转轴，独立选择接缝角，合计 50,000 个无孔实体、100,000 个端面。两端分别构造母线和旋转面，区分母线平行判定与节点重排阈值。平面恢复沿用[坐标系构造](frames.md)，底面交换双线性角点后重新计算缩放与方向。法向仅用于匹配上下面和验证朝向。轴向与倾斜样本各取 8,192 个端面，在串行、TBB、ASan 和 UBSan 下重放，输出摘要相同。

极端坐标及圆弧识别失败后的通用弧长分支尚未完成逐位对照。带孔端面继续沿各条空间边积分。

[接触驱动](flush-check.py)将 20 类输入各生成 5,000 对。包含矩形、圆柱、圆台、凹角、孔、狭长交叠、侧面、相切、仅边或顶点接触及平面间隙。查询前检查本地输入壳是闭合流形。用矩形和圆的开集相交关系独立判定，逐个比较 [SolidCore 参考程序](flush-reference.rs)返回的数量和坐标，距离限值为 10⁻⁷ 模型单位。大样本每对至多命中一个面，另有[实体回归](../solid-body-test.cc)检查矩形通孔四侧同时贴合、孔内质心和反向查询。

## 范围

[接触查询](../../../components/turbo-shape/solid/query/flush-contact.cc)沿用 [SolidCore](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-kernel/src/query/flush_contact.rs) 的平面筛选与探测顺序。面积下限为 10⁻⁴，平面间距阈值取 10⁻³ 和较大包围盒对角线乘 10⁻⁴ 中的较大值。每个匹配工具面只返回一次质心，最多取前八个。孔可能包含质心。无法描述的面会被跳过。该操作只读快照，不改变拓扑。尚未对一般曲面接触、任意曲边裁剪、超大坐标和八面截断做同等规模的对照。

## 性能与内存检查

[串行 Release 计时](results/release/flush-time.json)取上述前 400 对，每类 20 对，命中 220 对。每轮先预热 40 对，再测 400 对，重复六轮并交替执行顺序。每轮逐端校验结果摘要。以每轮查询总耗时的中位数除以 400，C++ 为 21.17 微秒，SolidCore 为 1,248.38 微秒，比值约 59.0。构造输入和文件读写在计时外。C++ 计入快照准备，按包围盒筛选候选后按需积分。[Rust 接口](https://github.com/tangency-labs/solidcraft/blob/2e34587e1c246dbce92b509ae07a7022344798c8/solidcore/crates/solidcore-ops/src/contact.rs#L237)包含两份实体复制和两侧全部平面的准备。此数据仅代表这些小实体的公开贴合接触调用，不能推断积分器或整个内核的加速比。

另一轮仅对照本地两个版本，用同样的 400 对和六轮交替顺序。旧程序每次耗时中位数为 26.82 微秒，新程序为 21.45 微秒，降低约 20.0%。两次测试分别统计。旧程序输出按[原报告](results/release/flush-time-before.json)的摘要验证，新程序按本次 SolidCore 对照的摘要验证。

串行、TBB 和串行 ASan 加 UBSan 三种构建的长方体六面面积和质心、混合端面、首组 8,192 个圆形端面及接触报告相同。三种构建的实体接触复核均使用保存的 Rust 原始输出。检查器未报告错误。macOS `leaks` 对串行实体回归进程报告 0 字节泄漏，并提示仅能显示或保存只读内存的内容。检查范围限于已执行的路径。

## 复现

可在计时命令后追加 `--previous "$OUT/flush-before"`，其中 `flush-before` 为重建圆形裁剪前保留的可执行文件。缺少旧程序时只测当前程序和 SolidCore。

按[构建说明](README.md)准备串行程序、Rust 参考程序和独立 NVIDIA 静态库。在仓库根目录执行以下命令。用 `tbb` 替换 `serial` 可重放并行构建。重放 Rust 的原始输出时，使用 `--replay "$OUT/flush-raw.json"` 替换 `--save`。此时脚本核对输入摘要，参考时间来自保存记录，不用于推算加速比。

```sh
SUITE=benchmark/turbo-shape/solid
clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off -DTS_REFERENCE_SMLIB \
    -I "$SMLIB/inc" "$SUITE/../solid-segment-compare.cc" "$SMLIB_ARCHIVE" -o "$OUT/nv-segment"
clang++ -std=c++20 -O3 -DNDEBUG -ffp-contract=off \
    -I "$SMLIB/inc" "$SUITE/smlib-centroid.cc" "$SMLIB_ARCHIVE" -o "$OUT/nv-centroid"
python3 "$SUITE/segment-check.py" "$OUT/segment-serial" "$OUT/nv-segment" "$OUT/segments.json"
python3 "$SUITE/box-face-check.py" "$OUT/flush-serial" "$OUT/nv-centroid" "$OUT/box-faces.json"
python3 "$SUITE/box-face-check.py" "$OUT/flush-serial" "$OUT/nv-centroid" "$OUT/box-charts.json" --uv
python3 "$SUITE/centroid-check.py" "$OUT/flush-serial" "$OUT/nv-centroid" "$OUT/centroids.json"
python3 "$SUITE/flush-check.py" "$OUT/flush-serial" "$OUT/flush-reference" \
    "$OUT/flush-contacts.json" --save "$OUT/flush-raw.json"
python3 "$SUITE/flush-check.py" "$OUT/flush-serial" "$OUT/flush-reference" \
    "$OUT/flush-time.json" --jobs 1 --timing --count 400
python3 "$SUITE/round-face-check.py" "$OUT/flush-serial" "$OUT/nv-centroid" "$OUT/round-caps.json"
python3 "$SUITE/round-face-check.py" "$OUT/flush-serial" "$OUT/nv-centroid" "$OUT/round-holdout.json" --seed 301511 --count 16384
python3 "$SUITE/round-face-check.py" "$OUT/flush-serial" "$OUT/nv-centroid" "$OUT/round-near.json" --near --seed 188279 --count 29520
python3 "$SUITE/round-face-check.py" "$OUT/flush-serial" "$OUT/nv-centroid" "$OUT/round-tilt.json" --tilted --seed 805347 --count 4096
python3 "$SUITE/round-face-check.py" "$OUT/flush-serial" "$OUT/nv-centroid" "$OUT/round-tilt-hold.json" --tilted --seed 931229 --count 16384
python3 "$SUITE/round-face-check.py" "$OUT/flush-serial" "$OUT/nv-centroid" "$OUT/round-tilt-stress.json" --tilted --seed 297661 --count 29520
```
