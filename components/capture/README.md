# Capture 采集组件

`capture` 提供屏幕和窗口截图、窗口录制、摄像头帧和麦克风 PCM。宿主通过 `add_deps("capture")` 和 `<components/capture/capture.h>` 接入。接口返回拥有数据的 C++ 值，可直接交给渲染器、编码器或音频处理代码。

```sh
xmake f --capture_only=y
xmake build capture
xmake test capture_tests/capture
```

完整工程用 `--capture=y`。程序可先调用 `XOS::Capture::IsCurrentSystemSupported()` 查询当前构建的能力。该查询不访问设备，不触发授权。部分支持返回 `PARTIALLY_SUPPORTED`，具体来源仍以调用结果为准。

| 目标 | Xmake 平台 | 可用能力与依赖 |
| --- | --- | --- |
| Windows | `windows`、`mingw` | GDI 截屏和窗口帧。摄像头、麦克风需 FFmpeg DirectShow |
| macOS | `macosx` | 系统框架提供屏幕、窗口、摄像头和麦克风 |
| Linux | `linux` | X11、Wayland、PulseAudio 按构建依赖启用。FFmpeg 可提供 x11grab、V4L2、ALSA |
| Android、Wear OS | `android` | 使用 Android 桥接层。单应用窗口需要 API 34 及以上和系统选择器 |
| iOS、iPadOS、tvOS、visionOS | `iphoneos`、`appletvos`、`applexros` | ReplayKit 采集宿主画面，摄像头和麦克风取决于系统与设备 |
| watchOS | `watchos` | 仅麦克风，其他来源和文件输出返回 `UNSUPPORTED` |
| HarmonyOS/OpenHarmony | `harmony` | API 12 及以上的原生屏幕、窗口、摄像头和音频接口 |
| FreeBSD、NetBSD、OpenBSD、DragonFly BSD、BSD | `bsd` 加 `--target_os` | 按 XCB、GStreamer 和目标 FFmpeg 的设备支持启用 |
| Solaris、AIX、Haiku、Cygwin | `cross` 加 `--target_os` | 提供匹配的 FFmpeg 和 Common 依赖后可使用对应的 Unix 输入，否则返回 `UNSUPPORTED` |
| Emscripten、WASI、Generic 或未知目标 | `wasm` 或 `cross` | 无原生采集后端，所有采集和文件接口均返回 `UNSUPPORTED` |

`--capture_stub=y` 可强制构建只返回 `UNSUPPORTED` 的接口库，不链接 Common、线程库或 FFmpeg。跨平台构建要使用目标工具链，Apple 移动平台、Android 和 HarmonyOS 要选上表中的原生平台。`cross` 加系统名不会自动提供对应的移动 SDK。交叉编译 Unix 时，未提供目标 FFmpeg SDK 将使用回退实现。

`--capture_ffmpeg=n` 保留可独立工作的原生输入，关闭 FFmpeg 设备和文件编码。未启用编码时，`SaveScreenshot` 和 `RecordWindow` 会在打开设备前返回 `UNSUPPORTED`。原始画面可通过 `Screenshot` 或 `Open` 获取。原始采集或回退构建只需安装 `capture`。

`--capture_ffmpeg_root=PATH` 可指定目标平台的 FFmpeg 6.1 或更新 SDK，也可复用 `--audio_ffmpeg_root`。Windows、macOS、Linux、Android、iOS 和 iPadOS 默认使用托管依赖。tvOS、visionOS、HarmonyOS 和 BSD 需要显式提供 SDK 才会启用文件输出。SDK 需要 `avformat`、`avcodec`、`avutil`、`swscale` 和 `swresample`，Windows 和 Unix 桌面还需 `avdevice`。启用 zlib、PNG 编码器、MPEG-4 编码器和 MP4 封装器。使用自定义静态 SDK 时，除 Windows 外会链接系统 zlib，其他外部库由宿主提供。

启用编码时执行 `xmake install -o <sdk目录> common capture` 安装头文件、库和使用说明。静态接入时先链接 `capture`，再链接 `common`。使用外部 FFmpeg SDK 时，宿主发布包同步部署该 SDK 的运行库。Linux 和 BSD 可用 `--capture_strict=y` 验证 X11、Wayland 构建依赖，缺少 XCB、GIO 或 GStreamer 开发依赖时构建会明确报错。

## 使用

在工作线程调用 `Open()`、`Screenshot()` 或 `RecordWindow()`。`Options.open_timeout_` 限定打开来源及系统选择器的等待时间，默认为 90 秒。`Open(options, cancel)` 在打开过程中观察原子取消标志。少数系统同步调用会先返回给 Capture，再响应取消。`Stream::Read()` 接收单调时钟截止时间。超时后可继续读取。视频为自顶向下的 BGRA8，麦克风为交错 `float` PCM。队列满时丢弃最旧的样本，权限撤销后丢弃尚未交付的样本。Windows 和 X11 的窗口来源需要原生窗口 ID。Wayland 会使用系统选择器。

调用示例、平台选择检查、无设备回归测试和性能基准见仓库的 [benchmark/capture](../../benchmark/capture/README.md)。

录制用 `Capture::RecordWindow(options, "window.mp4", stop)`。`options.source_` 设为 `WINDOW`，`stop` 是调用者持有的 `std::atomic_bool`。在工作线程外将它设为 `true`。首帧到达前会取消，有有效帧后会封装文件并返回。文件为无声 MP4，麦克风通过独立流读取。首帧决定输出尺寸，最大为 3840 × 2160，宽高调整为编码器要求的偶数。窗口比例变化时等比缩放并补黑边。静止画面的最后一帧持续到停录。PNG 和 MP4 成功写完后发布到目标路径，失败时保留已有文件。

## 平台接入

- **Windows / MinGW**：GDI 采集虚拟桌面或指定窗口。窗口 ID 为十进制或 `0x` 开头的 `HWND`。最小化和关闭的窗口返回 `UNAVAILABLE`。可读取到的窗口显示保护设置会使窗口采集返回 `PERMISSION_DENIED`。摄像头和麦克风用 DirectShow，空 ID 选首个对应设备，也可传设备名称。[窗口显示保护](https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-getwindowdisplayaffinity)
- **macOS**：macOS 12.3 起用 ScreenCaptureKit，旧版使用 Quartz。截屏默认取主屏，窗口 ID 使用十进制 `CGWindowID`。摄像头和麦克风使用 AVFoundation，可传设备的 `uniqueID`。宿主负责请求屏幕录制权限，并在 `Info.plist` 声明和请求摄像头、麦克风访问。
- **Linux / BSD X11**：安装 `xcb` 开发包可使用 XCB。FFmpeg 启用 `x11grab` 时也可提供 X11 采集。截屏默认使用 `$DISPLAY`，窗口使用十进制或十六进制 XID。摄像头默认 `/dev/video0`，也可传 `/dev/videoN`。Linux 麦克风可用 ALSA 或 GStreamer PulseAudio 插件。默认先尝试 ALSA，可用 `pulse:设备名` 选 PulseAudio。BSD 麦克风取决于目标 FFmpeg 的 sndio 或 OSS 设备支持。
- **Linux / BSD Wayland**：构建时提供 `gio-unix-2.0`、`gstreamer-app-1.0` 和 `gstreamer-video-1.0`。运行时安装 PipeWire、GStreamer 的 `pipewiresrc` 和桌面对应的 XDG ScreenCast portal。保持 ID 为空，由系统选择屏幕或窗口。合成器只提供屏幕共享时，窗口采集返回 `UNSUPPORTED`。用户结束共享或 portal 退出后，已有流返回 `UNAVAILABLE`。可用 `pulse:设备名` 接入 GStreamer PulseAudio 输入。[ScreenCast portal 接口](https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.ScreenCast.html)
- **iOS、iPadOS、tvOS、visionOS**：ReplayKit 可用时截取宿主 App 的画面，ID 留空。摄像头和麦克风取决于平台可见设备及授权，visionOS 的摄像头使用公开可用的 AVFoundation 设备，麦克风使用宿主音频会话。watchOS 使用宿主音频会话采集麦克风。宿主需配置使用说明并授权。在 visionOS 和 watchOS 上，宿主还需激活支持录音的音频会话。[ReplayKit 接口](https://developer.apple.com/documentation/replaykit/rpscreenrecorder)
- **HarmonyOS/OpenHarmony**：使用 API 12 或更新系统 SDK。AVScreenCapture 提供主屏或传入窗口 ID 的采集。`Open()` 在启动超时内等待系统授权和首帧，用户拒绝时返回 `PERMISSION_DENIED`。Camera Kit 提供预览帧，OHAudio 提供麦克风 PCM。宿主通过 ArkTS 请求 `ohos.permission.CAMERA`、`ohos.permission.MICROPHONE`。[AVScreenCapture 接口](https://developer.huawei.com/consumer/en/doc/harmonyos-references/capi-native-avscreen-capture-h/)

### Android 和 Wear OS

将 `platform/android/org/nxr/capture/` 下的 Java 源码加入宿主应用，以 API 34 或以上编译。安装版 SDK 把 Java 源、清单和 R8 规则一起放在 `share/nxr/capture/android/` 下。`CaptureBridge.install(context)` 初始化 JNI，可运行在 Android 5 及以上。摄像头由 Camera2 提供，麦克风由 AudioRecord 提供。`CAMERA` 和 `RECORD_AUDIO` 权限由宿主在使用前请求。默认选第一个摄像头，也可传 Camera2 的设备 ID。

用 `--runtimes=c++_shared` 配置 Android 构建。将 `libcapture.so`、同一 NDK 的 `libc++_shared.so` 和所用 FFmpeg 共享库打包到各自的 ABI 目录。`libcapture.so` 使用 16 KiB ELF 对齐。宿主发布时也要检查其余原生依赖的 ELF 对齐，以及 APK 内未压缩 `.so` 的 ZIP 对齐。可用 `zipalign -c -P 16 -v 4 <APK>` 检查后者。[Android 16 KiB 页面兼容说明](https://developer.android.com/guide/practices/page-sizes)

屏幕采集使用 `MediaProjectionManager.createScreenCaptureIntent()` 发起用户授权。授权后，可调用 `CaptureProjectionService.start(...)` 把授权结果交给组件提供的前台服务。其 `ResultReceiver` 收到 `RESULT_OK` 后再从工作线程调用 C++ 采集。`Open()` 等待首帧或首个 PCM 块，并在启动期间返回权限、设备错误或取消。服务在授权闲置 90 秒后退出。已有前台服务的宿主也可直接调用 `CaptureBridge.offerProjection(...)`。窗口采集要求 Android 14 或更新版本，用户须在系统选择器中选择单个应用，宿主把对应的单应用投影标记为 `selectedSingleApp`。每次操作使用一次授权投影，关闭流时释放。[Android MediaProjection](https://developer.android.com/media/grow/media-projection)

宿主清单应合并安装包中的 `AndroidManifest.xml`，并按实际使用的来源声明摄像头、录音及媒体投影前台服务权限。

启用 R8 时保留桥接类和方法，例如 `-keep class org.nxr.capture.CaptureBridge { *; }`。

## 发行验证

桌面平台先运行自动回归，再在目标系统对实际设备运行 `capture_probe`。窗口 ID 为 `-` 时使用平台默认选择方式。`record` 的计时从命令启动开始，包含选择窗口的时间。探针返回 `77` 表示能力不可用，`78` 表示系统权限被拒绝。

设备验收时分别检查窗口缩放、关闭窗口、断开摄像头或麦克风、拒绝授权及再次启动。移动目标可构建 `capture_probe` 检查 SDK 和链接兼容性。Android、Apple 移动平台和 HarmonyOS 的实际授权、取样和文件输出通过宿主 App 在真机上验收。

## 返回值

`UNSUPPORTED` 表示系统版本、当前桌面、系统组件或构建缺少对应能力。`PERMISSION_DENIED` 表示系统或用户拒绝授权。`UNAVAILABLE` 表示当前窗口、设备或会话不可用。`TIMEOUT` 表示等待截止，`CANCELLED` 表示录制在产生首帧前停止，`IO_ERROR` 表示编码或输出失败。
