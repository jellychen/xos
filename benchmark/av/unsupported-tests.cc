/**
 * @file unsupported-tests.cc
 * @brief Verify the portable playback, editing and capability contract without media SDKs.
 */

#include <components/av/av.h>
#include <components/av/video/system-support.h>

#include <chrono>
#include <cstdio>
#include <system_error>

namespace {

using namespace XOS::AV;

/**
 * @brief Check the machine-readable cause and the accompanying diagnostic.
 * @param outcome Completed operation.
 * @return True on an explicit unsupported result.
 */
template <class T>
bool Rejected(const Result<T>& outcome) {
    return !outcome && outcome.GetError().code_ == Error::Code::UNSUPPORTED &&
           !outcome.GetError().message_.empty();
}

/**
 * @brief Check all input types and the opening notification sequence.
 * @param source Input that must never reach file or network I/O.
 * @return True on one opening and one typed failure per attempt.
 */
bool CheckSource(const MediaSource& source) {
    using Type                = VideoPlaybackEvent::Type;
    int                events = 0;
    VideoPlayerOptions options;
    options.decode_.acceleration_ = Acceleration::REQUIRED;
    options.on_event_             = [&](const VideoPlaybackEvent& event) {
        if (events == 0 && event.type_ == Type::OPENING && !event.error_) {
            ++events;
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
            throw 1;
#endif
        } else if (
            events == 1 && event.type_ == Type::ERROR && event.error_ &&
            event.error_->code_ == Error::Code::UNSUPPORTED && !event.frame_) {
            ++events;
        } else {
            events = -1;
        }
    };
    if (!Rejected(VideoReader::OpenSource(source)) ||
        !Rejected(VideoPlayer::OpenSource(source, options)) || events != 2) {
        return false;
    }
#if XOS_AV_HAS_ASYNC
    events      = 0;
    auto opened = VideoPlayer::OpenSourceAsync(source, options);
    if (opened.wait_for(std::chrono::seconds(0)) != std::future_status::ready ||
        !Rejected(opened.get()) || events != 2) {
        return false;
    }
#endif
    return true;
}

#if XOS_AV_HAS_ASYNC
/**
 * @brief Check the existing audio exception contract without testing diagnostic strings.
 * @param work Legacy audio operation.
 * @return True when the operation fails with the portable unsupported error.
 */
template <class Work>
bool AudioRejected(Work work) {
    try {
        work();
    } catch (const std::system_error& error) {
        return error.code() == std::errc::operation_not_supported;
    }
    return false;
}

/**
 * @brief Verify that only offline PCM processing remains accessible to legacy callers.
 * @return True when unavailable operations fail before opening a device or touching storage.
 */
bool CheckAudio() {
    XOS::AudioContext      audio(1);
    std::vector<std::byte> bytes{std::byte{1}};
    if (XOS::AudioWriter::HasEncoder("aac") || !AudioRejected([&] { audio.Start(); }) ||
        !AudioRejected([&] { audio.StartAsync().get(); }) ||
        !AudioRejected([&] { (void)audio.PlayFile("missing"); }) ||
        !AudioRejected([&] { (void)audio.PlayMemory(std::span(bytes)); }) ||
        !AudioRejected([&] { (void)audio.PlayUrl("https://example.invalid/audio"); }) ||
        !AudioRejected([&] { (void)XOS::AudioBuffer::Decode(bytes); }) ||
        !AudioRejected([] { (void)XOS::AudioBuffer::DecodeFileAsync("missing").get(); }) ||
        !AudioRejected([] { (void)XOS::AudioReader::ReadUrlInfoAsync("missing").get(); }) ||
        !AudioRejected([&] { XOS::AudioWriter writer(bytes, {}); }) ||
        !AudioRejected([] { XOS::AudioWriter::ConvertFileAsync("missing", "").get(); }) ||
        bytes.size() != 1 || bytes.front() != std::byte{1}) {
        return false;
    }
    audio.StopAsync().get();
    const auto clip  = XOS::AudioBuffer::FromInterleaved({0.25f, -0.25f});
    const auto voice = audio.Mixer().Play(clip);
    float      samples[2]{};
    audio.Mixer().Render(samples);
    return voice != XOS::kInvalidAudioVoice && samples[0] > 0 && samples[1] < 0;
}
#endif

}  // namespace

/**
 * @brief Exercise all public construction paths with no external prerequisites.
 * @return Zero when no backend claims support or attempts to operate on media.
 */
int main() {
    constexpr auto kUnsupported = XOS::SystemSupport::UNSUPPORTED;
    const auto     capabilities = QueryCapabilities();
    if (!Rejected(VideoDecodeOptions{}.UseHardwareDevice(nullptr)) ||
        IsCurrentSystemSupported() != kUnsupported ||
        XOS::Video::IsCurrentSystemSupported() != kUnsupported ||
        XOS::Audio::IsCurrentSystemSupported() != kUnsupported || capabilities.video_decode_ ||
        capabilities.aac_export_ || capabilities.mp4_export_ || capabilities.native_audio_output_ ||
        !capabilities.hardware_devices_.empty()) {
        return 1;
    }
    const auto memory = MediaSource::Memory(std::vector<std::byte>{std::byte{1}});
    if (!CheckSource(MediaSource::File("absent.mp4")) || !CheckSource(memory) ||
        !CheckSource(MediaSource::Url("https://example.invalid/media.mp4")) ||
        !Rejected(VideoPlayer::Open("")) || !Rejected(VideoReader::Open("")) ||
        !Rejected(VideoReader::Probe("")) || !Rejected(VideoReader::ProbeHardware(""))) {
        return 2;
    }
    Composition edit;
    edit.Append("clip.mp4").AddAudio({.path_ = "sound.wav"});
    bool                reported = false;
    CompositionSettings settings;
    settings.control_.progress_ = [&](double) { reported = true; };
    if (!Rejected(edit.OpenPreview()) || !Rejected(edit.Export("", settings)) ||
        !Rejected(Composition::ProbeHardware()) || !Rejected(Composition::Mux("", "", ""))) {
        return 3;
    }
#if XOS_AV_HAS_ASYNC
    if (!CheckAudio()) {
        return 6;
    }
    auto job = edit.StartExport("", settings);
    job.Cancel();
    const auto polled = job.Poll();
    if (!polled || !Rejected(*polled) || !Rejected(job.Wait()) || job.Progress() != 0 ||
        !Rejected(edit.OpenPreviewAsync().get()) || !Rejected(edit.ExportAsync("").get()) ||
        !Rejected(Composition::MuxAsync("", "", "").get()) ||
        !Rejected(VideoPlayer::OpenAsync("").get()) ||
        !Rejected(VideoReader::OpenAsync("").get())) {
        return 4;
    }
#endif
    if (reported) {
        return 5;
    }
    std::puts("AV unsupported contract passed");
    return 0;
}
