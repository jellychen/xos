/**
 * @file http-reactor.h
 * @brief Shared libcurl Multi worker for independent HTTP clients.
 */

#ifndef NXR_NET_PROTOCOL_HTTP_HTTP_REACTOR_H
#define NXR_NET_PROTOCOL_HTTP_HTTP_REACTOR_H

#include "client-impl.h"

#include <atomic>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace Net::Detail {

/**
 * @brief Polls the HTTP transfers assigned to one shared worker.
 */
class HttpReactor final {
public:

    /**
     * @brief Start one HTTP worker and bound its reusable idle connection cache.
     */
    HttpReactor();

    /**
     * @brief Stop the worker and join it before releasing its Multi handle.
     */
    ~HttpReactor();

    /**
     * @brief Select a worker from the shared reactor pool.
     * @return Shared worker assigned to the new client or connection.
     */
    static HttpReactor& Select(bool downloadWorker);

    /**
     * @brief Schedule one client's pending work on this worker.
     * @param client Owning reference to the HTTP session.
     */
    void Notify(std::shared_ptr<Client::Impl> client);

    /**
     * @brief Wake the poller to process cancellation requests on the I/O thread.
     */
    void NotifyCancellation() noexcept;

    /**
     * @brief Attach a configured easy transfer to this reactor.
     * @param client Owning reference to the HTTP session.
     * @param transfer Transfer state being attached or finalized.
     * @throws Error If the request was cancelled or libcurl rejects the attachment.
     */
    void Start(std::shared_ptr<Client::Impl> client, std::unique_ptr<Transfer>& transfer);

private:

    using ClientSet = std::unordered_set<std::shared_ptr<Client::Impl>>;
    using Active    = std::pair<std::shared_ptr<Client::Impl>, std::unique_ptr<Transfer>>;

    /**
     * @brief Poll or dispatch the work owned by this worker.
     */
    void Run() noexcept;

    /**
     * @brief Remove active easy handles whose requests were cancelled.
     */
    void CancelTransfers();

    /**
     * @brief Remove completed easy handles and resolve their operations.
     * @return True if at least one transfer completed during the poll.
     */
    bool FinishTransfers();

    /**
     * @brief Detach a transfer and settle its result and client accounting.
     * @param handle Easy handle attached to this reactor.
     * @param result Transfer status or abort status supplied by the reactor.
     */
    void FinishTransfer(CURL* handle, CURLcode result);

    /**
     * @brief Fail the active and pending work after the poller becomes unusable.
     * @param failure Exception to propagate to the affected caller or handlers.
     */
    void FailAll(std::exception_ptr failure);

    /**
     * @brief libcurl Multi handle used by this reactor.
     */
    MultiHandle multi_{nullptr, curl_multi_cleanup};

    /**
     * @brief Coalesces cancellation notifications before the I/O worker scans active transfers.
     */
    std::atomic<bool> cancellation_pending_ = false;

    /**
     * @brief Active easy handles mapped to their client and transfer state.
     */
    std::unordered_map<CURL*, Active> active_;

    /**
     * @brief Clients with work to evaluate on the I/O thread.
     */
    ClientSet runnable_;

    /**
     * @brief Serializes access to application-facing queues and state.
     */
    std::mutex mutex_;

    /**
     * @brief Clients recently notified from submitting application threads.
     */
    ClientSet inbox_;

    /**
     * @brief Terminal reactor failure retained for later submissions.
     */
    std::exception_ptr failure_;

    /**
     * @brief Whether the worker is shutting down.
     */
    bool stopping_ = false;

    /**
     * @brief Thread driving the reactor's libcurl handle.
     */
    std::thread worker_;
};

}  // namespace Net::Detail

#endif  // NXR_NET_PROTOCOL_HTTP_HTTP_REACTOR_H
