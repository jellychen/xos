/**
 * @file audio-progress.h
 * @brief Describes one playback status snapshot or progress notification.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_PROGRESS_H
#define NXR_COMPONENTS_AUDIO_AUDIO_PROGRESS_H

#include "audio-voice-id.h"

#include <exception>
#include <functional>
#include <optional>

namespace XOS {

/**
 * @brief Playback state and track-relative time of a voice in the current mix.
 */
struct AudioProgress {
    /**
     * @brief Playback state observed when the snapshot was taken.
     */
    enum class State {
        /**
         * @brief The worker is buffering its first frames, recovering from starvation or seeking.
         */
        BUFFERING,

        /**
         * @brief The voice is advancing in the mixer.
         */
        PLAYING,

        /**
         * @brief The voice is retained and its rendered position is frozen.
         */
        PAUSED,

        /**
         * @brief The voice reached the end of its audio.
         */
        FINISHED,

        /**
         * @brief The host explicitly stopped playback.
         */
        STOPPED,

        /**
         * @brief The input worker failed to finish decoding.
         */
        FAILED
    };

    /**
     * @brief Mixer-local voice handle and current state.
     */
    AudioVoiceId voice_{};
    State        state_{State::BUFFERING};

    /**
     * @brief Playback position in seconds and track duration in seconds when known.
     */
    double                position_{};
    std::optional<double> duration_;

    /**
     * @brief The background exception when playback failed.
     */
    std::exception_ptr error_;
};

/**
 * @brief Callback invoked by the host's progress dispatch, outside the mixer lock.
 */
using AudioProgressCallback = std::function<void(const AudioProgress&)>;

}  // namespace XOS

#endif
