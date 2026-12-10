/**
 * @file audio-output.cc
 * @brief Bridges a native device callback to the mixer and converts PCM if needed.
 */

#include "audio-output.h"
#include "../audio-mixer.h"

#include <algorithm>
#include <array>

namespace XOS::Detail {

/**
 * @brief Borrow the mixer kept alive by the owning audio context.
 * @param mixer Mixer that will provide PCM to this device.
 * @param nativeError Destination for the first native playback error.
 */
AudioOutput::AudioOutput(AudioMixer& mixer, std::atomic<int>& nativeError) noexcept
    : mixer_(mixer), native_error_(nativeError) {
}

/**
 * @brief Finish base destruction after the backend has closed its device.
 */
AudioOutput::~AudioOutput() = default;

/**
 * @brief Read the latest device heartbeat from the device control thread.
 * @return Counter incremented by nonempty native submissions.
 */
unsigned AudioOutput::SubmittedBlocks() const noexcept {
    return submitted_blocks_.load(std::memory_order_relaxed);
}

/**
 * @brief Read the controller's native fault slot.
 * @return Error code, or zero if none has been published.
 */
int AudioOutput::NativeError() const noexcept {
    return native_error_.load(std::memory_order_relaxed);
}

/**
 * @brief Latch the first native error without blocking the audio callback.
 * @param code Error code reported by the native output.
 */
void AudioOutput::ReportFailure(int code) noexcept {
    int expected = 0;
    native_error_.compare_exchange_strong(expected, code, std::memory_order_relaxed);
}

/**
 * @brief Fill the device's floating-point PCM buffer.
 * @param samples Destination holding complete stereo frames.
 */
void AudioOutput::Mix(std::span<float> samples) noexcept {
    if (samples.empty()) {
        return;
    }
    if (native_error_.load(std::memory_order_relaxed) != 0 ||
        samples.size() % kAudioChannelCount != 0) {
        std::fill(samples.begin(), samples.end(), 0.0f);
        return;
    }
    mixer_.RenderDevice(samples);
}

/**
 * @brief Quantize mixer samples for devices that consume signed 16-bit PCM.
 * @param samples Destination holding complete stereo frames.
 */
void AudioOutput::Mix(std::span<std::int16_t> samples) noexcept {
    if (samples.size() % kAudioChannelCount != 0) {
        std::fill(samples.begin(), samples.end(), std::int16_t{0});
        return;
    }
    // Limit scratch storage regardless of the size of the native buffer.
    std::array<float, 512 * kAudioChannelCount> scratch;
    while (!samples.empty()) {
        // Use whole frames so each block advances the mixer by an integral frame count.
        const auto count = std::min(samples.size(), scratch.size());
        const auto block = std::span(scratch).first(count);
        Mix(block);
        std::transform(block.begin(), block.end(), samples.begin(), [](float sample) {
            // Map the negative and positive peaks to the two asymmetric PCM endpoints.
            return static_cast<std::int16_t>(sample * (sample < 0 ? 32768.0f : 32767.0f));
        });
        samples = samples.subspan(count);
    }
}

/**
 * @brief Publish a successful transfer of PCM to the native backend.
 */
void AudioOutput::ReportSubmission() noexcept {
    submitted_blocks_.fetch_add(1, std::memory_order_relaxed);
}

}  // namespace XOS::Detail
