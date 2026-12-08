/**
 * @file pending-ping.h
 * @brief Owns a ping's completion independently of the submitting client.
 */

#ifndef NXR_NET_PROTOCOL_PING_PENDING_PING_H
#define NXR_NET_PROTOCOL_PING_PENDING_PING_H

#include "client.h"
#include "core/completion.h"
#include "core/payload-reservation.h"
#include "core/stop-token.h"

#include <atomic>
#include <exception>
#include <optional>

namespace Net::Detail {

/**
 * @brief Publishes the first outcome from the transport or the client's cancellation source.
 */
class PendingPing final {
public:

    /**
     * @brief Holds the handler and the future completed by its invocation.
     */
    struct Delivery {
        /**
         * @brief Reserve capacity for a full callback submission before starting any probes.
         * @param count Number of callbacks in the submission.
         * @return Reservation to partition across the individual deliveries.
         * @throws Error If the callbacks would exceed the process-wide admission limit.
         */
        [[nodiscard]] static PayloadReservation Reserve(std::size_t count);

        /**
         * @brief Take ownership of the application handler.
         * @param callback Function to dispatch for the completed probe.
         * @param slot Reserved admission slot transferred to this delivery.
         * @throws std::bad_alloc If the completion state cannot be allocated.
         */
        Delivery(PingCallback callback, PayloadReservation&& slot);

        /**
         * @brief Return the admission slot before publishing completion of this delivery.
         * @param failure Exception to deliver, or empty after a successful callback.
         */
        void Finish(std::exception_ptr failure = {});

        /**
         * @brief Retire an unused handler and release its admission slot on the dispatcher.
         */
        void RetireHandler() noexcept;

        /**
         * @brief Owned handler and promise that records dispatch success or failure.
         */
        PingCallback       callback_;
        std::promise<void> promise_;

    private:

        /**
         * @brief Admission held until dispatch ends, including exceptional exits.
         */
        PayloadReservation slot_;
    };

    /**
     * @brief Prepare the result and register for cancellation before submission.
     * @param stop Shared cancellation token from the submitting client.
     * @param delivery Callback state, or empty for a result-only future.
     * @throws std::bad_alloc If completion or registration state cannot be allocated.
     */
    explicit PendingPing(const StopToken& stop, const std::shared_ptr<Delivery>& delivery = {});

    /**
     * @brief Prepare a probe with a typed completion endpoint.
     * @param stop Cancellation token shared by the client's probes.
     * @param completion Owned result endpoint.
     */
    PendingPing(const StopToken& stop, Completion<PingResult> completion);

    /**
     * @brief Retrieve the result-only future once before submitting the operation.
     * @return Future for the probe result or a transport exception.
     * @pre The state was created without callback delivery.
     */
    [[nodiscard]] std::future<PingResult> GetFuture();

    /**
     * @brief Obtain the reference time for a probe's deadline and latency.
     * @return Monotonic clock reading from creation of the completion state.
     */
    [[nodiscard]] std::chrono::steady_clock::time_point GetStartTime() const noexcept;

    /**
     * @brief Publish the first terminal outcome, scheduling callback delivery when requested.
     * @param status Result of the probe or cancellation race.
     * @param httpStatus Response status, or zero when no HTTP response was received.
     */
    void Complete(PingStatus status, long httpStatus = 0);

    /**
     * @brief Publish an exceptional outcome if the probe has yet to settle.
     * @param failure Exception to preserve for the result or dispatch future.
     */
    void Fail(std::exception_ptr failure);

private:

    /**
     * @brief Publish a failed dispatch immediately and retire its handler off the transport thread.
     * @param failure Exception to deliver through the callback completion future.
     */
    void FailDelivery(std::exception_ptr failure);

    /**
     * @brief Measure the total duration from creation of this operation.
     */
    const std::chrono::steady_clock::time_point start_ = std::chrono::steady_clock::now();

    /**
     * @brief Only one of the result promise and callback delivery is present for an operation.
     */
    std::optional<Completion<PingResult>> result_;
    const std::shared_ptr<Delivery>         delivery_;

    /**
     * @brief Serializes the terminal outcome. The registration is released before its state.
     */
    std::atomic<bool>                   completed_{false};
    StopCallback<std::function<void()>> cancellation_;
};

}  // namespace Net::Detail

#endif  // NXR_NET_PROTOCOL_PING_PENDING_PING_H
