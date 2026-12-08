/**
 * @file audio-output.h
 * @brief Declares the device boundary used by the shared mixer.
 */

#ifndef NXR_COMPONENTS_AUDIO_PLATFORM_AUDIO_OUTPUT_H
#define NXR_COMPONENTS_AUDIO_PLATFORM_AUDIO_OUTPUT_H

#include <atomic>
#include <cstdint>
#include <memory>
#include <span>

namespace XOS {

class AudioMixer;

namespace Detail {

/**
 * @brief Base for a running native audio device that borrows a mixer.
 * @details Each backend stops and joins its processing before its destructor returns.
 */
class AudioOutput {
public:

    /**
     * @brief Open and start the build target's default audio device.
     * @param mixer Mixer that outlives the device.
     * @param nativeError Destination for runtime faults until the device is closed.
     * @return Ownership of the running device.
     * @throws std::runtime_error If the device or its mixer format is not supported.
     */
    [[nodiscard]] static std::unique_ptr<AudioOutput> Open(
        AudioMixer&       mixer,
        std::atomic<int>& nativeError);

    /**
     * @brief Release the native device and its audio callbacks.
     */
    virtual ~AudioOutput();

    /**
     * @brief Observe playback progress without invoking a platform API.
     * @return Number of nonempty native submissions, wrapping at the counter limit.
     */
    [[nodiscard]] unsigned SubmittedBlocks() const noexcept;

    /**
     * @brief Inspect the active backend for a playback fault on the device control thread.
     * @return Native error code, or zero while the device is healthy.
     */
    [[nodiscard]] virtual int NativeError() const noexcept;

protected:

    /**
     * @brief Borrow the mixer for the life of the native device.
     * @param mixer Mixer that outlives this output.
     * @param nativeError Slot shared with the device controller.
     */
    AudioOutput(AudioMixer& mixer, std::atomic<int>& nativeError) noexcept;

    /**
     * @brief Publish the first runtime fault from a native worker or audio callback.
     * @param code Nonzero native error code.
     */
    void ReportFailure(int code) noexcept;

    /**
     * @brief Mix floating-point samples without recording a device submission.
     * @param samples Destination holding two samples per frame at 48 kHz.
     */
    void Mix(std::span<float> samples) noexcept;

    /**
     * @brief Mix and convert samples to signed 16-bit PCM.
     * @param samples Destination holding two samples per frame at 48 kHz.
     */
    void Mix(std::span<std::int16_t> samples) noexcept;

    /**
     * @brief Record progress after filling a driver buffer or writing nonzero PCM to the device.
     */
    void ReportSubmission() noexcept;

private:

    /**
     * @brief Source of mixed stereo PCM, valid while the device is active.
     */
    AudioMixer& mixer_;

    /**
     * @brief Heartbeat published by the native submission path for device stall detection.
     */
    std::atomic<unsigned> submitted_blocks_{0};

    /**
     * @brief Controller status slot that outlives this output and its callbacks.
     */
    std::atomic<int>& native_error_;
};

}  // namespace Detail
}  // namespace XOS

#endif
