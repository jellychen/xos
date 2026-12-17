/**
 * @file video.cc
 * @brief Demonstrates playback and scrubbing in a native VideoView.
 */

#include "ui/builder/layout-builder.h"
#include "ui/platform/application.h"
#include "ui/platform/window-options.h"
#include "ui/view/views.h"
#include "design/png-proof.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <utility>
#include <vector>

namespace XOS::UI {
namespace {

constexpr std::string_view kLayout = R"xml(
<Flex width="100%" height="100%" padding="20" gap="12" background="#12171F">
  <VideoView id="video" width="100%" min-height="0" flex-grow="1" />
  <Flex flex-direction="row" align-items="center" gap="14" height="24">
    <Slider id="position" flex-grow="1" height="24" track-color="#303A4A"
      progress-color="#7CBBFF" thumb-color="#DCEEFF" focus-ring-color="#7CBBFF" />
    <Label id="time" width="126" font-size="14" text-color="#C7D4E5" />
  </Flex>
  <Flex flex-direction="row" align-items="center" gap="8" height="36">
    <Button id="play" text="Play" width="90" height="36" button-color="#3267A5" on-click="play" />
    <Button text="Stop" width="72" height="36" button-color="#2A3544" on-click="stop" />
    <Button text="Replay" width="78" height="36" button-color="#2A3544" on-click="replay" />
    <Button id="mute" text="Unmute" width="92" height="36" button-color="#2A3544" on-click="mute" />
    <Label id="state" flex-grow="1" min-width="0" font-size="14" text-color="#C7D4E5" />
  </Flex>
</Flex>)xml";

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
    case State::EMPTY:     return "No media";
    case State::LOADING:   return "Loading…";
    case State::PAUSED:    return "Paused";
    case State::PLAYING:   return "Playing";
    case State::BUFFERING: return "Buffering…";
    case State::SCRUBBING: return "Scrubbing";
    case State::ENDED:     return "Ended";
    case State::FAILED:    return "Playback failed";
    }
    return {};
}

/** @brief Give people a short diagnosis alongside the playback controls. */
std::string_view ErrorLabel(AV::Error::Code code) {
    using Code = AV::Error::Code;
    switch (code) {
    case Code::FILE_IO:      return "Could not read the video file";
    case Code::NETWORK:      return "Could not load video over the network";
    case Code::PARSE:        return "Could not parse the video file";
    case Code::NO_TRACK:     return "No video track found";
    case Code::UNSUPPORTED:  return "Unsupported video format or decoder";
    case Code::AUDIO_DEVICE: return "Audio device unavailable";
    default:                 return "Playback failed";
    }
}

/** @brief Require actual native frame submission and measure pointer-position latency. */
bool CheckNativePlayback(
    Application&                 app,
    Window&                      window,
    ElementHost&                 host,
    VideoView&                   video,
    Slider&                      slider,
    RenderMode                   renderer,
    AV::Acceleration             decoder,
    const std::filesystem::path& snapshot) {
    using namespace std::chrono_literals;
    bool requireShared       = video.PresentationPolicy() != VideoPresentationPolicy::AUTO;
    using State              = VideoPlaybackStatus::State;
    using Path               = VideoPlaybackStatus::Presentation;
    std::array<unsigned, static_cast<std::size_t>(Path::GPU_COPY) + 1> paths{};
    decltype(paths)                                                    playback{};
    std::optional<AV::MediaTime>                                       lastPlayingPosition;
    unsigned                                                           playingUpdates = 0;
    bool                                                               usedCpu        = false;
    bool                                                               usedCopy       = false;
    auto                                                               submittedPath  = Path::NONE;
    std::optional<FrameSubmission>                                     submitted;
    AV::MediaTime                                                      submittedPosition{};
    window.SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        submitted         = frame;
        submittedPosition = video.Status().position_;
        submittedPath     = video.Status().presentation_;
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
            std::cerr << "Could not start playback with the requested window renderer.\n";
            return false;
        }
        const auto& device = video.Status().hardware_device_;
        if ((decoder == AV::Acceleration::REQUIRED && device.empty()) ||
            (decoder == AV::Acceleration::SOFTWARE && !device.empty())) {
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
            Sample::WriteProof(*host.GetRoot(), 920, 620, 1, snapshot, {}, {}, 0, &host) != 0) {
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
        if (paths[static_cast<std::size_t>(Path::NONE)]) {
            std::cerr << "A submitted seek did not draw the video frame.\n";
            return false;
        }
        std::ranges::sort(milliseconds);
        const auto mid = milliseconds.size() / 2;
        std::cout << decoderName << " decode / " << (renderer == RenderMode::GPU ? "GPU" : "CPU")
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
    BackendKind                  backend,
    RenderMode                   renderer,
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
    bool          muted   = true;
    LayoutOptions layout;
    layout.on_event_ = [&](std::string_view action, ViewEvent& event) {
        const auto host  = event.GetCurrentTarget().GetElementHost();
        const auto video = host ? host->Find<VideoView>("video") : nullptr;
        if (!video) {
            return;
        }
        if (action == "play") {
            if (playing) {
                video->Pause();
            } else {
                video->Play();
            }
        } else if (action == "stop") {
            video->Stop();
        } else if (action == "replay") {
            video->Replay();
        } else if (action == "mute") {
            muted = !muted;
            video->SetMuted(muted);
            static_cast<Button&>(event.GetCurrentTarget()).SetText(muted ? "Unmute" : "Mute");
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
        {.title_       = "VideoView Player",
         .width_       = 920,
         .height_      = 620,
         .min_width_   = 460,
         .min_height_  = 300,
         .render_mode_ = renderer});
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
    if (!video || !position || !play || !time || !state) {
        return 1;
    }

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
        play->SetText(playing ? "Pause" : "Play");
        state->SetText(
            status.error_       ? ErrorLabel(status.error_->code_)
            : status.buffering_ ? "Buffering"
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

    video->SetMuted(muted);
    video->SetAutoplay(true);
    video->SetPresentationPolicy(policy);
    video->SetHardwareAcceleration(decoder);
    video->SetLooping(true);
    if (source.starts_with("http://") || source.starts_with("https://")) {
        video->OpenUrl(source);
    } else {
        const auto path = std::filesystem::path(std::u8string(source.begin(), source.end()));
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
            *app, *window, *host, *video, *position, renderer, decoder, snapshot);
        window->Close();
        return success ? 0 : 1;
    }
    app->Run();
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
        } else if (!arg.starts_with("--") && source.empty()) {
            source = arg;
        } else {
            std::cerr << "Unknown player argument " << arg << '\n';
            return 1;
        }
    }
    if (source.empty()) {
        std::cerr
            << "Usage: ui_video_demo [--x11|--wayland] [--cpu] [--software|--hardware] [--check] "
               "[--memory] [--require-shared|--require-direct] [--snapshot PATH] <file-or-url>\n";
        return 1;
    }
    if (policy != VideoPresentationPolicy::AUTO) {
        if (renderer == RenderMode::CPU || decoder == XOS::AV::Acceleration::SOFTWARE) {
            std::cerr << "GPU sharing requires hardware decoding and a GPU window.\n";
            return 1;
        }
        decoder = XOS::AV::Acceleration::REQUIRED;
    }
    return RunVideoDemo(source, backend, renderer, decoder, check, memory, policy, snapshot);
}
