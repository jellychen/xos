/**
 * @file cancellation.h
 * @brief Shared one-way cancellation for synchronous and asynchronous scans.
 */

#ifndef XOS_LANHELLO_CANCELLATION_H
#define XOS_LANHELLO_CANCELLATION_H

#include <atomic>
#include <memory>

namespace XOS::LanHello {

/**
 * @brief Cancels a scan from any thread. Copies share the same cancellation state.
 */
class Cancellation final {
public:

    /**
     * @brief Request early completion of scans using this cancellation object.
     */
    void Cancel() const noexcept {
        canceled_->store(true, std::memory_order_relaxed);
    }

    /**
     * @brief Check whether cancellation was requested.
     * @return True after Cancel has been called on any copy.
     */
    [[nodiscard]] bool IsCanceled() const noexcept {
        return canceled_->load(std::memory_order_relaxed);
    }

private:

    /**
     * @brief Shared flag whose lifetime extends to any worker holding a copy.
     */
    const std::shared_ptr<std::atomic<bool>> canceled_ = std::make_shared<std::atomic<bool>>(false);
};

}  // namespace XOS::LanHello

#endif  // XOS_LANHELLO_CANCELLATION_H
