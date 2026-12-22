# Nerion Render

C++20 渲染库，命名空间为 `XOS::Nerion`，入口为 [render.h](render.h)。同一份场景、网格和材质可交给实时渲染器和路径追踪器。场景树采用右手系，Y 向上，相机局部视线沿负 Z。变换可使用 GLM 向量。

此目录独立构建，保留了原模块的命名空间和部分实现。应用选择链接 `nerion-render` 或旧模块中的一个，避免同名符号冲突。项目仍使用仓库的 `common` 和第三方库。Blender 仅参与外部对照测试。

## 用同一个视口检查模型和材质

原生离屏入口 [ViewportRenderer](viewport-renderer.h) 默认实时渲染，首次使用光栅化时才创建设备。所有模式都返回自上而下、预乘透明度的 RGBA8 显示图。调用会等待帧完成，持续呈现到窗口可使用下文的 `RealtimeRenderer`。

```cpp
using namespace XOS::Nerion;

Scene scene;
PerspectiveCamera camera{40.f, 16.f / 9};
camera.position_.Set(0, 0, 4);
scene.CreateChild<DirectionalLight>()->position_.Set(-2, 3, 4);

ShaderGraph graph;
auto rim = graph.Facing();
auto weight = graph.Sum(graph.Multiply(rim, rim), graph.Fresnel());
auto blue = graph.Mix({0.025f, 0.21f, 0.55f}, {0.29f, 0.99f, 0.8f}, weight);
auto ball = scene.CreateChild<Mesh>(
    std::make_shared<SphereGeometry>(), graph.Principled(blue, 0.3f));

ViewportRenderer renderer{1280, 720};
auto preview = renderer.Render(scene, camera);

renderer.SetWorkbench();
auto clay = renderer.Render(scene, camera);

renderer.SetMode(RenderMode::PATH_TRACING);
renderer.SetTraceBackend(TraceBackend::AUTO);
renderer.SetSampling(16, 4);
auto traced = renderer.Render(scene, camera);

renderer.SetMode(RenderMode::REALTIME);
graph.Set(rim, "blend", 0.7f);
ball->SetMaterial(graph.Compile());
auto edited = renderer.Render(scene, camera);
```

- 工作台使用独立视图覆盖材质，保留网格和场景原有的材质。调用 `SetWorkbench(WorkbenchStyle::NORMAL)` 查看法线，`SetWorkbench(WorkbenchStyle::WIREFRAME)` 查看三角形边。默认棚灯参考 [Blender Workbench 的光照计算](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/workbench/shaders/workbench_world_light_lib.glsl)，使用本库三灯配置预计算材质捕捉贴图。这里只提供几何检查视图，未实现选择、变换手柄或网格编辑。
- 光追默认使用 CPU，可按需选择设备。光追显示图采用曝光和电影曲线，实时显示图默认使用 sRGB 编码。严格对照应使用各自的线性输出。需要异步任务、取消、降噪配置或原始 HDR 缓冲时使用 `Renderer`。

### 用节点给整帧调色

[PostGraph](postprocess/post-graph.h) 有自己的节点池，`Image()` 代表当前像素的线性 RGB。应用在编辑后发布一次查找表。下面的效果可以接在上例后面。

```cpp
PostGraph fx;
auto warm = fx.nodes_.Mix(fx.Image(), {0.57f, 0.16f, 0.05f}, 0.16f);
renderer.SetColorGrade(fx.Compile(warm));
auto graded = renderer.Render(scene, camera);
renderer.SetColorGrade(nullptr);
```

实时和工作台调用 GPU 的三维查找表通道。光追在显示转换前采样同一份查找表，原始线性像素和透明度不变。默认表为 33³，输入域为 0 到 1，超出范围时会截断。HDR 可使用 `fx.Compile(warm, 65, 8.f)` 将上限改为 8。三线性插值会近似非线性函数。此接口仅支持逐像素颜色变换。深度、UV、邻域采样、BSDF 和光线信息不属于这个查找表的输入，空间效果由独立的后处理通道处理。

## 从一个材质开始

```cpp
using namespace XOS::Nerion;
ShaderGraph graph;
auto paint = graph.Principled({0.06f, 0.25f, 0.8f}, 0.3f, 0.1f);
```

前三个参数依次为线性 RGB、粗糙度、金属度。后两项默认是 0.5 和 0。可选的第四个参数接法线节点。数字或颜色都可以换成相应节点的输出。每个材质可以直接传给网格，图销毁后材质仍然有效。

```cpp
auto check = graph.Diffuse(graph.Checker({0, 0, 0}, {1, 1, 1}, 8));
auto copper = graph.Metallic({0.95f, 0.64f, 0.54f}, 0.28f);
auto blueGlass = graph.Glass({0.35f, 0.6f, 1}, 0.04f, 1.5f);
auto rim = graph.Emission(graph.Fresnel(1.5f));
auto noise = graph.Noise(5.f, 3.5f);
auto stone = graph.Principled(graph.Ramp(noise, {
    {0, {0.04f, 0.09f, 0.18f}},
    {1, {0.95f, 0.58f, 0.16f}}
}), noise);
```

`Principled`、`Metallic`、`Diffuse`、`Glossy`、`Glass`、`Refraction`、`Translucent` 和 `Emission` 会选中新的材质输出并返回快照。`Compile()` 重新发布当前输出。要单独编辑多个材质，可为每个材质创建一个图并共享节点池。

## 用同一张节点图设置天空和环境光

```cpp
using namespace XOS::Nerion;
Scene scene;
ShaderGraph graph;
auto texture = Texture::LoadHdr("studio.hdr");
auto panorama = graph.EnvironmentTexture(texture);
auto sky = graph.Background(panorama, 1.5f);
scene.background_environment_ = scene.environment_ = sky;
```

`Texture::LoadHdr` 读取 Radiance RGBE 或 Ultra HDR JPEG，返回未预过滤的原图。`texture` 是不可变的 `std::shared_ptr<const Texture>`，可用 `Texture::FromRgba16f` 提供线性 HDR 数据。首行朝 +Y，图像中心朝 +X，左右接缝朝 −X。只设置 `environment_` 可以保留独立的相机背景。纯色天空可直接写成 `graph.Background({0.15f, 0.25f, 0.5f}, 2.f)`，它保留浮点辐射度，省去天空绘制和卷积。

```cpp
graph.SetImage(panorama.first, nextTexture);
scene.background_environment_ = scene.environment_ = graph.CompileEnvironment();
```

`CompileEnvironment()` 重新发布上次成功的 Background，旧的场景快照仍然有效。修改无关的网格材质不会重新过滤天空。默认工作尺寸为 1024 × 512，可用 `CompileEnvironment(root, {2048, 1024})` 指定 Background 节点和尺寸。全景预过滤在发布阶段同步完成，移动相机和调整背景亮度无需重新发布。

- [Cycles 的环境投影](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/camera/projection.h)和 [EEVEE 的环境采样](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_tex_environment.glsl)用于验证等距柱状投影、镜面球、接缝和极点。可用 `graph.Set(panorama, "projection", "MIRROR_BALL")` 修改投影，插值选项为 `LINEAR`、`CLOSEST`、`CUBIC` 和 `SMART`。
- 世界图默认使用 Y 向上的方向，两条渲染路径共用预过滤资源。网格材质使用 Environment Texture 时需显式提供方向向量。缺失图像返回洋红色。当前世界图不支持依赖表面法线或命中信息的表达式。

### 分开控制相机天空和环境照明

```cpp
using namespace XOS::Nerion;
Scene scene;
ShaderGraph sky;
const auto panorama = sky.EnvironmentTexture(Texture::LoadHdr("studio.hdr"));
const auto studio = sky.BackgroundNode(panorama, 1.5f);
const auto blue = sky.BackgroundNode({0.15f, 0.25f, 0.5f});
const auto output = sky.WorldOutput(sky.MixShader(studio, blue, sky.LightPath()));
scene.SetWorld(sky.CompileWorld(output));

sky.Set(blue, "strength", 0.6f);
scene.SetWorld(sky.CompileWorld());
```

相机看到蓝色天空，物体的照明和反射来自棚拍全景图。`LightPath()` 默认输出 `Is Camera Ray`，相机取混合的第二路，环境照明取第一路。只改蓝色天空的强度时，预过滤的棚拍贴图可以继续使用。`scene.SetWorld({})` 同时移除两路环境，恢复场景底色。

`BackgroundNode` 返回可连接的节点，适合与 `AddShader`、`MixShader` 和节点组组合。`Background` 仍可直接生成单个环境。`CompileEnvironment` 对世界输出只返回相机背景。当前世界图支持 Surface 和相机可见性分流，体积和逐次反弹判断尚未实现。详见[世界图的编译和复用](svm/README.md#世界图的编译和复用)。

## 用一个节点控制发光随距离的变化

```cpp
using namespace XOS::Nerion;

ShaderGraph graph;
const auto power = graph.LightFalloff(0.125f, 4.f);
const auto linear = graph.Output(power, "linear");
auto panel = graph.Emission({1.f, 0.5f, 0.25f}, linear);
```

`graph.LightFalloff()` 的默认强度是 100，平滑参数是 0。`power` 直接取 `quadratic`，用 `graph.Output(power, "constant")` 可从同一个节点取第三个输出。更改 `graph.Set(power, "smooth", 2.f)` 后用 `mesh->SetMaterial(graph.Compile())` 发布新快照。已有材质保持不变。

- [Cycles 的距离补偿](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/light_path.h)使用当前光线段的长度 `d`。三个输出将强度分别乘以 `1`、`d` 和 `d²`。`smooth > 0` 时再乘以 `d² / (smooth + d²)`。这几个名字描述光源衰减经过补偿后的结果。直接看发光面时，`constant` 的输出可以大于 1。
- [相机光线](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/camera/camera.h)从近裁剪面开始计距。反弹后使用上一交点到当前交点的距离，显式采样发光面时使用接收点到光源的距离。远处的环境使用输入强度。[EEVEE 的实现](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_light_falloff.glsl)在三个输出上均保留输入强度。
- 发光颜色和强度可以同时使用视角或光程信号。编译器会把它们合并为同一组辐射亮度指令，复用上游计算。UV 变化的 Light Falloff 强度仍需直接连接到 `Emission.strength` 或 `Principled.emissionStrength`，此时平滑参数需为常量或统一参数。

## 运行时构建材质图

创建渲染器时无需提供材质清单或图结构。运行时可以新建节点池、重接输入、切换材质模式，或者给网格换上另一张图。每次编辑完成后调用 `Compile()` 发布快照。旧快照与编辑器分开持有，可以直接恢复。

```cpp
ShaderGraph editor;
auto metal = editor.MetallicNode({0.93f, 0.51f, 0.27f}, 0.36f, {0.88f, 0.52f, 0.39f});
auto first = editor.Compile(metal);
mesh->SetMaterial(first);

auto colors = editor.Checker({0.3f, 0.6f, 1}, {0.9f, 0.4f, 0.1f}, 8.f);
editor.Connect(colors, metal, "baseColor");
mesh->SetMaterial(editor.Compile());

editor.SetProperty(metal, "fresnelType", "PHYSICAL_CONDUCTOR");
editor.Set(metal, "ior", glm::vec3{0.27f, 0.68f, 1.32f});
editor.Set(metal, "extinction", glm::vec3{3.61f, 2.62f, 2.29f});
mesh->SetMaterial(editor.Compile());

editor.Set(colors, "scale", 16.f);
editor.SetProperty(metal, "fresnelType", "F82");
mesh->SetMaterial(editor.Compile());
mesh->SetMaterial(first);
```

`MetallicNode` 的第三个参数控制斜视时的边缘色。已知复折射率时，也可直接调用 `editor.ConductorNode(ior, extinction, roughness)`。F82 和复折射率各自保留输入，切换时只编译可见分支。上面的例子在复折射率模式下修改棋盘密度，恢复 F82 时新密度才生效。若粗糙度也连接了同一棋盘，修改会立刻影响下一次发布。

### 控制 Toon BSDF 的反射范围

单独使用时，调用 `mesh->SetMaterial(graph.Toon({0.7f, 0.3f, 0.1f}))` 即可。要混合两种反射或在运行时调节柔边，可以保留节点句柄。

```cpp
ShaderGraph graph;
const auto base = graph.ToonNode({0.7f, 0.3f, 0.1f}, 0.5f, 0.2f);
const auto highlight = graph.ToonNode({0.1f, 0.15f, 0.2f}, 0.25f, 0.05f, "GLOSSY");
const auto output = graph.AddShader(base, highlight);
mesh->SetMaterial(graph.Compile(output));

graph.Set(highlight, "smooth", 0.15f);
mesh->SetMaterial(graph.Compile());
```

`size` 和 `smooth` 都可以接标量节点，单位为 90° 的比例。光追中，`DIFFUSE` 围绕法线采样，`GLOSSY` 围绕镜面方向采样。实时渲染遵循 EEVEE 的 Toon 节点行为，两种模式都使用漫反射，只有颜色和法线会影响结果。详见 [Toon 的编译与采样](svm/README.md#toon-bsdf)。

### 运行时添加折射

如果只需要透射，直接用 `graph.Refraction(color, roughness, ior)`。需要同时反射和透射时用 `graph.Glass(...)`。下面的图可以在渲染器启动后创建，现有网格会在下一次渲染时读到新快照。

```cpp
ShaderGraph graph;
const auto pane = graph.RefractionNode({0.65f, 0.85f, 1.f}, 0.2f, 1.45f);
const auto first = graph.Compile(pane);
mesh->SetMaterial(first);

// Publish parameter edits together.
graph.Set(pane, "ior", 1.33f);
graph.SetProperty(pane, "distribution", "GGX");
mesh->SetMaterial(graph.Compile());

// Replace the output with a new branch, then restore the original snapshot.
const auto paint = graph.DiffuseNode({0.6f, 0.1f, 0.05f});
mesh->SetMaterial(graph.Compile(graph.MixShader(pane, paint, 0.35f)));
mesh->SetMaterial(first);
```

默认粗糙度为 0，折射率为 1.45。光追支持 Beckmann 和 GGX，实时按 EEVEE 的方式共用 GGX 光照近似。改数值或在这两种分布间切换可以复用同一实时管线。增加混合分支、初次使用贴图或首次启用透射时，设备可能需要新的管线。参见 [SVM 折射实现和限制](svm/README.md#纯折射)。

### 把一段材质做成可以随时替换的节点组

可以在第一帧之后才创建组。用 `Parameter` 声明输入，用 `Group` 创建实例。编辑完成后，对最外层的图调用一次 `Compile()`，把返回的材质交给网格。

```cpp
auto layer = std::make_shared<ShaderGraph>();
auto tint = layer->Parameter("tint", Color{1, 1, 1});
layer->SetSurface(layer->DiffuseNode(tint));
layer->Expose("paint", tint);

ShaderGraph graph;
auto paint = graph.Group(layer, {{"tint", Color{1, 0.2f, 0.1f}}});
auto first = graph.Compile(paint);
mesh->SetMaterial(first);

graph.Set(paint, "tint", Color{0.1f, 0.4f, 1});
mesh->SetMaterial(graph.Compile());

auto replacement = std::make_shared<ShaderGraph>();
auto color = replacement->Parameter("tint", Color{1, 1, 1});
replacement->SetSurface(replacement->MetallicNode(color, 0.32f));
graph.SetGroup(paint, replacement);
mesh->SetMaterial(graph.Compile());
mesh->SetMaterial(first);
```

- 同一个 `layer` 可以传给多个实例，也可以嵌入另一个组。编辑 `layer` 会影响下次发布时使用它的实例。用 `graph.Set` 只改当前实例，用 `graph.Connect` 可以把上游节点接到同名输入。断开连线时恢复实例值或组默认值。
- 用 `Parameter` 接收 `float`、`Color` 或 `glm::vec3`，用 `SurfaceInput` 接收其他材质的表面。用 `SetSurface` 声明主表面，额外输出可以用 `Expose` 命名。例如替换前的 `graph.Output(paint, "paint")` 可以接到另一材质的颜色输入，或者用 `graph.Bake(paint, "paint", {64, 64})` 预览。
- `SetGroup` 保留原有绑定。新定义必须兼容已绑定的输入和被使用的输出。示例中额外输出没有连线，因此替换时可省略。定义之间不能循环引用。请在同一编辑线程修改图，已发布的快照可以独立使用。
- 组可以用于世界背景的输入和 `PostGraph::nodes_` 中的逐像素调色。组内可用算子与对应渲染路径的普通图相同。展开后相同的实时着色程序可以共享 PSO。改变实际着色程序或绘制状态时仍可能首次创建管线。

### 在运行时旋转金属高光

首帧绘制后，可以继续在上面的节点池里修改方向并发布。恢复先前快照时无需重新构建图。

```cpp
editor.Set(metal, "anisotropy", 0.8f);
editor.Set(metal, "rotation", 0.25f);
auto brushed = editor.Compile(metal);
mesh->SetMaterial(brushed);
```

| 节点 | 强度输入 | 旋转输入 |
| --- | --- | --- |
| `MetallicNode`、`ConductorNode` | `anisotropy`，0 到 1 | `rotation` |
| `PrincipledNode` | `anisotropy`，0 到 1 | `anisotropyRotation` |
| `GlossyNode` | `stretch`，负值交换拉伸方向 | `rotation` |

图里的旋转以圈为单位，`0.25f` 表示 90°。光追按[生成坐标](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/geom/primitive.h)求默认切线，采用 [Cycles 着色闭包的轴向粗糙度](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/closure.h)。GGX 采样、反射密度和可见性使用同一对轴。每条轴单独限制到 1，多次散射按限制后的两轴乘积求等效粗糙度。当前覆盖常量和运行时重新发布的标量参数，尚未覆盖任意逐点切线输入。

实时图材质与 EEVEE 的 [Principled](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_principled.glsl) 和 [Glossy](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_glossy.glsl) 一样使用单个粗糙度。修改上表的参数会保留光追数据，实时高光方向保持不变，也不会为旋转角度或拉伸值创建新 PSO。导入的 glTF 标准材质沿用模型切线和弧度旋转，方向贴图的 RG 存储方向，B 缩放强度。

### 把表面位置变换到模型空间

`VectorTransform` 接受常量或节点输出。下面的渐变跟着模型移动，旋转相机时仍然贴在模型上。

```cpp
ShaderGraph graph;
const auto hit = graph.Geometry();
const auto local = graph.VectorTransform(hit.position_, "WORLD", "OBJECT", "POINT");
const auto height = graph.SplitXyz(local)[1];
const auto t = graph.Math("MULTIPLY_ADD", height, 0.5f, 0.5f);
mesh->SetMaterial(graph.Diffuse(graph.Mix({0.1f, 0.2f, 0.8f}, {1, 0.7f, 0.1f}, t)));
```

参数顺序是输入、来源空间、目标空间、向量类型。空间可选 `WORLD`、`OBJECT`、`CAMERA`。省略后三项时，节点把世界方向转换到对象空间。相机仍朝本地负 Z 轴观察，节点输出的相机坐标按 Blender 约定以正 Z 表示前方。

| 类型 | 受平移影响 | 缩放与长度 |
| --- | --- | --- |
| `POINT` | 是 | 包含缩放 |
| `VECTOR` | 否 | 保留方向变换后的长度 |
| `NORMAL` | 否 | 光追使用逆转置，实时按方向变换后归一化。非均匀缩放下两者可以不同 |

可以用 `graph.SetProperty(local.first, "convertTo", std::string{"CAMERA"})` 修改目标空间，再编译并设置材质。移动网格、实例或相机时直接重新绘制即可。节点可参与现有的动态向量运算、颜色表达式和混合权重。依赖提交时矩阵的表达式无法在没有场景的纹理烘焙中求值。

### 用高度控制材质中的位移向量

`Displacement()` 默认从当前表面读取法线，沿法线输出世界空间的偏移量。下例让凹凸区域呈现不同的颜色，移动模型不会改变条纹在表面的位置。

```cpp
ShaderGraph graph;
const auto u = graph.SplitXyz(graph.Uv())[0];
const auto height = graph.Math("SINE", graph.Multiply(u, 25.f));
const auto offset = graph.Displacement(height, 0.f, 0.25f);
const auto color = graph.VectorMath("ADD", offset, glm::vec3{0.5f});
mesh->SetMaterial(graph.Diffuse(color));
```

参数依次为高度、中性高度、缩放、测量空间和可选的世界空间法线链接。前三个输入可以独立连接上游节点，默认值分别是 `0`、`0.5`、`0.01`。默认的 `"OBJECT"` 会让位移跟随模型缩放，切换到 `"WORLD"` 后使用场景单位。可用 `graph.Set(offset.first, "scale", 0.5f)` 修改比例，再用 `mesh->SetMaterial(graph.Compile())` 发布。

这里计算的是图内向量，尚未接入 Material Output 的几何位移端口。可直接求值的 UV 运算在着色点执行。需要烘焙的纹理高度目前能配合实时法线驱动材质颜色与自发光颜色。[SVM 位移说明](svm/README.md)列出了适用范围和后端差异。

### 用 RGB 分别控制三个方向的偏移

`VectorDisplacement()` 把三个通道转换成一个世界空间向量。下例把零偏移显示为中灰，颜色变化表示偏移的方向和大小。

```cpp
ShaderGraph graph;
const auto offset = graph.VectorDisplacement({0.6f, 0.8f, 0.3f}, 0.5f, 0.25f);
const auto tint = graph.VectorMath("ADD", offset, glm::vec3{0.5f});
mesh->SetMaterial(graph.Emission(tint));
```

参数依次为 RGB 输入、中性值、缩放和空间，默认值为浅灰 `(0.8, 0.8, 0.8)`、`0`、`0.01` 和 `"TANGENT"`。切线空间按红、绿、蓝分别沿切线、法线和副切线偏移，镜像 UV 会改变副切线的方向。`"OBJECT"` 和 `"WORLD"` 直接按各自的 XYZ 轴解释输入。

```cpp
graph.Set(offset.first, "vector", Color{0.3f, 0.8f, 0.6f});
graph.SetProperty(offset.first, "space", std::string{"OBJECT"});
mesh->SetMaterial(graph.Compile());
```

可以连接第一套 UV 的解析运算、对象属性或其他可在着色点直接求值的表达式。当前输出可参与向量运算、材质颜色和混合权重，尚未支持需要单独烘焙 RGB 的输入，也不会改变网格轮廓。复杂接缝建议提供模型原始切线，详见 [SVM 的切线空间说明](svm/README.md)。

### 从同一张材质图读取不同对象的属性

把颜色存在网格对象上，材质只指定属性名。两个网格可以共用同一份材质，分别呈现自己的颜色。这里把第四个分量用作发光强度。

```cpp
ShaderGraph graph;
const auto tint = graph.Attribute("Tint", "OBJECT");
const auto glow = graph.Emission(tint.color_, tint.alpha_);
mesh->attributes_.Set("Tint", glm::vec4{1.f, 0.3f, 0.1f, 0.8f});
mesh->SetMaterial(glow);
other->attributes_.Set("Tint", glm::vec4{0.2f, 0.5f, 1.f, 0.6f});
other->SetMaterial(glow);
```

只改数值时，直接调用 `mesh->attributes_.Set("Tint", value)`，下次渲染就会生效，无需重新编译图。`value` 可以是 `float`、`glm::vec3` 或 `glm::vec4`。用 `Get` 查询，用 `Remove` 删除。要让第一个网格改读另一个属性，可以在原节点上改名，再发布新材质。第二个网格仍然使用原快照。

```cpp
mesh->attributes_.Set("Glow", glm::vec3{0.1f, 1.f, 0.2f});
graph.SetProperty(tint.color_.first, "attributeName", std::string{"Glow"});
mesh->SetMaterial(graph.Compile());
```

同一节点有 `color_`、`vector_`、`factor_` 和 `alpha_` 四个输出。第二个参数选择数据来源。

| 来源 | 从哪里读取 |
| --- | --- |
| `GEOMETRY`（默认） | `graph.Attribute("Paint")` 对应 `geometry->SetColors(colors, "Paint")`。`graph.Attribute("Detail")` 对应 `geometry->SetUvLayerName("Detail")`。目前只支持一套颜色、第一套 UV 和局部坐标 `position`。 |
| `OBJECT` | 从网格对象读取。内置的 `color`、`pass_index`、`location` 和 `scale` 优先于同名自定义属性。 |
| `INSTANCER` | 用 `instances->AttributesAt(i).Set("Tint", value)` 单独设置一个实例。没有覆盖值时回退到对象。 |
| `VIEW_LAYER` | 从所属场景读取，例如 `scene.attributes_.Set("Tint", value)`。当前同一场景共用这一组数值。 |

缺失属性的 RGB 和标量为零。几何属性缺失时 Alpha 为 1，其他来源缺失时 Alpha 为 0。UV 转标量时两条路径有差异，详见 [SVM 的属性绑定说明](svm/README.md)。

### 用线框控制材质

`Wireframe` 返回三角形边缘的遮罩，边缘为 1，内部为 0。把它接到颜色、发光强度或 `MixShader` 的权重即可。下面让线条发出橙色光，再在运行时加宽。

```cpp
ShaderGraph graph;
const auto wire = graph.Wireframe(1.5f, true);
const auto output = graph.EmissionNode({1.f, 0.5f, 0.1f}, wire);
mesh->SetMaterial(graph.Compile(output));

graph.Set(wire.first, "size", 3.f);
mesh->SetMaterial(graph.Compile());
```

默认的 `graph.Wireframe()` 使用 0.01 个世界单位。第二个参数传入 `true` 时按像素指定宽度。第一项也可以接标量节点，例如 `graph.Wireframe(graph.Multiply(graph.SplitXyz(graph.Uv())[0], 3.f), true)`。调用 `graph.SetProperty(wire.first, "usePixelSize", false)` 可切回世界单位，修改后重新编译并提交材质。

遮罩会显示网格三角化产生的内部对角线。实时和光追分别沿用 EEVEE 和 Cycles 的宽度定义，同一设置在两个模式下的可见线宽可能不同。详见 [线框计算与限制](svm/README.md)。

### 读取 UV 或径向切线

用 `graph.UvTangent()` 沿网格的 U 方向取切线。下面把方向映射成颜色，便于检查镜像 UV 和接缝。

```cpp
ShaderGraph graph;
const auto flow = graph.UvTangent();
const auto tint = graph.VectorMath("MULTIPLY_ADD", flow, glm::vec3{0.375f}, glm::vec3{0.5f});
const auto output = graph.EmissionNode(tint);
mesh->SetMaterial(graph.Compile(output));
```

要绕对象的局部轴生成切线，可以直接用 `graph.Tangent()`，默认绕 Z 轴。也可以在原图上切换到 Y 轴，再把新快照交给网格。

```cpp
graph.SetProperty(flow.first, "directionType", std::string{"RADIAL"});
graph.SetProperty(flow.first, "axis", std::string{"Y"});
mesh->SetMaterial(graph.Compile(output));
```

目前仅支持按名称选择第一套 UV，默认名为 `UV0`。可在可编辑网格上调用 `geometry->SetUvLayerName("Brush")`，配合 `graph.UvTangent("Brush")` 使用。名称不匹配时，实时路径使用 +X，光追路径返回零向量。径向切线投影退化时使用零向量，这种情况与 Blender 的实测结果有差异。详见 [切线计算和限制](svm/README.md)。

### 让多个对象共用一张图，各自控制颜色和亮度

`ObjectInfo()` 一次返回六个插口。下面两个平面共享材质，左边读自身的红色，右边用蓝色和较低的发光强度。修改对象属性后，下一次实时绘制和光追捕获都会读取新值。

```cpp
ShaderGraph graph;
const auto info = graph.ObjectInfo();
auto material = std::make_shared<MeshMaterial>(graph.Emission(info.color_, info.alpha_));
auto plane = std::make_shared<PlaneGeometry>(1, 1);
auto left = scene.CreateChild<Mesh>(plane, material);
auto right = scene.CreateChild<Mesh>(plane, material);
left->position_.Set(-0.6f, 0, 0);
right->position_.Set(0.6f, 0, 0);
left->object_color_ = {1, 0, 0, 1};
right->object_color_ = {0, 0, 1, 0.25f};

(void)realtime.RenderToImage(scene, camera);
right->object_color_.a_ = 0.75f;
(void)realtime.RenderToImage(scene, camera);
```

| 插口 | 取值 |
| --- | --- |
| `location_` | 对象原点的世界坐标，包含父级和实例变换。读取表面命中点请用 `graph.Geometry().position_` |
| `color_`、`alpha_` | `object_color_` 的线性 RGB 和独立 Alpha，默认均为 1。Alpha 的用途由连线决定 |
| `object_index_`、`material_index_` | `mesh->pass_index_` 与 `material->pass_index_`，默认均为 0。已发布材质修改索引后调用 `material->MarkNeedsUpdate()` |
| `random_` | 有名称的普通对象按 Blender 的名称算法生成稳定数值。同名对象得到同一值。未命名对象取自身 ID，实例另用槽位区分 |

只改对象属性无需重新编译图。读取各实例的位置或随机值会分别绑定参数，可能增加绘制次数。当前可接入已有的动态数值表达式、表面通道和混合权重，离线纹理烘焙与世界背景没有对象上下文。实例随机值尚未复刻 Blender 的完整复制层级。

### 给已经画出来的网格接入顶点颜色

创建渲染器和画第一帧时都不需要预先列出材质节点。下面先画纯色平面，下一帧才添加颜色数据和节点，再单独把 Alpha 接到发光强度。实时和光追都可以使用每次发布的材质。

```cpp
ShaderGraph graph;
auto plane = std::make_shared<PlaneGeometry>(2, 2);
auto mesh = scene.CreateChild<Mesh>(plane, graph.Emission({0.4f, 0.4f, 0.4f}));
(void)realtime.RenderToImage(scene, camera);

const std::array<Color, 4> paint{{
    {1, 0, 0, 0}, {0, 1, 0, 0.5f}, {0, 0, 1, 1}, {1, 1, 0, 1}
}};
plane->SetColors(paint, "Paint");
const auto ink = graph.VertexColor("Paint");
const auto light = graph.EmissionNode(ink.color_);
const auto original = graph.Compile(light);
mesh->SetMaterial(original);
(void)realtime.RenderToImage(scene, camera);

graph.Connect(ink.alpha_, light, "strength");
mesh->SetMaterial(graph.Compile(light));
(void)realtime.RenderToImage(scene, camera);
```

- `VertexColor()` 读当前层，`VertexColor("Paint")` 按名称精确匹配。要让已有节点跟随当前层，可以调用 `graph.SetProperty(ink.color_.first, "layerName", std::string{})`，再编译并发布。已保存的 `original` 保留旧图，仍会读取绘制时绑定的网格。要连同网格一起回放，请在编辑前保存 `Geometry::Snapshot(plane)`。
- 每个网格版本目前有一个线性 RGBA 颜色层。`SetColors` 复制并替换整层，`SetColors({})` 清除颜色。有颜色形态键时必须保留基础层。换基础色时绝对形态键保留目标颜色，相对形态键跟随基础色。
- 图材质显式读取颜色和 Alpha。未连接的顶点颜色不会再自动乘进图材质，Alpha 为零的顶点仍可传递 RGB。普通材质保留原来的顶点色调制。层缺失时，光追按 Cycles 返回黑色和 Alpha 0，实时按 EEVEE 返回黑色和 Alpha 1。

### 在绘制后加入几何节点

第一帧可以只用纯色。之后随时创建节点，重新编译图并用 `SetMaterial` 发布。下面先画出平滑法线对应的轮廓，再把同一个 Layer Weight 节点切换到三角形的面法线。

```cpp
ShaderGraph graph;
mesh->SetMaterial(graph.Diffuse({0.4f, 0.6f, 0.9f}));
(void)realtime.RenderToImage(scene, camera);

const auto hit = graph.Geometry();
const auto rim = graph.Facing(0.5f, hit.normal_);
const auto glow = graph.EmissionNode({0.3f, 0.7f, 1.f}, rim);
const auto original = graph.Compile(glow);
mesh->SetMaterial(original);
(void)realtime.RenderToImage(scene, camera);

graph.Connect(hit.true_normal_, rim.first, "normal");
mesh->SetMaterial(graph.Compile(glow));
(void)realtime.RenderToImage(scene, camera);
mesh->SetMaterial(original);
```

同一个 `Geometry()` 节点返回九个插口。位置、方向和法线都在世界坐标系中，重心坐标相对当前三角形。

| 插口 | 当前表面上的值 |
| --- | --- |
| `hit.position_` | 命中点位置，使用场景单位 |
| `hit.normal_` | 分支的凹凸或法线贴图生效前的插值法线 |
| `hit.true_normal_` | 三角形面法线，独立于顶点平滑法线 |
| `hit.incoming_` | 指向前一个路径顶点的单位向量。正交相机主光线的方向恒定 |
| `hit.backfacing_` | 根据原始绕序判断正反面。正面为 0，背面为 1 |
| `hit.parametric_` | 三角形的前两个重心权重和 0。第三个权重为 1 减去前两个权重之和 |
| `hit.tangent_` | 根据生成坐标绕局部 Z 轴取切线，投影到着色平面 |
| `hit.pointiness_` | 光追按焊接后的顶点曲率计算并平滑。实时与 EEVEE 一样返回 0.5 |
| `hit.random_per_island_` | 光追按原始索引连通性为每个网格岛生成一个值。实时与 EEVEE 一样返回 0 |

两种法线朝向入射侧。`Fresnel(ior, normal)`、`LayerFresnel(blend, normal)` 和 `Facing(blend, normal)` 可接收求值时才知道的法线。直接把 `hit.normal_` 接到 BSDF 的法线输入会复用原有表面法线。任意向量图驱动 BSDF 法线仍有限制。

几何值只在表面求值。世界背景和独立的 UV 烘焙没有交点，会拒绝这些插口。即使第一帧没有这些插口，也可以在下一帧把它们接入正在编辑的图。

```cpp
const auto corners = graph.SplitXyz(hit.parametric_);
graph.Connect(corners[0], glow, "strength");
mesh->SetMaterial(graph.Compile(glow));
(void)realtime.RenderToImage(scene, camera);

graph.Connect(hit.pointiness_, glow, "strength");
mesh->SetMaterial(graph.Compile(glow));
```

编译时只记录当前输出能用到的字段。首次接入重心坐标时，使用索引绘制的实时后端按三角形角点展开顶点。同一版几何可以复用展开结果。光追按需缓存曲率和网格岛，修改材质参数无需重新计算连接关系。顶点或索引改动发布新的几何版本，已提交的帧继续使用原有数据。

### 在运行时把深度换成视距

`CameraData()` 返回同一节点的三个输出。创建渲染器时无需知道网格最终会接哪一个。下面先显示深度，再把同一个乘法节点改接到视距，最后恢复最初的快照。

```cpp
ShaderGraph graph;
auto [direction, depth, distance] = graph.CameraData();
auto intensity = graph.Multiply(depth, 0.1f);
auto surface = graph.EmissionNode({1.f, 0.8f, 0.4f}, intensity);
auto original = graph.Compile(surface);
mesh->SetMaterial(original);

graph.Connect(distance, intensity, "value");
graph.Set(intensity, "b", 0.05f);
mesh->SetMaterial(graph.Compile(surface));

// 可以在后续任意一帧恢复
mesh->SetMaterial(original);
```

`graph.Disconnect(intensity, "value")` 会恢复该输入的默认值。连接到同一节点的另一个输出时只更新插口，跳过上游遍历。重复连接同一输出会保留已编译快照。

相机移动或更换投影时直接调用 `Render(scene, camera)`。每次着色都使用当前相机和命中点。只改相机不用重新发布材质。上例中，深度与视距共用同一条 SVM 指令，切换输出和修改系数只改变操作数。同一管线仍驻留时不会重新创建 PSO。

| 输出 | 含义 |
| --- | --- |
| `direction` | 从相机中心指向着色点的单位向量。X 向右，Y 向上，Z 朝镜头前方。用 `graph.SplitXyz(direction)` 取各分量。 |
| `depth` | 沿光轴的深度。[Cycles](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/camera.h) 保留镜头后方命中点的负深度。[EEVEE](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_camera.glsl) 使用绝对值。 |
| `distance` | 从相机中心到着色点的直线距离。正交相机的平行光线也按各自的命中位置计算。 |

例如，相机在 Z = 4.25，朝负 Z 观察，近裁剪距离为 0.25。位于 Z = 0 的平面深度为 4.25。中心光线从近裁剪面走到平面，`LightPath` 的 `rayLength` 是 4。中途在 Z = 2 发生一次等折射率透射后，最后一段长度是 2，平面深度仍是 4.25。相机数据依赖当前表面命中，不能直接烘焙成一张固定 UV 贴图。

### 光程和视角

光程和视角也可以参与材质求值。

```cpp
ShaderGraph graph;
auto power = graph.LightFalloff(0.125f, 4.f);
auto sum = graph.Math("ADD", graph.Output(power, "constant"), power);
auto gain = graph.Math("MULTIPLY", sum, sum);
mesh->SetMaterial(graph.Emission({1.f, 0.5f, 0.25f}, gain));

graph.Set(power, "strength", 0.25f);
mesh->SetMaterial(graph.Compile());
```

[材质编译器](svm/material.cc)读取从有效输出可达的节点，折叠常量，复用贴图，并区分 UV、视角和光程相关的输入。例子里两个乘数共用 `sum`，每次命中只计算一次加法。

要把两个材质接到同一张图上，先用 `DiffuseNode`、`EmissionNode` 取得可复用的表面节点，最后只调用一次 `Compile`。下面的球在相机里有发光边缘，反射中只保留原来的漫反射。

```cpp
ShaderGraph graph;
auto paint = graph.DiffuseNode({0.16f, 0.32f, 0.64f});
auto rim = graph.EmissionNode({1.f, 0.5f, 0.2f}, graph.Facing(0.4f));
auto glowing = graph.AddShader(paint, rim);
auto camera = graph.LightPath();
mesh->SetMaterial(graph.Compile(graph.MixShader(paint, glowing, camera)));
```

- `LightPath()` 默认返回相机射线标记。同一个节点的其他输出用 `graph.Output(camera, "rayLength")`、`graph.Output(camera, "isTransmissionRay")` 或 `graph.Output(camera, "diffuseDepth")` 读取。[节点目录](shader/node-catalog.json)列出 15 个插口。光追区分透明穿越、透射、反射和直接采样光源。实时主视图使用相机射线和片元到相机的世界距离。

要叠加不同的散射模型，先声明节点，最后编译一次。这个例子里两个分支共用一层底漆。正面由漫反射和窄高光组成，掠射角增加一层宽高光。

```cpp
ShaderGraph graph;
auto paint = graph.DiffuseNode({0.16f, 0.32f, 0.64f});
auto shine = graph.GlossyNode({1.f, 1.f, 1.f}, 0.23f);
auto base = graph.MixShader(paint, shine, 0.15f);
auto soft = graph.GlossyNode({0.12f, 0.10f, 0.08f}, 0.72f);
auto coated = graph.AddShader(base, soft);
auto edge = graph.Facing(0.4f);
mesh->SetMaterial(graph.Compile(graph.MixShader(base, coated, edge)));
```

`MixShader(a, b, t)` 把权重限制到 0 至 1，0 选择 a，1 选择 b。`AddShader(a, b)` 直接相加。共享子图在输出端汇总权重。也可以用 `PrincipledNode`、`GlassNode`、`TranslucentNode`、`EmissionNode` 构建分支，分别绑定贴图、粗糙度、法线或凹凸。权重可以组合多个 UV 遮罩、入射角、光路信号和标量运算。常量透明混合可以包住整个组合材质。

- CPU、Metal、Vulkan、DX12、CUDA 和 WebGPU 光追内核已接入分支表。光源采样与反弹使用同一组图权重和方向概率密度。计算着色器与硬件光追共用各自后端的材质求值。
- 实时后端在平行光、点光和聚光灯下按[散射槽抽样](svm/README.md#实时材质的单采样)，使用固定的单采样蓝噪声。环境光和面光源仍逐分支加权。
- Metal 实时在单次绘制内合成各分支的光照。需要二级参数缓冲区与资源 ID，系统要求为 macOS 13 或 iOS 16 及以上。固定渲染状态下改变权重、分支数或遮罩复用同一套管线。混入玻璃时需要透射背景，管线状态会变化。
- DX12、Vulkan、GLES 3 和 WebGPU 实时渲染按分支读取参数、法线和贴图，在同一次绘制内合成出射光。图的数值、指令和分支数量均为绘制数据。修改这些数据不会改变 PSO 键。透射、阴影、渲染目标格式等状态仍可能需要其他管线。
- 阴影可见性查询仅求覆盖率。逐分支透明度、体散射、传送门和任意世界光路图仍有限制。Windows DX12、DXR 和 CUDA 需要在对应设备上验证，离线编译无法确认原生驱动行为。

同一个图可以让颜色参与后续运算。这里让轮廓系数控制色带，再把蓝色分量送回 Math。颜色和强度共用一次视角计算。

```cpp
ShaderGraph graph;
auto edge = graph.Facing();
auto paint = graph.Ramp(edge, {
    {0.0f, {0.12f, 0.18f, 0.52f}},
    {0.4f, {0.10f, 0.65f, 0.42f}},
    {1.0f, {0.94f, 0.53f, 0.18f}},
});
auto [red, green, blue] = graph.SplitRgb(paint);
auto accent = graph.Math("MULTIPLY_ADD", blue, edge, 0.15f);
mesh->SetMaterial(graph.Emission(graph.Rgb(red, green, accent), graph.Sum(edge, 0.5f)));
```

- `Math` 接收一到三个输入。`VectorMath` 根据操作选择向量或标量输出。`SCALE` 的第二个参数是乘数，`REFRACT` 的第三个参数是相对折射率。`Xyz`、`SplitXyz`、`Rgb` 和 `SplitRgb` 负责组合与拆分。示例中的 `ShaderLink` 可重复使用。
- [指令编译器](svm/compiler.cc)支持[当前目录](shader/node-catalog.json)中的 41 个标量 Math 算子和 30 个 Vector Math 算子。视角和光程分支的每个材质通道最多 512 条指令，同时最多保留 16 个中间值。超限在提交 GPU 之前报错。不可达的运算和未启用的输入不会占用预算。
- [CPU](svm/program.cc) 和各设备的光追内核读取同一指令格式。直接连接 Light Falloff 时走专用计算。实时渲染按 EEVEE 规则将 Light Falloff 的三个输出都折叠为强度。单独使用这个衰减节点时，前向管线无需生成专用程序。
- [SVM](svm/README.md) 集中处理图验证、依赖排序、节点运算、烘焙、表面参数和后端表达式翻译。光追内核读取程序和材质参数。同一个内核可以处理多种图，无需为每个对象重编译光追管线。
- Metal 前向对包含视角运算的动态分支[生成 MSL 表达式](adapter/backend/metal/shader/program-emitter.cc)，参考 [Blender GPU codegen](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/intern/gpu_codegen.cc)。库、片元函数和 PSO 分层缓存。键包含目标通道、操作、限幅和寄存器连接。修改字面值、IOR、Blend 会更新参数，保持布局时不会重建 PSO。同一绘制范围内有超过 4 种不同的程序布局时，共用一个解释器，固定光栅状态和着色特性相同的材质共用 PSO。首次编译仍会同步等待。
- [前向材质表](svm/forward/closure-table.cc)保存各分支的纹理视图、权重程序、散射模型和通道参数。WebGPU 用存储缓冲区，Dawn 和浏览器使用相同 WGSL。DX12、Vulkan 和 GLES 用一张线性 RGBA8 纹理逐位保存浮点记录。单表面动态程序在 DX12 占用镜面强度贴图槽，在 Vulkan 和 GLES 占用 AO 贴图槽。槽位冲突时显式报错。
- 上述四个实时后端对多分支材质直接绑定最多四张源图。超过四张时，[图集打包器](svm/forward/texture-atlas.cc)按格式分组，最多打包到四页，每页长宽上限均为 8192，实际尺寸还受设备限制。图集采样保留 UV 变换、寻址方式和最近邻或双线性过滤，目前仅采样基础层。任意 UV 与视角混算、将法线贴图作为通用数值输入等组合仍未完全覆盖。
- [Vulkan 构建步骤](tracer/backend/vulkan/shader/generate-vulkan-shaders.py)通过 glslang 将独立的 GLSL 内核编为 SPIR-V，分别生成软件遍历和硬件光线查询的兼容版与地址版。改图后更新材质数据。节点 ID、指令内容和贴图数量均不进入管线缓存键，改变绑定模式或着色功能可能切换变体。
- 实现时参考了 Blender 的 [SVM 编译](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/scene/svm.cpp)和[内核解释器](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/svm.h)。本库使用自己的指令格式和公开 API。

## 把 IES 配光接入材质

```cpp
using namespace XOS::Nerion;
ShaderGraph graph;
auto profile = IesProfile::Load("spot.ies");
auto beam = graph.IesTexture(profile, graph.UvDirection(100.f));
auto panel = graph.Emission({1.f, 0.42f, 0.12f}, beam);
```

`UvDirection(100.f)` 用普通 UV 和向量节点生成方形投影，中心朝局部 −Z，水平和垂直视场角均为 100 度。也能传入自己的方向节点。网格必须提供方向，世界图可以省略方向并使用入射方向。这个节点输出光强系数，适用于材质和世界图，尚未直接绑定到 `SpotLight`。

- `IesProfile::Parse(text)` 可读取内存中的 LM-63 文本，多个图可以共享同一份数据。支持 A、B、C 型、非均匀角度、轴对称、四分之一与半平面分布。内嵌倾角表按参考实现读过，保留测量时的姿态。不会打开额外的外部倾角文件。格式错误会抛出异常，空配置句柄采用 100 倍输入强度。
- `graph.SetIesProfile(beam.first, anotherProfile)` 替换数据后调用 `graph.Compile()` 即可发布新快照。配光可以直接连接 Emission 的 `strength` 或 Principled 的 `emissionStrength`。只改发光颜色时复用 RGBA16F 配光贴图。颜色和强度都随 UV 变化时，两者按线性 RGB 相乘，一次烘焙成一张贴图。UV 贴图的采样精度由 `graph.SetBakeSize` 控制。
- 参考 Blender 5.1.2 的 [LM-63 解析](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/util/ies.cpp)、[方向投影](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/ies.h)和[插值](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/util/ies.h)。本地[配光实现](scene/ies-profile.cc)通过轴索引复用原始光强表，二分查找角度区间，按两个方向做 Catmull–Rom 插值。
- Blender 5.1.2 的 [IES 节点](https://github.com/blender/blender/blob/v5.1.2/source/blender/nodes/shader/nodes/node_shader_ies_light.cc)在本机直接用 EEVEE 渲染时输出黑色。实时路径保留配光。严格图集记录该差异，另外按相同的 RGBA8 输出格式对比 Cycles。单个色阶的差异也保留为失败。

## 用一个节点同时控制颜色和粗糙度

```cpp
using namespace XOS::Nerion;
ShaderGraph graph;
auto cells = graph.Voronoi(8.f);
auto glaze = graph.Principled(graph.Output(cells, "color"), cells);
```

`Voronoi` 默认返回距离，`graph.Output(cells, "color")` 取同一节点的颜色，不会分配第二个节点。编辑器或程序也可以单独取 `position`、`w` 或 `radius`。无效的输出名和当前模式停用的端口会报错。调用 `Output()` 仍返回材质输出节点的句柄。

要让纹理绕 UV 中心重复，给 Voronoi 指定径向坐标。第三个参数 `true` 打开归一化。把下面的 `ceramic` 直接传给网格即可。

```cpp
ShaderGraph graph;
auto sectors = graph.RadialTiling(7.5f, 0.36f, true);
auto cells = graph.Voronoi(3.f, 0.85f, sectors);
graph.Set(cells, "dimensions", "2D");
graph.Set(cells, "feature", "DISTANCE_TO_EDGE");
auto glaze = graph.Ramp(cells, {
    {0.f,  {0.89f, 0.64f, 0.25f}},
    {0.05f,{0.006f, 0.027f, 0.054f}},
    {0.26f,{0.014f, 0.27f, 0.34f}}
});
auto ceramic = graph.Principled(glaze, 0.28f, 0.35f);
```

`graph.Set(sectors, "sides", 5.f)` 后用 `mesh->SetMaterial(graph.Compile())` 发布新快照。改变边数会重新烘焙受影响的纹理，前向着色器布局未变时继续使用原管线。高频图案可以在编译前选用 `graph.SetBakeSize({512, 256})`。图案以 UV 纹理采样，放大后会受分辨率和过滤方式影响。

| 设置 | 支持的值和端口 |
| --- | --- |
| `dimensions` | `1D` 仅取 W，`2D` 取 XY，`3D` 取 XYZ，`4D` 取 XYZ 与 W。切换时保留编辑器连线，编译时跳过无效输入 |
| `feature` | `F1`、`F2`、`SMOOTH_F1` 输出距离和站点信息。`DISTANCE_TO_EDGE` 仅输出距离。`N_SPHERE_RADIUS` 使用 `graph.Output(cells, "radius")` |
| `metric` | `EUCLIDEAN`、`MANHATTAN`、`CHEBYCHEV`、`MINKOWSKI`。闵可夫斯基距离可用 `exponent` 调节 |
| `RadialTiling` | 默认输出局部坐标。其他端口为 `id`、`width`、`rotation`。显式传入第四个参数时，坐标原点由调用方决定 |

### 算法与对照范围

- 使用 Blender 5.1.2 的 [Voronoi 端口启用规则](https://github.com/blender/blender/blob/v5.1.2/source/blender/nodes/shader/nodes/node_shader_tex_voronoi.cc)、[Cycles 搜索与分形累积](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/voronoi.h) 和 [EEVEE Voronoi](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_tex_voronoi.glsl) 核对距离排序、边界投影、平滑修正和小数层级。本地[求值器](svm/nodes/cell-pattern.cc)按维度和邻域半径特化，每个工作线程按层级轮用四个格点缓存槽，平滑模式先用距离平方排除权重为零的候选点。
- [径向平铺参考](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/radial_tiling_shared.h)用于核对切点、圆角过渡、尾段宽度和旋转。[本地实现](svm/nodes/radial-tiling.cc)在恰好两边且圆角为零时采用平行条带。部分圆角下按参考算法保留切点舍入造成的极大负宽度。圆弧与射线没有正向交点时保留有限的投影深度，归一化坐标退回条带投影。与 Cycles 的两个向量差异保留在点值报告中。
- 参照 [EEVEE 的自发光写入](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_surf_deferred_frag.glsl)和[间接光与直接光合成](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_deferred_combine_frag.glsl)，各实时后端在自发光及其与反射光的叠加处保留 10 位尾数。此操作保留单精度的指数范围，未模拟半精度的溢出及次正规数行为。

## 用时间参数做动态噪声

```cpp
using namespace XOS::Nerion;
ShaderGraph graph;
graph.SetBakeSize({64, 64});
auto field = graph.Noise4D(0.f, 3.f, 1.25f);
auto cloud = graph.Principled(graph.Output(field, "color"), field);
```

把 `cloud` 交给网格后，动画循环只需修改时间并发布快照。

```cpp
graph.Set(field, "w", seconds * 0.15f);
mesh->SetMaterial(graph.Compile());
```

`Noise()` 默认是 3D 归一化 fBM。前两个参数依次为缩放与额外层级，第三个参数可接坐标节点。`Noise4D()` 在它们前面增加 W。没有显式坐标时使用主 UV，Z 为零。供实时和光追共用的动态纹理在 CPU 求值，调大分辨率会增加更新时间。改变 W 后会重新烘焙依赖它的贴图，管线布局不变时可以复用原 PSO。

`graph.Set(field, "dimensions", "1D")` 将只使用 W。2D 使用 XY，3D 使用 XYZ，4D 使用 XYZ 和 W。所有维度都支持 `distortion`，各方向在同一个原始点计算偏移。`graph.Set(field, "fractal", "RIDGED_MULTIFRACTAL")` 选择分形模式。

| 分形模式 | 行为 |
| --- | --- |
| `FBM` | 加权累加各层。默认将结果归一化，设置 `normalize` 为 `false` 可保留带符号的值 |
| `MULTIFRACTAL` | 各层依次相乘，小数层级控制最后一层的贡献 |
| `HETERO_TERRAIN` | `offset` 控制基础高度，高度影响后续的细节振幅 |
| `HYBRID_MULTIFRACTAL` | `offset` 和 `gain` 控制后一层权重，权重不足时停止 |
| `RIDGED_MULTIFRACTAL` | 折叠噪声后平方并反馈权重，使用 `offset`、`gain` 和整数层级 |

算法核对使用 Blender 5.1.2 的 [纹理入口](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/noisetex.h)、[梯度定义](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/noise.h)、[Cycles 分形函数](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/fractal_noise.h)、[实时分形函数](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_fractal_noise.glsl)和[端口规则](https://github.com/blender/blender/blob/v5.1.2/source/blender/nodes/shader/nodes/node_shader_tex_noise.cc)。[本地实现](svm/nodes/noise.cc)对四维格点做每线程有界缓存，使用完整坐标核对命中。未归一化的 fBM 和其他四种分形的颜色分支保留 RGBA16F，直接用于基础色或自发光时可传递负数及超过 1 的值。最终显示范围由渲染目标决定。

## 用噪声控制灯光颜色

```cpp
using namespace XOS::Nerion;

ShaderGraph graph;
auto lamp = graph.Emission(graph.Blackbody(2700.f));
auto green = graph.Emission(graph.Wavelength(530.f));

auto grain = graph.Gabor();
auto heat = graph.Remap(grain, 1100.f, 4850.f);
auto fire = graph.Emission(graph.Blackbody(heat), 0.16f);
```

`Blackbody` 的单位是开尔文，`Wavelength` 的单位是纳米。`Remap` 将 0 到 1 的输入映射到指定区间，超出时取端点。直接把 `fire` 传给网格即可。只改变发光强度时，相同的颜色分支会复用已经烘焙的纹理。

```cpp
auto field = graph.Gabor3D(graph.Uv(), {0.8f, 0.4f, -0.2f});
ShaderLink phase{field.first, "phase"};
ShaderLink intensity{field.first, "intensity"};
auto weave = graph.Principled(graph.Mix({0.05f, 0.6f, 0.2f}, {0.03f, 0.1f, 0.8f}, phase), intensity);
```

`Gabor()` 默认读取第一套 UV，`Gabor3D` 接受三维采样坐标和波的主方向。同一个节点一次求出值、相位和强度，默认返回值端口。每个线程只缓存最近一个格点邻域的脉冲。缩放、频率、方向性和方向角都能接收上游信号。三维方向在采样前会归一化。

### 对照 Blender 5.1.2

- [Cycles 的 Gabor 核](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/gabor.h) 和 [EEVEE 的 Gabor 着色器](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_tex_gabor.glsl) 用于核对位置哈希、方向扰动、汉宁窗、高斯衰减和复数信号的归一化。UV 变化的节点按纹理分辨率采样，高频细节可通过 `SetBakeSize` 增加采样密度。
- [黑体节点](https://github.com/blender/blender/blob/v5.1.2/source/blender/nodes/shader/nodes/node_shader_blackbody.cc) 支持常量折叠。库使用独立测得的七段线性 RGB 拟合，另用每段 32 个温度的中点做对照。光追直接求值。实时渲染对随位置变化的温度使用 257 个采样点和带半纹素偏移的线性过滤。
- [波长转换](https://github.com/blender/blender/blob/v5.1.2/source/blender/imbuf/intern/colormanagement.cc) 采用 [CIE 1931 二度标准观察者](https://doi.org/10.25039/CIE.DS.xvudnb9b) 的 380 到 780 nm 数据，按 5 nm 间隔取样并保留四位小数。工作色域为线性 Rec.709。实时路径按 [波长着色器](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_wavelength.glsl) 过滤查找表。两者均输出 RGB，不进行多波长光线传输。
- 光谱颜色贴图使用 RGBA16F。修改节点后重新编译并用 `mesh->SetMaterial(graph.Compile())` 发布。实时和光追共享不涉及光谱查表的上游纹理。编辑已发布材质的颜色和着色参数应通过图完成，实时绘制会从对应的图快照读取这些值。

## 实时与光追共用高光和玻璃节点

`Glossy`、`Glass` 和 `Principled` 默认使用多次散射 GGX，传入颜色和粗糙度就能使用。需要在同一个节点上切换单次和多次散射时，可以修改 `distribution` 属性并重新发布材质。

```cpp
const auto node = graph.Add(NodeKind::GLOSSY, {
    {"color", Color{0.95f, 0.64f, 0.54f}},
    {"roughness", 0.28f}
});
graph.SetProperty(node, "distribution", std::string{"GGX"});
auto single = graph.Compile(node);
graph.SetProperty(node, "distribution", std::string{"MULTI_GGX"});
auto multi = graph.Compile(node);
```

- 对照 Blender 5.1.2 的 [微表面反射与折射](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/closure/bsdf_microfacet.h)、[Fresnel 辅助函数](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/closure/bsdf_util.h) 和 [着色闭包构建](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/svm/closure.h)。Glossy 使用常量反射色。Principled 分别求金属的 F82 边缘色、介质的 Fresnel 和漫反射层剩余能量。Glass 按界面方向区分进入、离开和全反射。光追默认保持原生导入材质的独立模型。
- 对照 [Cycles 预计算的积分目标](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/app/cycles_precompute.cpp)。[独立生成器](../../benchmark/nerion-render/ggx-quadrature.py) 在斜率空间对可见 GGX 微表面做 Gauss–Legendre 积分，按反射地平线与折射临界角分段。粗糙度沿每行变化，余弦沿每列变化，玻璃体数据的第三轴取法向反射率的四次方根。只需在重新生成时使用 NumPy。运行时使用模块内的 [积分结果](tracer/ggx-energy-data.h)，无需 Blender 或外部表文件。
- 实时与光追都读取 `distribution`。实时的 glTF 各向异性、薄膜、清漆、色散或绒毛仍走分层着色路径，暂不区分两种散射阶数。多层透射和薄膜需另行对照。
- `nerion_render_tests --anisotropy <Blender 可执行文件>` 对同一块平面进行 10 次逐像素对照，覆盖金属旋转、正负拉伸、Principled、复折射率、双分支混合及快照恢复。正交相机放大偏离中心的区域，每像素 128 次采样，最大绝对误差须低于 0.0001。全节点图集另测 8 次采样，保留中心切线快速变化处的全部超差。

### 实时材质计算

- 按 Blender 5.1.2 的 [材质积分](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_nodetree_lib.glsl)、[预计算程序](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_lut_comp.glsl) 和 [Principled 分层](https://github.com/blender/blender/blob/v5.1.2/source/blender/gpu/shaders/material/gpu_shader_material_principled.glsl) 校对反射、透射和边缘色。用 [独立积分器](../../benchmark/nerion-render/forward-ggx.py) 计算 32 × 32 的反射与 F82 表、16 × 16 × 16 的透射表。当前透射表覆盖从外部进入折射率不小于 1 的介质。
- 漫反射节点在实时路径使用 Lambert，保留粗糙度给光追。光泽和玻璃按视角计算反射能量。Principled 分开积分金属、介质和透射层。直射光复用矩形灯的 [LTC 矩阵](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_ltc_lib.glsl)，对小光源使用变换后立体角的微分近似。有限尺寸光源、厚度和间接照明仍有差别。
- 每个散射分量先累加平行光、点光和聚光灯的辐亮度，再乘材质颜色。参照 [颜色编码](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_gbuffer_lib.glsl)、[直接光编码](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_deferred_light_frag.glsl) 和 [合成](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_deferred_combine_frag.glsl)，在寄存器中计算 RGB10_A2 和 RGB9_E5 的舍入，超出范围时保留浮点精度。无需额外的几何缓冲或一次全屏绘制。
- 相机背景与环境光分开。原生后端用不透明物体的最远视深判断何时可直接采样环境，无法保守判断时保留屏幕折射。它只排除后方肯定没有接收物的情况，无法判断每条射线的精确可见性。WebGPU 当前用环境贴图近似透射。
- 分布选择随材质参数上传，切换单次和多次散射可复用已预热的同一条管线。[四条色带回归测试](../../benchmark/nerion-render/forward-ggx.h) 用同一份 Blender 5.1.2 线性 RGB 参考色检查两种分布，跨设备快速检查每通道允许差一个量化级。逐节点完整图集检查仍使用严格阈值。改变透明度类别、贴图布局或启用额外层仍可能选择其他管线。

从仓库根目录运行以下命令可在临时路径复算并核对积分表。

```sh
python3 benchmark/nerion-render/ggx-quadrature.py /private/tmp/nerion-ggx-energy.h
cmp /private/tmp/nerion-ggx-energy.h components/nerion-render/tracer/ggx-energy-data.h
python3 benchmark/nerion-render/forward-ggx.py /private/tmp/nerion-forward-ggx.inc
cmp /private/tmp/nerion-forward-ggx.inc components/nerion-render/scene/ibl/forward-ggx.inc
```

## 给表面加凹凸

用一张高度图或噪声生成凹凸时，传入高度信号和场景单位下的高度差。下面用同一份噪声控制表面起伏和粗糙度。

```cpp
ShaderGraph graph;
auto height = graph.Noise(6.f);
auto relief = graph.Bump(height, 0.02f);
auto stone = graph.Principled({0.38f, 0.31f, 0.25f}, height, 0.f, relief);
```

`Bump(height, distance, strength, invert)` 后三个参数默认是 `0.001f`、`1.f` 和 `false`。用 `graph.Set(relief, "strength", 0.5f)` 调整强度，或用 `graph.Set(relief, "invert", true)` 反转高低。再调用 `mesh->SetMaterial(graph.Compile())` 发布修改。距离、强度和反转都复用原来的高度导数贴图。

已有线性 RGB 法线贴图时，把贴图接到 `NormalMap`。下面的 `texture` 是按 `TextureColorSpace::LINEAR` 加载的共享纹理。

```cpp
auto normal = graph.NormalMap(graph.ImageTexture(texture), 0.75f);
auto clay = graph.Diffuse({0.65f, 0.25f, 0.15f}, 0.f, normal);
```

`NormalMap(color, strength, directX)` 默认强度为 1，默认使用 OpenGL 绿色通道方向。第三个参数传 `true` 可读 DirectX 法线。也可以用 `graph.Set(normal, "convention", std::string{"DIRECTX"})` 切换。当前支持切线空间，缺少切线时从三角形和 UV 恢复。形变后在世界空间重新计算方向。对同一张图，沿 U 拉宽网格会降低高度图坡度，切线空间法线贴图则保持原有分量。

### 算法与验证范围

- 依据 Blender 5.1.0 的 [Bump 节点](https://github.com/blender/blender/blob/v5.1.0/source/blender/nodes/shader/nodes/node_shader_bump.cc)、[Cycles 高度扰动](https://github.com/blender/blender/blob/v5.1.0/intern/cycles/kernel/svm/displace.h) 和 [EEVEE 对应的 GPU 节点](https://github.com/blender/blender/blob/v5.1.0/source/blender/gpu/shaders/material/gpu_shader_material_bump.glsl)，用表面位置的两个偏导构造倒易基，按正反面应用距离，再对单位法线做强度插值。当前实现缓存 UV 空间有限差分，按纹理分辨率取样，尚未实现 Blender 的逐样本 Filter Width 输入、任意上游法线和多层凹凸串联。
- 对照 [Cycles 法线解码](https://github.com/blender/blender/blob/v5.1.0/intern/cycles/kernel/svm/tex_coord.h)、[GPU 法线解码](https://github.com/blender/blender/blob/v5.1.0/source/blender/gpu/shaders/material/gpu_shader_material_normal_map.glsl) 和 [Cycles 的凹凸遮蔽](https://github.com/blender/blender/blob/v5.1.0/intern/cycles/kernel/closure/bsdf.h)。法线强度控制 XY 分量和 Z 插值，光追对漫反射应用 GGX 遮蔽，采样概率保持不变。
- [回归测试](../../benchmark/nerion-render/render-tests.cc) 对比斜坡平面的解析亮度、原始节点图的 Cycles 结果和实时后端的缩放与通道方向。运行时只使用模块内的 [高度导数烘焙](svm/nodes/bake.cc) 和各后端独立的着色器。

## 在同一个场景中切换渲染方式

以下示例使用原生后端。首次加载先在后台目标上绘制一帧，准备可见物体的管线和纹理。应用可用 `AttachSurface` 和 `Render(scene, camera)` 持续呈现，像素校验使用 `RenderToImage`。

```cpp
#include <nerion-render/render.h>

#include <memory>
#include <stdexcept>

int main() {
    using namespace XOS::Nerion;

    Scene scene;
    scene.background_ = Color{0.035f, 0.045f, 0.07f, 1};
    scene.SetHighQualityRendering(true);
    auto sun = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 3.f);
    sun->position_.Set(-3, 5, 2);

    PerspectiveCamera camera{40.f, 1280.f / 720.f};
    camera.position_.Set(0, 0, 4);
    camera.LookAt(0, 0, 0);

    ShaderGraph graph;
    const auto edge = graph.Facing();
    const auto color = graph.Mix({0.04f, 0.09f, 0.18f}, {0.95f, 0.58f, 0.16f}, edge);
    const auto paint = graph.Principled(color, 0.35f, 0.2f);
    auto ball = scene.CreateChild<Mesh>(
        std::make_shared<SphereGeometry>(1.f, 48, 32), paint);

    RealtimeRenderer realtime{1280, 720};
    realtime.Compile(scene, camera);
    graph.Set(edge, "blend", 0.7f);
    ball->SetMaterial(graph.Compile());
    const auto preview = realtime.RenderToImage(scene, camera);

    Renderer tracer;
    tracer.SetSize(1280, 720);
    tracer.SetSampling(16, 4);
    tracer.options_.backend_ = TraceBackend::CPU;
    const auto frame = tracer.Render(scene, camera);
    if (!frame) {
        throw std::runtime_error(frame.error_);
    }
    return preview.pixels_.empty() || frame.linear_pixels_.empty();
}
```

- 用 `ModelLoader{}.Load(path)` 加载 GLB、glTF、FBX 或 OBJ。用 `scene.Add(asset.scene_)` 挂载模型。`AnimationMixer` 的 `ClipAction(clip).Play()` 之后每帧调用 `Update(deltaSeconds)`。用 `asset.SetMorphWeight(name, weight)` 修改形态键。可参考 [动画回归测试](../../benchmark/nerion-render/render-tests.cc)。
- 用 `scene.environment_ = Environment::LoadHdr(path)` 设置照明。背景可独立指定 `background_` 或 `background_environment_`。提供环境光、半球光、平行光、点光、聚光、矩形面光源及光照探针。
- `PhysicalCamera{50, 36, 24}` 指定焦距和传感器宽高，单位毫米。用 `SetAperture`、`SetFocusDistance`、`SetExposure` 分别设置光圈、对焦距离（米）、快门时间（秒）和 ISO。路径追踪在镜头上采样，原生实时景深需要多采样，例如 `scene.SetSsaa({.samples_ = 16})`。多采样会增加帧时。

### 光追相机采样

默认使用查表 Sobol，适合按相同种子和 SPP 与 Blender 的 Classic 采样、Box 滤波做逐像素对照。若希望省去采样表，选择无表 Sobol。两种方式都使用同一张材质图，切换时无需重新编译节点。

```cpp
renderer.SetSampling(128, 4);
renderer.options_.seed_ = 42;
renderer.options_.camera_sampling_ = CameraSampling::TABULATED_SOBOL;
const auto classic = renderer.Render(scene, camera);

renderer.options_.camera_sampling_ = CameraSampling::PROCEDURAL_SOBOL;
const auto procedural = renderer.Render(scene, camera);
```

| 策略 | 相机射线 | 采样表 |
| --- | --- | --- |
| `TABULATED_SOBOL` | 首条射线取滤波器中心，后续按绝对样本序号置换。物理光圈使用独立维度 | 单次针孔采样只需要头部。每个采样平面 512 KiB 到 16 MiB，启用物理光圈时多一个平面 |
| `PROCEDURAL_SOBOL` | 逐像素生成扰动后的 Sobol 点，第一条射线也有抖动 | 只需要头部，适合限制显存或使用原采样序列的场景 |

[相机采样实现](tracer/trace-film.cc)根据 Sobol 方向数推导前一层的分层索引，按需生成 256 个模式。每个模式的长度取覆盖 SPP 的二次幂，限制在 256 到 8192。大于 8192 的绝对样本序号会继续选择下一个模式。针孔和光圈各保留最近使用的一种表长，进行中的渲染持有独立引用。按整帧坐标和种子选择序列，调整分块不改变样本。改变 SPP 并跨越表长边界可能改变序列。

算法核对使用 Blender 5.1.2 的[分层生成](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/scene/tabulated_sobol.cpp)、[样本置换](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/sample/tabulated_sobol.h)、[滤波表](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/scene/film.cpp)和[相机初始射线](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/integrator/init_from_camera.h)。此处只对齐像素和圆形光圈采样。间接反弹、光源抽样和可见性仍由各自的积分器计算。

`nerion_render_tests --film <Blender 可执行文件>` 通过自发光平面输出位置和两个坐标的乘积，逐像素比较正交相机和失焦的物理相机。`--devices` 会把可用光追设备的两种采样方式与 CPU 对照。折面网格测试为无表采样另存 `procedural.bin`，报告分别给出两种采样相对解析积分的误差。相同的随机序列有助于复现参考帧，解析积分则衡量像素平均值的准确度。

## 视角相关的节点

- `Fresnel(ior)` 的默认折射率为 1.5，`LayerFresnel(blend)` 和 `Facing(blend)` 对应 Layer Weight 的两个输出，Blend 默认是 0.5。需要共享同一个节点时，使用 `Add(NodeKind::LAYER_WEIGHT)`，分别连接 `"fresnel"` 和 `"facing"`。
- 支持连接到 Principled 的基础色、自发光颜色、粗糙度和金属度，以及自发光、漫反射和光泽表面的颜色、玻璃和光泽表面的粗糙度。支持动态 Mix、Map Range、Clamp、多段颜色与透明度色带、颜色通道重排以及嵌套的折射率和 Blend 输入。常量端点的线性 Mix 和双色线性 Ramp 可使用紧凑表示。需要视角的节点调用 `Bake` 会报错。
- 编译器将常量折叠到每个输入的两个端点。视角、法线和正反面在片元或光线命中点求值。改变 Blend 和 IOR 只更新材质数据。参见 [角度表达式编译](svm/view-compiler.cc) 和 [CPU 计算](svm/view-response.cc)。
- 算法核对使用 Blender 5.1.0 的 [Cycles 节点](https://github.com/blender/blender/blob/v5.1.0/intern/cycles/kernel/svm/fresnel.h)、[介质反射](https://github.com/blender/blender/blob/v5.1.0/intern/cycles/kernel/closure/bsdf_util.h)、[GPU Fresnel](https://github.com/blender/blender/blob/v5.1.0/source/blender/gpu/shaders/material/gpu_shader_material_fresnel.glsl) 和 [GPU Layer Weight](https://github.com/blender/blender/blob/v5.1.0/source/blender/gpu/shaders/material/gpu_shader_material_layer_weight.glsl)。正反面使用互为倒数的相对折射率，发生全反射时取 1。面对显式法线，实时路径先归一化，光追路径保留输入向量。仓库不链接 Blender。

Blender 5.1.2 的[光追场景导出](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/blender/shader.cpp)没有为旧版 Squeeze 生成 Cycles 输出。光追保留接收端未连接时的值，前向渲染计算 S 形函数。两条路径需要同样的数值时，可以用 Math 的减法、乘法、指数、加法和除法直接表示该函数。

## 漫透射

```cpp
ShaderGraph graph;
auto front = graph.DiffuseNode({0.18f, 0.38f, 0.08f});
auto back = graph.TranslucentNode({0.36f, 0.72f, 0.13f});
auto leaf = graph.MixShader(front, back, 0.4f);
mesh->SetMaterial(graph.Compile(leaf));
```

纯漫透射也可以直接调用 `graph.Translucent(color)`。光追按背面半球采样。实时路径使用 EEVEE 的默认球形厚度近似，可从两个方向接光。当前没有开放独立的厚度模式切换。参见 [SVM 的漫透射说明](svm/README.md#漫透射)。

## 节点、内存与缓存

[目录](shader/node-catalog.json) 声明节点端口和属性。可以按 `NodeKind` 或字符串创建节点，用 `ShaderLink` 复用上游输出。多个图可共享同一个 `std::shared_ptr<ShaderNodePool>`。池使用单线程 PMR 存储，编辑应在同一线程串行进行。编译时检查类型、环路、失效连接和当前操作的可用输出。发布的材质保留不可变快照，后续编辑通过 `SetMaterial` 显式发布。

`SetCurve(node, channel, points)` 设置分段线性曲线。单通道使用 0，向量和 RGB 分量使用 0 至 2，RGB 合成曲线使用 3。空点集恢复恒等映射。`Bake(node, output, size)` 可单独预览数值输出。

默认烘焙分辨率为 256 × 256。含黑体或波长的颜色分支保留线性 RGBA16F，常规贴图使用线性 RGBA8。单次编译中相同的输出共享贴图。跨编译按上游节点、端口、最近编辑版本、通道组合和分辨率复用，成功发布后只保留当前需要的缓存。改动常量金属度不会重新烘焙独立的噪声分支。改变噪声参数会重算受影响的贴图，宜在提交帧之前完成。

原生前向管线依据设备、着色功能和固定光栅状态复用。可在构造时指定 `IsolatedOptions::forward_pipeline_cache_capacity_`，默认 128，0 表示禁用跨帧复用。录制中可以临时超过上限，在帧边界按最近使用顺序回收。用 `ForwardPipelineBuildCount()` 和 `ForwardPipelineCacheSize()` 读取构建总数和当前驻留数。两者只统计前向材质管线或程序，后处理和光追另行管理。预热会推进时域效果，可能还有首次同步等待。改变着色功能、采样数或目标格式可能产生新变体。

同一实时设备上，使用相同光栅状态和着色功能的图可以共享 PSO。不同节点池、节点编号、参数值和贴图对象不直接参与管线选择。Metal 生成专用着色器时还会匹配输出通道与寄存器布局。相同拓扑切换透明、清漆或多重采样等功能时，仍可能需要新的管线。频繁换图时，Metal 限制累计专用编译次数，让后续的新布局共享解释器。详见 [SVM 管线键](svm/program-key.h)。

```cpp
renderer.Compile(scene, camera);
auto warm = renderer.ForwardPipelineBuildCount();
graph.Set(leaf, "factor", 0.7f);
mesh->SetMaterial(graph.Compile(leaf));
auto frame = renderer.RenderToImage(scene, camera);
auto built = renderer.ForwardPipelineBuildCount() - warm;
```

原生 Metal、Vulkan、GLES 和 DX12 在帧间支持 `renderer.TrimForwardPipelineCache(8)`，最多保留最近使用的 8 个前向变体。卸载大型场景时可调用 `renderer.TrimForwardPipelineCache()` 清空缓存，正在使用的 GPU 资源按后端完成信号回收。调用不会降低之后的缓存上限，也不会清零累计构建次数。日常调参或换图时无需清空，过早释放会使下一次使用重新编译。WebGPU 的固定前向管线随渲染器持有。

Metal 光追按设备、遍历方式及特化标志共享最近 24 个编译结果。同一个键最多同时编译一次，失败后可以重试。Vulkan 光追保留最近 12 份兼容的驱动缓存数据，每份最多 2 MiB。WebGPU 画布保持一个前向管线，按帧回收不再使用的贴图和绑定组。

### 光追纹理绑定

同一张图片的多个 UV 视图共享一个 GPU 图片槽，各自保留 UV 通道、变换和取样设置。改变贴图内容时使用新图片，帧缓存会核对图片所有者。光追默认自动选择绑定方式。实时渲染的资源布局和 PSO 独立维护。

| 光追设备 | 绑定方式 | 当前每次渲染的上限 |
| --- | --- | --- |
| 支持资源 ID 的 Metal Tier 2 | 参数缓冲区中的纹理表 | 1,024 张 |
| 支持 bufferDeviceAddress 的 Vulkan 1.2 | 分页存储的像素数据和 GPU 地址表 | 65,536 张 |
| 其他 GPU | 在同一个存储缓冲区内按偏移读取像素 | 受设备缓冲区和记录地址空间限制 |

以上数量是本库的限制。超出数量或任一边超过 16,384 像素时，整个任务改用打包方式。打包方式保留原始尺寸和纹素边界，独立处理环绕、线性过滤、sRGB 解码和 HDR。存储空间不足会返回错误。可从设备信息的 `bindless_texture_limit_` 查看能力，从渲染结果的 `bindless_texture_count_` 查看本帧通过表读取的图片数。设置 `renderer.options_.allow_bindless_ = false` 可在相同设备上强制使用打包方式。回归测试分别读取 256 张独立图片，逐像素比较两种结果。

## 实时与光追后端

| 路径 | 职责 |
| --- | --- |
| [adapter/backend](adapter/backend) | 实时渲染的 Metal、Vulkan、GLES、D3D12、WebGPU 设备、管线、着色器和提交代码 |
| [tracer/backend](tracer/backend) | 光追的 Metal、Vulkan、DirectX、CUDA、WebGPU 设备、遍历、着色器和调度代码 |
| [scene/capture](scene/capture) | 冻结相机、灯光、几何与材质，按需展开蒙皮、形变、置换和切线 |
| [scene/morph-deltas.h](scene/morph-deltas.h) | 在场景层统一解析形变权重和顶点流偏移，供两条渲染路径使用 |
| [postprocess](postprocess) | 独立校验场景设置、编译颜色节点图，实时模式另行调度图像处理 Pass |
| [svm](svm) | 节点图编译、指令、插口和材质参数布局 |
| [platform/webgpu](platform/webgpu) | Dawn 的原生 API 初始化、资源分配、错误检查与同步工具 |

[实时设备](adapter/backend/webgpu/dawn-device.cc)和[计算光追设备](tracer/backend/webassembly/dawn-tracer.cc)各自按需创建 Dawn 实例、设备和队列。初始化过程只共享进程级函数表。实时读回等待自己的队列，光追保留独立的管线、场景存储和分块回读资源。两套设备仍会竞争同一块 GPU 的计算和内存带宽。

Vulkan 的窗口呈现和 Windows 加载器归 [Vulkan 实时后端](adapter/backend/vulkan) 管理，Wayland 的 EGL 适配归 [GLES 实时后端](adapter/backend/gles/linux) 管理。环境贴图的 GPU 预过滤由 [adapter](adapter/captured-prefilter.cc) 在立方体相机完成采集后调度。

[后端隔离检查](../../benchmark/tests/nerion-shader-isolation.py)会检查跨模式功能宏、目录归属和着色器引用。它沿头文件依赖查找场景、节点图或光追代码间接引入实时帧调度的路径，并禁止两条渲染路径引用对方的设备实现。构建时节点目录、前向着色器和光追内核分别生成在目标缓存的 `svm`、`adapter` 和 `tracer` 中。

## 构建和验证

在 [xmake.config.lua](xmake.config.lua) 的 `NXR_RENDER_FEATURES` 中分别设置 `realtime` 和 `path_tracing`，两项默认开启。

| realtime | path_tracing | 可用功能 |
| --- | --- | --- |
| true | true | 实时、工作台、光追和视口模式切换 |
| true | false | `RealtimeRenderer` 和工作台，省去光追积分器、光追设备和 OIDN |
| false | true | `Renderer` 的 CPU 与可用 GPU 光追，省去图形管线和窗口呈现 |
| false | false | 场景、动画、导入、节点图编译及共享数据处理 |

可在单个构建目录中使用 `--nerion_realtime=y|n` 和 `--nerion_path_tracing=y|n` 覆盖默认值，传 `auto` 恢复读取配置文件。使用 xmake 的 `add_deps("nerion-render")` 会自动传递关闭项的宏 `NXR_RENDER_DISABLE_REALTIME` 或 `NXR_RENDER_DISABLE_PATH_TRACING`。手工链接静态库的应用也要在包含头文件前设置对应宏。只开实时且配置 Dawn 时，场景展开由 `scene/capture` 提供。两个模式都关闭时，节点求值仍可使用 [CPU 图像采样](scene/image-sampler.cc)。配置 Dawn 且启用光追时，可以运行 `xmake run nerion_render_modes --webgpu-compute` 验证 WebGPU 独立提交和像素读回。

关闭实时渲染会排除 `adapter`、`compositor`、后处理帧调度和所有实时 Pass 的实现文件。场景仍能配置后处理效果并用 `PostGraph` 编译 LUT。关闭光追后，`GetTraceSupport()` 对所有设备返回 `UNSUPPORTED`。[构建检查](../../benchmark/nerion-render/xmake.lua)核对实际编译的源文件，[运行测试](../../benchmark/nerion-render/feature-modes.cc)验证能力查询、形变后的可见性和颜色查找表。

以下命令在 macOS 上构建只含实时渲染的版本，并用公开头文件验证场景、材质、实时画面和工作台。将两个开关换成表中其余组合即可测试不同入口。完整的双引擎对照工具需要两个开关都开启。

```sh
python3 benchmark/run-clean.py --nerion_render_only=y -m release \
  --nerion_realtime=y --nerion_path_tracing=n --nerion_backends=metal \
  -- xmake run nerion_render_modes
```

从仓库根目录使用 xmake。安装依赖的路径使用 [选项](options.lua) 配置。独立构建使用 `xmake f -P components/nerion-render` 和 `xmake build -P components/nerion-render nerion-render`。

```sh
python3 benchmark/run-clean.py --nerion_render_only=y -m release -- \
  python3 benchmark/nerion-render/verify.py
```

在 macOS 上使用 Blender 5.1 和 Metal 做同场景测试。严格检查失败仍会保留指定报告并返回非零退出码。

```sh
python3 benchmark/run-clean.py --nerion_render_only=y -m release -- \
  python3 benchmark/nerion-render/verify.py --devices --raster metal \
  --live metal --target-fps 60 --procedural --compare METALRT --compare EEVEE \
  --blender /Applications/Blender.app/Contents/MacOS/Blender \
  --audit cpu --audit cpu-direct --audit metal --report /private/tmp/nerion-comparison.html
```

- 实时基准使用 1280 × 720，预热 12 帧后连续运动 120 帧。耗时包含图参数修改、场景提交、GPU 执行及同步像素读回。计入平均帧率、P95 和超 16.67 毫秒的帧数。默认要求平均至少 60 FPS 且 P95 不超过 16.67 毫秒。另记录预热提交和首次读回。动画最后一帧对比单采样 EEVEE。
- `--live metal --bump` 每帧修改噪声高度图的距离、强度、基础色和粗糙度。测试检查高度导数和镜面颜色贴图的对象身份，预热后新增前向管线会导致测试失败。
- `--live metal --angular` 在相同场景里逐帧编辑 Layer Weight 的 Blend 和地面粗糙度，检查预热后管线构建次数和 UV 贴图复用。
- `--falloff --live metal --live vulkan --live-runs 4 --compare METALRT --compare EEVEE --compare EEVEE_VULKAN` 在透视相机下测试灯光衰减、UV 噪声和发光颜色。每帧编辑平滑参数、发光色和地面材质，检查强度贴图在实时和光追之间共享，预热后不新建前向管线。
- `--ies --live metal --live vulkan --live-runs 4 --compare METALRT --compare EEVEE --compare EEVEE_VULKAN` 测试投影配光和动态发光强度。每帧检查贴图及前向管线复用。报告默认显示原始 EEVEE 结果，可以切换到由 Blender 自行用 Cycles 烘焙 512 × 512 的 IES 光强、再交给 EEVEE 渲染的对照。两次对照使用相同的原始配光文本。
- `--world --live metal --live vulkan --live-runs 4 --compare METALRT --compare EEVEE --compare EEVEE_VULKAN` 测试可见天空、IBL 和反射。两端分别从同一张 256 × 128 线性 RGBA16F 原图和相同的 Background 强度构建环境，Blender 独立采样原图。单色背景的逐节点测试也使用空场景和真实相机。
- `--live metal --compare METALRT --compare EEVEE --fractal` 使用同一套多重分形材质做静帧和动画测试。动画每帧改变第四维、重算 64 × 64 镜面颜色纹理并检查纹理替换。提交、GPU 工作和同步读回计入耗时。预热后前向管线重建会导致测试失败。
- `--live metal --compare METALRT --compare EEVEE --cellular` 测试边界、非整数边数的径向平铺与多层平滑细胞纹理。动画移动相机并更新地面材质，三个球的纹理在构建时烘焙。报告单列场景构建、预热和首帧开销。
- 使用 `--blender` 时，算子对照会记录每组点值的本地 RGB、Cycles RGB 和最大误差。点值失败会令测试最终返回非零状态，仍保留后续设备、帧和图集的检查结果。生成的 HTML 报告可切换查看全部点值或仅失败用例。
- `--live metal --compare METALRT --compare EEVEE --spectral` 使用二维和三维 Gabor 调制三个球的色温、波长、粗糙度和混合因子。实时测试同时移动相机并修改地面颜色和粗糙度。计时不含初次烘焙。
- `--compare METALRT --bump` 保留三个程序材质球，并给地面加上噪声凹凸。静帧的距离为 0.08，强度为 0.7。导出原始节点给 Blender，测量区域不含导出和进程启动。
- `--compare` 使用 512 × 320 的静帧。路径追踪使用 16 SPP 和 4 次反弹，分别预热后测量 5 次中位数。EEVEE 静帧对比用 16 次采样。静帧结果独立于实时帧率。速度比仅对本次设备和场景有效。
- `--audit` 逐个声明输出的每种测试配置检查 3 组输入，每组检查 6 × 6 个内部像素。光追比较线性 RGBA 浮点值，实时比较目标颜色空间下的 RGBA8 量化结果，同时记录量化前的原始帧缓冲差异。最大绝对误差超过 0.0001 即失败。噪声另测 4 种维度、6 种配置、2 个输出及 3 个位置。图集对这些点先乘以 1/8 再加 0.5，拒绝截断的样例，在原始值域判定误差。可用 `--translator` 指向外部 Cycles 的 `blender/shader.cpp`，额外统计翻译器提及的节点名。
- 已完成实时图集比对后，可用 `blender --background --factory-startup --disable-autoexec --python-exit-code 1 --python benchmark/nerion-render/mix-convergence.py -- <图集目录>` 额外检查 `mixSurface` 的收敛。EEVEE [按权重随机选择着色分量](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/engines/eevee/shaders/eevee_nodetree_closures_lib.glsl)，这里把两个兼容的漫反射分量直接加权。脚本对照 1、16、256 次采样，原有逐像素检查仍使用单采样结果。
- `--audit cpu-direct` 对同一套图集使用零次间接反弹，单独检查直接光。它与一次反弹的 `--audit cpu` 各自保存结果。玻璃专项测试使用单个三角形，消除共面接缝对折射阴影的干扰。所有测试保留逐像素最大误差门槛。
- 原生实时后端可选 Metal、Vulkan、D3D12 和 GLES。移动端可指定 `--gles_link=system`，桌面可指定 `--angle_headers`、`--gles_link=dynamic` 和运行时的 `angle_library_directory_`。浏览器用 Emscripten 构建 `nerion_render_webgpu`，参考 [浏览器测试](../../benchmark/nerion-render/webgpu.cc)。浏览器的实时入口是画布提交，路径追踪用 `RenderAsync`。[浏览器验证脚本](../../benchmark/nerion-render/browser.py)使用本机回环地址加载构建好的 JS 和 WASM，附加 `--capture <目录>` 可保留三分支材质修改前后的六张线性 RGBA8 画面。测试在初次绘制后接入世界坐标 X，重新发布节点图并核对两侧颜色、连续参数变化和同一绘制管线的复用。加上 `--compare-study <原生回放 JSON>` 会核对六张完整画面的 SHA-256，默认对照 Dawn，可用 `--backend metal` 切换。浏览器沿用画布的 4× MSAA，原生对照使用单采样。这个平面覆盖整张画布，没有需要覆盖采样的外轮廓。
- 光追 GPU 材质保留原来的五行基础记录，只在使用各向异性时追加切线数据与方向参数。图材质与导入模型使用不同的切线来源。设备测试同时核对默认纹理路径和强制打包路径。逐节点测试保留实际材质参数，在报告中单列无法出图的后端和原因。
- `--audit dawn` 检查 Dawn 实时图集及背景，按 sRGB 转换 EEVEE 的 RGB 后逐色阶比较，透明度保持线性。`--audit webgpu` 检查 WebGPU 光追。Windows 和 NVIDIA 设备还可用 `--audit dx12`、`--audit dx12-compute`、`--audit dx12-rt` 和 `--audit cuda`。
- 路径追踪可通过 `Renderer::CheckBackend` 查询设备。后端包括 CPU、Metal、Vulkan、D3D12、CUDA 和 WebGPU。硬件光追需要支持相应 API 的设备与驱动。设置 `--oidn_root` 后可用 `options_.denoise_ = true` 请求降噪。

### 在本机使用 Dawn

安装版 Dawn 通过 `--dawn_root=<安装前缀>` 提供头文件和 `lib/webgpu_dawn`。使用源码构建的静态库时，指定 `--dawn_root=<Dawn 源码目录> --dawn_build=<含 gen/include 和 dawn_combined 的构建目录>`。启用后可直接创建离屏渲染器，浏览器仍使用画布。

```cpp
WebGpuRenderer preview{1280, 720};
auto image = preview.RenderToImage(scene, camera);  // sRGB RGBA8

Renderer tracer;
tracer.options_.backend_ = TraceBackend::WEBGPU_COMPUTE;
tracer.SetSize(1280, 720);
tracer.SetSampling(16, 4);
auto result = tracer.Render(scene, camera);
```

WebGPU 的覆盖采样数在创建渲染器时固定，默认使用 4 倍 MSAA。单采样离屏渲染用 `WebGpuRenderer preview{1280, 720, 1}`，浏览器用 `WebGpuRenderer preview{1280, 720, "canvas", 1}`。运行时改图不改变采样数。

原生 WebGPU 和浏览器使用相同的阴影设置。下面的例子假定接收面和投影物已经加入场景，场景中心位于原点。

```cpp
scene.shadows_enabled_ = true;
scene.shadow_map_size_ = 1024;
auto sun = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 3.f);
sun->position_.Set(6, 4, 8);
sun->cast_shadow_ = true;
sun->shadow_extent_ = 6.f;
sun->shadow_.radius_ = 2.f;
object->cast_shadow_ = true;
floorMesh->receive_shadow_ = true;
```

`DirectionalLight` 的阴影相机以光源为原点，朝向 `target_`。设置 `shadow_extent_` 时要覆盖接收面与投影物，还要检查 `shadow_.near_plane_` 和 `shadow_.far_plane_`。方向相同的两盏灯可以有不同的阴影覆盖范围。需要随视角调整范围时，可以使用带两级阴影的 `SunLight`。点光源占用六个图块，聚光灯占用一个，每个视图最多支持 24 个图块。图集总尺寸还受到设备最大纹理尺寸限制。

两端均固定使用一个前向管线和一个单采样深度管线。光源移动、相机调整级联范围、投影物移动或图集尺寸变化时会重新绘制深度。刚体投影物的轮廓不变时，修改接收材质、颜色或阴影强度可以复用已有深度。骨骼动画、形态键、位移、透明裁切和局部裁剪的投影物保守地重新绘制。可读取 `preview.ShadowPassCount()` 检查实际提交的深度通道次数。环境光照仍直接采样全景图。

原生 WebGPU 和浏览器默认写入 sRGB。调用 `preview.UseLinearOutput()` 可切换到线性 RGBA8，`preview.UseDisplayOutput()` 恢复 sRGB。该开关同时作用于图材质、背景和天空，不需要重建管线。WebGPU 在片元着色后执行转换，原生合成器的显示模式可先保留 HDR 中间结果，透明场景下两者的混合顺序仍有区别。

在原生后端调用 `renderer.RenderOffscreenAndWait(scene, camera)` 可等待 GPU 完成且不向 CPU 传回图像。它会推进时序效果。需要读取像素时直接调用 `RenderToImage`，两者连续调用会绘制两帧。

`nerion_render_tests --dawn` 验证行对齐、缩放、纹理切换、前向管线复用和计算光追。`verify.py --audit webgpu` 对照 Cycles 的光追图集。离屏读回包含同步等待，不能用它估算实时呈现帧率。

### Windows 上的 DX12

实时使用 `Backend::D3D12`，计算光追和硬件光追分别使用 `TraceBackend::D3D12_COMPUTE` 和 `TraceBackend::D3D12_RAY_TRACING`。同一个 `graph.Compile(...)` 生成的材质可交给这三个入口。切换渲染模式无需修改节点。

```cpp
RealtimeRenderer renderer{1280, 720, {.backend_ = Backend::D3D12}};
auto image = renderer.RenderToImage(scene, camera);
```

在安装了 Windows SDK 的环境中，下面的命令会构建并验证实时管线、材质描述符与 60 帧改图。单独执行测试程序的 `--dx12-bindings` 可以在创建图形设备之前检查数据布局。

```sh
python benchmark/run-clean.py --nerion_render_only=y -m release --nerion_backends=d3d12 -- python benchmark/nerion-render/verify.py --raster dx12 --closure-playback dx12
```

对照 Blender 时在 `verify.py` 参数后追加 `--blender <blender.exe> --program-audit dx12 --closure-audit dx12 --translucent-audit dx12 --refraction-audit dx12 --metallic-audit dx12 --camera-audit dx12 --geometry-audit dx12 --attribute-audit dx12 --color-audit dx12 --report <报告路径>`。可再指定 `--closure-audit dx12-compute`、`--closure-audit dx12-rt` 或 `--closure-audit cuda`。每项均检查实际设备，缺少指定能力时测试会失败。EEVEE 默认法线精度与高精度分别记录，像素超差会保留报告并返回非零。

### 在 Mac 上用 MoltenVK

应用仍然选择 `Backend::VULKAN` 或 `TraceBackend::VULKAN_COMPUTE`。如果指定的库目录只有 `libMoltenVK.dylib`，实时后端直接链接它，光追会打开同一份动态库。目录里同时有 `libvulkan.dylib` 时优先使用 Vulkan Loader，需保证它能找到 MoltenVK 的 ICD。详见 [MoltenVK 运行指南](https://github.com/KhronosGroup/MoltenVK/blob/main/Docs/MoltenVK_Runtime_UserGuide.md)。

下面的例子使用 Homebrew 安装的 Vulkan 头文件、MoltenVK 和 glslang。也可将路径替换成独立 SDK 的实际位置。构建时需要在 PATH 里找到 `glslangValidator` 或 `glslang`，也可以设置 `GLSLANG_VALIDATOR`。

```sh
python3 benchmark/run-clean.py --nerion_render_only=y -m release \
  --nerion_backends=metal,vulkan --tracer_vulkan=y --nerion_parallel=y \
  --vulkan_headers="$(brew --prefix vulkan-headers)/include" \
  --vulkan_libdir="$(brew --prefix molten-vk)/lib" -- \
  python3 benchmark/nerion-render/verify.py --devices --raster vulkan \
  --live vulkan --live metal --live-runs 4 --fractal --audit vulkan --audit vulkan-compute \
  --audit metal-compute --audit metal-rt --compare VULKAN --vulkan-reference METAL \
  --compare EEVEE_VULKAN --compare METAL --compare METALRT --compare EEVEE \
  --blender /Applications/Blender.app/Contents/MacOS/Blender \
  --report /private/tmp/nerion-moltenvk.html
```

- `--live-runs 4` 交替执行四轮，逐轮检查帧预算、前向管线和末帧像素。报告按合并后的帧耗时计算 FPS 和 P95，单列首次启动数据。材质更新 P95 取各轮最高值。
- `--compare VULKAN` 在 Vulkan 计算着色器里遍历 BVH。这里选择同一台 Mac 上的 Cycles Metal 计算作为速度和画质参照。`--compare VULKANRT` 单独要求 Vulkan Ray Query 和加速结构支持，设备不满足时测试失败。可用 `Renderer::CheckBackend(TraceBackend::VULKAN_RAY_TRACING)` 查询。
- `--audit vulkan` 对照 EEVEE。`--audit vulkan-compute`、`--audit vulkan-rt`、`--audit metal-compute` 和 `--audit metal-rt` 对照 Cycles CPU 的浮点参考图。每项都检查实际执行设备，拒绝静默回退。
- Vulkan 和 Metal 光追支持不透明表面的常量粗糙漫反射，采用 [Cycles 的 Fujii Oren–Nayar 与多次散射补偿](https://github.com/blender/blender/blob/v5.1.2/intern/cycles/kernel/closure/bsdf_oren_nayar.h)。单独测试视线和光线在切平面上指向相同、相反方向的情况。粗糙漫反射贴图以及与透射同时使用的情况仍不支持。

### 视口和材质程序验证

- `nerion_render_tests --closures <Blender 可执行文件>` 对比不同光泽宽度、共享分支、两张发光贴图、多路 UV 遮罩与光路运算、独立凹凸和零权重。直接光逐像素检查，间接光、反射事件和离散玻璃透射分别比较 32,768 条路径的平均值。`--closures-devices` 验证可用的光追设备。
- `nerion_render_tests --closure-playback <metal|vulkan|dx12|gles> [ANGLE 目录]` 或 `--webgpu-playback` 在 1280 × 720 下连续更新 60 帧三分支材质。各后端统一使用单采样线性 RGBA8，保留高质量直接光，关闭屏幕空间间接光、反射、环境遮蔽与自动后处理。计时包含改图、编译、绘制和同步读回，预热单独进行。随后改变分支数、接入 UV 遮罩并对照等效的固定和动态发光强度。检查管线复用时区分设备预编译、首次绘制和后续重建。
- 在 `benchmark/run-clean.py` 的构建参数后使用 `-- python3 -B benchmark/nerion-render/playback.py --backend metal --backend dawn --rounds 5 --report /tmp/playback.html` 可比较同一台机器上的原生 Metal 和 Dawn。构建时需启用这两项。加上 `--save-study /tmp/before.json` 保留每轮数据，之后用 `--baseline /tmp/before.json` 在报告中切换两批测量。设备、采样、输出编码、帧数或三张截图的哈希变化时拒绝合并。也可分别指定 `vulkan`、`gles` 和 `dx12`，使用 ANGLE 时附加 `--angle <目录>`。附加 `--blender <路径>` 会按原始节点图在 EEVEE 重建两组各三帧的画面，以两种法线精度逐像素对照，在报告中显示可拖动的默认法线画面对照和两种精度的误差表，出现差异时先保存报告再返回失败。逐像素权重用例在首次绘制后接入世界坐标 X，检查颜色梯度和 PSO 复用。测试交替执行正序与逆序，记录含读回与仅等 GPU 完成的两次回放，逐像素比较预热、第 30 和第 60 帧。旧配置保留设备默认编码与采样，Dawn 只执行前向着色。单个全屏平面上的额外光照通道可能消耗时间却不改变像素。耗时差包含同步和调度开销，不能当作独立的 GPU 拷贝计时。
- `verify.py --blender <路径> --camera-audit <设备>` 比较 4 种轴向深度下的 64 个相机材质。光追采用 1024 SPP，逐像素比较线性 RGBA，容差为 0.0001。另按相机坐标公式对每个像素进行 4 × 4 点高斯积分，分别检查两边的采样误差。发生超差时另渲染行列标记，检查相邻色块对边界的影响。两项复测均保留原始通过数。实时比较 EEVEE 的最终输出色阶。另用 `--raster <设备>` 在连续平面上测试 8 次改线、相机移动、投影变化和快照恢复，逐像素校验坐标并检查 PSO 构建计数。
- `verify.py --blender <路径> --metallic-audit <设备>` 用同一节点池发布 64 个金属材质快照，比较 F82、复折射率、单次与多次 GGX、棋盘图和混合分支。光追按线性 RGBA 最大绝对误差 0.0001 判定，实时按 RGBA8 逐色阶判定。
- `verify.py --blender <路径> --displacement-audit <设备>` 对照 8 种高度表达式、2 个测量空间、4 组旋转和非均匀缩放的全部 64 个色块。比较包含每个 8 × 8 色块的边缘。实时目标使用 EEVEE 的两种法线精度，同一次原生读回分别对照两幅参考图。加上 `--raster <设备>` 还会验证参数编辑、跨池替换、旧快照恢复和预热后的 PSO 复用。
- `verify.py --blender <路径> --toon-audit <设备>` 分别测试只改变顶点法线和实际倾斜网格的两种场景。实时后端另测方向光阴影相机覆盖整个网格的版本，保留默认范围的结果。每个场景独立比较 16 张节点图、4 个角度和全部 4096 个像素。
- `verify.py --webgpu-shadow-live --live-runs 3 --report <报告.html>` 在原生 Dawn 上每轮预热 12 帧，测量 120 帧。逐帧改图，每四帧移动一次屏幕外的投影物，核对亮处和暗处的像素、深度通道次数和前向管线复用。计时包含同步读回。
- `verify.py --toon-live <设备>` 在 1280 × 720 下逐帧替换节点池和光路驱动的颜色，修改反射范围和柔边，每两帧切换模式。计时包含编译、绘制和同步读回，检查颜色和 PSO 重建次数。
- `verify.py --blender <路径> --wireframe-audit <设备>` 同时测试正交和透视相机。每台相机将 16 张节点图应用到 4 种网格上，逐像素比较世界单位、像素单位、零线宽、动态 UV 线宽和下游组合。节点图集显式关闭自动 FXAA，保留三角形边缘的原始输出。
- `verify.py --wireframe-live <设备>` 在 1280 × 720 下逐帧交替使用两个节点池、改变线宽，每两帧切换单位。预热 12 帧后测量 120 帧，包含编译、绘制和同步读回。每帧核对边缘连续 12 个像素的 RGB，从首帧开始检查管线复用。
- `verify.py --blender <路径> --audit cpu --world-output-audit cpu` 同时检查世界节点和光路分流。后者比较 12 对相机直视和镜面反射画面，每张都检查全部 8 × 8 个像素，线性 RGBA 的误差上限为 0.0001。
- `verify.py --world-output-live metal` 在 1280 × 720 下逐帧修改天空，每六帧切换环境照明。预热 12 帧后测量 120 帧，检查两处天空、平面中心的光照响应、预过滤资源复用和管线重建次数。
- `verify.py --blender <路径> --named-attribute-audit <设备>` 比较 64 个 Attribute 用例，覆盖网格颜色、UV、对象、实例回退、场景属性、缺失值和下游组合。光追额外对照解析积分、提高采样数的参考图和边界标记，原始判定保持不变。用 `--raster <设备>` 检查属性改名和跨节点池替换时的 PSO 复用。
- `verify.py --named-attribute-live <设备>` 在 1280 × 720 下每帧交替读取两个对象属性，用命名 UV 和动态相位计算位移。预热 12 帧后测量 120 帧，包含编译、绘制和同步读回，逐帧核对三处 RGB 和管线重建计数。
- `verify.py --blender <路径> --tangent-audit <设备>` 比较四种姿态下的 64 个材质，覆盖三条径向轴、UV 层选择、缺失层及其下游组合。配合 `--raster <设备>` 验证实时改名、更换节点池、原图恢复和 BlendShape。
- `verify.py --tangent-live <设备>` 在 1280 × 720 下逐帧修改沿 UV 切线的位移。预热 12 帧后测量 120 帧，计时包含发布材质和同步回读，逐帧核对 RGB 以及管线重建计数。
- `verify.py --blender <路径> --vector-displacement-audit <设备>` 比较四种姿态下的 64 个材质，包括镜像 UV、三个空间、连接上游位移以及混合权重。加上 `--raster <设备>` 检查运行时镜像实例、参数更新、跨节点池替换和快照恢复。单列首次切换绕序产生的管线数。
- `verify.py --vector-displacement-live <设备>` 逐帧修改切线空间偏移，检查三处采样点的 RGB 三个分量。计时条件与下面的高度位移测试相同。
- `verify.py --displacement-live <设备>` 用一张全屏平面测试动态 UV 位移材质。单采样线性 RGBA8，预热 12 帧，再连续测量 120 帧。每帧更改余弦相位并在三处检查像素，统计编译、提交及同步读回，单列材质更新时间。这个基准不含屏幕空间效果或后处理。设备可以选 `metal`、`vulkan`、`gles`、`dx12` 或 `dawn`。
- `verify.py --blender <路径> --transform-audit <设备>` 将三种向量类型、九种来源与目标组合、五张复合图分别置于四组非均匀缩放及旋转下。每个设备比较全部 128 个色块。加上 `--raster <设备>` 检查移动相机、修改对象变换和切换目标空间后的逐像素结果及 PSO 重建次数。
- `verify.py --blender <路径> --object-audit <设备>` 比较 16 张图在 4 组对象输入下的所有像素，覆盖父级位移、通道拆分、索引、随机值、重复操作数和混合着色器。实时比较 EEVEE 的 RGBA8 并保留量化前差值。光追比较 Cycles 的线性浮点 RGBA。加上 `--raster <设备>` 检查 12 次动态编辑、4 次节点池替换和 PSO 复用。
- `verify.py --blender <路径> --color-audit <设备>` 先编译 16 张图，再分别绑定常量色、渐变色、无颜色和零 Alpha 彩色网格。对照保留全部像素。光追保留 1024 SPP 的主结果和像素积分，另用相同种子和阈值将 Cycles 提高到 16384 SPP，复测同一张本库图像。实时分别检查两种法线精度。连续编辑测试检查增删颜色层、改名、换插口、调整强度和回放旧快照后的图像与管线构建次数。
- `verify.py --blender <路径> --attribute-audit <设备>` 比较 64 张折面材质。两个网格岛在折线处共用位置、各自保留顶点索引。测试覆盖重心坐标、切线、曲率、岛随机值和混合权重。光追以 1024 SPP 对照 Cycles，报告另按像素覆盖范围计算解析积分。实时用单采样对照 EEVEE，分别报告普通和高精度法线结果。
- `verify.py --blender <路径> --geometry-audit <设备>` 测量 4 行、每行 16 张几何材质。Cycles 严格对照保留边缘像素，另按像素覆盖范围计算几何与角度公式的解析值。EEVEE 分别测试默认和高精度法线。实时设备测试还会在首次绘制后新增几何节点，交替改接插口、调整强度、翻转网格，并检查旧快照和 PSO 构建次数。
- `nerion_render_tests --refraction <Blender 可执行文件>` 检查折射采样、直射光和透射后的光线路径。`verify.py --blender <路径> --refraction-audit <设备>` 测量四档粗糙度下的 16 种折射图，保留平滑法线和共面阴影下的主结果。关闭阴影以及进一步改用几何法线的结果单独列出。实时回归还会在首次绘制后修改 8 次折射参数、跨节点池替换 8 次，逐帧检查旧快照及 PSO 构建次数。
- `nerion_render_tests --groups` 验证组接口、嵌套修改、世界、预览、调色、贴图缓存及快照生命周期。`verify.py --blender <路径> --group-audit <设备>` 比较 16 种组合在 4 组输入下的全部像素。参考端独立创建 Blender 节点组。实时比较两种 EEVEE 法线精度，光追保留 Cycles 默认结果与单独的直射光对照。加上 `--group-audit cpu --closure-convergence` 可单独测量 4 个混合表面在不同采样数和随机种子下的误差。
- `verify.py --blender <路径> --translucent-audit <设备>` 对照 64 组背光材质。Cycles 另做关闭共面网格投影的单变量复测，保留默认阴影下的全部超差。使用 `--closure-audit cpu --closure-convergence` 对混合材质额外比较四个随机种子下 128、1024 和 4096 SPP 的 RGB 均方根误差和跨种子标准差。
- `nerion_render_tests --closure-audit <已有的空目录> <设备> [ANGLE 目录]` 生成 64 组混合材质的原始场景包和图像。`--programs` 使用相同参数生成 512 组组合图。实时设备可选 `metal`、`gles`、`vulkan`、`dx12`、`dawn`。光追设备可选 `cpu`、`metal-compute`、`metal-rt`、`vulkan-compute`、`vulkan-rt`、`dx12-compute`、`dx12-rt`、`cuda`、`webgpu`。每个后端使用独立目录。用 `blender -b --factory-startup --disable-autoexec --python-exit-code 1 -P benchmark/nerion-render/program-audit.py -- <目录> <CPU|EEVEE>` 检查全部像素。CPU 表示使用 Cycles 作为光追参考，EEVEE 对应实时。默认结果超差时脚本保留 `results.json` 并返回非零。对共面图集，Cycles 额外记录仅采样太阳直射时的误差，保持发光面可见。该对照单独记录在 `directControl`，不影响默认判定。

`nerion_render_tests --light-path <Blender 可执行文件>` 分别检查相机、透明穿越、单次与连续透射、透射后穿越透明面、嵌套材质和共用贴图。每个 16 × 16 图像逐像素对比 Cycles。漫反射、光泽反射和直接光另外使用 32 SPP，逐像素核对事件标记与深度通道是否一致，并单独限制两端 8192 条路径的平均辐射亮度差小于 0.01。GPU 与 CPU 的同场景均值差必须小于 0.001。

组合对照覆盖 16 个固定种子生成的共享子图、41 个标量算子、30 个向量算子、18 种跨节点组合、7 组边界测试、15 个 Light Path 输出和 1 组嵌套光路材质。每个图使用 4 个入射角，总计 512 个 8 × 8 色块。保留所有边缘像素。光追使用 128 SPP，线性 RGBA 最大允许误差为 0.0001。超差时额外用 Cycles 渲染行列标记，检查同一像素是否混入相邻材质，原始结果保持不变。实时使用同一张原生画面分别对比 EEVEE 默认法线和高精度法线，Metal 使用线性 RGBA8，Dawn 对 RGB 做 sRGB 编码后比较 RGBA8，均要求逐色阶相等。实时组合测试还记录 128 × 256 首帧及后续 60 帧，要求只创建一个 PSO，后续帧不得重建。独立的 1280 × 720 动画基准包含改图、绘制和同步读回。参见 Blender 5.1.2 的[法线存储格式](https://github.com/blender/blender/blob/v5.1.2/source/blender/draw/intern/mesh_extractors/extract_mesh_vbo_lnor.cc)。任意一组超差会保留报告并返回非零状态。

```sh
python3 benchmark/run-clean.py --nerion_render_only=y -m release -- \
  python3 benchmark/nerion-render/verify.py --program --live metal \
  --program-audit cpu --program-audit metal --program-audit metal-rt \
  --blender /Applications/Blender.app/Contents/MacOS/Blender \
  --report /private/tmp/nerion-programs.html
```

- `nerion_render_tests --viewport <目录>` 会用同一张材质图和同一个相机输出实时、后处理、棚灯、法线、线框和光追六张 PNG。
- `nerion_render_tests --angular <Blender 可执行文件>` 在 16 × 16 发光平面上逐像素比较 CPU 和 Cycles 的线性 RGBA，最大绝对误差必须小于 0.0001。
- `nerion_render_tests --raster metal` 验证拓扑变化、参数修改、缓存命中、大于 4 KiB 的参数上传和视口切换。`--dawn` 验证原生 WebGPU 前向和计算，`--devices` 验证可用光追后端。
- `nerion_render_performance <目录> LIVE_PROGRAM metal` 在 1280 × 720 场景逐帧更新相机、Layer Weight 和粗糙度，记录 12 帧预热后的 120 帧耗时。使用同一份场景导出运行 EEVEE 对照，帧率和图像误差分开报告。

## 当前边界

部分实现参考了旧模块。实际对照使用独立的 Blender 进程和导出的场景数据。当前节点目录只覆盖一部分着色节点，测试的输入也有限。体积、毛发、视角相关的完整图、任意 BSDF 混合和曲线的全部插值模式仍有缺口。贴图烘焙会限制动态范围及空间分辨率，各硬件积分器可用的材质特性也不同。WebGPU 的实时光照与后处理能力尚未达到原生后端的范围。达到 EEVEE 和 Cycles 相同画质及十倍速度仍需进一步验证。
