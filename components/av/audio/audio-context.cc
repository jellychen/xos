/**
 * @file audio-context.cc
 * @brief Manages the mixer and the lifetime of the default output device.
 */

#include "audio-context.h"
#if !defined(XOS_AV_STUB)
#include "audio-reader.h"
#include "audio-voice.h"
#include "audio-device-control.h"
#include "audio-stream.h"
#include "system-support.h"
#include "unsupported/error.h"
#include <net/protocol/http/downloader.h>
#endif

#include <string>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace XOS {

#if !defined(XOS_AV_STUB)
namespace {

/**
 * @brief Admit a native voice only when the platform can send it to an output device.
 * @tparam Queue Source-specific operation using the existing asynchronous playback path.
 * @param queue Invoked once after the capability check, before any worker has been started.
 * @return The admitted voice or a typed error. Later failures remain on the voice.
 */
template <class Queue>
AV::Result<AudioVoiceId> TryPlayback(Queue queue) {
    using Result = AV::Result<AudioVoiceId>;
    using Code   = AV::Error::Code;

    /*
     * A codec-only build can still render offline with the original Play methods.
     * Native requests must fail before copying bytes or constructing a Net session.
     */
    if (Audio::IsCurrentSystemSupported() != SystemSupport::SUPPORTED) {
        return Result::Failure({Code::UNSUPPORTED, "Native audio output is unavailable"});
    }
    try {
        /*
         * Admission can fail independently of the platform when the mixer is full.
         */
        const auto voice = queue();
        if (voice == kInvalidAudioVoice) {
            return Result::Failure({Code::VOICE_LIMIT, "No free audio voice"});
        }
        return Result::Success(voice);
    } catch (const std::invalid_argument& error) {
        return Result::Failure({Code::INVALID_ARGUMENT, error.what()});
    } catch (const std::system_error& error) {
        const auto code =
            error.code() == std::errc::operation_not_supported ? Code::UNSUPPORTED : Code::INTERNAL;
        return Result::Failure({code, error.what()});
    } catch (const std::exception& error) {
        return Result::Failure({Code::INTERNAL, error.what()});
    } catch (...) {
        return Result::Failure({Code::INTERNAL, "Could not queue audio playback"});
    }
}

}  // namespace

/**
 * @brief Queue file playback after checking the linked backend.
 * @param path File to open on the worker.
 * @param options Initial voice settings.
 * @return Voice identifier or immediate admission error.
 */
AV::Result<AudioVoiceId> AudioContext::TryPlayFile(
    const std::filesystem::path& path,
    const AudioPlayOptions&      options) {
    return TryPlayback([&] { return PlayFile(path, options); });
}

/**
 * @brief Copy a borrowed source only after the native output check.
 * @param bytes Encoded data borrowed until return.
 * @param options Initial voice settings.
 * @return Voice identifier or immediate admission error.
 */
AV::Result<AudioVoiceId> AudioContext::TryPlayMemory(
    std::span<const std::byte> bytes,
    const AudioPlayOptions&    options) {
    return TryPlayback([&] { return PlayMemory(bytes, options); });
}

/**
 * @brief Transfer an owned source only after the native output check.
 * @param bytes Encoded data to move to the worker.
 * @param options Initial voice settings.
 * @return Voice identifier or immediate admission error.
 */
AV::Result<AudioVoiceId> AudioContext::TryPlayMemory(
    std::vector<std::byte>&& bytes,
    const AudioPlayOptions&  options) {
    return TryPlayback([&] { return PlayMemory(std::move(bytes), options); });
}

/**
 * @brief Create the Net session only after the native output check.
 * @param url Address to open on the worker.
 * @param options Initial voice settings.
 * @return Voice identifier or immediate admission error.
 */
AV::Result<AudioVoiceId> AudioContext::TryPlayUrl(
    std::string_view        url,
    const AudioPlayOptions& options) {
    return TryPlayback([&] { return PlayUrl(url, options); });
}

/**
 * @brief Construct an audio context that can be opened or used offline.
 * @param maxVoices Maximum simultaneous playing or paused voices.
 * @throws std::invalid_argument If maxVoices is zero.
 */
AudioContext::AudioContext(std::size_t maxVoices) : mixer_(maxVoices) {
}

/**
 * @brief Stop requesting device audio before destroying mixer state.
 */
AudioContext::~AudioContext() = default;

/**
 * @brief Open the platform device and begin submitting mixed buffers.
 * @throws std::runtime_error If no compatible device can be started.
 */
void AudioContext::Start() {
    StartAsync().get();
}

/**
 * @brief Release the device while retaining all current mixer state.
 */
void AudioContext::Stop() noexcept {
    if (device_) {
        try {
            StopAsync().get();
        } catch (...) {
            // Destruction still closes the device if the command could not be queued.
            device_.reset();
        }
    }
}

/**
 * @brief Queue a native start without waiting for the operating system.
 * @return Completion future carrying any startup error.
 */
std::future<void> AudioContext::StartAsync() {
    /*
     * An offline-only build has no device to open or recover on a worker.
     */
    if (Audio::IsCurrentSystemSupported() != SystemSupport::SUPPORTED) {
        return Detail::UnsupportedAudioAsync<void>();
    }
    if (!device_) {
        device_ = std::make_unique<Detail::AudioDeviceControl>(mixer_);
    }
    return device_->Post(true);
}

/**
 * @brief Queue a native close or return a ready future when no worker exists.
 * @return Completion future for the requested close.
 */
std::future<void> AudioContext::StopAsync() {
    if (device_) {
        return device_->Post(false);
    }
    std::promise<void> stopped;
    stopped.set_value();
    return stopped.get_future();
}

/**
 * @brief Observe the worker and backend's latest published status.
 * @return Current device state and native runtime fault, if present.
 */
AudioDeviceStatus AudioContext::DeviceStatus() const noexcept {
    return device_ ? device_->Status() : AudioDeviceStatus{};
}

/**
 * @brief Assign a local stream to a playback worker.
 * @param path Local file with a supported audio track.
 * @param options Initial routing, gain, pan, and loop setting.
 * @return A mixer voice identifier or the invalid sentinel if capacity is exhausted.
 */
AudioVoiceId AudioContext::PlayFile(
    const std::filesystem::path& path,
    const AudioPlayOptions&      options) {
    return PlayFile(path, std::nullopt, options);
}

/**
 * @brief Queue the selected audio track on the decode worker.
 * @param path Source file path.
 * @param track Optional absolute audio stream index.
 * @param options Mixer settings for the new voice.
 * @return Identifier assigned to the new voice, or the invalid sentinel.
 */
AudioVoiceId AudioContext::PlayFile(
    const std::filesystem::path& path,
    std::optional<int>           track,
    const AudioPlayOptions&      options) {
    return PlayReader(
        [path, track](Common::StopToken stop) {
            return std::make_unique<AudioReader>(path, track, stop);
        },
        options,
        {});
}

/**
 * @brief Give owned encoded bytes to a background playback voice.
 * @param bytes Encoded audio to retain for the complete playback lifetime.
 * @param options Initial voice settings.
 * @return Mixer-local playback identifier or zero when voice slots are full.
 */
AudioVoiceId AudioContext::PlayMemory(
    std::vector<std::byte>  bytes,
    const AudioPlayOptions& options) {
    return PlayReader(
        [bytes = std::move(bytes)](Common::StopToken stop) {
            return std::make_unique<AudioReader>(std::span(bytes), std::nullopt, stop);
        },
        options,
        {});
}

/**
 * @brief Copy encoded bytes before handing them to a background playback voice.
 * @param bytes Encoded media borrowed for this call.
 * @param options Initial voice settings.
 * @return Mixer-local playback identifier or zero when voice slots are full.
 */
AudioVoiceId AudioContext::PlayMemory(
    std::span<const std::byte> bytes,
    const AudioPlayOptions&    options) {
    return PlayMemory(std::vector<std::byte>(bytes.begin(), bytes.end()), options);
}

/**
 * @brief Start a URL using the context's own default Net session.
 * @param url Absolute HTTP(S) URL to encoded audio or video media.
 * @param options Initial routing, gain, pan, and loop setting.
 * @return A mixer voice identifier or the invalid sentinel if capacity is exhausted.
 */
AudioVoiceId AudioContext::PlayUrl(std::string_view url, const AudioPlayOptions& options) {
    // Reuse a single default session across requests and voice loop iterations.
    if (!net_) {
        net_ = std::make_shared<Net::HttpDownloader>();
    }
    return PlayUrlWithDownloader(net_, url, Net::RequestOptions{}, options);
}

#if !defined(NXR_NET_NATIVE_DOWNLOADS)
/**
 * @brief Give an HTTP audio source a bounded PCM queue and a mixer voice.
 * @param client Shared Net session retained by the worker.
 * @param url URL or path relative to the provided session.
 * @param request Request options copied for lifetime and cancellation.
 * @param options Initial routing, gain, pan, and loop setting.
 * @return A mixer voice identifier or the invalid sentinel if capacity is exhausted.
 */
AudioVoiceId AudioContext::PlayUrl(
    std::shared_ptr<Net::Client> client,
    std::string_view             url,
    const Net::RequestOptions&   request,
    const AudioPlayOptions&      options) {
    return PlayRemote(std::move(client), url, request, options);
}
#endif

/**
 * @brief Play an HTTP(S) audio source through a caller-owned downloader.
 * @param downloader Shared Net session retained by the worker.
 * @param url Absolute URL or session-relative path.
 * @param request Overrides for HTTP byte ranges.
 * @param options Initial routing and playback controls.
 * @return The mixer voice identifier.
 */
AudioVoiceId AudioContext::PlayUrlWithDownloader(
    std::shared_ptr<Net::HttpDownloader> downloader,
    std::string_view                     url,
    const Net::RequestOptions&           request,
    const AudioPlayOptions&              options) {
    return PlayRemote(std::move(downloader), url, request, options);
}

/**
 * @brief Admit a remote stream and bridge playback cancellation to Net.
 * @tparam Session Net downloader or full HTTP client.
 * @param session Shared Net session retained by the worker.
 * @param url Absolute URL or session-relative path.
 * @param request HTTP byte-range overrides and caller cancellation.
 * @param options Initial routing and playback controls.
 * @return The mixer voice identifier.
 */
template <typename Session>
AudioVoiceId AudioContext::PlayRemote(
    std::shared_ptr<Session>   session,
    std::string_view           url,
    const Net::RequestOptions& request,
    const AudioPlayOptions&    options) {
    if (!session) {
        throw std::invalid_argument("Online audio playback requires a Net session");
    }
    // Keep the session alive through cancellation, even if Stop returns before the last request.
    auto open = [session  = std::move(session),
                 address  = std::string(url),
                 settings = Net::RequestOptions(request)](Net::StopToken stop) mutable {
        settings.stop_token_ = stop;
        return AudioReader::OpenUrl(*session, address, settings);
    };
    return PlayReader(std::move(open), options, request.stop_token_);
}

/**
 * @brief Start an audio decode worker and attach its stream to the mixer.
 * @param open Reader factory retaining source ownership.
 * @param options Initial playback controls.
 * @param cancel Optional lifetime cancellation.
 * @return Assigned voice or the invalid sentinel.
 */
AudioVoiceId AudioContext::PlayReader(
    std::function<std::unique_ptr<AudioReader>(Common::StopToken)> open,
    const AudioPlayOptions&                                        options,
    Common::StopToken                                              cancel) {
    Detail::AudioVoice voice;
    voice.options_ = options;
    voice.stream_ =
        std::make_shared<Detail::AudioStream>(std::move(open), options.loop_, std::move(cancel));
    return mixer_.AddVoice(std::move(voice));
}

#endif

/**
 * @brief Access the shared mixer for playback commands or offline render.
 * @return A borrowed mixer valid while the context is alive.
 */
AudioMixer& AudioContext::Mixer() noexcept {
    return mixer_;
}

/**
 * @brief Pause a single voice without affecting other sources in the mix.
 * @param voice ID returned by a playback call.
 * @return True when the voice was active.
 */
bool AudioContext::Pause(AudioVoiceId voice) {
    return mixer_.SetPaused(voice, true);
}

/**
 * @brief Resume a paused voice at its current render position.
 * @param voice ID returned by a playback call.
 * @return True when the voice was active.
 */
bool AudioContext::Resume(AudioVoiceId voice) {
    return mixer_.SetPaused(voice, false);
}

/**
 * @brief Stop one voice, leaving other sources and the device running.
 * @param voice ID returned by a playback call.
 * @return True when the voice was active.
 */
bool AudioContext::Stop(AudioVoiceId voice) {
    return mixer_.Stop(voice);
}

/**
 * @brief Release one voice while preserving the device and the rest of the mix.
 * @param voice ID returned by a playback call.
 * @return True when the mixer removed the voice or its retained notification.
 */
bool AudioContext::Destroy(AudioVoiceId voice) {
    return mixer_.Destroy(voice);
}

/**
 * @brief Set the amplitude multiplier of a single voice.
 * @param voice ID returned by a playback call.
 * @param volume Linear gain in [0, 4].
 * @return True when the requested gain was applied.
 */
bool AudioContext::SetVolume(AudioVoiceId voice, float volume) {
    return mixer_.SetVoiceGain(voice, volume);
}

/**
 * @brief Query playback without waiting for decoding or progress dispatch.
 * @param voice ID returned by a playback call.
 * @return Snapshot while the voice remains in the mixer.
 */
std::optional<AudioProgress> AudioContext::Status(AudioVoiceId voice) const {
    return mixer_.VoiceStatus(voice);
}

/**
 * @brief Convert a seconds offset into the shared mixer frame units and request a seek.
 * @param voice ID returned by a playback call.
 * @param seconds Offset from the start of the source in seconds.
 * @return True when the voice accepted the request.
 */
bool AudioContext::Seek(AudioVoiceId voice, double seconds) {
    const double frame = std::floor(seconds * kAudioSampleRate);
    if (!(frame >= 0 && frame < static_cast<double>(std::numeric_limits<std::size_t>::max()))) {
        return false;
    }
    return mixer_.Seek(voice, static_cast<std::size_t>(frame));
}

/**
 * @brief Deliver progress on the host thread that requested it.
 */
void AudioContext::DispatchProgress() {
    if (dispatching_progress_) {
        return;
    }
    dispatching_progress_ = true;
    try {
        mixer_.DispatchProgress();
    } catch (...) {
        dispatching_progress_ = false;
        throw;
    }
    dispatching_progress_ = false;
}

}  // namespace XOS
