/**
 * @file audio-output.cc
 * @brief Opens Remote I/O using the application's audio session on iOS, tvOS, and visionOS.
 */

#include "../apple/audio-unit-output.h"

namespace XOS::Detail {

/**
 * @brief Start Remote I/O using the active application audio session.
 * @param mixer Mixer kept alive while the audio unit requests samples.
 * @param nativeError Controller slot for runtime device failures.
 * @return Ownership of the running Remote I/O output.
 */
std::unique_ptr<AudioOutput> AudioOutput::Open(AudioMixer& mixer, std::atomic<int>& nativeError) {
    // Use the host application's audio session category and route.
    auto output = std::make_unique<AudioUnitOutput>(mixer, nativeError);
    output->Start(kAudioUnitSubType_RemoteIO);
    return output;
}

}  // namespace XOS::Detail
