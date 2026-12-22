# Windows 接入与画质验证

## 窗口和 View

`DesktopWindow` 使用自有的全客户区窗口，保留逐像素透明度，默认使用系统箭头。场景未设置背景时可以透出桌面。显式设置的 `Scene::background_`、环境背景和覆盖整个窗口的 Skia 绘制仍会填充其覆盖区域。嵌入已有 View 时，窗口样式由宿主管理。

Windows 自有窗口采用 `WS_POPUP` 与 `WS_EX_NOREDIRECTIONBITMAP`。DX12 和 ANGLE D3D11 使用 DirectComposition。若 Win32 Vulkan 交换链只支持不透明输出，Nerion 会在同一适配器上把 Vulkan 结果通过带键控互斥锁的共享纹理交给 DirectComposition。该路径需要 `VK_KHR_external_memory_win32`、`VK_KHR_win32_keyed_mutex` 和可导入的 RGBA8 纹理，首次附加时检查这些能力。显式要求 Vulkan 时，无法保留 Alpha 的设备会报错。

在 Windows 上运行 [独立窗口示例](../../benchmark/samples/surface/README.md) 时，传入 `--show --samba=Michelle.glb` 可持续预览，按住左键拖动，按 Esc 关闭。每提交 180 帧记录一次提交间隔、渲染调用耗时和跳过次数。间隔包含桌面合成和调度等待，不能直接当作 GPU 耗时。

- 独立窗口由应用创建并维护 HWND。用 `Surface::BorrowWin32(hwnd)` 和实际像素尺寸、DPI 比例创建 `Isolated`，透明窗口用 `WithCompositorAlpha()` 并启用 `transparent_background_`。大小或 DPI 改变时调用 `Resize`，最小化传零尺寸，销毁窗口之前调用 `DetachSurface()`。完整的交换链恢复示例见 [VerifyWindow](../../benchmark/tests/nerion-d3d12-host.cc)。
- 外部 GPU 接入用 `HostGraphics::D3D12(queue)` 构造渲染器，在同一设备上分配目标纹理。调用 `RenderToTexture` 时传入 `HostTexture::D3D12`，使传入的资源状态与实际状态相符。宿主在相同队列按顺序消费，跨队列消费必须自行同步。保持资源存活至 GPU 完成。参考同一测试的 `VerifySkiaHandoff`。
- UI 嵌入使用 [NerionView](../ui/view/controller/ext/nerion-view.h) 的 `SetContent(root)`。场景与相机、画笔捕获的状态必须在绘制时有效。在 UI 线程更新内容，然后通知宿主 `Invalidate()`。

```cpp
auto root = std::make_shared<ViewGroup>();
root->Add(SceneView{scene, camera});
auto& hud = root->Add(SkiaView{[](SkCanvas& canvas) {
    canvas.drawColor(0x8050a0ff);
}});
hud.SetBounds({8, 8, 160, 48});
hud.SetCacheEnabled(true);
hostView.SetContent(root);
```

静态层可开启缓存。修改画笔读取的数据后调用 `hud.Invalidate()` 和 `hostView.Invalidate()`。独立窗口和外部纹理只需使画笔失效后提交下一帧。每个渲染器独立保存内容，栅格尺寸、子像素位置、像素比例或 HDR 改变会触发重新绘制。动画层默认逐帧绘制。先用 `SupportsSkia()` 检查设备支持。

## 跨平台选择与复核

公共入口使用 `IsolatedOptions`。默认的 `Backend::AUTOMATIC` 保留各平台的选择顺序。显式设置 `Backend::GLES` 和 `angle_backend_` 可以限定由 Nerion 创建的 ANGLE 上下文。外部宿主借用当前上下文时保留默认的 `AngleBackend::AUTOMATIC`。不要给原生 Metal、Vulkan 或 EAGL 指定 ANGLE 转译层。

Windows 下，`--angle_headers=DIR` 指向含 EGL 和 GLES3 的头文件根目录。运行时 `angle_library_directory_` 指向配套的 libEGL.dll 与 libGLESv2.dll。用下列测试核对日志中的实际驱动、窗口缩放、宿主纹理和 View 级合成。

```powershell
nxr_surface_smoke --backend=gles --angle-backend=d3d11 "--angle-dir=$angle" --skia
nerion_host_gles_tests "$angle"
nerion_composition_tests gles "$angle"
nerion_composition_tests vulkan
nerion_composition_tests d3d12
```

原生 Vulkan 在 Skia 159 及更新版本使用客户端显存分配器，借用现有设备。当前实现为每个资源独立分配显存，主机读写使用一致性内存。大批量资源场景需要关注设备的并发内存分配上限。该路径仅在启用 Vulkan 与 Skia 时编译。

[逐帧复核说明](../../benchmark/tests/three-frame-review.md) 提供同一份 r187 清单、原生固定帧和跨机器复核流程。macOS 可单独运行 Metal，无需安装 Windows SDK 或 ANGLE。

## 构建与后端

在本目录运行 xmake，使用 `-P .`。本轮使用 Windows x64、Release、MSVC、MD、`--nerion_backends=d3d12,vulkan,gles`、`--skia_d3d12=y`。配置匹配的 Skia、Abseil、GLM、stb、Vulkan SDK 及 CUDA 根目录。Windows SDK 的 dxc.exe 和 dxil.dll 需要配套，可用 `NXR_DXC` 指定编译器路径。使用 CUDA 时将 CUDA_PATH 指向包含 include 和 bin 的目录，并将 bin 加入 PATH，确保 NVRTC 和同版本 builtins 可加载。

- 普通质量通过 `render_tests --three-reference` 系列与 [Three.js](../../benchmark/tests/three-reference.mjs) 对照。
- 高质量使用 `Scene::SetHighQualityRendering()`，画质样例另外启用了 4× MSAA。
- 光追显式指定 `TraceOptions::backend_`。D3D12_COMPUTE 使用 D3D12 计算队列和软件 BVH，DIRECTX_COMPUTE 是原有的 D3D11 路径。VULKAN_RAY_TRACING 使用硬件光线查询。可通过 `require_gpu_integration_` 禁止 CPU 积分回退。`filmic_` 默认开启，匹配 Blender Standard 时关闭，保持线性辐射值不变。

## 可复现的对照

构建 `nerion_quality`、`nerion_tracer_tests`、`nerion_composition_tests`、`nerion_d3d12_host_tests` 和 `nerion_raster_comparison`。以下示例假定程序和 Blender 位于 PATH，当前目录为 components/nerion。

```powershell
nerion_d3d12_host_tests --alpha
nerion_composition_tests d3d12
nerion_composition_tests d3d12 --skia-bench
nerion_tracer_tests d3d12-compute vulkan-native vulkan-compute cuda
$modes = 'd3d12','vulkan','cpu','cuda','d3d12-compute','vulkan-native','vulkan-compute'
$out = New-Item -ItemType Directory -Path (Join-Path $env:TEMP ([guid]::NewGuid()))
foreach ($mode in $modes) {
    nerion_quality $mode "$out/$mode.rgba"
    if ($LASTEXITCODE) { throw "Failed $mode" }
}
blender -b --factory-startup --disable-autoexec --python-exit-code 1 --python ../../benchmark/tracer/quality.py -- "$out" @modes
```

材质球对照统一正交相机、方向光、黑色背景和 Standard sRGB，分别统计全帧及三个材质区的平均绝对误差。光追使用 64 样本和 4 次反弹，不开启降噪。该场景未覆盖复杂间接光、透明折射、体积和动画。Metal 对照需在 Mac 运行同一测试并按 [跨后端脚本](../../benchmark/tests/nerion-raster-parity.py) 比较同一版本的 35 张图。
