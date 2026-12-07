/**
 * @file websocket-reactor.h
 * @brief Shared libcurl Multi socket poller for WebSocket connections.
 */

#ifndef NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_REACTOR_H
#define NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_REACTOR_H

#include "../../core/curl-support.h"

#include <list>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

namespace Net::Detail {

class WebSocketEventLoop;

/**
 * @brief Polls WebSocket upgrades and established sockets assigned to one worker.
 */
class WebSocketReactor final {
public:

    /**
     * @brief Start one shared WebSocket I/O worker.
     */
    WebSocketReactor();

    /**
     * @brief Wake and join the reactor before releasing its Multi handle.
     */
    ~WebSocketReactor();

    /**
     * @brief Select a worker from the shared reactor pool.
     * @return Shared worker assigned to the new client or connection.
     */
    static WebSocketReactor& Select();

    /**
     * @brief Schedule a connection upgrade on this reactor.
     * @param connection Owning reference to the asynchronous WebSocket connection.
     */
    void Add(std::shared_ptr<WebSocketEventLoop> connection);

    /**
     * @brief Interrupt the reactor's poll when work changes.
     */
    void Wake() noexcept;

private:

    /**
     * @brief Poll or dispatch the work owned by this worker.
     */
    void Run() noexcept;

    /**
     * @brief Register queued WebSocket upgrades with libcurl.
     */
    void StartPending();

    /**
     * @brief Deliver the finished upgrade results to their connections.
     */
    void CompleteUpgrades();

    /**
     * @brief Fail the active and pending work after the poller becomes unusable.
     * @param failure Exception to propagate to the affected caller or handlers.
     */
    void FailAll(std::exception_ptr failure);

    /**
     * @brief libcurl Multi handle used by this reactor.
     */
    std::shared_ptr<CURLM> multi_;

    /**
     * @brief Owned WebSocket connection records assigned to the reactor.
     */
    std::list<std::shared_ptr<WebSocketEventLoop>> connections_;

    /**
     * @brief Lookup from pending upgrade easy handles to their connection records.
     */
    std::unordered_map<CURL*, WebSocketEventLoop*> upgrades_;

    /**
     * @brief Poll descriptors for established connections in this iteration.
     */
    std::vector<curl_waitfd> sockets_;

    /**
     * @brief Connection corresponding to each descriptor in the poll set.
     */
    std::vector<WebSocketEventLoop*> owners_;

    /**
     * @brief Serializes access to application-facing queues and state.
     */
    std::mutex mutex_;

    /**
     * @brief Operations waiting for admission or completion.
     */
    std::vector<std::shared_ptr<WebSocketEventLoop>> pending_;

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

#endif  // NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_REACTOR_H
