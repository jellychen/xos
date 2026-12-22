# Audio

`audio` 是 C++20 音频组件。宿主通过 `add_deps("audio")` 链接，通过 `<components/av/audio/audio.h>` 使用。模块直接链接 FFmpeg 音频编解码和封装库，HTTP(S) 通过项目的 `net`。

## 跨平台播放

在所有目标上都可以创建 `XOS::AudioContext` 并调用 `TryPlayFile(path)`、`TryPlayMemory(bytes)`、`TryPlayUrl(url)`。三个入口返回 `XOS::AV::Result<XOS::AudioVoiceId>`。没有原生播放后端时立即返回 `XOS::AV::Error::Code::UNSUPPORTED`，不会打开文件、移动传入的内存、创建网络会话或启动工作线程。

对返回值 `track`，用 `!track && track.GetError().code_ == XOS::AV::Error::Code::UNSUPPORTED` 判断当前构建是否缺少播放能力。排队时参数错误返回 `INVALID_ARGUMENT`，声轨已满返回 `VOICE_LIMIT`。[三种来源的降级检查](../../../benchmark/audio/tests/support-tests.cc)

返回成功表示声轨已排队。应用保留一个上下文，在支持原生播放的目标上调用一次 `StartAsync()`，通过返回的 future 检查设备启动结果。用 `track.GetValue()` 取得声轨句柄，后续网络、文件或解码错误从 `Status(voice)` 或进度回调读取。[文件、内存和 HTTP 播放验收](../../../benchmark/audio/tests/playback-smoke-test.cc)

只做启动检查时，包含 `<components/av/audio/system-support.h>` 并调用 `XOS::Audio::IsCurrentSystemSupported()`。查询不打开设备。仅有编解码能力时，模块报告 `PARTIALLY_SUPPORTED`，三个原生播放入口仍返回 `UNSUPPORTED`。

| 目标 | 播放后端与降级条件 |
| --- | --- |
| Windows、macOS、Linux | 分别使用 WinMM、Audio Unit、ALSA。 |
| Android、Wear OS | 使用 Android 工具链和 Oboe。 |
| iOS、iPadOS | 使用 iPhoneOS 工具链和 Remote I/O。 |
| watchOS、tvOS、visionOS | 提供目标 FFmpeg SDK 后使用 AVAudioEngine 或 Remote I/O。 |
| HarmonyOS / OpenHarmony | 提供目标 FFmpeg 和 libcurl SDK 后使用 OHAudio。 |
| FreeBSD、NetBSD、OpenBSD、DragonFly BSD、BSD | 提供目标 FFmpeg SDK。编译器识别的四个系统分别使用 OSS、系统 PCM、sndio、OSS。其他 BSD 可以保留离线编解码。 |
| Solaris、AIX、Haiku、Cygwin | 原生播放返回 `UNSUPPORTED`，保留已有 PCM 的离线混音。 |
| Emscripten、WASI、Generic | 原生播放返回 `UNSUPPORTED`。用 `#if XOS_AV_HAS_ASYNC` 保护 `StartAsync()`、播控和依赖线程的旧接口。 |

以上需要显式 SDK 的目标未配置 SDK 时自动降级。`--net=n` 或 `--av_stub=y` 也会选择降级构建。支持线程的降级构建保留 `AudioBuffer::FromInterleaved()` 和离线混音。旧音频 API 沿用异常约定，设备启动、音频读写和转码报告 `std::system_error`，可检查 `error.code() == std::errc::operation_not_supported`。异步版本在 `get()` 时报告相同错误。详细选项见[平台与启动检查](../README.md#平台与启动检查)。

## 快速开始

```cpp
#include <components/av/audio/audio.h>

XOS::AudioContext audio;
auto ready = audio.StartAsync();
const auto music = audio.PlayFile("music.ogg", {.gain_ = 0.6f});
const auto online = audio.PlayUrl("https://example.com/dialogue.mp3",
                                  {.start_paused_ = true});

audio.Resume(online);
audio.SetVolume(online, 0.4f);
audio.Pause(music);
const auto status = audio.Status(online);
```

在应用中保留一个 `AudioContext`，异步启动一次输出设备。每次调用 `PlayFile()` 或 `PlayUrl()` 都会分配自己的声轨，两条轨道可以同时播放。通过 `ready` 检查启动结果。用 `Status(voice)` 直接读取播放状态、位置、时长和错误，声轨槽回收或重用后返回空值。完整桌面示例使用 `xmake build audio_quick_play` 构建。[本地与网络混音示例](../../../benchmark/audio/samples/quick-play.cc)

## 云端播放示例

将 `AUDIO_URL` 设为 CDN 或对象存储上的 HTTP(S) 音频文件直链，然后运行以下命令。示例以 60% 的线性音量播放，结束后释放声轨。[云端播放示例源码](../../../benchmark/audio/samples/cloud-play.cc)

```sh
xmake f --audio_only=y -m release
xmake build audio_cloud_play
xmake run audio_cloud_play "$AUDIO_URL"
```

用 `Pause(voice)` 和 `Resume(voice)` 暂停及继续。用 `Stop(voice)` 结束播放并保留 `STOPPED` 状态。用 `Destroy(voice)` 移除声轨，使句柄立即失效并取消后台读取。流的工作线程退出后槽位可供新声轨使用。销毁会丢弃排队中的进度通知，正在派发的快照仍可能送达。

## 播放和混音

```cpp
#include <components/av/audio/audio.h>

XOS::AudioContext audio;
auto ready = audio.StartAsync();

auto& mixer = audio.Mixer();
const auto music = mixer.CreateBus(0.4f);
const auto background = audio.PlayFile("music.ogg", {.bus_ = music, .loop_ = true});
const auto effect = audio.PlayMemory(std::move(encodedWav), {.gain_ = 0.6f});
const auto online = audio.PlayUrl("https://example.com/dialogue.mp3", {
    .gain_ = 0.8f,
    .on_progress_ = [](const XOS::AudioProgress& progress) {
        UpdatePlaybackUI(progress.position_, progress.duration_);
    },
});

audio.SetVolume(background, 0.5f);
audio.Pause(online);
audio.Seek(online, 12.0);
audio.Resume(online);
audio.Stop(effect);

// 在宿主事件循环里定期调用，也可用 ready 读取设备启动结果。
audio.DispatchProgress();
```

`PlayFile`、`PlayMemory` 和 `PlayUrl` 返回独立的声轨句柄，三种来源可以同时混音，每条声轨均可调音量、暂停、继续、停止、跳转和循环。文件、内存和网络源均在后台探测和解码。内存入口接受移动进去的 `std::vector<std::byte>`，也可传入当场复制的 `std::span<const std::byte>`。每个流的 PCM 缓冲约为 0.68 秒，并在开播和缓冲耗尽后先积累约 100 毫秒，少于门槛的末尾音频会完整播放。

进度以混音器已消费的帧为准，循环时回到轨道起点。宿主可轮询 `Status(voice)`，或调用 `DispatchProgress()` 在自己的线程接收进度回调。用 `start_paused_` 排入暂停的声轨时，文件和网络仍可在后台预缓冲，调用 `Resume()` 后进入混音。已重用声轨的结束通知最多缓存配置中的声轨数。处理结果后可用 `CollectFinished()` 回收结束的声轨。声轨用完时返回 `kInvalidAudioVoice`。

设备通过 `StartAsync()`、`StopAsync()` 异步打开和关闭，命令按提交顺序执行。已有的 `Start()` 和 `Stop()` 仍提供同步入口。在同一个宿主控制线程创建并操作 `AudioContext`，其他线程可通过 `AudioMixer` 控制声轨。关闭设备会保留声轨和下一帧混音位置。设备报告错误或连续 3 秒未请求音频时，模块在设备控制线程重新打开默认输出，最多尝试 3 次。稳定提交达到 10 秒后恢复重试额度。主动关闭会取消重试，`DeviceStatus()` 提供故障原因、重试次数与成功恢复次数。重试耗尽后可在设备可用时再次调用 `StartAsync()`。iOS 宿主管理 `AVAudioSession`，中断时停止输出，会话恢复后再打开。

短音效可以用 `AudioBuffer::DecodeFileAsync()` 预加载，然后将返回的缓冲传给 `Mixer().Play()` 多次。宿主也可以直接用 `AudioMixer::Render()` 离线输出 48 kHz 交错双声道浮点 PCM。`Mixer().Stats()` 提供设备请求块数、受争用影响的块数，以及流式声轨进入重新缓冲的次数。设备回调遇到正在被控制线程修改的声轨时会跳过该声轨，其余声轨继续混音。

HTTP(S) 优先用 Range 逐段读取，首次请求最多 128 KiB，后续每段最多 256 KiB。服务端可以返回更短的范围。首次请求如果收到服务端返回的完整响应，默认允许回退到最多 64 MiB。进程内所有 Audio 读取器共用 128 MiB 的整文件缓存容量，按实际缓冲容量计费，超出时报告 `BACKPRESSURE`，关闭读取器后归还容量。后续请求的响应上限随请求窗口收紧。临时传输错误和特定 5xx 响应最多重试两次，取消会终止重试并报告 `STOPPED`。带 ETag 或 Last-Modified 的响应会检查版本是否一致。用 `PlayUrlWithDownloader()` 传入共享的 `Net::HttpDownloader` 和 `Net::RequestOptions`，可设置请求头、超时和取消。libcurl 构建也提供接受 `Net::Client` 的 `PlayUrl()` 重载。跳转通过容器索引定位并丢弃预滚样本，索引无法确定落点时会从起点解码到目标位置。在线播放面向单个可定位媒体资源。

对于头部已经给出时长和完整 PCM 参数的 WAV，HTTP 和应用字节回调输入的启动探测数据包预算均为 64 KiB，后续字节段按播放需要继续读取。缓冲耗尽时，该声轨报告 `BUFFERING`，播放位置停在已消费的帧，数据恢复后自动续播。设置的请求超时对每次 HTTP 尝试生效，重试耗尽后通过进度回调的 `FAILED` 和 `error_` 交付错误。

HTTP(S) 源完成初始探测后，`Seek()` 会取消旧位置仍在等待的字节请求。连续跳转时，混音器等到最后一次跳转的音频就绪后再出声。探测阶段收到的跳转会在媒体信息就绪后处理。

## 音频信息和转码

```cpp
auto infoTask = XOS::AudioReader::ReadInfoAsync("music.ogg");
auto urlInfoTask = XOS::AudioReader::ReadUrlInfoAsync("https://example.com/track.mp3");
auto exportTask = XOS::AudioWriter::ConvertFileAsync(
    "music.ogg", "music.flac", {.sample_rate_ = 44100, .channel_count_ = 1});

// 在后台任务完成后取结果。
const auto info = infoTask.get();
const auto& track = info.tracks_.front();
exportTask.get();
```

`AudioInfo` 提供容器、文件大小、时长、码率、标签和音轨列表。每条音轨提供编码、编解码器初始化数据、解码器可用状态、原始采样率、声道数和声道布局，以及输入声明的位深、音轨时长、码率和标签。字段未知时使用空值或零。

`AudioReader` 可从文件、内存、Net URL 或已知长度的字节回调读取。每个实例选择一个可解码或解复用的音轨。`Read()` 返回 48 kHz 双声道混音 PCM。`ReadSample()` 返回带原始采样率、声道布局和有符号时间戳的 PCM，支持交错或平面布局。`ReadPacket()` 返回编码包、PTS、DTS、时长和编解码填充信息。三种读法共享游标，通过 `Rewind()` 或 `SeekTimestamp()` 重置后可切换读法。`SeekTimestamp()` 使用容器提供的索引定位。

`AudioWriter` 支持逐块写入混音 PCM 或通过 `WriteSample()` 写入原始 PCM，可选择输出容器、编码器、标签、采样率、声道布局和码率。`WriteSample()` 按写入顺序生成时间戳。文件和内存输出在 `Finish()` 成功后发布，内存默认限制为 64 MiB。字节输出回调支持按偏移更新已写出的容器头，宿主负责处理失败后的部分输出。低层读写接口在调用线程执行，播放及后缀为 `Async` 的高级入口使用后台线程。

```cpp
XOS::AudioReader source("dialogue.m4a");
std::vector<std::byte> encoded;
XOS::AudioWriter::Remux(source, encoded, {.format_ = "ipod"});

auto exportTask = XOS::AudioWriter::TranscodeUrlAsync(
    "https://example.com/dialogue.mp3",
    "excerpt.flac",
    {
        .output_ = {.sample_rate_ = 44100, .channel_count_ = 1},
        .first_frame_ = 48000,
        .frame_count_ = 96000,
        .stop_ = stopSource.get_token(),
    });
```

`Remux()` 复制兼容的编码包，可选取并重排多个音轨。`TranscodeFileAsync()` 和 `TranscodeUrlAsync()` 支持按 48 kHz 源游标取区间、逐块处理 PCM、报告已处理帧数和取消。指定起点时从首帧开始计数，以保持重采样相位并得到与连续解码一致的裁剪结果。转码的进度回调运行在对应的工作线程，成功发布由 future 确认。

常用输入包括 MP3、WAV、FLAC、Ogg Vorbis、Ogg Opus、AAC 和 M4A。具体输出编码取决于链接的 FFmpeg，MP3 写出需要 `libmp3lame`。用 `AudioWriter::HasEncoder()` 检查显式编码器是否可用。

### Mediabunny 音频能力对照

- 已实现可定位的文件、内存、HTTP(S) 和字节回调输入，容器信息与音轨选择，以及原始 PCM 和编码包读取。[读取媒体](https://mediabunny.dev/guide/reading-media-files) [编码包与采样](https://mediabunny.dev/guide/packets-and-samples)
- 已实现多轨编码包复制、单轨 PCM 转码、重采样、声道转换、区间裁剪、处理回调及文件、内存和字节回调输出。[媒体转换](https://mediabunny.dev/guide/converting-media-files) [写入媒体](https://mediabunny.dev/guide/writing-media-files)
- 待对齐的能力包括 HLS 和不可回退的实时输入、录音采集、自定义编解码器、多轨同时重新编码、封面与章节读写，以及按时间区间迭代原始采样的高级接口。格式和编解码器组合依赖各平台 FFmpeg SDK 的构建配置。[媒体源](https://mediabunny.dev/guide/media-sources) [支持格式与编码](https://mediabunny.dev/guide/supported-formats-and-codecs)

## 构建与平台

```sh
xmake f --audio_only=y -m release
xmake test audio_support_tests/playback audio_tests/audio audio_device_tests/recovery audio_playback_smoke/offline
xmake build audio_http_test
xmake run audio_http_test
```

可用 `xmake lua benchmark/av/platform-check.lua` 检查平台选择。使用 `python3 benchmark/run-clean.py --audio_only=y --av_stub=y --net=n -m release -- xmake test audio_support_tests/playback` 验证无媒体 SDK 时三种来源的返回值和内存所有权。

独立构建 `--audio_only=y` 只启用 Net 的 HTTP 能力。完整工程通过 `--audio=y` 启用，Net 协议集由工程配置决定。默认使用 xmake 的 FFmpeg 包，也可通过 `--audio_ffmpeg_root=PATH` 指定目标平台的 FFmpeg 6.1 或更新 SDK。支持平台的原生设备实现位于 `platform/` 下。

本地文件读写使用系统文件接口，HTTP(S) 通过 Net。裁剪版 FFmpeg SDK 可以关闭 FFmpeg 的 I/O 协议，只需保留实际使用的封装格式和编解码器。Linux 和 BSD 上，如果库安装在系统默认的 `/usr` 前缀下，可直接将对应的 SDK 路径设置为 `/usr`。

使用包含额外依赖的外部静态 FFmpeg SDK 时，可通过 `--audio_ffmpeg_links` 指定逗号分隔的库名。Apple 和 Android 平台的静态 FFmpeg SDK 会自动链接系统 zlib。

- macOS 使用默认输出 Audio Unit。iOS、tvOS、visionOS 使用 Remote I/O。watchOS 使用 AVAudioEngine，源节点要求 watchOS 6 或更新。移动 Apple 平台由宿主管理 `AVAudioSession` 与音频路由。[Apple AVAudioSourceNode](https://developer.apple.com/documentation/avfaudio/avaudiosourcenode)
- Windows 使用 WinMM。Linux 使用 ALSA，优先浮点 PCM，设备拒绝时改用 16 位 PCM。Linux 构建需要 ALSA 开发头文件和库。
- FreeBSD 和 DragonFly BSD 使用 OSS，NetBSD 使用系统 PCM 设备，OpenBSD 使用 sndio。通过 xmake 的 `bsd` 目标选择后端。
- Android 使用 Oboe。在推荐 AAudio 的系统上优先使用 AAudio，打开、PCM 协商或启动失败时改用 OpenSL ES。旧系统直接使用 OpenSL ES。组件支持工程 Android 宿主的 API 21 部署目标，最终应用的最低版本也取决于 FFmpeg、libcurl 和 NDK 的构建配置。HarmonyOS 通过 OHAudio 播放，使用 API 10 起提供的播放和错误回调。[Oboe](https://github.com/google/oboe/tree/1.10.0) [OpenHarmony 回调接口](https://github.com/openharmony/docs/blob/master/en/application-dev/reference/apis-audio-kit/capi-ohaudio-oh-audiorenderer-callbacks-struct.md)

交叉构建时，`--audio_ffmpeg_root` 应指向对应平台、架构和部署版本的库。使用 libcurl 的构建可用 `--libcurl_root` 指定同一目标的 SDK，该 SDK 需启用 c-ares 作为 DNS 解析器。watchOS 默认使用系统 URLSession，其他 Apple 目标可通过 `--net_native_downloads=y` 使用同一后端。两种构建的播放、网络探测和转码接口相同。直接集成通过 `xmake install` 导出的 URLSession 构建时，消费者需定义 `NXR_NET_NATIVE_DOWNLOADS`，通过 xmake 的 `add_deps("audio")` 集成时会自动继承该定义。未选择原生设备实现的构建仍可通过 `AudioMixer::Render()` 输出 PCM 给宿主。

设备故障测试会模拟驱动报错、停止接收 PCM、重试耗尽和关闭期间取消恢复。设备监控以驱动缓冲区填充或实际写入为进展依据。`audio_http_test` 通过本机 HTTP 夹具验证限速起播、卡顿续播、末段重试、Range 回退、跳转、内容变更和取消。测试还会验证整文件缓存达到上限时拒绝新增缓存，关闭读取器后归还容量。可通过 `AUDIO_TEST_PYTHON` 指定 Python 3。附加设备检查可运行 `xmake run audio_tests --device`，或用 `xmake run audio_tests --soak 180` 持续运行静音混音并输出计数。

配置目标平台后，用 `xmake build audio_playback_smoke` 链接公开播放接口。直接运行检查内存 WAV 的混音信号和最终帧，传入 `--device` 检查默认设备的静音播放，传入 `--url URL` 检查短 HTTP(S) 音频。移动端在已配置平台音频会话的宿主中运行设备检查。

使用自带的 FFmpeg SDK 打包时需核对实际二进制的构建配置、许可证和传递动态依赖。`xmake install` 导出的音频静态库由宿主链接，宿主还需分发所选 FFmpeg 构建使用的动态库。xmake 的 FFmpeg 依赖使用动态库并关闭 GPL 组件。官方发布指南还说明了非自由组件、动态链接和发行材料的要求。[FFmpeg 发行与许可证说明](https://ffmpeg.org/legal.html)

`audio_playback_smoke --file` 验证写入并异步播放中文路径的 WAV 文件。tvOS 26 模拟器已用关闭 FFmpeg 内置 I/O 协议的 SDK 通过这项回归及原生设备输出测试。

Alpine Linux ARM64 虚拟机使用系统 FFmpeg、libcurl 和 ALSA 通过离线、HTTP、设备恢复及虚拟 PCM 输出回归。Android API 21 ARM64 模拟器通过内存、文件、HTTP 播放与 OpenSL ES 输出回归。iOS 18、tvOS 18 和 visionOS 2.0 的 ARM64 验收程序通过外部静态 FFmpeg SDK 链接检查。

### 当前验收结果

macOS arm64 使用动态链接的 FFmpeg 9.1 验证，编译关闭了 GPL 和 nonfree 组件。离线回归重复通过 25 次，覆盖 2,500 次有并发渲染的声轨生命周期。原生输出验证了按序启动、关闭和重开。HTTP 回归验证了三种来源同时混音，以及 Range、完整响应回退、远程跳转、503 重试、资源版本变化和取消。

macOS 默认设备使用 16 个内存 PCM 声轨和 6 个文件流连续运行 120 秒，完成 11,244 次设备回调和 19,619 次控制循环，记录到的争用块和流式欠载均为 0。离线回归验证了单条声轨被控制线程占用时其他声轨继续输出，以及设备未启动时失败的流可回收并重用其声轨槽。离线测试也通过了 UBSan。libcurl 8.23 生产构建和系统 URLSession 构建均通过本机 HTTP 回归，libcurl 生产构建此前还通过了可信和不可信 HTTPS 证书检查。

本轮的 60 秒设备回归完成 5,620 次设备回调和 9,782 次控制循环，争用块和流式欠载均为 0。两种 macOS 网络构建均从 `benchmark/audio` 验证了本地和 URL 声轨同时混音、初始暂停、独立音量和状态查询，并验证了短音频解码到末尾后仍可在缓冲未耗尽时跳转。

macOS 测试消费者用导出的头文件和静态库链接。将 FFmpeg、LAME 和 mpg123 依赖放入同一测试包并移动到新目录后，PCM 混音和 MP3 编解码检查均通过。测试包的动态依赖可从包内或系统路径解析。

新增回归覆盖 AAC 起点附近跳转的逐样本比对、编码包和预滚信息的保留、六声道布局、字节回调、内存上限及取消保留旧输出。另用含两条不同采样率音轨的 M4A 验证全轨复制与指定音轨的选择性复制。

iOS arm64 测试应用已用目标平台构建的 FFmpeg 9.1 与 libcurl 8.23 链接，最低部署版本为 iOS 18.0。检查验证了应用和五个内嵌 framework 的平台、部署版本与动态引用；尚未签名安装或实机播放。产品应用应在自身包内嵌入并签署对应的 framework。[Apple Framework 嵌入说明](https://developer.apple.com/documentation/bundleresources/placing-content-in-a-bundle)

visionOS 2.0 arm64 和 watchOS 11.0 arm64_32 已从导出的头文件和静态库链接测试程序。两者使用 URLSession 和各自目标的 FFmpeg 9.1，检查了 Mach-O 的架构、部署版本及四个内嵌 FFmpeg framework 的动态库引用。两项均为链接和依赖检查，签名安装与真机音频运行待验收。tvOS arm64 已交叉生成静态库。

watchOS 26 的 arm64 播放程序已使用该目标的 FFmpeg 9.1 和 URLSession 链接。较早的 watchOS 构建继续使用 arm64_32 目标 SDK。Windows 和 Linux 的 x64、ARM64 原生输出后端已交叉编译，四个 BSD 后端已通过原生接口编译检查。[Apple Watch 架构](https://developer.apple.com/videos/play/wwdc2025/334/?time=955)

OpenHarmony API 23 ARM64 已链接播放验收程序，使用 OHAudio、目标平台 FFmpeg 和 libcurl。Android ARM64 播放验收程序已使用 API 24 的系统库完成链接，包含 Audio、Net、Oboe 和目标平台 FFmpeg。本次链接使用的依赖组合尚未验证 Android API 21。目标 SDK 缺少标准 stop token 或未启用该功能时，使用 Net 的兼容取消令牌。

macOS 的设备回归复现了旧代码在设备启动时误报成功的问题，并验证了修复后拒绝启动、保留错误码和释放故障设备。回归也验证了自动恢复时跳过已报错的替换设备、持续提交 PCM 时重复启动保留设备，以及带有剩余 PCM 的流在失败后退出混音。本次 macOS 运行通过离线测试、URLSession HTTP 测试和默认设备播放。

Linux 已用模拟 ALSA 设备验证 16 位回退和部分写入。Windows、Linux、Android（含 Wear OS）、HarmonyOS、BSD 和移动 Apple 平台待完成真机播放验收。蓝牙和有线设备切换、系统休眠及移动端音频中断待实测。
