# Printer Slicer

独立的单材料 FFF 切片库。输入为已经加载到内存的三维三角形，输出为切层轮廓、带线宽和用途的挤出路径，或单喷头笛卡尔 G-code。几何类型使用 GLM 双精度向量，构建只需要兼容 C++20 的工具链和 GLM。

## 调用

`Slice(triangles)` 返回 `std::vector<Layer>` 或 `SliceError`。一次调用即可生成 G-code。

```cpp
#include "components/printer-slicer/gcode.h"

using namespace XOS::PrinterSlicer;

SliceError ExportModel(std::span<const Triangle> triangles, std::ostream& output) {
    Pipeline pipeline;
    pipeline.options_.layer_height_ = 0.20;
    pipeline.options_.infill_density_ = 0.18;
    pipeline.UseAutomaticSupports();
    GcodeOptions printer;
    printer.build_size_ = {220, 220, 250};
    return SliceToGcode(triangles, output, pipeline, printer);
}
```

每个 `Triangle` 有三个 `glm::dvec3` 顶点。已有索引网格可传 `MeshView{vertices, indices}`，其中 `indices` 为三元 `uint32_t` 索引。调用期间保持数组有效。坐标单位为毫米，XY 延续输入坐标，最低的有效 Z 放在热床零平面。网格应封闭，坐标完全相同的顶点会自动焊接。相交轮廓、开口网格、非流形边、非法索引和资源用尽会返回带位置的结构化错误。轮廓按奇偶规则解释嵌套，外环逆时针，孔顺时针。仅需几何截面时，把 `generate_toolpaths_` 设为 `false`。

## 可插拔管线

职责链按 `PLAN_LAYERS`、`BUILD_CONTOURS`、`BUILD_WALLS`、`BUILD_INFILL`、`BUILD_SUPPORTS` 执行。最后一步由支撑开关控制。各 Pass 位于 [passes](passes)。

用 `pipeline.AddHandler(Stage::BUILD_INFILL, handler)` 定制单个 Pass，也可在 `Pipeline::handlers_` 注册接收全部阶段的处理器。每个阶段按注册顺序运行回调。返回 `PASS` 将任务交给下一位处理器，链尾使用默认 Pass。返回 `HANDLED` 表示处理器已生成该阶段结果。返回 `SliceError` 终止整个任务。回调在调用线程同步运行，可以读取其他阶段的结果，并修改自己负责的字段。规划阶段负责层高，轮廓阶段负责 `contours_`，走线阶段负责路径。通过 `Pipeline::observer_` 订阅阶段完成事件，通过 `Pipeline::stop_` 取消正在运行的任务。

## 几何与打印能力

- 共享网格边标识用于闭环重建，Z 区间索引排除与切平面无交点的面。支持固定层高、指定首层和基于三角面法向的自适应层高。
- 轮廓使用分离凸环偏移或通用胶囊裁剪处理凸角、凹角、孔及偏移分裂。符合间隙条件的平行窄壁可生成单道路径。每个由两个凸环围成且常规墙线完全消失的薄壳岛可独立生成一条闭合走线，并逐段验证挤出线宽。两端均窄于标称线宽的长四边形薄条也可生成逐段变宽的单道路径。每段的挤出包络都校验到模型边界。同层厚壁岛仍按正常工艺处理。未闭合的偏移或过小的截面可通过 `Layer::has_unresolved_walls_` 检查。
- 平行扫描线生成交替方向的直线填充。邻层覆盖检测产生局部顶底壳，双端有锚点的底部线可使用桥接速度和流量。发现邻层几何变化时，按材料岛评估多个桥向。同一连通顶面下的多个开口，如果能连同锚固区分开，可各自选择方向。重叠区域共用桥向。用 `bridge_anchor_mm_` 可指定每端所需的搭接长度。
- 支撑可自动混用直肋、树形、扇形和斜撑，也可指定平行直线、逐层正交网格或锥形树支撑。直线与网格支持致密接触层，锥形树支撑可按材料和载荷参数计算枝条截面。
- G-code 输出对整件模型做热床空间和走线校验，同时应用挤出截面、耗材直径、体积流量上限和长距离空移回抽。默认配置使用 220 × 220 × 250 mm 的笛卡尔热床，启用自动居中，热端 200°C，热床 60°C。G-code 默认优化同用途开口填充的空移顺序。最多八条的批次在固定出口的约束下精确求解，较大批次仅采纳按实际回抽规则计时有收益的候选。与外壁和孔洞保持间隙的短距离稀疏填充空移可省去回抽。这两项均可关闭。使用真实机器时应传入对应的配置并验证固件指令。输出流由调用方管理。

对照 OrcaSlicer 源码时，重点研究了按 Z 限定面求交范围、沿共享拓扑闭合曲线、偏移后的墙线路径、填充前的表皮分类、Arachne 可变珠宽，以及有避让空间和枝条合并的树支撑。本库的几何及走线代码独立实现。参考 [TriangleMeshSlicer](https://github.com/OrcaSlicer/OrcaSlicer/blob/main/src/libslic3r/TriangleMeshSlicer.cpp)、[PerimeterGenerator](https://github.com/OrcaSlicer/OrcaSlicer/blob/main/src/libslic3r/PerimeterGenerator.cpp)、[PrintObject](https://github.com/OrcaSlicer/OrcaSlicer/blob/main/src/libslic3r/PrintObject.cpp)、[Arachne](https://github.com/OrcaSlicer/OrcaSlicer/blob/main/src/libslic3r/Arachne/WallToolPaths.cpp) 和 [TreeSupport3D](https://github.com/OrcaSlicer/OrcaSlicer/blob/main/src/libslic3r/Support/TreeSupport3D.cpp)。

## 自动混合支撑

调用 `pipeline.UseAutomaticSupports()` 可选择并开启自动混合支撑。用 `pipeline.SetSupportsEnabled(false)` 关闭支撑，再传 `true` 可恢复原结构配置和托点编辑。开关作用于后续切片，`pipeline.SupportsEnabled()` 可读取当前设置。默认从热床起支撑。允许利用模型上的台阶时，设 `pipeline.options_.support_placement_ = SupportPlacement::EVERYWHERE`。这种模式会检查落脚截面的边界，并验证每道底部走线的中心线下方都有实际挤出。

```cpp
Pipeline pipeline;
pipeline.UseAutomaticSupports();            // Select and enable automatic supports.
pipeline.SetSupportsEnabled(withSupports);   // Toggle without losing the chosen pattern or edits.
auto result = Slice(triangles, pipeline);
if (const auto* layers = std::get_if<std::vector<Layer>>(&result)) {
    auto usage = MeasureSupportMaterial(*layers, 1.75);
    if (const auto* material = std::get_if<SupportMaterial>(&usage)) {
        ShowSupportUsage(material->volume_mm3_, material->filament_mm_);
    }
}
```

`MeasureSupportMaterial` 直接读取切片走线，返回支撑本体和接触层合计的体积（mm³）与耗材长度（mm）。耗材直径缺省为 1.75 mm。关闭支撑或结果中没有支撑走线时，用料为零。统计采用与 G-code 写入相同的挤出规则，精度为 G-code 数值取整前的规划用量。

采样行跟随区域的轮廓方向，细悬边会获得独立采样行。连续斜面上的相邻采样还会检查三维距离和中间各层的材料连通性。宽悬挑可使用共用主干的树枝，狭长悬边要求连续的承托线，有可用台阶时还会尝试缩短落脚距离。算法先检查托点覆盖、层间搭接、模型间距、结构间干涉和承载约束，再按实际挤出体积选择这一行的分组与结构。用料相同时优先保留最弱构件承载余量较大的组合，余量也相同时优先减少起笔。

高悬挑的支撑加宽后，相邻采样行可能争用同一块空间。自动模式会撤回冲突区的试排走线。有模型落脚面时会尝试从另一侧规划，必要时会把相邻行合成连续承托面，调整支撑头与根部的位置。托点及手动编辑保持在原坐标。共用支撑按整组托点的载荷计算，并逐层检查挤出走线与模型的间隙。

默认使用高细比约束进行几何筛选。提供同一材料和工艺实测的 `tree_mechanics_` 后，自动模式会按每个托点的载荷和安全系数检查轴压、偏心弯曲和弹性屈曲，并按需增加相互粘接的并行走线。受限空间内找不到合格结构时，返回带层号的 `SUPPORT_STABILITY_FAILED`。可用 `max_support_search_steps_` 控制搜索预算，超出预算返回 `RESOURCE_LIMIT`。

预览可用每道走线的 `Toolpath::support_form_` 为支撑分类着色。每个受托模型层的 `Layer::support_contacts_` 给出原采样位置、实际托点 XY 及下方承托层号。托点的 XY 沿用输入坐标，Z 是模型移到热床后悬挑下表面的高度，单位均为毫米。界面可复制选中的托点，在原采样单元和同一悬挑内移动后重新切片。无效或过期的编辑返回 `INVALID_OPTIONS`。

```cpp
auto moved = selectedContact;
moved.position_ += glm::dvec2(0.1, 0.0);
pipeline.options_.support_contact_edits_.push_back(moved);
auto updated = Slice(triangles, pipeline);
```

自动模式还从焊接后的网格提取悬空局部低点，以及两侧表面均向上延伸的水平锐脊。锐脊按弧长布托点，再与截面采样一同参与支撑截面计算。针对有实际挤出的新孤岛，规划器也检查前一层是否有承托。

内置轮廓保留原网格的连通壳标识。封闭壳嵌套形成的内腔会在预览中标记为 `Contour::sealed_void_`，贯通孔可与内腔区分。对于已标记的内腔，G-code 预检会检查支撑挤出的整个线段及线宽。检测到困在其中的支撑时，返回 `ENCLOSED_SUPPORT` 和层号。需要永久保留内撑时，可设置 `GcodeOptions::allow_enclosed_supports_ = true`。有开口但拆卸工具无法伸入的空间仍需检查工具净空。

若已测得当前机型、材料、层高和冷却条件下可接受的桥接净跨，可把该值（毫米）赋给 `cavity_bridge_span_mm_`。自动模式只有在跨过该腔的屋顶走线均满足跨度和双端锚固要求、且走线实际覆盖采样托点时才省去相应支撑。默认为零，保留原支撑策略。回归样件的内腔为 8 × 6 × 6 mm，跨度上限设为 4 mm 时导出拒绝封闭内撑。设为 9 mm 并沿样件轴向铺线时，屋顶通过桥接预检，腔内支撑用料为零。

## 顶面与运动估时

设置 `pipeline.options_.finish_top_surfaces_ = true` 可启用裸露顶面的单调走线。设置 `iron_top_surfaces_ = true` 会同时启用顶面走线和最后一道低流量熨平。两项默认关闭。下一层覆盖区域会从裸露顶面中扣除。预览用 `TOP_SURFACE`、`IRONING` 区分这两种路径。`GcodeOptions` 可分别指定顶面和熨平的速度、流量倍率，并用 `top_fan_percent_` 控制加工顶面时的风扇。

`EstimatePrintTime(layers, printer, motion)` 返回运动秒数或 `SliceError`。它沿用 G-code 的实际走线顺序、速度、回抽和体积流量限制，通过前向加速、反向制动以及拐角限速估时。`MotionProfile` 可指定打印、空移、回抽加速度（mm/s²）和拐角偏差（mm）。估算范围从归零后的首个定位运动到最后一段运动结束。升温、归零耗时及固件额外等待需另计。

## 力学校验树支撑

使用已标定的材料和载荷时，把它们传给 `pipeline.options_.tree_mechanics_`。下例参数由调用方按机型、材料及工艺选择。

```cpp
pipeline.options_.generate_supports_ = true;
pipeline.options_.support_pattern_ = SupportPattern::TREE;
pipeline.options_.tree_mechanics_ = TreeSupportMechanics{
    .modulus_mpa_ = printedModulus,
    .allowable_stress_mpa_ = allowableStress,
    .axial_load_per_tip_n_ = axialForce,
    .lateral_load_per_tip_n_ = lateralForce,
};
```

托点载荷沿路径汇入热床。空心枝条按轴压、偏载弯曲和局部屈曲选择截面，再用整枝屈曲风险的保守估计分配弯曲刚度。最后检查相邻层的支撑壁搭接、枝条互相干涉和模型间距。给定托点与路由，算法对满足这些模型约束的截面控制用量。超出允许半径、托点无法连到热床或空间不足时，返回 `SUPPORT_STABILITY_FAILED` 及相关层号。

此模式采用等效弹性梁。热床附着、层间粘结、支撑面拆除和喷嘴动态冲击的定量验收依赖目标机型上的实打。材料参数应来自同工艺打印试样。载荷以 N 计，材料属性以 MPa 计，默认安全系数为 2。

支撑走线默认开启 `GcodeOptions::optimize_support_travel_`。优化器在同层、同一用途的双端点支撑走线之间调整顺序和方向，保留每段的线宽、挤出量，以及该组的出口位置。可以独立关闭此选项。悬臂样件的 981 段模型和支撑挤出经 G-code 重放逐段相符，空移从 2391.8 mm 降到 1630.9 mm。

可用 `GcodeOptions::minimum_layer_seconds_` 设置短层的冷却目标，默认零代表关闭。计算包含当前层的实际路径顺序、Z 移动、空移、回抽及流量限速。`cooling_speed_floor_ratio_` 默认 0.2，表示允许降至正常段速度的 20%。专用桥接和熨平速度保留。若降至下限仍达不到目标，导出以该下限继续运动。这个参数控制指令运动时间，零件实际温度取决于材料、风量和机型。

## 三维预览

`BuildPreviewMesh(layers)` 从已有切片生成可渲染的逐层实体。包含毫米坐标顶点、外法线、32 位三角索引和每层绘制范围。每个层片都有顶底和侧面，孔洞保留。沿用 `Layer::paths_` 可另外画出带线宽的模型及支撑走线。

```cpp
#include "components/printer-slicer/preview-mesh.h"

using namespace XOS::PrinterSlicer;

auto preview = BuildPreviewMesh(layers, {.first_layer_ = 10, .layer_count_ = 1});
```

## 导出可用性

`ValidateGcodePlan(layers, printer)` 可以在界面预览阶段检查这份走线能否通过导出预检，`WriteGcode` 在写入前执行同样的检查。模型层或单独的轮廓岛缺少本体挤出、墙线未解决、路径无实质挤出运动、托点下方缺少支撑走线或挤出超出机器范围都会返回错误。内部空白层只有在它对应已记录的支撑 Z 间隙、且恢复打印的每个模型岛都有承托时才能通过。边界检查包括挤出线宽，`SliceError::index_` 在有对应层时给出从零开始的层号。预检失败时输出流仍为空或保持调用前的内容。

发布文件时应在临时文件上完成写入，并在关闭成功后发布成品，避免把 I/O 中断留下的半个文件交给打印机。成品可在目标固件对应的预览器里重新打开，核对层数、薄壁、桥接和支撑。机型、喷嘴、材料及工艺组合的可打印性仍以同一配置下的实打结果验收。

## 验证与对标

```sh
python3 benchmark/run-clean.py --printer_slicer_only=y -m release
cmake -S components/printer-slicer -B /tmp/printer-slicer -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/printer-slicer --config Release
ctest --test-dir /tmp/printer-slicer -C Release --output-on-failure
/tmp/printer-slicer/printer-slicer-benchmark/printer_slicer_benchmark --million
/tmp/printer-slicer/printer-slicer-benchmark/printer_slicer_auto_support /tmp/printer-slicer
/tmp/printer-slicer/printer-slicer-benchmark/printer_slicer_auto_support --million
```

xmake 可以用 `--printer_slicer_glm_include=/path/to/include` 指向已安装的 GLM。CMake 可通过 `CMAKE_PREFIX_PATH` 指定 GLM 安装前缀。项目提供 macOS、Windows 和 Linux 的跨平台测试矩阵。

性能基准分别测量轮廓和完整走线，包含网格焊接和拓扑索引。百万面模型由 1,056,768 个三角形构成。macOS arm64 的 Release 构建连续运行五次，中位耗时为 204 ms（轮廓）和 249 ms（默认完整走线），生成 150 层和 3,264 条走线。基准进程峰值驻留内存约 353 MiB。48 个解析模型检查剖面面积、累积体积、挤出包络和预览面积。检测到 Python 3.10 或更高版本时，CTest 还会独立重放七个基准样件和一件短层冷却方块导出的 G-code，核对运动估时和挤出量。用独立 OrcaSlicer CLI 对照七个同网格样件。

```sh
python3 benchmark/printer-slicer/compare-orca.py \
  --orca /path/to/OrcaSlicer \
  --candidate /tmp/printer-slicer/printer-slicer-benchmark/printer_slicer_comparison \
  --output /tmp/printer-slicer-comparison
```

该脚本保留 G-code、有效参考工艺、统计和日志，各算例检查模型层覆盖、必要支撑或桥接、耗材体积和按指令速度积分的运动时间。混合薄壁样件还从双方 G-code 验证各层均有两个岛。对照 OrcaSlicer 2.5.3 的七个样件均通过，耗材体积少约 10.5%–23.9%，指令运动时间少约 3.2%–77.6%。运动时间估算包含线性挤出、空移和回抽，实际打印时间还受加速度、等待、冷却和固件限制影响。

独立的树支撑回归用两个悬臂验证截面优化、整枝屈曲、接触覆盖和过载拒绝。短悬臂以合成载荷对照库原有树支撑，保留同样的 9 个托点和 171 道支撑壁。支撑体积从 55.67 mm³ 降至 27.24 mm³，整件 G-code 指令运动时间从 126.09 s 降至 119.31 s。

自动支撑回归使用一件同时含宽悬挑和细悬边的连体支架。相同参数下，自动模式和本库直线模式都覆盖了指定的 42 个托点，支撑用料分别为 69.75 mm³ 和 172.17 mm³，旧版导出记录的整件指令运动时间分别约为 204 s 和 215 s。带下部台阶的另一变体有 14 层同时包含树形、扇形和斜撑。回归还覆盖五种旋转角度、四种连续斜面、逐点编辑、底脚下方走线中断、临界屈曲载荷和搜索预算。

给 `printer_slicer_auto_support` 传入现有目录，可导出两个支架的 STL、G-code 和台阶样件的 `shelved-supports.ndjson`。预览数据按行记录每道支撑的类型、两端坐标、线宽、层高范围，以及各托点对应的支撑层。传入 `--million` 会把台阶样件细分到 1,016,400 个三角面，从无索引三角形数组重新切片，并与粗网格核对支撑体积、42 个托点和导出预检。在 macOS arm64 的 Release 构建上，本轮五次完整切片的中位耗时为 219 ms，包含网格焊接、40 层模型及自动支撑走线。计时从调用 `Slice` 开始，到收到各层走线结束。

给上述 Orca 对照命令追加 `--automatic-supports` 可在悬臂样件启用本库自动模式。对同一个 14 × 10 × 6 mm 悬臂件，本库自动模式的支撑为 24.27 mm³，已存档的 OrcaSlicer 2.5.3 常规自动支撑为 184.83 mm³。两份 G-code 对应 30 个模型层，整件指令运动时间分别约为 112 s 和 200 s。支撑接触图样不同，表面质量与拆除效果需要同机同料实打比较。

商业质量验收仍需和 Simplify3D 做同机实打，检查成功率、尺寸偏差、表面质量、窄壁完整性、桥下垂和支撑拆除效果。原计划的十倍计算性能目标也需要同阶段计时。通用模型修复、多材料、机器专用配置、完整 Arachne 珠宽分配和实机效果仍待覆盖。参考 [Simplify3D 功能说明](https://www.simplify3d.com/products/simplify3d-software/features/)。

### 导入商业软件的基准结果

先生成同网格的候选 STL、G-code 和统计。将生成的 `cantilever.stl` 导入 Simplify3D，保持原比例和摆放朝向，设置 0.2 mm 层高、0.45 mm 线宽、1.75 mm 耗材、两道壁、18% 填充，使用同一机型及支撑策略记录工艺。导出单喷头线性 G-code，并从预览统计记录普通支撑和致密支撑的耗材长度之和。

```sh
mkdir -p /tmp/slicer-pair
/tmp/printer-slicer/printer-slicer-benchmark/printer_slicer_comparison \
  /tmp/slicer-pair --automatic-supports > /tmp/slicer-pair/candidate.jsonl

python3 benchmark/printer-slicer/compare-reference.py \
  --candidate-dir /tmp/slicer-pair --candidate-metrics /tmp/slicer-pair/candidate.jsonl \
  --reference-stl /tmp/slicer-pair/cantilever.stl --reference-gcode /path/to/reference.gcode \
  --reference-name "Simplify3D V6" --reference-support-filament-mm "$SUPPORT_FILAMENT_MM"
```

可追加 `--motion-profile 1000 2000 1000 0.02` 让两边按同一组运动约束重放。参数依次为打印、空移、回抽加速度及拐角偏差。以存档 OrcaSlicer 2.5.3 悬臂件为例，本库自动支撑为 24.27 mm³，对方常规自动支撑为 184.83 mm³。该参数组下的整件运动估时分别为 172.06 s 和 235.16 s，空移分别为 1631 mm 和 685 mm。两种支撑的接触布局不同。

该命令确认两边的 STL 字节一致，报告支撑体积、挤出量和指令运动时间的差值。参考侧类型用量取自参考软件统计。两边应采用相同的送料直径和设备工艺，支撑稳固性和表面质量由同机同料打印验证。[Simplify3D 文件与配置说明](https://www.simplify3d.com/resources/articles/working-with-file-types/)


### Simplify3D 实际输出对照

公开的 Simplify3D 4.0.0 样本给出了打印工艺和完整 G-code。原始 STL 未随文件提供。本库使用内存中的 20 mm 立方体，匹配 0.5 mm 外墙线宽、0.225 mm 首层、0.25 mm 常规层高、两道壁、三层顶底壳、20% 填充和 15 秒短层冷却目标。样本启用了裙边、回抽抬 Z 和 150% 稀疏填充线宽。两种输出的回抽策略、机床原点和固件行为也有差异。[参考工艺及原始文件](https://gist.github.com/shohei/44251bb84d1cea527c6d0b6e40974d23)

```sh
mkdir -p /tmp/commercial-cube
/tmp/printer-slicer/printer-slicer-benchmark/printer_slicer_comparison /tmp/commercial-cube --calibration-cube
python3 benchmark/printer-slicer/compare-calibration-cube.py \
  --candidate /tmp/commercial-cube/calibration-cube.gcode --reference /path/to/20mm_cube.gcode
```

脚本验证参考文件的 SHA-256，按实际挤出分层，以外墙中心线和标称线宽计算 XY 包络。双方各层包络均为 20 × 20 mm。本库输出 81 层至 Z 20.000 mm，参考为 80 层至 Z 19.975 mm。本体进丝量分别为 1219.1 mm 和 1494.8 mm，参考的裙边另用 11.4 mm。整件空移分别为 5161.8 mm 和 1609.6 mm，按相同加速度模型重放分别为 1360.9 s 和 1352.7 s。较宽的连续填充和层间行程策略是可见的输出差异。此样件支持对外轮廓和运动做数值验收。强度、表面质量、支撑拆除和 V6 同工艺对比仍需独立验证。
