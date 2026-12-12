/**
 * @file audio-stream.cc
 * @brief Decodes progressive playback on a worker and feeds a nonblocking mixer consumer.
 */

#include "audio-stream.h"
#if defined(XOS_AV_STUB)
#include "unsupported/error.h"
#else
#include "audio-reader.h"
#include <net/core/error.h>
#endif

#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <utility>

namespace XOS::Detail {

/**
 * @brief Remember startup settings until the mixer assigns a voice slot.
 * @param open Factory used to open and reopen the source.
 * @param loop Whether the source restarts at EOF.
 * @param cancel Application cancellation signal for this playback instance.
 */
AudioStream::AudioStream(ReaderFactory open, bool loop, Net::StopToken cancel)
    : open_(std::move(open)), loop_(loop), cancel_(cancel) {
}

/**
 * @brief Stop the producer even when it is waiting for the network or for queue space.
 */
AudioStream::~AudioStream() {
    RequestStop();
    if (worker_.joinable()) {
        worker_.join();
    }
}

/**
 * @brief Begin decoding on a worker with the source settings captured independently.
 */
void AudioStream::Start() {
#if defined(XOS_AV_STUB)
    throw UnsupportedAudio();
#else
    worker_ = std::thread([this, open = std::move(open_), loop = loop_, cancel = cancel_] {
        Run(open, loop, cancel);
    });
#endif
}

/**
 * @brief Cancel active reads while leaving teardown to a later control operation.
 */
void AudioStream::RequestStop() noexcept {
    stop_.request_stop();
}

/**
 * @brief Mark the current ring unreadable until the producer has switched positions.
 * @param frame Requested frame relative to the start of the track.
 * @return True if the producer can service the request.
 */
bool AudioStream::RequestSeek(std::size_t frame) noexcept {
    const auto duration = Duration();
    if (!std::in_range<std::int64_t>(frame) ||
        (duration >= 0 && frame / static_cast<double>(kAudioSampleRate) > duration)) {
        return false;
    }
    Net::StopSource obsolete(Net::NoStopState);
    {
        const std::lock_guard lock(wait_mutex_);
        if (WorkerDone() || stop_.stop_requested() ||
            (end_of_input_.load(std::memory_order_acquire) &&
             seek_requested_.load(std::memory_order_relaxed) ==
                 seek_applied_.load(std::memory_order_acquire) &&
             written_.load(std::memory_order_acquire) ==
                 consumed_.load(std::memory_order_relaxed))) {
            return false;
        }
        seek_frame_.store(frame, std::memory_order_relaxed);
        seek_requested_.fetch_add(1, std::memory_order_release);
        buffering_ = true;
        obsolete   = read_stop_;
    }
    wake_.notify_one();
    obsolete.request_stop();
    return true;
}

/**
 * @brief Read the playhead maintained by the mixer consumer.
 * @return Source frame after the most recently mixed frame.
 */
std::size_t AudioStream::Position() const noexcept {
    return position_;
}

/**
 * @brief Read the duration published by the decoder.
 * @return Seconds, or a negative value if the duration is unknown.
 */
double AudioStream::Duration() const noexcept {
    return duration_.load(std::memory_order_relaxed);
}

/**
 * @brief Report a prebuffer or seek state without reading the source.
 * @return True when playback is waiting to consume frames.
 */
bool AudioStream::IsBuffering() const noexcept {
    return buffering_;
}

/**
 * @brief Read the completion flag after decoder cleanup and error publication.
 * @return True after the worker has completed source work.
 */
bool AudioStream::WorkerDone() const noexcept {
    return done_.load(std::memory_order_acquire);
}

/**
 * @brief Add all available source frames up to the size of the mix destination.
 * @param output Writable stereo mix destination.
 * @param leftGain Left channel multiplier.
 * @param rightGain Right channel multiplier.
 * @return Number of frames mixed, which may be short while buffering.
 */
std::size_t AudioStream::Mix(std::span<float> output, float leftGain, float rightGain) noexcept {
    const auto done = WorkerDone();
    if (stop_.stop_requested() || (done && error_) ||
        seek_requested_.load(std::memory_order_relaxed) !=
            seek_applied_.load(std::memory_order_acquire)) {
        return 0;
    }

    // Observe only complete frames already published by the producer.
    constexpr auto kPrebufferFrames = kAudioSampleRate / 10;
    const auto     read             = consumed_.load(std::memory_order_relaxed);
    const auto     tail             = done || end_of_input_.load(std::memory_order_acquire);
    const auto     write            = written_.load(std::memory_order_acquire);
    const auto     available        = write - read;
    if (buffering_ && !tail && available < kPrebufferFrames) {
        return 0;
    }
    const auto requested = output.size() / kAudioChannelCount;
    const auto count     = std::min(requested, available);
    buffering_           = count < requested && !tail;

    // Map the monotonic frame cursor into the bounded ring.
    for (std::size_t frame = 0; frame < count; ++frame) {
        const auto source = ((read + frame) % capacity_) * kAudioChannelCount;
        const auto target = frame * kAudioChannelCount;
        output[target] += samples_[source] * leftGain;
        output[target + 1] += samples_[source + 1] * rightGain;
    }

    // The producer may overwrite these frames once the final read has finished.
    if (count != 0) {
        position_ = positions_[(read + count - 1) % capacity_] + 1;
        consumed_.store(read + count, std::memory_order_release);
    }
    return count;
}

/**
 * @brief Report completion after the last published frames are consumed.
 * @return True when the worker is done and the ring is drained.
 */
bool AudioStream::IsFinished() const noexcept {
    return WorkerDone() &&
           (error_ || stop_.stop_requested() ||
            seek_requested_.load(std::memory_order_relaxed) !=
                seek_applied_.load(std::memory_order_relaxed) ||
            written_.load(std::memory_order_relaxed) == consumed_.load(std::memory_order_relaxed));
}

/**
 * @brief Distinguish cancellation from normal end of input.
 * @return True if the playback stop signal was requested.
 */
bool AudioStream::IsCancelled() const noexcept {
    return stop_.stop_requested();
}

/**
 * @brief Get the worker's terminal exception after the completion flag is published.
 * @return A worker error, if one was reported.
 */
std::exception_ptr AudioStream::Error() const noexcept {
    return WorkerDone() ? error_ : std::exception_ptr{};
}

#if !defined(XOS_AV_STUB)
/**
 * @brief Decode asynchronously and report errors to the control thread.
 * @param open Source reader factory.
 * @param loop Whether to restart after a successful pass.
 * @param cancel Optional caller cancellation signal.
 */
void AudioStream::Run(const ReaderFactory& open, bool loop, Net::StopToken cancel) noexcept {
    const auto stop = stop_.get_token();
    try {
        // Publish the same token to the decoder and wake it even when the PCM ring is full.
        const auto forward = [this]() noexcept { stop_.request_stop(); };
        const Net::StopCallback<decltype(forward)> externalStop(cancel, forward);
        const auto                                 notify = [this]() noexcept {
            Net::StopSource active(Net::NoStopState);
            {
                const std::lock_guard lock(wait_mutex_);
                active = read_stop_;
            }
            wake_.notify_one();
            active.request_stop();
        };
        const Net::StopCallback<decltype(notify)> wakeOnStop(stop, notify);
        if (!stop.stop_requested()) {
            const auto reader   = open(stop);
            auto       duration = reader->Info().duration_.value_or(-1);
            for (const auto& track : reader->Info().tracks_) {
                if (track.index_ == reader->Track() && track.duration_) {
                    duration = *track.duration_;
                    break;
                }
            }
            duration_.store(duration, std::memory_order_relaxed);
            Decode(*reader, stop, loop);
        }
    } catch (...) {
        if (cancel.stop_requested()) {
            stop_.request_stop();
        }
        if (!stop.stop_requested()) {
            error_ = std::current_exception();
        }
    }

    done_.store(true, std::memory_order_release);
}

/**
 * @brief Decode small blocks into the ring, handling seeks and loops on the producer.
 * @param reader Open audio decoder.
 * @param stop Cancellation signal checked before requesting more frames.
 * @param loop Whether to go back to the start after each pass.
 */
void AudioStream::Decode(AudioReader& reader, Net::StopToken stop, bool loop) {
    // Open and read only on this worker. The render thread never waits for more input.
    constexpr std::size_t kBlockFrames = 2048;
    bool                  produced     = false;
    auto                  write        = written_.load(std::memory_order_relaxed);
    std::size_t           position     = 0;
    std::size_t           applied      = 0;
    bool                  atEnd        = false;
    bool                  sought       = false;
    bool                  interrupted  = false;
    const bool            remote       = reader.HasRemoteInput();
    Net::StopToken        readToken;

    const auto beginRead = [&] {
        Net::StopSource next(Net::NoStopState);
        if (remote) {
            next = Net::StopSource();
        }
        const std::lock_guard lock(wait_mutex_);
        if (stop.stop_requested()) {
            next.request_stop();
        }
        // Bind the token to exactly the newest request observed while holding the seek lock.
        read_stop_ = next;
        readToken  = next.get_token();
        return std::pair{
            seek_requested_.load(std::memory_order_relaxed),
            seek_frame_.load(std::memory_order_relaxed)};
    };
    if (remote) {
        beginRead();
        reader.SetPlaybackReadStop(readToken, false);
    }

    while (!stop.stop_requested()) {
        try {
            if (seek_requested_.load(std::memory_order_acquire) != applied) {
                const auto [requested, frame] = beginRead();
                if (remote) {
                    reader.SetPlaybackReadStop(readToken, interrupted);
                    interrupted = false;
                }
                reader.Seek(frame);

                // The consumer skips the ring until this acknowledgement, allowing it to reset.
                position = frame;
                consumed_.store(write, std::memory_order_relaxed);
                atEnd  = false;
                sought = true;
                end_of_input_.store(false, std::memory_order_release);
                applied = requested;
                seek_applied_.store(applied, std::memory_order_release);
            }
            const auto read      = consumed_.load(std::memory_order_acquire);
            const auto available = capacity_ - (write - read);
            if (available == 0 || atEnd) {
                // Let seek or cancellation wake the producer without involving the device callback.
                std::unique_lock lock(wait_mutex_);
                // Serialize the final drain with admission so an accepted seek keeps this worker
                // alive.
                if (atEnd && consumed_.load(std::memory_order_acquire) == write &&
                    seek_requested_.load(std::memory_order_relaxed) == applied) {
                    break;
                }
                wake_.wait_for(lock, std::chrono::milliseconds(20), [this, applied, &stop] {
                    return stop.stop_requested() ||
                           seek_requested_.load(std::memory_order_acquire) != applied;
                });
                continue;
            }

            // Restrict the destination to the contiguous range before the ring wraps.
            const auto start = write % capacity_;
            const auto count = std::min({available, kBlockFrames, capacity_ - start});
            const auto block =
                std::span(samples_).subspan(start * kAudioChannelCount, count * kAudioChannelCount);
            const auto frames = reader.Read(block);
            if (frames == 0) {
                if (!produced && !sought && !stop.stop_requested()) {
                    throw std::runtime_error("Audio stream has no decoded frames");
                }
                if (loop && !stop.stop_requested()) {
                    reader.Seek(0);
                    position = 0;
                    produced = false;
                    sought   = false;
                } else {
                    atEnd = true;
                    end_of_input_.store(true, std::memory_order_release);
                }
                continue;
            }
            produced = true;
            for (std::size_t frame = 0; frame < frames; ++frame) {
                positions_[start + frame] = position + frame;
            }
            position += frames;
            write += frames;
            written_.store(write, std::memory_order_release);
        } catch (const Net::Error& error) {
            if (error.Kind() != Net::ErrorKind::CANCELLED || !readToken.stop_requested() ||
                stop.stop_requested()) {
                throw;
            }
            interrupted = true;
        }
    }
}

#endif

}  // namespace XOS::Detail
