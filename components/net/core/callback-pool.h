/**
 * @file callback-pool.h
 * @brief Shared dispatcher for application callbacks.
 */

#ifndef NXR_NET_DETAIL_CALLBACK_POOL_H
#define NXR_NET_DETAIL_CALLBACK_POOL_H

#include "payload-budget.h"

#include <array>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace Net::Detail {

/**
 * @brief Executes application callbacks away from network I/O workers.
 */
class CallbackPool final {
public:

    /**
     * @brief Start the shared application callback workers.
     */
    CallbackPool();

    /**
     * @brief Request worker shutdown and let accepted callbacks drain.
     */
    ~CallbackPool();

    /**
     * @brief Access the dispatcher for HTTP request completions.
     * @return The process-wide HTTP callback pool.
     */
    static CallbackPool& Http();

    /**
     * @brief Access the dispatcher for asynchronous WebSocket events.
     * @return The process-wide WebSocket callback pool.
     */
    static CallbackPool& WebSocket();

    /**
     * @brief Access the dispatcher for packet capture callbacks.
     * @return The process-wide capture callback pool.
     */
    static CallbackPool& Capture();

    /**
     * @brief Reserve space for payload data before queuing a callback.
     * @param bytes Number of payload bytes the callback will retain.
     * @return True if the bytes were reserved.
     */
    [[nodiscard]] bool TryReservePayload(std::size_t bytes) noexcept;

    /**
     * @brief Return reserved space after the callback releases its payload.
     * @param bytes Number of previously reserved payload bytes to return.
     */
    void ReleasePayload(std::size_t bytes) noexcept;

    /**
     * @brief Queue work for application callback dispatch.
     * @param task Work item to execute on a callback thread.
     */
    void Post(std::function<void()> task);

private:

    /** @brief Run queued callbacks until shutdown and drain are complete. */
    void Run();

    /** @brief Wake and join every worker, including after partial initialization. */
    void Shutdown() noexcept;

    /**
     * @brief Serializes access to application-facing queues and state.
     */
    std::mutex mutex_;

    /**
     * @brief Wakes callback workers when a task becomes available.
     */
    std::condition_variable ready_;

    bool stopping_ = false;

    /**
     * @brief Pending application callback dispatch work.
     */
    std::deque<std::function<void()>> tasks_;

    /**
     * @brief Payload bytes held by queued and executing callbacks in this pool.
     */
    PayloadBudget payload_budget_{64 * 1024 * 1024};

    /**
     * @brief Fixed pool of callback workers.
     */
    std::array<std::thread, 4> workers_;
};

}  // namespace Net::Detail

#endif  // NXR_NET_DETAIL_CALLBACK_POOL_H
