/**
 * @file sample-queue.h
 * @brief Bounded mailbox for capture backends that deliver asynchronous samples.
 */

#ifndef NXR_COMPONENTS_CAPTURE_DETAIL_SAMPLE_QUEUE_H
#define NXR_COMPONENTS_CAPTURE_DETAIL_SAMPLE_QUEUE_H

#include "backend.h"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>

namespace XOS::Capture::Detail {

/** Holds recent samples and preserves the first terminal error. */
class SampleQueue final {
public:
    explicit SampleQueue(std::size_t capacity = 1) : capacity_(capacity == 0 ? 1 : capacity) {}

    void Push(Sample sample) {
        {
            const std::lock_guard lock(mutex_);
            if (error_) {
                return;
            }
            if (samples_.size() == capacity_) {
                samples_.pop_front();
            }
            samples_.push_back(std::move(sample));
        }
        ready_.notify_one();
    }

    void Fail(Error error) {
        {
            const std::lock_guard lock(mutex_);
            if (!error_) {
                samples_.clear();
                error_.emplace(std::move(error));
            }
        }
        ready_.notify_all();
    }

    /** Wait for asynchronous startup without consuming the first sample. */
    [[nodiscard]] Result<void> WaitReady(const OpenControl& control) {
        using namespace std::chrono_literals;
        std::unique_lock lock(mutex_);
        const auto available = [&] { return !samples_.empty() || error_; };
        for (;;) {
            if (auto interruption = control.Interruption()) {
                return Result<void>::Failure(std::move(*interruption));
            }
            if (error_) {
                return Result<void>::Failure(*error_);
            }
            if (!samples_.empty()) {
                return Result<void>::Success();
            }
            const auto deadline = control.cancel_ ? std::min(control.deadline_, Clock::now() + 25ms) : control.deadline_;
            ready_.wait_until(lock, deadline, available);
        }
    }

    [[nodiscard]] Result<Sample> Read(Clock::time_point deadline) {
        std::unique_lock lock(mutex_);
        const auto available = [&] { return !samples_.empty() || error_; };
        if (!available() && (deadline <= Clock::now() || !ready_.wait_until(lock, deadline, available))) {
            return Result<Sample>::Failure({ErrorCode::TIMEOUT, "No sample arrived before the deadline"});
        }
        if (samples_.empty()) {
            return Result<Sample>::Failure(*error_);
        }
        auto sample = std::move(samples_.front());
        samples_.pop_front();
        return Result<Sample>::Success(std::move(sample));
    }

private:
    std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<Sample> samples_;
    std::optional<Error> error_;
    std::size_t capacity_;
};

}  // namespace XOS::Capture::Detail

#endif  // NXR_COMPONENTS_CAPTURE_DETAIL_SAMPLE_QUEUE_H
