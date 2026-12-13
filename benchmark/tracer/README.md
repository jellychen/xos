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

多实例可复用同一 Texture 的像素和采样设置。每次提交仅打包使用的 UV 通道，设备按命中点重建切线空间并对发光三角形按功率采样。RGBA8 使用基础纹理层。扩展属性区的向量索引以 24 位有效整数传递，最多容纳 2²⁴ 个 16 字节向量。未实现的材质功能（如 clearcoat 和单独的 alphaMap）、裁剪平面或超限输入会返回 `INTEGRATION_UNAVAILABLE`。GPU 模式仍由主机管理场景捕获、数据打包、提交、结果交付以及按需的显示转换。

性能表不会把 GPU 求交配合主机积分的旧日志作为 GPU 成绩。保留原始计时、场景哈希、各后端的独立像素误差及覆盖范围。局部覆盖的用例只能验证所捕获的内容。
