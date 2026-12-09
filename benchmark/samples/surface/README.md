# 原生 Surface 验收

`nxr_surface_smoke` 在宿主的 UI 线程创建原生窗口，由宿主提供物理像素尺寸和缩放比例。测试会首先呈现 3D View 和独立的 HUD，修改场景颜色后只更新 3D View，再通过 `Compose()` 呈现。它随后检查零尺寸跳过呈现、调整尺寸、销毁原窗口、离屏读回已保留的 View，以及替换窗口后直接合成首帧。成功时输出 `NXR_SURFACE_SMOKE_PASSED`。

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

使用原生 Windows xmake 工具链。将 ANGLE 动态库所在目录加入 `PATH`，Vulkan 配置使用已安装的 Vulkan SDK 和可驱动桌面呈现的适配器。以下示例在 PowerShell 中运行。

```powershell
py -3 benchmark/run-clean.py -m release "--angle_headers=$env:ANGLE_HEADERS" --vulkan=y -- cmd /d /c 'xmake build nxr_surface_smoke && xmake run nxr_surface_smoke --backend=gles && xmake run nxr_surface_smoke --backend=vulkan'
```

Win32 宿主持有两代 HWND，使用消息泵和实际客户区尺寸。编译时可启用 Skia，并传入 `--skia` 验证独立 HUD。 [Win32 Vulkan Surface](https://registry.khronos.org/vulkan/specs/latest/man/html/VK_KHR_win32_surface.html)

Win32 宿主可以先包含 `windows.h`。直接使用枚举时，`AlphaMode::OPAQUE_ALPHA` 和 `PostEffect::HALFTONE_EFFECT` 避开 GDI 同名宏。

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
