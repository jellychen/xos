# 直线与张量曲面求交

验收以 [NVIDIA USD BRep v1.0.1 的 SmSurface.cpp](https://github.com/NVIDIA-Omniverse/usd-brep/blob/3fd5b9548d19aa8c12c29bc9637a96d42a06f8a5/source/SMLib/src/SmSurface.cpp#L18946) 为准。无限直线主样本和受限重合样本的逐位对照通过，独立几何检查仍有失败。生产内核没有链接 SMLib。对照程序直接调用 `SmSurface::GlobalLineIntersect`，另用 SolidCore 的 `face_line_hits` 检查前 2,000 条查询。

## 有向区间、UV 子域与射线

`SurfaceLineQuery` 把曲面子域用于分块和初值计算，距离区间按单位方向从给定原点量起。原版在部分端点求解中仍使用自然域。射线保留原版的容差和首解选择。两个重载单独核对。

[基础集](results/release/limited-base.json)含 8,192 次查询。[压力集](results/release/limited-stress.json)含同一双二次曲面的 16 类共 100,000 次查询和 1,024 张变换曲面的 4,096 次查询。按距离排序后，类型、距离、XYZ 和 UV 全部逐位一致。独立核对数量、类型、距离和 UV 时，两边均有 3 次超过 1e-8 阈值或漏解，涉及反向射线 51359 和曲面 553 的左右 UV 子域。

原始无限直线遗漏的 126 张曲面中，分别查询左右 UV 子域可恢复 125 张。在同一控制网上分别查询两个有向半区间，全部 1,024 张都得到预期的两个根。测试明确指定两段区间，默认接口没有自动分段。

### 直边与角点

[原始偏移测试](results/release/limited-offset-before.json)在 V 下边正反向截取 5,000 条线段，有 95 次差异。补齐 SmCurve::SimpleCoincidenceChecker 的双向端点投影消除 23 次差异。SmBSplineCurve::CreateAnalyticCurve 构造直线后，SmLine::DropPointFast 会先求解析参数再换回 NURBS 参数。保留两次单位化和区间变换的次序后，其余 72 次差异消失。[当前报告](results/release/limited-offset.json)的输入与 NVIDIA 输出摘要均和原报告相同。其中一条短重合区间在两边都提前截断约 0.00613，旧实现更接近解析解。

[第一批四边测试](results/release/limited-perimeter.json)和[第二批四边测试](results/release/limited-second.json)在同一双二次曲面的四条边上分别生成 25,000 条正反向线段。[角点专项](results/release/limited-corners.json)把线段起点或终点放在角点外 0 到 1.2e-5。每份报告还重放 4,096 次变换曲面查询，下表已排除这部分重复数据。

| 输入集 | 与 NVIDIA 逐位相同 | 严格解析偏差 | 超出模型容差 |
| --- | ---: | ---: | ---: |
| 四边 822056 | 100,000 / 100,000 | 80 | 79 |
| 四边 924717 | 100,000 / 100,000 | 70 | 69 |
| 角点 42119 | 4,096 / 4,096 | 3,400 | 0 |

严格解析检查比较端点类型、距离和 UV，阈值为 1e-8。模型检查按 1e-5 个模型单位比较端点世界坐标、距离、UV 回代曲面位置和解析端点，缺失或多余端点也计为失败。两边超限的样本相同。不能据此单独判定裁剪环闭合。

[第一批 79 条](results/release/limited-fail-822056.json)和[第二批 69 条](results/release/limited-fail-924717.json)均保留原始查询、解析端点、双方返回值与世界坐标误差。148 条的解析重合长度均小于输入区间的 1/12，终点都提前了。误差中位数约 0.02253，最大为第二批编号 25457 的 0.04937 个模型单位。原版 SimpleCoincidenceChecker 对一次线段从中点向两侧各取 6 个样点，间距正好是区间长度的 1/12。这里保留采样顺序，没有自动增加采样或切分请求。

第二批第 91487 条的起点超过角点约 3.43e-6。SmSurfaceDropCurve::FindBoundaryStartPoints 从首个有效小区间开始，逐段尝试把等参数线延长到下个断点。按这个顺序计算后两边都保留线段起点，首端 UV 落在角点，几何误差在模型容差内。

### 等参数线求导

[对照程序](iso-jets.py)对固定 U 和固定 V 分别调用 NVIDIA SmBSplineSurface::Evaluate 的矩形导数表。采用 20 种次数组合，包括 1 到 16 次、混合次数、非单位权重、重复节点和节点两侧相邻浮点数。[结果](results/release/iso-jets.json)中，50,000 个自然边界点和 50,000 个内部点的位置、沿线一阶和二阶导数共 900,000 个分量逐位一致。固定方向的夹持端点基函数值精确为一时，只读取一行或一列控制点。其余情况使用原张量求值路径。

串行和 oneTBB 的 xmake Release 构建分别重放复用缓冲区与按值返回的重载。两批四边测试、角点专项、偏移专项、主压力集及等参数线导数测试的报告逐字节一致。ASan 与 UBSan 构建重放基础集、偏移专项和等参数线导数测试，报告与串行结果相同。

### 串行 Release 计时

下表采用逐位相同记录的单次中位数，包含双方共同的解析偏差。求交计时含查询构造和结果收集，排除构造控制网和文本读写。短调用受时钟分辨率影响。原始记录见[四边计时](results/release/limited-perimeter-timing.json)、[主压力集计时](results/release/limited-timing.json)与[等参数线求导计时](results/release/iso-jets-timing.json)。

| 分支 | 本地 ns | NVIDIA ns | NVIDIA 用时 / 本地用时 |
| --- | ---: | ---: | ---: |
| U 下边 | 8,709 | 126,875 | 14.57 |
| U 上边 | 11,750 | 130,875 | 11.14 |
| V 下边 | 14,625 | 139,375 | 9.53 |
| V 上边 | 17,042 | 145,417 | 8.53 |
| UV 子域 | 625 | 4,541 | 7.27 |
| 主压力集重合 | 22,479.5 | 162,521 | 7.23 |
| 反向排除 | 125 | 125 | 1.00 |
| 边界等参数线求导 | 125 | 583 | 4.66 |
| 内部等参数线求导 | 459 | 583 | 1.27 |

### 复现

按 [SMLib 对照说明](smlib.md)构建后执行以下命令。加上 `--by-value` 可验证按值返回的求交重载，`--strict-shape` 会在严格解析检查失败时返回非零状态。四边两批即使没有启用严格模式，模型检查也会令程序写出报告后返回非零状态。

```sh
python3 -B "$SUITE/iso-jets.py" "$OUT/generator-serial" "$OUT/smlib-lines" "$OUT/iso-jets.json" --timing "$OUT/iso-jets-timing.json"
python3 -B "$SUITE/bounded-lines.py" "$OUT/generator-serial" "$OUT/smlib-lines" "$OUT/limited-base.json"
python3 -B "$SUITE/bounded-lines.py" "$OUT/generator-serial" "$OUT/smlib-lines" "$OUT/limited-stress.json" --seed 725103 --count 100000 --timing "$OUT/limited-timing.json"
python3 -B "$SUITE/bounded-lines.py" "$OUT/generator-serial" "$OUT/smlib-lines" "$OUT/limited-offset.json" --shifted --seed 144 --count 5000
python3 -B "$SUITE/bounded-lines.py" "$OUT/generator-serial" "$OUT/smlib-lines" "$OUT/limited-corners.json" --corners --seed 42119 --count 4096
python3 -B "$SUITE/bounded-lines.py" "$OUT/generator-serial" "$OUT/smlib-lines" "$OUT/limited-perimeter.json" --failures "$OUT/limited-fail-822056.json" --perimeter --seed 822056 --count 100000 --timing "$OUT/limited-perimeter-timing.json"
python3 -B "$SUITE/bounded-lines.py" "$OUT/generator-serial" "$OUT/smlib-lines" "$OUT/limited-second.json" --failures "$OUT/limited-fail-924717.json" --perimeter --seed 924717 --count 100000
```

## 全局求交

[原始记录](results/release/surface-lines.json)来自种子 37269 的 100,000 条有向直线，共用同一张双二次曲面。支撑面为 `(4u, 3v, 2 + 8u(1-u)v(1-v))`，自然域为单位方形，模型容差为 1e-5。覆盖垂直、边界、外部、对角、重合、相切、近切、倾斜、单侧和邻近双根，各 10,000 条。它们不代表 100,000 个独立实体。

| 返回内容 | 逐位一致 | 数量不同 | 数量相同但分量绝对差超过 1e-8 |
| --- | ---: | ---: | ---: |
| 孤立点 | 100,000 | 0 | 0 |
| 重合区间端点 | 100,000 | 0 | 0 |
| 两者同时逐位一致 | 100,000 | | |

每条记录按有符号距离排序后比较距离、XYZ 和 UV，包括空结果和正负零。重合区间按端点对比较。接入曲面分块之前同时逐位一致 34,574 条。接入分块后有 571 条沿边重合的记录仍有差异。核对控制网初值、导数尺度和边界断点后，这些记录的所有参与比较的分量都已逐位一致。求解器内部偏差值未纳入全局协议。

[四边重合测试](results/release/boundary-lines.json)另用种子 25013，在 U 和 V 的上下边界各测 10,000 条直线。初测有 44 条重合记录的末位不同。接入二次边界的局部重算后，40,000 条的孤立点和区间端点均逐位相同。两个测试集共用上述支撑面。

### 独立几何检查

- 上述 100,000 条中，24 条邻近双根和 3 条倾斜线的孤立交点数与测试构造预期不同。两边在相同的样例上出现偏差。预期包含按容差将近根合为区间的规则。
- [原始屋顶实体重放](results/release/roof-lines.json)覆盖另 1,024 组尺寸、旋转、平移和拱高。原始九个控制点、直线原点和方向以 17 位有效数字交给外部 SMLib。孤立交点数量及每个 T、U、V 均逐位一致，其中 898 组有两个交点，126 组两边都漏掉了两个解析交点。
- 以第 0 组为例，曲面是 `(2u, 19 + 1.75v, 2 + 0.5u(1-u)v(1-v))`，沿 X 轴的测试线起点为 `(0, 19.875, 2.0234375)`。原版的单个叶片仅给出中点初值，局部求解失败。解析距离为 0.5 和 1.5。
- 常规回归会核对原始控制网的 126 个已知漏解编号和其余解析交点，并对全部 1,024 组另行插入 U=0.5 的节点后检验流形和双交点。生产求交接口不会自行插入节点。使用 `--strict-shape` 可要求原网也满足解析检查，当前返回 1。几何正确性仍未通过。

## 局部求解

[测试脚本](local-lines.py)按两种方式调用原版 `SmSurface::LocalCurveIntersect`，每种均重放上述 100,000 条直线，比较是否命中、T、U、V 和残差的双精度位型。两组均在整张屋顶面上求一个局部解，未经过全局去重、过滤或重合段处理。

| 测试 | 直线参数范围 | 命中 | 未命中 | 差异 |
| --- | --- | ---: | ---: | ---: |
| [指定初值](results/release/local-lines.json) | [-16, 16] | 84,742 | 15,258 | 0 |
| [切平面初值](results/release/projected-lines.json) | [-15.37, 16.125] | 82,791 | 17,209 | 0 |

指定初值取区间中点或在已知交点附近施加固定扰动。自动初值的参考程序依次调用原版 `DropPointsToTangentPlane` 和 `LocalCurveIntersect`，复现首个局部解之前的初值选择。修正前，指定初值的前 10,000 次有 4,632 次不同。调整后保留直线单位向量和尺度的运算顺序，使用独立的单点求值计算最终残差，按原版叉积与角度测试进入近切分支。尚未验证奇异法线、病态投影和任意曲面的局部解。

### 受限点投影

[原始记录](results/release/point-min.json)对照 `SmSurface::LocalPointSolve` 默认选择的 `LocalPointSolve_1` 最小化分支。10 类各 10,000 个输入覆盖精确点、微扰、远点、外部点、边、角、子域、窄域、叶片初值和越界初值。U、V 与距离共 300,000 个分量逐位一致。原版在此分支允许对越界的舍入结果继续计算末段多项式。这个行为只在求解时启用。尚未验证奇异点和闭合面跨缝投影。

## 定位

- [求导](../../../components/turbo-shape/solid/surface/tensor-evaluator.cc)遵循 NLib 权重分母、有理基函数和逐点累加顺序。详见[张量面验证](smlib.md)。
- [局部求解](../../../components/turbo-shape/solid/query/line-solve.cc)对照 `SmLSIGlobalSolver::LocalSolve`、`SmCSIntersectENFO`、`SmCSNormalizeENFO`、`SmLocalSolveNd` 与 `SmMatrix`。比例裁剪只在至少一项实际裁剪量大于 1e-12 时启用。第 329 条由相邻叶片、端点投影和两级去重共同确定最终解。
- [全局路径](../../../components/turbo-shape/solid/query/surface-line.cc)复用[分块](smlib.md)，按叶片顺序处理双包围盒裁剪、切平面初值、[极向包围盒](../../../components/turbo-shape/solid/query/polar-box.cc)、[端点投影](../../../components/turbo-shape/solid/query/point-solve.cc)和[候选解合并](../../../components/turbo-shape/solid/query/line-candidates.cc)。缓存随不可变曲面释放，导数和迭代状态归每次查询所有。
- [控制网初值](../../../components/turbo-shape/solid/query/polygon-guess.cc)按 `FindPolygonTriangleGuess` 比较控制四边形内两个三角形的距离，再插值 Greville 参数。沿边重合对照 `SimpleCoincidenceChecker`、`FindBoundaryStartPoints`、`SnapToKnots` 和 `DropIsoCurve`。例如第 534 条查询的起点切向量长度为 4.000000000000001，原版用该长度推算终点 U。独立求解终点会改变末位。
- 边界遍历顺序取自 `SmSurfaceCache::GetIsoBoundaryCurves`。按 U 下界、V 下界、U 上界、V 上界保留先到的断点。四边测试第 1528 条中，`SmCurve::GlobalCurveIntersect` 在第二条曲线的解到达参数上界时，使用第二条曲线的参数范围收缩第一条曲线的求解区间。重算后的起点偏差从 4.44e-16 降为零，出口参数随之变为 0.14133744223873709。本地仅覆盖单段、单位域、单位权重的二次边界的这个分支。
- 仍需对照 `sm_ClassifyCurveSurfaceXSectPoint` 的额外初值、完整等参线求交、解析面和奇异点分支。直边路径保留有限线段检查，尚未完整迁移 `DropAndTrimCurve`、`SmSurfaceDropCurve::DoTrace` 和 UV 曲线求值。
- 若后续修改命中数量或拓扑，应先重放同一行并核查原版分支。仅可在结果完全相同的样本上讨论速度。三种入口的归一化、面裁剪和返回协议存在区别，报告中的计时不构成整体加速比。

## 重放

按[构建说明](README.md)准备变量和外部程序，`PATCH` 指向 `ts-solid-patch-test` 可执行文件。`surface-lines.py` 在逐位对照或独立几何检查任一失败时保留 JSON 并退出 1。`roof-lines.py` 默认只按逐位对照决定退出码，附加 `--strict-shape` 后同时要求通过解析检查。

```sh
python3 -B "$SUITE/local-lines.py" "$PATCH" "$OUT/smlib-lines" "$OUT/local-lines.json"
python3 -B "$SUITE/local-lines.py" "$PATCH" "$OUT/smlib-lines" "$OUT/projected-lines.json" --projected
python3 -B "$SUITE/local-lines.py" "$PATCH" "$OUT/smlib-lines" "$OUT/point-min.json" --point
python3 -B "$SUITE/boundary-lines.py" "$PATCH" "$OUT/smlib-lines" "$OUT/boundary-lines.json"
python3 -B "$SUITE/roof-lines.py" "$PATCH" "$OUT/smlib-lines" "$OUT/roof-lines.json"
python3 -B "$SUITE/roof-lines.py" "$PATCH" "$OUT/smlib-lines" "$OUT/roof-lines.json" --strict-shape
"$PATCH" --strict-shape
python3 -B "$SUITE/surface-lines.py" "$PATCH" "$OUT/body-reference" "$OUT/smlib-lines" "$OUT/surface-lines.json"
```

## 内存和回归

[计时记录](results/release/surface-lines.json)只在前 2,000 条中选取三方输出逐位一致、无区间且解析检查通过的样本。下表为本机串行 Release 的单次调用中位数，单位为纳秒。原版直接查询支撑面，本地入口包含面查询封装。计时只反映这些样本。

| 类别 | 样本 | 本地 | SMLib |
| --- | ---: | ---: | ---: |
| 垂直 | 105 | 709 | 5,625 |
| 边界 | 135 | 750 | 5,625 |
| 外部 | 200 | 166 | 125 |
| 相切 | 136 | 12,563 | 48,479.5 |
| 近切 | 97 | 13,792 | 57,458 |
| 单侧 | 27 | 3,625 | 26,875 |
| 对角 | 5 | 12,375 | 63,458 |
| 倾斜 | 13 | 7,166 | 44,417 |

`ts-solid-allocations` 交替运行新建输出与复用输出各七轮。每轮 10,000 次，逐条核查单点、双点、区间与空集。一次串行 Release 的中位耗时分别为 77.01 和 76.67 毫秒。普通 C++ new 和 new[] 调用分别为 22,500 和 0，复用前预热四次。计数不包含平台分配器内部调用。与此前使用不同算法的复用测试记录 15.95 毫秒相比，本轮耗时明显增加。

oneTBB 版本与串行版在 100,000 组点投影、两组各 100,000 条局部求交、10,000 条全局求交、40,000 条四边重合查询及 1,024 个原始屋顶实体上输出一致。ASan 和 UBSan 检查覆盖实体回归、100,000 组点投影、10,000 条全局求交、40,000 条四边重合查询和屋顶分块，未报告错误。macOS leaks 对 oneTBB 的 `ts-solid-patch-test` 和 `ts-solid-test` 均报告零泄漏。

oneTBB 版本另核对了 1,024 条实体查询、1,600 条壁厚记录与 1,600 条选取记录，壁厚剔除计时列，均与此前记录一致。
