/**
 * @file stop-state.h
 * @brief Stores shared cancellation state and callback registrations for portable stop tokens.
 */

#ifndef COMMON_THREAD_STOP_STATE_H
#define COMMON_THREAD_STOP_STATE_H

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

namespace XOS::Common::Detail {

/**
 * @brief Erases the callable type while retaining one cancellation registration.
 */
class StopRegistration {
public:

    /**
     * @brief Pending callbacks owned by a shared cancellation state.
     */
    using List = std::list<std::shared_ptr<StopRegistration>>;

    /**
     * @brief Release the concrete registration through its base type.
     */
    virtual ~StopRegistration() = default;

    /**
     * @brief Invoke the callback once while the list mutex is released.
     */
    virtual void Invoke() noexcept = 0;

    /**
     * @brief List position while pending and thread identity while executing, under the state
     * mutex.
     */
    std::optional<List::iterator> position_;

    /**
     * @brief Thread that marked the stop request and is dispatching its callbacks.
     */
    std::thread::id caller_;
};

/**
 * @brief Shares one cancellation decision and its callback list between sources and tokens.
 */
struct StopState {
    /**
     * @brief Protects the pending registrations and each running callback's thread identity.
     */
    std::mutex mutex_;

    /**
     * @brief Wakes owners waiting for a callback to return on another thread.
     */
    std::condition_variable callback_finished_;

    /**
     * @brief Registrations still eligible for invocation when stop is requested.
     */
    StopRegistration::List callbacks_;

    /**
     * @brief Number of sources that can request cancellation and the irrevocable stop flag.
     */
    std::atomic<std::size_t> sources_{1};

    /**
     * @brief Published stop flag used by token queries and callback registration.
     */
    std::atomic<bool> stopped_{false};
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_THREAD_STOP_STATE_H
