/**
 * @file publication.h
 * @brief One advertisement registered with the shared I/O loop.
 */

#ifndef XOS_LANHELLO_PUBLICATION_H
#define XOS_LANHELLO_PUBLICATION_H

#include "device.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <string_view>
#include <system_error>
#include <vector>

namespace XOS::LanHello::Detail {

class IoWakeup;
class ScanReactor;
class Transport;

/**
 * @brief Stores an immutable publication and synchronizes its startup and withdrawal.
 */
class Publication final {
public:

    /**
     * @brief Prepare an advertisement for registration.
     * @param device Owned service identity, name and application port.
     * @param retryNetwork Whether startup network errors should be retried.
     */
    Publication(Device&& device, bool retryNetwork);

    /**
     * @brief Borrow the immutable local device identity.
     * @return Identifier valid for the lifetime of the registration.
     */
    [[nodiscard]] std::string_view Id() const noexcept;

    /**
     * @brief Read the current publication status.
     * @return Error from the most recent attempt, or zero when healthy.
     */
    [[nodiscard]] std::error_code Error() const;

    /**
     * @brief Wake the I/O loop and wait until it has withdrawn this publication.
     * @pre Registration completed successfully.
     */
    void Stop();

private:

    friend class ScanReactor;
    using Clock = std::chrono::steady_clock;

    /**
     * @brief Wait for the first announcement attempt.
     * @return A startup failure, or zero when the I/O loop accepted the publication.
     */
    [[nodiscard]] std::error_code WaitForStart();

    /**
     * @brief Update the status and release callers waiting for startup or withdrawal.
     * @param error Latest send or transport error.
     * @param retired Whether the I/O loop has finished this registration.
     */
    void Report(std::error_code error, bool retired = false);

    /**
     * @brief Send this device's records on each active link.
     * @param sockets Shared multicast transports.
     * @param goodbye Whether to withdraw the records.
     * @return Zero if at least one send succeeded, or the send or encoding error.
     */
    [[nodiscard]] std::error_code Send(const std::vector<Transport>& sockets, bool goodbye = false)
        const noexcept;

    /**
     * @brief Identity, startup policy and bounded response jitter.
     */
    const Device                    device_;
    const bool                      retry_network_;
    const std::chrono::milliseconds jitter_;

    /**
     * @brief Notification channel set before registration and stop flag shared with the I/O loop.
     */
    std::weak_ptr<IoWakeup> wake_;
    std::atomic<bool>       stopping_ = false;

    /**
     * @brief Caller-visible state. An empty startup status means registration is pending.
     */
    mutable std::mutex             mutex_;
    std::condition_variable        changed_;
    std::optional<std::error_code> startup_;
    std::error_code                error_;
    bool                           retired_ = false;

    /**
     * @brief I/O-thread-only timers and marker for a previously transmitted announcement.
     */
    std::optional<Clock::time_point> announce_at_;
    Clock::time_point                reply_at_   = Clock::time_point::max();
    bool                             advertised_ = false;
};

}  // namespace XOS::LanHello::Detail

#endif  // XOS_LANHELLO_PUBLICATION_H
