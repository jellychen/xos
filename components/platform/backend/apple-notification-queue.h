/**
 * @file apple-notification-queue.h
 * @brief Orders asynchronous Apple notification operations by reminder identifier.
 */

#ifndef NXR_PLATFORM_BACKEND_APPLE_NOTIFICATION_QUEUE_H
#define NXR_PLATFORM_BACKEND_APPLE_NOTIFICATION_QUEUE_H

#include "schedule.h"

#include <list>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace XOS::Platform::Internal {

/**
 * @brief Keeps one native submission in flight per ID and preserves pending cancellations.
 * @details Completions from submitted and superseded queued operations are delivered serially
 * per ID. Keep the queue alive until native operations and delivery have finished.
 */
class AppleNotificationQueue final {
public:

    /**
     * @brief Checks whether an in-flight request has been replaced or cancelled.
     */
    using IsCurrent = std::function<bool()>;

    /**
     * @brief Starts native work and reports when the system has processed it.
     */
    using Submit = std::function<void(IsCurrent, ScheduleCompletion)>;

    /**
     * @brief Schedules the latest reminder after any in-flight request and pending removal.
     * @param id Application-defined reminder identifier.
     * @param submit System operation that calls its completion once.
     * @param completion Application callback receiving the result or cancellation.
     */
    void Schedule(std::string id, Submit submit, ScheduleCompletion completion);

    /**
     * @brief Cancels pending additions and removes any installed reminder after its add finishes.
     * @param id Application-defined reminder identifier.
     * @param remove System operation that requests removal of the pending notification.
     */
    void Cancel(std::string id, std::function<void()> remove);

private:

    struct Request;

    /**
     * @brief Holds native requests and finished results for one reminder ID.
     */
    struct Channel {
        // Keep the active delivery at the front so reentrant results share the same drainer.
        std::list<std::shared_ptr<Request>> native_;
        std::list<std::shared_ptr<Request>> completed_;
    };

    /**
     * @brief Enqueues work in call order, replacing a stale queued add if one exists.
     * @param request Owning request created by the caller.
     */
    void Enqueue(std::shared_ptr<Request> request);

    /**
     * @brief Starts the current request after releasing the queue mutex.
     * @param request In-flight request for one identifier.
     */
    void Start(const std::shared_ptr<Request>& request);

    /**
     * @brief Completes one request and advances its identifier's queue.
     * @param request Completed native request.
     * @param result Native operation result before applying any replacement.
     */
    void Finish(std::shared_ptr<Request> request, ActionResult result);

    /**
     * @brief Delivers queued results outside the lock in native completion order.
     * @param id Reminder channel owned by the request that started delivery.
     */
    void Deliver(const std::string& id);

    // Each ID serializes its system operations and tracks outstanding application deliveries.
    std::mutex                               mutex_;
    std::unordered_map<std::string, Channel> channels_;
};

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_APPLE_NOTIFICATION_QUEUE_H
