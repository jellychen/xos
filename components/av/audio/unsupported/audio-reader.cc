/**
 * @file audio-reader.cc
 * @brief Keeps AudioReader callers linkable when encoded audio and device playback are unavailable.
 */

#include "../audio-reader.h"
#include "error.h"

namespace XOS {

/**
 * @brief Complete the private type for exception-safe constructor cleanup.
 */
class AudioReader::Impl {};

/**
 * @brief Decline a local input before opening the file.
 * @throws std::system_error The audio backend is unavailable.
 */
AudioReader::AudioReader(const std::filesystem::path&, std::optional<int>, Net::StopToken) {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Decline encoded memory without copying it.
 * @throws std::system_error The audio backend is unavailable.
 */
AudioReader::AudioReader(std::span<const std::byte>, std::optional<int>, Net::StopToken) {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Reject a custom source without invoking its read callback.
 * @throws std::system_error The audio backend is unavailable.
 */
AudioReader::AudioReader(std::uint64_t, AudioReadBytes, std::optional<int>, Net::StopToken) {
    throw Detail::UnsupportedAudio();
}

#if !defined(NXR_NET_NATIVE_DOWNLOADS)
/**
 * @brief Reject the request before contacting the HTTP server.
 * @throws std::system_error The audio backend is unavailable.
 */
std::unique_ptr<AudioReader>
AudioReader::OpenUrl(Net::Client&, std::string_view, std::optional<int>) {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Leave the caller-owned client and request options untouched.
 * @throws std::system_error The audio backend is unavailable.
 */
std::unique_ptr<AudioReader> AudioReader::OpenUrl(
    Net::Client&,
    std::string_view,
    const Net::RequestOptions&,
    std::optional<int>) {
    throw Detail::UnsupportedAudio();
}

#endif

/**
 * @brief Reject URL input without allocating a download buffer.
 * @throws std::system_error The audio backend is unavailable.
 */
std::unique_ptr<AudioReader>
AudioReader::OpenUrl(Net::HttpDownloader&, std::string_view, std::optional<int>) {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Reject a configured download before starting any requests.
 * @throws std::system_error The audio backend is unavailable.
 */
std::unique_ptr<AudioReader> AudioReader::OpenUrl(
    Net::HttpDownloader&,
    std::string_view,
    const Net::RequestOptions&,
    std::optional<int>) {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Complete the request without scheduling any work.
 * @return Ready future carrying operation_not_supported.
 */
std::future<AudioInfo> AudioReader::ReadInfoAsync(std::filesystem::path) {
    return Detail::UnsupportedAudioAsync<AudioInfo>();
}

/**
 * @brief Complete the request without scheduling any work.
 * @return Ready future carrying operation_not_supported.
 */
std::future<AudioInfo> AudioReader::ReadUrlInfoAsync(std::string) {
    return Detail::UnsupportedAudioAsync<AudioInfo>();
}

/**
 * @brief Release the empty handle.
 */
AudioReader::~AudioReader() = default;

/**
 * @brief Inspect the unavailable source.
 * @return Empty metadata.
 */
const AudioInfo& AudioReader::Info() const noexcept {
    static const AudioInfo kEmpty;
    return kEmpty;
}

/**
 * @brief Inspect the unavailable stream.
 * @return No selected track.
 */
int AudioReader::Track() const noexcept {
    return -1;
}

/**
 * @brief Reject PCM reads without writing the destination.
 * @throws std::system_error The audio backend is unavailable.
 */
std::size_t AudioReader::Read(std::span<float>) {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Reject decoded sample reads.
 * @throws std::system_error The audio backend is unavailable.
 */
std::optional<AudioSample> AudioReader::ReadSample() {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Reject compressed packet reads.
 * @throws std::system_error The audio backend is unavailable.
 */
std::optional<AudioPacket> AudioReader::ReadPacket() {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Decline rewinding an unavailable reader.
 * @throws std::system_error The audio backend is unavailable.
 */
void AudioReader::Rewind() {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Decline a timestamp seek.
 * @throws std::system_error The audio backend is unavailable.
 */
void AudioReader::SeekTimestamp(std::chrono::microseconds) {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Decline a sample-frame seek.
 * @throws std::system_error The audio backend is unavailable.
 */
void AudioReader::Seek(std::size_t) {
    throw Detail::UnsupportedAudio();
}

}  // namespace XOS
