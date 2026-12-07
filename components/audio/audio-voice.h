/**
 * @file audio-voice.h
 * @brief Defines playback state owned by one slot in the mixer.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_VOICE_H
#define NXR_COMPONENTS_AUDIO_AUDIO_VOICE_H

#include "audio-buffer.h"
#include "audio-play-options.h"
#include "audio-voice-id.h"

namespace XOS::Detail {

class AudioStream;
struct AudioBusGain;

/**
 * @brief Holds a clip and controls until the mixer retires and reuses its slot.
 */
struct AudioVoice {
    /**
     * @brief Last finished identifier, retained until this slot is reclaimed.
     */
    AudioVoiceId finished_id_{};

    /**
     * @brief Clip retained until a control call reclaims the slot.
     */
    std::shared_ptr<const AudioBuffer> buffer_;

    /**
     * @brief Streaming producer for asynchronous playback, when there is no decoded clip.
     */
    std::shared_ptr<AudioStream> stream_;

    /**
     * @brief Current routing, gain, balance, and looping settings.
     */
    AudioPlayOptions options_;

    /**
     * @brief Stable gain owned by the voice's mixer bus.
     */
    AudioBusGain* bus_gain_{};

    /**
     * @brief Next source frame to mix.
     */
    std::size_t frame_{};

    /**
     * @brief Optional host callback and cached clip duration in seconds.
     */
    std::shared_ptr<const AudioProgressCallback> progress_;
    double                                       clip_duration_{-1};

    /**
     * @brief Pause state and whether the voice was explicitly stopped.
     */
    bool paused_{false};
    bool stopped_{false};
};

}  // namespace XOS::Detail

#endif
