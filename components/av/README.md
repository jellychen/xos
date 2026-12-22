# AV 音视频

链接 `add_deps("av")`，包含 `<components/av/av.h>`，通过 `XOS::AV` 使用视频 API。音频实现和公开头文件位于 `components/av/audio`，只用音频时链接 `audio` 并包含 `<components/av/audio/audio.h>`。 [音频 API](audio/README.md)

```sh
xmake f --av_only=y -m release
xmake test 'av_tests/*'
```

用 `xmake run av_tests --check-seeks /path/to/clip.mp4` 对短片做精确定位检查。测试先顺序解码记录每帧时间戳，再对比 8 次前后拖动的目标帧。建议包含有 B 帧的开放式 GOP 素材，覆盖关键帧附近的解码顺序与显示顺序差异。

原生后端直接链接 FFmpeg 6.1 或更新版本的库。交叉编译、指定硬件后端或使用自定义构建时，通过 `--audio_ffmpeg_root=/path/to/sdk` 提供目标平台的 FFmpeg SDK。AV 需要 `avformat`、`avcodec`、`avutil`、`swresample` 和 `swscale`。静态 SDK 的额外依赖可以通过 `--audio_ffmpeg_links` 传入。

桌面 AV 回归由 macOS、Windows、Linux x64 和 Linux ARM64 的 CI 运行，覆盖软件解码、播放、音频混合与恢复逻辑、合轨和导出。原生音频设备、硬件编解码和窗口渲染在目标设备上验收。桌面 `VideoView` 的原生验收命令见 UI 文档。 [桌面 AV 检查](../../.github/workflows/av.yml) [VideoView 验收](../ui/README.md#videoview)

## 平台与启动检查

应用启动时用 `XOS::AV::IsCurrentSystemSupported()` 决定是否显示音视频入口。只做检查可以仅包含 `<components/av/system-support.h>`。查询不会打开文件、连接网络、初始化编解码设备或申请权限。

```cpp
#include <components/av/av.h>

XOS::AV::Result<std::unique_ptr<XOS::AV::VideoPlayer>> OpenMovie(
    const std::filesystem::path& path) {
    XOS::AV::VideoPlayerOptions options;
    options.sound_ = XOS::Audio::IsCurrentSystemSupported() == XOS::SystemSupport::SUPPORTED;
    return XOS::AV::VideoPlayer::Open(path, options);
}
```

- `SUPPORTED` 表示已编入媒体和音频输出后端。具体格式、硬件和设备还需在运行时确认。
- `PARTIALLY_SUPPORTED` 表示仍可解码和编辑，当前后端缺少原生音频输出。用 `sound_ = false` 可静音播放。有声播放需要启动缺失的输出后端时返回 `Error::Code::UNSUPPORTED`。
- `UNSUPPORTED` 表示当前构建没有媒体后端。可以直接调用上面的打开接口并检查 `!opened && opened.GetError().code_ == XOS::AV::Error::Code::UNSUPPORTED`。文件、内存、URL、硬件探测、预览、合轨和导出均在读写前失败。播放器按顺序发出 `OPENING` 和 `ERROR`，导出不会覆盖目标文件。异步接口返回已完成的 future，事件在调用线程内发出。

| 目标 | Xmake 入口与后端选择 |
| --- | --- |
| Windows、macOS、Linux | 使用 `windows` / `mingw`、`macosx`、`linux`。可使用托管 FFmpeg 包或目标 SDK。桌面 UI 支持 Windows、macOS 和 Linux 的原生工具链。 |
| Android、Wear OS | 使用 `android`，原生音频通过 Oboe，硬件能力由 FFmpeg 和设备共同决定。 |
| iOS、iPadOS | 使用 `iphoneos`。可使用托管 FFmpeg 包或目标 SDK。 |
| watchOS、tvOS、visionOS | 使用 `watchos`、`appletvos`、`applexros`。提供 `--audio_ffmpeg_root` 后启用原生后端。Apple 移动端可使用 URLSession。 |
| HarmonyOS / OpenHarmony | 使用 `harmony`，提供 `--audio_ffmpeg_root` 和 `--libcurl_root`。 |
| FreeBSD、NetBSD、OpenBSD、DragonFly BSD、BSD | 使用 `bsd`，提供 `--audio_ffmpeg_root`。原生设备按目标编译器识别，其他 BSD 可保留离线处理能力。 |
| Solaris、AIX、Haiku、Cygwin | 当前使用不依赖媒体 SDK 的降级后端。 |
| Emscripten、WASI、Generic | 降级后端提供能力查询和同步 AV 接口。可用 `#if XOS_AV_HAS_ASYNC` 保护依赖线程的异步、取消和旧音频接口。 |

通过 Xmake 的 `add_deps("av")` 接入时，目标会自动传递编译选项。手动链接 Generic 同步版静态库时，调用方也要定义 `XOS_AV_SYNC_ONLY`，使公开结构体与库的布局一致。

表中要求显式提供的 SDK 未配置时，构建会自动选择降级后端。通用 `-p cross` 工具链和关闭网络组件的 `--net=n` 构建也使用降级后端。启用原生后端仍需匹配架构的完整 SDK 和系统依赖。指定错误的 SDK 路径或缺少编译工具时会产生构建错误。可在任意平台用 `--av_stub=y` 强制选用降级后端进行测试。独立 AV 降级构建只需要目标 C++20 工具链和标准库。

```sh
xmake lua benchmark/av/platform-check.lua
python3 benchmark/run-clean.py --av_only=y --av_stub=y --net=n -m release -y -- xmake test 'av_unsupported_tests/*'
```

## 播放与预览

`VideoPlayer::OpenSource()` 和 `OpenSourceAsync()` 接受 `MediaSource::File()`、`Memory()` 或 `Url()`。`Memory(std::move(bytes))` 接管已有分配，音频和视频共用缓冲区。`Url()` 使用 HTTP(S) Range 请求读取单文件媒体。原生 UI 可以选择启用同一内核的 `VideoView`。 [UI 接入说明](../ui/README.md#videoview)

`VideoPlayer::Open()` 返回暂停状态的播放器。首次有声播放才打开默认音频设备。宿主在渲染循环调用 `Update()`，把默认返回的 RGBA8 帧交给自己的 UI 或渲染器。帧可跨线程持有，播放器和读取器在同一时刻由一个线程操作。

```cpp
#include <components/av/av.h>
#include <iostream>
#include <utility>

using namespace XOS::AV;
using namespace std::chrono_literals;

int main() {
    auto opened = VideoPlayer::Open("clip.mp4");
    if (!opened) {
        std::cerr << opened.GetError().message_ << '\n';
        return 1;
    }
    auto player = std::move(opened).GetValue();
    if (auto started = player->Play(); !started) {
        std::cerr << started.GetError().message_ << '\n';
        return 1;
    }

    // Invoke Update() on each render tick while the player is active.
    auto frame = player->Update();
    if (!frame) {
        std::cerr << frame.GetError().message_ << '\n';
        return 1;
    }
    // A successful null frame means the first picture's time has not arrived yet.
}
```

`Pause()`、`Stop()`、`Replay()`、`Seek(1500ms)`、`SeekBy(-500ms)`、`StepForward()`、`SetVolume(0.5f)`、`SetMuted()` 和 `SetLooping(true)` 用于控制播放。通过 `GetState()` 和 `Position()` 获取状态，`CurrentFrame()` 可以持有当前画面。逐帧读取使用 `VideoReader::Read()`，按时间取帧使用 `FrameAt(1500ms)`。元数据中的宽高为源编码尺寸，取帧结果已应用直角旋转，渲染时使用帧自己的宽高和行跨度。

拖动时调用 `BeginScrub()`，移动时调用 `ScrubTo(time)`，松手时调用 `EndScrub(time)`。`ScrubTo()` 返回覆盖目标时间的帧。拖动期间暂停音频，结束时定位到最终位置、同步音频，并恢复拖动前的播控状态。需要跳过过时的请求时，可向 `ScrubTo()` 传入取消令牌。 连续拖动时，读取器在目标附近保留最多 8 帧的解码引用，按每个读取器约 24 MiB 估算上限。固定大小的硬件表面池跳过该缓存。小幅反向定位可直接复用已有画面，不做像素复制。

`VideoPlayerOptions::on_event_` 和 `SetOnEvent()` 接收 `VideoPlaybackEvent`。事件覆盖加载开始、准备完成、状态或进度更新、定位完成、播完、循环及失败，并附带当前时间、帧和错误。回调在执行操作的线程上调用。原生后端的 `OpenSourceAsync()` 加载事件由工作线程发出。回调中的帧和错误为借用引用，可通过 `CurrentFrame()` 持有画面。需要操作播放器时，在回调返回后再执行。

HTTP 读取未命中缓存或音频等待数据时，监听器收到 `BUFFERING`。同一次操作中的多次 Range 请求和重试合并报告。操作成功且缓冲结束后收到 `BUFFERED`。网络最终失败时依次收到 `BUFFER_FAILED`、`ERROR`，可检查 `event.error_->code_ == Error::Code::NETWORK`。如果只想跟踪每次网络请求，可设置 `VideoDecodeOptions::on_network_wait_`，进入等待传入 `true`，结束传入 `false`，成功与否以操作结果为准。读取器最多保留 7 个旧的编码数据窗口，用于反向定位。完整响应仍受全局缓存预算限制。

界面通常只需要 [VideoView 的 UI 线程事件](../ui/README.md#videoview)，可以避免为短暂的网络读取反复显示加载提示。

`OpenAsync()` 可把打开和探测放到工作线程。取帧、播放更新和拖动操作可能读取本地文件或解码关键帧之后的帧。交互端可把播放器放在专用线程，并向 UI 交付最近完成的图像。

## 音视频合成

合轨时直接调用 `Mux()`。它保留视频和音频的压缩数据，输出扩展名决定容器。容器要求两条轨道的编码可封装时，合轨无需转码。

```cpp
auto result = XOS::AV::Composition::Mux("picture.mp4", "sound.m4a", "output.mp4");
```

剪辑时可顺序追加视频，也可指定时间和层级来叠加画面。音频片段按输出时间独立放置并混音，视频原声默认保留。输出为恒定帧率的 MP4，音频混为 48 kHz 双声道 AAC，输出时长由视频时间轴决定。

```cpp
using namespace XOS::AV;
using namespace std::chrono_literals;

Composition timeline;
timeline
    .AddVideo({.path_ = "intro.mp4", .start_ = 1s, .duration_ = 3s})
    .Append("scene.mov")
    .AddVideo({
        .path_ = "detail.mov",
        .duration_ = 2s,
        .include_audio_ = false,
        .at_ = 1s,
        .layer_ = 1,
        .placement_ = {.x_ = 0.65, .y_ = 0.05, .width_ = 0.3, .height_ = 0.3},
    })
    .AddAudio({.path_ = "music.wav", .at_ = 500ms, .gain_ = 0.35f});

XOS::Common::StopSource stop;
auto exportJob = timeline.ExportAsync("edit.mp4", {
    .width_ = 1920,
    .height_ = 1080,
    .frame_rate_ = 30,
    .control_ = {.stop_ = stop.get_token()},
});
```

`process_video_` 可以给每个输出画面加水印、效果或自定义绘制。`process_audio_` 可以对混音后的 PCM 就地处理。它们和进度回调均在导出线程调用，应用负责将 UI 更新切回 UI 线程。异步导出保存时间轴快照。文件写入成功并完成容器封装后才发布，取消或失败保留原目标。

需要在界面显示进度或提供取消按钮时，直接调用 `StartExport()` 即可得到任务句柄。界面通过 `Progress()` 和 `Poll()` 读取状态，通过 `Cancel()` 请求取消。后台或命令行可用 `Wait()` 获取最终结果。

```cpp
auto job = timeline.StartExport("edit.mp4");
auto fraction = job.Progress();
auto result = job.Poll();  // Empty while the export is still running.
```

### 淡入淡出与原声音量

用 `ClipFade` 的 `in_` 和 `out_` 分别设置淡入、淡出时长。画面、视频原声和独立音轨可以分开控制。下面的两段视频重叠 500 毫秒。第一段画面保持可见，第二段在上层淡入，两段原声同时交叉淡化。

```cpp
using namespace XOS::AV;
using namespace std::chrono_literals;

Composition edit;
edit.AddVideo({
        .path_ = "intro.mp4",
        .duration_ = 3s,
        .audio_fade_ = {.out_ = 500ms},
    })
    .AddVideo({
        .path_ = "scene.mov",
        .duration_ = 4s,
        .at_ = 2500ms,
        .fade_ = {.in_ = 500ms},
        .audio_gain_ = 0.8f,
        .audio_fade_ = {.in_ = 500ms},
    })
    .AddAudio({
        .path_ = "music.wav",
        .gain_ = 0.25f,
        .fade_ = {.in_ = 1s, .out_ = 1s},
    });
```

- `VideoClip::fade_` 按输出帧起点线性调整 `opacity_`，下层没有画面时淡到黑色。设置画面淡化后，`process_video_` 收到已合成的画布。
- `VideoClip::audio_gain_` 和 `AudioClip::gain_` 的范围为 `[0, 4]`，默认值为 1，设为 0 可静音。`audio_fade_` 和 `AudioClip::fade_` 在混音前逐个立体声样本帧线性调整增益。原声从实际与视频重叠的部分开始计算，独立音轨的淡出终点受视频时间轴末尾限制。
- 时长默认为零，表示关闭对应的淡化。两端时长都必须非负，合计不能超过裁剪后该层的有效时长。参数无效时，预览和导出返回 `INVALID_ARGUMENT`。淡化不会自动改变片段位置或时间轴长度。

## 时间轴预览

`OpenPreview()` 解析当前编辑并返回可拖动的快照。`OpenPreviewAsync()` 可把素材探测放到后台。同一次编辑的预览与导出使用相同的画布、剪切点、叠层、透明度、混音和处理回调。预览只在需要素材帧时打开解码器，重复素材的元数据在准备快照时复用。

```cpp
#include <array>

using namespace std::chrono_literals;

auto prepared = timeline.OpenPreview({.width_ = 1920, .height_ = 1080});
if (prepared) {
    auto& preview = *prepared.GetValue();
    auto frame = preview.FrameAt(1500ms);
    std::array<float, 960 * 2> stereo{};
    auto read = preview.ReadAudio(1500ms, stereo);
}
```

`FrameAt()` 返回对应输出帧，时间轴空隙显示黑色，超出时长时返回成功的空帧。`ReadAudio()` 返回写入的立体声样本帧数，允许前后拖动。宿主可以用自己的渲染与音频时钟呈现时间轴，`VideoPlayer` 继续提供单个文件的设备播放。

预览可按任意顺序请求时间。效果需要根据传入时间和样本计算输出，才能在随机拖动和顺序导出时得到一致结果。

界面拖动时使用 `preview.FrameAtAsync(time)`。每次拖动只保留最新请求的 future，旧请求会返回 `CANCELLED`。丢弃旧 future 不会等待，停止预览时也可主动调用 `CancelFrames()`。画面解码与音频读取分别使用各自的锁，读取音频无需等待画面。画面和音频效果回调可能并发运行，异步回调可使用共享所有权保留依赖的数据，并应避免等待同一个预览中的其他取帧请求。取消后，已经进入的应用回调可以运行到结束。

无时间戳索引的素材会从原文件按顺序解码到目标位置，拖动时仍可取消这段工作。

省略 `at_` 时，视频会接到当前时间轴末尾。指定 `at_` 时，`layer_` 较大的画面盖在较小的画面上，同层按加入顺序覆盖。画中画的 `placement_` 用画布的归一化坐标表示，素材等比放入该区域。透明度按 SDR 显示像素做线性光混合，导出后的像素仍受编码和色度采样影响。

## 硬件加速

播放和导出分别在初始化时配置，解码与编码也可单独设置。`QueryCapabilities()` 可在应用启动时查询当前构建的解码、MP4、AAC、原生音频输出和已编入 SDK 的硬件设备类型，无需打开设备。硬件是否能处理指定素材或导出参数，由下面的两个探测接口判断。

- `Acceleration::AUTO` 是默认值。优先尝试当前 FFmpeg SDK 提供的硬件后端，初始化或格式协商失败时允许软件回退。
- `Acceleration::SOFTWARE` 强制使用软件路径，适合复现问题或固定导出环境。
- `Acceleration::REQUIRED` 要求可用的硬件后端，无法使用时返回错误。

```cpp
using namespace XOS::AV;

auto decode = VideoReader::ProbeHardware("clip.mp4");
auto encode = Composition::ProbeHardware({.width_ = 1920, .height_ = 1080});

auto player = VideoPlayer::Open("clip.mp4", {
    .decode_ = {.acceleration_ = Acceleration::SOFTWARE},
});

CompositionSettings exportSettings;
exportSettings.decode_acceleration_ = Acceleration::AUTO;
exportSettings.encode_acceleration_ = Acceleration::REQUIRED;
```

解码探测尝试读取实际视频的一帧。编码探测尝试以给定分辨率、帧率和编码器初始化 MP4 视频编码。成功且带名称表示探测到支持，成功但名称为空表示当前条件下不可用，失败时可读取 `GetError()`。探测可能打开设备，可在工作线程执行。读取帧后可通过 `Info().hardware_device_` 检查实际解码设备。可用 `VideoDecodeOptions::device_` 指定 FFmpeg 设备类型，或用 `CompositionSettings::video_encoder_` 指定编码器。

- Apple 平台可使用 VideoToolbox。
- Windows 可使用 D3D11VA、D3D12VA、DXVA2 等解码后端，以及 SDK 提供的 NVENC、QSV、AMF、Media Foundation 编码器。
- Linux 或 BSD 可使用 SDK 提供的 VAAPI、CUDA/NVDEC、QSV 等解码后端，以及 VAAPI、NVENC、QSV、AMF、V4L2 等编码器。
- Android 可使用兼容 FFmpeg 构建和设备提供的 MediaCodec。其他原生平台的能力由 FFmpeg SDK、驱动和本项目的音频输出后端决定。

列出的后端取决于目标 SDK 的构建开关、系统驱动、设备权限和实际编码格式。单一设备可以支持某种编码和分辨率，而对另一种组合返回不可用。时间轴的合成、效果和导出仍使用 CPU 上的 RGBA8 帧。播放器和读取器可以直接保留解码器输出。

### 共享视频帧

使用 `VideoView` 时由控件协商帧格式。自定义渲染器可在打开时设置 `VideoDecodeOptions::output_`，也可在播放器或读取器上调用 `SetFrameOutput()` 调整后续新帧。暂停时需要更换设备，可接着调用 `RefreshFrame()`，由保留的解码帧重新导出当前画面。播放位置、音频和已经交付的帧保持不变。

| `FrameOutput` | 数据与用途 |
| --- | --- |
| `RGBA` | 默认值，提供显示方向的连续 RGBA8 像素。适用于 CPU 处理和现有调用方。 |
| `YUV_PLANES` | 优先保留 CPU 上的 I420、NV12 或 P010 平面，硬件帧必要时映射或下载。其他格式回退到 RGBA。 |
| `PRESENTATION` | 优先提供可导入的设备资源，包括 Core Video、VAAPI 导出的 DMA-BUF 和 D3D11 跨设备共享纹理。仍需按实际存储类型和目标设备判断能否采样。 |
| `NATIVE` | 保留原始硬件帧，跳过跨设备转换。可配合 `Acceleration::REQUIRED` 要求硬解。 |
| `SHARED_RGBA` | Windows 的 D3D11 视频处理器将兼容的 NV12 或 P010 SDR 转成显示方向的 RGBA8 纹理。成功时 `storage_` 为 `DXGI_RGBA`，`native_handle_` 是借用的 NT 句柄，`format_` 仍描述源视频。软件解码继续返回 CPU 平面或像素。 |
| `DIRECT` | 打开时强制硬解，禁止软件帧和跨设备复制。保留原生硬件帧或直接映射其内存。目标窗口能否采样仍需由渲染器判断。 |

使用自定义渲染器时，Apple 系统可借用 `CORE_VIDEO` 的像素缓冲，Linux 可导入 `DRM_PRIME` 描述符。未提供对应渲染后端时，`HARDWARE` 只提供 `DecoderFrame()`。设备类型可用不代表窗口可直接导入该设备的帧。

Android 和 Wear OS 需要启用 MediaCodec 的 FFmpeg SDK。宿主先用 `UseHardwareDevice()` 传入已绑定输出 Surface 的 FFmpeg MediaCodec 设备并设置 `output_ = FrameOutput::DIRECT`。收到 `Storage::MEDIA_CODEC` 的画面时，对选中的帧调用一次 `frame->surface_->PresentToSurface()`，跳过的帧正常释放。该接口提交到解码器绑定的输出面，未接入桌面 Skia 控件。其他存储类型调用此接口返回 `UNSUPPORTED`。

```cpp
using namespace XOS::AV;

VideoPlayerOptions options;
options.decode_.output_ = FrameOutput::PRESENTATION;
auto opened = VideoPlayer::Open("clip.mp4", options);
if (opened) {
    auto frame = opened.GetValue()->CurrentFrame();
    if (frame && frame->surface_) {
        auto surface = frame->surface_;
        // Keep surface alive through the last GPU use.
        // Only call surface->ReadRgba() if CPU pixels are needed.
    }
}
```

当 `surface_` 有值时，`pixels_` 为空且 `stride_` 为零。CPU 平面具有独立的 `strides_`。帧宽高为显示尺寸，平面使用原始方向，应用 `rotation_` 后显示。颜色转换应使用 `matrix_` 和 `full_range_`。回读通过 `surface_->ReadRgba()` 显式请求，失败时检查返回的错误。没有 `surface_` 时直接使用原有 RGBA 像素。

已接入 FFmpeg 的宿主可用 `options.decode_.UseHardwareDevice(deviceRef)` 复用一个已初始化的 `AVHWDeviceContext`，避免另建设备。函数持有自己的引用，传入空指针可清除设置。使用同一套 FFmpeg SDK，通过 `surface_->DecoderFrame()` 借用原始 `const AVFrame*`，按当前设备 API 处理纹理布局、队列同步和释放。不要直接释放借用的帧、句柄或文件描述符。保留表面直到 GPU 完成读取，随后及时释放，避免占满解码池。

输出策略表示偏好。读取 `storage_` 后再选择导入方式。Windows 的 `DXGI_SHARED` 是 NV12 共享句柄，消费者使用键 1 获取互斥锁，GPU 读取完成后以键 1 释放。`DXGI_RGBA` 对应独立的只读画面，发布前解码线程等待 GPU 完成，等待上限为 50 毫秒。两个句柄不能互换。其他硬件帧可由宿主通过 `DecoderFrame()` 对接自己的渲染器。未编入原生 AV 后端的目标返回 `UNSUPPORTED`。

设备和帧复用接口适用于具备原生 AV 后端并提供相应 FFmpeg 设备的系统。移动端、其他非桌面宿主及自定义渲染器需自行对接设备资源。无法用硬件解码时，自动模式可退回软件解码。缺少媒体后端时，打开和设备复用返回 `UNSUPPORTED`。

## 错误和范围

`Result<T>` 带有 `Error::Code` 和面向开发者的诊断信息。本地文件读取失败返回 `FILE_IO`，HTTP 传输失败返回 `NETWORK`，无法解析容器或轨道信息返回 `PARSE`。`NO_TRACK`、`UNSUPPORTED`、`DECODE`、`AUDIO_DEVICE` 和 `CANCELLED` 分别表示缺少轨道、编解码能力不足、解码失败、音频设备失败和取消。播放中遇到解码或设备错误时，`Update()` 返回该错误并暂停。

`MediaSource::Url(url, 3s)` 为每次 Range 请求设置截止时间。临时断连、超时和部分 HTTP 服务错误会有限重试，`Common::StopToken` 可取消加载或播放读取。服务端返回的 Range 偏移、长度和资源验证信息会在使用前检查。

本模块当前覆盖本地文件播放、时间轴取帧、多层画面、音频混音、线性淡入淡出、无损合轨和 MP4 导出。视频流媒体、字幕、自定义转场曲线、专业色彩管理、完整 HDR 和浏览器后端仍有待覆盖。原生跨平台使用时需要为每个目标提供相应 SDK 并验证其设备能力。 [Mediabunny 快速入门](https://mediabunny.dev/guide/quick-start)
