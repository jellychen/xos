/**
 * @file description-observer.h
 * @brief Completes an SDP operation without borrowing the caller's storage.
 */

#ifndef XOS_RTC_DESCRIPTION_OBSERVER_H
#define XOS_RTC_DESCRIPTION_OBSERVER_H

#include "native-error.h"

#include <api/jsep.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>

namespace XOS::Rtc::Detail {

/**
 * @brief Ref-counted completion that can outlive a timed-out application wait.
 */
class DescriptionObserver : public webrtc::SetSessionDescriptionObserver {
public:

    /**
     * @brief Wait for the native operation on an application thread.
     * @param deadline Absolute deadline shared by the negotiation steps.
     * @return Success, native rejection or timeout.
     */
    Result<void> WaitUntil(std::chrono::steady_clock::time_point deadline) {
        std::unique_lock lock(mutex_);
        if (!completed_.wait_until(lock, deadline, [this] { return status_.has_value(); })) {
            return Result<void>::Failure(
                {ErrorCode::TIMEOUT, "SDP operation timed out. Open a new session"});
        }
        if (!status_->ok()) {
            return Result<void>::Failure(FromNative("Applying session description", *status_));
        }
        return Result<void>::Success();
    }

    /**
     * @brief Wake the application after WebRTC applies the description.
     */
    void OnSuccess() override {
        Complete(webrtc::RTCError::OK());
    }

    /**
     * @brief Publish the native completion, including its diagnostic on failure.
     * @param error Completion status received on the signaling thread.
     */
    void OnFailure(webrtc::RTCError error) override {
        Complete(std::move(error));
    }

private:

    /**
     * @brief Transfer the completion from the native worker to the application worker.
     * @param error Native success or error returned by the SDP operation.
     */
    void Complete(webrtc::RTCError&& error) {
        std::lock_guard lock(mutex_);
        status_.emplace(std::move(error));
        completed_.notify_one();
    }

    /**
     * @brief Protects the signaling worker's status and the application wait.
     */
    std::mutex                      mutex_;
    std::condition_variable         completed_;
    std::optional<webrtc::RTCError> status_;
};

}

#endif
