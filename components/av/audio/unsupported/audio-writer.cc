/**
 * @file audio-writer.cc
 * @brief Keeps AudioWriter callers linkable when encoded audio and device playback are unavailable.
 */

#include "../audio-writer.h"
#include "error.h"

namespace XOS {

/**
 * @brief Complete the private type for exception-safe constructor cleanup.
 */
class AudioWriter::Impl {};

/**
 * @brief Reject file output before creating or truncating a destination.
 * @throws std::system_error The audio backend is unavailable.
 */
AudioWriter::AudioWriter(const std::filesystem::path&, const AudioWriteOptions&) {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Preserve the original encoded buffer.
 * @throws std::system_error The audio backend is unavailable.
 */
AudioWriter::AudioWriter(std::vector<std::byte>&, const AudioWriteOptions&, std::size_t) {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Decline custom output without invoking the write callback.
 * @throws std::system_error The audio backend is unavailable.
 */
AudioWriter::AudioWriter(AudioWriteBytes, const AudioWriteOptions&) {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Release the empty handle.
 */
AudioWriter::~AudioWriter() = default;

/**
 * @brief Check the empty encoder registry.
 * @return False for every codec.
 */
bool AudioWriter::HasEncoder(std::string_view) {
    return false;
}

/**
 * @brief Reject PCM writes.
 * @throws std::system_error The audio backend is unavailable.
 */
void AudioWriter::Write(std::span<const float>) {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Reject timestamped sample writes.
 * @throws std::system_error The audio backend is unavailable.
 */
void AudioWriter::WriteSample(const AudioSample&) {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Decline finalization without publishing output.
 * @throws std::system_error The audio backend is unavailable.
 */
void AudioWriter::Finish() {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Leave the input cursor and destination file untouched.
 * @throws std::system_error The audio backend is unavailable.
 */
void AudioWriter::Convert(AudioReader&, const std::filesystem::path&, const AudioWriteOptions&) {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Reject conversion before opening either file.
 * @throws std::system_error The audio backend is unavailable.
 */
void AudioWriter::ConvertFile(
    const std::filesystem::path&,
    const std::filesystem::path&,
    const AudioWriteOptions&) {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Complete the request without scheduling any work.
 * @return Ready future carrying operation_not_supported.
 */
std::future<void>
AudioWriter::ConvertFileAsync(std::filesystem::path, std::filesystem::path, AudioWriteOptions) {
    return Detail::UnsupportedAudioAsync<void>();
}

/**
 * @brief Reject transcoding before the first conversion callback.
 * @throws std::system_error The audio backend is unavailable.
 */
void AudioWriter::Transcode(
    AudioReader&,
    const std::filesystem::path&,
    const AudioConvertOptions&) {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Decline transcoding without changing the destination buffer.
 * @throws std::system_error The audio backend is unavailable.
 */
void AudioWriter::Transcode(
    AudioReader&,
    std::vector<std::byte>&,
    const AudioConvertOptions&,
    std::size_t) {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Complete the request without scheduling any work.
 * @return Ready future carrying operation_not_supported.
 */
std::future<void> AudioWriter::TranscodeFileAsync(
    std::filesystem::path,
    std::filesystem::path,
    AudioConvertOptions,
    std::optional<int>) {
    return Detail::UnsupportedAudioAsync<void>();
}

/**
 * @brief Complete the request without scheduling any work.
 * @return Ready future carrying operation_not_supported.
 */
std::future<void> AudioWriter::TranscodeUrlAsync(
    std::string,
    std::filesystem::path,
    AudioConvertOptions,
    std::optional<int>) {
    return Detail::UnsupportedAudioAsync<void>();
}

/**
 * @brief Reject packet copying before creating the destination file.
 * @throws std::system_error The audio backend is unavailable.
 */
void AudioWriter::Remux(AudioReader&, const std::filesystem::path&, const AudioRemuxOptions&) {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Reject packet copying without clearing the output vector.
 * @throws std::system_error The audio backend is unavailable.
 */
void AudioWriter::Remux(
    AudioReader&,
    std::vector<std::byte>&,
    const AudioRemuxOptions&,
    std::size_t) {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Reject packet copying without calling the output sink.
 * @throws std::system_error The audio backend is unavailable.
 */
void AudioWriter::Remux(AudioReader&, AudioWriteBytes, const AudioRemuxOptions&) {
    throw Detail::UnsupportedAudio();
}

/**
 * @brief Complete the request without scheduling any work.
 * @return Ready future carrying operation_not_supported.
 */
std::future<void>
AudioWriter::RemuxFileAsync(std::filesystem::path, std::filesystem::path, AudioRemuxOptions) {
    return Detail::UnsupportedAudioAsync<void>();
}

}  // namespace XOS
