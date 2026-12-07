/**
 * @file status-event.h
 * @brief Delivers a status snapshot on the subscription worker.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_STATUS_EVENT_H
#define NXR_PLATFORM_BACKEND_STATUS_STATUS_EVENT_H

#include "../result.h"
#include "status-kind.h"
#include "status-value.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>

namespace XOS::Platform {

/**
 * @brief Delivers a status snapshot on the subscription worker.
 */
struct StatusEvent {
    /**
     * @brief Topic that produced the snapshot.
     */
    StatusTopic topic_;
    /**
     * @brief Per-subscription sequence starting at one.
     */
    std::uint64_t sequence_;
    /**
     * @brief Monotonic time at which the read was started.
     */
    std::chrono::steady_clock::time_point observed_at_;
    /**
     * @brief Last delivered snapshot, absent on the first event.
     */
    std::optional<Result<StatusValue>> previous_;
    /**
     * @brief Current snapshot or a platform error.
     */
    Result<StatusValue> current_;
    /**
     * @brief Active source that produced this stream.
     */
    ObservationSource source_ = ObservationSource::SAMPLED;
    /**
     * @brief Reason for delivery. An invalidation can have unchanged snapshot values.
     */
    StatusEventReason reason_ = StatusEventReason::INITIAL;
};

/**
 * @brief Receives a snapshot on the subscription worker.
 */
using StatusCallback = std::function<void(const StatusEvent&)>;

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_STATUS_EVENT_H
