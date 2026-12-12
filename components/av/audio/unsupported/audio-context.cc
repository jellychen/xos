/**
 * @file audio-context.cc
 * @brief Keeps AudioContext callers linkable when encoded audio and device playback are
 * unavailable.
 */

#include "../audio-context.h"
#include "../../unsupported/result.h"

#if XOS_AV_HAS_ASYNC
#include "error.h"

namespace XOS::Detail {

/**
 * @brief No worker or native audio device is created on this target.
 */
class AudioDeviceControl {};

}  // namespace XOS::Detail

namespace XOS {

/**
 * @brief Keep offline PCM mixing available without a device.
 * @param maxVoices Number of simultaneous mixer voices.
 */
AudioContext::AudioContext(std::size_t maxVoices) : mixer_(maxVoices) {
}

/**
 * @brief Release the empty handle.
 */
AudioContext::~AudioContext() = default;

/**
 * @brief Report the unavailable output device.
 * @throws std::system_error The audio backend is unavailable.
 */
void AudioContext::Start() {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief No device needs to be closed.
 */
void AudioContext::Stop() noexcept {
}

/**
 * @brief Complete the request without scheduling any work.
 * @return Ready future carrying operation_not_supported.
 */
std::future<void> AudioContext::StartAsync() {
    return Detail::UnsupportedAudioAsync<void>();
}

/**
 * @brief Closing an already inactive device is idempotent.
 * @return Ready completion without creating a worker.
 */
std::future<void> AudioContext::StopAsync() {
    std::promise<void> stopped;
    stopped.set_value();
    return stopped.get_future();
}

/**
 * @brief Inspect the inactive output.
 * @return Closed device status.
 */
AudioDeviceStatus AudioContext::DeviceStatus() const noexcept {
    return {};
}

/**
 * @brief Decline local playback before creating a mixer voice.
 * @throws std::system_error The audio backend is unavailable.
 */
AudioVoiceId AudioContext::PlayFile(const std::filesystem::path&, const AudioPlayOptions&) {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Decline the selected track before opening the local source.
 * @throws std::system_error The audio backend is unavailable.
 */
AudioVoiceId
AudioContext::PlayFile(const std::filesystem::path&, std::optional<int>, const AudioPlayOptions&) {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Release the transferred input without starting playback.
 * @throws std::system_error The audio backend is unavailable.
 */
AudioVoiceId AudioContext::PlayMemory(std::vector<std::byte>, const AudioPlayOptions&) {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Reject the borrowed input before copying any bytes.
 * @throws std::system_error The audio backend is unavailable.
 */
AudioVoiceId AudioContext::PlayMemory(std::span<const std::byte>, const AudioPlayOptions&) {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Reject URL playback before creating a network session.
 * @throws std::system_error The audio backend is unavailable.
 */
AudioVoiceId AudioContext::PlayUrl(std::string_view, const AudioPlayOptions&) {
    throw Detail::UnsupportedAudio();
}

#if !defined(NXR_NET_NATIVE_DOWNLOADS)
/**
 * @brief Leave the caller-owned HTTP client untouched.
 * @throws std::system_error The audio backend is unavailable.
 */
AudioVoiceId AudioContext::PlayUrl(
    std::shared_ptr<Net::Client>,
    std::string_view,
    const Net::RequestOptions&,
    const AudioPlayOptions&) {
    throw Detail::UnsupportedAudio();
}

#endif

/**
 * @brief Leave the caller-owned downloader untouched.
 * @throws std::system_error The audio backend is unavailable.
 */
AudioVoiceId AudioContext::PlayUrlWithDownloader(
    std::shared_ptr<Net::HttpDownloader>,
    std::string_view,
    const Net::RequestOptions&,
    const AudioPlayOptions&) {
    throw Detail::UnsupportedAudio();
}

}  // namespace XOS
#endif

namespace XOS {

/**
 * @brief Reject file playback without opening the path.
 * @param path Unused local source.
 * @param options Ignored voice settings.
 * @return A typed unsupported result.
 */
AV::Result<AudioVoiceId> AudioContext::TryPlayFile(
    [[maybe_unused]] const std::filesystem::path& path,
    [[maybe_unused]] const AudioPlayOptions&      options) {
    return AV::Detail::Unsupported<AudioVoiceId>();
}

/**
 * @brief Reject borrowed memory without reading it.
 * @param bytes Unused encoded data.
 * @param options Ignored voice settings.
 * @return A typed unsupported result.
 */
AV::Result<AudioVoiceId> AudioContext::TryPlayMemory(
    [[maybe_unused]] std::span<const std::byte> bytes,
    [[maybe_unused]] const AudioPlayOptions&    options) {
    return AV::Detail::Unsupported<AudioVoiceId>();
}

/**
 * @brief Reject owned memory without moving from the caller's vector.
 * @param bytes Encoded data retained by the caller.
 * @param options Ignored voice settings.
 * @return A typed unsupported result.
 */
AV::Result<AudioVoiceId> AudioContext::TryPlayMemory(
    [[maybe_unused]] std::vector<std::byte>&& bytes,
    [[maybe_unused]] const AudioPlayOptions&  options) {
    return AV::Detail::Unsupported<AudioVoiceId>();
}

/**
 * @brief Reject a remote source without creating a Net session.
 * @param url Unused HTTP(S) address.
 * @param options Ignored voice settings.
 * @return A typed unsupported result.
 */
AV::Result<AudioVoiceId> AudioContext::TryPlayUrl(
    [[maybe_unused]] std::string_view        url,
    [[maybe_unused]] const AudioPlayOptions& options) {
    return AV::Detail::Unsupported<AudioVoiceId>();
}

}  // namespace XOS
