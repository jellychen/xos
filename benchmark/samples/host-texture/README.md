# 宿主 GPU 纹理验收

三个样例各自创建宿主 GPU 队列或上下文，把目标纹理交给 Nerion，然后从宿主侧读取像素做断言。Metal 验证多 View、两种尺寸、透明背景和渲染器销毁后的纹理。ANGLE 验证宿主留下的 GL 状态，以及销毁 Nerion 后原 EGL 上下文与纹理仍然可用。Vulkan 验证同一图像在采样布局下再次提交和销毁后的设备所有权。

在 macOS 上，`ANGLE_HEADERS` 指向含 EGL 和 GLES3 头文件的目录，`ANGLE_LIBRARY_DIR` 指向同版本 ANGLE 库，需要包含 Desktop OpenGL 翻译后端。Vulkan 使用已配置的 Vulkan SDK 与 MoltenVK。宿主设备需要能够访问桌面 GPU。

```sh
export ANGLE_LIBRARY_DIR
python3 benchmark/run-clean.py -m release --angle_headers="$ANGLE_HEADERS" --vulkan=y -- sh -ec '
    xmake build nerion_host_texture_tests
    xmake build nerion_host_gles_tests
    xmake build nerion_host_vulkan_tests
    xmake run nerion_host_texture_tests
    xmake run nerion_host_gles_tests "$ANGLE_LIBRARY_DIR"
    xmake run nerion_host_vulkan_tests
'
```

Windows 同样可以运行 `nerion_host_gles_tests`，参数为配套 ANGLE DLL 目录。Windows 和 Linux 可以运行 Vulkan 夹具，构建时启用 `--vulkan=y`。窗口独占呈现使用 [原生 Surface 验收](../surface/README.md)。

`nerion_host_gles_tests` 还会在外部 GL 绘制方修改裁剪、写入掩码、像素缓冲和光栅化状态后，连续两次调用 `AngleContext::ResetContext(renderer)`，然后逐像素检查保留图层合成与重绘。构建时提供启用了 Ganesh GLES 的 Skia SDK 后，同一测试会叠加两个颜色不同的 SkiaView，在每个 painter 中检查 EGL context 和绘制面，并验证 painter 抛出异常后下一帧仍然正确。

Android 和 Linux 在构建 Nerion 时可使用 `--nerion_backends=gles --gles_link=system`，构建目标 `nerion_host_gles_tests`。在目标系统上直接运行这个程序会使用系统 EGL 和 GLES，并检查宿主纹理的像素以及绘制前后的真实上下文绑定。
