/**
 * @file cancellation.cc
 * @brief Makes scan cancellation visible to the shared I/O loop.
 */

#include "cancellation.h"

#include <atomic>

#if defined(XOS_LANHELLO_NATIVE)
#include "io-wakeup.h"

#include <mutex>
#endif

namespace XOS::LanHello {

/**
 * @brief Shared cancellation flag and native wake channel when a scan is attached.
 */
struct Cancellation::State {
    /**
     * @brief One-way stop request shared by copies and attached scans.
     */
    std::atomic<bool> stopped_ = false;

#if defined(XOS_LANHELLO_NATIVE)
    /**
     * @brief Serializes channel binding and access from independent callers.
     */
    std::mutex mutex_;

    /**
     * @brief Wakes the reactor without extending its lifetime.
     */
    std::weak_ptr<Detail::IoWakeup> wake_;
#endif
};

/**
 * @brief Allocate shared state for a new cancellation request.
 */
Cancellation::Cancellation() : state_(std::make_shared<State>()) {
}

/**
 * @brief Mark the request canceled and interrupt the reactor's native wait.
 */
void Cancellation::Cancel() const noexcept {
    if (state_->stopped_.exchange(true, std::memory_order_relaxed)) {
        return;
    }
#if defined(XOS_LANHELLO_NATIVE)
    std::lock_guard lock(state_->mutex_);
    if (const auto wake = state_->wake_.lock()) {
        wake->Signal();
    }
#endif
}

/**
 * @brief Inspect the shared stop request.
 * @return True if any copy requested cancellation.
 */
bool Cancellation::IsCanceled() const noexcept {
    return state_->stopped_.load(std::memory_order_relaxed);
}

#if defined(XOS_LANHELLO_NATIVE)
/**
 * @brief Connect cancellation to the reactor owning the scan.
 * @param wake Reactor channel. Submission also signals it for pre-canceled tokens.
 */
void Cancellation::Bind(const std::shared_ptr<Detail::IoWakeup>& wake) const {
    std::lock_guard lock(state_->mutex_);
    state_->wake_ = wake;
}
#endif

}  // namespace XOS::LanHello
