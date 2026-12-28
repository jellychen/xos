# Tracer 与 Cycles 回放基准

用同一份场景包测试静态帧。先构建启用路径追踪的 `nerion_scene_replay`，并把它和 Blender 放入 PATH。以下示例在仓库根目录运行，使用 macOS Metal 和 Blender 5.1。输入目录应包含上轮图集的 `metrics.json` 与 `inputs.zip`。

```sh
set -e
base=build/model-reference/nerion-tracer-cycles-79
work=$(mktemp -d)
unzip -q "$base/inputs.zip" -d "$work"
nerion_scene_replay --backend=metal --trace-backend=metal-native \
    --input="$work/packets" --list="$work/ids" --output="$work/trace" \
    --trace-spp=16 --trace-runs=3 > "$work/trace.log"
blender -b --factory-startup --disable-autoexec --python-exit-code 1 \
    --python benchmark/tracer/cycles-replay.py -- \
    "$work/trace" "$work/cycles" "$work/ids" 16 --device METAL --runs 3
python3 benchmark/tracer/replay-timing.py "$base/metrics.json" \
    "$work/trace.log" "$work/cycles" "$work/timing.csv"
```

- `--backend` 选择场景回放的图形设备。`--trace-backend` 指定完成光线求交、着色、路径积分和采样累积的同一个后端。省略后在提交前选定一台 GPU。可指定 `cpu`、`metal-native`、`metal-compute`、`vulkan-native`、`vulkan-compute`、`directx-compute` 或 `cuda`。CPU 复核不重复导出 Cycles 所需的几何。
- GPU 任务锁定后端及设备，只有显式选择 `cpu` 才允许主机积分。保留的 `allow_host_fallback_` 参数不再启用回退。回放会核对实际后端和 `gpu_integration` 标记。设备丢失、输入不支持或资源不足时保留错误信息，不能计入通过数。
- 每场景第 0 次预热。其余各次取中位数，再按组汇总耗时，倍率为 Cycles 总耗时除以 Tracer 总耗时。不要并发运行两组测试。两侧均关闭降噪、自适应采样，默认 4 次反弹。可用 `--trace-direct` 做 0 次反弹对照。
- Tracer 计时从提交到完成回调，Cycles 计时从调用渲染到返回，关闭持久化数据。两侧均排除输入解析、场景转换和写盘。Cycles 额外渲染一帧写 EXR，不计入耗时。这个指标包含框架和场景同步开销，不能推算纯 GPU 吞吐或实时帧率。
- 先核对覆盖范围。跳过的绘制、点线、屏幕后处理和转换近似可能导致两端都缺失内容。证据不足的场景不参与有效组统计。输入包与渲染器版本变化后需重建清单。

## 混合合成

macOS 同时测试 ANGLE、Metal 与 Vulkan 时，Skia Ganesh 需要启用 `skia_enable_ganesh=true`、`skia_use_gl=true`、`skia_gl_standard="gles"`、`skia_use_metal=true` 和 `skia_use_vulkan=true`。切换静态库后重新链接测试程序。仅启用桌面 GL 时，Ganesh 的 GLES 接口可能为空。分别运行 `nerion_composition_tests metal`、`nerion_composition_tests gles "$ANGLE_LIBDIR"` 和 `nerion_composition_tests vulkan`，检查 GPU 合成通过信息。仅测试 DOM 无法验证 Skia 混合绘制。


## GPU 路径的验证范围

运行 `nerion_tracer_tests metal-native metal-compute vulkan-compute` 检查本机支持的设备。Windows 的 DirectX Compute、CUDA 和支持硬件光追的 Vulkan 需要在相应机器单独运行。测试会对比显式 CPU 参考值，覆盖负 UV、重复与镜像寻址、sRGB 过滤、透明裁剪、法线、高光和零次反弹时的网格光源。

多实例可复用同一 Texture 的像素和采样设置。每次提交仅打包使用的 UV 通道，设备按命中点重建切线空间并对发光三角形按功率采样。材质贴图使用 RGBA8 基础层，保留各自的 UV 通道、变换、寻址和过滤方式。

Metal、Vulkan、DirectX、CUDA 和 WebGPU 内核使用同一套 Sr3D 六类材质和贴图描述。每个后端的实机验证需要单独运行。Standard 材质可以同时使用各向异性、粗糙漫反射、凹凸贴图、清漆和有色透射。法线贴图优先于凹凸贴图，底层法线扰动保留清漆层原有的平滑法线。清漆强度和粗糙度独立于介质吸收系数。回归测试会将组合材质的线性 RGB 和覆盖率与 CPU 结果逐像素对照。

| PBR 材质贴图 | 读取通道 |
| --- | --- |
| 金属度与粗糙度合图 | B 金属度、G 粗糙度 |
| 环境光遮蔽 | R，按强度调节环境辐照度 |
| 各向异性 | RG 切线方向、B 强度 |
| 粗糙漫反射、凹凸高度 | 各自的 R |
| 清漆强度、清漆粗糙度 | 分别读取 R 和 G |
| 透射、厚度 | 分别读取 R 和 G |

各后端的扩展属性区最多容纳 2²⁴ 个 16 字节向量。设备在属性区之后单独寻址纹素，使用 32 位向量偏移，多张大图仍受设备缓冲区和可用内存限制。设备无法表示的材质功能（如独立 `alphaMap`）、裁剪平面或超出属性区限额的输入会返回 `INTEGRATION_UNAVAILABLE`。GPU 模式下，主机负责捕获场景、打包数据、提交任务、交付结果和按需转换显示图像。

性能表不会把 GPU 求交配合主机积分的旧日志作为 GPU 成绩。保留原始计时、场景哈希、各后端的独立像素误差及覆盖范围。局部覆盖的用例只能验证所捕获的内容。

## Sr3D 场景变化与加速结构

每个文档首次启动光追时创建一个 `Tracer::CreateCache()` 句柄，随 `TraceOptions::cache_` 提交。每次重新采集场景与相机，材质、贴图、光源和环境始终取当前值。几何使用已发布的只读版本。调用 `EditVertices()` 后须调用 `MarkNeedsUpdate()` 发布修改。顶点数和面数相同也要检查版本、世界矩阵和绘制范围。

- 完全匹配时复用世界坐标几何。Metal 硬件光追可复用原生加速结构，使用软件 BVH 的原生计算后端可复用节点。
- 局部修改重新展开对应绘制的顶点和三角形，并更新包围盒。实际有效面数变化、绘制数量变化、布局变化、修改超过三分之一的面或连续更新 16 次后再次修改，均重新构建。蒙皮、变形目标和置换等动态输入跳过缓存。
- 只保留最后一次成功构建的几何与加速结构。每份上限 128 MiB，进程合计 256 MiB，按缓冲区容量及 Metal 分配大小计费。上限不包含任务运行时的临时资源、成片、管线与降噪设备。超额则放弃保留，不阻塞渲染。
- 同一文档的并行任务遇到正在使用的缓存时独立准备数据。失败或取消的持有者会丢弃缓存。关闭文档或切换项目后释放句柄，已提交的任务可安全结束。
- Sr3D 开启 `require_gpu_integration_`。设备或着色功能不可用时返回明确错误。启用 `preview_first_sample_` 和非零预览间隔后会在第一个完整采样时额外发送预览，之后仍按原间隔发送，最终成片单独交付。

在开启追踪的 Sr3D 构建中运行以下测试。将 `D` 换为当前构建目录。计时使用相同场景、相同后端与相同采样数，首轮预热不计入中位数。Mac 上可将 `auto` 替换为 `ray` 或 `compute` 运行缓存回归。

```sh
D=build/macosx/arm64/release
xmake build sr3d_trace_cache_tests sr3d_trace_performance sr3d_render_tests
"$D/sr3d_trace_cache_tests" 15 auto
mkdir -p build/review/cold build/review/cached
"$D/sr3d_trace_performance" cold 5 build/review/cold fhd > build/review/cold/timing.csv
"$D/sr3d_trace_performance" auto 5 build/review/cached fhd > build/review/cached/timing.csv
"$D/sr3d_render_tests" build/review/materials
```

## 同场景全帧对照与 OIDN

`--trace-lighting` 直接读取 GLB 的相机、灯光、几何和同名 HDR，固定为 640×400，12 次反弹。这个入口无需创建实时图形上下文。`--trace-oidn` 在最终线性帧使用 OIDN 高质量滤镜和首交点反照率、法线，要求对应物理设备的滤镜实际成功。运行时库缺失、匹配失败、GPU 转主机或缺少辅助通道都会使该帧测试失败。应用里的普通渲染仍能取得未降噪帧和错误详情。

使用 OIDN 2.x SDK 构建，配置 `--oidn_root` 并部署设备插件。运行 `nerion_tracer_tests oidn metal-native metal-compute vulkan-compute` 可检查显式设备、分块、Alpha、预热复用和滤镜档位。其他原生平台可将后端参数换成 `cuda`、`directx`、`vulkan-native`。WebAssembly 构建不包含 OIDN。Tracer 的 `directx-compute` 是 Direct3D 计算路径，和实时 D3D12 后端分开验证。

以下命令重新生成完整的本地对照页。使用 Python 3.11 以上、NumPy、Pillow 和 Blender 5.1。把 `source` 指向包含原始 GLB 和 HDR 的测试目录。保持输入、结果和中间文件三个目录独立，避免大小写不敏感的文件系统合并 CPU 结果。每个测试组独立预热一次，再测三次。所有中间帧保存在临时目录中，生成图集后自动删除。

```sh
set -eu
base=build/model-reference/nerion-tracer-cycles-79
source=build/model-reference/nerion-realtime-hq-2026-12-12/images/reference
out=build/model-reference/tracer-review
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$out" "$work/base"
unzip -q "$base/inputs.zip" -d "$work/base"
printf '%s\n' metal glass mixed side-panel low-sun warm-point blue-spot steps steps-sun \
    studio interior forest night sunrise courtyard > "$work/lights"

for adapter in metal-native cpu metal-compute vulkan-compute
do
    export_flag=--trace-no-export
    if [ "$adapter" = metal-native ]; then export_flag=; fi
    nerion_scene_replay --backend=metal --trace-backend="$adapter" --trace-spp=16 \
        --trace-runs=3 $export_flag --input="$work/base/packets" --list="$work/base/ids" \
        --output="$work/run/$adapter" > "$out/run-$adapter.log"
    for spp in 16 96
    do
        group=light
        dir=denoised
        if [ "$spp" = 96 ]; then group=quality; dir=quality; fi
        nerion_scene_replay --trace-lighting --trace-oidn --trace-backend="$adapter" \
            --trace-spp="$spp" --trace-runs=3 --input="$source" --list="$work/lights" \
            --output="$work/$dir/$adapter" > "$out/$group-$adapter.log"
    done
done

for device in CPU METAL
do
    blender -b --factory-startup --disable-autoexec --python-exit-code 1 \
        --python benchmark/tracer/cycles-replay.py -- "$work/run/metal-native" \
        "$work/control/$device" "$work/base/ids" 16 --device "$device" --runs 3
    for spp in 16 96
    do
        dir=lights16
        if [ "$spp" = 96 ]; then dir=cycles96; fi
        blender -b --factory-startup --disable-autoexec --python-exit-code 1 \
            --python benchmark/tracer/cycles-lighting.py -- "$source" "$work/$dir/$device" \
            --oidn --device "$device" --spp "$spp" --runs 3
    done
done
python3 benchmark/tracer/compare-devices.py "$work" "$source" "$base/metrics.json" "$out"
```

打开输出目录的 `index.html` 切换测试组和后端，可按误差排序，选择仅显示较慢场景。CSV 与 JSON 包含各次试验、设备、全图线性误差、Alpha 误差、显示 RGB 误差和差异像素数。灯光组采用与原始布景一致的 ACES 显示变换，回放组采用 Tracer 的 filmic 变换。两端都从线性帧转换，使用固定曝光。用 `--adapters cpu cuda --gpu OPTIX` 等参数可显式指定其他实测的组合，同时需要替换命令中相应的回放后端和 Cycles 设备路径。跨平台不应混用不同机器的计时。
