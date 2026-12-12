/**
 * @file audio-buffer.cc
 * @brief Creates and shares immutable clips for playback.
 */

#include "audio-buffer.h"
#include "audio-reader.h"
#if defined(XOS_AV_STUB)
#include "unsupported/error.h"
#else
#include "audio-task.h"
#endif

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

namespace XOS {
namespace {

/**
 * @brief Collect an incremental decode into one bounded PCM buffer.
 * @param reader Reader positioned at the start of the audio track.
 * @param maxFrames Maximum number of decoded frames.
 * @return Audio samples suitable for reusable playback.
 */
std::vector<float> DecodeAll(AudioReader& reader, std::size_t maxFrames) {
    // Read modest blocks so the encoded source and decoder can remain incremental.
    std::array<float, 4096 * kAudioChannelCount> block;
    std::vector<float>                           samples;
    while (const auto frames = reader.Read(block)) {
        if (frames > maxFrames - samples.size() / kAudioChannelCount) {
            throw std::runtime_error("Decoded audio exceeds the frame limit");
        }
        samples.insert(samples.end(), block.begin(), block.begin() + frames * kAudioChannelCount);
    }
    if (samples.empty()) {
        throw std::runtime_error("Audio track contained no decoded frames");
    }
    return samples;
}

}  // namespace

/**
 * @brief Decode an audio track from a local filesystem source.
 * @param path Local file to open.
 * @param maxFrames Maximum number of decoded frames.
 * @return Shared ownership of a reusable clip.
 */
std::shared_ptr<const AudioBuffer> AudioBuffer::DecodeFile(
    const std::filesystem::path& path,
    std::size_t                  maxFrames) {
    AudioReader reader(path);
    return std::shared_ptr<const AudioBuffer>(new AudioBuffer(DecodeAll(reader, maxFrames)));
}

/**
 * @brief Preload an immutable decoded clip without blocking the caller on file I/O.
 * @param path Owned local source path.
 * @param maxFrames Maximum decoded frame count.
 * @return A future containing the decoded clip or a failure.
 */
std::future<std::shared_ptr<const AudioBuffer>> AudioBuffer::DecodeFileAsync(
    std::filesystem::path path,
    std::size_t           maxFrames) {
#if defined(XOS_AV_STUB)
    (void)path;
    (void)maxFrames;
    return Detail::UnsupportedAudioAsync<std::shared_ptr<const AudioBuffer>>();
#else
    return Detail::RunAudioTask(
        [path = std::move(path), maxFrames] { return DecodeFile(path, maxFrames); });
#endif
}

/**
 * @brief Decode an audio track from an encoded memory buffer.
 * @param bytes Encoded storage borrowed during decoding.
 * @param maxFrames Maximum number of decoded frames.
 * @return Shared ownership of a reusable clip.
 */
std::shared_ptr<const AudioBuffer> AudioBuffer::Decode(
    std::span<const std::byte> bytes,
    std::size_t                maxFrames) {
    AudioReader reader(bytes);
    return std::shared_ptr<const AudioBuffer>(new AudioBuffer(DecodeAll(reader, maxFrames)));
}

/**
 * @brief Decode the selected stream of an opened media reader.
 * @param reader Source positioned at the first frame to decode.
 * @param maxFrames Maximum number of decoded frames.
 * @return Shared ownership of a reusable clip.
 */
std::shared_ptr<const AudioBuffer> AudioBuffer::Decode(AudioReader& reader, std::size_t maxFrames) {
    return std::shared_ptr<const AudioBuffer>(new AudioBuffer(DecodeAll(reader, maxFrames)));
}

/**
 * @brief Validate and take ownership of interleaved stereo samples.
 * @param samples Nonempty PCM containing finite normalized samples.
 * @return Shared ownership of a reusable clip.
 * @throws std::invalid_argument If samples is empty, unframed, or outside the normalized range.
 */
std::shared_ptr<const AudioBuffer> AudioBuffer::FromInterleaved(std::vector<float> samples) {
    if (samples.empty() || samples.size() % kAudioChannelCount != 0 ||
        !std::all_of(samples.begin(), samples.end(), [](float sample) {
            return sample >= -1 && sample <= 1;
        })) {
        throw std::invalid_argument("Audio clip requires normalized, complete stereo frames");
    }
    return std::shared_ptr<const AudioBuffer>(new AudioBuffer(std::move(samples)));
}

/**
 * @brief Take ownership of PCM already verified by a public factory.
 * @param samples Owned 48 kHz stereo PCM.
 */
AudioBuffer::AudioBuffer(std::vector<float> samples) : samples_(std::move(samples)) {
}

/**
 * @brief Provide read-only access to the stored PCM.
 * @return Samples borrowed from this clip.
 */
std::span<const float> AudioBuffer::Samples() const noexcept {
    return samples_;
}

/**
 * @brief Count stereo frames in the clip.
 * @return Total number of complete frames.
 */
std::size_t AudioBuffer::FrameCount() const noexcept {
    return samples_.size() / kAudioChannelCount;
}

/**
 * @brief Convert the frame count to seconds at the mixer sample rate.
 * @return Clip duration in seconds.
 */
double AudioBuffer::Duration() const noexcept {
    return static_cast<double>(FrameCount()) / kAudioSampleRate;
}

}  // namespace XOS
