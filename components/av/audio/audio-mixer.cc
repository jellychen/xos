/**
 * @file audio-mixer.cc
 * @brief Mixes voices and advances their playheads without allocating on the device thread.
 */

#include "audio-mixer.h"
#include "audio-bus-gain.h"
#include "audio-stream.h"
#include "audio-voice-slot.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace XOS {
namespace {

/**
 * @brief Check the supported range for linear gain.
 * @param gain Requested amplitude multiplier.
 * @return True for a finite gain in [0, 4].
 */
bool IsGainValid(float gain) noexcept {
    return gain >= 0 && gain <= 4;
}

/**
 * @brief Check the supported range for stereo balance.
 * @param pan Requested left-to-right balance.
 * @return True for a finite balance in [-1, 1].
 */
bool IsPanValid(float pan) noexcept {
    return pan >= -1 && pan <= 1;
}

/**
 * @brief Read one progress record while its mixer slot is held by the caller.
 * @param slot Active or terminal voice to read.
 * @param workerFinished Whether a polling caller observed a terminal stream before retirement.
 * @return Snapshot suitable for delivery outside the mixer.
 */
AudioProgress DescribeVoice(const Detail::AudioVoiceSlot& slot, bool workerFinished = false) {
    using State          = AudioProgress::State;
    const auto& voice    = slot.voice_;
    const auto  active   = slot.id_.load(std::memory_order_relaxed);
    const auto  terminal = active == kInvalidAudioVoice || workerFinished;
    const auto  id       = active == kInvalidAudioVoice ? voice.finished_id_ : active;
    const auto  duration = voice.stream_ ? voice.stream_->Duration() : voice.clip_duration_;
    const auto  error = terminal && voice.stream_ ? voice.stream_->Error() : std::exception_ptr{};
    auto        state = State::PLAYING;
    if (terminal) {
        const bool stopped = voice.stopped_ || (voice.stream_ && voice.stream_->IsCancelled());
        state              = stopped ? State::STOPPED : (error ? State::FAILED : State::FINISHED);
    } else if (voice.paused_) {
        state = State::PAUSED;
    } else if (voice.stream_ && voice.stream_->IsBuffering()) {
        state = State::BUFFERING;
    }
    return {
        id,
        state,
        static_cast<double>(voice.frame_) / kAudioSampleRate,
        duration >= 0 ? std::optional<double>(duration) : std::nullopt,
        error};
}

/**
 * @brief Retire a stream whose worker has exited and whose output can be released.
 * @param slot Locked mixer slot.
 */
void FinishStream(Detail::AudioVoiceSlot& slot) noexcept {
    if (slot.id_.load(std::memory_order_relaxed) != kInvalidAudioVoice && slot.voice_.stream_ &&
        slot.voice_.stream_->IsFinished()) {
        slot.Finish();
    }
}

}  // namespace

/**
 * @brief Reserve a fixed number of playback slots for the life of the mixer.
 * @param maxVoices Maximum simultaneous playing or paused voices.
 * @throws std::invalid_argument If maxVoices is zero.
 */
AudioMixer::AudioMixer(std::size_t maxVoices) : voices_(maxVoices) {
    if (maxVoices == 0) {
        throw std::invalid_argument("Audio mixer requires at least one voice slot");
    }
    bus_gains_.push_back(std::make_unique<Detail::AudioBusGain>(1.0f));
    completed_progress_.reserve(maxVoices);
}

/**
 * @brief Release remaining clips and voice slots on the calling thread.
 */
AudioMixer::~AudioMixer() {
    // Signal all pending streams before any one of their workers is joined.
    for (auto& slot : voices_) {
        if (slot.voice_.stream_) {
            slot.voice_.stream_->RequestStop();
        }
    }
}

/**
 * @brief Register a new gain group and assign it the next bus identifier.
 * @param gain Initial linear amplitude multiplier in [0, 4].
 * @return The new mixer-local bus identifier.
 * @throws std::invalid_argument If gain is invalid.
 */
AudioBusId AudioMixer::CreateBus(float gain) {
    if (!IsGainValid(gain)) {
        throw std::invalid_argument("Invalid audio bus gain");
    }

    // Existing voices retain pointers to the allocated bus gains when the table grows.
    auto                  bus = std::make_unique<Detail::AudioBusGain>(gain);
    const std::lock_guard lock(mutex_);
    bus_gains_.push_back(std::move(bus));
    return bus_gains_.size() - 1;
}

/**
 * @brief Change a group's contribution to the mix.
 * @param bus Mixer-local bus identifier.
 * @param gain Linear amplitude multiplier in [0, 4].
 * @return True if the bus exists and the gain was applied.
 */
bool AudioMixer::SetBusGain(AudioBusId bus, float gain) {
    // Serialize lookup with bus creation. Rendering reads only the stable gain.
    const std::lock_guard lock(mutex_);
    if (bus >= bus_gains_.size() || !IsGainValid(gain)) {
        return false;
    }
    bus_gains_[bus]->pending_.store(gain, std::memory_order_relaxed);
    return true;
}

/**
 * @brief Change the multiplier applied to the complete mix.
 * @param gain Linear amplitude multiplier in [0, 4].
 * @return True if the gain was applied.
 */
bool AudioMixer::SetMasterGain(float gain) {
    if (!IsGainValid(gain)) {
        return false;
    }

    // Apply the new gain at a block boundary.
    master_gain_.store(gain, std::memory_order_relaxed);
    return true;
}

/**
 * @brief Activate a free voice slot and take ownership of its clip.
 * @param buffer Shared clip to retain.
 * @param options Initial gain, balance, routing, and looping.
 * @return A new voice identifier, or zero if playback slots are exhausted.
 * @throws std::invalid_argument If the clip or controls are invalid.
 * @throws std::overflow_error If the voice identifier space is exhausted.
 */
AudioVoiceId AudioMixer::Play(
    std::shared_ptr<const AudioBuffer> buffer,
    const AudioPlayOptions&            options) {
    if (!buffer) {
        throw std::invalid_argument("No audio clip was supplied");
    }
    Detail::AudioVoice voice;
    voice.buffer_        = std::move(buffer);
    voice.options_       = options;
    voice.clip_duration_ = voice.buffer_->Duration();
    return AddVoice(std::move(voice));
}

/**
 * @brief Assign a clip or worker-backed stream to the first available playback slot.
 * @param voice Prepared playback source and options.
 * @return A voice identifier, or zero if all slots are occupied or shutting down.
 */
AudioVoiceId AudioMixer::AddVoice(Detail::AudioVoice voice) {
    if (!IsGainValid(voice.options_.gain_) || !IsPanValid(voice.options_.pan_)) {
        throw std::invalid_argument("Invalid audio clip or playback options");
    }

    if (voice.options_.on_progress_) {
        voice.progress_ =
            std::make_shared<const AudioProgressCallback>(std::move(voice.options_.on_progress_));
    }
    voice.paused_ = voice.options_.start_paused_;

    // Reserve the slot under the lock. Construct the native thread after releasing it.
    Detail::AudioVoice                                                     retired;
    std::pair<std::shared_ptr<const AudioProgressCallback>, AudioProgress> discarded;
    const auto                                                             stream   = voice.stream_;
    Detail::AudioVoiceSlot*                                                assigned = nullptr;
    AudioVoiceId                                                           id = kInvalidAudioVoice;
    {
        const std::lock_guard lock(mutex_);
        if (voice.options_.bus_ >= bus_gains_.size()) {
            throw std::invalid_argument("Unknown audio bus");
        }
        if (next_voice_ == kInvalidAudioVoice) {
            throw std::overflow_error("Audio voice identifiers exhausted");
        }
        voice.bus_gain_   = bus_gains_[voice.options_.bus_].get();
        const auto assign = [&](Detail::AudioVoiceSlot& slot) {
            const std::lock_guard slotLock(slot.mutex_);
            FinishStream(slot);
            auto& previous = slot.voice_;
            if (slot.id_.load(std::memory_order_relaxed) != kInvalidAudioVoice ||
                (previous.stream_ && !previous.stream_->WorkerDone())) {
                return false;
            }
            // Keep the final observation when the control thread reuses a completed slot.
            if (previous.progress_) {
                if (completed_progress_.size() == voices_.size()) {
                    discarded = std::move(completed_progress_.front());
                    completed_progress_.erase(completed_progress_.begin());
                }
                completed_progress_.emplace_back(previous.progress_, DescribeVoice(slot));
            }
            id       = next_voice_++;
            retired  = std::move(previous);
            previous = std::move(voice);
            slot.id_.store(id, std::memory_order_relaxed);
            assigned = &slot;
            return true;
        };
        // Prefer unused slots before visiting any live voice on the device thread.
        for (auto& slot : voices_) {
            if (slot.id_.load(std::memory_order_relaxed) == kInvalidAudioVoice && assign(slot)) {
                break;
            }
        }
        if (!assigned) {
            // A failed or cancelled stream can finish while no output device is running.
            for (auto& slot : voices_) {
                if (assign(slot)) {
                    break;
                }
            }
        }
    }
    if (assigned && stream) {
        try {
            stream->Start();
        } catch (...) {
            Detail::AudioVoice    failed;
            const std::lock_guard lock(mutex_);
            const std::lock_guard slotLock(assigned->mutex_);
            assigned->id_.store(kInvalidAudioVoice, std::memory_order_relaxed);
            failed = std::exchange(assigned->voice_, {});
            throw;
        }
    }
    return id;
}

/**
 * @brief Retire a live voice and move its clip out of the protected slot.
 * @param voice Mixer-local playback identifier.
 * @return True if the voice was present.
 */
bool AudioMixer::Stop(AudioVoiceId voice) {
    // Retire playback immediately, preserving a cancelled stream until its I/O is done.
    std::shared_ptr<const AudioBuffer>   retired;
    std::shared_ptr<Detail::AudioStream> stream;
    const auto stopped = UpdateVoice(voice, [&](Detail::AudioVoiceSlot& slot) {
        retired              = std::move(slot.voice_.buffer_);
        stream               = slot.voice_.stream_;
        slot.voice_.stopped_ = true;
        slot.Finish();
        return true;
    });
    if (stream) {
        stream->RequestStop();
    }
    return stopped;
}

/**
 * @brief Remove a voice's playback state and cancel pending input outside the mixer locks.
 * @param voice Mixer-local playback identifier.
 * @return True if the voice or its queued completion was still retained.
 */
bool AudioMixer::Destroy(AudioVoiceId voice) {
    if (voice == kInvalidAudioVoice) {
        return false;
    }

    // Release clip and callback owners outside the locks, including any captured application data.
    Detail::AudioVoice                        retired;
    decltype(completed_progress_)::value_type discarded;
    bool                                      removed = false;
    {
        const std::lock_guard lock(mutex_);
        for (auto& slot : voices_) {
            const auto active = slot.id_.load(std::memory_order_relaxed);
            if (active != kInvalidAudioVoice && active != voice) {
                continue;
            }
            const std::lock_guard slotLock(slot.mutex_);
            if (slot.id_.load(std::memory_order_relaxed) != voice &&
                slot.voice_.finished_id_ != voice) {
                continue;
            }
            slot.id_.store(kInvalidAudioVoice, std::memory_order_relaxed);
            retired = std::exchange(slot.voice_, {});
            if (retired.stream_ && !retired.stream_->WorkerDone()) {
                // Keep unfinished workers in the fixed voice pool until they can be reclaimed.
                slot.voice_.stream_ = retired.stream_;
            }
            removed = true;
            break;
        }

        const auto pending = std::find_if(
            completed_progress_.begin(), completed_progress_.end(), [voice](const auto& entry) {
                return entry.second.voice_ == voice;
            });
        if (pending != completed_progress_.end()) {
            discarded = std::move(*pending);
            completed_progress_.erase(pending);
            removed = true;
        }
    }

    if (retired.stream_) {
        retired.stream_->RequestStop();
    }
    return removed;
}

/**
 * @brief Release completed clips without performing destruction in the device callback.
 */
void AudioMixer::CollectFinished() {
    // Collect owners under the lock and release them after the lock is dropped.
    std::vector<Detail::AudioVoice> retired;
    retired.reserve(voices_.size());
    const std::lock_guard lock(mutex_);
    for (auto& slot : voices_) {
        const std::lock_guard slotLock(slot.mutex_);
        FinishStream(slot);
        auto& voice = slot.voice_;
        if (slot.id_.load(std::memory_order_relaxed) == kInvalidAudioVoice && !voice.progress_ &&
            (voice.buffer_ || (voice.stream_ && voice.stream_->WorkerDone()))) {
            retired.push_back(std::exchange(voice, {}));
        }
    }
}

/**
 * @brief Pause or resume rendering of a single voice.
 * @param voice Mixer-local playback identifier.
 * @param paused Whether rendering should skip this voice.
 * @return True if the voice was present.
 */
bool AudioMixer::SetPaused(AudioVoiceId voice, bool paused) {
    // A block sees either the old or the new pause state.
    return UpdateVoice(voice, [paused](Detail::AudioVoiceSlot& slot) {
        slot.voice_.paused_ = paused;
        return true;
    });
}

/**
 * @brief Change the source position used on the next render.
 * @param voice Mixer-local playback identifier.
 * @param frame Offset in source frames from the beginning of the clip.
 * @return True if the voice exists and frame is inside the clip.
 */
bool AudioMixer::Seek(AudioVoiceId voice, std::size_t frame) {
    // Check the offset while the same clip is still assigned to this voice.
    return UpdateVoice(voice, [frame](Detail::AudioVoiceSlot& slot) {
        auto& source = slot.voice_;
        if (source.stream_ ? !source.stream_->RequestSeek(frame)
                           : frame >= source.buffer_->FrameCount()) {
            return false;
        }
        source.frame_ = frame;
        return true;
    });
}

/**
 * @brief Copy progress data while protected and invoke application code after unlocking.
 */
void AudioMixer::DispatchProgress() {
    // Retain callback owners without invoking user-defined copy or destruction under the lock.
    std::vector<std::pair<std::shared_ptr<const AudioProgressCallback>, AudioProgress>> snapshots;
    snapshots.reserve(2 * voices_.size());
    {
        const std::lock_guard lock(mutex_);
        for (auto& pending : completed_progress_) {
            snapshots.push_back(std::move(pending));
        }
        completed_progress_.clear();
        for (auto& slot : voices_) {
            const std::lock_guard slotLock(slot.mutex_);
            FinishStream(slot);
            auto& voice = slot.voice_;
            if (!voice.progress_) {
                continue;
            }
            snapshots.emplace_back(voice.progress_, DescribeVoice(slot));
            if (slot.id_.load(std::memory_order_relaxed) == kInvalidAudioVoice) {
                voice.progress_.reset();
            }
        }
    }

    // One failing handler should not prevent delivery of other voices' terminal observations.
    std::exception_ptr failure;
    for (const auto& [callback, progress] : snapshots) {
        try {
            (*callback)(progress);
        } catch (...) {
            if (!failure) {
                failure = std::current_exception();
            }
        }
    }
    if (failure) {
        std::rethrow_exception(failure);
    }
}

/**
 * @brief Read the per-voice playhead under the control lock.
 * @param voice Mixer-local playback identifier.
 * @return The next source frame if the voice is still playing or paused.
 */
std::optional<std::size_t> AudioMixer::Position(AudioVoiceId voice) const {
    // The slot and its playhead are read together so reused slots cannot leak state.
    const std::lock_guard lock(mutex_);
    const auto* const     slot = FindVoice(voice);
    if (!slot) {
        return std::nullopt;
    }
    const std::lock_guard slotLock(slot->mutex_);
    if (slot->id_.load(std::memory_order_relaxed) != voice ||
        (slot->voice_.stream_ && slot->voice_.stream_->IsFinished())) {
        return std::nullopt;
    }
    return slot->voice_.frame_;
}

/**
 * @brief Read playback state without advancing the mixer or dispatching a callback.
 * @param voice Mixer-local playback identifier.
 * @return Snapshot until the matching slot is collected or reused.
 */
std::optional<AudioProgress> AudioMixer::VoiceStatus(AudioVoiceId voice) const {
    if (voice == kInvalidAudioVoice) {
        return std::nullopt;
    }
    const std::lock_guard lock(mutex_);
    for (const auto& slot : voices_) {
        const auto active = slot.id_.load(std::memory_order_relaxed);
        if (active != kInvalidAudioVoice && active != voice) {
            continue;
        }
        const std::lock_guard slotLock(slot.mutex_);
        if (slot.id_.load(std::memory_order_relaxed) == voice ||
            slot.voice_.finished_id_ == voice) {
            const bool workerFinished = slot.voice_.stream_ && slot.voice_.stream_->IsFinished();
            return DescribeVoice(slot, workerFinished);
        }
    }
    return std::nullopt;
}

/**
 * @brief Find an active or retained streaming voice and read its worker error.
 * @param voice Mixer-local playback identifier.
 * @return The stream's terminal error, if one is available.
 */
std::exception_ptr AudioMixer::VoiceError(AudioVoiceId voice) const {
    const auto status = VoiceStatus(voice);
    return status ? status->error_ : std::exception_ptr{};
}

/**
 * @brief Change the amplitude of a voice beginning with the next mix.
 * @param voice Mixer-local playback identifier.
 * @param gain Linear amplitude multiplier in [0, 4].
 * @return True if the voice exists and the gain was applied.
 */
bool AudioMixer::SetVoiceGain(AudioVoiceId voice, float gain) {
    if (!IsGainValid(gain)) {
        return false;
    }
    return UpdateVoice(voice, [gain](Detail::AudioVoiceSlot& slot) {
        slot.voice_.options_.gain_ = gain;
        return true;
    });
}

/**
 * @brief Change the left-to-right balance of a voice beginning with the next mix.
 * @param voice Mixer-local playback identifier.
 * @param pan Stereo balance in [-1, 1].
 * @return True if the voice exists and the balance was applied.
 */
bool AudioMixer::SetVoicePan(AudioVoiceId voice, float pan) {
    if (!IsPanValid(pan)) {
        return false;
    }
    return UpdateVoice(voice, [pan](Detail::AudioVoiceSlot& slot) {
        slot.voice_.options_.pan_ = pan;
        return true;
    });
}

/**
 * @brief Render a complete block while holding consistent mixer state.
 * @param samples Destination containing two float samples per frame at 48 kHz.
 * @throws std::invalid_argument If samples contains a partial frame.
 */
void AudioMixer::Render(std::span<float> samples) {
    if (samples.size() % kAudioChannelCount != 0) {
        throw std::invalid_argument("Audio render requires complete stereo frames");
    }
    if (samples.empty()) {
        return;
    }
    std::fill(samples.begin(), samples.end(), 0);

    // Offline callers can wait for the lock to ensure every frame is rendered.
    const std::lock_guard lock(render_mutex_);
    Mix(samples, false);
}

/**
 * @brief Look up a writable voice slot while the control lock is held.
 * @param voice Mixer-local playback identifier.
 * @return The matching slot, or nullptr if it no longer exists.
 */
Detail::AudioVoiceSlot* AudioMixer::FindVoice(AudioVoiceId voice) noexcept {
    return const_cast<Detail::AudioVoiceSlot*>(std::as_const(*this).FindVoice(voice));
}

/**
 * @brief Look up a read-only voice slot while the control lock is held.
 * @param voice Mixer-local playback identifier.
 * @return The matching slot, or nullptr if it no longer exists.
 */
const Detail::AudioVoiceSlot* AudioMixer::FindVoice(AudioVoiceId voice) const noexcept {
    // Zero marks free slots and is never a valid handle.
    if (voice == kInvalidAudioVoice) {
        return nullptr;
    }

    // Search the fixed slots because identifiers change whenever a slot is reused.
    for (const auto& slot : voices_) {
        if (slot.id_.load(std::memory_order_relaxed) == voice) {
            return &slot;
        }
    }
    return nullptr;
}

/**
 * @brief Find and update the current voice without racing its retirement by a render call.
 * @tparam Update Internal operation that returns whether its change was accepted.
 * @param voice Mixer-local playback identifier.
 * @param update Callback invoked with both control and slot locks held.
 * @return True if the voice remains active and the update succeeded.
 */
template <typename Update>
bool AudioMixer::UpdateVoice(AudioVoiceId voice, Update update) {
    const std::lock_guard lock(mutex_);
    auto* const           slot = FindVoice(voice);
    if (!slot) {
        return false;
    }
    const std::lock_guard slotLock(slot->mutex_);
    FinishStream(*slot);
    return slot->id_.load(std::memory_order_relaxed) == voice && update(*slot);
}

/**
 * @brief Fill one native output block without waiting on control operations.
 * @param samples Destination containing complete stereo frames.
 */
void AudioMixer::RenderDevice(std::span<float> samples) noexcept {
    std::fill(samples.begin(), samples.end(), 0);
    device_blocks_.fetch_add(1, std::memory_order_relaxed);

    // Guard against overlapping render calls without blocking the device.
    const std::unique_lock lock(render_mutex_, std::try_to_lock);
    if (lock.owns_lock()) {
        Mix(samples, true);
    } else {
        contended_blocks_.fetch_add(1, std::memory_order_relaxed);
    }
}

/**
 * @brief Read cumulative mixer counters while the device may still be advancing them.
 * @return Independent snapshots of the native render, contention and underrun counters.
 */
AudioMixerStats AudioMixer::Stats() const noexcept {
    return {
        device_blocks_.load(std::memory_order_relaxed),
        contended_blocks_.load(std::memory_order_relaxed),
        stream_underruns_.load(std::memory_order_relaxed)};
}

/**
 * @brief Sum playing voices and clamp the final signal to the device range.
 * @param samples Zero-initialized destination at the mixer format.
 * @param realtime Whether a voice is skipped if a control call holds its slot.
 */
void AudioMixer::Mix(std::span<float> samples, bool realtime) {
    // The destination and all clips are framed in the shared interleaved format.
    const std::size_t frames     = samples.size() / kAudioChannelCount;
    const auto        masterGain = master_gain_.load(std::memory_order_relaxed);
    const auto        block      = ++render_block_;
    std::uint32_t     underruns  = 0;
    bool              contended  = false;
    for (auto& slot : voices_) {
        if (slot.id_.load(std::memory_order_relaxed) == kInvalidAudioVoice) {
            continue;
        }
        // Each voice has a separate lock so a host edit cannot mute the entire device block.
        std::unique_lock slotLock(slot.mutex_, std::defer_lock);
        if (realtime) {
            if (!slotLock.try_lock()) {
                contended = true;
                continue;
            }
        } else {
            slotLock.lock();
        }
        if (slot.id_.load(std::memory_order_relaxed) == kInvalidAudioVoice) {
            continue;
        }
        auto& voice = slot.voice_;

        // Apply group gain and attenuate the opposite channel as balance moves off center.
        const float gain      = voice.options_.gain_ * voice.bus_gain_->Read(block);
        const float leftGain  = gain * (1 - std::max(voice.options_.pan_, 0.0f));
        const float rightGain = gain * (1 + std::min(voice.options_.pan_, 0.0f));

        // Streaming voices may have fewer frames ready while the worker waits on input.
        if (voice.stream_) {
            if (!voice.paused_) {
                const auto wasBuffering = voice.stream_->IsBuffering();
                if (voice.stream_->Mix(samples, leftGain, rightGain) != 0) {
                    voice.frame_ = voice.stream_->Position();
                }
                if (!wasBuffering && voice.stream_->IsBuffering()) {
                    ++underruns;
                }
            }
            if (voice.stream_->IsFinished()) {
                slot.Finish();
            }
            continue;
        }
        if (voice.paused_) {
            continue;
        }

        // Copy contiguous runs so a short loop may wrap multiple times within a block.
        const auto        source           = voice.buffer_->Samples();
        const std::size_t sourceFrames     = voice.buffer_->FrameCount();
        std::size_t       destinationFrame = 0;
        while (destinationFrame < frames) {
            const auto run = std::min(frames - destinationFrame, sourceFrames - voice.frame_);
            for (std::size_t frame = 0; frame < run; ++frame) {
                const auto sourceIndex      = (voice.frame_ + frame) * kAudioChannelCount;
                const auto destinationIndex = (destinationFrame + frame) * kAudioChannelCount;
                samples[destinationIndex] += source[sourceIndex] * leftGain;
                samples[destinationIndex + 1] += source[sourceIndex + 1] * rightGain;
            }
            destinationFrame += run;
            voice.frame_ += run;

            // Free the slot immediately on end, leaving clip destruction to a control call.
            if (voice.frame_ == sourceFrames) {
                if (!voice.options_.loop_) {
                    slot.Finish();
                    break;
                }
                voice.frame_ = 0;
            }
        }
    }

    if (underruns != 0) {
        stream_underruns_.fetch_add(underruns, std::memory_order_relaxed);
    }
    if (contended) {
        contended_blocks_.fetch_add(1, std::memory_order_relaxed);
    }

    // Clamp only after summing so opposite-phase sources can cancel at any gain.
    for (float& sample : samples) {
        sample = std::clamp(sample * masterGain, -1.0f, 1.0f);
    }
}

}  // namespace XOS
