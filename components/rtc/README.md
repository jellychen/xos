# RTC

`XOS::Rtc::Session` 封装 Chromium WebRTC。业务代码只需包含 `components/rtc/session.h`，同一套 C++20 接口支持可靠消息、双向语音和视频。

## 构建

在仓库根目录执行：

```sh
xmake f --rtc_only=y -y
xmake build rtc
```

有匹配的原生后端时，xmake 首次配置会下载 WebRTC 预编译库和头文件，校验 SHA-256 后缓存。其余目标只编译兼容实现，跳过 WebRTC 下载和链接。交叉编译需要对应平台的 C++20 工具链。要在完整工程中启用 RTC，使用 `xmake f --rtc=y -y`，然后在业务目标里写 `add_deps("rtc")`。xmake 会传递底层静态库和系统链接依赖。

| 目标 | 默认预编译包架构 | 添加到 `xmake f --rtc_only=y -y` 的选项 |
| --- | --- | --- |
| macOS | Apple Silicon | 本机构建使用默认值 |
| iOS、iPadOS | arm64 真机 | `-p iphoneos -a arm64` |
| Android、Wear OS | arm64-v8a、armeabi-v7a | `-p android -a arm64-v8a --ndk=/path/to/ndk` |
| Linux | x86-64、AArch64，Ubuntu 22.04 基线 | 在对应架构上本机构建，安装 Clang 和 X11 开发库 |
| Windows | x64、arm64 | 在对应 Visual Studio 工具链中使用 `-a x64` 或 `-a arm64` |
| HarmonyOS / OpenHarmony | OpenHarmony 原生 ABI，arm64-v8a | `-p harmony -a arm64-v8a --toolchain=hdk --sdk=/path/to/native` |

macOS、iOS、Android、Linux 和 Windows 使用 [Shiguredo WebRTC M138](https://github.com/shiguredo-webrtc-build/webrtc-build/releases/tag/m138.7204.0.5)。Linux 和 Android 的发行包使用 Chromium libc++，xmake 会安装匹配的标准库头文件。与 RTC 交换 C++ 对象的目标需要使用同一套 C++ ABI。Linux 独立构建会选择 Clang，在完整工程里使用 `--toolchain=clang`。Windows 使用静态发布版 CRT，业务目标应使用 `set_runtimes("MT")`。

Windows 会话会在启动网络线程前初始化 Winsock，并在线程退出后释放该引用。应用可以独立管理自己的 Winsock 引用。请用 `xmake build rtc-loopback` 验证最终链接。本机 MSVC 14.33 自带的 `libcpmt.lib` 缺少 M138 使用的 `__std_min_element_f` 等符号。遇到这类 LNK2019 时，请使用带新版静态标准库的 VS 2022 工具链，并确保库与目标架构一致。

OpenHarmony 使用 [OhosWebrtc M120](https://github.com/hezhubo/OhosWebrtc/tree/762168516c67a546955263c04d66014258992c8d) 的 arm64 库和配套头文件，视频使用 VP8。

## 判断平台支持

`IsCurrentSystemSupported()` 查询当前构建是否包含原生后端。应用可在启动时据此显示或隐藏通话入口，查询不会创建线程、打开设备或发起网络连接。

```cpp
#include "components/rtc/session.h"

const bool canCall = XOS::Rtc::IsCurrentSystemSupported() == XOS::SystemSupport::SUPPORTED;
```

以下目标默认返回 `XOS::SystemSupport::UNSUPPORTED`。

- watchOS、tvOS、visionOS、iOS / iPadOS 模拟器和 Mac Catalyst。
- FreeBSD、NetBSD、OpenBSD、DragonFly BSD、其他 BSD、Solaris、AIX、Haiku 和 Cygwin。
- Emscripten、WASI、Generic、通用 `-p cross` 工具链，以及缺少匹配发行包的架构。

这些目标可以直接调用 `Session::Open()`、`Session::Connect()` 和 `Session::AcceptCall()`。三个入口均返回 `ErrorCode::UNSUPPORTED`，跳过信令和媒体回调。应用无需写平台宏。原生包下载、校验或本地 SDK 配置失败时，xmake 会报告构建错误。

在任意开发机上可以强制使用兼容实现进行测试。

```sh
xmake f --rtc_only=y --rtc_stub=y -y
xmake test "rtc-loopback/unsupported"
```

恢复自动选择时使用 `xmake f --rtc_only=y --rtc_stub=n -y`。

## 建立通话

先选业务模式。两端使用相同的媒体配置。

| 业务 | 配置 | 开启的传输 |
| --- | --- | --- |
| 消息 | `Options::DataOnly()` | 可靠有序的二进制消息 |
| 语音通话 | `Options::VoiceCall()` | 麦克风、扬声器 |
| 视频通话 | `Options::VideoCall()` | 麦克风、扬声器、摄像头 |
| 同时收发数据与音视频 | `Options{}` | 全部 |

两端各在自己的业务工作线程上运行。应用通过自己的信令服务传递两条字符串，WebRTC 负责建立连接和传输。下面的 `ExchangeOffer`、`SendAnswer`、`Report`、`PostFrame` 是应用提供的函数。

```cpp
#include "components/rtc/session.h"

using namespace XOS::Rtc;

// 两端使用相同的配置，PostFrame 在返回前复制画面并投递到 UI 线程。
auto options = Options::VideoCall();
options.on_video_ = PostFrame;

// 呼叫端，ExchangeOffer 把 offer 发送给对端，等待并返回 Result<std::string>。
auto call = Session::Connect(ExchangeOffer, options);
if (!call) {
    return Report(call.GetError());
}
auto session = std::move(call).GetValue();
```

```cpp
// 接听端，收到 offer 后调用。SendAnswer 发回答案并返回 Result<void>。
auto options = Options::VideoCall();
options.on_video_ = PostFrame;
auto call = Session::AcceptCall(offer, SendAnswer, options);
if (!call) {
    return Report(call.GetError());
}
auto session = std::move(call).GetValue();
```

把 `session` 保存在通话对象里。高层入口成功返回时，已启用的数据通道和音频采集、播放通道已就绪。若信令分多次事件到达，可使用 `Open()`、`Offer()`、`Answer()`、`Accept()` 和 `WaitUntilConnected()`。信令请求的超时由应用设置，`options.timeout_` 控制各次协商和建连等待。

- **消息**：调用 `SendData(bytes)` 发送 1 至 16384 字节，对端通过 `on_data_` 接收。两端使用协商好的 SCTP 通道 0。
- **语音**：`AudioBlock` 是一块 480 个单声道 16 位 PCM 采样的缓冲区。每隔 `kAudioBlockDuration`（10 ms）调用 `SendAudio(microphone)`、`ReadAudio(speaker)`，设备采样率使用 `kAudioSampleRate`（48 kHz）。
- **视频**：`SendVideo(bgra, width, height)` 提交紧密排列的 BGRA 帧，`on_video_` 接收解码后的 BGRA 像素和尺寸。采集、设备权限和界面显示由应用负责。
- **网络**：跨公网时在 `options.servers_` 配置 STUN 和带凭据的 TURN 服务。模块会在 SDP 中携带收集到的 ICE 候选。本机回环测试需在两端设置 `include_loopback_ = true`。

## 状态和错误

用 `options.on_state_` 订阅连接变化，也可用 `session->GetState()` 查询当前状态。所有传输和信令方法都返回 `Result<T>`，通过 `GetError().code_` 决定恢复方式，`message_` 保留具体原因。应用信令回调返回的错误会原样传给调用方。

| 错误码 | 业务处理 |
| --- | --- |
| `UNSUPPORTED` | 隐藏通话入口或切换到其他通信方式 |
| `INVALID_ARGUMENT` | 修正配置、SDP 或媒体输入 |
| `INVALID_STATE` | 检查调用顺序及是否启用了对应媒体 |
| `NOT_READY` | 通道正在建立或发送队列繁忙，稍后重试 |
| `SIGNALING` | 按应用信令服务的诊断处理 |
| `TIMEOUT`、`CONNECTION_FAILED` | 检查网络和 TURN 配置，重新建立会话 |
| `BACKEND` | 记录具体操作及底层诊断 |

回调在 WebRTC 工作线程上执行。需要跨线程保留数据时应在回调内复制，将 UI 更新或会话操作投递到业务线程。结束通话时先停止媒体输入输出，再在所属线程释放 `session`。回调捕获的对象须存活至释放结束。

## 验证和自定义 SDK

在桌面运行 `xmake test "rtc-loopback/*"`。四种模式各连续通话两次，两端分别检查连接状态和每种已启用的媒体或消息是否收到。交叉构建时用 `xmake build rtc-loopback` 检查完整应用能否链接。通话双方的完整用例见 [loopback.cc](../../benchmark/rtc/loopback.cc)。

可用 `--rtc_webrtc_root=/absolute/path` 指定兼容的本地 M138 SDK，也可用 `--rtc_webrtc_url=...` 和 `--rtc_webrtc_sha256=...` 指定自有发行包。包中需要有 `include/api/`、与二进制匹配的 Abseil、libyuv 头文件，以及 `lib/libwebrtc.a` 或 `lib/webrtc.lib`。自定义 SDK 应匹配目标架构、编译器和 C++ ABI。使用 Chromium libc++ 时，可直接复用 xmake 安装后的 SDK 目录，其中包含配套的 `libcxx/`。
