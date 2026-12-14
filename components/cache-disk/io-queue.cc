/**
 * @file io-queue.cc
 * @brief Thread-affine cache completion dispatch.
 */

#include "io-queue.h"

#include <limits>
#include <stdexcept>

namespace XOS::CacheDisk {

/**
 * @brief Launches the queue worker.
 */
IoQueue::IoQueue() : worker_(&IoQueue::Run, this) {
}

/**
 * @brief Finishes submitted callbacks while they can still enqueue follow-up work.
 */
IoQueue::~IoQueue() {
    while (!completions_.empty()) {
        Drain();
    }
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
    }
    ready_.notify_one();
    worker_.join();
}

/**
 * @brief Rejects foreign-thread callback registration or dispatch.
 * @throws std::logic_error When called off the owner thread.
 */
void IoQueue::CheckOwner() const {
    if (owner_ != std::this_thread::get_id()) {
        throw std::logic_error("Wrong cache completion thread");
    }
}

/**
 * @brief Uses an ordered barrier so callbacks can safely consume their futures.
 * @throws std::logic_error When called off the owner thread.
 */
void IoQueue::Drain() {
    CheckOwner();
    Submit([] {}, std::numeric_limits<int>::lowest()).get();
    auto batch = std::exchange(completions_, {});
    for (auto& done : batch) {
        done(true);
    }
}

/**
 * @brief Runs a snapshot so completion callbacks may register more callbacks.
 * @return Number of ready operations dispatched on the owner thread.
 */
std::size_t IoQueue::Poll() {
    CheckOwner();
    auto        batch = std::exchange(completions_, {});
    std::size_t count = 0;
    for (auto& done : batch) {
        if (done(false)) {
            ++count;
        } else {
            completions_.push_back(std::move(done));
        }
    }
    return count;
}

/**
 * @brief Waits without polling and executes jobs without holding the mutex.
 */
void IoQueue::Run() {
    for (;;) {
        std::unique_lock lock(mutex_);
        ready_.wait(lock, [this] { return stopping_ || !jobs_.empty(); });
        if (jobs_.empty()) {
            return;
        }
        auto task = std::move(jobs_.begin()->second);
        jobs_.erase(jobs_.begin());
        lock.unlock();
        task();
    }
}

}
