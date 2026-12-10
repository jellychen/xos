/**
 * @file audio-unit-output.h
 * @brief Declares shared Audio Unit playback for macOS and iOS.
 */

#ifndef NXR_COMPONENTS_AUDIO_PLATFORM_APPLE_AUDIO_UNIT_OUTPUT_H
#define NXR_COMPONENTS_AUDIO_PLATFORM_APPLE_AUDIO_UNIT_OUTPUT_H

#include "../audio-output.h"

#include <AudioToolbox/AudioToolbox.h>

namespace XOS::Detail {

/**
 * @brief Feeds the mixer into a native Apple output audio unit.
 */
class AudioUnitOutput final : public AudioOutput {
public:

    /**
     * @brief Prepare an owner for the native output unit.
     * @param mixer Mixer kept alive by the audio context.
     * @param nativeError Controller slot for runtime device failures.
     */
    AudioUnitOutput(AudioMixer& mixer, std::atomic<int>& nativeError) noexcept;

    /**
     * @brief Stop the render thread and release the unit.
     */
    ~AudioUnitOutput() override;

    /**
     * @brief Instantiate, configure, and start the requested Apple output unit.
     * @param subtype Output unit subtype appropriate to the current target.
     */
    void Start(OSType subtype);

private:

    /**
     * @brief Record and propagate a failed Audio Unit operation.
     * @param status Returned Apple status.
     * @throws std::runtime_error If the Audio Unit call returned an error.
     */
    void CheckOutputStatus(OSStatus status);

    /**
     * @brief Supply interleaved stereo samples to the output unit.
     * @param state Borrowed AudioUnitOutput owning the unit.
     * @param flags Render flags managed by the audio unit.
     * @param time Timestamp of the render request.
     * @param bus Requested element.
     * @param frames Number of stereo frames requested.
     * @param buffers Unit-owned interleaved destination buffer.
     * @return noErr on success or an Audio Unit parameter error.
     */
    static OSStatus RenderCallback(
        void*                       state,
        AudioUnitRenderActionFlags* flags,
        const AudioTimeStamp*       time,
        UInt32                      bus,
        UInt32                      frames,
        AudioBufferList*            buffers) noexcept;

    /**
     * @brief Unit owned until native callbacks have been stopped.
     */
    AudioUnit unit_{nullptr};
};

}  // namespace XOS::Detail

#endif
