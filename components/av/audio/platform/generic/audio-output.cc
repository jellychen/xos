/**
 * @file audio-output.cc
 * @brief Reports that the current build target only supports offline mixing.
 */

#include "../audio-output.h"
#include "../../unsupported/error.h"

#if !defined(NXR_AUDIO_BSD_BACKEND) || (!defined(__FreeBSD__) && !defined(__DragonFly__) && \
                                        !defined(__NetBSD__) && !defined(__OpenBSD__))

namespace XOS::Detail {

/**
 * @brief Report the absence of a native audio device implementation.
 * @param mixer Mixer that would supply playback samples.
 * @param nativeError Controller slot for runtime device failures.
 * @return A device on supported platforms.
 * @throws std::system_error Reports operation_not_supported on this backend.
 */
std::unique_ptr<AudioOutput> AudioOutput::Open(AudioMixer& mixer, std::atomic<int>& nativeError) {
    (void)mixer;
    (void)nativeError;
    throw UnsupportedAudio();
}

}  // namespace XOS::Detail

#endif
