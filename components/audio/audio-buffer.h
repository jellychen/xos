/**
 * @file audio-buffer.h
 * @brief Declares an immutable decoded clip that can be shared by independent voices.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_BUFFER_H
#define NXR_COMPONENTS_AUDIO_AUDIO_BUFFER_H

#include "audio-format.h"

#include <filesystem>
#include <future>
#include <memory>
#include <span>
#include <vector>

namespace XOS {

class AudioReader;

/**
 * @brief Holds interleaved 48 kHz stereo float PCM for one complete audio clip.
 * @details Create buffers from local files, encoded memory, or PCM. Once created, a buffer may
 * be read from any thread while its shared owner remains alive.
 */
class AudioBuffer final {
public:

    /**
     * @brief Decode the primary audio stream from a local file on the calling thread.
     * @param path Local file to open.
     * @param maxFrames Maximum decoded frame count, after resampling.
     * @return Shared ownership of the decoded clip.
     * @throws std::runtime_error If the file cannot be read, has no decodable audio, or
     * exceeds the frame limit.
     */
    [[nodiscard]] static std::shared_ptr<const AudioBuffer> DecodeFile(
        const std::filesystem::path& path,
        std::size_t                  maxFrames = kAudioSampleRate * 60 * 10);

    /**
     * @brief Preload a reusable clip on the background audio queue.
     * @param path Local source path owned by the worker.
     * @param maxFrames Maximum decoded frame count after resampling.
     * @return A future containing the clip or a decode error.
     */
    [[nodiscard]] static std::future<std::shared_ptr<const AudioBuffer>> DecodeFileAsync(
        std::filesystem::path path,
        std::size_t           maxFrames = kAudioSampleRate * 60 * 10);

    /**
     * @brief Decode the primary audio stream from encoded bytes on the calling thread.
     * @param bytes Complete encoded input, borrowed until the call returns.
     * @param maxFrames Maximum decoded frame count, after resampling.
     * @return Shared ownership of the decoded clip.
     * @throws std::runtime_error If the input has no decodable audio or exceeds the frame limit.
     */
    [[nodiscard]] static std::shared_ptr<const AudioBuffer> Decode(
        std::span<const std::byte> bytes,
        std::size_t                maxFrames = kAudioSampleRate * 60 * 10);

    /**
     * @brief Decode the remaining frames of an opened input on the calling thread.
     * @param reader Open input positioned at the first frame to include.
     * @param maxFrames Maximum decoded frame count, after resampling.
     * @return Shared ownership of the decoded clip.
     * @throws std::runtime_error If the input fails, is empty, or exceeds the frame limit.
     */
    [[nodiscard]] static std::shared_ptr<const AudioBuffer> Decode(
        AudioReader& reader,
        std::size_t  maxFrames = kAudioSampleRate * 60 * 10);

    /**
     * @brief Create a clip by taking ownership of interleaved PCM.
     * @param samples Nonempty 48 kHz stereo PCM containing finite samples in [-1, 1].
     * @return Shared ownership of the clip.
     * @throws std::invalid_argument If the samples do not form valid stereo PCM.
     */
    [[nodiscard]] static std::shared_ptr<const AudioBuffer> FromInterleaved(
        std::vector<float> samples);

    /**
     * @brief Get the PCM samples.
     * @return A read-only view valid for the lifetime of the clip.
     */
    [[nodiscard]] std::span<const float> Samples() const noexcept;

    /**
     * @brief Get the number of frames in the clip.
     * @return The number of stereo frames.
     */
    [[nodiscard]] std::size_t FrameCount() const noexcept;

    /**
     * @brief Get the length of the clip.
     * @return The duration in seconds.
     */
    [[nodiscard]] double Duration() const noexcept;

private:

    /**
     * @brief Store validated or normalized PCM.
     * @param samples Owned interleaved samples at the shared sample rate.
     */
    explicit AudioBuffer(std::vector<float> samples);

    /**
     * @brief Immutable PCM storage in frame order.
     */
    const std::vector<float> samples_;
};

}  // namespace XOS

#endif
