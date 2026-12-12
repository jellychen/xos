/**
 * @file apple-notification-queue.cc
 * @brief Serializes native Apple notification changes for the same reminder ID.
 */

#include "apple-notification-queue.h"
#include "callback-context.h"
#include "schedule-internal.h"

#include <atomic>
#include <exception>
#include <iterator>
#include <utility>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Reports a superseded scheduling operation to its original caller.
 * @return Cancellation error for the obsolete request.
 */
Error Superseded() {
    return {ErrorCode::CANCELLED, "The reminder was cancelled or replaced"};
}

}  // namespace

/**
 * @brief Owns one notification request from native submission through application delivery.
 */
struct AppleNotificationQueue::Request {
    /**
     * @brief Takes ownership of a pending reminder operation before publishing it to the queue.
     * @param id Reminder identifier shared by operations in this queue.
     * @param submit Native submission or removal operation.
     * @param completion Optional application callback for an addition.
     * @param cancellation Whether the operation removes a reminder.
     */
    Request(std::string id, Submit submit, ScheduleCompletion completion, bool cancellation)
        : id_(std::move(id)),
          submit_(std::move(submit)),
          completion_(std::move(completion)),
          cancellation_(cancellation) {
    }

    // The ID is stable across native execution and delivery.
    std::string        id_;
    Submit             submit_;
    ScheduleCompletion completion_;
    bool               cancellation_;

    // The provider may check current concurrently. The queue freezes the result at completion.
    std::atomic_bool current_{true};
    ActionResult     result_{};
    bool             superseded_ = false;
};

/**
 * @brief Queues the system's addition of a notification request.
 * @param id Application-defined reminder identifier.
 * @param submit Native operation that finishes asynchronously or inline.
 * @param completion Application callback receiving the scheduling result.
 */
void AppleNotificationQueue::Schedule(
    std::string        id,
    Submit             submit,
    ScheduleCompletion completion) {
    Enqueue(
        std::make_shared<Request>(std::move(id), std::move(submit), std::move(completion), false));
}

/**
 * @brief Requests removal after any in-flight add completes.
 * @param id Application-defined reminder identifier.
 * @param remove Native cancellation callable.
 */
void AppleNotificationQueue::Cancel(std::string id, std::function<void()> remove) {
    Enqueue(
        std::make_shared<Request>(
            std::move(id),
            [remove = std::move(remove)](IsCurrent, ScheduleCompletion done) {
                remove();
                done(std::monostate{});
            },
            ScheduleCompletion{},
            true));
}

/**
 * @brief Preserves the in-flight operation and at most one queued cancel and add per ID.
 * @param request Operation to start or enqueue.
 */
void AppleNotificationQueue::Enqueue(std::shared_ptr<Request> request) {
    // Prepare the incoming node before changing either queue. Replacement needs no allocation.
    std::list<std::shared_ptr<Request>> incoming{request};
    bool                                start   = false;
    bool                                deliver = false;
    {
        std::lock_guard lock(mutex_);
        auto&           channel = channels_[request->id_];
        auto&           queue   = channel.native_;
        start                   = queue.empty();
        if (queue.size() > 1 && !queue.back()->cancellation_) {
            const auto replaced = std::prev(queue.end());
            // A cancel already queued ahead of this add can handle the latest removal.
            if (!request->cancellation_ || queue.size() != 3) {
                queue.splice(queue.end(), incoming);
            }
            if ((*replaced)->completion_) {
                (*replaced)->superseded_ = true;
                deliver                  = channel.completed_.empty();
                channel.completed_.splice(channel.completed_.end(), queue, replaced);
            } else {
                // Drop the replaced request outside the queue lock.
                incoming.splice(incoming.end(), queue, replaced);
            }
        } else if (!request->cancellation_ || queue.size() <= 1) {
            queue.splice(queue.end(), incoming);
        }
        if (!start) {
            queue.front()->current_.store(false);
        }
    }
    if (start) {
        Start(request);
    }
    if (deliver) {
        Deliver(request->id_);
    }
}

/**
 * @brief Invokes the system operation without holding the queue lock.
 * @param request In-flight request for this reminder ID.
 */
void AppleNotificationQueue::Start(const std::shared_ptr<Request>& request) {
    try {
        auto submit      = std::move(request->submit_);
        request->submit_ = {};
        submit(
            [request] { return request->current_.load(); },
            [this, request](ActionResult result) { Finish(request, std::move(result)); });
    } catch (const std::exception& error) {
        Finish(request, Error{ErrorCode::SYSTEM_ERROR, error.what()});
    } catch (...) {
        Finish(request, Error{ErrorCode::SYSTEM_ERROR, "Could not submit notification request"});
    }
}

/**
 * @brief Releases the native slot and delivers the result outside the queue lock.
 * @param request Request whose native operation completed.
 * @param result Result reported by the native completion handler.
 */
void AppleNotificationQueue::Finish(std::shared_ptr<Request> request, ActionResult result) {
    std::shared_ptr<Request> next;
    bool                     deliver = false;
    {
        std::lock_guard lock(mutex_);
        const auto      entry = channels_.find(request->id_);
        if (entry == channels_.end()) {
            return;
        }
        auto& channel = entry->second;
        if (channel.native_.empty() || channel.native_.front() != request) {
            return;
        }
        if (request->completion_) {
            request->result_     = std::move(result);
            request->superseded_ = !request->current_.load();
            deliver              = channel.completed_.empty();
            // Reuse the queued request node so native completion needs no further allocation.
            channel.completed_.splice(
                channel.completed_.end(), channel.native_, channel.native_.begin());
        } else {
            channel.native_.pop_front();
        }
        if (!channel.native_.empty()) {
            next = channel.native_.front();
        } else if (channel.completed_.empty()) {
            channels_.erase(entry);
        }
    }
    if (next) {
        Start(next);
    }
    if (deliver) {
        Deliver(request->id_);
    }
}

/**
 * @brief Delivers each result after earlier callbacks have returned, including reentrant adds.
 * @param id Reminder channel owned by the request that started delivery.
 */
void AppleNotificationQueue::Deliver(const std::string& id) {
    for (;;) {
        std::shared_ptr<Request> request;
        {
            std::lock_guard lock(mutex_);
            request = channels_.at(id).completed_.front();
        }
        {
            const CallbackContext context;
            ScheduleCompletion    completion;
            completion.swap(request->completion_);
            try {
                NotifyScheduleCompletion(
                    completion,
                    request->superseded_ ? ActionResult(Superseded())
                                         : std::move(request->result_));
            } catch (...) {
                // A failure constructing the diagnostic still completes and retires the request.
                NotifyScheduleCompletion(completion, Error{ErrorCode::SYSTEM_ERROR, {}});
            }
        }
        {
            std::lock_guard lock(mutex_);
            const auto      entry   = channels_.find(id);
            auto&           channel = entry->second;
            // The channel remains occupied throughout delivery, even when a callback submits again.
            channel.completed_.pop_front();
            if (channel.completed_.empty()) {
                if (channel.native_.empty()) {
                    channels_.erase(entry);
                }
                return;
            }
        }
    }
}

}  // namespace XOS::Platform::Internal
