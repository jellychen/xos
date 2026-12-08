/**
 * @file cancellation.h
 * @brief Shared one-way cancellation for synchronous and asynchronous scans.
 */

#ifndef XOS_LANHELLO_CANCELLATION_H
#define XOS_LANHELLO_CANCELLATION_H

#include <memory>

namespace XOS::LanHello {

namespace Detail {
class IoWakeup;
class ScanReactor;
}

/**
 * @brief Cancels a scan from any thread. Copies share the same cancellation state.
 */
class Cancellation final {
public:

    /**
     * @brief Create a fresh cancellation handle.
     */
    Cancellation();

    /**
     * @brief Request early completion of every scan using this handle.
     */
    void Cancel() const noexcept;

    /**
     * @brief Check whether cancellation has been requested.
     * @return True after Cancel has been called on any copy.
     */
    [[nodiscard]] bool IsCanceled() const noexcept;

private:

    friend class Detail::ScanReactor;
    struct State;

    /**
     * @brief Attach the shared I/O loop that must wake on cancellation.
     * @param wake Reactor notification channel.
     */
    void Bind(const std::shared_ptr<Detail::IoWakeup>& wake) const;

    /**
     * @brief Shared state kept alive by both the caller and accepted scans.
     */
    const std::shared_ptr<State> state_;
};

}  // namespace XOS::LanHello

#endif  // XOS_LANHELLO_CANCELLATION_H
