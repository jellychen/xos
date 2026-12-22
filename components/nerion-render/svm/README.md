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

每个材质输出最多 512 条指令，同时最多保留 16 个中间值。标量信号广播到三个通道。独立的 RGB 表达式共享指令流，最后一条 `RGB` 指令把三个操作数交给着色器。三个源操作数都读取完后才能复用寄存器。

| 每行 16 字节 | 内容 |
| --- | --- |
| X 的第 0 至 5 位 | [操作号](opcode.h) |
| X 的第 6 至 8 位 | 分别标记 Y、Z、W 是否引用寄存器 |
| X 的第 9 位 | 输出限幅到 0 至 1 |
| X 的第 10 至 13 位 | 目的寄存器 |
| Y、Z、W | 字面值或源寄存器编号 |

X 是可精确表示的浮点整数。管线缓存键包含全部控制位、输入寄存器和输出位置。材质数值留在参数缓冲区。光追内核和 WebGPU 前向解释器随各自渲染管线编译。Metal 为编辑期间的新布局最多编译 4 个单层专用 PSO，并在缓存内预留一个共享解释器位置。容量为 2 时最多专用化一次，容量为 1 时直接使用解释器。单批绘制出现超过 4 种程序布局时，未命中专用管线的绘制也会使用解释器。已驻留的专用管线保持可复用，完整清空缓存会重置专用化计数。程序编译时记录布局哈希，命中后仍按通道比较指令与寄存器以排除碰撞。两个 Metal 路径使用相同的算子定义。前向程序在编译时将光程衰减折叠为输入强度。

### 光路和组合材质

`LIGHT_PATH` 使用第一个操作数选择插口，只对实际读取的输出生成指令。前八个输出读取事件标志，随后是线段长度和各项深度。透明穿越保留原事件，只增加透明深度。透射可能同时具有光泽和奇异标志，只增加透射和总深度。直接采样发光面时，总深度加一，不修改继续追踪的路径状态。前向主视图只提供相机事件和眼距。

发布混合材质时，[分支权重编译](surface-closure.cc)保留光追的原始程序，在实时版本中把主相机能确定的事件标志和光路深度替换为数值。寄存器中的值可能变成常量，也可能继续引用片元计算。原来的 `Is Camera Ray × 0.25` 在实时绘制时直接上传 0.25，接上 `Ray Length` 后距离仍由片元计算。光追继续按每次命中的实际射线事件求值。替换参数或连线后按新快照重新判断，无需提前登记图形结构。

`MixShader` 和 `AddShader` 直接复用上游表达式的三个色彩分量。发光强度在分支内与颜色相乘，两条分支共用的采样器可以移到加权之后。仅在最终表面发布时分配寄存器、去除无用行和检查指令上限。不同粗糙度、法线和贴图可保留在各自的分支。编译器按逆拓扑顺序从输出传播权重，同一子图等所有上游贡献到齐后再拆分，最终生成只读的 `ClosureSet`。每个权重程序最多 512 条指令，16 个同时存活的中间值。分支数不占用固定的寄存器槽。

[CPU 积分器](../tracer/trace-integrator.cc)与 [Metal](../tracer/backend/apple/shader/path-trace.metal)、[Vulkan](../tracer/backend/vulkan/shader/path-transport.glsl)、[DX12](../tracer/backend/windows/shader/path-trace.hlsl)、[CUDA](../tracer/backend/cuda/shader/path-trace.cu)、[WebGPU](../tracer/backend/webassembly/shader/path-trace.wgsl) 光追内核按平均颜色与图权重选择散射分支，并将选中的区间重映射至单位区间。黑色 Principled 基底仍保留最小采样权重，以覆盖介质反射。连续散射方向用所有分支加权求和，采样密度按选择概率求和。离散事件单独使用图权重除以选择概率。参考 [Cycles 的共享分支处理](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/scene/shader_graph.cpp)、[分支权重](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/closure/alloc.h)与[散射采样](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/integrator/surface_shader.h)。

### 金属反射

[金属节点](../shader/material-nodes.cc)参考 [Blender 的插口定义](https://github.com/blender/blender/blob/v5.1.2/source/blender/nodes/shader/nodes/node_shader_bsdf_metallic.cc)和 [Cycles SVM](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/closure.h#L567-L666)。`F82` 与金属度为 1 的 Principled 共用 GGX 反射。边缘色乘在余弦 1/7 处的 Schlick 反射值上。复折射率模式保留三通道折射率和消光系数。

- [光追](conductor.h)分别计算垂直与平行偏振的平均反射率，按实际微表面入射角求值。多次散射补偿使用正入射与余弦 1/7 两点拟合得到的半球积分，参考 [Cycles 导体反射](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/closure/bsdf_util.h#L310-L330)。GPU 沿用五行材质记录，介质强度 0 到 65534 保留原语义，65535 选择纯导体。此时镜面与吸收字段保存折射率和消光系数，在光照求值前解包。
- [实时](material.cc)参考 [EEVEE 的金属节点](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_metallic.glsl)与 [F82 查表](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_nodetree_lib.glsl#L426-L453)，用复折射率近似计算两个角度的颜色。反射颜色查表保留原粗糙度，直接光积分使用 [G-buffer 中的反射粗糙度](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_gbuffer_lib.glsl#L562-L571)的 10 位精度。
- 当前支持 GGX 与多次散射 GGX。复折射率分量需可折叠为常量。GPU 光追尚不支持贴图边缘色。Beckmann、自定义切线和薄膜插口也尚未接入。
- 金属和 Principled 的 `anisotropy` 与 Glossy 的 `stretch` 采用不同的轴宽规则。运行时修改标量或旋转后重新发布图即可。CPU 和 GPU 光追根据生成坐标建立切线，实时图材质保留 EEVEE 的标量粗糙度。场景中的 glTF 材质独立使用模型切线。
- `--metallic-audit` 覆盖直接光、材质混合和棋盘输入。`--anisotropy` 逐像素对照旋转、正负拉伸、混合及快照恢复。实时测试在创建渲染器之后搭建金属节点图，再交替修改方向参数并恢复之前的快照，检查图像与 PSO 构建次数。

### Toon BSDF

[节点声明](../shader/material-nodes.cc)采用 [Blender 5.1.2 的默认值](https://github.com/blender/blender/blob/v5.1.2/source/blender/nodes/shader/nodes/node_shader_bsdf_toon.cc)。输入为颜色、范围、柔边和可选法线，输出可以接到混合、相加和节点组。原图保留所有输入和模式，编译时按渲染路径区分。

- [实时编译](material.cc)参考 [EEVEE 的 Toon 着色器](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_toon.glsl)，仅将颜色和法线交给漫反射分支。范围和柔边不占用实时材质的贴图槽，模式也不进入管线缓存键。
- [光追编译](../tracer/trace-device-scene.cc)用模型编号 8 和 9 区分以法线和镜面反射方向为轴的圆锥。范围和柔边复用材质现有的两个标量通道，支持常量、纹理和程序输入。交点处先求值，再把中心区域半角、衰减宽度和球冠高度写入该闭包空闲的镜面颜色通道。每个表面仍使用五个四分量向量。
- [方向采样和求值](../tracer/trace-bsdf.cc)参考 [Cycles 的 Toon BSDF](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/closure/bsdf_toon.h)。中心区域半角为 `a`，柔边宽度为 `b`，采样半角为 `min(a + b, π/2)`。使用半角公式计算球冠高度，避免窄锥的浮点相减损失。对球冠的立体角均匀采样，在柔边区线性降低贡献。直接光和反弹共用同一个概率密度，越过几何表面的方向被拒绝。
- [测试](../../../benchmark/nerion-render/render-tests.cc)分别核对两个轴向的抽样分布和白色环境下的一次反弹。当 `0 < b` 且 `a + b ≤ π/2` 时，正视白色表面的理论平均响应为 `(1 - (sin(a + b) - sin(a)) / b) / (1 - cos(a + b))`。这个统计检查与逐像素 Blender 对照分开报告。
- [WebGPU 的直接光](../adapter/backend/webgpu/shader/forward.wgsl)在每个光源上应用可见性，混合闭包共用几何法线。前四个光源的可见性在同一片元内复用，其余光源按需计算。材质分支仍能独立使用法线贴图，环境光和自发光独立累加。
- 过滤参考 [EEVEE 的锥形偏移](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_shadow_tracing_lib.glsl#L309-L330)和[法线偏移](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_shadow_tracing_lib.glsl#L384-L405)。深度保存在固定图集中，按投影计算接收点处的世界空间纹素半径，普通模式取 5 个圆盘样本，高质量模式取 12 个。当前没有实现 EEVEE 的虚拟阴影页和完整的阴影射线步进，接触边缘仍有差异。
- Toon 对照保留默认方向光阴影范围，另测覆盖整个倾斜网格的投影。每组关闭屏幕空间间接光、反射和环境遮蔽，所有面板边缘都参与逐像素比较。

### 纯折射

[Refraction BSDF](../shader/material-nodes.cc) 采用 [Blender 5.1.2 的插口和默认分布](https://github.com/blender/blender/blob/v5.1.2/source/blender/nodes/shader/nodes/node_shader_bsdf_refraction.cc)。`RefractionNode` 返回可编辑的节点，`Refraction` 直接发布材质。分布、折射率和粗糙度随当前图发布，不需要预先列出材质变体。

- [光追](../tracer/trace-bsdf.cc)参考 [Cycles 的闭包构建](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/closure.h#L745-L776)和[微表面密度与采样](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/closure/bsdf_microfacet.h)。折射率下限为 0.00001，背面取倒数。每次穿过界面乘一次颜色。纯折射没有反射分量，发生全反射时该分支贡献为零。Beckmann 采样用投影高斯斜率与单侧分布的混合提议，最多重试 16 次，耗尽时丢弃样本。随机数序列与 Cycles 有差异。
- [直接光求值](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/closure/bsdf_microfacet.h#L615-L674)使用折射雅可比的绝对值，覆盖整个背面着色半球。沿折射方向采样时仍会检查几何法线和着色法线。这两个方向范围有差别。以粗糙度 0.72、折射率 1.45、垂直观察为例，GGX 对整个半球的直接响应积分约为 1.05738。该行为与 Cycles 对照保留，不能假定积分上限恒为 1。
- 实时参考 [EEVEE 的折射闭包选择](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_nodetree_lib.glsl#L121-L130)、[参数编码](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_gbuffer_lib.glsl#L573-L585)和[透射粗糙度](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_bxdf_microfacet_lib.glsl#L318-L325)。漫反射和折射竞争同一个直射光采样槽。选中纯折射时，恢复槽的总权重后按两次穿过界面计算着色。管线选择检查整组材质中是否有透射分支。
- 折射率目前需要在发布时化为常量。支持连接颜色贴图和光线路径驱动的粗糙度。光追设备对贴图粗糙度和法线组合仍有限制。实时厚度近似尚未还原 EEVEE 斜视角下的第二个交点与出射法线。

### 漫透射

[Translucent BSDF 的光追响应](../tracer/trace-bsdf.cc)遵循 [Cycles 的漫透射采样](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/closure/bsdf_diffuse.h)。采样轴取着色法线的反向，拒绝落到几何法线正面的样本。反向余弦除以 π 同时给出方向概率密度和单位反照率下的响应。光路同时带漫射和透射标志，仅增加透射深度，不切换介质。接收端通过 [SVM](material.cc) 指定颜色和可选法线。

实时使用 [EEVEE 球形厚度近似](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_light_eval_lib.glsl#L155-L194)。点光、聚光和平行光从整球接收，按两次朗伯散射计算。在 [最终合成](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_deferred_combine_frag.glsl#L97-L105)时，先量化选中分支的加权颜色，再将其平方。与折射玻璃分开处理，漫透射不申请背景折射缓冲。直接光测试覆盖 EEVEE 的默认厚度，尚未核对可变厚度、间接光和所有阴影组合。

### 实时材质的单采样

[DX12](../adapter/backend/d3d12/shader/lighting.h)、[Vulkan](../adapter/backend/vulkan/shader/lit-shading.h)、[Metal](../adapter/backend/metal/shader/lit-shading.h)、[GLES](../adapter/backend/gles/shader/lit-shading.h) 和 [WebGPU](../adapter/backend/webgpu/shader/forward.wgsl) 共用同一份分支顺序。SVM 先汇总共享子图的权重，再按输入从左至右发布每个叶节点。两个有颜色的漫反射分支即使粗糙度相同，也要独立参与抽样。

对于平行光、点光和聚光灯，漫反射、玻璃透射与纯折射共用一个槽，漫透射独立选择，光泽反射依次进入两个槽。槽内按图权重与颜色绝对值均值的乘积抽样。保留选中分支的色度和对应法线、粗糙度下的入射光，按槽的总权重恢复能量。发光单独累加，合成之后再处理雾和覆盖率。环境光和面光源仍逐分支加权。当前固定使用第一帧的抽样偏移，尚未实现 EEVEE 的逐帧随机序列及时间累积。算法参考 Blender 5.1.2 的[散射分支选择](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_nodetree_closures_lib.glsl)、[槽位分配](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_nodetree_lib.glsl)和[采样序列](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/eevee_sampling.cc)。

[只读查找表](forward/closure-lookup.cc)把 GGX 三项反射系数和 [Christoph Peters 的 CC0 蓝噪声](https://github.com/Calinou/free-blue-noise-textures/blob/master/64_64/LDR_RGBA_0.png) 合在一张 64×64 RGBA16F 纹理内。RGB 按粗糙度和视角双线性采样，Alpha 用左下角为原点的整数像素坐标读取。DX12 复用分支材质空闲的 t17，WebGPU 把相同的 32 KiB 数据追加到光学表缓冲区。材质权重、分支数和遮罩不进入 PSO 键。

[离线生成器](../../../benchmark/nerion-render/forward-ggx.py)按[有界可见法线分布](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_bxdf_microfacet_lib.glsl)和[反射积分](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_lut_comp.glsl)独立计算每个格点。多分支和 WebGPU 单表面使用完整网格，其余后端单表面使用按双线性重建误差拟合的 32×32 网格，便于和透射表一起放入 16 KiB 的统一缓冲区。在仓库根目录使用安装 NumPy 的 Python 重新生成两份表。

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
