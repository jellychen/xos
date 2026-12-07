/**
 * @file audio-stream.h
 * @brief Declares bounded buffering between a source decoder and the audio mixer.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_STREAM_H
#define NXR_COMPONENTS_AUDIO_AUDIO_STREAM_H

#include "audio-format.h"
#include <net/core/stop-token.h>

#include <array>
#include <atomic>
#include <condition_variable>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <thread>

namespace XOS {

class AudioReader;

namespace Detail {

/**
 * @brief Streams decoded PCM from a worker into one mixer's render thread.
 * @details One producer and one consumer exchange frames through a fixed ring. Closing the
 * stream requests cancellation and joins its worker on the calling control thread.
 */
class AudioStream final {
public:

    /**
     * @brief Opens a source or reopens it to loop, transferring ownership to the worker.
     */
    using ReaderFactory = std::function<std::unique_ptr<AudioReader>(Net::StopToken)>;

    /**
     * @brief Prepare a source before a playback slot is assigned.
     * @param open Factory to call for each open.
     * @param loop Whether to reopen the source at the end of its track.
     * @param cancel Application cancellation token.
     */
    AudioStream(ReaderFactory open, bool loop, Net::StopToken cancel);

    /**
     * @brief Cancel active I/O and join the producer before releasing its ring.
     */
    ~AudioStream();

    /**
     * @brief Start decoding on a worker after a voice slot has been reserved.
     */
    void Start();

    /**
     * @brief Request cancellation without waiting for the worker.
     */
    void RequestStop() noexcept;

    /**
     * @brief Request a new position and discard earlier queued audio once the producer applies it.
     * @param frame Track-relative frame at the mixer rate.
     * @return True when the stream can accept the seek.
     */
    bool RequestSeek(std::size_t frame) noexcept;

    /**
     * @brief Read the source position after the most recently mixed frame.
     * @return Track-relative frame offset, updated on the mixer's consumer.
     */
    [[nodiscard]] std::size_t Position() const noexcept;

    /**
     * @brief Read the duration reported by the opened reader.
     * @return Track duration in seconds, or a negative value when unknown.
     */
    [[nodiscard]] double Duration() const noexcept;

    /**
     * @brief Check whether playback is waiting for its prebuffer or a new seek position.
     * @return True while buffered playback has yet to start or resume.
     */
    [[nodiscard]] bool IsBuffering() const noexcept;

    /**
     * @brief Check whether the producer has completed I/O and decoder cleanup.
     * @return True when control code can reclaim this stream without waiting on I/O.
     */
    [[nodiscard]] bool WorkerDone() const noexcept;

    /**
     * @brief Add currently buffered frames to a stereo mix without waiting on the producer.
     * @param output Mix destination at 48 kHz.
     * @param leftGain Left channel multiplier.
     * @param rightGain Right channel multiplier.
     * @return Number of source frames actually mixed.
     */
    std::size_t Mix(std::span<float> output, float leftGain, float rightGain) noexcept;

    /**
     * @brief Check whether the producer failed, was cancelled, or completed and drained.
     * @return True when the mixer can retire the stream.
     */
    [[nodiscard]] bool IsFinished() const noexcept;

    /**
     * @brief Report whether the source was stopped before its ring drained.
     * @return True if playback cancellation reached the worker.
     */
    [[nodiscard]] bool IsCancelled() const noexcept;

    /**
     * @brief Read the failure reported by the worker.
     * @return The terminal exception, or an empty value if there is no reported failure.
     */
    [[nodiscard]] std::exception_ptr Error() const noexcept;

private:

    /**
     * @brief Decode the source into free parts of the ring.
     * @param open Factory kept alive on the worker thread.
     * @param loop Whether the worker reopens the source on completion.
     * @param cancel Application cancellation token.
     */
    void Run(const ReaderFactory& open, bool loop, Net::StopToken cancel) noexcept;

    /**
     * @brief Fill the ring while managing gaps, seeks and looping.
     * @param reader Input being decoded.
     * @param stop Cancellation signal shared with I/O.
     * @param loop Whether to seek to the start at EOF.
     */
    void Decode(AudioReader& reader, Net::StopToken stop, bool loop);

    /**
     * @brief PCM capacity in frames. A power of two keeps wrapping correct across cursor overflow.
     */
    static constexpr std::size_t capacity_ = 32 * 1024;

    /**
     * @brief Fixed sample storage. The producer and consumer work on non-overlapping ranges.
     */
    std::array<float, capacity_ * kAudioChannelCount> samples_;

    /**
     * @brief Source positions parallel to the sample ring so progress also wraps with the audio.
     */
    std::array<std::size_t, capacity_> positions_;

    /**
     * @brief Monotonic frame cursors published after copying or consuming samples.
     */
    std::atomic<std::size_t> written_{0};
    std::atomic<std::size_t> consumed_{0};

    /**
     * @brief Latest seek and acknowledgement. Rendering skips the ring while they differ.
     */
    std::atomic<std::size_t> seek_frame_{0};
    std::atomic<std::size_t> seek_requested_{0};
    std::atomic<std::size_t> seek_applied_{0};

    /**
     * @brief Decoder metadata and whether it has reached the end of a nonlooping source.
     */
    std::atomic<double> duration_{-1};
    std::atomic<bool>   end_of_input_{false};

    /**
     * @brief Position and prebuffer state, accessed only by the serialized mixer consumer.
     */
    std::size_t position_{};
    bool        buffering_{true};

    /**
     * @brief Completion and terminal error, published together when the worker exits.
     */
    std::atomic<bool>  done_{false};
    std::exception_ptr error_;

    /**
     * @brief Cancels I/O before the worker is joined.
     */
    Net::StopSource stop_;

    /**
     * @brief Coordinates wakeups for seeks and cancellation while the worker waits for space.
     */
    std::mutex              wait_mutex_;
    std::condition_variable wake_;

    /**
     * @brief Cancellation source for the latest network playback position, guarded by wait_mutex_.
     */
    Net::StopSource read_stop_{Net::NoStopState};

    /**
     * @brief Worker using the ring until cancellation or end of input.
     */
    std::thread worker_;

    /**
     * @brief Initial input configuration transferred to the worker when the voice starts.
     */
    ReaderFactory  open_;
    bool           loop_;
    Net::StopToken cancel_;
};

}  // namespace Detail
}  // namespace XOS

#endif
