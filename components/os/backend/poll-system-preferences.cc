/**
 * @file poll-system-preferences.cc
 * @brief Refreshes native preferences with a single cancellable desktop worker.
 */

#include "system-preferences.h"

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace XOS::OS::Detail {
namespace {

/**
 * @brief Synchronizes native polling demand and shutdown.
 */
struct PollState {
    /**
     * @brief Worker condition and the demand and shutdown flags protected by its mutex.
     */
    std::mutex              mutex_;
    std::condition_variable wake_;
    bool                    active_   = false;
    bool                    stopping_ = false;
};

/**
 * @brief Access polling state that remains valid during static subscription cleanup.
 * @return Process-lifetime synchronization state.
 */
PollState& PollingState() {
    static auto* const state = new PollState;
    return *state;
}

/**
 * @brief Owns the worker and joins it before preference storage is destroyed.
 */
class PreferenceMonitor {
public:

    /**
     * @brief Start the worker in the current polling state.
     * @param poll Function that refreshes active subscriptions.
     * @throws std::system_error If the worker cannot be created.
     */
    explicit PreferenceMonitor(void (*poll)())
        : state_(PollingState()), worker_([this, poll] { Run(poll); }) {
    }

    /**
     * @brief Wake and join the worker.
     */
    ~PreferenceMonitor() {
        {
            const std::lock_guard lock(state_.mutex_);
            state_.stopping_ = true;
        }
        state_.wake_.notify_one();
        // Process exit initiated by a callback runs this destructor on the worker itself.
        if (worker_.get_id() == std::this_thread::get_id()) {
            worker_.detach();
        } else {
            worker_.join();
        }
    }

private:

    /**
     * @brief Park while idle and release the state mutex while querying providers.
     * @param poll Function that refreshes active subscriptions.
     */
    void Run(void (*poll)()) {
        constexpr auto   kInterval = std::chrono::milliseconds(500);
        std::unique_lock lock(state_.mutex_);
        while (!state_.stopping_) {
            const auto paused = [this] { return state_.stopping_ || !state_.active_; };
            state_.wake_.wait(lock, [&] { return state_.stopping_ || state_.active_; });
            if (state_.stopping_ || state_.wake_.wait_for(lock, kInterval, paused)) {
                continue;
            }
            lock.unlock();
            try {
                poll();
            } catch (...) {
                // A failed snapshot must leave the worker available for the next observation.
            }
            lock.lock();
        }
    }

    /**
     * @brief Process-lifetime polling state and the owned execution thread.
     */
    PollState&  state_;
    std::thread worker_;
};

}  // namespace

/**
 * @brief Start the shared worker on the first successful subscription.
 * @param poll Callback that refreshes observations.
 * @return Success or the thread creation error.
 */
Result<void> StartSystemPreferenceMonitor(void (*poll)()) {
    try {
        static const PreferenceMonitor monitor(poll);
        return Result<void>::Success();
    } catch (const std::system_error& error) {
        return Result<void>::Failure(error.code());
    }
}

/**
 * @brief Update polling demand and interrupt the current wait if it changes.
 * @param active Whether an observed preference needs polling.
 */
void SetSystemPreferencePolling(bool active) noexcept {
    auto& state = PollingState();
    {
        const std::lock_guard lock(state.mutex_);
        if (state.active_ == active || state.stopping_) {
            return;
        }
        state.active_ = active;
    }
    state.wake_.notify_one();
}

}  // namespace XOS::OS::Detail
