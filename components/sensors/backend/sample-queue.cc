/**
 * @file sample-queue.cc
 * @brief Implements the bounded callback queue used by asynchronous system APIs.
 */

#include "sample-queue.h"

#include <utility>

namespace XOS::Sensors::Detail {

/**
 * @brief Allocates storage before registering a platform callback.
 * @param capacity Number of slots to allocate, strictly positive.
 */
SampleQueue::SampleQueue(std::size_t capacity) : slots_(capacity) {
}

/**
 * @brief Inserts a sample while retaining the newest readings under backpressure.
 * @param reading Data moved into an existing queue slot.
 */
void SampleQueue::Push(Reading&& reading) {
    const std::lock_guard lock(mutex_);
    if (error_) {
        return;
    }
    if (count_ == slots_.size()) {
        index_ = (index_ + 1) % slots_.size();
        --count_;
    }

    slots_[(index_ + count_) % slots_.size()] = std::move(reading);
    ++count_;
}

/**
 * @brief Records the first stream error for delivery to the caller.
 * @param error Native failure to report.
 */
void SampleQueue::Fail(Error error) {
    const std::lock_guard lock(mutex_);
    if (!error_) {
        error_ = error;
    }
}

/**
 * @brief Extracts the next pending result.
 * @return Error, oldest sample or an empty queue.
 */
Result<std::optional<Reading>> SampleQueue::Poll() {
    const std::lock_guard lock(mutex_);
    if (error_) {
        return Result<std::optional<Reading>>::Failure(*std::exchange(error_, std::nullopt));
    }
    if (count_ == 0) {
        return Result<std::optional<Reading>>::Success(std::nullopt);
    }

    auto& reading = slots_[index_];
    index_        = (index_ + 1) % slots_.size();
    --count_;
    return Result<std::optional<Reading>>::Success(std::move(reading));
}

}  // namespace XOS::Sensors::Detail
