# Picasso

Picasso 是一个 C++20 矢量渲染器，提供 CPU 光栅器和可选的 XPU 离屏 GPU 后端。接入时包含 `components/picasso/picasso.h`。绘制通过 `Canvas`，颜色、渐变、描边、混合、采样和抗锯齿通过每次绘制接收的 `Paint` 设置。

```cpp
#include "components/picasso/picasso.h"

using namespace XOS::Picasso;

Image image(320, 240);
auto canvas = Platform::CreateCanvas(image);
Paint paint;
paint.SetColor(42, 110, 194);
paint.SetAntialias(true);
canvas.DrawRect({16, 16, 96, 48}, paint);
canvas.SavePng("frame.png");
```

## 模块

- [core](core/) 提供 `Canvas`、`Paint`、合成和光栅化入口。关闭抗锯齿时使用定点扫描转换，开启时按面积生成 8 位覆盖率。
- [xpu](xpu/) 复用核心层的 `Canvas`、`Paint`、`Path` 和绘制状态，在 [xpu/core](xpu/core/) 中组织三角化、边缘覆盖和提交队列。原生接口与着色器在 [xpu/backend](xpu/backend/)，设备初始化在 [xpu/platform](xpu/platform/)。
- [geometry](geometry/) 包含路径、变换、裁剪、覆盖积分、布尔运算、描边和字形轮廓。布尔结果可继续填充和描边。
- [images](images/) 管理位图、图像采样、像素格式转换和 PNG 输出。可选使用外部 `stb_image` 加载 PNG、JPEG 等格式。
- [effect](effect/) 提供高斯模糊、投影、灰度、饱和度、反色和自定义 RGBA 色彩矩阵。模糊支持独立的横纵标准差、透明或钳位边界，以及快速近似和离散高斯两种模式。
- [opt](opt/) 提供可关闭的 SIMD 实现。纯色合成、图像合成和 RGBA 导入覆盖 SSE2、AVX2、NEON 和 WebAssembly SIMD128。灰度、预乘反色和可精确表示为 1/256 步长的饱和度调整（0 至 16 倍）覆盖 SSE2、NEON 和 WebAssembly SIMD128，精确与快速模糊均有 Arm NEON 路径。纯色填充和 RGB565 显示输出支持 SSE2、NEON 和 WebAssembly SIMD128；RGB565 导入按格式整行解包。精确高斯在定点误差可能影响舍入时保留双精度计算。
- [platform](platform/) 放置各平台的窗口或显示提交实现。桌面和移动后端只负责把 CPU 像素交给已有窗口。

## GPU 后端

在 [xmake.config.lua](xmake.config.lua) 中用 `XOS_PICASSO_ENABLE_XPU` 统一控制。默认开启，各后端的布尔值保存在 `XOS_PICASSO_XPU_BACKENDS`。命令行可用 `--picasso_xpu=n` 关闭全部 GPU 源码和相关链接，或通过 `--picasso_xpu_metal=n`、`--picasso_xpu_gles=n`、`--picasso_xpu_vulkan=n`、`--picasso_xpu_d3d12=n` 分别关闭。仅在目标平台和 SDK 支持时加入相应实现。关闭 C++ 异常的构建使用 CPU。通过 xmake 依赖 `picasso` 即可，启用 GPU 时库和调用方会同时定义 `XOS_PICASSO_HAS_XPU`。

```cpp
#include "components/picasso/picasso.h"

using namespace XOS::Picasso;

#if defined(XOS_PICASSO_HAS_XPU)
Canvas canvas(640, 480, Xpu::Backend::AUTOMATIC);
Paint paint;
paint.SetColor(42, 110, 194);
paint.SetAntialias(true);
Path path;
path.MoveTo({24, 48});
path.CubicTo({24, 12}, {132, 12}, {132, 48});
path.Close();
canvas.Draw(path, paint);
canvas.Flush();
auto image = canvas.Readback();
#endif
```

`Flush()` 提交绘制，`Wait()` 等待队列完成，`Readback()` 返回独立的预乘 ARGB 图像。`Target()` 按需同步到画布持有的 CPU 图像。外部设备仍由调用方管理，保持设备与队列有效到画布析构，串行访问同一队列。示例见 [外部上下文测试](../../benchmark/picasso/xpu/)。

| API | 传给 Canvas 构造函数的第三个参数 |
| --- | --- |
| Metal | `Xpu::HostContext{Xpu::Backend::METAL, nullptr, device, queue}`，使用 `__bridge void*` 传入对象 |
| D3D12 | `Xpu::HostContext{Xpu::Backend::D3D12, nullptr, device, directQueue}` |
| Vulkan | `Xpu::HostContext{Xpu::Backend::VULKAN, physicalDevice, device, queue, familyIndex}` |
| GLES 3 | `Xpu::HostContext::ForGles(resolve, data)`，回调类型为 `Xpu::HostContext::Proc (*)(void*, const char*)` |

GLES 默认由宿主提供全部入口，渲染库无需链接 GL 或 EGL。调用方须在创建、提交、读回和销毁时保持同一上下文为当前上下文。外部 GL 调用改变状态后调用 `canvas.resetStatus()`，下一次提交或读回会重新绑定所需状态。将 `XOS_PICASSO_GLES_LINK` 设为 `true` 或传入 `--picasso_xpu_gles_link=y` 可用 `Xpu::Backend::GLES` 直接使用已链接函数。显式提供的解析器始终优先。

同一画布的子图层共享编译好的管线。外部设备上需要反复创建画布时，可为同一录制线程和逻辑设备保留一个 `Xpu::PipelineCache`。宽高变化不会重编译。颜色附件、滤波临时存储和提交状态彼此独立。

```cpp
Xpu::PipelineCache pipelines;
auto host = Xpu::HostContext::ForGles(resolve, data);
host.pipeline_cache_ = &pipelines;
{
    Canvas first(640, 480, host);
    Canvas second(800, 600, host);
}
pipelines.Reset();
```

`Hits()` 统计自上次清空后复用管线的根画布次数。清空缓存后，已有画布仍持有其管线。外部设备销毁前要释放画布并清空或销毁缓存。GLES 解析器和回调参数不能唯一标识当前上下文，每个 GL 上下文须使用独立缓存，释放时保持原上下文为当前上下文。切换逻辑设备或解析器前调用 `Reset()`。这与恢复 GL 绑定的 `canvas.resetStatus()` 相互独立。

内部创建的 Metal 和 D3D12 设备按 API 在每个录制线程各保留最近一套管线。内部 Vulkan 设备只在其生命周期内共享管线和 `VkPipelineCache`。直接链接的 GLES 在同一根画布及其子图层间共享程序。

构造画布时确定后端，保存图层、恢复、提交和读回不会改变它。指定后端未编译或初始化失败时直接报错。`AUTOMATIC` 只按编译配置选择一次，顺序为 Metal、D3D12、Vulkan、直接链接的 GLES。选定后若驱动初始化失败，原错误直接返回给调用方。外部 GLES 缺少纹理上传函数时仍可绘制纯色几何，图像上传会抛出 `Xpu::UnsupportedOperation`。

- `Canvas(Image&)` 在 CPU 上绘制，不创建设备和队列。关闭 XPU 可单独构建 CPU 版本。
- `Canvas(width, height, backend)` 和 `Canvas(width, height, host)` 使用设备附件。根画布和离屏图层只保留尺寸信息，显式调用 `Target()` 才创建并同步主机快照。`Readback()` 返回单独的图像。
- 缺少着色器、图层或所需滤波范围时，调用会抛出 `Xpu::UnsupportedOperation`。调用者可以据此选择其他处理方式。画布不会隐式调用软件合成器或上传软件绘制的整帧。设备初始化、分配和提交失败会报告对应异常。

两种画布共享路径、绘制状态和几何计算。主机仍负责录制、裁剪、三角化、准备上传和提交。在 Canvas 网格路径上，共享几何扫描程序计算轮廓覆盖率，生成带有顶点覆盖率的三角形带。底层三角化器也提供普通三角形和带半像素偏移的羽化边界。GPU 插值并对目标像素着色和混合，不依赖 MSAA。

XPU 三角剖分源码基于 Skia chrome-m144 的 Ganesh 实现改写，随 Picasso 一起构建。[BSD 许可](xpu/core/LICENSE)

整数平移下的纯色 Region 填充直接遍历互不相交的矩形带，每个可见矩形提交两个三角形。Source Over 和全不透明度的 Source、Clear 操作支持设备提交。Region 裁剪仅在几何运算需要时构建轮廓。完全可见且无平移的区域可以复用最近一次独立绘制的网格，缓存限制为 128 至 65,536 个矩形。旋转、分数平移与描边继续处理完整轮廓，以避免在内部接缝重复混合。

四种 GPU 后端共用 Canvas、Paint、路径网格和羽化覆盖率。可编程画笔支持线性、双圆径向和圆锥渐变、图像图案、仿射图像和独立变换的遮罩画笔。图层与画笔支持从 `CLEAR` 到 `HSL_LUMINOSITY` 的 29 种混合运算。前景和背景可以独立模糊，背景滤镜会读取图层裁剪范围外的父画布像素。Vulkan 与 D3D12 对整数平移的普通图像仅复制与图像相交的目标区域。

GLES 需要宿主函数表提供纹理、采样器、帧缓冲和着色器参数接口。Vulkan 的空间滤波需要支持计算的图形队列，暂存数据须符合设备的存储缓冲区限制。D3D12 需要直接队列和 Shader Model 5。Metal 的可编程画笔需要帧缓冲读取。GLES、Vulkan 和 D3D12 的画笔参数表最多容纳 248 个渐变色标，作为遮罩画笔时最多 232 个。超过容量时抛出 `Xpu::UnsupportedOperation`。极大坐标的纹理变换可能使用单精度坐标计算。各后端的实机能力需要分别运行[宿主测试](../../benchmark/picasso/xpu/effects.md)验证。

在仓库根目录运行 `python3 benchmark/run-clean.py -y -m release --picasso_xpu_only=y -- xmake run picasso-xpu-tests` 验证支持自动创建设备的后端。GLES 需通过宿主测试提供当前上下文。GPU SDK 路径可用 `--picasso_xpu_include` 和 `--picasso_xpu_libdir` 指定。

macOS 上使用 `--picasso_xpu_reference=<Skia 源码目录>` 配置带 Graphite 的 `out/xcross` 对照构建，`--picasso_xpu_cairo=<安装前缀>` 可增加 Cairo CPU 对照。运行 `xmake run picasso-xpu-comparison --require-3x` 对所有测量项执行速度验收。该目标单独链接参考库。路径场景使用同一条双三次曲线，在 1280×720 画面平移绘制 800 次。预热后统计 25 轮中位数，分别列出每帧和每 8 帧等待 GPU 的结果。计时不含读回。输出同时报告差异像素数、单通道误差超过 16 的像素数、最大误差和参考图的半透明像素数。

运行 `xmake run picasso-xpu-comparison --regions` 可单测 Region。每组对照包含同一组矩形的重复绘制和两组预生成区域的交替绘制，分别标记为 `alternate=0` 和 `alternate=1`。每次计入清屏、绘制以及 GPU 提交和等待，准备区域和像素读回在计时范围之外。CPU 与 GPU 分别核对 Skia 对应后端的最终画面，出现任一像素差异即失败。

## 绘制与查询

`canvas.DrawPaint(paint)` 使用纯色、渐变或位图图案填满当前裁剪区。可用 `paint.SetOpacity(128)` 绘制半透明内容。`canvas.DrawMask(mask, origin, paint)` 使用位图的 Alpha 控制画笔覆盖率，支持变换、双线性采样、裁剪和图层。遮罩边界外的 Alpha 为零。对于源入、源出、目标入和目标顶置四种算子，零覆盖源也会影响裁剪区内的目标像素。需要直接初始化整个目标时使用 `canvas.Clear()`。

`Paint::SetOperator` 支持 29 种合成算子，包含 Porter–Duff、加法、饱和加法、正片叠底、滤色、叠加、明暗、颜色减淡与加深、强光、柔光、差值、排除和四种 HSL 模式。公开接口接收预乘 ARGB，带遮罩的宽精度混合在最终存回时量化。

用 `paint.SetImagePattern(image, ImageExtend::REPEAT, imageToUser)` 设置位图图案。设置时复制一次源像素，后续绘制及画笔副本共享快照。支持透明外延、钳位、平铺、镜像平铺，以及最近邻和双线性过滤。

`path.Bounds()` 返回包含曲线极值的局部边界。`path.Contains(point, rule)` 测试填充区域，`path.ContainsStroke(point, style)` 测试描边区域。`a.Combine(b, PathOperation::INTERSECTION)` 返回独立路径，可直接传给 `canvas.Draw()`。路径默认使用非零绕数，布尔结果使用奇偶填充。绘制、命中测试、裁剪和下一次运算默认通过 `FillRule::PATH` 继承路径规则，也可以显式指定其他规则。

CPU 灰度抗锯齿在设备空间中处理曲线轮廓的连接点。纵坐标向最近的四分之一像素采样行移动，移动量不超过原距离的一半，也不超过绘制容差的一半。在采样行分界前的 1/256 像素内连续过渡。每段曲线按实际端点位移扣减细分容差。纯直线轮廓、布尔结果的原始命令、命中测试、虚线细分、二值扫描和 XPU 三角化保留各自的坐标。

需要处理运算失败时用 `TryCombinePaths(a, b, op)`。成功的空集返回一个不含命令的 `Path`，无法闭合或超过求解预算时返回 `std::nullopt`。`CombinePaths` 与 `Path::Combine` 在这种情况下报告运行时错误。旧的容差参数仍检查范围，曲线求交失败时不会把曲线改成折线。构造命令数已知的路径时，可用 `path.ReserveCommands(n)` 预留空间。

默认布尔实现采用本地改写的 Skia m144 PathOps 算法和部分派生代码，见[内核说明](geometry/boolean/README.md)与[许可](geometry/boolean/LICENSE)。默认接口保留参考实现的输出顺序，包括同一轮廓重复经过接触顶点的情况。希望将重复顶点拆成独立闭环时，可以调用 `TryCombineSimplePaths`。两种模式均可直接交给 CPU 绘制。

## 命令录制与回放

`CanvasRecorder` 接收逻辑宽高。用 `GetCanvas()` 借用录制画布，已有的 Canvas 绘制函数可以直接接入。调用 `Replay(destination)` 可立即绘制当前记录。调用 `Finish()` 会把命令和资源转交给可独立保存的 `CanvasPicture`，同时把录制画布重置为空。

```cpp
CanvasRecorder recorder(320, 240);
Canvas* drawing = recorder.GetCanvas();
Paint ink;
ink.SetColor(42, 110, 194);
drawing->DrawRect(16, 16, 96, 48, ink);
auto picture = recorder.Finish();

Image output(640, 480);
Canvas destination(output);
destination.Concat({.xx_ = 2, .yy_ = 2});
picture.Replay(destination);
```

回放以接收画布当前的矩阵和裁剪为边界，完成后恢复它们。独立图片可以嵌套，同一份图片可以同时回放到不同的目标。路径和画笔在录制时保留，文字保留排版后的矢量轮廓。传入可变 `Image` 时会捕获当时的像素，传入 `ImageSnapshot` 绘图可直接共享只读像素。录制透明图层和背景模糊时保留绘图命令，在回放目标上实际合成。读取录制画布的 `Target()` 或保存 PNG 时才会生成预览像素。图层尚未恢复时，预览显示已提交到根画布的内容，完成的图片在回放末尾会合成仍打开的图层。

## 整数区域与脏区域

`PixelRect{left, top, right, bottom}` 表示左闭右开的整数像素范围，上边包含、下边排除。`Region` 合并重叠区域并保留孔洞。可用 `Union`、`Intersect`、`Subtract`、`Xor` 和 `Combine(other, PathOperation::REVERSE_DIFFERENCE)` 做集合运算，用 `Contains` 和 `Classify` 做命中测试。显示驱动可直接遍历 `Rectangles()` 获取互不重叠的更新范围。

```cpp
Region dirty(PixelRect{10, 12, 90, 40});
dirty.Add({55, 22, 126, 48});
Region visible = path.ToRegion(dirty, FillRule::EVEN_ODD);
Path outline = visible.ToPath();

canvas.Save();
canvas.Clip(dirty);
canvas.Clear(dirty, 0xff101820);
canvas.DrawRegion(visible, paint);
canvas.Restore();
```

`Clear(region, color)` 和 `Clip(region)` 接收根画布的设备像素坐标，在图层内会自动换算原点；局部清除遵守当前裁剪。无区域参数的 `Clear(color)` 初始化整个当前目标。`DrawRegion` 则遵守当前用户变换及 Paint。`Path::ToRegion` 在给定裁剪内使用与关闭抗锯齿绘制相同的二值扫描转换。`Region::ToPath` 追踪外边界和孔洞，可直接用于描边。转换受 Path 的 ±1,048,576 坐标范围约束，转换后的轮廓沿整数像素边缘。

## SVG 绘制

```cpp
Image image(48, 48);
auto canvas = Platform::CreateCanvas(image);
auto icon = SvgDocument::Parse(R"SVG(<svg viewBox="0 0 24 24">
  <path fill="#146dd1" d="M2 2h20v20H2z"/>
</svg>)SVG");
icon.Draw(canvas);
canvas.SavePng("icon.png");
```

可重复使用同一份解析结果。`Draw(canvas, rect)` 在画布当前用户坐标中指定放置范围，并保留原有的变换和裁剪。没有 `viewBox` 时，按文档宽高映射到目标矩形。该入口支持 SVG 路径、基本形状、变换、内联样式、文档内形状引用、渐变、裁剪和图层透明度。

目前覆盖常用静态矢量图标。SVG 文本、样式表选择器、内嵌图片、图案、遮罩、滤镜、标记、动画和外部资源仍待实现。`SvgDocument::Parse` 遇到不支持的渲染元素会按构建配置抛出异常或调用错误处理器。

## 图像特效链

`ImageEffects` 按添加顺序处理原图，支持颜色变换、高斯模糊和投影。下面的画笔可以直接绘制 `Image` 或 `ImageSnapshot`，也能录制到 `CanvasPicture`。

```cpp
ImageEffects effects;
effects.Add(ColorFilter::Brightness(1.25));
effects.Add(ColorFilter::HueRotate(0.3));
effects.Add(GaussianBlur(2.5, 0.75, BlurQuality::EXACT, BlurEdge::TRANSPARENT));
effects.Add(DropShadow({2, 2}, 1.5, 0x80302010));

Paint imagePaint;
imagePaint.SetImageEffects(&effects);
canvas.DrawImage(snapshot, {16, 12}, imagePaint);
imagePaint.SetColor(0xff2864ba);
canvas.DrawMask(snapshot, {160, 12}, imagePaint);
imagePaint.SetImageEffects(nullptr);
```

- 亮度 `Brightness` 和对比度 `Contrast` 使用非负倍数，1 保持原值。色相旋转 `HueRotate` 使用弧度。棕褐色 `Sepia` 和透明度 `Opacity` 的参数范围为 [0, 1]。还可以插入灰度、反色、饱和度或自定义 4×5 RGBA 矩阵。
- `SetImageEffects` 保存当前序列的副本。后续修改构建对象不影响画笔和已录制的命令。传入空序列或 `nullptr` 清除设置。图案填充和离屏图层仍使用各自的配置。
- 每一步都在源图坐标中计算，输出与输入等大，保留每一步的预乘字节取整。投影超出原图的部分会被裁掉。需要完整光晕时，在源图周围预留透明边距。遮罩先执行整条链，再提取结果的 alpha。
- `effects.Apply(source)` 显式在 CPU 上生成图像。将特效绑定到画笔时，由目标画布的后端执行。GLES、Vulkan 和 D3D12 可以在整数平移时合并一次模糊或阴影与随后的颜色处理。多段特效在同一队列上交替使用最多两张源图尺寸的临时附件，最后再做图像变换、遮罩着色及画布合成。分数偏移阴影对已经着色的四个采样点执行双线性插值。

可用[特效和接口冒烟测试](../../benchmark/picasso/xpu/smoke.md)复查图片、快照、遮罩、录制和图层组合。

## 离屏图层和变换

```cpp
Paint effect;
const GaussianBlur background(6.0, BlurQuality::FAST, BlurEdge::CLAMP);
const GaussianBlur content(1.25);
const auto gray = ColorFilter::Grayscale();
effect.SetBackgroundBlur(&background);
effect.SetContentBlur(&content);
effect.SetLayerColorFilter(&gray);
effect.SetOpacity(224);

canvas.SaveLayer({16, 16, 160, 96}, effect);
canvas.DrawRect({32, 32, 80, 40}, paint);
canvas.Restore();
```

单独设置前景模糊时，CPU 和设备画布对较大的 `FAST` 图层采用同一套缩放规则。图层宽高分别至少 128 像素，面积至少 65,536 像素，两个方向的标准差都在 8 到 64 之间且相差不超过两倍时，逐级将宽高减半，直到较大的标准差不超过 4。每级保留奇数尺寸的末行和末列，按指定边界规则取样。低分辨率下执行可分离高斯卷积，恢复原尺寸后再做颜色调整、裁剪和混合。

这项优化会改变符合条件的 `FAST` 图层像素，尤其是细线和靠近边界的内容。独立调用 `GaussianBlur::Apply`、图像特效链和背景模糊均保留原尺寸。要求离散高斯卷积时使用 `BlurQuality::EXACT`。

原尺寸 `FAST` 模糊分别选择横纵滤波核。标准差小于 2 像素时采用离散高斯。其余情况先将 `3 × sqrt(2π) × σ / 4` 四舍五入为窗口宽度。当宽度为 4、5 或 6 时，合并三次盒式滤波。前两个窗口等宽，最后一个窗口取不小于该宽度的最小奇数。每个方向只在完成加权求和后舍入一次，恰好半个单位时向下取整。这会改变短核的输出和取样范围。更宽的核沿用三次滑动平均。

对视频帧或其他持续变化的像素，可以让工作区跨帧复用。相同尺寸和卷积参数的连续调用可复用转置图、扫描行和权重。每个并发调用需要独立工作区，`Release()` 可在界面退出时归还内存。

```cpp
GaussianBlur blur(2.0, BlurQuality::EXACT);
BlurWorkspace scratch;
blur.Apply(source, destination, scratch);
```

对于固定素材，`ImageSnapshot snapshot(source)` 在创建时复制可见像素。调用 `blur.Apply(snapshot, destination)` 可复用最近一次滤镜结果，命中时仍完整写回目标。也可以用 `auto pixels = blur.Apply(snapshot)` 取得共享只读结果。快照的第二个构造参数按字节限制保留的滤镜像素，默认 4 MiB，传入 0 即关闭保留。

从 RGBA、外部像素布局或编码文件直接建立只读素材，可以使用 `ImageSnapshot::FromRgba`、`FromPixels`、`Decode` 和 `Load`。解码结果直接转入快照。快照按资源身份和完整滤镜参数复用，同一个结果可通过 `blur.Apply(snapshot)` 取得，命中时无需扫描源图或写回画布。

对于应用管理的可变表面，调用 `image.UsePixelNotifications()` 后按像素版本复用滤镜。Canvas 绘制及重新取得可写 `Pixels()`、`Row()` 会使旧版本失效。若通过此前保留的指针或另一个映射写入，写完后须调用 `image.NotifyPixelsChanged()`，再发起下一次过滤。版本匹配只需核对元数据。普通可变图像保留原有裸指针写入语义，缓存命中前核对全部可见像素。连续变化的采样点会跳过缓存建立。

可变图像的默认滤镜像素预算为 8 MiB，按版本复用只保留一张结果图，逐字节核对通常保留一张输入副本。各行完全相同时只保留一行作为参照，每次命中仍检查全部可见像素。`image.SetFilterCacheBudget(0)` 可立即释放并关闭这部分缓存。显式传入 `BlurWorkspace` 会直接过滤当前输入，适合连续处理动态帧。带行尾填充的输入可跨调用复用一张紧密排列的中间图。

在 macOS 和 iOS 上，缓存结果写入至少 1 MiB 的自有像素缓冲区时可按页写时复制。已有像素指针继续有效，修改目标后再过滤会恢复整幅图像。外部映射、行尾填充和小图像使用常规复制。通过 `--picasso_raster_page_copy=n` 可单独关闭页传输。

图层的矩形使用当前变换，并限定最终输出区域。省略矩形时，使用当前裁剪的外接范围。背景模糊在入栈时从父层采样，读取超出输出边界的核覆盖范围。前景模糊和色彩矩阵仅处理图层内容。恢复时应用保存时的裁剪、混合模式和整体透明度。裁剪复杂形状时，光栅器直接把覆盖段交给合成器。调用 `Flush()` 或保存 PNG 前，应恢复所有希望提交到画布的图层。

`canvas.ResetTransform()` 将当前用户坐标到设备坐标的矩阵恢复为单位矩阵。已建立的裁剪仍在原设备位置。在 `Save()` 或 `SaveLayer()` 与 `Restore()` 之间调用，恢复时会取回入栈的矩阵。

启用 `--picasso_glm=y` 后，`FromGlm` 接受 GLM 的列主序 3×3 矩阵以及 4×4 矩阵在 z = 0 平面上的仿射映射。可使用 GLM 组合平移、旋转、缩放和错切，再把结果传给 Canvas。如果矩阵产生随 x 或 y 变化的透视除法，转换返回空值。

```cpp
const auto matrix = ToGlm({.tx_ = 10, .ty_ = 20}) * ToGlm({.xx_ = 2, .yy_ = 2});
if (const auto transform = FromGlm(matrix)) {
    canvas.Concat(*transform);
}
```

## 字符串绘制与排版

用字体文件的字节创建 `TrueTypeFont`，同一字体可以跨多次绘制复用 `GlyphCache`。绘制位置是第一行的基线原点。下面的字号、宽度和行高都使用画布的用户坐标单位。

```cpp
auto font = TrueTypeFont::FromMemory(fontBytes);
GlyphCache cache(font);
TextOptions options{
    .size_ = 18,
    .max_width_ = 220,
    .line_height_ = 24,
    .align_ = TextAlign::LEFT,
};
Paint paint;
paint.SetColor(36, 72, 128);
const auto text = "设备温度 24 °C";
const auto block = cache.MeasureText(text, options);
const Point baseline{12, 8 + block.first_baseline_};
canvas.DrawText(text, baseline, cache, paint, options);
```

`FromMemory` 复制输入字节。启用文件系统时也可用 `TrueTypeFont::FromFile(path)` 加载。调用 `font.Metrics(size)` 可取到上升高度、下降深度、行间距和自然行高。`cache.MeasureText` 直接使用字形前进宽度测量，返回最长行的逻辑宽度、总高度、行数以及相对块顶的首末基线。指定宽度时，居中或右对齐以所给宽度为准。

`cache.Layout(text, options)` 返回可复用的布局。通过 `Lines()` 查询每行的 UTF-8 字节区间、起始位置、基线及前进宽度，通过 `canvas.DrawText(*layout, baseline, paint)` 以新位置或画笔绘制。获取实际填充轮廓和实线、虚线描边轮廓可以这样写。

```cpp
auto layout = cache.Layout(text, options);
auto letters = layout->ToPath(baseline);
auto inkBounds = letters.Bounds();
StrokeStyle style{.width_ = 2, .cap_ = LineCap::ROUND, .join_ = LineJoin::ROUND};
auto solid = letters.ToStrokePath(style);
const std::array pattern{4.0, 2.0};
style.dashes_ = pattern;
auto dashed = letters.ToStrokePath(style);
```

布局处理从左向右的 UTF-8 文本，识别换行、空行和四空格制表位。指定最大宽度后优先在空格处折行，连续长词和无空格的中文按 Unicode 码点折行。单个字形超宽时完整保留。可选左对齐、居中、右对齐；省略最大宽度则只在显式换行处换行。复杂文字塑形、双向重排和字体回退尚未实现，调用者应选择覆盖待绘制字符的字体。

## 字体缓存

`GlyphCache` 可分别控制字符映射、归一化轮廓、指定字号的轮廓、最近一次字符串布局和 A8 字模的容量。小字号纯色字符串绘制可以复用字模，字形相交时合并轮廓求覆盖率。缓存借用字体，同一实例应在单个渲染线程使用或由调用者同步。

`cache.Mask(glyph, size, phase, antialias)` 接受精确的基线小数部分，返回可独立持有的只读 A8 字模。`Info()` 含前进宽度和相对基线的像素边界，`Row(y)` 提供覆盖率。默认缓存最多 128 个字模，A8 像素预算 256 KiB，单个字模上限 16,384 像素。超出单图上限时使用矢量轮廓。`cache.Stats()` 返回命中、未命中、淘汰和缓存内 A8 字节数。调用者另行持有的已淘汰字模可继续使用。

```cpp
GlyphCache cache(font, {.mapping_entries_ = 128, .outline_entries_ = 48, .scaled_entries_ = 32});
const auto outline = cache.Outline(cache.GlyphIndex(U'A'), 18);
canvas.Save();
canvas.Concat({.tx_ = 24, .ty_ = 48});
canvas.Draw(*outline, paint);
canvas.Restore();
```

## 内存和窗口

使用紧密排列的预乘 ARGB32 内存时，`Platform::CreateCanvas(width, height, pixels)` 直接绘制到调用者的缓冲。使用 `Platform::CreateCanvas(PixelBuffer{...})` 可导入带行跨度的缓冲，调用 `Flush()` 将结果写回。支持本机字节序 ARGB32、RGBA/BGRA8888 预乘、RGBA8888 直通 Alpha、RGBX8888、RGB888、RGB565 和 A8。无 Alpha 的格式把预乘颜色输出到黑色底上。内部栅格的首地址按 64 字节对齐，行跨度由宽度决定。`GetInfo()` 提供尺寸、实际行跨度和对齐、栅格格式、输出格式和显示子像素排列。

`Platform::CreateCanvas(surface)` 使用 `WindowSurface` 获取像素尺寸，`Flush()` 提交当前 CPU 帧。已有原生窗口可通过 `Platform::CreateCanvas(NativeWindow{...})` 接入。宿主负责窗口、事件循环和显示线程，窗口尺寸变化后按新尺寸重建画布。

### 选择目标系统

所有目标默认提供内存、帧缓冲和宿主回调入口，Apple 目标另有独立的 Core Video 开关。各系统的配置位于 `platform/profiles.lua`，使用相同协议的系统共享适配器。启用 `--picasso_native_window=y` 后，xmake 按目标工具链选择窗口适配器。`Platform::TargetName()` 返回当前库的目标名，`Platform::Supports(WindowSystem::X11)` 等查询反映编译时能力，实际连接和窗口仍由应用提供。

| 系统 | `--picasso_backend` | 原生窗口或宿主输入 |
| --- | --- | --- |
| Windows | `windows` | `surface_` 传入 HWND |
| macOS | `macos` | 主线程传入 NSView |
| Linux | `linux` | X11 或 Wayland |
| Android、Wear OS | `android`、`wearos` | `surface_` 传入 ANativeWindow |
| iOS、iPadOS、tvOS、visionOS | `ios`、`ipados`、`tvos`、`visionos` | 主线程传入 UIView |
| watchOS | `watchos` | 主线程传入 WKInterfaceImage 和像素宽高 |
| HarmonyOS、OpenHarmony | `harmonyos`、`openharmony` | 已配置 CPU 写入的 OHNativeWindow 和像素宽高 |
| FreeBSD、NetBSD、OpenBSD、DragonFly BSD、BSD | `freebsd`、`netbsd`、`openbsd`、`dragonfly`、`bsd` | X11 或 Wayland |
| Solaris、AIX | `solaris`、`aix` | X11 TrueColor 窗口 |
| Haiku | `haiku` | 在持有窗口 looper 锁时传入 BView |
| Cygwin | `cygwin` | 默认使用 HWND，启用 `--picasso_x11=y` 后也可使用 Cygwin/X |
| Emscripten | `emscripten` | `selector_` 传入 CSS 选择器，默认取模块画布或 `#canvas`，使用 Canvas 2D |
| WASI、Generic | `wasi`、`generic` | 直接内存、帧缓冲或 `present_` 宿主回调 |

默认配置 `detect` 根据 xmake 的目标平台识别系统。同一 SDK 覆盖多个系统时，用 `-p iphoneos --picasso_backend=ipados` 或 `-p android --picasso_backend=wearos` 指定实际目标。通用交叉工具链用 `-p cross --target_os=freebsd` 等参数指定目标。选择配置时仍需准备匹配的编译器、系统头文件和链接库。未知目标回退到 `generic`。

除 X11 和浏览器外，窗口对象通过 `surface_` 传入。Apple 视图使用 `(__bridge void*)view`，视图由宿主持有。所有显式指定的宽高均为设备像素，写入 `width_` 和 `height_`。

- X11 使用 `display_` 传入 Display 指针，`id_` 传入窗口 ID。非零 ID 在自动选择时优先匹配 X11。
- Wayland 使用 `display_` 传入 wl_shm，`surface_` 传入 wl_surface，另填像素宽高和整数 `scale_`。宿主负责窗口角色、确认 configure、处理事件并刷新连接。合成器释放缓冲后才能复用，`WaylandWindowSurface::CanPresent()` 可检查空闲缓冲。
- 所有平台均支持 `present_`。自动选择时，回调优先于原生句柄。回调同步借用栅格，异步使用时应在返回前复制所需数据。

```cpp
NativeWindow output;
output.surface_ = driver;
output.width_ = 320;
output.height_ = 240;
output.present_ = [](void* context, const Image& frame) {
    static_cast<DisplayDriver*>(context)->Submit(frame);
};
auto canvas = Platform::CreateCanvas(output);
canvas.Clear(0xff18324au);
canvas.Flush();
```

嵌入式 Linux、ThreadX、FreeRTOS 和其他有 C++20 运行时的系统，可以通过 `FramebufferSurface` 提供帧缓冲和提交回调。ESP32 另有 `Esp32DisplaySurface`，支持调用者提供 RGB565 DMA 缓冲。若驱动异步传输，回调必须等缓冲可复用后再返回。内存紧张时可以逐块绘制，使用小块 ARGB32 工作缓冲，通过 `Canvas::Concat` 平移坐标，按块提交 RGB565。可用 `--picasso_exceptions=n --picasso_file_io=n` 关闭库内 C++ 异常和文件 API，并通过 `SetFatalErrorHandler()` 接入设备错误处理。 [ESP-IDF C++ 支持](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-guides/cplusplus.html) · [面板 I/O 回调](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/peripherals/lcd/index.html)

### Apple 像素缓冲区

启用 Core Video 的 Apple 目标可以把 CPU 可写的 `kCVPixelFormatType_32BGRA` 缓冲直接传给统一入口。缓冲应存放预乘 BGRA。画布保留原始行跨度，`GetInfo()` 报告实际行字节数。`Image::Row(y)` 返回一行的可见像素。写入只覆盖可见像素，行末填充保留。

```cpp
{
    auto canvas = Platform::CreateCanvas(pixelBuffer);
    canvas.DrawRegion(dirty, paint);
} // End CPU access before passing this surface to another consumer.
```

使用 IOSurface 共享存储时，CPU 写入与后续 Metal 或视频消费者可引用同一块存储。Canvas 在整个生命周期内保留并锁定像素缓冲，析构时解锁。`Flush()` 保留映射。调用者需同步访问与 GPU 提交，直接映射当前接受单平面打包 BGRA。原生测试设置 `PICASSO_TEST_IOSURFACE=1` 时，还会通过系统服务分配真实 IOSurface 并检查重新映射后的像素。

## xmake

第一条命令在独立配置中检查平台识别、协议选择和开关组合，不需要为每个系统安装 SDK。后两条命令构建并运行当前目标的渲染测试和平台测试。交叉编译时可单独构建 `picasso_platform_tests` 并在目标运行时执行。浏览器下还会回读 Canvas 2D 的实际像素。

```sh
python3 benchmark/picasso/check-platforms.py
python3 benchmark/run-clean.py --picasso_only=y -m release -- xmake test 'picasso_tests/*'
python3 benchmark/run-clean.py --picasso_only=y -m release --picasso_native_window=y -- xmake test 'picasso_platform_tests/*'
```

- `--picasso_native_window=y` 加入目标系统的窗口适配器。Unix 目标需要所选协议的客户端开发库，可用 `--picasso_x11=n` 或 `--picasso_wayland=n` 分别关闭。
- `--picasso_file_io=n` 关闭文件系统 API，保留 `Canvas::EncodePng()` 和启用解码时的 `Image::Decode()`。WASI 默认关闭文件 API 和 C++ 异常。若工具链支持文件流和文件系统，可显式启用 `--picasso_file_io=y`，并由宿主授予目录访问权限。
- `--picasso_image_load=y` 由 xmake 提供外部 `stb` 包。也可以加 `--picasso_stb_include=/path/to/include` 使用已有的头文件。
- `--picasso_esp32_display=y` 构建 ESP32 面板适配器。
- `--picasso_svg=n` 关闭 SVG 解析与绘制入口。
- `--picasso_fonts=n` 关闭 TrueType 轮廓解析、字形缓存和字符串排版。
- `--picasso_core_video=n` 在 Apple 目标上关闭像素缓冲区映射。该开关与窗口后端独立。
- `--picasso_radial_table_kib=0|4|16|64` 配置每份符合条件的径向渐变最多用于平方距离查表的 KiB 数，默认 64。选择 0 使用同一精度的区间求交，小内存设备可按预算选择。
- **默认单线程，开启 SIMD**。使用 `--picasso_threads=y` 显式允许库创建渲染工作线程。支持的目标可并行处理大面积填充、像素行或模糊。`--picasso_threads=n` 让这些工作全部在调用线程完成。
- `--picasso_optimizations=n` 编译单线程标量渲染，关闭库内显式 SIMD、绘制覆盖缓存和并行内核，优先于各分项开关。调用者显式创建的字体缓存仍可使用。
- `--picasso_parallel_fill=n` 单独关闭 macOS arm64 的并行填充。显式启用线程且使用 NEON 时，大面积纯色写入和重复渐变行可由调用线程和最多三个辅助线程分担。
- `--picasso_glm=y` 打开 GLM 矩阵转换，可用 `--picasso_glm_include=/path/to/include` 使用已有头文件。
- `--picasso_coverage_cache=n` 关闭每个 Canvas 的覆盖缓存。默认各保留两份覆盖计划和小位图，并复用最近一次描边展开。每份覆盖计划最多接收 512 条路径命令，保留 4096 个覆盖段。
- `--picasso_parallel_blur=n` 关闭桌面端大图模糊的并行分带。小图、无异常构建和未启用线程的目标使用串行路径。
- `--picasso_simd=n` 构建标量版本。各指令集可用 `--picasso_sse2=n`、`--picasso_avx2=n`、`--picasso_neon=n`、`--picasso_sme=n`、`--picasso_wasm=n` 单独关闭。Emscripten 和 WASI 在启用 WebAssembly SIMD 时自动加入 `-msimd128`。不支持 SIMD128 的运行时请关闭 `picasso_wasm`。

## 性能与范围

`picasso_bench` 分别计时曲线细分、交集扫描分带、完整交集、互不相交的交集、路径灰度覆盖、RGB565 显示输出及图像导入、灰度、反色、饱和度和两种模糊。各项均先预热，再报告五组重复测量的中位数。可选的 `picasso_skia_bench` 在同一进程比较两者的 CPU 图像目标，并报告最大单通道像素差异。渐变使用相同颜色和位置。模糊分别测量同一图像重复绘制与每次传入新图像标识的耗时，并保留双方滤镜输出的差异。

```sh
python3 benchmark/run-clean.py --picasso_only=y -m release \
  --picasso_bench_skia_root=/path/to/skia \
  --picasso_bench_skia_libdir=/path/to/skia/libraries \
  -- xmake run picasso_skia_bench
```

如需加入路径布尔基准，可用 `--picasso_bench_skia_pathops=builtin` 连接包含 PathOps 的 Skia 库，或用该选项指定独立的 PathOps 静态库。

### 布尔运算和 CPU 像素对照

对照程序使用单独构建的 Skia m144 和 Cairo。Picasso 目标不链接这两个外部库。以下为关闭 XPU 的配置示例，请使用与参考库 ABI 一致的头文件和链接参数。

```sh
python3 benchmark/run-clean.py --picasso_only=y --picasso_xpu=n -m release \
  --picasso_bench_skia_root=/path/to/skia \
  --picasso_bench_skia_libdir=/path/to/skia/libraries \
  --picasso_bench_skia_pathops=/path/to/libpathops.a \
  --picasso_xpu_cairo=/path/to/cairo-prefix \
  -- xmake run picasso_pathops_tests --geometry --dense --full --report /tmp/geometry.csv
```

`picasso_pathops_tests` 用 4096 对输入、5 种运算和 4 对填充规则检查返回状态、完整命令流和忽略方向与顺序的边集合。`QuadraticTo` 保留原生二次曲线。遍历 `Commands()` 时需处理新增的 `PathVerb::QUADRATIC`，`points_[0]` 是控制点，`points_[1]` 是终点。只处理三次曲线的调用方可用 `CubicPoints(start)` 升阶。严格验收仍要求命令顺序、坐标和填充规则一致。`--dense` 对命令不相同的结果在每个像素内取一个非整数点，比较两条输出路径的内部判定。发生争议时再用两个输入路径的包含关系计算真值。采样不能证明连续区域等价。

- `--stress` 追加验证另一组 8192 对随机输入。`--tangencies` 验证仿射变换后的相切曲线。
- `--fixtures <文件>` 读取外部测试输入。运行 `python3 benchmark/picasso/import-pathops.py /path/to/skia/tests/PathOpsBattles.cpp /tmp/paths.txt` 生成测试文件，增加 `--raw` 保留原始坐标。
- `--topology` 检查重复顶点、单段回环和可能的横穿。`--simple` 切换到独立的闭环处理器。拓扑和采样检查不构成一般性的几何证明。
- `--contacts` 改用种子 4096 至 4111 的 320 项接触测试，覆盖部分重合、反向曲线、相切、退化和接近重合的曲线。
- `--membership` 对每次运算额外检查 8 × 8 个采样点，比较 Picasso 输出与两个操作数按布尔规则计算的真值。`Path::Contains` 在原曲线上用控制多边形和递归二分计算绕数，不量化到像素网格。旧参数 `tolerance` 仍校验范围，不控制判定精度。可用下面的整数脚本独立复核。
- `--geometry` 将双方的布尔结果都交给 Skia CPU 绘制。省略该选项时分别交给各自的 CPU 绘制。在已启用 XPU 的构建中，`--gpu` 可改为对比 Picasso 设备回读与 Skia CPU。
- `--cpu-skia` 和 `--cpu-cairo` 将同一份 Picasso 布尔结果分别交给 Picasso CPU 和一个参考 CPU 后端。两者单独验收光栅化，仍记录布尔差异。
- `--full` 逐张比较双方成功的全部 64×64 白色透明底图，覆盖二值和灰度抗锯齿。CSV 的 `aa=-1` 表示没有比较图像。默认诊断阈值为平均 Alpha 绝对误差不超过 1，差值大于 16 的像素总比例不超过 1%，每张二值图最多 90 个、灰度图最多 164 个。`--pixels` 单独检查光栅阈值。
- `--seed 1477 --dense --dump` 可复现指定输入并打印坐标、命令和争议点。严格检查发现差异会返回非零退出码。
- 用 `--seed 9336 --cpu-skia --dump` 可复现 m144 的反向差集光栅差异。这个四边形的短边两端量化到同一行，凸多边形扫描可能丢失上半部分。原始对照仍按相同门槛报告差异。`picasso_tests` 中的 `TestReverseDifferenceArea` 用两个输入三角形逐像素裁剪并积分，独立检查差集的覆盖率。

- `picasso_cpu_comparison --require-3x` 对比矩形、三次曲线、自交、带孔路径和布尔差集的保留与重建绘制。三种后端接收相同的预生成差集，计时区间不包含求交。每项预热 6 帧，轮换后端顺序，取 21 帧的中位数，每帧 256 次绘制。使用相同 CPU 内存表面尺寸，清屏在计时区间外。各场景对 Skia 和 Cairo 的耗时比均需达到 3。默认重建场景每帧重复同一组坐标，允许跨帧复用覆盖数据。追加 `--streaming` 只跑每帧换新坐标的 10 项重建测试，三方共享计时前生成的同一批输入。`--require-skia` 单独检查每项 Skia 耗时除以 Picasso 耗时是否严格大于 1。`picasso_skia_bench --pathops --require-3x` 单独比较布尔运算耗时。重复输入、31 相位循环与全新输入分别计时，前两类可以命中缓存。

`benchmark/picasso/verify-pathops.py` 额外检查集合语义。它将输出的二进制浮点坐标无损转换到整数网格，分别在原操作数和输出上计算射线绕数。遇到曲线时，对控制多边形界限不足以判断的部分做精确二分。边界命中或到达递归上限均保留为未决并使程序返回非零，另在四个方向距离 1/4096 处采样。遇到未决点，CSV 同时记录两条输出的直线命中、内部、外部或未决状态。即使输出状态相同，仍不将该点计入已判定的集合真值。该检查只证明已判定点上的成员关系。完整命令和 Skia 一致性仍由上述严格对照单独检查。

```sh
python3 benchmark/picasso/verify-pathops.py \
  --binary /path/to/picasso_pathops_tests --grid 8 --report /tmp/truth.csv
/path/to/picasso_pathops_tests --seed 1477 --geometry --dense --dump > /tmp/seed-1477.txt 2>&1
python3 benchmark/picasso/verify-pathops.py /tmp/seed-1477.txt \
  --grid 64 --report /tmp/exact.csv
```



在 macOS 上配置 `--picasso_bench_skia_text=y` 并向 `picasso_skia_bench` 传入 `--font /path/to/font.ttf`，可用同一份字体比较宽度测量、固定文本和每帧变化的文本。编译两个 CPU 对照目标后，运行 `python3 benchmark/picasso/check-performance.py <可执行文件所在目录> --runs 5 --font /path/to/font.ttf`。任意场景在任意一轮未达 3 倍，程序返回非零。

要对照原生 Metal，把 `--picasso_bench_skia_libdir` 指向同版本、启用 Ganesh 和 Metal 的 Skia 构建目录，加上 `--picasso_bench_skia_metal=y`，运行 `picasso_metal_frame_bench`。测试使用同一组绘制调用和单采样 BGRA8 离屏目标，预热并逐像素核对 16 个相位。计时包括绘制与提交，分别记录逐帧等待 GPU、每三帧等待一次 GPU，以及逐帧等待并读回 CPU 内存。每种模式测 9 批，每批 48 帧，包含最后一次等待。窗口交换、屏幕合成、垂直同步均在计时范围之外。

整帧基准在相同的 1280×720 CPU 内存表面上重绘仪表盘、矢量视图和图片网格。每个场景播放动画周期并报告帧耗时中位数及像素差异。合计耗时按三个场景各一帧计算，单项验收仍以各自的加速比为准。使用上面的 Skia 配置运行 `picasso_frame_bench`。默认逐像素检查全部 16 个动画相位，轮换测量顺序，使用 11 批、每批 128 帧。传入 `--require-dashboard-3x` 仅验收仪表盘相对 Skia CPU 的 3 倍门槛。传入 `--require-10x` 时，任何场景未达到 10 倍均返回非零状态。

### 分配与开销诊断

构建并运行 `picasso_allocation_bench` 可单独统计普通 C++ 堆分配、申请的有效载荷字节和释放次数。计数器仅链接到诊断程序。Apple M4 的 1280×720 Release 测试得到以下单次调用值，初始化图像和输出日志在计数区间之外。

- 三次曲线求交优化前为 64 次、161272 字节。两条输入曲线每次改变时为 7 次、33000 字节。输入复用时为 3 次、25672 字节，三份分配分别存放梯形、边界顶点和返回路径命令。
- 四色锥形渐变准备一次为 6 次、24440 字节。复用这份画笔绘制矩形时分配和释放均为 0 次。
- 两轴标准差均为 2 的精确模糊，普通接口由 8 次分配降为 5 次。连续使用同一 `BlurWorkspace` 处理紧密排列的 1280×720 图像时为 0 次。工作区仍持有约 3.73 MB 的扫描及转置缓冲，`Release()` 归还这部分内存。
- 不可变快照模糊命中后写回整图为 0 次分配。单独计时，写回约 40 微秒，直接复制相同大小的原生图像也约 40 微秒。生成输入快照另约 77 微秒。

逐次记录已有整帧绘制调用时，仪表盘的清屏约 32 微秒、纯色矩形合计约 51 微秒、渐变表头约 11 微秒。图片网格的清屏约 28 微秒、矩形约 47 微秒、图像合成约 102 微秒。逐调用打点会增加耗时，整帧加速比来自另行运行的无打点基准。尝试 NEON 16 像素分通道装载后，图片合成从约 120 增至 178 微秒，正式实现保留打包像素的通道重排。

### 缓存与实测结果

Apple M4，macOS arm64 Release，默认单线程、NEON 开启，1280×720。三方同步整帧仪表盘五轮中位数为 **85.43 微秒**，相对 Skia CPU 为 **1.86×**，相对参考库 1.18.6 为 **1.53×**。全部 16 帧对两者的最大单通道差分别为 0 和 1。下文 40.69 微秒的实测使用显式开启的辅助线程。

2026-12-11，在同一台 Apple M4 上对两个测试程序集各启动五个独立进程，与 Skia m144 CPU 比较。43 项在每轮都超过 1×，其中 34 项每轮达到 3×。精确模糊重复处理普通可变图像的中位数从 0.42× 提高到 1.16×，五轮范围为 1.09–1.21×。独立随机 RGB 输入为 1.26×，经旧指针改写目标像素再逐像素读回为 1.11×。重新计算模糊为 5.00×。缓存路径与本库直接卷积逐像素一致，这些样例与 Skia 默认模糊的最大通道差为 11/255。[五轮分项结果、单次耗时与分配计数](../../benchmark/picasso/results/m4-arm64-single-thread.txt)

以下为页复制和 SIMD 输入核对优化前的同机记录，41 项中有 32 项在五个进程中都达到 3×。

- 96 个矩形的录制为 2.18×，回放为 4.27×（4.19–4.64×），回放图像最大通道差为 0。每次重建并完成录制有 10 次堆申请，共 6400 字节；预热回放有 2 次，共 344 字节，过程中实际执行了裁剪。
- 复用两条三次曲线求交为 4.54×，两条曲线每次都改变控制点为 2.36×。凸三次曲线与矩形求交为 5.23×，矩形与矩形求交为 1.60×。矩形的五种集合运算在这些样例上像素一致。一般曲线复用样例中，68929 个有覆盖的像素里有 1445 个与 Skia 的覆盖值不同，最大差为 126/255。
- 斜向线性、同心径向和锥形渐变分别为 14.71×、4.68×、4.20×。每次重建着色器并移动采样位置时分别为 13.09×、3.23×、3.81×。线性渐变与 Skia 的样例逐字节一致，径向和锥形的最大通道差为 1/255。另以 2048 组随机参数将优化输出和本库逐点采样比较，共 7989248 个像素全部相同。
- 双方每次执行模糊为 5.12×，每次修改像素为 5.14×。重复内容并写回整图时，普通可变图像为 0.42×，像素版本通知为 1.19×，不可变快照为 1.06×。这些样例与 Skia 模糊的最大通道差为 11/255。报告中的只读结果句柄单列，Picasso 取得已缓存结果约 0.01 微秒，该时间没有卷积和整图写回。
- 仪表盘为 1.86×，矢量视图为 9.83×，图片网格为 2.37×，单独的图片 source-over 合成为 2.49×。以上均使用默认单线程。

录制回归覆盖嵌套图片、目标矩阵和裁剪、背景及内容模糊、未闭合图层、可变像素捕获和带行尾填充的原生目标。另用 Arial 的 192 组文本绘图（字号、亚像素位置、变换和抗锯齿组合）逐像素核对直接绘制与回放，结果一致。1024 组几何输入在本轮优化前后的光栅化摘要一致。

此前默认配置对 Skia CPU 的 31 项基准各跑五个独立进程，**21 项每轮都达到 3×**。仪表盘、矢量视图和图片网格的最终五轮中位数分别为 **1.86×、9.88×、2.24×**。单独的上一组五轮图片网格中位数为 2.37×。三次曲线求交为 0.62×，锥形渐变为 0.35×。同一张图反复做精确模糊为约 0.02×，每次使用新图像标识为 5.18×。当时的可变图像接口每次重新执行模糊。

在同一 Arial TrueType 字体上，最大宽度为 72 和 240 的测量分别为 4.65× 和 5.31×，行数和逻辑宽度与 Skia 对照一致。固定标签为 11.65×，每次改变末位数字的标签为 4.46×。后一场景复用位置、亚像素相位和画笔相同的前缀，重新计算变化处和受其影响的重叠字形。两种文本绘制与 Skia 的最大单通道差为 151/255，双方采用不同的字形光栅实现。

同机直接使用 Skia Ganesh Metal，连续五个独立进程。在仪表盘、矢量视图、图片网格三个场景，Picasso 单线程分别为 **85.6、113.1、184.9** 微秒/帧。Metal 每帧等待完成为 **283.0、623.2、365.6** 微秒/帧。Metal 每三帧等待一次为 **136.7、356.2、176.0** 微秒/帧。Metal 每帧完成并读回内存为 **779.1、1176.7、866.2** 微秒/帧。以上各列均为进程中位数再取中位数。在途模式下图片网格的 GPU 吞吐领先。对 Metal 的最大单通道差分别为 1、73、1（满量程 255），平均差分别为 0.001、0.279、0.011。

`picasso_bench --cache` 额外测量访问 64 MiB 内存后的单次操作。内存扫描在计时区间之外。输出同时给出预热批次的中位数和四分位区间，便于核对亚微秒差异。实际缓存层级及容量取决于设备。复测命令如下。

```sh
python3 benchmark/run-clean.py --picasso_only=y -m release -- xmake run picasso_bench --cache
```

在加入并行填充和水平渐变行复用前，2026-12-11 的 macOS arm64 Release 基线独立运行了五轮，每轮整帧基准取五批、每批 64 帧，两端共用场景和尺寸。取五轮加速比的中位数，仪表盘、矢量视图、图片网格相对参考库 1.18.6 分别为 **1.53×、10.21×、2.06×**，三场景各一帧的合计为 **4.36×**。相对 Skia CPU 分别为 **1.88×、9.61×、2.36×**，合计 **4.40×**。矢量视图相对参考库五轮介于 10.10× 和 10.40× 之间。该场景最大单通道像素差相对参考库为 11，相对 Skia CPU 为 54（通道范围 0 至 255）。所有场景均达到 10× 的验收仍未通过。

加入并行填充和渐变行复用后，在同机 macOS arm64 原生 Release 环境，用三个 CPU 渲染器执行相同的 1280×720 仪表盘绘制调用。五次独立进程均衡轮换顺序，每次取 11 批、每批 128 帧的中位数。Picasso 的五次中位数再取中位数为 **40.69 微秒/帧**，相对 Skia CPU 为 **3.86×**（3.84–3.89×），相对参考库 1.18.6 为 **3.19×**（3.12–3.20×）。全部 16 个相位的最大单通道差对 Skia 为 0，对参考库为 1/255。此数包含整帧清除、全部绘制和同步结束。并行填充在调用线程以外最多使用三个辅助线程。

同机三轮独立整帧复测，矢量视图和图片网格相对 Skia CPU 的加速比中位数为 9.93× 和 2.38×，三场景各一帧合计为 5.06×。图片网格最大单通道差为 0，矢量视图为 54/255。`picasso_bench --dirty-dashboard` 单独测量保留上一帧、清除并重画两条选中行的场景。逐像素对照全部 16 个相位后，局部更新为 10.77 微秒/帧。

整数 Region 在两个参考实现上用 200 对随机矩形集合核对了五种布尔运算，1,089,000 项像素查询全部相同。路径转区域另测了自交、孔洞、三次曲线和半像素矩形，两种填充规则下与参考库 1.18.6 的样例全部相同。以 Skia 的二值扫描结果比较，曲线和半像素矩形样例分别有 15 和 72 个边缘像素不同。

对同一组 320×180 输入，模糊按行过滤，每处理最多 8 行就将结果分块转置。双轴共用一张全尺寸中间图像。对比调整缓存访问前后的版本，预热精确模糊中位数从 580.3 降至 557.9 微秒，快速模糊从 370.5 降至 349.1 微秒。64 MiB 扫描后，快速模糊从 374.0 降至 358.0 微秒。

旧版扫描带求解器复用当前和相邻扫描带的水平边数据。重叠曲线交集预热后从 64.7 降至 61.7 微秒，64 MiB 扫描后从 74.3 降至 71.8 微秒。布尔结果只含直线段时，单点命中查询直接遍历路径命令。五轮交替运行的中位数从 2.071 降至 0.678 微秒，旧版范围为 2.025 至 2.111 微秒，新版范围为 0.633 至 0.691 微秒。以上分项耗时来自同机的 Picasso 版本间对照。

默认曲线布尔求解器的输入预算、内存生命周期与缓存条件见[内核说明](geometry/boolean/README.md)。运行 `python3 benchmark/picasso/check-style.py --kernel` 可检查全模块文件结构和格式，并独立编译布尔内核头文件与实现。跨平台构建和逐项的契约语义仍需单独审查。

字体实现包含未微调的 TrueType 轮廓。复杂文本塑形、LCD 文字子像素渲染、CFF 和系统字体发现仍待实现。绘制源仍缺少网格渐变及回调生成的采样源。文档和表面后端仍缺少 PDF、PostScript、SVG 矢量输出、多目标同步输出、独立子表面及分页。SVG 输入范围见上文。窗口和设备后端的运行验证需要分别记录目标系统、像素格式、驱动以及真机显示结果。
