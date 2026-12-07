/**
 * @file audio-play-options.h
 * @brief Declares the initial controls for a new playback instance.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_PLAY_OPTIONS_H
#define NXR_COMPONENTS_AUDIO_AUDIO_PLAY_OPTIONS_H

#include "audio-bus-id.h"
#include "audio-progress.h"

namespace XOS {

/**
 * @brief Sets voice gain, stereo balance, loop behavior, pause state, and bus routing.
 */
struct AudioPlayOptions {
    /**
     * @brief Destination bus created by the same mixer.
     */
    AudioBusId bus_{kDefaultAudioBus};

    /**
     * @brief Linear amplitude multiplier in [0, 4], with unity at 1.
     */
    float gain_{1};

    /**
     * @brief Stereo balance in [-1, 1], from left through center to right.
     */
    float pan_{0};

    /**
     * @brief Whether the voice should restart at frame zero when it reaches the end.
     */
    bool loop_{false};

    /**
     * @brief Optional snapshot callback dispatched by AudioContext::DispatchProgress().
     */
    AudioProgressCallback on_progress_;

    /**
     * @brief Buffer this voice without mixing it until the host resumes it.
     */
    bool start_paused_{false};
};

}  // namespace XOS

#endif
