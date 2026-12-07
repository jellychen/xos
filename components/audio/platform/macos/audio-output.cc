/**
 * @file audio-output.cc
 * @brief Opens the macOS system default output Audio Unit.
 */

#include "../apple/audio-unit-output.h"

namespace XOS::Detail {

/**
 * @brief Start playback using the current macOS default output device.
 * @param mixer Mixer kept alive while the audio unit requests samples.
 * @param nativeError Controller slot for runtime device failures.
 * @return Ownership of the running macOS output.
 */
std::unique_ptr<AudioOutput> AudioOutput::Open(AudioMixer& mixer, std::atomic<int>& nativeError) {
    // DefaultOutput follows the system's selected output route.
    auto output = std::make_unique<AudioUnitOutput>(mixer, nativeError);
    output->Start(kAudioUnitSubType_DefaultOutput);
    return output;
}

}  // namespace XOS::Detail
