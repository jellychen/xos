# 材质编译与执行

应用通过 `ShaderGraph` 建图。这里负责从图到渲染数据的转换，外部无需创建虚拟机。

| 阶段 | 实现 | 输出 |
| --- | --- | --- |
| 图验证与冻结 | [shader-graph.cc](shader-graph.cc) | 只含可达依赖的不可变快照 |
| 节点组 | [shader-group.cc](shader-group.cc)、[group-builder.cc](group-builder.cc) | 解析当前组接口和有效输出，展开至普通节点序列 |
| 节点求值与烘焙 | [nodes](nodes) | 常量、程序纹理和可复用贴图 |
| 材质、世界 | [material.cc](material.cc)、[world-nodes.cc](world-nodes.cc) | 表面参数、世界光照与背景 |
| 对象属性 | [object-binding.cc](object-binding.cc) | 按对象和实例绑定图中实际读取的分量，复用指令布局 |
| 光程和视角 | [view-compiler.cc](view-compiler.cc)、[compiler.cc](compiler.cc) | 通道绑定、按最后一次读取回收寄存器的指令流 |
| 表面组合 | [surface-program.cc](surface-program.cc)、[closure-set.cc](closure-set.cc) | 合并兼容响应，保留独立散射分支并汇总共享路径的权重 |
| 入射光路 | [light-path-state.h](light-path-state.h) | 命中事件、反射与透射深度、透明穿越次数 |
| 算子翻译 | [numeric.cc](numeric.cc)、[vector-math.cc](vector-math.cc)、[scalar-math.cc](scalar-math.cc) | 标量、向量、独立 RGB 和色带透明度 |
| 光追执行 | [program.cc](program.cc) 与各光追内核 | 命中点求值，共用指令编码 |
| 材质共享计算 | [共享程序](shared-signals.cc)、[输出寄存器](signal-outputs.h) | 一次执行分支权重、底色和其他材质通道的共同依赖 |
| 实时翻译 | [Metal](../adapter/backend/metal/shader/program-emitter.cc) | 按操作和寄存器依赖生成 MSL，数值由绘制时上传 |
| 实时数据 | [分支表](forward/closure-table.cc)、[纹理图集](forward/texture-atlas.cc) | WebGPU 存储缓冲区与 DX12、Vulkan、GLES 指令纹理 |

### 运行时发布

渲染器的构造参数不含节点布局。每次调用 `Compile` 时，[编辑器](shader-graph.cc)在已有的依赖遍历中给可达节点标记本次发布编号。更新节点无需反向查找全部消费者。修改未接入的子图或当前模式禁用的插口时，可直接返回上次发布的程序。生产者同时连接到多个输入时，只要还有一条有效路径，修改就会使当前程序失效。切换操作或重新连线时再按当前输入冻结新快照。世界图和单节点预览分别执行，不会覆盖材质的可达标记。

[回归测试](../../../benchmark/nerion-render/render-tests.cc)从已经读回的像素决定下一张图的表达式深度。编辑期间交替发布 F82 和复折射率，验证禁用插口的编辑复用同一程序，并检查恢复旧快照后的像素和 PSO 构建次数。粗糙度或金属度直接使用棋盘因子时，以最近邻采样两格重复纹理，继承原 UV 变换。若两个通道来自不同表达式，仍由通用烘焙器打包。

### 节点组的运行时展开

参照 Blender 5.1.2 [组输入、输出与接口声明](https://github.com/blender/blender/blob/v5.1.2/source/blender/nodes/intern/node_common.cc)，每个定义在自己的图里声明输入和输出。实例只保存对定义的引用、本地覆盖值和连线。图的形状在调用 `Compile`、`CompileEnvironment`、`Bake` 或编译调色图时确定。

1. 从当前请求的结果出发，对同一层的多个输出做一次依赖排序。反向收集每个实例被使用的输出，递归确定实际需要的输入，剪掉其余参数及上游分支。发布前再次检查定义变更后的连线和覆盖值。
2. 正向解析接口。相同类型的连线直接指向上游槽位，需要转换时保留声明的中间类型。不同实例按调用路径区分烘焙缓存。编辑定义后，只给依赖变更的顶层实例分配新版本，沿直接转发的输入继续传播。独立实例和世界背景不会因此重烘焙。展开后走已有的常量折叠、纹理烘焙、指令生成和管线查找，后端无需识别组名、图地址或者实例编号。
3. 编辑器为材质与世界分别检查嵌套定义的变化。未改动的定义只比较版本，有改动时检查已使用的生产者和输出目标。冻结的程序保留用于对照的只读层级，不持有可变编辑器。没有使用组的图沿用普通冻结路径。
4. [对照导出器](../../../benchmark/nerion-render/reference/packet.cc)保存展开前的接口、参数和局部连线。[Blender 脚本](../../../benchmark/nerion-render/reference/render.py)据此创建 `ShaderNodeGroup`、`NodeGroupInput` 和 `NodeGroupOutput`，可单独检查本库展开时是否丢失参数、接错输出或漏掉隐式转换。

### 交点与几何输入

`ShaderGraph::Geometry()` 从当前节点池申请一个节点，返回九个具名链接。[视角表达式编译](view-compiler.cc)将位置、平滑法线、几何法线、入射方向依次映射到 `GEOMETRY` 的选择值 0 至 11，12 表示背面。13 至 15 表示三角形重心坐标，16 至 18 表示生成切线，19 表示曲率，20 表示网格岛随机值。每个向量按 XYZ 排列。只读取一个分量时，[寄存器分配](compiler.cc)只保留该分量。切换插口可直接改写选择值。实时管线缓存使用编译后的布局，修改常数、节点编号或同布局的几何插口无需为每个材质创建独立管线。改变渲染状态或首次使用另一种管线仍可能触发构建。

[字段收集](geometry-fields.cc)遍历当前材质及其分支，合并通道与混合权重中仍然存活的插口。构建场景时无需猜测将来会接入哪些节点。切换图后，新的材质快照决定哪些几何数据需要准备。实时后端按需展开索引保留三角形角点顺序。WebGPU 使用已有的三角形流和程序缓冲区，切换插口时保持顶点格式和绑定布局不变。

[网格属性](../tracer/mesh-topology.cc)按不可变顶点流版本缓存。参考 [Cycles 网格同步](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/blender/mesh.cpp)，曲率先焊接重合点，平均邻边方向，计算与法线的夹角，再平滑一个邻域。网格岛只沿原始索引连边，整个三角形共用一个哈希值。当前路径基于三角形网格，使用变形目标求值后的局部形状。尚未按逐帧骨骼蒙皮后的形状重算曲率，也没有 Blender 的细分笼、多边形原始边或独立松散边信息。

实时对照 [EEVEE 几何节点](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_geometry.glsl) 和 [切线节点](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_tangent.glsl)。光追与实时都在插值后投影并单位化切线。EEVEE 的曲率和网格岛随机值分别固定为 0.5 和 0。

### 三种坐标空间之间的 Vector Transform

[节点编译](vector-transform.cc)遵循 Blender 5.1.2 的 [Cycles 变换指令](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/vector_transform.h)、[实时节点选择](https://github.com/blender/blender/blob/v5.1.2/source/blender/nodes/shader/nodes/node_shader_vector_transform.cc)和[实时矩阵运算](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_transform_utils.glsl)。同空间的点和方向直接复用输入。光追保持同空间法线原值，跨空间才用逆转置和归一化。实时将法线按方向处理，即使空间相同也执行归一化。

[提交时绑定](object-binding.cc)使用最终模型矩阵和投影前的视图矩阵。相机坐标将视图矩阵第三行整体取反，包括平移项。对象与相机之间的组合矩阵按需计算，供所有叶子和权重共享。方向仅用前三列，点额外读取平移列。每个结果分量编译为三条乘法或乘加指令，未使用的轴由存活分析剔除。矩阵值填入现有指令的立即数位置，布局键不含变换参数。

[世界空间捕获](../scene/capture/scene-capture.cc)在冻结每个对象前选择实时或光追材质。WebGPU 实时绘制和光追可以共用几何展开代码，同时分别绑定各自的法线与过滤规则。只读取相机矩阵时，同一网格仍可合批。读取模型矩阵时，每个实例保留独立的系数。

### 从高度到世界空间偏移

[声明和默认值](../shader/shader-graph.h)对应 [Blender 5.1.2 的 Displacement](https://github.com/blender/blender/blob/v5.1.2/source/blender/nodes/shader/nodes/node_shader_displacement.cc)。[向量编译器](vector-transform.cc)沿输入法线应用有符号距离 `(height - midlevel) * scale`。未连接法线时读取当前着色点的平滑法线。零向量保留零值。节点的 `displacement` 输出可继续连接向量运算、通道拆分和材质混合。转成标量时取三个分量的算术平均。

| 测量空间 | [光追算法](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/displace.h) | [实时算法](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_displacement.glsl) |
| --- | --- | --- |
| `OBJECT` | 用模型线性部分的转置把法线变换到本地并归一化 | 用模型线性部分的逆把方向变换到本地并归一化 |
| `WORLD` | 保留输入向量长度 | 先归一化输入法线 |

在对象空间测量时，两条路径都把本地偏移按方向转换回世界空间，保留模型缩放，忽略平移。矩阵和实例参数随绘制绑定。

[材质编译](material.cc)检查位移上游的 UV Map、通道拆分与合并、Math、Vector Math、Map Range 和 Clamp。独立数值链可直接读取第一套 UV，省去高度纹理与过滤误差。选择值 25 和 26 分别读取 U 和 V。光追设备在上传时复用[已有的 UV 属性平面](../tracer/trace-device-attributes.cc)。WebGPU 前向路径按需在顶点记录中传递原始坐标，避免使用底色贴图变换后的坐标。

当高度需要图像、程序纹理或共享的纹理坐标描述时，[纹理调度](nodes/bake.cc)可将高度与中性高度之差保存在有符号半精度纹理内。空间变化的缩放可一同烘焙，动态缩放和法线在着色点计算。此路径依赖材质颜色或自发光颜色的纹理槽，暂不支持任意下游运算，也不能将一个按 UV 变化的高度同一个按光线变化的中性高度相减。节点输出尚不修改几何或光追加速结构。

### 从 RGB 到切线空间偏移

[向量编译器](vector-transform.cc)对每个通道计算 `(输入 − 中性值) × 缩放`。世界空间直接返回结果，对象空间只应用模型矩阵的线性部分。切线空间在对象坐标中按 R 沿切线、G 沿法线、B 沿副切线合成，最后转换到世界空间。

- [Cycles 5.1.2](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/displace.h) 使用插值切线，法线按逆转置变换。[EEVEE 5.1.2](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_vector_displacement.glsl) 在顶点阶段用法线矩阵变换并归一化切线。恢复到对象空间时，插值法线和切线都乘模型矩阵的转置，再分别归一化。镜像模型和镜像 UV 分开处理，防止重复反转副切线。
- [几何快照](../scene/geometry-edits.cc)优先保留已有切线。缺失时按三角形的第一套 UV 计算，每版几何属性只生成一次。当前使用网格自身的切线算法，复杂接缝和退化 UV 尚未验证与 MikkTSpace 一致。
- [着色点](shading-point.h)用选择值 27 至 30 读取切线和符号。[光追上传](../tracer/trace-device-attributes.cc)复用已有的切线平面。实时管线在绘制时传递属性。对象与世界空间的矢量置换无需额外的 UV 切线。
- 向量输入可以读取可直接执行的上游表达式。需要独立 RGB 纹理烘焙的链路仍受限。与高度位移一样，当前只计算材质图里的偏移向量，未接入几何置换。

### 世界图的编译和复用

[World Output](https://github.com/blender/blender/blob/v5.1.2/source/blender/nodes/shader/nodes/node_shader_output_world.cc) 的 Surface 是世界图入口。空输入为黑色。Background 和 Emission 将线性颜色乘以强度。Add Shader 对两路辐射度求和，Mix Shader 将权重限制在 [0, 1]。参考 Blender 5.1.2 的 [Cycles 闭包求值](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/closure.h#L1543)和 [EEVEE 背景节点](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_background.glsl)。

[world-nodes.cc](world-nodes.cc) 按依赖顺序求值共享节点。使用 `Is Camera Ray` 时分别求相机背景和照明，常量混合权重可跳过无贡献的分支。没有这种分流时，两路共用同一份环境。保留的根节点、工作尺寸和依赖版本用于判断能否复用快照。两路都编译成功后再更新缓存，失败的编辑不会替换上一次发布的环境。

纯色世界无需烘焙全景图。光追直接使用浮点辐射度，避免单像素 RGBM 编码对镜面反射的影响。实时照明使用一个 RGBA16F 纹素。方向相关的图按经纬度预过滤。这个表示只能区分相机和其余光路，不能表达随命中距离、光泽类型或反弹次数变化的环境，也不含世界体积。

### 日光天空与生成坐标

[Preetham 计算](nodes/preetham-sky.cc)在冻结图时根据太阳方向和浑浊度求出 Perez 分布的系数和天顶归一化因子。标量输入由主机折叠。能在着色点计算的向量由 [SVM 指令](sky-signals.cc)处理。改动参数时，系数随材质数据更新，指令布局不变时可复用已驻留的管线。

- [Cycles 的天空求值](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/sky.h)将输入向量的 Z 分量视作天顶角的余弦，并在转换为线性 RGB 后将负值截到零。[EEVEE 的天空求值](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_tex_sky.glsl)使用向量仰角，允许有符号的中间颜色。非单位方向可能得到不同结果。两种路径都先求太阳夹角，再限制地平线项。
- `coordinates.generated` 在网格上按变形前的顶点位置和包围盒计算，平面上没有厚度的轴取 0.5。每个非零轴的纹理半宽至少为 0.00001。UV 和 Generated 可以取自同一节点。脱离网格的 `Bake()` 可读取 UV，读取 Generated 会报告缺少网格。
- 世界的 Generated 使用射线方向，两条渲染路径共用线性非负环境。天空直接接入 Background 或 Emission 且强度为常量时，全景求值按行复用高度项，按列复用方位项。方向经过变换或强度随位置变化时，执行完整世界图。极低浑浊度的地平线亮度可能超过半精度上限，生成环境贴图时沿用环境图集的亮度限制。

`nerion_render_tests --daylight metal` 测量 1280 × 720 的全屏自发光网格，连续修改 60 帧太阳方向和浑浊度。计时包含图的更新、发布、绘制和 GPU 等待，采样读回在计时之外。`--daylight cpu` 以及各光追设备验证 4 帧的线性像素和加速结构复用。这组测试不计入世界光照预过滤，也不代表完整场景的动画速度。

`--daylight-world` 让同一组参数分别通过直接天空和恒等 Mapping，交替发布 1024 × 512 天空。每条路径预热后取 9 次更新的中位数。可在选项后传一个输出文件，保留直接路径每次更新的预过滤图集字节，供修改实现后逐字节比较。

在隔离测试目录内，可用以下命令保存起点、中点和终点的完整画面。变量 `testbin` 和 `blender` 分别指向测试程序和 Blender 可执行文件，`root` 指向仓库根目录。

```sh
"$testbin" --daylight-frames metal.bin metal
"$testbin" --daylight-frames cpu.bin cpu
"$blender" -b --factory-startup --disable-autoexec --python-exit-code 1 \
  --python "$root/benchmark/nerion-render/daylight-audit.py" -- EEVEE raster-results metal.bin
"$blender" -b --factory-startup --disable-autoexec --python-exit-code 1 \
  --python "$root/benchmark/nerion-render/daylight-audit.py" -- CPU trace-results cpu.bin
```

每次对照可以接收多个同模式的文件。实时按线性 RGBA8 比较，单通道最多相差一个色阶。光追使用 128 × 72、4 SPP、1 次反弹，逐通道线性误差上限为 0.0001。结果目录保留参考帧、逐帧指标和所有超限像素。

### 按名称绑定 Attribute

[Attribute 节点](attribute.cc)将来源和名称相同的读取合并为一个绑定槽。编译阶段只记录指令要读取的槽和分量。[场景捕获](object-binding.cc)按实际网格和实例填入数据，保留原始材质快照。前四个槽使用栈上存储，更多槽按需分配。没有使用属性的程序跳过这一步。仅含对象、实例或场景属性的表达式可以在两条路径间共用编译结果。连接到需要不同求值方式的节点时，再为实时路径生成另一份材质。

- 每槽六个标量。对象、实例和场景属性使用前四个分量保存 RGBA。几何属性使用前四个分量选择顶点数据流，第五个分量补齐 Alpha，第六个分量标识 UV。属性名和属性值均不进入 PSO 键。同一读取方式下改名可以复用管线。局部 `position` 要额外将世界坐标变换到对象空间。
- 按 [Cycles 5.1.2 的属性读取](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/attribute.h#L44)和 [EEVEE 5.1.2 的属性转换](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_attribute.glsl)区分标量输出。RGB 取三分量均值。二维 UV 在光追中取 U，在实时中取 `(U + V) / 3`。两条路径都支持显式指定第一套 UV 的名称。光追还识别 `uv`，实时还识别空名称。
- 目前几何数据限于现有单套颜色、主 UV 和位置。任意自定义顶点数据流、体积及毛发属性尚未接入。`VIEW_LAYER` 使用最近的 Scene。`INSTANCER` 的实例覆盖由原生测试验证，Blender 对照覆盖普通对象上的回退。

### 从三角形计算 Wireframe

[视图编译器](view-compiler.cc)用一条几何读取指令取得当前样本刚好触及最近边缘所需的线宽，再与 `size` 的标量表达式比较。几何字段 15 的第二个操作数为 1 时使用世界单位，为 2 时使用像素单位，0 留给缺失属性。尺寸和单位均不参与实时 PSO 键。位移和线宽使用的解析 UV 表达式在着色点计算。

- 实时路径参考 [EEVEE 的网格重心坐标](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_surf_lib.glsl)和[线框节点](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_wireframe.glsl)。片元阶段先对世界位置和三角形重心坐标求屏幕导数。像素宽度以每个重心分量到对应边的屏幕距离计算，世界宽度使用位置与重心坐标的变化率。恰好等于阈值时计入边缘。
- 光追路径参考 [Cycles 的线框节点](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/wireframe.h)和[光线微分](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/util/differential.h)。[表面求值](../tracer/trace-surface.cc)用重心权重乘对应三角形的高，得到样本与边的世界距离。像素单位还要用光线在命中点覆盖的宽度换算。正交相机使用固定像素间距，透视相机先求镜头采样前相邻两条单位光线的方向差，再按传播距离累积。距离必须严格小于半线宽的绝对值。
- 当前只适用于三角形表面，世界背景和离线纹理烘焙不能提供命中信息。验证覆盖相机首个交点。零线宽容易受插值舍入影响。多次反射和折射后的光线微分、景深下的线宽尚未与 Blender 逐像素验证。

### 从网格读取 Tangent

[向量编译器](vector-transform.cc)把切线节点转为几何属性、矩阵乘法和向量指令，支持接到其他节点。对象绑定分别记录两条渲染路径需要的矩阵，避免光追专用矩阵拆开实时实例批次。

- UV 模式沿用第一套 UV 的切线。参考 [Cycles 的切线节点](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/tex_coord.h#L457)，光追先还原局部切线，再按法线矩阵变换，最后投影到着色平面。实时路径按 [EEVEE 顶点属性加载](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_attributes_mesh_lib.glsl)和[切线节点](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_tangent.glsl)的顺序，在顶点阶段变换和归一化，在着色点将插值结果再次归一化。
- 径向模式使用变形前的局部坐标和包围盒。Z 轴复用 Geometry 的切线。X 和 Y 轴把包围盒归一化、分量交换和方向变换合并为每个对象的仿射矩阵。选择值 31 的第二个操作数指定原始坐标分量。光追和 WebGPU 实时路径按需捕获原始顶点，其他实时路径复用已有的局部位置。
- UV 名称在捕获时与材质请求匹配。修改名称无需把字符串写入着色器，也不影响已提交的帧。当前不支持在第二至第四套 UV 之间按名切换。
- 坐标轴所在维度没有跨度时，以包围盒中点为基准。径向向量平行于法线时投影为零，保留有限的零向量以防污染下游计算。这类像素仍按相同标准计入 Blender 对照。

### 在场景捕获时绑定 Object Info

[节点输出](../shader/object-info-outputs.h)对应 [Cycles 的六个输出](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/geometry.h#L119) 和 [EEVEE 的对象参数](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_object_info.glsl)。普通对象按 [Blender 的名称散列](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/intern/draw_handle.hh#L246) 和项目已有的二维格点函数生成随机值。实例用从 1 起算的槽号作为第二个输入。

1. [视角编译器](view-compiler.cc)生成虚拟输入。[寄存器分配](compiler.cc)剔除未使用的分量，把存活分量在指令中的参数位置记录下来。直接返回标量时保留一条返回指令，其他读取沿用消费者的立即数位置。设备指令集保持不变。
2. [场景遍历](../scene/transforms.cc)在剔除后选择实时或光追材质版本，再使用世界矩阵和对象属性填充独立快照。颜色和索引可以在同一网格的所有实例之间共享。位置和随机值按实例绑定。场景覆盖材质在替换时读取最终变换。
3. [对象绑定](object-binding.cc)只复制有动态对象输入的响应，分支权重和表面通道使用同一组值。实时指令纹理按绑定后的数据创建。参数不会写入图的共享程序或 PSO 键，旧的光追快照仍保留捕获时的值。

### 运行时绑定顶点颜色

[节点声明](../shader/vertex-color-outputs.h)对照 Blender 的 [Vertex Color](https://github.com/blender/blender/blob/v5.1.2/source/blender/nodes/shader/nodes/node_shader_vertex_color.cc)。同一节点返回线性 RGB 和独立 Alpha。透明顶点的 RGB 也参与插值。图材质只在显式接入时使用顶点色，实例颜色仍单独调制。普通材质沿用自动顶点色调制。

1. [材质编译器](material.cc)在展开节点组后收集非空层名，实时和光追共用这张表。参照 [Cycles 属性选择](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/scene/shader_nodes.cpp)，空名选活动层。每条 `GEOMETRY` 指令用 21 至 24 选择 RGBA 分量，用另一个操作数指定层名序号。0 表示活动层，具名层从 1 开始。寄存器分配会剔除未连接的分量。
2. [提交绘制](geometry-fields.cc)时才按完整名称匹配当前网格。每个网格快照目前只有一个颜色层。`color_binding_` 为 0 时使用普通材质调制，为 1 时网格无颜色，为 2 时仅活动层命中，为 2 加序号时活动层与该具名层均命中。层名、网格地址和节点编号都不进入实时 PSO 的缓存键。
3. [CPU 命中点](shading-point.h)按三角形重心权重读取颜色。[光追上传](../tracer/trace-device-attributes.cc)只改写提交副本，将命中层重定位到已有的颜色缓冲区，缺失时写入相同目标寄存器的零值指令。原程序可以同时用于不同网格。缺失时的 RGBA 对照 [Cycles SVM](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/vertex_color.h) 为全零。实时按 EEVEE 的缺失层结果返回黑色和 Alpha 1。

[交点数据](shading-point.h)在每次命中时提供。主光线、后续反弹、直接光源采样和混合权重各自使用对应的表面位置与入射方向。分支可以修改自己的散射法线，几何插口继续读取原始值。实时渲染从世界位置的屏幕导数恢复三角形法线，独立保留平滑法线和正反面标记。

Fresnel 或 Layer Weight 连接法线时，编译器将它与入射方向的点积取绝对值，作为 `CUSTOM_INCIDENCE` 的第二个操作数。两个 Layer Weight 输出共用投影结果。未连接的输入继续使用分支的法线。参考 Blender 5.1.2 的 [Geometry 插口](https://github.com/blender/blender/blob/v5.1.2/source/blender/nodes/shader/nodes/node_shader_geometry.cc)、[Cycles 交点读取](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/geometry.h)、[角度节点](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/fresnel.h)和 [EEVEE 几何输入](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_geometry.glsl)。

### 程序布局

[SVM 编译器](signal-plan.cc)先沿依赖顺序标出需要着色点数据的表达式，再从它们与 UV 分支汇合的位置回溯。主 UV 经标量、向量或颜色运算接入 Facing、Fresnel、Light Path 等信号时，在每个着色点读取坐标。若同一坐标还供图像纹理使用，编译器保留原来的纹理调度方式。超出已支持的连接仍可能在编译阶段报错。

GPU 的 `TANH` 在求值前将输入限制到 [-10, 10]。双曲正切在这两个端点按单精度舍入已为 ±1。这样可避免部分 GPU 在很大的有限输入下计算中间指数时溢出。例子是用接近零的 UV 信号作除数，再连接到 `TANH`。CPU 保留 `std::tanh` 作为独立对照。

每个材质输出最多 512 条指令，同时最多保留 16 个中间值。标量信号广播到三个通道。独立的 RGB 表达式共享指令流，最后一条 `RGB` 指令把三个操作数交给着色器。三个源操作数都读取完后才能复用寄存器。

[寄存器分配](compiler.cc)优先按原始顺序执行。只有寄存器不足时，才先尝试按各子树需要的寄存器数量安排独立运算，再尝试按到输出的最长路径分层，让使用相同输入的两条归约链交替执行。两种调度均保留操作数顺序，共用输入只计算一次。三种顺序仍超限时编译会明确报错。

| 每行 16 字节 | 内容 |
| --- | --- |
| X 的第 0 至 5 位 | [操作号](opcode.h) |
| X 的第 6 至 8 位 | 分别标记 Y、Z、W 是否引用寄存器 |
| X 的第 9 位 | 输出限幅到 0 至 1 |
| X 的第 10 至 13 位 | 目的寄存器 |
| Y、Z、W | 字面值或源寄存器编号 |

X 是可精确表示的浮点整数。管线缓存键包含全部控制位、输入寄存器和输出位置。材质数值留在参数缓冲区。光追内核和 WebGPU 前向解释器随各自渲染管线编译。Metal 对超过 16 条指令且返回 RGB 的程序从首次绘制起使用共享解释器，避免连续换图时逐一编译长表达式。这个阈值只影响管线选择。标量链和短 RGB 程序保留专用着色器路径。编辑期间最多编译 4 个单层专用 PSO，并在缓存内预留一个共享解释器位置。容量为 2 时最多专用化一次，容量为 1 时直接使用解释器。单批绘制出现超过 4 种程序布局时，未命中专用管线的绘制也会使用解释器。已驻留的专用管线保持可复用，完整清空缓存会重置专用化计数。程序编译时记录布局哈希，命中后仍按通道比较指令与寄存器以排除碰撞。两个 Metal 路径使用相同的算子定义。前向程序在编译时将光程衰减折叠为输入强度。

### 光路和组合材质

`LIGHT_PATH` 使用第一个操作数选择插口，只对实际读取的输出生成指令。前八个输出读取事件标志，随后是线段长度和各项深度。透明穿越保留原事件，只增加透明深度。透射可能同时具有光泽和奇异标志，只增加透射和总深度。直接采样发光面时，总深度加一，不修改继续追踪的路径状态。前向主视图只提供相机事件和眼距。

发布混合材质时，[分支权重编译](surface-closure.cc)保留光追的原始程序，在实时版本中把主相机能确定的事件标志和光路深度替换为数值。寄存器中的值可能变成常量，也可能继续引用片元计算。原来的 `Is Camera Ray × 0.25` 在实时绘制时直接上传 0.25，接上 `Ray Length` 后距离仍由片元计算。光追继续按每次命中的实际射线事件求值。替换参数或连线后按新快照重新判断，无需提前登记图形结构。

`MixShader` 和 `AddShader` 直接复用上游表达式的三个色彩分量。发光强度在分支内与颜色相乘，两条分支共用的采样器可以移到加权之后。仅在最终表面发布时分配寄存器、去除无用行和检查指令上限。不同粗糙度、法线和贴图可保留在各自的分支。编译器按逆拓扑顺序从输出传播权重，同一子图等所有上游贡献到齐后再拆分，最终生成只读的 `ClosureSet`。每个权重程序最多 512 条指令，16 个同时存活的中间值。分支数不占用固定的寄存器槽。

[CPU 积分器](../tracer/trace-integrator.cc)与 [Metal](../tracer/backend/apple/shader/path-trace.metal)、[Vulkan](../tracer/backend/vulkan/shader/path-transport.glsl)、[DX12](../tracer/backend/windows/shader/path-trace.hlsl)、[CUDA](../tracer/backend/cuda/shader/path-trace.cu)、[WebGPU](../tracer/backend/webassembly/shader/path-trace.wgsl) 光追内核按平均颜色与图权重选择散射分支，并将选中的区间重映射至单位区间。黑色 Principled 基底仍保留最小采样权重，以覆盖介质反射。连续散射方向用所有分支加权求和，采样密度按选择概率求和。离散事件单独使用图权重除以选择概率。参考 [Cycles 的共享分支处理](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/scene/shader_graph.cpp)、[分支权重](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/closure/alloc.h)与[散射采样](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/integrator/surface_shader.h)。

### 分支和通道之间共享计算

首次使用一个材质快照时，[共享程序编译器](shared-signals.cc)会尝试合并一个 `ClosureSet` 的权重和各叶子的材质通道。应用仍用普通的 `ShaderGraph`。同一张图里，第二次读图依赖第一次读取的 Alpha 时，这两次采样保留先后顺序。第二次采样得到的 RGBA 可以同时驱动底色、粗糙度、金属度和混合权重。不同纹理视图、坐标、钳位设置、常量位模式或对象字段会保留独立结果。只用一个分量时仍用标量读取。

编译器先从物理寄存器恢复每次写入的来源，再按指令和输入去重。执行时先读源操作数，再回收最后一次使用的寄存器。多个分量共用一次读取时需要四个相邻寄存器，未用分量可立即复用。若空闲寄存器不连续，编译器可只拆开这次读取，为实际使用的分量逐条取值。最后一条读取完成前保留 UV，展开后同步调整对象参数的位置。此前共享的采样和算术结果仍可复用。所有最终输出都保留到最后一个分支完成，当前像素权重为零也不会影响其他分支。曲线端点和各叶子原有的着色顺序保持不变。

编译结果随不可变快照保留。对象颜色、矩阵和具名属性在每次提交时只填充对应的立即数，同一快照的不同物体共用寄存器分配。权重和参数均存放在绘制数据中，在相同的着色路径和管线状态下无需为共享程序新建 PSO。运行时修改材质图会发布新快照，旧帧的程序和参数仍然有效。

若合并后没有减少指令，或超过 512 条指令、16 个寄存器，仍按原来的分支和通道分别执行。常量零权重下有动态通道、不同叶子采用不同的平滑设置，或入射角依赖局部凹凸法线时，也保留独立执行方式。光追还会保留平面着色分支的原程序。

实时和光追各自缓存一次编译结果。实时使用相机可见的通道和已经化简的光路条件。光追从完整程序生成指令，按当前路径读取事件、深度、射线长度和几何信息。[CPU 求值](../tracer/trace-surface.cc)与 [GPU 上传](../tracer/trace-device-attributes.cc)使用同一份光追程序。每个命中点只计算一次，后续分支选择、直接光和散射密度计算复用该点的寄存器。连接到发光面时，发光面单独执行自己的程序，不会覆盖接收点的寄存器。不同物体的立即数在提交前写入各自的副本。

设备端沿用原有的权重记录和三行通道描述。根记录第 4 行的 Z 表示共享指令数，指令紧随权重表。数量为零时仍读取各分支的程序。权重记录 W 为零时使用常数或原程序，正值表示寄存器编号加一。通道头标记为 `-0.375` 时，XYZ 给出三个输出寄存器，仍使用原有两行端点做颜色映射。纹理视图与顶点属性地址仅在上传副本中重定位。

### 逐像素颜色和坐标调整

用法线的朝向控制旋转，把 UV 渐变映射为颜色。改变 Gamma 后发布一次新快照，原快照仍可继续用于上一帧。

```cpp
ShaderGraph graph;
const auto angle = graph.NormalDot(graph.Geometry().normal_);
const auto uv = graph.Mapping(graph.Uv(), glm::vec3{-0.5f, -0.5f, 0.f});
const auto coords = graph.Rotate(uv, angle);
const auto mask = graph.Gradient("LINEAR", coords);
const auto tint = graph.Mix({0.03f, 0.08f, 0.2f}, {1.f, 0.4f, 0.1f}, mask);
const auto corrected = graph.Gamma(graph.HueSaturation(tint, 0.57f), 1.1f);
mesh->SetMaterial(graph.Emission(corrected));

graph.Set(corrected, "gamma", 1.4f);
mesh->SetMaterial(graph.Compile());
```

[快捷接口](../shader/adjustment-nodes.cc)也提供 `RotateEuler`、`FloatCurve`、`VectorCurve` 和 `ColorCurve`。曲线接受按横坐标递增的 `glm::vec2` 数组。标量使用通道 0，XYZ 或 RGB 使用通道 0 至 2。RGB 先应用通道 3 的公共曲线，再应用每个分量的曲线。默认保持分段直线和两端斜率外推。要平滑过渡，可在创建节点时给整条曲线选择一种手柄，也可以只改一个点。

```cpp
ShaderGraph graph;
const auto ink = graph.ImageTexture(texture);
const auto tone = graph.ColorCurve(ink, std::array{
    glm::vec2{0.f, 0.02f}, glm::vec2{0.37f, 0.52f}, glm::vec2{1.f, 0.98f}},
    1.f, CurveHandle::AUTO_CLAMPED);
const auto original = graph.Emission(tone);
graph.SetCurvePoint(tone, 3, 1, {0.4f, 0.6f});
graph.SetCurveHandle(tone, 3, 1, CurveHandle::AUTO);
graph.SetCurveExtension(tone, CurveExtension::HORIZONTAL);
graph.SetCurve(tone, 0, std::array{glm::vec2{0.f, 0.f}, glm::vec2{1.f, 0.8f}});
graph.Set(tone, "factor", 0.75f);
mesh->SetMaterial(graph.Compile());
```

`CurveHandle::VECTOR` 让手柄指向相邻点。`AUTO` 用两侧方向的角平分线构造切线，允许越过相邻点的高度。`AUTO_CLAMPED` 把局部峰谷和平台的切线放平，限制两侧手柄的高度。在动画里只挪动一个控制点时，用 `SetCurvePoint` 保留全部手柄和延伸策略。新的横坐标不能越过或接触相邻点。要一次更新整条曲线，用 `graph.SetCurve(link, channel, points, handles)`。手柄顺序与控制点一致，省略或传空手柄列表会把该通道重设成向量手柄。手柄与点数不匹配时保留原曲线并抛出异常。

`CurveExtension::HORIZONTAL` 在两端保持端点值，未编辑的通道也会在默认范围边界截断。用 `CurveExtension::EXTRAPOLATED` 恢复外推。延伸策略作用于同一节点的全部通道。

曲线在首次发布时[建表](nodes/curve-table.cc)。同一帧可先编辑多个通道，再调用一次 `Compile()`。重复写入相同的控制点和手柄会直接返回。单独修改混合权重可复用表。修改手柄、延伸或控制点后，旧材质仍持有旧表。传空点集可以清除某个通道。使用默认外推时，最后一个通道清空后释放编辑器中的表。代码示例中的 `original` 可直接用于恢复原来的材质。

- 实时逐片元求值时，每个曲线节点共用一张 257 × 2 的 RGBA16F 纹理。第一行是四个通道的曲线样本，第二行每个通道保存左右两个端点的值、外推斜率和精度补偿。`CURVE` 指令根据输入范围选取其中一行，每通道只读一次。RGB 先处理公共曲线，再按分量采样。控制点数量不参与着色程序的布局键。新增、删除通道或改变连线仍可能改变布局。
- 光追先在各通道自己的范围内取样，再按控制点横坐标的并集对 RGB 合成结果重采样。着色器在同一张图的两行中读取主值和舍入残差，复原后用相邻项插值或外推。未编辑且不受公共曲线影响的通道直接透传。拐点对齐两层采样网格的简单曲线可直接使用算术指令。
- 每段三次贝塞尔曲线按 31 个等参数区间求值，再重采样到等距网格。实现参考 Blender 5.1.2 的[曲线取样](https://github.com/blender/blender/blob/v5.1.2/source/blender/blenkernel/intern/colortools.cc#L667)、[实时曲线节点](https://github.com/blender/blender/blob/v5.1.2/source/blender/nodes/shader/nodes/node_shader_curves.cc)和 [Cycles 颜色映射](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/blender/util.h#L152-L279)。

[坐标运算](spatial-nodes.cc)支持点、纹理、方向和法线映射。轴角、绕 X、Y、Z 轴及 XYZ 欧拉旋转均可反向。切换模式后，节点池保留暂时未启用的连接，编译器只展开当前需要的输入。[颜色运算](color-adjustment.cc)将 Gamma、色相扇区和三个 HSV 输出通道编译为独立指令。Gamma 为零时返回白色。其他情况下非正通道保留原值。修改指数、混合权重或曲线纵坐标不会改变这些指令的布局。

### 动态 IES 配光

网格的 `iesTexture` 有三种求值方式。固定方向在编译时求光强，只有强度随交点变化时仍可复用这个常量。只依赖 UV 的投影沿用贴图烘焙。方向依赖几何或其他逐交点信号时，[信号编译器](ies-signals.cc)在运行时计算方位角和极角，用一条指令查询原始非均匀角度网格。方向为零或落在实测范围之外时，输出为零。

实时和光追使用相同的指令和数据。第 0 至 5 位为 58，第 9 位置位。Y 为可重定位的纹理索引，Z 和 W 为裁剪后的方位角和极角，单位为弧度。普通图像通道读取不会设置这个标记，[共享程序调度](shared-signals.cc)只融合未标记的读取。指令返回归一化光强，后续乘法恢复辐射强度和图中的增益。修改参数或替换同类配光时，数据变化不进入 PSO 键。

每份配光在第一次需要时构建一张只读 RGBA16F 表。首行和首列分别存两个轴的区间端点，命中内部边界时选取左侧区间。每个极角区间占两行，分别存三次多项式的四个系数及其放大 4096 倍的残差。每次读取先还原系数，以 Horner 法计算纵向插值，再用四列数据做横向 Catmull–Rom 插值。轴对称配光只需一列。着色器从原始纹理宽高推导区间数，合图后仍用子图尺寸。普通纹理和角度表可以共用同一套视图绑定。表大小受设备纹理尺寸和内存限制。

[CPU 直接采样](../scene/ies-profile.cc)保留独立的插值实现。测试逐方向对比两种实现，并将原始 LM-63 数据和节点连接交给 Blender 独立渲染。光追依次更换配光文件、替换节点池、恢复旧快照，并关闭 bindless 重放同一帧。实时主结果按 EEVEE 的输出逐通道比较，Cycles 配光对照和半精度存储模拟单独列出。

### 图像、光路和运行时换图

图片的 RGB 和 Alpha 可以分别参加逐命中运算。例如，相机射线使用图片的 Alpha 调节 Gamma。换图只需传入原来的节点和新的纹理，再发布一个快照。

```cpp
ShaderGraph graph;
const auto image = graph.ImageTexture(texture);
const auto alpha = graph.Output(image, "alpha");
const auto power = graph.Sum(graph.LightPath(), alpha);
mesh->SetMaterial(graph.Emission(graph.Gamma(image, power)));

graph.SetImage(image, nextFrame);
mesh->SetMaterial(graph.Compile());
```

第二张图可以直接使用第一张图算出的坐标。这里用遮罩的 Alpha 控制横向偏移，`maskTexture` 和 `paint` 都是 `std::shared_ptr<const Texture>`。

```cpp
ShaderGraph graph;
const auto uv = graph.Uv();
const auto mask = graph.ImageTexture(maskTexture, uv);
const auto shift = graph.Multiply(graph.Output(mask, "alpha"), 0.15f);
const auto coords = graph.Mapping(uv, graph.Xyz(shift, 0.f, 0.f));
mesh->SetMaterial(graph.Emission(graph.ImageTexture(paint, coords)));
```

[信号规划](signal-plan.cc)让同一份 UV 同时参与图像过滤和数值计算。默认坐标、主 UV 和简单的平面 Mapping 可直接交给采样器。显式坐标替代纹理视图自带的变换。支持逐点计算的坐标可引用前一级图像、法线、光路和向量运算。显式读取用坐标的 X、Y 分量采样基础层，遵循纹理的寻址和过滤设置。图像 Alpha 是独立数值，不会自动改变表面透明度。

最近邻过滤在负坐标边界上有一个可见的差别。以宽度为 4、重复寻址的图像为例，从左往右按 0 至 3 编号。Cycles CPU 对 `U = -0.25` 选第 2 列，对 `U = 0.75` 选第 3 列。光追中由着色指令计算坐标的图像采样保留原始坐标的符号，遵循这条边界规则。静态纹理视图和程序纹理遮罩保持原有的单元边界。实时渲染继续使用图形采样器的边界规则。双线性过滤会混合两侧的颜色。

同一个纯 UV 分支既能驱动着色点指令，也能提供给需要烘焙的程序纹理。后者的细节仍受 `SetBakeSize` 限制。尚不支持把任意依赖光路的坐标交给只能烘焙的算子，也没有为这些显式读取计算纹理梯度或自动选择 mip 层。

[发布材质](closure-set.cc)时只保留可达分支需要的纹理。默认坐标的图像使用紧凑的视图表。显式读取由指令触发，CPU、GPU 光追和 GLES 实时程序按视图和坐标复用最近一次读取，Metal、Vulkan、D3D12 和 WebGPU 的实时程序按通道直接采样。共享像素存储的不同 UV 变换仍按独立视图处理。

[图像组合验证](../../../benchmark/nerion-render/verify.py)可选 `--image-signal-audit cpu`、`--image-signal-audit metal` 和 `--image-signal-live metal`。静态对照覆盖 64 组节点图、每组四个倾角，区分最近邻和双线性过滤。光追额外用 8 种 RGB 编码重放纹素选择，标记计数只用来定位差异。实时回放结束后另做 16 帧同池编辑和旧快照恢复，核对输出像素与管线构建次数。

用 `--image-uv-audit cpu`、`--image-uv-audit metal` 和 `--image-uv-live metal` 检查两级采样。64 组图共 256 格，烘焙网格固定为 1 × 1。第一张图用法线和光路修改坐标，第二次读取用第一次的 Alpha 修改坐标，第二次的 Alpha 再控制混色。光追单独重放各级 RGB，按调色板色阶统计最近邻差异，另用几何法线重放 Cycles 主图。各项对照都保留原始主图及通过阈值。

### 受光材质的采样精度

光追在蒙皮和法线变换后，将每个顶点的方向投影到两个 16 位分量的八面体网格，并在[顶点展开](../scene/capture/captured-mesh.cc)时解码一次。CPU 与所有光追设备对解码后的方向做插值。零法线仍表示使用面法线。原始模型、实时顶点和导出的对照场景保留原精度。算法参考 Cycles 5.1.2 的[法线编码](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/util/types_normal.h)和[顶点属性插值](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/geom/attribute.h)。

实时渲染中，方向光、点光和聚光灯的 GGX 反射与折射共用各后端已有的 LTC 矩阵表。过滤权重保留 8 位小数，双线性插值后统一取半精度。光源投影到切平面附近时，使用 64 个半精度余弦值中相邻两项插值，避免高光突然消失。折射出口单独保留朝向衰减。该计算无需新增纹理绑定或管线变体。[高光测试](../../../benchmark/nerion-render/forward-ggx.h)在同一张图里反复改变粗糙度，检查线性 RGB8 和预热后的管线构建次数。

使用 `--image-lit-audit cpu`、`--image-lit-audit metal-rt` 或 `--image-lit-audit metal` 检查两级图像采样与受光输出。光追单独对照两次纹理读取，并用关闭阴影的参考帧区分可见性误差。实时端以同一帧分别对照 EEVEE 默认法线和高精度法线。若在报告目录的 `before/` 下保留同名测试目录，[离线报告](../../../benchmark/nerion-render/report.py)会校验场景、采样设置、材质格位置与参考帧，再列出前后两次的超差像素数。

[动态颜色验证](../../../benchmark/nerion-render/verify.py)支持 `--adjustment-audit cpu`、`--adjustment-audit metal` 和 `--adjustment-live metal` 等选项。图集使用 64 个确定性种子，每个种子取四个倾角。光追与 Cycles 使用 128 个样本，实时和 EEVEE 使用单样本。实时回放每轮预热 12 帧，随后每帧创建新节点池，按 60 个种子正放再倒放。计时包含材质发布、绘制和同步读回。每个倒放帧在计时外核对 2304 个位置的 RGBA 并检查前向管线构建次数。

`--curve-audit cpu`、`--curve-audit metal` 等选项另测 64 组五点曲线。三个内部折点都位于相邻样本之间，覆盖窄区间、向左扩展和双侧扩展。实时结果分别对照 EEVEE 的普通法线和高精度法线，主帧与线性读回分别计分。`--adjustment-playback` 计时后追加 16 帧控制点和权重更新，覆盖 3 点与 1025 点切换、两次恢复旧材质和管线构建数检查。

`--curve-handle-audit cpu`、`--curve-handle-audit metal` 等选项先调用 Blender 的 `CurveMapping.evaluate` 对照 384 条随机曲线的全部 98,688 个采样点，分别记录光追复原误差、实时半精度舍入误差和半精度值不同的点数。要求实时半精度逐项相同、光追绝对误差不超过 `1e-6`。然后比较 64 张包含标量、向量或 RGB 曲线的材质图，每张四个倾角。前 27 张为单调曲线，后 37 张有局部峰谷。覆盖自动、自动钳制和逐点混合手柄，以及两种延伸方式。`--adjustment-playback` 还会在计时外逐帧切换手柄与外推，检查 12 帧手柄和延伸变化、4 帧单点拖动及一次旧快照恢复的像素和 PSO 构建数。

独立压力测试用双精度分段插值生成标量与 RGB 的对照表。每个种子更换节点输入顺序、各通道的控制点和混合权重。先读新快照，再读旧快照。此项无需 Blender。

```sh
python3 benchmark/run-clean.py --nerion_render_only=y -m release -- \
  xmake run nerion_render_tests --curve-stress
```


### 混色和共享 UV

同一份坐标可以同时给 Image Texture、Checker、Mapping 和逐像素算式使用。以下材质用图片上色，用横向渐变改变粗糙度，用相机事件和 UV 控制折射率。图片由调用方提供，改图后可直接将新快照交给网格。

```cpp
ShaderGraph graph;
const auto uv     = graph.Uv();
const auto image  = graph.ImageTexture(texture);
graph.Connect(uv, image, "vector");

const auto u      = graph.SplitXyz(uv)[0];
const auto screen = graph.Mix({0.25f, 0, 0}, {0.5f, 0, 0}, u, "SCREEN");
const auto width  = graph.SplitRgb(screen)[0];
const auto ior    = graph.Sum(1.25f, graph.Multiply(u, graph.LightPath()));
const auto glass  = graph.GlassNode(image, width, ior);
mesh->SetMaterial(graph.Compile(glass));
```

同一个坐标还可以直接接入棋盘和渐变。下例让灰度决定粗糙度，让径向渐变改变折射率。

```cpp
ShaderGraph graph;
const auto uv = graph.Uv();
const auto tile = graph.Checker({0.3f, 0.6f, 0.8f}, {0.9f, 0.7f, 0.4f}, 2.f, uv);
const auto ramp = graph.Gradient("RADIAL", uv);
const auto eta = graph.Sum(1.25f, graph.Multiply(ramp, 0.25f));
mesh->SetMaterial(graph.Glass(tile, graph.Luminance(tile), eta));
```

- [Gradient Texture](numeric.cc) 的线性、二次、缓动、对角、径向、球形和二次球形都能接入动态算式。球形保留 [Cycles 的半径偏移](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/gradient.h)。同一 UV 也能通过 Noise 的 Vector 输入提供颜色，噪声分支仍使用采样贴图。
- [棋盘的颜色与因子](numeric.cc)可以在同一次着色中分别用于混色和折射率。若另一个分支只需采样颜色通道作为粗糙度，编译器会保留原有的最近点采样。比如 `1.25 + checker * isCameraRay` 必须先求乘积再加偏移，只有乘积直接到达支持的材质插口时，才可以把棋盘留在贴图中。
- [Mix Color](numeric.cc) 的 19 个模式都能使用命中点输入。颜色和因子可以同时变化。Dodge 和 Burn 在分母内使用权重。Hue、Saturation、Value 和 Color 共用峰值和色度，灰色输入单独处理。编译后仍受指令和寄存器上限约束。
- 图片未连接 Vector 时沿用纹理自身的变换。显式 Vector 取代该变换，避免在烘焙光学通道时重复应用偏移。Mapping 含 Z 平移时保留三维计算，避免改变棋盘奇偶性。
- [独立棋盘遮罩](material.cc)直接读主 UV 时，若固定频率是正整数且能整除两个烘焙维度，则每个方格只存一个最近点采样的 texel。两格频率的 RGBA8 遮罩为 16 字节。频率为小数、边界未对齐、存在上游变换或需合并颜色贴图时保留原分辨率。

### 金属反射

[金属节点](../shader/material-nodes.cc)参考 [Blender 的插口定义](https://github.com/blender/blender/blob/v5.1.2/source/blender/nodes/shader/nodes/node_shader_bsdf_metallic.cc)和 [Cycles SVM](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/closure.h#L567-L666)。`F82` 与金属度为 1 的 Principled 共用 GGX 反射。边缘色乘在余弦 1/7 处的 Schlick 反射值上。复折射率模式保留三通道折射率和消光系数。

- [光追](conductor.h)分别计算垂直与平行偏振的平均反射率，按实际微表面入射角求值。多次散射补偿使用正入射与余弦 1/7 两点拟合得到的半球积分，参考 [Cycles 导体反射](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/closure/bsdf_util.h#L310-L330)。GPU 沿用五行材质记录，介质强度 0 到 65534 保留原语义，65535 选择纯导体。此时镜面与吸收字段保存折射率和消光系数，在光照求值前解包。
- [实时](material.cc)参考 [EEVEE 的金属节点](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_metallic.glsl)与 [F82 查表](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_nodetree_lib.glsl#L426-L453)，用复折射率近似计算两个角度的颜色。反射颜色查表保留原粗糙度，直接光积分使用 [G-buffer 中的反射粗糙度](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_gbuffer_lib.glsl#L562-L571)的 10 位精度。
- 当前支持 GGX 与多次散射 GGX。复折射率分量需可折叠为常量。GPU 光追尚不支持贴图边缘色。Beckmann、自定义切线和薄膜插口也尚未接入。
- 金属和 Principled 的 `anisotropy` 与 Glossy 的 `stretch` 采用不同的轴宽规则。运行时修改标量或旋转后重新发布图即可。CPU 和 GPU 光追根据生成坐标建立切线，实时图材质保留 EEVEE 的标量粗糙度。场景中的 glTF 材质独立使用模型切线。
- `--metallic-audit` 覆盖直接光、材质混合和棋盘输入。`--anisotropy` 逐像素对照旋转、正负拉伸、混合及快照恢复。实时测试在创建渲染器之后搭建金属节点图，再交替修改方向参数并恢复之前的快照，检查图像与 PSO 构建次数。

### Sheen BSDF

- [节点接口](../shader/shader-graph.h)提供 `Sheen` 和 `SheenNode`。默认线性颜色为 (0.8, 0.8, 0.8)，粗糙度为 0.5。独立的 Sheen 闭包与 Principled 或导入材质的顶层光泽参数分开处理。标准材质的叠层 Sheen 在 GPU 光追中仍有限制。
- [实时编译](material.cc)对照 [Blender 5.1.2 的 EEVEE 着色器](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_sheen.glsl)，保留颜色和法线，复用漫反射管线。存储漫反射合成值时保留十位尾数，再做目标色彩空间转换。这里以 5.1.2 为对照版本。
- [光追着色点](../tracer/trace-surface.cc)先合并粗糙度输入、纹理和动态表达式。Microfiber 使用 [Zeltner、Burley 与 Chiang 的体散射拟合](https://tizianzeltner.com/projects/Zeltner2022Practical/)。[参数表](../tracer/sheen-data.h)取自[作者发布的数据](https://github.com/tizian/ltc-sheen/blob/master/fitting/python/data/ltc_table_sheen_volume.cpp)，按四分量对齐，保留 [Apache 2.0 许可](../tracer/sheen-data-license.txt)。粗糙度限制在 [0.001, 1]，与视线余弦共同决定双线性查表位置。GPU 每次打包含微纤维的场景时追加一份 16 KiB 的表，所有实例和混合分支共享。
- [方向求值和采样](../tracer/trace-bsdf.cc)分别对照 [Cycles 的 Sheen](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/closure/bsdf_sheen.h) 和 [Ashikhmin Velvet](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/closure/bsdf_ashikhmin_velvet.h)。Microfiber 使用变换后的余弦分布，方向反照率只乘一次。天鹅绒分布将宽度下限设为 0.01，在半球上均匀采样。两者均作为漫反射事件继续追踪。
- [验证脚本](../../../benchmark/nerion-render/verify.py)的 `--sheen-audit` 比较 64 个有方向光的样例。`--scatter-audit` 比较 64 个固定随机种子的多分支材质，每个种子保留四个法线方向。两者均可选择 `cpu`、`metal` 等后端。`--sheen-live` 在 1280 × 720 下预热 12 帧，再测量 120 帧，逐帧切换节点池、更新颜色和粗糙度、每两帧切换分布，检查读回像素和管线构建计数。

[三维场景基准](../../../benchmark/nerion-render/performance.cc)可以用 `--fabric --compare METALRT --compare EEVEE --live metal` 验证曲面上的微纤维、天鹅绒和视角混合。静帧使用同一组三角形、太阳光和相机，光追为 512 × 320、16 SPP、4 次反弹。实时回放为 1280 × 720，在相机绕场景运动时逐帧改地面材质，测量包括 CPU 读回。原生 Dawn 可用 `--live dawn`，不含其他实时后端高质量预设中的屏幕空间光照合成。两种实时测试分别反映单独改图与整场景绘制的成本。

### Toon BSDF

[节点声明](../shader/material-nodes.cc)采用 [Blender 5.1.2 的默认值](https://github.com/blender/blender/blob/v5.1.2/source/blender/nodes/shader/nodes/node_shader_bsdf_toon.cc)。输入为颜色、范围、柔边和可选法线，输出可以接到混合、相加和节点组。原图保留所有输入和模式，编译时按渲染路径区分。

- [实时编译](material.cc)参考 [EEVEE 的 Toon 着色器](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_toon.glsl)，仅将颜色和法线交给漫反射分支。范围和柔边不占用实时材质的贴图槽，模式也不进入管线缓存键。
- [光追编译](../tracer/trace-device-scene.cc)用模型编号 8 和 9 区分以法线和镜面反射方向为轴的圆锥。范围和柔边复用材质现有的两个标量通道，支持常量、纹理和程序输入。交点处先求值，再把中心区域半角、衰减宽度和球冠高度写入该闭包空闲的镜面颜色通道。每个表面仍使用五个四分量向量。
- [方向采样和求值](../tracer/trace-bsdf.cc)参考 [Cycles 的 Toon BSDF](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/closure/bsdf_toon.h)。中心区域半角为 `a`，柔边宽度为 `b`，采样半角为 `min(a + b, π/2)`。使用半角公式计算球冠高度，避免窄锥的浮点相减损失。对球冠的立体角均匀采样，在柔边区线性降低贡献。直接光和反弹共用同一个概率密度，越过几何表面的方向被拒绝。
- [测试](../../../benchmark/nerion-render/render-tests.cc)分别核对两个轴向的抽样分布和白色环境下的一次反弹。当 `0 < b` 且 `a + b ≤ π/2` 时，正视白色表面的理论平均响应为 `(1 - (sin(a + b) - sin(a)) / b) / (1 - cos(a + b))`。这个统计检查与逐像素 Blender 对照分开报告。
- [WebGPU 的直接光](../adapter/backend/webgpu/shader/forward.wgsl)在每个光源上应用可见性，混合闭包共用几何法线。前四个光源的可见性在同一片元内复用，其余光源按需计算。材质分支仍能独立使用法线贴图，环境光和自发光独立累加。
- 过滤参考 [EEVEE 的锥形偏移](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_shadow_tracing_lib.glsl#L309-L330)和[法线偏移](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_shadow_tracing_lib.glsl#L384-L405)。深度保存在固定图集中，按投影计算接收点处的世界空间纹素半径，普通模式取 5 个圆盘样本，高质量模式取 12 个。当前没有实现 EEVEE 的虚拟阴影页和完整的阴影射线步进，接触边缘仍有差异。
- Toon 对照保留默认方向光阴影范围，另测覆盖整个倾斜网格的投影。每组关闭屏幕空间间接光、反射和环境遮蔽，所有面板边缘都参与逐像素比较。

### 像素边界上的纹理采样

在[相机主光线](../tracer/trace-integrator.cc)中，查表采样先按从下到上的胶片坐标加抖动，再转换为从上到下的行号。浮点舍入可能让采样点恰好落在两个像素之间。内部边界归右侧或上侧的单元，外边界留在画面内。求交前沿对应方向移动一个可表示的浮点间距，避免两个相邻面争用同一个样本。程序生成的采样序列保留自己的像素范围。

正交相机的查表样本若落在整数边界，确定可见三角形后，用原坐标在同一个三角形上复核距离和重心坐标。复核命中才更新着色点，避免微小位移选中另一个最近邻纹素。普通样本和后续反弹不执行这一步。[随机组合测试](../../../benchmark/nerion-render/random-smoke.py)的 `--edges` 同时检查几何边界和两级纹理采样。

### Raycast

[`ShaderGraph::Raycast`](../shader/material-nodes.cc) 在同一节点上提供命中标记、自身命中标记、射线参数、世界位置和世界法线。未连接的位置和方向分别使用当前着色点和法线，显式零向量与省略连接的含义不同。节点需要表面上下文，不能直接用于世界全景图或独立的纹理烘焙。

[编译器](compiler.cc)用两条暂存指令传递起点和方向，下一条指令读取长度并选择一个标量结果。暂存向量不占用标量寄存器。重排表达式时，两个向量都在依赖就绪后紧邻查询写入，防止内层射线覆盖外层输入。未连接的输出会被裁掉。跨闭包的标量公共表达式合并暂时跳过带有这类暂存写入的程序。

光追参考 Blender 5.1.2 的 [Cycles Raycast](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/raycast.h)。[CPU 求交](../tracer/trace-bvh.cc)与各设备内核取最近三角形。仅当起点与当前着色位置相同才排除来源三角形。方向保留输入模长。命中后插值目标法线，按几何面朝向射线的一侧定向。对象和实例共同决定 `self_hit_` 与 `onlyLocal`。作用域限于当前着色点的查询结果可以在多个输出间复用。

实时参考 [EEVEE 的节点求值](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_nodetree_lib.glsl#L293-L361)和[屏幕射线步进](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_ray_trace_screen_lib.glsl)。方向先归一化。[相机可见面](forward/visibility-depth.cc)把线性深度、32 位实例编号和八面体编码的世界法线存进同一张 RGBA8 图的三层。每层最长边为 512。深度相同的不同物体通过编号区分，自定义起点不会改变当前实例。普通 AO 仍读取单独的深度视图。屏幕查询最多步进 64 次，无法观察被前景覆盖的后层或画面外的表面。与 EEVEE 的分层深度、时域抖动和边缘覆盖仍有差异。

### Bevel

接口参考 [Blender 5.1.2 的 Bevel 节点](https://github.com/blender/blender/blob/v5.1.2/source/blender/nodes/shader/nodes/node_shader_bevel.cc)，采样参考 [Cycles 的邻域估计](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/bevel.h)。实时编译只保留输入法线。光追使用表面查询指令第二操作数中的 `kSvmBevel` 位，低字节记录探针数，第三操作数选择带符号的 X、Y 或 Z。三分量可以复用同一次邻域查询。

光追按法线与两个切向轴的 0.5、0.25、0.25 概率选择投影方向，采样三次曲线分布的圆盘半径，只合并当前实例的交点。每条探针保留至多四个交点，溢出时用蓄水池抽样修正权重。半径非正或最小射线 PDF 小于 8 时返回输入法线。存在自定义输入时把倒角产生的法线变化加回输入后归一化。采样流与 Cycles 不同，同一 SPP 下仍有随机误差。

表面法线以单独的世界空间向量程序保存，纹理与其余通道一起重定位。响应头第三行的 w 保存程序行数，零表示没有独立法线。程序紧接头部，先于其余通道。针对前向特化着色器，PSO 键比较指令布局和通道归属，参数常量从发布后的数据读取。各闭包的法线在自己的着色坐标下求值。

### Ambient Occlusion

[`AmbientOcclusion`](../shader/material-nodes.cc) 在节点池中保留两个输出。`ao_` 是标量可见度，`color_` 为输入颜色乘可见度。颜色、距离、法线都能连接上游节点。后续可以拆分颜色、用作混合权重或驱动表面输入。编译器仅为可达输出分配寄存器。没有几何交点的独立贴图烘焙不支持此节点。

光追参考 Blender 5.1.2 的[节点编译](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/scene/shader_nodes.cpp)与 [Cycles 的可见度查询](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/ao.h)。只有未连接的零距离读取场景半径。以命中点为圆心，在法线半球按余弦分布发出有限长度的射线，内侧模式翻转法线。检查时排除命中的三角形并抑制共享边上的浮点自交。`onlyLocal` 使用对象和实例的组合标识，同一材质、同一网格的其他实例不会遮住当前实例。采样序列独立于主路径。与 Cycles 的随机数序列不同，低采样时保留随机误差。

实时路径参考 [EEVEE 的地平线搜索和积分](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_ambient_occlusion_lib.glsl)。仅在可见材质需要时，[深度预处理](forward/visibility-depth.cc)在 CPU 投影最近表面，最长边 512 像素。静态几何和相机可以复用。蒙皮、形态键、位移、裁剪和镂空会触发更新，透明哈希按单次 0.5 阈值近似。更换相机或修改节点会重新检查绑定，同一线程只保留最近一次可见度查询的绑定。每个实时后端独立解码深度并在片元着色器中积分。

实时没有完整的多级深度金字塔和 EEVEE 多帧累积。外侧沿两条切片双向搜索。内侧在预算允许时改用四条切片和等面积环带，空深度按部分覆盖估计以减轻轮廓黑边。这是单帧近似。屏幕外、被挡住的背面及仅本物体的遮挡需要光追。实时图的非正距离返回 1。

[场景对照](../../../benchmark/nerion-render/ao-audit.py)分别计算全图线性 RGB 误差、12 个中心区域的误差和超出严格阈值的像素数。光追还对照平行平板与立面台阶的几何积分。实时的 60 帧回放包含发布和 GPU 同步，读回检查在计时之外。画质、逐像素相同与 60 FPS 帧预算分别判定。

### Ray Portal BSDF

[`RayPortalNode`](../shader/material-nodes.cc) 发布 `color`、`position`、`direction` 三个输入和一个表面输出。位置未连接时取当前交点，已连接时完整保留世界坐标，包括显式零向量。方向为零时沿用入射方向，其他向量先按最大绝对分量缩放再归一化。位置和方向可以同时引用同一段带符号的向量程序。两个三分量结果复用该叶片空闲的粗糙度和金属度记录，避免扩展普通材质的设备布局。

光追参考 Cycles 的[闭包构造](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/closure/bsdf_ray_portal.h)、[表面事件](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/integrator/shade_surface.h)和[光路计数](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/integrator/path_state.h)。传送是离散事件，通过颜色和图权重选择叶片。吞吐量乘以颜色和图权重，再除以选择概率。保留入射事件类型，同时增加 `transparentDepth` 和 `portalDepth`，不消耗普通反弹。当前实现共用 32 次透明穿越上限。直连光源的阴影测试仍受门面遮挡。

把许多射线指向同一点可能放大三角形接缝的浮点误差。软件求交只在原重心测试拒绝且靠近边缘时，参考 [Cycles 的对称边界判定](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/util/math_intersect.h)复核三条边，保留原来的距离区间。Metal 硬件求交对穿越后未命中的无限长射线沿原直线重新选取起点复查一次。该复查无法识别本应命中前景却直接命中更远物体的情形。

实时渲染沿用 EEVEE 的屏幕合成方式。透过率是各分支的 RGB 均值与分支权重乘积之和，限制在 0 到 1。位置和方向不改变屏幕取样点。发布时缓存是否存在传送分支，复用同一套混合状态，逐帧排序无需扫描叶片。

[对照测试](../../../benchmark/nerion-render/portal-audit.py)使用四条不同颜色的发光背景和十二张运行时图。光追对照 160 × 90、128 SPP、零次普通反弹的线性 RGBA，实时对照 1280 × 720 的线性 RGBA8 与量化后的 EEVEE 帧。`portal.json` 记录全图误差、每格中心均值及独立解析值。`passed` 要求 RGB 平均绝对误差和最大区域误差均小于 0.02，解析值最大区域误差小于 0.005，Alpha 最大误差小于 0.00001。`strictPassed` 另行检查每个像素，光追阈值为 0.0001，实时为一个 8 位色阶。运行 `--portal-benchmark 输出目录 metal-rt 128` 可生成 640 × 360、一次反弹的计时场景，再按本文 Volume Scatter 一节的步骤用不同种子的高采样参考帧复核。

编译器从材质输出逆向标记实际读取的插口。实时图只追踪 Ray Portal 的颜色以及 Toon、Sheen、Diffuse 的颜色和法线。位置或方向独占的分支不再分配纹理或寄存器。若这些分支与颜色共享上游节点，颜色需要的部分仍会执行。光追使用完整图。含有效传送分支的混合材质在相机首次命中时，用格雷码反转位序并按像素扰动分支选择值。后续穿越保留独立随机数，避免反复选择同一出口。

在 `--portal-audit` 实时测试中，附加的四组叠层场景检查前后顺序、覆盖率乘以不透光比例和相加发光。每轮回放在 30 个偶数帧重建节点池，30 个奇数帧修改已有参数。每帧计入发布及离屏 GPU 同步，首尾读回单独核对。测试保留两项独立判定，分别是区域能量误差和逐像素误差。

对照接缝时，用同一设备和相同采样数运行两次 `--portal-benchmark`，分别指定两个输出目录，第二次在命令末尾增加 `--interior`。这会把两个汇聚点向右平移 0.25 单位，仍然照到同一块均匀发光平面。运行 `python3 benchmark/nerion-render/portal-seams.py 原目录 对照目录` 检验场景包只改动了这两个坐标，并比较整图与金色条带的解析误差。两份目录都有 Blender 帧时，增加 `--source frame` 检查参考渲染器自身的变化。[高采样复核脚本](../../../benchmark/nerion-render/volume-scatter-quality.py)默认使用计时设备，额外使用 `--cpu-control` 可在新目录生成独立的 Cycles CPU 参考图。两种参考使用相同的计时帧，分别报告结果。

高采样复核保留两个判定。`meetsError` 要求整图 RGB 平均绝对误差、均方根误差和 Alpha 最大误差都不超过计时的 Cycles 帧。`meetsErrorAndPeak` 同时要求 RGB 最大误差也不超过该帧。`overPointZeroTwo` 单独记录任意 RGB 通道绝对误差超过 0.02 的像素数。比较相同画质的速度时，逐个种子和参考设备核对两项判定，保留失败的结果。

### Holdout

[材质编译器](material.cc)保留单独的遮罩分支和原来的遮挡属性。`MixShader` 按系数分配权重，`AddShader` 累加权重，共用同一叶子时先合计到达它的各条路径。组和对象绑定保留遮罩标记。棋盘的 Fac 输出参与纯权重运算时保留最近邻二值遮罩，标量运算留在 SVM 内，改权重时避免重新量化边缘。

- [光追](../tracer/trace-integrator.cc)参考 [Cycles 分支权重](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/integrator/surface_shader.h#L1110-L1144)和[相机路径处理](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/integrator/shade_surface.h#L97-L116)。遮罩只在相机命中时改变覆盖率，不参与散射提案。权重恰好为 1 时结束相机样本。相加后权重可能超过 1，保留其他分支的光能，到样本合并后再限制 Alpha。Alpha 为 0 时保留非零的相加光能。
- 实时参考 [EEVEE 权重累加](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_nodetree_lib.glsl#L137-L143)和[发光输出](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_surf_deferred_frag.glsl#L183-L186)。先把累计遮罩权重限制到 0 到 1，发光乘以剩余覆盖率再写入半精度目标。直接光已有分支权重，不重复衰减。WebGPU 遮罩管线直接写入预乘 RGBA，避免零透明度让后面的物体重新出现。
- 举例来说，红光强度为 0.8，混合 50% 的遮罩，两条路径的 Alpha 都是 0.5。按预乘线性颜色比较，光追红通道为 0.4，实时红通道约为 0.2。对照时保留 Blender 导出的 EXR 和直通像素。逐像素阈值对所有遮罩用例一致，零透明度下的相加光能仍参与比较。

### Volume Absorption

材质输出的 `volume` 和 `surface` 可以独立连接。只接体积时，网格是没有表面散射的介质边界。两种输出都断开时，`Compile()` 会报错。用 `SetVolume` 选择体积分支，同一节点可以被多个分支引用。

```cpp
ShaderGraph graph;
const auto a = graph.VolumeAbsorptionNode(Color{0.25f, 0.5f, 1.f}, 0.8f);
const auto b = graph.VolumeAbsorptionNode(Color{1.f, 0.75f, 0.125f}, 0.5f);
const auto blend = graph.MixShader(a, b, 0.25f);
graph.SetVolume(graph.AddShader(blend, a));
mesh->SetMaterial(graph.Refraction(Color{1.f, 1.f, 1.f}, 0.f, 1.45f));
```

[编译器](material.cc)参考 [Cycles 的吸收闭包](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/closure.h#L1234)和 [EEVEE 的吸收节点](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_volume_absorption.glsl)，按通道计算 `σ = (1 − color) × max(density, 0)`。Mix Shader 对两个系数线性插值，Add Shader 对系数求和。每个分支将负的吸收系数限制到零，穿过长度 `d` 后的透过率是 `exp(−σ × d)`。颜色、密度和混合权重可接常量表达式。逐点变化的输入或在同一混合节点内混用体积和表面会导致编译失败。已发布的旧材质仍可使用。

- 光追按世界空间距离累积透过率。纯体积边界不消耗反弹次数，阴影射线单独维护吸收量。带折射表面的网格通过透射路径处理内部吸收。测试覆盖封闭盒子、嵌套纯体积、非均匀缩放、从内部出发的射线和斜向阴影。
- [实时绘制](forward/volume-binding.cc)按物体变换和相机方向估算穿过局部包围盒中心的长度。纯体积在不写深度的情况下乘入背景 RGB，保留目标 Alpha。带折射的节点材质只给透射项染色。刚性封闭物体完整位于近裁面前方时，单一光学边界可省掉背面绘制。曲面、内部遮挡、相机穿越边界和多层介质尚缺逐像素的进出深度。非均匀密度场尚未支持。

[对照程序](../../../benchmark/nerion-render/volume-audit.py)以白色背景、四种厚度、十六组密度与分支组合生成两组 128 × 32 图集。每组有 64 个 8 × 8 色块，逐像素统计所有边缘。第一组只连接体积，第二组接入粗糙度为零、折射率 1.45 的白色 Refraction BSDF。Cycles 以 128 SPP 比较线性 RGBA，容差为 0.0001。EEVEE 比较量化后的 RGBA8，另保留体素步长为 1 像素、128 个深度样本和 64 个抗锯齿样本的参考图。中心区域和解析值的误差单独记录，不替代整图判定。

组合体积与折射时，Cycles 5.1.2 可能报告 `65 > 64` 的闭包预算警告。[节点图统计](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/scene/shader_graph.cpp#L1110-L1145)按最大体积栈深度为每个体积节点预留空间，[场景代码](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/scene/scene.cpp#L645-L671)限制最终预算。对照程序会另用一个等效吸收节点复测并保留两份结果。本机 128 × 32 和 1280 × 720 的 Cycles 参考图在合并前后没有像素变化。

使用 `--volume-live metal --blender <路径>` 时，报告也包含 720p 原始场景的 EEVEE 和 Cycles 参考帧。参考渲染在动画计时完成后执行。当前在零粗糙度折射盒子的白色世界场景中，Nerion 保留了与 Cycles 接近的吸收色，而 EEVEE 渲染的盒子接近白色。两种参考结果分别保留。严格测试以对应渲染器的原始图为准，仍会报告超差。

### Principled Volume

用 [PrincipledVolumeInputs](../shader/principled-volume-inputs.h) 指定需要修改的插口，省略的部分保留 Blender 的默认值。`PrincipledVolume` 返回网格材质，`PrincipledVolumeNode` 返回可复用的节点。九个数值或颜色插口接受常量和可折叠的表达式。三个属性名接受字符串。以温度为例，改动上游节点会在下一次编译时传到体积，已发布的快照保持原值。

```cpp
ShaderGraph graph;
const auto heat = graph.Sum(1500.f, 300.f);
const auto fog = graph.PrincipledVolumeNode({
    .density_ = 0.35f,
    .blackbody_intensity_ = 0.15f,
    .temperature_ = heat,
    .temperature_attribute_ = ""
});
const auto dye = graph.VolumeAbsorptionNode(Color{0.9f, 0.7f, 0.5f}, 0.1f);
box->SetMaterial(graph.Compile(graph.AddShader(fog, dye)));

graph.Set(heat, "value", 1900.f);
box->SetMaterial(graph.Compile());
```

- [编译器](nodes/volume-coefficients.cc)按通道求值。设非负密度、颜色和吸收色分别为 `D`、`C` 和 `A`，散射为 `D × C`，吸收为 `D × max(1 − C, 0) × max(1 − √A, 0)`。各向异性控制 HG 相函数。普通发光与黑体发光相加，密度为零时仍能发光。光追的低温黑体保留负色彩分量，独立的 Blackbody 节点会将它们截为零。算法参照 [Cycles 的体积闭包](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/closure.h#L1340-L1438)。
- 当前处理没有体素数据的封闭网格。缺失颜色和密度属性时，原有颜色和密度不变。当温度属性名非空但找不到该场时，光追保留插口温度，实时按零温度处理。空属性名使两条路径都使用插口值。实时还单独应用 [EEVEE 的黑体查表和小量阈值](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_volume_principled.glsl#L23-L80)。目前不提供体素场采样或空间变化的体积输入。
- `--volume-spectrum 输出目录` 从 256 个温度导出实际编译的发光系数。再用 Blender 后台执行 [volume-spectrum.py](../../../benchmark/nerion-render/volume-spectrum.py)，传入同一目录，在无环境光的单位厚度网格上测量 Cycles 的线性 RGB。七段各 32 个样本用来拟合光谱，另外 32 个温度单独检查端点和段间切换。体积比较仅除以温度的四次方和辐射常数。普通 Blackbody 单独比较非负通道，并记录与体积光谱的增益差。

### Volume Coefficients

`graph.VolumeCoefficients(absorption, scatter, emission, phase)` 直接发布均匀介质。`VolumeCoefficientsNode` 返回节点，能与 `VolumeAbsorptionNode` 和 `VolumeScatterNode` 一起交给 `MixShader` 或 `AddShader`。省略参数时，吸收和散射的各通道均为 1，发光为 0，相函数为各向同性 HG。五种分布的参数见下节。前三个插口分别叫 `absorption`、`scatter` 和 `emission`，接受标量、向量、颜色或可折叠的连线。所有系数须有限。吸收与散射要求非负，比 Blender 的向量输入范围更窄。

- [编译](nodes/volume-coefficients.cc)参照 [Cycles 的三个系数](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/closure.h#L1255-L1308)，在积分前分别加权相加。各通道总消光 `σt = σa + σs`，发光 `E` 不再乘以密度。纯吸收可配合折射表面。带有散射或发光的节点只支持没有表面的封闭体积。
- 长度为 `L` 的均匀介质贡献为 `E × (1 − exp(−σt L)) / σt`。在 [解析积分](nodes/volume-integral.h) 中，零消光返回 `E × L`，光学厚度小于 0.001 时使用泰勒展开。相机首次从单个封闭体积出界时，光追从相机位置开始积分。多个未配对的出界事件无法完整恢复初始重叠关系。发光介质内的光追查询会检查远裁面外是否还有几何交点。若有，最多积分到原裁面。若射线直接离开场景，舍弃没有配对出口的发光尾段，以免轮廓漏交造成亮点。此检查无法区分缺少后盖的开放网格与其后方的其他网格，仍要求封闭边界。
- [光追](../tracer/trace-integrator.cc)在抽样自由程前对整段求期望，保留有符号的发光。参照 [Cycles 的终止区间](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/integrator/shade_volume.h#L1704-L1718)，有发光介质时，反弹达到上限后沿最后采样的方向累积体积光和消光。此时不再产生散射事件、表面或环境光照。阴影只计算消光。实时路径对合成发光逐通道取非负值，使用下节的中心视线近似。
- `--coefficient-depth 输出目录 cpu` 固定 512 SPP、关闭太阳光、依次输出 0、1、2 次反弹。对应的 Blender 审核参数是 `CPU --depth 输出目录`。整图 RGB 平均绝对误差须小于 0.003，每个中心区域的通道均值误差须小于 0.004。

### Volume Scatter

`VolumeScatter(color, density, anisotropy)` 返回可直接传给网格的材质。`VolumeScatterNode` 返回可复用和编辑的节点。输入接受常量或能折叠为常量的节点表达式。对嵌套的 `AddShader` 和 `MixShader`，`graph.Compile(root)` 会从叶子推断输出类型，编译期间仍校验全部分支。

| 第三个参数 | 光追中的方向分布 | 实时近似 |
| --- | --- | --- |
| `ScatterPhase::HenyeyGreenstein(g)` 或数值 `g` | Henyey–Greenstein | 同一 `g` |
| `ScatterPhase::Rayleigh()` | Rayleigh | 各向同性 |
| `ScatterPhase::Draine(g, alpha)` | 以二次项校正的 HG | 取 `g` |
| `ScatterPhase::FournierForand(ior, backscatter)` | 按相对折射率和后向散射率求解 | 各向同性 |
| `ScatterPhase::Mie(diameter)` | 以微米为单位，按粒径分四段拟合 HG 和 Draine 的混合 | 各向同性 |

```cpp
ShaderGraph graph;
const auto drops = graph.VolumeScatterNode(Color{1.f, 1.f, 1.f}, 0.6f, ScatterPhase::Mie(20.f));
const auto air = graph.VolumeScatterNode(Color{0.3f, 0.5f, 1.f}, 0.2f, ScatterPhase::Rayleigh());
box->SetMaterial(graph.Compile(graph.MixShader(air, drops, 0.4f)));

graph.Set(drops, "diameter", 2.5f);
box->SetMaterial(graph.Compile());
```

- [编译器](nodes/volume-coefficients.cc)按通道计算散射系数 `σs = max(color, 0) × max(density, 0)`。总消光为 `σa + σs`。可通过 `graph.Set(drops, "phase", std::string{"DRAINE"})` 切换模式。编辑器保留隐藏插口的值和连线，发布时仅计算当前模式的有效输入。散射和表面同时连接、散射系数随位置变化时会报错。
- 编译时合并相同分布的分支，预计算各分支的平均 RGB 散射强度占比。单个 HG 直接使用基础记录，多分支才追加列表。相同发布对象的多个实例共享这份列表。参考 Blender 5.1.2 的 [散射闭包](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/closure.h#L1138-L1251)、[相函数](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/closure/volume_util.h) 和 [混合密度](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/integrator/volume_shader.h#L190-L212)。
- [光追](../tracer/trace-medium.cc)把三个颜色通道的指数分布等权混合。每个区间的散射与逃逸使用同一个分层样本，按混合概率补偿光谱吞吐量。直接光和续射的多重重要性采样都使用全部分支的加权角度密度，只有生成续射方向时才抽选分支。零反弹仍计算首次散射的直接光。空边界不消耗反弹次数。多个独立散射物体在空间上重叠时仍用加权 HG 近似，单独的吸收外壳不改变方向分布。相机位于介质内部时，从首次未配对的出界命中推断起始介质。
- [实时渲染](forward/volume-scatter.cc)沿变换后包围盒的中心视线估算单次散射，先乘入透射率再累加散射光，保持目标 Alpha。方向光默认沿视线解析积分。局部光用四点求积，矩形光取中心方向并按投影面积估算。实时 Mix Shader 按闭包权重累计各向异性，光追保留散射分支的方向分布。与 EEVEE 默认设置一致，介质自阴影默认关闭。`scene.volume_shadows_enabled_ = true` 计入同一包围盒到光源的衰减。未实现逐像素体素积分、外部遮挡物投射的体积阴影和多重散射。曲面边缘和部分遮挡会有偏差。
- [测试](../../../benchmark/nerion-render/volume-scatter-audit.py)从实际发布的图、相机和几何重建 Blender 场景。`verify.py --volume-scatter-audit` 后接后端名，依次测试 HG、多相、独立体积系数、Principled Volume 四组各 18 个场景单元。光追比较 160 × 90、一次反弹的线性浮点图，第一组使用 128 SPP，其余三组使用 256 SPP 和斜向光。实时比较 1280 × 720 的线性 RGBA8 与量化后的 EEVEE 参考图，原始 EXR 单独保留。`scattering.json` 同时记录整图误差、18 个区域均值、Alpha 和严格超差像素数。`energyPassed` 只表示区域和整图平均误差通过阈值，逐像素判定保存在 `strictPassed`。较大光追测试使用 `--scatter-benchmark 输出目录 metal-rt 128`、`--phase-benchmark 输出目录 metal-rt 128`、`--coefficient-benchmark 输出目录 metal-rt 128` 或 `--principled-volume-benchmark 输出目录 metal-rt 128`，生成 640 × 360 的原始帧、场景包和五次预热后耗时，可由 `compare.py` 对照同设备 Cycles。

Blender 5.1.2 在同一材质中使用三个体积闭包时可能提示 `Maximum number of closures exceeded: 96 > 64`。为检查参考图，[独立对照](../../../benchmark/nerion-render/volume-phase-control.py)在 Blender 中把吸收系数并入第一个散射分支，保留两个分支的相函数和总消光，再对比两次渲染的线性浮点结果。该改写只用于验证 Blender 输出。实际计时使用原始图。

性能复核使用同一台设备的五次预热后中位耗时。先用测试程序分别生成 128、256、512、640 和 768 SPP 的目录。用 Blender 后台运行 [compare.py](../../../benchmark/nerion-render/compare.py)，传入 128 SPP 目录和 `METALRT`。再通过 Blender 运行 [volume-scatter-quality.py](../../../benchmark/nerion-render/volume-scatter-quality.py)，依次传入参考图目录、128 SPP 目录、参考采样数 1024 和其余目录。对 Principled Volume 的六列场景，在参数最前面加 `--principled`，同时检查零散射列的发光上限和低温负蓝通道。脚本检查输入几何和节点图一致，使用另一个随机种子生成高采样参考。只有全图线性 RGB 的 MAE、RMSE 和 Alpha 最大误差均未超过 Cycles 才会标记为达到参考误差。若要复核临界结果，在参数最前面加 `--control-seed 1729` 并使用新的参考图目录。此时报告写入该目录，原始计时和首次对比保持不变。

### 玻璃

[Glass BSDF](../shader/material-nodes.cc) 使用颜色、粗糙度、折射率和法线四个输入。参数可以接常量或节点。参考 [Blender 5.1.2 的节点声明](https://github.com/blender/blender/blob/v5.1.2/source/blender/nodes/shader/nodes/node_shader_bsdf_glass.cc) 和 [GPU 分布选择](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_glass.glsl)。独立玻璃节点尚未实现薄膜厚度与薄膜折射率。

- [材质编译](material.cc)与纯折射共用参数绑定。程序、浮点纹理和常量在各自的通道组合，最后再限定物理范围。折射率可以低于 1。同一 UV 同时连接平面棋盘和独立的折射率渐变时，编译器同时保留采样坐标和命中点寄存器。一个分支用 2 × 2 纹理，另一个在着色点求值。两者共用坐标不会触发整张渐变贴图烘焙。
- [路径采样和直接光](../tracer/trace-bsdf.cc)参考 [Cycles 微表面模型](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/closure/bsdf_microfacet.h)。先采可见微表面法线，再按介电 Fresnel 概率选反射或透射。两侧的密度分别包含分支概率和方向变换的雅可比。Beckmann 斜率拒绝采样使用独立随机数。全反射保留玻璃的颜色。仅多次散射 GGX 使用 [双向能量补偿](../tracer/trace-ggx.cc)。
- 实时参考 [EEVEE 的积分](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_lut_comp.glsl) 和 [纹理寻址](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_utility_tx_lib.glsl)。[独立生成器](../../../benchmark/nerion-render/glass-grid.cc)每格积分 262144 个样本，生成 16 个 64 × 64 的粗糙度切片。RGB 存内侧的两项反射和一项透射，A 存外侧透射。内侧以临界角为中心映射入射余弦，外侧复用原反射表。折射率等于 1 时直接透射。运行时只对相邻两层插值。离线目标 `nerion_render_glass_grid` 接受一个输出文件路径，不参与常规构建。
- 在隔离构建目录运行 `python3 benchmark/nerion-render/verify.py --blender "$BLENDER" --glass-audit cpu --glass-audit metal --raster metal` 可分别检查正面光、背面光、斜面背光、三分支组合和共享 UV 的组合。前三个图集各有 64 个材质，光追对照为 128 SPP、零反弹的直接光。实时保留默认和高精度法线对照。主测试保留阴影和平滑法线。通过几何检查的图集另列三组诊断，分别关闭阴影、换用几何法线并关闭阴影、换用几何法线并保留阴影。报告统计阴影变化的像素中有多少落在共用三角形边上。诊断数据不参与主测试判定。动画测试正放与倒放各 24 帧，对照两组独立常量并检查快照和 PSO 计数。
- 第四个图集每个种子包含两个不同分布的玻璃节点和一个光泽或漫反射节点，交换混合与相加的顺序。每个种子在四个斜面上重复，合计 64 × 4 个样例。用 `--glass-live metal --glass-live dawn --live-runs 3` 等选项测 720p 动画，偶数轮交换后端顺序。每轮独立判定帧预算，报告同时给出所有帧合并计算的 P95。12 帧预热后，前 60 个种子按顺序和倒序各渲染一次。每帧重新建图、旋转平面、绘制并同步读回，计时之外核对 2304 个 RGBA 像素和管线构建次数。实时测试使用前后两盏平行光和单采样，逐像素 Blender 对照改用一盏正面光。
- 第五个图集用 64 个种子各渲染四个角度。同一个棋盘同时驱动玻璃颜色、折射率和 Glossy 粗糙度。两个玻璃分支和一个 Glossy 分支共用 UV、Light Path、Fresnel 或 Layer Weight。用 `--glass-shared-live metal --glass-shared-live dawn --live-runs 3` 独立回放这组材质。动画时序、像素采样和管线计数与第四组一致。实际通过条件为每轮平均帧率和 P95 帧时都达到指定目标。
- [实时渲染的组合材质](surface-closure.cc)只在发布快照时折叠相机已知的光路标志和深度。权重、颜色、发光和光学通道共享这一步。射线长度、几何与方向仍逐着色点读取。含待绑定对象属性的通道保留原指令。光追仍使用完整的光路计算。
- `nerion_render_tests --glass-check` 检查法向入射的分支概率、方向密度、可见斜率分布、全反射和合图后的纹理大小。白色环境下以 128 SPP 渲染一跳反射或透射，和独立斜率积分比较。常量全景保留原始线性值，无需卷积和方向重要性表。任何颜色分量不同的全景仍走方向采样。

### 纯折射

[Refraction BSDF](../shader/material-nodes.cc) 采用 [Blender 5.1.2 的插口和默认分布](https://github.com/blender/blender/blob/v5.1.2/source/blender/nodes/shader/nodes/node_shader_bsdf_refraction.cc)。`RefractionNode` 返回可编辑的节点，`Refraction` 直接发布材质。分布、折射率和粗糙度随当前图发布，不需要预先列出材质变体。

- [光追](../tracer/trace-bsdf.cc)参考 [Cycles 的闭包构建](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/closure.h#L745-L776)和[微表面密度与采样](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/closure/bsdf_microfacet.h)。折射率下限为 0.00001，背面取倒数。每次穿过界面乘一次颜色。纯折射没有反射分量，发生全反射时该分支贡献为零。Beckmann 采样用投影高斯斜率与单侧分布的混合提议，最多重试 16 次，耗尽时丢弃样本。随机数序列与 Cycles 有差异。
- [直接光求值](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/closure/bsdf_microfacet.h#L615-L674)使用折射雅可比的绝对值，覆盖整个背面着色半球。沿折射方向采样时仍会检查几何法线和着色法线。这两个方向范围有差别。以粗糙度 0.72、折射率 1.45、垂直观察为例，GGX 对整个半球的直接响应积分约为 1.05738。该行为与 Cycles 对照保留，不能假定积分上限恒为 1。
- 实时参考 [EEVEE 的折射闭包选择](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_nodetree_lib.glsl#L121-L130)、[参数编码](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_gbuffer_lib.glsl#L573-L585)和[透射粗糙度](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_bxdf_microfacet_lib.glsl#L318-L325)。漫反射和折射竞争同一个直射光采样槽。选中纯折射时，恢复槽的总权重后按两次穿过界面计算着色。管线选择检查整组材质中是否有透射分支。
- 纯折射的粗糙度和折射率可以连接不同的节点。独立的 UV 算术链在着色点求值，能随相机、光线路径等输入变化的表达式交给着色程序。纯折射不使用金属度，所以复用该槽传递折射率。参数贴图的 G 通道存粗糙度，B 通道存折射率，未绑定的通道填 1。求出贴图和程序的乘积后才限制折射率下界，保留大于 1 的值。
- 两路参数由同一张平面棋盘驱动时，[材质编译器](material.cc)分别计算两个格子的表达式，保留有符号中间值。2 × 2 的 RGBA16F 纹素占 32 字节，沿用原 UV 变换、重复寻址和最近邻采样。若两路使用独立棋盘或另有空间输入，就不能共用这两个值，需要按各自的绑定规则处理。常规烘焙的精度受 `SetBakeSize` 限制。
- 实时纯折射的点光、聚光和平行光参考 [EEVEE 的粗糙折射方向](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_bxdf_microfacet_lib.glsl#L413-L434)及[球形厚度模型](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_thickness_lib.glsl#L22-L34)。每个片元计算一次第二个交点的出射法线和切线。对[法线编码](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_gbuffer_lib.glsl#L150-L176)保留精确的极点，其他方向经过双通道 16 位量化。沿用已有 [LTC](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_ltc_lib.glsl#L204-L317) 矩阵表，以 8 位小数权重插值并模拟半精度中间结果，无需增加纹理或管线变体。
- 当前对照使用平行光和默认厚度。有限面积光源、间接环境光和随屏幕位置变化的厚度仍需单独验证。光追设备对粗糙度贴图与法线组合仍有限制。

### Principled 的部分透射

参考 [Cycles 对 Principled 的分层顺序](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/closure.h)和[微表面多次散射补偿](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/closure/bsdf_microfacet.h)。命中点算出的金属度为 `m`，透射权重为 `t`。金属占 `m`，玻璃占 `(1-m)t`，其余介质反射和漫反射占 `(1-m)(1-t)`。[光追](../tracer/trace-surface.cc)先选取玻璃事件，在剩余的反射分支内将金属度归一化，避免重复衰减。

玻璃层使用实际折射率、各向同性粗糙度和独立的 GGX 能量补偿。每次穿过实体界面使用基色的平方根。改变高光等级只作用于剩下的介质反射层。[设备上传](../tracer/trace-device-attributes.cc)保留原来的五行材质记录，粗糙漫反射和透射共存时把漫反射粗糙度存入扩展属性，介质仍能使用完整的 RGB 吸收系数。

实时直射光中，部分透射与漫反射共用一个抽样槽。普通 Principled 和混合图使用相同的像素采样序列，按透射、漫反射的顺序更新槽。不同屏幕位置可能选中不同分支，因此跨位置的常量对照另查响应范围，逐像素比较仍使用相同位置的 Blender 输出。

### 漫透射

[Translucent BSDF 的光追响应](../tracer/trace-bsdf.cc)遵循 [Cycles 的漫透射采样](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/closure/bsdf_diffuse.h)。采样轴取着色法线的反向，拒绝落到几何法线正面的样本。反向余弦除以 π 同时给出方向概率密度和单位反照率下的响应。光路同时带漫射和透射标志，仅增加透射深度，不切换介质。接收端通过 [SVM](material.cc) 指定颜色和可选法线。

实时使用 [EEVEE 球形厚度近似](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_light_eval_lib.glsl#L155-L194)。点光、聚光和平行光从整球接收，按两次朗伯散射计算。在 [最终合成](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_deferred_combine_frag.glsl#L97-L105)时，先量化选中分支的加权颜色，再将其平方。与折射玻璃分开处理，漫透射不申请背景折射缓冲。直接光测试覆盖 EEVEE 的默认厚度，尚未核对可变厚度、间接光和所有阴影组合。

### 实时材质的单采样

[DX12](../adapter/backend/d3d12/shader/lighting.h)、[Vulkan](../adapter/backend/vulkan/shader/lit-shading.h)、[Metal](../adapter/backend/metal/shader/lit-shading.h)、[GLES](../adapter/backend/gles/shader/lit-shading.h) 和 [WebGPU](../adapter/backend/webgpu/shader/forward.wgsl) 共用同一份分支顺序。SVM 先汇总共享子图的权重，再按输入从左至右发布每个叶节点。两个有颜色的漫反射分支即使粗糙度相同，也要独立参与抽样。

对于平行光、点光和聚光灯，漫反射、玻璃透射与纯折射共用一个槽，漫透射独立选择，光泽反射依次进入两个槽。槽内按图权重与颜色绝对值均值的乘积抽样。保留选中分支的色度和对应法线、粗糙度下的入射光，按槽的总权重恢复能量。发光单独累加，合成之后再处理雾和覆盖率。环境光和面光源仍逐分支加权。当前固定使用第一帧的抽样偏移，尚未实现 EEVEE 的逐帧随机序列及时间累积。算法参考 Blender 5.1.2 的[散射分支选择](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_nodetree_closures_lib.glsl)、[槽位分配](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_nodetree_lib.glsl)和[采样序列](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/eevee_sampling.cc)。

[只读查找表](forward/closure-lookup.cc)把 GGX 三项反射系数和 [Christoph Peters 的 CC0 蓝噪声](https://github.com/Calinou/free-blue-noise-textures/blob/master/64_64/LDR_RGBA_0.png) 放在 64 × 1088 RGBA16F 纹理的首个 64 × 64 区域。该区域的 RGB 按粗糙度和视角双线性采样，Alpha 用左下角为原点的整数像素坐标读取。后续 16 个区域存玻璃系数，增加 512 KiB。DX12 复用分支和玻璃材质空闲的 t17，WebGPU 使用一张只读纹理。材质权重、分支数和遮罩不进入 PSO 键。

[离线生成器](../../../benchmark/nerion-render/forward-ggx.py)按[有界可见法线分布](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_bxdf_microfacet_lib.glsl)和[反射积分](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_lut_comp.glsl)独立计算每个格点。多分支、玻璃和 WebGPU 单表面使用完整网格，其余后端的其他单表面使用按双线性重建误差拟合的 32×32 网格，便于和透射表一起放入 16 KiB 的统一缓冲区。在仓库根目录使用安装 NumPy 的 Python 重新生成两份表。

```sh
python3 benchmark/nerion-render/forward-ggx.py \
  components/nerion-render/scene/ibl/forward-ggx.inc \
  --layered components/nerion-render/svm/forward/closure-ggx.inc
```

### 实时分支表

[DX12](../adapter/backend/d3d12/shader/closure-program.h)、[Vulkan](../adapter/backend/vulkan/shader/closure-program.h)、[GLES](../adapter/backend/gles/shader/closure-program.h) 与 [WebGPU](../adapter/backend/webgpu/shader/forward.wgsl) 分别实现自己的着色器。CPU 端在提交前把分支、通道程序和纹理视图编为一组四分量记录。动态表的布局独立于图的节点编号。固定的材质参数块用两个保留值区分分支列表和单表面程序。

- 第一行记录分支数。接下来的每一行记录常量权重、权重程序起点、指令数和表面起点。程序内的 `MASK` 操作数会重定位到对应的纹理视图。
- 表面记录保存底色、发光、粗糙度、金属度、法线参数、纹理引用和镜面响应。响应地址用 1 起算，0 表示没有响应，负号表示先读取两行光学参数。
- 每个通道占三行。指令偏移量相对于**该通道的首行**，因此发光、粗糙度和金属度分别从通道区的第 3、6、9 行起算，首行编号为 0。
- 指令纹理按每个浮点数四个字节保存，每行最多 1024 条记录。着色器用整数坐标取值，不经过 sRGB 转换和插值。同一材质快照只创建一次绑定。图集保留各自的 UV 变换和采样边界，页数、格式和尺寸限制见[模块文档](../README.md)。
- [GLES 上传](../adapter/backend/gles/device.cc)把每 16 字节的专用指令存储直接解释为一个 `RGBA32F` 纹素。[片元解释器](../adapter/backend/gles/shader/closure-program.h)每条记录只需一次 `texelFetch`。使用最近邻、零级采样，不要求浮点附件或浮点线性过滤。普通材质纹理仍保留原有格式与采样设置。

参考 Blender 5.1.2 的 [Cycles 光路插口](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/light_path.h)、[路径事件与计数](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/integrator/path_state.h)和 [EEVEE 光路节点](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_light_path.glsl)。发光面直接采样与反向概率密度同时参照 [Cycles 三角形光源](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/light/triangle.h)。[本库实现](../tracer/trace-emitters.cc)对近处的大三角形按立体角采样，对远处和退化投影按面积采样，两者在多重重要性采样时使用相同的切换条件。

### 验证范围

[组合测试](../../../benchmark/nerion-render/node-audit.cc)按算子目录枚举 41 个 Math 和 30 个 Vector Math 操作，并混用多输出、共享分支、三输入算子、色带和发光。与 Blender 的比较读取原始节点图和场景。完整测试命令和未覆盖的图类型见[模块文档](../README.md)。

实现参考 Blender 5.1.2 的 [Cycles SVM](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/scene/svm.cpp) 和 [GPU codegen](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/intern/gpu_codegen.cc)。本库有自己的节点接口和指令格式，不加载 Blender 代码或字节码。
