# Android Capture 基准应用

用 Android NDK 和目标 ABI 的 FFmpeg SDK 构建 `capture_android_probe`。例如 ARM64 的 Android 5 兼容构建可用以下命令。

```sh
xmake f -p android -a arm64-v8a --ndk="$NDK" --ndk_sdkver=21 --runtimes=c++_shared \
    --capture_only=y --capture_ffmpeg_root="$FFMPEG_SDK" -m release
xmake build capture_android_probe
```

以 Android API 35 编译本目录的 `CaptureActivity.java` 和组件的 Java 桥接源码，使用本目录的清单打包测试 APK。原生库放在对应的 `lib/<ABI>/`，包括 `libcapture_android_probe.so`、`libcapture.so`、NDK 的 `libc++_shared.so` 及所用的 FFmpeg 共享库。

安装测试 APK 后，通过 `source` 参数选择 `screen`、`record`、`camera` 或 `microphone`。每次用 `-S` 关闭上一次运行的测试进程。

```sh
adb shell am start -S -n org.nxr.capture.benchmark/.CaptureActivity --es source screen
adb logcat -s CaptureProbe
```

截屏在系统选择器中选整个屏幕。Android 14 及以上测试窗口录制时选择单个应用。Android 13 及以下的窗口测试应返回 `77`，对应 `UNSUPPORTED`。允许摄像头或麦克风权限后，测试分别检查视频帧或 PCM 块。

`CAPTURE_RESULT <source> 0` 表示通过，`78` 表示权限拒绝。PNG 和 MP4 可用 `adb exec-out run-as org.nxr.capture.benchmark cat files/capture.png` 或 `files/capture.mp4` 取回检查。
