/**
 * @file audio-mixer.h
 * @brief Declares a stereo mixer with independent voices, buses, and offline rendering.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_MIXER_H
#define NXR_COMPONENTS_AUDIO_AUDIO_MIXER_H

#include "audio-buffer.h"
#include "audio-mixer-stats.h"
#include "audio-play-options.h"
#include "audio-voice-id.h"

#include <atomic>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace XOS {
namespace Detail {

class AudioOutput;
class AudioMixerTestAccess;
struct AudioBusGain;
struct AudioVoice;
struct AudioVoiceSlot;

}  // namespace Detail

/**
 * @brief Mixes immutable clips into interleaved stereo output.
 * @details Construct a standalone mixer for offline rendering, or use the mixer owned by
 * AudioContext for device playback. Control methods are synchronized across callers.
 */
class AudioMixer final {
public:

    /**
     * @brief Preallocate playback slots so rendering can reuse them.
     * @param maxVoices Maximum simultaneous playing or paused voices.
     * @throws std::invalid_argument If maxVoices is zero.
     */
    explicit AudioMixer(std::size_t maxVoices = 64);

    /**
     * @brief Release the mixer and any clips still owned by its playback slots.
     */
    ~AudioMixer();

    /**
     * @brief Create a gain group that stays valid for the lifetime of the mixer.
     * @param gain Linear amplitude multiplier in [0, 4].
     * @return Identifier for routing voices to this group.
     * @throws std::invalid_argument If gain is not finite or is outside its range.
     */
    [[nodiscard]] AudioBusId CreateBus(float gain = 1);

    /**
     * @brief Set the linear gain of a group of voices.
     * @param bus Mixer-local bus identifier.
     * @param gain Linear amplitude multiplier in [0, 4].
     * @return True if the bus exists and the gain is valid.
     */
    bool SetBusGain(AudioBusId bus, float gain);

    /**
     * @brief Set the gain applied to the complete mix.
     * @param gain Linear amplitude multiplier in [0, 4].
     * @return True if the gain is valid.
     */
    bool SetMasterGain(float gain);

    /**
     * @brief Start a new voice at source frame zero.
     * @param buffer Shared clip retained by the voice slot.
     * @param options Initial playback controls.
     * @return A voice identifier, or kInvalidAudioVoice if every slot is occupied.
     * @throws std::invalid_argument If the clip or playback options are invalid.
     * @throws std::overflow_error If the voice identifier space is exhausted.
     */
    [[nodiscard]] AudioVoiceId Play(
        std::shared_ptr<const AudioBuffer> buffer,
        const AudioPlayOptions&            options = {});

    /**
     * @brief Stop a voice and retire its identifier.
     * @param voice Mixer-local playback identifier.
     * @return True if the voice was playing or paused.
     */
    bool Stop(AudioVoiceId voice);

    /**
     * @brief Destroy a live or retained voice and discard its queued progress.
     * @param voice Mixer-local playback identifier.
     * @return True if a matching voice or queued notification was removed.
     * @details Requests stream cancellation without waiting for its I/O. A progress snapshot
     * already taken by an in-progress dispatch may still be delivered.
     */
    bool Destroy(AudioVoiceId voice);

    /**
     * @brief Release clips retained in completed playback slots on the calling thread.
     */
    void CollectFinished();

    /**
     * @brief Pause or resume a voice without changing its playhead.
     * @param voice Mixer-local playback identifier.
     * @param paused True to pause or false to resume.
     * @return True if the voice was playing or paused.
     */
    bool SetPaused(AudioVoiceId voice, bool paused);

    /**
     * @brief Reposition a clip or asynchronously request a stream seek.
     * @param voice Mixer-local playback identifier.
     * @param frame Track-relative frame at the mixer sample rate.
     * @return True when the voice accepted the requested frame.
     */
    bool Seek(AudioVoiceId voice, std::size_t frame);

    /**
     * @brief Read the next source frame to mix for a voice.
     * @param voice Mixer-local playback identifier.
     * @return The frame offset, or an empty value for a finished or unknown voice.
     */
    [[nodiscard]] std::optional<std::size_t> Position(AudioVoiceId voice) const;

    /**
     * @brief Read a coherent status snapshot of an active or retained voice.
     * @param voice Mixer-local playback identifier.
     * @return Playback status while the matching slot is retained.
     */
    [[nodiscard]] std::optional<AudioProgress> VoiceStatus(AudioVoiceId voice) const;

    /**
     * @brief Check whether asynchronous playback reported an error.
     * @param voice Mixer-local playback identifier.
     * @return The worker's exception, if any, until the finished slot is collected or reused.
     */
    [[nodiscard]] std::exception_ptr VoiceError(AudioVoiceId voice) const;

    /**
     * @brief Change one voice's linear gain.
     * @param voice Mixer-local playback identifier.
     * @param gain Linear amplitude multiplier in [0, 4].
     * @return True if the voice exists and the gain is valid.
     */
    bool SetVoiceGain(AudioVoiceId voice, float gain);

    /**
     * @brief Change one voice's stereo balance.
     * @param voice Mixer-local playback identifier.
     * @param pan Stereo balance in [-1, 1], from left through center to right.
     * @return True if the voice exists and the balance is valid.
     */
    bool SetVoicePan(AudioVoiceId voice, float pan);

    /**
     * @brief Render the next block into a caller-owned interleaved stereo span.
     * @param samples Destination at 48 kHz with two samples per frame.
     * @pre The device output for this mixer is stopped.
     * @throws std::invalid_argument If the destination contains a partial frame.
     */
    void Render(std::span<float> samples);

    /**
     * @brief Deliver current progress snapshots outside the mixer lock.
     * @details Call on the host thread. Terminals from reused slots are retained up to
     * the configured voice capacity until the next dispatch.
     */
    void DispatchProgress();

    /**
     * @brief Read cumulative device and buffering counters without taking the mixer lock.
     * @return Approximate snapshot usable while audio is playing.
     */
    [[nodiscard]] AudioMixerStats Stats() const noexcept;

private:

    friend class Detail::AudioOutput;
    friend class Detail::AudioMixerTestAccess;
    friend class AudioContext;

    /**
     * @brief Activate a prepared voice or return zero when all slots are occupied.
     * @param voice Prepared playback state, including exactly one source.
     * @return Mixer-local playback identifier or the invalid sentinel.
     */
    [[nodiscard]] AudioVoiceId AddVoice(Detail::AudioVoice voice);

    /**
     * @brief Find a live voice while the control lock is held.
     * @param voice Mixer-local playback identifier.
     * @return A candidate slot. Verify its identifier while holding its slot lock.
     */
    [[nodiscard]] Detail::AudioVoiceSlot* FindVoice(AudioVoiceId voice) noexcept;

    /**
     * @brief Find a live voice while the control lock is held.
     * @param voice Mixer-local playback identifier.
     * @return A read-only slot under the same lock, or nullptr for a stale identifier.
     */
    [[nodiscard]] const Detail::AudioVoiceSlot* FindVoice(AudioVoiceId voice) const noexcept;

    /**
     * @brief Update one live voice with its slot locked and identifier verified.
     * @tparam Update Internal operation returning whether the change was accepted.
     * @param voice Mixer-local playback identifier.
     * @param update Operation invoked only if the identifier is still active.
     * @return True if the voice was found and the operation succeeded.
     */
    template <typename Update>
    bool UpdateVoice(AudioVoiceId voice, Update update);

    /**
     * @brief Render a device block without waiting for a concurrent control operation.
     * @param samples Destination containing complete interleaved stereo frames.
     */
    void RenderDevice(std::span<float> samples) noexcept;

    /**
     * @brief Add voices to a zero-initialized destination and apply master gain and clipping.
     * @param samples Destination containing complete interleaved stereo frames.
     * @param realtime Skip a contended slot instead of waiting on the device thread.
     * @pre The render lock is held.
     */
    void Mix(std::span<float> samples, bool realtime);

    /**
     * @brief Serializes the control API. When both locks are needed, take this before a slot lock.
     */
    mutable std::mutex mutex_;

    /**
     * @brief Serialize complete render calls independently of host controls.
     */
    std::mutex render_mutex_;

    /**
     * @brief Block sequence used for bus gain latching, written only during rendering.
     */
    std::uint64_t render_block_{};

    /**
     * @brief Real-time counters updated without acquiring a diagnostics lock.
     */
    std::atomic<std::uint32_t> device_blocks_{};
    std::atomic<std::uint32_t> contended_blocks_{};
    std::atomic<std::uint32_t> stream_underruns_{};

    /**
     * @brief Stable bus gains and one master gain read by the render path.
     */
    std::vector<std::unique_ptr<Detail::AudioBusGain>> bus_gains_;
    std::atomic<float>                                 master_gain_{1};

    /**
     * @brief Fixed playback slots. Finished clips are reclaimed by control calls.
     */
    std::vector<Detail::AudioVoiceSlot> voices_;

    /**
     * @brief Bounded terminal callbacks detached from slots that have already been reused.
     */
    std::vector<std::pair<std::shared_ptr<const AudioProgressCallback>, AudioProgress>>
        completed_progress_;

    /**
     * @brief Next playback identifier, independent of slot reuse.
     */
    AudioVoiceId next_voice_{1};
};

}  // namespace XOS

#endif
