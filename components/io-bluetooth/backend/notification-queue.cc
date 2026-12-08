/**
 * @file notification-queue.cc
 * @brief Synchronizes incoming GATT updates with client-side notification waits.
 */

#include "notification-queue.h"

#include "completed-future.h"

#include <algorithm>

namespace XOS::Bluetooth::Detail {
namespace {

/**
 * @brief Maximum number of unread updates retained per client.
 */
constexpr std::size_t kMaxPending = 128;

/**
 * @brief Maximum number of simultaneously outstanding async waits on one connection.
 */
constexpr std::size_t kMaxWaiters = 64;

}  // namespace

/**
 * @brief Completes queued futures before destroying the stream and its timer state.
 */
NotificationQueue::~NotificationQueue() {
    if (!timer_.joinable()) {
        return;
    }
    {
        const std::lock_guard lock(mutex_);
        FinishWaiters(Error::DISCONNECTED);
        stopping_ = true;
    }
    deadlines_changed_.notify_one();
    timer_.join();
}

/**
 * @brief Marks the stream available for a new connection.
 * @return Generation associated with this connection.
 */
std::uint64_t NotificationQueue::Begin() {
    const std::lock_guard lock(mutex_);
    connected_ = true;
    pending_.clear();
    ++generation_;
    FinishWaiters(Error::DISCONNECTED);
    changed_.notify_all();
    return generation_;
}

/**
 * @brief Invalidates queued updates and waiters for the old connection.
 * @param generation Optional expected generation of the disconnection event.
 */
void NotificationQueue::End(std::optional<std::uint64_t> generation) {
    const std::lock_guard lock(mutex_);
    if (generation && *generation != generation_) {
        return;
    }
    connected_ = false;
    ++generation_;
    pending_.clear();
    FinishWaiters(Error::DISCONNECTED);
    changed_.notify_all();
}

/**
 * @brief Keeps the latest updates in arrival order within the queue budget.
 * @param notification Incoming notification to move into queue storage.
 * @param generation Optional expected generation of the notification event.
 */
void NotificationQueue::Push(Notification&& notification, std::optional<std::uint64_t> generation) {
    const std::lock_guard lock(mutex_);
    if (!connected_ || (generation && *generation != generation_)) {
        return;
    }
    if (!waiters_.empty()) {
        const auto now = std::chrono::steady_clock::now();
        // Even if the timer has not yet reacquired the mutex, late updates go to live waiters.
        while (!waiters_.empty() && waiters_.front().deadline_ <= now) {
            waiters_.front().result_.set_value(Error::TIMEOUT);
            waiters_.pop_front();
        }
        if (!waiters_.empty()) {
            waiters_.front().result_.set_value(std::move(notification));
            waiters_.pop_front();
            return;
        }
    }
    if (pending_.size() == kMaxPending) {
        pending_.pop_front();
    }
    pending_.push_back(std::move(notification));
    changed_.notify_one();
}

/**
 * @brief Returns the next queued update for the same connection.
 * @param timeout Maximum time to block in milliseconds.
 * @return Queued notification or the reason the wait ended.
 */
Result<Notification> NotificationQueue::Wait(std::chrono::milliseconds timeout) {
    // A reconnect can occur before a previously disconnected reader regains the mutex.
    std::unique_lock lock(mutex_);
    const auto       generation = generation_;
    const bool       ready      = changed_.wait_for(lock, timeout, [&] {
        return generation != generation_ || !connected_ || !pending_.empty();
    });
    if (!ready) {
        return Error::TIMEOUT;
    }
    if (!connected_ || generation != generation_) {
        return Error::DISCONNECTED;
    }
    auto notification = std::move(pending_.front());
    pending_.pop_front();
    return notification;
}

/**
 * @brief Registers a bounded asynchronous wait for the connection active now.
 * @param timeout Maximum wait in milliseconds, including time spent waiting for the timer.
 * @return Future completed by an update, deadline or stream termination.
 */
std::future<Result<Notification>> NotificationQueue::WaitAsync(std::chrono::milliseconds timeout) {
    const auto            deadline = std::chrono::steady_clock::now() + timeout;
    const std::lock_guard lock(mutex_);
    if (!connected_) {
        return CompletedFuture<Result<Notification>>(Error::DISCONNECTED);
    }
    if (!pending_.empty()) {
        auto future = CompletedFuture<Result<Notification>>(std::move(pending_.front()));
        pending_.pop_front();
        return future;
    }
    if (timeout == std::chrono::milliseconds::zero()) {
        return CompletedFuture<Result<Notification>>(Error::TIMEOUT);
    }
    if (waiters_.size() >= kMaxWaiters) {
        return CompletedFuture<Result<Notification>>(Error::BUSY);
    }
    if (!timer_.joinable()) {
        try {
            timer_ = std::thread(&NotificationQueue::RunDeadlines, this);
        } catch (const std::system_error&) {
            return CompletedFuture<Result<Notification>>(Error::SYSTEM_ERROR);
        }
    }
    waiters_.push_back({deadline, std::promise<Result<Notification>>{}});
    auto future = waiters_.back().result_.get_future();
    deadlines_changed_.notify_one();
    return future;
}

/**
 * @brief Completes and releases every async waiter for the current stream.
 * @param error Error reporting why the connection ended.
 */
void NotificationQueue::FinishWaiters(Error error) {
    for (auto& waiter : waiters_) {
        waiter.result_.set_value(error);
    }
    waiters_.clear();
    deadlines_changed_.notify_one();
}

/**
 * @brief Completes waiters in deadline order while retaining FIFO delivery for updates.
 */
void NotificationQueue::RunDeadlines() {
    std::unique_lock lock(mutex_);
    while (!stopping_) {
        const auto now  = std::chrono::steady_clock::now();
        auto       next = std::chrono::steady_clock::time_point::max();
        for (auto waiter = waiters_.begin(); waiter != waiters_.end();) {
            if (waiter->deadline_ <= now) {
                waiter->result_.set_value(Error::TIMEOUT);
                waiter = waiters_.erase(waiter);
            } else {
                next = std::min(next, waiter->deadline_);
                ++waiter;
            }
        }
        if (waiters_.empty()) {
            deadlines_changed_.wait(lock);
        } else {
            deadlines_changed_.wait_until(lock, next);
        }
    }
}

}  // namespace XOS::Bluetooth::Detail
