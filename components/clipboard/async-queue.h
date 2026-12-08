/**
 * @file async-queue.h
 * @brief Serializes asynchronous clipboard dispatch across native event loops.
 */

#ifndef XOS_CLIPBOARD_ASYNC_QUEUE_H
#define XOS_CLIPBOARD_ASYNC_QUEUE_H

#include <deque>
#include <functional>
#include <mutex>

namespace XOS::Clipboard::Detail {

/**
 * @brief Reserves the clipboard for one submitted native request at a time.
 * @details Dispatch and completion run outside the queue mutex. Inline dispatch drains
 *          iteratively so a chain of completions cannot grow the call stack.
 */
class AsyncQueue final {
public:

    /**
     * @brief Add one request and start dispatch when the clipboard is available.
     * @param request Owned dispatch closure. It must call Finish after delivering completion.
     * @throws std::bad_alloc If the queue cannot store the request.
     */
    void Submit(std::function<void()> request);

    /**
     * @brief Allow the next request to start after the active completion returns.
     */
    void Finish() noexcept;

    /**
     * @brief Try to run pending work without waiting for a synchronous operation.
     */
    void Pump() noexcept;

private:

    /**
     * @brief Protects the queue and scheduling state only.
     */
    std::mutex mutex_;

    /**
     * @brief Requests in submission order, each holding its original host snapshot.
     */
    std::deque<std::function<void()>> pending_;

    /**
     * @brief Whether a caller is draining inline dispatches or a request is still completing.
     */
    bool pumping_ = false;
    bool running_ = false;
};

}  // namespace XOS::Clipboard::Detail

#endif  // XOS_CLIPBOARD_ASYNC_QUEUE_H
