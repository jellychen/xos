/**
 * @file waitable-event-watcher.h
 * @brief Delivers a WaitableEvent signal as a one-shot task on a sequence.
 */

#ifndef COMMON_THREAD_WAITABLE_EVENT_WATCHER_H
#define COMMON_THREAD_WAITABLE_EVENT_WATCHER_H

#include "sequenced-task-runner.h"
#include "waitable-event.h"
#include "../functional/once-callback.h"

#include <memory>
#include <system_error>

namespace XOS::Common {

namespace Detail {
class WaitableEventWatch;
}

/**
 * @brief Observes an event without blocking a thread.
 * @details Start and stop the watch on the destination sequence. Destroy the watcher on that
 *          sequence or after it has fully stopped. A watcher can outlive the event and the
 *          destination. A callback can rearm or destroy its watcher.
 */
class WaitableEventWatcher final {
public:

    /**
     * @brief Receives the watched event's original pointer as an identity.
     * @details Delivery already scheduled when the event is destroyed can still run. The
     *          callback may dereference the pointer only if it knows the event is still alive.
     */
    using EventCallback = OnceCallback<void(WaitableEvent*)>;

    /**
     * @brief Construct an inactive watcher.
     */
    WaitableEventWatcher() noexcept;

    /**
     * @brief Cancel any outstanding watch, including a callback that has not started.
     */
    ~WaitableEventWatcher();

    /**
     * @brief Arrange one asynchronous callback after the event's next available signal.
     * @param event Live event that must stay valid until StartWatching returns.
     * @param callback One-shot callback consumed by this call.
     * @param runner Destination sequence, currently executing the caller.
     * @return Success or an error for an empty callback, wrong sequence, outstanding watch,
     *         closed queue, exhausted capacity or an exhausted insertion counter.
     * @details Reserves queue capacity until delivery or cancellation. An already pending
     *          signal is eligible immediately. Automatic reset consumes the signal at
     *          successful scheduling. Manual reset leaves the signal available to others.
     *          If the event is destroyed before signaling, stop the outstanding watch to
     *          release its reserved slot or to watch a different event.
     * @throws std::bad_alloc If watcher or queue storage cannot be allocated.
     */
    [[nodiscard]] Result<void, std::errc>
    StartWatching(WaitableEvent& event, EventCallback callback, const SequencedTaskRunner& runner);

    /**
     * @brief Cancel an outstanding watch or a scheduled callback that has not started.
     * @details If the watch already received an automatic reset signal, the signal remains
     *          consumed. The method is safe to call from inside the watch callback.
     */
    void StopWatching() noexcept;

private:

    /**
     * @brief Registration and queue handles for the last accepted watch.
     */
    std::unique_ptr<Detail::WaitableEventWatch> watch_;
};

}  // namespace XOS::Common

#endif  // COMMON_THREAD_WAITABLE_EVENT_WATCHER_H
