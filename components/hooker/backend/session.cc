/**
 * @file session.cc
 * @brief Implements the input ring, startup handshake, and worker shutdown.
 */

#include "session.h"

#include <algorithm>

namespace XOS::Hooker::Detail {

/**
 * @brief Allocate the fixed ring so callbacks can publish without allocating.
 * @param options Validated input sources and ring capacity.
 * @throws std::bad_alloc If event storage cannot be allocated.
 */
Session::Session(const Options& options)
    : devices_(options.devices_),
      coalesce_motion_(options.coalesce_motion_),
      ring_(options.queue_capacity_) {
}

/**
 * @brief Join the producer before releasing event storage.
 */
Session::~Session() {
    Stop();
}

/**
 * @brief Wait until the backend has installed its input sources or returned an error.
 * @return A startup diagnostic, or an empty optional when the sources were installed.
 * @throws std::system_error If the native worker could not be created.
 */
std::optional<Error> Session::Start() {
    worker_ = std::thread([this] { Finish(Run(*this)); });

    // Preserve successful installation even if the desktop closes immediately afterward.
    std::unique_lock lock(queue_mutex_);
    changed_.wait(lock, [this] { return ready_ || terminal_.has_value(); });
    return ready_ ? std::nullopt : terminal_;
}

/**
 * @brief Release Start() after the native registrations are usable.
 */
void Session::SetReady() noexcept {
    {
        const std::lock_guard lock(queue_mutex_);
        ready_ = true;
    }
    changed_.notify_all();
}

/**
 * @brief Wake pending readers after the worker exits, preserving buffered events.
 * @param error Terminal status reported by the backend.
 */
void Session::Finish(Error error) noexcept {
    {
        const std::lock_guard lock(queue_mutex_);
        terminal_ = error;
    }
    changed_.notify_all();
}

/**
 * @brief Get the source selection without taking the queue lock.
 * @return The devices requested at startup.
 */
Devices Session::GetDevices() const noexcept {
    return devices_;
}

/**
 * @brief Check for shutdown without taking the queue lock.
 * @return True when Stop() has requested native teardown.
 */
bool Session::IsStopping() const noexcept {
    return stopping_.load(std::memory_order_relaxed);
}

/**
 * @brief Place the latest event at the end of the ring while bounding memory.
 * @param event Captured input to timestamp and enqueue.
 */
void Session::Publish(Event event) noexcept {
    event.received_at_ = std::chrono::steady_clock::now();
    {
        const std::lock_guard lock(queue_mutex_);
        if (IsStopping() || terminal_) {
            return;
        }

        // Coalesce only adjacent moves. Discrete input remains an ordering boundary.
        if (coalesce_motion_ && size_ != 0 && event.type_ == EventType::MOUSE_MOVE) {
            auto& tail = ring_[(head_ + size_ - 1) % ring_.size()];
            if (tail.type_ == EventType::MOUSE_MOVE) {
                tail = event;
                return;
            }
        }

        // Retain recent input and surface the gap before delivering retained events.
        if (size_ == ring_.size()) {
            head_ = (head_ + 1) % ring_.size();
            --size_;
            overflow_ = true;
        }
        ring_[(head_ + size_) % ring_.size()] = event;
        ++size_;
    }
    changed_.notify_one();
}

/**
 * @brief Read from the queue, giving an explicit stop priority over buffered input.
 * @param timeout Maximum duration to wait for the queue or a terminal condition.
 * @return An event, an empty optional on timeout, or the stream error.
 */
Common::Result<std::optional<Event>, Error> Session::Next(std::chrono::milliseconds timeout) {
    using Result = Common::Result<std::optional<Event>, Error>;

    // Leave headroom for the library's conversion to the steady clock and deadline addition.
    constexpr auto kMaxFiniteWait = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::duration::max() / 4);
    std::unique_lock lock(queue_mutex_);
    const auto       hasResult = [this] {
        return IsStopping() || overflow_ || size_ != 0 || terminal_.has_value();
    };

    if (timeout == std::chrono::milliseconds::max()) {
        changed_.wait(lock, hasResult);
    } else if (!changed_.wait_for(
                   lock, std::clamp(timeout, timeout.zero(), kMaxFiniteWait), hasResult)) {
        return Result::Success(std::nullopt);
    }

    if (IsStopping()) {
        return Result::Failure(kStopped);
    }
    if (overflow_) {
        overflow_ = false;
        return Result::Failure(
            Error{ErrorCode::QUEUE_OVERFLOW, "Input was dropped because the hook queue filled."});
    }
    if (size_ != 0) {
        const Event event = ring_[head_];
        head_             = (head_ + 1) % ring_.size();
        --size_;
        return Result::Success(event);
    }
    return Result::Failure(*terminal_);
}

/**
 * @brief End the stream and wait for all native registrations to be released.
 */
void Session::Stop() noexcept {
    const std::lock_guard stopLock(stop_mutex_);
    {
        const std::lock_guard lock(queue_mutex_);
        stopping_.store(true, std::memory_order_relaxed);
        size_ = 0;
    }
    changed_.notify_all();

    // The native worker never runs application code, so a consumer cannot self-join.
    if (worker_.joinable()) {
        worker_.join();
    }
}

}  // namespace XOS::Hooker::Detail
