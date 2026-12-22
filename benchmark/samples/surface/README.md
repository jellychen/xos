# 原生 Surface 验收

`nxr_surface_smoke` 在宿主的 UI 线程创建原生窗口，由宿主提供物理像素尺寸和缩放比例。测试会首先呈现 3D View 和独立的 HUD，修改场景颜色后只更新 3D View，再通过 `Compose()` 呈现。它随后检查零尺寸跳过呈现、调整尺寸、销毁原窗口、离屏读回已保留的 View，以及替换窗口后直接合成首帧。成功时输出 `NXR_SURFACE_SMOKE_PASSED`。

## 透明窗口预览

桌面示例使用无边框窗口，整个窗口都是客户区。默认背景透明，显式绘制的场景背景或覆盖层仍然有效。Windows 使用 DirectComposition，macOS 使用透明 CAMetalLayer，Linux 需要支持透明窗口的 X11 合成器或 Wayland 环境。移动端的透明画面由平台窗口系统合成，能看到哪些下层内容取决于宿主。

在 Windows 上可用以下命令运行持续预览。模型路径指向本地带有 SambaDance 动画的 GLB。

```powershell
nxr_surface_smoke --backend=d3d12 --show "--samba=$model"
nxr_surface_smoke --backend=vulkan --show "--samba=$model"
nxr_surface_smoke --backend=gles --angle-backend=d3d11 "--angle-dir=$angle" --show "--samba=$model"
```

Windows 下可用左键拖动，按 Esc 退出。省略 `--show` 会运行有固定结束条件的窗口测试，传入 `--captures=DIR` 可同时保存透明 PNG。预览分别统计提交间隔和渲染调用时间，便于检查繁忙时的帧间隔波动。

## 输出颜色

创建 `Isolated(surface, options)` 或调用 `AttachSurface()` 后，默认由合成器把线性 RGB 转成显示用的 sRGB，Alpha 保持线性。直接显示时无需额外的 Gamma 滤镜。无头渲染和 `DetachSurface()` 后的离屏合成默认输出线性值。读回和 PNG 标记跟随当前输出设置。

使用 `RenderToTexture()` 时，宿主最清楚纹理的用途。传给线性后处理的贴图保留默认值。若消费者直接使用 sRGB 数据，创建设备前设置 `options.host_.display_srgb_ = true`。UI 的 `NerionView` 已代为设置。

```cpp
XOS::Nerion::Isolated renderer(surface, options);
const auto status = renderer.Render(scene, camera);

/*
 * 宿主接管最终的显示转换时，明确请求线性输出。该设置在窗口重建后仍然有效。
 */
renderer.SetOutputTransform({});
const auto linearFrame = renderer.RenderToImage(scene, camera, {640, 480});

/*
 * 完成线性导出后恢复窗口的自动显示转换。
 */
renderer.UseAutomaticOutput();
const auto output = renderer.GetOutputTransform();
```

旧版接入如果已经在宿主中执行线性到 sRGB 的转换，需要保留上面的显式线性设置，避免两次编码。无头导出需要显示用的颜色时，调用 `UseDisplayOutput()`。曝光和色调映射由应用控制，自动模式不会根据帧内容调节亮度。

## macOS

从仓库根目录执行。将 `ANGLE_HEADERS` 指向含 EGL 头文件的目录，`ANGLE_LIBRARY_DIR` 指向对应 ANGLE 动态库目录。Vulkan 使用已安装的 Vulkan SDK 与 MoltenVK。Skia 配置使用同架构的 Skia SDK。

```sh
python3 benchmark/run-clean.py -m release --vulkan=y --angle_headers="$ANGLE_HEADERS" \
    --skia_root="$SKIA_ROOT" --skia_libdir="$SKIA_LIBDIR" -- sh -ec '
        xmake build nxr_surface_smoke
        for backend in metal gles vulkan; do
            xmake run nxr_surface_smoke --backend="$backend" --angle-dir="$ANGLE_LIBRARY_DIR"
            xmake run nxr_surface_smoke --backend="$backend" --angle-dir="$ANGLE_LIBRARY_DIR" --skia
        done
    '
```

AppKit 宿主在实际窗口中检查 `CAMetalLayer` 的 drawable 尺寸和像素比例。Apple M4 上，Metal、GLES／ANGLE 和 Vulkan／MoltenVK 均通过 Canvas2D 与 GPU Skia 两种模式，2× framebuffer 从 824×552 调整到 642×918。内部像素断言检查的是同一份保留内容的 RGBA8 离屏合成。桌面夹具还会在缩放前后提交独立的 Neutral MSAA 场景，随后检查原有 View 与 HUD 的保留图像。 [Apple 的 CAMetalLayer 接入说明](https://developer.apple.com/documentation/QuartzCore/CAMetalLayer)

## Windows

使用 Windows SDK 和 x64 工具链。设置 `ANGLE_HEADERS` 为包含 `EGL/egl.h`、`GLES3/gl3.h` 的目录，将配套 DLL 放在 `ANGLE_LIBRARY_DIR`。Vulkan 头文件可以由 `VULKAN_SDK` 提供，运行时使用 GPU 驱动安装的系统 Vulkan loader。两个后端可编入同一个客户端。

```powershell
py -3 benchmark/run-clean.py -m release "--angle_headers=$env:ANGLE_HEADERS" --vulkan=y -- powershell -NoProfile -Command 'xmake build nxr_surface_smoke; if ($LASTEXITCODE) { exit $LASTEXITCODE }; $app = Get-ChildItem "$env:NXR_TEST_RUN_DIR/build/windows" -Filter nxr_surface_smoke.exe -Recurse | Select-Object -First 1; py -3 benchmark/samples/surface/windows/verify.py $app.FullName --angle-dir "$env:ANGLE_LIBRARY_DIR"; exit $LASTEXITCODE'
```

四种启动分别验证显式 ANGLE、显式 Vulkan、自动选择 ANGLE、缺少 ANGLE 时自动选择 Vulkan。每种都使用真实 HWND 检查首帧、重复挂接、零尺寸暂停、尺寸变化和重建后的保留图像。Windows 客户端仓库副本还需要包含本项目 AVIF 供应目录中的 `dav1d/src/win32/thread.c` 及对应符号前缀。 [Win32 Vulkan Surface](https://registry.khronos.org/vulkan/specs/latest/man/html/VK_KHR_win32_surface.html)

Win32 宿主可以先包含 `windows.h`。直接使用枚举时，`AlphaMode::OPAQUE_ALPHA` 和 `PostEffect::HALFTONE_EFFECT` 避开 GDI 同名宏。

x64 Win32 客户端已在 Wine 上用 ANGLE 的 Desktop OpenGL 路径和系统 Vulkan 路径通过上述窗口生命周期检查，也分别验证了缺少另一种图形运行库时的启动。Windows 原生 D3D 驱动的验收使用上面的同一命令。

## Linux X11 与 Wayland

安装同时启用 X11 和 Wayland 的 GLFW 3.4，启用 Vulkan 并在相应桌面会话中运行。GLFW 只创建原生窗口并分发事件，Nerion 管理 Vulkan 设备、交换链和呈现。

```sh
python3 benchmark/run-clean.py -m release --vulkan=y -- sh -ec '
    xmake build nxr_surface_smoke
    NXR_SURFACE_PLATFORM=x11 xmake run nxr_surface_smoke
    NXR_SURFACE_PLATFORM=wayland xmake run nxr_surface_smoke
'
```

如果两个会话不同时可用，在各自的会话中单独执行对应命令。GLFW 可通过 `--glfw_root` 指向已有安装。用 GLFW 3.4 在 CI 中测试 Wayland 时，可让 Weston 在 Xvfb 上创建带输入座席的会话；早期 3.4 构建在没有座席时可能在 `glfwInit()` 中崩溃。[GLFW 上游问题](https://github.com/glfw/glfw/issues/2517)

在 ARM64 Alpine Linux 虚拟机上，X11 和 Wayland 均使用 Mesa llvmpipe 的 Vulkan 驱动通过了缩放、摘挂、重建窗口和保留图层像素检查。

## iOS

UIKit 宿主在同一 UIWindow 内改变宿主 View 的尺寸，再替换其 CAMetalLayer。应用在前台使用显示回调推进检查，离开前台会释放呈现挂接。应用窗口和控制台都会报告验收结果。

在 Apple Silicon 的 iOS 模拟器中运行时，将 `TBB_IOS_SIMULATOR` 指向为同一目标构建的 oneTBB 安装目录。系统必须有已启动的 iOS 模拟器。

```sh
python3 benchmark/run-clean.py -p iphoneos -a arm64 --appledev=simulator --target_minver=15.0 \
    -m release --tbb_root="$TBB_IOS_SIMULATOR" -- sh -ec '
        xmake build nxr_surface_smoke
        xcrun simctl install booted "$NXR_TEST_RUN_DIR/build/iphoneos/arm64/release/nxr_surface_smoke.app"
        xcrun simctl launch --terminate-running-process booted org.nxr.surface-smoke
    '
```

设备验收使用为 iOS 设备构建的 oneTBB 和宿主已有的开发签名。以应用的通过标记为运行结果。有相同 iOS 目标的 Skia SDK 时，可以启用 Skia 并在应用启动参数中加入 `--skia`，执行同样的 HUD 保留断言。 [Apple UIKit 自定义 Metal View](https://developer.apple.com/documentation/metal/creating-a-custom-metal-view)

使用 iOS 26.0 SDK 已构建 ARM64 UIKit 样例，部署下限为 iOS 15.0。默认构建和链接 Ganesh Metal 的构建均已检查应用包。UIKit 呈现、调整尺寸和替换图层仍需在 iOS 模拟器或设备上运行验收。

Android 使用 NativeActivity 样例，另外验证 HOME 返回后的同进程挂接与旋转。 [Android 验收命令](../android/README.md)

## tvOS 与 visionOS

UIKit 窗口与 iOS 运行同一套 Metal 验收。tvOS 模拟器使用 `-p appletvos --appledev=simulator --target_minver=16.0`，visionOS 窗口使用 `-p applexros --appledev=simulator --target_minver=1.0`。使用对应平台的 Abseil 和 oneTBB，或者用 `--nerion_parallel=n` 验证串行构建。安装相应系统的应用包后通过控制台的 `NXR_SURFACE_SMOKE_PASSED metal uikit` 确认结果。

## 多 View 离屏验收

`nerion_composition_tests` 使用固定随机种子构建 64 组交错的 3D 和 Skia 图层。CPU 检查验证两级嵌套只用两个分组临时目标，并验证移除图层后其保留目标会从下一帧计划退出。传入后端名可追加 GPU 像素验收，覆盖重合成、删除部分图层、反复重建整棵树和切换像素比例。

沿用上面的 SDK 配置，把构建和执行命令换成以下内容。ANGLE 对应的 Skia SDK 需启用 Ganesh GLES，macOS 构建参数为 `skia_gl_standard="gles"`。

```sh
xmake build nerion_composition_tests
xmake run nerion_composition_tests
xmake run nerion_composition_tests metal
xmake run nerion_composition_tests gles "$ANGLE_LIBRARY_DIR"
xmake run nerion_composition_tests vulkan
```

## Michelle 骨骼动画

将 Three.js 示例仓库中的 `examples/models/gltf/Michelle.glb` 作为 `--samba=/path/to/Michelle.glb` 传给桌面 `nxr_surface_smoke`。测试更换原生窗口后提交 120 帧，检查动作变化和回到同一时刻的像素。UIKit 验收可把同名资源打包进测试应用，通过 `--samba` 启用。

桌面 UI 构建中的 `nerion_desktop_tests metal --samba=/path/to/Michelle.glb --captures=/path/to/output` 在两次独立创建的窗口中分别播放 1200 帧，并导出两组固定姿势。后端参数也可选 `vulkan` 或 `gles --angle-dir=/path/to/angle`。`ui_nerion_tests metal --samba=/path/to/Michelle.glb` 检查嵌入 UI 后的合成像素，ANGLE 接入以 `gles /path/to/angle` 传入。要保留可交互的普通 UI 窗口，运行 `ui_samba_demo /path/to/Michelle.glb`。

### 三种接入方式的同帧对照

下例使用 Three.js r187 的 Michelle 模型、两次固定动作和一张仅将环境光强度设为零的对照帧。把测试二进制目录加入 PATH，并将 `THREE` 指向 r187 仓库。示例使用 2× 屏幕上 480 × 400 的自有窗口，导出图为 960 × 800。对比程序要求尺寸完全相同。

```sh
model="$THREE/examples/models/gltf/Michelle.glb"
node benchmark/tests/three-samba-viewport.mjs "$THREE" "$model" captures/three
nxr_surface_smoke --backend=metal --samba="$model" --captures=captures/host
NXR_SAMBA_CAPTURE_DIR=captures/view ui_nerion_tests metal --samba="$model"
nerion_desktop_tests metal --samba="$model" --captures=captures/shell
python3 benchmark/tests/compare-samba-viewport.py captures/three captures/host captures/view
python3 benchmark/tests/compare-samba-viewport.py captures/three captures/shell --window-runs 2
python3 benchmark/tests/compare-samba-viewport.py captures/host captures/view --exact
python3 benchmark/tests/compare-samba-viewport.py captures/host captures/shell --window-runs 2 --exact
```

Windows 原生接入可用 `--backend=d3d12`。宿主的导出帧使用同一设备和显示变换，View 读取 UI 合成后的目标，自有窗口导出已提交的角色图层。导出发生在计时循环之外。脚本逐帧检查轮廓、Alpha、不透明区域和暗部，缺帧或超差时返回非零退出码。

在 1× 屏幕上，自有窗口的参考图需要按真实像素单独渲染。运行 `node benchmark/tests/three-samba-viewport.mjs "$THREE" "$model" captures/three-1x 480x400`，再用 `captures/three-1x` 比对 `captures/shell`。其他缩放比例也按导出图的实际尺寸传参。
