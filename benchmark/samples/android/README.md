# Android 宿主验收

`nxr_android_smoke` 是 ARM64 NativeActivity 样例。窗口由 Android 提供，应用通过 `AndroidWindowSurface(window)` 为 Nerion 持有一个独立的原生窗口引用。窗口销毁时先解除挂接，保留渲染设备及 View 树供新窗口继续使用。

样例同时绘制启用 4× MSAA 的 3D View 和独立 HUD。HUD 可以使用 Canvas2D 或 GPU Skia。首次挂接和窗口销毁后都读回 RGBA8 合成，检查背景、HUD 和不透明网格的内部像素。重新挂接相同尺寸的窗口时，首帧直接合成原有 View 图像，脚本逐像素核对重挂前后的场景区域与 HUD。画面也包含一块粗糙透射玻璃。首次启动会加载 ASCII FBX 并检查带小数平移的模型边界。随后在 GPU 上分别绘制 Draco GLB 和原始 glTF 的初始与动画姿势，核对共享几何、独立骨骼和 Morph 的像素输出。

## 构建

从仓库根目录运行。使用 Android NDK r28 或更新版本、Android SDK 35、支持 `-P 16` 的 Build Tools，以及为 ARM64 Android 构建的 Abseil 和 oneTBB。令 `ABSEIL_ANDROID` 指向目标平台的 Abseil 安装目录，`TBB_ANDROID` 指向包含 `include` 和 `lib/libtbb.a` 的安装目录。样例链接时检查未解析符号，避免 APK 安装后才暴露依赖缺失。

导出 `ANDROID_NDK_HOME`、`ANDROID_SDK_ROOT`、`ANDROID_BUILD_TOOLS` 和调试签名密钥库路径 `ANDROID_KEYSTORE`。在 macOS 上将 `NDK_HOST_TAG` 设为 `darwin-x86_64`，在常见的 x86-64 Linux 上设为 `linux-x86_64`。将 `ANDROID_SERIAL` 设为专用竖屏 ARM64 模拟器的序列号，并确保 `adb` 和 `ffmpeg` 已加入 PATH。

```sh
python3 benchmark/run-clean.py -p android -a arm64-v8a -m release --ndk="$ANDROID_NDK_HOME" \
    --ndk_sdkver=24 --runtimes=c++_shared --gles_link=system --vulkan=y \
    --tbb_root="$TBB_ANDROID" --abseil_root="$ABSEIL_ANDROID" -- sh -ec '
        xmake build nxr_android_smoke
        apk_dir="$NXR_TEST_RUN_DIR/apk"
        native="$NXR_TEST_RUN_DIR/build/android/arm64-v8a/release"
        mkdir -p "$apk_dir/stage/lib/arm64-v8a" "$apk_dir/stage/assets"
        cp "$native/libnxr_android_smoke.so" "$apk_dir/stage/lib/arm64-v8a/"
        cp "$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/$NDK_HOST_TAG/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so" \
            "$apk_dir/stage/lib/arm64-v8a/"
        cp benchmark/tests/assets/fbx-concave.fbx benchmark/tests/assets/gltf-draco.glb \
            benchmark/tests/assets/gltf-draco-raw.gltf "$apk_dir/stage/assets/"
        "$ANDROID_BUILD_TOOLS/aapt2" link --manifest benchmark/samples/android/AndroidManifest.xml \
            -I "$ANDROID_SDK_ROOT/platforms/android-35/android.jar" -o "$apk_dir/unsigned.apk"
        (cd "$apk_dir/stage" && zip -q -0 -r "$apk_dir/unsigned.apk" lib assets)
        "$ANDROID_BUILD_TOOLS/zipalign" -P 16 -f 4 "$apk_dir/unsigned.apk" "$apk_dir/aligned.apk"
        "$ANDROID_BUILD_TOOLS/apksigner" sign --ks "$ANDROID_KEYSTORE" \
            --out "$apk_dir/nxr-android-smoke.apk" "$apk_dir/aligned.apk"
        python3 benchmark/samples/android/verify.py "$apk_dir/nxr-android-smoke.apk" \
            --serial "$ANDROID_SERIAL"
    '
```

## 验收

脚本依次启动系统 GLES 和 Vulkan，核对 FBX、Draco 动画、首次呈现、离屏保留、同进程重挂后的合成首帧以及横屏重绘。它检查实际画面中的中心物体和左上角 HUD，分别比较中央场景和 HUD 区域的 RGB 误差。日志和 PNG 写入 `build/model-reference/android-surface`。

测试 Skia 时，用为 ARM64 Android 构建的 Ganesh SDK，同时启用 GLES 和 Vulkan，再给 xmake 增加 `--skia_root="$SKIA_ROOT" --skia_libdir="$SKIA_LIBDIR"`。如果 SDK 拆分为 Skia、skcms 和 cpu-features 三个静态库，增加 `--skia_libs=skia,skcms,cpu-features`。将上方的验收命令替换为以下命令，避免覆盖 Canvas2D 的采集文件。

```sh
python3 benchmark/samples/android/verify.py "$apk_dir/nxr-android-smoke.apk" \
    --serial "$ANDROID_SERIAL" --skia --output build/model-reference/android-surface/skia
```

`--skia` 要求应用收到带 GPU `recordingContext()` 的 `SkCanvas`，并验证同尺寸重挂的合成首帧没有重新绘制这个 HUD。

验收脚本会核对重挂和旋转后的驱动名称与首次呈现一致。使用专用 AVD 验证主机 GPU 时，可在启动模拟器时传入 `-gpu host -feature Vulkan`，并在验收命令中加入 `--gles-driver "Apple M4" --vulkan-driver "Apple M4"`，或换成实际要验证的驱动名称。这样可以检测启动后回退到软件驱动的情况。 [Android 模拟器图形加速](https://developer.android.com/studio/run/emulator-acceleration)

Android Vulkan 把方向转换交给系统呈现层。交换链使用宿主窗口的像素尺寸，View 的内容和布局以该尺寸绘制。设备旋转期间，宿主的尺寸变更和 Vulkan 的 `OUT_OF_DATE` 触发交换链重建。 [Android Vulkan 方向处理](https://developer.android.com/games/optimize/vulkan-prerotation)

在 Android API 35 的 ARM64 SwiftShader 模拟器上，GLES 与 Vulkan 均通过 Canvas2D 和 Skia 的完整用例。两种 HUD 模式的窗口都从 360×640 转为 640×360，首次同尺寸重挂直接合成保留内容。横屏中央场景的跨后端平均 RGB 通道差为 `0.0213/255`，Canvas2D 与 Skia 的 HUD 区域分别为 `0.0434/255` 和 `0.0539/255`。

同一个 APK 也通过了 Android API 35 ARM64 主机加速模拟器的 Canvas2D 和 GPU Skia 用例。系统 GLES 报告 Apple M4 的 OpenGL ES Translator，Vulkan 报告 Apple M4，并由主机 KosmicKrisp 驱动。两种 HUD 模式下，横屏中央场景的跨后端平均 RGB 通道差均为 `0.0575/255`，HUD 为 `0.0000/255`。

两种模拟器的系统 GLES 和 Vulkan 都通过 ASCII FBX 检查。Draco GLB 和原始 glTF 在两个动画姿势逐字节一致。同尺寸窗口重挂前后，中央场景和 HUD 的采样区域逐像素一致。此次验收使用串行构建，Android 真机驱动仍待验证。

要额外检查 Michelle 的骨骼动画，在签名前将 Three.js 的 `Michelle.glb` 放进 APK 的 `assets/`。启动 NativeActivity 时加 `--ez samba true`，可结合 `--ez vulkan true`。同一挂接代的 `NXR_SAMBA_POSES_PASSED` 和 `presented=1` 表示固定姿势通过像素检查且动画帧已经提交到原生窗口。
