/**
 * @file video.cc
 * @brief Demonstrates playback and scrubbing in a native VideoView.
 */

#include "ui/builder/layout-builder.h"
#include "ui/backend/application.h"
#include "ui/backend/key-event.h"
#include "ui/backend/window-options.h"
#include "ui/view/views.h"
#include "design/png-proof.h"
#include "sample-assets.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <utility>
#include <vector>

namespace XOS::UI {
namespace {

constexpr int kWidth = 960;
constexpr int kHeight = 696;

constexpr std::string_view kLayout = R"xml(
<Flex width="100%" height="100%" padding-horizontal="16" background="#11131A"
      accept-file-drop="true" on-file-drop="drop">
  <Flex flex-direction="row" align-items="center" gap="12" height="62" flex-shrink="0">
    <Label id="source" font-size="17" font-weight="600" text-color="#F5F5FB"
           flex-grow="1" min-width="0" />
    <Label id="state" font-size="13" text-color="#B5C5FF" />
    <Button id="sample" text="示例短片" width="92" height="34" button-color="#252937"
            font-size="14" text-color="#DFE4F5" on-click="sample" />
    <Button id="open" text="打开视频" width="110" height="34" button-color="#30364B"
            font-size="14" icon-size="17" icon-gap="7" on-click="open" />
  </Flex>
  <VideoView id="video" width="100%" min-height="0" flex-grow="1" />
  <Flex flex-direction="row" align-items="center" gap="12" height="48" flex-shrink="0">
    <Slider id="position" flex-grow="1" height="26" track-height="4" track-color="#373B4D"
      progress-color="#A7B7FF" thumb-color="#E3E8FF" accessibility-label="播放进度" />
    <Label id="time" font-size="14" text-color="#DFE4F5" />
  </Flex>
  <Flex flex-direction="row" align-items="center" gap="8" height="44" flex-shrink="0">
    <Button id="play" text="播放" width="98" height="42" button-color="#B4C1FF"
            text-color="#131938" font-size="15" icon-size="18" icon-gap="6" on-click="play" />
    <Button id="stop" text="停止" width="64" height="38" button-color="#252937" on-click="stop" />
    <Button id="replay" text="重播" width="64" height="38" button-color="#252937" on-click="replay" />
    <Button id="loop" text="循环开" width="78" height="38" button-color="#252937" on-click="loop" />
    <Button id="fit" text="填充" width="64" height="38" button-color="#252937" on-click="fit" />
    <View flex-grow="1" />
    <Button id="mute" text="取消静音" width="92" height="38" font-size="14"
            button-color="#252937" on-click="mute" />
    <Slider id="volume" width="112" height="26" value="0.65" track-height="4"
            track-color="#373B4D" progress-color="#A7B7FF" thumb-color="#E3E8FF"
            accessibility-label="音量" />
  </Flex>
  <View height="20" flex-shrink="0" />
</Flex>)xml";

/** @brief Set a compact vector glyph when the optional SVG view is in this build. */
void Icon(Button& button, std::string_view path, std::string_view color) {
    const auto svg = std::string("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' "
                                 "width='24' height='24'><path fill='") +
                     std::string(color) + "' d='" + std::string(path) + "'/></svg>";
    static_cast<void>(button.SetSvgIcon(svg));
}

/** @brief Update the source label using the filesystem's Unicode conversion. */
void SetFilename(Label& label, const std::filesystem::path& path) {
    const auto name = path.filename().u8string();
    label.SetText(std::string(name.begin(), name.end()));
}

/** @brief Format the elapsed or total time in minutes and seconds. */
std::string FormatTime(AV::MediaTime time) {
    const auto         seconds = std::chrono::duration_cast<std::chrono::seconds>(time).count();
    std::ostringstream value;
    value << std::setfill('0') << std::setw(2) << (seconds / 60) << ':' << std::setw(2)
          << (seconds % 60);
    return value.str();
}

/** @brief Show a transport state beside the controls. */
std::string_view StateLabel(VideoPlaybackStatus::State state) {
    using State = VideoPlaybackStatus::State;
    switch (state) {
    case State::EMPTY:     return "拖入视频";
    case State::LOADING:   return "正在加载";
    case State::PAUSED:    return "已暂停";
    case State::PLAYING:   return "正在播放";
    case State::BUFFERING: return "缓冲中";
    case State::SCRUBBING: return "预览中";
    case State::ENDED:     return "已播完";
    case State::FAILED:    return "播放失败";
    }
    return {};
}

/** @brief Give people a short diagnosis alongside the playback controls. */
std::string_view ErrorLabel(AV::Error::Code code) {
    using Code = AV::Error::Code;
    switch (code) {
    case Code::FILE_IO:      return "无法读取文件";
    case Code::NETWORK:      return "网络加载失败";
    case Code::PARSE:        return "无法解析视频";
    case Code::NO_TRACK:     return "没有视频轨道";
    case Code::UNSUPPORTED:  return "不支持此格式或解码器";
    case Code::AUDIO_DEVICE: return "音频设备不可用";
    default:                 return "播放失败";
    }
}

/** @brief A pinned Win32 window can only submit via the selected API or a CPU fallback. */
std::string_view RendererName(RenderMode mode, std::optional<Win32GpuBackend> gpu) {
    if (mode == RenderMode::CPU) {
        return "CPU";
    }
    if (gpu) {
        switch (*gpu) {
        case Win32GpuBackend::D3D:          return "D3D12";
        case Win32GpuBackend::VULKAN:       return "Vulkan";
        case Win32GpuBackend::ANGLE_D3D:    return "ANGLE D3D11";
        case Win32GpuBackend::ANGLE_VULKAN: return "ANGLE Vulkan";
        case Win32GpuBackend::NONE:         break;
        }
    }
    return "GPU";
}

/** @brief Report the actual transfer path, including software fallback. */
std::string_view PathLabel(VideoPlaybackStatus::Presentation path) {
    using Path = VideoPlaybackStatus::Presentation;
    switch (path) {
    case Path::RGBA:           return "CPU RGBA";
    case Path::YUV_UPLOAD:     return "YUV 上传";
    case Path::SHARED_TEXTURE: return "直接采样";
    case Path::GPU_COPY:       return "GPU 内复制或转换";
    case Path::NONE:           return {};
    }
    return {};
}

/** @brief Require actual native frame submission and measure pointer-position latency. */
bool CheckNativePlayback(
    Application&                 app,
    Window&                      window,
    ElementHost&                 host,
    VideoView&                   video,
    Slider&                      slider,
    RenderMode                   renderer,
    std::optional<Win32GpuBackend> gpu,
    AV::Acceleration             decoder,
    const std::filesystem::path& snapshot) {
    using namespace std::chrono_literals;
    bool requireShared       = video.PresentationPolicy() == VideoPresentationPolicy::GPU ||
                               video.PresentationPolicy() == VideoPresentationPolicy::DIRECT;
    using State              = VideoPlaybackStatus::State;
    using Path               = VideoPlaybackStatus::Presentation;
    std::array<unsigned, static_cast<std::size_t>(Path::GPU_COPY) + 1> paths{};
    decltype(paths)                                                    playback{};
    std::optional<AV::MediaTime>                                       lastPlayingPosition;
    unsigned                                                           playingUpdates = 0;
    bool                                                               usedCpu        = false;
    bool                                                               usedCopy       = false;
    bool                                                               wrongRenderer  = false;
    auto                                                               submittedPath  = Path::NONE;
    std::optional<FrameSubmission>                                     submitted;
    AV::MediaTime                                                      submittedPosition{};
    window.SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        submitted         = frame;
        submittedPosition = video.Status().position_;
        submittedPath     = video.Status().presentation_;
        wrongRenderer |= frame.render_mode_ != renderer;
        usedCpu |= submittedPath == Path::RGBA || submittedPath == Path::YUV_UPLOAD;
        usedCopy |= submittedPath == Path::GPU_COPY;
        if (video.Status().state_ == State::PLAYING && submittedPath != Path::NONE &&
            lastPlayingPosition != submittedPosition) {
            lastPlayingPosition = submittedPosition;
            ++playback[static_cast<std::size_t>(submittedPath)];
            ++playingUpdates;
        }
    });
    const auto wait = [&](auto ready) {
        const auto deadline = Window::Clock::now() + 4s;
        while (!ready() && !video.Status().error_ && Window::Clock::now() < deadline &&
               app.Pump(5ms)) {
        }
        return ready();
    };
    const auto checked = [&] {
        if (!wait([&] { return submitted && video.Status().state_ == State::PLAYING; }) ||
            submitted->render_mode_ != renderer || !video.Status().duration_) {
            std::cerr << "Playback failed on " << RendererName(renderer, gpu) << ".\n";
            if (video.Status().error_) {
                std::cerr << video.Status().error_->message_ << '\n';
            }
            if (submitted && submitted->render_mode_ != renderer) {
                std::cerr << "Actual window renderer: CPU fallback.\n";
            }
            return false;
        }
        const auto& device = video.Status().hardware_device_;
        if ((decoder == AV::Acceleration::REQUIRED && device.empty()) ||
            ((decoder == AV::Acceleration::SOFTWARE ||
              (decoder == AV::Acceleration::AUTO && renderer == RenderMode::CPU)) &&
             !device.empty())) {
            std::cerr << "Playback used a different decoder than requested.\n";
            return false;
        }
        const auto           decoderName = device.empty() ? "software" : device;
        requireShared |= renderer == RenderMode::GPU && !device.empty();
        if (requireShared && !wait([&] { return playingUpdates >= 24; })) {
            std::cerr << "Insufficient playback updates before seeking.\n";
            return false;
        }
        constexpr std::array fractions{0.15f, 0.21f, 0.83f, 0.76f, 0.28f, 0.59f, 0.71f, 0.46f};
        std::array<double, fractions.size()> milliseconds{};
        static_cast<void>(slider.EmitEvent("drag-started", slider.GetValue()));
        for (std::size_t index = 0; index < fractions.size(); ++index) {
            const auto target = std::chrono::duration_cast<AV::MediaTime>(
                *video.Status().duration_ * fractions[index]);
            const auto started = Window::Clock::now();
            slider.SetValue(fractions[index]);
            if (!wait([&] {
                    return submitted && submitted->submitted_ >= started &&
                           submitted->render_mode_ == renderer && submittedPosition == target &&
                           submittedPath != Path::NONE && video.Status().state_ == State::SCRUBBING;
                })) {
                std::cerr << "The native window did not render " << target.count()
                          << " us. Last submitted position " << submittedPosition.count()
                          << " us, path " << static_cast<int>(submittedPath) << ".\n";
                return false;
            }
            ++paths[static_cast<std::size_t>(submittedPath)];
            milliseconds[index] =
                std::chrono::duration<double, std::milli>(submitted->submitted_ - started).count();
        }
        if (!snapshot.empty() &&
            Sample::WriteProof(*host.GetRoot(), kWidth, kHeight, 1, snapshot, {}, {}, 0, &host) != 0) {
            return false;
        }
        // Measure small reverse adjustments separately from distant keyframe jumps.
        const auto fineStart = Window::Clock::now();
        for (int step = 1; step <= 5; ++step) {
            const auto fraction = fractions.back() - step * 0.001f;
            const auto target =
                std::chrono::duration_cast<AV::MediaTime>(*video.Status().duration_ * fraction);
            const auto start = Window::Clock::now();
            slider.SetValue(fraction);
            if (!wait([&] {
                    return submitted && submitted->submitted_ >= start &&
                           submittedPosition == target && submittedPath != Path::NONE;
                })) {
                std::cerr << "Fine reverse seek was not presented.\n";
                return false;
            }
        }
        const auto fineMs =
            std::chrono::duration<double, std::milli>(Window::Clock::now() - fineStart).count() / 5;
        // Exercise rapid forward and reverse motion without waiting for each preview.
        for (int index = 0; index < 24; ++index) {
            slider.SetValue(0.08f + 0.07f * (index <= 12 ? index : 24 - index));
            const auto until = Window::Clock::now() + 8ms;
            while (Window::Clock::now() < until && app.Pump(2ms)) {
            }
        }
        const auto releaseTarget = std::chrono::duration_cast<AV::MediaTime>(
            *video.Status().duration_ * slider.GetValue());
        const auto release      = Window::Clock::now();
        const auto beforeResume = playingUpdates;
        static_cast<void>(slider.EmitEvent("drag-ended", slider.GetValue()));
        if (!wait([&] {
                return submitted && submitted->submitted_ >= release &&
                       submittedPath != Path::NONE && submittedPosition == releaseTarget &&
                       !video.Status().requested_position_;
            })) {
            std::cerr << "Rapid drag did not submit the release position. Expected "
                      << releaseTarget.count() << ", got " << submittedPosition.count() << '\n';
            return false;
        }
        const auto releaseMs =
            std::chrono::duration<double, std::milli>(submitted->submitted_ - release).count();
        if (!wait([&] {
                return video.Status().state_ == State::PLAYING &&
                       (!requireShared || playingUpdates >= beforeResume + 12);
            })) {
            std::cerr << "Playback did not resume after the drag.\n";
            return false;
        }
        if (wrongRenderer) {
            std::cerr << "The window switched renderers during playback.\n";
            return false;
        }
        if (paths[static_cast<std::size_t>(Path::NONE)]) {
            std::cerr << "A submitted seek did not draw the video frame.\n";
            return false;
        }
        std::ranges::sort(milliseconds);
        const auto mid = milliseconds.size() / 2;
        std::cout << decoderName << " decode / " << RendererName(renderer, gpu)
                  << " window: median " << (milliseconds[mid - 1] + milliseconds[mid]) / 2
                  << " ms, max " << milliseconds.back() << " ms across " << milliseconds.size()
                  << " seeks, reverse mean " << fineMs << " ms, rapid release " << releaseMs
                  << " ms, RGBA " << paths[static_cast<std::size_t>(Path::RGBA)] << ", YUV uploads "
                  << paths[static_cast<std::size_t>(Path::YUV_UPLOAD)] << ", shared textures "
                  << paths[static_cast<std::size_t>(Path::SHARED_TEXTURE)] << ", GPU copies "
                  << paths[static_cast<std::size_t>(Path::GPU_COPY)] << '\n';
        if (requireShared) {
            std::cout << "Playback before/after seeking: " << playingUpdates
                      << " updates, shared textures "
                      << playback[static_cast<std::size_t>(Path::SHARED_TEXTURE)] << ", GPU copies "
                      << playback[static_cast<std::size_t>(Path::GPU_COPY)] << '\n';
            if (usedCpu ||
                (video.PresentationPolicy() == VideoPresentationPolicy::DIRECT && usedCopy)) {
                std::cerr << "Playback or seeking violated the requested transfer policy.\n";
                return false;
            }
        }
        return true;
    }();
    window.SetFrameSubmissionCallback({});
    return checked;
}

/** @brief Open a sample player for a local path or an HTTP(S) URL. */
int RunVideoDemo(
    std::string_view             source,
    const std::filesystem::path& sample,
    BackendKind                  backend,
    RenderMode                   renderer,
    std::optional<Win32GpuBackend> gpu,
    AV::Acceleration             decoder,
    bool                         check,
    bool                         memory,
    VideoPresentationPolicy      policy,
    const std::filesystem::path& snapshot) {
    const auto app = Application::Create(backend);
    if (!app) {
        std::cerr << "Could not connect to the desktop session.\n";
        return 1;
    }
    bool          playing = false;
    bool          cover   = false;
    LayoutOptions layout;
    layout.on_event_ = [&](std::string_view action, ViewEvent& event) {
        const auto host  = event.GetCurrentTarget().GetElementHost();
        const auto video = host ? host->Find<VideoView>("video") : nullptr;
        if (!video) {
            return;
        }
        const auto openFile = [owner = std::weak_ptr<ElementHost>(host)](const auto& path) {
            if (const auto active = owner.lock()) {
                SetFilename(*active->Find<Label>("source"), path);
                active->Find<VideoView>("video")->OpenFile(path);
            }
        };
        if (action == "drop") {
            const auto& files = std::get<FileDropEvent>(event.GetValue()).paths_;
            if (!files.empty()) {
                openFile(files.front());
            }
        } else if (action == "sample") {
            openFile(sample);
#if !defined(XOS_UI_DISABLE_VIEW_FILE_PICKER)
        } else if (action == "open") {
            FilePickerOptions options;
            options.window_.owner_ = host->GetWindow();
            options.window_.render_mode_ = renderer;
            options.window_.win32_gpu_ = gpu;
            options.locale_ = "zh-CN";
            options.filters_ = {
                {"视频文件", {"mp4", "mov", "mkv", "m4v", "webm", "avi", "ts", "flv", "mpg"}},
                {"所有文件", {}}};
            const auto picker = FilePickerWindow::Open(*app, std::move(options), [openFile](auto paths) {
                if (paths && !paths->empty()) {
                    openFile(paths->front());
                }
            });
            if (!picker) {
                std::cerr << "Cannot open the file picker. Drop a video into the window.\n";
            }
#endif
        } else if (action == "play") {
            if (playing) {
                video->Pause();
            } else if (video->Status().state_ == VideoPlaybackStatus::State::ENDED) {
                video->Replay();
            } else {
                video->Play();
            }
        } else if (action == "stop") {
            video->Stop();
        } else if (action == "replay") {
            video->Replay();
        } else if (action == "mute") {
            if (video->Status().volume_ == 0) {
                host->Find<Slider>("volume")->SetValue(0.65f);
            } else {
                video->SetMuted(!video->Status().muted_);
            }
        } else if (action == "loop") {
            video->SetLooping(!video->Status().looping_);
        } else if (action == "fit") {
            cover = !cover;
            video->SetCover(cover);
            host->Find<Button>("fit")->SetText(cover ? "适应" : "填充");
        }
    };

    std::string error;
    const auto  root =
        std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(kLayout, layout, error));
    if (!root) {
        std::cerr << error << '\n';
        return 1;
    }
    const auto window = app->OpenWindow(
        {.title_       = "XOS · VideoView",
         .width_       = kWidth,
         .height_      = kHeight,
         .min_width_   = 680,
         .min_height_  = 380,
         .render_mode_ = renderer,
         .win32_gpu_   = gpu});
    const auto host = window ? ElementHost::Attach(window, root) : nullptr;
    if (!host) {
        std::cerr << "Could not open the player window.\n";
        return 1;
    }
    const auto video    = host->Find<VideoView>("video");
    const auto position = host->Find<Slider>("position");
    const auto play     = host->Find<Button>("play");
    const auto time     = host->Find<Label>("time");
    const auto state    = host->Find<Label>("state");
    const auto title    = host->Find<Label>("source");
    const auto volume   = host->Find<Slider>("volume");
    const auto mute     = host->Find<Button>("mute");
    const auto loop     = host->Find<Button>("loop");
    const auto open     = host->Find<Button>("open");
    if (!video || !position || !play || !time || !state || !title || !volume || !mute ||
        !loop || !open) {
        return 1;
    }
#if defined(XOS_UI_DISABLE_VIEW_FILE_PICKER)
    open->SetVisible(false);
#else
    Icon(*open, "M2 5h8l2 2h10v2H5L2 18zM6 11h17l-3 9H3z", "#E4E9FF");
#endif
    host->SetShortcutHandler([&](const KeyEvent& key) {
        if (!key.pressed_ || key.alt_) {
            return false;
        }
        if (key.control_ || key.super_) {
#if !defined(XOS_UI_DISABLE_VIEW_FILE_PICKER)
            if (key.symbol_ == 'O' || key.symbol_ == 'o') {
                return open->EmitEvent("click");
            }
#endif
            return false;
        }
        if (key.symbol_ == ' ') {
            return play->EmitEvent("click");
        }
        if (key.symbol_ == 'm' || key.symbol_ == 'M') {
            return mute->EmitEvent("click");
        }
        return false;
    });
    volume->SetOnValueChanged([&](float gain) {
        video->SetVolume(gain);
        video->SetMuted(gain == 0);
    });
    video->AddEventListener("settings-changed", EventPhase::TARGET, [&](ViewEvent&) {
        const auto& status = video->Status();
        mute->SetText(status.muted_ ? "取消静音" : "静音");
        loop->SetText(status.looping_ ? "循环开" : "循环关");
        loop->SetTextColor(status.looping_ ? 0xFFB4C1FF : 0xFFDFE4F5);
    });

    bool       updatingPosition = false;
    bool       dragging         = false;
    const auto seekTime         = [&](float fraction) -> AV::MediaTime {
        return std::chrono::duration_cast<AV::MediaTime>(
            video->Status().duration_.value_or(AV::MediaTime{}) * fraction);
    };
    position->AddEventListener("drag-started", EventPhase::TARGET, [&](ViewEvent&) {
        dragging = true;
        video->BeginScrub();
    });
    position->AddEventListener("drag-ended", EventPhase::TARGET, [&](ViewEvent&) {
        video->EndScrub(seekTime(position->GetValue()));
        dragging = false;
    });
    position->SetOnValueChanged([&](float fraction) {
        const auto duration = video->Status().duration_;
        if (!updatingPosition && duration) {
            if (dragging) {
                video->ScrubTo(seekTime(fraction));
                time->SetText(FormatTime(seekTime(fraction)) + " / " + FormatTime(*duration));
            } else {
                video->Seek(seekTime(fraction));
            }
        }
    });
    video->AddEventListener("playback-changed", EventPhase::TARGET, [&](ViewEvent&) {
        using State        = VideoPlaybackStatus::State;
        const auto& status = video->Status();
        if (status.state_ != State::SCRUBBING) {
            playing = status.state_ == State::PLAYING || status.state_ == State::BUFFERING;
        }
        const auto caption = playing ? "暂停" : "播放";
        if (play->GetText() != caption) {
            play->SetText(caption);
            Icon(*play, playing ? "M5 4h5v16H5zM14 4h5v16h-5z" : "M6 3l15 9L6 21z", "#131938");
        }
        state->SetText(
            status.error_       ? ErrorLabel(status.error_->code_)
            : status.buffering_ ? "缓冲中"
                                : StateLabel(status.state_));
        const auto& duration = status.duration_;
        if (!dragging) {
            time->SetText(
                FormatTime(status.position_) + " / " +
                (duration ? FormatTime(*duration) : "--:--"));
            updatingPosition = true;
            position->SetValue(
                duration && duration->count() > 0
                    ? static_cast<float>(status.position_.count()) / duration->count()
                    : 0.0f);
            updatingPosition = false;
        }
        if (status.error_) {
            std::cerr << status.error_->message_ << '\n';
        }
    });

    video->SetVolume(volume->GetValue());
    video->SetMuted(true);
    video->SetAutoplay(true);
    video->SetPresentationPolicy(policy);
    video->SetHardwareAcceleration(decoder);
    video->SetLooping(true);
    if (source.starts_with("http://") || source.starts_with("https://")) {
        title->SetText("网络视频");
        video->OpenUrl(source);
    } else {
        const auto path = source.empty() ? sample :
            std::filesystem::path(std::u8string(source.begin(), source.end()));
        SetFilename(*title, path);
        if (memory) {
            std::ifstream        input(path, std::ios::binary | std::ios::ate);
            const std::streamoff size = input.tellg();
            if (size <= 0 || !std::in_range<std::size_t>(size) ||
                !std::in_range<std::streamsize>(size)) {
                std::cerr << "Cannot determine the size of this clip.\n";
                return 1;
            }
            std::vector<std::byte> bytes(static_cast<std::size_t>(size));
            if (!input.seekg(0).read(reinterpret_cast<char*>(bytes.data()), size)) {
                std::cerr << "Cannot load this clip into memory.\n";
                return 1;
            }
            video->OpenMemory(std::move(bytes));
        } else {
            video->OpenFile(path);
        }
    }
    if (check) {
        const auto success = CheckNativePlayback(
            *app, *window, *host, *video, *position, renderer, gpu, decoder, snapshot);
        window->Close();
        return success ? 0 : 1;
    }
    window->SetFrameSubmissionCallback(
        [&, lastPath = VideoPlaybackStatus::Presentation::NONE, lastMode = renderer,
         lastDevice = std::string{}](const FrameSubmission& frame) mutable {
            const auto& status = video->Status();
            if (status.presentation_ == VideoPlaybackStatus::Presentation::NONE ||
                (lastMode == frame.render_mode_ && lastPath == status.presentation_ &&
                 lastDevice == status.hardware_device_)) {
                return;
            }
            lastMode   = frame.render_mode_;
            lastPath   = status.presentation_;
            lastDevice = status.hardware_device_;
            std::string caption = "XOS · VideoView  |  ";
            caption += RendererName(lastMode, gpu);
            caption += "  ·  ";
            caption += lastDevice.empty() ? "软解" : lastDevice;
            caption += "  ·  ";
            caption += PathLabel(lastPath);
            window->SetTitle(caption);
        });
    app->Run();
    window->SetFrameSubmissionCallback({});
    return 0;
}
}
}

/** @brief Run the player with a media path or URL and an optional CPU render mode. */
int main(int argc, char** argv) {
    using namespace XOS::UI;
    auto                  backend  = BackendKind::AUTOMATIC;
    auto                  renderer = RenderMode::GPU;
    auto                  decoder  = XOS::AV::Acceleration::AUTO;
    bool                  check    = false;
    bool                  memory   = false;
    auto                  policy   = VideoPresentationPolicy::AUTO;
    std::optional<Win32GpuBackend> gpu;
    std::string_view      source;
    std::filesystem::path snapshot;
    for (int index = 1; index < argc; ++index) {
        const std::string_view arg(argv[index]);
        if (arg == "--x11") {
            backend = BackendKind::X11;
        } else if (arg == "--wayland") {
            backend = BackendKind::WAYLAND;
        } else if (arg == "--cpu") {
            renderer = RenderMode::CPU;
#if defined(_WIN32)
        } else if (arg == "--dx12" || arg == "--vulkan" || arg == "--angle" || arg == "--angle-vulkan") {
            if (gpu) {
                std::cerr << "Select just one Win32 GPU backend.\n";
                return 1;
            }
            gpu = arg == "--dx12" ? Win32GpuBackend::D3D
                : arg == "--vulkan" ? Win32GpuBackend::VULKAN
                : arg == "--angle" ? Win32GpuBackend::ANGLE_D3D
                                    : Win32GpuBackend::ANGLE_VULKAN;
#endif
        } else if (arg == "--software") {
            decoder = XOS::AV::Acceleration::SOFTWARE;
        } else if (arg == "--hardware") {
            decoder = XOS::AV::Acceleration::REQUIRED;
        } else if (arg == "--memory") {
            memory = true;
        } else if (arg == "--check") {
            check = true;
        } else if (arg == "--require-shared" || arg == "--require-direct") {
            policy = arg == "--require-direct" ? VideoPresentationPolicy::DIRECT
                                               : VideoPresentationPolicy::GPU;
            check  = true;
        } else if (arg == "--snapshot" && index + 1 < argc) {
            snapshot = argv[++index];
            check    = true;
        } else if (arg == "--help") {
            std::cout << "Usage: ui_video_demo [--x11|--wayland] [--cpu"
#if defined(_WIN32)
                         "|--dx12|--vulkan|--angle|--angle-vulkan"
#endif
                         "] [--software|--hardware] [--check] [--memory] "
                         "[--require-shared|--require-direct] [--snapshot PATH] [file-or-url]\n";
            return 0;
        } else if (!arg.starts_with("--") && source.empty()) {
            source = arg;
        } else {
            std::cerr << "Unknown player argument " << arg << '\n';
            return 1;
        }
    }
    if (gpu && renderer == RenderMode::CPU) {
        std::cerr << "Cannot select both CPU and a Win32 GPU backend.\n";
        return 1;
    }
#if defined(NXR_UI_WINDOWS_D3D)
    // A native D3D12 swap chain accepts D3D11VA frames even when the bundled
    // ANGLE Vulkan runtime lacks GL_EXT_memory_object_win32.
    if (!gpu && renderer == RenderMode::GPU) {
        gpu = Win32GpuBackend::D3D;
    }
#endif
    if (renderer == RenderMode::GPU && decoder == XOS::AV::Acceleration::REQUIRED &&
        policy == VideoPresentationPolicy::AUTO) {
        policy = VideoPresentationPolicy::GPU;
    }
    if (policy != VideoPresentationPolicy::AUTO) {
        if (renderer == RenderMode::CPU || decoder == XOS::AV::Acceleration::SOFTWARE) {
            std::cerr << "GPU sharing requires hardware decoding and a GPU window.\n";
            return 1;
        }
        decoder = XOS::AV::Acceleration::REQUIRED;
    }
    if (!snapshot.empty() && policy != VideoPresentationPolicy::AUTO) {
        std::cerr << "Raster snapshots require CPU pixels. Use --cpu --software --snapshot PATH.\n";
        return 1;
    }
    const auto sample = Sample::ResolveSampleAssets(argv[0], "video", NXR_UI_VIDEO_DIRECTORY) /
                        "afterglow.mp4";
    return RunVideoDemo(source, sample, backend, renderer, gpu, decoder, check, memory, policy, snapshot);
}
