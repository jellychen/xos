/**
 * @file support-tests.cc
 * @brief Checks audio admission with and without device, codec and thread support.
 */

#include <components/av/audio/audio.h>

#include <chrono>
#include <cstdio>
#include <span>
#include <system_error>
#include <utility>
#include <vector>

namespace {

using namespace XOS;
using Code = AV::Error::Code;

/**
 * @brief Verify a failed admission without relying on the diagnostic wording.
 * @param result Outcome from a public audio source entry point.
 * @param expected Error specific to this request.
 * @return True if no voice was returned and the error includes a diagnostic.
 */
bool Rejected(const AV::Result<AudioVoiceId>& result, Code expected) {
    return !result && result.GetError().code_ == expected && !result.GetError().message_.empty();
}

/**
 * @brief Check the same calls on threadless, codec-only and threaded fallback builds.
 * @return True when every source is rejected without consuming storage or invoking callbacks.
 */
bool CheckUnsupported() {
    /*
     * Even invalid options must not obscure a missing native backend.
     */
    AudioContext           audio(1);
    std::vector<std::byte> bytes{std::byte{42}};
    bool                   notified = false;
    const AudioPlayOptions options{
        .gain_        = -1.0f,
        .on_progress_ = [&](const AudioProgress&) { notified = true; },
    };
    if (!Rejected(audio.TryPlayFile("missing.wav"), Code::UNSUPPORTED) ||
        !Rejected(audio.TryPlayMemory(std::span(bytes)), Code::UNSUPPORTED) ||
        !Rejected(audio.TryPlayMemory(std::move(bytes), options), Code::UNSUPPORTED) ||
        !Rejected(audio.TryPlayUrl("https://example.invalid/test.mp3"), Code::UNSUPPORTED) ||
        bytes.size() != 1 || bytes.front() != std::byte{42}) {
        return false;
    }
#if XOS_AV_HAS_ASYNC
    /*
     * Device startup must report the same failure immediately without scheduling a worker.
     */
    auto started = audio.StartAsync();
    if (started.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return false;
    }
    try {
        started.get();
        return false;
    } catch (const std::system_error& error) {
        if (error.code() != std::errc::operation_not_supported) {
            return false;
        }
    }
    audio.DispatchProgress();
    audio.StopAsync().get();
    if (audio.DeviceStatus().state_ != AudioDeviceStatus::State::CLOSED) {
        return false;
    }
#endif
    return !notified;
}

#if XOS_AV_HAS_ASYNC && !defined(XOS_AV_STUB)
/**
 * @brief Distinguish native admission errors from a missing backend without opening a device.
 * @return True when a paused voice owns the sole slot and can be controlled normally.
 */
bool CheckNative() {
    /*
     * Hold the only slot with a paused WAV so no rendering or timing assumptions are needed.
     */
    AudioContext           audio(1);
    std::vector<std::byte> bytes;
    AudioWriter            writer(bytes, {.format_ = "wav"});
    const float            samples[]{0.5f, -0.5f};
    writer.Write(samples);
    writer.Finish();
    if (!Rejected(audio.TryPlayMemory(bytes, {.gain_ = -1}), Code::INVALID_ARGUMENT)) {
        return false;
    }
    const auto result = audio.TryPlayMemory(bytes, {.start_paused_ = true});
    if (!result || !Rejected(audio.TryPlayFile("unused.wav"), Code::VOICE_LIMIT)) {
        return false;
    }
    const auto voice  = result.GetValue();
    const auto status = audio.Status(voice);
    return status && status->state_ == AudioProgress::State::PAUSED &&
           audio.SetVolume(voice, 0.25f) && audio.Resume(voice) && audio.Pause(voice) &&
           audio.Stop(voice) && audio.Destroy(voice) && !audio.Status(voice);
}
#endif

}  // namespace

/**
 * @brief Exercise the installed audio entry point without requiring an audio route.
 * @return Zero if capability reporting agrees with playback admission.
 */
int main() {
    const auto support = XOS::Audio::IsCurrentSystemSupported();
#if defined(XOS_AV_STUB) || !XOS_AV_HAS_ASYNC
    if (support != XOS::SystemSupport::UNSUPPORTED || !CheckUnsupported()) {
        return 1;
    }
#else
    if (support == XOS::SystemSupport::UNSUPPORTED ||
        !(support == XOS::SystemSupport::SUPPORTED ? CheckNative() : CheckUnsupported())) {
        return 2;
    }
#endif
    std::puts("Audio playback support checks passed");
    return 0;
}
