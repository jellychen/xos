/**
 * @file pending-ping.cc
 * @brief Publishes ping results and dispatches application callbacks on the existing Net pool.
 */

#include "pending-ping.h"
#include "core/callback-pool.h"
#include "core/error.h"

#include <utility>

namespace Net::Detail {

/**
 * @brief Reserve pending Ping callback capacity before the dispatcher can be backlogged.
 * @param count Number of deliveries to reserve, including active probes and queued callbacks.
 * @return Reservation that owns the full requested capacity or none if it throws.
 * @throws Error If the Ping callback admission limit is reached.
 */
PayloadReservation PendingPing::Delivery::Reserve(std::size_t count) {
    static constinit PayloadBudget slots{8192};
    PayloadReservation             reservation(slots);
    if (!reservation.TryAdd(count)) {
        throw Error(ErrorKind::BACKPRESSURE, "Ping callback admission limit reached");
    }
    return reservation;
}

/**
 * @brief Retain the application handler until the callback dispatcher invokes it.
 * @param callback Handler transferred from the asynchronous ping submission.
 * @param slot Reserved admission slot transferred to this delivery.
 * @throws std::bad_alloc If the completion state cannot be allocated.
 */
PendingPing::Delivery::Delivery(PingCallback callback, PayloadReservation&& slot)
    : callback_(std::move(callback)), slot_(std::move(slot)) {
}

/**
 * @brief Make room for another submission before waking the caller.
 * @param failure Exception to propagate, or empty for successful dispatch.
 */
void PendingPing::Delivery::Finish(std::exception_ptr failure) {
    slot_.Reset();
    if (failure) {
        promise_.set_exception(std::move(failure));
    } else {
        promise_.set_value();
    }
}

/**
 * @brief Destroy an unused handler before allowing another submission to take its slot.
 */
void PendingPing::Delivery::RetireHandler() noexcept {
    callback_ = {};
    slot_.Reset();
}

/**
 * @brief Initialize publication state before arming cancellation, which may run immediately.
 * @param stop Shared cancellation token from the submitting client.
 * @param delivery Callback state, or empty for a result-only future.
 * @throws std::bad_alloc If result or registration state cannot be allocated.
 */
PendingPing::PendingPing(const StopToken& stop, const std::shared_ptr<Delivery>& delivery)
    : result_(delivery ? std::nullopt : std::optional<Completion<PingResult>>(std::in_place)),
      delivery_(delivery),
      cancellation_(stop, [this]() noexcept { Complete(PingStatus::CANCELLED); }) {
}

/**
 * @brief Register cancellation for a probe with a typed endpoint.
 * @param stop Cancellation token shared by the client's probes.
 * @param completion Owned result endpoint.
 */
PendingPing::PendingPing(const StopToken& stop, Completion<PingResult> completion)
    : result_(std::move(completion)),
      cancellation_(stop, [this]() noexcept { Complete(PingStatus::CANCELLED); }) {}

/**
 * @brief Transfer the future for a result-only subscription to the caller.
 * @return Future settled by the first probe outcome.
 */
std::future<PingResult> PendingPing::GetFuture() {
    return result_->get_future();
}

/**
 * @brief Return the reference time for the per-probe deadline.
 * @return Monotonic timestamp recorded before the probe was submitted.
 */
std::chrono::steady_clock::time_point PendingPing::GetStartTime() const noexcept {
    return start_;
}

/**
 * @brief Resolve the operation and move application callbacks off I/O and cancellation threads.
 * @param status Terminal outcome of the probe.
 * @param httpStatus Status received from an HTTP endpoint, or zero.
 */
void PendingPing::Complete(PingStatus status, long httpStatus) {
    if (completed_.exchange(true)) {
        return;
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - start_);
    const PingResult result{status, elapsed, httpStatus};
    if (!delivery_) {
        result_->set_value(result);
        return;
    }

    // The delivery can outlive the client and needs only the result and the owned handler.
    try {
        CallbackPool::Http().Post([delivery = delivery_, result] {
            // The transport can still own delivery after the callback returns.
            auto               callback = std::exchange(delivery->callback_, {});
            std::exception_ptr failure;
            try {
                callback(result);
            } catch (...) {
                failure = std::current_exception();
            }
            delivery->Finish(std::move(failure));
        });
    } catch (...) {
        FailDelivery(std::current_exception());
    }
}

/**
 * @brief Resolve the selected future with an infrastructure failure if it is still pending.
 * @param failure Original exception raised during dispatch or transport setup.
 */
void PendingPing::Fail(std::exception_ptr failure) {
    if (completed_.exchange(true)) {
        return;
    }
    if (delivery_) {
        FailDelivery(std::move(failure));
    } else {
        result_->set_exception(std::move(failure));
    }
}

/**
 * @brief Publish an error before a possibly blocking handler destructor runs.
 * @param failure Original dispatch or transport exception.
 */
void PendingPing::FailDelivery(std::exception_ptr failure) {
    delivery_->promise_.set_exception(std::move(failure));
    try {
        CallbackPool::Http().Post([delivery = delivery_] { delivery->RetireHandler(); });
    } catch (...) {
        // A shutting-down dispatcher cannot accept deferred retirement.
        delivery_->RetireHandler();
    }
}

}  // namespace Net::Detail
