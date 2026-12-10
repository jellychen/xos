/**
 * @file audio-voice-slot.h
 * @brief Synchronizes the control thread with the render path for a single voice.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_VOICE_SLOT_H
#define NXR_COMPONENTS_AUDIO_AUDIO_VOICE_SLOT_H

#include "audio-voice.h"

#include <atomic>
#include <mutex>

namespace XOS::Detail {

/**
 * @brief Fixed mixer slot whose owners are reclaimed by control calls.
 */
struct AudioVoiceSlot {
    /**
     * @brief Retire the current identifier and retain it for progress and error queries.
     * @pre The caller holds mutex_ and the slot has an active identifier.
     */
    void Finish() noexcept {
        voice_.finished_id_ = id_.exchange(kInvalidAudioVoice, std::memory_order_relaxed);
    }

    /**
     * @brief Publish an optional active identifier so rendering can skip unused slots.
     */
    std::atomic<AudioVoiceId> id_{kInvalidAudioVoice};

    /**
     * @brief Guard the voice and revalidate its identifier after taking the lock.
     */
    mutable std::mutex mutex_;
    AudioVoice         voice_;
};

}  // namespace XOS::Detail

#endif
