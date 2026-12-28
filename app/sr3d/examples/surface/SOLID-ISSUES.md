# Turbo Shape Solid 几何引擎修复专项

按独立问题编号，保留原生调用与 Sr3D 操作结果。前六项均已转交 GeoN 并通过 macOS arm64 Release 独立复测。联合脚本退出码为 0，原生与编辑器主矩阵均为 924/924，原生缩放组 16/16。前三项的历史验证如下。上次复测静态库 SHA-256 为 `b5cf2e60806c280475f65360558bff7583e9c650e92720ac1e1cbb496018a0e4`。圆环交互更新后再次运行联合检查，静态库 SHA-256 为 `d0ed63ac504a600878358a6cd4640ae2da4270e5d584679a04f904f40c7ce0d6`，两组 CSV 仍与 GeoN 一致，缩放组 16/16 通过。以下失败数、复现输出与 CSV 记录修复前基线。编辑器补偿保留，复杂曲面和斜切仍需单独验收。

| 编号 | 触发条件 | 原生结果 | Sr3D 影响 | 验收入口 |
| --- | --- | --- | --- | --- |
| [SOLID-009](#solid-009) | 三次样条反向后弧长异常 | GeoN 变更后正反向均约 17.93665 mm | 已直接调用原生 ArcLength 复验 | sr3d_cad_tests 的 SOLID-009 inspector length |
| [SOLID-008](#solid-008) | 实体和草图同时写入 STEP | 修复后混合 STEP 24/24 通过 | 完整导出、回读并再次挤出通过 | [原生回归](../../../../benchmark/turbo-shape/solid/step-mixed.cc) 和 CheckCircularStrokes |
| [SOLID-007](#solid-007) | 相邻平面共享样条边 | 修复后 8 条有效边通过，4 条相切或越界边拒绝 | 36/36 方向与模式组合通过 | [独立复现](knife-repro.cc) · `check-solid.sh` |
| [SOLID-006](#solid-006) | STEP 重开后再平行斜切 | 原生 24/24 无结果，修复后 24/24 通过 | 2 mm 薄片 24/24 通过 | [基线](repeat-audit.csv) · [复测](repeat-verified.csv) · `--repeat-audit` |
| [SOLID-005](#solid-005) | 单边倒圆后对角纵切或倾斜横切 | 原生 36/36 无结果，修复后 36/36 通过 | 原先 24 例横切失败，修复后 36/36 通过 | [基线](oblique-audit.csv) · [复测](oblique-verified.csv) · `--oblique-audit` |
| [SOLID-004](#solid-004) | R5 倒圆纵切经过圆弧或相切边 | 原生 96/120 无结果，修复后 120/120 通过 | 含补偿 120/120 通过 | [原始数据](roll-audit.csv) · [独立复测](roll-verified.csv) · `--roll-audit` |
| [SOLID-003](SOLID-003.md) | 双距离圆角 5 和 0.001 mm，或交换两侧 | PRECISION，主矩阵 24/672 次失败，另有 16/16 次缩放对照失败 | 修复后原生和编辑器 672/672 通过，缩放 16/16 通过 | [逐例数据](conic-audit.csv) · `--conic-audit` |
| [SOLID-001](#solid-001) | 40 mm 方块单边 R5，向外推平面端盖 5 mm | OffsetFaces 返回无效体，24/24 次失败 | 修复后原生与编辑器均 24/24 通过 | [逐例数据](solid-audit.csv) · `--solid-audit` |
| [SOLID-002](#solid-002) | 同一倒圆体过质心沿三轴切割 | SplitBody 无结果，36/36 次失败 | 修复后原生与编辑器均 36/36 通过 | [逐例数据](solid-audit.csv) · `--solid-audit` |

前四组见[内核对照](../../../../benchmark/sr3d/solid-audit.h)，连切见[导入回归](../../../../benchmark/sr3d/cad-tests.cc)。各编号按原生结果验收。保留旧数据供修复前后对照，另存复跑结果。内核接口通过后，还需验证闭合性、体积、操作历史及编辑器回归，再评估是否移除补偿逻辑。将来新增问题沿用编号，记录输入、原生结果、对照组、影响范围和验收条件。

## Sr3D 独立验收

在 Sr3D 默认 Release 目录强制重建 nerion-cad-kernel 并重新链接 sr3d_cad_tests。联合检查输出与 [GeoN 端面和切割数据](../../../../benchmark/turbo-shape/solid/sr3d-solid-audit.csv)、[双距离数据](../../../../benchmark/turbo-shape/solid/sr3d-conic-audit.csv)分别逐字节一致。原始失败 CSV 未覆盖。

- [编辑器推拉和双距离圆角](../../model/surface/operation.cc)分别调用 OffsetFaces、FilletTwoDistances，推拉失败后才尝试等截面补偿。[平面切割](../../model/surface/direct-solid.cc)先调用 SplitBody。原生调用和编辑器结果独立统计。
- [常规 CAD 回归](../../../../benchmark/sr3d/cad-tests.cc)验证无历史 STEP 端面推拉的 +5 和 −5 mm 操作顺序、再导入后三轴切割回放的各分件体积和质心。另把 5 和 0.001 mm 两种排列分别写入 v34 工程再重开，校验完整操作、闭合性和体积。
- [内核适用范围](../../../../benchmark/turbo-shape/solid/sr3d-audit.md)限轴对齐长方体单边四分之一圆柱倒圆的单端盖，以及完整横截面或避开圆弧的轴向纵切。SOLID-004 扩展了穿越圆弧的纵切。未验收任意斜切、组合倒圆或面来源映射。

## SOLID-004

40 mm 立方体从 (−20, −20, −20) 开始，经 STEP 往返后对第 0 条边倒 R5。直接调用 Box 且未经 STEP 回读时，对应的是第 3 条边。沿 X 轴法向在 x = −18 mm 处切割，负侧应为 3023.6476090008 mm³，总体积为 63785.3981633974 mm³。原生 SplitBody 在此处和 x = −15 mm 相切边均无结果，在 x = −14 mm 正常。原始库指纹为上文 d0ed63ac 开头的版本。原实现仅允许纵切距外壁大于半径，Sr3D 当时由 SectionPair 补偿。

GeoN 增加[圆弧切分](../../../../components/turbo-shape/solid/split/roll-cut.cc)后，Sr3D Release 独立重建的静态库 SHA-256 为 `264c2e4ba7559c3a6bd5d340f2af2957c3fcdc83e7a27cefa7a82ddb08d0d9f8`。逐条验证 12 条边、两个纵切方向、距外壁 0.5、2、4.5、5、6 mm。以圆弓形面积独立计算薄侧体积，验证两侧闭合性、体积、质心一阶矩和 R5 圆柱面数量。另将每个原生切面反向，验证前后侧互换。CSV 中 −1 表示没有得到预期分件，−2 表示无效体或未闭合，−3 表示侧别或守恒失败，−4 表示圆柱面检查失败，−5 表示反向检查失败。

常规 CAD 回归另将倒圆体导出再导入无历史 STEP，在距外壁 2 mm 处纵切，再分别选任一侧过质心横切。48 组历史重放均得到三个闭合实体，各自体积正确且各保留一个 R5 圆柱面。该验证不涵盖跨版本面编号稳定性。

## SOLID-005

40 mm 居中方块经 STEP 往返后，逐条边倒 R5。以倒圆轴正向单位向量 z 和指向原棱中点的单位向量 d 构造两组平面。对角纵切过质心，法向为 z × d。倾斜横切的法向为归一化的 z + 0.25 d，过质心或沿轴偏移 6 mm。两端盖均未被切到，负侧体积等于截面积乘以轴向平均高度，分别为 31892.699081699 和 41460.508806208 mm³。修复前库 927dc411…，修复后原生与编辑器各 36/36 通过。

## SOLID-006

将同一批单边 R5 方块绕质心依次旋转 Y 27°、X −15°，沿 Z 平移 93 mm。STEP 重开后选择圆柱轴绝对分量最大的坐标方向，在质心正向 1 mm 处切开。重放历史，将两块分别导出 STEP 再打开。对每条切口弧取五点检查其到轴线和切面的距离，再向分块内部平移 2 mm 平行切割。薄片体积为截面积乘以 2 mm 再除以轴向余弦绝对值。原库 1fa7de71… 未返回结果，编辑器补偿通过。最终 Release 库 `79e2957ac4f3b3cb43435f9fa72edc85b14ff752bd7b82166e7ddf3e1e20e474` 通过全部 24 组。

另在常规 CAD 回归中验证第 8 至 11 边正侧 Z = 97 mm 的 3 mm 薄片。第 10 边中间控制点越界但曲线本身未越界，原生和编辑器独立切割均通过。其余三例实际切到端盖尖角，仅验收编辑器补偿，按减去四面体后的体积核验。四件均重开 STEP 验证体积。尚未覆盖切面直接横穿圆柱端弧或任意自由曲面。

## 交给引擎团队时如何复测

复测时保留 SOLID-003 防止精确输入回退。SOLID-001 和 SOLID-002 在下列样例中已有编辑器补偿，仍需对原生接口单独验收。后续仅在绕过交互层也能复现时新增内核编号。拖柄、快捷键、参数映射等问题由编辑器侧跟进。

在仓库根目录使用已配置的 macOS arm64 Release 环境执行。先重建，再运行[联合检查脚本](check-solid.sh)。如构建目录不同，可在脚本后附上包含测试程序和静态库的目录。

```sh
xmake build sr3d_cad_tests
sh app/sr3d/examples/surface/check-solid.sh
```

脚本依次跑独立复现、72 次推拉与切割相关检查、672 次双距离圆角、16 次缩放对照、120 组纵切、36 组斜切和 24 组连切。任一组发现差异仍继续后续组。将脚本打印的结果目录随修复提交交回，包含构建指纹和退出码、原生输出、五份 CSV 以及缩放日志。临时可执行文件自动删除，原有 CSV 保留作基线。

| 联合退出码 | 处理 |
| --- | --- |
| 0 | 全部通过，继续常规 CAD、工程回放和交互回归 |
| 1 | 仍有原生差异，检查有差异的行及缩放日志 |
| 2 | 编辑器结果也有差异或矩阵未跑全，修复前基线为 2 |
| 3 | 构建、独立复现输入或进程异常，先排除环境问题 |

## 一次运行复现三项

[独立复现程序](solid-repro.cc)只依赖 Turbo Shape Solid，在内存中构造输入，不需要 Sr3D 界面或用户文件。在仓库根目录执行，以下路径对应本机 macOS arm64 Release 构建。

```sh
clang++ -std=c++20 -Icomponents/turbo-shape -I. -I/opt/homebrew/opt/glm/include \
  -Ibuild/sr3d-sdk/absl/include app/sr3d/examples/surface/solid-repro.cc \
  build/macosx/arm64/release/libnerion-cad-kernel.a -o /tmp/sr3d-solid-repro
/tmp/sr3d-solid-repro
```

修复前输出如下。退出码 1 表示至少一项仍有差异，2 表示基准输入构造失败，0 表示四行均通过。

```text
SOLID-001 pass=0 status=1
SOLID-002 pass=0 result=0
SOLID-003 b=0.001 pass=0 status=7
SOLID-003 b=0.002 pass=1 status=0
```

修复后先重编译并重新链接复现程序，再跑下文及 [SOLID-003](SOLID-003.md) 的完整矩阵。示例使用 STEP 往返后的拓扑编号。若内核改变编号，先核对原始边 0 和倒圆后端面 2。

## SOLID-001 和 SOLID-002 共用复现环境

在 macOS arm64 Release 上复现两类原生能力缺口。60 条失败记录来自同一组旋转及对称用例。未观察到崩溃，也没有把超尺寸、相切或退化操作计入失败。下列期望来自解析几何，尚未在 Plasticity 中逐例量测。交互对照见 [Plasticity 盘点](PLASTICITY.md) 和 [桌面记录](VERIFICATION.md)。

| 独立操作 | Solid 原生通过 | Sr3D 通过 | 期望体积 mm³ |
| --- | ---: | ---: | ---: |
| 逐一选 12 条边中的一条，倒圆 R5 | 12/12 | 12/12 | 63785.3981634 |
| 每次从上述倒圆体出发，两个端面分别外移 5 mm | 0/24 | 24/24 | 71758.5729338 |
| 每次从上述倒圆体出发，过质心做 X、Y、Z 法向切割 | 0/36 | 36/36 | 两件合计 63785.3981634 |

## 重跑

在仓库根目录使用 Sr3D 的 Release 构建环境执行。其他平台按实际构建目录调整可执行文件路径。

```sh
xmake build sr3d_cad_tests
build/macosx/arm64/release/sr3d_cad_tests --solid-audit > /tmp/sr3d-solid-audit.csv
```

[执行代码](../../../../benchmark/sr3d/solid-audit.h) · [本次逐例数据](solid-audit.csv)。本次输出为 `72/72 cases, Solid differences 60, Sr3D differences 0`。退出码 1 表示只有原生差异，2 表示用例不完整或编辑器也有差异，0 表示全部通过。常规 CAD 回归不带此参数。

编号从 0 开始。axis_or_face 在推面时是倒圆后的面号，在切割时 0、1、2 为 X、Y、Z 法向。体积列 −1 表示没得到要求的结果，−2 表示实体不闭合或切割分件无效，−3 表示推拉质心或切割分件校验不通过。solid_status 对单实体为 Body::Status()，切割时 −1 表示空返回。检查闭合流形和体积，绝对误差小于 0.00001 mm³。推拉后质心误差须小于 0.0000001 mm。切割要求正反侧各一件，两个质心分处切面两侧，按切面位置和圆角所在侧分别校验每件体积。这些检查仍不能证明局部曲率与 Plasticity 完全一致。

## 共用输入

用 [NewSurface](../../model/surface/model.cc) 生成中心在原点的 40 mm 立方体。CAD 为 XOS::TS::Solid。先把 CAD::Box(glm::dvec3(40.), glm::dvec3(-20.)) 写为 STEP 再读回首个实体 box，以保持拓扑编号一致。每个分支均从未改动的 rounded 开始。

```cpp
auto rounded = CAD::BlendEdges(box, std::array{CAD::EdgeBlend{0, CAD::BlendKind::ROUND, 5.}});
auto moved = CAD::OffsetFaces(rounded, std::array<size_t, 1>{2}, 5.);
auto cut = CAD::SplitBody(rounded, {rounded.Centroid(), {0, 1, 0}, {0, 0, 1}});
```

截面积 A = 40² − 5² × (1 − π/4)。倒圆后体积为 40A，外推后为 45A。

<a id="solid-001"></a>

## SOLID-001 · OffsetFaces 拒绝带圆弧的平面端面

边 0 对应端面 2 和 4。任选一面外推 5 mm，返回无效 Body，状态 1。预期沿该端面外法向延长，半径不变，另一端固定，质心沿外法向移动 2.5 mm。建议检查 [offset.cc 的 Move](../../../../components/turbo-shape/solid/offset/offset.cc)，完整回转轮廓识别失败后，带 geometry_ 的壳直接返回空结果。

Sr3D 在原生偏移失败后校验等截面条件，沿端面法向伸缩原始顶点和有理曲线的齐次控制点，同步更新端面与圆柱支撑面，检查体积、质心和闭合性。有匹配倒圆历史时还从原始毛坯重建圆角，保留后续切割能力。[常规回归](../../../../benchmark/sr3d/cad-tests.cc) 另测边 0 两端各 ±5 mm、回放后再次推拉和三轴切割。−40 和 −41 mm 应拒绝。无历史 STEP 的覆盖范围见[导入回归](VERIFICATION.md#无历史-step-端面推拉)。

<a id="solid-002"></a>

## SOLID-002 · SplitBody 拒绝过质心的有效切割

示例平面法向为 X，另外两轴循环替换基向量。三个方向均返回空 optional。预期各生成两个有封口的闭合体，原始圆柱面保留，体积守恒。[split.h](../../../../components/turbo-shape/solid/split/split.h) 当前只声明支持平面壳或特定回转体。建议增加混合平面与圆柱面的切割支持，并区分不支持、未相交和数值失败。

Sr3D 对有匹配历史的倒圆体可先切毛坯再重建分段圆角，见 [CutBlend](../../model/surface/direct-solid.cc)。此结果不代表任意导入曲面、斜切或多重圆角均已支持。

## SOLID-007

40 mm 方块的顶面沿 (−20, 0, 20) 至 (20, 0, 20) 分成两张平面。保持两个面的共边索引不变，换成控制点 (0, y, 20) 的二次 Bézier。修复前直边通过，y 为 0、4、12、−12 mm 时原生 FromPatches 均返回相交错误 4。

GeoN 修复后，Sr3D 独立重编 Release 并运行 `sh app/sr3d/examples/surface/check-solid.sh`。四条有效边均返回 0，闭合体体积 64000 mm³，表面积 9600 mm²。y 为 50 mm 时中点越界 5 mm，仍返回 4。适用范围为凸直边外环内沿弦向单调的单条样条。原有 924 例及 16 例缩放均无差异，保留旧 CSV。静态库 SHA-256 为 `757135dc768e8e98a16e4071ad39340f96e3aa5c8971fc15da9c6f7d06d9dfed`。

补充复验使用 Release 静态库 `a754e6254aec2ce828032e1fdd9a3c0694269ec65e7521262df8ce22630f1ec7`。y 为 ±30、±39 mm 时控制点在面外，实际曲线最远仅到 ±15、±19.5 mm。四例原生均通过，Sr3D 切面后导出 STEP 再读入，仍有七张面，检查了弧中点与体积。y 为 ±40 时与边界相切，±50 时越界，四例均按预期拒绝。原生独立复现扩展到十二条样条，原 924 例和缩放 16 例保持无差异。

### SOLID-008

修复前，原生 SaveGeometry 在实体写入分支要求独立曲线和曲面均为空。草图挤出后保留原曲线会导致整个零件写入失败。单独导出任意一组均成功。以下为交给 GeoN 的原始复现。

```cpp
using namespace XOS::TS::Solid;
Geometry doc;
std::string bytes;
doc.bodies_ = {Box({40,40,40}), Tube(5,4,16)};
bool parts = SaveGeometry(doc, GeometryFormat::STEP, bytes);
doc.curves_.push_back(*Curve::Arc({0,0,0}, {5,0,0}, {0,0,1}, 2*std::acos(-1.), 4));
bool mixed = SaveGeometry(doc, GeometryFormat::STEP, bytes);
doc.bodies_.clear();
bool sketch = SaveGeometry(doc, GeometryFormat::STEP, bytes);
// parts=true, mixed=false, sketch=true
```

另以底半径 5+4 tan(10°)、顶半径 5−12 tan(10°)、高度 16 mm 的圆台及其两端开口、壁厚 −1 mm 的锥管替换 Tube，结果相同。

GeoN 修复后，Sr3D 在 macOS arm64 Release 使用静态库 `6196c2831d1e94ad4628e7500c4f390212e423f01d62e5e913b57104725b178c` 重新链接。以上三组原生合写均成功。24 组内存、二次写入、文件回读通过。Sr3D 回读后核对方块和锥管体积，草图仍为半径 5 mm 的圆，能够再生成独立实体。另测实体、圆柱曲面和草图共存。保留显式分组导出。未验证混合装配层级和无限平面。

## SOLID-009

旧工程的三次样条，节点向量为 0、1/3、2/3、1，重数依次为 4、3、3、4。控制点 Z 均为 0，权重均为 1，按次序给出 XY。

```text
(1,10) (3,7) (7,5.5) (7,10) (7,13)
(9,9.9999999999999982) (9,9.9999999999999982) (9,10) (7,10) (7,5.5)
```

对曲线及其 ReversedChecked 结果调用默认 ArcLength，原始读数为 14.296837882324 和 15.086076955188 mm。两者的 30000 段弦长和都是 17.936651323311 mm。已交给 GeoN。重编 arc-length.cc 并重新链接 Release 后，正向与 17.9366514 mm 的差小于 0.00001 mm，反向长度差小于 0.000001 mm。检查器直接调用 CAD::ArcLength。此例与编辑器旧绘制方式误用 Hermite 切向量的问题分开处理。

最终独立复验使用静态库 `7f54ce28a89e148ce97bcb3f6a0d8cea97447b69c9c54afffce05acfcbd64688`。已将 [arc-stationary.cc](../../../../benchmark/turbo-shape/solid/arc-stationary.cc) 接入 check-solid.sh。正向 17.936651370427334 mm，反向 17.936651370471875 mm，独立 Simpson 参考 17.936651370438948 mm。精确零导数和近零导数、分段、跨节点和裁剪检查通过。

## 重建曲线期间的 Release 编译复验

`sr3d_menu_tests` 构建曾在 `solid/blend/variable-loop.cc:53` 因 `Curve::Adopt` 需要 `Basis&&` 而收到常量引用失败。已转交 GeoN，改为 `Basis(curve.Space())` 后，Sr3D Release、菜单和 CAD 回归均通过。此项为编译问题，未发现对应几何算例失败。

联合复验的 arm64 Release 静态库 SHA-256 为 `489fc73f5b97c662ebb3ba2dbceac5e91ba89ff45d3e2432316eeb83de9308bc`。运行 `sh app/sr3d/examples/surface/check-solid.sh` 返回 0。五组矩阵 72、672、120、36、24 共 924 例，Solid 与 Sr3D 差异均为 0，缩放 16 例无差异。未覆盖仓库原 CSV。
