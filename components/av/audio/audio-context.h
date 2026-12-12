/**
 * @file audio-context.h
 * @brief Declares ownership of a mixer and its native output device.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_CONTEXT_H
#define NXR_COMPONENTS_AUDIO_AUDIO_CONTEXT_H

#include "../async.h"
#include "../error.h"
#include "audio-play-options.h"
#include "audio-voice-id.h"

#if XOS_AV_HAS_ASYNC
#include "audio-device-status.h"
#include "audio-mixer.h"
#endif

#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace Net {

class Client;
class HttpDownloader;
struct RequestOptions;

}  // namespace Net

namespace XOS {

class AudioReader;

namespace AV {
class VideoPlayer;
}

namespace Detail {

class AudioDeviceControl;

}  // namespace Detail

/**
 * @brief Owns an audio mixer and optionally plays its mix on the default output device.
 * @details Manage the context and its device on one control thread. The mixer may receive
 * control calls from other threads while the context remains alive. TryPlay calls are
 * available even on threadless targets, where they return AV::Error::Code::UNSUPPORTED.
 */
class AudioContext final {
public:

    /**
     * @brief Queue a file for native playback without throwing on an unavailable backend.
     * @param path Local source copied on admission.
     * @param options Initial voice settings.
     * @return A voice or an admission error. StartAsync opens the device separately.
     * @details Use Status on the returned voice to observe later I/O and decode errors.
     */
    [[nodiscard]] AV::Result<AudioVoiceId> TryPlayFile(
        const std::filesystem::path& path,
        const AudioPlayOptions&      options = {});

    /**
     * @brief Queue borrowed encoded bytes for native playback.
     * @param bytes Input copied only when a native backend is present.
     * @param options Initial voice settings.
     * @return A voice or an admission error, including UNSUPPORTED without native output.
     */
    [[nodiscard]] AV::Result<AudioVoiceId> TryPlayMemory(
        std::span<const std::byte> bytes,
        const AudioPlayOptions&    options = {});

    /**
     * @brief Queue owned encoded bytes without copying their storage.
     * @param bytes Input left untouched if native playback is unsupported.
     * @param options Initial voice settings.
     * @return A voice or an admission error, including UNSUPPORTED without native output.
     */
    [[nodiscard]] AV::Result<AudioVoiceId> TryPlayMemory(
        std::vector<std::byte>&& bytes,
        const AudioPlayOptions&  options = {});

    /**
     * @brief Queue an HTTP(S) source for native playback through Net.
     * @param url Absolute address copied on admission.
     * @param options Initial voice settings.
     * @return A voice or an admission error, including UNSUPPORTED before any network I/O.
     */
    [[nodiscard]] AV::Result<AudioVoiceId> TryPlayUrl(
        std::string_view        url,
        const AudioPlayOptions& options = {});

#if XOS_AV_HAS_ASYNC
    /**
     * @brief Create a mixer with the output device initially closed.
     * @param maxVoices Maximum simultaneous playing or paused voices.
     * @throws std::invalid_argument If maxVoices is zero.
     */
    explicit AudioContext(std::size_t maxVoices = 64);

    /**
     * @brief Close the output device before releasing the mixer.
     */
    ~AudioContext();

    /**
     * @brief Open and start the default device if it is not already open.
     * @throws std::runtime_error If the current platform cannot open a playback device.
     */
    void Start();

    /**
     * @brief Close the device, preserving voices and their next render positions.
     */
    void Stop() noexcept;

    /**
     * @brief Queue an asynchronous start or recovery of the native output.
     * @return Future completed when the device starts or with the startup exception.
     */
    [[nodiscard]] std::future<void> StartAsync();

    /**
     * @brief Queue an asynchronous device close while preserving voice state.
     * @return Future completed after the device stops submitting audio.
     */
    [[nodiscard]] std::future<void> StopAsync();

    /**
     * @brief Inspect the latest output state without invoking native playback APIs.
     * @return Snapshot that can indicate a device failure after a successful start.
     */
    [[nodiscard]] AudioDeviceStatus DeviceStatus() const noexcept;

    /**
     * @brief Queue a local file for asynchronous decoding and playback.
     * @param path Local audio or video file. The primary audio track is played.
     * @param options Playback controls for this voice.
     * @return A voice identifier, or kInvalidAudioVoice if the mixer is full.
     * @details Start the device with Start() to hear the mix. Use Mixer().VoiceError() for
     * asynchronous errors, or play a decoded AudioBuffer for sample-based seeking.
     */
    [[nodiscard]] AudioVoiceId PlayFile(
        const std::filesystem::path& path,
        const AudioPlayOptions&      options = {});

    /**
     * @brief Queue a selected local audio track for asynchronous playback.
     * @param path Local audio or video file.
     * @param track Absolute stream index, or no value for the primary track.
     * @param options Initial playback controls.
     * @return A mixer voice identifier, or kInvalidAudioVoice if the mixer is full.
     */
    [[nodiscard]] AudioVoiceId PlayFile(
        const std::filesystem::path& path,
        std::optional<int>           track,
        const AudioPlayOptions&      options);

    /**
     * @brief Queue an encoded memory buffer for asynchronous decoding and playback.
     * @param bytes Encoded audio moved or copied into the playback worker.
     * @param options Initial controls and optional progress callback for the voice.
     * @return A voice identifier, or kInvalidAudioVoice if the mixer is full.
     */
    [[nodiscard]] AudioVoiceId PlayMemory(
        std::vector<std::byte>  bytes,
        const AudioPlayOptions& options = {});

    /**
     * @brief Copy borrowed encoded bytes and queue them for asynchronous playback.
     * @param bytes Encoded audio borrowed only until this call returns.
     * @param options Initial controls and optional progress callback for the voice.
     * @return A voice identifier, or kInvalidAudioVoice if the mixer is full.
     */
    [[nodiscard]] AudioVoiceId PlayMemory(
        std::span<const std::byte> bytes,
        const AudioPlayOptions&    options = {});

    /**
     * @brief Start progressive playback of an HTTP(S) audio resource using a shared Net session.
     * @param url Absolute HTTP(S) URL to the encoded media.
     * @param options Playback controls. Looping reopens the source.
     * @return A voice identifier, or kInvalidAudioVoice if the mixer is full.
     * @details I/O and decoding run on a worker. Use Mixer().VoiceError() for asynchronous errors.
     */
    [[nodiscard]] AudioVoiceId PlayUrl(std::string_view url, const AudioPlayOptions& options = {});

#if !defined(NXR_NET_NATIVE_DOWNLOADS)
    /**
     * @brief Play an HTTP(S) resource through the caller's Net session and request settings.
     * @param client Shared Net session retained until the worker finishes.
     * @param url URL or path relative to the session.
     * @param request HTTP overrides, including optional cancellation and authorization.
     * @param options Playback controls. Looping reopens the source.
     * @return A voice identifier, or kInvalidAudioVoice if the mixer is full.
     */
    [[nodiscard]] AudioVoiceId PlayUrl(
        std::shared_ptr<Net::Client> client,
        std::string_view             url,
        const Net::RequestOptions&   request,
        const AudioPlayOptions&      options = {});
#endif

    /**
     * @brief Play an HTTP(S) resource with the same Net downloader API on desktop and Apple
     * devices.
     * @param downloader Shared session retained until the playback worker finishes.
     * @param url Absolute URL or path relative to the session.
     * @param request Request headers, deadline, and cancellation.
     * @param options Initial playback controls and optional progress callback.
     * @return A voice identifier, or kInvalidAudioVoice if the mixer is full.
     */
    [[nodiscard]] AudioVoiceId PlayUrlWithDownloader(
        std::shared_ptr<Net::HttpDownloader> downloader,
        std::string_view                     url,
        const Net::RequestOptions&           request,
        const AudioPlayOptions&              options = {});

    /**
     * @brief Access the mixer for voice control or offline rendering.
     * @return A borrowed mixer valid for the lifetime of the context.
     */
    [[nodiscard]] AudioMixer& Mixer() noexcept;

    /**
     * @brief Pause an active voice.
     * @param voice Playback handle returned by this context.
     * @return True when the voice was active.
     */
    bool Pause(AudioVoiceId voice);

    /**
     * @brief Resume an active voice.
     * @param voice Playback handle returned by this context.
     * @return True when the voice was active.
     */
    bool Resume(AudioVoiceId voice);

    /**
     * @brief Stop one voice, cancel its input, and retain the stopped status for queries.
     * @param voice Playback handle returned by this context.
     * @return True when the voice was active.
     */
    bool Stop(AudioVoiceId voice);

    /**
     * @brief Remove one voice from the mix and invalidate its playback handle.
     * @param voice Playback handle returned by this context.
     * @return True if a matching voice or queued notification was removed.
     * @details Cancels background input and discards queued progress. A snapshot already
     * taken by the current progress dispatch may still be delivered.
     */
    bool Destroy(AudioVoiceId voice);

    /**
     * @brief Change the linear volume of an active voice.
     * @param voice Playback handle returned by this context.
     * @param volume Linear gain in [0, 4], with unity at 1.
     * @return True if the voice and gain were valid.
     */
    bool SetVolume(AudioVoiceId voice, float volume);

    /**
     * @brief Read one voice's playback state, position, duration and possible error.
     * @param voice Playback handle returned by this context.
     * @return Latest snapshot, or an empty value after destruction, collection, or reuse.
     */
    [[nodiscard]] std::optional<AudioProgress> Status(AudioVoiceId voice) const;

    /**
     * @brief Reposition a voice, asynchronously for encoded inputs.
     * @param voice Playback handle returned by this context.
     * @param seconds Offset in seconds from the start of the track.
     * @return True if an active voice accepted a valid seek request.
     */
    bool Seek(AudioVoiceId voice, double seconds);

    /**
     * @brief Dispatch installed progress callbacks on the calling thread.
     */
    void DispatchProgress();

private:

    friend class AV::VideoPlayer;

    /**
     * @brief Start streaming from a reader constructed on the decode worker.
     * @param open Reader factory owning its source storage for playback.
     * @param options Initial volume, pause, and loop settings.
     * @param cancel Optional lifetime cancellation.
     * @return Assigned mixer voice identifier.
     */
    AudioVoiceId PlayReader(
        std::function<std::unique_ptr<AudioReader>(Common::StopToken)> open,
        const AudioPlayOptions&                                        options,
        Common::StopToken                                              cancel);

    /**
     * @brief Adapt a supported Net session to the background playback worker.
     * @tparam Session Net downloader or full HTTP client.
     * @param session Shared session retained by the stream.
     * @param url URL or session-relative path.
     * @param request HTTP overrides and the caller's cancellation signal.
     * @param options Initial playback controls.
     * @return The assigned mixer voice identifier.
     */
    template <typename Session>
    AudioVoiceId PlayRemote(
        std::shared_ptr<Session>   session,
        std::string_view           url,
        const Net::RequestOptions& request,
        const AudioPlayOptions&    options);

    /**
     * @brief Lazy default Net session kept alive until streaming voices have been released.
     */
    std::shared_ptr<Net::HttpDownloader> net_;

    /**
     * @brief Mixer kept alive until after the device has stopped requesting samples.
     */
    AudioMixer mixer_;

    /**
     * @brief Lazy command worker destroyed before the mixer it supplies to the device.
     */
    std::unique_ptr<Detail::AudioDeviceControl> device_;

    /**
     * @brief Prevents recursive progress dispatch on the context owner thread.
     */
    bool dispatching_progress_{false};
#else
    /**
     * @brief Construct a threadless context without a device, network session or mixer.
     * @param maxVoices Ignored because this target cannot admit voices.
     */
    explicit AudioContext(std::size_t maxVoices = 64) noexcept {
        (void)maxVoices;
    }
#endif
};

}  // namespace XOS

#endif
