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
    pipeline.options_.generate_supports_ = true;
    pipeline.options_.support_pattern_ = SupportPattern::TREE;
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
- 轮廓使用分离凸环偏移或通用胶囊裁剪处理凸角、凹角、孔及偏移分裂。符合间隙条件的平行窄壁可生成单道路径。每个由两个凸环围成且常规墙线完全消失的薄壳岛可独立生成一条闭合走线，并逐段验证挤出线宽。同层厚壁岛仍按正常工艺处理。未闭合的偏移或过小的截面可通过 `Layer::has_unresolved_walls_` 检查。
- 平行扫描线生成交替方向的直线填充。邻层覆盖检测产生局部顶底壳，双端有锚点的底部线可使用桥接速度和流量。发现邻层几何变化时，默认尝试多个整层填充方向，优先选择有锚点、跨度较短的桥。
- 支持平行直线、逐层正交网格和带锥度的树形支撑。直线与网格支持致密接触层，以及仅从热床生长或允许落在模型上的投影。树形支撑检查模型间距并保留连接热床的枝条。
- G-code 输出对整件模型做热床空间和走线校验，同时应用挤出截面、耗材直径、体积流量上限和长距离空移回抽。默认配置使用 220 × 220 × 250 mm 的笛卡尔热床，启用自动居中，热端 200°C，热床 60°C。G-code 默认优化同用途开口填充的空移顺序。最多八条的批次在固定出口的约束下精确求解，较大批次仅采纳按实际回抽规则计时有收益的候选。与外壁和孔洞保持间隙的短距离稀疏填充空移可省去回抽。这两项均可关闭。使用真实机器时应传入对应的配置并验证固件指令。输出流由调用方管理。

对照 OrcaSlicer 源码时，重点研究了按 Z 限定面求交范围、沿共享拓扑闭合曲线、偏移后的墙线路径、填充前的表皮分类、Arachne 可变珠宽，以及有避让空间和枝条合并的树支撑。本库的几何及走线代码独立实现。参考 [TriangleMeshSlicer](https://github.com/OrcaSlicer/OrcaSlicer/blob/main/src/libslic3r/TriangleMeshSlicer.cpp)、[PerimeterGenerator](https://github.com/OrcaSlicer/OrcaSlicer/blob/main/src/libslic3r/PerimeterGenerator.cpp)、[PrintObject](https://github.com/OrcaSlicer/OrcaSlicer/blob/main/src/libslic3r/PrintObject.cpp)、[Arachne](https://github.com/OrcaSlicer/OrcaSlicer/blob/main/src/libslic3r/Arachne/WallToolPaths.cpp) 和 [TreeSupport3D](https://github.com/OrcaSlicer/OrcaSlicer/blob/main/src/libslic3r/Support/TreeSupport3D.cpp)。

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

## 三维预览

`BuildPreviewMesh(layers)` 从已有切片生成可渲染的逐层实体。包含毫米坐标顶点、外法线、32 位三角索引和每层绘制范围。每个层片都有顶底和侧面，孔洞保留。沿用 `Layer::paths_` 可另外画出带线宽的模型及支撑走线。

```cpp
#include "components/printer-slicer/preview-mesh.h"

using namespace XOS::PrinterSlicer;

auto preview = BuildPreviewMesh(layers, {.first_layer_ = 10, .layer_count_ = 1});
```

## 导出可用性

`ValidateGcodePlan(layers, printer)` 可以在界面预览阶段检查这份走线能否通过导出预检，`WriteGcode` 在写入前执行同样的检查。模型层或单独的轮廓岛缺少本体挤出、墙线未解决、路径无实质挤出运动、连续打印层之间出现完全空白层、或者挤出超出配置的机器范围都会返回错误。边界检查包括挤出线宽，错误有对应层时，`SliceError::index_` 是从零开始的层号。失败的预检不接触输出流。

发布文件时应在临时文件上完成写入，并在关闭成功后发布成品，避免把 I/O 中断留下的半个文件交给打印机。成品可在目标固件对应的预览器里重新打开，核对层数、薄壁、桥接和支撑。机型、喷嘴、材料及工艺组合的可打印性仍以同一配置下的实打结果验收。

## 验证与对标

```sh
python3 benchmark/run-clean.py --printer_slicer_only=y -m release
cmake -S components/printer-slicer -B /tmp/printer-slicer -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/printer-slicer --config Release
ctest --test-dir /tmp/printer-slicer -C Release --output-on-failure
/tmp/printer-slicer/printer-slicer-benchmark/printer_slicer_benchmark --million
```

xmake 可以用 `--printer_slicer_glm_include=/path/to/include` 指向已安装的 GLM。CMake 可通过 `CMAKE_PREFIX_PATH` 指定 GLM 安装前缀。项目提供 macOS、Windows 和 Linux 的跨平台测试矩阵。

性能基准分别测量轮廓和完整走线，包含网格焊接和拓扑索引。百万面模型由 1,056,768 个三角形构成。macOS arm64 的 Release 构建连续运行五次，中位耗时为 204 ms（轮廓）和 249 ms（默认完整走线），生成 150 层和 3,264 条走线。基准进程峰值驻留内存约 353 MiB。48 个解析模型检查剖面面积、累积体积、挤出包络和预览面积。用独立 OrcaSlicer CLI 对照七个同网格样件。

```sh
python3 benchmark/printer-slicer/compare-orca.py \
  --orca /path/to/OrcaSlicer \
  --candidate /tmp/printer-slicer/printer-slicer-benchmark/printer_slicer_comparison \
  --output /tmp/printer-slicer-comparison
```

该脚本保留 G-code、有效参考工艺、统计和日志，各算例检查模型层覆盖、必要支撑或桥接、耗材体积和按指令速度积分的运动时间。混合薄壁样件还从双方 G-code 验证各层均有两个岛。对照 OrcaSlicer 2.5.3 的七个样件均通过，耗材体积少约 10.5%–23.9%，指令运动时间少约 3.2%–77.6%。运动时间估算包含线性挤出、空移和回抽，实际打印时间还受加速度、等待、冷却和固件限制影响。

独立的树支撑回归用两个悬臂验证截面优化、整枝屈曲、接触覆盖和过载拒绝。短悬臂以合成载荷对照库原有树支撑，保留同样的 9 个托点和 171 道支撑壁。支撑体积从 55.67 mm³ 降至 27.24 mm³，整件 G-code 指令运动时间从 126.09 s 降至 119.31 s。

商业质量验收仍需和 Simplify3D 做同机实打，检查成功率、尺寸偏差、表面质量、窄壁完整性、桥下垂和支撑拆除效果。原计划的十倍计算性能目标也需要同阶段计时。通用模型修复、多材料、机器专用配置、完整 Arachne 珠宽分配和实机效果仍待覆盖。参考 [Simplify3D 功能说明](https://www.simplify3d.com/products/simplify3d-software/features/)。
