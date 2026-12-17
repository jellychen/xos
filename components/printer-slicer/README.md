# Printer Slicer

独立的单材料 FFF 切片库。输入为已经加载到内存的三维三角形，输出为切层轮廓、带线宽和用途的挤出路径，或单喷头笛卡尔 G-code。几何类型使用 GLM 双精度向量，构建只需要兼容 C++20 的工具链和 GLM。

## 调用

包含 [slicer.h](slicer.h) 后，用 `Slicer{}.Gcode(triangles)` 获取完整的 G-code 字符串或 `SliceError`。大模型可以直接写入输出流，避免额外保存完整字符串。默认关闭支撑，设置 `supports_ = true` 即启用分区自动支撑。

```cpp
#include "components/printer-slicer/slicer.h"

using namespace XOS::PrinterSlicer;

SliceError ExportModel(std::span<const Triangle> triangles, std::ostream& output) {
    return Slicer{.supports_ = true}.Gcode(triangles, output);
}

SliceError ExportWithGeometry(const Slicer& slicer, std::span<const Triangle> triangles,
                              std::ostream& output) {
    auto result = slicer.Slice(triangles);
    if (auto* error = std::get_if<SliceError>(&result)) {
        return *error;
    }
    const auto& model = std::get<SlicedModel>(result);
    return model.WriteGcode(output);
}
```

需要几何和指令时调用一次 `slicer.Slice(triangles)`。结果保留本次机型和耗材的数值设置。可直接读取 `model.original_`、`model.layers_[i]`，调用 `model.MeasureSupportMaterial()`、`model.EstimatePrintTime()` 或 `model.WriteGcode(output)`，均不重复切片。之后修改 `slicer.printer_` 不会改变已有结果。默认参数仅供离线试算，真实设备需配置匹配的工艺。只需要逐层走线时可用原有的 `Slice(triangles)`，替换 Pass 时使用 `Pipeline`。

每个 `Triangle` 有三个 `glm::dvec3` 顶点。已有索引网格可传 `MeshView{vertices, indices}`，其中 `indices` 为三元 `uint32_t` 索引。调用期间保持数组有效。坐标单位为毫米，XY 延续输入坐标，最低的有效 Z 放在热床零平面。网格应封闭，坐标完全相同的顶点会自动焊接。相交轮廓、开口网格、非流形边、非法索引和资源用尽会返回带位置的结构化错误。轮廓按奇偶规则解释嵌套，外环逆时针，孔顺时针。仅需几何截面时，把 `generate_toolpaths_` 设为 `false`。

## 换打印机、耗材和工艺

可以把 [PrinterProfile](printer-profile.h) 按值保存在应用配置中。一个机型可对应多台设备，一种材料可对应多卷耗材。更换设备时替换机型预设并填写实际设备 ID，更换料卷时只更新材料和卷号。离线切片允许省略设备 ID 和卷号。

| 配置 | 职责 |
| --- | --- |
| [MachineProfile](machine-profile.h) | 机型、已装喷嘴、支持的进丝直径、热床、温度上限、回抽、运动及流量上限 |
| [FilamentProfile](filament-profile.h) | 材料、标称直径、喷嘴及热床目标温度、材料流量上限、适用机型和最小喷嘴 |
| [ProcessProfile](process-profile.h) | 线宽、层高、首层高度、适用机型和喷嘴规格 |
| `device_id_`、`spool_id_` | 一台实体机器和一卷耗材的标识。由应用保存，不嵌入 G-code |
| [PrintHost](print-host.h) | 由应用绑定的目标服务，核验设备并暂存文件。离线切片不会触发连接 |

在简单入口中将 `slicer.printer_` 替换成选中的配置即可。每次调用都会检查配置。以下示例展示高级管线中的等效用法，数值仅用于演示接口。

```cpp
#include "components/printer-slicer/gcode.h"

using namespace XOS::PrinterSlicer;

SliceError ExportWithProfile(std::span<const Triangle> triangles, std::ostream& output,
                             const MachineProfile& machine, const FilamentProfile& filament) {
    PrinterProfile profile;
    profile.machine_ = machine;
    profile.filament_ = filament;
    profile.process_.compatible_nozzles_mm_ = {0.4, 0.5, 0.6};

    Pipeline pipeline;
    auto status = pipeline.SetPrinterProfile(profile);
    if (status.code_ != ErrorCode::NONE) {
        return status;
    }
    pipeline.UseAutomaticSupports();
    return SliceToGcode(triangles, output, pipeline);
}
```

`SetPrinterProfile` 先检查适用机型、喷嘴、耗材直径、温度、层高和运动参数。校验失败时保留管线原设置。流量取机型上限与材料上限中的较低值。线宽或层高设为零时，初值分别取喷嘴直径的 1.125 倍和 0.5 倍，首层高度为零时跟随常规层高。支撑开关、手工托点和自定义处理器随任务保留。更换机型或材料后需同步选择对应的支撑力学标定。

`SliceToGcode(triangles, output, pipeline)` 使用已应用的设备。显式传入第四个参数会覆盖本次导出的设备设置。对已经切好的层，使用 `WriteGcode(output, layers, profile.Gcode())` 和 `EstimatePrintTime(layers, profile.Gcode(), profile.machine_.motion_)`。热床为圆形时设置 `bed_shape_ = BedShape::CIRCULAR` 并把 X、Y 尺寸均设为直径。固件以中心为原点时启用 `center_origin_`，它与是否将模型居中的 `center_on_bed_` 相互独立。

无热床的机型将 `machine_.max_bed_c_` 和 `filament_.bed_c_` 均设为零，导出时省略所有热床指令。若耗材要求加热平台，管线会拒绝这组配置。有热床的机型仅将 `filament_.bed_c_` 设为零时仍会发送关闭加热的指令。

### 接入打印服务

OrcaSlicer 的 [PresetBundle](https://github.com/OrcaSlicer/OrcaSlicer/blob/main/src/libslic3r/PresetBundle.hpp#L466-L473) 分别管理机型、耗材、工艺和实体打印机。[PhysicalPrinter](https://github.com/OrcaSlicer/OrcaSlicer/blob/main/src/libslic3r/Preset.hpp#L1054-L1075) 可以关联多个预设，[PrintHost](https://github.com/OrcaSlicer/OrcaSlicer/blob/main/src/slic3r/Utils/PrintHost.cpp#L59-L95) 根据打印技术和服务类型选择对应的连接实现。本库参考这一分工，独立实现配置组合和上传接口，无 OrcaSlicer 运行时依赖。预设通过 C++ 值类型提供，当前没有导入 OrcaSlicer JSON 预设或自动发现局域网设备的功能。

例如，两台同型号机器可共用机型预设，各自保存 `device_id_` 和主机连接。更换喷嘴时，保留设备 ID，切换喷嘴规格和匹配的工艺后重新切片。若只把同一台机器的服务从 OctoPrint 换为 Moonraker，更新主机连接及协议即可。新品牌的设备只要能执行这里的单喷头指令并支持已有协议，就可以通过新增机型预设接入。

[HttpPrintHost](hosts/http-print-host.h) 负责生成两种协议的请求参数。应用提供已绑定到指定设备的 HTTP 客户端，负责服务地址、认证、超时和响应解析。识别回调要根据服务响应及设备绑定返回 `PhysicalPrinter`，单凭服务器版本无法确认设备 ID 和喷嘴。上传回调再次核对目标，将 `PrintUpload` 中的文件和两个字段作为 multipart/form-data 提交，校验响应后返回 HTTP 状态码，失败返回 `SliceError`。

| 协议 | 识别请求 | 文件暂存请求 | 附加字段 |
| --- | --- | --- | --- |
| [OctoPrint](https://docs.octoprint.org/en/main/api/files.html) | `GET /api/version` | `POST /api/files/local` | `print=false`、`select=false` |
| [Moonraker](https://moonraker.readthedocs.io/en/latest/external_api/file_manager/) | `GET /server/info` | `POST /server/files/upload` | `print=false`、`root=gcodes` |

```cpp
#include "components/printer-slicer/hosts/http-print-host.h"

using namespace XOS::PrinterSlicer;

SliceError StageJob(std::span<const Triangle> triangles, const PrinterProfile& profile,
                    PrintProtocol protocol, std::string filename,
                    HttpPrintHost::Identify identify, HttpPrintHost::Post post) {
    HttpPrintHost host(protocol, std::move(filename), std::move(identify), std::move(post));
    return host.UploadGcode(triangles, profile);
}
```

该入口只暂存完整文件，不启动打印。应用应为每个任务指定新文件名，避免覆盖远端同名文件。目标机型、设备 ID、喷嘴直径或相对 E 指令能力不匹配时不会上传。两种协议均要求上传回调确认文件已创建并返回 HTTP 201，普通的 HTTP 200 会被判为未确认。上传失败不自动重试。其他协议可实现 `PrintHost::Probe` 和 `PrintHost::Upload`。当前仅支持单喷头 XYZ 路径及相对 E 的通用 G-code。可参考[离线设备测试](../../benchmark/printer-slicer/printer-profile-tests.cc)。

## 原模型、逐层切片与支撑数据

`SliceModel(triangles, pipeline)` 一次切片返回拥有独立内存的 `SlicedModel` 或 `SliceError`。返回后可以释放输入。只需要走线时可继续用 `Slice`，这一入口只保留层数据。

| 所需数据 | 读取入口 | 内容 |
| --- | --- | --- |
| 原模型 | `job.original_.View()` | 原坐标系的顶点和三角索引，保留每个输入面的顺序、绕向和角点位置。完全重合的顶点共用索引，未引用顶点省略。 |
| 第 i 层模型 | `job.layers_[i].contours_`、`job.layers_[i].ModelPaths()` | 外环、孔洞和零拷贝的模型挤出路径，含用途、逐段线宽和闭合标记。 |
| 第 i 层支撑 | `job.layers_[i].SupportPaths()`、`job.layers_[i].support_contacts_` | 本层实际沉积的结构与接触面走线，以及本层模型下表面对应的托点和承托层号。 |
| 三角几何 | `job.ModelMesh(window)`、`job.SupportMesh(window)` | 由层数据按需提取的模型截面实体或支撑走线实体，返回独立顶点和三角索引。 |

设置 `PreviewOptions::first_layer_` 和 `layer_count_ = 1` 即可单独提取一层。切片坐标加上 `original_.bed_z_` 即可把 Z 放回原坐标系。支撑三角几何用多边形逼近每段挤出走线的圆头，接头处的实体可以相交。计算支撑用量用 `MeasureSupportMaterial(job.layers_)`，它沿实际挤出段积分。

每层可保存成一个独立二进制文件，或把模型与支撑写入不同文件。以下函数接收两个已按二进制模式打开的输出流。

```cpp
SliceError SaveLayerParts(const SlicedModel& job, std::size_t i,
                          std::ostream& model, std::ostream& support) {
    auto error = job.WriteLayer(model, i, LayerPart::MODEL);
    if (error.code_ != ErrorCode::NONE) {
        return error;
    }
    return job.WriteLayer(support, i, LayerPart::SUPPORT);
}
```

`job.WriteLayer(stream, i)` 保存完整层和原始走线顺序。`ReadLayer(stream)` 从当前记录起点读出 `LayerRecord` 或 `SliceError`，其中含原层号、类型、三个 Z 高度和所选数据。完整层按层号恢复后可直接导出相同的 G-code。格式使用小端、版本号、长度和 CRC-32，每条记录上限 256 MiB。截断或校验失败返回 `INVALID_LAYER_DATA`，超限返回 `RESOURCE_LIMIT`。二进制流由调用方管理。

## 支撑控制参数

`pipeline.UseAutomaticSupports()` 开启自动混合支撑。需要在多个任务间复用工艺时，用 `SupportProfile::Automatic()` 创建预设，设置允许的落脚位置，再选择性地调整接触层、间距、密度或力学参数。`GetSupportProfile()` 返回当前生效的工艺。`SetSupportsEnabled(false)` 和 `SetSupportsEnabled(true)` 只切换开关。工艺与单个模型的托点编辑分别保存。参数按用途分组并明确长度、角度和载荷单位，参考了 [OrcaSlicer 参数定义](https://github.com/OrcaSlicer/OrcaSlicer/blob/main/src/libslic3r/PrintConfig.cpp) 和 [PrusaSlicer 支撑设置](https://help.prusa3d.com/article/support-material_1698)。

```cpp
auto support = SupportProfile::Automatic(SupportPlacement::EVERYWHERE);
support.mechanics_ = SupportMechanics{
    .modulus_mpa_ = printedModulus,
    .allowable_stress_mpa_ = allowableStress,
    .axial_load_per_tip_n_ = axialForce,
    .lateral_load_per_tip_n_ = lateralForce,
    .maximum_tip_deflection_mm_ = allowedTipMovement,
};
pipeline.SetSupportProfile(support);
pipeline.support_timing_.gcode_ = printer;
auto result = SliceModel(triangles, pipeline);
```

力学求解器位于独立的 [physics](physics) 目录。自动支撑和固定树形支撑共用同一个开关。启用支撑后，可以在同一份材料工艺上切换几何规划和力学规划。

```cpp
pipeline.SetSupportPhysicsEnabled(false);
auto geometric = SliceModel(triangles, pipeline);

pipeline.SetSupportPhysicsEnabled(true);
auto loadChecked = SliceModel(triangles, pipeline);
```

`SupportPhysicsEnabled()` 读取任务设置，`IsSupportPhysicsAvailable()` 查询当前库的构建能力。默认的 `WHEN_CALIBRATED` 在有材料与载荷工艺时启用求解。显式开启时缺少材料数据会返回 `INVALID_OPTIONS`。关闭后保留标定数据，继续执行托点覆盖、模型净空、落脚与层间搭接检查。构建时也可用 CMake 的 `-DPRINTER_SLICER_ENABLE_PHYSICS=OFF` 或 xmake 的 `--printer_slicer_physics=n` 排除力学求解器。此构建收到力学请求会返回 `PHYSICS_UNAVAILABLE`。

上例的材料属性、托点载荷和允许位移取自目标工艺。配置可通过 `support.Validate(lineWidth)` 预检，切片入口会执行相同校验。非法参数返回对应字段和单位。启用挠度上限后，自动支撑以最弱截面估计悬臂端部受力和偏心端矩的位移，树支撑沿实际枝段长度、分支载荷和管截面刚度限制根至托点的累计位移。应力、屈曲、承托覆盖和层间搭接同时生效。这里采用静态线弹性梁模型。[Purdue ME 323 梁挠度与虚功公式](https://www.purdue.edu/freeform/me323/wp-content/uploads/sites/2/2023/10/Exam2-Equations-_Superposition_Fall-2023_10_27_2023.pdf)

已标定的自动支撑默认使用 `SupportWebSizing::BALANCED`。它固定托点、接触头和已通过检查的路线，对选中构件求可打印的最小芯部截面。存在可收窄的走线时，才按同一设备比较原方案与收窄方案的整件运动时间，含空移、回抽、加速度和短层冷却降速。收窄并且估时持平或缩短时采用新走线。几何任务超出比较机型的打印范围时，两者均无法估时就保留原布局。`SliceToGcode` 使用该次导出传入的设备工艺。若确实要把用料优先于工时，将 `mechanics_->web_sizing_` 设为 `MINIMUM_MATERIAL`，可直接在区域搜索中比较收窄结构。`FULL` 保留全宽芯部，适合做同条件对照。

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
    .maximum_radius_mm_ = radiusLimit,
    .maximum_tip_deflection_mm_ = tipDeflectionLimit,
};
```

树支撑按热床上的独立根部求解。先沿枝条汇总载荷，按轴压、偏心弯曲和局部屈曲确定截面下限，再检查整棵树的保守屈曲界。设定 `maximum_tip_deflection_mm_` 后，求解器对每段空心管的弯矩积分，从根部向上累计转角和位移。分叉处的子枝继承主干的转角和位移，长短不同的分枝分别验算。可省略此字段，仅检查强度和屈曲。[梁弯曲的面积矩法](https://www.ce.utexas.edu/prof/williamson/ce329/_private/deflections_new.pdf)

模型净空、允许半径和相邻层壁的搭接要求共同决定每层可用半径。局部受限时，求解器可以在其他层补足刚度。若独立求解得到的相邻管壁重叠，按实际中心距分配可用空间并重新求解一次，再复核全部管壁。沿固定路线搜索可行的渐变截面，无法满足约束时返回 `SUPPORT_STABILITY_FAILED` 及层号。搜索结果不保证所有可能路由中的全局最小用量。

树支撑为 G-code 的五位小数 XY 坐标取整预留余量。导出器在每条连续走线内累计相对进丝量的取整余差，下一段补偿，换走线时清零。该补偿也适用于模型走线，不改变回抽或空移。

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

## 跨平台支持

可直接调用切片接口，并检查返回的 `SliceError::code_`。如果要提前决定是否显示切片功能，可调用 `IsCurrentSystemSupported()`。查询只读取当前库的构建能力，不访问设备。

| 目标能力 | 查询结果 | 调用行为 |
| --- | --- | --- |
| 核心及线程运行时可用 | `XOS::SystemSupport::SUPPORTED` | 默认并行处理独立切层 |
| 核心可用，线程不可用或已关闭 | `XOS::SystemSupport::SUPPORTED` | 当前线程顺序处理，保留取消和错误层号 |
| 核心运行时不满足要求或已关闭 | `XOS::SystemSupport::UNSUPPORTED` | 切片、导出、估时、支撑用量、几何和上传返回 `ErrorCode::UNSUPPORTED`，消息为 `unsupported`，不写流、不调用设备回调 |

CMake 与 xmake 使用同一份[核心检测](runtime-check.cc.in)和[线程检测](thread-check.cc.in)。构建时用目标工具链检查 C++ 异常、双精度表示、浮点十进制格式化和标准库算法。标准线程可用时即使缺少 `std::jthread` 也能并行。使用 `StopSource` 和 `StopToken` 可以跨平台取消，提供标准停止令牌的工具链会直接沿用标准类型。显式关闭可选的力学求解器仍允许普通切片，请求该求解器时保留 `PHYSICS_UNAVAILABLE`。

| 目标系统 | 已完成的本地验证 |
| --- | --- |
| macOS | arm64 运行 CMake 和 xmake 测试 |
| Windows、Linux | x86_64 交叉编译并链接简化接口测试，分别使用 LLVM-MinGW 和 musl |
| Android、Wear OS | Android NDK API 26 的 arm64-v8a 与 armeabi-v7a 编译和链接。未在手表上运行 |
| iOS、iPadOS、watchOS、tvOS、visionOS | iPhoneOS、watchOS、AppleTVOS、XROS SDK 静态库交叉编译。iPadOS 共用 iPhoneOS 目标 |
| FreeBSD、NetBSD、OpenBSD | aarch64 目标静态库编译，尚未在目标系统链接和运行 |
| Emscripten | 单线程 WebAssembly 在 Node 中运行切片、支撑、几何及导出测试 |
| WASI | 所测 wasm32-wasi 工具链缺失异常运行时，自动选择 `UNSUPPORTED` 并在 Node WASI 中验证 |
| Generic | 以 macOS 工具链运行 CMake Generic 的单线程测试，未覆盖裸机 |
| HarmonyOS/OpenHarmony、DragonFly BSD、其他 BSD、Solaris、AIX、Haiku、Cygwin | 使用相同能力检测，尚无对应 SDK 的本地构建结果 |

所有构建至少需要能编译公开头文件的 C++20 标准库和 GLM。交叉编译可传 `-DPRINTER_SLICER_GLM_INCLUDE=/path/to/include`，该目录应包含 `glm/vec3.hpp`。只支持静态库编译的工具链无法在配置时验证最终链接，需在目标应用中补做链接测试。可用 `-DPRINTER_SLICER_ENABLE_THREADS=OFF` 或 `--printer_slicer_threads=n` 固定串行执行。可用 `-DPRINTER_SLICER_ENABLE_CORE=OFF` 或 `--printer_slicer_core=n` 强制测试不可用分支。参见[简化入口测试](../../benchmark/printer-slicer/simple-api-tests.cc)和[不可用分支测试](../../benchmark/printer-slicer/unsupported-tests.cc)。

## 验证与对标

```sh
python3 benchmark/run-clean.py --printer_slicer_only=y -m release
cmake -S components/printer-slicer -B /tmp/printer-slicer -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/printer-slicer --config Release
ctest --test-dir /tmp/printer-slicer -C Release --output-on-failure
/tmp/printer-slicer/printer-slicer-benchmark/printer_slicer_benchmark --million
/tmp/printer-slicer/printer-slicer-benchmark/printer_slicer_auto_support /tmp/printer-slicer
/tmp/printer-slicer/printer-slicer-benchmark/printer_slicer_auto_support --million
/tmp/printer-slicer/printer-slicer-benchmark/printer_slicer_auto_support --million-model
/tmp/printer-slicer/printer-slicer-benchmark/printer_slicer_tree_physics /tmp/printer-slicer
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

已标定自动支撑的对照使用同一支架的两种高度，每件均保留 42 个托点。全宽与平衡模式使用相同的材料属性、载荷和打印机配置。高支架的支撑由 490.95 降至 459.18 mm³，独立重放 G-code 得到的整件运动时间由 1070.78 降至 1060.25 s。矮支架分别由 111.71 降至 111.41 mm³、311.57 降至 311.52 s。测试还覆盖慢回抽机型下拒绝更慢的收窄方案、挠度边界和超载拒绝。运动时间不含加热等待。

百万面支架含 1,016,400 个三角形、40 层。在 macOS arm64 上使用 Release 构建，三个配置交错执行，预热后各取五次中位数。同一几何支撑工艺的完整切片从改动前的 233 ms 降至 192 ms。用 `--million-model` 保留原网格、运行已标定自动支撑并将托点挠度上限设为 0.3 mm，中位数为 227 ms。计时包括拓扑索引和走线生成。

独立的树支撑回归用两个悬臂验证截面优化、整枝屈曲、接触覆盖和过载拒绝。短悬臂以合成载荷对照库原有树支撑，保留同样的 9 个托点和 171 道支撑壁。支撑体积从 55.67 mm³ 降至 27.24 mm³，整件 G-code 指令运动时间从 126.09 s 降至 119.31 s。

启用力学模块时，`printer_slicer_tree_physics` 还验证不等长分叉、偏心载荷、相邻支柱的不同净空及 6 种最大半径下的可行性边界。传入已有目录后导出三份 G-code。`printer-slicer.motion-replay` 由实际 XY 和 E 指令重建每件的 9 根支柱、149 个支撑层及 1,341 道闭合壁，核对间距、进丝量、估计挠度和整件加减速运动时间。

下表比较本库改动前后同一高悬臂的 G-code 重放。支柱高度为 29.8 mm，线宽 0.45 mm，最大外半径 1.4 mm，合成载荷为每托点轴向 0.1 N、横向 0.015 N，模量 800 MPa，安全系数 2。挠度由导出管径代入静力学模型求得。运动时间包含空移和回抽，不含加热及等待。

| 方案 | 配置挠度上限 | 重算挠度 | 支撑用料 | 整件运动估时 |
| --- | ---: | ---: | ---: | ---: |
| 本库原方案 | 0.5000 mm | 0.43852 mm | 458.13 mm³ | 905.54 s |
| 新版，限制在原方案计算挠度内 | 0.4385 mm | 0.43847 mm | 454.38 mm³ | 903.98 s |
| 新版，沿用原上限 | 0.5000 mm | 0.49997 mm | 434.29 mm³ | 899.82 s |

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


### 10 万件参数模型对照

[测试报告](../../benchmark/printer-slicer/reports/corpus-100k/README.md)记录了同一批 10 万件输入的修复前后结果、自动支撑与关闭支撑的结果，以及剩余失败样件。该批次尚无 Simplify3D 导出。生成器将同一份量化坐标交给内存切片接口和 STL 写出器，按类别保存压缩包和逐件 CSV。以下命令使用前面生成的 Release 构建，目标目录需为新路径。

```sh
tools=/tmp/printer-slicer/printer-slicer-benchmark
python3 -B benchmark/printer-slicer/build-corpus.py "$tools/printer_slicer_corpus" /tmp/corpus-auto
python3 -B benchmark/printer-slicer/build-corpus.py "$tools/printer_slicer_corpus" /tmp/corpus-off --no-supports
python3 -B benchmark/printer-slicer/summarize-corpus.py /tmp/corpus-auto /tmp/corpus-off
"$tools/printer_slicer_auto_support" --bridge-sweep > /tmp/bridge-sweep.csv
```

快速验证可在生成命令后加 `--per-family 3`。全量汇总要求每类 10,000 件。取得同名参考 STL 和 G-code 后，运行 `python3 -B benchmark/printer-slicer/compare-corpus.py /tmp/corpus-auto /path/to/reference /tmp/pairs.jsonl`。脚本核对输入哈希、导出来源、模型名和关键工艺，再重放双方输出。没有参考文件的模型不进入差值统计。

### Simplify3D 4.0.0 的 G-code 对照

[公开样本](https://gist.github.com/shohei/44251bb84d1cea527c6d0b6e40974d23) 包含打印工艺和 G-code，未提供原始 STL。本库从内存中的 20 mm 立方体生成切片。双方采用 0.5 mm 喷嘴、1.75 mm ABS、0.5 mm 外墙、0.75 mm 稀疏填充、0.225 mm 首层、0.25 mm 常规层高、两道壁、三层顶底壳、20% 填充和 15 秒短层冷却目标。对照工艺使用中心原点和直径 108 mm 的圆形打印范围。参考输出还有裙边和回抽抬 Z，首层与回抽策略也存在差异。

| 重放指标 | Simplify3D 4.0.0 | 本库此前的对照配置 | 本库当前对照配置 |
| --- | ---: | ---: | ---: |
| 各层 XY 外包络 | 20 × 20 mm | 20 × 20 mm | 20 × 20 mm |
| 层数及最终 Z | 80 层，19.975 mm | 81 层，20 mm | 81 层，20 mm |
| 本体进丝量 | 1494.84 mm | 1219.12 mm | 1374.09 mm |
| 整件空移 | 1609.56 mm | 5161.82 mm | 1942.01 mm |
| 整件运动估时 | 1352.65 s | 1360.92 s | 1321.27 s |

当前对照启用 `continuous_infill_`、`sparse_line_width_ = 0.75` 和 `nearest_wall_start_`。仅在壳层范围内轮廓一致的单个岛上连接稀疏填充线，连接前检查孔洞与外壁净空。顶底皮、桥接区及变化截面保留原有局部分类。连续填充会增加连接段耗材，默认关闭。旧配置使用分离的 0.5 mm 填充线和不同的设备原点。表中的前后差值包含多项参数变化。

[本次重放报告](../../benchmark/printer-slicer/reports/simplify3d-4.0/cube.json) 单列参考裙边的 11.40 mm 进丝量。整件估时按同一组加速度和拐角参数计算，包含空移、回抽及参考裙边，不含加热等待、归零耗时或固件差异。外包络由外墙中心线和标称线宽计算。没有实体打印记录，无法由此判定尺寸精度、表面质量、强度或对其他模型的适用性。该方块也没有支撑。

```sh
mkdir -p /tmp/commercial-cube
/tmp/printer-slicer/printer-slicer-benchmark/printer_slicer_comparison /tmp/commercial-cube --calibration-cube
python3 benchmark/printer-slicer/compare-calibration-cube.py \
  --candidate /tmp/commercial-cube/calibration-cube.gcode --reference /path/to/20mm_cube.gcode \
  --write-template /tmp/commercial-cube/measurements.json
```

`--write-template` 创建绑定两份 G-code 的 SHA-256 的[空白记录](../../benchmark/printer-slicer/reports/simplify3d-4.0/measurements.template.json)，不会覆盖已有文件。实打后填入机型、实体设备 ID、材料、卷号、喷嘴直径、耗材直径、完成情况、实耗时间、用料质量、XYZ 尺寸和表面观察。再将参数换成 `--measurements /tmp/commercial-cube/measurements.json`。程序拒绝文件、设备或料卷不匹配的记录。打印失败保留原记录并标记为未完成。无实测时报告始终为 `not_measured`，导入的结果标记为操作者填报。历史 G-code 仅用于离线对照，实际设备要使用匹配的机型、固件和材料工艺。
